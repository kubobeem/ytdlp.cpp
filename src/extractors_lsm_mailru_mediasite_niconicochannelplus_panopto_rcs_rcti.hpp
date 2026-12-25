// Site extractors, name-based batch 3: LSM (lsm.py) + MailRu
// (mailru.py) + Mediasite (mediasite.py) + NiconicoChannelPlus
// (niconicochannelplus.py) + Panopto (panopto.py) + RCS (rcs.py)
// + RCTIPlus (rcti.py). Integration assigns the group number
// later. See extractor_base.hpp for conventions. Deviations
// noted at each extractor; no hardcoded secrets transcribed
// (none upstream in these seven files). Registration order is
// load-bearing within mailru/mediasite, panopto and rcs/rcti
// (see .cpp); do not sort by ie_key.
#pragma once

#include <memory>
#include <vector>

#include "extractor_base.hpp"

namespace ytdlp {

void register_lsm_mailru_mediasite_niconicochannelplus_panopto_rcs_rcti_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);

}  // namespace ytdlp
