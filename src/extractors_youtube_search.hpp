// YouTube search/notifications (2026-12-25): port of
// yt_dlp/extractor/youtube/_search.py (3 classes) and
// _notifications.py (1 class). _search_results is wired to the
// Innertube search endpoint with continuation pagination.
// Deviations: no _download_ytcfg webpage fetch (pinned default
// web/web_music client context instead), no cookie-auth headers,
// no innertube_key query param (keyless, like the player path),
// no _extract_response retry/incomplete-data machinery, and a
// repeated-continuation-token guard (upstream _entries has one,
// _search_results does not). The Innertube notification menu
// fetch is not ported yet, so notification entries are empty.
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
