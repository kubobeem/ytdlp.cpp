// Site extractors, group 70 (2026-12-25): TV2, TV2Article, Katsomo,
// MTVUutisetArticle, Rozhlas, RozhlasVltava, MujRozhlas, SVTPlay,
// SVTSeries, SVTPage.
#pragma once
#include <memory>
#include <vector>
#include "extractor_base.hpp"
namespace ytdlp {
void register_group70_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);
}  // namespace ytdlp
