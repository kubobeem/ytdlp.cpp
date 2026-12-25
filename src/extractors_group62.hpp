// Site extractors, group 62 (2026-12-25): Glomex, GlomexEmbed, Daum,
// DaumClip, DaumPlaylist, DaumUser, SRGSSR, SRGSSRPlay, Ivi,
// IviCompilation, IPrima, IPrimaCNN.
#pragma once
#include <memory>
#include <vector>
#include "extractor_base.hpp"
namespace ytdlp {
void register_group62_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);
}  // namespace ytdlp
