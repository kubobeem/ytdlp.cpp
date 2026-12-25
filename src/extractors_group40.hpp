// Site extractors, group 40: RadioFrance (radiofrance.py) +
// Tencent (tencent.py) + ESPN (espn.py).
// See extractor_base.hpp / extractors_group1.hpp for the conventions.
// Deviations from Python are noted at each extractor. Hardcoded
// secrets (Tencent cKey AES key/IV, ESPN API keys / AdobePass
// software statement / DTC refresh token) are not transcribed;
// placeholders are used instead.
//
// Registration order is load-bearing in two places (see .cpp):
// FranceCulture before RadioFrancePodcast, and ESPN/WatchESPN
// before ESPNArticle. Do not sort by ie_key.
#pragma once

#include <memory>
#include <vector>

#include "extractor_base.hpp"

namespace ytdlp {

void register_group40_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);

}  // namespace ytdlp
