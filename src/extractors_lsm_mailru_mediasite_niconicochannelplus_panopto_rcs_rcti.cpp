// Name-based batch 3 (see header). Parts: A lsm+mailru+mediasite,
// B niconicochannelplus+panopto, C rcs+rcti.
#include "extractors_lsm_mailru_mediasite_niconicochannelplus_panopto_rcs_rcti.hpp"

// Site extractors, name-based batch3 (draft part A): lsm
// (lsm.py, 299 lines upstream) + mailru (mailru.py, 337 lines
// upstream) + mediasite (mediasite.py, 414 lines upstream). See
// extractor_base.hpp /
// extractors_tnaflix_amazonminitv_hotstar_ign_iqiyi_iwara_lbry.cpp
// (batch2) for the conventions. Deviations from Python are noted
// inline and in the header blocks below. No hardcoded secrets are
// transcribed: these three modules contain no upstream secret
// constants. The only credential-shaped values are runtime-issued
// ones the code merely forwards -- the MediasiteCatalog
// AntiForgeryToken scraped from the catalog page and sent back as
// a header (tests use a placeholder fixture value), and the
// MailRu video_key cookie, which cannot be read or set through
// the injected fetcher at all (see mailru header; no placeholder
// is sent in its place). All network access goes through the
// injected fetcher; tests serve canned fixtures only.
//
// Coordinator: this draft is a self-contained translation unit.
// Merge by moving the anonymous-namespace contents into the
// batch3 group file inside `namespace ytdlp { namespace { ... } }`
// (splitting at the three site banners if other parts land
// between them) and declaring
// register_lsm_mailru_mediasite_extractors() in the group header.
// It includes only public helper headers; no core/shared files
// were edited for this draft. No lsm/mailru/mediasite extractor
// exists elsewhere in the tree (grep over src/tests/scripts/
// CMakeLists.txt for lsmlr|lsmltv|lsmreplay|mailru|mediasite:
// no hits), so there is no cross-group ordering constraint
// beyond the relative order below.
//
// Classes (9 registered; definitions in upstream file order):
//   lsm.py: LSMLREmbed, LSMLTVEmbed, LSMReplay.
//   mailru.py: MailRu, MailRuMusic, MailRuMusicSearch.
//     MailRuMusicSearchBaseIE is a plain struct (not registered),
//     following the batch1/batch2 base-struct precedent; the two
//     concrete classes inherit InfoExtractor + the base struct.
//   mediasite.py: Mediasite, MediasiteCatalog,
//     MediasiteNamedCatalog.
// ie_key() is the class name without 'IE' everywhere, NOT
// IE_NAME (so MailRu/MailRuMusic/MailRuMusicSearch, not
// 'mailru'/'mailru:music'/'mailru:music:search'); the url_result
// ie_key hints and the track extractor_key use the same
// convention, as in batch1/batch2.
//
// Registration order IS load-bearing here (unlike batch2 part A),
// so register_lsm_mailru_mediasite_extractors() uses global
// _extractors.py order: LSMLREmbed, LSMLTVEmbed, LSMReplay,
// MailRu, MailRuMusic, MailRuMusicSearch, MediasiteCatalog,
// Mediasite, MediasiteNamedCatalog (note MediasiteCatalog before
// Mediasite, _extractors.py order, not file order). No suitable()
// override exists upstream in any of the three modules (and the
// C++ suitable() is non-virtual), so dispatch is purely
// first-match on _VALID_URL (re.match prefix semantics). The
// overlaps that make order matter, all proven in the oracle:
//   - MailRu's second alternative
//     (prefix=(?:[^/]+/+){2} ... suffix=[^/]+/\d+) swallows
//     crafted music URLs: my.mail.ru/music/search/foo/123 also
//     matches MailRuMusicSearch (id 'foo'), and
//     my.mail.ru/music/songs/foo-abc123/456 also matches
//     MailRuMusic (id 'abc123'). Upstream registers MailRu
//     first, so MailRu wins both; reversing the mailru trio
//     changes dispatch.
//   - Mediasite matches any host, so
//     my.mail.ru/Mediasite/Play/<32hex>/123 matches both MailRu
//     (prefix Mediasite/Play/, suffix <32hex>/123) and
//     Mediasite; upstream registers mailru before mediasite, so
//     MailRu wins. Keep the sites in this relative order when
//     merging with other batch3 parts.
// Everything else is disjoint: the three LSM hosts/paths, the
// Mediasite Play/Showcase vs Catalog/Full vs Catalog/catalogs
// path segments, and LSM vs mailru/mediasite (an LSM URL cannot
// have /Mediasite/ directly after the host, which Mediasite
// requires). Keep the patterns verbatim anyway: the unanchored
// tails are upstream's. The (?x)/(?xi) verbose patterns are
// flattened to their exact non-verbose equivalents (PyRegex
// does not implement verbose mode; group30 soundcloud
// precedent), keeping (?i) where upstream had (?xi). The
// only lookahead upstream is the tempered-greedy
// AntiForgeryToken pattern in mediasite.py, rewritten as an
// equivalent alternation (see mediasite header).
//
// Standalone check used while drafting:
//   g++ -std=c++17 -DBATCH3_A_STANDALONE_MAIN -I<tree>/src
//     -I<tree>/tests batch3_draft_a.cpp batch3_draft_a_test.cpp
//     -L<tree>/build -lytdlp_cpp -lcrypto -o /tmp/test_batch3_a
#include "extractor_base.hpp"
#include "extractor_common.hpp"
#include "extractor_manifests.hpp"
#include "extractor_net.hpp"
#include "utils_date.hpp"
#include "utils_errors.hpp"
#include "utils_parse.hpp"
#include "utils_str.hpp"
#include "utils_url.hpp"
#include <algorithm>
#include <cmath>
#include <map>
#include <memory>
#include <optional>
#include <regex>
#include <string>
#include <utility>
#include <vector>

namespace ytdlp {
namespace {

// ---- small Value helpers (a_-prefixed) ----

const Value* a_get(const Value& v, const std::string& key) {
    if (!v.is_object()) return nullptr;
    return v.find(key);
}
// Copy verbatim, dropping null (null-drop convention).
void a_set_value(Value& out, const char* key, const Value& v) {
    if (!v.is_null()) out.set(key, v.deep_copy());
}
void a_set_str(Value& out, const char* key,
               const std::optional<std::string>& v) {
    if (v) out.set(key, Value(*v));
}
void a_set_ll(Value& out, const char* key,
              const std::optional<long long>& v) {
    if (v) out.set(key, Value(*v));
}
void a_set_double(Value& out, const char* key,
                  const std::optional<double>& v) {
    if (v) out.set(key, Value(*v));
}
// Python _search_regex/_html_search_regex(..., default=None).
SearchOpts a_default_none_opts(ExtractContext& ctx) {
    SearchOpts o;
    o.default_value = Value();
    o.warn = ctx.warn;
    return o;
}
std::optional<std::string> a_opt_string(
    const std::optional<Value>& v) {
    if (v && v->is_string()) return v->as_string();
    return std::nullopt;
}
// Python parent[key] where the result is subscripted/iterated:
// KeyError/TypeError/AttributeError -> ExtractorError.
const Value& a_require(const Value& parent, const char* key,
                       const std::string& video_id) {
    const Value* v = a_get(parent, key);
    if (!v)
        throw ExtractorError(
            std::string("Unable to extract ") + key, false, "",
            video_id);
    return *v;
}
// Python `d.get(k1) or d.get(k2) or ...`: first truthy value.
const Value* a_first_truthy(const Value& parent,
                            std::initializer_list<const char*> keys) {
    for (const char* key : keys) {
        const Value* v = a_get(parent, key);
        if (v && v->truthy()) return v;
    }
    return nullptr;
}
// Python url_or_none(v) where v is a JSON value: non-strings and
// non-URLs are None upstream too.
std::optional<std::string> a_url_or_none(const Value* v) {
    if (!v || !v->is_string()) return std::nullopt;
    return url_or_none(v->as_string());
}
// Python int_or_none(d.get(key)).
std::optional<long long> a_int_field(const Value& parent,
                                     const char* key) {
    const Value* v = a_get(parent, key);
    if (!v) return std::nullopt;
    return int_or_none(*v);
}
// Elements traverse_obj's `...` step would yield: list items, or
// dict values in insertion order; anything else yields nothing.
std::vector<const Value*> a_traverse_items(const Value* v) {
    std::vector<const Value*> out;
    if (!v) return out;
    if (v->is_array())
        for (const Value& e : v->as_array()) out.push_back(&e);
    else if (v->is_object())
        for (const auto& [k, e] : v->as_object()) {
            (void)k;
            out.push_back(&e);
        }
    return out;
}
// Python repr() of a scalar for error messages ('x' / None / 1).
std::string a_repr(const Value* v) {
    if (!v || v->is_null()) return "None";
    if (v->is_string()) return "'" + v->as_string() + "'";
    if (auto s = str_or_none(*v)) return *s;
    return "None";
}

// ===== lsm =====
// Deviations from Python (also noted inline):
//  - Null-valued keys Python would emit are dropped (LR entry
//    thumbnail/title/duration; LTV url_result title/duration/
//    thumbnail; Replay title/description/duration/timestamp/
//    thumbnail). Always-present upstream keys stay: LR formats/
//    id (and the playlist wrapper for 0 or 2+ entries), Replay
//    id plus formats or _type/url.
//  - Python KeyError/TypeError/AttributeError/StopIteration
//    paths become ExtractorError instead of crashing: LR player
//    JSON not an object, an audio/video item whose id is truthy
//    but not a string (upstream id_.startswith), LTV embed_url
//    missing (upstream url_result(None, ...) -- the C++
//    url_result cannot carry a null url, and an empty url would
//    misdispatch, so this throws), Replay playback/service/
//    mediaItem chain missing or of the wrong type, embed url
//    missing or not a string. Values Python copies verbatim
//    stay verbatim where the Value type allows (LR title,
//    Replay title/description).
//  - urljoin is the shared helper: a protocol-relative poster/
//    thumbnail gains the base scheme here, where upstream
//    yt-dlp urljoin returns it verbatim ('//host/...').
//    Helper-level deviation, not worked around here.
//  - The LR player/media regex is upstream's verbatim, so '.'
//    does not cross newlines: a pretty-printed multi-line
//    LR.audio.Player({...},{...}); fails to match here exactly
//    as upstream.

class LSMLREmbedIE : public InfoExtractor {
public:
    std::string ie_key() const override { return "LSMLREmbed"; }
    std::string valid_url() const override {
        return R"RE(https?://(?:(?:latvijasradio|lr1|lr2|klasika|lr4|naba|radioteatris)\.lsm|pieci)\.lv/[^/?#]+/(?:pleijeris|embed)/?\?(?:[^#]+&)?(?:show|id)=(?P<id>\d+))RE";
    }
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        // traverse_obj(query, (('show', 'id'), 0, {int_or_none},
        // filter, {str_or_none}), get_all=False): first of
        // show[0]/id[0] whose int value is truthy, as a string.
        // (show=0&id=166557 therefore yields '166557'.)
        QueryParams query = parse_qs(url);
        std::optional<std::string> video_id;
        for (const char* key : {"show", "id"}) {
            const std::vector<std::string>* values = query.get(key);
            if (!values || values->empty()) continue;
            if (auto n = int_or_none(Value((*values)[0])))
                if (*n != 0) {
                    video_id = std::to_string(*n);
                    break;
                }
        }
        auto webpage = ctx.webpage(url, video_id);
        if (!webpage)
            throw ExtractorError("Unable to download webpage",
                                 false, "", video_id);

        auto groups = search_regex_groups(
            {R"RE(LR\.audio\.Player\s*\([^{]*(?P<player>\{.*?\}),(?P<media>\{.*\})\);)RE"},
            *webpage, "player json", {"player", "media"},
            SearchOpts{std::nullopt, true, false, false,
                       ctx.warn});
        // search_regex_groups throws when fatal and no match.
        std::string player_data = groups->as_array()[0].as_string();
        std::string media_data = groups->as_array()[1].as_string();

        auto player_json = parse_json_ie(
            player_data, video_id,
            [](const std::string& s) { return js_to_json(s); },
            false, "", false, ctx.warn);
        Value player = player_json ? *player_json
                                   : Value::object({});
        if (!player.is_object())
            throw ExtractorError("Unable to extract poster", false,
                                 "", video_id);
        auto media_json = parse_json_ie(
            media_data, video_id,
            [](const std::string& s) { return js_to_json(s); },
            true, "", false, ctx.warn);
        Value media = media_json ? *media_json : Value::object({});

        // traverse_obj(media, (('audio', 'video'),
        // lambda _, v: v['id'])): audio items then video items,
        // keeping those with a truthy id.
        std::vector<const Value*> items;
        for (const char* key : {"audio", "video"})
            for (const Value* item :
                 a_traverse_items(a_get(media, key))) {
                const Value* id = a_get(*item, "id");
                if (id && id->truthy()) items.push_back(item);
            }

        std::vector<Value> entries;
        for (const Value* item : items) {
            std::vector<Value> formats;
            // traverse_obj(item, ('sources', ..., 'file',
            // {url_or_none}))
            for (const Value* source :
                 a_traverse_items(a_get(*item, "sources"))) {
                auto source_url =
                    a_url_or_none(a_get(*source, "file"));
                if (!source_url) continue;
                if (determine_ext(*source_url) ==
                    std::optional<std::string>("m3u8")) {
                    M3u8Opts opts;
                    opts.fatal = false;
                    auto fmts =
                        ctx.m3u8_formats(*source_url, video_id,
                                         opts);
                    formats.insert(formats.end(), fmts.begin(),
                                   fmts.end());
                } else {
                    formats.push_back(Value::object(
                        {{"url", Value(*source_url)}}));
                }
            }

            const Value* id_v = a_get(*item, "id");
            if (!id_v->is_string())
                throw ExtractorError("Unable to extract id", false,
                                     "", video_id);
            std::string id = id_v->as_string();
            const Value* title_v = a_get(*item, "title");
            std::optional<Value> title;
            if (title_v && title_v->truthy())
                title = title_v->deep_copy();
            if (!id.empty() && id[0] == 'v' && !title) {
                // Matching audio title + ' - Video Version'.
                for (const Value* audio :
                     a_traverse_items(a_get(media, "audio"))) {
                    const Value* aid = a_get(*audio, "id");
                    if (!aid || !aid->is_string() ||
                        aid->as_string().size() < 1 ||
                        aid->as_string().substr(1) != id.substr(1))
                        continue;
                    const Value* atitle = a_get(*audio, "title");
                    if (atitle && atitle->truthy())
                        if (auto s = str_or_none(*atitle)) {
                            title = Value(*s + " - Video Version");
                            break;
                        }
                }
            }

            Value entry = Value::object({});
            entry.set("formats", Value(Value::Array(
                                     formats.begin(),
                                     formats.end())));
            const Value* poster = a_get(player, "poster");
            if (poster && poster->is_string())
                a_set_str(entry, "thumbnail",
                          urljoin(url, poster->as_string()));
            entry.set("id", Value(id));
            if (title) a_set_value(entry, "title", *title);
            a_set_ll(entry, "duration",
                     a_int_field(*item, "duration"));
            entries.push_back(std::move(entry));
        }

        if (entries.size() == 1) return entries[0];
        return playlist_result(
            Value(Value::Array(entries.begin(), entries.end())),
            video_id);
    }
};

class LSMLTVEmbedIE : public InfoExtractor {
public:
    std::string ie_key() const override { return "LSMLTVEmbed"; }
    std::string valid_url() const override {
        return R"RE(https?://ltv\.lsm\.lv/embed\?(?:[^#]+&)?c=(?P<id>[^#&]+))RE";
    }
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        std::string video_id =
            url_unquote(match_id(url).value_or(""));
        auto webpage = ctx.webpage(url, video_id);
        if (!webpage)
            throw ExtractorError("Unable to download webpage",
                                 false, "", video_id);
        Value data = search_json(
            R"RE(window\.ltvEmbedPayload\s*=)RE", *webpage,
            "embed json", video_id, "", R"({(?s:.+)})", true,
            std::nullopt, nullptr, ctx.warn);
        const Value* source = a_get(data, "source");
        const Value* name =
            source ? a_get(*source, "name") : nullptr;
        // traverse_obj(data, ('source', 'name', {str}))
        std::optional<std::string> embed_type;
        if (name && !name->is_null())
            embed_type = str_or_none(*name);

        std::string ie_key;
        std::optional<std::string> embed_url;
        if (embed_type &&
            (*embed_type == "backscreen" ||
             *embed_type == "telia")) {  // 'telia': backwards compat
            ie_key = "CloudyCDN";
            embed_url =
                a_url_or_none(a_get(*source, "embed_url"));
        } else if (embed_type && *embed_type == "youtube") {
            ie_key = "Youtube";
            const Value* sid = a_get(*source, "id");
            if (sid && !sid->is_null())
                embed_url = str_or_none(*sid);
        } else {
            throw ExtractorError(
                "Unsupported embed type " + a_repr(name), false,
                "", video_id);
        }
        if (!embed_url)
            throw ExtractorError("Unable to extract embed url",
                                 false, "", video_id);

        Value extra = Value::object({});
        const Value* parent = a_get(data, "parentInfo");
        if (parent) {
            if (const Value* t = a_get(*parent, "title"))
                a_set_value(extra, "title", *t);
            a_set_ll(extra, "duration",
                     a_int_field(*parent, "duration"));
        }
        a_set_str(extra, "thumbnail",
                  a_url_or_none(a_get(*source, "poster")));
        return url_result(*embed_url, ie_key, video_id,
                          std::nullopt, false, extra);
    }
};

class LSMReplayIE : public InfoExtractor {
public:
    std::string ie_key() const override { return "LSMReplay"; }
    std::string valid_url() const override {
        return R"RE(https?://replay\.lsm\.lv/[^/?#]+/(?:skaties/|klausies/)?(?:ieraksts|statja)/[^/?#]+/(?P<id>\d+))RE";
    }
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        std::string video_id = match_id(url).value_or("");
        auto webpage = ctx.webpage(url, video_id);
        if (!webpage)
            throw ExtractorError("Unable to download webpage",
                                 false, "", video_id);

        Value data = search_nuxt_data(a_fix_nuxt_data(*webpage),
                                      video_id, "__REPLAY__",
                                      true, ctx.warn);
        const Value& playback =
            a_require(data, "playback", video_id);
        const Value* type_v = a_get(playback, "type");
        std::string playback_type =
            type_v && type_v->is_string() ? type_v->as_string()
                                          : "";
        const Value* service = a_get(playback, "service");

        Value out = Value::object({});
        out.set("id", Value(video_id));
        if (playback_type == "playable_audio_lr") {
            const Value* hls =
                service ? a_get(*service, "hls_url") : nullptr;
            if (!hls || !hls->is_string())
                throw ExtractorError("Unable to extract hls_url",
                                     false, "", video_id);
            auto formats =
                ctx.m3u8_formats(hls->as_string(), video_id);
            out.set("formats", Value(Value::Array(
                                   formats.begin(),
                                   formats.end())));
        } else if (playback_type == "embed") {
            const Value* embed_url =
                service ? a_get(*service, "url") : nullptr;
            if (!embed_url || !embed_url->is_string())
                throw ExtractorError("Unable to extract url",
                                     false, "", video_id);
            out.set("_type", Value("url_transparent"));
            out.set("url", Value(embed_url->as_string()));
        } else {
            throw ExtractorError(
                "Unsupported playback type \"" +
                    (type_v && type_v->is_string()
                         ? type_v->as_string()
                         : a_repr(type_v)) +
                    "\"",
                false, "", video_id);
        }

        const Value* media_item = a_get(data, "mediaItem");
        if (media_item && media_item->is_object()) {
            if (const Value* t = a_get(*media_item, "title"))
                a_set_value(out, "title", *t);
            // ('mediaItem', ('lead', 'body')) with get_all=False:
            // first present, non-null alternative ('' included).
            for (const char* key : {"lead", "body"}) {
                const Value* d = a_get(*media_item, key);
                if (d && !d->is_null()) {
                    out.set("description", d->deep_copy());
                    break;
                }
            }
            a_set_ll(out, "duration",
                     a_int_field(*media_item, "duration"));
            const Value* aired = a_get(*media_item, "aired_at");
            if (aired && aired->is_string())
                a_set_ll(out, "timestamp",
                         parse_iso8601(aired->as_string()));
            a_set_str(out, "thumbnail",
                      a_url_or_none(
                          a_get(*media_item, "largeThumbnail")));
        }
        return out;
    }

private:
    // Python _fix_nuxt_data: re.sub(
    // r'Object\.create\(null(?:,(\{.+\}))?\)',
    // lambda m: m.group(1) or 'null', webpage). std::regex is
    // enough here (no lookahead/backreference); '.' excludes
    // newlines in both engines and \{.+\} is greedy in both.
    static std::string a_fix_nuxt_data(const std::string& webpage) {
        static const std::regex re(
            R"RE(Object\.create\(null(?:,(\{.+\}))?\))RE");
        std::string out;
        auto begin = std::sregex_iterator(webpage.begin(),
                                          webpage.end(), re);
        size_t last = 0;
        for (auto it = begin; it != std::sregex_iterator();
             ++it) {
            const std::smatch& m = *it;
            out += webpage.substr(
                last, static_cast<size_t>(m.position()) - last);
            out += m[1].matched ? m[1].str() : "null";
            last = static_cast<size_t>(m.position() + m.length());
        }
        out += webpage.substr(last);
        return out;
    }
};

// ===== mailru =====
// Deviations from Python (also noted inline):
//  - _get_cookies('https://my.mail.ru').get('video_key') +
//    _set_cookie(hostname, 'video_key', ...) are not ported:
//    the injected fetcher has no cookie jar and FetchResult
//    exposes no Set-Cookie, and there is nowhere to set a
//    cookie for the later download. Unlike the batch2
//    amazonminitv session-id stub, no placeholder is sent
//    anywhere -- the cookie never appears in extraction
//    requests or in the info dict, so extraction output is
//    identical; only the eventual format download may lack
//    the video_key cookie a real service expects. Helper
//    request: expose response cookies (or a cookie jar) on
//    FetchResult / ExtractContext so _get_cookies/_set_cookie
//    can be ported (same request as batch2 amazonminitv).
//  - Upstream bug fixed: when the page config yields no
//    metaUrl, meta_url is None and re.match(r'\/\+\/', None)
//    raises TypeError, making the documented "Fallback old
//    approach" (api.video.mail.ru) unreachable except via an
//    empty-string metaUrl. Here None is treated like '' so
//    the fallback runs. This is the one place the port
//    succeeds where upstream crashes; the oracle pins both
//    the upstream crash and the ported behaviour.
//  - MailRuMusicSearch pagination is eager upstream already
//    (entries list), but unbounded if the server keeps
//    returning MusicData with no Results.music.Total; capped
//    at kAMailRuMaxPages (1000) pages, truncating with a
//    warning (batch1 mxplayer / batch2 hotstar precedent).
//    The upstream termination quirk is kept verbatim: the
//    total check is offset > total (not >=), so a total of
//    exactly 100 still fetches offsets 0, 100 and 200.
//  - Null-valued keys Python would emit are dropped (MailRu
//    id/thumbnail/timestamp/uploader/uploader_id/duration/
//    view_count, format format_id/height; track thumbnail/
//    uploader/uploader_id/duration/view_count/abr/track/
//    artist/album). Always-present upstream keys stay: MailRu
//    title/formats; track extractor_key/id/title/vcodec/url.
//  - Python KeyError/TypeError/AttributeError/StopIteration
//    paths become ExtractorError instead of crashing: page
//    config not an object (or its 'video' truthy but not an
//    object), video_data/videos/meta/author missing or of
//    the wrong type, meta title missing or not a string, a
//    format entry that is not an object, search response
//    with no dict element, MusicData missing/not a list, no
//    track with the requested File id, a matched track with
//    no URL. Non-dict items inside MusicData are skipped
//    where upstream t.get(...) would crash. Values Python
//    copies verbatim stay verbatim where the Value type
//    allows (format url/format_id, thumbnail, uploader,
//    track fields); f-string compositions (content_id,
//    track title) use str_or_none and fall back instead of
//    embedding a dict/list repr.

