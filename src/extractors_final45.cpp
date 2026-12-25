// Site extractors, group 45: ard.py / ndr.py / prx.py.
// See extractors_final45.hpp for the list and the ARD auth deviation.
#include "extractors_final45.hpp"

#include <algorithm>
#include <cctype>
#include <functional>
#include <map>
#include <optional>
#include <regex>
#include <string>
#include <utility>
#include <vector>

#include "extractor_common.hpp"
#include "extractor_manifests.hpp"
#include "extractor_net.hpp"
#include "extractor_search.hpp"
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

std::optional<std::string> rx_group_opt(ExtractContext& ctx,
                                        const std::vector<std::string>& pats,
                                        const std::string& text,
                                        const std::string& name,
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
SearchOpts nonfatal_opts(ExtractContext& ctx) {
    SearchOpts o;
    o.fatal = false;
    o.warn = ctx.warn;
    return o;
}
Value str_or_null(const std::optional<std::string>& s) {
    return s ? Value(*s) : Value();
}
Value ll_or_null(const std::optional<long long>& v) {
    return v ? Value(static_cast<double>(*v)) : Value();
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
// traverse_obj(..., {str}) on a raw value: strings pass, others drop.
// Python's str() would stringify numbers too, but traverse {str} is
// only reached for JSON string fields in these extractors; numbers
// are handled by jstr_or_num where Python uses str_or_none.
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
bool starts_with(const std::string& s, const std::string& prefix) {
    return s.rfind(prefix, 0) == 0;
}
std::string trim_ws(const std::string& s) {
    size_t a = s.find_first_not_of(" \t\r\n");
    if (a == std::string::npos) return "";
    size_t b = s.find_last_not_of(" \t\r\n");
    return s.substr(a, b - a + 1);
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
// Python truthiness for a JSON field (missing -> false).
bool jtruthy(const Value& v, const std::string& key) {
    const Value* f = jget(v, key);
    return f && f->truthy();
}

#define IE_CLASS(name, key, valid)                                    \
    class name : public InfoExtractor {                              \
    public:                                                          \
        std::string ie_key() const override { return key; }         \
        std::string valid_url() const override { return valid; }    \
        Value real_extract(const std::string& url, ExtractContext& ctx) override {

#define IE_END } };

// =====================================================================
// ard.py
// =====================================================================

// ARDMediathekBaseIE._extract_formats / _parse_media_info. No concrete
// extractor in ard.py uses them (SRMediathekIE in srmediathek.py does,
// outside this group); ported as helpers so that port can reuse them.
// raise_no_formats / raise_geo_restricted become ExtractorError /
// GeoRestrictedError with the same message text.
std::vector<Value> ard_extract_formats(ExtractContext& ctx, const Value& media_info,
                                       const std::string& video_id) {
    auto type_ = jstr(media_info, "_type");
    std::vector<Value> formats;
    const Value* media_array = jget(media_info, "_mediaArray");
    if (!media_array || !media_array->is_array()) return formats;
    int num = 0;
    for (const Value& media : media_array->as_array()) {
        const Value* streams = jget(media, "_mediaStreamArray");
        if (streams && streams->is_array()) {
            for (const Value& stream : streams->as_array()) {
                const Value* stream_urls_v = jget(stream, "_stream");
                if (!stream_urls_v || !stream_urls_v->truthy()) continue;
                std::vector<Value> stream_urls;
                if (stream_urls_v->is_array()) stream_urls = stream_urls_v->as_array();
                else stream_urls = {*stream_urls_v};
                auto quality = jstr(stream, "_quality");
                auto server = jstr(stream, "_server");
                for (const Value& su : stream_urls) {
                    if (!su.is_string() || !url_or_none(su.as_string())) continue;
                    const std::string& stream_url = su.as_string();
                    auto ext = determine_ext(stream_url);
                    if ((!quality || *quality != "auto") &&
                        (ext == std::optional<std::string>("f4m") ||
                         ext == std::optional<std::string>("m3u8")))
                        continue;
                    if (ext == std::optional<std::string>("f4m")) {
                        ManifestOpts o;
                        o.fatal = false;
                        o.f4m_id = "hds";
                        auto fmts = ctx.f4m_formats(
                            update_url_query(stream_url,
                                             {{"hdcore", {"3.1.1"}},
                                              {"plugin", {"aasp-3.1.1.69.124"}}}),
                            video_id, o);
                        formats.insert(formats.end(), fmts.begin(), fmts.end());
                    } else if (ext == std::optional<std::string>("m3u8")) {
                        M3u8Opts o;
                        o.ext = "mp4";
                        o.entry_protocol = "m3u8_native";
                        o.m3u8_id = "hls";
                        o.fatal = false;
                        auto fmts = ctx.m3u8_formats(stream_url, video_id, o);
                        formats.insert(formats.end(), fmts.begin(), fmts.end());
                    } else {
                        Value f = Value::object({});
                        if (server && starts_with(*server, "rtmp")) {
                            f.set("url", Value(*server));
                            f.set("play_path", Value(stream_url));
                            f.set("format_id", Value("a" + std::to_string(num) +
                                                     "-rtmp-" + quality.value_or("")));
                        } else {
                            f.set("url", Value(stream_url));
                            f.set("format_id",
                                  Value("a" + std::to_string(num) + "-" +
                                        ext.value_or("") + "-" + quality.value_or("")));
                        }
                        std::smatch m;
                        static const std::regex kRes(R"(_(\d+)x(\d+)\.mp4$)");
                        if (std::regex_search(stream_url, m, kRes)) {
                            f.set("width", Value(std::stoll(m[1].str())));
                            f.set("height", Value(std::stoll(m[2].str())));
                        }
                        if (type_ && *type_ == "audio") f.set("vcodec", Value("none"));
                        formats.push_back(f);
                    }
                }
            }
        }
        ++num;
    }
    return formats;
}

[[maybe_unused]] Value ard_parse_media_info(ExtractContext& ctx, const Value& media_info,
                           const std::string& video_id, bool fsk) {
    auto formats = ard_extract_formats(ctx, media_info, video_id);
    if (formats.empty()) {
        if (fsk)
            throw ExtractorError("This video is only available after 20:00");
        if (jtruthy(media_info, "_geoblocked"))
            throw GeoRestrictedError(
                "This video is not available due to geoblocking");
    }
    Value subtitles = Value::object({});
    if (auto subtitle_url = jstr(media_info, "_subtitleUrl")) {
        subtitles.set("de", Value::array({
                                Value::object({{"ext", Value("ttml")},
                                               {"url", Value(*subtitle_url)}}),
                                Value::object({{"ext", Value("vtt")},
                                               {"url", Value(replace_all(
                                                           *subtitle_url, "/ebutt/",
                                                           "/webvtt/") +
                                                       ".vtt")}}),
                            }));
    }
    const Value* is_live = jget(media_info, "_isLive");
    return Value::object({
        {"id", Value(video_id)},
        {"duration", ll_or_null(trav_int(jget(media_info, "_duration")))},
        {"thumbnail", str_or_null(jstr(media_info, "_previewImage"))},
        {"is_live", Value(is_live && is_live->is_bool() && is_live->as_bool())},
        {"formats", Value(std::move(formats))},
        {"subtitles", subtitles},
    });
}

// ARDBetaMediathekIE._extract_episode_info: first matching pattern
// wins (traverse_obj get_all=False over the pattern list). Patterns
// start with .* (or match the whole title), so search == re.match.
Value ard_episode_info(ExtractContext& ctx,
                       const std::optional<std::string>& title_opt) {
    std::string title = title_opt.value_or("");
    static const char* kPats[] = {
        R"(.*(?P<ep_info> \(S(?P<season_number>\d+)/E(?P<episode_number>\d+)\)).*)",
        R"(.*(?P<ep_info> \((?:Folge |Teil )?(?P<episode_number>\d+)(?:/\d+)?\)).*)",
        R"RE(.*(?P<ep_info>Folge (?P<episode_number>\d+)(?:\:| -|) )"(?P<episode>.+)".*)RE",
        R"(.*(?P<ep_info>Folge (?P<episode_number>\d+)(?:/\d+)?(?:\:| -|) ).*)",
        R"((?P<title>.*))",
    };
    for (const char* pat : kPats) {
        // A pattern matches iff its ep_info/title group participates;
        // the fallback always matches.
        auto ep_info = rx_group_opt(ctx, {pat}, title, "episode info", "ep_info");
        auto title_g = rx_group_opt(ctx, {pat}, title, "episode info", "title");
        if (!ep_info && !title_g) continue;
        auto season = rx_group_opt(ctx, {pat}, title, "episode info", "season_number");
        auto episode_num =
            rx_group_opt(ctx, {pat}, title, "episode info", "episode_number");
        auto episode = rx_group_opt(ctx, {pat}, title, "episode info", "episode");
        std::string episode_str;
        if (episode) episode_str = *episode;
        else if (ep_info) episode_str = replace_all(title, *ep_info, "");
        else episode_str = title;
        return Value::object({
            {"season_number",
             ll_or_null(season ? int_or_none(Value(*season)) : std::nullopt)},
            {"episode_number",
             ll_or_null(episode_num ? int_or_none(Value(*episode_num)) : std::nullopt)},
            {"episode", Value(trim_ws(episode_str))},
        });
    }
    return Value::object({});
}

// ARDBetaMediathekIE (IE_NAME 'ARDMediathek'). Deviation: the
// cookie/JWT age-verification flow is not ported (see header); the
// page-gateway request is unauthenticated and blockedByFsk raises
// ExtractorError with Python's message minus the cookies FAQ suffix
// that raise_login_required appends.
IE_CLASS(ARDBetaMediathekIE, "ARDBetaMediathek",
         R"RE(https?://(?:(?:beta|www)\.)?ardmediathek\.de/(?:[^/]+/)?(?:player|live|video)/(?:[^?#]+/)?(?P<id>[a-zA-Z0-9]+)/?(?:[?#]|$))RE")
    std::string display_id = match_id(url).value_or("");
    auto page_data = ctx.json(
        "https://api.ardmediathek.de/page-gateway/pages/ard/item/" + display_id,
        display_id, true, std::nullopt,
        {{"embedded", "false"}, {"mcV6", "true"}});
    if (!page_data) throw ExtractorError("Unable to download page data");

    // Old contentId instead of the longer crid, when present.
    std::optional<long long> old_id;
    if (const Value* tracking = jget(*page_data, "tracking")) {
        if (const Value* vars = jget(*tracking, "atiCustomVars")) {
            if (const Value* cid = jget(*vars, "contentId")) {
                // traverse {int}: only a JSON number converts.
                if (cid->is_number())
                    old_id = static_cast<long long>(cid->as_number());
            }
        }
    }
    std::string video_id;
    Value archive_ids;
    if (old_id) {
        video_id = std::to_string(*old_id);
        // make_archive_id(ARDBetaMediathekIE, display_id)
        archive_ids = Value::array({Value("ardbetamediathek " + display_id)});
    } else {
        if (ctx.warn)
            ctx.warn("Could not extract contentId");
        video_id = display_id;
    }

    const Value* player_data = nullptr;
    if (const Value* widgets = jget(*page_data, "widgets")) {
        if (widgets->is_array()) {
            for (const Value& w : widgets->as_array()) {
                auto t = jstr(w, "type");
                if (t && (*t == "player_ondemand" || *t == "player_live")) {
                    player_data = &w;
                    break;
                }
            }
        }
    }
    bool is_live = player_data && jstr(*player_data, "type") ==
                                      std::optional<std::string>("player_live");
    const Value* media_data = nullptr;
    if (player_data) {
        if (const Value* mc = jget(*player_data, "mediaCollection"))
            media_data = jget(*mc, "embedded");
    }
    if (player_data && jtruthy(*player_data, "blockedByFsk"))
        throw ExtractorError(
            "This video is only available for age verified users or after 22:00");

    std::vector<Value> formats;
    Value subtitles = Value::object({});
    if (media_data) {
        if (const Value* streams = jget(*media_data, "streams")) {
            if (streams->is_array()) {
                for (const Value& stream : streams->as_array()) {
                    if (!stream.is_object()) continue;
                    auto kind = jstr(stream, "kind");
                    std::optional<double> preference;
                    if (kind && *kind == "main") preference = 1;
                    const Value* media_arr = jget(stream, "media");
                    if (!media_arr || !media_arr->is_array()) continue;
                    for (const Value& media : media_arr->as_array()) {
                        auto media_url = trav_url(jget(media, "url"));
                        if (!media_url) continue;
                        std::string audio_kind, lang_code = "deu";
                        if (const Value* audios = jget(media, "audios")) {
                            if (audios->is_array() && !audios->as_array().empty()) {
                                const Value& a0 = audios->as_array()[0];
                                audio_kind = replace_all(
                                    jstr(a0, "kind").value_or(""), "standard", "");
                                if (auto lc = jstr(a0, "languageCode"))
                                    lang_code = *lc;
                            }
                        }
                        std::string lang = join_nonempty(
                            {std::optional<std::string>(lang_code),
                             audio_kind.empty()
                                 ? std::nullopt
                                 : std::optional<std::string>(audio_kind)});
                        int language_preference = lang == "deu" ? 10 : -10;
                        if (determine_ext(*media_url) ==
                            std::optional<std::string>("m3u8")) {
                            M3u8Opts o;
                            o.m3u8_id = "hls-" + kind.value_or("");
                            o.preference = preference;
                            o.fatal = false;
                            o.live = is_live;
                            auto [fmts, subs] = ctx.m3u8_formats_and_subtitles(
                                *media_url, video_id, o);
                            for (auto& f : fmts) {
                                f.set("language", Value(lang));
                                f.set("language_preference",
                                      Value(language_preference));
                            }
                            formats.insert(formats.end(), fmts.begin(), fmts.end());
                            subtitles = merge_subtitles({subtitles, subs});
                        } else {
                            Value f = Value::object({
                                {"url", Value(*media_url)},
                                {"format_id", Value("http-" + kind.value_or(""))},
                                {"preference", preference ? Value(*preference)
                                                          : Value()},
                                {"language", Value(lang)},
                                {"language_preference", Value(language_preference)},
                            });
                            if (auto v = jstr(media, "forcedLabel"))
                                f.set("format_note", Value(*v));
                            if (auto v = trav_int(jget(media, "maxHResolutionPx")))
                                f.set("width", Value(static_cast<double>(*v)));
                            if (auto v = trav_int(jget(media, "maxVResolutionPx")))
                                f.set("height", Value(static_cast<double>(*v)));
                            if (auto v = jstr(media, "videoCodec"))
                                f.set("vcodec", Value(*v));
                            formats.push_back(f);
                        }
                    }
                }
            }
        }
        if (const Value* subs = jget(*media_data, "subtitles")) {
            if (subs->is_array()) {
                for (const Value& sub : subs->as_array()) {
                    if (!sub.is_object()) continue;
                    std::string lang = jstr(sub, "languageCode").value_or("deu");
                    const Value* sources = jget(sub, "sources");
                    if (!sources || !sources->is_array()) continue;
                    for (const Value& source : sources->as_array()) {
                        auto src_url = trav_url(jget(source, "url"));
                        if (!src_url) continue;
                        auto kind = jstr(source, "kind");
                        std::optional<std::string> ext;
                        if (kind && *kind == "webvtt") ext = "vtt";
                        else if (kind && *kind == "ebutt") ext = "ttml";
                        Value* arr = subtitles.find(lang);
                        if (!arr) {
                            subtitles.set(lang, Value::array({}));
                            arr = subtitles.find(lang);
                        }
                        arr->as_array().push_back(Value::object({
                            {"url", Value(*src_url)},
                            {"ext", str_or_null(ext)},
                        }));
                    }
                }
            }
        }
    }

    std::optional<long long> age_limit;
    if (auto fsk = jstr(*page_data, "fskRating"))
        age_limit = int_or_none(Value(remove_start(*fsk, "FSK")));

    Value info = Value::object({
        {"id", Value(video_id)},
        {"display_id", Value(display_id)},
        {"formats", Value(std::move(formats))},
        {"subtitles", subtitles},
        {"is_live", Value(is_live)},
        {"age_limit", ll_or_null(age_limit)},
    });
    // chapters: pluginData.jumpmarks@all.chapterArray, entries whose
    // chapterTime is falsy after int_or_none are filtered out.
    if (media_data) {
        const Value* chapters_arr = nullptr;
        if (const Value* pd = jget(*media_data, "pluginData")) {
            if (const Value* jm = jget(*pd, "jumpmarks@all"))
                chapters_arr = jget(*jm, "chapterArray");
        }
        if (chapters_arr && chapters_arr->is_array()) {
            Value chapters = Value::array({});
            for (const Value& ch : chapters_arr->as_array()) {
                auto start = trav_int(jget(ch, "chapterTime"));
                if (!start || *start == 0) continue;
                chapters.as_array().push_back(Value::object({
                    {"start_time", Value(static_cast<double>(*start))},
                    {"title", str_or_null(jstr(ch, "chapterTitle"))},
                }));
            }
            if (!chapters.as_array().empty()) info.set("chapters", chapters);
        }
        if (const Value* meta = jget(*media_data, "meta")) {
            if (auto v = jstr(*meta, "title")) info.set("title", Value(*v));
            if (auto v = jstr(*meta, "synopsis"))
                info.set("description", Value(*v));
            if (auto v = jstr(*meta, "broadcastedOnDateTime")) {
                if (auto ts = parse_iso8601(*v))
                    info.set("timestamp", Value(static_cast<double>(*ts)));
            }
            if (auto v = jstr(*meta, "seriesTitle"))
                info.set("series", Value(*v));
            if (const Value* images = jget(*meta, "images")) {
                if (images->is_array() && !images->as_array().empty()) {
                    if (auto v = trav_url(jget(images->as_array()[0], "url")))
                        info.set("thumbnail", Value(*v));
                }
            }
            if (auto v = trav_int(jget(*meta, "durationSeconds")))
                info.set("duration", Value(static_cast<double>(*v)));
            if (auto v = jstr(*meta, "clipSourceName"))
                info.set("channel", Value(*v));
        }
    }
    Value ep = ard_episode_info(ctx, jstr(*page_data, "title"));
    for (const auto& [k, v] : ep.as_object()) info.set(k, v);
    info.set("_old_archive_ids", archive_ids);
    return info;
IE_END

// ARDMediathekCollectionIE. Deviation: Python returns an
// OnDemandPagedList (pages fetched lazily); here pages are fetched
// eagerly until a page yields fewer than _PAGE_SIZE entries, which
// is the same stop condition OnDemandPagedList uses.
IE_CLASS(ARDMediathekCollectionIE, "ARDMediathekCollection",
         R"RE(https?://(?:(?:beta|www)\.)?ardmediathek\.de/(?:[^/?#]+/)?(?P<playlist>sendung|serie|sammlung)/(?:(?P<display_id>[^?#]+?)/)?(?P<id>[a-zA-Z0-9]+)(?:/(?P<season>\d+)(?:/(?P<version>OV|AD))?)?/?(?:[?#]|$))RE")
    auto [groups, positional] = match_valid_url(url);
    auto group = [&](const char* name) -> std::optional<std::string> {
        auto it = groups.find(name);
        if (it == groups.end() || it->second.empty()) return std::nullopt;
        return it->second;
    };
    std::string playlist_id = group("id").value_or("");
    auto display_id = group("display_id");
    std::string playlist_type = group("playlist").value_or("");
    auto season_number = group("season");
    auto version = group("version");
    const int kPageSize = 100;

    auto call_api = [&](int page_num) -> Value {
        std::string api_path =
            playlist_type == "sammlung" ? "compilations/ard" : "widgets/ard/asset";
        std::map<std::string, std::string> query = {
            {"pageNumber", std::to_string(page_num)},
            {"pageSize", std::to_string(kPageSize)},
        };
        if (season_number) {
            query["seasoned"] = "true";
            query["seasonNumber"] = *season_number;
            query["withOriginalversion"] =
                version && *version == "OV" ? "true" : "false";
            query["withAudiodescription"] =
                version && *version == "AD" ? "true" : "false";
        }
        auto data = ctx.json("https://api.ardmediathek.de/page-gateway/" + api_path +
                                 "/" + playlist_id,
                             playlist_id, true, std::nullopt, query);
        if (!data) throw ExtractorError("Unable to download playlist page");
        return *data;
    };

    Value page_data = call_api(0);
    Value entries = Value::array({});
    for (int page_num = 0;; ++page_num) {
        Value data = page_num == 0 ? page_data : call_api(page_num);
        // Python's fetch_page(0) re-calls the API; the fixture (and a
        // real cache) makes that a no-op here. Deviation noted.
        size_t yielded = 0;
        if (const Value* teasers = jget(data, "teasers")) {
            if (teasers->is_array()) {
                for (const Value& item : teasers->as_array()) {
                    if (!item.is_object()) continue;
                    std::optional<std::string> item_id;
                    if (const Value* links = jget(item, "links")) {
                        if (const Value* target = jget(*links, "target")) {
                            item_id = jstr(*target, "urlId");
                            if (!item_id) item_id = jstr(*target, "id");
                        }
                    }
                    if (!item_id) item_id = jstr(item, "id");
                    if (!item_id || *item_id == playlist_id) continue;
                    bool is_sammlung = jstr(item, "type") ==
                                       std::optional<std::string>("compilation");
                    Value extra = Value::object({});
                    if (auto v = jstr(item, "id")) extra.set("id", Value(*v));
                    if (auto v = jstr(item, "longTitle"))
                        extra.set("title", Value(*v));
                    if (auto v = trav_int(jget(item, "duration")))
                        extra.set("duration", Value(static_cast<double>(*v)));
                    if (auto v = jstr(item, "broadcastedOn")) {
                        if (auto ts = parse_iso8601(*v))
                            extra.set("timestamp",
                                      Value(static_cast<double>(*ts)));
                    }
                    entries.as_array().push_back(url_result(
                        "https://www.ardmediathek.de/" +
                            std::string(is_sammlung ? "sammlung" : "video") + "/" +
                            *item_id,
                        std::string(is_sammlung ? "ARDMediathekCollection"
                                                : "ARDBetaMediathek"),
                        std::nullopt, std::nullopt, false, extra));
                    ++yielded;
                }
            }
        }
        if (static_cast<int>(yielded) < kPageSize) break;
    }
    std::string full_id = join_nonempty(
        {std::optional<std::string>(playlist_id), season_number, version}, "_");
    Value extra = Value::object({});
    if (display_id) extra.set("display_id", Value(*display_id));
    return playlist_result(entries, full_id, jstr(page_data, "title"),
                           jstr(page_data, "synopsis"), false, extra);
IE_END

// ARDAudiothekBaseIE._graphql_query (POST JSON; ctx.json has no body
// parameter, so the free download_json is used directly).
Value ard_graphql_query(ExtractContext& ctx, const std::string& urn,
                        const std::string& query) {
    Value payload = Value::object({
        {"query", Value(query)},
        {"variables", Value::object({{"id", Value(urn)}})},
    });
    auto data = download_json(ctx.fetch, "https://api.ardaudiothek.de/graphql", urn,
                              std::nullopt, true, payload.dump(),
                              {{"Content-Type", "application/json"}}, {},
                              nullptr, ctx.warn);
    if (!data) throw ExtractorError("Unable to download GraphQL data");
    const Value* inner = jget(*data, "data");
    if (!inner) throw ExtractorError("Unable to extract GraphQL data");
    return *inner;
}

IE_CLASS(ARDAudiothekIE, "ARDAudiothek",
         R"RE(https:?//(?:www\.)?ard(?:audiothek|sounds)\.de/episode/(?P<id>urn:ard:(?:episode|section|extra):[a-f0-9]{16}))RE")
    std::string urn = match_id(url).value_or("");
    static const char* kQueryItem = R"GQL(
    query($id: ID!) {
        item(id: $id) {
            audioList {
                href
                distributionType
                audioBitrate
                audioCodec
            }
            show {
              title
            }
            image {
              url1X1
            }
            programSet {
              publicationService {
                organizationName
              }
            }
            description
            title
            duration
            startDate
            episodeNumber
        }
    })GQL";
    Value data = ard_graphql_query(ctx, urn, kQueryItem);
    const Value* item_p = jget(data, "item");
    Value item = item_p ? *item_p : Value::object({});

    Value formats = Value::array({});
    if (const Value* audio_list = jget(item, "audioList")) {
        if (audio_list->is_array()) {
            for (const Value& audio : audio_list->as_array()) {
                auto href = trav_url(jget(audio, "href"));
                if (!href) continue;
                formats.as_array().push_back(Value::object({
                    {"url", Value(*href)},
                    {"format_id", str_or_null(jstr(audio, "distributionType"))},
                    {"abr", ll_or_null(trav_int(jget(audio, "audioBitrate")))},
                    {"acodec", str_or_null(jstr(audio, "audioCodec"))},
                    {"vcodec", Value("none")},
                }));
            }
        }
    }
    Value info = Value::object({{"id", Value(urn)}, {"formats", formats}});
    if (const Value* ps = jget(item, "programSet")) {
        if (const Value* svc = jget(*ps, "publicationService")) {
            if (auto v = jstr(*svc, "organizationName"))
                info.set("channel", Value(*v));
        }
    }
    if (auto v = jstr(item, "description")) info.set("description", Value(*v));
    if (auto v = trav_int(jget(item, "duration")))
        info.set("duration", Value(static_cast<double>(*v)));
    if (const Value* show = jget(item, "show")) {
        if (auto v = jstr(*show, "title")) info.set("series", Value(*v));
    }
    if (auto v = trav_int(jget(item, "episodeNumber")))
        info.set("episode_number", Value(static_cast<double>(*v)));
    if (const Value* image = jget(item, "image")) {
        if (auto v = trav_url(jget(*image, "url1X1"))) {
            // update_url(query=None): strip the query string.
            std::string thumb = *v;
            if (auto q = thumb.find('?'); q != std::string::npos)
                thumb = thumb.substr(0, q);
            info.set("thumbnail", Value(thumb));
        }
    }
    if (auto v = jstr(item, "startDate")) {
        if (auto ts = parse_iso8601(*v))
            info.set("timestamp", Value(static_cast<double>(*ts)));
    }
    if (auto v = jstr(item, "title")) info.set("title", Value(*v));
    return info;
IE_END

IE_CLASS(ARDAudiothekPlaylistIE, "ARDAudiothekPlaylist",
         R"RE(https:?//(?:www\.)?ard(?:audiothek|sounds)\.de/sendung/(?P<playlist>[\w-]+)/(?P<id>urn:ard:show:[a-f0-9]{16}))RE")
    auto [groups, positional] = match_valid_url(url);
    std::string urn = groups.count("id") ? groups["id"] : "";
    std::string playlist = groups.count("playlist") ? groups["playlist"] : "";
    static const char* kQueryPlaylist = R"GQL(
    query($id: ID!) {
        show(id: $id) {
            title
            description
            items(filter: { isPublished: { equalTo: true } }) {
                nodes {
                    url
                }
            }
        }
    })GQL";
    Value data = ard_graphql_query(ctx, urn, kQueryPlaylist);
    const Value* show_p = jget(data, "show");
    Value show = show_p ? *show_p : Value::object({});
    Value entries = Value::array({});
    if (const Value* items = jget(show, "items")) {
        if (const Value* nodes = jget(*items, "nodes")) {
            if (nodes->is_array()) {
                for (const Value& node : nodes->as_array()) {
                    if (auto node_url = trav_url(jget(node, "url"))) {
                        entries.as_array().push_back(
                            url_result(*node_url, std::string("ARDAudiothek")));
                    }
                }
            }
        }
    }
    Value extra = Value::object({{"display_id", Value(playlist)}});
    return playlist_result(entries, urn, jstr(show, "title"),
                           jstr(show, "description"), false, extra);
IE_END

// =====================================================================
// ndr.py
// =====================================================================

// Python's _json_ld / _search_json_ld, VideoObject subset (same local
// copy as group6; there is no shared port in extractor_common).
std::vector<Value> yield_json_ld(const std::string& html,
                                 const std::optional<std::string>& video_id) {
    std::vector<Value> out;
    try {
        std::regex re(
            R"RE(<script[^>]+type=(["'])application/ld\+json\1[^>]*>([\s\S]*?)</script>)RE");
        auto begin = std::sregex_iterator(html.begin(), html.end(), re);
        for (auto it = begin; it != std::sregex_iterator(); ++it) {
            auto parsed = parse_json_ie((*it)[2].str(), video_id, nullptr, false);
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

bool json_ld_is_type(const Value& e, const std::vector<std::string>& types) {
    const Value* t = jget(e, "@type");
    if (!t) return false;
    if (t->is_string())
        return std::find(types.begin(), types.end(), t->as_string()) != types.end();
    if (t->is_array()) {
        for (const Value& v : t->as_array()) {
            if (v.is_string() &&
                std::find(types.begin(), types.end(), v.as_string()) != types.end())
                return true;
        }
    }
    return false;
}

Value json_ld_video_object(const Value& e) {
    Value info = Value::object({});
    if (auto u = jstr(e, "contentUrl")) {
        if (auto ok = url_or_none(*u)) info.set("url", Value(*ok));
    }
    if (auto enc = jstr(e, "encodingFormat")) {
        if (auto ext = mimetype2ext(*enc)) info.set("ext", Value(*ext));
    }
    if (auto name = jstr(e, "name")) info.set("title", Value(unescape_html(*name)));
    if (auto desc = jstr(e, "description"))
        info.set("description", Value(unescape_html(*desc)));
    for (const char* key : {"thumbnailUrl", "thumbnailURL", "thumbnail_url"}) {
        const Value* tv = jget(e, key);
        if (!tv || tv->is_null()) continue;
        std::vector<Value> items =
            tv->is_array() ? tv->as_array() : std::vector<Value>{*tv};
        Value thumbs = Value::array({});
        for (const Value& item : items) {
            std::optional<std::string> u;
            if (item.is_string()) u = item.as_string();
            else if (item.is_object()) u = jstr(item, "url");
            if (!u) continue;
            std::string thumb_url = proto_relative_url(unescape_html(*u), "https:");
            if (auto ok = url_or_none(thumb_url))
                thumbs.as_array().push_back(
                    Value::object({{"url", Value(*ok)}}));
        }
        if (!thumbs.as_array().empty()) info.set("thumbnails", thumbs);
        break;
    }
    if (const Value* d = jget(e, "duration")) {
        if (auto dur = parse_duration(*d)) info.set("duration", Value(*dur));
    }
    if (auto up = jstr(e, "uploadDate")) {
        if (auto ts = unified_timestamp(*up))
            info.set("timestamp", Value(static_cast<double>(*ts)));
    }
    if (const Value* author = jget(e, "author")) {
        if (author->is_object()) {
            if (auto n = jstr(*author, "name")) info.set("uploader", Value(*n));
        } else if (author->is_string()) {
            info.set("uploader", Value(author->as_string()));
        }
    }
    if (const Value* by = jget(e, "byArtist")) {
        if (auto n = jstr(*by, "name")) info.set("artist", Value(*n));
    }
    if (const Value* cs = jget(e, "contentSize")) {
        if (auto f = float_or_none(*cs)) {
            if (auto i = int_or_none(Value(*f)))
                info.set("filesize", Value(static_cast<double>(*i)));
        }
    }
    if (const Value* b = jget(e, "bitrate")) {
        if (auto i = int_or_none(*b)) info.set("tbr", Value(static_cast<double>(*i)));
    }
    if (const Value* w = jget(e, "width")) {
        if (auto i = int_or_none(*w))
            info.set("width", Value(static_cast<double>(*i)));
    }
    if (const Value* h = jget(e, "height")) {
        if (auto i = int_or_none(*h))
            info.set("height", Value(static_cast<double>(*i)));
    }
    if (const Value* ic = jget(e, "interactionCount")) {
        if (auto i = int_or_none(*ic))
            info.set("view_count", Value(static_cast<double>(*i)));
    }
    if (auto kw = jstr(e, "keywords")) {
        Value tags = Value::array({});
        size_t start = 0;
        while (start <= kw->size()) {
            size_t comma = kw->find(',', start);
            std::string tag = trim_ws(kw->substr(
                start, comma == std::string::npos ? std::string::npos : comma - start));
            if (!tag.empty()) tags.as_array().push_back(Value(tag));
            if (comma == std::string::npos) break;
            start = comma + 1;
        }
        if (!tags.as_array().empty()) info.set("tags", tags);
    }
    if (json_ld_is_type(e, {"AudioObject"})) {
        info.set("vcodec", Value("none"));
        if (const Value* b = jget(e, "bitrate")) {
            if (auto i = int_or_none(*b))
                info.set("abr", Value(static_cast<double>(*i)));
        }
    }
    return info;
}

// Python: _search_json_ld (first VideoObject/AudioObject, @context
// required at top level; @graph is descended into). Deviation: the
// interactionStatistic and hasPart-chapters parts of common.py's
// _json_ld are not copied (group6 has them); NDR pages do not use
// them for the fields merged here.
Value search_json_ld(const std::string& html,
                     const std::optional<std::string>& video_id) {
    auto items = yield_json_ld(html, video_id);
    for (const Value& e : items) {
        if (!jget(e, "@context")) continue;
        if (const Value* graph = jget(e, "@graph")) {
            if (graph->is_array()) {
                for (const Value& g : graph->as_array()) {
                    if (json_ld_is_type(g, {"VideoObject", "AudioObject"}))
                        return json_ld_video_object(g);
                }
            }
            continue;
        }
        if (json_ld_is_type(e, {"VideoObject", "AudioObject"}))
            return json_ld_video_object(e);
    }
    return Value::object({});
}

// Python merge_dicts: first non-None value wins; an empty string in
// the earlier dict is replaced by a later string.
Value merge_first(const Value& a, const Value& b) {
    Value out = Value::object({});
    for (const Value* dict : {&a, &b}) {
        if (!dict->is_object()) continue;
        for (const auto& [k, v] : dict->as_object()) {
            const Value* existing = out.find(k);
            if ((!v.is_null() && !existing) ||
                (v.is_string() && existing && existing->is_string() &&
                 existing->as_string().empty()))
                out.set(k, v);
        }
    }
    return out;
}

// NDRBaseIE._real_extract: display_id is the first non-empty group.
std::string ndr_display_id(InfoExtractor& ie, const std::string& url) {
    auto [groups, positional] = ie.match_valid_url(url);
    for (size_t i = 1; i < positional.size(); ++i) {
        if (!positional[i].empty()) return positional[i];
    }
    return "";
}


// Python patterns with negative lookahead ((?!\1).)+ / (?!\.)\b are
// not supported by the core PyRegex (std::regex has no lookaround),
// so they are rewritten: quoted values via two quote-specific
// patterns, and id captures via a manual scan that rejects a
// following '.' or word character. Equivalent for well-formed pages;
// a value containing the other quote character still matches.
std::optional<std::string> rx_quoted(ExtractContext& ctx, const std::string& prefix,
                                     const std::string& text,
                                     const std::string& name,
                                     const std::string& group = "url") {
    if (auto v = rx_group_opt(ctx, {prefix + "\"(?P<" + group + ">[^\"]+)\""},
                              text, name, group))
        return v;
    return rx_group_opt(ctx, {prefix + "'(?P<" + group + ">[^']+)'"}, text, name,
                        group);
}
std::optional<std::string> rx_id_not_dot(const std::string& pattern,
                                         const std::string& text) {
    try {
        std::regex re(pattern);
        auto begin = std::sregex_iterator(text.begin(), text.end(), re);
        for (auto it = begin; it != std::sregex_iterator(); ++it) {
            size_t end = static_cast<size_t>(it->position(1) + it->length(1));
            if (end < text.size()) {
                char next = text[end];
                if (next == '.' || std::isalnum(static_cast<unsigned char>(next)) ||
                    next == '_')
                    continue;
            }
            return (*it)[1].str();
        }
    } catch (const std::regex_error&) {
    }
    return std::nullopt;
}

// NDRIE._extract_embed (IE_NAME 'ndr').
Value ndr_extract_embed(ExtractContext& ctx, const std::string& webpage,
                        const std::string& display_id, const std::string& url) {
    std::optional<std::string> embed_url =
        html_search_meta({"embedURL"}, webpage, std::string("embed URL"),
                         nonfatal_opts(ctx));
    if (!embed_url || embed_url->empty()) {
        embed_url = rx_quoted(ctx, R"RE(\bembedUrl["']\s*:\s*)RE", webpage,
                              "embed URL");
    }
    if (!embed_url || embed_url->empty()) {
        embed_url = rx_quoted(ctx, R"RE(\bvar\s*sophoraID\s*=\s*)RE", webpage,
                              "embed URL");
    }
    std::string embed = embed_url.value_or("");
    static const std::regex kSophora(R"(^[a-z]+\d+$)");
    if (std::regex_match(embed, kSophora)) {
        std::string path_only = url_parse(url).path;
        std::string path = rx_group_opt(ctx, {"(.+/)" + display_id}, path_only,
                                        "embed URL")
                               .value_or("");
        auto ndr_id = rx_id_not_dot(path + R"RE(([a-z]+\d+))RE", webpage);
        embed = ndr_id ? "ndr:" + *ndr_id
                       : "https://www.ndr.de/info/" + embed + "-player.html";
    }
    if (embed.empty()) throw ExtractorError("Unable to extract embedUrl");

    auto description = rx_group_opt(
        ctx, {R"RE(<p[^>]+itemprop="description">([^<]+)</p>)RE"}, webpage,
        "description");
    if (!description) description = og_search_description(webpage, nonfatal_opts(ctx));
    auto upload = rx_group_opt(
        ctx,
        {R"RE(<span[^>]+itemprop="(?:datePublished|uploadDate)"[^>]+content="(?P<cont>[^"]+)")RE"},
        webpage, "upload date", "cont");
    if (!upload)
        upload = rx_quoted(ctx, R"RE(\bvar\s*pdt\s*=\s*)RE", webpage,
                           "upload date", "cont");
    std::optional<long long> timestamp;
    if (upload) timestamp = parse_iso8601(*upload);
    Value info = search_json_ld(webpage, display_id);
    Value head = Value::object({
        {"_type", Value("url_transparent")},
        {"url", Value(embed)},
        {"display_id", Value(display_id)},
        {"description", str_or_null(description)},
        {"timestamp", ll_or_null(timestamp)},
    });
    return merge_first(head, info);
}

// NJoyIE._extract_embed (IE_NAME 'njoy').
Value njoy_extract_embed(ExtractContext& ctx, const std::string& webpage,
                         const std::string& display_id) {
    auto video_id = rx_id_not_dot(
        R"RE(\bsrc\s*=\s*["']?(?:/\w+)+/([a-z]+\d+))RE", webpage);
    if (!video_id) {
        video_id = rx_group_opt(ctx, {R"RE(<iframe[^>]+id="pp_([\da-z]+)")RE"},
                                webpage, "NDR id");
    }
    auto description = html_search_meta({"description"}, webpage, std::string("description"),
                                 nonfatal_opts(ctx));
    if (!description) {
        description = rx_group_opt(
            ctx, {R"RE(<div[^>]+class="subline"[^>]*>[^<]+</div>\s*<p>([^<]+)</p>)RE"},
            webpage, "description");
    }
    return Value::object({
        {"_type", Value("url_transparent")},
        {"ie_key", Value("NDREmbedBase")},
        // Python: f'ndr:{video_id}' even when video_id is None.
        {"url", Value("ndr:" + video_id.value_or("None"))},
        {"display_id", Value(display_id)},
        {"description", str_or_null(description)},
        {"title", Value(trim_ws(replace_all(display_id, "-", " ")))},
    });
}

IE_CLASS(NDRIE, "NDR",
         R"RE(https?://(?:\w+\.)*ndr\.de/(?:[^/]+/)*(?P<id>[^/?#]+),[\da-z]+\.html)RE")
    std::string display_id = ndr_display_id(*this, url);
    auto webpage = ctx.webpage(url, display_id);
    if (!webpage) throw ExtractorError("Unable to download webpage");
    return ndr_extract_embed(ctx, *webpage, display_id, url);
IE_END

IE_CLASS(NJoyIE, "NJoy",
         R"RE(https?://(?:www\.)?n-joy\.de/(?:[^/]+/)*(?:(?P<display_id>[^/?#]+),)?(?P<id>[\da-z]+)\.html)RE")
    std::string display_id = ndr_display_id(*this, url);
    auto webpage = ctx.webpage(url, display_id);
    if (!webpage) throw ExtractorError("Unable to download webpage");
    return njoy_extract_embed(ctx, *webpage, display_id);
IE_END

// NDREmbedBaseIE._real_extract, shared by NDREmbedIE / NJoyEmbedIE
// (which only override _VALID_URL / IE_NAME in Python).
Value ndr_embed_extract(ExtractContext& ctx, const std::string& url,
                        const std::string& video_id) {
    auto ppjson = ctx.json("http://www.ndr.de/" + video_id + "-ppjson.json",
                           video_id);
    if (!ppjson) throw ExtractorError("Unable to download ppjson");
    const Value* playlist_p = jget(*ppjson, "playlist");
    Value playlist = playlist_p ? *playlist_p : Value::object({});
    const std::vector<std::string> kQualities = {"xs", "s", "m", "l", "xl"};

    std::vector<Value> formats;
    if (playlist.is_object()) {
        for (const auto& [format_id, f] : playlist.as_object()) {
            auto src = jstr(f, "src");
            if (!src || src->empty()) continue;
            auto ext = determine_ext(*src, std::nullopt);
            if (ext == std::optional<std::string>("f4m")) {
                ManifestOpts o;
                o.fatal = false;
                o.f4m_id = "hds";
                auto fmts = ctx.f4m_formats(
                    *src + "?hdcore=3.7.0&plugin=aasp-3.7.0.39.44", video_id, o);
                formats.insert(formats.end(), fmts.begin(), fmts.end());
            } else if (ext == std::optional<std::string>("m3u8")) {
                M3u8Opts o;
                o.ext = "mp4";
                o.m3u8_id = "hls";
                o.entry_protocol = "m3u8_native";
                o.fatal = false;
                auto fmts = ctx.m3u8_formats(*src, video_id, o);
                formats.insert(formats.end(), fmts.begin(), fmts.end());
            } else {
                auto quality = jstr(f, "quality");
                Value ff = Value::object({
                    {"url", Value(*src)},
                    {"format_id", Value(quality.value_or(format_id))},
                    {"quality", Value(qualities_quality(kQualities,
                                                         quality.value_or("")))},
                });
                auto type_ = jstr(f, "type");
                if (type_ && starts_with(*type_, "audio/")) {
                    ff.set("vcodec", Value("none"));
                    ff.set("ext", Value(ext.value_or("mp3")));
                }
                formats.push_back(ff);
            }
        }
    }

    const Value* config_p = jget(playlist, "config");
    Value config = config_p ? *config_p : Value::object({});
    auto stream_type = jstr(config, "streamType");
    bool live = stream_type && (*stream_type == "httpVideoLive" ||
                                *stream_type == "httpAudioLive");
    std::optional<std::string> uploader, upload_date;
    if (const Value* top_config = jget(*ppjson, "config")) {
        uploader = jstr(*top_config, "branding");
        if (auto pub = jstr(*top_config, "publicationDate"))
            upload_date = pub->substr(0, 8);
    }
    if (uploader && *uploader == "-") uploader = std::nullopt;

    Value thumbnails = Value::array({});
    if (const Value* poster = jget(config, "poster")) {
        if (poster->is_object()) {
            for (const auto& [thumbnail_id, thumbnail] : poster->as_object()) {
                auto thumb_url = urljoin_opt(url, jstr(thumbnail, "src"));
                if (!thumb_url) continue;
                auto quality = jstr(thumbnail, "quality");
                thumbnails.as_array().push_back(Value::object({
                    {"id", Value(quality.value_or(thumbnail_id))},
                    {"url", Value(*thumb_url)},
                    {"preference", Value(qualities_quality(
                                       kQualities, quality.value_or("")))},
                }));
            }
        }
    }

    Value subtitles = Value::object({});
    if (const Value* tracks = jget(config, "tracks")) {
        if (tracks->is_array()) {
            for (const Value& track : tracks->as_array()) {
                if (!track.is_object()) continue;
                auto track_url = urljoin_opt(url, jstr(track, "src"));
                if (!track_url) continue;
                std::string lang = jstr(track, "srclang").value_or("de");
                Value* arr = subtitles.find(lang);
                if (!arr) {
                    subtitles.set(lang, Value::array({}));
                    arr = subtitles.find(lang);
                }
                arr->as_array().push_back(Value::object({
                    {"url", Value(*track_url)},
                    {"ext", Value("ttml")},
                }));
            }
        }
    }

    return Value::object({
        {"id", Value(video_id)},
        {"title", str_or_null(jstr(config, "title"))},
        {"is_live", Value(live)},
        {"uploader", str_or_null(uploader)},
        {"upload_date", str_or_null(upload_date)},
        {"duration", ll_or_null(trav_int(jget(config, "duration")))},
        {"thumbnails", thumbnails},
        {"formats", Value(std::move(formats))},
        {"subtitles", subtitles},
    });
}

IE_CLASS(NDREmbedBaseIE, "NDREmbedBase",
         R"RE((?:ndr:(?P<id_s>[\da-z]+)|https?://www\.ndr\.de/(?P<id>[\da-z]+)-ppjson\.json))RE")
    auto [groups, positional] = match_valid_url(url);
    std::string video_id = groups.count("id") && !groups["id"].empty()
                               ? groups["id"]
                               : groups["id_s"];
    return ndr_embed_extract(ctx, url, video_id);
IE_END

IE_CLASS(NDREmbedIE, "NDREmbed",
         R"RE(https?://(?:\w+\.)*ndr\.de/(?:[^/]+/)*(?P<id>[\da-z]+)-(?:(?:ard)?player|externalPlayer)\.html)RE")
    return ndr_embed_extract(ctx, url, match_id(url).value_or(""));
IE_END

IE_CLASS(NJoyEmbedIE, "NJoyEmbed",
         R"RE(https?://(?:www\.)?n-joy\.de/(?:[^/]+/)*(?P<id>[\da-z]+)-(?:player|externalPlayer)_[^/]+\.html)RE")
    return ndr_embed_extract(ctx, url, match_id(url).value_or(""));
IE_END

// =====================================================================
// prx.py
// =====================================================================

// PRXBaseIE helpers. Deviation: _entries is a lazy generator in
// Python; here pagination is eager (collect up to `limit` entries,
// limit < 0 = all), like the SearchInfoExtractor port.
std::optional<Value> prx_call_api(ExtractContext& ctx, const std::string& item_id,
                                  const std::string& path,
                                  const std::map<std::string, std::string>& query = {}) {
    auto joined = urljoin("https://cms.prx.org/api/v1/", path);
    return ctx.json(joined.value_or(path), item_id, true, std::nullopt, query);
}

const Value* prx_embedded(const Value& response, const std::string& section) {
    const Value* embedded = jget(response, "_embedded");
    if (!embedded) return nullptr;
    return jget(*embedded, "prx:" + section);
}

std::optional<std::string> prx_file_link(const Value& response) {
    const Value* links = jget(response, "_links");
    if (!links) return std::nullopt;
    const Value* enclosure = jget(*links, "enclosure");
    if (!enclosure) return std::nullopt;
    return trav_url(jget(*enclosure, "href"));
}

std::optional<Value> prx_extract_image(const Value* image_response) {
    if (!image_response || !image_response->is_object()) return std::nullopt;
    const Value& img = *image_response;
    auto field = [&](const char* key) -> Value {
        const Value* f = jget(img, key);
        return f ? *f : Value();
    };
    return Value::object({
        {"id", str_or_null(str_or_none(field("id")))},
        {"filesize", field("size")},
        {"width", field("width")},
        {"height", field("height")},
        {"url", str_or_null(prx_file_link(img))},
    });
}

std::optional<Value> prx_base_info(const Value* response_p) {
    if (!response_p || !response_p->is_object()) return std::nullopt;
    const Value& response = *response_p;
    const Value* id_v = jget(response, "id");
    auto item_id = id_v ? str_or_none(*id_v) : std::nullopt;
    if (!item_id || item_id->empty()) return std::nullopt;
    auto thumbnail = prx_extract_image(prx_embedded(response, "image"));
    std::optional<std::string> description =
        clean_html(jstr(response, "description"));
    if (!description || description->empty())
        description = jstr(response, "shortDescription");
    auto ts = [&](const char* key) -> Value {
        auto s = jstr(response, key);
        if (!s) return Value();
        auto v = unified_timestamp(*s);
        return v ? Value(static_cast<double>(*v)) : Value();
    };
    const Value* tags = jget(response, "tags");
    return Value::object({
        {"id", Value(*item_id)},
        {"title", Value(jstr(response, "title").value_or(*item_id))},
        {"thumbnails", thumbnail ? Value::array({*thumbnail}) : Value()},
        {"description", str_or_null(description)},
        {"release_timestamp", ts("releasedAt")},
        {"timestamp", ts("createdAt")},
        {"modified_timestamp", ts("updatedAt")},
        {"duration", ll_or_null(trav_int(jget(response, "duration")))},
        {"tags", tags ? *tags : Value()},
        {"episode_number", ll_or_null(trav_int(jget(response, "episodeIdentifier")))},
        {"season_number", ll_or_null(trav_int(jget(response, "seasonIdentifier")))},
    });
}

std::optional<Value> prx_account_info(const Value* account_response) {
    auto base = prx_base_info(account_response);
    if (!base) return std::nullopt;
    auto name = jstr(*account_response, "name");
    std::string base_id = jstr(*base, "id").value_or("");
    base->set("title", str_or_null(name));
    base->set("channel_id", Value(base_id));
    base->set("channel_url", Value("https://beta.prx.org/accounts/" + base_id));
    base->set("channel", str_or_null(name));
    return base;
}

std::optional<Value> prx_series_info(const Value* series_response) {
    auto base = prx_base_info(series_response);
    if (!base) return std::nullopt;
    auto account = prx_account_info(prx_embedded(*series_response, "account"));
    auto get = [&](const char* key) -> Value {
        if (!account) return Value();
        const Value* f = jget(*account, key);
        return f ? *f : Value();
    };
    base->set("channel_id", get("channel_id"));
    base->set("channel_url", get("channel_url"));
    base->set("channel", get("channel"));
    base->set("series", str_or_null(jstr(*base, "title")));
    base->set("series_id", str_or_null(jstr(*base, "id")));
    return base;
}

std::optional<Value> prx_story_info(const Value* story_response) {
    auto base = prx_base_info(story_response);
    if (!base) return std::nullopt;
    auto series = prx_series_info(prx_embedded(*story_response, "series"));
    auto account = prx_account_info(prx_embedded(*story_response, "account"));
    auto get = [](const std::optional<Value>& dict, const char* key) -> Value {
        if (!dict) return Value();
        const Value* f = jget(*dict, key);
        return f ? *f : Value();
    };
    base->set("series", get(series, "series"));
    base->set("series_id", get(series, "series_id"));
    base->set("channel_id", get(account, "channel_id"));
    base->set("channel_url", get(account, "channel_url"));
    base->set("channel", get(account, "channel"));
    return base;
}

using PrxEntryFunc = std::function<std::optional<Value>(const Value&)>;

std::vector<Value> prx_entries(ExtractContext& ctx, const std::string& item_id,
                               const std::string& endpoint,
                               const PrxEntryFunc& entry_func,
                               const std::map<std::string, std::string>& query = {},
                               long long limit = -1) {
    std::vector<Value> out;
    long long total = 0;
    for (int page = 1;; ++page) {
        if (limit >= 0 && static_cast<long long>(out.size()) >= limit) break;
        std::map<std::string, std::string> q = query;
        q["page"] = std::to_string(page);
        q["per"] = "100";
        auto response = prx_call_api(
            ctx, item_id + ": page " + std::to_string(page), endpoint, q);
        if (!response) break;
        const Value* items = prx_embedded(*response, "items");
        if (!items || !items->is_array() || items->as_array().empty()) break;
        for (const Value& item : items->as_array()) {
            if (auto entry = entry_func(item)) out.push_back(*entry);
            if (limit >= 0 && static_cast<long long>(out.size()) >= limit) break;
        }
        total += trav_int(jget(*response, "count")).value_or(0);
        if (total >= trav_int(jget(*response, "total")).value_or(0)) break;
    }
    if (limit >= 0 && static_cast<long long>(out.size()) > limit)
        out.resize(static_cast<size_t>(limit));
    return out;
}

std::optional<Value> prx_story_playlist_entry(const Value& response) {
    auto story = prx_story_info(&response);
    if (!story) return std::nullopt;
    std::string story_id = jstr(*story, "id").value_or("");
    story->set("_type", Value("url"));
    story->set("url", Value("https://beta.prx.org/stories/" + story_id));
    story->set("ie_key", Value("PRXStory"));
    return story;
}

std::optional<Value> prx_series_playlist_entry(const Value& response) {
    auto series = prx_series_info(&response);
    if (!series) return std::nullopt;
    std::string series_id = jstr(*series, "id").value_or("");
    series->set("_type", Value("url"));
    series->set("url", Value("https://beta.prx.org/series/" + series_id));
    series->set("ie_key", Value("PRXSeries"));
    return series;
}

IE_CLASS(PRXStoryIE, "PRXStory",
         R"RE(https?://(?:(?:beta|listen)\.)?prx.org/stories/(?P<id>\d+))RE")
    std::string story_id = match_id(url).value_or("");
    auto response = prx_call_api(ctx, story_id, "stories/" + story_id);
    if (!response) throw ExtractorError("Unable to download story");
    auto info = prx_story_info(&*response);
    if (!info) throw ExtractorError("Unable to extract story info");

    // _extract_audio_pieces, sorted by position (None positions sort
    // first in Python only via int_or_none -> None comparison error;
    // here missing position is treated as -inf, same net effect for
    // the well-formed API).
    std::vector<Value> pieces;
    if (const Value* audio = prx_embedded(*response, "audio")) {
        if (const Value* items = prx_embedded(*audio, "items")) {
            if (items->is_array()) pieces = items->as_array();
        }
    }
    std::stable_sort(pieces.begin(), pieces.end(),
                     [](const Value& a, const Value& b) {
                         auto pa = trav_int(jget(a, "position"));
                         auto pb = trav_int(jget(b, "position"));
                         return pa.value_or(-1) < pb.value_or(-1);
                     });
    std::vector<Value> audio_pieces;
    for (const Value& piece : pieces) {
        const Value* id_v = jget(piece, "id");
        const Value* label_v = jget(piece, "label");
        const Value* freq_v = jget(piece, "frequency");
        audio_pieces.push_back(Value::object({
            {"format_id", str_or_null(id_v ? str_or_none(*id_v) : std::nullopt)},
            {"format_note",
             str_or_null(label_v ? str_or_none(*label_v) : std::nullopt)},
            {"filesize", ll_or_null(trav_int(jget(piece, "size")))},
            {"duration", ll_or_null(trav_int(jget(piece, "duration")))},
            {"ext", str_or_null(mimetype2ext(jstr(piece, "contentType")))},
            {"asr", ll_or_null(freq_v ? int_or_none(*freq_v, 1000) : std::nullopt)},
            {"abr", ll_or_null(trav_int(jget(piece, "bitRate")))},
            {"url", str_or_null(prx_file_link(piece))},
            {"vcodec", Value("none")},
        }));
    }
    if (audio_pieces.size() == 1) {
        info->set("formats", Value::array({audio_pieces[0]}));
        return *info;
    }
    Value entries = Value::array({});
    std::string base_id = jstr(*info, "id").value_or("");
    for (size_t i = 0; i < audio_pieces.size(); ++i) {
        Value entry = info->deep_copy();
        entry.set("id", Value(base_id + "_part" + std::to_string(i + 1)));
        entry.set("formats", Value::array({audio_pieces[i]}));
        entries.as_array().push_back(entry);
    }
    info->set("_type", Value("multi_video"));
    info->set("entries", entries);
    return *info;
IE_END

IE_CLASS(PRXSeriesIE, "PRXSeries",
         R"RE(https?://(?:(?:beta|listen)\.)?prx.org/series/(?P<id>\d+))RE")
    std::string series_id = match_id(url).value_or("");
    auto response = prx_call_api(ctx, series_id, "series/" + series_id);
    if (!response) throw ExtractorError("Unable to download series");
    auto info = prx_series_info(&*response);
    if (!info) throw ExtractorError("Unable to extract series info");
    std::string info_id = jstr(*info, "id").value_or("");
    auto entries = prx_entries(ctx, info_id, "series/" + info_id + "/stories",
                               prx_story_playlist_entry);
    info->set("_type", Value("playlist"));
    info->set("entries", Value(std::move(entries)));
    return *info;
IE_END

IE_CLASS(PRXAccountIE, "PRXAccount",
         R"RE(https?://(?:(?:beta|listen)\.)?prx.org/accounts/(?P<id>\d+))RE")
    std::string account_id = match_id(url).value_or("");
    auto response = prx_call_api(ctx, account_id, "accounts/" + account_id);
    if (!response) throw ExtractorError("Unable to download account");
    auto info = prx_account_info(&*response);
    if (!info) throw ExtractorError("Unable to extract account info");
    std::string info_id = jstr(*info, "id").value_or("");
    // Python: itertools.chain(series, stories), evaluated lazily;
    // eager here, same order.
    auto entries = prx_entries(ctx, info_id, "accounts/" + info_id + "/series",
                               prx_series_playlist_entry);
    auto stories = prx_entries(ctx, info_id, "accounts/" + info_id + "/stories",
                               prx_story_playlist_entry);
    entries.insert(entries.end(), stories.begin(), stories.end());
    info->set("_type", Value("playlist"));
    info->set("entries", Value(std::move(entries)));
    return *info;
IE_END

// PRXStoriesSearchIE / PRXSeriesSearchIE (SearchInfoExtractor).
class PRXStoriesSearchIE : public SearchInfoExtractor {
public:
    std::string ie_key() const override { return "PRXStoriesSearch"; }
    std::string search_key() const override { return "prxstories"; }
    std::vector<Value> search_results(const std::string& query, ExtractContext& ctx,
                                      long long limit) override {
        return prx_entries(ctx, "query " + query, "stories/search",
                           prx_story_playlist_entry, {{"q", query}}, limit);
    }
};

class PRXSeriesSearchIE : public SearchInfoExtractor {
public:
    std::string ie_key() const override { return "PRXSeriesSearch"; }
    std::string search_key() const override { return "prxseries"; }
    std::vector<Value> search_results(const std::string& query, ExtractContext& ctx,
                                      long long limit) override {
        return prx_entries(ctx, "query " + query, "series/search",
                           prx_series_playlist_entry, {{"q", query}}, limit);
    }
};

}  // namespace

void register_final45_extractors(
    std::vector<std::shared_ptr<InfoExtractor>>& out) {
    out.push_back(std::make_shared<ARDBetaMediathekIE>());
    out.push_back(std::make_shared<ARDMediathekCollectionIE>());
    out.push_back(std::make_shared<ARDAudiothekIE>());
    out.push_back(std::make_shared<ARDAudiothekPlaylistIE>());
    out.push_back(std::make_shared<NDRIE>());
    out.push_back(std::make_shared<NJoyIE>());
    // NDREmbedBaseIE: duplicate registration removed in final integration (earlier group kept)
    out.push_back(std::make_shared<NDREmbedIE>());
    out.push_back(std::make_shared<NJoyEmbedIE>());
    out.push_back(std::make_shared<PRXStoryIE>());
    out.push_back(std::make_shared<PRXSeriesIE>());
    out.push_back(std::make_shared<PRXAccountIE>());
    out.push_back(std::make_shared<PRXStoriesSearchIE>());
    out.push_back(std::make_shared<PRXSeriesSearchIE>());
}

}  // namespace ytdlp
