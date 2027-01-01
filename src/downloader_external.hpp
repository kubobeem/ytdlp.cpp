// External downloaders: curl / axel / wget / aria2c / httpie / ffmpeg,
// plus RtmpFD (yt_dlp/downloader/rtmp.py) delegated to ffmpeg.
// Port of yt_dlp/downloader/external.py (593 lines).
//
// Execution is injected through ProcessRunner (tests use a fake; no
// test runs a real external binary).  Cookies come from an injected
// YoutubeDLCookieJar (nullptr = no cookies), mirroring ydl.cookiejar.
//
// Differences from Python (documented in README):
//  - ExternalFD.available() uses check_executable (real exec) like
//    Python; available_for(exe, opt, runner) is the injectable probe
//    used by tests and the registry.
//  - FFmpegFD piped input ('-' / 'pipe:' URLs, on_process_started):
//    ProcessRunner cannot stream stdin, so the process runs with
//    empty stdin.  Non-piped downloads are unaffected.
//  - Credential argv exposure: curl (stdin/file cookies, 0600
//    --config file for sensitive headers / credential proxy),
//    wget/aria2c (cookies file, 0600 --config/--conf-path file
//    for sensitive headers / credential proxy) and httpie
//    (0600 --session-read-only file for sensitive headers) keep
//    cookies and Authorization-class values out of argv.
//    Ambient tool config is disabled (-q / --no-config /
//    --no-conf) so a ~/.curlrc or ~/.wgetrc cannot inject
//    options into an extractor-triggered download. axel and
//    ffmpeg offer no such channel, so their cookies/sensitive
//    headers still go in argv and a one-time warning says so
//    (ffmpeg drops sensitive headers; only jar cookies ride).
//    Sensitive
//    headers use the shared allowlist
//    (is_sensitive_http_header_name): anything not known-safe
//    (X-Api-Key, X-Radiko-AuthToken, unknown custom headers, ...)
//    disables redirect following and is dropped for ffmpeg.
//    ffmpeg -cookies preserves Secure ("; secure") and host-only
//    (domain attribute omitted) scope, but only on verified
//    releases (>= 9.1, 8.1.4+): older releases ignore the secure
//    attribute and treat a missing domain as unscoped, so for
//    them (and unknown versions) Secure cookies are withheld
//    (or passed only under an https-only protocol whitelist)
//    and host-only cookies get their domain back (or are
//    withheld when that domain is a public suffix / IP).
//    See build_ffmpeg_cookies below.
//  - max_filesize (params, number or "50M" string) bounds the
//    external tool while it runs: a watchdog kills it once the
//    .part/fragment output grows past the limit, over-limit
//    output is discarded whatever the exit code, and under a
//    limit gzip decompression is disabled (curl/wget/aria2c/
//    httpie, caller Accept-Encoding stripped for every tool)
//    and ffmpeg gets -fs limit+1, so a compressed body cannot
//    expand past the limit unchecked.
//    Captured stdout/stderr are always capped (1 MiB of tool
//    chatter in file mode; in stdout mode stdout is capped at
//    max_filesize and exceeding it kills the tool and fails
//    the download, never a truncated success).
//    Pre-planted symlink/FIFO/device/hard-link entries at the
//    .part, control (.aria2/.st) and fragment names are refused
//    or removed before the tool writes through them.

#pragma once

#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include "cookies.hpp"
#include "downloader_fragment.hpp"
#include "infodict.hpp"
#include "pp_ffmpeg.hpp"
#include "process_runner.hpp"

namespace ytdlp {

enum class ExternalFeature {
    ToStdout,
    MultipleFormats,
};

// Features supported by a subclass (Python: SUPPORTED_FEATURES).
struct ExternalFeatures {
    bool to_stdout = false;
    bool multiple_formats = false;
};

class ExternalFD : public FragmentFD {
public:
    static constexpr const char* kAvailableOpt = "";

    ExternalFD(YdlHooks hooks = YdlHooks(), Value params = Value::object({}),
               UrlOpener urlopen = nullptr, ProcessRunner runner = default_process_runner(),
               std::shared_ptr<YoutubeDLCookieJar> cookiejar = nullptr,
               std::string exe_name = "");
    // Removes the temporary cookies file (0600, O_EXCL) if one was made.
    ~ExternalFD() override;