const size_t kAMailRuMaxPages = 1000;

class MailRuIE : public InfoExtractor {
public:
    std::string ie_key() const override { return "MailRu"; }
    std::string valid_url() const override {
        return R"RE(https?://(?:(?:www|m|videoapi)\.)?my\.mail\.ru/+(?:video/.*\#video=/?(?P<idv1>(?:[^/]+/){3}\d+)|(?:videos/embed/)?(?:(?P<idv2prefix>(?:[^/]+/+){2})(?:video/(?:embed/)?)?(?P<idv2suffix>[^/]+/\d+))(?:\.html)?|(?:video/embed|\+/video/meta)/(?P<metaid>\d+)))RE";
    }
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        auto [groups, positional] = match_valid_url(url);
        (void)positional;
        auto group = [&](const char* key)
            -> std::optional<std::string> {
            auto it = groups.find(key);
            if (it == groups.end() || it->second.empty())
                return std::nullopt;
            return it->second;
        };
        std::optional<std::string> meta_id = group("metaid");
        std::optional<std::string> video_id;
        std::optional<std::string> meta_url;

        if (meta_id) {
            meta_url =
                "https://my.mail.ru/+/video/meta/" + *meta_id;
        } else {
            video_id = group("idv1");
            if (!video_id) {
                auto prefix = group("idv2prefix");
                auto suffix = group("idv2suffix");
                video_id = prefix.value_or("") +
                           suffix.value_or("");
            }
            auto webpage = ctx.webpage(url, video_id);
            if (!webpage)
                throw ExtractorError("Unable to download webpage",
                                     false, "", video_id);
            SearchOpts opts;
            opts.default_value = Value("{}");
            opts.warn = ctx.warn;
            auto config_text = a_opt_string(search_regex(
                {R"RE((?s)<script[^>]+class="sp-video__page-config"[^>]*>(.+?)</script>)RE",
                 R"RE((?s)"video":\s*({.+?}),)RE"},
                *webpage, "page config", opts));
            auto page_config = parse_json_ie(
                config_text.value_or("{}"), video_id, nullptr,
                false, "", false, ctx.warn);
            if (page_config && page_config->truthy()) {
                if (!page_config->is_object())
                    throw ExtractorError(
                        "Unable to extract page config", false, "",
                        video_id);
                const Value* found =
                    a_first_truthy(*page_config, {"metaUrl"});
                if (!found) {
                    const Value* video =
                        a_get(*page_config, "video");
                    if (video && video->truthy()) {
                        if (!video->is_object())
                            throw ExtractorError(
                                "Unable to extract metaUrl", false,
                                "", video_id);
                        found = a_first_truthy(*video,
                                               {"metaUrl"});
                    }
                }
                if (!found)
                    found = a_first_truthy(*page_config,
                                           {"metadataUrl"});
                if (found) {
                    if (!found->is_string())
                        throw ExtractorError(
                            "Unable to extract metaUrl", false, "",
                            video_id);
                    meta_url = found->as_string();
                }
            }
        }

        // Fix meta_url if missing the host address. Deviation:
        // a missing meta_url falls through to the fallback
        // below instead of crashing in re.match (see header).
        if (meta_url && meta_url->rfind("/+/", 0) == 0)
            meta_url = urljoin("https://my.mail.ru", *meta_url);

        std::string err_id =
            video_id ? *video_id : meta_id.value_or("");
        std::optional<Value> video_data;
        if (meta_url && !meta_url->empty()) {
            video_data = ctx.json(
                *meta_url, err_id,
                !video_id.has_value(),
                "Downloading video meta JSON");
        }
        // Fallback old approach.
        if (!video_data || !video_data->truthy()) {
            video_data = ctx.json(
                "http://api.video.mail.ru/videos/" +
                    video_id.value_or("") + ".json?new=1",
                video_id, true, "Downloading video JSON");
        }
        if (!video_data || !video_data->is_object())
            throw ExtractorError("Unable to extract video data",
                                 false, "", err_id);

        // Deviation: video_key cookie read/set not ported
        // (see header); formats are unaffected.
        const Value& videos =
            a_require(*video_data, "videos",
                      err_id);
        if (!videos.is_array())
            throw ExtractorError("Unable to extract videos",
                                 false, "",
                                 err_id);
        std::vector<Value> formats;
        for (const Value& f : videos.as_array()) {
            if (!f.is_object())
                throw ExtractorError("Unable to extract videos",
                                     false, "",
                                     err_id);
            const Value* video_url = a_get(f, "url");
            if (!video_url || !video_url->truthy()) continue;
            const Value* format_id = a_get(f, "key");
            std::optional<long long> height;
            if (format_id && format_id->truthy() &&
                format_id->is_string())
                if (auto h = a_opt_string(search_regex(
                        {R"RE(^(\d+)[pP]$)RE"},
                        format_id->as_string(), "height",
                        a_default_none_opts(ctx))))
                    height = int_or_none(Value(*h));
            Value format = Value::object({});
            format.set("url", video_url->deep_copy());
            if (format_id) a_set_value(format, "format_id",
                                       *format_id);
            a_set_ll(format, "height", height);
            formats.push_back(std::move(format));
        }

        const Value& meta_data =
            a_require(*video_data, "meta",
                      err_id);
        if (!meta_data.is_object())
            throw ExtractorError("Unable to extract meta", false,
                                 "",
                                 err_id);
        const Value& title_v =
            a_require(meta_data, "title",
                      err_id);
        if (!title_v.is_string())
            throw ExtractorError("Unable to extract title", false,
                                 "",
                                 err_id);
        std::string title =
            remove_end(title_v.as_string(), ".mp4");

        const Value* author = a_get(*video_data, "author");
        if (!author || !author->is_object())
            throw ExtractorError("Unable to extract author",
                                 false, "",
                                 err_id);
        const Value* views = a_first_truthy(
            *video_data, {"viewsCount", "views_count"});

        std::optional<std::string> content_id = video_id;
        const Value* acc_id = a_get(meta_data, "accId");
        const Value* item_id = a_get(meta_data, "itemId");
        if (acc_id && acc_id->truthy() && item_id &&
            item_id->truthy()) {
            auto acc_s = str_or_none(*acc_id);
            auto item_s = str_or_none(*item_id);
            if (acc_s && item_s)
                content_id = *acc_s + "_" + *item_s;
        }

        Value out = Value::object({});
        a_set_str(out, "id", content_id);
        out.set("title", Value(title));
        if (const Value* t = a_get(meta_data, "poster"))
            a_set_value(out, "thumbnail", *t);
        a_set_ll(out, "timestamp",
                 a_int_field(meta_data, "timestamp"));
        if (const Value* u = a_get(*author, "name"))
            a_set_value(out, "uploader", *u);
        if (const Value* u =
                a_first_truthy(*author, {"id", "email"}))
            a_set_value(out, "uploader_id", *u);
        a_set_ll(out, "duration",
                 a_int_field(meta_data, "duration"));
        a_set_ll(out, "view_count",
                 views ? int_or_none(*views) : std::nullopt);
        out.set("formats", Value(Value::Array(formats.begin(),
                                              formats.end())));
        return out;
    }
};

// ---- MailRuMusicSearchBaseIE (plain struct, not registered) ----
struct MailRuMusicSearchBase {
    // Python _search. Returns the first dict element of the
    // response list.
    Value search(ExtractContext& ctx, const std::string& query,
                 const std::string& url,
                 const std::string& audio_id, long long limit = 100,
                 long long offset = 0) {
        // json.dumps({'music': {'limit': limit, 'offset':
        // offset}}) with Python's default separators.
        std::string search_params =
            "{\"music\": {\"limit\": " + std::to_string(limit) +
            ", \"offset\": " + std::to_string(offset) + "}}";
        auto resp = ctx.json(
            "https://my.mail.ru/cgi-bin/my/ajax", audio_id, true,
            "Downloading songs JSON page " +
                std::to_string(offset / limit + 1),
            {{"xemail", ""},
             {"ajax_call", "1"},
             {"func_name", "music.search"},
             {"mna", ""},
             {"mnb", ""},
             {"arg_query", query},
             {"arg_extended", "1"},
             {"arg_search_params", search_params},
             {"arg_limit", std::to_string(limit)},
             {"arg_offset", std::to_string(offset)}},
            {{"Referer", url},
             {"X-Requested-With", "XMLHttpRequest"}});
        if (resp && resp->is_array())
            for (const Value& e : resp->as_array())
                if (e.is_object()) return e.deep_copy();
        throw ExtractorError("Unable to extract search results",
                             false, "", audio_id);
    }

    // Python _extract_track. nullopt where upstream returns
    // None (missing/falsy URL or File with fatal=False; with
    // fatal=True a missing key raises upstream and here).
    static std::optional<Value> extract_track(
        const Value& t, bool fatal,
        const std::optional<std::string>& audio_id_hint) {
        const Value* audio_url = a_get(t, "URL");
        if (fatal && !audio_url)
            throw ExtractorError("Unable to extract URL", false,
                                 "", audio_id_hint);
        if (!audio_url || !audio_url->truthy())
            return std::nullopt;
        const Value* audio_id = a_get(t, "File");
        if (fatal && !audio_id)
            throw ExtractorError("Unable to extract File", false,
                                 "", audio_id_hint);
        if (!audio_id || !audio_id->truthy())
            return std::nullopt;

        std::optional<double> duration;
        if (auto d = a_int_field(t, "DurationInSeconds"))
            if (*d != 0) duration = static_cast<double>(*d);
        if (!duration)
            if (const Value* d =
                    a_first_truthy(t, {"Duration", "DurationStr"}))
                if (d->is_string())
                    duration = parse_duration(d->as_string());
        const Value* play_count =
            a_first_truthy(t, {"PlayCount", "PlayCount_hr"});
        const Value* track =
            a_first_truthy(t, {"Name", "Name_Text_HTML"});
        const Value* artist =
            a_first_truthy(t, {"Author", "Author_Text_HTML"});

        Value out = Value::object({});
        out.set("extractor_key", Value("MailRuMusic"));
        out.set("id", audio_id->deep_copy());
        if (track && artist && track->is_string() &&
            artist->is_string())
            out.set("title", Value(artist->as_string() + " - " +
                                   track->as_string()));
        else if (track)
            out.set("title", track->deep_copy());
        else
            out.set("title", audio_id->deep_copy());
        if (const Value* v = a_first_truthy(
                t, {"AlbumCoverURL", "FiledAlbumCover"}))
            a_set_value(out, "thumbnail", *v);
        if (const Value* v = a_first_truthy(
                t, {"OwnerName", "OwnerName_Text_HTML"}))
            a_set_value(out, "uploader", *v);
        if (const Value* v = a_get(t, "UploaderID"))
            a_set_value(out, "uploader_id", *v);
        a_set_double(out, "duration", duration);
        a_set_ll(out, "view_count",
                 play_count ? int_or_none(*play_count)
                            : std::nullopt);
        out.set("vcodec", Value("none"));
        a_set_ll(out, "abr", a_int_field(t, "BitRate"));
        if (track) a_set_value(out, "track", *track);
        if (artist) a_set_value(out, "artist", *artist);
        if (const Value* v = a_get(t, "Album"))
            a_set_value(out, "album", *v);
        out.set("url", audio_url->deep_copy());
        return out;
    }
};

class MailRuMusicIE : public InfoExtractor,
                      public MailRuMusicSearchBase {
public:
    std::string ie_key() const override {
        return "MailRuMusic";
    }
    std::string valid_url() const override {
        return R"RE(https?://my\.mail\.ru/+music/+songs/+[^/?#&]+-(?P<id>[\da-f]+))RE";
    }
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        std::string audio_id = match_id(url).value_or("");
        auto webpage = ctx.webpage(url, audio_id);
        if (!webpage)
            throw ExtractorError("Unable to download webpage",
                                 false, "", audio_id);
        auto title = og_search_title(
            *webpage, SearchOpts{std::nullopt, true, false, false,
                                 ctx.warn});
        if (!title)
            throw ExtractorError("Unable to extract title", false,
                                 "", audio_id);
        Value search_result = search(ctx, *title, url, audio_id);
        const Value& music_data =
            a_require(search_result, "MusicData", audio_id);
        if (!music_data.is_array())
            throw ExtractorError("Unable to extract MusicData",
                                 false, "", audio_id);
        const Value* matched = nullptr;
        for (const Value& t : music_data.as_array()) {
            if (!t.is_object()) continue;
            const Value* file = a_get(t, "File");
            if (file && file->is_string() &&
                file->as_string() == audio_id) {
                matched = &t;
                break;
            }
        }
        if (!matched)
            throw ExtractorError("Unable to extract track", false,
                                 "", audio_id);
        auto info = extract_track(*matched, true, audio_id);
        if (!info)
            throw ExtractorError("Unable to extract track", false,
                                 "", audio_id);
        info->set("title", Value(*title));
        return *info;
    }
};

class MailRuMusicSearchIE : public InfoExtractor,
                            public MailRuMusicSearchBase {
public:
    std::string ie_key() const override {
        return "MailRuMusicSearch";
    }
    std::string valid_url() const override {
        return R"RE(https?://my\.mail\.ru/+music/+search/+(?P<id>[^/?#&]+))RE";
    }
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        std::string query =
            url_unquote(match_id(url).value_or(""));
        std::vector<Value> entries;
        const long long limit = 100;
        long long offset = 0;
        for (size_t page = 0;; ++page) {
            if (page >= kAMailRuMaxPages) {
                if (ctx.warn)
                    ctx.warn(
                        "MailRuMusicSearch: truncating at " +
                        std::to_string(kAMailRuMaxPages) +
                        " pages");
                break;
            }
            Value search_result =
                search(ctx, query, url, query, limit, offset);
            const Value* music_data =
                a_get(search_result, "MusicData");
            if (!music_data || !music_data->truthy() ||
                !music_data->is_array())
                break;
            for (const Value& t : music_data->as_array()) {
                if (!t.is_object()) continue;
                if (auto track =
                        extract_track(t, false, query))
                    entries.push_back(std::move(*track));
            }
            // try_get(search, lambda x:
            // x['Results']['music']['Total'], int)
            std::optional<long long> total;
            const Value* results = a_get(search_result, "Results");
            const Value* music =
                results ? a_get(*results, "music") : nullptr;
            const Value* total_v =
                music ? a_get(*music, "Total") : nullptr;
            if (total_v) {
                if (total_v->is_number())
                    total = static_cast<long long>(
                        total_v->as_number());
                else if (total_v->is_bool())
                    total = total_v->as_bool() ? 1 : 0;
                else if (total_v->is_string())
                    total = int_or_none(*total_v);
            }
            if (total && offset > *total) break;
            offset += limit;
        }
        return playlist_result(
            Value(Value::Array(entries.begin(), entries.end())),
            query);
    }
};

// ===== mediasite =====
// Deviations from Python (also noted inline):
//  - _EMBED_REGEX and MediasiteIE._extract_embed_urls (which
//    smuggles {'UrlReferrer': url} into embed urls) are not
//    ported: there is no embed registry API (batch1/batch2
//    precedent). The receiving half is ported: real_extract
//    unsmuggles the incoming url and forwards UrlReferrer in
//    the GetPlayerOptions body exactly as upstream, so a
//    smuggled url handed to this extractor directly behaves
//    the same. Helper request: an embed registry /
//    _extract_embed_urls hook on InfoExtractor.
//  - The AntiForgeryToken / AntiForgeryHeaderName patterns
//    use a tempered-greedy backreference
//    (["'])(?P<value>(?:(?!\1).)+)\1, which PyRegex cannot
//    express (negative lookahead), so they are rewritten as
//    the equivalent alternation
//    (?:"([^"\n]+)"|'([^'\n]+)') (first non-null group wins
//    via search_regex; '.' excludes newline upstream, hence
//    the \n in the classes). The other quote character may
//    appear inside, exactly as upstream. The token itself is
//    page-issued and merely forwarded as a header; no token
//    value is hardcoded (tests use a placeholder fixture).
//  - Upstream bug fixed: presentation = player_options[
//    'Presentation']; title = presentation['Title'] runs
//    before the `if presentation is None: raise
//    ExtractorError('Mediasite says: ...', expected=True)`
//    check, so a null Presentation crashes with TypeError
//    and the expected-error branch is unreachable. Here the
//    None check runs first and raises the intended
//    expected ExtractorError. The oracle pins both.
//  - _download_webpage_handle's redirect target is
//    FetchResult::final_url via the public request_webpage
//    free function. service_path/thumbnail urljoin is the
//    shared helper: a protocol-relative value gains the
//    redirect scheme here, where upstream yt-dlp urljoin
//    returns it verbatim. Helper-level deviation. If the
//    scraped ServicePath text urljoins to nothing (empty
//    after clean_html), the upstream default service path
//    is used instead of upstream's 'None/GetPlayerOptions'.
//  - Slide filename templates: the {0:D<n>} -> {0:0<n>}
//    rewrite is upstream's; the final str.format is a local
//    subset covering {0}, {0:0<n>} and {{/}} escapes. Other
//    format specs are left verbatim instead of raising /
//    formatting as Python would. A non-numeric slide Number
//    is stringified for {0} and zero-padded as text for
//    {0:0<n>} (upstream would raise ValueError formatting a
//    string with a numeric spec).
//  - Null-valued keys Python would emit are dropped
//    (Mediasite title/description/duration/timestamp, format
//    ext, thumbnail url). Always-present upstream keys stay:
//    id/formats/thumbnails, format format_id/url (slides
//    format in full), thumbnail id/preference, catalog
//    playlist wrapper. Catalog entries are url_results with
//    ie_key 'Mediasite'; the named-catalog redirect carries
//    ie_key 'MediasiteCatalog'.
//  - Python KeyError/TypeError/AttributeError paths become
//    ExtractorError instead of crashing: GetPlayerOptions
//    response/'d' missing or not an object, Presentation
//    Title/Streams missing, a stream/video/slide entry that
//    is not an object, StreamType not an integral number
//    (upstream 'type%u' % value), slide SlideBaseUrl/
//    SlideImageFileNameTemplate/Slides/Time missing or of
//    the wrong type, a DefaultSlide without ImageFilename,
//    catalog response/PresentationDetailsList missing or of
//    the wrong type. Where upstream explicitly guards
//    (VideoUrls not a list -> [], catalog entries that are
//    not dicts or have no Id -> skipped, StreamType None ->
//    stream skipped) the guard is kept verbatim.

const char* kAMediasiteIdRe =
    R"RE((?:[0-9a-f]{32,34}|[0-9a-f]{8}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{12,14}))RE";

// Python fname_template.format(number) subset (see header).
std::string a_format_slide_template(const std::string& tmpl,
                                    const Value* number_v,
                                    long long fallback) {
    std::string number;
    bool numeric = false;
    long long number_ll = fallback;
    if (!number_v) {
        number = std::to_string(fallback);
        numeric = true;
    } else if (number_v->is_number()) {
        number_ll = static_cast<long long>(number_v->as_number());
        number = std::to_string(number_ll);
        numeric = true;
    } else if (auto s = str_or_none(*number_v)) {
        number = *s;
    }
    std::string out;
    for (size_t i = 0; i < tmpl.size();) {
        if (tmpl.compare(i, 2, "{{") == 0) {
            out += '{';
            i += 2;
        } else if (tmpl.compare(i, 2, "}}") == 0) {
            out += '}';
            i += 2;
        } else if (tmpl.compare(i, 3, "{0}") == 0) {
            out += number;
            i += 3;
        } else if (tmpl.compare(i, 4, "{0:0") == 0) {
            size_t j = i + 4;
            long long width = 0;
            bool digits = false;
            while (j < tmpl.size() && tmpl[j] >= '0' &&
                   tmpl[j] <= '9') {
                width = width * 10 + (tmpl[j] - '0');
                digits = true;
                ++j;
            }
            if (digits && j < tmpl.size() && tmpl[j] == '}') {
                std::string padded = number;
                if (numeric && number_ll < 0) {
                    // Python format(-1, '04') == '-001'.
                    std::string digits_part = number.substr(1);
                    while (static_cast<long long>(
                               digits_part.size()) + 1 <
                           width)
                        digits_part = "0" + digits_part;
                    padded = "-" + digits_part;
                } else {
                    while (static_cast<long long>(padded.size()) <
                           width)
                        padded = "0" + padded;
                }
                out += padded;
                i = j + 1;
            } else {
                out += tmpl[i++];
            }
        } else {
            out += tmpl[i++];
        }
    }
    return out;
}

