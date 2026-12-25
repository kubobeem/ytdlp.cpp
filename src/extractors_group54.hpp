// Site extractors, group 54 (2026-12-25): Mx3, Mx3Neo, Mx3Volksmusik, Minds, MindsChannel, MindsGroup,
// RadLive, RadLiveSeason, RadLiveChannel, Likee, LikeeUser. Deviations inline.
#pragma once
#include <memory>
#include <vector>
#include "extractor_base.hpp"
namespace ytdlp {
void register_group54_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);
}  // namespace ytdlp
