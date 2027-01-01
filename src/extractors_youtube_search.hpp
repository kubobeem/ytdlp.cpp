// YouTube search/notifications: port of
// yt_dlp/extractor/youtube/_search.py (3 classes) and
// _notifications.py (1 class). _search_results and
// _notification_menu_entries are wired to the Innertube
// search / notification endpoints through youtube_call_api
// (_call_api + _extract_response: context/headers, visitor
// data, cookie-auth Authorization, innertube_host/key
// extractor-args, alerts, incomplete-data retry), with
// continuation pagination under a 200-page request budget.
// Deviations: no _download_ytcfg webpage fetch (pinned
// default web/web_music client context instead), and a
// repeated-continuation-token guard (upstream _entries has
// one, _search_results does not).
#pragma once
#include <memory>
#include <optional>
#include <vector>
#include "extractor_base.hpp"
namespace ytdlp {
void register_youtube_search_extractors(
    std::vector<std::shared_ptr<InfoExtractor>>& out);
// _extract_notification_renderer, exposed for fixture tests.
// Returns nullopt when upstream would return None.
std::optional<Value> youtube_parse_notification_renderer(const Value& n);
}  // namespace ytdlp
