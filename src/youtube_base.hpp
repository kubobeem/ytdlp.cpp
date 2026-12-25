// YouTube base helpers (2026-12-25): port of the pure/static parts of
// yt_dlp/extractor/youtube/_base.py (YoutubeBaseInfoExtractor helpers
// + client-name splitting). Network/auth/Innertube call paths
// (_call_api, _extract_response, login, ytcfg download) are NOT here;
// they land with YoutubeTab/Youtube. Deviation: extract_relative_time
// returns a unix timestamp for a caller-supplied "now" instead of a
// datetime, so fixtures are deterministic.
#pragma once
#include <optional>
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
}  // namespace ytdlp
