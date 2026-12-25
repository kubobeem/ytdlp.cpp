// Site extractors, group 53: AfreecaTV, AfreecaTVCatchStory,
// AfreecaTVLive, AfreecaTVUser (afreecatv.py); VRT, VrtNU,
// DagelijkseKost, Radio1Be (vrt.py); Mixcloud, MixcloudUser,
// MixcloudPlaylist (mixcloud.py); TedTalk, TedSeries, TedPlaylist,
// TedEmbed (ted.py). The five base classes (AfreecaTVBase, VRTBase,
// MixcloudBase, MixcloudPlaylistBase, TedBase) are folded into
// helpers in the .cpp. See extractor_base.hpp /
// extractors_group28.hpp for the conventions. Deviations from
// Python are noted at each extractor.
//
// Hardcoded secrets in upstream are NOT transcribed: VRT's JWT key
// id / signing key and Mixcloud's XOR decryption key are replaced
// with placeholders (see the .cpp), so those requests/decryptions
// will not work against the real sites until real values are
// supplied through some other channel. Login/cookie/cache flows
// (AfreecaTV, VrtNU) likewise have no core equivalent and are not
// ported; extraction runs anonymously.
#pragma once

#include <memory>
#include <vector>

#include "extractor_base.hpp"

namespace ytdlp {

void register_final53_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);

}  // namespace ytdlp
