// Default child-process runner: fork/exec on POSIX (including
// the MSYS2 runtime shipped in the Windows zip, where the child
// is usually a native ffmpeg.exe) and CreateProcessW on native
// Windows (_WIN32). No shell on either path: argv reaches the
// child verbatim (POSIX execve; Windows via windows_quote_arg).
//
// Hardening notes (POSIX):
//  - argv/envp are fully built BEFORE fork(); the child only calls
//    async-signal-safe functions (dup2/close/sigaction/chdir/execve),
//    so a malloc lock held by another thread at fork time cannot
//    deadlock the child.
//  - All pipes are O_CLOEXEC and the child closes every fd >= 3
//    (except the exec-error pipe) before exec, so unrelated parent
//    fds (sockets, files, other children's pipes) do not leak into
//    the child (Python Popen close_fds=True semantics).
//  - SIGPIPE: ignored in the parent for the duration (so writing to
//    a dead child's stdin yields EPIPE, not death) and reset to
//    SIG_DFL in the child (Python restore_signals), along with
//    SIGXFZ/SIGXFSZ. The parent's previous disposition is restored.
//  - read/write/waitpid/poll all retry on EINTR; a partial read of
//    the exec-error pipe is reassembled.
//
// Hardening notes (Windows):
//  - Only the three std handles are inheritable, passed through
//    PROC_THREAD_ATTRIBUTE_HANDLE_LIST, so no other inheritable
//    handle (sockets, files) leaks into the child.
//  - A bare program name is resolved next to this exe, then PATH
//    (".exe" suffix tried); the cwd is not searched unless PATH
//    contains it. .bat/.cmd are never run (that would need
//    cmd.exe, i.e. a shell); CreateProcess failure -> -1.
#include "process_runner.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cctype>
#include <cstring>
#include <condition_variable>
#include <cwchar>
#include <cwctype>
#include <mutex>
#include <thread>
#include <utility>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0601  // Vista+: PROC_THREAD_ATTRIBUTE_HANDLE_LIST
#endif
#include <windows.h>
#else
#include <cerrno>
#include <climits>
#include <csignal>
#include <fcntl.h>
#include <poll.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

#if defined(__linux__)
#include <sys/syscall.h>
#endif
#if defined(__CYGWIN__)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <sys/cygwin.h>
#endif

extern char** environ;
#endif  // _WIN32

namespace ytdlp {

std::string windows_quote_arg(const std::string& arg) {
    if (!arg.empty() &&
        arg.find_first_of(" \t\"") == std::string::npos)
        return arg;
    std::string out = "\"";
    size_t backslashes = 0;
    for (char c : arg) {
        if (c == '\\') {
            ++backslashes;
            continue;
        }
        if (c == '"') {
            // Backslashes before a quote are doubled, then the
            // quote itself is escaped.
            out.append(backslashes * 2 + 1, '\\');
            out += '"';
        } else {
            out.append(backslashes, '\\');
            out += c;
        }
        backslashes = 0;
    }
    // Trailing backslashes sit before the closing quote: double.
    out.append(backslashes * 2, '\\');
    out += '"';
    return out;
}

std::string windows_command_line(const std::vector<std::string>& cmd) {
    std::string out;
    for (size_t i = 0; i < cmd.size(); ++i) {
        if (i) out += ' ';
        out += windows_quote_arg(cmd[i]);
    }
    return out;
}

std::string child_native_path(const std::string& path) {
#if defined(__CYGWIN__)
    if (path.size() > 1 && path[0] == '/') {
        ssize_t need = cygwin_conv_path(CCP_POSIX_TO_WIN_A, path.c_str(),
                                        nullptr, 0);
        if (need > 0) {
            std::string out(static_cast<size_t>(need), '\0');
            if (cygwin_conv_path(CCP_POSIX_TO_WIN_A, path.c_str(),
                                 out.data(), out.size()) == 0) {
                out.resize(std::strlen(out.c_str()));
                if (!out.empty()) return out;
            }
        }
    }
#endif
    return path;
}

#if defined(_WIN32)
namespace {

// Paths/argv inside this program are UTF-8; the wide Win32 APIs
// are the only ones that survive non-ASCII install/user paths.
bool utf8_to_wide(const std::string& s, std::wstring& out) {
    out.clear();
    if (s.empty()) return true;
    int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s.data(),
                                static_cast<int>(s.size()), nullptr, 0);
    if (n <= 0) return false;
    out.assign(static_cast<size_t>(n), L'\0');
    return MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s.data(),
                               static_cast<int>(s.size()), out.data(),
                               n) == n;
}
std::wstring lower_w(std::wstring s) {
    for (wchar_t& c : s)
        c = static_cast<wchar_t>(std::towlower(static_cast<wint_t>(c)));
    return s;
}

std::wstring executable_dir_w() {
    std::vector<wchar_t> buf(1024);
    for (;;) {
        DWORD n = GetModuleFileNameW(nullptr, buf.data(),
                                     static_cast<DWORD>(buf.size()));
        if (n == 0) return L"";
        if (n < buf.size()) {
            std::wstring path(buf.data(), n);
            size_t slash = path.find_last_of(L"\\/");
            return slash == std::wstring::npos ? L""
                                               : path.substr(0, slash);
        }
        buf.resize(buf.size() * 2);
    }
}

bool is_executable_file_w(const std::wstring& path) {
    DWORD attr = GetFileAttributesW(path.c_str());
    return attr != INVALID_FILE_ATTRIBUTES &&
           !(attr & FILE_ATTRIBUTE_DIRECTORY);
}

// Merged environment (current + env_extra, keys compared
// case-insensitively as Windows does) as a CreateProcess block,
// plus the merged PATH for executable resolution.
bool build_env_block(const ProcessOptions& opts, std::wstring& block,
                     std::wstring& path_env) {
    std::vector<std::pair<std::wstring, std::wstring>> entries;
    auto set_entry = [&](const std::wstring& key,
                         const std::wstring& value) {
        std::wstring lk = lower_w(key);
        for (auto& e : entries) {
            if (lower_w(e.first) == lk) {
                e.second = value;
                return;
            }
        }
        entries.emplace_back(key, value);
    };
    if (wchar_t* env = GetEnvironmentStringsW()) {
        for (const wchar_t* p = env; *p; p += std::wcslen(p) + 1) {
            std::wstring entry(p);
            size_t eq = entry.find(L'=', 1);  // skip "=C:" drive vars
            if (eq == std::wstring::npos) continue;
            set_entry(entry.substr(0, eq), entry.substr(eq + 1));
        }
        FreeEnvironmentStringsW(env);
    }
    for (const auto& kv : opts.env_extra) {
        std::wstring k, v;
        if (!utf8_to_wide(kv.first, k) || !utf8_to_wide(kv.second, v))
            return false;
        set_entry(k, v);
    }
    path_env.clear();
    for (const auto& e : entries)
        if (lower_w(e.first) == L"path") path_env = e.second;
    std::sort(entries.begin(), entries.end(),
              [](const auto& a, const auto& b) {
                  return lower_w(a.first) < lower_w(b.first);
              });
    block.clear();
    for (const auto& e : entries) {
        block += e.first;
        block += L'=';
        block += e.second;
        block += L'\0';
    }
    block += L'\0';
    return true;
}

