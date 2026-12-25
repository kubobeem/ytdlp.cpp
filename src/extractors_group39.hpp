// Site extractors, group 39: GameJolt (gamejolt.py, 6 classes),
// JioSaavn (jiosaavn.py, 6 classes), Kuwo (kuwo.py, 6 classes).
// See extractor_base.hpp / extractors_group1.hpp for the conventions.
// Deviations from Python are noted at each extractor.
#pragma once

#include <memory>
#include <vector>

#include "extractor_base.hpp"

namespace ytdlp {

void register_group39_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);

}  // namespace ytdlp
