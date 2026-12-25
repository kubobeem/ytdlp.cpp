// Site extractors, group 45 (overnight 2026-12-24): WordpressPlaylistEmbed,
// WordpressMiniAudioPlayerEmbed, ScrippsNetworks, DetikEmbed, Kenh14Video,
// Kenh14Playlist, SportDeutschland, Eurosport, BR, LRTStream, LRTVOD,
// LRTRadio. Deviations noted inline. ScrippsNetworksWatch (AWS signing)
// and TennisTV (login) are not here.
#pragma once
#include <memory>
#include <vector>
#include "extractor_base.hpp"
namespace ytdlp {
void register_group45_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);
}  // namespace ytdlp
