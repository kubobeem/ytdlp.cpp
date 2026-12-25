// Site extractors, name-based batch 1: rtlnl + fourtube + linkedin
// + mxplayer + rokfin (21 classes). See header.
#include "extractors_rtlnl_fourtube_linkedin_mxplayer_rokfin.hpp"

#include "extractor_base.hpp"
#include "extractor_common.hpp"
#include "extractor_manifests.hpp"
#include "extractor_net.hpp"
#include "utils_errors.hpp"
#include "utils_parse.hpp"
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>
#include "utils_date.hpp"
#include "utils_url.hpp"
#include <cctype>
#include <cmath>
#include <map>
#include "traversal.hpp"
#include "utils_html.hpp"
#include <algorithm>
#include <regex>
#include "utils_misc.hpp"
#include <cstdio>
#include "extractor_search.hpp"

namespace ytdlp {
// ===== rtlnl =====
// Site extractors, name-based batch1 (draft portion): rtlnl
// (rtlnl.py, 294 lines upstream).
// See extractor_base.hpp / extractors_group42.cpp for the
// conventions. Deviations from Python are noted inline and in the
// header block below. No hardcoded secrets and no login/auth exist
// upstream in rtlnl.py; no placeholders are needed. The
// www.rtl.nl/system/s4m/... JSON endpoint and the default
// manifest.us.rtl.nl host are public URLs sent by every web client,
// kept verbatim (including plain http://, as upstream).
//
// Coordinator: this draft is a self-contained translation unit.
// Merge by moving the anonymous-namespace contents into the batch1
// group file inside `namespace ytdlp { namespace { ... } }` and
// calling register_rtlnl_extractors() from the group registration
// (rename as needed). It includes only public helper headers; no
// core/shared files were edited for this draft. No RtlNl/RTLLu
// extractor exists elsewhere in the tree (checked
// extractors_group*.cpp), so there is no cross-group ordering
// constraint beyond the relative order below.
//
// Classes (5 registered; class definitions in upstream file
// order): RtlNl (IE_NAME 'rtl.nl'), RTLLuTeleVOD
// ('rtl.lu:tele-vod'), RTLLuArticle ('rtl.lu:article'), RTLLuLive
// (no IE_NAME override), RTLLuRadio (no IE_NAME override).
// RTLLuBaseIE is a plain struct (not registered), following the
// group32/34/36/38/40/42 base-struct precedent; the four RTLLu
// classes inherit InfoExtractor + the base struct and share its
// real_extract(). ie_key() is the class name without 'IE'
// (RtlNl, RTLLuTeleVOD, ...), not IE_NAME.
//
// Registration order IS load-bearing here, unlike group42, so
// register_rtlnl_extractors() uses the _extractors.py order
// (RTLLuArticle, RTLLuLive, RTLLuRadio, RTLLuTeleVOD, RtlNl),
// NOT upstream file order. The intended URL shapes are disjoint
// and RtlNl's hosts (rtl.nl/rtlxl.nl/embed.rtl.nl) never collide
// with rtl.lu, but the RTLLu patterns have unanchored tails, so
// contrived URLs match two classes and Python's dispatch (first
// suitable() in _extractors.py order) decides:
//   www.rtl.lu/tele/live/a/123.html    Article beats Live
//     (Article: tele/live/a/<id>.html; Live: tele/live prefix)
//   www.rtl.lu/video/123/a/456.html    Article beats TeleVOD
//     (Article id=456; TeleVOD id=123 prefix)
//   www.rtl.lu/tele/live/v/123.html    Live beats TeleVOD
//     (Live: tele/live prefix; TeleVOD: tele/live/v/<id>)
//   www.rtl.lu/radio/lauschteren/s/123.html  Live beats Radio
//   www.rtl.lu/radio/live/s/123        Live beats Radio
// Pairwise constraints: Article < Live, Article < TeleVOD,
// Live < Radio, Live < TeleVOD. File order violates the TeleVOD
// ones (TeleVOD precedes Article/Live there, so
// tele/live/v/123.html and video/123/a/456.html would dispatch
// to TeleVOD); the Article<Live and Live<Radio constraints hold
// in both orders but are still load-bearing if anyone re-sorts.
// The oracle proves both orders on these cases; keep the
// _extractors.py order (and the patterns verbatim, tails
// included) or dispatch silently changes. Note also Live's tail:
// tele/livefoo matches with id='live', tele/live-2x with
// id='live-2', and tele/live-3 matches but is_live is False
// upstream (only live/live-2/lauschteren count).
//
// Other deviations (also noted inline at each extractor):
//  - RtlNl's (?x) verbose _VALID_URL is flattened (PyRegex has no
//    (?x)); otherwise verbatim. _EMBED_REGEX (RtlNlIE) is not
//    ported: there is no embed registry API (group28/30/34/36/38/
//    42 precedent).
//  - Null-valued keys Python would emit are dropped (RtlNl
//    description/timestamp/duration, thumbnail width/height;
//    RTLLu title/description/thumbnail). Always-present upstream
//    keys stay: id, formats, thumbnails (RtlNl), subtitles and
//    is_live (RTLLu, False included), title when non-null.
//  - Python KeyError/IndexError/TypeError/AttributeError paths
//    become ExtractorError instead of crashing: RtlNl info not an
//    object, material/abstracts missing, not a list, empty, or
//    [0] not an object, abstracts[0].name / material.videopath /
//    material.original_date missing, non-string name with a
//    truthy subtitle (title += f' - {subtitle}' TypeError; a
//    scalar subtitle itself is f-string-stringified, a dict/list
//    subtitle throws here where Python would repr it), meta
//    present but not an object, videohost present but not a
//    string (including null: the default only applies when the
//    key is absent), videopath not a string, truthy non-string
//    thumbnail base URL. Values Python copies verbatim stay
//    verbatim: a non-string abstracts[0].name with no subtitle is
//    emitted as title as-is, likewise material.synopsis as
//    description and material.original_date as timestamp.
//  - Upstream thumbnail key bug kept verbatim: the loop reads
//    meta['poster_base_url'] and meta['"thumb_base_url"'] (the
//    second key literally includes the double quotes), so an
//    unquoted thumb_base_url in the JSON is ignored, exactly as
//    upstream. Do not "fix" it without an upstream change.
//  - RtlNl m3u8 is fatal=False upstream (a failed manifest fetch
//    yields formats=[] and the info dict is still returned);
//    RTLLu video m3u8 is fatal=True upstream (a failed manifest
//    fetch aborts extraction). Both kept as-is via M3u8Opts.
//  - No pagination / playlist / entries exist upstream, so no
//    eager-entries cap is needed.
//
// Standalone check used while drafting:
//   g++ -std=c++17 -DRTLNL_B1_STANDALONE_MAIN -I<tree>/src
//     -I<tree>/tests batch1_draft_rtlnl.cpp
//     batch1_draft_rtlnl_test.cpp
//     -L<tree>/build -lytdlp_cpp -lcrypto -o /tmp/test_rtlnl_b1
#include "extractor_base.hpp"
#include "extractor_common.hpp"
#include "extractor_manifests.hpp"
#include "extractor_net.hpp"
#include "utils_errors.hpp"
#include "utils_parse.hpp"
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>



namespace {

// ---- small Value helpers (rtl_-prefixed) ----

const Value* rtl_get(const Value& v, const std::string& key) {
    if (!v.is_object()) return nullptr;
    return v.find(key);
}
// Python parent[key] where the result is subscripted/called again:
// KeyError/TypeError/AttributeError -> ExtractorError (see header).
Value rtl_require_obj(const Value& parent, const std::string& key,
                      const std::string& video_id) {
    const Value* v = rtl_get(parent, key);
    if (!v || !v->is_object())
        throw ExtractorError("Unable to extract " + key, false, "",
                             video_id);
    return v->deep_copy();
}
// Python parent[key] where the value is copied verbatim.
Value rtl_require_value(const Value& parent, const std::string& key,
                        const std::string& video_id) {
    const Value* v = rtl_get(parent, key);
    if (!v)
        throw ExtractorError("Unable to extract " + key, false, "",
                             video_id);
    return v->deep_copy();
}
// Python parent[key][0] where [0] is then subscripted.
Value rtl_require_first_obj(const Value& parent,
                            const std::string& key,
                            const std::string& video_id) {
    const Value* v = rtl_get(parent, key);
    if (!v || !v->is_array() || v->as_array().empty() ||
        !v->as_array()[0].is_object())
        throw ExtractorError("Unable to extract " + key, false, "",
                             video_id);
    return v->as_array()[0].deep_copy();
}
// Set key unless the value is null (null-drop convention).
void rtl_set_non_null(Value& out, const std::string& key, Value v) {
    if (!v.is_null()) out.set(key, std::move(v));
}

// ---- RtlNlIE (IE_NAME 'rtl.nl') ----
// Deviation: (?x) flattened, _EMBED_REGEX not ported, null-drop,
// KeyError paths -> ExtractorError (see header). The quoted
// '"thumb_base_url"' key is upstream's bug, kept verbatim.
class RtlNlIE : public InfoExtractor {
public:
    std::string ie_key() const override { return "RtlNl"; }
    std::string valid_url() const override {
        return R"RE(https?://(?:(?:www|static)\.)?(?:rtlxl\.nl/(?:[^\#]*\#!|programma)/[^/]+/|rtl\.nl/(?:(?:system/videoplayer/(?:[^/]+/)+(?:video_)?embed\.html|embed)\b.+?\buuid=|video/)|embed\.rtl\.nl/\#uuid=)(?P<id>[0-9a-f-]+))RE";
    }
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        std::string uuid = match_id(url).value_or("");
        // Python: _download_json(f'http://www.rtl.nl/system/s4m/'
        // f'vfd/version=2/uuid={uuid}/fmt=adaptive/', uuid).
        // Plain http and the trailing slash are upstream's.
        auto info = ctx.json(
            "http://www.rtl.nl/system/s4m/vfd/version=2/uuid=" +
                uuid + "/fmt=adaptive/",
            uuid);
        if (!info)
            throw ExtractorError("Unable to download JSON", false, "",
                                 uuid);
        if (!info->is_object())
            throw ExtractorError("Unable to extract material", false,
                                 "", uuid);

        Value material =
            rtl_require_first_obj(*info, "material", uuid);
        Value abstract =
            rtl_require_first_obj(*info, "abstracts", uuid);
        Value title =
            rtl_require_value(abstract, "name", uuid);
        // Python: subtitle = material.get('title'); if subtitle:
        // title += f' - {subtitle}'. The f-string stringifies a
        // scalar subtitle (42 -> '42'); a non-string name is a
        // TypeError upstream. With no subtitle the name is
        // copied verbatim. A dict/list subtitle throws here
        // where Python would repr it (see header).
        const Value* subtitle = rtl_get(material, "title");
        if (subtitle && subtitle->truthy()) {
            auto subtitle_str = str_or_none(*subtitle);
            if (!title.is_string() || !subtitle_str)
                throw ExtractorError("Unable to extract title",
                                     false, "", uuid);
            title = Value(title.as_string() + " - " +
                          *subtitle_str);
        }
        const Value* synopsis = rtl_get(material, "synopsis");
        Value description =
            synopsis ? synopsis->deep_copy() : Value();

        // Python: meta = info.get('meta', {}). Present-but-null /
        // non-object meta raises AttributeError upstream.
        Value meta = Value::object({});
        if (rtl_get(*info, "meta"))
            meta = rtl_require_obj(*info, "meta", uuid);

        // Python: m3u8_url = meta.get('videohost',
        // 'http://manifest.us.rtl.nl') + material['videopath'].
        // The default applies only when the key is absent; a
        // present null/non-string videohost is a TypeError
        // upstream, as is a non-string videopath.
        std::string videohost = "http://manifest.us.rtl.nl";
        if (const Value* vh = rtl_get(meta, "videohost")) {
            if (!vh->is_string())
                throw ExtractorError("Unable to extract videohost",
                                     false, "", uuid);
            videohost = vh->as_string();
        }
        Value videopath =
            rtl_require_value(material, "videopath", uuid);
        if (!videopath.is_string())
            throw ExtractorError("Unable to extract videopath",
                                 false, "", uuid);
        std::string m3u8_url = videohost + videopath.as_string();

        // Python: _extract_m3u8_formats(m3u8_url, uuid, 'mp4',
        // m3u8_id='hls', fatal=False).
        M3u8Opts m3u8_opts;
        m3u8_opts.ext = "mp4";
        m3u8_opts.m3u8_id = "hls";
        m3u8_opts.fatal = false;
        std::vector<Value> formats =
            ctx.m3u8_formats(m3u8_url, uuid, m3u8_opts);

        // Python: for p in ('poster_base_url',
        // '"thumb_base_url"'): -- second key literally quoted
        // upstream (bug kept verbatim, see header).
        Value::Array thumbnails;
        for (const char* p :
             {"poster_base_url", "\"thumb_base_url\""}) {
            const Value* base = rtl_get(meta, p);
            if (!base || !base->truthy()) continue;
            if (!base->is_string())
                throw ExtractorError(
                    std::string("Unable to extract ") + p, false, "",
                    uuid);
            Value thumb = Value::object({});
            thumb.set("url", Value(proto_relative_url(
                                 base->as_string() + uuid)));
            // Python: int_or_none(_search_regex(r'/sz=([0-9]+)',
            // meta[p], 'thumbnail width', fatal=False)) and the
            // height twin; no match warns and yields None (key
            // dropped here).
            SearchOpts search_opts;
            search_opts.fatal = false;
            search_opts.warn = ctx.warn;
            auto width = search_regex({R"RE(/sz=([0-9]+))RE"},
                                      base->as_string(),
                                      "thumbnail width", search_opts);
            if (width) {
                if (auto w = int_or_none(*width))
                    thumb.set("width", Value(*w));
            }
            auto height =
                search_regex({R"RE(/sz=[0-9]+x([0-9]+))RE"},
                             base->as_string(), "thumbnail height",
                             search_opts);
            if (height) {
                if (auto h = int_or_none(*height))
                    thumb.set("height", Value(*h));
            }
            thumbnails.push_back(std::move(thumb));
        }

