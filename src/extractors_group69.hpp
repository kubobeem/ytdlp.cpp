// Site extractors, group 69 (2026-12-25): PlaySuisse, NaverLive,
// CeskaTelevize, KnownDRM, KnownPiracy, KnownLiability,
// ERTFlixCodename, ERTFlix, ERTWebtvEmbed, GoogleDrive,
// GoogleDriveFolder.
#pragma once
#include <memory>
#include <vector>
#include "extractor_base.hpp"
namespace ytdlp {
void register_group69_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);
}  // namespace ytdlp
