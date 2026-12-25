// Site extractors, group 65 (2026-12-25): TeleQuebec, TeleQuebecSquat,
// TeleQuebecEmission, TeleQuebecLive, TeleQuebecVideo, GlobalPlayerLive,
// GlobalPlayerLivePlaylist, GlobalPlayerAudio, GlobalPlayerAudioEpisode,
// GlobalPlayerVideo.
#pragma once
#include <memory>
#include <vector>
#include "extractor_base.hpp"
namespace ytdlp {
void register_group65_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);
}  // namespace ytdlp