        Value out = Value::object({});
        out.set("id", Value(uuid));
        rtl_set_non_null(out, "title", std::move(title));
        Value::Array format_values;
        for (auto& f : formats) format_values.push_back(std::move(f));
        out.set("formats", Value(std::move(format_values)));
        rtl_set_non_null(
            out, "timestamp",
            rtl_require_value(material, "original_date", uuid));
        rtl_set_non_null(out, "description", std::move(description));
        // Python: parse_duration(material.get('duration')) --
        // non-string/missing/unparseable yields None (dropped).
        const Value* duration = rtl_get(material, "duration");
        if (duration) {
            if (auto d = parse_duration(*duration))
                out.set("duration", Value(*d));
        }
        out.set("thumbnails", Value(std::move(thumbnails)));
        return out;
    }
};

// ---- RTLLuBaseIE (plain struct, not registered) ----
// Shared _real_extract for the four rtl.lu classes. Deviation:
// null-drop on title/description/thumbnail (see header); the
// video m3u8 fetch is fatal=True upstream and stays fatal.
struct RTLLuBase {
    // Python _MEDIA_REGEX, verbatim. Double quotes only; the
    // capture runs to the next double quote (or end of page).
    static std::optional<std::string> get_media_url(
        const std::string& webpage, const char* media_type) {
        const char* pattern = nullptr;
        if (std::string(media_type) == "video")
            pattern = R"RE(<rtl-player\s[^>]*\bhls\s*=\s*"([^"]+))RE";
        else if (std::string(media_type) == "audio")
            pattern =
                R"RE(<rtl-audioplayer\s[^>]*\bsrc\s*=\s*"([^"]+))RE";
        else  // thumbnail
            pattern =
                R"RE(<rtl-player\s[^>]*\bposter\s*=\s*"([^"]+))RE";
        // Python: _search_regex(..., default=None) -- no warning
        // on a miss, hence the null default_value.
        SearchOpts opts;
        opts.default_value = Value();
        auto got = search_regex({pattern}, webpage,
                                std::string(media_type) + " url",
                                opts);
        if (!got || !got->is_string()) return std::nullopt;
        return got->as_string();
    }

    // Python get_formats_and_subtitles: video m3u8 (fatal=True)
    // first, then the audio format appended after it. Both may
    // be present; neither yields ([], {}).
    static std::pair<std::vector<Value>, Value>
    get_formats_and_subtitles(ExtractContext& ctx,
                              const std::string& webpage,
                              const std::string& video_id) {
        auto video_url = get_media_url(webpage, "video");
        auto audio_url = get_media_url(webpage, "audio");
        std::vector<Value> formats;
        Value subtitles = Value::object({});
        if (video_url) {
            // Python: _extract_m3u8_formats_and_subtitles(
            // video_url, video_id) -- defaults: ext=None,
            // fatal=True.
            M3u8Opts m3u8_opts;
            m3u8_opts.fatal = true;
            auto got = ctx.m3u8_formats_and_subtitles(
                *video_url, video_id, m3u8_opts);
            formats = std::move(got.first);
            subtitles = std::move(got.second);
        }
        if (audio_url) {
            Value audio = Value::object({});
            audio.set("url", Value(*audio_url));
            audio.set("ext", Value("mp3"));
            audio.set("vcodec", Value("none"));
            formats.push_back(std::move(audio));
        }
        return {std::move(formats), std::move(subtitles)};
    }

    static Value real_extract_base(InfoExtractor& self,
                                   const std::string& url,
                                   ExtractContext& ctx) {
        std::string video_id = self.match_id(url).value_or("");
        // Python: is_live = video_id in ('live', 'live-2',
        // 'lauschteren') -- live-3 etc. are NOT live upstream.
        bool is_live = video_id == "live" ||
                       video_id == "live-2" ||
                       video_id == "lauschteren";
        auto webpage = ctx.webpage(url, video_id);
        if (!webpage)
            throw ExtractorError("Unable to download webpage", false,
                                 "", video_id);

        auto [formats, subtitles] =
            get_formats_and_subtitles(ctx, *webpage, video_id);

        // Python: _og_search_title(webpage) (fatal=False, warns
        // on a miss), _og_search_description(webpage,
        // default=None), thumbnail = poster or
        // _og_search_thumbnail(webpage, default=None).
        SearchOpts title_opts;
        title_opts.warn = ctx.warn;
        auto title = og_search_title(*webpage, title_opts);
        SearchOpts default_opts;
        default_opts.warn = ctx.warn;
        default_opts.default_value = Value();
        auto description =
            og_search_description(*webpage, default_opts);
        auto thumbnail = get_media_url(*webpage, "thumbnail");
        if (!thumbnail || thumbnail->empty())
            thumbnail = og_search_thumbnail(*webpage, default_opts);

        Value out = Value::object({});
        out.set("id", Value(video_id));
        if (title) out.set("title", Value(*title));
        if (description) out.set("description", Value(*description));
        Value::Array format_values;
        for (auto& f : formats) format_values.push_back(std::move(f));
        out.set("formats", Value(std::move(format_values)));
        out.set("subtitles", std::move(subtitles));
        if (thumbnail) out.set("thumbnail", Value(*thumbnail));
        out.set("is_live", Value(is_live));
        return out;
    }
};

// ---- RTLLuTeleVODIE (IE_NAME 'rtl.lu:tele-vod') ----
class RTLLuTeleVODIE : public InfoExtractor, public RTLLuBase {
public:
    std::string ie_key() const override { return "RTLLuTeleVOD"; }
    std::string valid_url() const override {
        return R"RE(https?://(?:www\.)?rtl\.lu/(tele/(?P<slug>[\w-]+)/v/|video/)(?P<id>\d+)(\.html)?)RE";
    }
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        return real_extract_base(*this, url, ctx);
    }
};

// ---- RTLLuArticleIE (IE_NAME 'rtl.lu:article') ----
// Note the subdomain is required upstream ((www|5minutes|today)\.
// with no '?'): bare rtl.lu article URLs do not match.
class RTLLuArticleIE : public InfoExtractor, public RTLLuBase {
public:
    std::string ie_key() const override { return "RTLLuArticle"; }
    std::string valid_url() const override {
        return R"RE(https?://(?:(www|5minutes|today)\.)rtl\.lu/(?:[\w-]+)/(?:[\w-]+)/a/(?P<id>\d+)\.html)RE";
    }
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        return real_extract_base(*this, url, ctx);
    }
};

// ---- RTLLuLiveIE (no IE_NAME override upstream) ----
class RTLLuLiveIE : public InfoExtractor, public RTLLuBase {
public:
    std::string ie_key() const override { return "RTLLuLive"; }
    std::string valid_url() const override {
        return R"RE(https?://www\.rtl\.lu/(?:tele|radio)/(?P<id>live(?:-\d+)?|lauschteren))RE";
    }
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        return real_extract_base(*this, url, ctx);
    }
};

// ---- RTLLuRadioIE (no IE_NAME override upstream) ----
class RTLLuRadioIE : public InfoExtractor, public RTLLuBase {
public:
    std::string ie_key() const override { return "RTLLuRadio"; }
    std::string valid_url() const override {
        return R"RE(https?://www\.rtl\.lu/radio/(?:[\w-]+)/s/(?P<id>\d+)(\.html)?)RE";
    }
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        return real_extract_base(*this, url, ctx);
    }
};

}  // namespace

// Registration order: _extractors.py order (Article, Live, Radio,
// TeleVOD, RtlNl), NOT upstream file order. Load-bearing: the
// unanchored RTLLu tails make contrived URLs match two classes
// (tele/live/a/<id>.html, video/123/a/456.html,
// tele/live/v/<id>.html, radio/lauschteren/s/<id>.html,
// radio/live/s/<id>); see header. Coordinator may rename this
// helper when merging, but keep the order.
void register_rtlnl_extractors(
    std::vector<std::shared_ptr<InfoExtractor>>& out) {
    out.push_back(std::make_shared<RTLLuArticleIE>());
    out.push_back(std::make_shared<RTLLuLiveIE>());
    out.push_back(std::make_shared<RTLLuRadioIE>());
    out.push_back(std::make_shared<RTLLuTeleVODIE>());
    out.push_back(std::make_shared<RtlNlIE>());
}


// ===== fourtube =====
// Site extractors, name-based batch1 (draft portion): FourTube
// (fourtube.py upstream). See extractor_base.hpp and the group42/38
// drafts for the conventions. Deviations from Python are noted
// inline and in the header block below. No hardcoded secrets and no
// login/auth exist upstream in fourtube.py; no placeholders are
// needed. The token.* / tkn.* hosts are public per-site hosts kept
// as upstream; the "token" in the response is a per-video media
// URL returned by that endpoint, not a credential.
//
// Coordinator: this draft is a self-contained translation unit.
// Merge by moving the anonymous-namespace contents into the batch1
// extractors .cpp inside `namespace ytdlp { namespace { ... } }`
// and calling register_fourtube_extractors() from the batch
// registration; declare register_fourtube_extractors in the batch
// header. It includes only public helper headers; no core/shared
// files were edited for this draft. No FourTube-family extractor
// exists elsewhere in the tree (checked extractors_group*.cpp and
// tests), so there is no cross-group ordering constraint beyond
// the relative order below.
//
// Classes (4 registered, upstream file order):
//   FourTube   (IE_NAME '4tube' upstream; ie_key() is the class
//               name without 'IE' as everywhere in the tree, NOT
//               IE_NAME. Nothing in the result dict carries
//               IE_NAME, so this only matters to the registry.)
//   Fux        (no IE_NAME override upstream)
//   PornTube   (no IE_NAME override; overrides _real_extract)
//   PornerBros (no IE_NAME override upstream)
// FourTubeBaseIE is a plain struct (not registered), following the
// group32/34/36/38/40/42 base-struct precedent; concrete classes
// inherit InfoExtractor + the base struct. _extractors.py lists
// the last two swapped (PornerBros before PornTube); file order
// is kept here because the order is not load-bearing (below).
//
// Registration order is NOT load-bearing among these four: no
// suitable() override and no lookaround exist upstream, and the
// _VALID_URL patterns are anchored to four distinct hosts
// (4tube.com / fux.com / porntube.com / pornerbros.com), so no
// URL can match two of them in any order. The oracle proves
// dispatch in reversed order too. Keep the patterns verbatim
// anyway: the unanchored tails are upstream's (re.match prefix
// semantics via suitable()), e.g. /videos/123abc matches FourTube
// with id='123' and no display_id (so the canonical template URL
// is fetched), while /videos/123/slug/extra matches with
// display_id='slug' and the original URL, tail included, is
// fetched. PornTube/PornerBros display_id is [^/]+ before the
// final _<id>, so /videos/a_1_222 gives display_id='a_1',
// id='222' (greedy backtracking), exactly as upstream.
//
// Other deviations (also noted inline at each extractor):
//  - Null-valued keys Python would emit are dropped (title /
//    thumbnail / uploader(_id) / channel(_id) / categories /
//    timestamp / like_count / dislike_count / view_count /
//    duration, and a null format url). Always-present upstream
//    keys stay: id, formats, age_limit. An empty categories list
//    (categories block present, no <li>) and an empty formats
//    list (player-JS params with no sources; the token endpoint
//    is still POSTed, as upstream) are kept, as upstream.
//  - Python KeyError/IndexError/TypeError/ValueError paths become
//    ExtractorError instead of crashing: token response missing a
//    resolution or its 'token', non-numeric quality for
//    int(res) (Python int() whitespace/sign/underscore rules are
//    replicated; unicode digits are not), player-JS params with
//    fewer than 3 items or a non-list params[2], INITIALSTATE
//    base64/JSON malformed, missing page.video / title /
//    mediaId / encodings, non-list encodings, non-dict encoding
//    entries. A media_id / height that is null or a dict/list
//    throws here; upstream would f-string its repr ('None',
//    '[720]', ...) into the token URL / sources. A bool
//    media_id/height stringifies as 'True'/'False', as upstream.
//  - Value numbers do not distinguish int from float, so a JSON
//    720.0 height/mediaId stringifies as '720' here where
//    upstream str(720.0) is '720.0' (which would then fail
//    int(res) for a height); a non-integral user/channel id
//    (91488.5) is dropped, matching try_get(..., int), while an
//    integral float id (91488.0) is kept as '91488' where
//    upstream would drop it. Bool user/channel ids are kept as
//    'True'/'False' (bool is an int subclass upstream).
//  - PornTube INITIALSTATE: upstream's tempered-greedy
//    (["\'])(?P<value>(?:(?!\1).)+)\1 uses a negative lookahead
//    PyRegex cannot express, so it is rewritten as the equivalent
//    alternation (?:"([^"\n]+)"|'([^'\n]+)') (first non-null
//    group wins; '.' excludes newline upstream, hence the \n in
//    the classes). The other quote character may appear inside,
//    an empty value does not match, and the earliest
//    INITIALSTATE assignment wins, all as upstream.
//    base64.b64decode(validate=False) is replicated by discarding
//    non-alphabet characters before decoding; malformed padding
//    throws ExtractorError (binascii.Error upstream). The
//    decoded bytes are not UTF-8-validated here (upstream
//    .decode('utf-8') would raise on invalid UTF-8); they go
//    through url_unquote (unquote, not unquote_plus: '+' stays)
//    and the JSON parser as upstream's transform_source does.
//  - The token request is a POST with an empty body
//    (data=b'') and Origin/Referer headers. ExtractContext::json
//    has no data parameter, so it goes through the public
//    download_json(ctx.fetch, ...) free function (group40 espn
//    precedent). Origin is scheme://hostname of the fetched page
//    URL (canonical template URL for the base extractors when
//    kind is 'm' or display_id is absent; the original URL for
//    PornTube, which never canonicalizes -- its _URL_TEMPLATE is
//    unused upstream, and an embed/m. URL is fetched as given,
//    with display_id, possibly None, as the webpage video_id).
//  - No pagination / playlist / lazy entries anywhere upstream;
//    nothing eager needed, no safety cap.
//
// Standalone check used while drafting:
//   g++ -std=c++17 -DFT1_STANDALONE_MAIN -I<tree>/src -I<tree>/tests
//     batch1_draft_fourtube.cpp batch1_draft_fourtube_test.cpp
//     -L<tree>/build -lytdlp_cpp -lcrypto -o /tmp/test_fourtube_b1
#include "extractor_base.hpp"
#include "extractor_common.hpp"
#include "extractor_net.hpp"
#include "utils_date.hpp"
#include "utils_errors.hpp"
#include "utils_parse.hpp"
#include "utils_url.hpp"
#include <cctype>
#include <cmath>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>



namespace {

// ---- small Value helpers (ft_-prefixed) ----

const Value* ft_get(const Value& v, const std::string& key) {
    if (!v.is_object()) return nullptr;
    return v.find(key);
}
// Named group of _VALID_URL, nullopt when absent/unmatched/empty.
std::optional<std::string> ft_group(
    const std::map<std::string, std::string>& groups, const char* key) {
    auto it = groups.find(key);
    if (it == groups.end() || it->second.empty()) return std::nullopt;
    return it->second;
}
void ft_set_str(Value& out, const char* key,
                const std::optional<std::string>& v) {
    if (v) out.set(key, Value(*v));
}
void ft_set_ll(Value& out, const char* key,
               const std::optional<long long>& v) {
    if (v) out.set(key, Value(*v));
}
// Copy verbatim, dropping null (null-drop convention).
void ft_set_value(Value& out, const char* key, const Value& v) {
    if (!v.is_null()) out.set(key, v.deep_copy());
}
// Python str.strip() for the ASCII whitespace that occurs in the
// fixtures/pages (unicode whitespace is not stripped here).
std::string ft_trim(const std::string& s) {
    size_t b = 0, e = s.size();
    auto ws = [](char c) {
        return c == ' ' || c == '\t' || c == '\n' || c == '\r' ||
               c == '\f' || c == '\v';
    };
    while (b < e && ws(s[b])) ++b;
    while (e > b && ws(s[e - 1])) --e;
    return s.substr(b, e - b);
}
bool ft_truthy(const Value& v) {
    if (v.is_null()) return false;
    if (v.is_bool()) return v.as_bool();
    if (v.is_number()) return v.as_number() != 0;
    if (v.is_string()) return !v.as_string().empty();
    if (v.is_array()) return !v.as_array().empty();
    if (v.is_object()) return !v.as_object().empty();
    return false;
}
// Python f'{value}' / str(value) for a scalar media id or height.
// Null/dict/list throw (see header); bool is 'True'/'False'.
std::string ft_scalar_str(const Value& v, const std::string& what,
                          const std::string& video_id) {
    auto s = str_or_none(v);
    if (!s)
        throw ExtractorError("Unable to extract " + what, false, "",
                             video_id);
    return *s;
}
// Python int(res) for a quality string: surrounding whitespace, a
// sign, and single underscores between digits are accepted;
// anything else (or overflow) is an ExtractorError (ValueError
// upstream, raised after the token lookup, as here).
long long ft_quality_int(const std::string& res,
                         const std::string& video_id) {
    std::string s = ft_trim(res);
    size_t i = 0;
    bool neg = false;
    if (i < s.size() && (s[i] == '+' || s[i] == '-')) {
        neg = s[i] == '-';
        ++i;
    }
    std::string digits;
    bool prev_digit = false, prev_underscore = false;
    for (; i < s.size(); ++i) {
        char c = s[i];
        if (c >= '0' && c <= '9') {
            digits += c;
            prev_digit = true;
            prev_underscore = false;
        } else if (c == '_' && prev_digit && !prev_underscore) {
            prev_digit = false;
            prev_underscore = true;
        } else {
            throw ExtractorError("Unable to extract quality", false,
                                 "", video_id);
        }
    }
    if (digits.empty() || prev_underscore)
        throw ExtractorError("Unable to extract quality", false, "",
                             video_id);
    try {
        long long n = std::stoll(digits);
        return neg ? -n : n;
    } catch (...) {
        throw ExtractorError("Unable to extract quality", false, "",
                             video_id);
    }
}
// Python f'{parsed_url.scheme}://{parsed_url.hostname}'.
std::string ft_origin(const std::string& url) {
    auto lower = [](std::string s) {
        for (char& c : s)
            c = static_cast<char>(
                std::tolower(static_cast<unsigned char>(c)));
        return s;
    };
    size_t p = url.find("://");
    std::string scheme = p == std::string::npos ? "" : url.substr(0, p);
    std::string rest =
        p == std::string::npos ? url : url.substr(p + 3);
    size_t end = rest.find_first_of("/?#");
    std::string host = rest.substr(0, end);
    size_t at = host.rfind('@');
    if (at != std::string::npos) host = host.substr(at + 1);
    size_t colon = host.find(':');
    if (colon != std::string::npos) host = host.substr(0, colon);
    return lower(scheme) + "://" + lower(host);
}
// base64.b64decode(x) with validate=False: non-alphabet characters
// are discarded first; malformed padding throws (see header).
std::string ft_b64decode(const std::string& x,
                         const std::string& video_id) {
    std::string s;
    for (char c : x) {
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
            (c >= '0' && c <= '9') || c == '+' || c == '/' ||
            c == '=')
            s += c;
    }
    auto bad = [&]() {
        throw ExtractorError("Unable to extract data", false, "",
                             video_id);
    };
    if (s.size() % 4 != 0) bad();
    size_t pad = 0;
    while (pad < s.size() && s[s.size() - 1 - pad] == '=') ++pad;
    if (pad > 2) bad();
    if (s.find('=') != std::string::npos &&
        s.find('=') < s.size() - pad)
        bad();
    auto val = [](char c) -> int {
        if (c >= 'A' && c <= 'Z') return c - 'A';
        if (c >= 'a' && c <= 'z') return c - 'a' + 26;
        if (c >= '0' && c <= '9') return c - '0' + 52;
        if (c == '+') return 62;
        return 63;  // '/'
    };
    std::string out;
    for (size_t i = 0; i < s.size(); i += 4) {
        unsigned int n = 0;
        for (int j = 0; j < 4; ++j) {
            n <<= 6;
            if (s[i + j] != '=') n |= static_cast<unsigned int>(val(s[i + j]));
        }
        out += static_cast<char>((n >> 16) & 0xff);
        if (s[i + 2] != '=') out += static_cast<char>((n >> 8) & 0xff);
        if (s[i + 3] != '=') out += static_cast<char>(n & 0xff);
    }
    return out;
}

// SearchOpts for Python fatal=False (warns, returns None).
SearchOpts ft_nonfatal_opts(ExtractContext& ctx) {
    SearchOpts o;
    o.fatal = false;
    o.warn = ctx.warn;
    return o;
}
// SearchOpts for Python default=None (no warning, returns None).
SearchOpts ft_default_none_opts() {
    SearchOpts o;
    o.default_value = Value();
    return o;
}
std::optional<std::string> ft_opt_string(
    const std::optional<Value>& v) {
    if (v && v->is_string()) return v->as_string();
    return std::nullopt;
}
// Python _html_search_meta(name, webpage): fatal=False upstream,
// clean_html applied by html_search_meta.
std::optional<std::string> ft_meta(ExtractContext& ctx,
                                   const char* name,
                                   const std::string& webpage) {
    return html_search_meta({name}, webpage, std::nullopt,
                            ft_nonfatal_opts(ctx));
}
// Python _html_search_regex(pattern, webpage, name, fatal=False).
std::optional<std::string> ft_html_search(
    ExtractContext& ctx, const std::string& pattern,
    const std::string& webpage, const char* name) {
    return ft_opt_string(html_search_regex(
        {pattern}, webpage, name, ft_nonfatal_opts(ctx)));
}
// Python _search_regex(pattern, webpage, name, default=None[, group]).
std::optional<std::string> ft_search_default_none(
    const std::string& pattern, const std::string& webpage,
    const char* name) {
    return ft_opt_string(search_regex({pattern}, webpage, name,
                                      ft_default_none_opts()));
}
std::optional<std::string> ft_search_group_default_none(
    const std::string& pattern, const std::string& webpage,
    const char* name, const char* group) {
    return ft_opt_string(search_regex_group(
        {pattern}, webpage, name, group, ft_default_none_opts()));
}
// Python _search_regex(pattern, text, name[, group]): fatal.
std::string ft_search_fatal(ExtractContext& ctx,
                            const std::string& pattern,
                            const std::string& text, const char* name,
                            const std::string& video_id) {
    SearchOpts o;
    o.warn = ctx.warn;
    auto v = ft_opt_string(search_regex({pattern}, text, name, o));
    if (!v)
        throw ExtractorError(std::string("Unable to extract ") + name,
                             false, "", video_id);
    return *v;
}
std::string ft_search_group_fatal(ExtractContext& ctx,
                                  const std::string& pattern,
                                  const std::string& text,
                                  const char* name, const char* group,
                                  const std::string& video_id) {
    SearchOpts o;
    o.warn = ctx.warn;
    auto v = ft_opt_string(
        search_regex_group({pattern}, text, name, group, o));
    if (!v)
        throw ExtractorError(std::string("Unable to extract ") + name,
                             false, "", video_id);
    return *v;
}

// ---- FourTubeBaseIE (plain struct, not registered) ----
struct FourTubeBase {
    // Python _extract_formats(url, video_id, media_id, sources).
    // POSTs an empty body to the token host even when sources is
    // empty, as upstream; format order is sources order, duplicates
    // kept, no sorting/dedup here.
    static Value extract_formats(ExtractContext& ctx,
                                 const std::string& url,
                                 const std::string& video_id,
                                 const std::string& media_id,
                                 const std::vector<std::string>& sources,
                                 const char* tkn_host) {
        std::string joined;
        for (size_t i = 0; i < sources.size(); ++i) {
            if (i) joined += '+';
            joined += sources[i];
        }
        std::string token_url = "https://" + std::string(tkn_host) +
                                "/" + media_id + "/desktop/" + joined;
        std::map<std::string, std::string> headers{
            {"Origin", ft_origin(url)},
            {"Referer", url},
        };
        // data=b'' upstream; ExtractContext::json has no data
        // parameter (see header).
        auto tokens = download_json(ctx.fetch, token_url, video_id,
                                    std::nullopt, true,
                                    std::string(""), headers, {},
                                    nullptr, ctx.warn);
        if (!tokens)
            throw ExtractorError("Unable to download JSON", false, "",
                                 video_id);
        Value formats = Value::array({});
        for (const std::string& res : sources) {
            const Value* entry = ft_get(*tokens, res);
            const Value* token =
                entry ? ft_get(*entry, "token") : nullptr;
            if (!token)
                throw ExtractorError("Unable to extract token", false,
                                     "", video_id);
            Value format = Value::object({});
            ft_set_value(format, "url", *token);
            format.set("format_id", Value(res + "p"));
            format.set("resolution", Value(res + "p"));
            format.set("quality",
                       Value(ft_quality_int(res, video_id)));
            formats.as_array().push_back(std::move(format));
        }
        return formats;
    }

