// Shared child-process runner (Python's Popen.run), used by the
// external downloaders and FFmpegPostProcessor. The runner is
// injected (tests use a fake); the default is fork/exec on POSIX
// (including the MSYS2 runtime in the Windows zip) and
// CreateProcessW on native Windows (_WIN32).
//
// Differences from Python (deliberate):
//  - run_process returns returncode -1 (instead of raising OSError)
//    when the binary cannot be started, so callers can treat it as
//    "not found" (like check_executable's probe).
//  - `text` mode: stdout/stderr are returned as std::string (bytes
//    in Python when text=False); callers that need bytes use the
//    string as a byte container.
//  - On Windows/MSYS2 a bare program name ("ffmpeg") is also
//    looked up next to this executable (where users drop
//    ffmpeg.exe beside yt-dlp.exe) before PATH, with an ".exe"
//    suffix tried; the current directory is NOT searched unless
//    PATH itself contains it, so a planted ffmpeg.exe in a
//    download directory is never executed by accident.
#pragma once

#include <chrono>
#include <cstddef>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <sys/stat.h>
#include <optional>
#include <string>
#include <vector>

namespace ytdlp {

// umask() is process-global: every short MSYS2/Cygwin umask
// guard (temp creation, PATH resolution) holds this mutex
// for its whole lifetime, so two guards on different
// threads cannot restore each other's value and leak 0077
// into unrelated file creation.
std::mutex& umask_guard_mutex();

// Short MSYS2/Cygwin umask guard for temp-file creation
// and PATH resolution, serialised on umask_guard_mutex().
// This is the ONLY definition (cli_sidecars/process_runner
// used to carry duplicates). Reentrant on the same thread:
// a nested guard (e.g. temp creation inside a guarded
// spawn) must not self-deadlock on the non-recursive
// mutex, so only the outermost guard locks and restores.
inline int& umask_guard_depth() {
    static thread_local int depth = 0;
    return depth;
}
struct MsysUmaskGuard {
#if defined(__CYGWIN__) || defined(__MSYS__)
    std::unique_lock<std::mutex> lock;
    mode_t old = 0;
    MsysUmaskGuard() {
        if (umask_guard_depth()++ == 0) {
            lock = std::unique_lock<std::mutex>(umask_guard_mutex());
            old = ::umask(0077);
        }
    }
    ~MsysUmaskGuard() {
        if (--umask_guard_depth() == 0) ::umask(old);
    }
#endif
};

struct ProcessResult {
    std::string stdout_text;
    std::string stderr_text;
    int returncode = 0;  // -1 when the process could not be started;
                         // 128+signal when killed by a signal
    int term_signal = 0;  // signal number when killed by one, else 0
                          // (disambiguates exit(137) from SIGKILL)
    // Captured stdout grew past max_output_bytes (the excess was
    // drained and discarded, or the child was killed when
    // kill_on_output_limit was set).  Callers that treat stdout
    // as the payload must fail on this instead of reporting a
    // truncated success.
    bool output_limit_exceeded = false;
    // Captured stderr grew past its cap and the excess was
    // drained and discarded (never kills the child by itself).
    bool stderr_limit_exceeded = false;
    // The watchdog predicate fired and the process tree was
    // killed (POSIX process group / Windows job object).
    bool watchdog_killed = false;
    // The timeout expired and the process tree was killed.
    bool timed_out = false;
    // errno from the failed spawn/exec when returncode is
    // -1 (0 when unknown), for caller diagnostics.
    int spawn_errno = 0;
};

struct ProcessOptions {
    std::optional<std::string> stdin_data;  // written to stdin, then closed
    bool capture_stdout = true;   // false: inherit the parent's stdout
    bool capture_stderr = true;   // false: inherit the parent's stderr
    bool inherit_stdin = false;   // true (and no stdin_data): inherit
                                  // stdin instead of /dev/null
    std::string cwd;              // empty: inherit the working directory
    std::map<std::string, std::string> env_extra;  // added to the environment
    // Cap captured stdout at this many bytes. Excess output
    // is drained and discarded so the child never blocks on
    // a full pipe; the kept prefix is the beginning, and
    // ProcessResult::output_limit_exceeded reports that
    // anything was discarded. The default bounds a caller
    // that forgot to set a cap: captured tool output is
    // diagnostics or a small payload at every call site that
    // does not set its own limit, and a runaway child must
    // not grow the capture without bound. An explicit 0 is
    // a literal zero cap -- the first captured byte already
    // exceeds it (and kills the tree when
    // kill_on_output_limit is set) -- never "unlimited":
    // a spent size budget computes to 0 at several call
    // sites (curl body cap, --max-filesize), and reading
    // that as unlimited let a 5 MB stdout sail through a
    // 0-byte cap with no overflow reported. There is no
    // unlimited capture; "no cap specified" is the 16 MiB
    // default above.
    size_t max_output_bytes = size_t(16) << 20;
    // Cap captured stderr likewise (0 = same as
    // max_output_bytes, so a zero stdout cap with no stderr
    // cap set discards stderr too; set it separately when
    // diagnostics should survive a spent payload budget).
    // Set separately when stdout is the payload (bounded by a
    // file-size limit) but stderr is only diagnostics: log
    // chatter must neither be truncated to the payload limit
    // nor trip the payload kill below.
    size_t max_stderr_bytes = 0;
    // Kill the whole process tree as soon as captured stdout
    // exceeds max_output_bytes, instead of draining an
    // unbounded stream to completion.  For payload-to-stdout
    // downloads under a size limit.
    bool kill_on_output_limit = false;
    // Redirect the child's stderr into its stdout pipe (shell 2>&1);
    // stderr_text stays empty. Requires capture_stdout.
    bool merge_stderr = false;
    // Polled while the child runs (about every 10 ms); when it
    // returns true the child's whole process tree is killed.
    // The child always runs in its own session / job object
    // (POSIX setsid, Windows KILL_ON_JOB_CLOSE), the tree is
    // killed on watchdog / timeout / output-limit, on SIGINT /
    // SIGTERM / SIGHUP to this process (forwarded to the tree,
    // then SIGKILL after a short grace, then the signal is
    // re-raised here), and any grandchild still alive when the
    // direct child exits is killed instead of being orphaned
    // -- including one that called setsid itself.  On Linux
    // the child is additionally placed in a fresh cgroup v2
    // child of our own cgroup when that cgroup is writable
    // (the usual delegated systemd user slice), and teardown
    // kills the whole cgroup, so even a daemon that scrubbed
    // its environment (env -i / unset) and double-forked is
    // caught.  Setting YTDLP_CPP_NO_CGROUP in the environment
    // opts out of the cgroup (debugging, or a slice where the
    // extra directories are unwelcome); it is checked on every
    // run, so unsetting it re-enables containment at once.
    // When cgroup placement fails the run itself is NOT
    // failed: a warning is printed once per failure episode,
    // placement is retried after a short backoff (or sooner
    // when our own cgroup changes), and teardown falls back
    // to /proc.  That fallback identifies a process by more
    // than its pid: while the direct child is still unreaped
    // (so its pid cannot have been recycled) the starttimes
    // of its descendants and session/process-group members
    // are recorded, and after it is reaped a session member
    // is only killed when its pid+starttime still matches
    // that record or it carries this run's per-run
    // environment token -- a recycled pid that later became
    // an unrelated session leader is never enough on its
    // own.  The token also catches double-forked daemons
    // reparented to us as subreaper.  A daemon that both
    // setsids and scrubs the token, and was never recorded
    // before doing so, can still escape the /proc fallback
    // (it cannot escape the cgroup unless it can write
    // another cgroup's cgroup.procs).
    // After the child exits, captured pipes are drained for
    // a short grace period only, never until a grandchild
    // closes them.
    // Used to stop an external
    // downloader the moment its output file grows past
    // --max-filesize instead of letting it fill the disk and
    // measuring afterwards.  Must be cheap and thread-safe:
    // it runs on a watchdog thread (Windows run_process, and
    // StreamingChild everywhere), and must not call back into
    // the same StreamingChild.
    std::function<bool()> watchdog;
    // Wall-clock limit for the whole run; on expiry the whole
    // process tree is killed and timed_out is set.  The default
    // is a generous finite bound so a hung tool (or one waiting
    // on stdin / a pipe nobody drains) can never block the
    // caller forever; probes and other short-lived captures set
    // a much smaller value.  Zero disables the limit and is
    // reserved for the user's own interactive commands
    // (--exec, the post-update restart).
    std::chrono::milliseconds timeout = std::chrono::hours(24);
    // StreamingChild only: longest gap with no successful
    // stdin write progress while stdin is still open.  On
    // expiry the tree is killed and timed_out() is set, the
    // same as the total timeout.  This bounds both a caller
    // that stops feeding the child and a write_stdin() call
    // blocked on a child that stopped reading.  It does not
    // apply after close_stdin() (the child may legitimately
    // spend a while finishing), and run_process ignores it.
    // Zero (the default) disables the idle limit; the total
    // timeout still applies.
    std::chrono::milliseconds stream_idle_timeout{0};
};

using ProcessRunner = std::function<ProcessResult(const std::vector<std::string>& cmd,
                                                  const ProcessOptions& opts)>;

// Default runner: fork/exec with pipes (POSIX/MSYS2),
// CreateProcessW with pipes (native Windows). argv is passed
// verbatim on both: no shell is ever involved.
ProcessResult run_process(const std::vector<std::string>& cmd, const ProcessOptions& opts = {});

inline ProcessRunner default_process_runner() {
    return [](const std::vector<std::string>& cmd, const ProcessOptions& opts) {
        return run_process(cmd, opts);
    };
}

// Quote one argument for a Windows command line, following the
// CommandLineToArgvW / MSVC CRT parsing rules CreateProcess
// children use: quote only when the argument is empty or contains
// space, tab or '"'; inside quotes a run of backslashes before a
// '"' (or the closing quote) is doubled and '"' itself is
// backslash-escaped. Pure function, compiled everywhere so the
// rules are unit-tested on Linux too; only the _WIN32 runner
// feeds the result to CreateProcessW. (cmd.exe metacharacters
// such as & | % need no escaping here because no cmd.exe is
// involved -- the string goes straight to CreateProcess.)
// Convert a local file path to the form a native child process
// (ffmpeg.exe) can open. Identity everywhere except MSYS2/
// Cygwin, where a POSIX absolute path ("/tmp/...", "/c/...") is
// converted to Windows form ("C:\\msys64\\tmp\\..."): the
// MSYS2 runtime's argv conversion for native children is
// heuristic and leaves such paths unconverted when they contain
// spaces or brackets -- exactly what download titles look like
// ("Title [id].mp4") -- so ffmpeg then opens a nonexistent
// path. Relative paths need no conversion (forward slashes are
// fine for native Windows programs).
std::string child_native_path(const std::string& path);

std::string windows_quote_arg(const std::string& arg);
std::string windows_command_line(const std::vector<std::string>& cmd);

// A child whose stdin is a pipe the caller streams into (the
// CLI's download-while-converting ffmpeg path). stdout/stderr
// are inherited. The destructor closes stdin and reaps the
// child, so an exception mid-stream cannot leak a zombie or a
// child blocked on stdin. Like run_process, the child runs in
// its own session / job object: SIGINT & friends are forwarded
// to its tree, and wait() kills any grandchild left behind
// instead of orphaning it.
//
// The total timeout, the idle timeout and the watchdog are
// enforced by a background thread, not only from inside
// write_stdin()/wait(): a caller that neither writes nor
// waits still gets its tree killed at the deadline, a
// write_stdin() blocked on a child that stopped reading is
// cut off at the same deadlines, and a grandchild left
// behind by a child that already exited is torn down
// promptly instead of at the next wait().  With both
// timeouts disabled (timeout = 0, no idle limit) a blocked
// write can still wait indefinitely -- that combination is
// the interactive opt-out.  The object itself is not
// thread-safe for concurrent caller calls (one writer, one
// wait); timed_out()/watchdog_killed() may be read from
// another thread.  On Windows a single WriteFile
// chunk cannot be given a deadline directly; the watchdog
// thread bounds it by terminating the job object and
// cancelling the pending write, which is best-effort when
// no job object could be created and a grandchild is the
// process holding the stdin pipe open.
class StreamingChild {
public:
    StreamingChild();
    ~StreamingChild();
    StreamingChild(const StreamingChild&) = delete;
    StreamingChild& operator=(const StreamingChild&) = delete;
    StreamingChild(StreamingChild&& other) noexcept;
    StreamingChild& operator=(StreamingChild&& other) noexcept;

