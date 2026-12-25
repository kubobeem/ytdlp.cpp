// Site extractors, group 53 (2026-12-25): StoryFire, StoryFireUser,
// StoryFireSeries, SkySports, SkyNews, SkyNewsStory, SkySportsNews,
// Mixch, MixchArchive, MixchMovie. Deviations inline.
#pragma once
#include <memory>
#include <vector>
#include "extractor_base.hpp"
namespace ytdlp {
void register_group53_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);
}  // namespace ytdlp
