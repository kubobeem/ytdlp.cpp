// Site extractors, name-based batch 2: TNAFlix (tnaflix.py) +
// AmazonMiniTV (amazonminitv.py) + HotStar (hotstar.py) +
// IGN (ign.py) + Iqiyi/Iq (iqiyi.py) + Iwara (iwara.py) +
// LBRY (lbry.py). Integration assigns the group number later.
// See extractor_base.hpp for conventions. Deviations noted at
// each extractor; no hardcoded secrets transcribed (Amazon
// session-id, HotStar/Iqiyi keys, Iwara X-Version salt are
// placeholder stubs). Registration order is load-bearing for
// IGN (see .cpp); do not sort by ie_key.
#pragma once

#include <memory>
#include <vector>

#include "extractor_base.hpp"

namespace ytdlp {

void register_tnaflix_amazonminitv_hotstar_ign_iqiyi_iwara_lbry_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);

}  // namespace ytdlp
