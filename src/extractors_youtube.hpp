// YoutubeIE (video) registration + player-response parsing.
// See extractors_youtube.cpp for the deviation list.
#pragma once

#include <memory>
#include <string>
#include <vector>

#include "extractor_base.hpp"

namespace ytdlp {

// Registers YoutubeIE ("Youtube"). Must be called after the youtube
// redirect/search extractors (youtu.be+list, search URLs keep their
// dispatch) and before Generic.
void register_youtube_extractors(
    std::vector<std::shared_ptr<InfoExtractor>>& out);

// Parse one Innertube player response into an info dict (id/title/
// formats/metadata). Throws ExtractorError on non-OK playability
// (age gate, login required, private, unavailable, ...) and when the
// response carries no usable format. Exposed for fixture tests; the
// HLS-manifest fallback needs a fetcher and lives in real_extract.
Value youtube_info_from_player_response(const Value& player_response,
                                        const std::string& video_id,
                                        const std::string& client_name,
                                        const std::string& user_agent);

}  // namespace ytdlp
