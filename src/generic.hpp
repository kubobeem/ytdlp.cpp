// Generic extractor (generic.py GenericIE).
// MUST be registered last: _VALID_URL is '.*'.
// Deviations: the injected fetcher carries no response headers, so
// Content-Type direct-link detection and Last-Modified are skipped;
// direct links are detected by extension / #EXTM3U / non-HTML body.
// Embed extraction is tiered like _extract_embeds: named site embeds
// (JWPlatform/Brightcove/Kaltura), quoted data-html (depth-capped),
// JWPlayer data, KVS, JSON-LD, the fallback file/flowplayer/twitter/og
// regex chain, then og/iframe/HTML5 as a stand-in for the unported
// _EMBED_REGEX registry (125 patterns); RSS itunes fields and XSPF
// are ported. Video.js, the _extra_manifest_info extractor-args and
// impersonate/Cloudflare retry are not ported yet. Embed/feed entry
// counts are capped.
#pragma once

#include <memory>
#include <vector>

#include "extractor_base.hpp"

namespace ytdlp {

void register_generic_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);

}  // namespace ytdlp