class MediasiteIE : public InfoExtractor {
public:
    std::string ie_key() const override { return "Mediasite"; }
    std::string valid_url() const override {
        return std::string(
                   R"RE((?i)https?://[^/]+/Mediasite/(?:Play|Showcase/[^/#?]+/Presentation)/(?P<id>)RE") +
               kAMediasiteIdRe + R"RE()(?P<query>\?[^#]+|))RE";
    }
    Value real_extract(const std::string& smuggled_url,
                       ExtractContext& ctx) override {
        auto [url, smuggled] =
            unsmuggle_url(smuggled_url, Value::object({}));
        std::string url_referrer;
        if (smuggled)
            if (const Value* r = a_get(*smuggled, "UrlReferrer"))
                if (r->is_string()) url_referrer = r->as_string();
        auto [groups, positional] = match_valid_url(url);
        (void)positional;
        std::string resource_id = groups["id"];
        std::string query;
        if (auto it = groups.find("query"); it != groups.end())
            query = it->second;

        auto handle = request_webpage(ctx.fetch, url, resource_id);
        if (!handle)
            throw ExtractorError("Unable to download webpage",
                                 false, "", resource_id);
        std::string webpage = handle->content;
        std::string redirect_url = handle->final_url;

        SearchOpts service_opts;
        service_opts.default_value =
            Value("/Mediasite/PlayerService/PlayerService.svc/"
                  "json");
        service_opts.warn = ctx.warn;
        auto service_text = a_opt_string(html_search_regex(
            {R"RE(<div[^>]+\bid=["']ServicePath[^>]+>(.+?)</div>)RE"},
            webpage, "service path", service_opts));
        std::string service_path =
            urljoin(redirect_url, service_text.value_or(""))
                .value_or(urljoin(
                              redirect_url,
                              "/Mediasite/PlayerService/"
                              "PlayerService.svc/json")
                              .value_or(""));

        Value request_body = Value::object(
            {{"getPlayerOptionsRequest",
              Value::object(
                  {{"ResourceId", Value(resource_id)},
                   {"QueryString", Value(query)},
                   {"UrlReferrer", Value(url_referrer)},
                   {"UseScreenReader", Value(false)}})}});
        auto resp = download_json(
            ctx.fetch, service_path + "/GetPlayerOptions",
            resource_id, std::nullopt, true, request_body.dump(),
            {{"Content-type", "application/json; charset=utf-8"},
             {"X-Requested-With", "XMLHttpRequest"}},
            {}, nullptr, ctx.warn);
        if (!resp || !resp->is_object())
            throw ExtractorError("Unable to extract player options",
                                 false, "", resource_id);
        const Value& player_options =
            a_require(*resp, "d", resource_id);
        if (!player_options.is_object())
            throw ExtractorError("Unable to extract player options",
                                 false, "", resource_id);

        // Deviation: None check before Title (see header).
        const Value* presentation_v =
            a_get(player_options, "Presentation");
        if (!presentation_v || presentation_v->is_null()) {
            const Value* message = a_get(
                player_options, "PlayerPresentationStatusMessage");
            throw ExtractorError(
                "Mediasite says: " +
                    (message && message->is_string()
                         ? message->as_string()
                         : a_repr(message)),
                true, "", resource_id);
        }
        if (!presentation_v->is_object())
            throw ExtractorError("Unable to extract Presentation",
                                 false, "", resource_id);
        const Value& presentation = *presentation_v;
        const Value& title =
            a_require(presentation, "Title", resource_id);
        const Value& streams =
            a_require(presentation, "Streams", resource_id);
        if (!streams.is_array())
            throw ExtractorError("Unable to extract Streams",
                                 false, "", resource_id);

        const Value* images = nullptr;
        if (const Value* layout =
                a_get(player_options, "PlayerLayoutOptions"))
            if (const Value* imgs = a_get(*layout, "Images"))
                if (imgs->is_object()) images = imgs;

        std::vector<Value> thumbnails;
        std::vector<Value> formats;
        size_t snum = 0;
        for (const Value& stream : streams.as_array()) {
            ++snum;
            if (!stream.is_object())
                throw ExtractorError("Unable to extract Streams",
                                     false, "", resource_id);
            const Value* stream_type_v =
                a_get(stream, "StreamType");
            if (!stream_type_v || stream_type_v->is_null())
                continue;
            long long stream_type;
            if (stream_type_v->is_bool())
                stream_type = stream_type_v->as_bool() ? 1 : 0;
            else if (stream_type_v->is_number() &&
                     std::trunc(stream_type_v->as_number()) ==
                         stream_type_v->as_number())
                stream_type = static_cast<long long>(
                    stream_type_v->as_number());
            else
                throw ExtractorError("Unable to extract StreamType",
                                     false, "", resource_id);

            std::string stream_id;
            switch (stream_type) {
                case 0: stream_id = "video1"; break;
                case 2: stream_id = "slide"; break;
                case 3: stream_id = "presentation"; break;
                case 4: stream_id = "video2"; break;
                case 5: stream_id = "video3"; break;
                default:
                    stream_id =
                        "type" + std::to_string(stream_type);
                    break;
            }

            std::vector<Value> stream_formats;
            const Value* video_urls = a_get(stream, "VideoUrls");
            if (video_urls && video_urls->is_array()) {
                size_t unum = 0;
                for (const Value& video :
                     video_urls->as_array()) {
                    ++unum;
                    if (!video.is_object())
                        throw ExtractorError(
                            "Unable to extract VideoUrls", false,
                            "", resource_id);
                    auto video_url =
                        a_url_or_none(a_get(video, "Location"));
                    if (!video_url) continue;
                    const Value* media_type =
                        a_get(video, "MediaType");
                    std::string media_type_s =
                        media_type && media_type->is_string()
                            ? media_type->as_string()
                            : "";
                    const Value* mime = a_get(video, "MimeType");
                    auto ext = mimetype2ext(
                        mime && mime->is_string()
                            ? std::optional<std::string>(
                                  mime->as_string())
                            : std::nullopt);
                    std::string format_id =
                        stream_id + "-" +
                        std::to_string(snum - 1) + "." +
                        std::to_string(unum - 1);
                    if (media_type_s == "SS") {
                        ManifestOpts opts;
                        opts.ism_id = format_id;
                        opts.fatal = false;
                        auto fmts = ctx.ism_formats(
                            *video_url, resource_id, opts);
                        stream_formats.insert(
                            stream_formats.end(), fmts.begin(),
                            fmts.end());
                    } else if (media_type_s == "Dash") {
                        ManifestOpts opts;
                        opts.mpd_id = format_id;
                        opts.fatal = false;
                        auto fmts = ctx.mpd_formats(
                            *video_url, resource_id, opts);
                        stream_formats.insert(
                            stream_formats.end(), fmts.begin(),
                            fmts.end());
                    } else if (ext && (*ext == "m3u" ||
                                       *ext == "m3u8")) {
                        M3u8Opts opts;
                        opts.m3u8_id = format_id;
                        opts.fatal = false;
                        auto fmts = ctx.m3u8_formats(
                            *video_url, resource_id, opts);
                        stream_formats.insert(
                            stream_formats.end(), fmts.begin(),
                            fmts.end());
                    } else {
                        Value format = Value::object({});
                        format.set("format_id", Value(format_id));
                        format.set("url", Value(*video_url));
                        a_set_str(format, "ext", ext);
                        stream_formats.push_back(
                            std::move(format));
                    }
                }
            }

            const Value* has_slides =
                a_get(stream, "HasSlideContent");
            if (has_slides && has_slides->truthy() && images)
                stream_formats.push_back(extract_slides(
                    ctx, stream_id, snum - 1, stream,
                    a_get(presentation, "Duration"), *images,
                    resource_id));

            // Disprefer 'secondary' streams.
            if (stream_type != 0)
                for (Value& fmt : stream_formats)
                    fmt.set("quality", Value(-10));

            const Value* thumbnail_url =
                a_get(stream, "ThumbnailUrl");
            if (thumbnail_url && thumbnail_url->truthy()) {
                Value thumb = Value::object({});
                thumb.set("id", Value(stream_id + "-" +
                                      std::to_string(snum - 1)));
                if (thumbnail_url->is_string())
                    a_set_str(thumb, "url",
                              urljoin(redirect_url,
                                      thumbnail_url->as_string()));
                thumb.set("preference",
                          Value(stream_type != 0 ? -1 : 0));
                thumbnails.push_back(std::move(thumb));
            }
            formats.insert(formats.end(), stream_formats.begin(),
                           stream_formats.end());
        }

        Value out = Value::object({});
        out.set("id", Value(resource_id));
        a_set_value(out, "title", title);
        if (const Value* d = a_get(presentation, "Description"))
            a_set_value(out, "description", *d);
        if (const Value* d = a_get(presentation, "Duration"))
            a_set_double(out, "duration", float_or_none(*d, 1000));
        if (const Value* t = a_get(presentation, "UnixTime"))
            a_set_double(out, "timestamp",
                         float_or_none(*t, 1000));
        out.set("formats", Value(Value::Array(formats.begin(),
                                              formats.end())));
        out.set("thumbnails",
                Value(Value::Array(thumbnails.begin(),
                                   thumbnails.end())));
        return out;
    }

private:
    // Python __extract_slides.
    static Value extract_slides(ExtractContext& ctx,
                                const std::string& stream_id,
                                size_t snum, const Value& stream,
                                const Value* duration,
                                const Value& images,
                                const std::string& resource_id) {
        const Value& base_v =
            a_require(stream, "SlideBaseUrl", resource_id);
        const Value& tmpl_v = a_require(
            stream, "SlideImageFileNameTemplate", resource_id);
        const Value& slides =
            a_require(stream, "Slides", resource_id);
        if (!base_v.is_string() || !tmpl_v.is_string() ||
            !slides.is_array())
            throw ExtractorError("Unable to extract slides", false,
                                 "", resource_id);
        std::string slide_base_url = base_v.as_string();
        std::string fname_template = tmpl_v.as_string();
        if (fname_template != "slide_{0:D4}.jpg" && ctx.warn)
            ctx.warn(
                "Unusual slide file name template; report a bug "
                "if slide downloading fails");
        // re.sub(r'\{0:D([0-9]+)\}', r'{0:0\1}', fname_template)
        {
            static const std::regex re(R"RE(\{0:D([0-9]+)\})RE");
            fname_template =
                std::regex_replace(fname_template, re, "{0:0$1}");
        }

        auto slide_time = [&](const Value& slide)
            -> std::optional<double> {
            const Value* t = a_get(slide, "Time");
            if (!t) return std::nullopt;
            if (t->is_number()) return t->as_number();
            if (t->is_bool()) return t->as_bool() ? 1 : 0;
            return std::nullopt;
        };

        std::vector<Value> fragments;
        const auto& slide_list = slides.as_array();
        for (size_t i = 0; i < slide_list.size(); ++i) {
            const Value& slide = slide_list[i];
            if (!slide.is_object())
                throw ExtractorError("Unable to extract slides",
                                     false, "", resource_id);
            auto time = slide_time(slide);
            if (!time)
                throw ExtractorError("Unable to extract slides",
                                     false, "", resource_id);
            if (i == 0 && *time > 0) {
                const Value* default_slide =
                    a_get(images, "DefaultSlide");
                if (!default_slide || default_slide->is_null())
                    default_slide =
                        a_get(images, "DefaultStreamImage");
                if (default_slide && !default_slide->is_null()) {
                    const Value* filename =
                        a_get(*default_slide, "ImageFilename");
                    if (!filename)
                        throw ExtractorError(
                            "Unable to extract slides", false, "",
                            resource_id);
                    if (!filename->is_null()) {
                        Value fragment = Value::object({});
                        fragment.set("path",
                                     filename->deep_copy());
                        fragment.set("duration",
                                     Value(*time / 1000));
                        fragments.push_back(
                            std::move(fragment));
                    }
                }
            }
            // try_call(next slide Time, presentation Duration,
            // this slide Time; expected int/float)
            std::optional<double> next_time;
            if (i + 1 < slide_list.size() &&
                slide_list[i + 1].is_object())
                next_time = slide_time(slide_list[i + 1]);
            if (!next_time && duration) {
                if (duration->is_number())
                    next_time = duration->as_number();
                else if (duration->is_bool())
                    next_time = duration->as_bool() ? 1 : 0;
            }
            if (!next_time) next_time = time;
            Value fragment = Value::object({});
            fragment.set(
                "path",
                Value(a_format_slide_template(
                    fname_template, a_get(slide, "Number"),
                    static_cast<long long>(i + 1))));
            fragment.set("duration",
                         Value((*next_time - *time) / 1000));
            fragments.push_back(std::move(fragment));
        }

        Value out = Value::object({});
        out.set("format_id",
                Value(stream_id + "-" + std::to_string(snum) +
                      ".slides"));
        out.set("ext", Value("mhtml"));
        out.set("url", Value(slide_base_url));
        out.set("protocol", Value("mhtml"));
        out.set("acodec", Value("none"));
        out.set("vcodec", Value("none"));
        out.set("format_note", Value("Slides"));
        out.set("fragments",
                Value(Value::Array(fragments.begin(),
                                   fragments.end())));
        out.set("fragment_base_url", Value(slide_base_url));
        return out;
    }
};

class MediasiteCatalogIE : public InfoExtractor {
public:
    std::string ie_key() const override {
        return "MediasiteCatalog";
    }
    std::string valid_url() const override {
        return std::string(
                   R"RE((?i)(?P<url>https?://[^/]+/Mediasite)/Catalog/Full/(?P<catalog_id>)RE") +
               kAMediasiteIdRe +
               R"RE()(?:/(?P<current_folder_id>)RE" +
               kAMediasiteIdRe +
               R"RE()/(?P<root_dynamic_folder_id>)RE" +
               kAMediasiteIdRe + R"RE())?)RE";
    }
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        auto [groups, positional] = match_valid_url(url);
        (void)positional;
        std::string mediasite_url = groups["url"];
        std::string catalog_id = groups["catalog_id"];
        std::string current_folder_id = catalog_id;
        if (auto it = groups.find("current_folder_id");
            it != groups.end() && !it->second.empty())
            current_folder_id = it->second;
        std::optional<std::string> root_dynamic_folder_id;
        if (auto it = groups.find("root_dynamic_folder_id");
            it != groups.end() && !it->second.empty())
            root_dynamic_folder_id = it->second;

        auto webpage = ctx.webpage(url, catalog_id);
        if (!webpage)
            throw ExtractorError("Unable to download webpage",
                                 false, "", catalog_id);

        // AntiForgeryToken is optional. Tempered-greedy
        // original rewritten as an alternation (see header).
        auto anti_forgery_token = a_opt_string(search_regex(
            {R"RE(AntiForgeryToken\s*:\s*(?:"([^"\n]+)"|'([^'\n]+)'))RE"},
            *webpage, "anti forgery token",
            a_default_none_opts(ctx)));
        std::string anti_forgery_header =
            "X-SOFO-AntiForgeryHeader";
        if (anti_forgery_token) {
            SearchOpts opts;
            opts.default_value = Value(anti_forgery_header);
            opts.warn = ctx.warn;
            if (auto header = a_opt_string(search_regex(
                    {R"RE(AntiForgeryHeaderName\s*:\s*(?:"([^"\n]+)"|'([^'\n]+)'))RE"},
                    *webpage, "anti forgery header name", opts)))
                anti_forgery_header = *header;
        }

        Value data = Value::object(
            {{"IsViewPage", Value(true)},
             {"IsNewFolder", Value(true)},
             {"AuthTicket", Value()},
             {"CatalogId", Value(catalog_id)},
             {"CurrentFolderId", Value(current_folder_id)},
             {"RootDynamicFolderId",
              root_dynamic_folder_id
                  ? Value(*root_dynamic_folder_id)
                  : Value()},
             {"ItemsPerPage", Value(1000)},
             {"PageIndex", Value(0)},
             {"PermissionMask", Value("Execute")},
             {"CatalogSearchType", Value("SearchInFolder")},
             {"SortBy", Value("Date")},
             {"SortDirection", Value("Descending")},
             {"StartDate", Value()},
             {"EndDate", Value()},
             {"StatusFilterList", Value()},
             {"PreviewKey", Value()},
             {"Tags", Value(Value::Array{})}});
        std::map<std::string, std::string> headers = {
            {"Content-Type", "application/json; charset=UTF-8"},
            {"Referer", url},
            {"X-Requested-With", "XMLHttpRequest"}};
        if (anti_forgery_token)
            headers[anti_forgery_header] = *anti_forgery_token;

        auto catalog = download_json(
            ctx.fetch,
            mediasite_url +
                "/Catalog/Data/GetPresentationsForFolder",
            catalog_id, std::nullopt, true, data.dump(), headers,
            {}, nullptr, ctx.warn);
        if (!catalog || !catalog->is_object())
            throw ExtractorError("Unable to extract catalog",
                                 false, "", catalog_id);
        const Value& details = a_require(
            *catalog, "PresentationDetailsList", catalog_id);
        if (!details.is_array())
            throw ExtractorError(
                "Unable to extract PresentationDetailsList", false,
                "", catalog_id);

        std::vector<Value> entries;
        for (const Value& video : details.as_array()) {
            if (!video.is_object()) continue;
            const Value* id_v = a_get(video, "Id");
            auto video_id =
                id_v ? str_or_none(*id_v) : std::nullopt;
            if (!video_id || video_id->empty()) continue;
            entries.push_back(url_result(
                mediasite_url + "/Play/" + *video_id, "Mediasite",
                *video_id));
        }

        // try_get(catalog, lambda x:
        // x['CurrentFolder']['Name'], str)
        std::optional<std::string> title;
        if (const Value* folder = a_get(*catalog, "CurrentFolder"))
            if (const Value* name = a_get(*folder, "Name"))
                if (name->is_string()) title = name->as_string();
        return playlist_result(
            Value(Value::Array(entries.begin(), entries.end())),
            catalog_id, title);
    }
};

class MediasiteNamedCatalogIE : public InfoExtractor {
public:
    std::string ie_key() const override {
        return "MediasiteNamedCatalog";
    }
    std::string valid_url() const override {
        return R"RE((?i)(?P<url>https?://[^/]+/Mediasite)/Catalog/catalogs/(?P<catalog_name>[^/?#&]+))RE";
    }
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        auto [groups, positional] = match_valid_url(url);
        (void)positional;
        std::string mediasite_url = groups["url"];
        std::string catalog_name = groups["catalog_name"];
        auto webpage = ctx.webpage(url, catalog_name);
        if (!webpage)
            throw ExtractorError("Unable to download webpage",
                                 false, "", catalog_name);
        auto catalog_id = a_opt_string(search_regex(
            {std::string(R"RE(CatalogId\s*:\s*["']()RE") +
             kAMediasiteIdRe + ")"},
            *webpage, "catalog id",
            SearchOpts{std::nullopt, true, false, false,
                       ctx.warn}));
        if (!catalog_id)
            throw ExtractorError("Unable to extract catalog id",
                                 false, "", catalog_name);
        return url_result(
            mediasite_url + "/Catalog/Full/" + *catalog_id,
            "MediasiteCatalog", *catalog_id);
    }
};

}  // namespace

// Registration order: global _extractors.py order. Load-bearing
// (MailRu swallows crafted music URLs and my.mail.ru Mediasite
// URLs; see header) -- do not reorder the mailru trio or move
// mediasite before mailru when merging.
void register_lsm_mailru_mediasite_extractors(
    std::vector<std::shared_ptr<InfoExtractor>>& out) {
    out.push_back(std::make_shared<LSMLREmbedIE>());
    out.push_back(std::make_shared<LSMLTVEmbedIE>());
    out.push_back(std::make_shared<LSMReplayIE>());
    out.push_back(std::make_shared<MailRuIE>());
    out.push_back(std::make_shared<MailRuMusicIE>());
    out.push_back(std::make_shared<MailRuMusicSearchIE>());
    out.push_back(std::make_shared<MediasiteCatalogIE>());
    out.push_back(std::make_shared<MediasiteIE>());
    out.push_back(std::make_shared<MediasiteNamedCatalogIE>());
}

}  // namespace ytdlp

