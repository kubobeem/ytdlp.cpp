// Site extractors, group 41: MicrosoftEmbed, MicrosoftMedius,
// MicrosoftLearnPlaylist, MicrosoftLearnEpisode, MicrosoftLearnSession,
// MicrosoftBuild (microsoftembed.py); NBAWatchEmbed, NBAWatch,
// NBAWatchCollection, NBAEmbed, NBA, NBAChannel (nba.py); QQMusic,
// QQMusicSinger, QQMusicAlbum, QQMusicToplist, QQMusicPlaylist,
// QQMusicVideo (qqmusic.py).
// See extractor_base.hpp / extractors_group28.hpp for the conventions.
// Deviations from Python are noted at each extractor.
//
// The NBA api.nba.net accessToken is a hardcoded secret in nba.py and
// is not transcribed; a placeholder is sent instead (see nba section).
#pragma once

#include <memory>
#include <vector>

#include "extractor_base.hpp"

namespace ytdlp {

void register_group41_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);

}  // namespace ytdlp
