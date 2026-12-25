// Site extractors, group 51: ShugiinItvLive, ShugiinItvLiveRoom,
// ShugiinItvVod, SangiinInstruction, Sangiin (japandiet.py);
// StacommuVOD, StacommuLive, TheaterComplexTownVOD,
// TheaterComplexTownPPV (stacommu.py, on the WrestleUniverseBaseIE
// machinery from wrestleuniverse.py); TapTapMoment, TapTapApp,
// TapTapAppIntl, TapTapPostIntl (taptap.py).
// The five Python base classes (ShugiinItvBaseIE, StacommuBaseIE,
// TheaterComplexTownBaseIE, TapTapBaseIE, TapTapIntlBaseIE) are
// internal helpers in the .cpp and are not registered.
// See extractor_base.hpp / extractors_group41.hpp /
// extractors_group28.hpp for the conventions.
// Deviations from Python are noted at each extractor.
//
// The Firebase login API keys hardcoded in stacommu.py (Stacommu /
// TheaterComplexTown _LOGIN_QUERY) are secrets and are not
// transcribed; a placeholder is used instead (see the stacommu
// section of the .cpp). Login itself is not ported: the injected
// context carries no credentials (see .cpp).
#pragma once

#include <memory>
#include <vector>

#include "extractor_base.hpp"

namespace ytdlp {

void register_final51_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);

}  // namespace ytdlp