// Site extractors, name-based batch3 part B (draft):
// niconicochannelplus.py (426 lines upstream) + panopto.py
// (598 lines upstream), 6 registered classes. Coordinator: paste
// the anonymous-namespace body into the batch3 group file inside
// `namespace ytdlp { namespace { ... } }`, declare
// register_niconicochannelplus_panopto_extractors() in the group
// header and call it from the group registration. Self-contained
// TU; only public helper headers; no core/shared files edited.
// All network access goes through the injected fetcher; tests
// serve canned fixtures only, no real site is contacted.
// niconicochannelplus is separate from niconico.py (nicovideo.jp);
// neither site exists elsewhere in the tree (grep over src/tests/
// scripts/CMakeLists.txt for niconicochannelplus|nicochannel|
// panopto: no extractor hits), so there is no cross-group ordering
// constraint beyond the relative order below.
//
// Classes (definitions in upstream file order; ie_key is the class
// name minus 'IE', NOT IE_NAME, so NiconicoChannelPlusChannelVideos
// /...ChannelLives, not 'NiconicoChannelPlus:channel:videos' /
// '...:channel:lives'; the url_result ie_key hints use the same
// convention, as in batch1/batch2):
//   niconicochannelplus.py: NiconicoChannelPlus,
//     NiconicoChannelPlusChannelVideos,
//     NiconicoChannelPlusChannelLives.
//     NiconicoChannelPlusBaseIE and
//     NiconicoChannelPlusChannelBaseIE are plain structs (not
//     registered), following the batch1/batch2 base-struct
//     precedent; concrete classes inherit InfoExtractor + base.
//   panopto.py: Panopto, PanoptoPlaylist, PanoptoList.
//     PanoptoBaseIE is a plain struct (not registered).
//
// Registration order: sites in task order; within
// niconicochannelplus, _extractors.py order (ChannelLives,
// ChannelVideos, NiconicoChannelPlus). Those three patterns are
// disjoint (/<channel>/(video|live)/sm\w+ vs /<id>/videos vs
// /<id>/lives; a channel literally named e.g. 'videos' still
// cannot make two match, because the main pattern needs a
// video|live segment and an sm-code after it), and nicochannel.jp
// is disjoint from *.panopto.com/eu and from nicovideo.jp
// (niconico.py, not ported here). Panopto order IS load-bearing
// and deliberately deviates from _extractors.py (Panopto,
// PanoptoList, PanoptoPlaylist): upstream PanoptoIE.suitable()
// returns False when PanoptoPlaylistIE matches, because a
// Viewer/Embed URL carrying both pid= and id= matches both
// patterns. InfoExtractor::suitable() is non-virtual in this tree,
// so the exclusion is emulated by registering PanoptoPlaylist
// BEFORE Panopto (WashingtonPost/YouNow precedent in groups
// 15/16). PanoptoList (/Pages/Sessions/List.aspx) is disjoint
// from both (/Pages/(Viewer|Embed).aspx). Final order:
// ChannelLives, ChannelVideos, NiconicoChannelPlus,
// PanoptoPlaylist, Panopto, PanoptoList. Do not sort by ie_key.
// Patterns are kept verbatim, including upstream quirks: the
// unescaped '.' in panopto.(?:com|eu) (panoptoXcom matches), the
// lowercase-only channel id class in ChannelVideos/Lives vs
// [\w.-]+ in the main pattern, and the unanchored tails
// (re.match prefix semantics via suitable()).
//
// Secrets: neither file hardcodes any secret/key upstream, so no
// placeholder constants are needed. The niconico session_id and
// comment access token are fetched at runtime and only ever
// forwarded to the endpoints upstream sends them to; test
// fixtures use obviously fake values.
//
// Deviations from Python (also noted inline):
//  - Panopto _EMBED_REGEX is not ported: there is no embed
//    registry API (batch1 precedent).
//  - Comments: Python returns a __post_extractor callable, which
//    a Value cannot carry. Here comments are fetched eagerly into
//    'comments' and comment_count is overwritten with their count
//    when params['getcomments'] (upstream spelling) or
//    params['get_comments'] (group30 convention) is truthy,
//    mirroring extract_comments' gating; fetching happens after
//    the info dict (incl. channel/age calls) is built, as the
//    post-extractor would run after _real_extract. The
//    ignoreerrors partial-comments path is not replicated: a
//    comment fetch failure throws like the non-ignoreerrors path.
//  - Subtitles follow extract_subtitles gating (writesubtitles /
//    listsubtitles params); otherwise only manifest subtitles are
//    merged, exactly like Python returning {} from
//    extract_subtitles. mark_watched is gated on the
//    mark_watched param plus cookiefile/cookiesfrombrowser being
//    present (upstream: login info or cookies passed; Panopto has
//    no login support and ExtractContext has no cookie jar, so
//    the cookie params are the observable approximation).
//  - Pagination/entries are eager (group convention) with safety
//    caps upstream lacks: 1000 pages for the niconico channel
//    lists and PanoptoList. A page is "last" when it yields fewer
//    entries than the page size (OnDemandPagedList semantics on
//    the yielded entries, so traverse-dropped items count
//    against the page). A failed page aborts the playlist
//    instead of yielding preceding entries first.
//  - Null-valued keys Python would emit are dropped (null-drop
//    convention); always-present upstream keys stay (id/formats/
//    live_status/channel_id/channel_url/_format_sort_fields/tags
//    for niconico -- tags is [] when absent, as traverse_obj's
//    branching path yields []; id/formats/subtitles/chapters/
//    cast/tags/thumbnail for panopto; playlist id/entries, and
//    title where upstream builds it from an f-string, including
//    the 'None-videos'/'None-lives' result when the channel name
//    lookup fails). traverse_obj {str} type filters and
//    int_or_none/str_or_none/url_or_none/unified_timestamp
//    transforms are replicated manually. author_is_uploader is
//    always present in comments (the {lambda} transform runs on
//    None upstream and yields False).
//  - Python KeyError/TypeError/AttributeError crash sites become
//    ExtractorError (noted inline): missing data/video_page/
//    session_id/access_token/authenticated_url, Delivery/Items
//    of the wrong type, non-JSON fragment values in PanoptoList,
//    non-list Results/Subfolders, malformed caption lines.
//    Values Python copies verbatim stay verbatim where the Value
//    type allows (numbers are doubles, so int/float distinction
//    is lost, e.g. Panopto Duration / AverageRating). The
//    playlist_result/url_result helpers take strings, so a
//    non-string Panopto playlist Name/Description or subfolder
//    ID/Name is stringified (b_py_str) instead of copied.
//  - get_first() quirks are preserved verbatim by using the
//    ported get_first (it prepends '...' to the path, so it
//    searches one level down): PanoptoPlaylist's
//    get_first(parse_qs(url), 'id') therefore always returns None
//    (parse_qs values are lists), so the --no-playlist branch is
//    dead upstream and stays dead here; PanoptoList's
//    get_first(response, 'Results'/'Subfolders'/'Name') only
//    finds them one level down (the ASP.NET {'d': {...}} shape),
//    and a top-level Results yields an empty playlist.
//  - Panopto stream URLs: upstream iterates a set() of
//    {StreamHttpUrl, StreamUrl}, whose order is nondeterministic
//    when both are present and distinct; here first-seen order
//    (StreamHttpUrl, then StreamUrl) is kept, deduped the same.
//    The thumbnail 'random=' cache-buster is a real random
//    double in [0,1) like upstream, but its decimal formatting
//    may differ from Python's repr.
//  - JSON POST bodies use Value::dump() (compact, UTF-8 kept)
//    instead of json.dumps' default spacing/ensure_ascii; the
//    JSON value is identical. Query/header maps are std::map
//    (sorted keys) where Python dicts keep insertion order; the
//    fetcher interface imposes this. write_debug is dropped;
//    report_warning goes through ctx.warn with the bare message
//    (extractor_common convention, incl. dropping
//    bug_reports_message() and the only_once prefix handling --
//    the PanoptoPlaylist non-Session warning still fires once).
//  - raise_login_required / raise_no_formats keep upstream's
//    messages and expected flags; raise_no_formats honours
//    ignore_no_formats_error / wait_for_video params (warn and
//    continue with no formats), as upstream.
//
// Standalone check used while drafting:
//   g++ -std=c++17 -DBATCH3_B_STANDALONE_MAIN -I<tree>/src
//     -I<tree>/tests batch3_draft_b.cpp batch3_draft_b_test.cpp
//     -L<tree>/build -lytdlp_cpp -lcrypto -o /tmp/test_batch3_b
#include "extractor_base.hpp"
#include "extractor_common.hpp"
#include "extractor_net.hpp"
#include "traversal.hpp"
#include "utils_date.hpp"
#include "utils_errors.hpp"
#include "utils_parse.hpp"
#include "utils_url.hpp"
#include <algorithm>
#include <cstdio>
#include <ctime>
#include <map>
#include <memory>
#include <optional>
#include <random>
#include <string>
#include <utility>
#include <vector>

namespace ytdlp {
namespace {

// ---- small Value helpers (b_-prefixed) ----

const Value* b_get(const Value& v, const std::string& key) {
    if (!v.is_object()) return nullptr;
    return v.find(key);
}
const Value* b_path(const Value& v,
                    const std::vector<std::string>& keys) {
    const Value* cur = &v;
    for (const auto& k : keys) {
        cur = b_get(*cur, k);
        if (!cur) return nullptr;
    }
    return cur;
}
bool b_truthy(const Value* v) { return v && v->truthy(); }
// Copy verbatim, dropping null (null-drop convention).
void b_set_value(Value& out, const char* key, const Value* v) {
    if (v && !v->is_null()) out.set(key, v->deep_copy());
}
void b_set_str(Value& out, const char* key,
               const std::optional<std::string>& v) {
    if (v) out.set(key, Value(*v));
}
void b_set_ll(Value& out, const char* key,
              const std::optional<long long>& v) {
    if (v) out.set(key, Value(*v));
}
bool b_param_truthy(ExtractContext& ctx, const char* key) {
    return b_truthy(b_get(ctx.params, key));
}
bool b_param_present(ExtractContext& ctx, const char* key) {
    const Value* v = b_get(ctx.params, key);
    return v && !v->is_null();
}
void b_warn(ExtractContext& ctx, const std::string& msg) {
    if (ctx.warn) ctx.warn(msg);
}
// Python str(v) for the JSON-shaped values f-strings interpolate.
std::string b_py_str(const Value& v) {
    if (v.is_null()) return "None";
    if (v.is_bool()) return v.as_bool() ? "True" : "False";
    if (v.is_string()) return v.as_string();
    if (v.is_number()) {
        double d = v.as_number();
        if (d == static_cast<long long>(d) &&
            d < 9007199254740992.0 && d > -9007199254740992.0)
            return std::to_string(static_cast<long long>(d));
        char buf[64];
        std::snprintf(buf, sizeof(buf), "%.17g", d);
        return buf;
    }
    return v.dump();
}
std::string b_py_str_opt(const Value* v) {
    return v ? b_py_str(*v) : std::string("None");
}
// traverse_obj(..., ('key', {str})): only strings survive.
std::optional<std::string> b_str_field(const Value& v,
                                       const char* key) {
    const Value* p = b_get(v, key);
    if (p && p->is_string()) return p->as_string();
    return std::nullopt;
}
// traverse_obj(..., ('key', {int_or_none})) / int_or_none(v.get()).
std::optional<long long> b_int_field(const Value& v,
                                     const char* key) {
    const Value* p = b_get(v, key);
    if (!p) return std::nullopt;
    return int_or_none(*p);
}
// traverse_obj(..., ('key', {unified_timestamp})).
std::optional<long long> b_unified(const Value* v) {
    if (!v || !v->is_string()) return std::nullopt;
    return unified_timestamp(v->as_string());
}
// traverse_obj(obj, ..., ...): ellipsis over a list yields its
// elements, over a dict its values, over anything else nothing
// (strings are not traversed).
std::vector<const Value*> b_ellipsis(const Value* v) {
    std::vector<const Value*> out;
    if (!v) return out;
    if (v->is_array())
        for (const Value& e : v->as_array()) out.push_back(&e);
    else if (v->is_object())
        for (const auto& kv : v->as_object()) out.push_back(&kv.second);
    return out;
}
// Python parent[key] where the result is subscripted/iterated:
// KeyError/TypeError/AttributeError -> ExtractorError.
const Value& b_require(const Value& parent, const char* key,
                       const std::string& video_id) {
    const Value* v = b_get(parent, key);
    if (!v)
        throw ExtractorError(
            std::string("Unable to extract ") + key, false, "",
            video_id);
    return *v;
}
// Python raise_no_formats(msg, expected=True, video_id=...).
// Returns true when extraction should continue with no formats.
bool b_raise_no_formats(ExtractContext& ctx, const std::string& msg,
                        const std::string& video_id) {
    if (b_param_truthy(ctx, "ignore_no_formats_error") ||
        b_param_truthy(ctx, "wait_for_video")) {
        b_warn(ctx, msg);
        return true;
    }
    throw ExtractorError(msg, true, "", video_id);
}
// Eager OnDemandPagedList: fetch pages until one yields fewer
// than page_size entries (see header for the cap deviation).
template <typename FetchPage>
Value b_eager_paged(int page_size, FetchPage&& fetch_page) {
    Value entries = Value::array({});
    for (int page = 0; page < 1000; ++page) {
        std::vector<Value> page_entries = fetch_page(page);
        size_t n = page_entries.size();
        for (Value& e : page_entries)
            entries.as_array().push_back(std::move(e));
        if (static_cast<int>(n) < page_size) return entries;
    }
    throw ExtractorError("Pagination exceeded 1000 pages");
}

// ===== niconicochannelplus =====
// Deviations specific to this site are in the file header.

struct NiconicoChannelPlusBase {
    static constexpr const char* kWebpageBaseUrl =
        "https://nicochannel.jp";

    // Python: _call_api. Returns nullopt only when fatal=false
    // and the fetch/parse failed (Python: False/None).
    static std::optional<Value> call_api(
        ExtractContext& ctx, const std::string& path,
        const std::string& item_id,
        const std::map<std::string, std::string>& query = {},
        const std::map<std::string, std::string>& headers = {},
        const std::optional<std::string>& data = std::nullopt,
        bool fatal = true) {
        return download_json(
            ctx.fetch, "https://nfc-api.nicochannel.jp/fc/" + path,
            item_id, std::nullopt, fatal, data, headers, query,
            nullptr, ctx.warn);
    }

    // Python: _find_fanclub_site_id. The traverse filter lambda
    // (v['domain'] == ...) swallows KeyError upstream, so entries
    // without a domain are skipped; the first match's id wins and
    // a falsy id (missing/null/0/'') is "does not exist".
    static std::string find_fanclub_site_id(
        ExtractContext& ctx, const std::string& channel_name) {
        auto resp = call_api(ctx, "content_providers/channels",
                             "channels/" + channel_name);
        const Value& providers = b_require(
            b_require(*resp, "data", channel_name),
            "content_providers", channel_name);
        std::string wanted =
            std::string(kWebpageBaseUrl) + "/" + channel_name;
        for (const Value* entry : b_ellipsis(&providers)) {
            const Value* domain = b_get(*entry, "domain");
            if (!domain || !domain->is_string() ||
                domain->as_string() != wanted)
                continue;
            const Value* id = b_get(*entry, "id");
            if (!b_truthy(id)) break;
            return b_py_str(*id);
        }
        throw ExtractorError(
            "Channel " + channel_name + " does not exist", true);
    }

    // Python: _get_channel_base_info / _get_channel_user_info:
    // traverse_obj(..., ('data', 'fanclub_site', {dict})) or {}.
    static Value channel_info(ExtractContext& ctx,
                              const std::string& fanclub_site_id,
                              const char* endpoint,
                              const std::optional<std::string>& data) {
        auto resp = call_api(
            ctx,
            "fanclub_sites/" + fanclub_site_id + "/" + endpoint,
            "fanclub_sites/" + fanclub_site_id, {}, {}, data,
            /*fatal=*/false);
        if (!resp) return Value::object({});
        const Value* site = b_path(*resp, {"data", "fanclub_site"});
        if (site && site->is_object()) return site->deep_copy();
        return Value::object({});
    }
    static Value get_channel_base_info(
        ExtractContext& ctx, const std::string& fanclub_site_id) {
        return channel_info(ctx, fanclub_site_id, "page_base_info",
                            std::nullopt);
    }
    static Value get_channel_user_info(
        ExtractContext& ctx, const std::string& fanclub_site_id) {
        // Python: data=json.dumps('null').encode('ascii'), i.e.
        // the JSON string "null", quotes included.
        return channel_info(ctx, fanclub_site_id, "user_info",
                            std::string("\"null\""));
    }
};

class NiconicoChannelPlusIE : public InfoExtractor,
                              public NiconicoChannelPlusBase {
public:
    std::string ie_key() const override {
        return "NiconicoChannelPlus";
    }
    std::string valid_url() const override {
        return R"(https?://nicochannel\.jp/(?P<channel>[\w.-]+)/(?:video|live)/(?P<code>sm\w+))";
    }

    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        auto [named, groups] = match_valid_url(url);
        std::string content_code = named.at("code");
        std::string channel_id = named.at("channel");
        std::string fanclub_site_id =
            find_fanclub_site_id(ctx, channel_id);

        auto resp = call_api(ctx, "video_pages/" + content_code,
                             content_code, {},
                             {{"fc_use_device", "null"}});
        const Value& data_json = b_require(
            b_require(*resp, "data", content_code), "video_page",
            content_code);
        if (!data_json.is_object())
            throw ExtractorError("Unable to extract video_page",
                                 false, "", content_code);

        auto [live_status, session_id] =
            get_live_status_and_session_id(ctx, content_code,
                                           data_json);
        const Value* release_str =
            b_get(data_json, "live_scheduled_start_at");

        Value formats = Value::array({});
        if (live_status == "is_upcoming") {
            std::string msg =
                b_truthy(release_str)
                    ? "This live event will begin at " +
                          b_py_str(*release_str) + " UTC"
                    : "This event has not started yet";
            // Throws unless ignore_no_formats_error/wait_for_video.
            b_raise_no_formats(ctx, msg, content_code);
        } else {
            // "authenticated_url" is a format string containing
            // "{session_id}" (Python str.format; other braces
            // would raise upstream and are left as-is here).
            const Value* auth_url = b_path(
                data_json, {"video_stream", "authenticated_url"});
            if (!auth_url || !auth_url->is_string())
                throw ExtractorError(
                    "Unable to extract authenticated_url", false, "",
                    content_code);
            std::string m3u8_url = auth_url->as_string();
            const std::string placeholder = "{session_id}";
            for (size_t pos = m3u8_url.find(placeholder);
                 pos != std::string::npos;
                 pos = m3u8_url.find(placeholder, pos)) {
                m3u8_url.replace(pos, placeholder.size(), session_id);
                pos += session_id.size();
            }
            for (Value& fmt : ctx.m3u8_formats(m3u8_url, content_code))
                formats.as_array().push_back(std::move(fmt));
        }

        Value out = Value::object({});
        out.set("id", Value(content_code));
        out.set("formats", std::move(formats));
        out.set("_format_sort_fields",
                Value::array({Value("tbr"), Value("vcodec"),
                              Value("acodec")}));
        Value base_info = get_channel_base_info(ctx, fanclub_site_id);
        b_set_value(out, "channel",
                    b_get(base_info, "fanclub_site_name"));
        out.set("channel_id", Value(channel_id));
        out.set("channel_url",
                Value(std::string(kWebpageBaseUrl) + "/" + channel_id));
        Value user_info = get_channel_user_info(ctx, fanclub_site_id);
        b_set_value(out, "age_limit",
                    b_path(user_info, {"content_provider", "age_limit"}));
        out.set("live_status", Value(live_status));
        b_set_ll(out, "release_timestamp", b_unified(release_str));
        // traverse_obj(data_json, {...}) with type/transform sets.
        b_set_str(out, "title", b_str_field(data_json, "title"));
        if (auto thumb = b_str_field(data_json, "thumbnail_url"))
            b_set_str(out, "thumbnail", url_or_none(*thumb));
        b_set_str(out, "description",
                  b_str_field(data_json, "description"));
        b_set_ll(out, "timestamp",
                 b_unified(b_get(data_json, "released_at")));
        if (const Value* afn =
                b_get(data_json, "active_video_filename"))
            b_set_ll(out, "duration", b_int_field(*afn, "length"));
        if (const Value* agg =
                b_get(data_json, "video_aggregate_info")) {
            b_set_ll(out, "comment_count",
                     b_int_field(*agg, "number_of_comments"));
            b_set_ll(out, "view_count",
                     b_int_field(*agg, "total_views"));
        }
        // ('video_tags', ..., 'tag', {str}): always a list.
        Value tags = Value::array({});
        for (const Value* tag :
             b_ellipsis(b_get(data_json, "video_tags")))
            if (auto t = b_str_field(*tag, "tag"))
                tags.as_array().push_back(Value(*t));
        out.set("tags", std::move(tags));

        // '__post_extractor': extract_comments(...), eager (see
        // header). comment_count is overwritten with the fetched
        // count, as the post-extractor's dict would merge over.
        if (b_param_truthy(ctx, "getcomments") ||
            b_param_truthy(ctx, "get_comments")) {
            const Value* group_id = b_path(
                data_json,
                {"video_comment_setting", "comment_group_id"});
            Value comments = get_comments(
                ctx, content_code,
                group_id ? *group_id : Value());
            long long count =
                static_cast<long long>(comments.as_array().size());
            out.set("comments", std::move(comments));
            out.set("comment_count", Value(count));
        }
        return out;
    }

private:
    // Python: _get_comments (eager array; a falsy comment_group_id
    // makes the upstream generator yield nothing).
    Value get_comments(ExtractContext& ctx,
                       const std::string& content_code,
                       const Value& comment_group_id) {
        Value comments = Value::array({});
        if (!comment_group_id.truthy()) return comments;
        std::string item_id = content_code + "/comments";
        auto token_resp = call_api(
            ctx, "video_pages/" + content_code + "/comments_user_token",
            item_id);
        const Value& access_token = b_require(
            b_require(*token_resp, "data", item_id), "access_token",
            item_id);

        // int_or_none(_configuration_arg('max_comments', [''])[0])
        // or 120.
        auto max_comments = configuration_arg(
            ctx.params, "max_comments", "NiconicoChannelPlus",
            std::vector<std::string>{""});
        long long limit = 120;
        if (!max_comments.empty())
            if (auto n = int_or_none(Value(max_comments[0])))
                if (*n) limit = *n;

        Value body = Value::object({});
        body.set("token", access_token.deep_copy());
        body.set("group_id", comment_group_id.deep_copy());
        auto comment_list = download_json(
            ctx.fetch, "https://comm-api.sheeta.com/messages.history",
            item_id, std::nullopt, true, body.dump(),
            {{"Content-Type", "application/json"}},
            {{"sort_direction", "asc"},
             {"limit", std::to_string(limit)}},
            nullptr, ctx.warn);

        for (const Value* comment : b_ellipsis(&*comment_list)) {
            Value out = Value::object({});
            b_set_str(out, "author", b_str_field(*comment, "nickname"));
            if (const Value* sender = b_get(*comment, "sender_id"))
                b_set_str(out, "author_id", str_or_none(*sender));
            if (const Value* id = b_get(*comment, "id"))
                b_set_str(out, "id", str_or_none(*id));
            b_set_str(out, "text", b_str_field(*comment, "message"));
            // (('updated_at', 'sent_at', 'created_at'),
            //  {unified_timestamp}): first branch that transforms
            // to a non-None timestamp wins.
            for (const char* key :
                 {"updated_at", "sent_at", "created_at"}) {
                if (auto ts = b_unified(b_get(*comment, key))) {
                    out.set("timestamp", Value(*ts));
                    break;
                }
            }
            // ('sender_id', {lambda x: x == '-1'}): the transform
            // also runs on a missing/None sender_id upstream,
            // yielding False, so this key is always present.
            const Value* sender = b_get(*comment, "sender_id");
            out.set("author_is_uploader",
                    Value(sender && sender->is_string() &&
                          sender->as_string() == "-1"));
            comments.as_array().push_back(std::move(out));
        }
        return comments;
    }

    // Python: _get_live_status_and_session_id.
    std::pair<std::string, std::string>
    get_live_status_and_session_id(ExtractContext& ctx,
                                   const std::string& content_code,
                                   const Value& data_json) {
        const Value* type = b_get(data_json, "type");
        std::string video_type =
            type && type->is_string() ? type->as_string() : "";
        bool has_type = type && type->is_string();
        bool live_finished =
            b_truthy(b_get(data_json, "live_finished_at"));

        std::string live_status;
        Value payload = Value::object({});
        if (has_type && video_type == "vod") {
            live_status = live_finished ? "was_live" : "not_live";
        } else if (has_type && video_type == "live") {
            if (!b_truthy(b_get(data_json, "live_started_at")))
                return {"is_upcoming", ""};
            if (!live_finished) {
                live_status = "is_live";
            } else {
                live_status = "was_live";
                payload.set("broadcast_type", Value("dvr"));
                bool allow_dvr = b_truthy(
                    b_path(data_json, {"video", "allow_dvr_flg"}));
                bool convert_to_vod = b_truthy(b_path(
                    data_json, {"video", "convert_to_vod_flg"}));
                if (!(allow_dvr && convert_to_vod))
                    throw ExtractorError(
                        "Live was ended, there is no video for "
                        "download.",
                        true, "", content_code);
            }
        } else {
            throw ExtractorError(
                "Unknown type: " + b_py_str_opt(type), false, "",
                content_code);
        }

        auto resp = call_api(
            ctx, "video_pages/" + content_code + "/session_ids",
            content_code + "/session", {},
            {{"Content-Type", "application/json"},
             {"fc_use_device", "null"},
             {"origin", "https://nicochannel.jp"}},
            payload.dump());
        const Value& session_id = b_require(
            b_require(*resp, "data", content_code), "session_id",
            content_code);
        return {live_status, b_py_str(session_id)};
    }
};

struct NiconicoChannelPlusChannelBase
    : public NiconicoChannelPlusBase {
    static constexpr int kPageSize = 12;

    // Python: _fetch_paged_channel_video_list (one page, eager).
    static std::vector<Value> fetch_paged_channel_video_list(
        ExtractContext& ctx, const std::string& path,
        std::map<std::string, std::string> query,
        const std::string& channel_name, const std::string& item_id,
        int page) {
        query["page"] = std::to_string(page + 1);
        query["per_page"] = std::to_string(kPageSize);
        auto resp = call_api(ctx, path, item_id, query,
                             {{"fc_use_device", "null"}});
        std::vector<Value> entries;
        // traverse_obj(response, ('data', 'video_pages', 'list',
        // ..., 'content_code')): entries without a non-null
        // content_code are dropped by traverse.
        const Value* list =
            b_path(*resp, {"data", "video_pages", "list"});
        for (const Value* item : b_ellipsis(list)) {
            const Value* code = b_get(*item, "content_code");
            if (!code || code->is_null()) continue;
            // "video/{content_code}" works for both VOD and live.
            entries.push_back(url_result(
                std::string(kWebpageBaseUrl) + "/" + channel_name +
                    "/video/" + b_py_str(*code),
                std::string("NiconicoChannelPlus")));
        }
        return entries;
    }
};

class NiconicoChannelPlusChannelVideosIE
    : public InfoExtractor,
      public NiconicoChannelPlusChannelBase {
public:
    std::string ie_key() const override {
        return "NiconicoChannelPlusChannelVideos";
    }
    std::string valid_url() const override {
        return R"(https?://nicochannel\.jp/(?P<id>[a-z\d\._-]+)/videos(?:\?.*)?)";
    }
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        std::string channel_id = match_id(url).value_or("");
        std::string fanclub_site_id =
            find_fanclub_site_id(ctx, channel_id);
        Value base_info = get_channel_base_info(ctx, fanclub_site_id);
        const Value* channel_name =
            b_get(base_info, "fanclub_site_name");
        // filter_dict({'tag': qs tag, 'sort': qs sort or
        // '-released_at', 'vod_type': qs vodType or '0'}).
        QueryParams qs = parse_qs(url);
        std::map<std::string, std::string> query;
        if (const auto* tag = qs.get("tag"))
            if (!tag->empty()) query["tag"] = (*tag)[0];
        const auto* sort = qs.get("sort");
        query["sort"] =
            sort && !sort->empty() ? (*sort)[0] : "-released_at";
        const auto* vod_type = qs.get("vodType");
        query["vod_type"] =
            vod_type && !vod_type->empty() ? (*vod_type)[0] : "0";
        std::string path =
            "fanclub_sites/" + fanclub_site_id + "/video_pages";
        Value entries = b_eager_paged(kPageSize, [&](int page) {
            return fetch_paged_channel_video_list(
                ctx, path, query, channel_id, channel_id + "/videos",
                page);
        });
        return playlist_result(
            entries, channel_id + "-videos",
            b_py_str_opt(channel_name) + "-videos");
    }
};