    // Python FourTubeBaseIE._real_extract(url), shared by FourTube,
    // Fux and PornerBros. url_template is _URL_TEMPLATE (%s = id).
    static Value real_extract_base(
        ExtractContext& ctx, const std::string& url,
        const std::map<std::string, std::string>& groups,
        const char* url_template, const char* tkn_host) {
        std::optional<std::string> kind = ft_group(groups, "kind");
        std::string video_id = ft_group(groups, "id").value_or("");
        std::optional<std::string> display_id =
            ft_group(groups, "display_id");

        std::string fetch_url = url;
        if ((kind && *kind == "m") || !display_id) {
            fetch_url = url_template;
            size_t p = fetch_url.find("%s");
            if (p != std::string::npos)
                fetch_url.replace(p, 2, video_id);
        }
        auto webpage = ctx.webpage(fetch_url, video_id);
        if (!webpage)
            throw ExtractorError("Unable to download webpage", false,
                                 "", video_id);

        std::optional<std::string> title =
            ft_meta(ctx, "name", *webpage);
        std::optional<std::string> upload_date =
            ft_meta(ctx, "uploadDate", *webpage);
        std::optional<long long> timestamp =
            upload_date ? parse_iso8601(*upload_date) : std::nullopt;
        std::optional<std::string> thumbnail =
            ft_meta(ctx, "thumbnailUrl", *webpage);
        std::optional<std::string> uploader_id = ft_html_search(
            ctx,
            R"RE(<a class="item-to-subscribe" href="[^"]+/(?:channel|user)s?/([^/"]+)" title="Go to [^"]+ page">)RE",
            *webpage, "uploader id");
        std::optional<std::string> uploader = ft_html_search(
            ctx,
            R"RE(<a class="item-to-subscribe" href="[^"]+/(?:channel|user)s?/[^/"]+" title="Go to ([^"]+) page">)RE",
            *webpage, "uploader");

        std::optional<Value> categories;
        std::optional<std::string> categories_html = ft_opt_string(
            search_regex(
                {R"RE((?s)><i class="icon icon-tag"></i>\s*Categories / Tags\s*.*?<ul class="[^"]*?list[^"]*?">(.*?)</ul>)RE"},
                *webpage, "categories", ft_nonfatal_opts(ctx)));
        if (categories_html && !categories_html->empty()) {
            // c.strip() only upstream: inner tags/entities are
            // kept verbatim, no clean_html.
            Value cats = Value::array({});
            for (const auto& m : findall_regex(
                     R"RE((?s)<li><a.*?>(.*?)</a>)RE",
                     *categories_html)) {
                if (m.size() > 1)
                    cats.as_array().push_back(Value(ft_trim(m[1])));
            }
            categories = std::move(cats);
        }

        auto count = [&](const char* kind_name, const char* name) {
            std::string pattern =
                std::string(
                    R"RE(<meta[^>]+itemprop="interactionCount"[^>]+content=")RE") +
                kind_name + R"RE(:([0-9,]+)">)RE";
            auto raw = ft_search_default_none(pattern, *webpage, name);
            return raw ? str_to_int(*raw) : std::nullopt;
        };
        std::optional<long long> view_count =
            count("UserPlays", "view count");
        std::optional<long long> like_count =
            count("UserLikes", "like count");
        std::optional<std::string> duration_raw =
            ft_meta(ctx, "duration", *webpage);
        std::optional<double> duration =
            duration_raw ? parse_duration(*duration_raw) : std::nullopt;

        std::optional<std::string> media_id =
            ft_search_group_default_none(
                R"RE(<button[^>]+data-id=(["'])(?P<id>\d+)\1[^>]+data-quality=)RE",
                *webpage, "media id", "id");
        std::vector<std::string> sources;
        for (const auto& m : findall_regex(
                 R"RE(<button[^>]+data-quality=(["'])(.+?)\1)RE",
                 *webpage)) {
            if (m.size() > 2) sources.push_back(m[2]);
        }
        std::string media_id_str;
        if (!media_id || sources.empty()) {
            // Player-JS fallback replaces BOTH media_id and any
            // button sources, as upstream.
            std::string player_url = ft_search_group_fatal(
                ctx,
                R"RE(<script[^>]id=(["'])playerembed\1[^>]+src=(["'])(?P<url>.+?)\2)RE",
                *webpage, "player JS", "url", video_id);
            auto player_js = ctx.webpage(player_url, video_id, true,
                                         "Downloading player JS");
            if (!player_js)
                throw ExtractorError("Unable to download webpage",
                                     false, "", video_id);
            std::string params_js = ft_search_fatal(
                ctx,
                R"RE(\$\.ajax\(url,\ opts\);\s*\}\s*\}\)\(([0-9,\[\] ]+)\))RE",
                *player_js, "initialization parameters", video_id);
            auto params = parse_json_ie("[" + params_js + "]",
                                        video_id, nullptr, true, "",
                                        false, ctx.warn);
            if (!params || !params->is_array() ||
                params->as_array().size() < 3 ||
                !params->as_array()[2].is_array())
                throw ExtractorError(
                    "Unable to extract initialization parameters",
                    false, "", video_id);
            media_id_str = ft_scalar_str(params->as_array()[0],
                                         "media id", video_id);
            sources.clear();
            for (const Value& p : params->as_array()[2].as_array())
                sources.push_back(
                    ft_scalar_str(p, "quality", video_id));
        } else {
            media_id_str = *media_id;
        }

        Value formats = extract_formats(ctx, fetch_url, video_id,
                                        media_id_str, sources,
                                        tkn_host);

        Value out = Value::object({});
        out.set("id", Value(video_id));
        ft_set_str(out, "title", title);
        out.set("formats", std::move(formats));
        if (categories) out.set("categories", std::move(*categories));
        ft_set_str(out, "thumbnail", thumbnail);
        ft_set_str(out, "uploader", uploader);
        ft_set_str(out, "uploader_id", uploader_id);
        ft_set_ll(out, "timestamp", timestamp);
        ft_set_ll(out, "like_count", like_count);
        ft_set_ll(out, "view_count", view_count);
        if (duration) out.set("duration", Value(*duration));
        out.set("age_limit", Value(18LL));
        return out;
    }
};

// ---- FourTubeIE ----
// Deviation: none beyond the header. IE_NAME is '4tube' upstream.
class FourTubeIE : public InfoExtractor, public FourTubeBase {
public:
    std::string ie_key() const override { return "FourTube"; }
    std::string valid_url() const override {
        return R"RE(https?://(?:(?P<kind>www|m)\.)?4tube\.com/(?:videos|embed)/(?P<id>\d+)(?:/(?P<display_id>[^/?#&]+))?)RE";
    }
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        auto [groups, positional] = match_valid_url(url);
        (void)positional;
        return real_extract_base(
            ctx, url, groups, "https://www.4tube.com/videos/%s/video",
            "token.4tube.com");
    }
};

// ---- FuxIE ----
// Deviation: none beyond the header. Note the singular /video/
// path and template, unlike FourTube's /videos/.
class FuxIE : public InfoExtractor, public FourTubeBase {
public:
    std::string ie_key() const override { return "Fux"; }
    std::string valid_url() const override {
        return R"RE(https?://(?:(?P<kind>www|m)\.)?fux\.com/(?:video|embed)/(?P<id>\d+)(?:/(?P<display_id>[^/?#&]+))?)RE";
    }
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        auto [groups, positional] = match_valid_url(url);
        (void)positional;
        return real_extract_base(ctx, url, groups,
                                 "https://www.fux.com/video/%s/video",
                                 "token.fux.com");
    }
};

// ---- PornTubeIE ----
// Deviation: INITIALSTATE pattern rewritten without lookahead and
// base64/UTF-8 handling per the header; otherwise none. This
// override never canonicalizes the URL (see header).
class PornTubeIE : public InfoExtractor, public FourTubeBase {
public:
    std::string ie_key() const override { return "PornTube"; }
    std::string valid_url() const override {
        return R"RE(https?://(?:(?P<kind>www|m)\.)?porntube\.com/(?:videos/(?P<display_id>[^/]+)_|embed/)(?P<id>\d+))RE";
    }
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        auto [groups, positional] = match_valid_url(url);
        (void)positional;
        std::string video_id = ft_group(groups, "id").value_or("");
        std::optional<std::string> display_id =
            ft_group(groups, "display_id");

        // Upstream passes display_id (None for embed) as the
        // webpage video_id, and fetches url exactly as given.
        auto webpage = ctx.webpage(url, display_id);
        if (!webpage)
            throw ExtractorError("Unable to download webpage", false,
                                 "", video_id);

        std::string initial_state = ft_search_fatal(
            ctx,
            R"RE(INITIALSTATE\s*=\s*(?:"([^"\n]+)"|'([^'\n]+)'))RE",
            *webpage, "data", video_id);
        // transform_source: unquote(b64decode(x).decode('utf-8')).
        std::string decoded =
            url_unquote(ft_b64decode(initial_state, video_id));
        auto parsed = parse_json_ie(decoded, video_id, nullptr, true,
                                    "", false, ctx.warn);
        const Value* page =
            parsed ? ft_get(*parsed, "page") : nullptr;
        const Value* video = page ? ft_get(*page, "video") : nullptr;
        if (!video || !video->is_object())
            throw ExtractorError("Unable to extract data", false, "",
                                 video_id);

        const Value* title = ft_get(*video, "title");
        const Value* media_id = ft_get(*video, "mediaId");
        const Value* encodings = ft_get(*video, "encodings");
        if (!title || !media_id || !encodings ||
            !encodings->is_array())
            throw ExtractorError("Unable to extract data", false, "",
                                 video_id);
        std::vector<std::string> sources;
        for (const Value& e : encodings->as_array()) {
            if (!e.is_object())
                throw ExtractorError("Unable to extract data", false,
                                     "", video_id);
            const Value* height = ft_get(e, "height");
            // if e.get('height'): falsy heights are skipped.
            if (height && ft_truthy(*height))
                sources.push_back(
                    ft_scalar_str(*height, "quality", video_id));
        }
        Value formats = extract_formats(
            ctx, url, video_id,
            ft_scalar_str(*media_id, "media id", video_id), sources,
            "tkn.porntube.com");

        std::optional<std::string> thumbnail;
        if (const Value* thumb = ft_get(*video, "masterThumb");
            thumb && thumb->is_string())
            thumbnail = url_or_none(thumb->as_string());
        // try_get(video, lambda x: x['user']['username'], str) etc.
        auto try_str = [&](const char* container, const char* key) {
            const Value* c = ft_get(*video, container);
            const Value* v = c ? ft_get(*c, key) : nullptr;
            if (v && v->is_string()) return std::optional<std::string>(v->as_string());
            return std::optional<std::string>(std::nullopt);
        };
        // str_or_none(try_get(video, lambda x: x['user']['id'], int))
        auto try_int_id = [&](const char* container) {
            const Value* c = ft_get(*video, container);
            const Value* v = c ? ft_get(*c, "id") : nullptr;
            if (!v) return std::optional<std::string>(std::nullopt);
            if (v->is_bool())
                return std::optional<std::string>(
                    v->as_bool() ? "True" : "False");
            if (v->is_number() &&
                v->as_number() == std::trunc(v->as_number()) &&
                std::fabs(v->as_number()) < 9e15)
                return std::optional<std::string>(std::to_string(
                    static_cast<long long>(v->as_number())));
            return std::optional<std::string>(std::nullopt);
        };
        std::optional<std::string> uploader = try_str("user", "username");
        std::optional<std::string> uploader_id = try_int_id("user");
        std::optional<std::string> channel = try_str("channel", "name");
        std::optional<std::string> channel_id = try_int_id("channel");
        // uploader or channel ('' falls back too).
        std::optional<std::string> final_uploader =
            (uploader && !uploader->empty()) ? uploader : channel;
        std::optional<std::string> final_uploader_id =
            (uploader_id && !uploader_id->empty()) ? uploader_id
                                                   : channel_id;
        auto int_field = [&](const char* key) {
            const Value* v = ft_get(*video, key);
            return v ? int_or_none(*v) : std::nullopt;
        };
        std::optional<long long> timestamp;
        if (const Value* published = ft_get(*video, "publishedAt");
            published && published->is_string())
            timestamp = unified_timestamp(published->as_string());

        Value out = Value::object({});
        out.set("id", Value(video_id));
        ft_set_value(out, "title", *title);
        out.set("formats", std::move(formats));
        ft_set_str(out, "thumbnail", thumbnail);
        ft_set_str(out, "uploader", final_uploader);
        ft_set_str(out, "uploader_id", final_uploader_id);
        ft_set_str(out, "channel", channel);
        ft_set_str(out, "channel_id", channel_id);
        ft_set_ll(out, "timestamp", timestamp);
        ft_set_ll(out, "like_count", int_field("likes"));
        ft_set_ll(out, "dislike_count", int_field("dislikes"));
        ft_set_ll(out, "view_count", int_field("playsQty"));
        ft_set_ll(out, "duration", int_field("durationInSeconds"));
        out.set("age_limit", Value(18LL));
        return out;
    }
};

// ---- PornerBrosIE ----
// Deviation: none beyond the header. Same URL shape as PornTube
// but the base _real_extract (canonical template for m./embed).
class PornerBrosIE : public InfoExtractor, public FourTubeBase {
public:
    std::string ie_key() const override { return "PornerBros"; }
    std::string valid_url() const override {
        return R"RE(https?://(?:(?P<kind>www|m)\.)?pornerbros\.com/(?:videos/(?P<display_id>[^/]+)_|embed/)(?P<id>\d+))RE";
    }
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        auto [groups, positional] = match_valid_url(url);
        (void)positional;
        return real_extract_base(
            ctx, url, groups,
            "https://www.pornerbros.com/videos/video_%s",
            "token.pornerbros.com");
    }
};

}  // namespace

// Registration order: upstream file order. Not load-bearing (the
// four patterns are host-disjoint; see header), and _extractors.py
// swaps the last two without changing dispatch.
void register_fourtube_extractors(
    std::vector<std::shared_ptr<InfoExtractor>>& out) {
    out.push_back(std::make_shared<FourTubeIE>());
    out.push_back(std::make_shared<FuxIE>());
    out.push_back(std::make_shared<PornTubeIE>());
    out.push_back(std::make_shared<PornerBrosIE>());
}


// ===== linkedin =====
// DRAFT batch1 (name-based): linkedin.py portion (4 registered
// classes + LinkedInLearningBaseIE as a plain struct). Coordinator:
// paste the anonymous-namespace body into the batch1 group file and
// call register_linkedin_extractors() from the group registration;
// declare it in the group header. Do not edit shared tree files
// from here.
//
// Classes (upstream file order): LinkedIn, LinkedInLearning,
// LinkedInLearningCourse, LinkedInEvents. LinkedInLearningBaseIE is
// a plain struct (not registered), following the group32/34/36/38/
// 40/42 base-struct precedent. ie_key() is the class name without IE
// (LinkedIn, LinkedInLearning, LinkedInLearningCourse,
// LinkedInEvents), not IE_NAME ('linkedin', 'linkedin:learning',
// 'linkedin:learning:course', 'linkedin:events'); the course
// entries' ie_key uses ie_key form ('LinkedInLearning') to match.
//
// Registration order IS load-bearing: LinkedInLearning must be
// registered before LinkedInLearningCourse. Upstream, the course
// pattern learning/(?P<id>[^/?#]+) also matches a video URL
// learning/<course>/<video> (re.match is anchored only at the
// start), and LinkedInLearningCourseIE.suitable() excludes URLs
// LinkedInLearningIE matches. InfoExtractor::suitable() is
// non-virtual in C++, so that exclusion cannot be ported; first-
// match dispatch with Learning first reproduces it. Do NOT use
// upstream _extractors.py alphabetical order (LinkedInEvents,
// LinkedIn, LinkedInLearningCourse, LinkedInLearning) here: course
// before learning would swallow every learning video URL (proven
// in the oracle dispatch section). The other three patterns are
// mutually disjoint (posts//feed/update/ vs learning/ vs events/).
//
// Deviations from Python (also noted inline):
//  - LinkedInIE._VALID_URL is a list of two patterns upstream; the
//    C++ base takes one pattern, so they are combined into a single
//    alternation. PyRegex resolves a duplicated named group to the
//    last occurrence only (verified while drafting), so the feed
//    branch captures as id2 instead of id. suitable() is exact;
//    real_extract() reads id-or-id2; but match_id() (which only
//    looks up 'id') returns nullopt for feed/update URLs where
//    Python returns the activity id. Helper request: multi-pattern
//    _VALID_URL support, or duplicate-named-group handling, in the
//    base.
//  - Login/cookies: the injected-fetcher model has no cookie jar.
//    Upstream, LinkedInLearningBaseIE._call_api requires the
//    JSESSIONID cookie and sends its value as the Csrf-Token
//    header (raise_login_required when absent), and
//    LinkedInEventsIE._real_initialize requires the li_at cookie.
//    Here the cookie check is stubbed as present and Csrf-Token
//    carries a placeholder (kLinkedInPlaceholderCsrfToken), and the
//    li_at check is skipped, so downstream requests still execute
//    (group40 ESPN cookie-stub precedent). On a real service this
//    fails at the API/page fetch instead of raising login-required
//    up front -- a deliberate, noted deviation. No upstream secret
//    exists in linkedin.py; the placeholder is not a transcribed
//    credential. raise_login_required / raise_no_formats themselves
//    become ExtractorError(expected=true) without the login hint /
//    ignore_no_formats_error params handling.
//  - _yield_json_ld has no shared port; a local li_-prefixed copy
//    of the group6/7/42 subset is included (helper request:
//    promote yield_json_ld to extractor_common). Only the
//    SocialMediaPosting author.name lookup LinkedInIE needs is
//    replicated on top of it.
//  - Null-valued keys Python would emit are dropped (like_count /
//    uploader / thumbnail / description, format ext/tbr, learning
//    thumbnail/timestamp/duration, entry title/chapter fields,
//    events live_status/title/description/timestamp/
//    release_timestamp/duration, progressive format fields).
//    Always-present upstream keys stay: id, formats, subtitles
//    ({} when none), title (LinkedIn falls back to <title>;
//    Learning title is required upstream), _format_sort_fields.
//  - Python KeyError/TypeError/IndexError paths become
//    ExtractorError or are skipped like traverse_obj's try_call
//    would (noted inline): e.g. video tag without data-sources,
//    learning API response without elements[0].selectedVideo,
//    transcript lines without transcriptStartAt/caption (skipped
//    here; Python would KeyError), events player data missing
//    (require() -> ExtractorError 'Unable to extract video player
//    data', as upstream).
//  - traverse_obj paths in LinkedInEventsIE are replicated
//    manually (find_elements + json.loads + included flattening,
//    first-$type-match for meta/player data, progressive/HLS walks)
//    rather than via traversal.hpp, because the lambda filters
//    need Python truthiness on arbitrary shapes.
//  - No pagination exists upstream in linkedin.py (course chapters
//    are a single response), so no eager-pagination cap is needed;
//    list walks are bounded by the response size.
//
// Standalone check used while drafting:
//   g++ -std=c++17 -DLINKEDIN_BATCH1_STANDALONE_MAIN -I<tree>/src
//     -I<tree>/tests batch1_draft_linkedin.cpp
//     batch1_draft_linkedin_test.cpp -L<tree>/build -lytdlp_cpp
//     -lcrypto -o /tmp/test_linkedin_batch1
#include "extractor_base.hpp"
#include "extractor_common.hpp"
#include "extractor_manifests.hpp"
#include "extractor_net.hpp"
#include "traversal.hpp"
#include "utils_errors.hpp"
#include "utils_html.hpp"
#include "utils_parse.hpp"
#include "utils_url.hpp"
#include <algorithm>
#include <memory>
#include <optional>
#include <regex>
#include <string>
#include <utility>
#include <vector>


