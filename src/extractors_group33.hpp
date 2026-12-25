// Site extractors, group 33: TikTok (tiktok.py) and CBC (cbc.py).
// TikTok, TikTokUser, TikTokSound, TikTokEffect, TikTokTag,
// TikTokCollection, Douyin, TikTokVM, TikTokLive, CBC, CBCPlayer,
// CBCPlayerPlaylist, CBCGem, CBCGemPlaylist, CBCGemContent,
// CBCGemOlympics, CBCGemLive, CBCListen.
// See extractor_base.hpp / extractors_group1.hpp for the conventions.
// Deviations from Python are noted at each extractor in the .cpp.
#pragma once

#include <memory>
#include <vector>

#include "extractor_base.hpp"

namespace ytdlp {

void register_group33_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);

}  // namespace ytdlp