// Resolve a program to an executable file path, or "" when not
// found. Bare names: exe directory first (ffmpeg.exe dropped
// next to yt-dlp.exe), then PATH; ".exe" is tried when the name
// carries no extension. Names with a separator are taken as-is
// (plus ".exe" when extensionless). The cwd is only searched
// when PATH itself lists it -- never implicitly.
std::wstring resolve_executable_w(const std::string& prog_utf8,
                                  const std::wstring& path_env) {
    std::wstring prog;
    if (!utf8_to_wide(prog_utf8, prog) || prog.empty()) return L"";
    auto try_candidate = [&](const std::wstring& cand) -> std::wstring {
        if (is_executable_file_w(cand)) return cand;
        size_t slash = cand.find_last_of(L"\\/");
        size_t dot = cand.find_last_of(L'.');
        bool has_ext = dot != std::wstring::npos &&
                       (slash == std::wstring::npos || dot > slash);
        if (!has_ext && is_executable_file_w(cand + L".exe"))
            return cand + L".exe";
        return L"";
    };
    if (prog.find_first_of(L"\\/") != std::wstring::npos)
        return try_candidate(prog);
    if (std::wstring dir = executable_dir_w(); !dir.empty()) {
        if (std::wstring hit = try_candidate(dir + L"\\" + prog);
            !hit.empty())
            return hit;
    }
    size_t start = 0;
    while (start <= path_env.size()) {
        size_t semi = path_env.find(L';', start);
        std::wstring dir = path_env.substr(
            start, semi == std::wstring::npos ? std::wstring::npos
                                              : semi - start);
        if (dir.size() >= 2 && dir.front() == L'"' && dir.back() == L'"')
            dir = dir.substr(1, dir.size() - 2);
        if (!dir.empty()) {
            if (std::wstring hit = try_candidate(dir + L"\\" + prog);
                !hit.empty())
                return hit;
        }
        if (semi == std::wstring::npos) break;
        start = semi + 1;
    }
    return L"";
}

struct HandleGuard {
    HANDLE h = nullptr;
    ~HandleGuard() { reset(); }
    void reset() {
        if (h && h != INVALID_HANDLE_VALUE) CloseHandle(h);
        h = nullptr;
    }
    HANDLE release() {
        HANDLE r = h;
        h = nullptr;
        return r;
    }
};

// The NUL device as an inheritable handle (stdin/stdout sink
// when the parent has no console handle to inherit).
HANDLE open_nul(bool write) {
    SECURITY_ATTRIBUTES sa{sizeof(sa), nullptr, TRUE};
    return CreateFileW(L"NUL", write ? GENERIC_WRITE : GENERIC_READ,
                       FILE_SHARE_READ | FILE_SHARE_WRITE, &sa,
                       OPEN_EXISTING, 0, nullptr);
}
HANDLE inherit_std(DWORD which, bool write) {
    HANDLE h = GetStdHandle(which);
    if (!h || h == INVALID_HANDLE_VALUE) return open_nul(write);
    // Duplicate so the handle-list entry is ours to close and is
    // marked inheritable even if the parent's copy is not.
    HANDLE dup = nullptr;
    if (!DuplicateHandle(GetCurrentProcess(), h, GetCurrentProcess(),
                         &dup, 0, TRUE, DUPLICATE_SAME_ACCESS))
        return open_nul(write);
    return dup;
}

// CreateProcess with exactly `std_handles` inheritable. On
// success pi holds the process/thread handles (caller closes).
// When job_out is non-null the child is created suspended,
// assigned to a fresh job object with KILL_ON_JOB_CLOSE, and
// resumed, so terminating/closing the job kills the whole
// tree (grandchildren included) instead of only the direct
// child.  *job_out is the job handle (caller closes), or
// nullptr when job setup failed and the child runs unjailed
// (TerminateProcess fallback).
bool create_child(const std::vector<std::string>& cmd,
                  const ProcessOptions& opts, HANDLE std_handles[3],
                  PROCESS_INFORMATION& pi, HANDLE* job_out = nullptr) {
    if (job_out) *job_out = nullptr;
    std::wstring env_block, path_env;
    if (!build_env_block(opts, env_block, path_env)) return false;
    std::wstring exe = resolve_executable_w(cmd[0], path_env);
    if (exe.empty()) return false;
    std::wstring cmdline;
    if (!utf8_to_wide(windows_command_line(cmd), cmdline)) return false;
    std::wstring cwd;
    if (!opts.cwd.empty() && !utf8_to_wide(opts.cwd, cwd)) return false;

    STARTUPINFOEXW si{};
    si.StartupInfo.cb = sizeof(si);
    si.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    si.StartupInfo.hStdInput = std_handles[0];
    si.StartupInfo.hStdOutput = std_handles[1];
    si.StartupInfo.hStdError = std_handles[2];

    SIZE_T attr_size = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &attr_size);
    std::vector<char> attr_buf(attr_size);
    si.lpAttributeList =
        reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(attr_buf.data());
    // The handle list must not contain duplicates.
    HANDLE unique[3];
    DWORD n_unique = 0;
    for (int i = 0; i < 3; ++i) {
        bool seen = false;
        for (DWORD j = 0; j < n_unique; ++j)
            seen |= unique[j] == std_handles[i];
        if (!seen) unique[n_unique++] = std_handles[i];
    }
    bool attr_ok = InitializeProcThreadAttributeList(si.lpAttributeList, 1,
                                                     0, &attr_size);
    HANDLE job = nullptr;
    if (job_out) {
        job = CreateJobObjectW(nullptr, nullptr);
        if (job) {
            JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
            limits.BasicLimitInformation.LimitFlags =
                JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
            if (!SetInformationJobObject(
                    job, JobObjectExtendedLimitInformation, &limits,
                    sizeof(limits))) {
                CloseHandle(job);
                job = nullptr;
            }
        }
    }
    DWORD flags = EXTENDED_STARTUPINFO_PRESENT |
                  CREATE_UNICODE_ENVIRONMENT;
    // Suspended until assigned to the job: a child that spawns
    // a grandchild before assignment would leave it outside.
    if (job) flags |= CREATE_SUSPENDED;
    bool ok = attr_ok &&
              UpdateProcThreadAttribute(
                  si.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST,
                  unique, n_unique * sizeof(HANDLE), nullptr, nullptr) &&
              CreateProcessW(exe.c_str(), cmdline.data(), nullptr, nullptr,
                             TRUE, flags, env_block.data(),
                             cwd.empty() ? nullptr : cwd.c_str(),
                             &si.StartupInfo, &pi);
    if (attr_ok) DeleteProcThreadAttributeList(si.lpAttributeList);
    if (ok && job) {
        if (AssignProcessToJobObject(job, pi.hProcess)) {
            *job_out = job;
        } else {
            CloseHandle(job);
        }
        ResumeThread(pi.hThread);
    } else if (job) {
        CloseHandle(job);
    }
    return ok;
}