class NiconicoChannelPlusChannelLivesIE
    : public InfoExtractor,
      public NiconicoChannelPlusChannelBase {
public:
    std::string ie_key() const override {
        return "NiconicoChannelPlusChannelLives";
    }
    std::string valid_url() const override {
        return R"(https?://nicochannel\.jp/(?P<id>[a-z\d\._-]+)/lives)";
    }
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        std::string channel_id = match_id(url).value_or("");
        std::string fanclub_site_id =
            find_fanclub_site_id(ctx, channel_id);
        Value base_info = get_channel_base_info(ctx, fanclub_site_id);
        const Value* channel_name =
            b_get(base_info, "fanclub_site_name");
        // live_type 4 (all live archives); see upstream docstring
        // for why not 3.
        std::string path =
            "fanclub_sites/" + fanclub_site_id + "/live_pages";
        Value entries = b_eager_paged(kPageSize, [&](int page) {
            return fetch_paged_channel_video_list(
                ctx, path, {{"live_type", "4"}}, channel_id,
                channel_id + "/lives", page);
        });
        return playlist_result(
            entries, channel_id + "-lives",
            b_py_str_opt(channel_name) + "-lives");
    }
};

// ===== panopto =====
// Deviations specific to this site are in the file header
// (suitable() emulation, get_first quirks, embed regex).

struct PanoptoBase {
    // Python: BASE_URL_RE (note the unescaped '.' before com|eu,
    // kept verbatim).
    static std::string base_url_re() {
        return R"((?P<base_url>https?://[\w.-]+\.panopto.(?:com|eu)/Panopto))";
    }
    // Python: _SUB_LANG_MAPPING (panopto core.js).
    static std::optional<std::string> sub_lang(const Value& lang) {
        static const std::map<long long, const char*> kMapping = {
            {0, "en-US"}, {1, "en-GB"}, {2, "es-MX"}, {3, "es-ES"},
            {4, "de-DE"}, {5, "fr-FR"}, {6, "nl-NL"}, {7, "th-TH"},
            {8, "zh-CN"}, {9, "zh-TW"}, {10, "ko-KR"}, {11, "ja-JP"},
            {12, "ru-RU"}, {13, "pt-PT"}, {14, "pl-PL"}, {15, "en-AU"},
            {16, "da-DK"}, {17, "fi-FI"}, {18, "hu-HU"}, {19, "nb-NO"},
            {20, "sv-SE"}, {21, "it-IT"},
        };
        // Python dict lookup: 1.0 == 1 hits, '1' and True (== 1)
        // would too; JSON numbers land as doubles here, and a
        // bool lang is not expected, so only numbers are mapped.
        if (!lang.is_number()) return std::nullopt;
        double d = lang.as_number();
        if (d != static_cast<long long>(d)) return std::nullopt;
        auto it = kMapping.find(static_cast<long long>(d));
        if (it == kMapping.end()) return std::nullopt;
        return std::string(it->second);
    }

    // Python: _call_api. Returns nullopt for a falsy response
    // (Python: return None) and for a non-fatal fetch failure.
    // data is sent as a JSON body only when truthy, as upstream
    // (`json.dumps(data) if data else None`).
    static std::optional<Value> call_api(
        ExtractContext& ctx, const std::string& base_url,
        const std::string& path, const std::string& video_id,
        const std::optional<Value>& data = std::nullopt,
        bool fatal = true,
        const std::map<std::string, std::string>& query = {}) {
        std::optional<std::string> body;
        if (data && data->truthy()) body = data->dump();
        auto response = download_json(
            ctx.fetch, base_url + path, video_id, std::nullopt, fatal,
            body,
            {{"accept", "application/json"},
             {"content-type", "application/json"}},
            query, nullptr, ctx.warn);
        if (!response || !response->truthy()) return std::nullopt;
        const Value* error_code = b_get(*response, "ErrorCode");
        if (error_code && error_code->is_number() &&
            error_code->as_number() == 2) {
            // raise_login_required(method='cookies').
            throw ExtractorError(
                "This video is only available for registered users. "
                "Use --cookies-from-browser or --cookies for the "
                "authentication. See  https://github.com/yt-dlp/"
                "yt-dlp/wiki/FAQ#how-do-i-pass-cookies-to-yt-dlp  "
                "for how to manually pass cookies",
                true, "", video_id);
        }
        if (error_code && !error_code->is_null()) {
            std::string msg = "Panopto said: " +
                              b_py_str_opt(b_get(*response, "ErrorMessage"));
            if (fatal)
                throw ExtractorError(msg, true, "", video_id);
            b_warn(ctx, msg);
        }
        return response;
    }

    // Python: _parse_fragment -- parse_qs of the URL fragment,
    // json.loads of each first value. Malformed JSON crashes
    // upstream; here it is an ExtractorError.
    static Value parse_fragment(const std::string& url) {
        Value out = Value::object({});
        size_t hash = url.find('#');
        if (hash == std::string::npos) return out;
        std::string fragment = url.substr(hash + 1);
        QueryParams qs = parse_qs("https://example.com/?" + fragment);
        for (const auto& kv : qs.items) {
            if (kv.second.empty()) continue;
            try {
                out.set(kv.first, parse_json(kv.second[0]));
            } catch (const std::exception&) {
                throw ExtractorError(
                    "Unable to parse fragment parameter " + kv.first);
            }
        }
        return out;
    }
};

class PanoptoIE : public InfoExtractor, public PanoptoBase {
public:
    std::string ie_key() const override { return "Panopto"; }
    std::string valid_url() const override {
        return base_url_re() +
               R"(/Pages/(Viewer|Embed)\.aspx.*(?:\?|&)id=(?P<id>[a-f0-9-]+))";
    }
    // Python suitable() is False when PanoptoPlaylist matches;
    // emulated by registration order (see header).

    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        auto [named, groups] = match_valid_url(url);
        std::string base_url = named.at("base_url");
        std::string video_id = named.at("id");
        auto delivery_info = call_api(
            ctx, base_url, "/Pages/Viewer/DeliveryInfo.aspx", video_id,
            std::nullopt, true,
            {{"deliveryId", video_id},
             {"invocationId", ""},
             {"isLiveNotes", "false"},
             {"refreshAuthCookie", "true"},
             {"isActiveBroadcast", "false"},
             {"isEditing", "false"},
             {"isKollectiveAgentInstalled", "false"},
             {"isEmbed", "false"},
             {"responseType", "json"}});
        if (!delivery_info)
            throw ExtractorError("Unable to extract Delivery", false,
                                 "", video_id);
        const Value& delivery =
            b_require(*delivery_info, "Delivery", video_id);
        if (!delivery.is_object())
            throw ExtractorError("Unable to extract Delivery", false,
                                 "", video_id);
        std::optional<long long> session_start_time =
            b_int_field(delivery, "SessionStartTime");
        const Value* timestamps = b_get(delivery, "Timestamps");

        // Podcast stream is usually the combined streams; prefer
        // it by default (format_note='PODCAST' overrides Tag).
        auto [podcast_formats, podcast_subtitles] =
            extract_streams(ctx, video_id,
                            b_get(delivery, "PodcastStreams"),
                            std::string("PODCAST"), std::nullopt);
        auto [streams_formats, streams_subtitles] = extract_streams(
            ctx, video_id, b_get(delivery, "Streams"), std::nullopt,
            -10.0);

        Value formats = Value::array({});
        for (Value& f : podcast_formats)
            formats.as_array().push_back(std::move(f));
        for (Value& f : streams_formats)
            formats.as_array().push_back(std::move(f));
        for (Value& f : extract_mhtml_formats(base_url, timestamps))
            formats.as_array().push_back(std::move(f));

        // extract_subtitles gating (see header).
        Value own_subtitles = Value::object({});
        if (b_param_truthy(ctx, "writesubtitles") ||
            b_param_truthy(ctx, "listsubtitles"))
            own_subtitles =
                get_subtitles(ctx, base_url, video_id, delivery);
        Value subtitles = merge_subtitles(
            {podcast_subtitles, streams_subtitles, own_subtitles});

        mark_watched(ctx, base_url, video_id, *delivery_info);

        Value out = Value::object({});
        out.set("id", Value(video_id));
        b_set_value(out, "title", b_get(delivery, "SessionName"));
        // traverse_obj(delivery, ('Contributors', ...,
        // 'DisplayName'), expected_type=lambda x: x or None):
        // always a list, empty/missing names filtered.
        Value cast = Value::array({});
        for (const Value* contributor :
             b_ellipsis(b_get(delivery, "Contributors"))) {
            const Value* name = b_get(*contributor, "DisplayName");
            if (b_truthy(name)) cast.as_array().push_back(name->deep_copy());
        }
        out.set("cast", std::move(cast));
        if (session_start_time && *session_start_time)
            out.set("timestamp",
                    Value(*session_start_time - 11640000000LL));
        b_set_value(out, "duration", b_get(delivery, "Duration"));
        out.set("thumbnail",
                Value(base_url +
                      "/Services/FrameGrabber.svc/FrameRedirect"
                      "?objectId=" +
                      video_id + "&mode=Delivery&random=" +
                      b_random()));
        b_set_value(out, "average_rating",
                    b_get(delivery, "AverageRating"));
        out.set("chapters", extract_chapters(timestamps));
        const Value* owner = b_get(delivery, "OwnerDisplayName");
        if (b_truthy(owner)) out.set("uploader", owner->deep_copy());
        b_set_value(out, "uploader_id", b_get(delivery, "OwnerId"));
        b_set_value(out, "description",
                    b_get(delivery, "SessionAbstract"));
        // traverse_obj(delivery, ('Tags', ..., 'Content')).
        Value tags = Value::array({});
        for (const Value* tag : b_ellipsis(b_get(delivery, "Tags"))) {
            const Value* content = b_get(*tag, "Content");
            if (content && !content->is_null())
                tags.as_array().push_back(content->deep_copy());
        }
        out.set("tags", std::move(tags));
        b_set_value(out, "channel_id",
                    b_get(delivery, "SessionGroupPublicID"));
        // traverse_obj(delivery, 'SessionGroupLongName',
        // 'SessionGroupShortName', get_all=False): first non-None
        // (an empty string is a valid result and wins).
        const Value* channel = b_get(delivery, "SessionGroupLongName");
        if (!channel || channel->is_null())
            channel = b_get(delivery, "SessionGroupShortName");
        b_set_value(out, "channel", channel);
        out.set("formats", std::move(formats));
        out.set("subtitles", std::move(subtitles));
        return out;
    }

private:
    static std::string b_random() {
        // Python random.random(): a double in [0, 1).
        static std::mt19937_64 rng{std::random_device{}()};
        std::uniform_real_distribution<double> dist(0.0, 1.0);
        char buf[64];
        std::snprintf(buf, sizeof(buf), "%.17g", dist(rng));
        return buf;
    }

    // Python: _mark_watched, behind mark_watched()'s gating (see
    // header for the cookie approximation).
    void mark_watched(ExtractContext& ctx, const std::string& base_url,
                      const std::string& video_id,
                      const Value& delivery_info) {
        if (!b_param_truthy(ctx, "mark_watched")) return;
        if (!b_param_present(ctx, "cookiefile") &&
            !b_param_present(ctx, "cookiesfrombrowser"))
            return;
        // traverse_obj(delivery_info, ('Delivery', 'Duration'),
        // expected_type=float): any JSON number here (see header).
        const Value* duration =
            b_path(delivery_info, {"Delivery", "Duration"});
        const Value* invocation_id =
            b_get(delivery_info, "InvocationId");
        // traverse_obj(..., ('Delivery', 'Streams', ...,
        // 'PublicID'), get_all=False, expected_type=str).
        std::optional<std::string> stream_id;
        for (const Value* stream : b_ellipsis(
                 b_path(delivery_info, {"Delivery", "Streams"}))) {
            if (auto pid = b_str_field(*stream, "PublicID")) {
                stream_id = pid;
                break;
            }
        }
        if (!b_truthy(invocation_id) || !stream_id ||
            !duration || !duration->is_number() ||
            duration->as_number() == 0)
            return;
        std::string timestamp_str =
            "/Date(" +
            std::to_string(static_cast<long long>(std::time(nullptr))) +
            "000)/";
        Value request = Value::object({});
        request.set("ClientTimeStamp", Value(timestamp_str));
        request.set("ID", Value(0));
        request.set("InvocationID", invocation_id->deep_copy());
        request.set("PlaybackSpeed", Value(1));
        request.set("SecondsListened",
                    Value(duration->as_number() - 1));
        request.set("SecondsRejected", Value(0));
        request.set("StartPosition", Value(0));
        request.set("StartReason", Value(2));
        request.set("StopReason", Value());
        request.set("StreamID", Value(*stream_id));
        request.set("TimeStamp", Value(timestamp_str));
        request.set("UpdatesRejected", Value(0));
        Value data = Value::object({});
        data.set("streamRequests",
                 Value::array({std::move(request)}));
        download_webpage(ctx.fetch,
                         base_url + "/Services/Analytics.svc/"
                                    "AddStreamRequests",
                         video_id, std::nullopt, /*fatal=*/false,
                         data.dump(),
                         {{"content-type", "application/json"}}, {});
    }

    // Python: _extract_chapters.
    static Value extract_chapters(const Value* timestamps) {
        Value chapters = Value::array({});
        for (const Value* ts : b_ellipsis(timestamps)) {
            const Value* caption = b_get(*ts, "Caption");
            std::optional<long long> start = b_int_field(*ts, "Time");
            std::optional<long long> duration =
                b_int_field(*ts, "Duration");
            if (!b_truthy(caption) || !start || !duration) continue;
            Value chapter = Value::object({});
            chapter.set("start_time", Value(*start));
            chapter.set("end_time", Value(*start + *duration));
            chapter.set("title", caption->deep_copy());
            chapters.as_array().push_back(std::move(chapter));
        }
        return chapters;
    }

    // Python: _extract_mhtml_formats. Insertion order of the
    // slides/chapter groups follows first encounter, as upstream.
    static std::vector<Value> extract_mhtml_formats(
        const std::string& base_url, const Value* timestamps) {
        std::vector<std::pair<std::string, Value>> groups;
        auto add_fragment = [&](const char* name, Value fragment) {
            for (auto& g : groups)
                if (g.first == name) {
                    g.second.as_array().push_back(std::move(fragment));
                    return;
                }
            groups.emplace_back(name,
                                Value::array({std::move(fragment)}));
        };
        for (const Value* ts : b_ellipsis(timestamps)) {
            const Value* duration = b_get(*ts, "Duration");
            const Value* obj_id = b_get(*ts, "ObjectIdentifier");
            const Value* obj_sn = b_get(*ts, "ObjectSequenceNumber");
            const Value* event_type = b_get(*ts, "EventTargetType");
            if (event_type && event_type->is_string() &&
                event_type->as_string() == "PowerPoint" && obj_id &&
                !obj_id->is_null() && obj_sn && !obj_sn->is_null()) {
                Value fragment = Value::object({});
                fragment.set("url",
                             Value(base_url +
                                   "/Pages/Viewer/Image.aspx?id=" +
                                   b_py_str(*obj_id) +
                                   "&number=" + b_py_str(*obj_sn)));
                b_set_value(fragment, "duration", duration);
                add_fragment("slides", std::move(fragment));
            }
            const Value* obj_pid =
                b_get(*ts, "ObjectPublicIdentifier");
            const Value* session_id = b_get(*ts, "SessionID");
            const Value* abs_time = b_get(*ts, "AbsoluteTime");
            if (obj_pid && !obj_pid->is_null() && session_id &&
                !session_id->is_null() && abs_time &&
                !abs_time->is_null()) {
                Value fragment = Value::object({});
                // number={obj_sn} is interpolated even when None.
                fragment.set(
                    "url",
                    Value(base_url +
                          "/Pages/Viewer/Thumb.aspx?eventTargetPID=" +
                          b_py_str(*obj_pid) +
                          "&sessionPID=" + b_py_str(*session_id) +
                          "&number=" + b_py_str_opt(obj_sn) +
                          "&isPrimary=false&absoluteTime=" +
                          b_py_str(*abs_time)));
                b_set_value(fragment, "duration", duration);
                add_fragment("chapter", std::move(fragment));
            }
        }
        std::vector<Value> formats;
        for (auto& g : groups) {
            Value fmt = Value::object({});
            fmt.set("format_id", Value(g.first));
            fmt.set("ext", Value("mhtml"));
            fmt.set("protocol", Value("mhtml"));
            fmt.set("acodec", Value("none"));
            fmt.set("vcodec", Value("none"));
            fmt.set("url", Value("about:invalid"));
            fmt.set("fragments", std::move(g.second));
            formats.push_back(std::move(fmt));
        }
        return formats;
    }

    // Python: _json2srt.
    static std::string json2srt(const Value& data,
                                const Value& delivery,
                                const std::string& video_id) {
        std::string out;
        const auto& lines = data.as_array();
        for (size_t i = 0; i < lines.size(); ++i) {
            const Value* start = b_get(lines[i], "Time");
            const Value* caption = b_get(lines[i], "Caption");
            if (!start || !start->is_number() || !caption)
                throw ExtractorError("Unable to extract caption line",
                                     false, "", video_id);
            double start_time = start->as_number();
            double end_time;
            const Value* duration = b_get(lines[i], "Duration");
            if (b_truthy(duration) && duration->is_number()) {
                end_time = start_time + duration->as_number();
            } else if (i + 1 < lines.size() &&
                       b_truthy(b_get(lines[i + 1], "Time")) &&
                       b_get(lines[i + 1], "Time")->is_number()) {
                // traverse_obj(data, (i + 1, 'Time')) or
                // delivery['Duration'].
                end_time = b_get(lines[i + 1], "Time")->as_number();
            } else {
                const Value* delivery_duration =
                    b_get(delivery, "Duration");
                if (!delivery_duration ||
                    !delivery_duration->is_number())
                    throw ExtractorError(
                        "Unable to extract Duration", false, "",
                        video_id);
                end_time = delivery_duration->as_number();
            }
            if (i) out += "\n\n";
            out += std::to_string(i + 1) + "\n" +
                   srt_subtitles_timecode(start_time) + " --> " +
                   srt_subtitles_timecode(end_time) + "\n" +
                   b_py_str(*caption);
        }
        return out;
    }

    // Python: _get_subtitles.
    Value get_subtitles(ExtractContext& ctx,
                        const std::string& base_url,
                        const std::string& video_id,
                        const Value& delivery) {
        Value subtitles = Value::object({});
        for (const Value* lang :
             b_ellipsis(b_get(delivery, "AvailableLanguages"))) {
            auto response = call_api(
                ctx, base_url, "/Pages/Viewer/DeliveryInfo.aspx",
                video_id, std::nullopt, /*fatal=*/false,
                {{"deliveryId", video_id},
                 // Python query value True encodes as 'True'.
                 {"getCaptions", "True"},
                 {"language", b_py_str(*lang)},
                 {"responseType", "json"}});
            if (!response || !response->is_array()) continue;
            std::string lang_key =
                sub_lang(*lang).value_or("default");
            Value entry = Value::object({});
            entry.set("ext", Value("srt"));
            entry.set("data",
                      Value(json2srt(*response, delivery, video_id)));
            Value* existing = subtitles.find(lang_key);
            if (existing)
                existing->as_array().push_back(std::move(entry));
            else
                subtitles.set(lang_key,
                              Value::array({std::move(entry)}));
        }
        return subtitles;
    }

    // Python: _extract_streams_formats_and_subtitles. fmt_kwargs
    // is format_note='PODCAST' or preference=-10; upstream
    // fmt.update({'format_note': Tag, **fmt_kwargs}), so the
    // podcast format_note overrides the stream Tag.
    std::pair<std::vector<Value>, Value> extract_streams(
        ExtractContext& ctx, const std::string& video_id,
        const Value* streams,
        const std::optional<std::string>& format_note_override,
        const std::optional<double>& preference) {
        std::vector<Value> formats;
        Value subtitles = Value::object({});
        for (const Value* stream : b_ellipsis(streams)) {
            // set(traverse_obj(stream, (('StreamHttpUrl',
            // 'StreamUrl'), {url_or_none}))): deduped, first-seen
            // order here (see header).
            std::vector<std::string> stream_urls;
            for (const char* key : {"StreamHttpUrl", "StreamUrl"}) {
                const Value* raw = b_get(*stream, key);
                if (!raw || !raw->is_string()) continue;
                auto cleaned = url_or_none(raw->as_string());
                if (cleaned &&
                    std::find(stream_urls.begin(), stream_urls.end(),
                              *cleaned) == stream_urls.end())
                    stream_urls.push_back(*cleaned);
            }
            const Value* media_type =
                b_get(*stream, "ViewerMediaFileTypeName");
            bool is_hls = media_type && media_type->is_string() &&
                          media_type->as_string() == "hls";
            std::vector<Value> stream_formats;
            for (const std::string& stream_url : stream_urls) {
                if (is_hls) {
                    M3u8Opts opts;
                    opts.m3u8_id = "hls";
                    opts.fatal = false;
                    auto [fmts, subs] = ctx.m3u8_formats_and_subtitles(
                        stream_url, video_id, opts);
                    for (Value& f : fmts)
                        stream_formats.push_back(std::move(f));
                    subtitles = merge_subtitles({subs}, subtitles);
                } else {
                    Value fmt = Value::object({});
                    fmt.set("url", Value(stream_url));
                    b_set_value(fmt, "ext", media_type);
                    stream_formats.push_back(std::move(fmt));
                }
            }
            for (Value& fmt : stream_formats) {
                if (format_note_override)
                    fmt.set("format_note", Value(*format_note_override));
                else
                    b_set_value(fmt, "format_note",
                                b_get(*stream, "Tag"));
                if (preference)
                    fmt.set("preference", Value(*preference));
                formats.push_back(std::move(fmt));
            }
        }
        return {std::move(formats), std::move(subtitles)};
    }
};

