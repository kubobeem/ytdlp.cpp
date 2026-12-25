// Site extractors, group 49 (overnight 2026-12-24): RTS, LA7, Ruutu,
// CondeNast, Nitter, Odnoklassniki. Deviations noted inline.
#pragma once
#include <memory>
#include <vector>
#include "extractor_base.hpp"
namespace ytdlp {
void register_group49_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);
}  // namespace ytdlp