    // Python: cls.__name__[:-2].lower() ('curl', 'axel', 'wget',
    // 'aria2c', 'http', 'ffmpeg', 'external').
    virtual std::string get_basename() const;
    // EXE_NAME (classproperty): usually == basename; HttpieFD uses 'http'.
    virtual std::string exe_name() const {
        return exe_name_.empty() ? get_basename() : exe_name_;
    }
    // Resolved executable path (set by available()); falls back to
    // exe_name().  make_cmd uses this as argv[0].
    virtual std::string exe() const {
        return exe_path_.empty() ? exe_name() : exe_path_;
    }
    // Preset the executable path (--downloader /opt/my-curl):
    // available()/make_cmd then probe and run that path instead
    // of the canonical name from PATH.  exe_name() stays
    // canonical so configuration_args keys are unaffected.
    void set_exe_path(const std::string& path) { exe_path_ = path; }

    // Supported protocols, e.g. ('http', 'https', 'ftp', 'ftps').
    virtual std::vector<std::string> supported_protocols() const;
    virtual ExternalFeatures supported_features() const { return {}; }

    // Python: available(path) classmethod (real exec via
    // check_executable).  available_for() is the injectable equivalent:
    // runs {exe, opt} through the runner; true when it starts (rc != -1).
    virtual bool available() const;
    static bool available_for(const std::string& exe, const std::string& opt,
                              const ProcessRunner& runner);
    // AVAILABLE_OPT per subclass ('-V', '--version', '-v', ...).
    virtual const char* available_opt() const { return kAvailableOpt; }

    // Python: supports(info_dict) classmethod.
    virtual bool supports(const Value& info_dict) const;
    virtual bool can_download(const Value& info_dict) const;

    bool real_download(const std::string& filename, const Value& info_dict) override;

    // Shared max_filesize budget (set_download_budget): begin
    // reserves the remaining budget for one download (waiting
    // for a parallel format's reservation instead of handing
    // both the full remainder) and rewrites
    // params["max_filesize"] to reservation + resume credit
    // -- partial-file bytes an earlier attempt already
    // charged, which the tool may keep and complete -- so
    // native tool caps, the watchdog and the post checks all
    // enforce it instead of the full limit per format; end
    // settles the reservation with this attempt's new bytes
    // (cumulative produced across internal retries, or the
    // output's growth past the credit, whichever is larger;
    // discarded over-limit output included) and restores
    // params.  begin returns false (active=false) when the
    // budget is already spent; with a budget but no limit
    // it runs charge-only (credit taken, new bytes charged
    // at end) so the ledger stays accurate for formats
    // that do carry a limit; with no budget it is a no-op
    // with active=false.  Nested calls (real_download ->
    // call_downloader) apply it once.
    bool begin_shared_budget(Value& saved_params, bool& active,
                             const std::string& filename,
                             const std::string& tmpfilename,
                             const Value& info_dict);
    void end_shared_budget(const Value& saved_params,
                           const std::string& filename,
                           const std::string& tmpfilename,
                           const Value& info_dict, bool ok);

    // Either override this or implement make_cmd (Python: _call_downloader).
    // Returns the process return code (0 = success).
    virtual int call_downloader(const std::string& tmpfilename, const Value& info_dict);

    // _make_cmd: build the command line for tmpfilename/info_dict.
    virtual std::vector<std::string> make_cmd(const std::string& tmpfilename,
                                              const Value& info_dict) = 0;

    // _call_process: run cmd; returns (stdout, stderr, returncode).
    // Base: runner with stderr captured when capture_stderr_ is set.
    virtual ProcessResult call_process(const std::vector<std::string>& cmd,
                                       const Value& info_dict);

    // _write_cookies: write the cookies that would be sent to
    // url to a fresh 0600 temp file and return the path. An
    // empty/unparseable url writes an empty jar, never the
    // whole jar: the file is handed to an external tool, which
    // must not receive other sites' cookies.
    std::string write_cookies(const std::string& url = "");