namespace {

// Placeholder for the JSESSIONID cookie value sent as Csrf-Token
// (see header). Not an upstream secret; a real service will reject
// it, which is the noted cookie-stub deviation.
const char* kLinkedInPlaceholderCsrfToken = "placeholder-jsessionid";

// ---- small Value helpers (li_-prefixed) ----

const Value* li_get(const Value& v, const std::string& key) {
    if (!v.is_object()) return nullptr;
    return v.find(key);
}
std::optional<std::string> li_str(const Value& v, const std::string& key) {
    const Value* f = li_get(v, key);
    if (f && f->is_string()) return f->as_string();
    return std::nullopt;
}
const Value* li_path(const Value& v,
                     const std::vector<std::string>& keys) {
    const Value* cur = &v;
    for (const auto& k : keys) {
        cur = li_get(*cur, k);
        if (!cur) return nullptr;
    }
    return cur;
}
void li_set_str(Value& out, const std::string& key,
                const std::optional<std::string>& v) {
    if (v) out.set(key, Value(*v));
}
void li_set_ll(Value& out, const std::string& key,
               const std::optional<long long>& v) {
    if (v) out.set(key, Value(static_cast<double>(*v)));
}
void li_set_num(Value& out, const std::string& key,
                const std::optional<double>& v) {
    if (v) out.set(key, Value(*v));
}
// Python int_or_none(v.get(key), scale) / float_or_none(...).
std::optional<long long> li_int_or_none(const Value& v,
                                        const std::string& key,
                                        double scale = 1) {
    const Value* f = li_get(v, key);
    if (!f || f->is_null()) return std::nullopt;
    return int_or_none(*f, scale);
}
std::optional<double> li_float_or_none(const Value& v,
                                       const std::string& key,
                                       double scale = 1) {
    const Value* f = li_get(v, key);
    if (!f || f->is_null()) return std::nullopt;
    return float_or_none(*f, scale);
}

SearchOpts li_opts(ExtractContext& ctx, bool fatal) {
    SearchOpts o;
    o.fatal = fatal;
    if (!fatal) o.default_value = Value();  // Python default=None
    o.warn = ctx.warn;
    return o;
}
// Python _search_regex(pattern, text, name, default=None).
std::optional<std::string> li_rx(ExtractContext& ctx,
                                 const std::string& pattern,
                                 const std::string& text,
                                 const std::string& name) {
    auto hit = search_regex({pattern}, text, name, li_opts(ctx, false));
    if (!hit || !hit->is_string()) return std::nullopt;
    return hit->as_string();
}

// ---- _yield_json_ld (local copy of the group6/7/42 subset) ----

std::vector<Value> li_yield_json_ld(const std::string& html,
                                    const std::string& video_id) {
    std::vector<Value> out;
    try {
        std::regex re(
            R"RE(<script[^>]+type=(["'])application/ld\+json\1[^>]*>([\s\S]*?)</script>)RE");
        auto begin = std::sregex_iterator(html.begin(), html.end(), re);
        for (auto it = begin; it != std::sregex_iterator(); ++it) {
            auto parsed =
                parse_json_ie((*it)[2].str(), video_id, nullptr, false);
            if (!parsed) continue;
            if (parsed->is_array()) {
                for (const Value& e : parsed->as_array())
                    if (e.is_object()) out.push_back(e);
            } else if (parsed->is_object()) {
                out.push_back(*parsed);
            }
        }
    } catch (const std::regex_error&) {
    }
    return out;
}

// ---- LinkedInLearningBaseIE (plain struct, not registered) ----
struct LinkedInLearningBase {
    // Python _call_api. Deviation: no cookie jar, so the JSESSIONID
    // presence check / raise_login_required is stubbed as present
    // and Csrf-Token carries the placeholder (see header).
    static Value call_api(ExtractContext& ctx,
                          const std::string& course_slug,
                          const std::string& fields,
                          const std::optional<std::string>& video_slug =
                              std::nullopt,
                          std::optional<int> resolution = std::nullopt) {
        std::map<std::string, std::string> query = {
            {"courseSlug", course_slug},
            {"fields", fields},
            {"q", "slugs"},
        };
        std::string sub;
        if (video_slug) {
            query["videoSlug"] = *video_slug;
            query["resolution"] = "_" + std::to_string(*resolution);
            sub = " " + std::to_string(*resolution) + "p";
        }
        const std::string api_url =
            "https://www.linkedin.com/learning-api/detailedCourses";
        auto resp = ctx.json(api_url, video_slug, true,
                             "Downloading" + sub + " JSON metadata",
                             query,
                             {{"Csrf-Token",
                               kLinkedInPlaceholderCsrfToken}});
        // Python: [...]['elements'][0]; KeyError/IndexError there
        // becomes ExtractorError here.
        const Value* elements =
            resp ? li_get(*resp, "elements") : nullptr;
        if (!elements || !elements->is_array() ||
            elements->as_array().empty() ||
            !elements->as_array()[0].is_object()) {
            throw ExtractorError(
                "Unable to extract detailedCourses elements[0]");
        }
        return elements->as_array()[0].deep_copy();
    }

    // Python _get_urn_id: urn:li:lyndaCourse:<course>,<id>.
    static std::optional<std::string> get_urn_id(const Value& video_data) {
        auto urn = li_str(video_data, "urn");
        if (!urn) return std::nullopt;
        std::smatch m;
        static const std::regex re(R"(urn:li:lyndaCourse:\d+,(\d+))");
        if (std::regex_search(*urn, m, re)) return m[1].str();
        return std::nullopt;
    }

    // Python _get_video_id.
    static std::string get_video_id(const Value& video_data,
                                    const std::string& course_slug,
                                    const std::string& video_slug) {
        if (auto urn_id = get_urn_id(video_data)) return *urn_id;
        return course_slug + "/" + video_slug;
    }
};

// ---- LinkedInIE ----
class LinkedInIE : public InfoExtractor {
public:
    std::string ie_key() const override { return "LinkedIn"; }
    std::string valid_url() const override {
        // Upstream list of two patterns combined; feed branch is
        // id2 (see header: duplicated named group limitation).
        return R"RE(https?://(?:www\.)?linkedin\.com/(?:posts/[^/?#]+-(?P<id>\d+)-\w{4}/?(?:[?#]|$)|feed/update/urn:li:activity:(?P<id2>\d+)))RE";
    }

    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        auto [named, groups] = match_valid_url(url);
        std::string video_id;
        if (auto it = named.find("id"); it != named.end())
            video_id = it->second;
        else if (auto it = named.find("id2"); it != named.end())
            video_id = it->second;
        else
            throw UnsupportedError(url);

        auto webpage = ctx.webpage(url, video_id);
        if (!webpage)
            throw ExtractorError("Unable to download webpage", false, "",
                                 video_id);

        // Python: extract_attributes(_search_regex(r'(<video[^>]+>)',
        // webpage, 'video')) -- fatal when absent.
        auto video_tag = search_regex({R"((<video[^>]+>))"}, *webpage,
                                      "video", li_opts(ctx, true));
        if (!video_tag || !video_tag->is_string())
            throw ExtractorError("Unable to extract video", false, "",
                                 video_id);
        Value video_attrs = extract_attributes(video_tag->as_string());

        // Python: _parse_json(video_attrs['data-sources'], video_id);
        // KeyError on a missing attribute becomes ExtractorError.
        auto data_sources = li_str(video_attrs, "data-sources");
        if (!data_sources)
            throw ExtractorError("Unable to extract data-sources",
                                 false, "", video_id);
        auto sources = parse_json_ie(*data_sources, video_id);
        Value formats = Value::array({});
        if (sources && sources->is_array()) {
            for (const Value& source : sources->as_array()) {
                // Python would TypeError on a non-dict source; skip.
                if (!source.is_object()) continue;
                Value fmt = Value::object({});
                li_set_str(fmt, "url", li_str(source, "src"));
                li_set_str(fmt, "ext",
                           mimetype2ext(li_str(source, "type")));
                // float_or_none(source.get('data-bitrate'), scale=1000)
                li_set_num(fmt, "tbr",
                           li_float_or_none(source, "data-bitrate", 1000));
                formats.as_array().push_back(fmt);
            }
        }

        Value subtitles = Value::object({});
        if (auto captions = li_str(video_attrs, "data-captions-url")) {
            if (auto ok = url_or_none(*captions)) {
                subtitles.set(
                    "en",
                    Value::array({Value::object(
                        {{"url", Value(*ok)}, {"ext", Value("vtt")}})}));
            }
        }

        Value out = Value::object({});
        out.set("id", Value(video_id));
        out.set("formats", formats);
        // _og_search_title(default=None) or _html_extract_title.
        SearchOpts og_opts;
        og_opts.warn = ctx.warn;
        auto title = og_search_title(*webpage, og_opts);
        if (!title) title = html_extract_title(*webpage, "title", og_opts);
        li_set_str(out, "title", title);
        if (auto reactions = li_rx(ctx, R"RE(\bdata-num-reactions="(\d+)")RE",
                                   *webpage, "reactions")) {
            li_set_ll(out, "like_count",
                      int_or_none(Value(*reactions)));
        }
        // traverse_obj(_yield_json_ld(...), (SocialMediaPosting
        // filter, 'author', 'name', {str}), get_all=False): first
        // posting whose author.name is a string.
        for (const Value& e : li_yield_json_ld(*webpage, video_id)) {
            if (li_str(e, "@type") !=
                std::optional<std::string>("SocialMediaPosting"))
                continue;
            const Value* author = li_get(e, "author");
            if (!author) continue;
            if (auto name = li_str(*author, "name")) {
                out.set("uploader", Value(*name));
                break;
            }
        }
        li_set_str(out, "thumbnail",
                   og_search_thumbnail(*webpage, og_opts));
        li_set_str(out, "description",
                   og_search_description(*webpage, og_opts));
        out.set("subtitles", subtitles);
        return out;
    }
};

// ---- LinkedInLearningIE ----
class LinkedInLearningIE : public InfoExtractor {
public:
    std::string ie_key() const override { return "LinkedInLearning"; }
    std::string valid_url() const override {
        return R"RE(https?://(?:www\.)?linkedin\.com/learning/(?P<course_slug>[^/]+)/(?P<id>[^/?#]+))RE";
    }

    // Python json2srt.
    static std::string json2srt(const Value& transcript_lines,
                                std::optional<long long> duration) {
        std::string srt_data;
        const auto& lines = transcript_lines.as_array();
        for (size_t i = 0; i < lines.size(); ++i) {
            // Python: line_dict['transcriptStartAt'] / ['caption']
            // KeyError on malformed lines; skipped here (deviation).
            auto start_ms = li_float_or_none(lines[i], "transcriptStartAt");
            auto caption = li_str(lines[i], "caption");
            if (!start_ms || !caption) continue;
            double start_time = *start_ms / 1000;
            double end_time;
            std::optional<double> next_ms;
            if (i + 1 < lines.size())
                next_ms =
                    li_float_or_none(lines[i + 1], "transcriptStartAt");
            if (next_ms)
                end_time = *next_ms / 1000;
            else if (duration)
                end_time = static_cast<double>(*duration);
            else
                end_time = start_time + 1;
            srt_data += std::to_string(i + 1) + "\n" +
                        srt_subtitles_timecode(start_time) + " --> " +
                        srt_subtitles_timecode(end_time) + "\n" +
                        *caption + "\n\n";
        }
        return srt_data;
    }

    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        auto [named, groups] = match_valid_url(url);
        // Python: course_slug, video_slug = .groups() (id == video).
        const std::string course_slug = named.at("course_slug");
        const std::string video_slug = named.at("id");

        Value formats = Value::array({});
        Value video_data = Value::object({});
        Value video_url_data = Value::object({});
        // Bug-compatible: video_data / video_url_data after the loop
        // are the LAST (720p) response's, and title/audio/streaming/
        // transcript/thumbnail/timestamp/duration all come from it.
        for (auto [width, height] :
             {std::pair<int, int>{640, 360}, {960, 540}, {1280, 720}}) {
            Value element = LinkedInLearningBase::call_api(
                ctx, course_slug, "selectedVideo", video_slug, height);
            const Value* selected = li_get(element, "selectedVideo");
            if (!selected || !selected->is_object())
                throw ExtractorError(
                    "Unable to extract selectedVideo", false, "",
                    video_slug);
            video_data = selected->deep_copy();
            const Value* url_data = li_get(video_data, "url");
            video_url_data = (url_data && url_data->is_object())
                                 ? url_data->deep_copy()
                                 : Value::object({});
            if (auto progressive =
                    li_str(video_url_data, "progressiveUrl")) {
                formats.as_array().push_back(Value::object({
                    {"format_id",
                     Value("progressive-" + std::to_string(height) + "p")},
                    {"url", Value(*progressive)},
                    {"ext", Value("mp4")},
                    {"height", Value(height)},
                    {"width", Value(width)},
                    {"source_preference", Value(1)},
                }));
            }
        }

        // Python: title = video_data['title'] (KeyError -> error).
        auto title = li_str(video_data, "title");
        if (!title)
            throw ExtractorError("Unable to extract title", false, "",
                                 video_slug);

        if (const Value* audio = li_path(video_data, {"audio"})) {
            if (auto audio_url = li_str(*audio, "progressiveUrl")) {
                formats.as_array().push_back(Value::object({
                    {"abr", Value(64)},
                    {"ext", Value("m4a")},
                    {"format_id", Value("audio")},
                    {"url", Value(*audio_url)},
                    {"vcodec", Value("none")},
                }));
            }
        }

        if (auto streaming = li_str(video_url_data, "streamingUrl")) {
            // _extract_m3u8_formats(streaming_url, video_slug, 'mp4',
            // 'm3u8_native', m3u8_id='hls', fatal=False)
            M3u8Opts opts;
            opts.ext = "mp4";
            opts.entry_protocol = "m3u8_native";
            opts.m3u8_id = "hls";
            opts.fatal = false;
            for (auto& fmt : ctx.m3u8_formats(*streaming, video_slug,
                                              opts))
                formats.as_array().push_back(fmt);
        }

        Value subtitles = Value::object({});
        auto duration = li_int_or_none(video_data, "durationInSeconds");
        // try_get(video_data, lambda x: x['transcript']['lines'],
        // expected_type=list)
        const Value* lines = li_path(video_data, {"transcript", "lines"});
        if (lines && lines->is_array() && !lines->as_array().empty()) {
            subtitles.set(
                "en",
                Value::array({Value::object(
                    {{"ext", Value("srt")},
                     {"data", Value(json2srt(*lines, duration))}})}));
        }

        Value out = Value::object({});
        out.set("id", Value(LinkedInLearningBase::get_video_id(
                          video_data, course_slug, video_slug)));
        out.set("title", Value(*title));
        out.set("formats", formats);
        li_set_str(out, "thumbnail",
                   li_str(video_data, "defaultThumbnail"));
        // float_or_none(video_data.get('publishedOn'), 1000)
        li_set_num(out, "timestamp",
                   li_float_or_none(video_data, "publishedOn", 1000));
        li_set_ll(out, "duration", duration);
        out.set("subtitles", subtitles);
        // Kept as-is upstream (see linkedin.py comment).
        out.set("_format_sort_fields",
                Value::array({Value("res"),
                              Value("source_preference")}));
        return out;
    }
};

// ---- LinkedInLearningCourseIE ----
class LinkedInLearningCourseIE : public InfoExtractor {
public:
    std::string ie_key() const override {
        return "LinkedInLearningCourse";
    }
    std::string valid_url() const override {
        return R"RE(https?://(?:www\.)?linkedin\.com/learning/(?P<id>[^/?#]+))RE";
    }
    // Python suitable() excludes LinkedInLearningIE URLs; not
    // virtual here -- registration order handles it (see header).

    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        auto course_slug = match_id(url);
        if (!course_slug) throw UnsupportedError(url);
        Value course_data = LinkedInLearningBase::call_api(
            ctx, *course_slug, "chapters,description,title");

        Value entries = Value::array({});
        const Value* chapters = li_get(course_data, "chapters");
        if (chapters && chapters->is_array()) {
            int chapter_number = 0;
            for (const Value& chapter : chapters->as_array()) {
                ++chapter_number;
                if (!chapter.is_object()) continue;
                auto chapter_title = li_str(chapter, "title");
                auto chapter_id =
                    LinkedInLearningBase::get_urn_id(chapter);
                const Value* videos = li_get(chapter, "videos");
                if (!videos || !videos->is_array()) continue;
                for (const Value& video : videos->as_array()) {
                    if (!video.is_object()) continue;
                    auto video_slug = li_str(video, "slug");
                    if (!video_slug || video_slug->empty()) continue;
                    Value extra = Value::object({});
                    li_set_str(extra, "chapter", chapter_title);
                    extra.set("chapter_number", Value(chapter_number));
                    li_set_str(extra, "chapter_id", chapter_id);
                    entries.as_array().push_back(url_result(
                        "https://www.linkedin.com/learning/" +
                            *course_slug + "/" + *video_slug,
                        "LinkedInLearning",
                        LinkedInLearningBase::get_video_id(
                            video, *course_slug, *video_slug),
                        li_str(video, "title"),
                        /*url_transparent=*/true, extra));
                }
            }
        }
        return playlist_result(entries, course_slug,
                               li_str(course_data, "title"),
                               li_str(course_data, "description"));
    }
};