ProcessResult run_process_windows(const std::vector<std::string>& cmd,
                                  const ProcessOptions& opts) {
    ProcessResult result;
    HandleGuard in_read, in_write, out_read, out_write, err_read,
        err_write;
    SECURITY_ATTRIBUTES sa{sizeof(sa), nullptr, TRUE};
    auto make_pipe = [&](HandleGuard& read_end, HandleGuard& write_end) {
        if (!CreatePipe(&read_end.h, &write_end.h, &sa, 0)) return false;
        // Parent ends are not inherited; the child ends are.
        SetHandleInformation(read_end.h, HANDLE_FLAG_INHERIT, 0);
        return true;
    };
    HANDLE std_handles[3] = {nullptr, nullptr, nullptr};
    HandleGuard owned[3];
    auto set_std = [&](int i, HANDLE h) {
        std_handles[i] = h;
        owned[i].h = h;
    };
    if (opts.stdin_data) {
        if (!CreatePipe(&in_read.h, &in_write.h, &sa, 0)) {
            result.returncode = -1;
            return result;
        }
        SetHandleInformation(in_write.h, HANDLE_FLAG_INHERIT, 0);
        set_std(0, in_read.release());
    } else if (opts.inherit_stdin) {
        set_std(0, inherit_std(STD_INPUT_HANDLE, false));
    } else {
        set_std(0, open_nul(false));
    }
    if (opts.capture_stdout) {
        if (!make_pipe(out_read, out_write)) {
            result.returncode = -1;
            return result;
        }
        set_std(1, out_write.release());
    } else {
        set_std(1, inherit_std(STD_OUTPUT_HANDLE, true));
    }
    if (opts.merge_stderr && opts.capture_stdout) {
        std_handles[2] = std_handles[1];  // same pipe; owned once
    } else if (opts.capture_stderr && !opts.merge_stderr) {
        if (!make_pipe(err_read, err_write)) {
            result.returncode = -1;
            return result;
        }
        set_std(2, err_write.release());
    } else {
        set_std(2, inherit_std(STD_ERROR_HANDLE, true));
    }
    if (!std_handles[0] || !std_handles[1] || !std_handles[2]) {
        result.returncode = -1;
        return result;
    }

    PROCESS_INFORMATION pi{};
    HANDLE job_handle = nullptr;
    bool want_job = opts.watchdog || opts.kill_on_output_limit;
    if (!create_child(cmd, opts, std_handles, pi,
                      want_job ? &job_handle : nullptr)) {
        result.returncode = -1;
        return result;
    }
    HandleGuard process{pi.hProcess}, thread{pi.hThread};
    HandleGuard job{job_handle};
    // Child holds its copies now; closing ours is what lets the
    // capture pipes reach EOF when the child exits.
    for (auto& g : owned) g.reset();
    in_read.reset();

    // Capture state is shared with the I/O threads so a thread
    // stuck in ReadFile on a pipe a grandchild holds open can
    // be detached after the drain deadline without dangling
    // references into this frame.
    struct CaptureState {
        std::mutex mutex;
        std::condition_variable cv;
        std::string out;
        std::string err;
        int pending = 0;
        bool exceeded = false;
    };
    auto state = std::make_shared<CaptureState>();
    auto tree_killed = std::make_shared<std::atomic<bool>>(false);
    auto watchdog_killed = std::make_shared<std::atomic<bool>>(false);
    HANDLE process_handle = process.h;
    std::function<void()> kill_tree = [tree_killed, job_handle,
                                       process_handle] {
        if (tree_killed->exchange(true)) return;
        // Terminate the job (whole tree); fall back to the
        // direct child when there is no job.
        if (!job_handle ||
            !TerminateJobObject(job_handle, 1))
            TerminateProcess(process_handle, 1);
    };
    const size_t stderr_cap = opts.max_stderr_bytes
                                  ? opts.max_stderr_bytes
                                  : opts.max_output_bytes;
    auto io_done = [state] {
        {
            std::lock_guard<std::mutex> lock(state->mutex);
            --state->pending;
        }
        state->cv.notify_all();
    };
    bool kill_on_limit = opts.kill_on_output_limit;
    auto drain = [state, kill_on_limit, kill_tree, io_done](
                     HANDLE h, bool is_stdout, size_t cap) {
        char buf[65536];
        DWORD got = 0;
        while (ReadFile(h, buf, sizeof(buf), &got, nullptr) && got > 0) {
            bool exceeded_now = false;
            {
                std::lock_guard<std::mutex> lock(state->mutex);
                std::string& sink = is_stdout ? state->out : state->err;
                size_t take = got;
                if (cap > 0) {
                    size_t room =
                        sink.size() < cap ? cap - sink.size() : 0;
                    if (take > room) {
                        take = room;  // drain + discard excess
                        if (is_stdout) {
                            state->exceeded = true;
                            exceeded_now = true;
                        }
                    }
                }
                sink.append(buf, take);
            }
            if (exceeded_now && kill_on_limit) kill_tree();
        }
        io_done();
    };
    std::thread out_thread, err_thread, in_thread, watchdog_thread;
    std::atomic<bool> watchdog_done{false};
    if (opts.watchdog) {
        watchdog_thread = std::thread([&] {
            while (!watchdog_done.load()) {
                bool stop = false;
                try {
                    stop = opts.watchdog();
                } catch (...) {
                    stop = false;
                }
                if (stop) {
                    watchdog_killed->store(true);
                    kill_tree();
                    return;
                }
                Sleep(10);
            }
        });
    }
    {
        std::lock_guard<std::mutex> lock(state->mutex);
        state->pending = (out_read.h ? 1 : 0) + (err_read.h ? 1 : 0) +
                         (in_write.h ? 1 : 0);
    }
    if (out_read.h)
        out_thread = std::thread(drain, out_read.h, true,
                                 opts.max_output_bytes);
    if (err_read.h)
        err_thread = std::thread(drain, err_read.h, false, stderr_cap);
    auto stdin_done = std::make_shared<std::atomic<bool>>(false);
    if (in_write.h) {
        HANDLE in_handle = in_write.h;
        // Copy: a detached writer must not reference opts.
        std::string stdin_data = *opts.stdin_data;
        in_thread = std::thread(
            [stdin_data, state, io_done, in_handle, stdin_done] {
            const std::string& data = stdin_data;
            size_t off = 0;
            while (off < data.size()) {
                DWORD wrote = 0;
                DWORD chunk = static_cast<DWORD>(std::min<size_t>(
                    data.size() - off, 1u << 20));
                if (!WriteFile(in_handle, data.data() + off, chunk,
                               &wrote, nullptr) ||
                    wrote == 0)
                    break;  // broken pipe: child is gone
                off += wrote;
            }
            stdin_done->store(true);
            io_done();
            });
    }
    // Wait for the child, closing our stdin write end as soon
    // as the writer finishes so the child sees EOF (curl
    // --cookie - and friends read stdin to the end).
    while (WaitForSingleObject(process.h, 10) == WAIT_TIMEOUT) {
        if (stdin_done->load() && in_write.h) in_write.reset();
    }
    if (stdin_done->load() && in_write.h) in_write.reset();
    // The direct child is gone; a grandchild may still hold
    // the capture pipes.  Drain for a short grace period only
    // (the watchdog keeps polling meanwhile, so a grandchild
    // writing past the limit still gets the job terminated),
    // then cancel the pending pipe I/O instead of joining
    // forever.
    auto wait_io = [&](std::chrono::milliseconds grace) {
        std::unique_lock<std::mutex> lock(state->mutex);
        return state->cv.wait_for(lock, grace, [&] {
            return state->pending == 0;
        });
    };
    bool io_finished = wait_io(std::chrono::seconds(1));
    if (!io_finished) {
        for (HANDLE h : {out_read.h, err_read.h, in_write.h})
            if (h) CancelIoEx(h, nullptr);
        io_finished = wait_io(std::chrono::seconds(1));
    }
    watchdog_done = true;
    if (watchdog_thread.joinable()) watchdog_thread.join();
    if (io_finished) {
        if (out_thread.joinable()) out_thread.join();
        if (err_thread.joinable()) err_thread.join();
        if (in_thread.joinable()) in_thread.join();
    } else {
        // Still stuck despite cancellation: detach and leak the
        // pipe handles so the threads' ReadFile/WriteFile stay
        // valid; the shared state keeps their sinks alive.
        // Disarm kill_tree first: a detached drain thread must
        // not touch the job/process handles after they close.
        tree_killed->store(true);
        if (out_thread.joinable()) out_thread.detach();
        if (err_thread.joinable()) err_thread.detach();
        if (in_thread.joinable()) in_thread.detach();
        out_read.release();
        err_read.release();
        in_write.release();
    }
    if (job.h && !tree_killed->load()) {
        // Normal exit: grandchildren that outlived the child
        // are not ours to kill (POSIX parity) -- clear
        // KILL_ON_JOB_CLOSE before closing the job handle.
        // After a tree kill the job is already terminated.
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
        SetInformationJobObject(job.h, JobObjectExtendedLimitInformation,
                                &limits, sizeof(limits));
    }
    {
        std::lock_guard<std::mutex> lock(state->mutex);
        result.stdout_text = state->out;
        result.stderr_text = state->err;
        result.output_limit_exceeded = state->exceeded;
    }
    result.watchdog_killed = watchdog_killed->load();
    DWORD code = 0;
    result.returncode =
        GetExitCodeProcess(process.h, &code) ? static_cast<int>(code) : -1;
    return result;
}
}  // namespace
#else  // POSIX / MSYS2
namespace {

bool make_pipe(int fds[2]) {
#if defined(__linux__)
    return ::pipe2(fds, O_CLOEXEC) == 0;
#else
    if (::pipe(fds) != 0) return false;
    ::fcntl(fds[0], F_SETFD, FD_CLOEXEC);
    ::fcntl(fds[1], F_SETFD, FD_CLOEXEC);
    return true;
#endif
}

void close_fd(int& fd) {
    if (fd >= 0) {
        ::close(fd);
        fd = -1;
    }
}

// waitpid with EINTR retry. Returns true when the child was reaped.
bool reap(pid_t pid, int& status) {
    while (true) {
        pid_t w = ::waitpid(pid, &status, 0);
        if (w == pid) return true;
        if (w < 0 && errno == EINTR) continue;
        return false;  // ECHILD etc.: status is meaningless
    }
}

// Child side: report errno to the parent, then die. Async-signal-safe.
[[noreturn]] void child_fail(int exec_fd, int e) {
    const char* p = reinterpret_cast<const char*>(&e);
    size_t left = sizeof(e);
    while (left > 0) {
        ssize_t k = ::write(exec_fd, p, left);
        if (k > 0) {
            p += k;
            left -= static_cast<size_t>(k);
        } else if (k < 0 && errno == EINTR) {
            continue;
        } else {
            break;
        }
    }
    _exit(127);
}

// Child side: close every fd >= 3 except `keep`. No malloc.
void close_fds_except(int keep) {
#if defined(__linux__) && defined(SYS_close_range)
    // Two ranges around the fd we must keep (keep < 0: close all).
    if (keep < 0) {
        ::syscall(SYS_close_range, 3u, ~0u, 0u);
    } else {
        if (keep > 3)
            ::syscall(SYS_close_range, 3u, static_cast<unsigned>(keep - 1), 0u);
        ::syscall(SYS_close_range, static_cast<unsigned>(keep + 1), ~0u, 0u);
    }
    // Fall through to the loop only if close_range is unavailable
    // (ENOSYS on old kernels); other errors leave nothing sensible
    // to retry. The loop below is idempotent, so just run it when
    // the syscall reported ENOSYS.
    if (errno != ENOSYS) return;
#endif
    long max_fd = ::sysconf(_SC_OPEN_MAX);
    if (max_fd < 0 || max_fd > 65536) max_fd = 65536;
    for (long fd = 3; fd < max_fd; ++fd) {
        if (fd != keep) ::close(static_cast<int>(fd));
    }
}

#if defined(__CYGWIN__)
// Directory containing this executable ("" when unknown), for
// the ffmpeg.exe-next-to-the-exe lookup below. Wide API + UTF-8
// conversion, like http_fetcher's copy: the ANSI form mangles
// non-ASCII install paths through the system code page.
std::string executable_dir() {
    static const std::string* dir = new std::string([] {
        std::vector<wchar_t> buf(1024);
        for (;;) {
            DWORD n = GetModuleFileNameW(nullptr, buf.data(),
                                         static_cast<DWORD>(buf.size()));
            if (n == 0) return std::string();
            if (n < buf.size()) {
                std::wstring w(buf.data(), n);
                int m = WideCharToMultiByte(CP_UTF8, 0, w.data(),
                                            static_cast<int>(w.size()),
                                            nullptr, 0, nullptr, nullptr);
                if (m <= 0) return std::string();
                std::string path(static_cast<size_t>(m), '\0');
                WideCharToMultiByte(CP_UTF8, 0, w.data(),
                                    static_cast<int>(w.size()), path.data(),
                                    m, nullptr, nullptr);
                for (char& c : path)
                    if (c == '\\') c = '/';
                size_t slash = path.rfind('/');
                return slash == std::string::npos
                           ? std::string()
                           : path.substr(0, slash);
            }
            buf.resize(buf.size() * 2);
        }
    }());
    return *dir;
}
#endif

bool executable_file(const std::string& candidate) {
    struct stat st {};
    return ::stat(candidate.c_str(), &st) == 0 && !S_ISDIR(st.st_mode) &&
           ::access(candidate.c_str(), X_OK) == 0;
}

// Resolve cmd[0] before fork, so the child can use plain execve.
// Returns cmd[0] unchanged when it contains a slash or no
// executable match is found (execve then reports the real
// errno: ENOENT/EACCES). On Windows/MSYS2 a bare name is looked
// up next to this executable first (ffmpeg.exe beside
// yt-dlp.exe), then PATH, trying an ".exe" suffix in each
// directory; the cwd is only searched when PATH contains it.
std::string resolve_executable(const std::string& prog, const std::string& path_env) {
    if (prog.find('/') != std::string::npos) return prog;
#if defined(__CYGWIN__)
    if (prog.find('\\') != std::string::npos) return prog;
#endif
    auto try_dir = [&](const std::string& dir) -> std::string {
        std::string candidate = dir.empty() ? prog : dir + "/" + prog;
        if (executable_file(candidate)) return candidate;
#if defined(__CYGWIN__)
        if (executable_file(candidate + ".exe")) return candidate + ".exe";
#endif
        return "";
    };
#if defined(__CYGWIN__)
    if (std::string dir = executable_dir(); !dir.empty()) {
        if (std::string hit = try_dir(dir); !hit.empty()) return hit;
    }
#endif
    size_t start = 0;
    while (start <= path_env.size()) {
        size_t colon = path_env.find(':', start);
        std::string dir = path_env.substr(
            start, colon == std::string::npos ? std::string::npos : colon - start);
        // Empty PATH entry means cwd (POSIX). Keep that semantics:
        // it is the caller's PATH, same as execvp/Python.
        if (std::string hit = try_dir(dir); !hit.empty()) return hit;
        if (colon == std::string::npos) break;
        start = colon + 1;
    }
    return prog;
}

// Merged environment strings (environ + env_extra overrides) and
// the merged PATH, for execve / resolve_executable.
std::vector<std::string> build_merged_env(const ProcessOptions& opts,
                                          std::string& path_env) {
    std::vector<std::string> env_strings;
    path_env.clear();
    for (char** e = environ; e != nullptr && *e != nullptr; ++e) {
        std::string entry(*e);
        size_t eq = entry.find('=');
        std::string key = entry.substr(0, eq);
        if (opts.env_extra.count(key) != 0) continue;
        if (key == "PATH" && eq != std::string::npos)
            path_env = entry.substr(eq + 1);
        env_strings.push_back(std::move(entry));
    }
    for (const auto& kv : opts.env_extra) {
        if (kv.first == "PATH") path_env = kv.second;
        env_strings.push_back(kv.first + "=" + kv.second);
    }
    if (path_env.empty()) path_env = "/usr/bin:/bin";  // execvp default-ish
    return env_strings;
}

ProcessResult run_process_posix(const std::vector<std::string>& cmd, const ProcessOptions& opts) {
    ProcessResult result;
    if (cmd.empty() || cmd[0].empty()) {
        result.returncode = -1;
        return result;
    }

    // ---- Build argv/envp before fork (no allocation in the child).
    std::vector<const char*> argv;
    argv.reserve(cmd.size() + 1);
    for (const auto& a : cmd) argv.push_back(a.c_str());
    argv.push_back(nullptr);

    std::string path_env;
    std::vector<std::string> env_strings = build_merged_env(opts, path_env);
    std::vector<const char*> envp;
    envp.reserve(env_strings.size() + 1);
    for (const auto& s : env_strings) envp.push_back(s.c_str());
    envp.push_back(nullptr);
    const std::string exe = resolve_executable(cmd[0], path_env);
    const char* cwd = opts.cwd.empty() ? nullptr : opts.cwd.c_str();

    // Signal state prepared pre-fork for the child.
    sigset_t unblock;
    sigemptyset(&unblock);
    sigaddset(&unblock, SIGPIPE);
#ifdef SIGXFZ
    sigaddset(&unblock, SIGXFZ);
#endif
#ifdef SIGXFSZ
    sigaddset(&unblock, SIGXFSZ);
#endif

    int out_pipe[2] = {-1, -1};
    int err_pipe[2] = {-1, -1};
    int in_pipe[2] = {-1, -1};
    int exec_pipe[2] = {-1, -1};  // child reports exec errno; EOF == exec ok
    auto close_all_pipes = [&]() {
        close_fd(out_pipe[0]); close_fd(out_pipe[1]);
        close_fd(err_pipe[0]); close_fd(err_pipe[1]);
        close_fd(in_pipe[0]);  close_fd(in_pipe[1]);
        close_fd(exec_pipe[0]); close_fd(exec_pipe[1]);
    };
    if ((opts.capture_stdout && !make_pipe(out_pipe)) ||
        (opts.capture_stderr && !opts.merge_stderr && !make_pipe(err_pipe)) ||
        (opts.stdin_data && !make_pipe(in_pipe)) || !make_pipe(exec_pipe)) {
        close_all_pipes();
        result.returncode = -1;
        return result;
    }
    // If the parent had a std fd closed, a pipe end may sit on
    // 0/1/2; move every pipe fd above 2 so the child's dup2 sequence
    // cannot clobber a not-yet-dup'd pipe end.
    for (int* fd : {&out_pipe[0], &out_pipe[1], &err_pipe[0], &err_pipe[1],
                    &in_pipe[0], &in_pipe[1], &exec_pipe[0], &exec_pipe[1]}) {
        if (*fd >= 0 && *fd <= STDERR_FILENO) {
            int moved = ::fcntl(*fd, F_DUPFD_CLOEXEC, STDERR_FILENO + 1);
            if (moved < 0) {
                close_all_pipes();
                result.returncode = -1;
                return result;
            }
            ::close(*fd);
            *fd = moved;
        }
    }

    // Parent must not die on SIGPIPE when the child exits early.
    struct sigaction old_pipe {};
    struct sigaction ignore_pipe {};
    ignore_pipe.sa_handler = SIG_IGN;
    sigemptyset(&ignore_pipe.sa_mask);
    bool pipe_ignored = ::sigaction(SIGPIPE, &ignore_pipe, &old_pipe) == 0;
    auto restore_sigpipe = [&]() {
        if (pipe_ignored) ::sigaction(SIGPIPE, &old_pipe, nullptr);
    };

    pid_t pid = fork();
    if (pid < 0) {
        close_all_pipes();
        restore_sigpipe();
        result.returncode = -1;
        return result;
    }
    if (pid == 0) {
        // ---- Child: async-signal-safe calls only, no allocation.
        int exec_fd = exec_pipe[1];
        // Restore default dispositions the parent/runtime may have
        // changed (Python Popen restore_signals=True).
        struct sigaction dfl {};
        dfl.sa_handler = SIG_DFL;
        sigemptyset(&dfl.sa_mask);
        ::sigaction(SIGPIPE, &dfl, nullptr);
#ifdef SIGXFZ
        ::sigaction(SIGXFZ, &dfl, nullptr);
#endif
#ifdef SIGXFSZ
        ::sigaction(SIGXFSZ, &dfl, nullptr);
#endif
        ::sigprocmask(SIG_UNBLOCK, &unblock, nullptr);
        // Own session/process group when the parent may have to
        // kill the tree (watchdog / output limit): kill(-pid)
        // then reaches grandchildren too, instead of leaving
        // them writing to the output file and holding the
        // capture pipes.  Without a kill trigger the child
        // stays in our group so terminal SIGINT reaches it.
        // setsid is async-signal-safe; failure (already a group
        // leader) just leaves the parent's kill(pid) fallback.
        if (opts.watchdog || opts.kill_on_output_limit)
            (void)::setsid();

        auto dup_to = [&](int src, int dst) {
            if (src == dst) {
                // Pipe landed on a std fd (parent had it closed):
                // clear CLOEXEC so exec keeps it.
                ::fcntl(dst, F_SETFD, 0);
                return true;
            }
            return ::dup2(src, dst) >= 0;
        };
        if (opts.capture_stdout && !dup_to(out_pipe[1], STDOUT_FILENO))
            child_fail(exec_fd, errno);
        if (opts.merge_stderr && opts.capture_stdout) {
            if (!dup_to(out_pipe[1], STDERR_FILENO)) child_fail(exec_fd, errno);
        } else if (opts.capture_stderr && !dup_to(err_pipe[1], STDERR_FILENO)) {
            child_fail(exec_fd, errno);
        }
        if (opts.stdin_data) {
            if (!dup_to(in_pipe[0], STDIN_FILENO)) child_fail(exec_fd, errno);
        } else if (!opts.inherit_stdin) {
            int devnull = ::open("/dev/null", O_RDONLY | O_CLOEXEC);
            if (devnull < 0) child_fail(exec_fd, errno);
            if (!dup_to(devnull, STDIN_FILENO)) child_fail(exec_fd, errno);
        }
        if (cwd != nullptr && ::chdir(cwd) != 0) child_fail(exec_fd, errno);
        close_fds_except(exec_fd);
        ::execve(exe.c_str(), const_cast<char* const*>(argv.data()),
                 const_cast<char* const*>(envp.data()));
        child_fail(exec_fd, errno);
    }

    // ---- Parent.
    close_fd(exec_pipe[1]);
    {
        // Exec error (or EOF when exec succeeded). Reassemble a
        // possibly partial / EINTR-interrupted read.
        int exec_errno = 0;
        size_t got = 0;
        while (got < sizeof(exec_errno)) {
            ssize_t n = ::read(exec_pipe[0],
                               reinterpret_cast<char*>(&exec_errno) + got,
                               sizeof(exec_errno) - got);
            if (n > 0) {
                got += static_cast<size_t>(n);
            } else if (n == 0) {
                break;  // EOF: exec succeeded (CLOEXEC closed the pipe)
            } else if (errno != EINTR) {
                break;
            }
        }
        close_fd(exec_pipe[0]);
        if (got > 0) {
            int status = 0;
            reap(pid, status);
            close_all_pipes();
            restore_sigpipe();
            result.returncode = -1;
            return result;
        }
    }
    close_fd(out_pipe[1]);
    close_fd(err_pipe[1]);
    close_fd(in_pipe[0]);

    const std::string stdin_left = opts.stdin_data.value_or("");
    size_t stdin_off = 0;
    int out_fd = opts.capture_stdout ? out_pipe[0] : -1;
    int err_fd = (opts.capture_stderr && !opts.merge_stderr) ? err_pipe[0] : -1;
    int in_fd = opts.stdin_data ? in_pipe[1] : -1;
    // Non-blocking capture ends: drain everything available each
    // round instead of one 8 KiB read per poll, so a fast writer
    // cannot keep the loop (and the watchdog check) behind.
    for (int fd : {out_fd, err_fd}) {
        if (fd < 0) continue;
        int flags = ::fcntl(fd, F_GETFL, 0);
        if (flags >= 0) ::fcntl(fd, F_SETFL, flags | O_NONBLOCK);
    }
    const size_t stderr_cap = opts.max_stderr_bytes
                                  ? opts.max_stderr_bytes
                                  : opts.max_output_bytes;
    bool child_done = false;
    bool reaped = false;
    bool tree_killed = false;
    int status = 0;
    // After the direct child exits, a grandchild may still hold
    // the capture pipes (and keep writing).  Drain only for a
    // short grace period -- long enough to collect pipe-buffered
    // output -- then close our ends and return.
    std::optional<std::chrono::steady_clock::time_point> drain_deadline;
    auto last_watchdog_check =
        std::chrono::steady_clock::time_point{};
    auto kill_tree = [&]() {
        if (tree_killed) return;
        tree_killed = true;
        // Negative pid = the child's process group (setsid
        // above).  ESRCH/EPERM (no group, or it already died)
        // falls back to the direct child.
        if (::kill(-pid, SIGKILL) != 0) ::kill(pid, SIGKILL);
    };
    while (out_fd >= 0 || err_fd >= 0 || in_fd >= 0 || !child_done) {
        int timeout_ms = opts.watchdog ? 10 : 100;
        if (drain_deadline) {
            auto now = std::chrono::steady_clock::now();
            if (now >= *drain_deadline) break;
            long long left = std::chrono::duration_cast<
                                 std::chrono::milliseconds>(
                                 *drain_deadline - now)
                                 .count();
            timeout_ms = static_cast<int>(
                std::min<long long>(timeout_ms, std::max<long long>(left, 0)));
        }
        struct pollfd pfds[3];
        int n = 0;
        if (out_fd >= 0) pfds[n++] = {out_fd, POLLIN, 0};
        if (err_fd >= 0) pfds[n++] = {err_fd, POLLIN, 0};
        if (in_fd >= 0) pfds[n++] = {in_fd, POLLOUT, 0};
        int r = ::poll(pfds, n, timeout_ms);
        if (r < 0) {
            if (errno == EINTR) continue;
            break;
        }
        int idx = 0;
        // Drain until EAGAIN/EOF.  Returns false when the fd hit
        // EOF/error and was closed.  is_stdout selects the cap
        // and the output-limit kill; stderr excess is only
        // discarded.
        auto drain = [&](int fd, std::string& sink, size_t cap,
                         bool is_stdout) {
            char buf[65536];
            while (true) {
                ssize_t k = ::read(fd, buf, sizeof(buf));
                if (k > 0) {
                    size_t take = static_cast<size_t>(k);
                    if (cap > 0) {
                        size_t room =
                            sink.size() < cap ? cap - sink.size() : 0;
                        if (take > room) {
                            take = room;  // drain + discard excess
                            if (is_stdout) {
                                result.output_limit_exceeded = true;
                                if (opts.kill_on_output_limit)
                                    kill_tree();
                            }
                        }
                    }
                    sink.append(buf, take);
                    if (static_cast<size_t>(k) < sizeof(buf)) return true;
                    continue;
                }
                if (k < 0 && errno == EINTR) continue;
                if (k < 0 && (errno == EAGAIN || errno == EWOULDBLOCK))
                    return true;
                ::close(fd);
                return false;
            }
        };
        if (out_fd >= 0) {
            if (pfds[idx].revents & (POLLIN | POLLHUP | POLLERR)) {
                if (!drain(out_fd, result.stdout_text,
                           opts.max_output_bytes, true))
                    out_fd = -1;
            }
            ++idx;
        }
        if (err_fd >= 0) {
            if (pfds[idx].revents & (POLLIN | POLLHUP | POLLERR)) {
                if (!drain(err_fd, result.stderr_text, stderr_cap,
                           false))
                    err_fd = -1;
            }
            ++idx;
        }
        if (in_fd >= 0) {
            short rev = pfds[idx].revents;
            if (child_done) {
                // Nobody legitimate is left to feed; a grandchild
                // holding the read end must not keep us here.
                ::close(in_fd);
                in_fd = -1;
            } else if (rev & (POLLOUT | POLLHUP | POLLERR)) {
                if (stdin_off < stdin_left.size()) {
                    ssize_t k = ::write(in_fd, stdin_left.data() + stdin_off,
                                        stdin_left.size() - stdin_off);
                    if (k > 0) {
                        stdin_off += static_cast<size_t>(k);
                    } else if (k < 0 && errno != EINTR) {
                        // EPIPE etc.: child is gone / not reading.
                        ::close(in_fd);
                        in_fd = -1;
                    }
                } else {
                    ::close(in_fd);
                    in_fd = -1;
                }
            }
            ++idx;
        }
        // Keep polling through the drain grace period too: a
        // direct child that exits leaving a grandchild writing
        // past the limit must still get its group killed.
        if (opts.watchdog && !result.watchdog_killed &&
            std::chrono::steady_clock::now() - last_watchdog_check >=
                std::chrono::milliseconds(10)) {
            last_watchdog_check = std::chrono::steady_clock::now();
            bool stop = false;
            try {
                stop = opts.watchdog();
            } catch (...) {
                stop = false;
            }
            if (stop) {
                result.watchdog_killed = true;
                kill_tree();
            }
        }
        if (!child_done) {
            pid_t w;
            do {
                w = ::waitpid(pid, &status, WNOHANG);
            } while (w < 0 && errno == EINTR);
            if (w == pid) {
                child_done = true;
                reaped = true;
            } else if (w < 0) {
                child_done = true;  // ECHILD: nothing left to reap
            }
            if (child_done && !drain_deadline)
                drain_deadline = std::chrono::steady_clock::now() +
                                 std::chrono::seconds(1);
        }
        if (r == 0 && child_done && out_fd < 0 && err_fd < 0 && in_fd < 0) break;
    }
    // Any fds still open here (poll error path) must not leak.
    if (out_fd >= 0) ::close(out_fd);
    if (err_fd >= 0) ::close(err_fd);
    if (in_fd >= 0) ::close(in_fd);
    if (!reaped) reaped = reap(pid, status);
    restore_sigpipe();

    if (reaped && WIFEXITED(status)) {
        result.returncode = WEXITSTATUS(status);
    } else if (reaped && WIFSIGNALED(status)) {
        result.term_signal = WTERMSIG(status);
        result.returncode = 128 + result.term_signal;
    } else {
        result.returncode = -1;
    }
    return result;
}


}  // namespace
#endif  // _WIN32

