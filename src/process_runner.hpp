// Shared child-process runner (Python's Popen.run), used by the
// external downloaders and FFmpegPostProcessor. The runner is
// injected (tests use a fake); the default is fork/exec on POSIX.
//
// Differences from Python (deliberate):
//  - run_process returns returncode -1 (instead of raising OSError)
//    when the binary cannot be started, so callers can treat it as
//    "not found" (like check_executable's probe).
//  - `text` mode: stdout/stderr are returned as std::string (bytes
//    in Python when text=False); callers that need bytes use the
//    string as a byte container.
#pragma once

#include <functional>
#include <map>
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
};

struct ProcessOptions {
    std::optional<std::string> stdin_data;  // written to stdin, then closed
    bool capture_stdout = true;   // false: inherit the parent's stdout
    bool capture_stderr = true;   // false: inherit the parent's stderr
    bool inherit_stdin = false;   // true (and no stdin_data): inherit
                                  // stdin instead of /dev/null
    std::string cwd;              // empty: inherit the working directory
    std::map<std::string, std::string> env_extra;  // added to the environment
    // Cap each captured stream at this many bytes (0 = unlimited).
    // Excess output is drained and discarded so the child never
    // blocks on a full pipe; the kept prefix is the beginning.
    size_t max_output_bytes = 0;
    // Redirect the child's stderr into its stdout pipe (shell 2>&1);
    // stderr_text stays empty. Requires capture_stdout.
    bool merge_stderr = false;
};

using ProcessRunner = std::function<ProcessResult(const std::vector<std::string>& cmd,
                                                  const ProcessOptions& opts)>;

// Default runner: fork/exec with pipes (POSIX).
ProcessResult run_process(const std::vector<std::string>& cmd, const ProcessOptions& opts = {});

inline ProcessRunner default_process_runner() {
    return [](const std::vector<std::string>& cmd, const ProcessOptions& opts) {
        return run_process(cmd, opts);
    };
}

}  // namespace ytdlp
