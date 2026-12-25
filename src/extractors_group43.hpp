// Site extractors, group 43 (overnight 2026-12-24, smallest truly
// unported files first, verified by Python class name against the
// C++ sources): HTML5MediaEmbed, QuotedHTML, IndavideoEmbed,
// NFHSNetwork, LeFigaroVideoEmbed, LeFigaroVideoSection, MDR,
// LibraryOfCongress, OlympicsReplay, Kakao, Medici.
// See extractor_base.hpp for the conventions. Deviations noted inline.
#pragma once

#include <memory>
#include <vector>

#include "extractor_base.hpp"

namespace ytdlp {

void register_group43_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);

}  // namespace ytdlp
