// Site extractors, group 46 (overnight 2026-12-24): YoutubeTruncatedURL,
// YoutubeTruncatedID, YoutubeClip, Eggs, EggsArtist, RedTube,
// SverigesRadioPublication, SverigesRadioEpisode, PacktPub,
// PacktPubCourse. Deviations noted inline.
#pragma once
#include <memory>
#include <vector>
#include "extractor_base.hpp"
namespace ytdlp {
void register_group46_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);
}  // namespace ytdlp