    // Option helpers (Python: _option / _bool_option / _valueless_option).
    std::vector<std::string> option(const std::string& command_option, const std::string& param,
                                    const std::optional<std::string>& separator = std::nullopt) const;
    std::vector<std::string> bool_option(const std::string& command_option,
                                         const std::string& param,
                                         const std::string& true_value = "true",
                                         const std::string& false_value = "false",
                                         const std::optional<std::string>& separator = std::nullopt) const;
    std::vector<std::string> valueless_option(const std::string& command_option,
                                              const std::string& param,
                                              const Value& expected_value = Value(true)) const;

    // _configuration_args(keys): external_downloader_args lookup for
    // this downloader (see utils._configuration_args).
    std::vector<std::string> configuration_args(
        const std::vector<std::string>& keys = {}) const;

    const std::shared_ptr<YoutubeDLCookieJar>& cookiejar() const { return cookiejar_; }
    const ProcessRunner& runner() const { return runner_; }

protected:
    void debug_cmd(const std::vector<std::string>& cmd) const;
    std::optional<std::string> cookie_header(const std::string& url) const;
    std::vector<Cookie> cookies_for_url(const std::string& url) const;
    // Write sensitive headers (Cookie/Authorization/...) to a
    // 0600 HTTPie session temp file and return its path, so they
    // never appear in argv (visible to other local users via ps /
    // /proc/<pid>/cmdline). Removed with the cookies temp file.
    std::string write_httpie_session(
        const std::vector<std::pair<std::string, std::string>>& headers);
    // Write a tool config file (curl -K / wget --config /
    // aria2c --conf-path) holding sensitive headers and/or a
    // credential-bearing proxy to a fresh 0600 temp file and
    // return its path, so the values never appear in argv.
    // Removed with the cookies temp file.
    std::string write_tool_config(const std::string& content);
    // axel and ffmpeg have no cookie/header file or stdin channel:
    // credentials can only go in argv. Warn once per instance so
    // the exposure is explicit instead of silent.
    void warn_argv_credentials(const std::string& tool) const;
    // Arm the --max-filesize watchdog for one download: while
    // the tool runs, its output (.part plus fragment files) is
    // polled and the tool is killed past the limit.  Callers
    // that build their own ProcessOptions (curl, ffmpeg) pass
    // them through apply_size_limits().
    // Outer Location resolution under --max-filesize:
    // probe each http(s) URL (main, fragments, requested
    // formats) with a charged 1-byte Range GET, replace it
    // with the final URL, strip sensitive headers when the
    // origin changed, and deduct the probe bytes from the
    // tool's allowance. Fail-closed: false when a probe
    // fails or the allowance is spent.
    bool resolve_redirects(Value& info_dict);
    void arm_size_watchdog(const std::string& tmpfilename,
                           const Value& info_dict);
    void apply_size_limits(ProcessOptions& opts) const;
    // Captured stdout (the payload in "-" mode) exceeded
    // max_filesize: the runner killed the tool or reported the
    // excess, or a runner returned more than the limit with a
    // success code.  Either way the download failed, however
    // the tool exited.
    bool stdout_over_limit(const ProcessResult& r) const;
    // True when the output on disk is already over the limit.
    bool output_over_limit(const std::string& tmpfilename,
                           const Value& info_dict) const;
    // Remove over-limit output (.part + fragments).  Returns
    // true when something was over the limit.
    bool discard_over_limit(const std::string& tmpfilename,
                            const Value& info_dict);

