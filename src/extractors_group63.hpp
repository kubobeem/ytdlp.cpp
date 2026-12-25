// Site extractors, group 63 (2026-12-25): TBS, AdultSwim, Telecinco,
// TennisTV, Locipo, LocipoPlaylist, Shahid, ShahidShow, AmazonStore,
// AmazonReviews, ScrippsNetworksWatch.
#pragma once
#include <memory>
#include <vector>
#include "extractor_base.hpp"
namespace ytdlp {
void register_group63_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);
}  // namespace ytdlp
