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
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <csignal>
#include <cstring>
#include <condition_variable>
#include <cwchar>
#include <cwctype>
#include <mutex>
#include <random>
#include <set>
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
#include <fcntl.h>
#include <poll.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

#if defined(__linux__) || defined(__CYGWIN__) || defined(__MSYS__)
#include <dirent.h>
#endif
#if defined(__linux__)
#include <sys/prctl.h>
#include <sys/syscall.h>
#endif
#if defined(__APPLE__)
#include <sys/sysctl.h>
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
std::mutex& umask_guard_mutex() {
    static std::mutex m;
    return m;
}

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

// Ctrl-C / Ctrl-Break / console close while a child runs:
// the child shares our console and gets the event itself, but
// a grandchild in a new process group may not, and this
// process must not die before the job is terminated (that
// would orphan the tree until the job handle closes -- which
// it does on process exit, but only after the console is
// gone).  The handler records the signal and returns TRUE;
// the runner then terminates the job after a short grace
// period and re-raises the signal once the last child is
// cleaned up.
std::atomic<int> g_console_signal{0};
std::mutex g_console_mutex;
int g_console_active = 0;

BOOL WINAPI console_handler(DWORD type) {
    int sig = 0;
    if (type == CTRL_C_EVENT || type == CTRL_BREAK_EVENT)
        sig = SIGINT;
    else if (type == CTRL_CLOSE_EVENT || type == CTRL_LOGOFF_EVENT ||
             type == CTRL_SHUTDOWN_EVENT)
        sig = SIGTERM;
    if (!sig) return FALSE;
    int expected = 0;
    g_console_signal.compare_exchange_strong(expected, sig);
    return TRUE;
}

struct ConsoleGuard {
    bool engaged = true;
    ConsoleGuard() {
        std::lock_guard<std::mutex> lock(g_console_mutex);
        if (g_console_active == 0) {
            g_console_signal.store(0);
            SetConsoleCtrlHandler(console_handler, TRUE);
        }
        ++g_console_active;
    }
    ~ConsoleGuard() { release(); }
    ConsoleGuard(const ConsoleGuard&) = delete;
    ConsoleGuard& operator=(const ConsoleGuard&) = delete;
    void release() {
        if (!engaged) return;
        engaged = false;
        int sig = 0;
        {
            std::lock_guard<std::mutex> lock(g_console_mutex);
            if (--g_console_active == 0) {
                SetConsoleCtrlHandler(console_handler, FALSE);
                sig = g_console_signal.exchange(0);
            }
        }
        if (sig) std::raise(sig);
    }
};

