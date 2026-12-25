// Site extractors, group 43. See extractors_group43.hpp.
#include "extractors_group43.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <regex>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "extractor_common.hpp"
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

std::optional<std::string> rx_opt(ExtractContext& ctx, const std::vector<std::string>& pats,
                                  const std::string& text, const std::string& name,
                                  const std::string& group = "1") {
    SearchOpts o;
    o.fatal = false;
    o.warn = ctx.warn;
    std::optional<Value> v;
    bool numeric = !group.empty() &&
                   std::all_of(group.begin(), group.end(),
                               [](unsigned char c) { return std::isdigit(c); });
    if (numeric) v = search_regex_group(pats, text, name, std::stoi(group), o);
    else v = search_regex_group(pats, text, name, group, o);
    if (!v || !v->is_string()) return std::nullopt;
    return v->as_string();
}
std::string rx_fatal(ExtractContext& ctx, const std::vector<std::string>& pats,
                     const std::string& text, const std::string& name,
                     const std::string& group = "1") {
    auto v = rx_opt(ctx, pats, text, name, group);
    if (!v) throw RegexNotFoundError("Unable to extract " + name);
    return *v;
}
Value str_or_null(const std::optional<std::string>& s) { return s ? Value(*s) : Value(); }
Value ll_or_null(const std::optional<long long>& v) {
    return v ? Value(static_cast<double>(*v)) : Value();
}
const Value* jget(const Value& v, const std::string& key) {
    return v.is_object() ? v.find(key) : nullptr;
}
std::optional<std::string> jstr(const Value& v, const std::string& key) {
    const Value* f = jget(v, key);
    if (f && f->is_string()) return f->as_string();
    return std::nullopt;
}
std::optional<std::string> jstr_or_num(const Value& v, const std::string& key) {
    const Value* f = jget(v, key);
    if (!f) return std::nullopt;
    if (f->is_string()) return f->as_string();
    if (f->is_number()) return std::to_string(static_cast<long long>(f->as_number()));
    return std::nullopt;
}
std::optional<std::string> turl(const Value& v, const std::string& key) {
    auto s = jstr(v, key);
    return s ? url_or_none(*s) : std::nullopt;
}
std::string trim(const std::string& s) {
    size_t a = s.find_first_not_of(" \t\r\n");
    if (a == std::string::npos) return "";
    size_t b = s.find_last_not_of(" \t\r\n");
    return s.substr(a, b - a + 1);
}
std::string archive_id(const std::string& ie_key, const std::string& video_id) {
    std::string k = ie_key;
    std::transform(k.begin(), k.end(), k.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return k + " " + video_id;
}

#define IE_CLASS(name, key, valid)                                    \
    class name : public InfoExtractor {                              \
    public:                                                          \
        std::string ie_key() const override { return key; }         \
        std::string valid_url() const override { return valid; }    \
        Value real_extract(const std::string& url, ExtractContext& ctx) override {
#define IE_END } };

// ---- genericembeds.py ----
// Deviation: Python _VALID_URL=False and GenericIE calls
// _extract_from_webpage(url, webpage); here real_extract fetches the
// webpage itself and returns a playlist_result of the entries.
IE_CLASS(HTML5MediaEmbedIE, "HTML5MediaEmbed", "")
    auto webpage = ctx.webpage(url, std::nullopt);
    if (!webpage) throw ExtractorError("Unable to download webpage");
    std::string video_id = generic_id(url);
    std::string title = generic_title(url, *webpage).value_or(video_id);
    ManifestOpts o;
    o.m3u8_id = "hls";
    auto entries = ctx.html5_entries(url, *webpage, video_id, o);
    Value::Array out_entries;
    int num = 0;
    for (auto& entry : entries) {
        ++num;
        std::string entry_id = video_id + "-" + std::to_string(num);
        entry.set("id", Value(entry_id));
        entry.set("title", Value(title + " (" + std::to_string(num) + ")"));
        entry.set("_old_archive_ids",
                  Value::array({Value(archive_id(
                      "generic", entries.size() > 1 ? entry_id : video_id))}));
        out_entries.push_back(entry);
    }
    return playlist_result(Value(out_entries), video_id, title);
IE_END

// Deviation: _extract_generic_embeds is not ported; iframe embeds in
// the unquoted HTML become url_results and HTML5 media is parsed.
IE_CLASS(QuotedHTMLIE, "QuotedHTML", "")
    auto webpage = ctx.webpage(url, std::nullopt);
    if (!webpage) throw ExtractorError("Unable to download webpage");
    std::string combined;
    static const std::regex data_html_re(R"RE(\bdata-html=(["'])((?:(?!\1).)+)\1)RE");
    auto begin = std::sregex_iterator(webpage->begin(), webpage->end(), data_html_re);
    for (auto it = begin; it != std::sregex_iterator(); ++it) {
        std::string html = (*it)[2].str();
        std::string unquoted = unescape_html(url_unquote(html));
        if (unquoted != html) combined += unquoted;
    }
    Value::Array entries;
    if (!combined.empty()) {
        static const std::regex iframe_re(R"RE(<iframe[^>]+\bsrc=["']([^"']+)["'])RE");
        auto ibegin = std::sregex_iterator(combined.begin(), combined.end(), iframe_re);
        for (auto it = ibegin; it != std::sregex_iterator(); ++it) {
            auto joined = urljoin(url, unescape_html((*it)[1].str()));
            entries.push_back(url_result(joined ? *joined : (*it)[1].str()));
        }
        ManifestOpts o;
        o.m3u8_id = "hls";
        for (auto& entry : ctx.html5_entries(url, combined, generic_id(url), o))
            entries.push_back(entry);
    }
    return playlist_result(Value(entries), generic_id(url));
IE_END

// ---- indavideo.py ----
IE_CLASS(IndavideoEmbedIE, "IndavideoEmbed",
         R"RE(https?://(?:(?:embed\.)?indavideo\.hu/player/video/|assets\.indavideo\.hu/swf/player\.swf\?.*\b(?:v(?:ID|id))=)(?P<id>[\da-f]+))RE")
    std::string video_id = *match_id(url);
    auto resp = ctx.json(
        "https://amfphp.indavideo.hu/SYm0json.php/player.playerHandler.getVideoData/" +
            video_id + "/",
        video_id);
    if (!resp) throw ExtractorError("Unable to download JSON metadata");
    const Value* data = jget(*resp, "data");
    if (!data) throw ExtractorError("Unable to extract data");
    std::vector<std::string> video_urls;
    if (const Value* files = jget(*data, "video_files")) {
        if (files->is_array()) {
            for (const auto& f : files->as_array())
                if (f.is_string()) video_urls.push_back(f.as_string());
        } else if (files->is_object()) {
            for (const auto& [k, f] : files->as_object())
                if (f.is_string()) video_urls.push_back(f.as_string());
        }
    }
    std::sort(video_urls.begin(), video_urls.end());
    video_urls.erase(std::unique(video_urls.begin(), video_urls.end()), video_urls.end());
    const Value* filesh = jget(*data, "filesh");
    Value::Array formats;
    for (const auto& video_url : video_urls) {
        std::optional<long long> height;
        if (auto h = rx_opt(ctx, {R"RE(\.(\d{3,4})\.mp4(?:\?|$))RE"}, video_url, "height"))
            height = str_to_int(*h);
        if (!height && filesh && filesh->is_object() && filesh->as_object().size() == 1)
            height = str_to_int(filesh->as_object()[0].first);
        std::optional<std::string> token;
        if (filesh && filesh->is_object()) {
            if (height) {
                if (const Value* t = filesh->find(std::to_string(*height));
                    t && t->is_string())
                    token = t->as_string();
            }
            if (!token) {
                // Python: filesh.get(str(height)) or first value fallback
                // is in the elided source; accept any single token.
                if (filesh->as_object().size() == 1 &&
                    filesh->as_object()[0].second.is_string())
                    token = filesh->as_object()[0].second.as_string();
            }
        }
        if (!token) continue;
        Value f = Value::object({});
        f.set("url", Value(update_url_query(video_url, {{"token", {*token}}})));
        f.set("height", ll_or_null(height));
        formats.push_back(f);
    }
    std::optional<long long> timestamp;
    if (auto date = jstr(*data, "date"))
        timestamp = parse_iso8601(*date + " +0200", ' ');
    Value::Array thumbnails;
    if (const Value* thumbs = jget(*data, "thumbnails");
        thumbs && thumbs->is_array()) {
        for (const auto& t : thumbs->as_array())
            if (t.is_string())
                thumbnails.push_back(Value::object(
                    {{"url", Value(proto_relative_url(t.as_string()))}}));
    }
    Value::Array tags;
    if (const Value* tag_list = jget(*data, "tags"); tag_list && tag_list->is_array()) {
        for (const auto& tag : tag_list->as_array())
            if (auto title = jstr(tag, "title")) tags.push_back(Value(*title));
    }
    Value out = Value::object({});
    out.set("id", str_or_null(jstr_or_num(*data, "id").has_value()
                                  ? jstr_or_num(*data, "id")
                                  : std::optional<std::string>(video_id)));
    out.set("title", str_or_null(jstr(*data, "title")));
    out.set("description", str_or_null(jstr(*data, "description")));
    out.set("thumbnails", Value(thumbnails));
    out.set("uploader", str_or_null(jstr(*data, "user_name")));
    out.set("uploader_id", str_or_null(jstr_or_num(*data, "user_id")));
    out.set("timestamp", ll_or_null(timestamp));
    const Value* length = jget(*data, "length");
    out.set("duration", length ? ll_or_null(int_or_none(*length)) : Value());
    const Value* age = jget(*data, "age_limit");
    auto age_limit = age ? parse_age_limit(*age) : std::nullopt;
    out.set("age_limit", age_limit ? Value(*age_limit) : Value());
    out.set("tags", Value(tags));
    out.set("formats", Value(formats));
    return out;
IE_END

// ---- nfhsnetwork.py ----
IE_CLASS(NFHSNetworkIE, "NFHSNetwork",
         R"RE(https?://(?:www\.)?nfhsnetwork\.com/events/[\w-]+/(?P<id>(?:gam|evt|dd|)?[\w\d]{0,10}))RE")
    std::string video_id = *match_id(url);
    auto webpage = ctx.webpage(url, video_id);
    if (!webpage) throw ExtractorError("Unable to download webpage");
    auto data = ctx.json("https://cfunity.nfhsnetwork.com/v2/game_or_event/" + video_id,
                         video_id);
    if (!data) throw ExtractorError("Unable to download JSON metadata");
    const Value* publishers = jget(*data, "publishers");
    if (!publishers || !publishers->is_array() || publishers->as_array().empty())
        throw ExtractorError("Unable to extract publishers");
    const Value& publisher = publishers->as_array()[0];
    const Value* broadcasts = jget(publisher, "broadcasts");
    const Value* vods = jget(publisher, "vods");
    const Value* broadcast_list =
        (broadcasts && broadcasts->is_array() && !broadcasts->as_array().empty())
            ? broadcasts
            : vods;
    if (!broadcast_list || !broadcast_list->is_array() ||
        broadcast_list->as_array().empty())
        throw ExtractorError("Unable to extract broadcasts");
    const Value& broadcast = broadcast_list->as_array()[0];
    std::string pub_type = jstr(publisher, "type").value_or("");
    std::string prefix = pub_type == "school" ? "schools"
                         : pub_type.find("association") != std::string::npos
                             ? "associations"
                         : (pub_type == "publisher" || pub_type == "affiliate")
                             ? "affiliates"
                             : "schools";
    bool is_live = false;
    if (const Value* on_air = jget(broadcast, "on_air"); on_air && on_air->truthy())
        is_live = true;
    if (jstr(broadcast, "status") == std::optional<std::string>("on_air")) is_live = true;
    std::string title = og_search_title(*webpage).value_or("");
    if (title.empty())
        title = rx_opt(ctx, {R"RE(<h1 class="sr-hidden">(.*?)</h1>)RE"}, *webpage, "title")
                    .value_or("");
    title = trim(title.substr(0, title.find('|')));
    std::string video_type = is_live ? "broadcasts" : "vods";
    std::optional<std::string> key;
    if (is_live) key = jstr_or_num(broadcast, "key");
    else if (vods && vods->is_array() && !vods->as_array().empty())
        key = jstr_or_num(vods->as_array()[0], "key");
    if (!key) throw ExtractorError("Unable to extract key");
    auto url_resp = ctx.json("https://cfunity.nfhsnetwork.com/v2/" + video_type + "/" +
                                 *key + "/url",
                             video_id);
    if (!url_resp) throw ExtractorError("Unable to download JSON metadata");
    auto m3u8_url = jstr(*url_resp, "video_url");
    if (!m3u8_url) throw ExtractorError("Unable to extract video_url");
    M3u8Opts o;
    o.ext = "mp4";
    o.live = is_live;
    auto formats = ctx.m3u8_formats(*m3u8_url, video_id, o);
    Value out = Value::object({});
    out.set("id", Value(video_id));
    out.set("title", Value(title));
    out.set("formats", Value(Value::Array(formats.begin(), formats.end())));
    out.set("description", str_or_null(jstr(broadcast, "description")));
    auto start = jstr(*data, "local_start_time");
    out.set("timestamp", start ? ll_or_null(unified_timestamp(*start)) : Value());
    out.set("uploader", str_or_null(jstr(publisher, "formatted_name")
                                        ? jstr(publisher, "formatted_name")
                                        : jstr(publisher, "name")));
    out.set("uploader_id", str_or_null(jstr_or_num(publisher, "publisher_key")));
    out.set("uploader_url",
            Value("https://www.nfhsnetwork.com/" + prefix + "/" +
                  jstr(publisher, "slug").value_or("")));
    out.set("location", Value(jstr(*data, "city").value_or("") + ", " +
                              jstr(*data, "state_name").value_or("")));
    out.set("upload_date", start ? str_or_null(unified_strdate(*start)) : Value());
    out.set("is_live", Value(is_live));
    out.set("_format_sort_fields", Value::array({Value("res"), Value("tbr")}));
    return out;
IE_END

// ---- lefigaro.py ----
IE_CLASS(LeFigaroVideoEmbedIE, "LeFigaroVideoEmbed",
         R"RE(https?://video\.lefigaro\.fr/embed/[^?#]+/(?P<id>[\w-]+))RE")
    std::string display_id = *match_id(url);
    auto webpage = ctx.webpage(url, display_id);
    if (!webpage) throw ExtractorError("Unable to download webpage");
    Value next = search_nextjs_data(*webpage, display_id);
    const Value* props = jget(next, "props");
    const Value* page_props = props ? jget(*props, "pageProps") : nullptr;
    const Value* initial = page_props ? jget(*page_props, "initialProps") : nullptr;
    const Value* page_data = initial ? jget(*initial, "pageData") : nullptr;
    const Value* player = page_data ? jget(*page_data, "playerData") : nullptr;
    if (!player) throw ExtractorError("Unable to extract playerData");
    auto video_id = jstr_or_num(*player, "videoId");
    if (!video_id) throw ExtractorError("Unable to extract videoId");
    Value extra = Value::object({});
    extra.set("description", str_or_null(jstr(*player, "description")));
    extra.set("thumbnail", str_or_null(jstr(*player, "poster")));
    return url_result("jwplatform:" + *video_id, std::nullopt, std::nullopt,
                      jstr(*player, "title"), false, extra);
IE_END

// Deviation: InAdvancePagedList is materialized eagerly (all pages).
IE_CLASS(LeFigaroVideoSectionIE, "LeFigaroVideoSection",
         R"RE(https?://video\.lefigaro\.fr/figaro/(?P<id>[\w-]+)/?(?:[#?]|$))RE")
    std::string display_id = *match_id(url);
    auto fetch_page = [&](int page_num) -> std::optional<Value> {
        std::string variables = "{\"slug\":\"" + display_id +
                                "\",\"videosLimit\":20,\"sort\":\"DESC\","
                                "\"order\":\"PUBLISHED_AT\",\"page\":" +
                                std::to_string(page_num) + "}";
        return ctx.json("https://api-graphql.lefigaro.fr/graphql", display_id, true,
                        std::nullopt,
                        {{"id", "flive-website_UpdateListPage_"
                                "1fb260f996bca2d78960805ac382544186b3225f5bedb43ad08b9b8abef79af6"},
                         {"variables", variables}});
    };
    auto initial = fetch_page(1);
    if (!initial) throw ExtractorError("Unable to download JSON metadata");
    const Value* data = jget(*initial, "data");
    const Value* playlist = data ? jget(*data, "playlist") : nullptr;
    if (!playlist) throw ExtractorError("Unable to extract playlist");
    const Value* count = jget(*playlist, "videoCount");
    long long video_count = count ? int_or_none(*count).value_or(0) : 0;
    int pages = static_cast<int>(std::ceil(video_count / 20.0));
    Value::Array entries;
    for (int page = 1; page <= pages; ++page) {
        std::optional<Value> resp = page == 1 ? initial : fetch_page(page);
        if (!resp) continue;
        const Value* d = jget(*resp, "data");
        const Value* pl = d ? jget(*d, "playlist") : nullptr;
        const Value* json_ld = pl ? jget(*pl, "jsonLd") : nullptr;
        if (!json_ld || !json_ld->is_array() || json_ld->as_array().empty()) continue;
        const Value* items = jget(json_ld->as_array()[0], "itemListElement");
        if (!items || !items->is_array()) continue;
        for (const auto& video : items->as_array()) {
            auto embed = jstr(video, "embedUrl");
            if (!embed) continue;
            Value extra = Value::object({});
            extra.set("description", str_or_null(jstr(video, "description")));
            extra.set("thumbnail", str_or_null(jstr(video, "thumbnailUrl")));
            entries.push_back(url_result(*embed, std::string("LeFigaroVideoEmbed"),
                                         std::nullopt, jstr(video, "name"), false,
                                         extra));
        }
    }
    return playlist_result(Value(entries), display_id, jstr(*playlist, "title"));
IE_END

// ---- mdr.py ----
// XML is read with regexes over the raw document (no XPath port);
// asset/source structure follows Python's ./assets/asset walk.
IE_CLASS(MDRIE, "MDR", R"RE(https?://(?:www\.)?mdr\.de/(?:.*)/[a-z-]+-?(?P<id>\d+)(?:_.+?)?\.html)RE")
    std::string video_id = *match_id(url);
    auto webpage = ctx.webpage(url, video_id);
    if (!webpage) throw ExtractorError("Unable to download webpage");
    std::string data_url = rx_fatal(
        ctx,
        {R"RE((?:dataURL|playerXml(?:["'])?)\s*:\s*(["'])(?P<url>.+?-avCustom\.xml)\1)RE"},
        *webpage, "data url", "url");
    // Python: .replace('\\/', '/')
    for (size_t pos = 0; (pos = data_url.find("\\/", pos)) != std::string::npos;)
        data_url.replace(pos, 2, "/");
    auto joined = urljoin(url, data_url);
    auto doc = ctx.xml(joined ? *joined : data_url, video_id);
    if (!doc) throw ExtractorError("Unable to download XML metadata");
    auto xml_text = [&](const std::string& tag) -> std::optional<std::string> {
        auto v = rx_opt(ctx, {"<" + tag + "(?:\\s[^>]*)?>([^<]+)</" + tag + ">"}, *doc, tag);
        return v ? std::optional<std::string>(trim(unescape_html(*v))) : std::nullopt;
    };
    std::string title = xml_text("title").value_or(
        xml_text("broadcastName").value_or(""));
    if (title.empty()) throw ExtractorError("Unable to extract title");
    auto type = xml_text("type");
    Value::Array formats;
    std::set<std::string> processed;
    static const std::regex asset_re(R"RE(<asset(?:\s[^>]*)?>([\s\S]+?)</asset>)RE");
    auto abegin = std::sregex_iterator(doc->begin(), doc->end(), asset_re);
    for (auto ait = abegin; ait != std::sregex_iterator(); ++ait) {
        std::string asset = (*ait)[1].str();
        auto asset_text = [&](const std::string& tag) -> std::optional<std::string> {
            auto v = rx_opt(ctx, {"<" + tag + "(?:\\s[^>]*)?>([^<]+)</" + tag + ">"},
                            asset, tag);
            return v ? std::optional<std::string>(trim(unescape_html(*v))) : std::nullopt;
        };
        for (const char* source : {"download", "progressiveDownload",
                                   "dynamicHttpStreamingRedirector",
                                   "adaptiveHttpStreamingRedirector"}) {
            auto video_url = asset_text(std::string(source) + "Url");
            if (!video_url) continue;
            auto valid = url_or_none(*video_url);
            if (!valid || processed.count(*valid)) continue;
            processed.insert(*valid);
            auto ext = determine_ext(*valid);
            if (ext && *ext == "m3u8") {
                M3u8Opts o;
                o.ext = "mp4";
                o.quality = 1;
                o.m3u8_id = "HLS";
                o.fatal = false;
                for (auto& f : ctx.m3u8_formats(*valid, video_id, o))
                    formats.push_back(f);
            } else if (ext && *ext == "f4m") {
                ManifestOpts o;
                o.quality = 1;
                o.f4m_id = "HDS";
                o.fatal = false;
                for (auto& f : ctx.f4m_formats(
                         *valid + "?hdcore=3.7.0&plugin=aasp-3.7.0.39.44", video_id, o))
                    formats.push_back(f);
            } else {
                std::string media_type = asset_text("mediaType").value_or("MP4");
                auto vbr = asset_text("bitrateVideo")
                               ? int_or_none(Value(*asset_text("bitrateVideo")), 1000)
                               : std::nullopt;
                auto abr = asset_text("bitrateAudio")
                               ? int_or_none(Value(*asset_text("bitrateAudio")), 1000)
                               : std::nullopt;
                Value f = Value::object({});
                f.set("url", Value(*valid));
                std::string fid = media_type;
                if (vbr || abr)
                    fid += " " + std::to_string(vbr ? *vbr : *abr);
                f.set("format_id", Value(fid));
                f.set("filesize", asset_text("fileSize")
                                      ? ll_or_null(int_or_none(
                                            Value(*asset_text("fileSize"))))
                                      : Value());
                f.set("abr", ll_or_null(abr));
                f.set("vbr", ll_or_null(vbr));
                if (vbr) {
                    f.set("width", asset_text("frameWidth")
                                       ? ll_or_null(int_or_none(
                                             Value(*asset_text("frameWidth"))))
                                       : Value());
                    f.set("height", asset_text("frameHeight")
                                        ? ll_or_null(int_or_none(
                                              Value(*asset_text("frameHeight"))))
                                        : Value());
                }
                if (type && *type == "audio") f.set("vcodec", Value("none"));
                formats.push_back(f);
            }
        }
    }
    Value out = Value::object({});
    out.set("id", Value(video_id));
    out.set("title", Value(title));
    out.set("description", str_or_null(xml_text("broadcastDescription")));
    std::optional<std::string> date = xml_text("broadcastDate");
    if (!date) date = xml_text("broadcastStartDate");
    if (!date) date = xml_text("broadcastEndDate");
    out.set("timestamp", date ? ll_or_null(parse_iso8601(*date)) : Value());
    auto duration = xml_text("duration");
    out.set("duration", duration ? ll_or_null(parse_duration(*duration)) : Value());
    out.set("uploader", str_or_null(xml_text("rights")));
    out.set("formats", Value(formats));
    return out;
IE_END

// ---- libraryofcongress.py ----
IE_CLASS(LibraryOfCongressIE, "LibraryOfCongress",
         R"RE(https?://(?:www\.)?loc\.gov/(?:item/|today/cyberlc/feature_wdesc\.php\?.*\brec=)(?P<id>[0-9a-z_.]+))RE")
    std::string video_id = *match_id(url);
    auto webpage = ctx.webpage(url, video_id);
    if (!webpage) throw ExtractorError("Unable to download webpage");
    std::string media_id = rx_fatal(
        ctx,
        {R"RE(id=(["'])media-player-(?P<id>.+?)\1)RE",
         R"RE(<video[^>]+id=(["'])uuid-(?P<id>.+?)\1)RE",
         R"RE(<video[^>]+data-uuid=(["'])(?P<id>.+?)\1)RE",
         R"RE(mediaObjectId\s*:\s*(["'])(?P<id>.+?)\1)RE",
         R"RE(data-tab="share-media-(?P<id>[0-9A-F]{32})")RE"},
        *webpage, "media id", "id");
    auto resp = ctx.json("https://media.loc.gov/services/v1/media?id=" + media_id +
                             "&context=json",
                         media_id);
    if (!resp) throw ExtractorError("Unable to download JSON metadata");
    const Value* data = jget(*resp, "mediaObject");
    if (!data) throw ExtractorError("Unable to extract mediaObject");
    const Value* derivatives = jget(*data, "derivatives");
    if (!derivatives || !derivatives->is_array() || derivatives->as_array().empty())
        throw ExtractorError("Unable to extract derivatives");
    const Value& derivative = derivatives->as_array()[0];
    auto media_url_opt = jstr(derivative, "derivativeUrl");
    if (!media_url_opt) throw ExtractorError("Unable to extract derivativeUrl");
    std::string media_url = *media_url_opt;
    std::string title = jstr(derivative, "shortName")
                            .value_or(jstr(*data, "shortName")
                                          .value_or(og_search_title(*webpage).value_or("")));
    for (size_t pos = 0; (pos = media_url.find("rtmp", pos)) != std::string::npos; pos += 5)
        media_url.replace(pos, 4, "https");
    std::string media_type = jstr(*data, "mediaType").value_or("v");
    std::transform(media_type.begin(), media_type.end(), media_type.begin(),
                   [](unsigned char c) { return std::tolower(c); });
    bool is_video = media_type == "v";
    auto ext = determine_ext(media_url);
    if (!ext || (*ext != "mp4" && *ext != "mp3"))
        media_url += is_video ? ".mp4" : ".mp3";
    Value::Array formats;
    if (media_url.find("/vod/mp4:") != std::string::npos) {
        std::string hls = media_url;
        hls.replace(hls.find("/vod/mp4:"), 9, "/hls-vod/media/");
        Value f = Value::object({});
        f.set("url", Value(hls + ".m3u8"));
        f.set("format_id", Value("hls"));
        f.set("ext", Value("mp4"));
        f.set("protocol", Value("m3u8_native"));
        f.set("quality", Value(1));
        formats.push_back(f);
    }
    {
        static const std::regex strip_re(R"RE((://[^/]+/)(?:[^/]+/)*(?:mp4|mp3):)RE");
        Value f = Value::object({});
        f.set("url", Value(std::regex_replace(media_url, strip_re, "$1")));
        f.set("format_id", Value("http"));
        f.set("quality", Value(1));
        if (!is_video) f.set("vcodec", Value("none"));
        formats.push_back(f);
    }
    std::set<std::string> download_urls;
    static const std::regex option_re(
        R"RE(<option[^>]+value=(["'])(.+?)\1[^>]+data-file-download=[^>]+>\s*(.+?)(?:(?:&nbsp;|\s+)\((.+?)\))?\s*<)RE");
    auto obegin = std::sregex_iterator(webpage->begin(), webpage->end(), option_re);
    for (auto it = obegin; it != std::sregex_iterator(); ++it) {
        const auto& m = *it;
        std::string format_id = trim(m[3].str());
        std::transform(format_id.begin(), format_id.end(), format_id.begin(),
                       [](unsigned char c) { return std::tolower(c); });
        if (format_id == "gif" || format_id == "jpeg") continue;
        std::string download_url = m[2].str();
        if (download_urls.count(download_url)) continue;
        download_urls.insert(download_url);
        Value f = Value::object({});
        f.set("url", Value(download_url));
        f.set("format_id", Value(format_id));
        f.set("filesize_approx",
              m[4].matched ? ll_or_null(parse_filesize(m[4].str())) : Value());
        formats.push_back(f);
    }
    Value subtitles = Value::object({});
    if (auto cc = jstr(*data, "ccUrl"); cc && !cc->empty()) {
        subtitles.set("en", Value::array({Value::object(
                                {{"url", Value(*cc)}, {"ext", Value("ttml")}})}));
    }
    Value out = Value::object({});
    out.set("id", Value(video_id));
    out.set("title", Value(title));
    out.set("thumbnail", str_or_null(og_search_thumbnail(*webpage)));
    const Value* duration = jget(*data, "duration");
    auto dur = duration ? float_or_none(*duration) : std::nullopt;
    out.set("duration", dur ? Value(*dur) : Value());
    const Value* views = jget(*data, "viewCount");
    out.set("view_count", views ? ll_or_null(int_or_none(*views)) : Value());
    out.set("formats", Value(formats));
    out.set("subtitles", subtitles);
    return out;
IE_END

// ---- olympics.py ----
// Deviation: _search_json_ld is approximated by the first JSON-LD
// block's image field; other JSON-LD keys are not merged.
IE_CLASS(OlympicsReplayIE, "OlympicsReplay",
         R"RE(https?://(?:www\.)?olympics\.com/[a-z]{2}/(?:paris-2024/)?(?:replay|videos?|original-series/episode)/(?P<id>[\w-]+))RE")
    std::string video_id = *match_id(url);
    auto webpage = ctx.webpage(url, video_id);
    if (!webpage) throw ExtractorError("Unable to download webpage");
    Value next = search_nextjs_data(*webpage, video_id, false, Value::object({}));
    const Value* props = jget(next, "props");
    const Value* page_props = props ? jget(*props, "pageProps") : nullptr;
    const Value* page = page_props ? jget(*page_props, "page") : nullptr;
    const Value* items = page ? jget(*page, "items") : nullptr;
    const Value* current = nullptr;
    if (items && items->is_array()) {
        for (const auto& item : items->as_array()) {
            if (jstr(item, "name") == std::optional<std::string>("videoPlaylist")) {
                const Value* d = jget(item, "data");
                if (d) current = jget(*d, "currentVideo");
                break;
            }
        }
    }
    if (current && current->is_object()) {
        std::vector<std::string> countries;
        if (const Value* c = jget(*current, "countries"); c && c->is_array())
            for (const auto& item : c->as_array())
                if (item.is_string()) countries.push_back(item.as_string());
        if (const Value* geo = jget(*current, "geoRestrictedVideo");
            geo && geo->truthy())
            throw GeoRestrictedError("This video is not available in your country");
        bool is_live =
            jstr(*current, "streamingStatus") == std::optional<std::string>("LIVE");
        auto m3u8_url = turl(*current, "videoUrl");
        if (!m3u8_url) m3u8_url = jstr(*current, "streamUrl");
        if (!m3u8_url) throw ExtractorError("Unable to extract videoUrl");
        // _tokenize_url: parse_qs(url) merged into the query.
        std::map<std::string, std::string> query;
        std::string base = m3u8_url->substr(0, m3u8_url->find('?'));
        if (auto qpos = m3u8_url->find('?'); qpos != std::string::npos) {
            std::string qs = m3u8_url->substr(qpos + 1);
            size_t pos = 0;
            while (pos < qs.size()) {
                size_t amp = qs.find('&', pos);
                std::string pair = qs.substr(pos, amp == std::string::npos
                                                      ? std::string::npos
                                                      : amp - pos);
                if (auto eq = pair.find('='); eq != std::string::npos)
                    query[pair.substr(0, eq)] = pair.substr(eq + 1);
                if (amp == std::string::npos) break;
                pos = amp + 1;
            }
        }
        query["url"] = base;
        query["service-id"] = is_live ? "live" : "vod";
        query["user-auth"] = jstr(*current, "jwtToken").value_or("");
        auto token_resp = ctx.json("https://metering.olympics.com/tokengenerator",
                                   video_id, true, std::nullopt, query);
        if (!token_resp) throw ExtractorError("Unable to download tokenized m3u8 url");
        const Value* token_data = jget(*token_resp, "data");
        auto tokenized = token_data ? jstr(*token_data, "url") : std::nullopt;
        if (!tokenized) throw ExtractorError("Unable to extract tokenized url");
        M3u8Opts o;
        o.ext = "mp4";
        o.m3u8_id = "hls";
        auto [formats, subtitles] = ctx.m3u8_formats_and_subtitles(*tokenized, video_id, o);
        Value out = Value::object({});
        out.set("formats", Value(Value::Array(formats.begin(), formats.end())));
        out.set("subtitles", subtitles);
        out.set("is_live", Value(is_live));
        out.set("id", str_or_null(jstr_or_num(*current, "videoID")));
        out.set("title", str_or_null(jstr(*current, "title")));
        if (auto date = jstr(*current, "contentDate"))
            out.set("timestamp", ll_or_null(parse_iso8601(*date)));
        return out;
    }
    // Legacy path.
    auto title = html_search_meta({"title", "og:title", "twitter:title"}, *webpage);
    auto video_uuid = html_search_meta({"episode_uid"}, *webpage);
    auto m3u8_url = html_search_meta({"video_url"}, *webpage);
    if (!video_uuid || !m3u8_url)
        throw ExtractorError("Unable to extract episode_uid/video_url");
    std::vector<std::string> thumb_list;
    if (auto image = rx_opt(ctx, {R"RE(["']image["']:\s*["']([^"']+)["'])RE"}, *webpage,
                            "images")) {
        std::string cleaned;
        for (char c : *image)
            if (c != '[' && c != ']') cleaned += c;
        size_t pos = 0;
        while (pos <= cleaned.size()) {
            size_t comma = cleaned.find(',', pos);
            std::string part = trim(cleaned.substr(
                pos, comma == std::string::npos ? std::string::npos : comma - pos));
            if (!part.empty()) thumb_list.push_back(part);
            if (comma == std::string::npos) break;
            pos = comma + 1;
        }
    }
    Value::Array thumbnails;
    for (const auto& thumb : thumb_list) {
        Value t = Value::object({});
        t.set("url", Value(thumb));
        static const std::regex size_re(
            R"RE(/images/image/private/t_(\d+)-(\d+)_(\d+)/primary/[\W\w\d]+)RE");
        std::smatch m;
        std::optional<long long> width, height;
        if (std::regex_search(thumb, m, size_re)) {
            long long wa = std::stoll(m[1].str()), ha = std::stoll(m[2].str());
            width = std::stoll(m[3].str());
            if (wa) height = static_cast<long long>(*width * ha / wa);
        }
        t.set("width", ll_or_null(width));
        t.set("height", ll_or_null(height));
        thumbnails.push_back(t);
    }
    auto legacy = ctx.json("https://olympics.com/tokenGenerator", *video_uuid, true,
                           std::nullopt, {{"url", *m3u8_url}});
    if (!legacy) throw ExtractorError("Unable to download legacy tokenized m3u8 url");
    auto tokenized = jstr(*legacy, "url");
    if (!tokenized) {
        const Value* d = jget(*legacy, "data");
        if (d) tokenized = jstr(*d, "url");
    }
    if (!tokenized) throw ExtractorError("Unable to extract tokenized url");
    M3u8Opts o;
    o.ext = "mp4";
    o.m3u8_id = "hls";
    auto [formats, subtitles] = ctx.m3u8_formats_and_subtitles(*tokenized, *video_uuid, o);
    Value out = Value::object({});
    out.set("id", Value(*video_uuid));
    out.set("title", str_or_null(title));
    out.set("thumbnails", Value(thumbnails));
    out.set("formats", Value(Value::Array(formats.begin(), formats.end())));
    out.set("subtitles", subtitles);
    return out;
IE_END

// ---- kakao.py ----
// Deviation: HTTP 403 GeoBlocked cannot be told apart through the
// injected fetcher; a failed format URL download propagates.
IE_CLASS(KakaoIE, "Kakao",
         R"RE(https?://(?:play-)?tv\.kakao\.com/(?:channel/\d+|embed/player)/cliplink/(?P<id>\d+|[^?#&]+@my))RE")
    std::string video_id = *match_id(url);
    auto api_json = ctx.json(
        "http://tv.kakao.com/api/v1/ft/playmeta/cliplink/" + video_id + "/", video_id);
    if (!api_json) throw ExtractorError("Unable to download video info");
    const Value* clip_link = jget(*api_json, "clipLink");
    const Value* clip = clip_link ? jget(*clip_link, "clip") : nullptr;
    if (!clip_link || !clip) throw ExtractorError("Unable to extract clipLink");
    std::map<std::string, std::string> query = {
        {"player", "monet_html5"}, {"referer", url}, {"uuid", ""},
        {"service", "kakao_tv"}, {"section", ""}, {"dteType", "PC"},
    };
    Value::Array formats;
    if (const Value* outputs = jget(*clip, "videoOutputList");
        outputs && outputs->is_array()) {
        for (const auto& fmt : outputs->as_array()) {
            auto profile = jstr(fmt, "profile");
            if (!profile || profile->empty() || *profile == "AUDIO") continue;
            auto fmt_query = query;
            fmt_query["profile"] = *profile;
            fmt_query["fields"] = "-*,code,message,url";
            auto fmt_resp = ctx.json(
                "https://tv.kakao.com/katz/v1/ft/cliplink/" + video_id + "/readyNplay?",
                video_id, true, std::nullopt, fmt_query);
            if (!fmt_resp) throw ExtractorError("Unable to download video URL");
            const Value* location = jget(*fmt_resp, "videoLocation");
            auto fmt_url = location ? jstr(*location, "url") : std::nullopt;
            if (!fmt_url) continue;
            Value f = Value::object({});
            f.set("url", Value(*fmt_url));
            f.set("format_id", Value(*profile));
            const Value* w = jget(fmt, "width");
            const Value* h = jget(fmt, "height");
            f.set("width", w ? ll_or_null(int_or_none(*w)) : Value());
            f.set("height", h ? ll_or_null(int_or_none(*h)) : Value());
            f.set("format_note", str_or_null(jstr(fmt, "label")));
            const Value* size = jget(fmt, "filesize");
            f.set("filesize", size ? ll_or_null(int_or_none(*size)) : Value());
            const Value* kbps = jget(fmt, "kbps");
            f.set("tbr", kbps ? ll_or_null(int_or_none(*kbps)) : Value());
            formats.push_back(f);
        }
    }
    Value::Array thumbs;
    if (const Value* chapters = jget(*clip, "clipChapterThumbnailList");
        chapters && chapters->is_array()) {
        for (const auto& thumb : chapters->as_array()) {
            Value t = Value::object({});
            t.set("url", str_or_null(jstr(thumb, "thumbnailUrl")));
            t.set("id", Value(jstr_or_num(thumb, "timeInSec").value_or("None")));
            const Value* is_default = jget(thumb, "isDefault");
            t.set("preference", Value(is_default && is_default->truthy() ? -1 : 0));
            thumbs.push_back(t);
        }
    }
    if (auto top = jstr(*clip, "thumbnailUrl"); top && !top->empty()) {
        Value t = Value::object({});
        t.set("url", Value(*top));
        t.set("preference", Value(10));
        thumbs.push_back(t);
    }
    Value out = Value::object({});
    out.set("id", Value(video_id));
    out.set("title", str_or_null(jstr(*clip, "title")
                                     ? jstr(*clip, "title")
                                     : jstr(*clip_link, "displayTitle")));
    std::optional<std::string> description;
    if (auto d = jstr(*clip, "description")) {
        std::string t = trim(*d);
        if (!t.empty()) description = t;
    }
    out.set("description", str_or_null(description));
    const Value* channel = jget(*clip_link, "channel");
    out.set("uploader", channel ? str_or_null(jstr(*channel, "name")) : Value());
    out.set("uploader_id", str_or_null(jstr_or_num(*clip_link, "channelId")));
    out.set("thumbnails", Value(thumbs));
    auto create_time = jstr(*clip_link, "createTime");
    out.set("timestamp", create_time ? ll_or_null(unified_timestamp(*create_time)) : Value());
    const Value* duration = jget(*clip, "duration");
    out.set("duration", duration ? ll_or_null(int_or_none(*duration)) : Value());
    const Value* play = jget(*clip, "playCount");
    out.set("view_count", play ? ll_or_null(int_or_none(*play)) : Value());
    const Value* like = jget(*clip, "likeCount");
    out.set("like_count", like ? ll_or_null(int_or_none(*like)) : Value());
    const Value* comment = jget(*clip, "commentCount");
    out.set("comment_count", comment ? ll_or_null(int_or_none(*comment)) : Value());
    out.set("formats", Value(formats));
    const Value* tags = jget(*clip, "tagList");
    out.set("tags", tags ? *tags : Value());
    return out;
IE_END

// ---- medici.py ----
// Deviation: CSRF/auth cookies are not available through the injected
// fetcher; the API is called without Authorization.
IE_CLASS(MediciIE, "Medici",
         R"RE(https?://(?:(?P<sub>www|edu)\.)?medici\.tv/[a-z]{2}/[\w.-]+/(?P<id>[^/?#&]+))RE")
    auto groups = match_valid_url(url).first;
    std::string display_id = groups["id"];
    std::string subdomain = groups.count("sub") && groups["sub"] == "edu" ? "edu-" : "";
    auto data = ctx.json("https://api.medici.tv/" + subdomain +
                             "satie/edito/movie-file/" + display_id + "/",
                         display_id);
    if (!data) throw ExtractorError("Unable to download JSON metadata");
    const Value* video = jget(*data, "video");
    if (!video) throw ExtractorError("Unable to extract video");
    const Value* full = jget(*video, "is_full_video");
    const Value* limited = jget(*video, "is_limited_by_user_access");
    if ((!full || !full->truthy()) && limited && limited->truthy() && ctx.warn) {
        ctx.warn("The full video is for subscribers only. Only previews will be "
                 "downloaded. If you have used the --cookies-from-browser option, "
                 "try using the --cookies option instead");
    }
    auto video_url = jstr(*video, "video_url");
    if (!video_url) throw ExtractorError("Unable to extract video_url");
    M3u8Opts o;
    o.ext = "mp4";
    auto [formats, subtitles] = ctx.m3u8_formats_and_subtitles(*video_url, display_id, o);
    Value out = Value::object({});
    out.set("id", str_or_null(jstr_or_num(*data, "id")));
    out.set("display_id", Value(display_id));
    out.set("formats", Value(Value::Array(formats.begin(), formats.end())));
    out.set("subtitles", subtitles);
    out.set("title", str_or_null(jstr(*data, "title")));
    out.set("description", str_or_null(jstr(*data, "subtitle")));
    out.set("thumbnail", str_or_null(turl(*data, "picture")));
    if (auto date = jstr(*data, "date_publish"))
        out.set("timestamp", ll_or_null(parse_iso8601(*date)));
    return out;
IE_END

}  // namespace

void register_group43_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out) {
    out.push_back(std::make_shared<HTML5MediaEmbedIE>());
    out.push_back(std::make_shared<QuotedHTMLIE>());
    out.push_back(std::make_shared<IndavideoEmbedIE>());
    out.push_back(std::make_shared<NFHSNetworkIE>());
    out.push_back(std::make_shared<LeFigaroVideoEmbedIE>());
    out.push_back(std::make_shared<LeFigaroVideoSectionIE>());
    out.push_back(std::make_shared<MDRIE>());
    out.push_back(std::make_shared<LibraryOfCongressIE>());
    out.push_back(std::make_shared<OlympicsReplayIE>());
    out.push_back(std::make_shared<KakaoIE>());
    out.push_back(std::make_shared<MediciIE>());
}

}  // namespace ytdlp
