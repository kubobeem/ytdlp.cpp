// Site extractors, group 50 (overnight 2026-12-24): EggheadCourse,
// EggheadLesson, ShowRoomLive, ShowRoomVod, ITProTV, ITProTVCourse,
// FreeTvMovies, FreeTv, Cineverse, CineverseDetails. Deviations inline.
#pragma once
#include <memory>
#include <vector>
#include "extractor_base.hpp"
namespace ytdlp {
void register_group50_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);
}  // namespace ytdlp
