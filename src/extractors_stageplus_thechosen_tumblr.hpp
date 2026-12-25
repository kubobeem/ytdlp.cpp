// Site extractors, name-based batch 7 (final; 3 classes):
// stageplus + thechosen (TheChosenGroup only; TheChosen is
// already registered) + tumblr. Integration assigns the group
// number later. See extractor_base.hpp for conventions.
// Deviations noted at each extractor; no hardcoded secrets
// transcribed (stageplus access token is a placeholder).
// Registration order: the three patterns are mutually disjoint,
// so intra-batch order is not load-bearing, but all must precede
// Generic/UnsupportedURL. Do not sort by ie_key; manifest
// generation must preserve order.
#pragma once

#include <memory>
#include <vector>

#include "extractor_base.hpp"

namespace ytdlp {

void register_stageplus_thechosen_tumblr_extractors(
    std::vector<std::shared_ptr<InfoExtractor>>& out);

}  // namespace ytdlp
