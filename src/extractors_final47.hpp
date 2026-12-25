// Site extractors, group 47: RTVEALaCarta, RTVEAudio, RTVELive,
// RTVETelevision, RTVEProgram (rtve.py, RTVEBaseIE helpers inlined);
// TVP, TVPStream, TVPEmbed, TVPVODVideo, TVPVODSeries (tvp.py,
// TVPVODBaseIE helpers inlined); TeleQuebec, TeleQuebecSquat,
// TeleQuebecEmission, TeleQuebecLive, TeleQuebecVideo
// (telequebec.py, TeleQuebecBaseIE helper inlined).
// See extractor_base.hpp / extractors_group28.hpp for the conventions.
// Deviations from Python are noted at each extractor. No hardcoded
// secrets appear in these three files, so nothing is placeholdered.
#pragma once

#include <memory>
#include <vector>

#include "extractor_base.hpp"

namespace ytdlp {

void register_final47_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);

}  // namespace ytdlp
