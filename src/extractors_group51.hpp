// Site extractors, group 51 (overnight 2026-12-24): Cybrary, CybraryCourse,
// CiscoLiveSession, CiscoLiveSearch, Rte, RteRadio, OnDemandKorea,
// OnDemandKoreaProgram, FilmOn, FilmOnChannel. Deviations inline.
#pragma once
#include <memory>
#include <vector>
#include "extractor_base.hpp"
namespace ytdlp {
void register_group51_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);
}  // namespace ytdlp
