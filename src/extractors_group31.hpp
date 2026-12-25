// Site extractors, group 31: niconico.py (Niconico, NiconicoPlaylist,
// NiconicoSeries, NiconicoHistory, NicovideoSearch, NicovideoSearchURL,
// NicovideoSearchDate, NicovideoTagURL, NiconicoUser, NiconicoLive,
// NiconicoChannel) and npo.py (NPO, NPOLive, NPORadio,
// NPORadioFragment, SchoolTV, HetKlokhuis, VPRO, WNL, AndereTijden;
// the NPODataMidEmbed / NPOPlaylistBase base logic is shared internally).
// See extractor_base.hpp / extractors_group28.hpp for the conventions.
// Deviations from Python are noted at each extractor; the big ones:
// no login/cookies (Niconico always uses the guest API path) and
// NiconicoLive's WebSocket stream negotiation is not ported.
#pragma once

#include <memory>
#include <vector>

#include "extractor_base.hpp"

namespace ytdlp {

void register_group31_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);

}  // namespace ytdlp
