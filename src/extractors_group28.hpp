// Site extractors, group 28: EpidemicSound, MedalTV, Skeb, Eporner,
// RudoVideo, KukuluLive, LEGO, NineNow, NineGag, Chaturbate,
// Servus, JTBC, Substack, Loco, Murrtube, Onsen, SBS, Picarto, QDance.
// See extractor_base.hpp / extractors_group1.hpp for the conventions.
// Deviations from Python are noted at each extractor.
//
// Zaiko/ZaikoETicket are NOT here: already ported in group 16.
// NationalGeographic is NOT ported: its FOXIE key is a hardcoded secret.
// Skeb's Authorization bearer token and Loco's client secret are likewise
// not transcribed; placeholders are sent instead (see each extractor).
#pragma once

#include <memory>
#include <vector>

#include "extractor_base.hpp"

namespace ytdlp {

void register_group28_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);

}  // namespace ytdlp
