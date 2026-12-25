// Site extractors, group 115 (18 classes). See .cpp for deviations.
#pragma once
#include <memory>
#include <string>
#include <utility>
#include <vector>
#include "extractor_base.hpp"
namespace ytdlp {
void register_final115_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);
// DaumListIE._get_entries (base helper; DaumPlaylist/DaumUser predate it)
std::pair<std::optional<std::string>, std::vector<Value>> group115_daum_list_entries(
    ExtractContext& ctx, const std::string& list_id, const std::string& list_id_type);
}  // namespace ytdlp
