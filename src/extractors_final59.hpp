// Site extractors, group 59: ORFRadio, ORFPodcast, ORFIPTV,
// ORFFM4Story, ORFON (orf.py); Smotrim, SmotrimAudio, SmotrimLive,
// SmotrimPlaylist (smotrim.py); WykopDig, WykopDigComment, WykopPost,
// WykopPostComment (wykop.py); FrontendMasters, FrontendMastersLesson,
// FrontendMastersCourse (frontendmasters.py). The four base classes
// (SmotrimBase, WykopBase, FrontendMastersBase,
// FrontendMastersPageBase) are folded into shared helpers.
// See extractor_base.hpp / extractors_group28.hpp for the conventions.
// Deviations from Python are noted at each extractor.
//
// Hardcoded credentials in the upstream modules (the Wykop frontend
// key/secret and the ORF ON encrypted-id prefix) are not transcribed;
// placeholders are sent instead (see each section). Wykop token cache
// and FrontendMasters login/cookie machinery are not ported: a fresh
// placeholder-credential token is fetched per Wykop API call, and the
// FrontendMasters API is assumed to answer without a login session,
// like the oracle fixtures.
#pragma once

#include <memory>
#include <vector>

#include "extractor_base.hpp"

namespace ytdlp {

void register_final59_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);

}  // namespace ytdlp
