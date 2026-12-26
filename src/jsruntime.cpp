// Port of yt_dlp/utils/_jsruntime.py (153 lines). See the header for
// the deliberate differences from Python.
#include "jsruntime.hpp"

#include <filesystem>
#include <regex>
#include <system_error>

#include "process_runner.hpp"

namespace ytdlp {
namespace {

bool is_dir(const std::string& path) {
    std::error_code ec;
    return std::filesystem::is_directory(path, ec);
}

}  // namespace

// ---------- version helpers ----------

std::vector<long long> version_tuple_lenient(const std::string& v) {
    std::vector<long long> out;
    size_t start = 0;
    while (true) {
        size_t end = v.find_first_of("-.", start);
        std::string part = v.substr(start, end == std::string::npos ? std::string::npos : end - start);
        long long val = -1;
        if (!part.empty()) {
            try {
                size_t used = 0;
                long long parsed = std::stoll(part, &used);
                if (used == part.size()) val = parsed;
            } catch (...) {
                val = -1;
            }
        }
        out.push_back(val);
        if (end == std::string::npos) break;
        start = end + 1;
    }
    return out;
}

int version_tuple_compare(const std::vector<long long>& a, const std::vector<long long>& b) {
    size_t n = std::min(a.size(), b.size());
    for (size_t i = 0; i < n; ++i) {
        if (a[i] != b[i]) return a[i] < b[i] ? -1 : 1;
    }
    if (a.size() == b.size()) return 0;
    return a.size() < b.size() ? -1 : 1;
}

std::string detect_exe_version(const std::string& output, const std::string& version_re,
                               const std::string& unrecognized) {
    // Python default when version_re is None/empty:
    // r'version\s+([-0-9._a-zA-Z]+)'.
    std::string pat = version_re.empty() ? R"(version\s+([-0-9._a-zA-Z]+))" : version_re;
    try {
        std::regex re(pat);
        std::smatch m;
        if (std::regex_search(output, m, re) && m.size() > 1 && m[1].matched) {
            return m[1].str();
        }
    } catch (const std::regex_error&) {
        // A malformed caller-supplied pattern is "unrecognized",
        // not a crash (std::regex_error escaping a version probe
        // would take down the whole extraction).
    }
    return unrecognized;
}

// ---------- real provider ----------

std::optional<std::string> run_exe_version_output(
    const std::string& exe, const std::vector<std::string>& args, bool ignore_return_code) {
    // Shared runner: EINTR-safe pipes, exec-error reporting, fd
    // hygiene. stderr merges into stdout like Python's
    // stderr=STDOUT; output is capped (a version banner is a few
    // hundred bytes -- a runaway exe must not fill memory, and the
    // runner drains/discards past the cap so it cannot deadlock).
    std::vector<std::string> cmd;
    cmd.reserve(args.size() + 1);
    cmd.push_back(exe);
    cmd.insert(cmd.end(), args.begin(), args.end());
    ProcessOptions opts;
    opts.merge_stderr = true;
    opts.max_output_bytes = 64 * 1024;
    opts.timeout = std::chrono::seconds(30);  // version probe
    ProcessResult res = run_process(cmd, opts);
    if (res.returncode == -1) return std::nullopt;  // not found / not runnable
    if (!ignore_return_code && res.returncode != 0) return std::nullopt;
    return res.stdout_text;
}

// ---------- JsRuntime ----------

JsRuntime::JsRuntime(std::optional<std::string> path, ExeVersionProvider provider)
    : path_(std::move(path)), provider_(std::move(provider)) {}

std::optional<JsRuntimeInfo> JsRuntime::info() {
    if (!cached_.has_value()) cached_ = compute_info();
    return *cached_;
}

std::string JsRuntime::runtime_path(const std::string& basename) const {
    if (!path_.has_value() || path_->empty()) {
        return basename;  // _find_exe: POSIX returns the basename
    }
    if (is_dir(*path_)) {
        std::string dir = *path_;
        // Accept both separators: a Windows-style configured path
        // (C:\\tools\\deno) must not gain a doubled separator.
        if (!dir.empty() && dir.back() != '/' && dir.back() != '\\') dir += '/';
        return dir + basename;
    }
    return *path_;
}

std::optional<std::string> JsRuntime::exe_output(const std::string& path,
                                                 std::vector<std::string> args,
                                                 bool ignore_return_code) const {
    return provider_(path, std::move(args), ignore_return_code);
}

std::optional<JsRuntimeInfo> DenoJsRuntime::compute_info() {
    std::string path = runtime_path("deno");
    auto out = exe_output(path, {"--version"});
    if (!out.has_value() || out->empty()) return std::nullopt;
    std::string version = detect_exe_version(*out, R"(^deno (\S+))", "unknown");
    std::vector<long long> vt = version_tuple_lenient(version);
    return JsRuntimeInfo{"deno", path, version, vt,
                         version_tuple_compare(vt, {2, 3, 0}) >= 0};
}

std::optional<JsRuntimeInfo> BunJsRuntime::compute_info() {
    std::string path = runtime_path("bun");
    auto out = exe_output(path, {"--version"});
    if (!out.has_value() || out->empty()) return std::nullopt;
    std::string version = detect_exe_version(*out, R"(^(\S+))", "unknown");
    std::vector<long long> vt = version_tuple_lenient(version);
    return JsRuntimeInfo{"bun", path, version, vt,
                         version_tuple_compare(vt, {1, 2, 11}) >= 0};
}

std::optional<JsRuntimeInfo> NodeJsRuntime::compute_info() {
    std::string path = runtime_path("node");
    auto out = exe_output(path, {"--version"});
    if (!out.has_value() || out->empty()) return std::nullopt;
    std::string version = detect_exe_version(*out, R"(^v(\S+))", "unknown");
    std::vector<long long> vt = version_tuple_lenient(version);
    return JsRuntimeInfo{"node", path, version, vt,
                         version_tuple_compare(vt, {22, 0, 0}) >= 0};
}

std::optional<JsRuntimeInfo> QuickJsRuntime::compute_info() {
    std::string path = runtime_path("qjs");
    // quickjs has no --version; --help exits 1.
    auto out = exe_output(path, {"--help"}, true);
    if (!out.has_value() || out->empty()) return std::nullopt;
    bool is_ng = out->find("QuickJS-ng") != std::string::npos;
    std::string version =
        detect_exe_version(*out, R"(^QuickJS(?:-ng)?\s+version\s+(\S+))", "unknown");
    std::vector<long long> vt = version_tuple_lenient(version);
    if (is_ng) {
        return JsRuntimeInfo{"quickjs-ng", path, version, vt,
                             version_tuple_compare(vt, {0}) > 0};
    }
    return JsRuntimeInfo{"quickjs", path, version, vt,
                         version_tuple_compare(vt, {2023, 12, 9}) >= 0};
}

}  // namespace ytdlp
