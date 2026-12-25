// Site extractors, name-based batch 6 (20 classes registered;
// caracoltv already in group19 and daum DaumList is a base, so
// neither is re-registered). Integration assigns the group
// number later. See extractor_base.hpp for conventions.
// Deviations noted at each extractor; no hardcoded secrets
// transcribed (placeholders where upstream has key material).
// Registration order is load-bearing: Teachable before
// TeachableCourse, and UnsupportedURL ('.*') must be last in
// the whole registry, after Generic. Do not sort by ie_key.
#pragma once

#include <memory>
#include <vector>

#include "extractor_base.hpp"

namespace ytdlp {

void register_roosterteeth_spwn_teachable_teamcoco_wrestleuniverse_amp_anvato_aws_caracoltv_common_daum_go_goplay_naver_reddit_rtp_slideslive_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);

}  // namespace ytdlp
