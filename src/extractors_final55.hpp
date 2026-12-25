// Site extractors, group 55: Imgur, ImgurGallery, ImgurAlbum
// (imgur.py); MLB, MLBVideo, MLBTV, MLBArticle (mlb.py); NFL,
// NFLArticle, NFLPlusReplay, NFLPlusEpisode (nfl.py); NYTimes,
// NYTimesArticle, NYTimesCooking, NYTimesCookingRecipe
// (nytimes.py). The five base classes (ImgurBase, ImgurGalleryBase,
// MLBBase, NFLBase, NYTimesBase) are folded into shared helpers.
// See extractor_base.hpp / extractors_group28.hpp for the conventions.
// Deviations from Python are noted at each extractor.
//
// Hardcoded credentials in the upstream modules (the Imgur client_id,
// the NFL client key/secret and API key, the NYTimes app token) are
// not transcribed; placeholders are sent instead (see each section).
// MLBTV / NFLPlus login, cookie and cache machinery is not ported:
// a placeholder token state is assumed, like the oracle fixtures.
#pragma once

#include <memory>
#include <vector>

#include "extractor_base.hpp"

namespace ytdlp {

void register_final55_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);

}  // namespace ytdlp
