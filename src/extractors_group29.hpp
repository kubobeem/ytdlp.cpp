// Site extractors, group 29: vimeo.py (Vimeo, VimeoOndemand,
// VimeoChannel, VimeoUser, VimeoAlbum, VimeoGroups, VimeoReview,
// VimeoWatchLater, VimeoLikes, VHXEmbed, VimeoPro, VimeoEvent),
// kick.py (Kick, KickVOD, KickClip, KickVideos, KickClips) and
// nebula.py (Nebula, NebulaClass, NebulaSubscriptions, NebulaChannel,
// NebulaSeason). See extractor_base.hpp / extractors_group1.hpp for the
// conventions. Deviations from Python are noted at each extractor.
//
// No login/cookie/cache machinery exists in the C++ fetcher, so:
//  - Vimeo's android-client OAuth secret is NOT transcribed and the
//    cached-token / login flows are not ported (see vimeo section).
//  - Kick's session_token cookie and Nebula's apiToken cookie are
//    absent; Nebula still performs the unauthenticated authorization
//    request Python makes when no token is available.
#pragma once

#include <memory>
#include <vector>

#include "extractor_base.hpp"

namespace ytdlp {

void register_group29_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);

}  // namespace ytdlp
