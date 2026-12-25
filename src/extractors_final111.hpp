// Site extractors, group 111: safari(3)+francetv(3)+weibo(3)+abematv(2)
// +archiveorg(2)+cbs(2)+douyutv(2) = 17 classes. Deviations in .cpp.
#pragma once
#include <memory>
#include <vector>
#include "extractor_base.hpp"
namespace ytdlp {
void register_final111_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);
}  // namespace ytdlp
