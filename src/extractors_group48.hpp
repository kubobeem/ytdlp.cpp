// Site extractors, group 48 (overnight 2026-12-24): CCTV, Pr0gramm,
// EplusIb, Heise, GDCVault, NekoHacker, MSN, Sejm, MainStreaming,
// NinaProtocol. Deviations noted inline.
#pragma once
#include <memory>
#include <vector>
#include "extractor_base.hpp"
namespace ytdlp {
void register_group48_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);
}  // namespace ytdlp
