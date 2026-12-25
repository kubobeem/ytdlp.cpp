// Site extractors, group 66 (2026-12-25): TarangPlusVideo,
// TarangPlusEpisodes, TarangPlusPlaylist, FrontendMasters,
// FrontendMastersLesson, FrontendMastersCourse, SonyLIV, SonyLIVSeries,
// TedTalk, TedSeries, TedPlaylist, TedEmbed.
#pragma once
#include <memory>
#include <vector>
#include "extractor_base.hpp"
namespace ytdlp {
void register_group66_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);
}  // namespace ytdlp
