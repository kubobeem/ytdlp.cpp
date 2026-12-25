// Site extractors, group 49: TuneInStation, TuneInPodcast,
// TuneInPodcastEpisode, TuneInEmbed, TuneInShortener (tunein.py);
// Viu, ViuPlaylist, ViuOTT, ViuOTTIndonesia (viu.py); ArteTV,
// ArteTVEmbed, ArteTVPlaylist, ArteTVCategory (arte.py); Bandcamp,
// BandcampAlbum, BandcampWeekly, BandcampUser (bandcamp.py).
// The Python base classes (TuneInBaseIE, ViuBaseIE,
// ViuOTTIndonesiaBaseIE, ArteTVBaseIE, BandcampBaseIE) are ported as
// file-local helpers in the .cpp, not registered.
// See extractor_base.hpp / extractors_group28.hpp for the conventions.
// Deviations from Python are noted at each extractor.
//
// ArteTVPlaylist's hardcoded _API_TOKEN is a secret in arte.py and is
// not transcribed; a placeholder is sent instead (see arte section).
// ViuOTT login (username/password/netrc) is not ported: no credential
// flow exists in ExtractContext, so it behaves as "no login info".
// _EMBED_REGEX generic-embed detection and ArteTV's _GEO_BYPASS flag
// have no counterpart in the base and are not represented.
#pragma once

#include <memory>
#include <vector>

#include "extractor_base.hpp"

namespace ytdlp {

void register_final49_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);

}  // namespace ytdlp
