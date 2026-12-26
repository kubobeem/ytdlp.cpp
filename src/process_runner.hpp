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

#include <cstddef>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace ytdlp {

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
    // The watchdog predicate fired and the process tree was
    // killed (POSIX process group / Windows job object).
    bool watchdog_killed = false;
};

struct ProcessOptions {
    std::optional<std::string> stdin_data;  // written to stdin, then closed
    bool capture_stdout = true;   // false: inherit the parent's stdout
    bool capture_stderr = true;   // false: inherit the parent's stderr
    bool inherit_stdin = false;   // true (and no stdin_data): inherit
                                  // stdin instead of /dev/null
    std::string cwd;              // empty: inherit the working directory
    std::map<std::string, std::string> env_extra;  // added to the environment
    // Cap captured stdout at this many bytes (0 = unlimited).
    // Excess output is drained and discarded so the child never
    // blocks on a full pipe; the kept prefix is the beginning,
    // and ProcessResult::output_limit_exceeded reports that
    // anything was discarded.
    size_t max_output_bytes = 0;
    // Cap captured stderr likewise (0 = same as max_output_bytes).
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
    // returns true the child's whole process tree is killed
    // (POSIX: the child is put in its own session and the group
    // is SIGKILLed; Windows: the child runs in a job object
    // with KILL_ON_JOB_CLOSE and the job is terminated), so a
    // grandchild cannot keep writing -- or hold the capture
    // pipes open -- after the direct child dies.  After the
    // child exits, captured pipes are drained for a short
    // grace period only, never until a grandchild closes them.
    // Used to stop an external
    // downloader the moment its output file grows past
    // --max-filesize instead of letting it fill the disk and
    // measuring afterwards.  Must be cheap and thread-safe: on
    // Windows it runs on its own thread.
    std::function<bool()> watchdog;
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
// child blocked on stdin.
class StreamingChild {
public:
    StreamingChild();
    ~StreamingChild();
    StreamingChild(const StreamingChild&) = delete;
    StreamingChild& operator=(const StreamingChild&) = delete;
    StreamingChild(StreamingChild&& other) noexcept;
    StreamingChild& operator=(StreamingChild&& other) noexcept;

    // Write all bytes to the child's stdin. False when the child
    // is gone / the pipe broke (further writes also fail).
    bool write_stdin(const char* data, size_t size);
    void close_stdin();
    // Close stdin (if still open) and wait. Exit code, 128+signal
    // on POSIX signal death, -1 when the child could not be reaped.
    // Idempotent: later calls return the same code.
    int wait();

private:
    struct Impl;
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
