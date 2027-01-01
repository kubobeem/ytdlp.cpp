// YouTube base helpers (2026-12-25): port of the pure/static parts of
// yt_dlp/extractor/youtube/_base.py (YoutubeBaseInfoExtractor helpers
// + client-name splitting), plus the auth decision parts at the
// bottom (_perform_login / _youtube_cookies / _youtube_login_hint /
// initialize / mark_watched; no real login, no credentials).
// Network/Innertube call paths (_call_api, _extract_response, ytcfg
// download) are NOT here. Deviation: extract_relative_time
// returns a unix timestamp for a caller-supplied "now" instead of a
// datetime, so fixtures are deterministic.
#pragma once
#include <functional>
#include <memory>
#include <optional>
#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>
#include "extractor_common.hpp"
namespace ytdlp {

// _split_innertube_client: (variant-or-full, base, variant-or-nullopt)
struct InnertubeClientSplit {
  std::string first;
  std::string base;
  std::optional<std::string> variant;
};
InnertubeClientSplit youtube_split_innertube_client(const std::string& name);
std::string youtube_short_client_name(const std::string& name);

std::optional<std::string> youtube_ucid_or_none(const std::string& ucid);
std::optional<std::string> youtube_handle_or_none(const std::string& handle);
std::optional<std::string> youtube_handle_from_url(const std::string& url);
std::optional<std::string> youtube_ucid_from_url(const std::string& url);
bool youtube_is_music_url(const std::string& url);

// _get_text: paths are key chains; empty path list means data itself.
std::optional<std::string> youtube_get_text(
    const Value& data,
    const std::vector<std::vector<std::string>>& paths = {},
    std::optional<size_t> max_runs = std::nullopt);
// _get_count
std::optional<long long> youtube_get_count(
    const Value& data,
    const std::vector<std::vector<std::string>>& paths = {});
// _extract_thumbnails: paths lead to objects holding final_key list.
Value youtube_extract_thumbnails(
    const Value& data,
    const std::vector<std::vector<std::string>>& paths = {},
    const std::string& final_key = "thumbnails");

// BadgeType names as strings (enum order in _base.py).
std::vector<std::string> youtube_extract_badges(const Value& badge_list);
bool youtube_has_badge(const std::vector<std::string>& badges,
                       const std::string& badge_type);

// _extract_alerts: (type, message) pairs.
std::vector<std::pair<std::string, std::string>> youtube_extract_alerts(
    const Value& data);

// Continuation helpers. Return nullopt where upstream returns None.
Value youtube_build_api_continuation_query(
    const std::string& continuation,
    const std::optional<std::string>& ctp = std::nullopt);
std::optional<Value> youtube_extract_next_continuation_data(
    const Value& renderer);
std::optional<Value> youtube_extract_continuation_ep_data(
    const Value& continuation_ep);
std::optional<Value> youtube_extract_continuation(const Value& renderer);

// extract_relative_time / _parse_time_text (now = unix seconds).
std::optional<long long> youtube_extract_relative_time(
    const std::string& text, long long now);
std::optional<long long> youtube_parse_time_text(const std::string& text,
                                                 long long now);
// _extract_visitor_data / _extract_data_sync_id /
// _parse_data_sync_id / _extract_delegated_session_id /
// _extract_user_session_id (args = response and/or ytcfg
// values, searched in order). The extractor-args override
// (youtube:visitor_data= / data_sync_id=) is the caller's
// job, like the configuration lookup upstream.
std::optional<std::string> youtube_extract_visitor_data(
    const std::vector<Value>& args);
std::optional<std::string> youtube_extract_data_sync_id(
    const std::vector<Value>& args);
std::pair<std::optional<std::string>, std::optional<std::string>>
youtube_parse_data_sync_id(
    const std::optional<std::string>& data_sync_id);
std::optional<std::string> youtube_extract_delegated_session_id(
    const std::vector<Value>& args);
std::optional<std::string> youtube_extract_user_session_id(
    const std::vector<Value>& args);
// Extractor-args override resolution (youtube:visitor_data= /
// data_sync_id=, casesense) ahead of extraction, plus the
// X-Goog-Visitor-Id header value from generate_api_headers.
std::optional<std::string> youtube_resolve_visitor_data(
    const Value& params, const std::vector<Value>& args);
std::optional<std::string> youtube_resolve_data_sync_id(
    const Value& params, const std::vector<Value>& args);
std::optional<std::pair<std::string, std::string>>
youtube_visitor_id_header(
    const Value& params, const Value& ytcfg,
    const std::optional<std::string>& explicit_visitor_data);
// INNERTUBE_CLIENTS after build_innertube_clients() (15 clients,
// insertion order preserved; PO-token policies as plain objects
// with protocol keys https/dash/hls). Deep copy each call, like
// _get_default_ytcfg's copy.deepcopy.
Value youtube_innertube_clients();
std::vector<std::string> youtube_innertube_client_names();
// _get_requested_clients' allowed_clients: non-'_' clients sorted
// by priority descending (stable: table order within a priority).
std::vector<std::string> youtube_allowed_innertube_clients();
bool youtube_is_innertube_client(const std::string& client);

// _extract_session_index / _extract_client_name /
// _extract_client_version / _select_api_hostname. Client
// name/version fall back to the default client's table entry
// (_ytcfg_get_safe), so they only return nullopt when the
// default client itself is unknown.
std::optional<long long> youtube_extract_session_index(
    const std::vector<Value>& args);
std::optional<std::string> youtube_extract_client_name(
    const Value& ytcfg, const std::string& default_client = "web");
std::optional<std::string> youtube_extract_client_version(
    const Value& ytcfg, const std::string& default_client = "web");
std::string youtube_select_api_hostname(
    const Value& params,
    const std::optional<std::string>& req_api_hostname,
    const std::string& default_host);
// generate_api_headers, full port incl. cookie-auth headers.
// sid_cookies maps cookie name -> value (SAPISID /
// __Secure-1PAPISID / __Secure-3PAPISID); timestamp is unix
// seconds for the SAPISIDHASH (caller-injected, upstream uses
// round(time.time())). X-Goog-AuthUser is stringified (upstream
// keeps the int; filter_dict keeps 0, so "0" is emitted).
// Values containing CR/LF are dropped (header-injection guard;
// upstream has no such filter -- deliberate deviation).
struct YoutubeApiHeaderOptions {
  Value params = Value::object({});
  std::optional<Value> ytcfg;
  std::optional<std::string> delegated_session_id;
  std::optional<std::string> user_session_id;
  std::optional<long long> session_index;
  std::optional<std::string> visitor_data;
  std::optional<std::string> api_hostname;
  std::string default_client = "web";
  std::map<std::string, std::string> sid_cookies;
  long long timestamp = 0;
};
std::map<std::string, std::string> youtube_generate_api_headers(
    const YoutubeApiHeaderOptions& options);
// Legacy 4-arg form: default_host is treated as api_hostname
// (extractor-arg innertube_host still wins, upstream order).
std::map<std::string, std::string> youtube_generate_api_headers(
    const Value& params, const Value& ytcfg,
    const std::optional<std::string>& visitor_data,
    const std::string& default_host);
// _make_sid_authorization user-session overload (the
// additional_parts overload is declared below).
std::string youtube_make_sid_authorization(
    const std::string& scheme, const std::string& sid,
    const std::string& origin,
    const std::optional<std::string>& user_session_id,
    long long timestamp);
// _extract_context: ytcfg INNERTUBE_CONTEXT if present, else the
// default client's; hl/timeZone/utcOffsetMinutes enforced on an
// existing client object only (a context without "client" is
// returned untouched, matching upstream's detached default {}).
Value youtube_extract_context(const Value& ytcfg,
                              const std::string& preferred_lang,
                              const std::string& default_client = "web");
// _fix_embedded_ytcfg / _skipped_webpage_data /
// _extract_signature_timestamp (ytcfg STS part only).
Value youtube_fix_embedded_ytcfg(Value ytcfg);
std::set<std::string> youtube_skipped_webpage_data(
    const Value& params, const std::string& player_js_version);
std::optional<long long> youtube_extract_signature_timestamp(
    const Value& ytcfg,
    const std::optional<std::string>& sts_override);
// extract_ytcfg / extract_yt_initial_data.
Value youtube_extract_ytcfg(const std::string& webpage);
std::optional<Value> youtube_extract_yt_initial_data(
    const std::string& webpage);
// PO token policy model (pure decision data only; no token
// fetching and no credential handling). Mirrors upstream
// _PoTokenContext / StreamingProtocol / BasePoTokenPolicy and
// the per-client INNERTUBE_CLIENTS policy table, including the
// build_innertube_clients defaults for clients/protocols with
// no explicit policy (all flags false).
enum class YoutubePoTokenContext { Player, Gvs, Subs };
enum class YoutubeStreamingProtocol { Https, Dash, Hls };
std::string youtube_po_token_context_name(YoutubePoTokenContext context);
std::string youtube_streaming_protocol_name(
    YoutubeStreamingProtocol protocol);
struct YoutubePoTokenPolicy {
  bool required = false;
  bool recommended = false;
  bool not_required_for_premium = false;
  // GVS only upstream; always false for player/subs policies.
  bool not_required_with_player_token = false;
  bool operator==(const YoutubePoTokenPolicy& o) const {
    return required == o.required && recommended == o.recommended &&
           not_required_for_premium == o.not_required_for_premium &&
           not_required_with_player_token == o.not_required_with_player_token;
  }
};
struct YoutubeClientPoTokenPolicies {
  std::map<YoutubeStreamingProtocol, YoutubePoTokenPolicy> gvs;
  YoutubePoTokenPolicy player;
  YoutubePoTokenPolicy subs;
};
// Policy table for one innertube client name. Unknown clients
// get the upstream defaults (every flag false), matching
// build_innertube_clients setdefault behaviour.
YoutubeClientPoTokenPolicies youtube_client_po_token_policies(
    const std::string& client);
YoutubePoTokenPolicy youtube_gvs_po_token_policy(
    const std::string& client, YoutubeStreamingProtocol protocol);
// Effective "required" after premium/player-token exemptions
// (upstream gvs_pot_required for GVS; subs use the premium
// exemption plus the xpe/xpv experiment markers).
bool youtube_gvs_pot_required(const YoutubePoTokenPolicy& policy,
                              bool is_premium_subscriber,
                              bool has_player_token);
bool youtube_subs_pot_required(const YoutubePoTokenPolicy& policy,
                               bool is_premium_subscriber,
                               const std::vector<std::string>& exp_values);
// The `required=` argument upstream passes to fetch_po_token:
// effective requirement OR recommended (player/subs/GVS alike).
bool youtube_pot_fetch_required_arg(bool effective_required,
                                    const YoutubePoTokenPolicy& policy);
// _fetch_po_token policy gate (pure part): the fetch_pot
// extractor-arg is normalised to never/auto/always (anything
// else, including empty, behaves as auto; the value reaches
// here already lowercased by _configuration_arg, matching
// upstream, so the comparison itself is case-sensitive).
// never always skips the external provider call; auto skips
// it unless required_arg (effective requirement OR
// recommended, see youtube_pot_fetch_required_arg); always
// always calls the provider. This gate sits *after* the
// config-token lookup upstream (fetch_po_token returns a
// configured token before _fetch_po_token runs), so it must
// only gate the external provider boundary, never a cached
// or configured token.
enum class YoutubeFetchPotDecision {
  SkipNever,        // fetch_pot=never
  SkipNotRequired,  // fetch_pot=auto and not required
  Fetch,            // call the external provider
};
struct YoutubeFetchPotPolicy {
  std::string normalized;  // "never" / "auto" / "always"
  YoutubeFetchPotDecision decision;
  bool allowed() const {
    return decision == YoutubeFetchPotDecision::Fetch;
  }
};
YoutubeFetchPotPolicy youtube_fetch_po_token_policy(
    const std::string& fetch_pot_arg, bool required_arg);
bool youtube_fetch_pot_allowed(const std::string& fetch_pot_arg,
                               bool required_arg);
// Policy as a plain Value object (for embedding in a built
// client ytcfg under GVS_/PLAYER_/SUBS_PO_TOKEN_POLICY).
Value youtube_po_token_policy_value(const YoutubePoTokenPolicy& policy);

// build_innertube_clients defaults/priority for one client
// config, including PO token policy objects as Value data.
// Priority is 10 * qualities(tv,web,mweb,android,ios reversed)
// of the base client, so visionos/unknown bases get -10.
Value youtube_build_innertube_client(const std::string& client,
                                     Value ytcfg);
// _generate_audio_pivot_params / _preferred_lang.
// preferred_lang returns nullopt when unset or unsupported
// (upstream raises for unsupported; caller reports).
std::string youtube_generate_audio_pivot_params(
    const std::string& video_id);
std::optional<std::string> youtube_preferred_lang(const Value& params);
bool youtube_supported_lang_code(const std::string& code);
// _report_alerts classification: (warnings, fatal error).
struct YoutubeAlertReport {
  std::vector<std::string> warnings;
  std::optional<std::string> error;
};
YoutubeAlertReport youtube_report_alerts(
    const std::vector<std::pair<std::string, std::string>>& alerts,
    bool fatal = true);
YoutubeAlertReport youtube_extract_and_report_alerts(
    const Value& data, bool fatal = true);
// _get_default_ytcfg / _get_innertube_host / _ytcfg_get_safe.
// Unknown client: upstream raises KeyError; here null Value /
// empty string. _ytcfg_get_safe falls back on any falsy value
// (upstream `or`), not just missing.
Value youtube_get_default_ytcfg(const std::string& client = "web");
std::string youtube_get_innertube_host(const std::string& client = "web");
Value youtube_ytcfg_get_safe(const Value& ytcfg,
                             const std::vector<std::string>& path,
                             const std::string& default_client = "web");
// _download_ytcfg pure parts: where/what to fetch (nullopt =
// upstream returns {} without fetching: unknown/non-webpage
// client, or REQUIRE_AUTH while unauthenticated), and the
// post-download fixups (embedded thirdParty, tv appInstallData
// removal while unauthenticated). Network stays the caller's.
struct YoutubeYtcfgDownloadPlan {
  std::string url;
  std::map<std::string, std::string> headers;
  std::string note;
};
std::optional<YoutubeYtcfgDownloadPlan> youtube_ytcfg_download_plan(
    const std::string& client, const std::string& video_id,
    bool authenticated);
Value youtube_finalize_downloaded_ytcfg(const std::string& client,
                                        Value ytcfg,
                                        bool authenticated);
// _check_login_required / skip_webpage predicates.
bool youtube_login_required(bool login_required_flag,
                            bool authenticated);
bool youtube_skip_webpage(const std::vector<std::string>& skip_args);
// _initialize_consent / _initialize_pref pure parts.
bool youtube_should_set_consent(bool has_auth_cookies,
                                const std::string& socs_value);
std::string youtube_pref_cookie_value(const std::string& existing,
                                      const std::string& lang);
// _has_auth_cookies predicate (names only, no values; the map
// overload also requires a non-empty SID value, like upstream).
bool youtube_has_auth_cookies(
    const std::vector<std::string>& cookie_names);
bool youtube_has_auth_cookie_values(
    const std::map<std::string, std::string>& cookies);
std::string youtube_login_hint(const std::string& cookie_hint);
// _download_ytcfg client -> page URL (nullopt = unknown client,
// upstream returns {} without downloading).
std::optional<std::string> youtube_download_ytcfg_url(
    const std::string& client, const std::string& video_id);
// _initialize_cookie_auth decision: passed_auth_cookies + debug line.
struct YoutubeCookieAuthInit {
  bool passed_auth_cookies = false;
  std::optional<std::string> debug;
};
YoutubeCookieAuthInit youtube_initialize_cookie_auth(bool has_auth_cookies);
// _get_sid_cookies over a name->value map (values caller-supplied;
// SAPISID falls back to __Secure-3PAPISID like upstream).
struct YoutubeSidCookies {
  std::optional<std::string> sapisid;
  std::optional<std::string> sapisid_1p;
  std::optional<std::string> sapisid_3p;
};
YoutubeSidCookies youtube_get_sid_cookies(
    const std::map<std::string, std::string>& cookies);
// _make_sid_authorization with injected timestamp (seconds).
// additional_parts keeps insertion order (upstream dict order).
std::string youtube_make_sid_authorization(
    const std::string& scheme, const std::string& sid,
    const std::string& origin,
    const std::vector<std::pair<std::string, std::string>>&
        additional_parts,
    long long timestamp);
// _get_sid_authorization_header over injected cookies/timestamp;
// nullopt when no SID cookie is present.
std::optional<std::string> youtube_get_sid_authorization_header(
    const std::map<std::string, std::string>& cookies,
    const std::string& origin,
    const std::optional<std::string>& user_session_id,
    long long timestamp);
// _generate_cookie_auth_headers assembly (auth header value and
// session fields injected; header values with CR/LF are dropped --
// security boundary, upstream relies on the HTTP layer).
std::map<std::string, std::string> youtube_generate_cookie_auth_headers(
    const std::optional<std::string>& delegated_session_id,
    const std::optional<long long>& session_index,
    const std::optional<std::string>& authorization,
    const std::string& origin, bool logged_in);
// _download_webpage_with_retries retry decision: network errors
// retry except HTTP statuses in retry_on_status (default 403/429,
// which break out immediately upstream).
bool youtube_download_should_retry(bool is_network_error, bool is_http_error,
                                   int http_status,
                                   const std::vector<int>& retry_on_status);

// ---- YouTube authentication, pure/decision parts ----
// Port of YoutubeBaseInfoExtractor._perform_login /
// _youtube_cookies / _youtube_login_hint / is_authenticated /
// _check_login_required / _real_initialize (pref+consent+cookie
// auth) and YoutubeIE._mark_watched + InfoExtractor.mark_watched
// gating. No real login and no credential value is ever taken:
// the password is not an input anywhere below, and messages
// never embed the username. Cookie scope is decided by the jar
// for exactly https://www.youtube.com (host-only, secure and
// domain matching in cookies_jar.cpp), so cookies scoped to any
// other origin are invisible here, as upstream.
class YoutubeDLCookieJar;

// InfoExtractor._login_hint. method: nullopt = None (""), else
// "any" / "password" / "cookies" / "session_cookies"; any other
// value throws std::invalid_argument (upstream: KeyError).
std::string youtube_login_hint_for_method(
    const std::optional<std::string>& method,
    const std::string& netrc_machine = "youtube");
// _youtube_login_hint, exact text.
std::string youtube_login_hint();

// _perform_login decision, behind initialize()'s gate (login is
// only attempted with a truthy username from params/netrc):
// nullopt/empty username -> kNotAttempted; "oauth" prefix ->
// kOAuthError (ExtractorError, expected=True upstream); anything
// else -> kPasswordWarning (report_warning upstream).
enum class YoutubePerformLoginAction {
  kNotAttempted,
  kOAuthError,
  kPasswordWarning,
};
struct YoutubePerformLoginDecision {
  YoutubePerformLoginAction action =
      YoutubePerformLoginAction::kNotAttempted;
  std::string message;  // empty for kNotAttempted
};
YoutubePerformLoginDecision youtube_perform_login_decision(
    const std::optional<std::string>& username);

// _youtube_cookies: name -> value for https://www.youtube.com.
// A valueless cookie maps to "" (present, like upstream's
// SimpleCookie membership test); duplicate names: the jar keeps
// one entry per (name, bare domain, path), and the last one the
// jar would send wins.
std::map<std::string, std::string> youtube_cookies(
    const YoutubeDLCookieJar& jar, long long now_seconds = -1);
// is_authenticated / _has_auth_cookies over the jar or a
// _youtube_cookies map.
bool youtube_is_authenticated(const YoutubeDLCookieJar& jar,
                              long long now_seconds = -1);
bool youtube_is_authenticated(
    const std::map<std::string, std::string>& cookies);
// _check_login_required: the ExtractorError message when login
// is required but absent, else nullopt.
std::optional<std::string> youtube_check_login_required(
    bool login_required_flag, bool authenticated);
// _request_webpage cookie-rotation warning decision.
std::optional<std::string> youtube_cookie_rotation_warning(
    bool passed_auth_cookies, bool has_auth_cookies_now);

// initialize() + _real_initialize() auth sequence over a jar:
// _perform_login decision from params["username"] (OAuth ->
// error, password -> warning; netrc params without a username
// -> explicit not-supported warning instead of upstream's netrc
// read, which is not ported), then _initialize_pref (PREF on
// .youtube.com, non-secure like upstream), _initialize_consent
// (SOCS=CAI, secure, only when unauthenticated and not already
// consented), _initialize_cookie_auth, _check_login_required.
// An unsupported youtube:lang= is an error, like upstream's
// _preferred_lang. The caller surfaces warnings/debug and
// throws ExtractorError(error, expected=true).
struct YoutubeAuthInit {
  bool passed_auth_cookies = false;
  bool authenticated = false;
  std::optional<std::string> debug;
  std::optional<std::string> error;
  std::vector<std::string> warnings;
};
YoutubeAuthInit youtube_initialize_auth(YoutubeDLCookieJar& jar,
                                        const Value& params,
                                        bool login_required_flag,
                                        long long now_seconds = -1);
// Extractor-side wrapper: a null jar becomes a fresh empty one
// (unauthenticated), warnings go to warn (may be empty), and
// an init error throws ExtractorError(expected=true).
YoutubeAuthInit youtube_initialize_auth_ctx(
    std::shared_ptr<YoutubeDLCookieJar>& jar, const Value& params,
    bool login_required_flag,
    const std::function<void(const std::string&)>& warn);

// InfoExtractor.mark_watched gating for YouTube
// (supports_login() is true: _NETRC_MACHINE='youtube'):
// mark_watched param truthy AND (username param present --
// even empty, upstream tests `is not None` -- OR cookies
// passed: cookiefile / cookiesfrombrowser param present and
// non-null).
bool youtube_mark_watched_gate(const Value& params);
// Why the gate stayed shut while mark_watched was requested
// (explicit warning instead of upstream's silent no-op), or
// nullopt when not requested / gate open.
std::optional<std::string> youtube_mark_watched_skip_warning(
    const Value& params);

// YoutubeIE._mark_watched plan: the videostats requests in
// upstream order, stopping at the first missing/invalid
// baseUrl with its warning (earlier requests still stand).
// cpn is injected (16 chars from the upstream alphabet; see
// youtube_generate_cpn). Hardening deviation: a baseUrl that
// is not https on youtube.com / *.youtube.com is treated as
// missing, so account cookies can never be carried to another
// origin by a crafted player response.
struct YoutubeMarkWatchedStep {
  std::string url;      // empty when warning is set
  std::string note;     // "Marking [fully ]watched"
  std::optional<std::string> warning;
};
std::vector<YoutubeMarkWatchedStep> youtube_mark_watched_plan(
    const std::vector<Value>& player_responses,
    const std::string& cpn);
// cpn from 16 random bytes: alphabet[byte & 63], like upstream
// random.randint(0, 256) & 63.
std::string youtube_generate_cpn(const unsigned char bytes[16]);
}  // namespace ytdlp
