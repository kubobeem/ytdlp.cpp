// Site extractors, name-based batch 4: RedGifs, RTVCPlay,
// Safari, Weibo, Wistia, AbemaTV, ArchiveOrg,
// YoutubeWebArchive, CBS, ParamountPressExpress (21 classes).
// Integration assigns the group number later. See
// extractor_base.hpp for conventions. Deviations noted at each
// extractor; no hardcoded secrets transcribed. Registration
// order is load-bearing within rtvcplay/safari; do not sort
// by ie_key.
#pragma once

#include <memory>
#include <vector>

#include "extractor_base.hpp"

namespace ytdlp {

void register_redgifs_rtvcplay_safari_weibo_wistia_abematv_archiveorg_cbs_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);

}  // namespace ytdlp
