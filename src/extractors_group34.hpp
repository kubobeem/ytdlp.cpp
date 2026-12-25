// Site extractors, group 34: NRK (nrk.py) + Rai (rai.py).
// See extractor_base.hpp / extractors_group1.hpp for the conventions.
// Deviations from Python are noted at each extractor (fetcher status
// limitations, geo plumbing, eager pagination).
#pragma once

#include <memory>
#include <vector>

#include "extractor_base.hpp"

namespace ytdlp {

void register_group34_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);

}  // namespace ytdlp
