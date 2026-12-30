// YouTube base helpers (2026-12-25): port of the pure/static parts of
// yt_dlp/extractor/youtube/_base.py (YoutubeBaseInfoExtractor helpers
// + client-name splitting). Network/auth/Innertube call paths
// (_call_api, _extract_response, login, ytcfg download) are NOT here;
// they land with YoutubeTab/Youtube. Deviation: extract_relative_time
// returns a unix timestamp for a caller-supplied "now" instead of a
// datetime, so fixtures are deterministic.
#pragma once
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
// _extract_session_index / _extract_client_name /
// _extract_client_version / _select_api_hostname (ytcfg-only;
// default-ytcfg fallback is the caller's, divergence noted).
std::optional<long long> youtube_extract_session_index(
    const std::vector<Value>& args);
std::optional<std::string> youtube_extract_client_name(
    const Value& ytcfg);
std::optional<std::string> youtube_extract_client_version(
    const Value& ytcfg);
std::string youtube_select_api_hostname(
    const Value& params,
    const std::optional<std::string>& req_api_hostname,
    const std::string& default_host);
// generate_api_headers without cookie-auth headers (those need
// SID cookies; divergence). Empty values are filtered like
// upstream filter_dict.
std::map<std::string, std::string> youtube_generate_api_headers(
    const Value& params, const Value& ytcfg,
    const std::optional<std::string>& visitor_data,
    const std::string& default_host);
// _extract_context: INNERTUBE_CONTEXT with hl/timeZone enforced.
Value youtube_extract_context(const Value& ytcfg,
                              const std::string& preferred_lang);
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
// build_innertube_clients defaults/priority for one client
// config (PO token policy objects are not modelled; divergence).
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
Value youtube_get_default_ytcfg(const std::string& client = "web");
std::string youtube_get_innertube_host(const std::string& client = "web");
Value youtube_ytcfg_get_safe(const Value& ytcfg,
                             const std::vector<std::string>& path,
                             const std::string& default_client = "web");
// _check_login_required / skip_webpage predicates.
bool youtube_login_required(bool login_required_flag,
                            bool authenticated);
bool youtube_skip_webpage(const std::vector<std::string>& skip_args);
// _initialize_consent / _initialize_pref pure parts.
bool youtube_should_set_consent(bool has_auth_cookies,
                                const std::string& socs_value);
std::string youtube_pref_cookie_value(const std::string& existing,
                                      const std::string& lang);
// _has_auth_cookies predicate (names only, no values).
bool youtube_has_auth_cookies(
    const std::vector<std::string>& cookie_names);
std::string youtube_login_hint(const std::string& cookie_hint);
}  // namespace ytdlp
