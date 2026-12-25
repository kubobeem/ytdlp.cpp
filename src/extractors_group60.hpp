// Site extractors, group 60 (2026-12-25): Streaks, TBSJPEpisode,
// TBSJPProgram, TBSJPPlaylist, NTVCoJpCU, SproutVideo, VidsIo,
// AmericasTestKitchen, AmericasTestKitchenSeason, Peloton, PelotonLive.
#pragma once
#include <memory>
#include <vector>
#include "extractor_base.hpp"
namespace ytdlp {
void register_group60_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);
}  // namespace ytdlp
