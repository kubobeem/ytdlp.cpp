// Site extractors, group 42: Facebook (facebook.py) +
// GlobalPlayer (globalplayer.py) + Idagio (idagio.py).
// See extractor_base.hpp / extractors_group1.hpp for the conventions.
// Deviations from Python are noted at each extractor. No hardcoded
// secrets exist upstream in these three files, so no placeholders
// are needed; login/cookie state is stubbed (see .cpp).
//
// Registration order is load-bearing only within Idagio (see .cpp):
// IdagioTrack before IdagioRecording, and IdagioPersonalPlaylist
// before IdagioPlaylist. Facebook and GlobalPlayer patterns are
// mutually disjoint. Do not sort by ie_key.
#pragma once

#include <memory>
#include <vector>

#include "extractor_base.hpp"

namespace ytdlp {

void register_group42_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);

}  // namespace ytdlp
