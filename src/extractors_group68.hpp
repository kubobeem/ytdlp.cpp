// Site extractors, group 68 (2026-12-25): TenPlay, TenPlaySeason,
// TVPlay, TVPlayHome, FC2, FC2Embed, FC2Live, Newgrounds,
// NewgroundsPlaylist, NewgroundsUser, TVer, TVerOlympic.
#pragma once
#include <memory>
#include <vector>
#include "extractor_base.hpp"
namespace ytdlp {
void register_group68_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);
}  // namespace ytdlp
