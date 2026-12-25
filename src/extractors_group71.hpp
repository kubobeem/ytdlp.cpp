// Site extractors, group 71 (2026-12-25): FOX, NationalGeographicTV,
// SRMediathek, HRTi, HRTiPlaylist, ThisVid, ThisVidMember,
// ThisVidPlaylist, IdagioTrack, IdagioRecording, IdagioAlbum,
// IdagioPlaylist, IdagioPersonalPlaylist.
#pragma once
#include <memory>
#include <vector>
#include "extractor_base.hpp"
namespace ytdlp {
void register_group71_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);
}  // namespace ytdlp
