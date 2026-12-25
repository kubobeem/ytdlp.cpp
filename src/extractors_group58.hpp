// Site extractors, group 58 (2026-12-25): Opencast, OpencastPlaylist, PuhuTV, PuhuTVSerie, CHZZKLive, CHZZKVideo, Subsplash, SubsplashPlaylist, Lecturio, LecturioCourse, LecturioDeCourse. Deviations inline.
#pragma once
#include <memory>
#include <vector>
#include "extractor_base.hpp"
namespace ytdlp {
void register_group58_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);
}  // namespace ytdlp
