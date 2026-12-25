// Site extractors, group 55 (2026-12-25): Simplecast, SimplecastEpisode, SimplecastPodcast, PeekVids, PlayVids, Platzi, PlatziCourse, Mave, MaveChannel, Hungama, HungamaSong, HungamaAlbumPlaylist. Deviations inline.
#pragma once
#include <memory>
#include <vector>
#include "extractor_base.hpp"
namespace ytdlp {
void register_group55_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);
}  // namespace ytdlp
