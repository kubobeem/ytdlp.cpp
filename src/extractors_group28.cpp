// Site extractors, group 28: EpidemicSound / MedalTV / Skeb / Eporner /
// RudoVideo / KukuluLive / LEGO / NineNow / NineGag / Chaturbate /
// Servus / JTBC / Substack / Loco / Murrtube / Onsen / SBS / Picarto /
// QDance.
// See extractors_group28.hpp for the list and the excluded items.
#include "extractors_group28.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <map>
#include <regex>
#include <set>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#include "cookies.hpp"  // base64_decode_str
#include "extractor_common.hpp"
#include "extractor_manifests.hpp"
#include "extractor_net.hpp"
#include "pp_metadataparser.hpp"  // PyRegex (re.sub)
#include "traversal.hpp"
#include "utils_date.hpp"
#include "utils_errors.hpp"
#include "utils_html.hpp"
#include "utils_misc.hpp"
#include "utils_parse.hpp"
#include "utils_str.hpp"
#include "utils_url.hpp"
#include "xml_mini.hpp"

namespace ytdlp {
namespace {

// Non-fatal search returning the matched string, or nullopt.
std::optional<std::string> rx_opt(ExtractContext& ctx, const std::vector<std::string>& pats,
                                  const std::string& text, const std::string& name) {
    SearchOpts o;
    o.fatal = false;
    o.warn = ctx.warn;
    auto v = ctx.search(pats, text, name, o);
    if (v && v->is_string()) return v->as_string();
    auto g0 = search_regex_group(pats, text, name, 0, o);
    if (!g0 || !g0->is_string()) return std::nullopt;
    return g0->as_string();
}
std::optional<std::string> rx_group_opt(ExtractContext& ctx, const std::vector<std::string>& pats,
                                        const std::string& text, const std::string& name,
                                        const std::string& group = "1") {
    SearchOpts o;
    o.fatal = false;
    o.warn = ctx.warn;
    bool numeric = !group.empty() &&
                   std::all_of(group.begin(), group.end(),
                               [](unsigned char c) { return std::isdigit(c); });
    std::optional<Value> v;
    if (numeric) v = search_regex_group(pats, text, name, std::stoi(group), o);
    else v = search_regex_group(pats, text, name, group, o);
    if (!v || !v->is_string()) return std::nullopt;
    return v->as_string();
}
std::optional<std::string> html_rx_opt(ExtractContext& ctx, const std::vector<std::string>& pats,
                                       const std::string& text, const std::string& name) {
    SearchOpts o;
    o.fatal = false;
    o.warn = ctx.warn;
    auto v = html_search_regex(pats, text, name, o);
    if (v && v->is_string()) {
        auto c = clean_html(v->as_string());
        return c ? c : v->as_string();
    }
    auto g0 = search_regex_group(pats, text, name, 0, o);
    if (!g0 || !g0->is_string()) return std::nullopt;
    auto c = clean_html(g0->as_string());
    return c ? c : g0->as_string();
}
std::string rx_fatal(ExtractContext& ctx, const std::vector<std::string>& pats,
                     const std::string& text, const std::string& name) {
    auto v = rx_opt(ctx, pats, text, name);
    if (!v) throw RegexNotFoundError("Unable to extract " + name);
    return *v;
}
Value str_or_null(const std::optional<std::string>& s) {
    return s ? Value(*s) : Value();
}
Value num_or_null(const std::optional<double>& d) {
    return d ? Value(*d) : Value();
}
Value ll_or_null(const std::optional<long long>& v) {
    return v ? Value(static_cast<double>(*v)) : Value();
}
std::string value_to_string(const Value& v) {
    if (v.is_string()) return v.as_string();
    if (v.is_number()) return std::to_string(static_cast<long long>(v.as_number()));
    if (v.is_bool()) return v.as_bool() ? "true" : "false";
    return "";
}
const Value* jget(const Value& v, const std::string& key) {
    if (!v.is_object()) return nullptr;
    return v.find(key);
}
Value jval_or_null(const Value* v) { return v ? *v : Value(); }
std::optional<std::string> jstr(const Value& v, const std::string& key) {
    const Value* f = jget(v, key);
    if (f && f->is_string()) return f->as_string();
    return std::nullopt;
}
std::optional<std::string> jstr_or_num(const Value& v, const std::string& key) {
    const Value* f = jget(v, key);
    if (!f) return std::nullopt;
    if (f->is_string()) return f->as_string();
    if (f->is_number()) {
        std::ostringstream oss;
        oss << static_cast<long long>(f->as_number());
        return oss.str();
    }
    return std::nullopt;
}
std::optional<long long> jint_opt(const Value* v) {
    if (!v || !v->is_number()) return std::nullopt;
    return static_cast<long long>(v->as_number());
}
std::optional<double> fnum_opt(const Value* v) {
    if (!v || !v->is_number()) return std::nullopt;
    return v->as_number();
}
bool starts_with(const std::string& s, const std::string& prefix) {
    return s.rfind(prefix, 0) == 0;
}
bool contains(const std::string& s, const std::string& sub) {
    return s.find(sub) != std::string::npos;
}
std::vector<std::string> split_char(const std::string& s, char sep) {
    std::vector<std::string> out;
    size_t pos = 0;
    while (pos <= s.size()) {
        size_t comma = s.find(sep, pos);
        out.push_back(comma == std::string::npos ? s.substr(pos)
                                                  : s.substr(pos, comma - pos));
        if (comma == std::string::npos) break;
        pos = comma + 1;
    }
    return out;
}
std::string trim_ws(const std::string& s) {
    size_t a = s.find_first_not_of(" \t\r\n");
    if (a == std::string::npos) return "";
    size_t b = s.find_last_not_of(" \t\r\n");
    return s.substr(a, b - a + 1);
}

// Boilerplate for the common one-class-per-file extractors.
#define IE_CLASS(name, key, valid)                                    \
    class name : public InfoExtractor {                              \
    public:                                                          \
        std::string ie_key() const override { return key; }         \
        std::string valid_url() const override { return valid; }    \
        Value real_extract(const std::string& url, ExtractContext& ctx) override {

#define IE_END } };

SearchOpts nonfatal_opts(ExtractContext& ctx) {
    SearchOpts o;
    o.fatal = false;
    o.warn = ctx.warn;
    return o;
}

// Python make_archive_id: f'{ie_key.lower()} {video_id}'.
std::string archive_id(const std::string& ie_key, const std::string& video_id) {
    std::string k = ie_key;
    std::transform(k.begin(), k.end(), k.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return k + " " + video_id;
}

// Later dict wins (Python's {**a, **b}); nulls in b do not overwrite.
Value merge_over(const Value& a, const Value& b) {
    Value out = a.deep_copy();
    if (!b.is_object()) return out;
    if (!out.is_object()) out = Value::object({});
    for (const auto& [k, v] : b.as_object()) {
        if (!v.is_null()) out.set(k, v);
    }
    return out;
}

// ---- JSON-LD (verbatim copy of the group6 port, via group10) ----

bool json_ld_is_type(const Value& e, const std::string& type) {
    if (!e.is_object()) return false;
    const Value* t = e.find("@type");
    if (!t) return false;
    if (t->is_string()) return t->as_string() == type;
    if (t->is_array()) {
        for (const auto& x : t->as_array()) {
            if (x.is_string() && x.as_string() == type) return true;
        }
    }
    return false;
}
Value json_ld_thumbnails(const Value& e) {
    Value out = Value::array({});
    // Python's _json_ld reads both 'thumbnail' and 'thumbnailUrl';
    // the group10 copy only handled 'thumbnail', so 'thumbnailUrl'
    // (string or list) is handled here as well.
    for (const char* key : {"thumbnail", "thumbnailUrl"}) {
        const Value* thumb = e.find(key);
        if (!thumb) continue;
        if (thumb->is_string()) {
            out.as_array().push_back(Value::object({{"url", Value(thumb->as_string())}}));
        } else if (thumb->is_object()) {
            Value t = Value::object({{"url", jval_or_null(thumb->find("url"))},
                                     {"width", jval_or_null(thumb->find("width"))},
                                     {"height", jval_or_null(thumb->find("height"))}});
            out.as_array().push_back(t);
        } else if (thumb->is_array()) {
            for (const auto& th : thumb->as_array()) {
                if (th.is_string())
                    out.as_array().push_back(Value::object({{"url", Value(th.as_string())}}));
            }
        }
    }
    const Value* thumbs = e.find("thumbnails");
    if (thumbs && thumbs->is_array()) {
        for (const auto& th : thumbs->as_array()) {
            if (th.is_string()) {
                out.as_array().push_back(Value::object({{"url", Value(th.as_string())}}));
            } else if (th.is_object()) {
                Value t = Value::object({{"url", jval_or_null(th.find("url"))},
                                         {"width", jval_or_null(th.find("width"))},
                                         {"height", jval_or_null(th.find("height"))}});
                out.as_array().push_back(t);
            }
        }
    }
    return out;
}
Value json_ld_video_object(const Value& e) {
    Value info = Value::object({});
    auto add = [&info](const std::string& k, const Value& v) {
        if (!v.is_null()) info.set(k, v);
    };
    const Value* name = e.find("name");
    if (name) add("title", *name);
    const Value* desc = e.find("description");
    if (desc) add("description", *desc);
    const Value* dur = e.find("duration");
    if (dur) add("duration", num_or_null(parse_duration(*dur)));
    const Value* up = e.find("uploadDate");
    if (up && up->is_string()) {
        // parse_iso8601 needs a time part; a date-only uploadDate (e.g.
        // NFB "1972-01-01") means midnight UTC.
        auto ts = parse_iso8601(up->as_string());
        if (!ts && up->as_string().size() == 10)
            ts = parse_iso8601(up->as_string() + "T00:00:00Z");
        add("timestamp", ll_or_null(ts));
    }
    const Value* author = e.find("author");
    if (author && author->is_object()) {
        const Value* an = author->find("name");
        if (an) add("uploader", *an);
    } else if (author && author->is_string()) {
        add("uploader", *author);
    }
    const Value* inter = e.find("interactionStatistic");
    if (inter && inter->is_object()) {
        const Value* cnt = inter->find("userInteractionCount");
        if (cnt) add("view_count", ll_or_null(int_or_none(*cnt)));
    } else if (inter && inter->is_array()) {
        for (const auto& st : inter->as_array()) {
            if (st.is_object()) {
                const Value* cnt = st.find("userInteractionCount");
                if (cnt) {
                    add("view_count", ll_or_null(int_or_none(*cnt)));
                    break;
                }
            }
        }
    }
    Value thumbs = json_ld_thumbnails(e);
    if (!thumbs.as_array().empty()) add("thumbnails", thumbs);
    return info;
}
std::vector<Value> yield_json_ld(const std::string& webpage, const std::string& video_id) {
    std::vector<Value> out;
    std::vector<std::string> pats = {
        R"(<script[^>]+type=(["'])application/ld\+json\1[^>]*>(?P<json_ld>.+?)</script>)"};
    // findall equivalent: repeatedly search from the end of the last match.
    std::string rest = webpage;
    while (true) {
        SearchOpts o;
        o.fatal = false;
        o.dotall = true;
        auto v = search_regex_group(pats, rest, "json ld", "json_ld", o);
        if (!v || !v->is_string()) break;
        std::string js = v->as_string();
        size_t adv = rest.find(js);
        if (adv == std::string::npos) break;
        rest = rest.substr(adv + js.size());
        auto parsed = parse_json_ie(js, video_id, nullptr, false);
        if (!parsed) continue;
        if (parsed->is_array()) {
            for (const auto& el : parsed->as_array()) out.push_back(el);
        } else {
            out.push_back(*parsed);
        }
    }
    return out;
}
Value search_json_ld(const std::string& webpage, const std::string& video_id, bool fatal = true) {
    for (const auto& e : yield_json_ld(webpage, video_id)) {
        if (json_ld_is_type(e, "VideoObject")) return json_ld_video_object(e);
    }
    if (fatal) throw ExtractorError("Unable to extract JSON-LD");
    return Value::object({});
}
// Python: merge_dicts(a, b) — first non-null wins, empty string replaced.
Value merge_first(const Value& a, const Value& b) {
    Value out = Value::object({});
    if (b.is_object()) {
        for (const auto& kv : b.as_object()) out.set(kv.first, kv.second);
    }
    if (a.is_object()) {
        for (const auto& kv : a.as_object()) {
            const Value* cur = out.find(kv.first);
            if (!cur || cur->is_null() ||
                (cur->is_string() && cur->as_string().empty())) {
                out.set(kv.first, kv.second);
            }
        }
    }
    return out;
}

// ---- AMP feed helper (amp.py _extract_feed_info, copy of group10's) ----

Value extract_amp_feed(ExtractContext& ctx, const std::string& url) {
    auto feed = download_json(ctx.fetch, url, std::nullopt, std::nullopt, true, std::nullopt, {},
                              {}, [](const std::string& s) { return strip_jsonp(s); }, ctx.warn);
    if (!feed) throw ExtractorError("Unable to download AMP feed");
    const Value* channel = jget(*feed, "channel");
    const Value* item = channel ? jget(*channel, "item") : nullptr;
    if (!item) {
        std::string err;
        const Value* e = feed->find("error");
        if (e && e->is_string()) err = e->as_string();
        throw ExtractorError("AMP feed said: " + err);
    }
    auto get_media_node = [item](const std::string& name,
                                 const std::string& media_name) -> const Value* {
        const Value* media_group = jget(*item, "media-group");
        const Value* node = nullptr;
        if (media_group) node = jget(*media_group, media_name);
        if (!node) node = jget(*item, media_name);
        if (!node) node = jget(*item, name);
        return node;
    };
    // media-content: dict or list of dicts
    const Value* media_content = get_media_node("content", "media-content");
    std::vector<Value> contents;
    if (media_content) {
        if (media_content->is_array()) {
            for (const auto& c : media_content->as_array()) contents.push_back(c);
        } else {
            contents.push_back(*media_content);
        }
    }
    std::vector<Value> formats;
    for (const auto& mc : contents) {
        const Value* attrs = jget(mc, "@attributes");
        if (!attrs) continue;
        auto murl = jstr(*attrs, "url");
        if (!murl) continue;
        auto ext = determine_ext(*murl, std::nullopt);
        if (ext && *ext == "f4m") {
            auto fs = ctx.f4m_formats(*murl + "?hdcore=3.4.0&plugin=aasp-3.4.0.132.124",
                                      std::nullopt, ManifestOpts{std::nullopt, std::nullopt,
                                                                 std::string("hds"), std::nullopt,
                                                                 std::nullopt, std::nullopt, false});
            formats.insert(formats.end(), fs.begin(), fs.end());
        } else if (ext && *ext == "m3u8") {
            M3u8Opts o;
            o.ext = std::string("mp4");
            o.m3u8_id = std::string("hls");
            o.fatal = false;
            auto fs = ctx.m3u8_formats(*murl, std::nullopt, o);
            formats.insert(formats.end(), fs.begin(), fs.end());
        } else {
            const Value* cat = get_media_node("category", "media-category");
            std::optional<std::string> label;
            if (cat) {
                const Value* ca = jget(*cat, "@attributes");
                if (ca) label = jstr(*ca, "label");
            }
            Value f = Value::object({});
            f.set("format_id", str_or_null(label));
            f.set("url", Value(*murl));
            // bitrate/fileSize arrive as strings in the AMP feed.
            f.set("tbr", ll_or_null(int_or_none(jval_or_null(attrs->find("bitrate")))));
            f.set("filesize", ll_or_null(int_or_none(jval_or_null(attrs->find("fileSize")))));
            f.set("ext", str_or_null(ext));
            formats.push_back(f);
        }
    }
    Value thumbnails = Value::array({});
    const Value* media_thumbnail = get_media_node("thumbnail", "media-thumbnail");
    std::vector<Value> thumbs;
    if (media_thumbnail) {
        if (media_thumbnail->is_array()) {
            for (const auto& t : media_thumbnail->as_array()) thumbs.push_back(t);
        } else {
            thumbs.push_back(*media_thumbnail);
        }
    }
    for (const auto& th : thumbs) {
        const Value* attrs = jget(th, "@attributes");
        if (!attrs) continue;
        auto turl = jstr(*attrs, "url");
        if (!turl) continue;
        Value t = Value::object({});
        t.set("url", Value(proto_relative_url(*turl, "http:")));
        t.set("width", ll_or_null(int_or_none(jval_or_null(attrs->find("width")))));
        t.set("height", ll_or_null(int_or_none(jval_or_null(attrs->find("height")))));
        thumbnails.as_array().push_back(t);
    }
    Value subtitles = Value::object({});
    const Value* media_subtitle = get_media_node("subTitle", "media-subTitle");
    std::vector<Value> subs;
    if (media_subtitle) {
        if (media_subtitle->is_array()) {
            for (const auto& s : media_subtitle->as_array()) subs.push_back(s);
        } else {
            subs.push_back(*media_subtitle);
        }
    }
    for (const auto& sub : subs) {
        const Value* attrs = jget(sub, "@attributes");
        if (!attrs) continue;
        auto href = jstr(*attrs, "href");
        if (!href) continue;
        std::string lang = jstr(*attrs, "lang").value_or("en");
        auto ext = mimetype2ext(jstr(*attrs, "type"));
        if (!ext) ext = determine_ext(*href, std::nullopt);
        Value entry = Value::object({});
        entry.set("url", Value(*href));
        entry.set("ext", str_or_null(ext));
        Value arr = Value::array({});
        const Value* cur = subtitles.find(lang);
        if (cur && cur->is_array()) arr = *cur;
        arr.as_array().push_back(entry);
        subtitles.set(lang, arr);
    }
    std::optional<long long> timestamp;
    auto pub_date = jstr(*item, "pubDate");
    if (pub_date) timestamp = unified_timestamp(*pub_date);
    if (!timestamp) {
        auto dc = jstr(*item, "dc-date");
        if (dc) timestamp = parse_iso8601(*dc);
    }
    std::optional<long long> duration;
    if (!contents.empty()) {
        const Value* attrs = jget(contents[0], "@attributes");
        if (attrs) duration = int_or_none(jval_or_null(attrs->find("duration")));
    }
    Value info = Value::object({});
    info.set("id", jval_or_null(item->find("guid")));
    info.set("title", jval_or_null(item->find("title")));
    info.set("description", jval_or_null(item->find("description")));
    info.set("thumbnails", thumbnails);
    info.set("timestamp", ll_or_null(timestamp));
    info.set("duration", ll_or_null(duration));
    info.set("subtitles", subtitles);
    Value fmt_arr = Value::array({});
    for (auto& f : formats) fmt_arr.as_array().push_back(f);
    info.set("formats", fmt_arr);
    return info;
}

// ---- ebay.py: EbayIE / EbayLiveIE ----


// ---- group28 part1 ----
// ---- epidemicsound.py: EpidemicSoundIE ----

IE_CLASS(EpidemicSoundIE, "EpidemicSound",
         R"RE(https?://(?:www\.)?epidemicsound\.com/(?:(?P<sfx>sound-effects/tracks)|track)/(?P<id>[0-9a-zA-Z-]+))RE")
    auto m = match_valid_url(url);
    std::string video_id = m.first.at("id");
    bool is_sfx = m.first.count("sfx") != 0;
    // Python: join_nonempty('.../json/track', is_sfx and 'kosmos-id',
    // video_id, delim='/').
    std::string api_url = "https://www.epidemicsound.com/json/track";
    if (is_sfx) api_url += "/kosmos-id";
    api_url += "/" + video_id;
    auto json_data = ctx.json(api_url, video_id);
    if (!json_data) throw ExtractorError("Unable to download track JSON");
    const Value& data = *json_data;

    // thumbnails = traverse_obj(json_data, [('imageUrl', 'cover')])
    std::vector<std::string> thumb_urls;
    if (auto u = jstr(data, "imageUrl")) thumb_urls.push_back(*u);
    else if (auto u = jstr(data, "cover")) thumb_urls.push_back(*u);
    // coverArt sizes appended to baseUrl.
    const Value* cover_art = jget(data, "coverArt");
    std::optional<std::string> thumb_base;
    if (cover_art && cover_art->is_object()) {
        if (auto b = jstr(*cover_art, "baseUrl")) thumb_base = url_or_none(*b);
    }
    if (thumb_base && cover_art) {
        const Value* sizes = jget(*cover_art, "sizes");
        if (sizes && sizes->is_array()) {
            for (const auto& s : sizes->as_array()) {
                // Python would raise on a non-string size (str.__add__);
                // traverse_obj swallows it and drops the entry.
                if (s.is_string()) thumb_urls.push_back(*thumb_base + s.as_string());
            }
        }
    }
    // orderedSet + _epidemic_parse_thumbnail.
    Value thumbnails = Value::array({});
    for (const auto& u : ordered_set(thumb_urls)) {
        if (!url_or_none(u)) continue;
        Value thumb = Value::object({});
        thumb.set("url", Value(u));
        // traverse_obj(url, ({parse_qs}, {width/height})) or
        // parse_resolution(url): the query dict wins when it yields at
        // least one of width/height, else the resolution in the URL.
        QueryParams qs = parse_qs(u);
        std::optional<long long> width, height;
        if (const auto* w = qs.get("width"); w && !w->empty())
            width = int_or_none(Value((*w)[0]));
        if (const auto* h = qs.get("height"); h && !h->empty())
            height = int_or_none(Value((*h)[0]));
        if (width || height) {
            if (width) thumb.set("width", Value(static_cast<double>(*width)));
            if (height) thumb.set("height", Value(static_cast<double>(*height)));
        } else {
            for (const auto& [k, v] : parse_resolution(u))
                thumb.set(k, Value(static_cast<double>(v)));
        }
        thumbnails.as_array().push_back(thumb);
    }

    // formats from stems (dict.items), _epidemic_fmt_or_none filtering.
    Value formats = Value::array({});
    const Value* stems = jget(data, "stems");
    if (stems && stems->is_object()) {
        for (const auto& [stem_name, stem] : stems->as_object()) {
            std::optional<std::string> format = str_or_none(Value(stem_name));
            std::optional<std::string> format_note, format_id, fmt_url;
            if (stem.is_object()) {
                if (const Value* v = jget(stem, "s3TrackId")) format_note = str_or_none(*v);
                format_id = jstr(stem, "stemType");  // {str}: type check only
                if (auto u = jstr(stem, "lqMp3Url")) fmt_url = url_or_none(*u);
            }
            if (!format || format->empty()) format = format_id;
            else if (!format_id || format_id->empty()) format_id = format;
            if (!fmt_url || fmt_url->empty() || !format || format->empty()) continue;
            Value f = Value::object({});
            f.set("format", Value(*format));
            if (format_note) f.set("format_note", Value("track ID " + *format_note));
            if (format_id) f.set("format_id", Value(*format_id));
            f.set("url", Value(*fmt_url));
            if (*format != "full") f.set("preference", Value(-2));
            formats.as_array().push_back(f);
        }
    }

    // traverse_obj dict spec: keys whose value is None (or an empty
    // list) are dropped entirely, so only set present values.
    Value out = Value::object({});
    if (const Value* v = jget(data, "id")) {
        if (auto s = str_or_none(*v)) out.set("id", Value(*s));
    }
    if (auto s = jstr(data, "publicSlug")) out.set("display_id", Value(*s));
    if (auto s = jstr(data, "title")) out.set("title", Value(*s));
    if (auto s = jstr(data, "oldTitle")) out.set("alt_title", Value(*s));
    if (const Value* v = jget(data, "length")) {
        if (auto d = float_or_none(*v)) out.set("duration", Value(*d));
    }
    if (auto s = jstr(data, "added")) {
        if (auto ts = parse_iso8601(*s)) out.set("timestamp", ll_or_null(ts));
    }
    if (auto s = jstr(data, "releaseDate")) {
        if (auto ts = parse_iso8601(*s)) out.set("release_timestamp", ll_or_null(ts));
    }
    Value categories = Value::array({});
    if (const Value* genres = jget(data, "genres"); genres && genres->is_array()) {
        for (const auto& g : genres->as_array()) {
            if (g.is_object()) {
                if (auto t = jstr(g, "tag")) categories.as_array().push_back(Value(*t));
            }
        }
    }
    if (!categories.as_array().empty()) out.set("categories", categories);
    Value tags = Value::array({});
    if (const Value* mt = jget(data, "metadataTags"); mt && mt->is_array()) {
        for (const auto& t : mt->as_array()) {
            if (t.is_string()) tags.as_array().push_back(t);
        }
    }
    if (!tags.as_array().empty()) out.set("tags", tags);
    if (const Value* v = jget(data, "isExplicit"); v && v->truthy())
        out.set("age_limit", Value(18));
    if (!thumbnails.as_array().empty()) out.set("thumbnails", thumbnails);
    if (!formats.as_array().empty()) out.set("formats", formats);
    return out;
IE_END

// ---- medaltv.py: MedalTVIE ----

IE_CLASS(MedalTVIE, "MedalTV",
         R"RE(https?://(?:www\.)?medal\.tv/games/[^/?#&]+/clips/(?P<id>[^/?#&]+))RE")
    std::string video_id = match_id(url).value_or("");
    auto content_data = ctx.json("https://medal.tv/api/content/" + video_id, video_id,
                                 true, std::nullopt, {},
                                 {{"Accept", "application/json"}});
    if (!content_data) throw ExtractorError("Unable to download content JSON");
    const Value& data = *content_data;

    Value formats = Value::array({});
    if (auto hls = jstr(data, "contentUrlHls")) {
        if (auto hls_url = url_or_none(*hls)) {
            M3u8Opts o;
            o.ext = std::string("mp4");
            o.m3u8_id = std::string("hls");
            for (auto& f : ctx.m3u8_formats(*hls_url, video_id, o))
                formats.as_array().push_back(f);
        }
    }
    if (auto http = jstr(data, "contentUrl")) {
        if (auto http_url = url_or_none(*http)) {
            Value f = Value::object({});
            f.set("url", Value(*http_url));
            f.set("format_id", Value("http-source"));
            f.set("ext", Value("mp4"));
            f.set("quality", Value(1));
            formats.as_array().push_back(f);
        }
    }
    // Drop privacy-protected guest URLs.
    Value kept = Value::array({});
    for (const auto& f : formats.as_array()) {
        auto u = jstr(f, "url");
        if (u && contains(*u, "video/privacy-protected-guest")) continue;
        kept.as_array().push_back(f);
    }
    formats = kept;
    if (formats.as_array().empty()) {
        // Fallback, does not require auth: the redirect target of the
        // socialVideoUrl endpoint is the media URL.
        if (ctx.warn)
            ctx.warn("Video formats are not available through API, "
                     "falling back to social video URL");
        auto res = request_webpage(
            ctx.fetch, "https://medal.tv/api/content/" + video_id + "/socialVideoUrl",
            video_id);
        if (!res) throw ExtractorError("Unable to check social video URL");
        Value f = Value::object({});
        f.set("url", Value(res->final_url));
        f.set("format_id", Value("social-video"));
        f.set("ext", Value("mp4"));
        f.set("quality", Value(-1));
        formats.as_array().push_back(f);
    }

    Value out = Value::object({});
    out.set("id", Value(video_id));
    out.set("formats", formats);
    // traverse_obj fields: None / empty-list values are dropped.
    if (auto s = jstr(data, "contentTitle")) out.set("title", Value(*s));
    if (auto s = jstr(data, "contentDescription")) out.set("description", Value(*s));
    if (const Value* v = jget(data, "created")) {
        if (auto ts = int_or_none(*v, 1000)) out.set("timestamp", ll_or_null(ts));
    }
    if (const Value* v = jget(data, "videoLengthSeconds")) {
        if (auto d = int_or_none(*v)) out.set("duration", ll_or_null(d));
    }
    if (const Value* v = jget(data, "views")) {
        if (auto n = int_or_none(*v)) out.set("view_count", ll_or_null(n));
    }
    if (const Value* v = jget(data, "likes")) {
        if (auto n = int_or_none(*v)) out.set("like_count", ll_or_null(n));
    }
    if (const Value* v = jget(data, "comments")) {
        if (auto n = int_or_none(*v)) out.set("comment_count", ll_or_null(n));
    }
    const Value* poster = jget(data, "poster");
    if (poster && poster->is_object()) {
        if (auto s = jstr(*poster, "displayName")) out.set("uploader", Value(*s));
        // {str} is a type check: a numeric userId yields no uploader_id.
        if (auto s = jstr(*poster, "userId")) {
            out.set("uploader_id", Value(*s));
            if (!s->empty()) out.set("uploader_url", Value("https://medal.tv/users/" + *s));
        }
    }
    Value tags = Value::array({});
    if (const Value* t = jget(data, "tags"); t && t->is_array()) {
        for (const auto& tag : t->as_array()) {
            if (tag.is_string()) tags.as_array().push_back(tag);
        }
    }
    if (!tags.as_array().empty()) out.set("tags", tags);
    if (auto s = jstr(data, "thumbnailUrl")) {
        if (auto t = url_or_none(*s)) out.set("thumbnail", Value(*t));
    }
    return out;
IE_END

// ---- skeb.py: SkebIE ----

IE_CLASS(SkebIE, "Skeb",
         R"RE(https?://skeb\.jp/@(?P<uploader_id>[^/?#]+)/works/(?P<id>\d+))RE")
    auto m = match_valid_url(url);
    std::string uploader_id = m.first.at("uploader_id");
    std::string work_id = m.first.at("id");
    // Divergence: Python retries once on HTTP 429 by harvesting a
    // request_key cookie from the error page; the injected fetcher
    // reports failure without status/body, so the retry is not ported.
    // The upstream Authorization bearer token is not reproduced here.
    auto works = ctx.json(
        "https://skeb.jp/api/users/" + uploader_id + "/works/" + work_id, work_id,
        true, std::nullopt, {},
        {{"Accept", "application/json"}, {"Authorization", "Bearer <redacted>"}});
    if (!works) throw ExtractorError("Unable to download work JSON");
    const Value& data = *works;

    Value info = Value::object({});
    info.set("uploader_id", Value(uploader_id));
    if (const Value* v = jget(data, "nsfw"); v && v->truthy())
        info.set("age_limit", Value(18));
    // description: first truthy clean_html of source_body / body.
    for (const char* key : {"source_body", "body"}) {
        auto raw = jstr(data, key);
        if (!raw) continue;
        auto cleaned = clean_html(*raw);
        if (cleaned && !cleaned->empty()) {
            info.set("description", Value(*cleaned));
            break;
        }
    }
    if (auto genre = jstr(data, "genre"); genre && !genre->empty())
        info.set("genres", Value::array({Value(*genre)}));
    Value tags = Value::array({});
    if (const Value* tl = jget(data, "tag_list"); tl && tl->is_array()) {
        for (const auto& t : tl->as_array()) {
            if (t.is_string() && !t.as_string().empty()) tags.as_array().push_back(t);
        }
    }
    if (!tags.as_array().empty()) info.set("tags", tags);
    if (const Value* creator = jget(data, "creator"); creator && creator->is_object()) {
        if (auto s = jstr(*creator, "name")) info.set("uploader", Value(*s));
    }

    Value entries = Value::array({});
    const Value* previews = jget(data, "previews");
    int idx = 0;
    if (previews && previews->is_array()) {
        for (const auto& preview : previews->as_array()) {
            if (!preview.is_object()) continue;
            // traverse ('previews', lambda _, v: url_or_none(v['url'])):
            // previews without a usable URL do not consume an index.
            auto preview_url = jstr(preview, "url");
            if (!preview_url || !url_or_none(*preview_url)) continue;
            ++idx;
            const Value* information = jget(preview, "information");
            std::optional<std::string> ext;
            if (information && information->is_object())
                ext = jstr(*information, "extension");
            if (!ext || (*ext != "mp3" && *ext != "mp4" && *ext != "wav")) {
                if (ctx.warn)
                    ctx.warn("Skipping unsupported extension \"" +
                             ext.value_or("None") + "\"");
                continue;
            }
            Value entry = Value::object({});
            entry.set("ext", Value(*ext));
            entry.set("title", Value(work_id + "-" + std::to_string(idx)));
            std::optional<std::string> vtt_url;
            if (auto v = jstr(preview, "vtt_url")) vtt_url = url_or_none(*v);
            if (vtt_url) {
                Value sub = Value::object({});
                sub.set("ext", Value("vtt"));
                sub.set("url", Value(*vtt_url));
                Value subs = Value::object({});
                subs.set("ja", Value::array({sub}));
                entry.set("subtitles", subs);
            } else {
                entry.set("subtitles", Value());
            }
            entry.set("vcodec", (*ext == "mp3" || *ext == "wav")
                                    ? Value("none")
                                    : Value());
            // **info, then per-preview traverse fields (None dropped).
            for (const auto& [k, v] : info.as_object()) entry.set(k, v);
            if (const Value* v = jget(preview, "id")) {
                if (auto s = str_or_none(*v)) entry.set("id", Value(*s));
            }
            if (auto s = jstr(preview, "poster_url")) {
                if (auto t = url_or_none(*s)) entry.set("thumbnail", Value(*t));
            }
            if (auto u = url_or_none(*preview_url)) entry.set("url", Value(*u));
            if (information && information->is_object()) {
                const std::pair<const char*, const char*> fields[] = {
                    {"duration", "duration"}, {"fps", "frame_rate"},
                    {"height", "height"}, {"width", "width"}};
                for (const auto& [out_key, in_key] : fields) {
                    if (const Value* v = jget(*information, in_key)) {
                        if (auto n = int_or_none(*v)) entry.set(out_key, ll_or_null(n));
                    }
                }
            }
            entries.as_array().push_back(entry);
        }
    }
    return playlist_result(entries, work_id, std::nullopt, std::nullopt, false, info);
IE_END

// ---- eporner.py: EpornerIE ----

IE_CLASS(EpornerIE, "Eporner",
         R"RE(https?://(?:www\.)?eporner\.com/(?:(?:hd-porn|embed)/|video-)(?P<id>\w+)(?:/(?P<display_id>[\w-]+))?)RE")
    auto m = match_valid_url(url);
    std::string video_id = m.first.at("id");
    std::string display_id = m.first.count("display_id") ? m.first.at("display_id")
                                                          : video_id;
    auto res = request_webpage(ctx.fetch, url, display_id);
    if (!res) throw ExtractorError("Unable to download webpage");
    const std::string& webpage = res->content;
    // Python re-matches the id from the post-redirect URL.
    video_id = match_valid_url(res->final_url).first.at("id");

    std::string vid_hash = rx_fatal(
        ctx, {R"RE(hash\s*[:=]\s*["']([\da-f]{32}))RE"}, webpage, "hash");
    std::optional<std::string> title = og_search_title(webpage, nonfatal_opts(ctx));
    if (!title || title->empty()) {
        title = html_rx_opt(ctx, {R"RE(<title>(.+?) - EPORNER)RE"}, webpage, "title");
        if (!title) throw RegexNotFoundError("Unable to extract title");
    }

    // Reverse engineered from vjs.js: each 8 hex digits as base36.
    std::string calc_hash;
    for (size_t lb = 0; lb + 8 <= vid_hash.size() && lb < 32; lb += 8)
        calc_hash += encode_base_n(
            std::stoll(vid_hash.substr(lb, 8), nullptr, 16), 36);

    auto video = ctx.json("http://www.eporner.com/xhr/video/" + video_id, display_id,
                          true, std::nullopt,
                          {{"hash", calc_hash},
                           {"device", "generic"},
                           {"domain", "www.eporner.com"},
                           {"fallback", "false"}});
    if (!video) throw ExtractorError("Unable to download video JSON");
    if (const Value* avail = jget(*video, "available");
        avail && avail->is_bool() && !avail->as_bool()) {
        throw ExtractorError("Eporner said: " +
                                 jstr(*video, "message").value_or(""),
                             true);
    }

    Value formats = Value::array({});
    bool has_av1 = !get_elements_by_class("download-av1", webpage).empty();
    const Value* sources = jget(*video, "sources");
    if (sources && sources->is_object()) {
        for (const auto& [kind, formats_dict] : sources->as_object()) {
            if (!formats_dict.is_object()) continue;
            for (const auto& [format_id, format_dict] : formats_dict.as_object()) {
                if (!format_dict.is_object()) continue;
                auto src = jstr(format_dict, "src");
                if (!src) continue;
                auto src_url = url_or_none(*src);
                if (!src_url || !starts_with(*src_url, "http")) continue;
                if (kind == "hls") {
                    M3u8Opts o;
                    o.ext = std::string("mp4");
                    o.entry_protocol = "m3u8_native";
                    o.m3u8_id = kind;
                    o.fatal = false;
                    for (auto& f : ctx.m3u8_formats(*src_url, display_id, o))
                        formats.as_array().push_back(f);
                } else {
                    std::optional<long long> height, fps;
                    if (auto h = rx_group_opt(ctx, {R"RE((\d+)[pP])RE"}, format_id,
                                              "height"))
                        height = int_or_none(Value(*h));
                    if (auto fp = rx_group_opt(ctx, {R"RE((\d+)fps)RE"}, format_id,
                                               "fps"))
                        fps = int_or_none(Value(*fp));
                    Value f = Value::object({});
                    f.set("url", Value(*src_url));
                    f.set("format_id", Value(format_id));
                    f.set("height", ll_or_null(height));
                    f.set("fps", ll_or_null(fps));
                    formats.as_array().push_back(f);
                    if (has_av1) {
                        // Python: src.replace('.mp4', '-av1.mp4') (all).
                        std::string av1_url = *src_url;
                        for (size_t pos = 0;
                             (pos = av1_url.find(".mp4", pos)) != std::string::npos;
                             pos += 8)
                            av1_url.replace(pos, 4, "-av1.mp4");
                        Value af = Value::object({});
                        af.set("url", Value(av1_url));
                        af.set("format_id",
                               Value(join_nonempty({std::string("av1"), format_id})));
                        af.set("height", ll_or_null(height));
                        af.set("fps", ll_or_null(fps));
                        af.set("vcodec", Value("av1"));
                        formats.as_array().push_back(af);
                    }
                }
            }
        }
    }

    Value json_ld = search_json_ld(webpage, display_id, false);
    std::optional<double> duration;
    if (auto meta = html_search_meta({"duration"}, webpage, std::nullopt,
                                     nonfatal_opts(ctx)))
        duration = parse_duration(*meta);
    std::optional<long long> view_count;
    if (auto vc = rx_opt(ctx, {R"RE(id=["']cinemaviews1["'][^>]*>\s*([0-9,]+))RE"},
                         webpage, "view count"))
        view_count = str_to_int(*vc);

    Value rest = Value::object({});
    rest.set("id", Value(video_id));
    rest.set("display_id", Value(display_id));
    rest.set("title", str_or_null(title));
    rest.set("duration", num_or_null(duration));
    rest.set("view_count", ll_or_null(view_count));
    rest.set("formats", formats);
    rest.set("age_limit", Value(18));
    // Python: merge_dicts(json_ld, rest) — json_ld wins. The group
    // helper merge_first(a, b) gives b priority, hence swapped args.
    return merge_first(rest, json_ld);
IE_END

// ---- rudovideo.py: RudoVideoIE ----
// Divergence: _EMBED_REGEX is registration-level metadata and is not
// expressed by IE_CLASS; generic-page embed discovery is not ported.

IE_CLASS(RudoVideoIE, "RudoVideo",
         R"RE(https?://rudo\.video/(?P<type>vod|podcast|live)/(?P<id>[^/?&#]+))RE")
    auto m = match_valid_url(url);
    std::string video_id = m.first.at("id");
    std::string type = m.first.at("type");
    bool is_live = type == "live";

    auto webpage = ctx.webpage(url, video_id);
    if (!webpage) throw ExtractorError("Unable to download webpage");
    if (contains(*webpage, "Streaming is not available in your area"))
        throw GeoRestrictedError(
            "This video is not available from your location due to geo restriction");

    std::optional<std::string> media_url = rx_opt(
        ctx, {R"RE(var\s+streamURL\s*=\s*['"]([^?'"]+))RE"}, *webpage, "stream url");
    if (!media_url || media_url->empty()) {
        // Source URL must be used only if streamURL is unavailable.
        media_url = rx_opt(ctx, {R"RE(<source[^>]+src=['"]([^'"]+))RE"}, *webpage,
                           "source url");
    }
    if (!media_url || media_url->empty()) {
        auto youtube_url = rx_opt(
            ctx,
            {R"RE(file:\s*['"]((?:https?:)//(?:www\.)?youtube\.com[^'"]+))RE"},
            *webpage, "youtube url");
        if (youtube_url && !youtube_url->empty())
            return url_result(*youtube_url, std::string("Youtube"));
        throw ExtractorError("Unable to extract stream url");
    }

    Value token_array = search_json(
        R"RE(<script>var\s+_\$_[a-zA-Z0-9]+\s*=)RE", *webpage,
        "access token array", video_id, "", R"RE(\[(?s:.+)\])RE", false,
        Value(), [](const std::string& s) { return js_to_json(s); }, ctx.warn);
    if (token_array.truthy()) {
        std::optional<std::string> token_url;
        if (token_array.is_array()) {
            for (const auto& el : token_array.as_array()) {
                if (el.is_string()) {
                    token_url = url_or_none(el.as_string());
                    if (token_url) break;
                }
            }
        }
        if (!token_url) throw ExtractorError("Invalid access token array");
        auto token_data = ctx.json(*token_url, video_id);
        const Value* token_obj =
            token_data ? jget(*token_data, "data") : nullptr;
        std::optional<std::string> access_token;
        if (token_obj && token_obj->is_object())
            access_token = jstr(*token_obj, "authToken");
        if (!access_token) throw ExtractorError("Unable to extract access token");
        *media_url = update_url_query(*media_url,
                                      {{"auth-token", {*access_token}}});
    }

    Value formats = Value::array({});
    auto ext = determine_ext(*media_url);
    if (ext && *ext == "m3u8") {
        M3u8Opts o;
        o.live = is_live;
        for (auto& f : ctx.m3u8_formats(*media_url, video_id, o))
            formats.as_array().push_back(f);
    } else if (ext && *ext == "mp3") {
        Value f = Value::object({});
        f.set("url", Value(*media_url));
        f.set("vcodec", Value("none"));
        formats.as_array().push_back(f);
    } else {
        Value f = Value::object({});
        f.set("url", Value(*media_url));
        formats.as_array().push_back(f);
    }

    Value out = Value::object({});
    out.set("id", Value(video_id));
    auto title = rx_opt(ctx, {R"RE(var\s+titleVideo\s*=\s*['"]([^'"]+))RE"},
                        *webpage, "title");
    if (!title || title->empty()) title = og_search_title(*webpage);
    out.set("title", str_or_null(title));
    out.set("creator", str_or_null(rx_opt(
                           ctx, {R"RE(var\s+videoAuthor\s*=\s*['"]([^?'"]+))RE"},
                           *webpage, "videoAuthor")));
    auto thumbnail = rx_opt(ctx, {R"RE(var\s+posterIMG\s*=\s*['"]([^?'"]+))RE"},
                            *webpage, "thumbnail");
    if (!thumbnail || thumbnail->empty()) thumbnail = og_search_thumbnail(*webpage);
    out.set("thumbnail", str_or_null(thumbnail));
    out.set("formats", formats);
    out.set("is_live", Value(is_live));
    return out;
IE_END

// ---- group28 part2 ----
// ---- kukululive.py: KukuluLiveIE ----

IE_CLASS(KukuluLiveIE, "KukuluLive",
         R"RE(https?://live\.erinn\.biz/live\.php\?h(?P<id>\d+))RE")
    std::string video_id = match_id(url).value_or("");
    auto webpage = ctx.webpage(url, video_id);
    if (!webpage) throw ExtractorError("Unable to download webpage");
    const std::string& html = *webpage;
    if (contains(html, ">タイムシフトが見つかりませんでした。<"))
        throw ExtractorError("This stream has expired", true);
    auto replace_all = [](std::string s, const std::string& from, const std::string& to) {
        size_t pos = 0;
        while ((pos = s.find(from, pos)) != std::string::npos) {
            s.replace(pos, from.size(), to);
            pos += to.size();
        }
        return s;
    };
    std::string span_html = replace_all(replace_all(html, "<SPAN", "<span"), "SPAN>", "span>");
    auto title = clean_html(get_element_by_id("livetitle", span_html));
    auto description = html_search_meta({"Description"}, html, std::nullopt, nonfatal_opts(ctx));
    auto thumbnail = html_search_meta({"og:image", "twitter:image"}, html, std::nullopt,
                                      nonfatal_opts(ctx));
    // Python: _get_quality_meta (parse_qs of the fplayer response).
    auto get_quality_meta = [&](const std::string& code,
                                const std::optional<std::string>& force_h264) {
        std::map<std::string, std::string> query = {
            {"hash", video_id}, {"action", "get" + code + "liveByAjax"}};
        if (force_h264) query["force_h264"] = *force_h264;
        auto qs = ctx.webpage("https://live.erinn.biz/live.player.fplayer.php", video_id, true,
                              std::nullopt, query);
        if (!qs) throw ExtractorError("Unable to download quality metadata");
        // C++ parse_qs takes a URL; a bare query string needs the '?'.
        return parse_qs("?" + *qs);
    };
    auto add_quality_formats = [](Value& formats, const QueryParams& quality_meta) {
        auto q1 = [&quality_meta](const std::string& key) -> std::optional<std::string> {
            const std::vector<std::string>* v = quality_meta.get(key);
            if (!v || v->empty()) return std::nullopt;
            return (*v)[0];
        };
        auto vcodec = q1("vcodec");
        auto quality = q1("now_quality");
        int quality_priority =
            qualities_quality({"low", "h264", "high"}, quality.value_or(""));
        if (auto hlsaddr = q1("hlsaddr"); hlsaddr && url_or_none(*hlsaddr)) {
            Value f = Value::object({});
            f.set("format_id", str_or_null(quality));
            f.set("url", Value(*hlsaddr));
            f.set("ext", Value("mp4"));
            f.set("vcodec", str_or_null(vcodec));
            f.set("quality", Value(quality_priority));
            formats.as_array().push_back(f);
        }
        if (auto audio = q1("hlsaddr_audioonly"); audio && url_or_none(*audio)) {
            Value f = Value::object({});
            f.set("format_id", Value(join_nonempty({quality, std::optional<std::string>("audioonly")})));
            f.set("url", Value(*audio));
            f.set("ext", Value("m4a"));
            f.set("vcodec", Value("none"));
            f.set("quality", Value(quality_priority));
            formats.as_array().push_back(f);
        }
        return vcodec;
    };
    if (rx_opt(ctx, {R"RE((var\s+timeshift\s*=\s*false))RE"}, html, "is livestream")) {
        Value formats = Value::array({});
        for (const auto& [desc, code] :
             {std::pair<std::string, std::string>{"high", "Z"},
              std::pair<std::string, std::string>{"low", "ForceLow"}}) {
            auto quality_meta = get_quality_meta(code, std::nullopt);
            auto vcodec = add_quality_formats(formats, quality_meta);
            if (desc == "high" && vcodec && *vcodec == "HEVC") {
                auto forced = get_quality_meta(code, std::optional<std::string>("1"));
                add_quality_formats(formats, forced);
            }
        }
        Value out = Value::object({});
        out.set("id", Value(video_id));
        out.set("title", str_or_null(title));
        out.set("description", str_or_null(description));
        out.set("thumbnail", str_or_null(thumbnail));
        out.set("is_live", Value(true));
        out.set("formats", formats);
        return out;
    }
    // VOD extraction.
    auto player_html = ctx.webpage("https://live.erinn.biz/live.timeshift.fplayer.php", video_id,
                                   true, std::nullopt, {{"hash", video_id}});
    if (!player_html) throw ExtractorError("Unable to download player html");
    Value sources_value = search_json(
        R"RE(var\s+fplayer_source\s*=)RE", *player_html, "stream data", video_id, "",
        R"RE(\[(?s:.+)\])RE", true, std::nullopt,
        [](const std::string& s) { return js_to_json(s); }, ctx.warn);
    // Python: traverse_obj(..., lambda _, v: v['file']) drops segments
    // without a 'file' key.
    std::vector<Value> segments;
    if (sources_value.is_array()) {
        for (const auto& segment : sources_value.as_array()) {
            if (segment.is_object() && jstr(segment, "file")) segments.push_back(segment);
        }
    }
    auto make_entry = [&](const Value& segment, size_t i, bool playlist) {
        Value entry = Value::object({});
        entry.set("id", Value(playlist ? video_id + "_" + std::to_string(i) : video_id));
        // Python f'{title} (Part {i})' would render a missing title as
        // 'None'; here a missing title becomes an empty string.
        entry.set("title", Value(playlist ? title.value_or("") + " (Part " + std::to_string(i) + ")"
                                          : title.value_or("")));
        if (!playlist && !title) entry.set("title", Value());
        entry.set("description", str_or_null(description));
        entry.set("timestamp",
                  ll_or_null(int_or_none(jval_or_null(segment.find("time_start")))));
        entry.set("thumbnail", str_or_null(thumbnail));
        std::string file = jstr(segment, "file").value_or("");
        auto joined = urljoin("https://live.erinn.biz", file);
        Value f = Value::object({});
        f.set("url", Value(joined ? *joined : file));
        f.set("ext", Value("mp4"));
        f.set("protocol", Value("m3u8_native"));
        entry.set("formats", Value::array({f}));
        return entry;
    };
    if (segments.size() == 1) return make_entry(segments[0], 1, false);
    Value entries = Value::array({});
    for (size_t i = 0; i < segments.size(); ++i)
        entries.as_array().push_back(make_entry(segments[i], i + 1, true));
    return playlist_result(entries, video_id, title, description, true);
IE_END

// ---- lego.py: LEGOIE ----

IE_CLASS(LEGOIE, "LEGO",
         R"RE(https?://(?:www\.)?lego\.com/(?P<locale>[a-z]{2}-[a-z]{2})/(?:[^/]+/)*videos/(?:[^/]+/)*[^/?#]+-(?P<id>[0-9a-f]{32}))RE")
    auto m = match_valid_url(url);
    std::string locale = m.first.at("locale");
    std::string video_id = m.first.at("id");
    // Python _initialize_geo_bypass({countries}) + geo_verification_headers
    // are not ported: no X-Forwarded-For is faked, and a 451 response
    // surfaces as the fetcher's generic failure instead of
    // GeoRestrictedError (the fetcher carries no HTTP status).
    std::string uuid = video_id.substr(0, 8) + "-" + video_id.substr(8, 4) + "-" +
                       video_id.substr(12, 4) + "-" + video_id.substr(16, 4) + "-" +
                       video_id.substr(20, 12);
    auto item = ctx.json("https://services.slingshot.lego.com/mediaplayer/v2", video_id, true,
                         std::nullopt, {{"videoId", uuid + "_" + locale}});
    if (!item) throw ExtractorError("Unable to download video info");
    const Value* video = jget(*item, "Video");
    if (!video || !video->is_object()) throw ExtractorError("Unable to extract video data");
    auto video_id_out = jstr(*video, "Id");
    auto title = jstr(*video, "Title");
    if (!video_id_out || !title) throw ExtractorError("Unable to extract video id/title");
    static const std::map<std::string, std::vector<long long>> kQualities = {
        {"Lowest", {64, 180, 320}}, {"Low", {64, 270, 480}}, {"Medium", {96, 360, 640}},
        {"High", {128, 540, 960}},  {"Highest", {128, 720, 1280}},
    };
    Value formats = Value::array({});
    const Value* video_formats = jget(*item, "VideoFormats");
    if (video_formats && video_formats->is_array()) {
        for (const auto& video_source : video_formats->as_array()) {
            if (!video_source.is_object()) continue;
            auto source_url = jstr(video_source, "Url");
            if (!source_url || source_url->empty()) continue;
            auto source_format = jstr(video_source, "Format");
            if (source_format && *source_format == "F4M") {
                ManifestOpts o;
                o.f4m_id = source_format;
                o.fatal = false;
                for (auto& f : ctx.f4m_formats(*source_url, *video_id_out, o))
                    formats.as_array().push_back(f);
            } else if (source_format && *source_format == "M3U8") {
                M3u8Opts o;
                o.ext = std::string("mp4");
                o.entry_protocol = "m3u8_native";
                o.m3u8_id = source_format;
                o.fatal = false;
                for (auto& f : ctx.m3u8_formats(*source_url, *video_id_out, o))
                    formats.as_array().push_back(f);
            } else {
                auto source_quality = jstr(video_source, "Quality");
                Value f = Value::object({});
                f.set("format_id", Value(join_nonempty({source_format, source_quality})));
                f.set("quality", Value(qualities_quality(
                                     {"Lowest", "Low", "Medium", "High", "Highest"},
                                     source_quality.value_or(""))));
                f.set("url", Value(*source_url));
                if (source_quality) {
                    auto it = kQualities.find(*source_quality);
                    if (it != kQualities.end()) {
                        f.set("abr", Value(it->second[0]));
                        f.set("height", Value(it->second[1]));
                        f.set("width", Value(it->second[2]));
                    }
                }
                formats.as_array().push_back(f);
            }
        }
    }
    Value subtitles = Value::object({});
    auto sub_file_id = jstr(*video, "SubFileId");
    if (sub_file_id && !sub_file_id->empty() &&
        *sub_file_id != "00000000-0000-0000-0000-000000000000") {
        auto net_storage_path = jstr(*video, "NetstoragePath");
        auto invariant_id = jstr(*video, "InvariantId");
        auto video_file_id = jstr(*video, "VideoFileId");
        auto video_version = jstr(*video, "VideoVersion");
        if (net_storage_path && !net_storage_path->empty() && invariant_id &&
            !invariant_id->empty() && video_file_id && !video_file_id->empty() &&
            video_version && !video_version->empty()) {
            Value entry = Value::object({});
            entry.set("url", Value("https://lc-mediaplayerns-live-s.legocdn.com/public/" +
                                   *net_storage_path + "/" + *invariant_id + "_" +
                                   *video_file_id + "_" + locale + "_" + *video_version +
                                   "_sub.srt"));
            subtitles.set(locale.substr(0, 2), Value::array({entry}));
        }
    }
    auto int_or_none_nonzero = [](const Value* v) -> Value {
        auto n = int_or_none(jval_or_null(v));
        return (n && *n != 0) ? Value(static_cast<double>(*n)) : Value();
    };
    Value out = Value::object({});
    out.set("id", Value(*video_id_out));
    out.set("title", Value(*title));
    out.set("description", jval_or_null(video->find("Description")));
    const Value* cover = video->find("GeneratedCoverImage");
    out.set("thumbnail", (cover && cover->truthy())
                             ? *cover
                             : jval_or_null(video->find("GeneratedThumbnail")));
    out.set("duration", ll_or_null(int_or_none(jval_or_null(video->find("Length")))));
    out.set("formats", formats);
    out.set("subtitles", subtitles);
    out.set("age_limit", ll_or_null(int_or_none(jval_or_null(video->find("AgeFrom")))));
    out.set("season", jval_or_null(video->find("SeasonTitle")));
    out.set("season_number", int_or_none_nonzero(video->find("Season")));
    out.set("episode_number", int_or_none_nonzero(video->find("Episode")));
    return out;
IE_END

// ---- ninenow.py: NineNowIE ----

IE_CLASS(NineNowIE, "9now.com.au",
         R"RE(https?://(?:www\.)?9now\.com\.au/(?:[^/?#]+/){2}(?P<id>(?P<type>clip|episode)-[^/?#]+))RE")
    auto m = match_valid_url(url);
    std::string display_id = m.first.at("id");
    std::string video_type = m.first.at("type");
    auto webpage = ctx.webpage(url, display_id);
    if (!webpage) throw ExtractorError("Unable to download webpage");
    Value nextjs_data = search_nextjs_v13_data(*webpage, display_id, true, ctx.warn);
    // Python: get_first(nextjs_data, ('payload', {dict})). The recursive
    // '...' traversal is approximated with a depth-first search for the
    // first dict-valued 'payload' key.
    std::function<const Value*(const Value&)> find_payload =
        [&](const Value& v) -> const Value* {
        if (v.is_object()) {
            const Value* payload = v.find("payload");
            if (payload && payload->is_object()) return payload;
            for (const auto& [k, child] : v.as_object()) {
                if (const Value* found = find_payload(child)) return found;
            }
        } else if (v.is_array()) {
            for (const auto& child : v.as_array()) {
                if (const Value* found = find_payload(child)) return found;
            }
        }
        return nullptr;
    };
    const Value* common_data_ptr = find_payload(nextjs_data);
    Value common_data = common_data_ptr ? *common_data_ptr : Value::object({});
    const Value* type_data = jget(common_data, video_type);
    const Value* video = type_data ? jget(*type_data, "video") : nullptr;
    // Python report_drm -> raise_no_formats(expected=True); the
    // allow_unplayable_formats escape hatch is not ported.
    if (video) {
        const Value* drm = jget(*video, "drm");
        if (drm && drm->is_bool() && drm->as_bool())
            throw ExtractorError("This video is DRM protected", true);
    }
    std::optional<std::string> brightcove_id;
    if (video) {
        if (auto bc = jstr(*video, "brightcoveId")) {
            brightcove_id = bc;
        } else if (auto ref = jstr(*video, "referenceId"); ref && !ref->empty()) {
            brightcove_id = "ref:" + *ref;
        }
    }
    if (!brightcove_id) throw ExtractorError("Unable to extract brightcove ID");
    // Python's traverse_obj dict form drops keys whose value is None.
    Value extra = Value::object({});
    auto set_if = [&extra](const std::string& key, const Value& v) {
        if (!v.is_null()) extra.set(key, v);
    };
    {
        const Value* id_v = video ? jget(*video, "id") : nullptr;
        if (id_v && id_v->is_number())
            set_if("id", Value(str_or_none(*id_v).value_or("")));
        else
            set_if("id", Value(*brightcove_id));
    }
    if (type_data) {
        set_if("title", str_or_null(jstr(*type_data, "name")));
        set_if("description", str_or_null(jstr(*type_data, "description")));
    }
    if (video) {
        const Value* duration = jget(*video, "duration");
        if (duration) set_if("duration", num_or_null(float_or_none(*duration, 1000)));
    }
    if (type_data) {
        const Value* tags = jget(*type_data, "tags");
        if (tags && tags->is_array()) {
            Value out_tags = Value::array({});
            for (const auto& tag : tags->as_array()) {
                if (!tag.is_object()) continue;
                auto name = jstr(tag, "name");
                if (name && !name->empty()) out_tags.as_array().push_back(Value(*name));
            }
            if (!out_tags.as_array().empty()) extra.set("tags", out_tags);
        }
    }
    if (const Value* series = jget(common_data, "tvSeries"); series && series->is_object())
        set_if("series", str_or_null(jstr(*series, "name")));
    if (const Value* season = jget(common_data, "season"); season && season->is_object())
        set_if("season_number",
               ll_or_null(int_or_none(jval_or_null(season->find("seasonNumber")))));
    if (const Value* episode = jget(common_data, "episode"); episode && episode->is_object()) {
        set_if("episode_number",
               ll_or_null(int_or_none(jval_or_null(episode->find("episodeNumber")))));
        if (auto air_date = jstr(*episode, "airDate"))
            set_if("timestamp", ll_or_null(parse_iso8601(*air_date)));
    }
    if (type_data) {
        if (auto availability = jstr(*type_data, "availability"))
            set_if("release_timestamp", ll_or_null(parse_iso8601(*availability)));
        const Value* image = jget(*type_data, "image");
        const Value* sizes = image ? jget(*image, "sizes") : nullptr;
        if (sizes && sizes->is_object()) {
            Value thumbnails = Value::array({});
            for (const auto& [size_id, size_url] : sizes->as_object()) {
                if (!size_url.is_string() || !url_or_none(size_url.as_string())) continue;
                Value thumb = Value::object({});
                thumb.set("id", Value(size_id));
                thumb.set("url", size_url);
                auto resolution = parse_resolution(size_url.as_string());
                auto wit = resolution.find("width");
                if (wit != resolution.end())
                    thumb.set("width", Value(static_cast<double>(wit->second)));
                thumbnails.as_array().push_back(thumb);
            }
            if (!thumbnails.as_array().empty()) extra.set("thumbnails", thumbnails);
        }
    }
    return url_result("http://players.brightcove.net/4460760524001/default_default/"
                      "index.html?videoId=" +
                          *brightcove_id,
                      std::string("BrightcoveNew"), std::nullopt, std::nullopt, true, extra);
IE_END

// ---- ninegag.py: NineGagIE ----

IE_CLASS(NineGagIE, "9gag",
         R"RE(https?://(?:www\.)?9gag\.com/gag/(?P<id>[^/?&#]+))RE")
    std::string post_id = match_id(url).value_or("");
    // Python passes impersonate=True; not ported.
    auto json = ctx.json("https://9gag.com/v1/post", post_id, true, std::nullopt,
                         {{"id", post_id}});
    if (!json) throw ExtractorError("Unable to download post data");
    const Value* data = jget(*json, "data");
    const Value* post_ptr = data ? jget(*data, "post") : nullptr;
    if (!post_ptr || !post_ptr->is_object()) throw ExtractorError("Unable to extract post data");
    const Value& post = *post_ptr;
    auto post_type = jstr(post, "type");
    if (!post_type || *post_type != "Animated")
        throw ExtractorError("The given url does not contain a video", true);
    std::optional<long long> duration;
    Value formats = Value::array({});
    Value thumbnails = Value::array({});
    const Value* images = jget(post, "images");
    if (images && images->is_object()) {
        for (const auto& [key, image] : images->as_object()) {
            if (!image.is_object()) continue;
            auto raw_url = jstr(image, "url");
            if (!raw_url) continue;
            auto image_url = url_or_none(*raw_url);
            if (!image_url) continue;
            auto ext = determine_ext(*image_url, std::optional<std::string>("unknown_video"));
            // Python: key.strip('image') strips any of i/m/a/g/e at both ends.
            std::string image_id = key;
            auto in_strip_set = [](char c) {
                return c == 'i' || c == 'm' || c == 'a' || c == 'g' || c == 'e';
            };
            while (!image_id.empty() && in_strip_set(image_id.front()))
                image_id.erase(image_id.begin());
            while (!image_id.empty() && in_strip_set(image_id.back())) image_id.pop_back();
            Value common = Value::object({});
            common.set("url", Value(*image_url));
            common.set("width", ll_or_null(int_or_none(jval_or_null(image.find("width")))));
            common.set("height", ll_or_null(int_or_none(jval_or_null(image.find("height")))));
            if (ext && (*ext == "jpg" || *ext == "png")) {
                if (auto webp_url = jstr(image, "webpUrl"); webp_url && !webp_url->empty()) {
                    Value thumb = common.shallow_copy();
                    thumb.set("id", Value(image_id + "-webp"));
                    thumb.set("url", Value(*webp_url));
                    thumbnails.as_array().push_back(thumb);
                }
                common.set("id", Value(image_id));
                common.set("ext", Value(*ext));
                thumbnails.as_array().push_back(common);
            } else if (ext && (*ext == "webm" || *ext == "mp4")) {
                if (!duration)
                    duration = int_or_none(jval_or_null(image.find("duration")));
                const Value* has_audio = jget(image, "hasAudio");
                bool no_audio = has_audio &&
                                ((has_audio->is_number() && has_audio->as_number() == 0) ||
                                 (has_audio->is_bool() && !has_audio->as_bool()));
                common.set("acodec", no_audio ? Value("none") : Value());
                for (const char* vcodec : {"vp8", "vp9", "h265"}) {
                    auto codec_url = jstr(image, std::string(vcodec) + "Url");
                    if (!codec_url || codec_url->empty()) continue;
                    Value f = common.shallow_copy();
                    f.set("format_id", Value(image_id + "-" + vcodec));
                    f.set("url", Value(*codec_url));
                    f.set("vcodec", Value(vcodec));
                    formats.as_array().push_back(f);
                }
                common.set("ext", Value(*ext));
                common.set("format_id", Value(image_id));
                formats.as_array().push_back(common);
            }
        }
    }
    const Value* section_ptr = jget(post, "postSection");
    Value section = (section_ptr && section_ptr->is_object())
                        ? jval_or_null(section_ptr->find("name"))
                        : Value();
    Value tags = Value();
    const Value* post_tags = jget(post, "tags");
    if (post_tags && post_tags->is_array() && !post_tags->as_array().empty()) {
        tags = Value::array({});
        for (const auto& tag : post_tags->as_array()) {
            if (!tag.is_object()) continue;
            const Value* tag_key = jget(tag, "key");
            if (!tag_key || !tag_key->truthy()) continue;
            tags.as_array().push_back(*tag_key);
        }
    }
    const Value* creator = jget(post, "creator");
    auto creator_field = [&creator](const std::string& key) -> Value {
        if (!creator || !creator->is_object()) return Value();
        return jval_or_null(creator->find(key));
    };
    auto title = jstr(post, "title");
    const Value* nsfw = jget(post, "nsfw");
    bool is_nsfw = nsfw && ((nsfw->is_number() && nsfw->as_number() == 1) ||
                            (nsfw->is_bool() && nsfw->as_bool()));
    Value out = Value::object({});
    out.set("id", Value(post_id));
    out.set("title", title ? Value(unescape_html(*title)) : Value());
    out.set("timestamp", ll_or_null(int_or_none(jval_or_null(post.find("creationTs")))));
    out.set("duration", ll_or_null(duration));
    out.set("uploader", creator_field("fullName"));
    out.set("uploader_id", creator_field("username"));
    {
        Value profile_url = creator_field("profileUrl");
        out.set("uploader_url",
                profile_url.is_string() ? str_or_null(url_or_none(profile_url.as_string()))
                                        : Value());
    }
    out.set("formats", formats);
    out.set("thumbnails", thumbnails);
    out.set("like_count", ll_or_null(int_or_none(jval_or_null(post.find("upVoteCount")))));
    out.set("dislike_count", ll_or_null(int_or_none(jval_or_null(post.find("downVoteCount")))));
    out.set("comment_count", ll_or_null(int_or_none(jval_or_null(post.find("commentsCount")))));
    out.set("age_limit", is_nsfw ? Value(18) : Value());
    out.set("categories", section.truthy() ? Value::array({section}) : Value());
    out.set("tags", tags);
    return out;
IE_END

// ---- group28 part3 ----
// ---- chaturbate.py: ChaturbateIE ----
// Deviation: geo_verification_headers() and impersonate=True are not
// ported (no geo-proxy / impersonation support in ExtractContext).

IE_CLASS(ChaturbateIE, "Chaturbate",
         R"RE(https?://(?:[^/]+\.)?chaturbate\.(?P<tld>com|eu|global)/(?:fullvideo/?\?.*?\bb=)?(?P<id>[^/?&#]+))RE")
    auto groups = match_valid_url(url).first;
    std::string video_id = groups.count("id") ? groups.at("id") : "";
    std::string tld = groups.count("tld") ? groups.at("tld") : "com";
    std::string thumbnail =
        "https://roomimg.stream.highwebmedia.com/ri/" + video_id + ".jpg";
    const std::map<std::string, std::string> error_map = {
        {"offline", "Room is currently offline"},
        {"private", "Room is currently in a private show"},
        {"away", "Performer is currently away"},
        {"password protected", "Room is password protected"},
        {"hidden", "Hidden session in progress"},
    };

    // _extract_from_api
    {
        auto post = urlencode_postdata({{"room_slug", {video_id}}});
        std::string body(post.begin(), post.end());
        auto response = download_json(
            ctx.fetch, "https://chaturbate." + tld + "/get_edge_hls_url_ajax/",
            video_id, std::nullopt, false, body,
            {{"X-Requested-With", "XMLHttpRequest"},
             {"Accept", "application/json"}},
            {}, nullptr, ctx.warn);
        Value resp = response ? *response : Value::object({});
        auto m3u8_url = jstr(resp, "url");
        if (!m3u8_url || m3u8_url->empty()) {
            auto status = jstr(resp, "room_status");
            if (status && error_map.count(*status))
                throw ExtractorError(error_map.at(*status), true);
            if (status && *status == "public")
                throw GeoRestrictedError(
                    "This video is not available from your location due to "
                    "geo restriction");
            if (ctx.warn)
                ctx.warn("Got status \"" + status.value_or("None") +
                         "\" from API; falling back to webpage extraction");
        } else {
            M3u8Opts o;
            o.ext = std::string("mp4");
            o.live = true;
            Value formats = Value::array({});
            for (auto& f : ctx.m3u8_formats(*m3u8_url, video_id, o))
                formats.as_array().push_back(f);
            Value out = Value::object({});
            out.set("id", Value(video_id));
            out.set("title", Value(video_id));
            out.set("thumbnail", Value(thumbnail));
            out.set("is_live", Value(true));
            out.set("age_limit", Value(18.0));
            out.set("formats", formats);
            return out;
        }
    }

    // _extract_from_html
    auto webpage = ctx.webpage("https://chaturbate." + tld + "/" + video_id + "/",
                               video_id);
    if (!webpage) throw ExtractorError("Unable to download webpage");
    std::vector<std::string> found_m3u8_urls;
    {
        // Python's backreference pattern, split by quote kind (PyRegex has
        // no backreferences): (["'])(?P<value>(?:(?!\1).)+)\1
        auto dossier = rx_group_opt(
            ctx,
            {R"RE(initialRoomDossier\s*=\s*"(?P<value>[^"]+)")RE",
             R"RE(initialRoomDossier\s*=\s*'(?P<value>[^']+)')RE"},
            *webpage, "data", "value");
        auto data = parse_json_ie(
            dossier.value_or("{}"), video_id,
            [](const std::string& s) { return lowercase_escape(s); }, false,
            "", false, ctx.warn);
        if (data && data->is_object()) {
            auto hls = jstr(*data, "hls_source");
            if (hls && url_or_none(*hls)) found_m3u8_urls.push_back(*hls);
        }
    }
    if (found_m3u8_urls.empty()) {
        // (\\u002[27])(?P<url>http.+?\.m3u8.*?)\1 split by escape kind.
        for (const char* pat :
             {R"RE(\\u0022(?P<url>http.+?\.m3u8.*?)\\u0022)RE",
              R"RE(\\u0027(?P<url>http.+?\.m3u8.*?)\\u0027)RE"}) {
            for (const auto& m : findall_regex(pat, *webpage)) {
                if (m.size() > 1 && !m[1].empty())
                    found_m3u8_urls.push_back(lowercase_escape(m[1]));
            }
            if (!found_m3u8_urls.empty()) break;
        }
    }
    if (found_m3u8_urls.empty()) {
        // (["'])(?P<url>http.+?\.m3u8.*?)\1 split by quote kind. Python
        // collects both quote kinds in one pass; collecting double-quoted
        // matches first can reorder mixed-quote pages (deviation).
        for (const char* pat :
             {R"RE("(?P<url>http.+?\.m3u8.*?)")RE",
              R"RE('(?P<url>http.+?\.m3u8.*?)')RE"}) {
            for (const auto& m : findall_regex(pat, *webpage)) {
                if (m.size() > 1 && !m[1].empty())
                    found_m3u8_urls.push_back(m[1]);
            }
        }
    }
    std::vector<std::string> m3u8_urls;
    for (const auto& found : found_m3u8_urls) {
        std::string no_fast = found;
        for (size_t pos = 0;
             (pos = no_fast.find("_fast", pos)) != std::string::npos;) {
            no_fast.erase(pos, 5);
        }
        for (const auto& u : {found, no_fast}) {
            if (std::find(m3u8_urls.begin(), m3u8_urls.end(), u) ==
                m3u8_urls.end())
                m3u8_urls.push_back(u);
        }
    }
    if (m3u8_urls.empty()) {
        // Backreference patterns split by quote kind, as above.
        auto error = rx_group_opt(
            ctx,
            {R"RE(<span[^>]+class="desc_span"[^>]*>(?P<error>[^<]+)</span>)RE",
             R"RE(<span[^>]+class='desc_span'[^>]*>(?P<error>[^<]+)</span>)RE",
             R"RE(<div[^>]+id="defchat"[^>]*>\s*<p><strong>(?P<error>[^<]+)<)RE",
             R"RE(<div[^>]+id='defchat'[^>]*>\s*<p><strong>(?P<error>[^<]+)<)RE"},
            *webpage, "error", "error");
        if (!error) {
            for (const char* p : {"Room is currently offline",
                                  "offline_tipping", "tip_offline"}) {
                if (contains(*webpage, p)) {
                    error = std::string("Room is currently offline");
                    break;
                }
            }
        }
        if (error) throw ExtractorError(*error, true);
        throw ExtractorError("Unable to find stream URL");
    }
    Value formats = Value::array({});
    for (const auto& m3u8_url : m3u8_urls) {
        std::optional<std::string> m3u8_id;
        for (const char* known : {"fast", "slow"}) {
            if (contains(m3u8_url, std::string("_") + known)) {
                m3u8_id = std::string(known);
                break;
            }
        }
        M3u8Opts o;
        o.ext = std::string("mp4");
        if (m3u8_id && *m3u8_id == "fast") o.preference = -10;
        o.m3u8_id = m3u8_id;
        o.fatal = false;
        o.live = true;
        for (auto& f : ctx.m3u8_formats(m3u8_url, video_id, o))
            formats.as_array().push_back(f);
    }
    Value out = Value::object({});
    out.set("id", Value(video_id));
    out.set("title", Value(video_id));
    out.set("thumbnail", Value(thumbnail));
    if (auto age = rta_search(*webpage))
        out.set("age_limit", Value(static_cast<double>(*age)));
    else
        out.set("age_limit", Value());
    out.set("is_live", Value(true));
    out.set("formats", formats);
    return out;
IE_END

// ---- servus.py: ServusIE ----

IE_CLASS(ServusIE, "Servus",
         R"RE(https?://(?:www\.)?(?:servus(?:tv)?\.com/(?:(?:at|de)/p(?:age)?/?[^/]+|tv/videos)?|(?:servustv|pm-wissen)\.com/(?:[^/]+/)?v(?:ideos)?)/(?P<id>[aA]{2}-?\w+|\d+-\d+))RE")
    auto upper = [](std::string s) {
        std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) {
            return static_cast<char>(std::toupper(c));
        });
        return s;
    };
    std::string video_id = upper(match_id(url).value_or(""));
    auto resp = request_webpage(ctx.fetch, url, video_id);
    if (!resp) throw ExtractorError("Unable to download webpage");
    std::string webpage = resp->content;
    if (auto redirected = match_id(resp->final_url)) video_id = upper(*redirected);

    // next_data = merge_dicts(*traverse_obj(nextjs_v13,
    //     (..., 'featuredCollectionCards', lambda _, v: video_id == v['id'])))
    Value next_data = Value::object({});
    {
        Value flight = search_nextjs_v13_data(webpage, video_id, false, ctx.warn);
        std::vector<Value> cards;
        std::function<void(const Value&)> walk = [&](const Value& v) {
            if (v.is_object()) {
                const Value* fcc = jget(v, "featuredCollectionCards");
                if (fcc && fcc->is_array()) {
                    for (const auto& card : fcc->as_array()) {
                        if (card.is_object() &&
                            jstr(card, "id").value_or("") == video_id)
                            cards.push_back(card);
                    }
                }
                for (const auto& [k, child] : v.as_object()) walk(child);
            } else if (v.is_array()) {
                for (const auto& child : v.as_array()) walk(child);
            }
        };
        walk(flight);
        for (const auto& card : cards) next_data = merge_first(next_data, card);
    }

    auto video = ctx.json("https://api-player.redbull.com/tv", video_id, true,
                          std::string("Downloading video JSON"),
                          {{"videoId", video_id},
                           {"tenant", "stv"},
                           {"locale", "de"}});
    if (!video) throw ExtractorError("Unable to download video JSON");
    auto video_url = jstr(*video, "videoUrl");
    if (!video_url || !url_or_none(*video_url)) {
        // _report_errors
        std::vector<std::string> errors;
        const Value* pe = jget(*video, "playabilityErrors");
        if (pe && pe->is_array()) {
            for (const auto& e : pe->as_array())
                if (e.is_string()) errors.push_back(e.as_string());
        }
        if (errors.empty())
            throw ExtractorError(
                "No videoUrl and no information about errors");
        auto has = [&errors](const char* s) {
            return std::find(errors.begin(), errors.end(), s) != errors.end();
        };
        std::string message;
        const Value* details_root = jget(*video, "playabilityErrorDetails");
        if (has("FSK_BLOCKED")) {
            const Value* d =
                details_root ? jget(*details_root, "FSK_BLOCKED") : nullptr;
            std::string parts;
            char buf[64];
            if (d) {
                if (auto v = jint_opt(jget(*d, "minEveningHour"))) {
                    std::snprintf(buf, sizeof(buf), " from %02lld:00", *v);
                    parts += buf;
                }
                if (auto v = jint_opt(jget(*d, "maxMorningHour"))) {
                    std::snprintf(buf, sizeof(buf), " to %02lld:00", *v);
                    parts += buf;
                }
                if (auto v = jint_opt(jget(*d, "minAge"))) {
                    std::snprintf(buf, sizeof(buf), " (Minimum age %lld)", *v);
                    parts += buf;
                }
            }
            message = parts.empty()
                          ? "Blocked by FSK with unknown availability"
                          : "Only available" + parts;
        } else if (has("NOT_YET_AVAILABLE")) {
            std::optional<std::string> from;
            if (details_root) {
                const Value* d = jget(*details_root, "NOT_YET_AVAILABLE");
                if (d) from = jstr(*d, "availableFrom");
            }
            if (!from) from = jstr(*video, "currentSunrise");
            message = from ? "Only available from " + *from
                           : "Video not yet available with unknown "
                             "availability";
        } else {
            message = "Video unavailable: ";
            for (size_t i = 0; i < errors.size(); ++i) {
                if (i) message += ", ";
                message += errors[i];
            }
        }
        throw ExtractorError(message, true);
    }

    std::string ext = determine_ext(*video_url).value_or("unknown_video");
    Value formats = Value::array({});
    Value subtitles = Value::object({});
    if (ext == "m3u8") {
        M3u8Opts o;
        o.ext = std::string("mp4");
        o.m3u8_id = std::string("hls");
        auto [fmts, subs] =
            ctx.m3u8_formats_and_subtitles(*video_url, video_id, o);
        for (auto& f : fmts) formats.as_array().push_back(f);
        subtitles = subs;
    } else if (ext == "mpd") {
        ManifestOpts o;
        o.mpd_id = std::string("dash");
        auto [fmts, subs] =
            ctx.mpd_formats_and_subtitles(*video_url, video_id, o);
        for (auto& f : fmts) formats.as_array().push_back(f);
        subtitles = subs;
    } else {
        // Python: raise_no_formats(..., video_id=video_id) (expected).
        throw ExtractorError("Unsupported video URL extension \"" + ext + "\"",
                             true, "", video_id);
    }

    auto season = jstr(*video, "season");
    auto episode = jstr(*video, "chapter");
    auto season_number = rx_group_opt(ctx, {R"RE(Season (\d+))RE"},
                                      season.value_or(""), "season number");
    auto episode_number = rx_group_opt(ctx, {R"RE(Episode (\d+))RE"},
                                       episode.value_or(""), "episode number");
    std::optional<std::string> description;
    if (auto nd = jstr(next_data, "long_description")) {
        auto cleaned = clean_html(*nd);
        if (cleaned && !cleaned->empty()) description = cleaned;
    }
    if (!description) description = jstr(*video, "description");
    std::optional<std::string> thumbnail;
    if (auto poster = jstr(*video, "poster")) {
        if (url_or_none(*poster)) thumbnail = poster;
    }
    if (!thumbnail) thumbnail = og_search_thumbnail(webpage, nonfatal_opts(ctx));
    std::optional<long long> timestamp;
    if (auto sunrise = jstr(*video, "currentSunrise"))
        timestamp = unified_timestamp(*sunrise);

    Value out = Value::object({});
    out.set("id", Value(video_id));
    out.set("title", str_or_null(jstr(*video, "title")));
    out.set("description", str_or_null(description));
    out.set("thumbnail", str_or_null(thumbnail));
    out.set("duration",
            num_or_null(float_or_none(jval_or_null(video->find("duration")))));
    out.set("timestamp", ll_or_null(timestamp));
    out.set("series", str_or_null(jstr(*video, "label")));
    out.set("season", str_or_null(season));
    out.set("season_number",
            ll_or_null(season_number
                           ? int_or_none(Value(*season_number))
                           : std::nullopt));
    out.set("episode", str_or_null(episode));
    out.set("episode_number",
            ll_or_null(episode_number
                           ? int_or_none(Value(*episode_number))
                           : std::nullopt));
    out.set("formats", formats);
    out.set("subtitles", subtitles);
    // **traverse_obj(next_data, {title, duration}) then
    // **traverse_obj(next_data, ('product', {title, description, duration}))
    auto apply_overrides = [&out](const Value& src, bool with_description) {
        if (auto t = jstr(src, "title")) out.set("title", Value(*t));
        if (with_description) {
            if (auto d = jstr(src, "long_description"))
                out.set("description", Value(*d));
        }
        if (const Value* dur = jget(src, "duration")) {
            if (auto v = int_or_none(*dur, 1000))
                out.set("duration", Value(static_cast<double>(*v)));
        }
    };
    apply_overrides(next_data, false);
    if (const Value* product = jget(next_data, "product")) {
        if (product->is_object()) apply_overrides(*product, true);
    }
    return out;
IE_END

// ---- jtbc.py: JTBCIE / JTBCProgramIE ----
// Deviation: _GEO_COUNTRIES = ['KR'] (X-Forwarded-For) is not ported.

IE_CLASS(JTBCIE, "JTBC",
         R"RE(https?://(?:vod\.jtbc\.co\.kr/player/(?:program|clip)|tv\.jtbc\.co\.kr/(?:replay|trailer|clip)/pr\d+/pm\d+)/(?P<id>(?:ep|vo)\d+))RE")
    std::string display_id = match_id(url).value_or("");
    std::string video_id;
    if (starts_with(display_id, "vo")) {
        video_id = display_id;
        std::transform(video_id.begin(), video_id.end(), video_id.begin(),
                       [](unsigned char c) {
                           return static_cast<char>(std::toupper(c));
                       });
    } else {
        auto webpage = ctx.webpage(url, display_id);
        if (!webpage) throw ExtractorError("Unable to download webpage");
        video_id = rx_fatal(ctx, {R"RE(data-vod="(VO\d+)")RE"}, *webpage,
                            "vod id");
    }
    auto playback = ctx.json("https://api.jtbc.co.kr/vod/" + video_id,
                             video_id, true,
                             std::string("Downloading VOD playback data"));
    if (!playback) throw ExtractorError("Unable to download playback data");

    Value subtitles = Value::object({});
    if (const Value* tracks = jget(*playback, "tracks")) {
        if (tracks->is_array()) {
            for (const auto& sub : tracks->as_array()) {
                if (!sub.is_object()) continue;
                auto file = jstr(sub, "file");
                if (!file || file->empty()) continue;
                std::string label = jstr(sub, "label").value_or("und");
                Value entry = Value::object({{"url", Value(*file)}});
                Value arr = Value::array({});
                if (const Value* cur = subtitles.find(label)) {
                    if (cur->is_array()) arr = *cur;
                }
                arr.as_array().push_back(entry);
                subtitles.set(label, arr);
            }
        }
    }
    Value formats = Value::array({});
    if (const Value* sources = jget(*playback, "sources")) {
        const Value* hls = jget(*sources, "HLS");
        if (hls && hls->is_array()) {
            for (const auto& src : hls->as_array()) {
                if (!src.is_object()) continue;
                auto file = jstr(src, "file");
                if (!file || !url_or_none(*file)) continue;
                // re.sub(r'/playlist_pd\d+\.m3u8', '/playlist.m3u8', url)
                std::string stream_url = *file;
                {
                    const std::string marker = "/playlist_pd";
                    size_t pos = stream_url.find(marker);
                    if (pos != std::string::npos) {
                        size_t digit = pos + marker.size();
                        size_t end = digit;
                        while (end < stream_url.size() &&
                               std::isdigit(
                                   static_cast<unsigned char>(stream_url[end])))
                            ++end;
                        if (end > digit &&
                            stream_url.compare(end, 5, ".m3u8") == 0) {
                            stream_url = stream_url.substr(0, pos) +
                                         "/playlist.m3u8" +
                                         stream_url.substr(end + 5);
                        }
                    }
                }
                M3u8Opts o;
                o.fatal = false;
                for (auto& f : ctx.m3u8_formats(stream_url, video_id, o))
                    formats.as_array().push_back(f);
            }
        }
    }
    auto metadata = ctx.json("https://now-api.jtbc.co.kr/v1/vod/detail",
                             video_id, false,
                             std::string("Downloading mobile details"),
                             {{"vodFileId", video_id}});
    Value out = Value::object({});
    out.set("id", Value(video_id));
    out.set("display_id", Value(display_id));
    if (metadata) {
        if (const Value* detail = jget(*metadata, "vodDetail")) {
            if (detail->is_object()) {
                if (auto v = jstr(*detail, "vodTitleView"))
                    out.set("title", Value(*v));
                if (auto v = jstr(*detail, "programTitle"))
                    out.set("series", Value(*v));
                if (const Value* age = jget(*detail, "watchAge")) {
                    if (auto v = int_or_none(*age))
                        out.set("age_limit", Value(static_cast<double>(*v)));
                }
                if (auto bd = jstr(*detail, "broadcastDate")) {
                    std::string digits;
                    for (char c : *bd)
                        if (c != '.') digits += c;
                    if (digits.size() >= 8 &&
                        std::all_of(digits.begin(), digits.begin() + 8,
                                    [](unsigned char c) {
                                        return std::isdigit(c);
                                    }))
                        out.set("release_date", Value(digits.substr(0, 8)));
                }
                if (auto v = jstr(*detail, "episodeContents"))
                    out.set("description", Value(*v));
                if (auto v = jstr(*detail, "imgFileUrl")) {
                    if (url_or_none(*v)) out.set("thumbnail", Value(*v));
                }
            }
        }
    }
    out.set("duration",
            num_or_null(parse_duration(jval_or_null(playback->find("playTime")))));
    out.set("formats", formats);
    out.set("subtitles", subtitles);
    return out;
IE_END

IE_CLASS(JTBCProgramIE, "JTBC:program",
         R"RE(https?://(?:vod\.jtbc\.co\.kr/program|tv\.jtbc\.co\.kr/replay)/(?P<id>pr\d+)/(?:replay|pm\d+)/?(?:$|[?#]))RE")
    std::string program_id = match_id(url).value_or("");
    auto vod_list = ctx.json(
        "https://now-api.jtbc.co.kr/v1/vodClip/programHome/"
        "programReplayVodList",
        program_id, true, std::string("Downloading program replay list"),
        {{"programId", program_id}, {"rowCount", "10000"}});
    if (!vod_list) throw ExtractorError("Unable to download program list");
    Value entries = Value::array({});
    if (const Value* list = jget(*vod_list, "programReplayVodList")) {
        if (list->is_array()) {
            for (const auto& item : list->as_array()) {
                if (!item.is_object()) continue;
                auto episode_id = jstr_or_num(item, "episodeId");
                if (!episode_id) continue;
                entries.as_array().push_back(url_result(
                    "https://vod.jtbc.co.kr/player/program/" + *episode_id,
                    std::string("JTBC"), *episode_id));
            }
        }
    }
    return playlist_result(entries, program_id);
IE_END

// ---- substack.py: SubstackIE ----
// Deviation: _extract_embed_urls (custom-domain embed detection for the
// generic extractor) is not ported; there is no embed-url hook in the
// C++ base.

IE_CLASS(SubstackIE, "Substack",
         R"RE(https?://[\w-]+\.substack\.com/p/(?P<id>[\w-]+))RE")
    std::string display_id = match_id(url).value_or("");
    auto webpage = ctx.webpage(url, display_id);
    if (!webpage) throw ExtractorError("Unable to download webpage");
    // Python: _parse_json(_search_json(...)) — the search returns the
    // JSON string, which is parsed a second time.
    Value json_string = search_json(R"RE(window\._preloads\s*=\s*JSON\.parse\()RE",
                             *webpage, "json string", display_id, "",
                             R"RE("{(?s:.+)}")RE", true, std::nullopt,
                             [](const std::string& s) {
                                 return js_to_json(s);
                             },
                             ctx.warn);
    std::optional<Value> parsed;
    if (json_string.is_string())
        parsed = parse_json_ie(json_string.as_string(), display_id);
    if (!parsed) throw ExtractorError("Unable to extract post data");
    Value info = *parsed;
    const Value* post = jget(info, "post");
    if (!post || !post->is_object())
        throw ExtractorError("Unable to extract post data");

    std::string canonical_url = url;
    if (const Value* domain_info = jget(info, "domainInfo")) {
        if (auto domain = jstr(*domain_info, "customDomain")) {
            // urlparse(url)._replace(netloc=domain)
            size_t scheme_end = canonical_url.find("://");
            if (scheme_end != std::string::npos) {
                size_t path = canonical_url.find('/', scheme_end + 3);
                canonical_url = canonical_url.substr(0, scheme_end + 3) +
                                *domain +
                                (path == std::string::npos
                                     ? ""
                                     : canonical_url.substr(path));
            }
        }
    }

    std::string post_type = jstr(*post, "type").value_or("");
    Value formats = Value::array({});
    Value subtitles = Value::object({});
    if (post_type == "podcast") {
        std::string podcast_url = jstr(*post, "podcast_url").value_or("");
        Value fmt = Value::object({{"url", Value(podcast_url)}});
        if (!determine_ext(podcast_url, std::nullopt)) {
            // HEAD request; only the redirected URL's extension is kept.
            auto resp = request_webpage(ctx.fetch, podcast_url, display_id,
                                        std::string("Resolving podcast file "
                                                    "extension"),
                                        true);
            if (!resp)
                throw ExtractorError("Podcast URL is invalid");
            auto ext = determine_ext(resp->final_url);
            fmt.set("ext", str_or_null(ext));
        }
        formats.as_array().push_back(fmt);
    } else if (post_type == "video") {
        const Value* upload = jget(*post, "videoUpload");
        std::string video_id =
            upload ? jstr_or_num(*upload, "id").value_or("") : "";
        for (const char* video_format : {"hls", "mp4"}) {
            std::string video_url =
                urljoin(canonical_url,
                        "/api/v1/video/upload/" + video_id +
                            "/src?type=" + video_format)
                    .value_or(canonical_url);
            if (std::string(video_format) == "hls") {
                M3u8Opts o;
                o.ext = std::string("mp4");
                o.fatal = false;
                auto [fmts, subs] =
                    ctx.m3u8_formats_and_subtitles(video_url, video_id, o);
                for (auto& f : fmts) formats.as_array().push_back(f);
                subtitles = merge_subtitles({subtitles, subs});
            } else {
                formats.as_array().push_back(Value::object(
                    {{"url", Value(video_url)},
                     {"ext", Value(std::string(video_format))}}));
            }
        }
    } else {
        // Python: raise_no_formats (expected ExtractorError).
        throw ExtractorError("Page type \"" + post_type +
                                 "\" is not supported",
                             true);
    }

    Value out = Value::object({});
    out.set("id", str_or_null(str_or_none(jval_or_null(post->find("id")))));
    out.set("formats", formats);
    out.set("subtitles", subtitles);
    out.set("title", str_or_null(jstr(*post, "title")));
    out.set("description", str_or_null(jstr(*post, "description")));
    out.set("thumbnail", str_or_null(jstr(*post, "cover_image")));
    const Value* pub = jget(info, "pub");
    out.set("uploader",
            str_or_null(pub ? jstr(*pub, "name") : std::nullopt));
    out.set("uploader_id",
            str_or_null(str_or_none(
                jval_or_null(post->find("publication_id")))));
    out.set("webpage_url", Value(canonical_url));
    return out;
IE_END

// ---- loco.py: LocoIE ----
// Deviations: the access_token cookie cache (_get_cookie/_set_cookie) is
// not ported, so a fresh device token is requested on every extraction;
// DEVICE-ID is fixed instead of random; _CLIENT_SECRET is a placeholder
// (secret value omitted, see notes) and must be filled in from loco.py
// for the token request to succeed against the real API.

IE_CLASS(LocoIE, "Loco",
         R"RE(https?://(?:www\.)?loco\.com/(?P<type>streamers|stream)/(?P<id>[^/?#]+))RE")
    auto groups = match_valid_url(url).first;
    std::string video_type = groups.count("type") ? groups.at("type") : "";
    std::string video_id = groups.count("id") ? groups.at("id") : "";
    auto webpage = ctx.webpage(url, video_id);
    if (!webpage) throw ExtractorError("Unable to download webpage");

    // traverse_obj(nextjs_v13, (..., (None, 'ssrData'),
    //   ('liveStreamData', 'stream', 'liveStream'), {dict}, any, require))
    Value flight = search_nextjs_v13_data(*webpage, video_id, true, ctx.warn);
    const Value* stream = nullptr;
    {
        std::vector<const Value*> candidates;
        std::function<void(const Value&)> walk = [&](const Value& v) {
            if (v.is_object()) {
                for (const char* key :
                     {"liveStreamData", "stream", "liveStream"}) {
                    if (const Value* child = jget(v, key)) {
                        if (child->is_object()) candidates.push_back(child);
                    }
                }
                for (const auto& [k, child] : v.as_object()) walk(child);
            } else if (v.is_array()) {
                for (const auto& child : v.as_array()) walk(child);
            }
        };
        walk(flight);
        // The stream dict is the one carrying conf.hls / uid; prefer the
        // deepest such candidate (traverse_obj's `any` picks the first
        // dict that satisfies require(), which any dict does, but the
        // ssrData wrapper itself has no conf).
        for (const Value* c : candidates) {
            const Value* conf = jget(*c, "conf");
            if (conf && jstr(*conf, "hls")) {
                stream = c;
                break;
            }
        }
        if (!stream && !candidates.empty()) stream = candidates.front();
    }
    if (!stream) throw ExtractorError("Unable to extract stream info");
    Value stream_copy = stream->deep_copy();
    const Value* conf = jget(stream_copy, "conf");
    std::string hls_url = conf ? jstr(*conf, "hls").value_or("") : "";
    if (hls_url.empty())
        throw ExtractorError("Unable to extract stream info");

    // _get_access_token (cookie cache omitted, see above)
    std::optional<std::string> access_token;
    {
        const std::string client_id =
            "TlwKp1zmF6eKFpcisn3FyR18WkhcPkZtzwPVEEC3";
        const std::string client_secret = "REPLACE_WITH_CLIENT_SECRET";
        std::string body =
            "{\"platform\": 7, \"client_id\": \"" + client_id +
            "\", \"client_secret\": \"" + client_secret +
            "\", \"model\": \"Mozilla\", \"os_name\": \"Win32\", "
            "\"os_ver\": \"5.0 (Windows)\", \"app_ver\": \"5.0 (Windows)\"}";
        auto token_json = download_json(
            ctx.fetch, "https://api.getloconow.com/v3/user/device_profile/",
            video_id, std::string("Downloading access token"), false, body,
            {{"Content-Type", "application/json;charset=utf-8"},
             {"DEVICE-ID", "0123456789abcdef0123456789abcdeflive"},
             {"X-APP-LANG", "en"},
             {"X-APP-LOCALE", "en-US"},
             {"X-CLIENT-ID", client_id},
             {"X-CLIENT-SECRET", client_secret},
             {"X-PLATFORM", "7"}},
            {}, nullptr, ctx.warn);
        if (token_json) {
            if (auto token = jstr(*token_json, "access_token")) {
                // _is_jwt_expired: exp - now < 300
                Value payload = jwt_decode_hs256(*token);
                auto exp = jint_opt(jget(payload, "exp"));
                long long now = static_cast<long long>(std::time(nullptr));
                if (exp && *exp - now >= 300) access_token = token;
            }
        }
    }
    if (access_token) {
        // Video authorization; response body is unused (fatal=False).
        request_webpage(ctx.fetch, "https://drm.loco.com/v1/streams/playback/",
                        video_id,
                        std::string("Downloading video authorization"), false,
                        std::nullopt, {{"authorization", *access_token}},
                        {{"stream_uid",
                          jstr(stream_copy, "uid").value_or("")}});
    }

    Value formats = Value::array({});
    for (auto& f : ctx.m3u8_formats(hls_url, video_id))
        formats.as_array().push_back(f);
    Value out = Value::object({});
    out.set("formats", formats);
    out.set("id", Value(video_id));
    out.set("is_live", Value(video_type == "streamers"));
    auto set_str = [&out, &stream_copy](const char* key, const char* src) {
        if (auto v = jstr(stream_copy, src)) out.set(key, Value(*v));
    };
    auto set_int = [&out, &stream_copy](const char* key, const char* src,
                                        double scale = 1) {
        if (const Value* v = jget(stream_copy, src)) {
            if (auto n = int_or_none(*v, scale))
                out.set(key, Value(static_cast<double>(*n)));
        }
    };
    set_str("title", "title");
    set_str("series", "game_name");
    set_str("uploader_id", "user_uid");
    set_str("channel", "alias");
    set_str("description", "description");
    set_int("concurrent_view_count", "viewersCurrent");
    set_int("view_count", "total_views");
    if (auto thumb = jstr(stream_copy, "thumbnail_url_small")) {
        if (url_or_none(*thumb)) out.set("thumbnail", Value(*thumb));
    }
    set_int("like_count", "likes");
    if (const Value* tags = jget(stream_copy, "tags")) {
        if (tags->is_array()) {
            Value arr = Value::array({});
            for (const auto& t : tags->as_array())
                if (t.is_string()) arr.as_array().push_back(t);
            out.set("tags", arr);
        }
    }
    set_int("timestamp", "started_at", 1000);
    set_int("modified_timestamp", "updated_at", 1000);
    set_int("comment_count", "comments_count");
    set_int("channel_follower_count", "followers_count");
    set_int("duration", "duration");
    return out;
IE_END

// ---- group28 part4 ----
// ---- murrtube.py: MurrtubeIE / MurrtubeUserIE ----
// MurrtubeUserIE is _WORKING=False upstream; registered anyway (group27
// Europa precedent: no GenericIE fallback in the C++ port).

IE_CLASS(MurrtubeIE, "Murrtube",
         R"RE((?:murrtube:|https?://murrtube\.net/(?:v/|videos/(?P<slug>[a-z0-9-]+?)-))(?P<id>[A-Z0-9]{4}|[a-f0-9]{8}-[a-f0-9]{4}-[a-f0-9]{4}-[a-f0-9]{4}-[a-f0-9]{12}))RE")
    std::string video_id = match_id(url).value_or("");
    // Python: _match_id returns only the id group, so this never fires;
    // kept for fidelity.
    if (starts_with(video_id, "murrtube:"))
        throw ExtractorError("Support for murrtube: prefix URLs is broken");
    // _real_initialize (age-check cookie), inlined: Python runs it once
    // per extractor instance, here it runs per extract (no initialize
    // hook in the C++ base).
    {
        auto homepage = ctx.webpage("https://murrtube.net", std::nullopt);
        if (!homepage) throw ExtractorError("Unable to download homepage");
        std::vector<std::pair<std::string, std::vector<std::string>>> params;
        Value inputs = hidden_inputs(*homepage);
        if (inputs.is_object()) {
            for (const auto& [k, v] : inputs.as_object())
                if (v.is_string()) params.push_back({k, {v.as_string()}});
        }
        auto bytes = urlencode_postdata(params);
        std::string body(bytes.begin(), bytes.end());
        download_webpage(ctx.fetch, "https://murrtube.net/accept_age_check",
                         std::nullopt, std::nullopt, true, body);
    }
    auto video_page = ctx.webpage(url, video_id);
    if (!video_page) throw ExtractorError("Unable to download webpage");
    auto video_html = get_element_html_by_id("video", *video_page);
    if (!video_html) throw ExtractorError("Unable to extract video element");
    Value video_attrs = extract_attributes(*video_html);
    auto data_url = jstr(video_attrs, "data-url");
    if (!data_url) throw ExtractorError("Unable to extract playlist URL");
    // Python: update_url(data_url, query=None).
    std::string playlist = *data_url;
    if (auto q = playlist.find('?'); q != std::string::npos)
        playlist = playlist.substr(0, q);
    video_id = rx_fatal(ctx, {R"RE(/([\da-f]+)/index.m3u8)RE"}, playlist, "video id");
    auto extract_count = [&](const std::string& name) -> Value {
        auto m = rx_opt(ctx, {R"RE(([\d,]+)\s+<span[^>]*>)RE" + name + "</span>"},
                        *video_page, name);
        if (!m) return Value();
        return ll_or_null(parse_count(*m));
    };
    Value out = Value::object({});
    out.set("id", Value(video_id));
    auto og_title = og_search_title(*video_page);
    out.set("title", og_title ? Value(remove_end(*og_title, " - Murrtube")) : Value());
    out.set("age_limit", Value(18.0));
    Value formats = Value::array({});
    {
        M3u8Opts o;
        o.ext = std::string("mp4");
        for (auto& f : ctx.m3u8_formats(playlist, video_id, o))
            formats.as_array().push_back(f);
    }
    out.set("formats", formats);
    out.set("description",
            str_or_null(og_search_description(*video_page, nonfatal_opts(ctx))));
    std::optional<std::string> thumbnail =
        og_search_thumbnail(*video_page, nonfatal_opts(ctx));
    if (thumbnail) {
        if (auto q = thumbnail->find('?'); q != std::string::npos)
            thumbnail = thumbnail->substr(0, q);
        if (thumbnail->empty()) thumbnail = std::nullopt;
    }
    out.set("thumbnail", str_or_null(thumbnail));
    // Python: clean_html(get_element_by_class('pl-1 is-size-6
    // has-text-lighter', page)). The C++ get_element_by_class matches a
    // single class token, so the full class sequence is matched by
    // regex here instead.
    std::optional<std::string> uploader;
    if (auto el = rx_opt(ctx,
                         {R"RE(class=["'][^"']*pl-1 is-size-6 has-text-lighter[^"']*["'][^>]*>(.+?)</)RE"},
                         *video_page, "uploader"))
        uploader = clean_html(*el);
    out.set("uploader", str_or_null(uploader));
    out.set("view_count", extract_count("Views"));
    out.set("like_count", extract_count("Likes"));
    out.set("comment_count", extract_count("Comments"));
    return out;
IE_END

IE_CLASS(MurrtubeUserIE, "MurrtubeUser",
         R"RE(https?://murrtube\.net/(?P<id>[^/]+)$)RE")
    std::string username = match_id(url).value_or("");
    auto json_escape = [](const std::string& s) {
        std::string out;
        for (char c : s) {
            if (c == '"' || c == '\\') out += '\\';
            out += c;
        }
        return out;
    };
    // Python: _download_gql. Returns the 'data' object.
    auto download_gql = [&](const std::string& body) -> Value {
        auto result = download_json(ctx.fetch, "https://murrtube.net/graphql",
                                    username, std::nullopt, true, body,
                                    {{"Content-Type", "application/json"}}, {},
                                    nullptr, ctx.warn);
        if (!result) throw ExtractorError("Unable to download GraphQL data");
        const Value* data = jget(*result, "data");
        if (!data || data->is_null())
            throw ExtractorError("Unable to extract GraphQL data");
        return *data;
    };
    Value data = download_gql(
        "{\"operationName\":\"User\",\"variables\":{\"id\":\"" +
        json_escape(username) +
        "\"},\"query\":\"query User($id: ID!) {\\n  user(id: $id) {\\n    id\\n"
        "    __typename\\n  }\\n}\"}");
    const Value* user = jget(data, "user");
    std::string user_id;
    if (user) user_id = jstr_or_num(*user, "id").value_or("");
    // Python: OnDemandPagedList (lazy). The C++ port fetches pages
    // eagerly until a short page, which materializes the same entries.
    Value entries = Value::array({});
    for (int page = 0;; ++page) {
        Value page_data = download_gql(
            "{\"operationName\":\"Media\",\"variables\":{\"limit\":10,\"offset\":" +
            std::to_string(page * 10) +
            ",\"sort\":\"latest\",\"userId\":\"" + json_escape(user_id) +
            "\"},\"query\":\"query Media($q: String, $sort: String, $userId: ID, "
            "$offset: Int!, $limit: Int!) {\\n  media(q: $q, sort: $sort, "
            "userId: $userId, offset: $offset, limit: $limit) {\\n    id\\n"
            "    __typename\\n  }\\n}\"}");
        const Value* media = jget(page_data, "media");
        if (!media || !media->is_array())
            throw ExtractorError("Failed to retrieve video list for page " +
                                 std::to_string(page + 1));
        for (const auto& entry : media->as_array()) {
            auto entry_id = jstr_or_num(entry, "id");
            if (!entry_id) continue;
            entries.as_array().push_back(
                url_result("murrtube:" + *entry_id, std::string("Murrtube")));
        }
        if (media->as_array().size() < 10) break;
    }
    return playlist_result(entries, username);
IE_END

// ---- onsen.py: OnsenIE ----
// Deviation: netrc login (_perform_login) is not ported (no credential
// flow); premium programs raise the expected login-style error below.

IE_CLASS(OnsenIE, "Onsen",
         R"RE(https?://(?:(?:share|www)\.)onsen\.ag/program/(?P<id>[^/?#]+))RE")
    std::string program_id = match_id(url).value_or("");
    std::optional<Value> programs;
    try {
        programs = ctx.json("https://www.onsen.ag/web_api/programs/" + program_id,
                            program_id, true, std::nullopt, {},
                            {{"X-Client", "onsen-web"}});
    } catch (const ExtractorError&) {
        // Python maps only an HTTP 404 to 'Invalid URL'; the C++ fetcher
        // does not surface status codes, so any download failure is
        // reported the same way.
        throw ExtractorError("Invalid URL", true);
    }
    if (!programs) throw ExtractorError("Invalid URL", true);
    auto encoded_id = [](const std::string& raw) {
        std::string b64 = base64_encode_bytes(
            std::vector<uint8_t>(raw.begin(), raw.end()));
        for (auto& c : b64) {
            if (c == '+') c = '-';
            else if (c == '/') c = '_';
        }
        return b64;
    };
    QueryParams query = parse_qs(url);
    const std::vector<std::string>* c_param = query.get("c");
    const Value* contents = jget(*programs, "contents");
    if (!c_param || c_param->empty()) {
        Value entries = Value::array({});
        if (contents && contents->is_array()) {
            for (const auto& program : contents->as_array()) {
                auto pid = jstr_or_num(program, "id");
                if (!pid) continue;
                entries.as_array().push_back(url_result(
                    update_url_query(url, {{"c", {encoded_id(*pid)}}}),
                    std::string("Onsen"), pid));
            }
        }
        std::optional<std::string> title;
        const Value* program_info = jget(*programs, "program_info");
        if (program_info) {
            if (auto t = jstr(*program_info, "title")) title = clean_html(*t);
        }
        return playlist_result(entries, program_id, title);
    }
    std::string raw_id;
    {
        std::string b64 = c_param->back();
        for (auto& ch : b64) {
            if (ch == '-') ch = '+';
            else if (ch == '_') ch = '/';
        }
        while (b64.size() % 4) b64 += '=';
        try {
            raw_id = base64_decode_str(b64);
        } catch (const std::exception&) {
            throw ExtractorError("Unable to decode program id");
        }
    }
    const Value* program = nullptr;
    if (contents && contents->is_array()) {
        for (const auto& p : contents->as_array()) {
            auto pid = jstr_or_num(p, "id");
            if (pid && *pid == raw_id) {
                program = &p;
                break;
            }
        }
    }
    if (!program)
        throw ExtractorError("This program is no longer available", true);
    std::optional<std::string> m3u8_url;
    if (auto s = jstr(*program, "streaming_url")) m3u8_url = url_or_none(*s);
    if (!m3u8_url)
        throw ExtractorError(
            "This program is only available for premium supporters", true);
    std::string display_id = encoded_id(
        jstr_or_num(*program, "id").value_or(raw_id));
    auto date_str = rx_opt(ctx, {program_id + R"RE(0?(\d{6}))RE"}, *m3u8_url,
                           "date string");
    Value out = Value::object({});
    out.set("display_id", Value(display_id));
    Value formats = Value::array({});
    for (auto& f : ctx.m3u8_formats(*m3u8_url, raw_id))
        formats.as_array().push_back(f);
    out.set("formats", formats);
    out.set("http_headers",
            Value::object({{"Referer", Value("https://www.onsen.ag/")}}));
    const std::vector<std::string>* t_param = query.get("t");
    out.set("section_start",
            ll_or_null(int_or_none(Value(t_param && !t_param->empty()
                                             ? t_param->back()
                                             : std::string("0")))));
    out.set("upload_date",
            date_str ? Value("20" + *date_str) : Value());
    out.set("webpage_url", Value("https://www.onsen.ag/program/" + program_id +
                                 "?c=" + display_id));
    if (auto pid = jstr_or_num(*program, "id")) out.set("id", Value(*pid));
    if (auto t = jstr(*program, "title")) {
        if (auto c = clean_html(*t)) out.set("title", Value(*c));
    }
    if (auto mt = jstr_or_num(*program, "media_type"))
        out.set("media_type", Value(*mt));
    if (auto poster = jstr(*program, "poster_image_url")) {
        if (auto u = url_or_none(*poster)) {
            std::string thumb = *u;
            if (auto q = thumb.find('?'); q != std::string::npos)
                thumb = thumb.substr(0, q);
            out.set("thumbnail", Value(thumb));
        }
    }
    // cast: performers + the program's guests, names only.
    Value cast = Value::array({});
    auto add_cast = [&cast](const Value* list) {
        if (!list || !list->is_array()) return;
        for (const auto& person : list->as_array()) {
            if (auto name = jstr_or_num(person, "name"))
                if (!name->empty()) cast.as_array().push_back(Value(*name));
        }
    };
    add_cast(jget(*programs, "performers"));
    add_cast(jget(*program, "guests"));
    out.set("cast", cast);
    if (auto dir = jstr_or_num(*programs, "directory_name"))
        out.set("series_id", Value(*dir));
    const Value* program_info = jget(*programs, "program_info");
    if (program_info) {
        if (auto d = jstr(*program_info, "description")) {
            if (auto c = clean_html(*d); c && !c->empty())
                out.set("description", Value(*c));
        }
        if (auto t = jstr(*program_info, "title")) {
            if (auto c = clean_html(*t)) out.set("series", Value(*c));
        }
        Value tags = Value::array({});
        const Value* hashtag_list = jget(*program_info, "hashtag_list");
        if (hashtag_list && hashtag_list->is_array()) {
            for (const auto& tag : hashtag_list->as_array()) {
                if (tag.is_string() && !tag.as_string().empty())
                    tags.as_array().push_back(tag);
                else if (tag.is_number())
                    tags.as_array().push_back(Value(value_to_string(tag)));
            }
        }
        out.set("tags", tags);
    }
    return out;
IE_END

// ---- sbs.py: SBSIE ----

IE_CLASS(SBSIE, "SBS",
         R"RE(https?://(?:www\.)?sbs\.com\.au/(?:ondemand(?:/video/(?:single/)?|/(?:movie|tv-program)/[^/]+/|/(?:tv|news)-series/(?:[^/]+/){3}|.*?\bplay=|/watch/)|news/(?:embeds/)?video/)(?P<id>[0-9]+))RE")
    std::string video_id = match_id(url).value_or("");
    const std::string player_api = "https://www.sbs.com.au/api/v3";
    ManifestDeps deps;
    deps.fetch = ctx.fetch;
    deps.warn = ctx.warn;
    auto [formats, subtitles] = extract_smil_formats_and_subtitles(
        ctx.fetch,
        update_url_query(player_api + "/video_smil", {{"id", {video_id}}}),
        video_id, deps, ManifestOpts{});
    if (formats.empty()) {
        // Python checks the x-error-reason response header for
        // 'geo-blocked' and raises GeoRestricted; FetchResult carries
        // no headers, so only the no-formats error is ported.
        request_webpage(ctx.fetch, "https://sbs-vod-prod-01.akamaized.net/",
                        video_id, std::nullopt, false);
        throw ExtractorError("No formats are available", true, "", video_id);
    }
    Value media = Value::object({});
    if (auto stream = ctx.json(player_api + "/video_stream", video_id, false,
                               std::nullopt,
                               {{"id", video_id}, {"context", "tv"}})) {
        const Value* video_object = jget(*stream, "video_object");
        if (video_object && video_object->is_object()) media = *video_object;
    }
    bool media_empty = media.as_object().empty();
    if (auto catalogue = ctx.json(
            "https://catalogue.pr.sbsod.com/mpx-media/" + video_id, video_id,
            media_empty)) {
        if (catalogue->is_object()) {
            for (const auto& [k, v] : catalogue->as_object()) media.set(k, v);
        }
    }
    auto trav_str = [](const Value* v) -> std::optional<std::string> {
        if (!v || v->is_null()) return std::nullopt;
        if (v->is_string()) return v->as_string();
        if (v->is_bool()) return v->as_bool() ? "True" : "False";
        if (v->is_number()) return value_to_string(*v);
        return std::nullopt;
    };
    const Value* part_of_series = jget(media, "partOfSeries");
    if (part_of_series && part_of_series->is_object())
        media.set("epName", str_or_null(trav_str(jget(media, "title"))));
    // Forced subtitles get a '-forced' language suffix.
    Value fixed_subtitles = Value::object({});
    if (subtitles.is_object()) {
        for (const auto& [lang, subs] : subtitles.as_object()) {
            if (!subs.is_array()) continue;
            for (const auto& sub : subs.as_array()) {
                std::string fixed_lang = lang;
                auto sub_url = jstr(sub, "url").value_or("");
                std::string lower = sub_url;
                std::transform(lower.begin(), lower.end(), lower.begin(),
                               [](unsigned char c) { return std::tolower(c); });
                const std::string suffix = "_fe.vtt";
                if (lower.size() >= suffix.size() &&
                    lower.compare(lower.size() - suffix.size(), suffix.size(),
                                  suffix) == 0)
                    fixed_lang += "-forced";
                Value arr = Value::array({});
                if (const Value* cur = fixed_subtitles.find(fixed_lang);
                    cur && cur->is_array())
                    arr = *cur;
                arr.as_array().push_back(sub);
                fixed_subtitles.set(fixed_lang, arr);
            }
        }
    }
    Value out = Value::object({});
    out.set("id", Value(video_id));
    auto set_str = [&](const char* key, const Value* v) {
        if (auto s = trav_str(v)) out.set(key, Value(*s));
    };
    set_str("title", jget(media, "name"));
    set_str("description", jget(media, "description"));
    const Value* taxonomy = jget(media, "taxonomy");
    const Value* channel = taxonomy ? jget(*taxonomy, "channel") : nullptr;
    set_str("channel", channel ? jget(*channel, "name") : nullptr);
    set_str("series",
            (part_of_series && part_of_series->is_object())
                ? jget(*part_of_series, "name")
                : jget(media, "seriesTitle"));
    if (!out.find("series")) set_str("series", jget(media, "seriesTitle"));
    set_str("series_id",
            (part_of_series && part_of_series->is_object())
                ? jget(*part_of_series, "uuid")
                : jget(media, "seriesID"));
    if (!out.find("series_id")) set_str("series_id", jget(media, "seriesID"));
    if (const Value* v = jget(media, "seasonNumber"))
        out.set("season_number", ll_or_null(int_or_none(*v)));
    set_str("episode", jget(media, "epName"));
    if (const Value* v = jget(media, "episodeNumber"))
        out.set("episode_number", ll_or_null(int_or_none(*v)));
    {
        const Value* date = jget(media, "datePublished");
        if (!date || !date->is_string()) {
            const Value* publication = jget(media, "publication");
            date = publication ? jget(*publication, "startDate") : nullptr;
        }
        if (date && date->is_string())
            out.set("timestamp", ll_or_null(parse_iso8601(date->as_string())));
    }
    if (const Value* v = jget(media, "releaseYear"))
        out.set("release_year", ll_or_null(int_or_none(*v)));
    if (const Value* v = jget(media, "duration")) {
        auto dur = float_or_none(*v);
        if (!dur) dur = parse_duration(*v);
        out.set("duration", num_or_null(dur));
    }
    if (const Value* v = jget(media, "liveStream")) {
        bool live = (v->is_bool() && v->as_bool()) ||
                    (v->is_number() && v->as_number() != 0) ||
                    (v->is_string() && !v->as_string().empty());
        out.set("is_live", Value(live));
    }
    {
        auto rating = trav_str(jget(media, "classificationID"));
        if (!rating) rating = trav_str(jget(media, "contentRating"));
        if (rating) {
            std::string upper = *rating;
            std::transform(upper.begin(), upper.end(), upper.begin(),
                           [](unsigned char c) { return std::toupper(c); });
            static const std::map<std::string, int> guidelines = {
                {"P", 0}, {"C", 7}, {"G", 0}, {"PG", 0},
                {"M", 14}, {"MA15+", 15}, {"MAV15+", 15}, {"R18+", 18}};
            auto it = guidelines.find(upper);
            if (it != guidelines.end())
                out.set("age_limit", Value(static_cast<double>(it->second)));
        }
    }
    // Python's categories traverse path, as written, collects the
    // 'name' of every top-level dict value in media (the genres /
    // taxonomy branches yield dicts/lists that {str} drops); replicated
    // verbatim rather than the presumably intended genres+taxonomy.
    Value categories = Value::array({});
    for (const auto& [k, v] : media.as_object()) {
        if (!v.is_object()) continue;
        auto name = trav_str(jget(v, "name"));
        if (!name) continue;
        bool dup = false;
        for (const auto& c : categories.as_array())
            if (c.is_string() && c.as_string() == *name) dup = true;
        if (!dup) categories.as_array().push_back(Value(*name));
    }
    out.set("categories", categories);
    Value tags = Value::array({});
    auto add_tags = [&](const Value* list) {
        if (!list || !list->is_array()) return;
        for (const auto& t : list->as_array())
            if (auto s = trav_str(&t)) tags.as_array().push_back(Value(*s));
    };
    add_tags(jget(media, "consumerAdviceTexts"));
    const Value* certification = jget(media, "sbsSubCertification");
    add_tags(certification ? jget(*certification, "consumerAdvice") : nullptr);
    out.set("tags", tags);
    Value thumbnails = Value::array({});
    const Value* thumbs = jget(media, "thumbnails");
    if (thumbs && thumbs->is_array()) {
        for (const auto& thumb : thumbs->as_array()) {
            auto content_url = jstr(thumb, "contentUrl");
            if (!content_url || !url_or_none(*content_url)) continue;
            Value t = Value::object({});
            if (auto name = trav_str(jget(thumb, "name")))
                t.set("id", Value(*name));
            t.set("url", Value(*content_url));
            if (const Value* w = jget(thumb, "width"))
                t.set("width", ll_or_null(int_or_none(*w)));
            if (const Value* h = jget(thumb, "height"))
                t.set("height", ll_or_null(int_or_none(*h)));
            thumbnails.as_array().push_back(t);
        }
    }
    out.set("thumbnails", thumbnails);
    Value formats_arr = Value::array({});
    for (auto& f : formats) formats_arr.as_array().push_back(f);
    out.set("formats", formats_arr);
    out.set("subtitles", fixed_subtitles);
    out.set("uploader", Value("SBSC"));
    return out;
IE_END

// ---- picarto.py: PicartoIE / PicartoVodIE ----
// PicartoIE.suitable() excludes PicartoVodIE URLs; the _VALID_URL
// patterns do not actually overlap (live requires end/?/# after the
// channel), so no suitable() override is needed in the port.

IE_CLASS(PicartoIE, "Picarto",
         R"RE(https?://(?:www.)?picarto\.tv/(?P<id>[^/#?]+)/?(?:$|[?#]))RE")
    std::string channel_id = match_id(url).value_or("");
    std::string query = "{\n  channel(name: \"" + channel_id +
                        "\") {\n    adult\n    id\n    online\n    stream_name\n"
                        "    title\n  }\n  getLoadBalancerUrl(channel_name: \"" +
                        channel_id + "\") {\n    url\n  }\n}";
    auto response = ctx.json("https://ptvintern.picarto.tv/ptvapi", channel_id,
                             true, std::nullopt, {{"query", query}},
                             {{"Accept", "*/*"},
                              {"Content-Type", "application/json"}});
    if (!response) throw ExtractorError("Unable to download channel data");
    const Value* data = jget(*response, "data");
    const Value* metadata = data ? jget(*data, "channel") : nullptr;
    if (!metadata || !metadata->is_object())
        throw ExtractorError("Unable to extract channel data");
    const Value* online = jget(*metadata, "online");
    if (online && online->is_number() && online->as_number() == 0)
        throw ExtractorError("Stream is offline", true);
    const Value* load_balancer = data ? jget(*data, "getLoadBalancerUrl") : nullptr;
    auto lb_url = load_balancer ? jstr(*load_balancer, "url") : std::nullopt;
    auto stream_name = jstr(*metadata, "stream_name");
    if (!lb_url || !stream_name)
        throw ExtractorError("Unable to extract load balancer URL");
    // Python: update_url(lb_url, scheme='https').
    std::string lb = *lb_url;
    if (starts_with(lb, "http://")) lb = "https://" + lb.substr(7);
    else if (starts_with(lb, "//")) lb = "https:" + lb;
    auto cdn_data = ctx.json(lb + "/stream/json_" + *stream_name + ".js",
                             channel_id);
    if (!cdn_data) throw ExtractorError("Unable to download load balancing info");
    Value formats = Value::array({});
    const Value* sources = jget(*cdn_data, "source");
    if (sources && sources->is_array()) {
        for (const auto& source : sources->as_array()) {
            auto source_url = jstr(source, "url");
            if (!source_url || source_url->empty()) continue;
            auto source_type = jstr(source, "type").value_or("");
            if (source_type == "html5/application/vnd.apple.mpegurl") {
                M3u8Opts o;
                o.ext = std::string("mp4");
                o.m3u8_id = std::string("hls");
                o.fatal = false;
                for (auto& f : ctx.m3u8_formats(*source_url, channel_id, o))
                    formats.as_array().push_back(f);
            } else if (source_type == "html5/video/mp4") {
                formats.as_array().push_back(
                    Value::object({{"url", Value(*source_url)}}));
            }
        }
    }
    Value out = Value::object({});
    out.set("id", Value(channel_id));
    out.set("title", str_or_null(strip_or_none(
                         jval_or_null(jget(*metadata, "title")))));
    out.set("is_live", Value(true));
    out.set("channel", Value(channel_id));
    out.set("channel_id", jval_or_null(jget(*metadata, "id")));
    out.set("channel_url", Value("https://picarto.tv/" + channel_id));
    const Value* adult = jget(*metadata, "adult");
    if (!adult || adult->is_null()) {
        out.set("age_limit", Value());
    } else {
        bool mature = adult->is_bool() && adult->as_bool();
        out.set("age_limit", Value(mature ? 18.0 : 0.0));
    }
    out.set("formats", formats);
    return out;
IE_END

IE_CLASS(PicartoVodIE, "PicartoVod",
         R"RE(https?://(?:www\.)?picarto\.tv/(?:videopopout|\w+(?:/profile)?/videos)/(?P<id>[^/?#&]+))RE")
    std::string video_id = match_id(url).value_or("");
    std::string query = "{\n  video(id: \"" + video_id +
                        "\") {\n    id\n    title\n    adult\n    file_name\n"
                        "    video_recording_image_url\n    channel {\n"
                        "      name\n    }\n  }\n}";
    auto response = ctx.json("https://ptvintern.picarto.tv/ptvapi", video_id,
                             true, std::nullopt, {{"query", query}},
                             {{"Accept", "*/*"},
                              {"Content-Type", "application/json"}});
    if (!response) throw ExtractorError("Unable to download video data");
    const Value* data = jget(*response, "data");
    const Value* video = data ? jget(*data, "video") : nullptr;
    if (!video || !video->is_object())
        throw ExtractorError("Unable to extract video data");
    auto file_name = jstr(*video, "file_name");
    auto image_url = jstr(*video, "video_recording_image_url");
    if (!file_name || !image_url)
        throw ExtractorError("Unable to extract video file name");
    std::string netloc = *image_url;
    if (auto scheme = netloc.find("://"); scheme != std::string::npos)
        netloc = netloc.substr(scheme + 3);
    if (auto slash = netloc.find('/'); slash != std::string::npos)
        netloc = netloc.substr(0, slash);
    Value formats = Value::array({});
    {
        M3u8Opts o;
        o.ext = std::string("mp4");
        o.m3u8_id = std::string("hls");
        for (auto& f : ctx.m3u8_formats("https://" + netloc + "/stream/hls/" +
                                            *file_name + "/index.m3u8",
                                        video_id, o))
            formats.as_array().push_back(f);
    }
    Value out = Value::object({});
    out.set("id", Value(video_id));
    if (auto id = jstr_or_num(*video, "id")) out.set("id", Value(*id));
    if (auto title = jstr(*video, "title"))
        out.set("title", Value(trim_ws(*title)));
    out.set("thumbnail", Value(*image_url));
    const Value* channel = jget(*video, "channel");
    if (channel) {
        if (auto name = jstr_or_num(*channel, "name"))
            out.set("channel", Value(*name));
    }
    if (const Value* adult = jget(*video, "adult")) {
        bool mature = (adult->is_bool() && adult->as_bool()) ||
                      (adult->is_number() && adult->as_number() != 0) ||
                      (adult->is_string() && !adult->as_string().empty());
        out.set("age_limit", Value(mature ? 18.0 : 0.0));
    }
    out.set("formats", formats);
    return out;
IE_END

// ---- qdance.py: QDanceIE ----
// Deviation: the cookie/login gate (_real_initialize, _perform_login,
// token refresh in _get_auth) is not ported (no credential flow); the
// stream API is called without an Authorization header, so content the
// account cannot access surfaces as the API's 'unauthorized' error.

IE_CLASS(QDanceIE, "QDance",
         R"RE(https?://(?:www\.)?q-dance\.com/network/(?:library|live)/(?P<id>[\w-]+))RE")
    std::string video_id = match_id(url).value_or("");
    auto webpage = ctx.webpage(url, video_id);
    if (!webpage) throw ExtractorError("Unable to download webpage");
    // Python: _search_nuxt_data(webpage, video_id, traverse=('data', 0, 'data'));
    // the C++ helper returns data[0], so descend into its 'data' here.
    Value nuxt = search_nuxt_data(*webpage, video_id);
    const Value* data_ptr = jget(nuxt, "data");
    Value data = (data_ptr && data_ptr->is_object()) ? *data_ptr : nuxt;
    auto trav_str = [](const Value* v) -> std::optional<std::string> {
        if (!v || v->is_null()) return std::nullopt;
        if (v->is_string()) return v->as_string();
        if (v->is_bool()) return v->as_bool() ? "True" : "False";
        if (v->is_number()) return value_to_string(*v);
        return std::nullopt;
    };
    Value info = Value::object({});
    if (auto t = jstr(data, "title")) info.set("title", Value(trim_ws(*t)));
    if (auto d = jstr(data, "description"))
        info.set("description", Value(trim_ws(*d)));
    if (auto slug = trav_str(jget(data, "slug")))
        info.set("display_id", Value(*slug));
    if (auto thumb = jstr(data, "thumbnail")) {
        if (auto u = url_or_none(*thumb)) info.set("thumbnail", Value(*u));
    }
    if (const Value* dur = jget(data, "durationInSeconds")) {
        if (auto d = int_or_none(*dur); d && *d != 0)
            info.set("duration", ll_or_null(d));
    }
    {
        const Value* subscription = jget(data, "subscription");
        long long level = 0;
        if (subscription) {
            if (const Value* lv = jget(*subscription, "level"))
                level = int_or_none(*lv).value_or(0);
        }
        if (auto avail = availability(std::nullopt, level >= 20, level >= 15,
                                      true))
            info.set("availability", Value(*avail));
    }
    bool is_live = false;
    if (auto type = jstr(data, "type")) {
        std::string lower = *type;
        std::transform(lower.begin(), lower.end(), lower.begin(),
                       [](unsigned char c) { return std::tolower(c); });
        is_live = lower == "live";
        info.set("is_live", Value(is_live));
    }
    {
        Value artists = Value::array({});
        const Value* acts = jget(data, "acts");
        if (acts && acts->is_array()) {
            for (const auto& act : acts->as_array())
                if (auto s = trav_str(&act))
                    artists.as_array().push_back(Value(*s));
        }
        info.set("artist", artists);
    }
    const Value* event = jget(data, "event");
    if (event) {
        if (auto t = jstr(*event, "title"))
            info.set("series", Value(trim_ws(*t)));
        if (auto id = jstr_or_num(*event, "id"))
            info.set("series_id", Value(*id));
    }
    const Value* edition = jget(data, "eventEdition");
    if (edition) {
        if (auto t = jstr(*edition, "title"))
            info.set("season", Value(trim_ws(*t)));
        if (auto id = jstr_or_num(*edition, "id"))
            info.set("season_id", Value(*id));
    }
    const Value* pubnub = jget(data, "pubnub");
    if (pubnub) {
        if (auto name = trav_str(jget(*pubnub, "channelName")))
            info.set("channel_id", Value(*name));
    }
    auto stream = ctx.json(
        "https://dc9h6qmsoymbq.cloudfront.net/api/content/videos/" + video_id +
            "/url",
        video_id);
    if (!stream) throw ExtractorError("Unable to download stream data");
    std::optional<std::string> m3u8_url;
    const Value* stream_data = jget(*stream, "data");
    if (stream_data) {
        if (auto u = jstr(*stream_data, "url")) m3u8_url = url_or_none(*u);
    }
    if (!m3u8_url) {
        const Value* error = jget(*stream, "error");
        auto code = error ? jstr(*error, "code") : std::nullopt;
        if (code && *code == "unauthorized")
            throw ExtractorError(
                "Your account does not have access to this content", true);
    }
    Value formats = Value::array({});
    if (m3u8_url) {
        M3u8Opts o;
        o.fatal = false;
        o.live = true;
        for (auto& f : ctx.m3u8_formats(*m3u8_url, video_id, o))
            formats.as_array().push_back(f);
    }
    if (formats.as_array().empty())
        throw ExtractorError("No active streams found", is_live);
    Value out = info;
    out.set("id", Value(video_id));
    out.set("formats", formats);
    return out;
IE_END

}  // namespace

void register_group28_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out) {
    out.push_back(std::make_shared<EpidemicSoundIE>());
    out.push_back(std::make_shared<MedalTVIE>());
    out.push_back(std::make_shared<SkebIE>());
    out.push_back(std::make_shared<EpornerIE>());
    out.push_back(std::make_shared<RudoVideoIE>());
    out.push_back(std::make_shared<KukuluLiveIE>());
    out.push_back(std::make_shared<LEGOIE>());
    out.push_back(std::make_shared<NineNowIE>());
    out.push_back(std::make_shared<NineGagIE>());
    out.push_back(std::make_shared<ChaturbateIE>());
    out.push_back(std::make_shared<ServusIE>());
    out.push_back(std::make_shared<JTBCIE>());
    out.push_back(std::make_shared<JTBCProgramIE>());
    out.push_back(std::make_shared<SubstackIE>());
    out.push_back(std::make_shared<LocoIE>());
    out.push_back(std::make_shared<MurrtubeIE>());
    out.push_back(std::make_shared<MurrtubeUserIE>());
    out.push_back(std::make_shared<OnsenIE>());
    out.push_back(std::make_shared<SBSIE>());
    out.push_back(std::make_shared<PicartoIE>());
    out.push_back(std::make_shared<PicartoVodIE>());
    out.push_back(std::make_shared<QDanceIE>());
}

}  // namespace ytdlp
