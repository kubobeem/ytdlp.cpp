// Site extractors, group 38: PolskieRadio (polskieradio.py) +
// Rutube (rutube.py) + Weverse (weverse.py).
// See extractor_base.hpp / extractors_group1.hpp for the conventions.
// Deviations from Python are noted at each extractor. Hardcoded
// secrets (PolskieRadio lp3 x-api-key, Weverse signing key / OAuth
// secret) are not transcribed; placeholders are used instead.
//
// Registration order is load-bearing in two places (see .cpp):
// PolskieRadioLegacy before PolskieRadioCategory, and Rutube before
// RutubeEmbed. Do not sort by ie_key.
#pragma once

#include <memory>
#include <vector>

#include "extractor_base.hpp"

namespace ytdlp {

void register_group38_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);

}  // namespace ytdlp