// ---- LinkedInEventsIE ----
class LinkedInEventsIE : public InfoExtractor {
public:
    std::string ie_key() const override { return "LinkedInEvents"; }
    std::string valid_url() const override {
        return R"RE(https?://(?:www\.)?linkedin\.com/events/(?P<id>[\w-]+))RE";
    }

    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        // Python _real_initialize: li_at cookie required. Skipped:
        // no cookie jar (see header deviation).
        auto event_id = match_id(url);
        if (!event_id) throw UnsupportedError(url);
        auto webpage = ctx.webpage(url, event_id);
        if (!webpage)
            throw ExtractorError("Unable to download webpage", false, "",
                                 event_id);

        // traverse_obj(webpage, ({find_elements(tag='code',
        // attr='style', value='display: none')}, ..., {json.loads},
        // 'included', ...)): flatten every included[] across all
        // hidden code blocks; unparseable blocks dropped (try_call).
        std::vector<Value> base_data;
        for (const std::string& block : get_elements_by_attribute(
                 "style", "display: none", *webpage, "code")) {
            auto parsed = parse_json_ie(block, event_id, nullptr, false);
            if (!parsed) continue;
            const Value* included = li_get(*parsed, "included");
            if (!included || !included->is_array()) continue;
            for (const Value& item : included->as_array())
                base_data.push_back(item);
        }
        auto first_of_type = [&](const char* type) -> const Value* {
            for (const Value& item : base_data) {
                if (item.is_object() &&
                    li_str(item, "$type") ==
                        std::optional<std::string>(type))
                    return &item;
            }
            return nullptr;
        };

        const Value* meta_ptr = first_of_type(
            "com.linkedin.voyager.dash.events.ProfessionalEvent");
        Value meta_data = meta_ptr ? meta_ptr->deep_copy()
                                   : Value::object({});

        std::optional<std::string> live_status;
        if (auto state = li_str(meta_data, "lifecycleState")) {
            if (*state == "PAST") live_status = "was_live";
            else if (*state == "ONGOING") live_status = "is_live";
            else if (*state == "FUTURE") live_status = "is_upcoming";
        }

        Value player_data = Value::object({});
        if (live_status &&
            *live_status == "is_upcoming") {
            // raise_no_formats(message, expected=True, video_id=...)
            std::string message;
            if (auto event_time = li_str(meta_data, "displayEventTime"))
                message =
                    "This live event is scheduled for " + *event_time;
            else
                message = "This live event has not yet started";
            throw ExtractorError(message, true, "", event_id);
        }
        // require('video player data') when absent, as upstream.
        const Value* player_ptr =
            first_of_type("com.linkedin.videocontent.VideoPlayMetadata");
        if (!player_ptr)
            throw ExtractorError(
                "Unable to extract video player data", false, "",
                event_id);
        player_data = player_ptr->deep_copy();

        Value formats = Value::array({});
        Value subtitles = Value::object({});
        // progressiveStreams -> streamingLocations[].url, with the
        // stream's width/height/tbr/filesize/ext on each format.
        if (const Value* streams =
                li_get(player_data, "progressiveStreams")) {
            if (streams->is_array()) {
                for (const Value& stream : streams->as_array()) {
                    if (!stream.is_object()) continue;
                    const Value* locations =
                        li_get(stream, "streamingLocations");
                    if (!locations || !locations->is_array()) continue;
                    for (const Value& loc : locations->as_array()) {
                        if (!loc.is_object()) continue;
                        auto fmt_url = li_str(loc, "url");
                        if (!fmt_url || !url_or_none(*fmt_url)) continue;
                        Value fmt = Value::object({});
                        fmt.set("url", Value(*fmt_url));
                        li_set_ll(fmt, "width",
                                  li_int_or_none(stream, "width"));
                        li_set_ll(fmt, "height",
                                  li_int_or_none(stream, "height"));
                        // int_or_none(bitRate, scale=1000)
                        li_set_ll(fmt, "tbr",
                                  li_int_or_none(stream, "bitRate", 1000));
                        li_set_ll(fmt, "filesize",
                                  li_int_or_none(stream, "size"));
                        li_set_str(fmt, "ext",
                                   mimetype2ext(li_str(stream,
                                                       "mediaType")));
                        formats.as_array().push_back(fmt);
                    }
                }
            }
        }
        // adaptiveStreams[protocol == HLS].masterPlaylists[].url
        if (const Value* adaptive =
                li_get(player_data, "adaptiveStreams")) {
            if (adaptive->is_array()) {
                for (const Value& stream : adaptive->as_array()) {
                    if (!stream.is_object() ||
                        li_str(stream, "protocol") !=
                            std::optional<std::string>("HLS"))
                        continue;
                    const Value* playlists =
                        li_get(stream, "masterPlaylists");
                    if (!playlists || !playlists->is_array()) continue;
                    for (const Value& playlist : playlists->as_array()) {
                        if (!playlist.is_object()) continue;
                        auto m3u8_url = li_str(playlist, "url");
                        if (!m3u8_url || !url_or_none(*m3u8_url))
                            continue;
                        M3u8Opts opts;
                        opts.ext = "mp4";
                        opts.m3u8_id = "hls";
                        opts.fatal = false;
                        auto [fmts, subs] =
                            ctx.m3u8_formats_and_subtitles(
                                *m3u8_url, event_id, opts);
                        for (auto& fmt : fmts)
                            formats.as_array().push_back(fmt);
                        subtitles =
                            merge_subtitles({subs}, subtitles);
                    }
                }
            }
        }

        Value out = Value::object({});
        out.set("id", Value(*event_id));
        out.set("formats", formats);
        out.set("subtitles", subtitles);
        li_set_str(out, "live_status", live_status);
        li_set_str(out, "title", li_str(meta_data, "name"));
        if (const Value* desc = li_get(meta_data, "description"))
            li_set_str(out, "description", li_str(*desc, "text"));
        // int_or_none(createdAt, scale=1000)
        li_set_ll(out, "timestamp",
                  li_int_or_none(meta_data, "createdAt", 1000));
        // timeRange.start (is_upcoming) is overwritten by
        // liveStreamCreatedAt when present, matching Python's
        // dict-unpacking order.
        std::optional<long long> release_timestamp;
        if (const Value* range = li_get(meta_data, "timeRange"))
            release_timestamp = li_int_or_none(*range, "start", 1000);
        li_set_ll(out, "duration",
                  li_int_or_none(player_data, "duration", 1000));
        if (auto live_created =
                li_int_or_none(player_data, "liveStreamCreatedAt", 1000))
            release_timestamp = live_created;
        li_set_ll(out, "release_timestamp", release_timestamp);
        return out;
    }
};

}  // namespace

// Registration order is load-bearing (see header): LinkedInLearning
// before LinkedInLearningCourse, or the course pattern swallows
// learning video URLs. Upstream file order otherwise.
void register_linkedin_extractors(
    std::vector<std::shared_ptr<InfoExtractor>>& out) {
    out.push_back(std::make_shared<LinkedInIE>());
    out.push_back(std::make_shared<LinkedInLearningIE>());
    out.push_back(std::make_shared<LinkedInLearningCourseIE>());
    out.push_back(std::make_shared<LinkedInEventsIE>());
}


// ===== mxplayer =====
// Site extractors, name-based batch1 (draft portion): Mxplayer
// (mxplayer.py, 4 registered classes + MxplayerBaseIE upstream).
// See extractor_base.hpp / group42 drafts for the conventions.
// Deviations from Python are noted inline and in the header block
// below. No hardcoded secrets and no login/auth exist upstream in
// mxplayer.py; no placeholders are needed. DRM is noted, not
// bypassed: stream.drmProtect routes to report_drm() exactly as
// upstream (see below); no keys/license handling is added. The
// api.mxplayer.in / seo.mxplayer.in hosts are public API hosts sent
// by every web client, kept as upstream.
//
// Coordinator: this draft is a self-contained translation unit.
// Merge by moving the anonymous-namespace contents into the batch1
// extractors file inside `namespace ytdlp { namespace { ... } }`
// and calling register_mxplayer_extractors() from the batch
// registration. It includes only public helper headers; no
// core/shared files were edited for this draft. No Mxplayer
// extractor exists elsewhere in the tree (checked
// extractors_group*.cpp), so there is no cross-batch ordering
// constraint beyond the relative order below.
//
// Classes (4 registered; MxplayerBaseIE is a plain struct, not
// registered, following the group32/34/36/38/40/42 base-struct
// precedent; concrete classes inherit InfoExtractor + the base
// struct). ie_key() is the class name without 'IE', NOT IE_NAME
// ('mxplayer', 'mxplayer:season', 'mxplayer:show',
// 'mxplayer:redirect'); url_result ie= arguments use the ie_key
// form to match ('Mxplayer', 'MxplayerSeason', 'MxplayerShow',
// 'MxplayerRedirect'), as in the facebook/idagio drafts:
//   MxplayerSeason    (IE_NAME 'mxplayer:season')
//   Mxplayer          (IE_NAME 'mxplayer')
//   MxplayerShow      (IE_NAME 'mxplayer:show')
//   MxplayerRedirect  (IE_NAME 'mxplayer:redirect', IE_DESC False)
//
// Registration order IS load-bearing (Season before Mxplayer):
// upstream MxplayerIE._VALID_URL is a (?x) verbose pattern whose
// show alternative carries a (?!seasons/) negative lookahead,
//   show/[\w-]+/(?!seasons/)[\w-]+
// PyRegex has no lookahead (group16/25 precedent), so the guard is
// dropped here (and (?x) flattened). Without it, Mxplayer's
// pattern also matches season URLs
// (/show/<show>/seasons/season-4-<id32> parses as
// show/<show>/seasons/<display_id>-<id>), so MxplayerSeason must
// be registered first or it would never dispatch. With Season
// first, dispatch matches upstream on every shape checked in the
// oracle (including /show/<show>/seasons/<x>-<id32>, which
// upstream also routes to Season). The other pairs are disjoint
// with or without the lookahead: Show is a single segment after
// show/ (Mxplayer/Season need more), Redirect lives under
// detail/. Upstream file order is Mxplayer, Season, Show,
// Redirect and _extractors.py lists Mxplayer, Redirect, Season,
// Show; both are safe upstream only because of the lookahead.
// Do not "restore" either order here. The oracle proves the
// steal under Mxplayer-first and equivalence under Season-first.
//
// Other deviations (also noted inline at each extractor):
//  - Geo: _extract_mxs raises GeoRestrictedError(sub-message
//    text, countries=['IN']) before looking for window.__mxs__,
//    as upstream. raise_geo_restricted is called upstream without
//    metadata_available, so ignore_no_formats_error /
//    wait_for_video do NOT soften it; neither do they here.
//    _GEO_BYPASS=False / _GEO_COUNTRIES=['IN'] have no other
//    fetcher counterpart (no geo-verification headers are sent).
//  - DRM: stream.drmProtect must be the JSON bool true to count
//    ({bool} is a type filter upstream; 'yes'/1 do not fire).
//    report_drm() is raise_no_formats('This video is DRM
//    protected', expected=True): it throws ExtractorError unless
//    ignore_no_formats_error / wait_for_video params are truthy,
//    in which case it warns via ctx.warn and extraction continues
//    into the manifest loop, exactly as upstream. Warning text is
//    the bare message; upstream's '[mxplayer] <id>: '
//    report_warning prefix is not added (extractor_common
//    convention). Same for 'Unsupported stream type: <ext>'.
//  - Season entries are eager: upstream _entries() is a lazy
//    generator paginating on consumption; here all pages are
//    fetched up front (accepted group convention), so a failed
//    page aborts the whole playlist instead of yielding the
//    preceding entries first. Safety caps upstream lacks:
//    kMxMaxPages (1000) / kMxMaxEntries (10000), truncating with
//    a ctx.warn warning. The break rules are upstream's verbatim:
//    fewer than _PAGE_SIZE (10) surviving shareUrls stops even
//    when 'next' is present; otherwise a missing/empty/unparseable
//    'next' (parse_qs -> {}) stops.
//  - Season 'next' query forwarding: upstream passes the whole
//    parse_qs {key: [values]} dict to _download_json (doseq).
//    The injected fetcher query map is single-valued, so the
//    first value of each key wins (group38 rutube precedent);
//    blank values are dropped by parse_qs in both. A '#' inside
//    'next' would start a fragment for the C++ parse_qs (it takes
//    a URL, so '?' is prepended) where Python's parse_qs keeps it
//    in the value.
//  - A missing season api URL (no tabs[].api survives urljoin)
//    throws ExtractorError here; upstream would call
//    _download_json(None, ...) and fail in the downloader.
//  - Null-valued keys Python would emit are dropped, but this
//    extractor is traverse_obj-driven, so almost nothing changes:
//    the metadata/container/contributors dict traverses already
//    drop None results upstream (empty genres/tags/thumbnails/
//    cast/creators lists and empty-string title/description/
//    season/series are absent upstream too, via the trailing
//    filter / empty-traverse rules; pinned in tests). Always-
//    present upstream keys stay: id, display_id, formats and
//    subtitles (even when empty), playlist id/entries. Playlist
//    title follows playlist_result: falsy ('' from join_nonempty
//    when both season titles are missing, or a filtered-out show
//    title) is omitted, as upstream.
//  - Non-string scalars where Python would str() them
//    (thumbnail id via {str_or_none}, show season ids) are
//    stringified by the shared str_or_none; a dict/list there
//    drops the value here where upstream would keep its repr.
//  - determine_ext is case-sensitive upstream: a '.M3U8' manifest
//    is 'Unsupported stream type: M3U8', kept verbatim.
//  - Manifest fetch/parse failures are non-fatal (fatal=False
//    upstream for both m3u8 and mpd): a failed manifest simply
//    contributes no formats/subtitles and the loop continues.
//
// Standalone check used while drafting:
//   g++ -std=c++17 -DMX_BATCH1_STANDALONE_MAIN -I<tree>/src
//     -I<tree>/tests batch1_draft_mxplayer.cpp
//     batch1_draft_mxplayer_test.cpp
//     -L<tree>/build -lytdlp_cpp -lcrypto -o /tmp/test_mxplayer
#include "extractor_base.hpp"
#include "extractor_common.hpp"
#include "extractor_manifests.hpp"
#include "extractor_net.hpp"
#include "traversal.hpp"
#include "utils_date.hpp"
#include "utils_errors.hpp"
#include "utils_html.hpp"
#include "utils_misc.hpp"
#include "utils_parse.hpp"
#include "utils_url.hpp"
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>



namespace {

// Eager-pagination safety caps (see header). _PAGE_SIZE is
// upstream's; the caps are not.
const size_t kMxPageSize = 10;
const size_t kMxMaxPages = 1000;
const size_t kMxMaxEntries = 10000;
// Python: MxplayerBaseIE._BASE_URL
const char* kMxBaseUrl = "https://www.mxplayer.in";

// ---- small Value helpers (mx_-prefixed) ----

const Value* mx_get(const Value& v, const std::string& key) {
    if (!v.is_object()) return nullptr;
    return v.find(key);
}
// Named group of _VALID_URL, nullopt when absent/unmatched/empty.
std::optional<std::string> mx_group(
    const std::map<std::string, std::string>& groups, const char* key) {
    auto it = groups.find(key);
    if (it == groups.end() || it->second.empty()) return std::nullopt;
    return it->second;
}
bool mx_param_truthy(ExtractContext& ctx, const std::string& key) {
    const Value* f = ctx.params.find(key);
    return f && f->truthy();
}
// Merge a traverse_obj dict result into out (Python: {**out, **d}).
// The dict traverse already drops None results; a non-object
// result (missing container) merges nothing, as upstream's
// traverse returns {} there.
void mx_merge(Value& out, const Value& src) {
    if (!src.is_object()) return;
    for (const auto& kv : src.as_object())
        out.set(kv.first, kv.second.deep_copy());
}

// ---- traverse transforms mirroring the Python {func} sets ----
// Each returns nullopt where the Python function returns None or
// raises (traverse_obj swallows transform exceptions upstream).

TravKey mx_clean_html_key() {
    return TravKey::transform(
        [](const Value& v) -> std::optional<Value> {
            if (!v.is_string()) return std::nullopt;
            auto s = clean_html(v.as_string());
            if (!s) return std::nullopt;
            return Value(*s);
        });
}
TravKey mx_int_or_none_key() {
    return TravKey::transform(
        [](const Value& v) -> std::optional<Value> {
            auto n = int_or_none(v);
            if (!n) return std::nullopt;
            return Value(*n);
        });
}
TravKey mx_str_or_none_key() {
    return TravKey::transform(
        [](const Value& v) -> std::optional<Value> {
            auto s = str_or_none(v);
            if (!s) return std::nullopt;
            return Value(*s);
        });
}
TravKey mx_url_or_none_key() {
    return TravKey::transform(
        [](const Value& v) -> std::optional<Value> {
            if (!v.is_string()) return std::nullopt;
            auto u = url_or_none(v.as_string());
            if (!u) return std::nullopt;
            return Value(*u);
        });
}
// {urljoin(base)}: base may be None upstream (missing config);
// an absolute path still survives, a relative one drops.
TravKey mx_urljoin_key(std::optional<std::string> base) {
    return TravKey::transform(
        [base](const Value& v) -> std::optional<Value> {
            if (!v.is_string()) return std::nullopt;
            auto u = urljoin_opt(base, v.as_string());
            if (!u) return std::nullopt;
            return Value(*u);
        });
}
TravKey mx_parse_iso8601_key() {
    return TravKey::transform(
        [](const Value& v) -> std::optional<Value> {
            if (!v.is_string()) return std::nullopt;
            auto t = parse_iso8601(v.as_string());
            if (!t) return std::nullopt;
            return Value(*t);
        });
}
// {lambda x: f'{x.rstrip("/")}/'} after {url_or_none}.
TravKey mx_base_slash_key() {
    return TravKey::transform(
        [](const Value& v) -> std::optional<Value> {
            if (!v.is_string()) return std::nullopt;
            std::string s = v.as_string();
            while (!s.empty() && s.back() == '/') s.pop_back();
            return Value(s + "/");
        });
}
// {orderedSet}
TravKey mx_ordered_set_key() {
    return TravKey::transform(
        [](const Value& v) -> std::optional<Value> {
            if (!v.is_array()) return std::nullopt;
            return Value(ordered_set_values(v.as_array()));
        });
}
// traverse_obj(obj, path) as an optional string (None -> nullopt).
std::optional<std::string> mx_traverse_str(const Value& obj,
                                           const TravPath& path) {
    Value got = traverse_obj(obj, path);
    if (!got.is_string()) return std::nullopt;
    return got.as_string();
}
// traverse_obj(obj, path) as a string list (non-array -> empty;
// the shareUrl / season-id traverses return [] upstream when the
// container is missing, and only strings survive their transforms).
std::vector<std::string> mx_traverse_str_list(const Value& obj,
                                              const TravPath& path) {
    std::vector<std::string> out;
    Value got = traverse_obj(obj, path);
    if (!got.is_array()) return out;
    for (const auto& item : got.as_array())
        if (item.is_string()) out.push_back(item.as_string());
    return out;
}

// ---- MxplayerBaseIE (plain struct, not registered) ----
struct MxplayerBase {
    // Python _extract_mxs: download webpage, geo-check the
    // sub-message element, then _search_json(window.__mxs__).
    static Value extract_mxs(ExtractContext& ctx,
                             const std::string& url,
                             const std::string& item_id) {
        auto webpage = ctx.webpage(url, item_id);
        if (!webpage)
            throw ExtractorError("Unable to download webpage", false,
                                 "", item_id);
        // traverse_obj(webpage, ({find_element(cls='sub-message')},
        // {clean_html}, filter)); a truthy message is the geo
        // error text. Checked before __mxs__, as upstream, and
        // not softened by params (see header).
        Value error_msg = traverse_obj(
            Value(*webpage),
            TravPath{TravKey::transform(find_element(
                         std::nullopt, std::nullopt,
                         std::string("sub-message"), std::nullopt,
                         std::nullopt)),
                     mx_clean_html_key(), TravKey::filter_key()});
        if (error_msg.is_string() && !error_msg.as_string().empty())
            throw GeoRestrictedError(error_msg.as_string(), {"IN"});
        return search_json(R"(window\.__mxs__\s*=)", *webpage, "mxs",
                           item_id, "", R"({(?s:.+)})", true,
                           std::nullopt, nullptr, ctx.warn);
    }

