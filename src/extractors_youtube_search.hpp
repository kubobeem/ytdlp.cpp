// YouTube search/notifications (2026-12-25): port of
// yt_dlp/extractor/youtube/_search.py (3 classes) and
// _notifications.py (1 class). YoutubeTabBaseInfoExtractor._search_results
// and the Innertube notification menu fetch are not ported yet, so
// entries are empty; query/title/section/params logic and the
// notificationRenderer parsing are faithful. Deviation noted here.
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
