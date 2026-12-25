// Site extractors, group 59 (2026-12-25): Nowness, NownessPlaylist,
// NownessSeries, PiaLive, Corus, GameDevTVDashboard, Steam,
// SteamCommunity, SteamCommunityBroadcast, SevenPlus. Deviations inline.
#pragma once
#include <memory>
#include <vector>
#include "extractor_base.hpp"
namespace ytdlp {
void register_group59_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);
}  // namespace ytdlp
