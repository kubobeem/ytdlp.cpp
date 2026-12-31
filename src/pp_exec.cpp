// Port of yt_dlp/postprocessor/exec.py. See the header.
#include "pp_exec.hpp"

#include <cstdlib>

#include "process_runner.hpp"
#include "youtubedl.hpp"  // prepare_outtmpl exec validation/expansion

#if defined(__unix__) || defined(__APPLE__)
#include <unistd.h>
#endif

namespace ytdlp {

namespace {

// Escape a value for insertion inside an existing single-quoted
// shell string: ' -> '\'' (close, escaped quote, reopen).
std::string escape_single_quoted(const std::string& s) {
    std::string out;
    for (char c : s) {
        if (c == '\'') out += "'\\''";
        else out += c;
    }
    return out;
}

// Escape a value for insertion inside an existing double-quoted
// shell string: $, `, ", \, ! and newline keep special meaning.
std::string escape_double_quoted(const std::string& s) {
    std::string out;
    for (char c : s) {
        if (c == '$' || c == '`' || c == '"' || c == '\\' || c == '!' || c == '\n')
            out += '\\';
        out += c;
    }
    return out;
}

// The shell for --exec. /bin/sh does not exist on Android/Termux
// (there is no /bin; the shell is $PREFIX/bin/sh). termux-exec's
// LD_PRELOAD usually rewrites the execve, but only while that
// preload survives into this process -- resolve $PREFIX first so
// --exec works either way.
std::string shell_path() {
#if defined(__unix__) || defined(__APPLE__)
    if (const char* prefix = std::getenv("PREFIX"); prefix && *prefix) {
        std::string candidate = std::string(prefix) + "/bin/sh";
        if (::access(candidate.c_str(), X_OK) == 0) return candidate;
    }
#endif
    return "/bin/sh";
}

}  // namespace

int run_shell_command(const std::string& cmd) {
    // --exec is by specification a shell command the USER wrote
    // (yt-dlp runs it with shell=True), so a shell is required here;
    // what must not happen is unescaped data reaching it. That is
    // handled at expansion time (parse_cmd shell-quotes the filepath;
    // %(filepath)q is quoted by core, and unsafe unquoted expansions
    // are rejected by core's prepare_outtmpl validation).
    // std::system() is still avoided: it goes through an extra
    // shell layer with implementation-defined signal handling.
    // Spawn /bin/sh -c directly via the process runner instead,
    // inheriting stdio like system() did.
    ProcessOptions opts;
    opts.capture_stdout = false;
    opts.capture_stderr = false;
    opts.inherit_stdin = true;
    opts.timeout = std::chrono::milliseconds(0);  // user's own
    // interactive command; no runner-imposed limit
#if defined(_WIN32)
    // Upstream shell=True uses cmd.exe on Windows; /bin/sh only
    // exists under MSYS2. COMSPEC is the user's own shell path.
    const char* comspec = std::getenv("COMSPEC");
    ProcessResult r = run_process(
        {comspec && *comspec ? comspec : "cmd.exe", "/C", cmd}, opts);
#else
    // shell_path() resolves $PREFIX/bin/sh on Termux/Android,
    // where /bin/sh does not exist.
    ProcessResult r = run_process({shell_path(), "-c", cmd}, opts);
#endif
    if (r.returncode < 0) return 1;  // shell could not be started
    return r.returncode;             // exit code, or 128+signal
}

ExecPP::ExecPP(PpYdl* ydl, std::vector<std::string> exec_cmd, CommandRunner runner)
    : PostProcessor(ydl, "Exec"), exec_cmd_(std::move(exec_cmd)), runner_(std::move(runner)) {
    // Python validates the commands in set_downloader() via
    // prepare_outtmpl(cmd, {}, _exec=True); that check lives in core
    // (see the header). Nothing to do here.
}

std::string ExecPP::parse_cmd(const std::string& cmd, const Value& info) {
    if (ydl_ && ydl_->prepare_outtmpl) {
        auto [tmpl, tmpl_dict] = ydl_->prepare_outtmpl(cmd, info, true);
        if (!tmpl_dict.empty()) {
            std::string escaped = ydl_->escape_outtmpl ? ydl_->escape_outtmpl(tmpl) : tmpl;
            // Python: escape_outtmpl(tmpl) % tmpl_dict ( %-formatting ).
            std::string out;
            for (size_t i = 0; i < escaped.size();) {
                if (escaped[i] == '%' && i + 1 < escaped.size() && escaped[i + 1] == '(') {
                    size_t close = escaped.find(')', i + 2);
                    if (close != std::string::npos) {
                        std::string key = escaped.substr(i + 2, close - (i + 2));
                        auto it = tmpl_dict.find(key);
                        if (it != tmpl_dict.end()) {
                            out += it->second;
                            // Skip flags/width/precision up to the single
                            // conversion letter (q/s/d/f/B/S/j/...).
                            size_t j = close + 1;
                            while (j < escaped.size() && escaped[j] != '%' &&
                                   !((escaped[j] >= 'a' && escaped[j] <= 'z') ||
                                     (escaped[j] >= 'A' && escaped[j] <= 'Z'))) {
                                ++j;
                            }
                            if (j < escaped.size() && escaped[j] != '%') ++j;
                            i = j;
                            continue;
                        }
                    }
                }
                if (escaped[i] == '%' && i + 1 < escaped.size() && escaped[i + 1] == '%') {
                    out += '%';
                    i += 2;
                    continue;
                }
                out += escaped[i++];
            }
            return out;
        }
    }
    std::string filepath = info.get_string("filepath", info.get_string("_filename"));
    if (!filepath.empty()) {
        std::string c = cmd;
        if (c.find("{}") == std::string::npos) c += " {}";
        // Substitute {} with the filepath escaped for the quoting
        // context it appears in. Plain shell_quote() is only safe
        // OUTSIDE quotes: inside '{}' a filepath containing a quote
        // (attacker-controlled filename) would break out of the
        // user's quotes and inject shell syntax. Track quote state
        // while scanning; backslash escapes the next char outside
        // single quotes.
        std::string out;
        out.reserve(c.size() + filepath.size() + 2);
        enum class Quote { None, Single, Double };
        Quote quote = Quote::None;
        for (size_t i = 0; i < c.size();) {
            if (c.compare(i, 2, "{}") == 0) {
                switch (quote) {
                    case Quote::None: out += shell_quote({filepath}); break;
                    case Quote::Single: out += escape_single_quoted(filepath); break;
                    case Quote::Double: out += escape_double_quoted(filepath); break;
                }
                i += 2;
                continue;
            }
            char ch = c[i];
            if (ch == '\\' && quote != Quote::Single && i + 1 < c.size()) {
                out += ch;
                out += c[i + 1];
                i += 2;
                continue;
            }
            if (ch == '\'' && quote == Quote::None) quote = Quote::Single;
            else if (ch == '\'' && quote == Quote::Single) quote = Quote::None;
            else if (ch == '"' && quote == Quote::None) quote = Quote::Double;
            else if (ch == '"' && quote == Quote::Double) quote = Quote::None;
            out += ch;
            ++i;
        }
        return out;
    }
    return cmd;
}

std::pair<std::vector<std::string>, Value> ExecPP::run_impl(Value info) {
    for (const auto& tmpl : exec_cmd_) {
        std::string cmd = parse_cmd(tmpl, info);
        to_screen("Executing command: " + cmd);
        int return_code = runner_(cmd);
        if (return_code != 0) {
            throw PostProcessingError("Command returned error code " +
                                      std::to_string(return_code));
        }
    }
    return {{}, std::move(info)};
}

ExecAfterDownloadPP::ExecAfterDownloadPP(PpYdl* ydl, std::vector<std::string> exec_cmd,
                                         CommandRunner runner)
    : ExecPP(ydl, std::move(exec_cmd), std::move(runner)) {
    pp_name_ = "ExecAfterDownload";
    deprecation_warning("yt_dlp.postprocessor.ExecAfterDownloadPP is deprecated "
                        "and may be removed in a future version. Use "
                        "yt_dlp.postprocessor.ExecPP instead");
}

std::optional<std::string> validate_exec_template(const std::string& cmd) {
    try {
        YoutubeDL ydl;
        OuttmplOptions o;
        o.exec = true;
        ydl.prepare_outtmpl(cmd, Value::object({}), o);
    } catch (const std::exception& ex) {
        return ex.what();
    }
    return std::nullopt;
}

std::string expand_exec_template(const std::string& cmd, const Value& info) {
    YoutubeDL ydl;
    OuttmplOptions o;
    o.exec = true;
    auto [tmpl, dict] = ydl.prepare_outtmpl(cmd, info.shallow_copy(), o);
    if (dict.is_object() && !dict.as_object().empty())
        return YoutubeDL::percent_format(YoutubeDL::escape_outtmpl(tmpl),
                                         dict);
    // No replacements: ExecPP's {} filepath substitution (quoted
    // for its shell context). A PpYdl with no prepare_outtmpl
    // callback takes exactly that fallback path.
    PpYdl pp_ydl;
    ExecPP pp(&pp_ydl, {});
    return pp.parse_cmd(cmd, info);
}

}  // namespace ytdlp
