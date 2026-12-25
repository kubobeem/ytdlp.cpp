// YouTube redirect extractors (2026-12-25): port of
// yt_dlp/extractor/youtube/_redirect.py concrete classes.
// YoutubeFeedsInfoExtractor is an abstract base (no _VALID_URL) and is
// not registered, matching upstream. Targets YoutubeTab (not yet
// ported) by ie_key string only, per ARCHITECTURE.md separation.
#pragma once
#include <memory>
#include <vector>
#include "extractor_base.hpp"
namespace ytdlp {
void register_youtube_redirect_extractors(
    std::vector<std::shared_ptr<InfoExtractor>>& out);
}  // namespace ytdlp
