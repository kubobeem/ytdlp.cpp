// Site extractors, name-based batch 1: RtlNl (rtlnl.py) +
// FourTube (fourtube.py) + LinkedIn (linkedin.py) +
// Mxplayer (mxplayer.py) + Rokfin (rokfin.py). Integration assigns
// the group number later. See extractor_base.hpp for conventions.
// Deviations noted at each extractor; no hardcoded secrets
// transcribed (LinkedIn JSESSIONID is a placeholder stub).
// Registration order is load-bearing within rtlnl, linkedin and
// mxplayer (see .cpp); do not sort by ie_key.
#pragma once

#include <memory>
#include <vector>

#include "extractor_base.hpp"

namespace ytdlp {

void register_rtlnl_fourtube_linkedin_mxplayer_rokfin_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);

}  // namespace ytdlp