class PanoptoPlaylistIE : public InfoExtractor, public PanoptoBase {
public:
    std::string ie_key() const override { return "PanoptoPlaylist"; }
    std::string valid_url() const override {
        return base_url_re() +
               R"(/Pages/(Viewer|Embed)\.aspx.*(?:\?|&)pid=(?P<id>[a-f0-9-]+))";
    }
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        auto [named, groups] = match_valid_url(url);
        std::string base_url = named.at("base_url");
        std::string playlist_id = named.at("id");

        // get_first(parse_qs(url), 'id') is always None upstream
        // (see header), so this branch is dead; it is kept in
        // shape, fed by the ported get_first over the same
        // parse_qs-shaped value, to stay faithful if get_first
        // semantics ever change.
        Value qs_value = Value::object({});
        for (const auto& kv : parse_qs(url).items) {
            Value values = Value::array({});
            for (const std::string& v : kv.second)
                values.as_array().push_back(Value(v));
            qs_value.set(kv.first, std::move(values));
        }
        Value video_id_value = get_first(
            qs_value, {TravPath{TravKey::str_key("id")}});
        std::optional<std::string> video_id;
        if (video_id_value.is_string())
            video_id = video_id_value.as_string();
        if (video_id && !video_id->empty()) {
            if (b_param_truthy(ctx, "noplaylist")) {
                if (ctx.screen)
                    ctx.screen("Downloading just video " + *video_id +
                               " because of --no-playlist");
                return url_result(
                    base_url + "/Pages/Viewer.aspx?id=" + *video_id,
                    std::string("Panopto"), video_id);
            }
            if (ctx.screen)
                ctx.screen("Downloading playlist " + playlist_id +
                           "; add --no-playlist to just download "
                           "video " +
                           *video_id);
        }

        auto playlist_info = call_api(
            ctx, base_url, "/Api/Playlists/" + playlist_id, playlist_id);
        if (!playlist_info)
            throw ExtractorError("Unable to extract SessionListId",
                                 false, "", playlist_id);
        const Value& session_list_id =
            b_require(*playlist_info, "SessionListId", playlist_id);
        Value entries = entries_from_session_list(
            ctx, base_url, playlist_id, b_py_str(session_list_id));
        // playlist_result: title only when truthy, description
        // whenever not None (empty string kept).
        const Value* title = b_get(*playlist_info, "Name");
        const Value* description = b_get(*playlist_info, "Description");
        return playlist_result(
            entries, playlist_id,
            b_truthy(title) ? std::optional<std::string>(
                                  b_py_str(*title))
                            : std::nullopt,
            description && !description->is_null()
                ? std::optional<std::string>(b_py_str(*description))
                : std::nullopt);
    }

private:
    // Python: _entries.
    Value entries_from_session_list(ExtractContext& ctx,
                                   const std::string& base_url,
                                   const std::string& playlist_id,
                                   const std::string& session_list_id) {
        auto info = call_api(
            ctx, base_url,
            "/Api/SessionLists/" + session_list_id +
                "?collections[0].maxCount=500&collections[0].name=items",
            playlist_id);
        if (!info)
            throw ExtractorError("Unable to extract Items", false, "",
                                 playlist_id);
        const Value& items = b_require(*info, "Items", playlist_id);
        if (!items.is_array())
            throw ExtractorError("Unable to extract Items", false, "",
                                 playlist_id);
        Value entries = Value::array({});
        bool warned = false;
        for (const Value& item : items.as_array()) {
            const Value* type_name = b_get(item, "TypeName");
            if (!type_name || !type_name->is_string() ||
                type_name->as_string() != "Session") {
                if (!warned) {
                    warned = true;
                    b_warn(ctx, "Got an item in the playlist that is "
                                "not a Session");
                }
                continue;
            }
            Value entry = Value::object({});
            entry.set("_type", Value("url"));
            b_set_value(entry, "id", b_get(item, "Id"));
            b_set_value(entry, "url", b_get(item, "ViewerUri"));
            b_set_value(entry, "title", b_get(item, "Name"));
            b_set_value(entry, "description",
                        b_get(item, "Description"));
            b_set_value(entry, "duration", b_get(item, "Duration"));
            b_set_value(entry, "channel",
                        b_path(item, {"Parent", "Name"}));
            b_set_value(entry, "channel_id",
                        b_path(item, {"Parent", "Id"}));
            entries.as_array().push_back(std::move(entry));
        }
        return entries;
    }
};

class PanoptoListIE : public InfoExtractor, public PanoptoBase {
public:
    std::string ie_key() const override { return "PanoptoList"; }
    std::string valid_url() const override {
        return base_url_re() + R"(/Pages/Sessions/List\.aspx)";
    }
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        auto [named, groups] = match_valid_url(url);
        std::string base_url = named.at("base_url");

        Value query_params = parse_fragment(url);
        const Value* folder_id_value = b_get(query_params, "folderID");
        bool has_folder = b_truthy(folder_id_value);
        std::string display_id = "panopto_list";
        if (b_truthy(b_get(query_params, "isSubscriptionsPage"))) {
            display_id = "subscriptions";
            if (!b_truthy(b_get(query_params, "subscribableTypes")))
                query_params.set(
                    "subscribableTypes",
                    Value::array({Value(0), Value(1), Value(2)}));
        } else if (b_truthy(b_get(query_params, "isSharedWithMe"))) {
            display_id = "sharedwithme";
        } else if (has_folder) {
            display_id = b_py_str(*folder_id_value);
        }
        const Value* query = b_get(query_params, "query");
        if (b_truthy(query))
            display_id += ": query \"" + b_py_str(*query) + "\"";

        Value info = Value::object({});
        info.set("_type", Value("playlist"));
        // id/title are display_id verbatim upstream; when it came
        // from folderID it keeps that JSON type.
        bool display_is_folder =
            has_folder &&
            !b_truthy(b_get(query_params, "isSubscriptionsPage")) &&
            !b_truthy(b_get(query_params, "isSharedWithMe")) &&
            !b_truthy(query);
        if (display_is_folder) {
            info.set("id", folder_id_value->deep_copy());
            info.set("title", folder_id_value->deep_copy());
        } else {
            info.set("id", Value(display_id));
            info.set("title", Value(display_id));
        }
        if (has_folder) {
            // info.update(_extract_folder_metadata(...)): title
            // becomes get_first(response, 'Name'), null-dropped.
            Value metadata = extract_folder_metadata(
                ctx, base_url, b_py_str(*folder_id_value));
            const Value* title = b_get(metadata, "title");
            if (title && !title->is_null())
                info.set("title", title->deep_copy());
            else
                info.erase("title");
        }
        info.set("entries",
                 b_eager_paged(kPageSize, [&](int page) {
                     return fetch_page(ctx, base_url, query_params,
                                       display_id, page);
                 }));
        return info;
    }

private:
    static constexpr int kPageSize = 250;

    // get_first(response, key, default=[]) with the ported
    // get_first (one level down; see header).
    static Value get_first_or_empty(const std::optional<Value>& response,
                                    const char* key) {
        if (!response) return Value::array({});
        TraverseOptions opts;
        opts.default_value = Value::array({});
        return get_first(*response, {TravPath{TravKey::str_key(key)}},
                         opts);
    }

    // Python: _fetch_page (one page, eager).
    std::vector<Value> fetch_page(ExtractContext& ctx,
                                  const std::string& base_url,
                                  const Value& query_params,
                                  const std::string& display_id,
                                  int page) {
        // {'sortColumn': 1, 'getFolderData': True,
        //  'includePlaylists': True, **query_params,
        //  'page': page, 'maxResults': _PAGE_SIZE}
        Value params = Value::object({});
        params.set("sortColumn", Value(1));
        params.set("getFolderData", Value(true));
        params.set("includePlaylists", Value(true));
        if (query_params.is_object())
            for (const auto& kv : query_params.as_object())
                params.set(kv.first, kv.second.deep_copy());
        params.set("page", Value(page));
        params.set("maxResults", Value(kPageSize));
        Value data = Value::object({});
        data.set("queryParameters", std::move(params));
        auto response = call_api(
            ctx, base_url, "/Services/Data.svc/GetSessions",
            display_id + " page " + std::to_string(page + 1), data,
            /*fatal=*/false);

        std::vector<Value> entries;
        Value results = get_first_or_empty(response, "Results");
        if (!results.is_array())
            throw ExtractorError("Unable to extract Results");
        for (const Value& result : results.as_array()) {
            const Value* item_id = b_get(result, "DeliveryID");
            Value entry = Value::object({});
            entry.set("_type", Value("url"));
            b_set_value(entry, "id", item_id);
            b_set_value(entry, "title", b_get(result, "SessionName"));
            // traverse_obj(result, 'ViewerUrl', 'EmbedUrl',
            // get_all=False) or fallback Viewer.aspx URL.
            const Value* entry_url = b_get(result, "ViewerUrl");
            if (!entry_url || entry_url->is_null())
                entry_url = b_get(result, "EmbedUrl");
            if (b_truthy(entry_url))
                entry.set("url", entry_url->deep_copy());
            else
                entry.set("url",
                          Value(base_url + "/Pages/Viewer.aspx?id=" +
                                b_py_str_opt(item_id)));
            b_set_value(entry, "duration", b_get(result, "Duration"));
            b_set_value(entry, "channel", b_get(result, "FolderName"));
            b_set_value(entry, "channel_id", b_get(result, "FolderID"));
            entries.push_back(std::move(entry));
        }
        Value subfolders = get_first_or_empty(response, "Subfolders");
        if (!subfolders.is_array())
            throw ExtractorError("Unable to extract Subfolders");
        for (const Value& folder : subfolders.as_array()) {
            const Value* folder_id = b_get(folder, "ID");
            const Value* name = b_get(folder, "Name");
            entries.push_back(url_result(
                base_url + "/Pages/Sessions/List.aspx#folderID=\"" +
                    b_py_str_opt(folder_id) + "\"",
                std::string("PanoptoList"),
                folder_id && !folder_id->is_null()
                    ? std::optional<std::string>(b_py_str(*folder_id))
                    : std::nullopt,
                name && !name->is_null()
                    ? std::optional<std::string>(b_py_str(*name))
                    : std::nullopt));
        }
        return entries;
    }

    // Python: _extract_folder_metadata.
    Value extract_folder_metadata(ExtractContext& ctx,
                                  const std::string& base_url,
                                  const std::string& folder_id) {
        Value data = Value::object({});
        data.set("folderID", Value(folder_id));
        auto response = call_api(
            ctx, base_url, "/Services/Data.svc/GetFolderInfo",
            folder_id, data, /*fatal=*/false);
        Value out = Value::object({});
        if (response) {
            Value title = get_first(
                *response, {TravPath{TravKey::str_key("Name")}});
            if (!title.is_null()) out.set("title", std::move(title));
        }
        return out;
    }
};

}  // namespace

// Registration order is load-bearing only for PanoptoPlaylist
// before Panopto (suitable() emulation; see header). Do not sort.
void register_niconicochannelplus_panopto_extractors(
    std::vector<std::shared_ptr<InfoExtractor>>& out) {
    out.push_back(
        std::make_shared<NiconicoChannelPlusChannelLivesIE>());
    out.push_back(
        std::make_shared<NiconicoChannelPlusChannelVideosIE>());
    out.push_back(std::make_shared<NiconicoChannelPlusIE>());
    out.push_back(std::make_shared<PanoptoPlaylistIE>());
    out.push_back(std::make_shared<PanoptoIE>());
    out.push_back(std::make_shared<PanoptoListIE>());
}

}  // namespace ytdlp

// Site extractors, name-based batch3 (draft part C): rcs.py
// (rcs.py, 372 lines upstream) + rcti.py (rcti.py, 379 lines
// upstream). See extractor_base.hpp /
// extractors_tnaflix_amazonminitv_hotstar_ign_iqiyi_iwara_lbry.cpp
// (batch2) for the conventions. Deviations from Python are noted
// inline and in the header blocks below. All network access goes
// through the injected fetcher; tests serve canned fixtures only,
// no real site is contacted.
//
// Coordinator: this draft is a self-contained translation unit.
// Merge by moving the anonymous-namespace contents into the
// batch3 group file inside `namespace ytdlp { namespace { ... } }`
// and declaring register_rcs_rcti_extractors() in the group
// header. It includes only public helper headers; no core/shared
// files were edited for this draft. No rcs/rcti extractor exists
// elsewhere in the tree (grep over src/tests/scripts/
// CMakeLists.txt for rcs|rcti: no extractor hits), so there is
// no cross-group ordering constraint beyond the relative order
// below. All helpers are c_-prefixed to avoid collisions with
// batch3 parts A/B.
//
// Classes (6 registered; definitions in upstream file order):
//   rcs.py: RCSEmbeds, RCS, RCSVarious. RCSBaseIE is a plain
//     struct (not registered), following the batch1/batch2
//     base-struct precedent; the concrete classes inherit
//     InfoExtractor + the base struct and share its
//     real_extract_base().
//   rcti.py: RCTIPlus, RCTIPlusSeries, RCTIPlusTV.
//     RCTIPlusBaseIE is a plain struct (not registered) holding
//     initialize()/call_api() and the cached visitor token.
// ie_key() is the class name without 'IE' everywhere (RCSEmbeds,
// RCS, RCSVarious, RCTIPlus, RCTIPlusSeries, RCTIPlusTV); the
// url_result ie_key hints use the same convention, as in batch1/2.
// (Upstream IE_NAME equals ie_key for all six, so the RCTI
// "X said: ..." API error prefix is the ie_key too.)
//
// Registration order is LOAD-BEARING in both sites; do not sort
// by ie_key and do not use _extractors.py order for rcs (RCS,
// RCSEmbeds, RCSVarious there):
//   1. RCSEmbeds MUST precede RCS. Upstream RCS excludes embed
//      URLs with the negative lookahead (?!video-embed/);
//      PyRegex has no lookaround, so the lookahead is dropped
//      and the RCS pattern also matches every
//      video.corriere.it / video.gazzetta.it embed URL (with
//      id = the embed id). suitable() is non-virtual and first
//      match wins, so Embeds-first dispatch restores the
//      upstream result for embed URLs. The RCS tail lookahead
//      (?=\?|/$|$) is rewritten as the consuming (?:\?|/$|$):
//      suitable()/id are identical, only the whole-match span
//      (positional group 0) grows. Residual deviations, pinned
//      in tests/oracle: RCS::suitable() alone is true for embed
//      URLs, and video.corriere.it/video-embed/<a>/<b> (no
//      extractor upstream: Embeds' id cannot cross '/') here
//      dispatches to RCS with id=<b>.
//   2. RCTIPlus MUST precede RCTIPlusSeries and RCTIPlusTV.
//      Upstream both override suitable() to return False when
//      RCTIPlusIE.suitable(url); suitable() is non-virtual here,
//      and their _VALID_URL patterns are prefixes of RCTIPlus
//      URLs (programs/<id>/<slug>/episode/... matches Series
//      with the slug as display_id; live-event/<id>/<slug>
//      matches TV as the bare 'live-event' prefix), so
//      Plus-first dispatch restores the upstream result.
//      Residual: Series/TV suitable() alone are broader than
//      Python's for RCTIPlus URLs.
//   RCSVarious (www.leitv/youreporter/amica.it) is host-disjoint
//   from RCSEmbeds/RCS, RCTIPlusSeries (programs/) is
//   path-disjoint from RCTIPlusTV (tv/|live-event|missed-event
//   bare), and the two sites are host-disjoint from each other.
// register_rcs_rcti_extractors() therefore registers RCSEmbeds,
// RCS, RCSVarious, RCTIPlus, RCTIPlusSeries, RCTIPlusTV
// (upstream file order within each site, sites in task order).
// The oracle proves both overlaps in both orders. Keep the
// patterns otherwise verbatim ((?x) flattened, since PyRegex
// rejects it): the unanchored tails are upstream's (re.match
// prefix semantics via suitable()).
//
// No hardcoded secrets are transcribed and there are no
// placeholder stubs in this part: the RCTI visitor access token
// is fetched from the API at runtime exactly as upstream, and
// the only literal identifiers are public client constants
// upstream sends from every web client (the Conviva customer id
// in the session URL/body and the appierid prefix), kept
// verbatim following the batch2 AmazonMiniTV
// deviceType/clientId precedent. They are not credentials.
//
// Standalone check used while drafting:
//   g++ -std=c++17 -DBATCH3_C_STANDALONE_MAIN -I<tree>/src
//     -I<tree>/tests batch3_draft_c.cpp batch3_draft_c_test.cpp
//     -L<tree>/build -lytdlp_cpp -lcrypto -o /tmp/test_batch3_c
#include "extractor_base.hpp"
#include "extractor_common.hpp"
#include "extractor_net.hpp"
#include "pp_metadataparser.hpp"  // PyRegex (embed suitable check)
#include "traversal.hpp"
#include "utils_errors.hpp"
#include "utils_html.hpp"
#include "utils_parse.hpp"
#include "utils_str.hpp"
#include "utils_url.hpp"
#include <algorithm>
#include <cctype>
#include <chrono>
#include <map>
#include <memory>
#include <optional>
#include <random>
#include <string>
#include <utility>
#include <vector>