    ProcessRunner runner_;
    std::shared_ptr<YoutubeDLCookieJar> cookiejar_;
    std::string exe_name_;
    mutable std::string exe_path_;  // set by available()
    bool capture_stderr_ = true;
    std::string cookies_tempfile_;
    std::string session_tempfile_;
    std::string config_tempfile_;
    mutable bool argv_credential_warned_ = false;
    std::function<bool()> size_watchdog_;
    bool stdout_size_cap_ = false;
    bool budget_applied_ = false;
    bool budget_charge_only_ = false;
    long long budget_reserved_ = 0;
    long long budget_resume_credit_ = 0;
    // Cumulative output accounting for the current download,
    // shared with the watchdog lambda (which may run on the
    // runner's thread): produced counts every observed
    // growth of the output, so a tool that restarts and
    // rewrites just under the limit on every internal retry
    // is charged for each rewrite (a shrink re-arms the
    // growth counter), not just for its peak size.  Peak is
    // the largest output seen; stdout_cumulative sums the
    // payload of every attempt in stdout mode.  Settled into
    // the budget at end even when the output was discarded,
    // so a failed attempt does not refill the budget.
    struct BudgetState {
        std::mutex mutex;
        std::uintmax_t produced = 0;
        std::uintmax_t last_observed = 0;
        std::uintmax_t peak = 0;
        std::uintmax_t stdout_cumulative = 0;
        long long allowance = 0;  // new bytes this attempt may produce
        bool allowance_set = false;
    };
    std::shared_ptr<BudgetState> budget_state_ =
        std::make_shared<BudgetState>();
    // Caller holds budget_state_->mutex.
    void reset_budget_state_locked() const {
        budget_state_->produced = 0;
        budget_state_->last_observed = 0;
        budget_state_->peak = 0;
        budget_state_->stdout_cumulative = 0;
        budget_state_->allowance = 0;
        budget_state_->allowance_set = false;
    }
    void note_budget_output(std::uintmax_t total) const {
        std::lock_guard<std::mutex> lock(budget_state_->mutex);
        if (total > budget_state_->last_observed)
            budget_state_->produced +=
                total - budget_state_->last_observed;
        budget_state_->last_observed = total;
        if (total > budget_state_->peak)
            budget_state_->peak = total;
    }
    void note_budget_peak(std::uintmax_t bytes) const {
        std::lock_guard<std::mutex> lock(budget_state_->mutex);
        if (bytes > budget_state_->peak)
            budget_state_->peak = bytes;
    }
    // Output was discarded/removed: the next growth counts
    // from zero again.
    void note_budget_output_removed() const {
        std::lock_guard<std::mutex> lock(budget_state_->mutex);
        budget_state_->last_observed = 0;
    }
    std::uintmax_t budget_produced() const {
        std::lock_guard<std::mutex> lock(budget_state_->mutex);
        return budget_state_->produced;
    }
    bool budget_allowance_exceeded() const {
        std::lock_guard<std::mutex> lock(budget_state_->mutex);
        return budget_state_->allowance_set &&
               (budget_state_->produced >
                    (std::uintmax_t)budget_state_->allowance ||
                budget_state_->stdout_cumulative >
                    (std::uintmax_t)budget_state_->allowance);
    }
    // One failed attempt produced at least `target` new
    // bytes (snapshot growth plus same-size/shrunk files
    // that were rewritten, see the snapshot accounting in
    // the .cpp): top the cumulative count up to that,
    // keeping any larger growth the watchdog observed
    // while the tool ran.
    void note_budget_attempt(std::uintmax_t produced_before,
                             std::uintmax_t target,
                             std::uintmax_t after_total) const {
        std::lock_guard<std::mutex> lock(budget_state_->mutex);
        std::uintmax_t floor = produced_before + target;
        if (floor < produced_before) floor = produced_before;
        if (budget_state_->produced < floor)
            budget_state_->produced = floor;
        budget_state_->last_observed = after_total;
        if (after_total > budget_state_->peak)
            budget_state_->peak = after_total;
    }
    // nopart: the tool writes the final name directly, so a
    // pre-existing final file larger than the limit is not the
    // tool's output yet.  The watchdog ignores that exact
    // untouched size (the tool truncates it before writing);
    // any other size over the limit kills/discards as usual.
    bool watchdog_nopart_baseline_ = false;
    std::uintmax_t watchdog_initial_bytes_ = 0;
};

class CurlFD : public ExternalFD {
public:
    static constexpr const char* kAvailableOpt = "-V";
    static const std::tuple<int, int> kMinVersionForStdinCookies;

    CurlFD(YdlHooks hooks = YdlHooks(), Value params = Value::object({}),
           UrlOpener urlopen = nullptr, ProcessRunner runner = default_process_runner(),
           std::shared_ptr<YoutubeDLCookieJar> cookiejar = nullptr);

    std::string get_basename() const override { return "curl"; }
    const char* available_opt() const override { return kAvailableOpt; }
    bool available() const override;
    // Parses `curl -V` output; sets curl_version_.  Returns the path
    // ("" when unavailable).  Injectable version of available().
    std::string available_with_runner(const ProcessRunner& runner) const;

    std::vector<std::string> make_cmd(const std::string& tmpfilename,
                                      const Value& info_dict) override;
    ProcessResult call_process(const std::vector<std::string>& cmd,
                               const Value& info_dict) override;

