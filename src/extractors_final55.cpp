// Site extractors, group 55: imgur.py / mlb.py / nfl.py / nytimes.py.
// See extractors_final55.hpp for the list.
#include "extractors_final55.hpp"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include <openssl/sha.h>

#include "extractor_common.hpp"
#include "extractor_net.hpp"
#include "utils_date.hpp"
#include "utils_errors.hpp"
#include "utils_html.hpp"
#include "utils_misc.hpp"
#include "utils_parse.hpp"
#include "utils_str.hpp"
#include "utils_url.hpp"

namespace ytdlp {
namespace {

// ---- small helpers (same shapes as group41) ----

SearchOpts nonfatal_opts(ExtractContext& ctx) {
    SearchOpts o;
    o.fatal = false;
    o.warn = ctx.warn;
    return o;
}
std::optional<std::string> rx_opt(ExtractContext& ctx,
                                  const std::vector<std::string>& pats,
                                  const std::string& text,
                                  const std::string& name) {
    auto v = ctx.search(pats, text, name, nonfatal_opts(ctx));
    if (v && v->is_string()) return v->as_string();
    auto g0 = search_regex_group(pats, text, name, 0, nonfatal_opts(ctx));
    if (!g0 || !g0->is_string()) return std::nullopt;
    return g0->as_string();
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
Value ll_or_null(const std::optional<long long>& v) {
    return v ? Value(static_cast<double>(*v)) : Value();
}
Value num_or_null(const std::optional<double>& d) {
    return d ? Value(*d) : Value();
}
const Value* jget(const Value& v, const std::string& key) {
    if (!v.is_object()) return nullptr;
    return v.find(key);
}
std::optional<std::string> jstr(const Value& v, const std::string& key) {
    const Value* f = jget(v, key);
    if (f && f->is_string()) return f->as_string();
    return std::nullopt;
}
// Python str_or_none(x) or None, for ids that may be numbers.
std::optional<std::string> jstr_or_num(const Value& v, const std::string& key) {
    const Value* f = jget(v, key);
    if (!f) return std::nullopt;
    auto s = str_or_none(*f);
    if (s && !s->empty()) return s;
    return std::nullopt;
}
bool truthy_field(const Value& v, const std::string& key) {
    const Value* f = jget(v, key);
    return f && f->truthy();
}
bool starts_with(const std::string& s, const std::string& prefix) {
    return s.rfind(prefix, 0) == 0;
}
bool contains(const std::string& s, const std::string& sub) {
    return s.find(sub) != std::string::npos;
}
std::string lower_ascii(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}
std::string title_ascii(std::string s) {
    // Python str.title() approximation for the ASCII feed/medium words.
    bool prev_alpha = false;
    for (char& c : s) {
        unsigned char u = static_cast<unsigned char>(c);
        if (std::isalpha(u)) {
            c = static_cast<char>(prev_alpha ? std::tolower(u) : std::toupper(u));
            prev_alpha = true;
        } else {
            prev_alpha = false;
        }
    }
    return s;
}
std::string replace_all(std::string s, const std::string& from,
                        const std::string& to) {
    if (from.empty()) return s;
    size_t pos = 0;
    while ((pos = s.find(from, pos)) != std::string::npos) {
        s.replace(pos, from.size(), to);
        pos += to.size();
    }
    return s;
}
// traverse_obj leaf accessors: nullopt means "key omitted".
std::optional<std::string> trav_str(const Value* v) {
    if (v && v->is_string()) return v->as_string();
    return std::nullopt;
}
std::optional<std::string> trav_url(const Value* v) {
    auto s = trav_str(v);
    if (!s) return std::nullopt;
    return url_or_none(*s);
}
std::optional<long long> trav_int(const Value* v) {
    if (!v) return std::nullopt;
    return int_or_none(*v);
}
std::optional<long long> trav_iso8601(const Value* v) {
    auto s = trav_str(v);
    if (!s) return std::nullopt;
    return parse_iso8601(*s);
}
void set_if(Value& info, const std::string& key,
            const std::optional<std::string>& v) {
    if (v) info.set(key, Value(*v));
}
void set_if_ll(Value& info, const std::string& key,
               const std::optional<long long>& v) {
    if (v) info.set(key, Value(static_cast<double>(*v)));
}
void set_if_num(Value& info, const std::string& key,
                const std::optional<double>& v) {
    if (v) info.set(key, Value(*v));
}
// POST JSON through the injected fetcher (Python _download_json(data=...);
// ExtractContext::json has no body parameter, so use the free function).
std::optional<Value> post_json(ExtractContext& ctx, const std::string& url,
                               const std::optional<std::string>& video_id,
                               const std::string& body, bool fatal = true,
                               const std::map<std::string, std::string>& headers = {},
                               const std::map<std::string, std::string>& query = {}) {
    return download_json(ctx.fetch, url, video_id, std::nullopt, fatal, body,
                         headers, query, nullptr, ctx.warn);
}

#define IE_CLASS(name, key, valid)                                    \
    class name : public InfoExtractor {                              \
    public:                                                          \
        std::string ie_key() const override { return key; }         \
        std::string valid_url() const override { return valid; }    \
        Value real_extract(const std::string& url, ExtractContext& ctx) override {
#define IE_END } };

// =====================================================================
// imgur.py
// =====================================================================

// ImgurBaseIE._CLIENT_ID is a hardcoded credential and is not
// transcribed; a placeholder is sent instead.
const char* kImgurClientId = "PLACEHOLDER";

Value imgur_result(const std::string& item_id) {
    return url_result("https://imgur.com/" + item_id, std::string("Imgur"),
                      item_id);
}
std::optional<Value> imgur_call_api(ExtractContext& ctx,
                                    const std::string& endpoint,
                                    const std::string& video_id,
                                    bool fatal = true) {
    return ctx.json("https://api.imgur.com/post/v1/" + endpoint + "/" +
                        video_id + "?client_id=" + kImgurClientId +
                        "&include=media,account",
                    video_id, fatal);
}
// ImgurBaseIE.get_description.
std::optional<std::string> imgur_description(const std::optional<std::string>& s) {
    if (!s) return std::nullopt;
    if (contains(*s, "Discover the magic of the internet at Imgur"))
        return std::nullopt;
    if (s->empty()) return std::nullopt;
    return s;
}
const Value* imgur_media0(const Value& data) {
    const Value* media = jget(data, "media");
    if (!media || !media->is_array() || media->as_array().empty())
        return nullptr;
    return &media->as_array()[0];
}

// Python's (?!a|gallery|t|topic|r)/ negative lookahead is dropped
// (PyRegex has no lookahead); ImgurGallery/ImgurAlbum are registered
// first so those URLs still route correctly.
IE_CLASS(ImgurIE, "Imgur",
         R"RE(https?://(?:i\.)?imgur\.com/(?:[^/?#]+-)?(?P<id>[a-zA-Z0-9]+))RE")
    std::string video_id = match_id(url).value_or("");
    auto data_opt = imgur_call_api(ctx, "media", video_id);
    if (!data_opt) throw ExtractorError("Unable to download API data");
    const Value& data = *data_opt;
    const Value* media0 = imgur_media0(data);
    bool is_video = media0 && jstr(*media0, "type").value_or("") == "video";
    const Value* metadata = media0 ? jget(*media0, "metadata") : nullptr;
    bool is_animated = metadata && truthy_field(*metadata, "is_animated");
    if (!is_video && !is_animated)
        throw ExtractorError(video_id + " is not a video or animated image",
                             true);
    std::string webpage =
        ctx.webpage("https://i.imgur.com/" + video_id + ".gifv", video_id,
                    false)
            .value_or("");

    Value formats = Value::array({});
    if (media0) {
        Value media_fmt = Value::object({});
        auto media_url = trav_url(jget(*media0, "url"));
        set_if(media_fmt, "url", media_url);
        set_if(media_fmt, "ext", trav_str(jget(*media0, "ext")));
        set_if_ll(media_fmt, "width", trav_int(jget(*media0, "width")));
        set_if_ll(media_fmt, "height", trav_int(jget(*media0, "height")));
        set_if_ll(media_fmt, "filesize", trav_int(jget(*media0, "size")));
        const Value* has_sound = metadata ? jget(*metadata, "has_sound") : nullptr;
        if (has_sound && !has_sound->truthy())
            media_fmt.set("acodec", Value("none"));
        if (media_url) {
            if (!jstr(media_fmt, "ext")) {
                auto ext = mimetype2ext(jstr(*media0, "mime_type"));
                if (!ext) ext = determine_ext(*media_url);
                set_if(media_fmt, "ext", ext);
            }
            if (jstr(*media0, "type").value_or("") == "image") {
                media_fmt.set("acodec", Value("none"));
                if (!media_fmt.contains("preference"))
                    media_fmt.set("preference", Value(-10));
            }
            formats.as_array().push_back(media_fmt);
        }
    }

    auto video_elements = rx_opt(
        ctx, {R"RE((?s)<div class="video-elements">(.*?)</div>)RE"}, webpage,
        "video elements");
    if (video_elements) {
        auto og_size = [&](const std::string& media_type) {
            std::map<std::string, std::optional<long long>> size;
            for (const char* p : {"width", "height"}) {
                auto v = og_search_property(
                    {media_type + ":" + p}, webpage, std::nullopt,
                    nonfatal_opts(ctx));
                size[p] = v ? int_or_none(Value(*v)) : std::nullopt;
            }
            return size;
        };
        auto size = og_size("video");
        if (!size["width"] && !size["height"]) size = og_size("image");

        formats = Value::array({});
        for (const auto& m : findall_regex(
                 R"RE(<source\s+src="(?P<src>[^"]+)"\s+type="(?P<type>[^"]+)")RE",
                 *video_elements)) {
            // m[0] is the whole match; src/type are groups 1/2.
            if (m.size() < 3) continue;
            Value fmt = Value::object({});
            std::string type = m[2];
            auto slash = type.find('/');
            set_if(fmt, "format_id",
                   slash == std::string::npos
                       ? std::optional<std::string>(type)
                       : std::optional<std::string>(type.substr(slash + 1)));
            fmt.set("url", Value(proto_relative_url(m[1])));
            set_if(fmt, "ext", mimetype2ext(type));
            fmt.set("width", ll_or_null(size["width"]));
            fmt.set("height", ll_or_null(size["height"]));
            formats.as_array().push_back(fmt);
        }

        Value gif_json = search_json(
            R"RE(var\s+videoItem\s*=)RE", webpage, "GIF info", video_id, "",
            R"RE({(?s:.+)})RE", false, Value(),
            [](const std::string& s) { return js_to_json(s); }, ctx.warn);
        if (gif_json.is_object()) {
            auto gif_url = jstr(gif_json, "gifUrl");
            Value gif_fmt = Value::object({});
            if (gif_url) gif_fmt.set("url", Value(proto_relative_url(*gif_url)));
            set_if_ll(gif_fmt, "filesize", trav_int(jget(gif_json, "size")));
            if (!gif_fmt.as_object().empty()) {
                gif_fmt.set("width", ll_or_null(size["width"]));
                gif_fmt.set("height", ll_or_null(size["height"]));
                gif_fmt.set("format_id", Value("gif"));
                gif_fmt.set("preference", Value(-10));
                gif_fmt.set("ext", Value("gif"));
                gif_fmt.set("acodec", Value("none"));
                gif_fmt.set("vcodec", Value("gif"));
                gif_fmt.set("container", Value("gif"));
                formats.as_array().push_back(gif_fmt);
            }
        }
    }

    auto meta = [&](const std::vector<std::string>& names) {
        return html_search_meta(names, webpage, std::nullopt,
                                nonfatal_opts(ctx));
    };
    Value twitter_fmt = Value::object({});
    twitter_fmt.set("format_id", Value("twitter"));
    auto twitter_url = meta({"twitter:player:stream"});
    twitter_fmt.set("url", str_or_null(
                               twitter_url ? url_or_none(*twitter_url)
                                           : std::nullopt));
    twitter_fmt.set("ext",
                    str_or_null(mimetype2ext(meta({"twitter:player:stream:content_type"}))));
    auto tw = meta({"twitter:width"});
    auto th = meta({"twitter:height"});
    twitter_fmt.set("width", ll_or_null(tw ? int_or_none(Value(*tw)) : std::nullopt));
    twitter_fmt.set("height", ll_or_null(th ? int_or_none(Value(*th)) : std::nullopt));
    if (jstr(twitter_fmt, "url")) formats.as_array().push_back(twitter_fmt);

    if (formats.as_array().empty())
        throw ExtractorError("No sources found for video " + video_id +
                                 ". Maybe a plain image?",
                             true);
    remove_duplicate_formats(formats);

    Value info = Value::object({});
    info.set("title",
             str_or_null(og_search_title(webpage, nonfatal_opts(ctx))));
    auto og_desc = og_search_description(webpage, nonfatal_opts(ctx));
    info.set("description",
             str_or_null(imgur_description(og_desc.value_or(""))));
    // traverse_obj(data, {...}, get_all=False): null leaves are omitted.
    {
        const Value* account_id = jget(data, "account_id");
        if (account_id && int_or_none(*account_id))
            info.set("uploader_id",
                     Value(std::to_string(*int_or_none(*account_id))));
        const Value* account = jget(data, "account");
        if (account) {
            auto username = strip_or_none(
                jget(*account, "username") ? *jget(*account, "username")
                                           : Value());
            set_if(info, "uploader", username);
            set_if(info, "uploader_url",
                   trav_url(jget(*account, "avatar_url")));
        }
        set_if_ll(info, "like_count", trav_int(jget(data, "upvote_count")));
        set_if_ll(info, "dislike_count", trav_int(jget(data, "downvote_count")));
        set_if_ll(info, "comment_count", trav_int(jget(data, "comment_count")));
        if (truthy_field(data, "is_mature")) info.set("age_limit", Value(18));
        auto ts = trav_iso8601(jget(data, "updated_at"));
        if (!ts) ts = trav_iso8601(jget(data, "created_at"));
        set_if_ll(info, "timestamp", ts);
        set_if_ll(info, "release_timestamp",
                  trav_iso8601(jget(data, "created_at")));
    }
    if (metadata) {
        auto title = strip_or_none(
            jget(*metadata, "title") ? *jget(*metadata, "title") : Value());
        set_if(info, "title", title);
        set_if(info, "description",
               imgur_description(jstr(*metadata, "description")));
        const Value* duration = jget(*metadata, "duration");
        set_if_num(info, "duration",
                   duration ? float_or_none(*duration) : std::nullopt);
        auto ts = trav_iso8601(jget(*metadata, "updated_at"));
        if (!ts) ts = trav_iso8601(jget(*metadata, "created_at"));
        set_if_ll(info, "timestamp", ts);
        set_if_ll(info, "release_timestamp",
                  trav_iso8601(jget(*metadata, "created_at")));
    }
    info.set("id", Value(video_id));
    info.set("formats", formats);
    auto thumbnail_url = meta({"thumbnailUrl", "twitter:image", "og:image"});
    if (thumbnail_url) {
        Value thumb = Value::object({});
        thumb.set("url", Value(*thumbnail_url));
        thumb.set("http_headers",
                  Value::object({{"Accept", Value("*/*")}}));
        info.set("thumbnails", Value::array({thumb}));
    } else {
        info.set("thumbnails", Value());
    }
    info.set("http_headers", Value::object({{"Accept", Value("*/*")}}));
    return info;
IE_END

// ImgurGalleryBaseIE._real_extract; gallery=false is ImgurAlbum.
Value imgur_gallery_extract(ExtractContext& ctx, const std::string& gallery_id,
                            bool gallery) {
    // Python passes expected_status=404 with fatal=False; the injected
    // fetcher reports any failure as nullopt, which is equivalent here.
    auto data_opt = imgur_call_api(ctx, "albums", gallery_id, false);
    Value data = data_opt ? *data_opt : Value::object({});
    Value info = Value::object({});
    auto title = strip_or_none(jget(data, "title") ? *jget(data, "title")
                                                   : Value());
    set_if(info, "title", title);
    set_if(info, "description", imgur_description(jstr(data, "description")));

    if (truthy_field(data, "is_album")) {
        std::vector<std::string> items;
        const Value* media = jget(data, "media");
        if (media && media->is_array()) {
            for (const Value& item : media->as_array()) {
                bool keep = jstr(item, "type").value_or("") == "video";
                if (!keep) {
                    const Value* md = jget(item, "metadata");
                    keep = md && truthy_field(*md, "is_animated");
                }
                if (keep) {
                    if (auto id = jstr_or_num(item, "id")) items.push_back(*id);
                }
            }
        }
        std::optional<std::string> media_id;
        if (gallery && items.size() == 1) media_id = items[0];
        if (!media_id) {
            Value entries = Value::array({});
            for (const auto& id : items)
                entries.as_array().push_back(imgur_result(id));
            Value result = playlist_result(entries, gallery_id);
            for (const auto& [k, v] : info.as_object()) result.set(k, v);
            return result;
        }
        Value result = imgur_result(*media_id);
        result.set("_type", Value("url_transparent"));
        for (const auto& [k, v] : info.as_object()) result.set(k, v);
        return result;
    }
    Value result = imgur_result(gallery_id);
    result.set("_type", Value("url_transparent"));
    for (const auto& [k, v] : info.as_object()) result.set(k, v);
    return result;
}

IE_CLASS(ImgurGalleryIE, "ImgurGallery",
         R"RE(https?://(?:i\.)?imgur\.com/(?:gallery|(?:t(?:opic)?|r)/[^/?#]+)/(?:[^/?#]+-)?(?P<id>[a-zA-Z0-9]+))RE")
    return imgur_gallery_extract(ctx, match_id(url).value_or(""), true);
IE_END

IE_CLASS(ImgurAlbumIE, "ImgurAlbum",
         R"RE(https?://(?:i\.)?imgur\.com/a/(?:[^/?#]+-)?(?P<id>[a-zA-Z0-9]+))RE")
    return imgur_gallery_extract(ctx, match_id(url).value_or(""), false);
IE_END

// =====================================================================
// mlb.py
// =====================================================================

// MLBBaseIE._real_extract, parameterised by the subclass hooks
// (feed selection, timestamp key, subtitle extraction).
Value mlb_base_extract(ExtractContext& ctx, const Value& video,
                       const Value& feed, const std::string& timestamp_key,
                       const Value& subtitles) {
    std::string video_id = jstr_or_num(video, "id").value_or("");
    std::string title = jstr(video, "title").value_or("");
    Value formats = Value::array({});
    const Value* playbacks = jget(feed, "playbacks");
    if (playbacks && playbacks->is_array()) {
        for (const Value& playback : playbacks->as_array()) {
            auto playback_url = jstr(playback, "url");
            if (!playback_url || playback_url->empty()) continue;
            auto name = jstr(playback, "name");
            auto ext = determine_ext(*playback_url);
            if (ext && *ext == "m3u8") {
                M3u8Opts o;
                o.ext = std::string("mp4");
                o.entry_protocol = "m3u8_native";
                o.m3u8_id = name;
                o.fatal = false;
                for (auto& f : ctx.m3u8_formats(*playback_url, video_id, o))
                    formats.as_array().push_back(f);
            } else {
                Value fmt = Value::object({});
                fmt.set("format_id", str_or_null(name));
                fmt.set("url", Value(*playback_url));
                if (name) {
                    for (const auto& m : findall_regex(
                             R"RE(_(\d+)K_(\d+)X(\d+))RE", *name)) {
                        if (m.size() < 4) continue;
                        fmt.set("height", Value(std::stoll(m[3])));
                        fmt.set("tbr", Value(std::stoll(m[1])));
                        fmt.set("width", Value(std::stoll(m[2])));
                        break;
                    }
                }
                for (const auto& m : findall_regex(
                         R"RE(_(\d+)x(\d+)_(\d+)_(\d+)K\.mp4)RE",
                         *playback_url)) {
                    if (m.size() < 5) continue;
                    fmt.set("fps", Value(std::stoll(m[3])));
                    fmt.set("height", Value(std::stoll(m[2])));
                    fmt.set("tbr", Value(std::stoll(m[4])));
                    fmt.set("width", Value(std::stoll(m[1])));
                    break;
                }
                formats.as_array().push_back(fmt);
            }
        }
    }
    Value thumbnails = Value::array({});
    const Value* image = jget(feed, "image");
    const Value* cuts = image ? jget(*image, "cuts") : nullptr;
    if (cuts && cuts->is_array()) {
        for (const Value& cut : cuts->as_array()) {
            auto src = jstr(cut, "src");
            if (!src || src->empty()) continue;
            Value thumb = Value::object({});
            thumb.set("height", ll_or_null(trav_int(jget(cut, "height"))));
            thumb.set("url", Value(*src));
            thumb.set("width", ll_or_null(trav_int(jget(cut, "width"))));
            thumbnails.as_array().push_back(thumb);
        }
    }
    Value info = Value::object({});
    info.set("id", Value(video_id));
    info.set("title", Value(title));
    info.set("formats", formats);
    info.set("description", str_or_null(jstr(video, "description")));
    const Value* duration = jget(feed, "duration");
    info.set("duration",
             num_or_null(duration ? parse_duration(*duration) : std::nullopt));
    info.set("thumbnails", thumbnails);
    info.set("timestamp",
             ll_or_null(trav_iso8601(jget(video, timestamp_key))));
    info.set("subtitles", subtitles);
    return info;
}
std::string mlb_language(const Value& video) {
    return lower_ascii(jstr(video, "language").value_or("EN"));
}

// Python's (?x) pattern, flattened.
IE_CLASS(MLBIE, "MLB",
         R"RE(https?://(?:[\da-z_-]+\.)*mlb\.com/(?:(?:[^/]+/)*video/[^/]+/c-|(?:shared/video/embed/(?:embed|m-internal-embed)\.html|(?:[^/]+/)+(?:play|index)\.jsp)\?.*?\bcontent_id=)(?P<id>\d+))RE")
    std::string display_id = match_id(url).value_or("");
    auto video = ctx.json("http://content.mlb.com/mlb/item/id/v1/" +
                              display_id + "/details/web-v1.json",
                          display_id);
    if (!video) throw ExtractorError("Unable to download video data");
    std::string language = mlb_language(*video);
    Value subtitles = Value::object({});
    const Value* keywords = jget(*video, "keywordsAll");
    if (keywords && keywords->is_array()) {
        for (const Value& keyword : keywords->as_array()) {
            auto type = jstr(keyword, "type");
            if (type && starts_with(*type, "closed_captions_location_")) {
                auto cc = jstr(keyword, "value");
                if (cc && !cc->empty()) {
                    Value* arr = subtitles.find(language);
                    if (!arr) {
                        subtitles.set(language, Value::array({}));
                        arr = subtitles.find(language);
                    }
                    arr->as_array().push_back(
                        Value::object({{"url", Value(*cc)}}));
                }
            }
        }
    }
    return mlb_base_extract(ctx, *video, *video, "date", subtitles);
IE_END

// Python overrides suitable() to defer to MLBIE; ported here
// (InfoExtractor::suitable is virtual). MLBIE is also registered
// first, as belt-and-braces.
class MLBVideoIE : public InfoExtractor {
public:
    std::string ie_key() const override { return "MLBVideo"; }
    std::string valid_url() const override {
        return R"RE(https?://(?:www\.)?mlb\.com/(?:[^/]+/)*video/(?P<id>[^/?&#]+))RE";
    }
    bool suitable(const std::string& url) const override {
        // Python: False if MLBIE.suitable(url) else super().suitable(url)
        return !MLBIE().suitable(url) && InfoExtractor::suitable(url);
    }
    Value real_extract(const std::string& url, ExtractContext& ctx) override {
    std::string display_id = match_id(url).value_or("");
    std::string query =
        "{\n  mediaPlayback(ids: \"" + display_id +
        "\") {\n    description\n    feeds(types: CMS) {\n"
        "      closedCaptions\n      duration\n      image {\n        cuts {\n"
        "          width\n          height\n          src\n        }\n      }\n"
        "      playbacks {\n        name\n        url\n      }\n    }\n"
        "    id\n    timestamp\n    title\n  }\n}";
    auto data = ctx.json("https://fastball-gateway.mlb.com/graphql",
                         display_id, true, std::nullopt,
                         {{"query", query}});
    if (!data) throw ExtractorError("Unable to download video data");
    const Value* d = jget(*data, "data");
    const Value* mp = d ? jget(*d, "mediaPlayback") : nullptr;
    if (!mp || !mp->is_array() || mp->as_array().empty())
        throw ExtractorError("Unable to extract video data");
    const Value& video = mp->as_array()[0];
    const Value* feeds = jget(video, "feeds");
    if (!feeds || !feeds->is_array() || feeds->as_array().empty())
        throw ExtractorError("Unable to extract video feed");
    // Python's MLBVideoIE._extract_mlb_subtitles builds the dict but
    // never returns it, so subtitles is None; replicated faithfully.
    return mlb_base_extract(ctx, video, feeds->as_array()[0], "timestamp",
                            Value());
    }
};

// MLBTVIE: login (_perform_login / netrc / device-id cache) is not
// ported; a placeholder access token, device id and session id are
// assumed, mirroring the oracle fixtures. The playback GraphQL
// query is transcribed; the login flow and its OAuth client_id are not.
const char* kMlbTvGraphqlPlaybackQuery =
    "mutation initPlaybackSession(\n"
    "        $adCapabilities: [AdExperienceType]\n"
    "        $mediaId: String!\n"
    "        $deviceId: String!\n"
    "        $sessionId: String!\n"
    "        $quality: PlaybackQuality\n"
    "    ) {\n"
    "        initPlaybackSession(\n"
    "            adCapabilities: $adCapabilities\n"
    "            mediaId: $mediaId\n"
    "            deviceId: $deviceId\n"
    "            sessionId: $sessionId\n"
    "            quality: $quality\n"
    "        ) {\n"
    "            playbackSessionId\n"
    "            playback {\n"
    "                url\n                token\n                expiration\n                cdn\n"
    "            }\n        }\n    }";

std::optional<Value> mlbtv_call_api(ExtractContext& ctx, const Value& data,
                                    const std::optional<std::string>& video_id,
                                    bool fatal = true) {
    return post_json(ctx, "https://media-gateway.mlb.com/graphql", video_id,
                     data.dump(), fatal,
                     {{"Authorization", "Bearer PLACEHOLDER"},
                      {"Accept", "application/json"},
                      {"Content-Type", "application/json"},
                      {"x-client-name", "WEB"},
                      {"x-client-version", "7.8.2"}});
}

IE_CLASS(MLBTVIE, "MLBTV", R"RE(https?://(?:www\.)?mlb\.com/tv/g(?P<id>\d{6}))RE")
    std::string video_id = match_id(url).value_or("");
    auto data = ctx.json("https://statsapi.mlb.com/api/v1/schedule", video_id,
                         true, std::nullopt,
                         {{"gamePk", video_id},
                          {"hydrate", "broadcasts(all),statusFlags"}});
    if (!data) throw ExtractorError("Unable to download schedule");
    const Value* metadata = nullptr;
    const Value* dates = jget(*data, "dates");
    if (dates && dates->is_array()) {
        for (const Value& date : dates->as_array()) {
            const Value* games = jget(date, "games");
            if (!games || !games->is_array()) continue;
            for (const Value& game : games->as_array()) {
                auto pk = jstr_or_num(game, "gamePk");
                if (pk && *pk == video_id &&
                    !truthy_field(game, "rescheduleDate")) {
                    metadata = &game;
                    break;
                }
            }
            if (metadata) break;
        }
    }
    std::vector<const Value*> broadcasts;
    if (metadata) {
        const Value* b = jget(*metadata, "broadcasts");
        if (b && b->is_array()) {
            for (const Value& broadcast : b->as_array()) {
                const Value* state = jget(broadcast, "mediaState");
                auto code = state ? jstr(*state, "mediaStateCode")
                                  : std::nullopt;
                if (truthy_field(broadcast, "mediaId") &&
                    code.value_or("") != "MEDIA_OFF")
                    broadcasts.push_back(&broadcast);
            }
        }
    }
    Value formats = Value::array({});
    Value subtitles = Value::object({});
    bool is_live = false;
    for (const Value* broadcast : broadcasts) {
        const Value* state = jget(*broadcast, "mediaState");
        if (state && jstr(*state, "mediaStateCode").value_or("") == "MEDIA_ON")
            is_live = true;
        auto feed = jstr(*broadcast, "homeAway");
        if (feed) feed = title_ascii(*feed);
        auto medium = jstr(*broadcast, "type");
        auto language = jstr(*broadcast, "language");
        if (language) language = lower_ascii(*language);
        std::string format_id = join_nonempty({feed, medium, language});
        Value variables = Value::object({});
        variables.set("adCapabilities",
                      Value::array({Value("GOOGLE_STANDALONE_AD_PODS")}));
        variables.set("deviceId", Value("PLACEHOLDER-DEVICE"));
        variables.set("mediaId",
                      str_or_null(jstr_or_num(*broadcast, "mediaId")));
        variables.set("quality", Value("PLACEHOLDER"));
        variables.set("sessionId", Value("PLACEHOLDER-SESSION"));
        Value request = Value::object({});
        request.set("operationName", Value("initPlaybackSession"));
        request.set("query", Value(kMlbTvGraphqlPlaybackQuery));
        request.set("variables", variables);
        auto response = mlbtv_call_api(ctx, request, video_id, false);
        const Value* playback = nullptr;
        if (response) {
            const Value* d = jget(*response, "data");
            const Value* ips = d ? jget(*d, "initPlaybackSession") : nullptr;
            playback = ips ? jget(*ips, "playback") : nullptr;
            if (playback && !playback->is_object()) playback = nullptr;
        }
        auto m3u8_url = playback ? trav_url(jget(*playback, "url"))
                                 : std::nullopt;
        auto token = playback ? jstr(*playback, "token") : std::nullopt;
        if (!m3u8_url || !token || token->empty()) {
            std::string errors;
            if (response) {
                const Value* errs = jget(*response, "errors");
                if (errs && errs->is_array()) {
                    for (const Value& e : errs->as_array()) {
                        auto msg = jstr(e, "message");
                        if (msg) {
                            if (!errors.empty()) errors += "; ";
                            errors += *msg;
                        }
                    }
                }
            }
            if (ctx.warn) {
                if (!errors.empty())
                    ctx.warn("API returned errors for " + format_id + ": " +
                             errors);
                else
                    ctx.warn("No formats available for " + format_id +
                             " broadcast; skipping");
            }
            continue;
        }
        M3u8Opts o;
        o.ext = std::string("mp4");
        o.m3u8_id = format_id;
        o.fatal = false;
        auto [fmts, subs] = ctx.m3u8_formats_and_subtitles(*m3u8_url, video_id, o);
        for (auto& fmt : fmts) {
            if (!fmt.contains("format_note"))
                fmt.set("format_note",
                        Value(join_nonempty({feed, medium}, " ")));
            if (!fmt.contains("language"))
                fmt.set("language", str_or_null(language));
            // The C++ m3u8 parser leaves vcodec null on audio-only
            // variants where Python sets 'none'.
            if (!jstr(fmt, "vcodec")) fmt.set("vcodec", Value("none"));
            if (jstr(fmt, "vcodec").value_or("") == "none" &&
                jstr(fmt, "language").value_or("") == "en")
                fmt.set("source_preference", Value(10));
            formats.as_array().push_back(fmt);
        }
        subtitles = merge_subtitles({subs}, subtitles);
    }
    std::optional<std::string> teams;
    if (metadata) {
        const Value* t = jget(*metadata, "teams");
        auto team_name = [&](const char* side) {
            const Value* s = t ? jget(*t, side) : nullptr;
            const Value* team = s ? jget(*s, "team") : nullptr;
            return team ? jstr(*team, "name") : std::nullopt;
        };
        auto away = team_name("away");
        auto home = team_name("home");
        if (away && home) teams = *away + " @ " + *home;
    }
    Value info = Value::object({});
    info.set("id", Value(video_id));
    info.set("title", Value(join_nonempty(
                          {metadata ? jstr(*metadata, "officialDate")
                                    : std::nullopt,
                           teams},
                          " - ")));
    info.set("is_live", Value(is_live));
    info.set("release_timestamp",
             ll_or_null(metadata ? trav_iso8601(jget(*metadata, "gameDate"))
                                 : std::nullopt));
    info.set("formats", formats);
    info.set("subtitles", subtitles);
    return info;
IE_END

IE_CLASS(MLBArticleIE, "MLBArticle",
         R"RE(https?://www\.mlb\.com/news/(?P<id>[\w-]+))RE")
    std::string display_id = match_id(url).value_or("");
    auto webpage = ctx.webpage(url, display_id);
    if (!webpage) throw ExtractorError("Unable to download webpage");
    Value init_state = search_json(R"RE(window\.initState\s*=)RE", *webpage,
                                   "window.initState", display_id);
    const Value* apollo = jget(init_state, "apolloCache");
    const Value* root = apollo ? jget(*apollo, "ROOT_QUERY") : nullptr;
    const Value* content_info = nullptr;
    if (root && root->is_object()) {
        for (const auto& [k, v] : root->as_object()) {
            if (starts_with(k, "getArticle")) {
                content_info = &v;
                break;
            }
        }
    }
    if (!content_info)
        throw ExtractorError("Unable to extract article data");
    std::vector<std::string> matches;
    const Value* parts = jget(*content_info, "parts");
    if (parts && parts->is_array()) {
        for (const Value& part : parts->as_array()) {
            if (jstr(part, "__typename").value_or("") == "Video" ||
                jstr(part, "type").value_or("") == "video") {
                if (auto slug = jstr(part, "slug"))
                    matches.push_back("https://www.mlb.com/video/" + *slug);
            }
        }
    }
    Value extra = Value::object({});
    extra.set("description", str_or_null(jstr(*content_info, "summary")));
    extra.set("modified_timestamp",
              ll_or_null(trav_iso8601(jget(*content_info, "lastUpdatedDate"))));
    auto title = html_search_meta({"og:title"}, *webpage, std::nullopt,
                                  nonfatal_opts(ctx));
    return playlist_from_matches(
        matches, jstr(*content_info, "translationId"), title,
        std::string("MLBVideo"), Value::object({}), extra);
IE_END

// =====================================================================
// nfl.py
// =====================================================================

// NFLBaseIE._CLIENT_DATA / _API_KEY are hardcoded credentials and are
// not transcribed; placeholders are sent instead. Cookie-based account
// lookup (_get_account_info) is not ported; a placeholder token state
// is assumed, mirroring the oracle fixtures.

// NFLBaseIE._extract_video (placeholder token; see above).
Value nfl_extract_video(ExtractContext& ctx, const std::string& mcp_id,
                        bool is_live = false) {
    Value body = Value::object({});
    body.set("init", Value(true));
    body.set("live", Value(is_live));
    auto data = post_json(ctx, "https://api.nfl.com/play/v1/asset/" + mcp_id,
                          mcp_id, body.dump(), true,
                          {{"Authorization", "Bearer PLACEHOLDER"},
                           {"Accept", "application/json"},
                           {"Content-Type", "application/json"}});
    if (!data) throw ExtractorError("Unable to download asset data");
    auto access_url = jstr(*data, "accessUrl");
    if (!access_url) throw ExtractorError("Unable to extract access URL");
    M3u8Opts o;
    o.ext = std::string("mp4");
    o.m3u8_id = std::string("hls");
    auto [formats, subtitles] =
        ctx.m3u8_formats_and_subtitles(*access_url, mcp_id, o);
    Value info = Value::object({});
    info.set("id", Value(mcp_id));
    Value fmts = Value::array({});
    for (auto& f : formats) fmts.as_array().push_back(f);
    info.set("formats", fmts);
    info.set("subtitles", subtitles);
    info.set("is_live", Value(is_live));
    info.set("_old_archive_ids",
             Value::array({Value("anvato " + mcp_id)}));
    const Value* metadata = jget(*data, "metadata");
    if (metadata) {
        const Value* event = jget(*metadata, "event");
        if (event) {
            auto title = jstr(*event, "def_title");
            if (!title) title = jstr(*event, "friendlyName");
            set_if(info, "title", title);
            set_if(info, "description", jstr(*event, "def_description"));
            set_if_ll(info, "duration", trav_int(jget(*event, "duration")));
        }
        const Value* thumbs = jget(*metadata, "thumbnails");
        if (thumbs && thumbs->is_array()) {
            Value thumbnails = Value::array({});
            for (const Value& thumb : thumbs->as_array()) {
                auto thumb_url = trav_url(jget(thumb, "url"));
                if (thumb_url)
                    thumbnails.as_array().push_back(
                        Value::object({{"url", Value(*thumb_url)}}));
            }
            if (!thumbnails.as_array().empty())
                info.set("thumbnails", thumbnails);
        }
    }
    return info;
}

// NFLBaseIE._parse_video_config.
Value nfl_parse_video_config(ExtractContext& ctx,
                             const std::string& video_config,
                             const std::string& display_id) {
    auto parsed = parse_json_ie(video_config, display_id);
    if (!parsed) throw ExtractorError("Unable to parse video config");
    bool is_live = truthy_field(*parsed, "live");
    const Value* playlist = jget(*parsed, "playlist");
    if (!playlist || !playlist->is_array() || playlist->as_array().empty())
        throw ExtractorError("Unable to extract video config");
    const Value& item = playlist->as_array()[0];
    if (auto mcp_id = jstr_or_num(item, "mcpID"))
        return nfl_extract_video(ctx, *mcp_id, is_live);
    Value info = Value::object({});
    auto id = jstr_or_num(item, "id");
    if (!id) id = jstr_or_num(item, "entityId");
    info.set("id", str_or_null(id));
    auto item_url = jstr(item, "url").value_or("");
    auto ext = determine_ext(item_url);
    if (ext && *ext == "m3u8") {
        M3u8Opts o;
        o.ext = std::string("mp4");
        Value fmts = Value::array({});
        for (auto& f : ctx.m3u8_formats(item_url, id, o))
            fmts.as_array().push_back(f);
        info.set("formats", fmts);
    } else {
        info.set("url", Value(item_url));
        const Value* audio = jget(item, "audio");
        if (audio && audio->is_bool() && audio->as_bool())
            info.set("vcodec", Value("none"));
    }
    auto image_url = trav_url(jget(item, "imageSrc"));
    if (!image_url) image_url = trav_url(jget(item, "posterImage"));
    if (image_url) {
        Value thumb = Value::object({});
        thumb.set("url", Value(*image_url));
        thumb.set("ext",
                  str_or_null(determine_ext(*image_url, std::string("jpg"))));
        info.set("thumbnails", Value::array({thumb}));
    } else {
        info.set("thumbnails", Value());
    }
    set_if(info, "title", jstr(item, "title"));
    auto description = jstr(item, "description");
    if (description) set_if(info, "description", clean_html(description));
    info.set("is_live", Value(is_live));
    return info;
}

const char* kNflVideoConfigRegex =
    R"RE(<script[^>]+id="[^"]*video-config-[0-9a-f]{8}-(?:[0-9a-f]{4}-){3}[0-9a-f]{12}[^"]*"[^>]*>\s*({.+});?\s*</script>)RE";
// NFLBaseIE._VALID_URL_BASE, (?x) flattened; the host group is kept.
const char* kNflValidUrlBase =
    R"RE(https?://(?P<host>(?:www\.)?(?:(?:nfl|buffalobills|miamidolphins|patriots|newyorkjets|baltimoreravens|bengals|clevelandbrowns|steelers|houstontexans|colts|jaguars|(?:titansonline|tennesseetitans)|denverbroncos|(?:kc)?chiefs|raiders|chargers|dallascowboys|giants|philadelphiaeagles|(?:redskins|washingtonfootball)|chicagobears|detroitlions|packers|vikings|atlantafalcons|panthers|neworleanssaints|buccaneers|azcardinals|(?:stlouis|the)rams|49ers|seahawks)\.com|.+?\.clubs\.nfl\.com))/ )RE";

std::string nfl_valid_url(const std::string& suffix) {
    std::string base = kNflValidUrlBase;
    // The trailing space above keeps the raw string readable; drop it.
    if (!base.empty() && base.back() == ' ') base.pop_back();
    return base + suffix;
}

class NFLIE : public InfoExtractor {
public:
    std::string ie_key() const override { return "NFL"; }
    std::string valid_url() const override {
        return nfl_valid_url(R"RE((?:videos?|listen|audio)/(?P<id>[^/#?&]+))RE");
    }
    Value real_extract(const std::string& url, ExtractContext& ctx) override {
        std::string display_id = match_id(url).value_or("");
        auto webpage = ctx.webpage(url, display_id);
        if (!webpage) throw ExtractorError("Unable to download webpage");
        return nfl_parse_video_config(
            ctx, rx_fatal(ctx, {kNflVideoConfigRegex}, *webpage, "video config"),
            display_id);
    }
};

class NFLArticleIE : public InfoExtractor {
public:
    std::string ie_key() const override { return "NFLArticle"; }
    std::string valid_url() const override {
        return nfl_valid_url(R"RE(news/(?P<id>[^/#?&]+))RE");
    }
    Value real_extract(const std::string& url, ExtractContext& ctx) override {
        std::string display_id = match_id(url).value_or("");
        auto webpage = ctx.webpage(url, display_id);
        if (!webpage) throw ExtractorError("Unable to download webpage");
        Value entries = Value::array({});
        for (const auto& m : findall_regex(kNflVideoConfigRegex, *webpage)) {
            if (m.size() < 2) continue;
            entries.as_array().push_back(
                nfl_parse_video_config(ctx, m[1], display_id));
        }
        auto title = clean_html(get_element_by_class("nfl-c-article__title",
                                                     *webpage));
        if (!title || title->empty())
            title = html_search_meta({"og:title", "twitter:title"}, *webpage,
                                     std::nullopt, nonfatal_opts(ctx));
        return playlist_result(entries, display_id, title);
    }
};

IE_CLASS(NFLPlusReplayIE, "NFLPlusReplay",
         R"RE(https?://(?:www\.)?nfl\.com/plus/games/(?P<slug>[\w-]+)(?:/(?P<id>\d+))?)RE")
    auto [named, groups] = match_valid_url(url);
    std::string slug = named.count("slug") ? named["slug"] : "";
    std::optional<std::string> video_id;
    if (named.count("id") && !named["id"].empty()) video_id = named["id"];
    auto requested = configuration_arg(ctx.params, "type", "NFLPlusReplay",
                                       std::vector<std::string>{"all"});
    static const std::vector<std::pair<std::string, std::string>> kTypes = {
        {"full_game", "Full Game"},
        {"full_game_spanish", "Full Game - Spanish"},
        {"condensed_game", "Condensed Game"},
        {"all_22", "All-22"},
    };
    if (std::find(requested.begin(), requested.end(), "all") != requested.end()) {
        requested.clear();
        for (const auto& [k, v] : kTypes) requested.push_back(k);
    }
    std::vector<std::string> requested_types;
    for (const auto& r : requested)
        for (const auto& [k, v] : kTypes)
            if (k == r) requested_types.push_back(v);

    std::optional<Value> replays;
    if (!video_id) {
        std::map<std::string, std::string> headers = {
            {"Authorization", "Bearer PLACEHOLDER"}};
        auto game = ctx.json(
            "https://api.nfl.com/football/v2/games/externalId/slug/" + slug,
            slug, true, std::nullopt, {{"withExternalIds", "true"}}, headers);
        if (!game) throw ExtractorError("Unable to download game ID");
        auto game_id = jstr_or_num(*game, "id").value_or("");
        replays = ctx.json("https://api.nfl.com/content/v1/videos/replays",
                           slug, true, std::nullopt, {{"gameId", game_id}},
                           headers);
        if (!replays) throw ExtractorError("Unable to download replays");
        if (requested_types.size() == 1) {
            const Value* items = jget(*replays, "items");
            if (items && items->is_array()) {
                for (const Value& item : items->as_array()) {
                    if (jstr(item, "subType").value_or("") ==
                        requested_types[0]) {
                        video_id = jstr_or_num(item, "mcpPlaybackId");
                        break;
                    }
                }
            }
        }
    }
    if (video_id) return nfl_extract_video(ctx, *video_id);
    Value entries = Value::array({});
    const Value* items = replays ? jget(*replays, "items") : nullptr;
    if (items && items->is_array()) {
        for (const Value& item : items->as_array()) {
            auto mcp = jstr_or_num(item, "mcpPlaybackId");
            auto subtype = jstr(item, "subType").value_or("");
            if (mcp && std::find(requested_types.begin(),
                                 requested_types.end(),
                                 subtype) != requested_types.end())
                entries.as_array().push_back(nfl_extract_video(ctx, *mcp));
        }
    }
    return playlist_result(entries, slug);
IE_END

IE_CLASS(NFLPlusEpisodeIE, "NFLPlusEpisode",
         R"RE(https?://(?:www\.)?nfl\.com/plus/episodes/(?P<id>[\w-]+))RE")
    std::string slug = match_id(url).value_or("");
    auto data = ctx.json(
        "https://api.nfl.com/content/v1/videos/episodes/" + slug, slug, true,
        std::nullopt, {},
        {{"Authorization", "Bearer PLACEHOLDER"}});
    if (!data) throw ExtractorError("Unable to download episode data");
    auto video_id = jstr_or_num(*data, "mcpPlaybackId");
    if (!video_id) throw ExtractorError("Unable to extract video ID");
    return nfl_extract_video(ctx, *video_id);
IE_END

// =====================================================================
// nytimes.py
// =====================================================================

// NYTimesBaseIE._TOKEN is a hardcoded credential and is not
// transcribed; a placeholder is sent instead.
const char* kNyTimesGraphqlQuery =
    "query VideoQuery($id: String!) {\n"
    "  video(id: $id) {\n"
    "    ... on Video {\n"
    "      bylines {\n        renderedRepresentation\n      }\n"
    "      duration\n      firstPublished\n      promotionalHeadline\n"
    "      promotionalMedia {\n"
    "        ... on Image {\n"
    "          crops {\n"
    "            name\n"
    "            renditions {\n"
    "              name\n              width\n              height\n"
    "              url\n            }\n          }\n        }\n      }\n"
    "      renditions {\n        type\n        width\n        height\n"
    "        url\n        bitrate\n      }\n"
    "      summary\n    }\n  }\n}";

// uuid.uuid5(namespace, name) via OpenSSL SHA1 (precedent: group20).
std::string uuid5_str(const std::string& namespace_uuid,
                      const std::string& name) {
    std::string hex;
    for (char c : namespace_uuid)
        if (c != '-') hex += c;
    std::string bytes;
    for (size_t i = 0; i + 1 < hex.size(); i += 2)
        bytes += static_cast<char>(std::stoi(hex.substr(i, 2), nullptr, 16));
    bytes += name;
    unsigned char digest[SHA_DIGEST_LENGTH];
    SHA1(reinterpret_cast<const unsigned char*>(bytes.data()), bytes.size(),
         digest);
    digest[6] = static_cast<unsigned char>((digest[6] & 0x0f) | 0x50);
    digest[8] = static_cast<unsigned char>((digest[8] & 0x3f) | 0x80);
    static const char* kHex = "0123456789abcdef";
    std::string out;
    for (int i = 0; i < 16; ++i) {
        if (i == 4 || i == 6 || i == 8 || i == 10) out += '-';
        out += kHex[digest[i] >> 4];
        out += kHex[digest[i] & 0xf];
    }
    return out;
}

// NYTimesBaseIE._call_api. The DNS namespace UUID is transcribed (it
// is an identifier, not a credential).
Value nytimes_call_api(ExtractContext& ctx, const std::string& media_id) {
    std::string video_uuid =
        uuid5_str("36dd619a-56dc-595b-9e09-37f4152c7b5d", "video");
    std::string media_uuid = uuid5_str(video_uuid, media_id);
    Value variables = Value::object({});
    variables.set("id", Value("nyt://video/" + media_uuid));
    Value body = Value::object({});
    body.set("query", Value(kNyTimesGraphqlQuery));
    body.set("variables", variables);
    auto data = post_json(
        ctx, "https://samizdat-graphql.nytimes.com/graphql/v2", media_id,
        body.dump(), false,
        {{"Content-Type", "application/json"},
         {"Nyt-App-Type", "vhs"},
         {"Nyt-App-Version", "v3.52.21"},
         {"Nyt-Token", "PLACEHOLDER"},
         {"Origin", "https://nytimes.com"}});
    if (!data) return Value::object({});
    const Value* d = jget(*data, "data");
    const Value* video = d ? jget(*d, "video") : nullptr;
    if (!video || !video->is_object()) return Value::object({});
    return *video;
}

// NYTimesBaseIE._extract_thumbnails; nullopt mirrors Python's
// traverse_obj(..., default=None) on an empty result.
std::optional<Value> nytimes_thumbnails(const std::vector<const Value*>& thumbs) {
    Value out = Value::array({});
    for (const Value* thumb : thumbs) {
        if (!thumb || !thumb->is_object()) continue;
        if (!trav_url(jget(*thumb, "url"))) continue;
        Value t = Value::object({});
        t.set("url", str_or_null(jstr(*thumb, "url")));
        t.set("width", ll_or_null(trav_int(jget(*thumb, "width"))));
        t.set("height", ll_or_null(trav_int(jget(*thumb, "height"))));
        out.as_array().push_back(t);
    }
    if (out.as_array().empty()) return std::nullopt;
    return out;
}
// promotionalMedia.crops/assetCrops -> renditions, flattened.
std::vector<const Value*> nytimes_crop_renditions(const Value& holder,
                                                  const std::string& crops_key) {
    std::vector<const Value*> out;
    const Value* media = jget(holder, "promotionalMedia");
    const Value* crops = media ? jget(*media, crops_key) : nullptr;
    if (crops && crops->is_array()) {
        for (const Value& crop : crops->as_array()) {
            const Value* renditions = jget(crop, "renditions");
            if (renditions && renditions->is_array())
                for (const Value& r : renditions->as_array()) out.push_back(&r);
        }
    }
    return out;
}

// NYTimesBaseIE._extract_formats_and_subtitles.
std::pair<Value, Value> nytimes_formats_and_subtitles(
    ExtractContext& ctx, const std::optional<std::string>& video_id,
    const Value& content) {
    std::set<std::string> urls;
    Value formats = Value::array({});
    Value subtitles = Value::object({});
    const Value* renditions = jget(content, "renditions");
    if (renditions && renditions->is_array()) {
        for (const Value& video : renditions->as_array()) {
            if (!video.is_object()) continue;
            auto video_url = jstr(video, "url");
            auto format_id = jstr(video, "type");
            if (!video_url || video_url->empty() ||
                format_id.value_or("") == "thumbs" ||
                urls.count(*video_url))
                continue;
            urls.insert(*video_url);
            auto ext = mimetype2ext(jstr(video, "mimetype"));
            if (!ext) ext = determine_ext(*video_url);
            if (ext && *ext == "m3u8") {
                M3u8Opts o;
                o.ext = std::string("mp4");
                o.entry_protocol = "m3u8_native";
                o.m3u8_id = format_id.value_or("hls");
                if (o.m3u8_id->empty()) o.m3u8_id = std::string("hls");
                o.fatal = false;
                auto [fmts, subs] =
                    ctx.m3u8_formats_and_subtitles(*video_url, video_id, o);
                for (auto& f : fmts) formats.as_array().push_back(f);
                subtitles = merge_subtitles({subs}, subtitles);
            } else if (ext && *ext == "mpd") {
                continue;  // all mpd urls give 404 errors
            } else {
                Value fmt = Value::object({});
                fmt.set("url", Value(*video_url));
                fmt.set("format_id", str_or_null(format_id));
                auto vcodec = jstr(video, "videoencoding");
                if (!vcodec) vcodec = jstr(video, "video_codec");
                fmt.set("vcodec", str_or_null(vcodec));
                fmt.set("width", ll_or_null(trav_int(jget(video, "width"))));
                fmt.set("height", ll_or_null(trav_int(jget(video, "height"))));
                std::optional<long long> filesize;
                const Value* fs = jget(video, "file_size");
                if (!fs) fs = jget(video, "fileSize");
                if (fs) {
                    if (fs->is_object()) filesize = trav_int(jget(*fs, "value"));
                    else filesize = int_or_none(*fs);
                }
                fmt.set("filesize", ll_or_null(filesize));
                auto tbr = trav_int(jget(video, "bitrate"));
                fmt.set("tbr", ll_or_null(tbr ? int_or_none(Value(
                                                    static_cast<double>(*tbr)),
                                                1000)
                                              : std::nullopt));
                fmt.set("ext", str_or_null(ext));
                formats.as_array().push_back(fmt);
            }
        }
    }
    return {formats, subtitles};
}

// NYTimesBaseIE._extract_video.
Value nytimes_extract_video(ExtractContext& ctx, const std::string& media_id) {
    Value data = nytimes_call_api(ctx, media_id);
    auto [formats, subtitles] =
        nytimes_formats_and_subtitles(ctx, media_id, data);
    Value info = Value::object({});
    info.set("id", Value(media_id));
    info.set("title", str_or_null(jstr(data, "promotionalHeadline")));
    info.set("description", str_or_null(jstr(data, "summary")));
    info.set("timestamp",
             ll_or_null(trav_iso8601(jget(data, "firstPublished"))));
    const Value* duration = jget(data, "duration");
    info.set("duration", num_or_null(duration ? float_or_none(*duration, 1000)
                                              : std::nullopt));
    std::string creator;
    const Value* bylines = jget(data, "bylines");
    if (bylines && bylines->is_array()) {
        for (const Value& byline : bylines->as_array()) {
            auto rendered = jstr(byline, "renderedRepresentation");
            if (!rendered) continue;
            if (!creator.empty()) creator += ", ";
            creator += remove_start(*rendered, "By ");
        }
    }
    info.set("creator", Value(creator));
    info.set("formats", formats);
    info.set("subtitles", subtitles);
    auto thumbs = nytimes_thumbnails(nytimes_crop_renditions(data, "crops"));
    info.set("thumbnails", thumbs ? *thumbs : Value());
    return info;
}

IE_CLASS(NYTimesIE, "NYTimes",
         R"RE(https?://(?:(?:www\.)?nytimes\.com/video/(?:[^/]+/)+?|graphics8\.nytimes\.com/bcvideo/\d+(?:\.\d+)?/iframe/embed\.html\?videoId=)(?P<id>\d+))RE")
    return nytimes_extract_video(ctx, match_id(url).value_or(""));
IE_END

// Python's (?!books|podcasts) negative lookahead is dropped (PyRegex
// has no lookahead), so books/podcasts article URLs also match here.
IE_CLASS(NYTimesArticleIE, "NYTimesArticle",
         R"RE(https?://(?:www\.)?nytimes\.com/\d{4}/\d{2}/\d{2}/[^/?#]+/(?:\w+/)?(?P<id>[^./?#]+)(?:\.html)?)RE")
    std::string page_id = match_id(url).value_or("");
    // Python passes impersonate=True; the injected fetcher has no
    // impersonation knob, so it is dropped.
    auto webpage = ctx.webpage(url, page_id);
    if (!webpage) throw ExtractorError("Unable to download webpage");
    Value preloaded = search_json(
        R"RE(window\.__preloadedData\s*=)RE", *webpage, "media details",
        page_id, "", R"RE({(?s:.+)})RE", true, std::nullopt,
        [](const std::string& s) { return replace_all(s, "undefined", "null"); },
        ctx.warn);
    const Value* initial = jget(preloaded, "initialData");
    const Value* d = initial ? jget(*initial, "data") : nullptr;
    const Value* art = d ? jget(*d, "article") : nullptr;
    if (!art) throw ExtractorError("Unable to extract article data");
    const Value* body = jget(*art, "sprinkledBody");
    const Value* content = body ? jget(*body, "content") : nullptr;
    if (!content || !content->is_array())
        throw ExtractorError("Unable to extract article content");

    // Media blocks: the lede block first (with the article sourceId as
    // fallback), then every top-level 'media' block, mirroring
    // traverse_obj(content, (..., 'ledeMedia', block_filter, any)) and
    // traverse_obj(content, (..., block_filter)).
    std::vector<Value> blocks;
    auto is_media_block = [](const Value* v) {
        if (!v || !v->is_object()) return false;
        auto type = jstr(*v, "__typename").value_or("");
        return type == "Video" || type == "Audio";
    };
    for (const Value& item : content->as_array()) {
        const Value* lede = jget(item, "ledeMedia");
        const Value* media = lede ? jget(*lede, "media") : nullptr;
        if (is_media_block(media)) {
            Value block = media->deep_copy();
            if (!block.contains("sourceId")) {
                const Value* sid = jget(*art, "sourceId");
                block.set("sourceId", sid ? *sid : Value());
            }
            blocks.push_back(block);
            break;
        }
    }
    for (const Value& item : content->as_array()) {
        const Value* media = jget(item, "media");
        if (is_media_block(media)) blocks.push_back(media->deep_copy());
    }
    if (blocks.empty())
        throw ExtractorError("Unable to extract any media blocks from webpage");

    Value common = Value::object({});
    auto html_title = html_extract_title(*webpage, "title", nonfatal_opts(ctx));
    common.set("title", str_or_null(html_title ? std::optional<std::string>(
                                                     remove_end(*html_title,
                                                                " - The New York Times"))
                                               : std::nullopt));
    std::optional<std::string> description;
    for (const Value& item : content->as_array()) {
        const Value* summary = jget(item, "summary");
        const Value* scontent = summary ? jget(*summary, "content") : nullptr;
        if (scontent && scontent->is_array()) {
            for (const Value& part : scontent->as_array()) {
                if (auto text = jstr(part, "text")) {
                    description = text;
                    break;
                }
            }
        }
        if (description) break;
    }
    if (!description)
        description = html_search_meta({"og:description", "twitter:description"},
                                       *webpage, std::nullopt,
                                       nonfatal_opts(ctx));
    common.set("description", str_or_null(description));
    common.set("timestamp",
               ll_or_null(trav_iso8601(jget(*art, "firstPublished"))));
    Value creators = Value::array({});
    const Value* bylines = jget(*art, "bylines");
    if (bylines && bylines->is_array()) {
        for (const Value& byline : bylines->as_array()) {
            const Value* cs = jget(byline, "creators");
            if (cs && cs->is_array())
                for (const Value& c : cs->as_array())
                    if (auto name = jstr(c, "displayName"))
                        creators.as_array().push_back(Value(*name));
        }
    }
    common.set("creators", creators);
    auto common_thumbs =
        nytimes_thumbnails(nytimes_crop_renditions(*art, "assetCrops"));
    common.set("thumbnails", common_thumbs ? *common_thumbs : Value());

    Value entries = Value::array({});
    for (const Value& block : blocks) {
        // _extract_content_from_block
        Value entry = Value::object({});
        auto block_id = jstr_or_num(block, "sourceId");
        // traverse {str}: a numeric sourceId does not pass.
        if (const Value* sid = jget(block, "sourceId");
            sid && !sid->is_string())
            block_id = std::nullopt;
        set_if(entry, "id", block_id);
        const Value* block_bylines = jget(block, "bylines");
        if (block_bylines && block_bylines->is_array() &&
            !block_bylines->as_array().empty())
            set_if(entry, "uploader",
                   jstr(block_bylines->as_array()[0], "renderedRepresentation"));
        std::optional<double> duration;
        if (const Value* dur = jget(block, "duration"))
            duration = float_or_none(*dur, 1000);
        if (!duration) {
            if (auto length = trav_int(jget(block, "length")))
                duration = static_cast<double>(*length);
        }
        set_if_num(entry, "duration", duration);
        set_if_ll(entry, "timestamp",
                  trav_iso8601(jget(block, "firstPublished")));
        set_if(entry, "series", jstr(block, "podcastSeries"));
        auto [formats, subtitles] =
            nytimes_formats_and_subtitles(ctx, block_id, block);
        auto file_url = trav_url(jget(block, "fileUrl"));
        if (formats.as_array().empty() && file_url) {
            Value fmt = Value::object({});
            fmt.set("url", Value(*file_url));
            fmt.set("vcodec", Value("none"));
            formats.as_array().push_back(fmt);
        }
        auto thumbs =
            nytimes_thumbnails(nytimes_crop_renditions(block, "crops"));
        entry.set("thumbnails", thumbs ? *thumbs : Value());
        entry.set("formats", formats);
        entry.set("subtitles", subtitles);
        // merge_dicts(entry, common): entry wins, common fills gaps.
        entries.as_array().push_back(merge_dicts({entry, common}));
    }
    if (entries.as_array().size() > 1) {
        Value extra = common.deep_copy();
        extra.erase("title");
        extra.erase("description");
        return playlist_result(entries, page_id, jstr(common, "title"),
                               jstr(common, "description"), false, extra);
    }
    Value info = Value::object({});
    info.set("id", Value(page_id));
    for (const auto& [k, v] : entries.as_array()[0].as_object())
        info.set(k, v);
    return info;
IE_END

IE_CLASS(NYTimesCookingIE, "NYTimesCooking",
         R"RE(https?://cooking\.nytimes\.com/guides/(?P<id>[\w-]+))RE")
    std::string page_id = match_id(url).value_or("");
    auto webpage = ctx.webpage(url, page_id);
    if (!webpage) throw ExtractorError("Unable to download webpage");
    auto title = html_search_meta({"og:title", "twitter:title"}, *webpage,
                                  std::nullopt, nonfatal_opts(ctx));
    auto description = html_search_meta(
        {"og:description", "twitter:description"}, *webpage, std::nullopt,
        nonfatal_opts(ctx));
    std::string lead_video_id = rx_fatal(
        ctx, {R"RE(data-video-player-id="(\d+)"></div>)RE"}, *webpage,
        "lead video");
    std::vector<std::string> media_ids;
    for (const std::string& element :
         get_elements_html_by_class("video-item", *webpage)) {
        Value attrs = extract_attributes(element);
        if (auto id = jstr(attrs, "data-video-id")) media_ids.push_back(*id);
    }
    if (!media_ids.empty()) {
        media_ids.push_back(lead_video_id);
        Value entries = Value::array({});
        for (const auto& id : media_ids)
            entries.as_array().push_back(nytimes_extract_video(ctx, id));
        return playlist_result(entries, page_id, title, description);
    }
    Value info = nytimes_extract_video(ctx, lead_video_id);
    info.set("title", str_or_null(title));
    info.set("description", str_or_null(description));
    info.set("creator",
             str_or_null(rx_opt(ctx,
                                {R"RE(<span itemprop="author">([^<]+)</span></p>)RE"},
                                *webpage, "author")));
    return info;
IE_END

IE_CLASS(NYTimesCookingRecipeIE, "NYTimesCookingRecipe",
         R"RE(https?://cooking\.nytimes\.com/recipes/(?P<id>\d+))RE")
    std::string page_id = match_id(url).value_or("");
    auto webpage = ctx.webpage(url, page_id);
    if (!webpage) throw ExtractorError("Unable to download webpage");
    Value nextjs = search_nextjs_data(*webpage, page_id);
    const Value* props = jget(nextjs, "props");
    const Value* page_props = props ? jget(*props, "pageProps") : nullptr;
    const Value* recipe = page_props ? jget(*page_props, "recipe") : nullptr;
    if (!recipe) throw ExtractorError("Unable to extract recipe data");
    auto video_src = jstr(*recipe, "videoSrc");
    if (!video_src) throw ExtractorError("Unable to extract video source");
    M3u8Opts o;
    o.ext = std::string("mp4");
    o.m3u8_id = std::string("hls");
    auto [formats, subtitles] =
        ctx.m3u8_formats_and_subtitles(*video_src, page_id, o);
    Value info = Value::object({});
    const Value* id = jget(*recipe, "id");
    set_if(info, "id", id ? str_or_none(*id) : std::nullopt);
    set_if(info, "title", jstr(*recipe, "title"));
    auto topnote = jstr(*recipe, "topnote");
    if (topnote) set_if(info, "description", clean_html(topnote));
    set_if_ll(info, "timestamp", trav_int(jget(*recipe, "publishedAt")));
    const Value* attribution = jget(*recipe, "contentAttribution");
    if (attribution) set_if(info, "creator", jstr(*attribution, "cardByline"));
    Value fmts = Value::array({});
    for (auto& f : formats) fmts.as_array().push_back(f);
    info.set("formats", fmts);
    info.set("subtitles", subtitles);
    Value thumbnails = Value::array({});
    const Value* image = jget(*recipe, "image");
    const Value* crops = image ? jget(*image, "crops") : nullptr;
    const Value* recipe_crops = crops ? jget(*crops, "recipe") : nullptr;
    if (recipe_crops && recipe_crops->is_array()) {
        for (const Value& thumb : recipe_crops->as_array()) {
            if (auto thumb_url = trav_url(&thumb))
                thumbnails.as_array().push_back(
                    Value::object({{"url", Value(*thumb_url)}}));
        }
    }
    info.set("thumbnails", thumbnails);
    return info;
IE_END

}  // namespace

void register_final55_extractors(
    std::vector<std::shared_ptr<InfoExtractor>>& out) {
    // Gallery/album before Imgur: the dropped negative lookahead (see
    // ImgurIE) would otherwise swallow gallery/album URLs.
    out.push_back(std::make_shared<ImgurGalleryIE>());
    out.push_back(std::make_shared<ImgurAlbumIE>());
    out.push_back(std::make_shared<ImgurIE>());
    // MLB before MLBVideo (belt-and-braces; MLBVideoIE::suitable
    // now defers to MLBIE itself, as upstream).
    out.push_back(std::make_shared<MLBIE>());
    out.push_back(std::make_shared<MLBVideoIE>());
    out.push_back(std::make_shared<MLBTVIE>());
    out.push_back(std::make_shared<MLBArticleIE>());
    out.push_back(std::make_shared<NFLIE>());
    out.push_back(std::make_shared<NFLArticleIE>());
    out.push_back(std::make_shared<NFLPlusReplayIE>());
    out.push_back(std::make_shared<NFLPlusEpisodeIE>());
    out.push_back(std::make_shared<NYTimesIE>());
    out.push_back(std::make_shared<NYTimesArticleIE>());
    out.push_back(std::make_shared<NYTimesCookingIE>());
    out.push_back(std::make_shared<NYTimesCookingRecipeIE>());
}

}  // namespace ytdlp
