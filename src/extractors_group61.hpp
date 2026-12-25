// Site extractors, group 61 (2026-12-25): N1InfoAsset, N1Info,
// Globo, GloboArticle, Tvw, TvwNews, TvwTvChannels, HuyaLive,
// HuyaVideo, LifeNews, LifeEmbed.
#pragma once
#include <memory>
#include <vector>
#include "extractor_base.hpp"
namespace ytdlp {
void register_group61_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);
}  // namespace ytdlp
