// Site extractors, group 45: ARDBetaMediathek (IE_NAME ARDMediathek),
// ARDMediathekCollection, ARDAudiothek, ARDAudiothekPlaylist (ard.py);
// NDR, NJoy, NDREmbedBase, NDREmbed, NJoyEmbed (ndr.py);
// PRXStory, PRXSeries, PRXAccount, PRXStoriesSearch, PRXSeriesSearch
// (prx.py). The abstract bases ARDMediathekBase, ARDAudiothekBase,
// NDRBase and PRXBase are internal helpers in the .cpp, not registered.
// See extractor_base.hpp / extractors_group28.hpp for the conventions.
// Deviations from Python are noted at each extractor.
//
// ARDBetaMediathek's age-verification flow (ams cookie -> SSO token ->
// JWT -> x-authorization header) is not ported: the injected fetcher
// has no cookie jar. Requests go out unauthenticated, like Python
// without the cookie; blockedByFsk still raises the login-required
// error (without Python's cookies FAQ suffix).
#pragma once

#include <memory>
#include <vector>

#include "extractor_base.hpp"

namespace ytdlp {

void register_final45_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);

}  // namespace ytdlp