    // Python report_drm(video_id) -> raise_no_formats(...,
    // expected=True). Softened to a warning by
    // ignore_no_formats_error / wait_for_video, as upstream.
    static void report_drm(ExtractContext& ctx,
                           const std::string& video_id) {
        const std::string msg = "This video is DRM protected";
        if (mx_param_truthy(ctx, "ignore_no_formats_error") ||
            mx_param_truthy(ctx, "wait_for_video")) {
            if (ctx.warn) ctx.warn(msg);
            return;
        }
        throw ExtractorError(msg, true, "", video_id);
    }

    // traverse_obj(mxs, ('entities', item_id, {dict})); a missing
    // or non-dict entity is a null Value, which every downstream
    // traverse treats as empty, as upstream's None.
    static Value entities(const Value& mxs,
                          const std::string& item_id) {
        return traverse_obj(mxs, TravPath{TravKey::str_key("entities"),
                                          TravKey::str_key(item_id),
                                          TravKey::types({"dict"})});
    }
};

// ---- MxplayerSeasonIE ----
// Registered FIRST (load-bearing, see header): without the
// dropped (?!seasons/) lookahead, Mxplayer would steal these
// URLs. Deviation: entries eager + capped, first-value query
// forwarding, missing api URL throws (see header).
class MxplayerSeasonIE : public InfoExtractor, public MxplayerBase {
public:
    std::string ie_key() const override { return "MxplayerSeason"; }
    std::string valid_url() const override {
        return R"RE(https?://(?:www\.)?mxplayer\.in/show/[\w-]+/seasons/[\w-]+-(?P<id>[0-9a-f]{32})(?:[/?#]|$))RE";
    }
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        std::string season_id = match_id(url).value_or("");
        Value mxs = extract_mxs(ctx, url, season_id);
        Value ent = entities(mxs, season_id);
        auto series_title = mx_traverse_str(
            ent, {TravKey::str_key("container"),
                  TravKey::str_key("title"), mx_clean_html_key()});
        auto season_title = mx_traverse_str(
            ent, {TravKey::str_key("title"), mx_clean_html_key()});
        std::string title = join_nonempty(
            {series_title, season_title}, " - ");

        // traverse_obj(entities, ('tabs', ..., 'api',
        // {urljoin('https://api.mxplayer.in/v1/web/')}, any)):
        // first surviving api wins.
        auto api_url = mx_traverse_str(
            ent, {TravKey::str_key("tabs"), TravKey::ellipsis(),
                  TravKey::str_key("api"),
                  mx_urljoin_key(
                      std::string("https://api.mxplayer.in/v1/web/")),
                  TravKey::any_key()});
        if (!api_url)
            throw ExtractorError("Unable to extract api url", false,
                                 "", season_id);

        Value::Array entries;
        std::map<std::string, std::string> query;
        for (size_t page = 1;; ++page) {
            if (page > kMxMaxPages ||
                entries.size() >= kMxMaxEntries) {
                if (ctx.warn)
                    ctx.warn("MxplayerSeason: truncating entries "
                             "(safety cap)");
                break;
            }
            auto season_data = ctx.json(
                *api_url, season_id, true,
                "Downloading Page " + std::to_string(page), query);
            if (!season_data)
                throw ExtractorError("Unable to download JSON",
                                     false, "", season_id);
            // traverse_obj(season_data, ('items', ..., 'shareUrl',
            // {urljoin(f'{_BASE_URL}/')})); invalid shareUrls
            // drop before the page-size comparison, as upstream.
            std::vector<std::string> share_urls =
                mx_traverse_str_list(
                    *season_data,
                    {TravKey::str_key("items"), TravKey::ellipsis(),
                     TravKey::str_key("shareUrl"),
                     mx_urljoin_key(std::string(kMxBaseUrl) + "/")});
            for (const auto& share_url : share_urls) {
                if (entries.size() >= kMxMaxEntries) break;
                entries.push_back(
                    url_result(share_url,
                               std::string("MxplayerRedirect")));
            }
            if (share_urls.size() < kMxPageSize) break;
            // query = traverse_obj(season_data, ('next',
            // {parse_qs})); if not query: break. parse_qs drops
            // blank values; first value per key wins (see header).
            auto next = mx_traverse_str(
                *season_data, {TravKey::str_key("next")});
            query.clear();
            if (next) {
                for (const auto& kv : parse_qs("?" + *next).items)
                    if (!kv.second.empty())
                        query[kv.first] = kv.second[0];
            }
            if (query.empty()) break;
        }

        // playlist_result drops a falsy title upstream.
        return playlist_result(
            Value(std::move(entries)), season_id,
            title.empty() ? std::nullopt
                          : std::optional<std::string>(title));
    }
};

// ---- MxplayerIE ----
// Deviation: (?x) flattened and (?!seasons/) dropped (see header;
// Season registered first compensates). DRM noted via
// report_drm, never bypassed. No ext/episode keys upstream (the
// mp4 / 'Episode N' in upstream tests are derived downstream
// from formats / episode_number).
class MxplayerIE : public InfoExtractor, public MxplayerBase {
public:
    std::string ie_key() const override { return "Mxplayer"; }
    std::string valid_url() const override {
        // Upstream (?x) with (?!seasons/) before the second
        // show segment; lookahead dropped, see header.
        return R"RE(https?://(?:www\.)?mxplayer\.in/(?:movie|shorts|show/[\w-]+/[\w-]+)/(?P<display_id>[\w-]+)-(?P<id>[0-9a-f]{32})(?:[/?#]|$))RE";
    }
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        auto [groups, positional] = match_valid_url(url);
        (void)positional;
        std::string display_id =
            mx_group(groups, "display_id").value_or("");
        std::string video_id = mx_group(groups, "id").value_or("");
        Value mxs = extract_mxs(ctx, url, video_id);

        Value config = traverse_obj(
            mxs, TravPath{TravKey::str_key("config"),
                          TravKey::types({"dict"})});
        auto cdn_base = mx_traverse_str(
            config, {TravKey::str_key("videoCdnBaseUrl"),
                     mx_url_or_none_key(), mx_base_slash_key()});
        auto img_base = mx_traverse_str(
            config, {TravKey::str_key("imageBaseUrl"),
                     mx_url_or_none_key(), mx_base_slash_key()});

        Value ent = entities(mxs, video_id);
        Value stream = traverse_obj(
            ent, TravPath{TravKey::str_key("stream"),
                          TravKey::types({"dict"})});
        // if traverse_obj(stream, ('drmProtect', {bool})):
        // {bool} is a type filter; only JSON true fires.
        Value drm = traverse_obj(
            stream, TravPath{TravKey::str_key("drmProtect"),
                             TravKey::types({"bool"})});
        if (drm.is_bool() && drm.as_bool())
            report_drm(ctx, video_id);

        // Manifest URLs, upstream traverse verbatim:
        //   (('thirdParty', ..., {url_or_none}),
        //    ((None, 'mxplay'), ('hls', 'dash'), 'high',
        //     {urljoin(cdn_base)}), all, {orderedSet})
        // i.e. thirdParty values first, then stream.hls.high,
        // stream.dash.high, stream.mxplay.hls.high,
        // stream.mxplay.dash.high; deduped in order.
        std::vector<std::string> manifest_urls =
            mx_traverse_str_list(
                stream,
                TravPath{
                    TravKey::branch(
                        {{TravKey::str_key("thirdParty"),
                          TravKey::ellipsis(), mx_url_or_none_key()},
                         {TravKey::branch(
                              {{TravKey::null_key()},
                               {TravKey::str_key("mxplay")}}),
                          TravKey::branch(
                              {{TravKey::str_key("hls")},
                               {TravKey::str_key("dash")}}),
                          TravKey::str_key("high"),
                          mx_urljoin_key(cdn_base)}}),
                    TravKey::all_key(), mx_ordered_set_key()});

        Value::Array formats;
        Value subtitles = Value::object({});
        for (const auto& manifest_url : manifest_urls) {
            std::string ext =
                determine_ext(manifest_url).value_or("");
            std::pair<std::vector<Value>, Value> res;
            if (ext == "m3u8") {
                M3u8Opts opts;
                opts.ext = "mp4";
                opts.m3u8_id = "hls";
                opts.fatal = false;
                res = ctx.m3u8_formats_and_subtitles(manifest_url,
                                                     video_id, opts);
            } else if (ext == "mpd") {
                ManifestOpts opts;
                opts.mpd_id = "dash";
                opts.fatal = false;
                res = ctx.mpd_formats_and_subtitles(manifest_url,
                                                    video_id, opts);
                // Upstream rescales DASH tbr by 1/4.2 when truthy.
                for (auto& fmt : res.first) {
                    const Value* tbr = mx_get(fmt, "tbr");
                    auto t = tbr ? float_or_none(*tbr) : std::nullopt;
                    if (t && *t != 0) fmt.set("tbr", Value(*t / 4.2));
                }
            } else {
                if (ctx.warn)
                    ctx.warn("Unsupported stream type: " + ext);
                continue;
            }
            for (auto& fmt : res.first)
                formats.push_back(std::move(fmt));
            subtitles = merge_subtitles({res.second}, subtitles);
        }
        Value formats_value(std::move(formats));
        remove_duplicate_formats(formats_value);

        Value out = Value::object({});
        out.set("id", Value(video_id));
        out.set("display_id", Value(display_id));
        out.set("formats", formats_value);
        out.set("subtitles", subtitles);
        // traverse_obj(entities, { ... }) verbatim.
        mx_merge(out, traverse_obj(
                          ent,
                          TravPath{TravKey::dict_key({
                              {Value("title"),
                               {TravKey::str_key("title"),
                                mx_clean_html_key(),
                                TravKey::filter_key()}},
                              {Value("age_limit"),
                               {TravKey::str_key("rating"),
                                mx_int_or_none_key()}},
                              {Value("description"),
                               {TravKey::str_key("description"),
                                mx_clean_html_key(),
                                TravKey::filter_key()}},
                              {Value("duration"),
                               {TravKey::str_key("duration"),
                                mx_int_or_none_key()}},
                              {Value("episode_number"),
                               {TravKey::str_key("sequence"),
                                mx_int_or_none_key()}},
                              {Value("genres"),
                               {TravKey::str_key("genres"),
                                TravKey::ellipsis(),
                                mx_clean_html_key(),
                                TravKey::filter_key(),
                                TravKey::all_key(),
                                TravKey::filter_key()}},
                              {Value("release_timestamp"),
                               {TravKey::str_key("releaseDate"),
                                mx_parse_iso8601_key()}},
                              {Value("tags"),
                               {TravKey::str_key("tags"),
                                TravKey::ellipsis(),
                                TravKey::str_key("name"),
                                mx_clean_html_key(),
                                TravKey::filter_key(),
                                TravKey::all_key(),
                                TravKey::filter_key()}},
                              {Value("thumbnails"),
                               {TravKey::branch(
                                    {{TravKey::str_key("imageInfo")},
                                     {TravKey::str_key(
                                         "titleContentImageInfo")}}),
                                TravKey::ellipsis(),
                                TravKey::dict_key({
                                    {Value("id"),
                                     {TravKey::str_key("type"),
                                      mx_str_or_none_key()}},
                                    {Value("height"),
                                     {TravKey::str_key("height"),
                                      mx_int_or_none_key()}},
                                    {Value("url"),
                                     {TravKey::str_key("url"),
                                      mx_urljoin_key(img_base)}},
                                    {Value("width"),
                                     {TravKey::str_key("width"),
                                      mx_int_or_none_key()}},
                                })}},
                              {Value("timestamp"),
                               {TravKey::str_key("publishTime"),
                                mx_parse_iso8601_key()}},
                              {Value("view_count"),
                               {TravKey::str_key("viewCount"),
                                mx_int_or_none_key()}},
                          })}));
        // traverse_obj(entities, ('container', { ... }))
        mx_merge(out, traverse_obj(
                          ent,
                          TravPath{
                              TravKey::str_key("container"),
                              TravKey::dict_key({
                                  {Value("season"),
                                   {TravKey::str_key("title"),
                                    mx_clean_html_key(),
                                    TravKey::filter_key()}},
                                  {Value("season_number"),
                                   {TravKey::str_key("sequence"),
                                    mx_int_or_none_key()}},
                                  {Value("series"),
                                   {TravKey::str_key("container"),
                                    TravKey::str_key("title"),
                                    mx_clean_html_key(),
                                    TravKey::filter_key()}},
                              })}));
        // traverse_obj(entities, ('contributors', {cast/creators
        // by lambda _, v: v['type'] == ...})); junk contributors
        // are excluded by the filter, as upstream's lambda
        // exceptions are swallowed by traverse_obj.
        auto by_type = [](const char* type) {
            return TravKey::func_key(
                [type](const Value&, const Value& v) {
                    const Value* t = mx_get(v, "type");
                    return t && t->is_string() &&
                           t->as_string() == type;
                });
        };
        auto contributor_path = [&by_type](const char* type) {
            return TravPath{by_type(type), TravKey::str_key("name"),
                            mx_clean_html_key(),
                            TravKey::filter_key(), TravKey::all_key(),
                            TravKey::filter_key()};
        };
        mx_merge(out, traverse_obj(
                          ent,
                          TravPath{
                              TravKey::str_key("contributors"),
                              TravKey::dict_key({
                                  {Value("cast"),
                                   contributor_path("actor")},
                                  {Value("creators"),
                                   contributor_path("director")},
                              })}));
        return out;
    }
};

// ---- MxplayerShowIE ----
// Deviation: none beyond the header (season ids stringified,
// falsy playlist title omitted).
class MxplayerShowIE : public InfoExtractor, public MxplayerBase {
public:
    std::string ie_key() const override { return "MxplayerShow"; }
    std::string valid_url() const override {
        return R"RE(https?://(?:www\.)?mxplayer\.in/show/[\w-]+-(?P<id>[0-9a-f]{32})(?:[/?#]|$))RE";
    }
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        std::string show_id = match_id(url).value_or("");
        Value mxs = extract_mxs(ctx, url, show_id);
        Value ent = entities(mxs, show_id);

        // traverse_obj(entities, ('tabs', ..., 'containers', ...,
        // 'id', {str_or_none})); each id becomes a
        // /detail/season/<id> url_result to MxplayerRedirect.
        Value::Array entries;
        for (const auto& season_id : mx_traverse_str_list(
                 ent, {TravKey::str_key("tabs"),
                       TravKey::ellipsis(),
                       TravKey::str_key("containers"),
                       TravKey::ellipsis(), TravKey::str_key("id"),
                       mx_str_or_none_key()})) {
            if (entries.size() >= kMxMaxEntries) {
                if (ctx.warn)
                    ctx.warn("MxplayerShow: truncating entries "
                             "(safety cap)");
                break;
            }
            entries.push_back(url_result(
                std::string(kMxBaseUrl) + "/detail/season/" +
                    season_id,
                std::string("MxplayerRedirect")));
        }

        auto title = mx_traverse_str(
            ent, {TravKey::str_key("title"), mx_clean_html_key(),
                  TravKey::filter_key()});
        return playlist_result(Value(std::move(entries)), show_id,
                               title);
    }
};

// ---- MxplayerRedirectIE ----
// Deviation: none beyond the header. suitable() is not virtual
// in C++, so the upstream self-check (redirect target matching
// MxplayerRedirect again -> UnsupportedError) uses this class's
// own suitable(), exactly as upstream's self.suitable() does.
// The target ie is chosen by the detail type alone; an external
// or otherwise unsuitable redirect URL is still returned as a
// url_result to that ie, as upstream.
class MxplayerRedirectIE : public InfoExtractor,
                           public MxplayerBase {
public:
    std::string ie_key() const override {
        return "MxplayerRedirect";
    }
    std::string valid_url() const override {
        // _IE_MAP keys joined upstream: episode|movie|season|
        // shorts|tvshow.
        return R"RE(https?://(?:www\.)?mxplayer\.in/detail/(?P<type>episode|movie|season|shorts|tvshow)/(?P<id>[0-9a-f]{32})(?:[/?#]|$))RE";
    }
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        auto [groups, positional] = match_valid_url(url);
        (void)positional;
        std::string type = mx_group(groups, "type").value_or("");
        std::string redirect_id = mx_group(groups, "id").value_or("");
        // _IE_MAP: episode/movie/shorts -> MxplayerIE,
        // season -> MxplayerSeasonIE, tvshow -> MxplayerShowIE.
        std::string ie = "Mxplayer";
        if (type == "season") ie = "MxplayerSeason";
        if (type == "tvshow") ie = "MxplayerShow";

        // query={'url': urlsplit(url).path}: path only, no
        // scheme/host/query/fragment.
        std::string path = url;
        size_t scheme_end = path.find("://");
        if (scheme_end != std::string::npos) {
            size_t slash = path.find('/', scheme_end + 3);
            path = slash == std::string::npos
                       ? ""
                       : path.substr(slash);
        }
        size_t cut = path.find_first_of("?#");
        if (cut != std::string::npos) path = path.substr(0, cut);

        auto detail = ctx.json(
            "https://seo.mxplayer.in/v1/api/seo/get-url-details",
            redirect_id, true, std::nullopt, {{"url", path}});
        if (!detail)
            throw ExtractorError("Unable to download JSON", false,
                                 "", redirect_id);
        // traverse_obj(detail, ('data', 'redirect',
        // {urljoin(f'{_BASE_URL}/')}))
        auto redirect_url = mx_traverse_str(
            *detail, {TravKey::str_key("data"),
                      TravKey::str_key("redirect"),
                      mx_urljoin_key(std::string(kMxBaseUrl) + "/")});
        if (redirect_url) {
            if (suitable(*redirect_url))
                throw UnsupportedError(*redirect_url);
            return url_result(*redirect_url, ie);
        }
        throw ExtractorError("Unable to resolve redirect URL");
    }
};

}  // namespace

