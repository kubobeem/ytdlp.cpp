// Site extractors, group 64 (2026-12-25): RedBullTV, RedBullEmbed,
// RedBullTVRrnContent, RedBull, MediaStream, WinSportsVideo, Faulio,
// FaulioLive, Le, LePlaylist.
#pragma once
#include <memory>
#include <vector>
#include "extractor_base.hpp"
namespace ytdlp {
void register_group64_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);
}  // namespace ytdlp
