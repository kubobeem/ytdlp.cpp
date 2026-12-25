// Site extractors, group 36: NBC (nbc.py; NBCIE is NOT here, already
// ported in group23) + SkyIt (skyit.py).
// See extractor_base.hpp / extractors_group1.hpp for the conventions.
// Deviations from Python are noted at each extractor. Hardcoded
// secrets (AdobePass software statement, SkyIt _TOKEN_MAP) are not
// transcribed; placeholders are used instead.
#pragma once

#include <memory>
#include <vector>

#include "extractor_base.hpp"

namespace ytdlp {

void register_group36_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);

}  // namespace ytdlp