ProcessResult run_process(const std::vector<std::string>& cmd,
                          const ProcessOptions& opts) {
    if (cmd.empty() || cmd[0].empty()) {
        ProcessResult result;
        result.returncode = -1;
        return result;
    }
#if defined(_WIN32)
    return run_process_windows(cmd, opts);
#else
    return run_process_posix(cmd, opts);
#endif
}

// ---- StreamingChild -------------------------------------------------

struct StreamingChild::Impl {
#if defined(_WIN32)
    HANDLE process = nullptr;
    HANDLE stdin_write = nullptr;
#else
    pid_t pid = -1;
    int stdin_fd = -1;
#endif
    int exit_code = -1;
    bool waited = false;
    bool write_broken = false;
};

StreamingChild::StreamingChild() = default;
StreamingChild::~StreamingChild() {
    if (!impl_) return;
    close_stdin();
    (void)wait();
#if defined(_WIN32)
    if (impl_->process) CloseHandle(impl_->process);
#endif
}
StreamingChild::StreamingChild(StreamingChild&& other) noexcept
    : impl_(std::move(other.impl_)) {}
StreamingChild& StreamingChild::operator=(StreamingChild&& other) noexcept {
    if (this != &other) {
        if (impl_) {
            close_stdin();
            (void)wait();
#if defined(_WIN32)
            if (impl_->process) CloseHandle(impl_->process);
#endif
        }
        impl_ = std::move(other.impl_);
    }
    return *this;
}

