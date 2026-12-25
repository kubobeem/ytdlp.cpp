// Site extractors, group 52 (overnight 2026-12-24): FirstTV, FirstTVLive,
// MegaTVCom, MegaTVComEmbed, WPPilot, WPPilotChannels, FancodeVod,
// FancodeLive, Kika, KikaPlaylist. Deviations inline.
#pragma once
#include <memory>
#include <vector>
#include "extractor_base.hpp"
namespace ytdlp {
void register_group52_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);
}  // namespace ytdlp
