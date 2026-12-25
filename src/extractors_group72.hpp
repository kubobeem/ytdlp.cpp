// Site extractors, group 72 (2026-12-25): TubeTuGraz, TubeTuGrazSeries,
// Omnyfm, OmnyfmPlaylist, OmnyfmShow, WykopDig, WykopDigComment,
// WykopPost, WykopPostComment.
#pragma once
#include <memory>
#include <vector>
#include "extractor_base.hpp"
namespace ytdlp {
void register_group72_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);
}  // namespace ytdlp