bool StreamingChild::write_stdin(const char* data, size_t size) {
    if (!impl_ || impl_->write_broken) return false;
#if defined(_WIN32)
    if (!impl_->stdin_write) return false;
    size_t off = 0;
    while (off < size) {
        DWORD wrote = 0;
        DWORD chunk = static_cast<DWORD>(
            std::min<size_t>(size - off, 1u << 20));
        if (!WriteFile(impl_->stdin_write, data + off, chunk, &wrote,
                       nullptr) ||
            wrote == 0) {
            impl_->write_broken = true;
            return false;
        }
        off += wrote;
    }
    return true;
#else
    if (impl_->stdin_fd < 0) return false;
    while (size > 0) {
        ssize_t w = ::write(impl_->stdin_fd, data, size);
        if (w < 0 && errno == EINTR) continue;
        if (w <= 0) {
            impl_->write_broken = true;
            return false;
        }
        data += w;
        size -= static_cast<size_t>(w);
    }
    return true;
#endif
}

void StreamingChild::close_stdin() {
    if (!impl_) return;
#if defined(_WIN32)
    if (impl_->stdin_write) {
        CloseHandle(impl_->stdin_write);
        impl_->stdin_write = nullptr;
    }
#else
    close_fd(impl_->stdin_fd);
#endif
}