    const std::tuple<int, int>& curl_version() const { return curl_version_; }

private:
    mutable std::tuple<int, int> curl_version_ = {0, 0};
};

class AxelFD : public ExternalFD {
public:
    static constexpr const char* kAvailableOpt = "-V";
    using ExternalFD::ExternalFD;
    std::string get_basename() const override { return "axel"; }
    const char* available_opt() const override { return kAvailableOpt; }
    std::vector<std::string> make_cmd(const std::string& tmpfilename,
                                      const Value& info_dict) override;
};

class WgetFD : public ExternalFD {
public:
    static constexpr const char* kAvailableOpt = "--version";
    using ExternalFD::ExternalFD;
    std::string get_basename() const override { return "wget"; }
    const char* available_opt() const override { return kAvailableOpt; }
    std::vector<std::string> make_cmd(const std::string& tmpfilename,
                                      const Value& info_dict) override;
};

class Aria2cFD : public ExternalFD {
public:
    static constexpr const char* kAvailableOpt = "-v";
    using ExternalFD::ExternalFD;
    std::string get_basename() const override { return "aria2c"; }
    const char* available_opt() const override { return kAvailableOpt; }
    static std::string aria2c_filename(const std::string& fn);
    std::vector<std::string> make_cmd(const std::string& tmpfilename,
                                      const Value& info_dict) override;
};

class HttpieFD : public ExternalFD {
public:
    static constexpr const char* kAvailableOpt = "--version";
    using ExternalFD::ExternalFD;
    std::string get_basename() const override { return "httpie"; }
    const char* available_opt() const override { return kAvailableOpt; }
    std::string exe_name() const override { return "http"; }
    std::vector<std::string> make_cmd(const std::string& tmpfilename,
                                      const Value& info_dict) override;
};

class FFmpegFD : public ExternalFD {
public:
    using ExternalFD::ExternalFD;
    std::string get_basename() const override { return "ffmpeg"; }
    std::vector<std::string> supported_protocols() const override;
    ExternalFeatures supported_features() const override { return {true, true}; }
    bool available() const override;
    bool can_download(const Value& info_dict) const override;

    // Python: can_merge_formats(info_dict, params) classmethod.
    // The static form builds a throwaway FFmpegFD (with the given
    // runner) for the availability probe; the instance form reuses this.
    bool can_merge_formats(const Value& info_dict) const;
    static bool can_merge_formats(const Value& info_dict, const Value& params,
                                  const ProcessRunner& runner);

    int call_downloader(const std::string& tmpfilename, const Value& info_dict) override;
    // _make_cmd is unused for FFmpegFD (call_downloader builds the
    // ffmpeg command itself); throws if called.
    std::vector<std::string> make_cmd(const std::string& tmpfilename,
                                      const Value& info_dict) override;