// Registration order is LOAD-BEARING: MxplayerSeason before
// Mxplayer (the dropped (?!seasons/) lookahead means Mxplayer's
// pattern matches season URLs; see header). Show/Redirect are
// disjoint from both and from each other; their relative order
// after Mxplayer follows upstream file order.
void register_mxplayer_extractors(
    std::vector<std::shared_ptr<InfoExtractor>>& out) {
    out.push_back(std::make_shared<MxplayerSeasonIE>());
    out.push_back(std::make_shared<MxplayerIE>());
    out.push_back(std::make_shared<MxplayerShowIE>());
    out.push_back(std::make_shared<MxplayerRedirectIE>());
}


// ===== rokfin =====
// Site extractors, name-based batch1 (draft portion): Rokfin
// (rokfin.py). See extractor_base.hpp for the conventions.
// Deviations from Python are noted inline and in the header block
// below. No hardcoded secrets exist upstream in rokfin.py and none
// are transcribed or placeholdered here: the login password comes
// from netrc upstream (not ported, see below) and the search
// credentials are scraped from the site's own JS at runtime exactly
// as upstream does. Nothing here contacts a real site -- all
// fetching goes through the injected ExtractContext::fetch and
// tests serve canned fixtures.
//
// Coordinator: this draft is a self-contained translation unit.
// Merge by moving the anonymous-namespace contents into the batch1
// extractors TU inside `namespace ytdlp { namespace { ... } }` and
// calling register_rokfin_extractors(out) from the batch
// registration; declare register_rokfin_extractors in the batch
// header. It includes only public helper headers; no core/shared
// files were edited for this draft.
//
// Classes (4 registered upstream classes; RokfinPlaylistBaseIE is a
// plain struct, not registered, following the group32/34/36/38/40
// base-struct precedent; concrete playlist classes inherit
// InfoExtractor + the base struct, and RokfinSearchIE inherits
// SearchInfoExtractor):
//   Rokfin, RokfinStack, RokfinChannel, RokfinSearch
//   (upstream file order; IE_DESC strings 'Rokfin Stacks' /
//   'Rokfin Channels' / 'Rokfin Search' have no counterpart on the
//   C++ base, as elsewhere in the tree)
// ie_key() is the class name without IE, as everywhere in the tree.
// No url_result sets an ie_key upstream, so none does here either;
// playlist/search entries dispatch by URL on re-extraction.
//
// Registration order: upstream file order is kept and is
// LOAD-BEARING as a defensive invariant -- Rokfin and RokfinStack
// (specific two-segment paths) MUST stay before RokfinChannel (the
// single-segment catch-all), and RokfinSearch (rkfnsearch prefix)
// is disjoint from all three. With the patterns exactly as ported
// the four are in fact mutually disjoint (the channel pattern is
// $-anchored after one segment, so it cannot steal post/<id> or
// stack/<id>; the oracle proves dispatch in both orders), but the
// specific-before-catch-all order is what keeps dispatch correct
// if the channel pattern is ever loosened, so do not sort by
// ie_key (Rokfin, RokfinChannel, RokfinSearch, RokfinStack would
// put the catch-all second). No Rokfin-family extractor exists
// elsewhere in the tree (checked extractors_group*.cpp), so there
// is no cross-group ordering constraint beyond keeping this
// relative order wherever the coordinator places the batch.
// RokfinChannel's upstream negative lookahead
// (?!((feed/?)|(discover/?)|(channels/?))$) needs no order
// compensation: PyRegex has no lookaround, so it is expressed
// exactly as a generated prefix-trie alternation for the reserved
// ids {feed, discover, channels} (rk_channel_id_pattern; cf. the
// group34 rai prefix trie). The oracle brute-forces equivalence
// with the upstream regex over reserved-word variants.
//
// Login/auth: NOT ported. Upstream RokfinIE._perform_login
// (Keycloak/OpenID code flow, _NETRC_MACHINE='rokfin', cookie
// session check), the Authorization header from the resulting
// OAuth tokens, and the 401 refresh-token retry in
// _download_json_using_access_token have no counterpart in the
// injected-fetcher model (no netrc/cookie jar, no HTTP status).
// Consequences, deliberately:
//   - The post/stream metadata request is a single unauthenticated
//     GET. Premium content that upstream would unlock after login
//     takes the raise_login_required path below instead.
//   - raise_login_required keeps upstream's message and
//     expected=true, and honours ignore_no_formats_error /
//     wait_for_video (metadata_available=True upstream), but the
//     '. Use --cookies ...' login hint suffix is omitted (no
//     _login_hint on the C++ base).
//   - expected_status=401/404/expected_status on the auth and
//     search-credential requests cannot be expressed: the fetcher
//     reports no HTTP status (group30/34 precedent). In
//     particular RokfinSearch's credential scrape GETs
//     https://rokfin.com/discover expecting a 404 page body; a
//     fetcher that returns that body gets upstream behaviour
//     exactly, a fetcher that reports 404 as failure makes the
//     scrape throw. Helper request: an HTTP status (and
//     expected_status) on FetchResult / ExtractContext::webpage
//     would remove this.
//
// Other deviations (also noted inline):
//   - Comments: Python returns a __post_extractor callable, which
//     a Value cannot carry. Here comments are fetched eagerly into
//     'comments' + 'comment_count' when params['getcomments']
//     (upstream spelling) or params['get_comments'] (group30
//     convention) is truthy, and only for post (not stream),
//     mirroring extract_comments' gating. Eager fetching happens
//     after the formats check, so the premium/scheduled errors
//     still fire before any comment request, as upstream.
//   - Search credential cache: upstream caches (db_url,
//     access_key) in the on-disk extractor cache and in class
//     vars. ExtractContext carries no cache, so the pair is kept
//     in the RokfinSearchIE instance (mutable members) for the
//     life of the registered extractor; a fresh instance
//     re-scrapes. The one-retry-with-fresh-credentials behaviour
//     of _run_search_query is preserved, including refreshing
//     after a second falsy response -- after which upstream
//     returns None and crashes on .get(); here that becomes an
//     ExtractorError. An ENDPOINT_BASE that url_or_none rejects
//     likewise becomes an ExtractorError instead of a later crash
//     on a None URL. write_debug lines are dropped.
//   - Pagination is eager (channel entries, comments, search):
//     all pages are fetched during real_extract/search_results
//     instead of lazily via generators. The upstream stop
//     conditions are reproduced exactly, including the off-by-one
//     flavour: with totalPages=T and last=false throughout, the
//     channel/comments loops fetch pages 0..T+1 (page_n > T is
//     the stop test) unless a last page (or, comments only, an
//     empty page -- the channel loop never checks content) stops
//     them sooner;
//     with no totalPages they continue only while last is exactly
//     False. Search stops only on an empty results page
//     (total_pages is only a progress note upstream). A safety
//     cap of 10000 pages per loop bounds pathological fixtures
//     (upstream would loop forever on e.g. last=false with
//     non-empty pages and no totalPages); search additionally
//     stops as soon as `limit` valid entries are collected,
//     matching Python's islice over the generator.
//   - Null-valued keys Python would emit are dropped (title,
//     duration, thumbnail, description, like/dislike counts,
//     channel*, timestamp, release_timestamp, tags, comment
//     text/author/id/...); 'formats', 'subtitles', 'live_status'
//     and 'availability' are always present where upstream sets
//     them. traverse_obj alternative-path semantics are preserved:
//     the first path yielding a value other than None/{} wins
//     (''/0/False do NOT fall through), except where upstream
//     passes expected_type=url_or_none (video/timeline URL), in
//     which case invalid URLs do fall through. tags is absent
//     when the branching traversal yields nothing (upstream None),
//     present (possibly with '' entries) otherwise.
//   - Python crash sites become ExtractorError or skipped entries
//     instead of crashing: non-object metadata/playlist/search
//     payloads, a channel response without 'id', non-object
//     playlist/search/comment entries, a non-array 'content' /
//     'results'. Dict/list values where upstream interpolates
//     Python repr into a URL/id (channel id, entry id, uploader
//     username) render as compact JSON here (str_or_none has no
//     container rendering); scalar rendering matches str().
//   - The scheduled-stream error message formats the timestamp in
//     UTC; upstream uses local time (datetime.fromtimestamp), so
//     the wall-clock text differs outside UTC. The instant is the
//     same.
//   - RokfinChannel tab validation runs at the start of
//     real_extract (upstream: _real_initialize, before extraction)
//     and still precedes any fetch. An extractor-arg tab=[] is
//     treated as absent (configuration_arg cannot distinguish it
//     from missing; upstream would IndexError), and non-string
//     tab values are dropped by configuration_arg (upstream would
//     crash on .lower()).
//   - _EMBED_REGEX: none of the four classes defines one upstream.
//
// Standalone check used while drafting:
//   g++ -std=c++17 -DBATCH1_ROKFIN_STANDALONE_MAIN -I<tree>/src
//     -I<tree>/tests batch1_draft_rokfin.cpp
//     batch1_draft_rokfin_test.cpp -L<tree>/build
//     -lytdlp_cpp -lcrypto -o /tmp/test_rokfin_batch1

#include <cctype>
#include <cstdio>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "extractor_base.hpp"
#include "extractor_common.hpp"
#include "extractor_net.hpp"
#include "extractor_search.hpp"
#include "utils_date.hpp"
#include "utils_errors.hpp"
#include "utils_parse.hpp"
#include "utils_url.hpp"


namespace {

// Python: _API_BASE_URL.
const char* const rk_api_base =
    "https://prod-api-v2.production.rokfin.com/api/v2/public/";
// Safety cap per pagination loop (see header note).
const long long rk_max_pages = 10000;

// ---- small Value helpers (rk_-prefixed) ----

const Value* rk_get(const Value& v, const std::string& key) {
    if (!v.is_object()) return nullptr;
    return v.find(key);
}
const Value* rk_path(const Value& v,
                     const std::vector<std::string>& keys) {
    const Value* cur = &v;
    for (const auto& k : keys) {
        cur = rk_get(*cur, k);
        if (!cur) return nullptr;
    }
    return cur;
}
// traverse_obj(v, path1, path2, ...): first path whose value is
// neither None nor {} (''/0/False/[] are kept and do not fall
// through).
const Value* rk_alt(
    const Value& v,
    const std::vector<std::vector<std::string>>& paths) {
    for (const auto& p : paths) {
        const Value* f = rk_path(v, p);
        if (f && !f->is_null() &&
            !(f->is_object() && f->as_object().empty()))
            return f;
    }
    return nullptr;
}
// traverse_obj(v, path1, path2, ..., expected_type=url_or_none):
// invalid/non-string URLs become None inside the traversal, so
// later paths are still tried.
std::optional<std::string> rk_alt_url(
    const Value& v,
    const std::vector<std::vector<std::string>>& paths) {
    for (const auto& p : paths) {
        const Value* f = rk_path(v, p);
        if (f && f->is_string()) {
            if (auto u = url_or_none(f->as_string())) return u;
        }
    }
    return std::nullopt;
}
// str_or_none(traverse_obj(v, path1, path2, ...)).
std::optional<std::string> rk_alt_str(
    const Value& v,
    const std::vector<std::vector<std::string>>& paths) {
    const Value* f = rk_alt(v, paths);
    if (!f) return std::nullopt;
    return str_or_none(*f);
}
// Python str(value) for f-string interpolation of JSON scalars.
std::string rk_py_str(const Value& v) {
    if (v.is_null()) return "None";
    if (auto s = str_or_none(v)) return *s;
    return v.dump();  // dict/list: Python repr upstream (see header)
}
bool rk_truthy(const Value* v) { return v && v->truthy(); }
bool rk_param_truthy(ExtractContext& ctx, const char* key) {
    const Value* p = ctx.params.find(key);
    return p && p->truthy();
}
// unified_timestamp(metadata.get(key)): strings only upstream.
std::optional<long long> rk_unified_field(const Value& v,
                                          const char* key) {
    const Value* f = rk_get(v, key);
    if (f && f->is_string()) return unified_timestamp(f->as_string());
    return std::nullopt;
}
void rk_set_str(Value& out, const std::string& key,
                const std::optional<std::string>& v) {
    if (v) out.set(key, Value(*v));
}
void rk_set_ll(Value& out, const std::string& key,
               const std::optional<long long>& v) {
    if (v) out.set(key, Value(*v));
}
void rk_set_num(Value& out, const std::string& key,
                const std::optional<double>& v) {
    if (v) out.set(key, Value(*v));
}
// Non-object API payloads crash upstream (.get/[] on a list/str);
// here they are an ExtractorError (see header note).
const Value& rk_require_object(const Value& v, const char* what) {
    if (!v.is_object())
        throw ExtractorError(std::string("Unable to extract ") + what);
    return v;
}
// Python: raise_no_formats(msg, expected=True) /
// raise_login_required(msg, metadata_available=True): both warn
// and return when ignore_no_formats_error / wait_for_video is set.
bool rk_no_formats_suppressed(ExtractContext& ctx,
                              const std::string& msg) {
    if (rk_param_truthy(ctx, "ignore_no_formats_error") ||
        rk_param_truthy(ctx, "wait_for_video")) {
        if (ctx.warn) ctx.warn(msg);
        return true;
    }
    return false;
}
// Shared channel/comments pagination stop test (upstream, both
// loops): stop on a truthy `last` or page_n > totalPages; with
// no totalPages, continue only while `last` is exactly False
// (0/''/missing all stop). The comments loop additionally stops
// on an empty/falsy content page; the channel loop does not
// check content at all upstream (check_empty=false there).
bool rk_page_stop(bool check_empty, bool content_truthy,
                  const Value* is_last,
                  const std::optional<long long>& pages_total,
                  long long page_n) {
    if ((check_empty && !content_truthy) || rk_truthy(is_last))
        return true;
    if (pages_total) return page_n > *pages_total;
    return !(is_last && is_last->is_bool() && !is_last->as_bool());
}
// int_or_none(metadata.get('totalPages')) or None (0 -> None).
std::optional<long long> rk_pages_total(const Value& metadata) {
    const Value* f = rk_get(metadata, "totalPages");
    if (!f) return std::nullopt;
    auto n = int_or_none(*f);
    if (!n || *n == 0) return std::nullopt;
    return n;
}
// Values branched over by traverse_obj's `...`: array elements or
// object values; anything else (incl. strings) branches to nothing.
std::vector<const Value*> rk_branch_values(const Value* v) {
    std::vector<const Value*> out;
    if (!v) return out;
    if (v->is_array()) {
        for (const auto& item : v->as_array()) out.push_back(&item);
    } else if (v->is_object()) {
        for (const auto& kv : v->as_object())
            out.push_back(&kv.second);
    }
    return out;
}

// Exact equivalent of the channel id language
// [^/]+ \ {feed, discover, channels} as a prefix-trie alternation
// (PyRegex has no lookahead; see header note).
struct RkTrieNode {
    std::map<char, RkTrieNode> children;
    bool terminal = false;
};
std::string rk_trie_pattern(const RkTrieNode& node, bool is_root) {
    std::vector<std::string> alts;
    if (node.children.empty()) {
        // Reserved word ends here: any continuation is allowed,
        // the bare word is not.
        alts.push_back("[^/]+");
    } else {
        std::string off_trie = "[^/";
        for (const auto& kv : node.children) off_trie += kv.first;
        off_trie += "][^/]*";
        alts.push_back(off_trie);
        for (const auto& kv : node.children)
            alts.push_back(std::string(1, kv.first) +
                           rk_trie_pattern(kv.second, false));
    }
    std::string joined = "(?:";
    for (size_t i = 0; i < alts.size(); ++i) {
        if (i) joined += "|";
        joined += alts[i];
    }
    joined += ")";
    // A non-terminal node may end the id here (e.g. 'fee'); the
    // root may not (id is [^/]+, never empty).
    if (!is_root && !node.terminal) joined += "?";
    return joined;
}
std::string rk_channel_id_pattern() {
    RkTrieNode root;
    for (const char* word : {"feed", "discover", "channels"}) {
        RkTrieNode* node = &root;
        for (const char* p = word; *p; ++p)
            node = &node->children[*p];
        node->terminal = true;
    }
    return rk_trie_pattern(root, true);
}

// ---- RokfinPlaylistBaseIE (plain struct, not registered) ----

struct RokfinPlaylistBase {
    // Python: _TYPES / _get_video_data. Entries whose mediaType is
    // unknown or whose id is falsy are skipped.
    static std::vector<Value> get_video_data(const Value& metadata) {
        static const std::map<std::string, std::string> kTypes = {
            {"video", "post"},   {"audio", "post"},
            {"stream", "stream"}, {"dead_stream", "stream"},
            {"stack", "stack"},
        };
        std::vector<Value> out;
        const Value* content = rk_get(metadata, "content");
        if (!content || !content->is_array()) return out;
        for (const auto& item : content->as_array()) {
            if (!item.is_object()) continue;
            const Value* media = rk_get(item, "mediaType");
            if (!media || !media->is_string()) continue;
            auto it = kTypes.find(media->as_string());
            if (it == kTypes.end()) continue;
            const std::string& media_type = it->second;
            const Value* video_id = rk_get(
                item, media_type == "post" ? "id" : "mediaId");
            if (!rk_truthy(video_id)) continue;
            std::string id_str = rk_py_str(*video_id);
            out.push_back(url_result(
                "https://rokfin.com/" + media_type + "/" + id_str,
                std::nullopt, media_type + "/" + id_str,
                rk_alt_str(item, {{"content", "contentTitle"}})));
        }
        return out;
    }
};

// ---- RokfinIE ----

class RokfinIE : public InfoExtractor {
public:
    std::string ie_key() const override { return "Rokfin"; }
    std::string valid_url() const override {
        return R"RE(https?://(?:www\.)?rokfin\.com/(?P<id>(?P<type>post|stream)/\d+))RE";
    }

    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        auto [named, groups] = match_valid_url(url);
        const std::string video_id = named["id"];
        const std::string video_type = named["type"];
        auto metadata_json =
            ctx.json(std::string(rk_api_base) + video_id, video_id);
        const Value& metadata =
            rk_require_object(*metadata_json, "video metadata");