namespace ytdlp {
namespace {

// ---- small Value helpers (c_-prefixed) ----

const Value* c_get(const Value& v, const std::string& key) {
    if (!v.is_object()) return nullptr;
    return v.find(key);
}
Value c_field(const Value& v, const std::string& key) {
    const Value* p = c_get(v, key);
    return p ? p->deep_copy() : Value();
}
// Copy verbatim, dropping null (null-drop convention).
void c_set_value(Value& out, const char* key, const Value& v) {
    if (!v.is_null()) out.set(key, v.deep_copy());
}
void c_set_str(Value& out, const char* key,
               const std::optional<std::string>& v) {
    if (v) out.set(key, Value(*v));
}
// Python `a or b` on JSON values.
Value c_or(const Value& a, const Value& b) {
    return a.truthy() ? a.deep_copy() : b.deep_copy();
}
// Python str() for JSON scalars (f-string interpolation); nullopt
// for containers (Python would interpolate the repr, which no
// real payload shape here relies on).
std::optional<std::string> c_py_str(const Value& v) {
    if (v.is_string()) return v.as_string();
    if (v.is_bool()) return v.as_bool() ? "True" : "False";
    if (v.is_null()) return std::string("None");
    if (v.is_number()) {
        double d = v.as_number();
        long long i = static_cast<long long>(d);
        if (static_cast<double>(i) == d) return std::to_string(i);
        return v.dump();
    }
    return std::nullopt;
}
std::optional<std::string> c_str_field(const Value& v,
                                       const std::string& key) {
    const Value* p = c_get(v, key);
    if (!p || !p->is_string()) return std::nullopt;
    return p->as_string();
}
// Python parent[key] where the result is subscripted/iterated, or
// parent.get(...) on a non-dict: KeyError/TypeError/
// AttributeError -> ExtractorError instead of crashing.
const Value& c_require(const Value& parent, const char* key,
                       const std::string& video_id) {
    const Value* v = c_get(parent, key);
    if (!v)
        throw ExtractorError(std::string("Unable to extract ") + key,
                             false, "", video_id);
    return *v;
}
Value c_require_object(const Value& v, const char* what,
                       const std::string& video_id) {
    if (!v.is_object())
        throw ExtractorError(std::string("Unable to extract ") + what,
                             false, "", video_id);
    return v.deep_copy();
}
bool c_contains(const std::string& s, const std::string& sub) {
    return s.find(sub) != std::string::npos;
}
// Python str.replace (all occurrences).
std::string c_replace_all(std::string s, const std::string& from,
                          const std::string& to) {
    if (from.empty()) return s;
    size_t pos = 0;
    while ((pos = s.find(from, pos)) != std::string::npos) {
        s.replace(pos, from.size(), to);
        pos += to.size();
    }
    return s;
}
void c_warn(ExtractContext& ctx, const std::string& msg) {
    if (ctx.warn) ctx.warn(msg);
}
bool c_param_truthy(ExtractContext& ctx, const std::string& key) {
    const Value* v = c_get(ctx.params, key);
    return v && v->truthy();
}
// Python raise_no_formats(msg, expected=True): softened to a
// warning by ignore_no_formats_error / wait_for_video.
void c_raise_no_formats(ExtractContext& ctx, const std::string& msg) {
    if (c_param_truthy(ctx, "ignore_no_formats_error") ||
        c_param_truthy(ctx, "wait_for_video")) {
        c_warn(ctx, msg);
        return;
    }
    throw ExtractorError(msg, true);
}
// Python raise_geo_restricted(countries=['ID'],
// metadata_available=True).
[[maybe_unused]] void c_raise_geo_id(ExtractContext& ctx) {
    const std::string msg =
        "This video is not available from your location due to geo "
        "restriction";
    if (c_param_truthy(ctx, "ignore_no_formats_error") ||
        c_param_truthy(ctx, "wait_for_video")) {
        c_warn(ctx, msg);
        return;
    }
    throw GeoRestrictedError(msg, {"ID"});
}
SearchOpts c_opts(ExtractContext& ctx, bool fatal) {
    SearchOpts o;
    o.fatal = fatal;
    if (!fatal) o.default_value = Value();  // Python default=None
    o.warn = ctx.warn;
    return o;
}
// Python _search_regex(pattern, text, name, default=None): first
// non-null group (used for the quote-alternation rewrites).
std::optional<std::string> c_rx(ExtractContext& ctx,
                                const std::string& pattern,
                                const std::string& text,
                                const std::string& name) {
    auto hit = search_regex({pattern}, text, name, c_opts(ctx, false));
    if (!hit || !hit->is_string()) return std::nullopt;
    return hit->as_string();
}

// ===== rcs.py =====
// Deviations from Python (also noted inline):
//  - _VALID_URL: (?x) flattened; RCSIE's (?!video-embed/)
//    dropped and (?=\?|/$|$) made consuming (see header;
//    registration order is load-bearing, residual suitable()
//    deviations pinned in tests/oracle).
//  - _EMBED_REGEX (RCSEmbedsIE) has no embed registry to
//    register with (batch1/2 precedent), but RCSBaseIE's
//    internal _extract_url fallback IS ported
//    (c_rcs_extract_embed_url), including the _sanitize_url
//    mapping RCSEmbedsIE._extract_embed_urls applies. The
//    pattern's quote backreference \1 is rewritten as a
//    double/single-quote alternation (PyRegex has no
//    backreferences); candidates are then filtered by the
//    RCSEmbeds valid-url pattern exactly as upstream's
//    suitable() filter does (so protocol-relative embeds,
//    which upstream's urljoin(None, ...) leaves scheme-less
//    and suitable() rejects, are skipped here too).
//  - The fragment-includes json_url search pattern's quote
//    backreference is rewritten the same way.
//  - _create_http_formats' HEADRequest becomes a plain injected
//    fetch (fatal=False; the fetcher has no method and
//    FetchResult exposes no response headers), so
//    filesize_approx (int_or_none of Content-Length upstream)
//    is always null here and dropped. Helper request: a HEAD
//    method + response headers on FetchResult would remove
//    this. The format_id note upstream builds for the HEAD
//    request is not observable through the fetcher.
//  - Null-valued keys Python would emit are dropped
//    (display_id/title/description, mp3 abr, http format_id /
//    filesize_approx). Always-present upstream keys stay: id,
//    uploader, formats (possibly empty: non-m3u8/mp3 sources
//    yield nothing upstream too).
//  - Python KeyError/TypeError/AttributeError paths become
//    ExtractorError instead of crashing: a mediaFile entry
//    without a string 'value', a migration host missing from
//    _MIGRATION_MAP, video_data / data-config payloads that are
//    not objects, a non-string description/htmlDescription,
//    non-scalar uuid/id interpolations. Values Python copies
//    verbatim stay verbatim where the Value type allows.

const char* kCRcsEmbedsValidUrl =
    R"RE(https?://(?P<vid>video)\.(?P<cdn>(?:rcs|(?:corriere\w+\.)?corriere|(?:gazzanet\.)?gazzetta)\.it)/video-embed/(?P<id>[^/=&\?]+?)(?:$|\?))RE";
const char* kCRcsValidUrl =
    R"RE(https?://(?P<vid>video|viaggi)\.(?P<cdn>(?:corrieredelmezzogiorno\.|corrieredelveneto\.|corrieredibologna\.|corrierefiorentino\.)?corriere\.it|(?:gazzanet\.)?gazzetta\.it)/[^?#]+?/(?P<id>[^/\?]+)(?:\?|/$|$))RE";
const char* kCRcsVariousValidUrl =
    R"RE(https?://www\.(?P<cdn>leitv\.it|youreporter\.it|amica\.it)/(?:[^/]+/)?(?P<id>[^/]+?)(?:$|\?|/))RE";

// RCSEmbedsIE._sanitize_url: sanitize_url(url, scheme='https')
// then urljoin(base_url(url), url_basename(url)) -- strips any
// query/fragment from the embed URL.
std::optional<std::string> c_rcs_sanitize_embed_url(
    const std::string& url) {
    auto sanitized = sanitize_url(url, "https");
    if (!sanitized) return std::nullopt;
    try {
        return urljoin(base_url(*sanitized), url_basename(*sanitized));
    } catch (const std::exception&) {
        // Python: AttributeError from base_url's .group().
        return std::nullopt;
    }
}

// RCSEmbedsIE._extract_url(webpage) (see header): first embed
// candidate that RCSEmbedsIE.suitable() accepts, sanitized.
std::optional<std::string> c_rcs_extract_embed_url(
    const std::string& webpage) {
    // Upstream _EMBED_REGEX with the \1 quote backreference
    // rewritten as an alternation (group 1 = double-quoted url,
    // group 2 = single-quoted url).
    static const std::string kEmbedPattern =
        R"RE((?:data-frame-src=|<iframe[^\n]+src=)(?:"((?:https?:)?//video\.(?:rcs|(?:corriere\w+\.)?corriere|(?:gazzanet\.)?gazzetta)\.it/video-embed/.+?)"|'((?:https?:)?//video\.(?:rcs|(?:corriere\w+\.)?corriere|(?:gazzanet\.)?gazzetta)\.it/video-embed/.+?)'))RE";
    PyRegex valid(kCRcsEmbedsValidUrl);
    for (const auto& groups : findall_regex(kEmbedPattern, webpage)) {
        std::string candidate;
        if (groups.size() > 1 && !groups[1].empty())
            candidate = groups[1];
        else if (groups.size() > 2)
            candidate = groups[2];
        if (candidate.empty()) continue;
        // _extract_embed_urls: urljoin(None, unescapeHTML(url))
        // leaves absolute and protocol-relative URLs as-is, then
        // suitable() filters (protocol-relative never matches
        // the https?:// pattern).
        candidate = unescape_html(candidate);
        std::smatch m;
        if (!valid.search_match(candidate, m) || m.position() != 0)
            continue;
        return c_rcs_sanitize_embed_url(candidate);
    }
    return std::nullopt;
}

// ---- RCSBaseIE (plain struct, not registered) ----
struct RCSBase {
    // _UUID_RE / _RCS_ID_RE (re.match: prefix semantics).
    static bool c_is_direct_id(const std::string& video_id) {
        // re.match semantics: the match must start at 0 (a UUID
        // appearing later in a slug does not count).
        for (const char* pattern :
             {R"RE([\da-f]{8}-[\da-f]{4}-[\da-f]{4}-[\da-f]{4}-[\da-f]{12})RE",
              R"RE([\w-]+-\d{10})RE"}) {
            PyRegex rx(pattern);
            std::smatch m;
            if (rx.search_match(video_id, m) && m.position() == 0)
                return true;
        }
        return false;
    }

    struct CSource {
        std::optional<std::string> type;
        std::string url;
        Value bitrate;  // copied verbatim; null when absent
    };

    // _get_video_src
    std::vector<CSource> c_get_video_src(const Value& video,
                                         const std::string& video_id) {
        static const std::map<std::string, std::string> kMigration = {
            {"videoamica-vh.akamaihd", "amica"},
            {"media2-amica-it.akamaized", "amica"},
            {"corrierevam-vh.akamaihd", "corriere"},
            {"media2vam-corriere-it.akamaized", "corriere"},
            {"cormezzogiorno-vh.akamaihd", "corrieredelmezzogiorno"},
            {"media2vam-mezzogiorno-corriere-it.akamaized",
             "corrieredelmezzogiorno"},
            {"corveneto-vh.akamaihd", "corrieredelveneto"},
            {"media2vam-veneto-corriere-it.akamaized",
             "corrieredelveneto"},
            {"corbologna-vh.akamaihd", "corrieredibologna"},
            {"media2vam-bologna-corriere-it.akamaized",
             "corrieredibologna"},
            {"corfiorentino-vh.akamaihd", "corrierefiorentino"},
            {"media2vam-fiorentino-corriere-it.akamaized",
             "corrierefiorentino"},
            {"corinnovazione-vh.akamaihd", "corriereinnovazione"},
            {"media2-gazzanet-gazzetta-it.akamaized", "gazzanet"},
            {"videogazzanet-vh.akamaihd", "gazzanet"},
            {"videogazzaworld-vh.akamaihd", "gazzaworld"},
            {"gazzettavam-vh.akamaihd", "gazzetta"},
            {"media2vam-gazzetta-it.akamaized", "gazzetta"},
            {"videoiodonna-vh.akamaihd", "iodonna"},
            {"media2-leitv-it.akamaized", "leitv"},
            {"videoleitv-vh.akamaihd", "leitv"},
            {"videoliving-vh.akamaihd", "living"},
            {"media2-living-corriere-it.akamaized", "living"},
            {"media2-oggi-it.akamaized", "oggi"},
            {"videooggi-vh.akamaihd", "oggi"},
            {"media2-quimamme-it.akamaized", "quimamme"},
            {"quimamme-vh.akamaihd", "quimamme"},
            {"videorunning-vh.akamaihd", "running"},
            {"media2-style-corriere-it.akamaized", "style"},
            {"style-vh.akamaihd", "style"},
            {"videostyle-vh.akamaihd", "style"},
            {"media2-stylepiccoli-it.akamaized", "stylepiccoli"},
            {"stylepiccoli-vh.akamaihd", "stylepiccoli"},
            {"doveviaggi-vh.akamaihd", "viaggi"},
            {"media2-doveviaggi-it.akamaized", "viaggi"},
            {"media2-vivimilano-corriere-it.akamaized", "vivimilano"},
            {"vivimilano-vh.akamaihd", "vivimilano"},
            {"media2-youreporter-it.akamaized", "youreporter"},
        };
        // traverse_obj(video, ('mediaProfile', 'mediaFile',
        //   lambda _, v: v.get('mimeType')))
        Value sources = traverse_obj(
            video,
            TravPath{TravKey::str_key("mediaProfile"),
                     TravKey::str_key("mediaFile"),
                     TravKey::func_key(
                         [](const Value&, const Value& v) {
                             const Value* mt = c_get(v, "mimeType");
                             return mt && mt->truthy();
                         })});
        bool geoblocking = traverse_obj(
                               video,
                               TravPath{TravKey::str_key("mediaProfile"),
                                        TravKey::str_key("geoblocking")})
                               .truthy();
        std::vector<CSource> out;
        if (!sources.is_array()) return out;
        for (const Value& source : sources.as_array()) {
            const Value* value = c_get(source, "value");
            if (!value || !value->is_string())
                throw ExtractorError("Unable to extract value", false,
                                     "", video_id);
            std::string url = value->as_string();
            for (const auto& [from, to] :
                 std::vector<std::pair<std::string, std::string>>{
                     {"media2vam.corriere.it.edgesuite.net",
                      "media2vam-corriere-it.akamaized.net"},
                     {"media.youreporter.it.edgesuite.net",
                      "media-youreporter-it.akamaized.net"},
                     {"corrierepmd.corriere.it.edgesuite.net",
                      "corrierepmd-corriere-it.akamaized.net"},
                     {"media2vam-corriere-it.akamaized.net/fcs."
                      "quotidiani/vr/videos/",
                      "video.corriere.it/vr360/videos/"},
                     {"http://", "https://"},
                 })
                url = c_replace_all(url, from, to);

            std::optional<std::string> type;
            if (const Value* mt = c_get(source, "mimeType");
                mt && mt->is_string())
                type = mimetype2ext(mt->as_string());
            bool is_m3u8 = type && *type == "m3u8";
            if (is_m3u8 && c_contains(url, "-vh.akamaihd")) {
                // Still needed for some old content.
                auto groups = search_regex_groups(
                    {R"RE((?:https?:)?//(?P<host>[\w\.\-]+)\.net/i(?P<path>.+)$)RE"},
                    url, "migration host", {"host", "path"},
                    [] {
                        SearchOpts o;
                        o.default_value = Value();
                        return o;
                    }());
                if (groups && groups->is_array() &&
                    groups->as_array().size() == 2 &&
                    groups->as_array()[0].is_string() &&
                    groups->as_array()[1].is_string()) {
                    std::string host =
                        groups->as_array()[0].as_string();
                    auto it = kMigration.find(host);
                    if (it == kMigration.end())
                        // Python: KeyError on _MIGRATION_MAP[host].
                        throw ExtractorError(
                            "Unable to extract migration host " + host,
                            false, "", video_id);
                    url = "https://vod.rcsobjects.it/hls/" + it->second +
                          groups->as_array()[1].as_string();
                }
            }
            if (geoblocking ||
                (is_m3u8 && c_contains(url, "fcs.quotidiani_!")))
                url = c_replace_all(url, "vod.rcsobjects",
                                    "vod-it.rcsobjects");
            if (is_m3u8 && c_contains(url, "vod"))
                url = c_replace_all(url, ".csmil", ".urlset");
            if (type && *type == "mp3")
                url = c_replace_all(
                    url, "media2vam-corriere-it.akamaized.net",
                    "vod.rcsobjects.it/corriere");
            out.push_back(CSource{type, url, c_field(source, "bitrate")});
        }
        return out;
    }

    // re.sub(r'(https?://[^/]+)/hls/([^?#]+?\.mp4).+',
    //        r'\g<1>/\g<2>', url) -- manual equivalent.
    static std::string c_http_url(const std::string& url) {
        for (size_t start = 0; start < url.size();) {
            size_t scheme = url.find("://", start);
            if (scheme == std::string::npos) break;
            // Scheme must be http/https ending at `scheme`.
            size_t scheme_begin = scheme;
            while (scheme_begin > start &&
                   std::isalpha(static_cast<unsigned char>(
                       url[scheme_begin - 1])))
                --scheme_begin;
            std::string proto =
                url.substr(scheme_begin, scheme - scheme_begin);
            size_t host_begin = scheme + 3;
            size_t host_end = url.find('/', host_begin);
            if ((proto == "http" || proto == "https") &&
                host_end != std::string::npos &&
                url.compare(host_end, 5, "/hls/") == 0) {
                size_t path_begin = host_end + 5;
                // [^?#]+?\.mp4 with .+ after it: first '.mp4'
                // whose prefix has no ?/# and which is not at
                // the very end of the string.
                for (size_t mp4 = url.find(".mp4", path_begin);
                     mp4 != std::string::npos;
                     mp4 = url.find(".mp4", mp4 + 1)) {
                    if (mp4 == path_begin) continue;  // [^?#]+?
                    std::string mid =
                        url.substr(path_begin, mp4 + 4 - path_begin);
                    if (mid.find_first_of("?#") != std::string::npos)
                        break;  // later .mp4 only adds more ?/#
                    if (mp4 + 4 >= url.size()) break;  // .+ needs 1+
                    return url.substr(0, host_end) + "/" + mid;
                }
            }
            start = scheme + 3;
        }
        return url;
    }

    // _create_http_formats
    std::vector<Value> c_create_http_formats(
        ExtractContext& ctx, const std::vector<Value>& m3u8_formats,
        const std::string& video_id) {
        std::vector<Value> out;
        for (const Value& f : m3u8_formats) {
            if (c_str_field(f, "vcodec") ==
                std::optional<std::string>("none"))
                continue;
            auto f_url = c_str_field(f, "url");
            if (!f_url) continue;
            std::string http_url = c_http_url(*f_url);
            if (http_url == *f_url) continue;
            Value http_f = f.deep_copy();
            http_f.erase("manifest_url");
            // try_call(lambda: format_id.replace('hls-', 'https-'))
            std::optional<std::string> format_id;
            if (auto fid = c_str_field(http_f, "format_id"))
                format_id = c_replace_all(*fid, "hls-", "https-");
            // HEADRequest(http_url), fatal=False (see header:
            // plain fetch, no Content-Length available).
            auto head = request_webpage(ctx.fetch, http_url, video_id,
                                        std::nullopt, /*fatal=*/false);
            if (!head) continue;
            if (format_id)
                http_f.set("format_id", Value(*format_id));
            else
                http_f.erase("format_id");  // None upstream, dropped
            http_f.set("url", Value(http_url));
            http_f.set("protocol", Value("https"));
            // filesize_approx: null here (see header), dropped.
            http_f.erase("filesize_approx");
            out.push_back(std::move(http_f));
        }
        return out;
    }

    // _create_formats
    std::vector<Value> c_create_formats(ExtractContext& ctx,
                                        const Value& video,
                                        const std::string& video_id) {
        std::vector<Value> out;
        for (const CSource& source : c_get_video_src(video, video_id)) {
            if (source.type && *source.type == "m3u8") {
                M3u8Opts opts;
                opts.ext = "mp4";
                opts.m3u8_id = "hls";
                opts.fatal = false;
                std::vector<Value> m3u8_formats =
                    ctx.m3u8_formats(source.url, video_id, opts);
                for (const Value& f : m3u8_formats) out.push_back(f);
                for (Value& f :
                     c_create_http_formats(ctx, m3u8_formats, video_id))
                    out.push_back(std::move(f));
            } else if (source.type && *source.type == "mp3") {
                Value fmt = Value::object({
                    {"format_id", Value("https-mp3")},
                    {"ext", Value("mp3")},
                    {"acodec", Value("mp3")},
                    {"vcodec", Value("none")},
                });
                c_set_value(fmt, "abr", source.bitrate);
                fmt.set("url", Value(source.url));
                out.push_back(std::move(fmt));
            }
            // Other types (e.g. mp4) yield nothing upstream.
        }
        return out;
    }

    // RCSBaseIE._real_extract
    Value real_extract_base(
        const std::map<std::string, std::string>& groups,
        const std::string& url_in, ExtractContext& ctx) {
        std::string cdn = groups.at("cdn");
        std::string video_id = groups.at("id");
        std::string url = url_in;
        std::optional<std::string> display_id;
        Value video_data;  // null until found
        std::string webpage;

        if (c_is_direct_id(video_id)) {
            url = "https://video." + cdn + "/video-json/" + video_id;
        } else {
            webpage = ctx.webpage(url, video_id).value_or("");
            std::optional<std::string> data_config_html =
                get_element_html_by_id("divVideoPlayer", webpage);
            if (!data_config_html)
                data_config_html =
                    get_element_html_by_class("divVideoPlayer", webpage);
            if (data_config_html) {
                Value attrs = extract_attributes(*data_config_html);
                Value data_config = Value::object({});
                if (auto raw = c_str_field(attrs, "data-config")) {
                    auto parsed = parse_json_ie(
                        *raw, video_id, nullptr, /*fatal=*/false, "",
                        false, ctx.warn);
                    if (parsed && parsed->truthy())
                        data_config = c_require_object(
                            *parsed, "data-config", video_id);
                }
                if (auto newspaper =
                        c_str_field(data_config, "newspaper");
                    newspaper && !newspaper->empty())
                    cdn = *newspaper + ".it";
                display_id = video_id;
                Value uuid = c_field(data_config, "uuid");
                if (uuid.truthy()) {
                    auto uuid_str = c_py_str(uuid);
                    if (!uuid_str)
                        throw ExtractorError("Unable to extract uuid",
                                             false, "", video_id);
                    video_id = *uuid_str;
                }
                url = "https://video." + cdn + "/video-json/" + video_id;
            } else {
                // url = "...//video.rcs.it/fragment-includes/
                //   video-includes/...json"; (quote backreference
                //   rewritten as an alternation, see header)
                auto json_url = c_rx(
                    ctx,
                    R"RE(url\s*=\s*(?:"((?:https?:)?//video\.rcs\.it/fragment-includes/video-includes/[^"']+?\.json)"|'((?:https?:)?//video\.rcs\.it/fragment-includes/video-includes/[^"']+?\.json)');)RE",
                    webpage, "json url");
                if (json_url) {
                    auto sanitized = sanitize_url(*json_url, "https");
                    Value data = ctx.json(sanitized.value_or(*json_url),
                                          video_id)
                                     .value_or(Value());
                    video_data =
                        c_require_object(data, "video data", video_id);
                    display_id = video_id;
                    Value id = c_field(video_data, "id");
                    if (id.truthy()) {
                        auto id_str = c_py_str(id);
                        if (!id_str)
                            throw ExtractorError(
                                "Unable to extract id", false, "",
                                video_id);
                        video_id = *id_str;
                    }
                }
            }
        }

        if (!video_data.truthy()) {
            webpage = ctx.webpage(url, video_id).value_or("");
            Value found = search_json(
                "##start-video##", webpage, "video data", video_id,
                "##end-video##", R"({(?s:.+)})", /*fatal=*/true,
                Value(),  // default=None
                [](const std::string& s) { return js_to_json(s); },
                ctx.warn);
            if (found.truthy())
                video_data =
                    c_require_object(found, "video data", video_id);
            if (!video_data.truthy()) {
                // Try search for iframes.
                if (auto emb = c_rcs_extract_embed_url(webpage)) {
                    return url_result(*emb,
                                      std::string("RCSEmbeds"),
                                      std::nullopt, std::nullopt,
                                      /*url_transparent=*/true);
                }
            }
        }
        if (!video_data.truthy())
            throw ExtractorError("Video data not found in the page",
                                 false, "", video_id);

        Value out = Value::object({});
        out.set("id", Value(video_id));
        c_set_str(out, "display_id", display_id);
        c_set_value(out, "title", c_field(video_data, "title"));
        // clean_html(description) or clean_html(htmlDescription)
        // or _html_search_meta('description', webpage)
        std::optional<std::string> description;
        for (const char* key : {"description", "htmlDescription"}) {
            Value raw = c_field(video_data, key);
            if (raw.is_null()) continue;
            if (!raw.is_string())
                throw ExtractorError(
                    std::string("Unable to extract ") + key, false, "",
                    video_id);
            auto cleaned = clean_html(raw.as_string());
            if (cleaned && !cleaned->empty()) {
                description = cleaned;
                break;
            }
        }
        if (!description) {
            SearchOpts o = c_opts(ctx, false);
            description = html_search_meta({"description"}, webpage,
                                           std::nullopt, o);
        }
        c_set_str(out, "description", description);
        Value provider = c_field(video_data, "provider");
        if (provider.truthy())
            out.set("uploader", provider.deep_copy());
        else
            out.set("uploader", Value(cdn));
        Value::Array formats;
        for (Value& f : c_create_formats(ctx, video_data, video_id))
            formats.push_back(std::move(f));
        out.set("formats", Value(std::move(formats)));
        return out;
    }
};

// ---- RCSEmbedsIE ----
class RCSEmbedsIE : public InfoExtractor, public RCSBase {
public:
    std::string ie_key() const override { return "RCSEmbeds"; }
    std::string valid_url() const override {
        return kCRcsEmbedsValidUrl;
    }
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        auto [groups, positional] = match_valid_url(url);
        (void)positional;
        return real_extract_base(groups, url, ctx);
    }
};

// ---- RCSIE ----
class RCSIE : public InfoExtractor, public RCSBase {
public:
    std::string ie_key() const override { return "RCS"; }
    std::string valid_url() const override { return kCRcsValidUrl; }
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        auto [groups, positional] = match_valid_url(url);
        (void)positional;
        return real_extract_base(groups, url, ctx);
    }
};

// ---- RCSVariousIE ----
class RCSVariousIE : public InfoExtractor, public RCSBase {
public:
    std::string ie_key() const override { return "RCSVarious"; }
    std::string valid_url() const override {
        return kCRcsVariousValidUrl;
    }
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        auto [groups, positional] = match_valid_url(url);
        (void)positional;
        return real_extract_base(groups, url, ctx);
    }
};

// ===== rcti.py =====
// Deviations from Python (also noted inline):
//  - suitable() overrides (Series/TV exclude RCTIPlus URLs)
//    cannot be ported (suitable is non-virtual); registration
//    order replaces them (see header).
//  - _real_initialize runs lazily on first use per extractor
//    instance and the visitor token is cached on the instance
//    (upstream: once per instance before extraction, token in
//    an instance attribute). A missing/non-string access_token
//    is ExtractorError (Python: KeyError/TypeError).
//  - _call_api: a non-object response/status, or a non-zero
//    status code without a string message_client, is
//    ExtractorError (Python: AttributeError/KeyError); the
//    error message otherwise keeps upstream's
//    '<IE_NAME> said: <message_client>' shape, which the
//    Series 'not found' checks substring-match on.
//  - Conviva session POST body is Value::dump() of the same
//    dict upstream json.dumps (compact separators; key order
//    follows insertion). The appierid random suffix uses
//    std::mt19937_64 seeded from std::random_device over the
//    same inclusive range as random.randint(0, 10000000000).
//  - The m3u8 403 -> geo-restricted branch cannot be reached:
//    the injected fetcher reports no HTTP status, so an
//    ExtractorError from _extract_m3u8_formats propagates
//    instead of becoming GeoRestrictedError(countries=['ID'],
//    metadata_available=True). Helper request: an HTTP status
//    on FetchResult / the manifest error would remove this
//    (c_raise_geo_id above is the ready-made branch).
//  - Series entries are eager (upstream generators are lazy)
//    with safety caps upstream lacks: 1000 pages per entry
//    list and 10000 entries per playlist, warning when hit
//    (batch2 hotstar precedent).
//  - Null-valued keys Python would emit are dropped (id/title/
//    description/timestamp/duration/categories/average_rating/
//    series/season_number/episode_number/channel/channel_id/
//    live_status/release_timestamp, playlist age_limit,
//    entry id/title/description/timestamp/duration/
//    season_number/episode_number). Always-present upstream
//    keys stay: display_id, formats, thumbnails, is_live,
//    was_live; cast/tags are [] when absent (traverse_obj
//    get_all semantics, as upstream), and entries always carry
//    the playlist metadata keys that survive null-drop.
//  - Python KeyError/TypeError/AttributeError paths become
//    ExtractorError instead of crashing: video_json without a
//    string 'url', video_meta/meta that are not objects (a
//    null meta is treated as {} for image_path, where upstream
//    crashes -- the one deliberate softening), seasons/entries
//    payloads of the wrong shape, entry share_link/title_code
//    missing or non-string, pagination.total_page missing or
//    non-integer. is_upcoming comparisons of mismatched types
//    follow try_get (treated as missing), as upstream.

const char* kCRctiPlusValidUrl =
    R"RE(https?://www\.rctiplus\.com/(?:programs/\d+?/.*?/)?(?P<type>episode|clip|extra|live-event|missed-event)/(?P<id>\d+)/(?P<display_id>[^/?#&]+))RE";
const char* kCRctiPlusSeriesValidUrl =
    R"RE(https?://www\.rctiplus\.com/programs/(?P<id>\d+)/(?P<display_id>[^/?#&]+)(?:/(?P<type>episodes|extras|clips))?)RE";
const char* kCRctiPlusTvValidUrl =
    R"RE(https?://www\.rctiplus\.com/((tv/(?P<tvname>\w+))|(?P<eventname>live-event|missed-event)))RE";

// ---- RCTIPlusBaseIE (plain struct, not registered) ----
struct RCTIPlusBase {
    std::optional<std::string> auth_key;

