// Site extractors, group 30: Soundcloud, Twitch, OpenRec (mellowfan).
// See extractor_base.hpp / extractors_group1.hpp for the conventions.
// Deviations from Python are noted at each extractor (login flows,
// credential-like constants, fetcher status limitations).
#pragma once

#include <memory>
#include <vector>

#include "extractor_base.hpp"

namespace ytdlp {

void register_group30_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);

}  // namespace ytdlp