// A child that could not be put in a job object runs
// unjailed: watchdog/timeout/Ctrl-C then kill only the
// direct child and a grandchild can be orphaned.  That must
// not be silent, but warning per spawn would spam probes, so
// warn once per process.
void warn_job_unavailable(const char* what) {
    static std::atomic<bool> warned{false};
    if (warned.exchange(true)) return;
    std::fprintf(stderr,
                 "WARNING: could not %s a Windows job object "
                 "(error %lu); child processes will not be "
                 "tree-killed\n",
                 what, static_cast<unsigned long>(GetLastError()));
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
    // PROC_THREAD_ATTRIBUTE_LIST contains pointers; vector<char>
    // only guarantees alignof(char), so back it with max_align_t
    // storage instead of relying on allocator over-alignment.
    std::vector<std::max_align_t> attr_buf(
        (attr_size + sizeof(std::max_align_t) - 1) /
        sizeof(std::max_align_t));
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
        if (!job) warn_job_unavailable("create");
        if (job) {
            JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
            limits.BasicLimitInformation.LimitFlags =
                JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
            if (!SetInformationJobObject(
                    job, JobObjectExtendedLimitInformation, &limits,
                    sizeof(limits))) {
                warn_job_unavailable("configure");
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
            warn_job_unavailable("assign the child to");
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
    ConsoleGuard console_guard;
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
    } else if (opts.capture_stderr &&
               !(opts.merge_stderr && opts.capture_stdout)) {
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
    // Always a job: watchdog / timeout / Ctrl-C / normal exit
    // all terminate the whole tree, never just the direct
    // child, so no grandchild is orphaned still writing.
    if (!create_child(cmd, opts, std_handles, pi, &job_handle)) {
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
        bool err_exceeded = false;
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
                // cap is literal, 0 included: room is 0 and
                // the first byte already exceeds it.
                size_t room =
                    sink.size() < cap ? cap - sink.size() : 0;
                if (take > room) {
                    take = room;  // drain + discard excess
                    if (is_stdout) {
                        state->exceeded = true;
                        exceeded_now = true;
                    } else {
                        state->err_exceeded = true;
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
    // --cookie - and friends read stdin to the end).  The
    // timeout kills the tree at once; a console signal was
    // already delivered to the child by Windows, so it gets a
    // short grace period to clean up before the job is
    // terminated (ConsoleGuard re-raises afterwards).
    const auto deadline =
        opts.timeout.count() > 0
            ? std::chrono::steady_clock::now() + opts.timeout
            : std::chrono::steady_clock::time_point::max();
    std::optional<std::chrono::steady_clock::time_point>
        interrupt_deadline;
    bool timed_out = false;
    while (WaitForSingleObject(process.h, 10) == WAIT_TIMEOUT) {
        if (stdin_done->load() && in_write.h) in_write.reset();
        auto now = std::chrono::steady_clock::now();
        if (!timed_out && now >= deadline) {
            timed_out = true;
            kill_tree();
        }
        if (g_console_signal.load() && !interrupt_deadline)
            interrupt_deadline = now + std::chrono::seconds(2);
        if (interrupt_deadline && now >= *interrupt_deadline)
            kill_tree();
    }
    result.timed_out = timed_out;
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
        // A grandchild is holding a pipe (or stdin) open: kill
        // the tree rather than detaching threads around it.
        kill_tree();
        io_finished = wait_io(std::chrono::seconds(1));
    }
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
        // Normal exit: a grandchild that outlived the child
        // would be orphaned still writing to the output file.
        // Terminate the job (KILL_ON_JOB_CLOSE on the handle
        // close below is the backstop).
        TerminateJobObject(job.h, 1);
    }
    {
        std::lock_guard<std::mutex> lock(state->mutex);
        result.stdout_text = state->out;
        result.stderr_text = state->err;
        result.output_limit_exceeded = state->exceeded;
        result.stderr_limit_exceeded = state->err_exceeded;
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

// Has the child exited, without reaping it?  Keeping the
// zombie until teardown is done pins its pid (and process
// group / session id) against recycling, which is what
// makes the /proc snapshot and the group kill trustworthy.
// Returns 1 when exited (still unreaped), 0 when running,
// -1 when waitid is unavailable or the child is already
// reaped -- callers then fall back to waitpid(WNOHANG) and
// accept the weaker post-reap identification.
int child_exited(pid_t pid) {
#if defined(WNOWAIT)
    siginfo_t info{};
    while (true) {
        info.si_pid = 0;
        if (::waitid(P_PID, static_cast<id_t>(pid), &info,
                     WEXITED | WNOHANG | WNOWAIT) == 0)
            return info.si_pid == pid ? 1 : 0;
        if (errno == EINTR) continue;
        return -1;
    }
#else
    (void)pid;
    return -1;
#endif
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

// MSYS2/Cygwin: access(X_OK) fails ENOENT under a
// restrictive umask (0777) even for an executable file, so
// PATH resolution must run with a sane umask. Scoped to the
// resolution only (microseconds), unlike a guard held for a
// whole ffmpeg run; the child also gets a sane umask
// child-side at spawn for the execve itself.
// (Guard: MsysUmaskGuard from process_runner.hpp.)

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
    [[maybe_unused]] MsysUmaskGuard umask_guard;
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

// ---- process-tree teardown -------------------------------------
// Every child runs in its own session, so terminal SIGINT no
// longer reaches it directly: while any child is active we
// install handlers for SIGINT/SIGTERM/SIGHUP that forward the
// signal to each child's process group and record it; the
// runner then kills the tree after a short grace period and
// re-raises the signal once the last child is cleaned up, so
// Ctrl-C still terminates this process (with the usual
// 128+signal status, or the caller's own handler) but never
// orphans a grandchild.  A signal the caller ignores stays
// ignored (background / nohup semantics).
//
// A grandchild that calls setsid itself escapes the group
// kill, and a double-forked daemon also escapes the ppid
// chain.  On Linux both are still found: descendants are
// enumerated from /proc, this process registers as a child
// subreaper so orphans reparent to us instead of init, and
// each run stamps a random token into the child's environment
// (inherited by its descendants) so a reparented daemon can
// be told apart from unrelated children of this process.
// Targets are SIGSTOPped before the final scan + SIGKILL so
// nothing can fork or setsid its way out mid-teardown.

const char* const kChildTokenEnv = "YTDLP_CHILD_TOKEN";

std::string make_child_token() {
    static std::atomic<unsigned long long> counter{0};
    std::random_device rd;
    char buf[80];
    std::snprintf(buf, sizeof buf, "%llx%llx%llu",
                  (unsigned long long)(((uint64_t)rd() << 32) | rd()),
                  (unsigned long long)(((uint64_t)rd() << 32) | rd()),
                  counter.fetch_add(1, std::memory_order_relaxed));
    return buf;
}

const int kInterruptSignals[3] = {SIGINT, SIGTERM, SIGHUP};
volatile sig_atomic_t g_interrupt_signal = 0;
// Process groups of active children, read by the signal
// handler (sig_atomic_t slots, written under the registry
// mutex).  64 concurrent children is far beyond real use;
// beyond that the runner's own grace-period kill still runs.
volatile sig_atomic_t g_child_groups[64] = {};

void interrupt_handler(int sig) {
    if (!g_interrupt_signal) g_interrupt_signal = sig;
    for (volatile sig_atomic_t slot : g_child_groups) {
        pid_t pgid = static_cast<pid_t>(slot);
        if (pgid > 1 && ::kill(-pgid, sig) != 0) ::kill(pgid, sig);
    }
}

struct ChildRegistry {
    std::mutex mutex;
    std::set<pid_t> direct;  // known direct children
    int active = 0;          // guards holding the handlers
    struct sigaction old_action[3]{};
    bool installed[3] = {};
    bool subreaper_tried = false;
    bool subreaper_ok = false;
    bool subreaper_set_by_us = false;
};
ChildRegistry& child_registry() {
    static ChildRegistry registry;
    return registry;
}

struct InterruptGuard {
    bool engaged = true;
    // Which signals we took over (snapshot for the forked
    // child, which must reset those to SIG_DFL before exec:
    // exec would do it anyway, but a forwarded signal landing
    // in the fork/exec window must not be swallowed by our
    // handler in the child's copy).
    bool took_over[3] = {};
    InterruptGuard() {
        ChildRegistry& reg = child_registry();
        std::lock_guard<std::mutex> lock(reg.mutex);
#if defined(__linux__)
        if (!reg.subreaper_tried) {
            reg.subreaper_tried = true;
            // Subreaper is process-wide state an embedder may
            // have set (or deliberately not set) itself: only
            // claim it when it is off, and hand it back when
            // the last guard goes away (below), so orphans
            // from unrelated children do not keep reparenting
            // to us -- accumulating as zombies nobody waits
            // for -- for the rest of the process lifetime.
            int current = 0;
            if (::prctl(PR_GET_CHILD_SUBREAPER,
                        reinterpret_cast<unsigned long>(&current),
                        0, 0, 0) == 0 &&
                current == 1) {
                reg.subreaper_ok = true;  // embedder's; leave it
            } else if (::prctl(PR_SET_CHILD_SUBREAPER, 1, 0, 0,
                               0) == 0) {
                reg.subreaper_ok = true;
                reg.subreaper_set_by_us = true;
            }
        }
#endif
        if (reg.active == 0) {
            g_interrupt_signal = 0;
            for (int i = 0; i < 3; ++i) {
                struct sigaction current {};
                if (::sigaction(kInterruptSignals[i], nullptr,
                                &current) != 0 ||
                    current.sa_handler == SIG_IGN) {
                    reg.installed[i] = false;
                    continue;
                }
                struct sigaction action {};
                action.sa_handler = interrupt_handler;
                sigemptyset(&action.sa_mask);
                action.sa_flags = 0;  // no SA_RESTART: poll wakes
                reg.installed[i] =
                    ::sigaction(kInterruptSignals[i], &action,
                                &reg.old_action[i]) == 0;
            }
        }
        ++reg.active;
        for (int i = 0; i < 3; ++i) took_over[i] = reg.installed[i];
    }
    ~InterruptGuard() { release(); }
    InterruptGuard(const InterruptGuard&) = delete;
    InterruptGuard& operator=(const InterruptGuard&) = delete;
    void release() {
        if (!engaged) return;
        engaged = false;
        int sig = 0;
        {
            ChildRegistry& reg = child_registry();
            std::lock_guard<std::mutex> lock(reg.mutex);
            if (--reg.active == 0) {
                for (int i = 0; i < 3; ++i) {
                    if (!reg.installed[i]) continue;
                    // Restore only if our handler is still the
                    // installed one: a caller that installed
                    // its own handler mid-run must not have it
                    // silently replaced by the pre-run one.
                    struct sigaction current {};
                    if (::sigaction(kInterruptSignals[i], nullptr,
                                    &current) == 0 &&
                        current.sa_handler == interrupt_handler)
                        ::sigaction(kInterruptSignals[i],
                                    &reg.old_action[i], nullptr);
                }
#if defined(__linux__)
                if (reg.subreaper_set_by_us) {
                    // Tree teardown already ran (every caller
                    // kills before releasing its guard), so no
                    // tracked orphan still needs us as parent.
                    ::prctl(PR_SET_CHILD_SUBREAPER, 0, 0, 0, 0);
                    reg.subreaper_set_by_us = false;
                    reg.subreaper_ok = false;
                    reg.subreaper_tried = false;
                }
#endif
                sig = g_interrupt_signal;
                g_interrupt_signal = 0;
            }
        }
        // Restored disposition: SIG_DFL terminates us with the
        // signal status the shell expects; a caller's handler
        // runs now that the tree is already cleaned up.
        if (sig) std::raise(sig);
    }
};

// The registry mutex is held across fork()+register so the
// orphan scan in kill_process_tree can never mistake a
// just-forked direct child (not yet registered) for a
// reparented daemon, nor reap another run's child.
std::unique_lock<std::mutex> lock_registry_for_fork() {
    return std::unique_lock<std::mutex>(child_registry().mutex);
}
void register_child_locked(pid_t pid) {
    child_registry().direct.insert(pid);
    for (volatile sig_atomic_t& slot : g_child_groups) {
        if (slot == 0) {
            slot = static_cast<sig_atomic_t>(pid);
            break;
        }
    }
}
// Drop the signal-handler group slot before the child is
// reaped: once reaped, its pid (and process-group id) can be
// recycled, and a forwarded signal must never land on an
// unrelated group that happens to reuse the number.  The
// direct-child record stays until after the reap, so orphan
// scans keep telling our zombie apart from a reparented
// daemon.
void unregister_group(pid_t pid) {
    std::lock_guard<std::mutex> lock(child_registry().mutex);
    for (volatile sig_atomic_t& slot : g_child_groups)
        if (slot == static_cast<sig_atomic_t>(pid)) slot = 0;
}
void unregister_child(pid_t pid) {
    std::lock_guard<std::mutex> lock(child_registry().mutex);
    child_registry().direct.erase(pid);
    for (volatile sig_atomic_t& slot : g_child_groups)
        if (slot == static_cast<sig_atomic_t>(pid)) slot = 0;
}

// SIGPIPE ignored while any run_process is active, restored
// when the last one finishes.  A plain save/set/restore per
// run races under concurrency: run A saves SIG_DFL, run B
// saves SIG_IGN, A restores SIG_DFL and B dies writing to a
// dead child's stdin.
struct SigpipeGuard {
    SigpipeGuard() {
        static std::mutex mutex;
        static int active = 0;
        static struct sigaction old_action {};
        std::lock_guard<std::mutex> lock(mutex);
        if (active == 0) {
            struct sigaction ignore {};
            ignore.sa_handler = SIG_IGN;
            sigemptyset(&ignore.sa_mask);
            ::sigaction(SIGPIPE, &ignore, &old_action);
        }
        ++active;
        mutex_ = &mutex;
        active_ = &active;
        old_ = &old_action;
    }
    ~SigpipeGuard() {
        std::lock_guard<std::mutex> lock(*mutex_);
        if (--*active_ == 0) {
            // Restore only if SIG_IGN is still ours to undo
            // (a caller may have installed a handler since).
            struct sigaction current {};
            if (::sigaction(SIGPIPE, nullptr, &current) == 0 &&
                current.sa_handler == SIG_IGN)
                ::sigaction(SIGPIPE, old_, nullptr);
        }
    }
    SigpipeGuard(const SigpipeGuard&) = delete;
    SigpipeGuard& operator=(const SigpipeGuard&) = delete;
    std::mutex* mutex_ = nullptr;
    int* active_ = nullptr;
    struct sigaction* old_ = nullptr;
};

struct ProcInfo {
    char state = 0;  // /proc stat state letter ('Z' = zombie)
    pid_t ppid = 0;
    pid_t pgrp = 0;
    pid_t session = 0;
    unsigned long long start = 0;  // starttime; guards pid reuse
};

// The /proc scan stays Linux-only: MSYS2/Cygwin /proc stat
// reads proved unreliable there, and enabling the scan
// broke tree teardown (the watchdog kill no longer landed
// on the root). MSYS2 teardown relies on the group kill
// while the root is unreaped and at reap time instead.
#if defined(__linux__)
std::map<pid_t, ProcInfo> scan_processes() {
    std::map<pid_t, ProcInfo> out;
    DIR* dir = ::opendir("/proc");
    if (!dir) return out;
    while (dirent* entry = ::readdir(dir)) {
        char* end = nullptr;
        long pid = std::strtol(entry->d_name, &end, 10);
        if (!end || *end != '\0' || pid <= 0) continue;
        std::string path = "/proc/" + std::string(entry->d_name) + "/stat";
        int fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
        if (fd < 0) continue;
        char buf[4096];
        ssize_t n = ::read(fd, buf, sizeof(buf) - 1);
        ::close(fd);
        if (n <= 0) continue;
        buf[n] = '\0';
        // comm is parenthesised and may contain spaces/parens;
        // the fields after the last ')' start at field 3
        // (state), so ppid is token 1, pgrp token 2, session
        // token 3 and starttime (field 22) is token 19.
        const char* p = std::strrchr(buf, ')');
        if (!p) continue;
        ProcInfo info;
        int token = 0;
        for (const char* s = p + 1; *s; ++token) {
            while (*s == ' ') ++s;
            if (!*s) break;
            if (token == 0) info.state = *s;
            if (token == 1) info.ppid = static_cast<pid_t>(std::atol(s));
            if (token == 2) info.pgrp = static_cast<pid_t>(std::atol(s));
            if (token == 3)
                info.session = static_cast<pid_t>(std::atol(s));
            if (token == 19)
                info.start = std::strtoull(s, nullptr, 10);
            while (*s && *s != ' ') ++s;
        }
        out[static_cast<pid_t>(pid)] = info;
    }
    ::closedir(dir);
    return out;
}

bool environ_has_token(pid_t pid, const std::string& token) {
    std::string path = "/proc/" + std::to_string(pid) + "/environ";
    int fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) return false;
    std::string needle = std::string(kChildTokenEnv) + "=" + token;
    std::string data;
    char buf[16384];
    ssize_t n;
    while (data.size() < (4u << 20) &&
           (n = ::read(fd, buf, sizeof(buf))) > 0)
        data.append(buf, static_cast<size_t>(n));
    ::close(fd);
    // Exact entry match, not a substring search: the needle
    // appearing inside some other variable's value (a command
    // line echoed into the environment, a longer token from
    // another run sharing this prefix) must not get an
    // unrelated process killed.
    size_t pos = 0;
    while (pos < data.size()) {
        size_t end = data.find('\0', pos);
        if (end == std::string::npos) end = data.size();
        if (end - pos == needle.size() &&
            data.compare(pos, needle.size(), needle) == 0)
            return true;
        pos = end + 1;
    }
    return false;
}
#elif defined(__APPLE__)
std::map<pid_t, ProcInfo> scan_processes() {
    std::map<pid_t, ProcInfo> out;
    int mib[4] = {CTL_KERN, KERN_PROC, KERN_PROC_ALL, 0};
    size_t size = 0;
    if (::sysctl(mib, 4, nullptr, &size, nullptr, 0) != 0 || size == 0)
        return out;
    std::vector<kinfo_proc> procs(size / sizeof(kinfo_proc) + 16);
    size = procs.size() * sizeof(kinfo_proc);
    if (::sysctl(mib, 4, procs.data(), &size, nullptr, 0) != 0)
        return out;
    size_t count = size / sizeof(kinfo_proc);
    for (size_t i = 0; i < count; ++i) {
        ProcInfo info;
        info.ppid = procs[i].kp_eproc.e_ppid;
        out[procs[i].kp_proc.p_pid] = info;
    }
    return out;
}
bool environ_has_token(pid_t, const std::string&) { return false; }
#else
std::map<pid_t, ProcInfo> scan_processes() { return {}; }
bool environ_has_token(pid_t, const std::string&) { return false; }
#endif

unsigned long long process_start(pid_t pid) {
#if defined(__linux__)
    std::string path = "/proc/" + std::to_string(pid) + "/stat";
    int fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) return 0;
    char buf[4096];
    ssize_t n = ::read(fd, buf, sizeof(buf) - 1);
    ::close(fd);
    if (n <= 0) return 0;
    buf[n] = '\0';
    const char* p = std::strrchr(buf, ')');
    if (!p) return 0;
    int token = 0;
    for (const char* s = p + 1; *s; ++token) {
        while (*s == ' ') ++s;
        if (!*s) break;
        if (token == 19) return std::strtoull(s, nullptr, 10);
        while (*s && *s != ' ') ++s;
    }
    return 0;
#else
    (void)pid;
    return 0;
#endif
}

// A process identity that survives pid recycling: pid plus
// its starttime (field 22 of /proc/<pid>/stat, in clock ticks
// since boot).  A starttime of 0 means "unknown" (no /proc,
// e.g. macOS): such an identity is only ever trusted while
// the ppid/session relationship that produced it is still
// visible in a fresh scan, never from a stale record alone.
using ProcIdentity = std::map<pid_t, unsigned long long>;

// Identities recorded while the direct child was still
// unreaped.  An unreaped child (alive or zombie) pins its
// pid, so a session/process-group member seen then really
// belongs to this run; after the reap the same session id
// could belong to an unrelated process that recycled the
// pid, and only a pid+starttime match against this record
// (or the environment token) may still condemn it.
struct TreeSnapshot {
    std::mutex mutex;
    ProcIdentity members;
};

// Which processes belong to `root`'s tree, as identities.
// A process qualifies by any of:
//  - ppid descent from root, while root itself is present
//    with the starttime recorded at spawn (a present root
//    with a different starttime is a recycled pid: neither
//    its children nor its session are ours);
//  - session/process-group membership, but only while root
//    is present as above -- a grandchild that double-forked
//    (escaping the ppid chain) without setsid itself is
//    still in root's session -- or, once root is gone, when
//    pid+starttime matches the snapshot taken before the
//    reap or the process carries this run's token;
//  - carrying this run's environment token (double-forked
//    daemons reparented to us as subreaper, or to init),
//    provided it did not start before root did;
//  - a snapshot identity match on its own (it setsid and
//    scrubbed its environment after being recorded).
// Descendants of a qualifying process qualify too, with
// starttimes that must not predate their parent's: /proc is
// scanned non-atomically, and a pid recycled mid-scan would
// otherwise stitch an unrelated subtree onto ours.
// The token scan reads every process's environ, so it only
// runs when an unknown direct child of ours shows up (a
// reparented orphan, thanks to the subreaper), subreaper
// registration failed and orphans would have gone to init,
// or a session candidate needs the token to qualify.
// Snapshot captures pass allow_token_scan=false: recording
// identities must stay cheap, and token carriers are found
// again at teardown anyway.
ProcIdentity tree_targets(pid_t root, unsigned long long root_start,
                          const std::string& token,
                          const std::map<pid_t, ProcInfo>& procs,
                          const ProcIdentity& known = {},
                          bool allow_token_scan = true,
                          bool root_unreaped = false) {
    ProcIdentity targets;
    if (procs.empty()) return targets;
    std::set<pid_t> direct;
    {
        std::lock_guard<std::mutex> lock(child_registry().mutex);
        direct = child_registry().direct;
    }
    std::map<pid_t, std::vector<pid_t>> children;
    for (const auto& [pid, info] : procs) children[info.ppid].push_back(pid);
    auto add_one = [&](pid_t pid) {
        if (pid == root || pid == ::getpid()) return;
        // Another run's direct child is never ours to kill,
        // whatever a racy scan suggests.
        if (direct.count(pid)) return;
        auto it = procs.find(pid);
        if (it != procs.end()) targets[pid] = it->second.start;
    };
    std::function<void(pid_t)> add_subtree = [&](pid_t seed) {
        std::vector<pid_t> stack{seed};
        while (!stack.empty()) {
            pid_t cur = stack.back();
            stack.pop_back();
            auto cur_it = procs.find(cur);
            unsigned long long cur_start =
                cur_it == procs.end() ? 0 : cur_it->second.start;
            for (pid_t child : children[cur]) {
                if (child == root || child == ::getpid() ||
                    targets.count(child))
                    continue;
                unsigned long long start = procs.at(child).start;
                // A child cannot predate its parent, nor the
                // root of the run.  Equal is fine: starttimes
                // are tick-granular and a fast fork lands in
                // the same tick.
                if (start != 0 && cur_start != 0 && start < cur_start)
                    continue;
                if (start != 0 && root_start != 0 && start < root_start)
                    continue;
                add_one(child);
                if (targets.count(child)) stack.push_back(child);
            }
        }
    };
    auto root_it = procs.find(root);
    // Present root is only ours when its starttime matches,
    // or when the caller knows it is still unreaped (then
    // the pid cannot have been recycled, even if no
    // starttime was recorded at spawn).
    bool root_present = root_it != procs.end() &&
                        (root_unreaped ||
                         (root_start != 0 &&
                          root_it->second.start == root_start));
    if (root_present) add_subtree(root);
    // Snapshot identities: exact pid+starttime, recorded
    // while root pinned its pid.
    for (const auto& [pid, start] : known) {
        if (start == 0) continue;
        auto it = procs.find(pid);
        if (it != procs.end() && it->second.start == start) {
            add_one(pid);
            if (targets.count(pid)) add_subtree(pid);
        }
    }
    // Session / process-group members.
    std::vector<pid_t> session_candidates;
    if (root_start != 0) {
        for (const auto& [pid, info] : procs) {
            if (pid == root || pid == ::getpid() || targets.count(pid))
                continue;
            if ((info.session == root || info.pgrp == root) &&
                info.start >= root_start)
                session_candidates.push_back(pid);
        }
    }
    bool need_token_scan = false;
    if (root_present) {
        // Root pins the session id: membership is proof
        // enough (nothing can join another session, and
        // setpgid only moves within one's own session).
        for (pid_t pid : session_candidates) {
            add_one(pid);
            if (targets.count(pid)) add_subtree(pid);
        }
    } else if (!session_candidates.empty()) {
        // Root is gone (reaped, or its pid was recycled):
        // session membership alone proves nothing now.  The
        // snapshot check above already took the recorded
        // ones; the rest need the token.
        need_token_scan = allow_token_scan && !token.empty();
        if (need_token_scan) {
            for (pid_t pid : session_candidates) {
                if (environ_has_token(pid, token)) {
                    add_one(pid);
                    if (targets.count(pid)) add_subtree(pid);
                }
            }
        }
    }
    if (allow_token_scan && !token.empty()) {
        bool scan_all = !child_registry().subreaper_ok;
        if (!scan_all) {
            for (const auto& [pid, info] : procs) {
                if (info.ppid == ::getpid() && !direct.count(pid)) {
                    scan_all = true;
                    break;
                }
            }
        }
        if (scan_all) {
            for (const auto& [pid, info] : procs) {
                if (pid == ::getpid() || pid == root || targets.count(pid))
                    continue;
                if (info.start != 0 && root_start != 0 &&
                    info.start < root_start)
                    continue;
                if (environ_has_token(pid, token)) {
                    add_one(pid);
                    if (targets.count(pid)) add_subtree(pid);
                }
            }
        }
    }
    targets.erase(root);
    targets.erase(::getpid());
    return targets;
}

// Record the tree's current identities into `snapshot`.
// Only meaningful while root is unreaped; if root is not
// present with its recorded starttime the scan proves
// nothing about session membership and the snapshot is left
// alone (apart from pruning members that have exited, so a
// long run with many short-lived grandchildren does not
// accumulate identities without bound).
void capture_snapshot(pid_t root, unsigned long long root_start,
                      const std::string& token,
                      const std::map<pid_t, ProcInfo>& procs,
                      TreeSnapshot& snapshot) {
    auto root_it = procs.find(root);
    if (root_it == procs.end() ||
        (root_start != 0 && root_it->second.start != root_start))
        return;  // caller guarantees root is unreaped
    ProcIdentity known;
    {
        std::lock_guard<std::mutex> lock(snapshot.mutex);
        known = snapshot.members;
    }
    ProcIdentity found =
        tree_targets(root, root_start, token, procs, known,
                     /*allow_token_scan=*/false,
                     /*root_unreaped=*/true);
    std::lock_guard<std::mutex> lock(snapshot.mutex);
    ProcIdentity kept;
    for (const auto& [pid, start] : snapshot.members) {
        auto it = procs.find(pid);
        if (start != 0 && it != procs.end() && it->second.start == start)
            kept[pid] = start;
    }
    for (const auto& [pid, start] : found)
        if (start != 0) kept[pid] = start;
    snapshot.members = std::move(kept);
}

void capture_snapshot(pid_t root, unsigned long long root_start,
                      const std::string& token, TreeSnapshot& snapshot) {
    capture_snapshot(root, root_start, token, scan_processes(), snapshot);
}

#if defined(__linux__)
// ---- cgroup v2 containment (Linux, opportunistic) ----
// When our own cgroup is writable -- the delegated systemd
// user slice is the common case -- each run gets a fresh
// child cgroup and the child moves itself into it before
// exec, so every descendant, however it daemonizes or
// scrubs its environment, stays in the cgroup and teardown
// is one cgroup.kill.  No privileges are needed beyond the
// delegation.  A descendant running as the same user could
// still move itself out if it can write another cgroup's
// cgroup.procs; nothing unprivileged can prevent that.
//
// Failure is never fatal to the run and never permanent:
// the run falls back to the /proc tracking above, a warning
// is printed once per failure episode (not once per run),
// and placement is retried after a backoff -- a few seconds
// doubling to a minute, or after 16 further runs, or at
// once when our own cgroup has changed (delegation granted
// after startup, the process moved to another slice).  A
// single child that fails to join (it may have moved itself
// out on purpose) does not disable containment for later
// runs either; only repeated placement failures engage the
// same backoff.  YTDLP_CPP_NO_CGROUP opts out entirely.
struct CgroupGate {
    std::mutex mutex;
    int failures = 0;            // consecutive failed attempts
    int runs_since_failure = 0;  // runs skipped in backoff
    int placement_failures = 0;  // consecutive join failures
    std::chrono::steady_clock::time_point next_retry{};
    std::string failed_base;  // base that last failed
    bool warned = false;      // warning sent for this episode
};
CgroupGate& cgroup_gate() {
    static CgroupGate gate;
    return gate;
}

void warn_cgroup_unavailable(const char* what, int err) {
    if (err != 0)
        std::fprintf(stderr,
                     "WARNING: cgroup v2 containment unavailable "
                     "(%s: %s); falling back to /proc process-tree "
                     "tracking, a daemon that setsids and scrubs "
                     "its environment may escape\n",
                     what, std::strerror(err));
    else
        std::fprintf(stderr,
                     "WARNING: cgroup v2 containment unavailable "
                     "(%s); falling back to /proc process-tree "
                     "tracking, a daemon that setsids and scrubs "
                     "its environment may escape\n",
                     what);
}

// Our own cgroup's directory, read fresh on every attempt:
// the process can be moved between slices, and a cached
// base would keep creating child cgroups under the old one
// (or keep failing after delegation was granted).
std::string cgroup_base() {
    int fd = ::open("/proc/self/cgroup", O_RDONLY | O_CLOEXEC);
    if (fd < 0) return "";
    char buf[4096];
    ssize_t n = ::read(fd, buf, sizeof(buf) - 1);
    ::close(fd);
    if (n <= 0) return "";
    buf[n] = '\0';
    // Unified hierarchy line: "0::/user.slice/...".
    for (char* line = buf; line && *line;) {
        char* eol = std::strchr(line, '\n');
        if (eol) *eol = '\0';
        if (std::strncmp(line, "0::", 3) == 0) {
            std::string path = line + 3;
            if (path.empty() || path[0] != '/') return "";
            return std::string("/sys/fs/cgroup") +
                   (path == "/" ? "" : path);
        }
        line = eol ? eol + 1 : nullptr;
    }
    return "";
}

// Record a failed attempt and arm the backoff.  Caller
// holds the gate mutex.  Warns on the first failure of an
// episode only; retries that keep failing stay quiet.
void note_cgroup_failure_locked(CgroupGate& gate,
                               const std::string& base,
                               const char* what, int err) {
    ++gate.failures;
    gate.runs_since_failure = 0;
    gate.failed_base = base;
    long long backoff_s = 2LL << std::min(gate.failures - 1, 5);
    gate.next_retry = std::chrono::steady_clock::now() +
                      std::chrono::seconds(std::min(backoff_s, 60LL));
    if (!gate.warned) {
        gate.warned = true;
        warn_cgroup_unavailable(what, err);
    }
}

// Create this run's child cgroup; "" when unavailable (the
// run proceeds with /proc tracking either way).
std::string make_child_cgroup() {
    if (std::getenv("YTDLP_CPP_NO_CGROUP")) return "";
#ifdef __ANDROID__
    // Android never delegates a writable cgroup v2 subtree to an
    // app uid, so every Termux run would print the "containment
    // unavailable" warning once and fall back to /proc tracking.
    // Skip straight to that fallback, silently.
    return "";
#endif
    std::string base = cgroup_base();
    CgroupGate& gate = cgroup_gate();
    std::lock_guard<std::mutex> lock(gate.mutex);
    if (gate.failures > 0) {
        bool retry = base != gate.failed_base ||
                     gate.runs_since_failure >= 16 ||
                     std::chrono::steady_clock::now() >= gate.next_retry;
        if (!retry) {
            ++gate.runs_since_failure;
            return "";
        }
    }
    if (base.empty()) {
        note_cgroup_failure_locked(gate, base,
                                   "no cgroup v2 unified hierarchy", 0);
        return "";
    }
    int err = 0;
    for (int attempt = 0; attempt < 10; ++attempt) {
        std::string dir = base + "/ytdlp-" + make_child_token();
        if (::mkdir(dir.c_str(), 0700) == 0) {
            gate.failures = 0;
            gate.runs_since_failure = 0;
            gate.failed_base.clear();
            gate.warned = false;
            return dir;
        }
        err = errno;
        if (err != EEXIST) break;
    }
    // EACCES/EROFS: not delegated.  EMFILE/ENOSPC and friends
    // may be transient, hence the backoff rather than a
    // lifetime ban.
    note_cgroup_failure_locked(gate, base, "cannot create child cgroup",
                               err);
    return "";
}

// Exact path-component match for a cgroup leaf in
// /proc/<pid>/cgroup content: a plain substring search
// would also match a sibling leaf that merely has ours as
// a prefix (the token counter makes that possible).
bool cgroup_content_has_leaf(const std::string& content,
                             const std::string& leaf) {
    std::string needle = "/" + leaf;
    size_t pos = 0;
    while ((pos = content.find(needle, pos)) != std::string::npos) {
        size_t after = pos + needle.size();
        if (after == content.size() || content[after] == '\n' ||
            content[after] == '/')
            return true;
        pos = after;
    }
    return false;
}

// Kill every member listed in cgroup.procs, verifying each
// pid's starttime and cgroup membership between SIGSTOP and
// SIGKILL so a recycled pid is never signalled.  The
// fallback when cgroup.kill is missing (kernel < 5.14) or
// its write fails.
bool kill_cgroup_members(const std::string& dir) {
    std::string procs_path = dir + "/cgroup.procs";
    int pfd = ::open(procs_path.c_str(), O_RDONLY | O_CLOEXEC);
    if (pfd < 0) return false;
    std::string data;
    char buf[4096];
    ssize_t n;
    while ((n = ::read(pfd, buf, sizeof(buf))) > 0)
        data.append(buf, static_cast<size_t>(n));
    ::close(pfd);
    std::string leaf = dir.substr(dir.rfind('/') + 1);
    const char* p = data.c_str();
    while (*p) {
        char* end = nullptr;
        long pid = std::strtol(p, &end, 10);
        if (end == p) break;
        p = end;
        if (pid <= 1 || pid == ::getpid()) continue;
        auto target = static_cast<pid_t>(pid);
        unsigned long long start = process_start(target);
        if (start == 0) continue;  // already gone
        ::kill(target, SIGSTOP);
        // Re-verify identity and membership while stopped:
        // the pid may have been recycled between listing and
        // stopping, and a member may have moved itself out
        // (then it is the /proc scan's problem, not ours to
        // kill by cgroup membership it no longer has).
        bool still_member = false;
        std::string path = "/proc/" + std::to_string(target) + "/cgroup";
        int fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
        if (fd >= 0) {
            char cbuf[4096];
            ssize_t cn = ::read(fd, cbuf, sizeof(cbuf) - 1);
            ::close(fd);
            if (cn > 0)
                still_member = cgroup_content_has_leaf(
                    std::string(cbuf, static_cast<size_t>(cn)), leaf);
        }
        if (still_member && process_start(target) == start)
            ::kill(target, SIGKILL);
        else
            ::kill(target, SIGCONT);
    }
    return true;
}

// Kill everything in the cgroup and remove it.  Safe on an
// empty/missing cgroup and to call repeatedly.  Whatever
// happens here, kill_process_tree still runs its /proc scan
// afterwards, so a cgroup kill that fails outright degrades
// to the fallback instead of leaving the tree alive.
void kill_and_remove_cgroup(const std::string& dir, bool remove = true) {
    if (dir.empty()) return;
    struct stat st {};
    if (::stat(dir.c_str(), &st) != 0) return;  // already removed
    // cgroup.kill (kernel 5.14+) SIGKILLs every member.
    bool killed = false;
    std::string kill_path = dir + "/cgroup.kill";
    int fd = ::open(kill_path.c_str(), O_WRONLY | O_CLOEXEC);
    if (fd >= 0) {
        killed = ::write(fd, "1", 1) == 1;
        ::close(fd);
    }
    if (!killed) killed = kill_cgroup_members(dir);
    if (!killed) {
        static std::atomic<bool> warned{false};
        if (!warned.exchange(true))
            std::fprintf(stderr,
                         "WARNING: could not kill cgroup %s; "
                         "falling back to /proc process-tree "
                         "tracking\n",
                         dir.c_str());
    }
    // Removal needs the cgroup empty.  While the root is
    // still unreaped its zombie occupies the cgroup, so
    // removal is deferred to the post-reap teardown instead
    // of retrying here.  Members in uninterruptible sleep
    // die on their own schedule: retry briefly, then leave
    // the (emptying) directory rather than block.
    if (!remove) return;
    for (int i = 0; i < 20; ++i) {
        if (::rmdir(dir.c_str()) == 0 || errno == ENOENT) return;
        ::usleep(2000);
    }
}

// The child joined before exec, so a live child that is not
// in its cgroup means placement was refused (a populated
// parent cgroup with controllers enabled refuses moves into
// children) or the child moved itself out.  Either way this
// run falls back to /proc tracking; it is not failed.
// Returns false only on a definite placement failure.
// Repeated failures engage the backoff so a refusing slice
// does not cost a directory per run forever, but a single
// failure -- possibly one child escaping on purpose -- must
// not disable containment for every later run.
bool note_cgroup_placement(pid_t pid, const std::string& dir) {
    if (dir.empty()) return true;
    std::string path = "/proc/" + std::to_string(pid) + "/cgroup";
    int fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) return true;  // already exited: inconclusive
    char buf[4096];
    ssize_t n = ::read(fd, buf, sizeof(buf) - 1);
    ::close(fd);
    if (n <= 0) return true;
    std::string content(buf, static_cast<size_t>(n));
    std::string leaf = dir.substr(dir.rfind('/') + 1);
    CgroupGate& gate = cgroup_gate();
    std::lock_guard<std::mutex> lock(gate.mutex);
    if (cgroup_content_has_leaf(content, leaf)) {
        gate.placement_failures = 0;
        gate.warned = false;
        return true;
    }
    ++gate.placement_failures;
    if (!gate.warned) {
        gate.warned = true;
        warn_cgroup_unavailable(
            "child could not join its cgroup", 0);
    }
    if (gate.placement_failures >= 3) {
        std::string base = dir.substr(0, dir.rfind('/'));
        note_cgroup_failure_locked(gate, base,
                                   "child could not join its cgroup",
                                   0);
        gate.placement_failures = 0;
    }
    return false;
}
#else
std::string make_child_cgroup() { return ""; }
void kill_and_remove_cgroup(const std::string&, bool = true) {}
bool note_cgroup_placement(pid_t, const std::string&) { return true; }
#endif

// Kill root's whole tree: group kill (only while root is
// unreaped, so its pid/pgid cannot have been reused) plus
// every descendant / token-carrying daemon identified in
// /proc, stopped first so the set cannot grow during
// teardown.  Every target is a pid+starttime identity and
// is re-verified before SIGSTOP and again before SIGKILL,
// so a pid recycled between scans is never signalled.
// Safe to call after root was reaped (remaining
// grandchildren only, identified by snapshot/token) and
// more than once.  `snapshot`, when given, is refreshed
// while root is unreaped and consulted after the reap.
void kill_process_tree(pid_t root, unsigned long long root_start,
                       const std::string& token, bool root_reaped,
                       const std::string& cgroup_dir = "",
                       TreeSnapshot* snapshot = nullptr) {
    // Record identities before the cgroup kill: members it
    // kills are gone either way, but if it fails the scan
    // below still has the snapshot to match against.  The
    // same scan seeds the first teardown attempt.
    auto procs = scan_processes();
    if (snapshot && !root_reaped)
        capture_snapshot(root, root_start, token, procs, *snapshot);
    // Cgroup first: it catches members no /proc scan can see
    // (env-scrubbed, setsid, double-forked).  Members it
    // kills may reparent further generations to us, which
    // the scan loop below then reaps.  If the cgroup kill
    // fails, the scan is the fallback.  Directory removal
    // waits until the root is reaped (its zombie occupies
    // the cgroup until then).
    kill_and_remove_cgroup(cgroup_dir, root_reaped);
    auto known = [&] {
        ProcIdentity out;
        if (snapshot) {
            std::lock_guard<std::mutex> lock(snapshot->mutex);
            out = snapshot->members;
        }
        return out;
    };
    auto verified = [](pid_t pid, unsigned long long start) {
        // Unknown starttime (no /proc): the fresh scan that
        // produced the target is the only evidence there is.
        return start == 0 || process_start(pid) == start;
    };
    for (int attempt = 0; attempt < 3; ++attempt) {
        if (attempt > 0) {
            procs = scan_processes();
            if (snapshot && !root_reaped)
                capture_snapshot(root, root_start, token, procs,
                                 *snapshot);
        }
        ProcIdentity targets = tree_targets(
            root, root_start, token, procs, known(),
            /*allow_token_scan=*/true, /*root_unreaped=*/!root_reaped);
        if (targets.empty()) {
            if (root_reaped) return;
            auto root_it = procs.find(root);
            // Root already a zombie and nothing else in its
            // tree: no group kill needed, and the post-reap
            // pass catches anything reparented meanwhile.
            if (root_it != procs.end() && root_it->second.state == 'Z')
                return;
            if (root_it == procs.end() && attempt > 0) return;
        }
        for (const auto& [pid, start] : targets)
            if (verified(pid, start)) ::kill(pid, SIGSTOP);
        if (!root_reaped) {
            if (::kill(-root, SIGSTOP) != 0) ::kill(root, SIGSTOP);
        }
        // Rescan while everything is stopped: the set is now
        // stable.  Confirm identities, not just pids: a
        // target whose pid was recycled between the scans
        // has a different starttime and drops out, while a
        // target that merely reparented or setsid in the
        // meantime (same pid+starttime) stays condemned.
        procs = scan_processes();
        ProcIdentity confirmed = tree_targets(
            root, root_start, token, procs, known(),
            /*allow_token_scan=*/true, /*root_unreaped=*/!root_reaped);
        for (const auto& [pid, start] : targets) {
            auto it = procs.find(pid);
            if (it != procs.end() &&
                (start == 0 || it->second.start == start))
                confirmed[pid] = start;
        }
        // Anything stopped above that did not confirm (it
        // died and its pid was recycled in between) is
        // resumed, never left stopped and never killed.
        for (const auto& [pid, start] : targets)
            if (!confirmed.count(pid)) ::kill(pid, SIGCONT);
        for (const auto& [pid, start] : confirmed) {
            if (verified(pid, start))
                ::kill(pid, SIGKILL);
            else
                ::kill(pid, SIGCONT);
        }
        if (!root_reaped) {
            if (::kill(-root, SIGKILL) != 0) ::kill(root, SIGKILL);
        }
        if (confirmed.empty()) return;
        // Reap the ones that are (now) our children so killed
        // daemons do not linger as zombies; bounded, since a
        // process in uninterruptible sleep dies on its own
        // schedule.  Only specific pids are waited on, never
        // waitpid(-1), so another run's child cannot be stolen.
        for (int i = 0; i < 40; ++i) {
            bool pending = false;
            for (const auto& [pid, start] : confirmed) {
                (void)start;
                int status = 0;
                pid_t w = ::waitpid(pid, &status, WNOHANG);
                if (w == 0) pending = true;
            }
            if (!pending) break;
            ::usleep(5000);
        }
        // A descendant killed above may have reparented a
        // further generation to us; loop to catch it.
        ::usleep(10000);
    }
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
        // The tree token is ours to stamp (callers append it);
        // never inherit a parent run's or accept an override.
        if (key == kChildTokenEnv) continue;
        if (opts.env_extra.count(key) != 0) continue;
        if (key == "PATH" && eq != std::string::npos)
            path_env = entry.substr(eq + 1);
        env_strings.push_back(std::move(entry));
    }
    for (const auto& kv : opts.env_extra) {
        if (kv.first == kChildTokenEnv) continue;
        if (kv.first == "PATH") path_env = kv.second;
        env_strings.push_back(kv.first + "=" + kv.second);
    }
    if (path_env.empty()) {
        // execvp default-ish -- except on Termux, where /usr/bin and
        // /bin do not exist and every tool (ffmpeg, curl) lives in
        // $PREFIX/bin; with PATH unset they would never be found.
        if (const char* prefix = std::getenv("PREFIX"); prefix && *prefix)
            path_env = std::string(prefix) + "/bin:/system/bin";
        else
            path_env = "/usr/bin:/bin";
    }
    return env_strings;
}

// Child side, pre-exec: move ourselves into the run's
// cgroup (async-signal-safe only).  Failure is ignored: the
// /proc tracking remains as fallback.  This must happen
// before exec so no descendant can be forked outside it.
void child_join_cgroup(const char* procs_path) {
    if (!procs_path || !*procs_path) return;
    int fd = ::open(procs_path, O_WRONLY | O_CLOEXEC);
    if (fd < 0) return;
    char buf[24];
    int len = 0;
    long pid = static_cast<long>(::getpid());
    char rev[24];
    int rlen = 0;
    while (pid > 0) {
        rev[rlen++] = static_cast<char>('0' + pid % 10);
        pid /= 10;
    }
    while (rlen > 0) buf[len++] = rev[--rlen];
    ssize_t ignored = ::write(fd, buf, static_cast<size_t>(len));
    (void)ignored;
    ::close(fd);
}

ProcessResult run_process_posix(const std::vector<std::string>& cmd, const ProcessOptions& opts) {
    InterruptGuard interrupt_guard;
    ProcessResult result;
    if (cmd.empty() || cmd[0].empty()) {
        result.returncode = -1;
        return result;
    }
    const auto deadline =
        opts.timeout.count() > 0
            ? std::chrono::steady_clock::now() + opts.timeout
            : std::chrono::steady_clock::time_point::max();

    // ---- Build argv/envp before fork (no allocation in the child).
    std::vector<const char*> argv;
    argv.reserve(cmd.size() + 1);
    for (const auto& a : cmd) argv.push_back(a.c_str());
    argv.push_back(nullptr);

    std::string path_env;
    std::vector<std::string> env_strings = build_merged_env(opts, path_env);
    const std::string child_token = make_child_token();
    // Token first: the environ scan reads a bounded prefix,
    // and a huge inherited environment must not push the
    // token past it.
    env_strings.insert(env_strings.begin(),
                       std::string(kChildTokenEnv) + "=" + child_token);
    std::vector<const char*> envp;
    envp.reserve(env_strings.size() + 1);
    for (const auto& s : env_strings) envp.push_back(s.c_str());
    envp.push_back(nullptr);
    const std::string exe = resolve_executable(cmd[0], path_env);
    const char* cwd = opts.cwd.empty() ? nullptr : opts.cwd.c_str();
    const std::string cgroup_dir = make_child_cgroup();
    const std::string cgroup_procs =
        cgroup_dir.empty() ? "" : cgroup_dir + "/cgroup.procs";

    // Signal state prepared pre-fork for the child.
    sigset_t unblock;
    sigemptyset(&unblock);
    sigaddset(&unblock, SIGPIPE);
    for (int sig : kInterruptSignals) sigaddset(&unblock, sig);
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
    const bool merge_stderr = opts.merge_stderr && opts.capture_stdout;
    if ((opts.capture_stdout && !make_pipe(out_pipe)) ||
        (opts.capture_stderr && !merge_stderr && !make_pipe(err_pipe)) ||
        (opts.stdin_data && !make_pipe(in_pipe)) || !make_pipe(exec_pipe)) {
        close_all_pipes();
        kill_and_remove_cgroup(cgroup_dir);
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
                kill_and_remove_cgroup(cgroup_dir);
                result.returncode = -1;
                return result;
            }
            ::close(*fd);
            *fd = moved;
        }
    }

    // Parent must not die on SIGPIPE when the child exits
    // early (refcounted: concurrent runs share the ignore).
    SigpipeGuard sigpipe_guard;
    auto restore_sigpipe = []() {};

    pid_t pid;
    {
        auto fork_lock = lock_registry_for_fork();
        pid = fork();
        if (pid > 0) register_child_locked(pid);
    }
    if (pid < 0) {
        close_all_pipes();
        kill_and_remove_cgroup(cgroup_dir);
        restore_sigpipe();
        result.returncode = -1;
        return result;
    }
    if (pid == 0) {
        // ---- Child: async-signal-safe calls only, no allocation.
        int exec_fd = exec_pipe[1];
        // Restore default dispositions the parent/runtime may have
        // changed (Python Popen restore_signals=True).  The
        // interrupt signals we took over go back to SIG_DFL so
        // a forwarded Ctrl-C kills the child instead of being
        // swallowed by our handler in this copy; ones the
        // caller ignores stay ignored.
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
        for (int i = 0; i < 3; ++i)
            if (interrupt_guard.took_over[i])
                ::sigaction(kInterruptSignals[i], &dfl, nullptr);
        ::sigprocmask(SIG_UNBLOCK, &unblock, nullptr);
        // Always its own session/process group: kill(-pid)
        // reaches grandchildren on watchdog / timeout /
        // output-limit / Ctrl-C, and no grandchild is left in
        // the terminal's foreground group to be orphaned (or
        // to keep writing) when this process exits.  Terminal
        // SIGINT is forwarded by interrupt_handler instead.
        // setsid is async-signal-safe; failure (already a group
        // leader, e.g. our pid recycled a dead leader's pgid)
        // must fail the spawn: continuing would leave us in the
        // parent's process group, and the parent's kill(-pid)
        // teardown would then signal that whole group.
        if (::setsid() < 0) child_fail(exec_fd, errno + 3000);
#if defined(__CYGWIN__) || defined(__MSYS__)
        // Restrictive umask (0777) makes execve of a script
        // fail ENOENT there; set a sane one in the child
        // only, never process-globally in the parent.
        ::umask(0077);
#endif
        child_join_cgroup(cgroup_procs.c_str());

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
        if (merge_stderr) {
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
        if (cwd != nullptr && ::chdir(cwd) != 0) child_fail(exec_fd, errno + 1000);
        close_fds_except(exec_fd);
        ::execve(exe.c_str(), const_cast<char* const*>(argv.data()),
                 const_cast<char* const*>(envp.data()));
        child_fail(exec_fd, errno + 2000);
    }

    // ---- Parent.
    close_fd(exec_pipe[1]);
    const unsigned long long root_start = process_start(pid);
    {
        // Exec error (or EOF when exec succeeded). Reassemble a
        // possibly partial / EINTR-interrupted read, but never
        // block here past the timeout or a Ctrl-C: a child
        // stopped before exec must not wedge the caller.
        int flags = ::fcntl(exec_pipe[0], F_GETFL, 0);
        if (flags >= 0) ::fcntl(exec_pipe[0], F_SETFL, flags | O_NONBLOCK);
        int exec_errno = 0;
        size_t got = 0;
        bool aborted = false;
        while (got < sizeof(exec_errno)) {
            struct pollfd pfd {exec_pipe[0], POLLIN, 0};
            int r = ::poll(&pfd, 1, 10);
            if (r < 0 && errno != EINTR) break;
            if (r > 0) {
                ssize_t n = ::read(
                    exec_pipe[0],
                    reinterpret_cast<char*>(&exec_errno) + got,
                    sizeof(exec_errno) - got);
                if (n > 0) {
                    got += static_cast<size_t>(n);
                    continue;
                }
                if (n == 0) break;  // EOF: exec succeeded
                if (errno != EINTR && errno != EAGAIN &&
                    errno != EWOULDBLOCK)
                    break;
            }
            if (g_interrupt_signal ||
                std::chrono::steady_clock::now() >= deadline) {
                aborted = true;
                break;
            }
        }
        close_fd(exec_pipe[0]);
        if (aborted) {
            result.timed_out =
                !g_interrupt_signal &&
                std::chrono::steady_clock::now() >= deadline;
            kill_process_tree(pid, root_start, child_token, false,
                              cgroup_dir);
            unregister_group(pid);
            int status = 0;
            reap(pid, status);
            kill_and_remove_cgroup(cgroup_dir);
            close_all_pipes();
            restore_sigpipe();
            unregister_child(pid);
            result.returncode = -1;
            return result;
        }
        if (got > 0) {
            result.spawn_errno = exec_errno;
            unregister_group(pid);
            int status = 0;
            reap(pid, status);
            kill_and_remove_cgroup(cgroup_dir);
            close_all_pipes();
            restore_sigpipe();
            unregister_child(pid);
            result.returncode = -1;
            return result;
        }
    }
    // Placement failure does not fail the run: teardown
    // falls back to the /proc snapshot/token scan, and the
    // (empty) cgroup directory is still cleaned up there.
    (void)note_cgroup_placement(pid, cgroup_dir);
    close_fd(out_pipe[1]);
    close_fd(err_pipe[1]);
    close_fd(in_pipe[0]);

    const std::string stdin_left = opts.stdin_data.value_or("");
    size_t stdin_off = 0;
    int out_fd = opts.capture_stdout ? out_pipe[0] : -1;
    int err_fd = (opts.capture_stderr && !merge_stderr) ? err_pipe[0] : -1;
    int in_fd = opts.stdin_data ? in_pipe[1] : -1;
    // Non-blocking pipe ends: drain everything available each
    // round instead of one 8 KiB read per poll, so a fast writer
    // cannot keep the loop (and the watchdog check) behind; the
    // stdin end likewise, so a child that stops reading stdin
    // cannot block us in write() past the timeout / Ctrl-C.
    for (int fd : {out_fd, err_fd, in_fd}) {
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
    // Last capture data seen; after the child exits the drain
    // grace ends 100 ms after the pipes go quiet (buffered
    // output arrives at once), so a grandchild holding the
    // pipes -- and still writing to the output file -- is
    // killed promptly instead of after the full grace.
    std::optional<std::chrono::steady_clock::time_point> last_output;
    std::optional<std::chrono::steady_clock::time_point>
        interrupt_deadline;
    auto last_watchdog_check =
        std::chrono::steady_clock::time_point{};
    // Identities of the tree recorded while the child is
    // unreaped, so post-reap teardown can tell a leftover
    // daemon from a recycled pid.  Refreshed about once a
    // second during the run (a daemon that setsids and
    // scrubs its token between refreshes and the child's
    // exit can still slip the /proc fallback; the cgroup
    // has no such window) and once more the moment the
    // child's exit is seen, before it is reaped.
    TreeSnapshot snapshot;
    auto last_snapshot = std::chrono::steady_clock::now();
    auto kill_tree = [&]() {
        if (tree_killed) return;
        tree_killed = true;
        kill_process_tree(pid, root_start, child_token, reaped,
                          cgroup_dir, &snapshot);
    };
    // Detect the exit without reaping: the zombie pins the
    // pid/session id while the snapshot is taken and, later,
    // while teardown runs.  The reap itself happens after
    // teardown below.  Called before the timeout/watchdog
    // checks so a child that exited in time is not reported
    // as timed out when this loop was scheduled late.
    auto poll_child_done = [&]() {
        if (child_done) return;
        int exited = child_exited(pid);
        if (exited > 0) {
            child_done = true;
            capture_snapshot(pid, root_start, child_token, snapshot);
        } else if (exited < 0) {
            // No WNOWAIT here: fall back to reaping at once
            // and rely on the snapshot taken during the run
            // plus the token.
            pid_t w;
            do {
                w = ::waitpid(pid, &status, WNOHANG);
            } while (w < 0 && errno == EINTR);
            if (w == pid) {
                child_done = true;
                reaped = true;
            } else if (w < 0) {
                child_done = true;  // ECHILD
                reaped = true;
            }
            if (reaped) {
                // No WNOWAIT (MSYS2): the reap already
                // happened, so kill the group right now --
                // the post-reap teardown below cannot (scan
                // is Linux-only and targets come back empty
                // there, leaving grandchildren 10/10 alive).
                // Unregister first so a recycled pgid is
                // never forwarded a signal.
                unregister_group(pid);
                ::kill(-pid, SIGKILL);
            }
        } else if (std::chrono::steady_clock::now() - last_snapshot >=
                   std::chrono::seconds(1)) {
            last_snapshot = std::chrono::steady_clock::now();
            capture_snapshot(pid, root_start, child_token, snapshot);
        }
        if (child_done && !drain_deadline) {
            drain_deadline = std::chrono::steady_clock::now() +
                             std::chrono::seconds(1);
            // Idle grace measured from the child's exit;
            // pipe-buffered output read after this extends it.
            last_output = std::chrono::steady_clock::now();
        }
    };
    while (out_fd >= 0 || err_fd >= 0 || in_fd >= 0 || !child_done) {
        // 10 ms cadence: watchdog, timeout and the interrupt
        // grace period are all checked below.
        int timeout_ms = 10;
        if (drain_deadline) {
            auto now = std::chrono::steady_clock::now();
            auto effective = *drain_deadline;
            if (last_output)
                effective = std::min(
                    effective,
                    *last_output + std::chrono::milliseconds(100));
            if (now >= effective) break;
            long long left = std::chrono::duration_cast<
                                 std::chrono::milliseconds>(
                                 effective - now)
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
        // Drain until EAGAIN/EOF, bounded per round so a child
        // flooding the pipe cannot starve the watchdog /
        // timeout / interrupt checks.  Returns false when the
        // fd hit EOF/error and was closed.  is_stdout selects
        // the cap and the output-limit kill; stderr excess is
        // only discarded.
        auto drain = [&](int fd, std::string& sink, size_t cap,
                         bool is_stdout) {
            char buf[65536];
            size_t budget = 4u << 20;
            while (true) {
                ssize_t k = ::read(fd, buf, sizeof(buf));
                if (k > 0) {
                    last_output = std::chrono::steady_clock::now();
                    budget -= std::min(budget, static_cast<size_t>(k));
                    size_t take = static_cast<size_t>(k);
                    // cap is literal, 0 included: room is 0
                    // and the first byte already exceeds it.
                    size_t room =
                        sink.size() < cap ? cap - sink.size() : 0;
                    if (take > room) {
                        take = room;  // drain + discard excess
                        if (is_stdout) {
                            result.output_limit_exceeded = true;
                            if (opts.kill_on_output_limit)
                                kill_tree();
                        } else {
                            result.stderr_limit_exceeded = true;
                        }
                    }
                    sink.append(buf, take);
                    if (static_cast<size_t>(k) < sizeof(buf) ||
                        budget == 0)
                        return true;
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
                    // Bounded chunk on a non-blocking fd: a child
                    // that filled the pipe and stopped reading
                    // yields EAGAIN, never an unbounded block.
                    size_t chunk = std::min<size_t>(
                        stdin_left.size() - stdin_off, 65536);
                    ssize_t k = ::write(in_fd,
                                        stdin_left.data() + stdin_off,
                                        chunk);
                    if (k > 0) {
                        stdin_off += static_cast<size_t>(k);
                    } else if (k < 0 && errno != EINTR &&
                               errno != EAGAIN && errno != EWOULDBLOCK) {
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
        poll_child_done();
        {
            auto now = std::chrono::steady_clock::now();
            if (!child_done && !result.timed_out && now >= deadline) {
                result.timed_out = true;
                kill_tree();
            }
            // Ctrl-C & friends were already forwarded to the
            // child's group by the handler; give the tree a
            // short grace period to clean up, then SIGKILL it.
            // InterruptGuard re-raises the signal here once the
            // last child is done.
            if (g_interrupt_signal && !interrupt_deadline)
                interrupt_deadline = now + std::chrono::seconds(2);
            if (interrupt_deadline && now >= *interrupt_deadline)
                kill_tree();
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
        if (r == 0 && child_done && out_fd < 0 && err_fd < 0 && in_fd < 0) break;
    }
    // Any fds still open here (poll error path) must not leak.
    if (out_fd >= 0) ::close(out_fd);
    if (err_fd >= 0) ::close(err_fd);
    if (in_fd >= 0) ::close(in_fd);
    // Whatever the exit path -- normal, watchdog, timeout,
    // Ctrl-C -- no grandchild outlives the run still writing
    // to the output or holding the pipes.  Teardown runs
    // before the reap while the zombie still pins the
    // pid/session id (also covers the poll-error path with
    // the child still alive: never block in reap() on a
    // child nobody is watching any more), then once more
    // after it for any generation reparented to us by the
    // first pass, identified by snapshot/token only.
    // (Already-killed trees scan clean and return at once.)
    if (!reaped)
        kill_process_tree(pid, root_start, child_token, false,
                          cgroup_dir, &snapshot);
    unregister_group(pid);
    if (!reaped) reaped = reap(pid, status);
    kill_process_tree(pid, root_start, child_token, true,
                      cgroup_dir, &snapshot);
    unregister_child(pid);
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
    HANDLE job = nullptr;
    HANDLE stdin_write = nullptr;
    std::unique_ptr<ConsoleGuard> console_guard;
#else
    pid_t pid = -1;
    int stdin_fd = -1;
    unsigned long long root_start = 0;
    std::string child_token;
    std::string cgroup_dir;
    std::unique_ptr<InterruptGuard> interrupt_guard;
    TreeSnapshot snapshot;
#endif
    int exit_code = -1;
    // Touched by the watchdog thread as well as the caller,
    // hence atomic.  `waited` doubles as "root reaped" on
    // POSIX: it is set before the reap in wait(), and every
    // kill path checks it first, so nothing ever signals a
    // pid that may already have been recycled.
    std::atomic<bool> waited{false};
    std::atomic<bool> write_broken{false};
    std::atomic<bool> stdin_open{true};
    std::atomic<bool> root_exited{false};
    // waitid(WNOWAIT) unsupported (MSYS2): the probe reaps
    // with waitpid(WNOHANG) instead and stashes the status
    // for wait().  Guarded by probe_mutex.
    std::mutex probe_mutex;
    bool probe_reaped = false;
    int probe_status = 0;
    std::atomic<bool> timed_out{false};
    std::atomic<bool> watchdog_killed{false};
    std::atomic<bool> limit_killed{false};
    std::atomic<bool> tree_killed{false};
    // Total/idle deadlines and the watchdog predicate,
    // enforced by the watchdog thread and re-checked from
    // write_stdin()/wait() so a failed thread start still
    // leaves the old call-site enforcement in place.
    std::chrono::steady_clock::time_point deadline =
        std::chrono::steady_clock::time_point::max();
    std::chrono::milliseconds idle_timeout{0};
    std::function<bool()> watchdog;
    std::atomic<long long> last_progress_ns{0};
    std::mutex limit_mutex;  // serializes predicate + kill
    std::chrono::steady_clock::time_point last_watchdog_check{};
    std::mutex stdin_mutex;  // handle/fd close vs cancel
    std::thread watchdog_thread;
    std::mutex stop_mutex;
    std::condition_variable stop_cv;
    bool stop_watchdog = false;  // under stop_mutex
    // Watchdog thread only: first interrupt sighting, for
    // the kill-after-grace path when the caller is idle.
    std::optional<std::chrono::steady_clock::time_point>
        interrupt_seen;
};

namespace {

long long steady_ns(std::chrono::steady_clock::time_point t) {
    return std::chrono::duration_cast<std::chrono::nanoseconds>(
               t.time_since_epoch())
        .count();
}

}  // namespace

// Kill the tree once.  Never signals after wait() has
// reaped the root (POSIX pid recycling); on Windows the
// process/job handles pin the identity, but the same guard
// keeps a late call from terminating a job wait() already
// closed.
void StreamingChild::kill_tree_now(Impl& impl) {
    if (impl.waited.load()) return;
    if (impl.tree_killed.exchange(true)) return;
#if defined(_WIN32)
    if (!impl.job || !TerminateJobObject(impl.job, 1))
        if (impl.process) TerminateProcess(impl.process, 1);
    // Unblock a WriteFile stuck on a full pipe: killing the
    // reader usually breaks it, cancelling covers a
    // grandchild holding the read end when there is no job.
    std::lock_guard<std::mutex> lock(impl.stdin_mutex);
    if (impl.stdin_write) CancelIoEx(impl.stdin_write, nullptr);
#else
    // The probe may already have reaped the root (no
    // WNOWAIT): then the pid can be recycled and the group
    // kill must not run -- snapshot/token identification
    // only, as in wait()'s post-reap pass.
    bool root_reaped = false;
    {
        std::lock_guard<std::mutex> lock(impl.probe_mutex);
        root_reaped = impl.probe_reaped;
    }
    kill_process_tree(impl.pid, impl.root_start, impl.child_token,
                      root_reaped, impl.cgroup_dir, &impl.snapshot);
#endif
}

// Has the direct child exited (without reaping it on
// POSIX)?  Recorded so a deadline that passes after a
// clean exit is not reported as a timeout, and so the
// watchdog can tear down leftover grandchildren promptly.
bool StreamingChild::probe_root_exited(Impl& impl) {
    if (impl.root_exited.load()) return true;
    bool exited = false;
#if defined(_WIN32)
    exited = impl.process &&
             WaitForSingleObject(impl.process, 0) == WAIT_OBJECT_0;
#else
    if (impl.pid > 0) {
        std::lock_guard<std::mutex> lock(impl.probe_mutex);
        if (impl.root_exited.load()) return true;
        int probe = child_exited(impl.pid);
        if (probe > 0) {
            exited = true;
        } else if (probe < 0) {
            // No WNOWAIT: reap as soon as it exits (snapshot
            // first, while the zombie still pins the pid)
            // and stash the status for wait().  A /proc
            // state read proved unreliable on MSYS2.
            capture_snapshot(impl.pid, impl.root_start,
                             impl.child_token, impl.snapshot);
            int status = 0;
            pid_t w;
            do {
                w = ::waitpid(impl.pid, &status, WNOHANG);
            } while (w < 0 && errno == EINTR);
            if (w == impl.pid) {
                impl.probe_reaped = true;
                impl.probe_status = status;
                exited = true;
                // Reap just happened: unregister the
                // forwarding slot before the pgid can be
                // recycled, and kill the group now while
                // it is still this run's group (members
                // keep the pgid alive; an empty group is
                // ESRCH). Waiting for wait()'s post-reap
                // pass left grandchildren alive whenever
                // the scan could not identify them.
                unregister_group(impl.pid);
                ::kill(-impl.pid, SIGKILL);
            } else if (w < 0 && errno == ECHILD) {
                // Already reaped elsewhere: root is gone,
                // same immediate group teardown.
                exited = true;
                unregister_group(impl.pid);
                ::kill(-impl.pid, SIGKILL);
            }
        }
    }
#endif
    if (exited) impl.root_exited.store(true);
    return exited;
}

// True when the total deadline, the idle deadline or the
// watchdog fired and the tree was killed (once).  Shared by
// the watchdog thread, write_stdin() and wait().
bool StreamingChild::enforce_limits(Impl& impl) {
    if (impl.limit_killed.load()) return true;
    if (impl.waited.load()) return false;
    std::lock_guard<std::mutex> lock(impl.limit_mutex);
    if (impl.limit_killed.load() || impl.waited.load()) return false;
    if (probe_root_exited(impl)) return false;
    auto now = std::chrono::steady_clock::now();
    bool fire = false;
    // Re-probe at the deadline: a child that exited between
    // the first probe and now (slow spawn/exec on MSYS2 can
    // straddle a short deadline) is a clean exit, not a
    // timeout.
    if (now >= impl.deadline && probe_root_exited(impl))
        return false;
    if (now >= impl.deadline) {
        impl.timed_out.store(true);
        fire = true;
    } else if (impl.idle_timeout.count() > 0 &&
               impl.stdin_open.load() &&
               steady_ns(now) - impl.last_progress_ns.load() >=
                   std::chrono::duration_cast<
                       std::chrono::nanoseconds>(impl.idle_timeout)
                       .count()) {
        impl.timed_out.store(true);
        fire = true;
    } else if (impl.watchdog &&
               now - impl.last_watchdog_check >=
                   std::chrono::milliseconds(10)) {
        impl.last_watchdog_check = now;
        bool stop = false;
        try {
            stop = impl.watchdog();
        } catch (...) {
            stop = false;
        }
        if (stop) {
            impl.watchdog_killed.store(true);
            fire = true;
        }
    }
    if (!fire) return false;
    impl.limit_killed.store(true);
    kill_tree_now(impl);
    return true;
}

bool StreamingChild::check_limits() { return enforce_limits(*impl_); }

// Background enforcement: total/idle deadlines and the
// watchdog fire even when the caller neither writes nor
// waits, a blocked write is cut off by the resulting tree
// kill, leftover grandchildren are torn down as soon as
// the root exits, and an interrupt gets its kill after the
// usual grace period even if the caller is idle.  The
// thread holds only the Impl pointer; wait()/destructor
// stop and join it before the Impl can go away, and a move
// transfers the Impl without moving it.
void StreamingChild::watchdog_loop(Impl* impl) {
    auto last_snapshot = std::chrono::steady_clock::now();
    while (true) {
        {
            std::unique_lock<std::mutex> lock(impl->stop_mutex);
            // 10 ms with a watchdog predicate to poll, else
            // 25 ms: root-exit and deadline latency stay
            // well under anything a caller can observe,
            // at negligible wakeup cost.
            impl->stop_cv.wait_for(
                lock,
                impl->watchdog ? std::chrono::milliseconds(10)
                               : std::chrono::milliseconds(25),
                [&] { return impl->stop_watchdog; });
            if (impl->stop_watchdog) return;
        }
        if (impl->waited.load()) return;
        if (enforce_limits(*impl)) return;  // tree killed
        if (probe_root_exited(*impl)) {
            // Root is gone but unreaped: its pid still pins
            // the session, so leftover grandchildren can be
            // identified and killed now instead of whenever
            // the caller gets around to wait().
            kill_tree_now(*impl);
            return;
        }
        auto now = std::chrono::steady_clock::now();
#if defined(_WIN32)
        bool interrupted = g_console_signal.load() != 0;
#else
        bool interrupted = g_interrupt_signal != 0;
        if (!interrupted &&
            now - last_snapshot >= std::chrono::seconds(1)) {
            last_snapshot = now;
            capture_snapshot(impl->pid, impl->root_start,
                             impl->child_token, impl->snapshot);
        }
#endif
        if (interrupted) {
            if (!impl->interrupt_seen) impl->interrupt_seen = now;
            if (now - *impl->interrupt_seen >= std::chrono::seconds(2)) {
                kill_tree_now(*impl);
                return;
            }
        }
    }
}

void StreamingChild::start_watchdog() {
    impl_->last_progress_ns.store(
        steady_ns(std::chrono::steady_clock::now()));
    try {
        impl_->watchdog_thread =
            std::thread(&StreamingChild::watchdog_loop, impl_.get());
    } catch (...) {
        // No thread: write_stdin()/wait() still enforce the
        // limits at their call sites, as before.
    }
}

void StreamingChild::stop_watchdog() {
    if (!impl_) return;
    {
        std::lock_guard<std::mutex> lock(impl_->stop_mutex);
        impl_->stop_watchdog = true;
    }
    impl_->stop_cv.notify_all();
    if (impl_->watchdog_thread.joinable())
        impl_->watchdog_thread.join();
}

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

bool StreamingChild::timed_out() const {
    return impl_ && impl_->timed_out.load();
}
bool StreamingChild::watchdog_killed() const {
    return impl_ && impl_->watchdog_killed.load();
}

bool StreamingChild::write_stdin(const char* data, size_t size) {
    // After wait() the root is reaped and its pid may have
    // been recycled: never check limits (which kills) or
    // write again.
    if (!impl_ || impl_->waited.load() || impl_->write_broken.load())
        return false;
    if (!impl_->stdin_open.load()) return false;
    if (check_limits() || impl_->root_exited.load()) {
        impl_->write_broken.store(true);
        return false;
    }
#if defined(_WIN32)
    size_t off = 0;
    while (off < size) {
        if (check_limits()) {
            impl_->write_broken.store(true);
            return false;
        }
        HANDLE handle;
        {
            std::lock_guard<std::mutex> lock(impl_->stdin_mutex);
            handle = impl_->stdin_write;
        }
        if (!handle) return false;
        DWORD wrote = 0;
        // Bounded chunks: one WriteFile has no deadline of
        // its own, so the watchdog thread bounds a stuck
        // chunk by terminating the job and cancelling the
        // write (see kill_tree_now).
        DWORD chunk = static_cast<DWORD>(
            std::min<size_t>(size - off, 65536));
        if (!WriteFile(handle, data + off, chunk, &wrote, nullptr) ||
            wrote == 0) {
            impl_->write_broken.store(true);
            return false;
        }
        off += wrote;
        impl_->last_progress_ns.store(
            steady_ns(std::chrono::steady_clock::now()));
    }
    return true;
#else
    if (impl_->stdin_fd < 0) return false;
    while (size > 0) {
        if (check_limits() || impl_->root_exited.load()) {
            impl_->write_broken.store(true);
            return false;
        }
        if (g_interrupt_signal) {
            // Ctrl-C was forwarded to the child's group; a
            // child that ignores it and stopped reading stdin
            // must not keep us blocked in write() forever.
            kill_tree_now(*impl_);
            impl_->write_broken.store(true);
            return false;
        }
        ssize_t w = ::write(impl_->stdin_fd, data,
                            std::min<size_t>(size, 65536));
        if (w > 0) {
            data += w;
            size -= static_cast<size_t>(w);
            impl_->last_progress_ns.store(
                steady_ns(std::chrono::steady_clock::now()));
            continue;
        }
        if (w < 0 && errno == EINTR) continue;
        if (w < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
            struct pollfd pfd {impl_->stdin_fd, POLLOUT, 0};
            int r = ::poll(&pfd, 1, 100);
            if (r < 0 && errno != EINTR) break;
            continue;
        }
        break;  // EPIPE etc.: child is gone
    }
    if (size > 0) {
        impl_->write_broken.store(true);
        return false;
    }
    return true;
#endif
}

void StreamingChild::close_stdin() {
    if (!impl_) return;
    // Idle limit stops applying once stdin is closed: the
    // child may legitimately spend a while finishing.
    impl_->stdin_open.store(false);
#if defined(_WIN32)
    std::lock_guard<std::mutex> lock(impl_->stdin_mutex);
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
    if (impl_->waited.load()) return impl_->exit_code;
    close_stdin();
    // The wait loop below enforces the limits itself from
    // here; stopping the thread first also means no kill
    // can race the reap.
    stop_watchdog();
    impl_->waited.store(true);
#if defined(_WIN32)
    if (impl_->process) {
        std::optional<std::chrono::steady_clock::time_point>
            interrupt_deadline;
        while (WaitForSingleObject(impl_->process, 10) ==
               WAIT_TIMEOUT) {
            auto now = std::chrono::steady_clock::now();
            // waited is set, so enforce_limits would refuse;
            // check the deadline/watchdog directly.  The
            // root is still pinned by its handle here.
            if (!impl_->limit_killed.load() &&
                !impl_->root_exited.load()) {
                bool fire = now >= impl_->deadline;
                if (fire) impl_->timed_out.store(true);
                if (!fire && impl_->watchdog &&
                    now - impl_->last_watchdog_check >=
                        std::chrono::milliseconds(10)) {
                    impl_->last_watchdog_check = now;
                    bool stop = false;
                    try {
                        stop = impl_->watchdog();
                    } catch (...) {
                        stop = false;
                    }
                    if (stop) {
                        impl_->watchdog_killed.store(true);
                        fire = true;
                    }
                }
                if (fire) {
                    impl_->limit_killed.store(true);
                    if (!impl_->job ||
                        !TerminateJobObject(impl_->job, 1))
                        TerminateProcess(impl_->process, 1);
                }
            }
            if (g_console_signal.load() && !interrupt_deadline)
                interrupt_deadline = now + std::chrono::seconds(2);
            if (interrupt_deadline && now >= *interrupt_deadline) {
                if (!impl_->job ||
                    !TerminateJobObject(impl_->job, 1))
                    TerminateProcess(impl_->process, 1);
                break;
            }
        }
        WaitForSingleObject(impl_->process, INFINITE);
        impl_->root_exited.store(true);
        DWORD code = 0;
        impl_->exit_code = GetExitCodeProcess(impl_->process, &code)
                               ? static_cast<int>(code)
                               : -1;
    }
    // No grandchild outlives the stream still writing.
    if (impl_->job) {
        TerminateJobObject(impl_->job, 1);
        CloseHandle(impl_->job);
        impl_->job = nullptr;
    }
    if (impl_->console_guard) impl_->console_guard->release();
#else
    int status = 0;
    bool reaped = false;
    {
        std::lock_guard<std::mutex> lock(impl_->probe_mutex);
        if (impl_->probe_reaped) {
            reaped = true;
            status = impl_->probe_status;
        }
    }
    // Teardown runs even when the probe already reaped the
    // root (MSYS2): skipping it here left grandchildren
    // alive whenever probe_root_exited() won the race
    // against the watchdog (22/30 in the audit). The loop
    // and pre-reap kill below are no-ops then; the
    // post-reap pass and unregisters still run.
    if (impl_->pid > 0) {
        std::optional<std::chrono::steady_clock::time_point>
            interrupt_deadline;
        bool exited = impl_->root_exited.load() || reaped;
        while (!exited) {
            int probe = child_exited(impl_->pid);
            if (probe > 0) {
                exited = true;
                impl_->root_exited.store(true);
                capture_snapshot(impl_->pid, impl_->root_start,
                                 impl_->child_token,
                                 impl_->snapshot);
                break;
            }
            if (probe < 0) {
                // No WNOWAIT: reap as soon as it exits and
                // rely on snapshot/token identification.
                pid_t w;
                do {
                    w = ::waitpid(impl_->pid, &status, WNOHANG);
                } while (w < 0 && errno == EINTR);
                if (w == impl_->pid || w < 0) {
                    reaped = reaped || w == impl_->pid;
                    exited = true;
                    unregister_group(impl_->pid);
                    ::kill(-impl_->pid, SIGKILL);
                    break;
                }
            }
            // waited is set, so enforce_limits would refuse;
            // the root is unreaped here, so killing the tree
            // on deadline/watchdog/interrupt is still safe
            // from pid recycling.
            auto now = std::chrono::steady_clock::now();
            bool fire = false;
            if (!impl_->limit_killed.load() && now >= impl_->deadline) {
                impl_->timed_out.store(true);
                fire = true;
            } else if (!impl_->limit_killed.load() && impl_->watchdog &&
                       now - impl_->last_watchdog_check >=
                           std::chrono::milliseconds(10)) {
                impl_->last_watchdog_check = now;
                bool stop = false;
                try {
                    stop = impl_->watchdog();
                } catch (...) {
                    stop = false;
                }
                if (stop) {
                    impl_->watchdog_killed.store(true);
                    fire = true;
                }
            }
            if (g_interrupt_signal && !interrupt_deadline)
                interrupt_deadline = now + std::chrono::seconds(2);
            if (interrupt_deadline && now >= *interrupt_deadline)
                fire = true;
            if (fire && !impl_->tree_killed.exchange(true)) {
                if (now >= impl_->deadline ||
                    impl_->watchdog_killed.load())
                    impl_->limit_killed.store(true);
                kill_process_tree(impl_->pid, impl_->root_start,
                                  impl_->child_token, false,
                                  impl_->cgroup_dir,
                                  &impl_->snapshot);
            }
            ::usleep(10000);
        }
        // Teardown before the reap (zombie pins the pid),
        // then once more after it for any generation
        // reparented to us by the first pass.
        if (!reaped)
            kill_process_tree(impl_->pid, impl_->root_start,
                              impl_->child_token, false,
                              impl_->cgroup_dir, &impl_->snapshot);
        unregister_group(impl_->pid);
        if (!reaped) reaped = reap(impl_->pid, status);
        kill_process_tree(impl_->pid, impl_->root_start,
                          impl_->child_token, true,
                          impl_->cgroup_dir, &impl_->snapshot);
        unregister_child(impl_->pid);
    }
    if (reaped && WIFEXITED(status))
        impl_->exit_code = WEXITSTATUS(status);
    else if (reaped && WIFSIGNALED(status))
        impl_->exit_code = 128 + WTERMSIG(status);
    if (impl_->interrupt_guard) impl_->interrupt_guard->release();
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
    auto console_guard = std::make_unique<ConsoleGuard>();
    PROCESS_INFORMATION pi{};
    HANDLE job_handle = nullptr;
    if (!create_child(cmd, opts, std_handles, pi, &job_handle))
        return std::nullopt;
    HandleGuard thread{pi.hThread};
    StreamingChild child;
    child.impl_ = std::make_unique<StreamingChild::Impl>();
    child.impl_->process = pi.hProcess;
    child.impl_->job = job_handle;
    child.impl_->console_guard = std::move(console_guard);
    child.impl_->stdin_write = in_write.release();
    if (opts.timeout.count() > 0)
        child.impl_->deadline =
            std::chrono::steady_clock::now() + opts.timeout;
    child.impl_->idle_timeout = opts.stream_idle_timeout;
    child.impl_->watchdog = opts.watchdog;
    child.start_watchdog();
    return child;
#else
    auto interrupt_guard = std::make_unique<InterruptGuard>();
    std::vector<const char*> argv;
    argv.reserve(cmd.size() + 1);
    for (const auto& a : cmd) argv.push_back(a.c_str());
    argv.push_back(nullptr);
    std::string path_env;
    std::vector<std::string> env_strings = build_merged_env(opts, path_env);
    const std::string child_token = make_child_token();
    // Token first: the environ scan reads a bounded prefix,
    // and a huge inherited environment must not push the
    // token past it.
    env_strings.insert(env_strings.begin(),
                       std::string(kChildTokenEnv) + "=" + child_token);
    std::vector<const char*> envp;
    envp.reserve(env_strings.size() + 1);
    for (const auto& s : env_strings) envp.push_back(s.c_str());
    envp.push_back(nullptr);
    const std::string exe = resolve_executable(cmd[0], path_env);
    const char* cwd = opts.cwd.empty() ? nullptr : opts.cwd.c_str();
    const std::string cgroup_dir = make_child_cgroup();
    const std::string cgroup_procs =
        cgroup_dir.empty() ? "" : cgroup_dir + "/cgroup.procs";
    const auto deadline =
        opts.timeout.count() > 0
            ? std::chrono::steady_clock::now() + opts.timeout
            : std::chrono::steady_clock::time_point::max();
    sigset_t unblock;
    sigemptyset(&unblock);
    sigaddset(&unblock, SIGPIPE);
    for (int sig : kInterruptSignals) sigaddset(&unblock, sig);

    int in_pipe[2] = {-1, -1};
    int exec_pipe[2] = {-1, -1};
    if (!make_pipe(in_pipe) || !make_pipe(exec_pipe)) {
        close_fd(in_pipe[0]);
        close_fd(in_pipe[1]);
        close_fd(exec_pipe[0]);
        close_fd(exec_pipe[1]);
        kill_and_remove_cgroup(cgroup_dir);
        return std::nullopt;
    }
    // A dead child must not kill the writer with SIGPIPE. Unlike
    // run_process (which restores the disposition), streaming is
    // long-lived, so ignore it process-wide once -- the same
    // thing the CLI's ffmpeg pipe did before this API existed.
    static std::once_flag sigpipe_once;
    std::call_once(sigpipe_once,
                   [] { std::signal(SIGPIPE, SIG_IGN); });
    pid_t pid;
    {
        auto fork_lock = lock_registry_for_fork();
        pid = fork();
        if (pid > 0) register_child_locked(pid);
    }
    if (pid < 0) {
        close_fd(in_pipe[0]);
        close_fd(in_pipe[1]);
        close_fd(exec_pipe[0]);
        close_fd(exec_pipe[1]);
        kill_and_remove_cgroup(cgroup_dir);
        return std::nullopt;
    }
    if (pid == 0) {
        int exec_fd = exec_pipe[1];
        struct sigaction dfl {};
        dfl.sa_handler = SIG_DFL;
        sigemptyset(&dfl.sa_mask);
        ::sigaction(SIGPIPE, &dfl, nullptr);
        for (int i = 0; i < 3; ++i)
            if (interrupt_guard->took_over[i])
                ::sigaction(kInterruptSignals[i], &dfl, nullptr);
        ::sigprocmask(SIG_UNBLOCK, &unblock, nullptr);
        // Fail closed on setsid failure: see run_process_posix
        // (continuing would put kill(-pid) teardown on the
        // parent's process group).
        if (::setsid() < 0) child_fail(exec_fd, errno);
#if defined(__CYGWIN__) || defined(__MSYS__)
        // Restrictive umask (0777) makes execve of a script
        // fail ENOENT there; set a sane one in the child
        // only, never process-globally in the parent.
        ::umask(0077);
#endif  // own group; see run_process_posix
        child_join_cgroup(cgroup_procs.c_str());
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
    const unsigned long long root_start = process_start(pid);
    // Exec error (or EOF when exec succeeded, via CLOEXEC);
    // never block here past a Ctrl-C.
    int exec_errno = 0;
    size_t got = 0;
    bool aborted = false;
    {
        int flags = ::fcntl(exec_pipe[0], F_GETFL, 0);
        if (flags >= 0) ::fcntl(exec_pipe[0], F_SETFL, flags | O_NONBLOCK);
    }
    while (got < sizeof(exec_errno)) {
        struct pollfd pfd {exec_pipe[0], POLLIN, 0};
        int r = ::poll(&pfd, 1, 10);
        if (r < 0 && errno != EINTR) break;
        if (r > 0) {
            ssize_t n = ::read(
                exec_pipe[0],
                reinterpret_cast<char*>(&exec_errno) + got,
                sizeof(exec_errno) - got);
            if (n > 0) {
                got += static_cast<size_t>(n);
                continue;
            }
            if (n == 0) break;
            if (errno != EINTR && errno != EAGAIN &&
                errno != EWOULDBLOCK)
                break;
        }
        if (g_interrupt_signal ||
            std::chrono::steady_clock::now() >= deadline) {
            aborted = true;
            break;
        }
    }
    close_fd(exec_pipe[0]);
    if (aborted || got > 0) {
        if (!aborted) kill_and_remove_cgroup(cgroup_dir);
        if (aborted)
            kill_process_tree(pid, root_start, child_token, false,
                              cgroup_dir);
        unregister_group(pid);
        int status = 0;
        reap(pid, status);
        kill_and_remove_cgroup(cgroup_dir);
        close_fd(in_pipe[1]);
        unregister_child(pid);
        return std::nullopt;  // guard re-raises on the way out
    }
    // Non-blocking stdin: write_stdin polls instead of
    // blocking forever on a child that stopped reading.
    {
        int flags = ::fcntl(in_pipe[1], F_GETFL, 0);
        if (flags >= 0) ::fcntl(in_pipe[1], F_SETFL, flags | O_NONBLOCK);
    }
    StreamingChild child;
    child.impl_ = std::make_unique<StreamingChild::Impl>();
    child.impl_->pid = pid;
    child.impl_->stdin_fd = in_pipe[1];
    // Placement failure does not fail the spawn: teardown
    // falls back to the /proc snapshot/token scan.
    (void)note_cgroup_placement(pid, cgroup_dir);
    child.impl_->root_start = root_start;
    child.impl_->cgroup_dir = cgroup_dir;
    child.impl_->deadline = deadline;
    child.impl_->idle_timeout = opts.stream_idle_timeout;
    child.impl_->watchdog = opts.watchdog;
    child.impl_->child_token = child_token;
    child.impl_->interrupt_guard = std::move(interrupt_guard);
    child.start_watchdog();
    return child;
#endif
}

}  // namespace ytdlp