int StreamingChild::wait() {
    if (!impl_) return -1;
    if (impl_->waited) return impl_->exit_code;
    close_stdin();
    impl_->waited = true;
#if defined(_WIN32)
    if (!impl_->process) return impl_->exit_code;
    WaitForSingleObject(impl_->process, INFINITE);
    DWORD code = 0;
    impl_->exit_code = GetExitCodeProcess(impl_->process, &code)
                           ? static_cast<int>(code)
                           : -1;
#else
    int status = 0;
    if (impl_->pid > 0 && reap(impl_->pid, status)) {
        if (WIFEXITED(status))
            impl_->exit_code = WEXITSTATUS(status);
        else if (WIFSIGNALED(status))
            impl_->exit_code = 128 + WTERMSIG(status);
    }
#endif
    return impl_->exit_code;
}

std::optional<StreamingChild> spawn_streaming_child(
    const std::vector<std::string>& cmd, const ProcessOptions& opts) {
    if (cmd.empty() || cmd[0].empty()) return std::nullopt;
#if defined(_WIN32)
    SECURITY_ATTRIBUTES sa{sizeof(sa), nullptr, TRUE};
    HandleGuard in_read, in_write;
    if (!CreatePipe(&in_read.h, &in_write.h, &sa, 0)) return std::nullopt;
    SetHandleInformation(in_write.h, HANDLE_FLAG_INHERIT, 0);
    HANDLE std_handles[3] = {in_read.h,
                             inherit_std(STD_OUTPUT_HANDLE, true),
                             inherit_std(STD_ERROR_HANDLE, true)};
    HandleGuard owned_out{std_handles[1]}, owned_err{std_handles[2]};
    if (!std_handles[1] || !std_handles[2]) return std::nullopt;
    PROCESS_INFORMATION pi{};
    if (!create_child(cmd, opts, std_handles, pi)) return std::nullopt;
    HandleGuard thread{pi.hThread};
    StreamingChild child;
    child.impl_ = std::make_unique<StreamingChild::Impl>();
    child.impl_->process = pi.hProcess;
    child.impl_->stdin_write = in_write.release();
    return child;
#else
    std::vector<const char*> argv;
    argv.reserve(cmd.size() + 1);
    for (const auto& a : cmd) argv.push_back(a.c_str());
    argv.push_back(nullptr);
    std::string path_env;
    std::vector<std::string> env_strings = build_merged_env(opts, path_env);
    std::vector<const char*> envp;
    envp.reserve(env_strings.size() + 1);
    for (const auto& s : env_strings) envp.push_back(s.c_str());
    envp.push_back(nullptr);
    const std::string exe = resolve_executable(cmd[0], path_env);
    const char* cwd = opts.cwd.empty() ? nullptr : opts.cwd.c_str();

    int in_pipe[2] = {-1, -1};
    int exec_pipe[2] = {-1, -1};
    if (!make_pipe(in_pipe) || !make_pipe(exec_pipe)) {
        close_fd(in_pipe[0]);
        close_fd(in_pipe[1]);
        close_fd(exec_pipe[0]);
        close_fd(exec_pipe[1]);
        return std::nullopt;
    }
    // A dead child must not kill the writer with SIGPIPE. Unlike
    // run_process (which restores the disposition), streaming is
    // long-lived, so ignore it process-wide once -- the same
    // thing the CLI's ffmpeg pipe did before this API existed.
    static std::once_flag sigpipe_once;
    std::call_once(sigpipe_once,
                   [] { std::signal(SIGPIPE, SIG_IGN); });
    pid_t pid = fork();
    if (pid < 0) {
        close_fd(in_pipe[0]);
        close_fd(in_pipe[1]);
        close_fd(exec_pipe[0]);
        close_fd(exec_pipe[1]);
        return std::nullopt;
    }
    if (pid == 0) {
        int exec_fd = exec_pipe[1];
        struct sigaction dfl {};
        dfl.sa_handler = SIG_DFL;
        sigemptyset(&dfl.sa_mask);
        ::sigaction(SIGPIPE, &dfl, nullptr);
        if (in_pipe[0] == STDIN_FILENO) {
            ::fcntl(STDIN_FILENO, F_SETFD, 0);
        } else if (::dup2(in_pipe[0], STDIN_FILENO) < 0) {
            child_fail(exec_fd, errno);
        }
        if (cwd != nullptr && ::chdir(cwd) != 0)
            child_fail(exec_fd, errno);
        close_fds_except(exec_fd);
        ::execve(exe.c_str(), const_cast<char* const*>(argv.data()),
                 const_cast<char* const*>(envp.data()));
        child_fail(exec_fd, errno);
    }
    close_fd(in_pipe[0]);
    close_fd(exec_pipe[1]);
    // Exec error (or EOF when exec succeeded, via CLOEXEC).
    int exec_errno = 0;
    size_t got = 0;
    while (got < sizeof(exec_errno)) {
        ssize_t n = ::read(exec_pipe[0],
                           reinterpret_cast<char*>(&exec_errno) + got,
                           sizeof(exec_errno) - got);
        if (n > 0)
            got += static_cast<size_t>(n);
        else if (n == 0)
            break;
        else if (errno != EINTR)
            break;
    }
    close_fd(exec_pipe[0]);
    if (got > 0) {
        int status = 0;
        reap(pid, status);
        close_fd(in_pipe[1]);
        return std::nullopt;
    }
    StreamingChild child;
    child.impl_ = std::make_unique<StreamingChild::Impl>();
    child.impl_->pid = pid;
    child.impl_->stdin_fd = in_pipe[1];
    return child;
#endif
}

}  // namespace ytdlp
