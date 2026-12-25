// Site extractors, name-based batch 5: DouyuTV, FranceTVSite,
// Mediaset, OnetChannel, Patreon, PBS, PeerTube, Pinterest,
// Pluralsight, Radiko, ParliamentLiveUK, RTBF (22 classes).
// Integration assigns the group number later. See
// extractor_base.hpp for conventions. Deviations noted at each
// extractor; no hardcoded secrets transcribed (placeholders
// where upstream has key material). Registration order is
// load-bearing for Patreon<PatreonCampaign and
// Pinterest<PinterestCollection; do not sort by ie_key.
#pragma once

#include <memory>
#include <vector>

#include "extractor_base.hpp"

namespace ytdlp {

void register_douyutv_francetv_mediaset_onet_patreon_pbs_peertube_pinterest_pluralsight_radiko_redbee_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);

}  // namespace ytdlp
