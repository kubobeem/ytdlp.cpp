// Site extractors, group 35: NHK (nhk.py, 8 classes), CBS News
// (cbsnews.py, 7 classes), NetEase Music (neteasemusic.py, 7 classes).
// See extractor_base.hpp / extractors_group28.hpp for the conventions.
// Deviations from Python are noted at each extractor.
//
// CBS's hardcoded Anvato access key (_ANVACK) is not transcribed; a
// "<redacted>" placeholder is sent instead (see cbsnews section), the
// same treatment group28 gives Skeb's bearer token / Loco's secret.
#pragma once

#include <memory>
#include <vector>

#include "extractor_base.hpp"

namespace ytdlp {

void register_group35_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);

}  // namespace ytdlp