    // Build the ffmpeg argument list (without the executable); exposed
    // for tests.  Needs an FFmpegPostProcessor for executable/version.
    std::vector<std::string> ffmpeg_args(const std::string& tmpfilename, const Value& info_dict,
                                         FFmpegPostProcessor& ffpp) const;
};

// rtmp / rtmpe (upstream RtmpFD, rtmpdump).  Delegated to ffmpeg
// instead of rtmpdump: FFmpegFD already carries the RTMP input
// options, the protocol whitelist, the max_filesize watchdog /
// -fs cap and the shared download budget, while rtmpdump would
// need a second external-tool path with an unbounded resume
// loop and no size cap.  Divergences, all explicit errors rather
// than silent drops (see ffmpeg_args):
//  - no .part resume (ffmpeg cannot resume RTMP): an existing
//    non-empty .part with continuedl on is refused; delete it or
//    use --no-continue to restart from scratch;
//  - rtmp_conn is refused: connect-object entries routinely
//    carry auth tickets and ffmpeg only takes them in argv
//    (visible via ps / /proc/<pid>/cmdline);
//  - URL userinfo in url / tc_url / player_url / page_url is
//    refused for the same reason;
//  - a configured proxy is refused: ffmpeg's HTTP_PROXY env does
//    not apply to the RTMP protocol, so honouring it silently
//    would connect directly;
//  - rtmp_protocol must agree with the URL scheme (ffmpeg
//    derives the variant from the scheme; it cannot override);
//  - rtmp_real_time maps to ffmpeg -re (native frame rate).
// get_basename() stays "ffmpeg" so --downloader-args ffmpeg:...
// and the error messages name the tool that actually runs.
class RtmpFD : public FFmpegFD {
public:
    using FFmpegFD::FFmpegFD;
    std::string fd_name() const override { return "rtmp"; }
    std::vector<std::string> supported_protocols() const override {
        return {"rtmp", "rtmpe", "rtmp_ffmpeg"};
    }
    bool real_download(const std::string& filename,
                       const Value& info_dict) override;
};

// ffmpeg -cookies scoping. Older releases ignore the "secure"
// attribute and treat a cookie without a domain attribute as
// unscoped (sent to every host); the fix is verified in 9.1 and
// backported to the 8.1.4 point release, so scoped form is used
// for >= 9.1 releases and the 8.1.x line from 8.1.4 on (patch
// parsed, not just major.minor). Pre-releases (9.1-rc1, 9.1~rc1,
// 9.1rc1), git/snapshot builds and anything unparseable are
// treated as unscoped. The banner alone is not enough:
// lavf_runtime (the libavformat runtime version from the
// banner) must be present and prove the loaded library
// carries the fix -- at least the banner's generation (8.x
// ships libavformat 62, 9.x ships 63: a 62.x runtime under a
// 9.1 banner is a swapped-in old libavformat) and at least
// the release that first carried the fix in its generation,
// as a full (major, minor, micro) tuple (62.12.104 for the
// 8.1.4 backport -- 8.1.0-8.1.3 shipped 62.12.100-103, so
// the micro decides -- and 63.16.100 for 9.1), so a
// same-generation downgrade does not inherit the banner's
// verdict either. Generations above 63 branched after the
// fix and carry no floor beyond their major. A missing,
// micro-less or unparseable runtime is unscoped, never a
// pass; the runtime also never promotes an unscoped banner
// on its own.
bool ffmpeg_supports_scoped_cookies(
    const std::optional<std::string>& version,
    const std::optional<std::string>& lavf_runtime = std::nullopt);

struct FfmpegCookieString {
    std::string str;  // CRLF-joined Set-Cookie lines, may be empty
    int dropped = 0;  // cookies withheld, all reasons
    int dropped_unrepresentable = 0;
    int dropped_expired = 0;
    int dropped_secure_unscoped = 0;   // Secure on old ffmpeg
    int dropped_host_only_unscoped = 0;  // suffix/IP host-only, old ffmpeg
    // A Secure cookie was included in the unscoped form because
    // the caller restricts the input to https only (protocol
    // whitelist without http): the caller must apply that
    // restriction or the cookie could ride a plain-http redirect.
    bool included_secure_unscoped = false;
};
// Build the -cookies argument without widening any cookie's
// scope. scoped=true is the verified form (Secure attribute,
// host-only by omitting domain); scoped=false is the safe form
// for older/unknown ffmpeg: Secure cookies are withheld (they
// would be sent over plain http) unless https_only_input is set
// (the caller then whitelists https only for this input, so no
// plain-http request can carry them), host-only cookies get
// their domain back (widening only to that domain's
// subdomains, as before host-only support) unless the domain
// is a public suffix or an IP literal, in which case they are
// withheld too (domain= would reach every sibling / x.127).
// Public-suffix judgement is the jar's complete embedded PSL
// (is_public_suffix_domain), shared, not a partial list.
// Expired cookies are withheld; a future expiry is passed as
// an Expires attribute. Exposed for tests.
FfmpegCookieString build_ffmpeg_cookies(
    const std::vector<Cookie>& cookies, bool scoped,
    bool https_only_input = false);

// _BY_NAME / list_external_downloaders / get_external_downloader.
std::vector<std::string> list_external_downloaders();
// Name -> basename ('curl', 'axel', 'wget', 'aria2c', 'httpie',
// 'ffmpeg'), or nullopt when unsupported.  Exact basename/EXE_NAME,
// else a token-boundary match ("my-curl-thing"); bare substrings
// ("mycurlfoo") do not match, unlike Python's substring fallback.
std::optional<std::string> get_external_downloader_name(const std::string& external_downloader);

}  // namespace ytdlp