    // _real_initialize (lazy, cached; see header)
    void c_initialize(ExtractContext& ctx) {
        if (auth_key) return;
        Value json = ctx.json(
                           "https://api.rctiplus.com/api/v1/visitor?"
                           "platform=web",
                           std::nullopt, /*fatal=*/true,
                           std::string("Fetching authorization key"))
                         .value_or(Value());
        Value data = c_require(json, "data", "").deep_copy();
        Value token = c_require(data, "access_token", "").deep_copy();
        if (!token.is_string() || token.as_string().empty())
            throw ExtractorError("Unable to extract access_token");
        auth_key = token.as_string();
    }

    // _call_api -> (data, meta); meta may be null.
    std::pair<Value, Value> c_call_api(ExtractContext& ctx,
                                       const std::string& ie_name,
                                       const std::string& url,
                                       const std::string& video_id,
                                       const std::string& note) {
        c_initialize(ctx);
        Value json = download_json(ctx.fetch, url, video_id, note,
                                   /*fatal=*/true, std::nullopt,
                                   {{"Authorization", *auth_key}}, {},
                                   nullptr, ctx.warn)
                         .value_or(Value());
        if (!json.is_object())
            throw ExtractorError("Unable to extract API response",
                                 false, "", video_id);
        long long code = 0;
        std::optional<std::string> message;
        if (const Value* status = c_get(json, "status")) {
            if (!status->is_object())
                throw ExtractorError("Unable to extract status", false,
                                     "", video_id);
            if (const Value* c = c_get(*status, "code"))
                code = int_or_none(*c).value_or(-1);
            message = c_str_field(*status, "message_client");
        }
        if (code != 0)
            throw ExtractorError(
                ie_name + " said: " +
                    message.value_or("unknown error"),
                false, "", video_id);
        return {c_field(json, "data"), c_field(json, "meta")};
    }
};

// try_get(video_json, lambda x: x[a] < x[b]) for numbers/strings.
std::optional<bool> c_less_field(const Value& v, const char* a,
                                 const char* b) {
    const Value* x = c_get(v, a);
    const Value* y = c_get(v, b);
    if (!x || !y) return std::nullopt;
    if (x->is_number() && y->is_number())
        return x->as_number() < y->as_number();
    if (x->is_string() && y->is_string())
        return x->as_string() < y->as_string();
    return std::nullopt;  // Python TypeError, swallowed by try_get
}

// ---- RCTIPlusIE ----
class RCTIPlusIE : public InfoExtractor, public RCTIPlusBase {
public:
    std::string ie_key() const override { return "RCTIPlus"; }
    std::string valid_url() const override {
        return kCRctiPlusValidUrl;
    }
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        auto [groups, positional] = match_valid_url(url);
        (void)positional;
        const std::string video_type = groups.at("type");
        const std::string video_id = groups.at("id");
        const std::string display_id = groups.at("display_id");

        std::string url_api_version =
            video_type == "missed-event" ? "v2" : "v1";
        // Based on the webpage's uuidRandom generator.
        static thread_local std::mt19937_64 rng{std::random_device{}()};
        std::uniform_int_distribution<long long> dist(0, 10000000000LL);
        std::string appier_id =
            "23984824_" + std::to_string(dist(rng));
        auto [video_json_raw, unused_meta] = c_call_api(
            ctx, ie_key(),
            "https://api.rctiplus.com/api/" + url_api_version + "/" +
                video_type + "/" + video_id +
                "/url?appierid=" + appier_id,
            display_id, "Downloading video URL JSON");
        Value video_json =
            c_require_object(video_json_raw, "video url data",
                             display_id);
        auto video_url = c_str_field(video_json, "url");
        if (!video_url)
            throw ExtractorError("Unable to extract url", false, "",
                                 display_id);

        std::optional<bool> is_upcoming =
            c_less_field(video_json, "current_date", "live_at");
        if (!is_upcoming)
            is_upcoming =
                c_less_field(video_json, "current_date", "start_date");
        bool upcoming = is_upcoming.value_or(false);
        if (upcoming) {
            auto live_label = c_str_field(video_json, "live_label");
            c_raise_no_formats(
                ctx,
                live_label && !live_label->empty()
                    ? "This event will start at " + *live_label + "."
                    : "This event has not started yet.");
            // Suppressed by params: extraction continues, as
            // upstream (live_status='is_upcoming' below).
        }
        if (c_contains(*video_url, "akamaized")) {
            // For some videos hosted on Akamai's CDN (possibly
            // AES-encrypted ones?), a session needs to at least
            // be made via Conviva's API. The cid is the public
            // Conviva customer id from every web client (see
            // header), not a credential.
            const std::string cid =
                "ff84ae928c3b33064b76dec08f12500465e59a6f";
            long long sst = static_cast<long long>(
                std::chrono::duration_cast<std::chrono::seconds>(
                    std::chrono::system_clock::now()
                        .time_since_epoch())
                    .count());
            Value conviva = Value::object({
                {"t", Value("CwsSessionHb")},
                {"cid", Value(cid)},
                {"clid", Value("0")},
                {"sid", Value(0)},
                {"seq", Value(0)},
                {"caps", Value(0)},
                {"sf", Value(7)},
                {"sdk", Value(true)},
                {"url", Value(*video_url)},
                {"sst", Value(sst)},
            });
            auto res = download_json(
                ctx.fetch, "https://" + cid + ".cws.conviva.com/0/wsg",
                display_id, std::string("Failed to create Conviva "
                                        "session"),
                /*fatal=*/false, conviva.dump(), {}, {}, nullptr,
                ctx.warn);
            if (res) {
                Value err = c_field(*res, "err");
                if (!(err.is_string() && err.as_string() == "ok"))
                    c_warn(ctx, "Conviva said: " +
                                    c_py_str(err).value_or("None"));
            }
        }

        auto [video_meta_raw, meta_paths] = c_call_api(
            ctx, ie_key(),
            "https://api.rctiplus.com/api/v1/" + video_type + "/" +
                video_id,
            display_id, "Downloading video metadata");
        Value video_meta = c_require_object(video_meta_raw,
                                            "video metadata",
                                            display_id);
        if (meta_paths.is_null()) meta_paths = Value::object({});
        meta_paths =
            c_require_object(meta_paths, "meta", display_id);

        std::string image_path =
            c_str_field(meta_paths, "image_path")
                .value_or("https://rstatic.akamaized.net/media/");
        Value::Array thumbnails;
        for (const char* key : {"portrait_image", "landscape_image"}) {
            if (auto image = c_str_field(video_meta, key);
                image && !image->empty()) {
                // 2000px seems to be the highest resolution that
                // can be given.
                thumbnails.push_back(Value::object({
                    {"id", Value(key)},
                    {"url", Value(image_path + "2000" + *image)},
                }));
            }
        }

        // _extract_m3u8_formats(video_url, display_id, 'mp4',
        //   headers={'Referer': 'https://www.rctiplus.com/'})
        // The 403 -> geo branch is unreachable here (see header).
        M3u8Opts opts;
        opts.ext = "mp4";
        std::vector<Value> formats = extract_m3u8_formats(
            ctx.fetch, *video_url, display_id, opts, std::nullopt,
            std::nullopt, {{"Referer", "https://www.rctiplus.com/"}},
            {}, ctx.warn);
        for (Value& f : formats) {
            auto f_url = c_str_field(f, "url");
            if (f_url && (c_contains(*f_url, "akamaized") ||
                          c_contains(*f_url, "cloudfront"))) {
                // Referer header is required for akamai/
                // cloudfront CDNs.
                Value headers = c_field(f, "http_headers");
                if (!headers.is_object()) headers = Value::object({});
                if (!headers.contains("Referer"))
                    headers.set("Referer",
                                Value("https://www.rctiplus.com/"));
                f.set("http_headers", headers);
            }
        }

        Value out = Value::object({});
        c_set_value(out, "id",
                    c_or(c_field(video_meta, "product_id"),
                         c_field(video_json, "product_id")));
        // dict_get(meta, ('title', 'name')) or
        // dict_get(json, ('content_name', 'assets_name'))
        Value title = dict_get(video_meta,
                               {Value("title"), Value("name")});
        if (!title.truthy())
            title = dict_get(video_json, {Value("content_name"),
                                          Value("assets_name")});
        c_set_value(out, "title", title);
        out.set("display_id", Value(display_id));
        c_set_value(out, "description", c_field(video_meta, "summary"));
        c_set_value(out, "timestamp",
                    c_or(c_field(video_meta, "release_date"),
                         c_field(video_json, "start_date")));
        c_set_value(out, "duration", c_field(video_meta, "duration"));
        if (Value genre = c_field(video_meta, "genre"); genre.truthy())
            out.set("categories",
                    Value(Value::Array{genre.deep_copy()}));
        c_set_value(out, "average_rating",
                    c_field(video_meta, "star_rating"));
        c_set_value(out, "series",
                    c_or(c_field(video_meta, "program_title"),
                         c_field(video_json, "program_title")));
        c_set_value(out, "season_number", c_field(video_meta, "season"));
        c_set_value(out, "episode_number",
                    c_field(video_meta, "episode"));
        c_set_value(out, "channel", c_field(video_json, "tv_name"));
        c_set_str(out, "channel_id",
                  str_or_none(c_field(video_json, "tv_id")));
        Value::Array format_values;
        for (Value& f : formats) format_values.push_back(std::move(f));
        out.set("formats", Value(std::move(format_values)));
        out.set("thumbnails", Value(std::move(thumbnails)));
        out.set("is_live",
                Value(video_type == "live-event" && !upcoming));
        out.set("was_live", Value(video_type == "missed-event"));
        if (upcoming) out.set("live_status", Value("is_upcoming"));
        c_set_value(out, "release_timestamp",
                    c_field(video_json, "live_at"));
        return out;
    }
};

// ---- RCTIPlusSeriesIE ----
class RCTIPlusSeriesIE : public InfoExtractor, public RCTIPlusBase {
public:
    std::string ie_key() const override { return "RCTIPlusSeries"; }
    std::string valid_url() const override {
        return kCRctiPlusSeriesValidUrl;
    }

    // _entries (eager + capped, see header). Appends to `out`;
    // returns false when the entry cap stopped collection.
    bool c_entries(ExtractContext& ctx, const std::string& url,
                   const std::string& display_id,
                   const std::string& note, const Value& metadata,
                   Value::Array& out) {
        long long total_pages = 0;
        try {
            auto [data, meta] = c_call_api(
                ctx, ie_key(), url + "&length=20&page=0", display_id,
                note);
            (void)data;
            Value pagination =
                c_require(meta, "pagination", display_id).deep_copy();
            Value total =
                c_require(pagination, "total_page", display_id)
                    .deep_copy();
            auto parsed = int_or_none(total);
            if (!parsed)
                throw ExtractorError(
                    "Unable to extract total_page", false, "",
                    display_id);
            total_pages = *parsed;
        } catch (const ExtractorError& e) {
            if (c_contains(e.what(), "not found")) return true;
            throw;
        }
        if (total_pages <= 0) return true;
        if (total_pages > 1000) {
            c_warn(ctx, "RCTIPlusSeries entries truncated at 1000 "
                        "pages (safety cap)");
            total_pages = 1000;
        }
        for (long long page = 1; page <= total_pages; ++page) {
            auto [data, meta] = c_call_api(
                ctx, ie_key(),
                url + "&length=20&page=" + std::to_string(page),
                display_id,
                note + " page " + std::to_string(page));
            (void)meta;
            if (data.is_null()) continue;  // `or []` upstream
            if (!data.is_array())
                throw ExtractorError("Unable to extract entries",
                                     false, "", display_id);
            for (const Value& video_json : data.as_array()) {
                if (out.size() >= 10000) {
                    c_warn(ctx, "RCTIPlusSeries entries truncated at "
                                "10000 (safety cap)");
                    return false;
                }
                auto share_link = c_str_field(video_json, "share_link");
                auto title_code = c_str_field(video_json, "title_code");
                if (!share_link || !title_code)
                    throw ExtractorError(
                        "Unable to extract share_link/title_code",
                        false, "", display_id);
                Value entry = Value::object({});
                entry.set("_type", Value("url"));
                entry.set("url", Value(*share_link));
                entry.set("ie_key", Value("RCTIPlus"));
                c_set_value(entry, "id",
                            c_field(video_json, "product_id"));
                c_set_value(entry, "title",
                            c_field(video_json, "title"));
                entry.set("display_id",
                          Value(c_replace_all(*title_code, "_", "-")));
                c_set_value(entry, "description",
                            c_field(video_json, "summary"));
                c_set_value(entry, "timestamp",
                            c_field(video_json, "release_date"));
                c_set_value(entry, "duration",
                            c_field(video_json, "duration"));
                c_set_value(entry, "season_number",
                            c_field(video_json, "season"));
                c_set_value(entry, "episode_number",
                            c_field(video_json, "episode"));
                // **metadata (age_limit/cast/tags, null-dropped)
                if (metadata.is_object())
                    for (const auto& [k, v] : metadata.as_object())
                        c_set_value(entry, k.c_str(), v);
                out.push_back(std::move(entry));
            }
        }
        return true;
    }

    // _series_entries (eager + capped, see header)
    Value::Array c_series_entries(ExtractContext& ctx,
                                  const std::string& series_id,
                                  const std::string& display_id,
                                  const std::string& video_type,
                                  const Value& metadata) {
        Value::Array out;
        if (video_type.empty() || video_type == "episodes") {
            Value seasons_list;
            try {
                auto [data, meta] = c_call_api(
                    ctx, ie_key(),
                    "https://api.rctiplus.com/api/v1/program/" +
                        series_id + "/season",
                    display_id, "Downloading seasons list JSON");
                (void)meta;
                seasons_list = data;
            } catch (const ExtractorError& e) {
                if (!c_contains(e.what(), "not found")) throw;
                seasons_list = Value(Value::Array{});
            }
            if (seasons_list.is_null())
                seasons_list = Value(Value::Array{});
            if (!seasons_list.is_array())
                throw ExtractorError("Unable to extract seasons",
                                     false, "", display_id);
            for (const Value& season : seasons_list.as_array()) {
                Value season_no =
                    c_require(season, "season", display_id).deep_copy();
                auto season_str = c_py_str(season_no);
                if (!season_str)
                    throw ExtractorError("Unable to extract season",
                                         false, "", display_id);
                if (!c_entries(
                        ctx,
                        "https://api.rctiplus.com/api/v2/program/" +
                            series_id + "/episode?season=" +
                            *season_str,
                        display_id,
                        "Downloading season " + *season_str +
                            " episode entries",
                        metadata, out))
                    return out;
            }
        }
        if (video_type.empty() || video_type == "extras") {
            if (!c_entries(ctx,
                           "https://api.rctiplus.com/api/v2/program/" +
                               series_id + "/extra?content_id=0",
                           display_id, "Downloading extra entries",
                           metadata, out))
                return out;
        }
        if (video_type.empty() || video_type == "clips") {
            c_entries(ctx,
                      "https://api.rctiplus.com/api/v2/program/" +
                          series_id + "/clip?content_id=0",
                      display_id, "Downloading clip entries", metadata,
                      out);
        }
        return out;
    }

    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        auto [groups, positional] = match_valid_url(url);
        (void)positional;
        const std::string series_id = groups.at("id");
        const std::string display_id = groups.at("display_id");
        std::string video_type;
        if (auto it = groups.find("type"); it != groups.end())
            video_type = it->second;
        if (!video_type.empty())
            c_warn(ctx, "Only " + video_type +
                            " will be downloaded. To download "
                            "everything from the series, remove \"/" +
                            video_type + "\" from the URL");

        auto [series_meta_raw, unused_meta] = c_call_api(
            ctx, ie_key(),
            "https://api.rctiplus.com/api/v1/program/" + series_id +
                "/detail",
            display_id, "Downloading series metadata");
        Value series_meta = c_require_object(series_meta_raw,
                                             "series metadata",
                                             display_id);
        // _AGE_RATINGS (based off the Indonesian TV content
        // rating system, with additional ratings upstream).
        static const std::map<std::string, long long> kAgeRatings = {
            {"S-SU", 2}, {"SU", 2}, {"P", 2}, {"A", 7},
            {"R", 13},   {"R-R/1", 17},  // labelled 17+ despite R
            {"D", 18},
        };
        Value metadata = Value::object({});
        // try_get(series_meta,
        //   lambda x: _AGE_RATINGS[x['age_restriction'][0]['code']])
        if (const Value* restriction =
                c_get(series_meta, "age_restriction");
            restriction && restriction->is_array() &&
            !restriction->as_array().empty()) {
            if (auto code =
                    c_str_field(restriction->as_array()[0], "code")) {
                if (auto it = kAgeRatings.find(*code);
                    it != kAgeRatings.end())
                    metadata.set("age_limit", Value(it->second));
            }
        }
        // expected_type=lambda x: strip_or_none(x) or None
        TraverseOptions strip_opts;
        strip_opts.expected_type_fn =
            [](const Value& v) -> std::optional<Value> {
            auto stripped = strip_or_none(v);
            if (!stripped || stripped->empty()) return std::nullopt;
            return Value(*stripped);
        };
        Value cast = traverse_obj(
            series_meta,
            TravPath{TravKey::branch({{TravKey::str_key("starring")},
                                      {TravKey::str_key("creator")},
                                      {TravKey::str_key("writer")}}),
                     TravKey::ellipsis(), TravKey::str_key("name")},
            strip_opts);
        c_set_value(metadata, "cast", cast);
        Value tags = traverse_obj(
            series_meta,
            TravPath{TravKey::str_key("tag"), TravKey::ellipsis(),
                     TravKey::str_key("name")},
            strip_opts);
        c_set_value(metadata, "tags", tags);

        Value::Array entries = c_series_entries(
            ctx, series_id, display_id, video_type, metadata);
        Value extra = metadata.deep_copy();
        extra.set("display_id", Value(display_id));
        // playlist_result(entries, series_id, title, summary,
        //   display_id=..., **metadata): id/title only when
        //   truthy, description when not None.
        Value title = c_field(series_meta, "title");
        Value summary = c_field(series_meta, "summary");
        return playlist_result(
            Value(std::move(entries)), series_id,
            title.truthy() ? c_py_str(title) : std::nullopt,
            summary.is_null() ? std::nullopt : c_py_str(summary),
            /*multi_video=*/false, extra);
    }
};

// ---- RCTIPlusTVIE ----
class RCTIPlusTVIE : public InfoExtractor, public RCTIPlusBase {
public:
    std::string ie_key() const override { return "RCTIPlusTV"; }
    std::string valid_url() const override {
        return kCRctiPlusTvValidUrl;
    }
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        auto [groups, positional] = match_valid_url(url);
        (void)positional;
        std::string tv_id;
        if (auto it = groups.find("tvname"); it != groups.end())
            tv_id = it->second;
        else
            tv_id = groups.at("eventname");
        // _real_initialize runs upstream even though TV itself
        // only reads the webpage.
        c_initialize(ctx);
        std::string webpage = ctx.webpage(url, tv_id).value_or("");
        auto found = search_regex_groups(
            {R"RE(url\s*:\s*["']https://api\.rctiplus\.com/api/v./(?P<type>[^/]+)/(?P<id>\d+)/url)RE"},
            webpage, "video link", {"type", "id"}, c_opts(ctx, true));
        if (!found || !found->is_array() ||
            found->as_array().size() != 2 ||
            !found->as_array()[0].is_string() ||
            !found->as_array()[1].is_string())
            throw RegexNotFoundError(
                "Unable to extract video link");
        return url_result("https://www.rctiplus.com/" +
                              found->as_array()[0].as_string() + "/" +
                              found->as_array()[1].as_string() + "/" +
                              tv_id,
                          std::string("RCTIPlus"));
    }
};

}  // namespace

void register_rcs_rcti_extractors(
    std::vector<std::shared_ptr<InfoExtractor>>& out) {
    // Order is load-bearing (see header): RCSEmbeds before RCS,
    // RCTIPlus before RCTIPlusSeries/RCTIPlusTV.
    out.push_back(std::make_shared<RCSEmbedsIE>());
    out.push_back(std::make_shared<RCSIE>());
    out.push_back(std::make_shared<RCSVariousIE>());
    out.push_back(std::make_shared<RCTIPlusIE>());
    out.push_back(std::make_shared<RCTIPlusSeriesIE>());
    out.push_back(std::make_shared<RCTIPlusTVIE>());
}

}  // namespace ytdlp


namespace ytdlp {

void register_lsm_mailru_mediasite_niconicochannelplus_panopto_rcs_rcti_extractors(
    std::vector<std::shared_ptr<InfoExtractor>>& out) {
    register_lsm_mailru_mediasite_extractors(out);
    register_niconicochannelplus_panopto_extractors(out);
    register_rcs_rcti_extractors(out);
}

}  // namespace ytdlp
