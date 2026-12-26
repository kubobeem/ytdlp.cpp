// Default fork/exec process runner (POSIX).
//
// Hardening notes:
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
#include "process_runner.hpp"

#include <algorithm>
#include <cerrno>
#include <climits>
#include <csignal>
#include <cstring>
#include <fcntl.h>
#include <poll.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

#if defined(__linux__)
#include <sys/syscall.h>
#endif

extern char** environ;

namespace ytdlp {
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
    // Two ranges around the fd we must keep.
    if (keep > 3) ::syscall(SYS_close_range, 3u, static_cast<unsigned>(keep - 1), 0u);
    ::syscall(SYS_close_range, static_cast<unsigned>(keep + 1), ~0u, 0u);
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

// Resolve cmd[0] against PATH (from the merged environment) before
// fork, so the child can use plain execve. Returns cmd[0] unchanged
// when it contains a slash or no executable match is found (execve
// then reports the real errno: ENOENT/EACCES).
std::string resolve_executable(const std::string& prog, const std::string& path_env) {
    if (prog.find('/') != std::string::npos) return prog;
    size_t start = 0;
    while (start <= path_env.size()) {
        size_t colon = path_env.find(':', start);
        std::string dir = path_env.substr(
            start, colon == std::string::npos ? std::string::npos : colon - start);
        // Empty PATH entry means cwd (POSIX). Keep that semantics:
        // it is the caller's PATH, same as execvp/Python.
        std::string candidate = dir.empty() ? prog : dir + "/" + prog;
        struct stat st {};
        if (::stat(candidate.c_str(), &st) == 0 && !S_ISDIR(st.st_mode) &&
            ::access(candidate.c_str(), X_OK) == 0) {
            return candidate;
        }
        if (colon == std::string::npos) break;
        start = colon + 1;
    }
    return prog;
}

}  // namespace

ProcessResult run_process(const std::vector<std::string>& cmd, const ProcessOptions& opts) {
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

    std::vector<std::string> env_strings;
    std::vector<const char*> envp;
    std::string path_env;
    {
        // Merged environment: environ with env_extra overriding.
        for (char** e = environ; e != nullptr && *e != nullptr; ++e) {
            std::string entry(*e);
            size_t eq = entry.find('=');
            std::string key = entry.substr(0, eq);
            if (opts.env_extra.count(key) != 0) continue;
            if (key == "PATH" && eq != std::string::npos) path_env = entry.substr(eq + 1);
            env_strings.push_back(std::move(entry));
        }
        for (const auto& kv : opts.env_extra) {
            if (kv.first == "PATH") path_env = kv.second;
            env_strings.push_back(kv.first + "=" + kv.second);
        }
        if (path_env.empty()) path_env = "/usr/bin:/bin";  // execvp default-ish
        envp.reserve(env_strings.size() + 1);
        for (const auto& s : env_strings) envp.push_back(s.c_str());
        envp.push_back(nullptr);
    }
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
    bool child_done = false;
    bool reaped = false;
    int status = 0;
    while (out_fd >= 0 || err_fd >= 0 || in_fd >= 0 || !child_done) {
        struct pollfd pfds[3];
        int n = 0;
        if (out_fd >= 0) pfds[n++] = {out_fd, POLLIN, 0};
        if (err_fd >= 0) pfds[n++] = {err_fd, POLLIN, 0};
        if (in_fd >= 0) pfds[n++] = {in_fd, POLLOUT, 0};
        int r = ::poll(pfds, n, 100);
        if (r < 0) {
            if (errno == EINTR) continue;
            break;
        }
        int idx = 0;
        // Returns false when the fd hit EOF/error and was closed.
        // EINTR is not EOF: keep the fd and retry next round.
        auto drain = [&](int fd, std::string& sink) {
            char buf[8192];
            ssize_t k = ::read(fd, buf, sizeof(buf));
            if (k > 0) {
                size_t take = static_cast<size_t>(k);
                if (opts.max_output_bytes > 0) {
                    size_t room = sink.size() < opts.max_output_bytes
                                      ? opts.max_output_bytes - sink.size()
                                      : 0;
                    take = std::min(take, room);  // drain + discard excess
                }
                sink.append(buf, take);
                return true;
            }
            if (k < 0 && errno == EINTR) return true;
            ::close(fd);
            return false;
        };
        if (out_fd >= 0) {
            if (pfds[idx].revents & (POLLIN | POLLHUP | POLLERR)) {
                if (!drain(out_fd, result.stdout_text)) out_fd = -1;
            }
            ++idx;
        }
        if (err_fd >= 0) {
            if (pfds[idx].revents & (POLLIN | POLLHUP | POLLERR)) {
                if (!drain(err_fd, result.stderr_text)) err_fd = -1;
            }
            ++idx;
        }
        if (in_fd >= 0) {
            short rev = pfds[idx].revents;
            if (rev & (POLLOUT | POLLHUP | POLLERR)) {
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

}  // namespace ytdlp