        auto scheduled = rk_unified_field(metadata, "scheduledAt");
        const std::string live_status =
            rk_truthy(rk_get(metadata, "stoppedAt"))
                ? "was_live"
                : (scheduled && *scheduled != 0)
                      ? "is_upcoming"
                      : video_type == "stream" ? "is_live"
                                               : "not_live";

        auto video_url = rk_alt_url(
            metadata, {{"url"}, {"content", "contentUrl"}});
        if (!video_url || *video_url == "fake.m3u8") {
            // format_field(self._search_regex(storyboard...), None,
            // 'https://stream.v.rokfin.com/%s.m3u8')
            video_url = std::nullopt;
            auto timeline = rk_alt_url(
                metadata,
                {{"timelineUrl"}, {"content", "timelineUrl"}});
            if (timeline) {
                auto matches = findall_regex(
                    R"RE(https?://[^/]+/([^/]+)/storyboard\.vtt)RE",
                    *timeline);
                if (!matches.empty() && matches[0].size() > 1)
                    video_url = "https://stream.v.rokfin.com/" +
                                matches[0][1] + ".m3u8";
            }
        }

        std::vector<Value> formats;
        Value subtitles = Value::object({});
        if (video_url)
            formats.push_back(
                Value::object({{"url", Value(*video_url)}}));
        if (video_url && determine_ext(*video_url) &&
            *determine_ext(*video_url) == "m3u8") {
            M3u8Opts opts;
            opts.fatal = false;
            opts.live = live_status == "is_live";
            auto res = ctx.m3u8_formats_and_subtitles(
                *video_url, video_id, opts);
            formats = std::move(res.first);
            subtitles = std::move(res.second);
        }

        const Value* premium = rk_alt(metadata,
                                      {{"premiumPlan"}, {"premium"}});
        const bool needs_premium = rk_truthy(premium);
        if (formats.empty()) {
            if (needs_premium) {
                // raise_login_required(..., True, method='cookies');
                // login hint suffix omitted (see header note).
                const std::string msg =
                    "This video is only available to premium users";
                if (!rk_no_formats_suppressed(ctx, msg))
                    throw ExtractorError(msg, true);
            } else if (scheduled && *scheduled != 0) {
                // raise_no_formats(..., expected=True); UTC here,
                // local time upstream (see header note).
                DateTime dt = DateTime::from_unix(*scheduled);
                char buf[64];
                std::snprintf(buf, sizeof buf,
                              "%04d-%02d-%02d %02d:%02d:%02d",
                              dt.year, dt.month, dt.day, dt.hour,
                              dt.minute, dt.second);
                const std::string msg =
                    std::string("Stream is offline; scheduled for ") +
                    buf;
                if (!rk_no_formats_suppressed(ctx, msg))
                    throw ExtractorError(msg, true, "", video_id);
            }
        }

        const Value* uploader = rk_alt(
            metadata, {{"createdBy", "username"},
                       {"creator", "username"}});
        std::optional<double> timestamp;
        if (scheduled && *scheduled != 0) {
            timestamp = static_cast<double>(*scheduled);
        } else if (const Value* posted =
                       rk_get(metadata, "postedAtMilli")) {
            timestamp = float_or_none(*posted, 1000);
            if (timestamp && *timestamp == 0) timestamp = std::nullopt;
        }
        if (!timestamp) {
            if (auto created =
                    rk_unified_field(metadata, "creationDateTime"))
                timestamp = static_cast<double>(*created);
        }

        Value formats_arr = Value::array({});
        for (auto& f : formats)
            formats_arr.as_array().push_back(std::move(f));
        Value out = Value::object({});
        out.set("id", Value(video_id));
        out.set("formats", std::move(formats_arr));
        out.set("subtitles", std::move(subtitles));
        rk_set_str(out, "title",
                   rk_alt_str(metadata,
                              {{"title"}, {"content", "contentTitle"}}));
        if (const Value* duration =
                rk_path(metadata, {"content", "duration"}))
            rk_set_num(out, "duration", float_or_none(*duration));
        // url_or_none(traverse_obj(...)): no expected_type inside
        // the traversal, so a present-but-invalid thumbnail does
        // NOT fall through to content.thumbnailUrl1.
        if (const Value* thumb = rk_alt(
                metadata, {{"thumbnail"}, {"content", "thumbnailUrl1"}}))
            if (thumb->is_string())
                rk_set_str(out, "thumbnail",
                           url_or_none(thumb->as_string()));
        rk_set_str(out, "description",
                   rk_alt_str(metadata,
                              {{"description"},
                               {"content", "contentDescription"}}));
        if (const Value* like = rk_get(metadata, "likeCount"))
            rk_set_ll(out, "like_count", int_or_none(*like));
        if (const Value* dislike = rk_get(metadata, "dislikeCount"))
            rk_set_ll(out, "dislike_count", int_or_none(*dislike));
        rk_set_str(out, "channel",
                   rk_alt_str(metadata, {{"createdBy", "name"},
                                         {"creator", "name"}}));
        rk_set_str(out, "channel_id",
                   rk_alt_str(metadata, {{"createdBy", "id"},
                                         {"creator", "id"}}));
        if (rk_truthy(uploader))
            rk_set_str(out, "channel_url",
                       url_or_none("https://rokfin.com/" +
                                   rk_py_str(*uploader)));
        rk_set_num(out, "timestamp", timestamp);
        if (live_status != "not_live")
            rk_set_num(out, "release_timestamp", timestamp);
        // traverse_obj(metadata, ('tags', ..., 'title'),
        // expected_type=str_or_none): absent when nothing yields.
        {
            std::vector<std::string> tags;
            for (const Value* item :
                 rk_branch_values(rk_get(metadata, "tags"))) {
                const Value* title = rk_get(*item, "title");
                if (!title || title->is_null()) continue;
                if (auto t = str_or_none(*title)) tags.push_back(*t);
            }
            if (!tags.empty()) {
                Value arr = Value::array({});
                for (const auto& t : tags)
                    arr.as_array().push_back(Value(t));
                out.set("tags", std::move(arr));
            }
        }
        out.set("live_status", Value(live_status));
        // _availability(needs_premium=..., is_private=False,
        // needs_subscription=False, needs_auth=False,
        // is_unlisted=False)
        rk_set_str(out, "availability",
                   availability(false, needs_premium, false, false,
                                false));
        // '__post_extractor': extract_comments(video_id) for post
        // only, eager here (see header note).
        if (video_type == "post" &&
            (rk_param_truthy(ctx, "getcomments") ||
             rk_param_truthy(ctx, "get_comments"))) {
            Value comments = get_comments(ctx, video_id);
            long long count =
                static_cast<long long>(comments.as_array().size());
            out.set("comments", std::move(comments));
            out.set("comment_count", Value(count));
        }
        return out;
    }

private:
    // Python: _get_comments (eager array; see header note).
    Value get_comments(ExtractContext& ctx,
                       const std::string& video_id) {
        Value comments = Value::array({});
        std::optional<long long> pages_total;
        for (long long page_n = 0; page_n < rk_max_pages; ++page_n) {
            auto raw = ctx.json(
                std::string(rk_api_base) + "comment?postId=" +
                    video_id.substr(5) + "&page=" +
                    std::to_string(page_n) + "&size=50",
                video_id, /*fatal=*/false);
            Value empty = Value::object({});
            const Value& page =
                (raw && raw->is_object()) ? *raw : empty;
            const Value* content = rk_get(page, "content");
            const bool content_truthy = rk_truthy(content);
            if (content && content->is_array()) {
                for (const auto& comment : content->as_array()) {
                    if (!comment.is_object()) continue;
                    Value out = Value::object({});
                    if (const Value* text = rk_get(comment, "comment"))
                        rk_set_str(out, "text", str_or_none(*text));
                    if (const Value* name = rk_get(comment, "name"))
                        rk_set_str(out, "author", str_or_none(*name));
                    if (const Value* id = rk_get(comment, "commentId"))
                        if (!id->is_null()) out.set("id", *id);
                    if (const Value* uid = rk_get(comment, "userId"))
                        if (!uid->is_null()) out.set("author_id", *uid);
                    out.set("parent", Value("root"));
                    if (const Value* likes =
                            rk_get(comment, "numLikes"))
                        rk_set_ll(out, "like_count", int_or_none(*likes));
                    if (const Value* dislikes =
                            rk_get(comment, "numDislikes"))
                        rk_set_ll(out, "dislike_count",
                                  int_or_none(*dislikes));
                    rk_set_ll(out, "timestamp",
                              rk_unified_field(comment, "postedAt"));
                    comments.as_array().push_back(std::move(out));
                }
            }
            pages_total = rk_pages_total(page);
            if (rk_page_stop(true, content_truthy,
                             rk_get(page, "last"), pages_total,
                             page_n))
                break;
        }
        return comments;
    }
};

// ---- RokfinStackIE ----

class RokfinStackIE : public InfoExtractor,
                      public RokfinPlaylistBase {
public:
    std::string ie_key() const override { return "RokfinStack"; }
    std::string valid_url() const override {
        return R"RE(https?://(?:www\.)?rokfin\.com/stack/(?P<id>[^/]+))RE";
    }
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        std::string list_id = match_id(url).value_or("");
        auto metadata = ctx.json(
            std::string(rk_api_base) + "stack/" + list_id, list_id);
        Value entries = Value::array({});
        for (auto& e : get_video_data(
                 rk_require_object(*metadata, "stack metadata")))
            entries.as_array().push_back(std::move(e));
        return playlist_result(entries, list_id);
    }
};

// ---- RokfinChannelIE ----

class RokfinChannelIE : public InfoExtractor,
                        public RokfinPlaylistBase {
public:
    std::string ie_key() const override { return "RokfinChannel"; }
    std::string valid_url() const override {
        // Upstream: https?://(?:www\.)?rokfin\.com/
        // (?!((feed/?)|(discover/?)|(channels/?))$)(?P<id>[^/]+)/?$
        // with the lookahead as an exact prefix trie (header note).
        return R"RE(https?://(?:www\.)?rokfin\.com/(?P<id>)RE" +
               rk_channel_id_pattern() + R"RE()/?$)RE";
    }

    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        // _real_initialize/_validate_extractor_args, before any
        // fetch (see header note on tab=[] / non-string values).
        auto requested =
            configuration_arg(ctx.params, "tab", "RokfinChannel");
        static const std::map<std::string, std::string> kTabs = {
            {"new", "posts"},       {"top", "top"},
            {"videos", "video"},    {"podcasts", "audio"},
            {"streams", "stream"},  {"stacks", "stack"},
        };
        if (!requested.empty() &&
            (requested.size() > 1 || !kTabs.count(requested[0])))
            throw ExtractorError(
                "Invalid extractor-arg \"tab\". Must be one of "
                "new, top, videos, podcasts, streams, stacks",
                true);
        const std::string tab =
            requested.empty() ? "new" : requested[0];
        const std::string& api_tab = kTabs.at(tab);

        std::string channel_name = match_id(url).value_or("");
        auto channel_info_json = ctx.json(
            std::string(rk_api_base) + "user/" + channel_name,
            channel_name);
        const Value& channel_info = rk_require_object(
            *channel_info_json, "channel metadata");
        const Value* channel_id = rk_get(channel_info, "id");
        if (!channel_id)  // Python: channel_info['id'] KeyError
            throw ExtractorError("Unable to extract channel id");
        const std::string channel_id_str = rk_py_str(*channel_id);

        // _entries: eager pagination, upstream stop test.
        Value entries = Value::array({});
        std::optional<long long> pages_total;
        for (long long page_n = 0; page_n < rk_max_pages; ++page_n) {
            std::string data_url;
            if (api_tab == "posts" || api_tab == "top") {
                data_url = std::string(rk_api_base) + "user/" +
                           channel_name + "/" + api_tab +
                           "?page=" + std::to_string(page_n) +
                           "&size=50";
            } else {
                data_url = std::string(rk_api_base) +
                           "post/search/" + api_tab +
                           "?page=" + std::to_string(page_n) +
                           "&size=50&creator=" + channel_id_str;
            }
            auto metadata_json = ctx.json(data_url, channel_name);
            const Value& metadata = rk_require_object(
                *metadata_json, "channel entries");
            for (auto& e : get_video_data(metadata))
                entries.as_array().push_back(std::move(e));
            pages_total = rk_pages_total(metadata);
            if (rk_page_stop(false, false, rk_get(metadata, "last"),
                             pages_total, page_n))
                break;
        }

        // f'{channel_name} - {tab.title()}'
        std::string tab_title = tab;
        if (!tab_title.empty())
            tab_title[0] = static_cast<char>(
                std::toupper(static_cast<unsigned char>(tab_title[0])));
        std::optional<std::string> description;
        if (const Value* desc = rk_get(channel_info, "description"))
            description = str_or_none(*desc);
        return playlist_result(entries,
                               channel_id_str + "-" + tab,
                               channel_name + " - " + tab_title,
                               description);
    }
};

// ---- RokfinSearchIE ----

class RokfinSearchIE : public SearchInfoExtractor {
public:
    std::string ie_key() const override { return "RokfinSearch"; }
    std::string search_key() const override { return "rkfnsearch"; }

    std::vector<Value> search_results(const std::string& query,
                                      ExtractContext& ctx,
                                      long long limit) override {
        // _real_initialize: load cached credentials or scrape.
        if (!db_url_) get_db_access_credentials(ctx, std::nullopt);

        // _TYPES: content_type.raw -> (id key, url type).
        static const std::map<
            std::string, std::pair<std::string, std::string>>
            kTypes = {
                {"video", {"id", "post"}},
                {"audio", {"id", "post"}},
                {"stream", {"content_id", "stream"}},
                {"dead_stream", {"content_id", "stream"}},
                {"stack", {"content_id", "stack"}},
            };
        std::vector<Value> out;
        for (long long page_number = 1;
             page_number <= rk_max_pages; ++page_number) {
            if (limit >= 0 &&
                static_cast<long long>(out.size()) >= limit)
                break;
            // json.dumps({'query': query, 'page': {'size': 100,
            // 'current': page_number}}) with Python separators.
            std::string body = "{\"query\": " + json_escape(query) +
                               ", \"page\": {\"size\": 100, "
                               "\"current\": " +
                               std::to_string(page_number) + "}}";
            Value search_results = run_search_query(ctx, query, body);
            rk_require_object(search_results, "search results");
            const Value* results = rk_get(search_results, "results");
            if (!results || !results->is_array() ||
                results->as_array().empty())
                break;
            for (const auto& result : results->as_array()) {
                if (limit >= 0 &&
                    static_cast<long long>(out.size()) >= limit)
                    break;
                if (!result.is_object()) continue;
                const Value* content_type =
                    rk_path(result, {"content_type", "raw"});
                if (!content_type || !content_type->is_string())
                    continue;
                auto it = kTypes.find(content_type->as_string());
                if (it == kTypes.end()) continue;
                const Value* raw_id =
                    rk_path(result, {it->second.first, "raw"});
                auto video_id =
                    raw_id ? int_or_none(*raw_id) : std::nullopt;
                if (video_id && *video_id != 0)
                    out.push_back(url_result(
                        "https://rokfin.com/" + it->second.second +
                        "/" + std::to_string(*video_id)));
            }
        }
        return out;
    }

private:
    // _db_url / _db_access_key: instance cache instead of the
    // on-disk extractor cache (see header note). The access key
    // is scraped from the site's JS at runtime, never hardcoded.
    mutable std::optional<std::string> db_url_;
    mutable std::optional<std::string> db_access_key_;

    // Python: _run_search_query (one retry with fresh
    // credentials; a second falsy response is an ExtractorError
    // here instead of upstream's None-then-crash).
    Value run_search_query(ExtractContext& ctx,
                           const std::string& query,
                           const std::string& body) {
        for (int attempt = 0; attempt < 2; ++attempt) {
            auto results = download_json(
                ctx.fetch, *db_url_, query, std::nullopt,
                /*fatal=*/attempt == 1, body,
                {{"authorization", db_access_key_.value_or("")}});
            if (results && results->truthy()) return *results;
            get_db_access_credentials(ctx, query);
        }
        throw ExtractorError("Unable to extract search results");
    }

    // Python: _get_db_access_credentials. The discover page is
    // fetched with expected_status=404 upstream, which the
    // injected fetcher cannot express (see header note).
    void get_db_access_credentials(
        ExtractContext& ctx,
        const std::optional<std::string>& video_id) const {
        std::optional<std::string> search_key;
        std::optional<std::string> endpoint_base;
        auto page = ctx.webpage("https://rokfin.com/discover",
                                video_id);
        for (const auto& script : findall_regex(
                 R"RE(<script\b[^>]*\ssrc\s*=\s*"(/static/js/[^">]+)")RE",
                 page.value_or(""))) {
            if (script.size() < 2) continue;
            auto js = ctx.webpage("https://rokfin.com" + script[1],
                                  video_id, /*fatal=*/false);
            for (const auto& match : findall_regex(
                     R"RE(REACT_APP_(SEARCH_KEY|ENDPOINT_BASE)\s*:\s*"([^"]+)")RE",
                     js.value_or(""))) {
                if (match.size() < 3) continue;
                if (match[1] == "SEARCH_KEY")
                    search_key = match[2];
                else
                    endpoint_base = match[2];
            }
            if (!search_key || !endpoint_base) continue;
            auto db_url = url_or_none(
                *endpoint_base +
                "/api/as/v1/engines/rokfin-search/search.json");
            if (!db_url)
                throw ExtractorError(
                    "Unable to extract access credentials");
            db_url_ = *db_url;
            db_access_key_ = "Bearer " + *search_key;
            return;
        }
        throw ExtractorError("Unable to extract access credentials");
    }
};

}  // namespace

// Registration order: LOAD-BEARING defensive invariant (see
// header). Rokfin and RokfinStack (specific two-segment paths)
// before RokfinChannel (single-segment catch-all); RokfinSearch
// is prefix-disjoint and stays last, as upstream. Do NOT sort by
// ie_key.
void register_rokfin_extractors(
    std::vector<std::shared_ptr<InfoExtractor>>& out) {
    out.push_back(std::make_shared<RokfinIE>());
    out.push_back(std::make_shared<RokfinStackIE>());
    out.push_back(std::make_shared<RokfinChannelIE>());
    out.push_back(std::make_shared<RokfinSearchIE>());
}


void register_rtlnl_fourtube_linkedin_mxplayer_rokfin_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out) {
    register_rtlnl_extractors(out);
    register_fourtube_extractors(out);
    register_linkedin_extractors(out);
    register_mxplayer_extractors(out);
    register_rokfin_extractors(out);
}

}  // namespace ytdlp
