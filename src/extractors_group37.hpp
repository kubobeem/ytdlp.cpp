// Site extractors, group 37: Twitter (card, tweet, amplify, broadcast,
// event, spaces, shortener), A+E Networks (aenetworks, collection, show,
// history topic/player, biography), BBC (bbc.co.uk, bbc, article,
// iplayer episodes/group, playlist).
// See extractor_base.hpp / extractors_group28.hpp for the conventions.
// Deviations from Python are noted at each extractor.
//
// Hardcoded credentials in upstream are NOT transcribed (same policy as
// group 28): Twitter's bearer tokens, A+E's ThePlatform key/secret and
// the AdobePass software statements in _DOMAIN_MAP are replaced with
// placeholders, so signed/authenticated requests will not work against
// the real sites. MVPD (AdobePass) auth and BBC login are not ported.
#pragma once

#include <memory>
#include <vector>

#include "extractor_base.hpp"

namespace ytdlp {

void register_group37_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);

}  // namespace ytdlp
