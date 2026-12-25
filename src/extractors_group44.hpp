// Generic extractor (generic.py GenericIE), group 44.
// MUST be registered last: _VALID_URL is '.*'.
// Deviations: the injected fetcher carries no response headers, so
// Content-Type direct-link detection and Last-Modified are skipped;
// direct links are detected by extension / #EXTM3U / non-HTML body.
// Embed extraction covers iframe embeds, og:video, HTML5 media and
// quoted data-html; the full _extract_embeds site-embed registry,
// RSS itunes fields, XSPF and KVS are not ported yet.
#pragma once

#include <memory>
#include <vector>

#include "extractor_base.hpp"

namespace ytdlp {

void register_group44_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);

}  // namespace ytdlp