    // Write all bytes to the child's stdin. False when the child
    // is gone / the pipe broke (further writes also fail), and
    // after wait() -- a reaped child's pid may have been
    // recycled, so a late write never signals anything.
    bool write_stdin(const char* data, size_t size);
    void close_stdin();
    // Close stdin (if still open) and wait. Exit code, 128+signal
    // on POSIX signal death, -1 when the child could not be reaped.
    // Idempotent: later calls return the same code.
    int wait();
    // The timeout expired (or the watchdog fired) and the
    // tree was killed.  Valid after write_stdin()/wait().
    bool timed_out() const;
    bool watchdog_killed() const;

private:
    struct Impl;
    bool check_limits();  // deadline/idle/watchdog; kills the tree
    void start_watchdog();
    void stop_watchdog();
    static bool enforce_limits(Impl& impl);
    static bool probe_root_exited(Impl& impl);
    static void kill_tree_now(Impl& impl);
    static void watchdog_loop(Impl* impl);
    std::unique_ptr<Impl> impl_;
    friend std::optional<StreamingChild> spawn_streaming_child(
        const std::vector<std::string>& cmd, const ProcessOptions& opts);
};

// Spawn cmd with a stdin pipe (opts.stdin_data / capture_* /
// inherit_stdin are ignored; cwd and env_extra apply). nullopt
// when the process could not be started.
std::optional<StreamingChild> spawn_streaming_child(
    const std::vector<std::string>& cmd, const ProcessOptions& opts = {});

}  // namespace ytdlp
