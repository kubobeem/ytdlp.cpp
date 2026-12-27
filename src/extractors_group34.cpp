// Site extractors, group 34: NRK (nrk.py, 10 classes) + Rai
// (rai.py, 10 classes). See extractors_group34.hpp. Deviations from
// Python are noted inline at each part section.
#include "extractors_group34.hpp"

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

#include "extractor_common.hpp"
#include "extractor_manifests.hpp"
#include "extractor_net.hpp"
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

// ---- nrk.py (group34): NRK / NRKTV / NRKTVEpisode / NRKTVSeason /
// NRKTVSeries / NRKTVDirekte / NRKRadioPodkast / NRKPlaylist /
// NRKTVEpisodes / NRKSkole ----
//
// DRAFT for extractors_group34.cpp: paste inside `namespace ytdlp {
// namespace { ... } }`. Assumes the group32 include block:
//   <algorithm> <cctype> <cmath> <cstdio> <cstdlib> <cstring> <ctime>
//   <map> <regex> <set> <sstream> <string> <utility> <vector>
//   extractor_common.hpp, extractor_manifests.hpp, extractor_net.hpp,
//   traversal.hpp, utils_date.hpp, utils_errors.hpp, utils_html.hpp,
//   utils_misc.hpp, utils_parse.hpp, utils_str.hpp, utils_url.hpp
// (extractor_base.hpp comes via the group header; <openssl/evp.h>,
// cookies.hpp, extractor_search.hpp, pp_metadataparser.hpp and
// xml_mini.hpp from group32 are NOT needed here.)
// All free helpers are nrk_-prefixed. Registration lines are at the
// bottom (commented out, with the load-bearing order explained).
// NRKBase / NRKTVSerieBase / NRKPlaylistBase are plain structs (not
// InfoExtractors, not registered), following the group32 BilibiliBase
// precedent; concrete classes inherit InfoExtractor + the base struct.
//
// Deviations from Python (also noted inline):
//  - Login/cookies: nrk.py has no login flow, so nothing to port.
//    _GEO_COUNTRIES=['NO'] is kept on the geo error (see below).
//  - The injected fetcher reports no HTTP status. NRKIE's
//    call_playback_api retries playback/<item>/<id> only on HTTP 400
//    upstream; here ANY failure of playback/<item>/program/<id>
//    (fetch failure or unparseable JSON) falls back to
//    playback/<item>/<id>, and only a failure of both throws. This is
//    broader than upstream: a 500/network error on the program path
//    is masked if the plain path then succeeds.
//  - _call_api's `note` (a progress message upstream) is passed as
//    the download errnote; only error text differs.
//  - _extract_nrk_formats' CDN-replacement host uses a fixed
//    nrk-od-00.akamaized.net instead of random nrk-od-%02d (0-99),
//    so URLs are stable in tests (group32 deterministic precedent).
//  - Pagination is eager: _entries() materialises every page into
//    the playlist 'entries' array instead of yielding lazily
//    (group28/30/32 convention). A visited-URL guard stops a
//    self-referential _links.next from looping forever (upstream
//    would loop); well-formed APIs are unaffected.
//  - Null-valued keys Python would emit are dropped (alt_title,
//    description, duration, age_limit, timestamp, thumbnail
//    width/height, series/season/episode fields, playlist
//    title/description); 'formats', 'subtitles', 'thumbnails' and
//    'entries' are always present. Python's KeyError paths
//    (manifest['playable'], preplay['titles']['title'], skole
//    ['psId'], ...) become ExtractorError / empty-object handling
//    instead of crashing.
//  - Subtitles need no writesubtitles/listsubtitles gating here:
//    they come from the already-fetched manifest (no extra fetch),
//    so 'subtitles' is always populated like upstream. (The m3u8
//    subtitle tracks are still suppressed via s=0, as upstream.)
//  - raise_geo_restricted becomes GeoRestrictedError with the same
//    message and countries=['NO']; upstream additionally formats
//    the country list into the message text.
//  - (?x) verbose patterns are flattened (PyRegex rejects (?x)).
//    NRKPlaylistIE's (?!video|skole) negative lookahead is dropped
//    (PyRegex has no lookaround); registration order compensates
//    (NRKIE and NRKSkoleIE before NRKPlaylistIE, see bottom).
//  - parse_duration(Value) in C++ only accepts strings; Python also
//    accepts numbers, so nrk_duration() handles numeric durations.
//  - No hardcoded secrets in nrk.py; nothing to placeholder.

// ---- small Value helpers (nrk_-prefixed) ----

const Value* nrk_get(const Value& v, const std::string& key) {
    if (!v.is_object()) return nullptr;
    return v.find(key);
}
std::optional<std::string> nrk_str(const Value& v, const std::string& key) {
    const Value* f = nrk_get(v, key);
    if (f && f->is_string()) return f->as_string();
    return std::nullopt;
}
// Python str_or_none on a possibly numeric field.
std::optional<std::string> nrk_str_or_num(const Value& v,
                                          const std::string& key) {
    const Value* f = nrk_get(v, key);
    if (!f) return std::nullopt;
    return str_or_none(*f);
}
std::optional<long long> nrk_int(const Value& v, const std::string& key) {
    const Value* f = nrk_get(v, key);
    if (!f) return std::nullopt;
    return int_or_none(*f);
}
bool nrk_truthy(const Value& v, const std::string& key) {
    const Value* f = nrk_get(v, key);
    return f && f->truthy();
}
bool nrk_contains(const std::string& s, const std::string& sub) {
    return s.find(sub) != std::string::npos;
}
void nrk_set_str(Value& out, const std::string& key,
                 const std::optional<std::string>& v) {
    if (v) out.set(key, Value(*v));
}
void nrk_set_ll(Value& out, const std::string& key,
                const std::optional<long long>& v) {
    if (v) out.set(key, Value(static_cast<double>(*v)));
}
void nrk_set_double(Value& out, const std::string& key,
                    const std::optional<double>& v) {
    if (v) out.set(key, Value(*v));
}
// traverse_obj(v, ('a', 'b', 'c')) as a pointer, nullptr when absent.
const Value* nrk_path(const Value& v, const std::vector<std::string>& keys) {
    const Value* cur = &v;
    for (const auto& k : keys) {
        cur = nrk_get(*cur, k);
        if (!cur) return nullptr;
    }
    return cur;
}
std::optional<std::string> nrk_path_str(
    const Value& v, const std::vector<std::string>& keys) {
    const Value* f = nrk_path(v, keys);
    if (f && f->is_string()) return f->as_string();
    return std::nullopt;
}
std::string nrk_lower(std::string s) {
    for (char& c : s)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}
std::string nrk_replace_all(std::string s, const std::string& from,
                            const std::string& to) {
    if (from.empty()) return s;
    size_t p = 0;
    while ((p = s.find(from, p)) != std::string::npos) {
        s.replace(p, from.size(), to);
        p += to.size();
    }
    return s;
}
// Python s.split('/')[-1].
std::string nrk_after_last_slash(const std::string& s) {
    size_t p = s.rfind('/');
    return p == std::string::npos ? s : s.substr(p + 1);
}
bool nrk_is_digits(const std::string& s) {
    return !s.empty() &&
           std::all_of(s.begin(), s.end(), [](unsigned char c) {
               return c >= '0' && c <= '9';
           });
}
// Python parse_duration on a JSON value (string or number; the C++
// parse_duration(Value) overload only handles strings, see header).
std::optional<double> nrk_duration(const Value* v) {
    if (!v) return std::nullopt;
    if (v->is_number()) return v->as_number();
    return parse_duration(*v);
}
// Python int_or_none(self._search_regex(pattern, text, name,
// default=None)) for the season/episode-number fallbacks.
std::optional<long long> nrk_search_int(ExtractContext& ctx,
                                        const std::string& pattern,
                                        const std::string& text,
                                        const std::string& name) {
    SearchOpts opts;
    opts.default_value = Value();  // Python default=None
    opts.warn = ctx.warn;
    // int overload: group 1 (ctx.search_group takes a group *name*).
    auto hit = search_regex_group({pattern}, text, name, 1, opts);
    if (!hit || !hit->is_string()) return std::nullopt;
    return int_or_none(*hit);
}

// ---- NRKBaseIE (plain struct, not registered) ----

struct NRKBase {
    // Python _GEO_COUNTRIES.
    static std::vector<std::string> geo_countries() { return {"NO"}; }

    // Python _CDN_REPL_REGEX, flattened from (?x).
    static const std::regex& cdn_repl_regex() {
        static const std::regex re(
            R"RE(://(?:nrkod\d{1,2}-httpcache0-47115-cacheod0\.dna\.ip-only\.net/47115-cacheod0|nrk-od-no\.telenorcdn\.net|minicdn-od\.nrk\.no/od/nrkhd-osl-rr\.netwerk\.no/no)/)RE");
        return re;
    }

    // Python _extract_nrk_formats.
    static std::vector<Value> extract_nrk_formats(
        ExtractContext& ctx, const std::string& asset_url_in,
        const std::string& video_id) {
        std::string asset_url = update_url_query(
            asset_url_in,
            {{"adap", {}},  // remove 'adap' to return all streams
             {"s", {"0"}}});  // subtitles are fetched separately
        static const std::regex kAkamaiRe(
            R"RE(https?://[^/]+\.akamaihd\.net/i/)RE");
        std::smatch m;
        if (std::regex_search(asset_url, m, kAkamaiRe) &&
            m.position() == 0) {
            return ctx.akamai_formats(asset_url, video_id);
        }
        static const std::regex kStripRe(
            R"RE((?:bw_(?:low|high)=\d+|no_audio_only)&?)RE");
        asset_url = std::regex_replace(asset_url, kStripRe, "");
        M3u8Opts opts;
        opts.ext = "mp4";
        opts.entry_protocol = "m3u8_native";
        opts.fatal = false;
        auto formats = ctx.m3u8_formats(asset_url, video_id, opts);
        if (formats.empty() &&
            std::regex_search(asset_url, cdn_repl_regex())) {
            // Deviation: fixed nrk-od-00 instead of random %02d.
            std::string repl = std::regex_replace(
                asset_url, cdn_repl_regex(),
                "://nrk-od-00.akamaized.net/no/");
            formats = ctx.m3u8_formats(repl, video_id, opts);
        }
        return formats;
    }

    // Python _raise_error. ie_name is the calling extractor's ie_key
    // (Python self.IE_NAME; only NRKIE calls this).
    [[noreturn]] static void raise_error(const Value& data,
                                         const std::string& ie_name) {
        static const std::map<std::string, std::string> kMessages = {
            {"ProgramRightsAreNotReady",
             "Du kan dessverre ikke se eller høre programmet"},
            {"ProgramRightsHasExpired", "Programmet har gått ut"},
            {"NoProgramRights", "Ikke tilgjengelig"},
            {"ProgramIsGeoBlocked",
             "NRK har ikke rettigheter til å vise dette programmet "
             "utenfor Norge"},
        };
        std::string message_type = nrk_str(data, "messageType").value_or("");
        const Value* geo = nrk_path(data, {"usageRights", "isGeoBlocked"});
        bool geo_blocked = nrk_contains(message_type, "IsGeoBlocked") ||
                           (geo && geo->is_bool() && geo->as_bool());
        if (geo_blocked) {
            throw GeoRestrictedError(kMessages.at("ProgramIsGeoBlocked"),
                                     geo_countries());
        }
        std::string message = nrk_str(data, "endUserMessage").value_or("");
        if (message.empty()) {
            auto it = kMessages.find(message_type);
            message = it != kMessages.end() ? it->second : message_type;
        }
        throw ExtractorError(ie_name + " said: " + message, true);
    }

    // Python _call_api. Returns nullopt only when fatal=false and the
    // fetch/parse failed (Python returns False there).
    static std::optional<Value> call_api(
        ExtractContext& ctx, const std::string& path,
        const std::string& video_id,
        const std::optional<std::string>& item = std::nullopt,
        const std::optional<std::string>& note = std::nullopt,
        bool fatal = true,
        const std::map<std::string, std::string>& query = {}) {
        auto url = urljoin("https://psapi.nrk.no/", path);
        if (!url) {
            if (fatal)
                throw ExtractorError("Unable to build NRK API URL for " +
                                     path);
            return std::nullopt;
        }
        // Needed for working stream URLs (yt-dlp#12192).
        std::map<std::string, std::string> headers = {
            {"Accept",
             "application/vnd.nrk.psapi+json; version=9; "
             "player=tv-player; device=player-core"},
        };
        std::string errnote =
            note.value_or("Downloading " + item.value_or("") + " JSON");
        return ctx.json(*url, video_id, fatal, errnote, query, headers);
    }
};

// ---- NRKIE ----

class NRKIE : public InfoExtractor, public NRKBase {
public:
    std::string ie_key() const override { return "NRK"; }
    std::string valid_url() const override {
        // Flattened from Python's (?x) pattern.
        return R"RE((?:nrk:|https?://(?:(?:www\.)?nrk\.no/video/(?:PS\*|[^_]+_)|v8[-.]psapi\.nrk\.no/mediaelement/))(?P<id>[^?#&]+))RE";
    }
    Value real_extract(const std::string& url, ExtractContext& ctx) override {
        std::string video_id =
            nrk_after_last_slash(match_id(url).value_or(""));

        // Python call_playback_api: on HTTP 400 retry without
        // '/program'. Deviation: fetcher has no status, so any
        // failure of the program path falls back (see header).
        auto call_playback_api =
            [&](const std::string& item,
                const std::map<std::string, std::string>& query = {})
            -> Value {
            auto data = call_api(ctx,
                                 "playback/" + item + "/program/" + video_id,
                                 video_id, item, std::nullopt, false, query);
            if (!data) {
                data = call_api(ctx, "playback/" + item + "/" + video_id,
                                video_id, item, std::nullopt, true, query);
            }
            if (!data)
                throw ExtractorError("Unable to download " + item + " JSON",
                                     false, "", video_id);
            return *data;
        };

        // known values for preferredCdn: akamai, globalconnect, telenor
        Value manifest =
            call_playback_api("manifest", {{"preferredCdn", "akamai"}});
        if (auto mid = nrk_str(manifest, "id"); mid && !mid->empty())
            video_id = *mid;

        if (nrk_str(manifest, "playability").value_or("") == "nonPlayable") {
            const Value* non_playable = nrk_get(manifest, "nonPlayable");
            raise_error(non_playable ? *non_playable : Value::object({}),
                        ie_key());
        }
        const Value* playable_ptr = nrk_get(manifest, "playable");
        Value playable = playable_ptr ? playable_ptr->deep_copy()
                                      : Value::object({});

        Value formats = Value::array({});
        if (const Value* assets = nrk_get(playable, "assets");
            assets && assets->is_array()) {
            for (const auto& asset : assets->as_array()) {
                if (!asset.is_object()) continue;
                if (nrk_truthy(asset, "encrypted")) continue;
                auto format_url = nrk_str(asset, "url");
                if (!format_url) continue;
                auto valid_url = url_or_none(*format_url);
                if (!valid_url) continue;
                std::string asset_format =
                    nrk_lower(nrk_str(asset, "format").value_or(""));
                if (asset_format == "hls" ||
                    determine_ext(*valid_url).value_or("") == "m3u8") {
                    for (auto& f : extract_nrk_formats(ctx, *valid_url,
                                                       video_id))
                        formats.as_array().push_back(std::move(f));
                } else if (asset_format == "mp3") {
                    Value fmt = Value::object({});
                    fmt.set("url", Value(*valid_url));
                    fmt.set("format_id", Value(asset_format));
                    fmt.set("vcodec", Value("none"));
                    formats.as_array().push_back(fmt);
                }
            }
        }

        Value data = call_playback_api("metadata");
        const Value* preplay_ptr = nrk_get(data, "preplay");
        Value preplay = preplay_ptr ? preplay_ptr->deep_copy()
                                    : Value::object({});
        const Value* titles_ptr = nrk_get(preplay, "titles");
        Value titles = titles_ptr ? titles_ptr->deep_copy()
                                  : Value::object({});
        std::string title = nrk_str(titles, "title").value_or("");
        auto alt_title = nrk_str(titles, "subtitle");

        std::optional<std::string> description;
        if (auto desc = nrk_str(preplay, "description"))
            description = nrk_replace_all(*desc, "\r", "\n");
        auto duration = nrk_duration(nrk_get(playable, "duration"));
        if (!duration || *duration == 0)
            duration = nrk_duration(nrk_get(data, "duration"));

        Value thumbnails = Value::array({});
        if (const Value* images =
                nrk_path(preplay, {"poster", "images"});
            images && images->is_array()) {
            for (const auto& image : images->as_array()) {
                if (!image.is_object()) continue;
                auto image_url = nrk_str(image, "url");
                if (!image_url) continue;
                auto valid_url = url_or_none(*image_url);
                if (!valid_url) continue;
                Value thumb = Value::object({});
                thumb.set("url", Value(*valid_url));
                nrk_set_ll(thumb, "width", nrk_int(image, "pixelWidth"));
                nrk_set_ll(thumb, "height", nrk_int(image, "pixelHeight"));
                thumbnails.as_array().push_back(thumb);
            }
        }

        Value subtitles = Value::object({});
        if (const Value* subs = nrk_get(playable, "subtitles");
            subs && subs->is_array()) {
            for (const auto& sub : subs->as_array()) {
                if (!sub.is_object()) continue;
                auto sub_url = nrk_str(sub, "webVtt");
                if (!sub_url) continue;
                auto valid_url = url_or_none(*sub_url);
                if (!valid_url) continue;
                std::string sub_key =
                    nrk_str_or_num(sub, "language").value_or("nb");
                if (auto sub_type = nrk_str_or_num(sub, "type");
                    sub_type && !sub_type->empty())
                    sub_key += "-" + *sub_type;
                Value entry = Value::object({});
                entry.set("url", Value(*valid_url));
                Value* arr = subtitles.find(sub_key);
                if (!arr) {
                    subtitles.set(sub_key, Value::array({}));
                    arr = subtitles.find(sub_key);
                }
                arr->as_array().push_back(entry);
            }
        }

        // https://en.wikipedia.org/wiki/Norwegian_Media_Authority
        std::optional<long long> age_limit;
        if (auto legal_age = nrk_path_str(
                data, {"legalAge", "body", "rating", "code"})) {
            if (*legal_age == "A")
                age_limit = 0;
            else if (nrk_is_digits(*legal_age))
                age_limit = int_or_none(Value(*legal_age));
        }

        bool is_series =
            nrk_path_str(data, {"_links", "series", "name"}).value_or("") ==
            "series";

        Value info = Value::object({});
        info.set("id", Value(video_id));
        info.set("title", Value(title));
        nrk_set_str(info, "alt_title", alt_title);
        nrk_set_str(info, "description", description);
        nrk_set_double(info, "duration",
                       (duration && *duration != 0) ? duration
                                                    : std::nullopt);
        info.set("thumbnails", thumbnails);
        nrk_set_ll(info, "age_limit", age_limit);
        info.set("formats", formats);
        info.set("subtitles", subtitles);
        if (auto from = nrk_path_str(
                manifest, {"availability", "onDemand", "from"}))
            nrk_set_ll(info, "timestamp", parse_iso8601(*from));

        if (is_series) {
            std::optional<std::string> series, season_id, episode;
            std::optional<long long> season_number, episode_number;
            auto programs = call_api(ctx, "programs/" + video_id, video_id,
                                     std::string("programs"), std::nullopt,
                                     false);
            if (programs && programs->is_object()) {
                series = nrk_str_or_num(*programs, "seriesTitle");
                season_id = nrk_str_or_num(*programs, "seasonId");
                season_number = nrk_int(*programs, "seasonNumber");
                episode = nrk_str_or_num(*programs, "episodeTitle");
                episode_number = nrk_int(*programs, "episodeNumber");
            }
            if (!series || series->empty()) series = title;
            if (alt_title && !alt_title->empty())
                title += " - " + *alt_title;
            if (!season_number || *season_number == 0)
                season_number = nrk_search_int(
                    ctx, R"RE(Sesong\s+(\d+))RE", description.value_or(""),
                    "season number");
            if (!episode || episode->empty()) episode = alt_title;
            if (!episode_number || *episode_number == 0)
                episode_number = nrk_search_int(
                    ctx, R"RE(^(\d+)\.)RE", episode.value_or(""),
                    "episode number");
            if (!episode_number || *episode_number == 0)
                episode_number = nrk_search_int(
                    ctx, R"RE(\((\d+)\s*:\s*\d+\))RE",
                    description.value_or(""), "episode number");
            info.set("title", Value(title));
            nrk_set_str(info, "series", series);
            nrk_set_str(info, "season_id", season_id);
            nrk_set_ll(info, "season_number", season_number);
            nrk_set_str(info, "episode", episode);
            nrk_set_ll(info, "episode_number", episode_number);
        }
        return info;
    }
};

// ---- NRKTVIE (also the _real_extract NRKTVDirekteIE inherits) ----

class NRKTVIE : public InfoExtractor {
public:
    // Python _EPISODE_RE.
    static std::string episode_re() { return "[a-zA-Z]{4}\\d{8}"; }
    std::string ie_key() const override { return "NRKTV"; }
    std::string valid_url() const override {
        return R"RE(https?://(?:tv|radio)\.nrk(?:super)?\.no/(?:[^/]+/)*(?P<id>[a-zA-Z]{4}\d{8}))RE";
    }
    Value real_extract(const std::string& url, ExtractContext&) override {
        std::string video_id = match_id(url).value_or("");
        return url_result("nrk:" + video_id, std::string("NRK"), video_id);
    }
};

// ---- NRKTVEpisodeIE ----

class NRKTVEpisodeIE : public InfoExtractor {
public:
    std::string ie_key() const override { return "NRKTVEpisode"; }
    std::string valid_url() const override {
        return R"RE(https?://tv\.nrk\.no/serie/(?P<id>[^/?#]+/sesong/(?P<season_number>\d+)/episode/(?P<episode_number>\d+)))RE";
    }
    Value real_extract(const std::string& url, ExtractContext& ctx) override {
        auto groups = match_valid_url(url).first;
        std::string display_id = groups.at("id");
        long long season_number =
            int_or_none(Value(groups.at("season_number"))).value_or(0);
        long long episode_number =
            int_or_none(Value(groups.at("episode_number"))).value_or(0);

        // Python _download_webpage_handle: body + final URL.
        auto urlh = request_webpage(ctx.fetch, url, display_id);
        if (!urlh) throw ExtractorError("Unable to download webpage", false,
                                        "", display_id);
        std::string webpage = urlh->content;
        std::string final_url =
            urlh->final_url.empty() ? url : urlh->final_url;

        std::string nrk_id;
        NRKTVIE tv_ie;
        if (tv_ie.suitable(final_url)) {
            nrk_id = tv_ie.match_id(final_url).value_or("");
        } else {
            Value page_data = search_json(
                R"RE(<script\b[^>]+\bid="pageData"[^>]*>)RE", webpage,
                "page data", display_id);
            nrk_id = nrk_path_str(page_data,
                                  {"initialState", "selectedEpisodePrfId"})
                         .value_or("");
            static const std::regex kEpisodeRe("[a-zA-Z]{4}\\d{8}");
            if (!std::regex_match(nrk_id, kEpisodeRe))
                throw ExtractorError("Unable to extract NRK ID");
        }
        Value extra = Value::object({});
        extra.set("season_number", Value(static_cast<double>(season_number)));
        extra.set("episode_number",
                  Value(static_cast<double>(episode_number)));
        return url_result("nrk:" + nrk_id, std::string("NRK"), nrk_id,
                          std::nullopt, false, extra);
    }
};

// ---- NRKTVSerieBaseIE (plain struct, not registered) ----

struct NRKTVSerieBase : NRKBase {
    // Python _extract_entries.
    static void extract_entries(const Value& entry_list, Value& out) {
        if (!entry_list.is_array()) return;
        for (const auto& episode : entry_list.as_array()) {
            if (!episode.is_object()) continue;
            auto nrk_id = nrk_str(episode, "prfId");
            if (!nrk_id || nrk_id->empty())
                nrk_id = nrk_str(episode, "episodeId");
            if (!nrk_id || nrk_id->empty()) continue;
            out.as_array().push_back(url_result(
                "nrk:" + *nrk_id, std::string("NRK"), *nrk_id));
        }
    }

    // Python _ASSETS_KEYS / _extract_assets_key.
    static std::optional<std::string> assets_key(const Value& embedded) {
        for (const char* key : {"episodes", "instalments"}) {
            if (nrk_truthy(embedded, key)) return std::string(key);
        }
        return std::nullopt;
    }

    // Python _catalog_name.
    static std::string catalog_name(const std::string& serie_kind) {
        return (serie_kind == "podcast" || serie_kind == "podkast")
                   ? "podcast"
                   : "series";
    }

    // Python _entries generator, materialised eagerly (see header).
    // `data` is taken by value: pagination replaces it page by page.
    static void entries(ExtractContext& ctx, Value data,
                        const std::string& display_id, Value& out) {
        std::set<std::string> seen_next;  // loop guard, see header
        for (int page_num = 1;; ++page_num) {
            const Value* embedded_ptr = nrk_get(data, "_embedded");
            Value embedded =
                (embedded_ptr && embedded_ptr->truthy())
                    ? embedded_ptr->deep_copy()
                    : data.deep_copy();
            if (!embedded.is_object()) break;
            auto key = assets_key(embedded);
            if (!key) break;
            // embedded[key]['_embedded'][key], else embedded[key].
            const Value* list = nrk_path(embedded, {*key, "_embedded", *key});
            if (!list || !list->is_array()) list = nrk_get(embedded, *key);
            if (list) extract_entries(*list, out);
            // data['_links']['next']['href'], else
            // data['_embedded'][key]['_links']['next']['href'].
            auto next_url_path =
                nrk_path_str(data, {"_links", "next", "href"});
            if (!next_url_path || next_url_path->empty())
                next_url_path = nrk_path_str(
                    data, {"_embedded", *key, "_links", "next", "href"});
            if (!next_url_path || next_url_path->empty()) break;
            if (!seen_next.insert(*next_url_path).second) break;
            auto next = call_api(
                ctx, *next_url_path, display_id, std::nullopt,
                "Downloading " + *key + " JSON page " +
                    std::to_string(page_num),
                false);
            if (!next || !next->truthy()) break;
            data = *next;
        }
    }
};

// ---- NRKTVSeasonIE ----
// Python suitable() excludes NRKTVIE / NRKTVEpisodeIE /
// NRKRadioPodkastIE URLs; suitable() is not virtual here, so those
// three must be registered BEFORE this class (see bottom).

class NRKTVSeasonIE : public InfoExtractor, public NRKTVSerieBase {
public:
    std::string ie_key() const override { return "NRKTVSeason"; }
    std::string valid_url() const override {
        // Flattened from Python's (?x) pattern.
        return R"RE(https?://(?P<domain>tv|radio)\.nrk\.no/(?P<serie_kind>serie|pod[ck]ast)/(?P<serie>[^/]+)/(?:(?:sesong/)?(?P<id>\d+)|sesong/(?P<id_2>[^/?#&]+)))RE";
    }
    Value real_extract(const std::string& url, ExtractContext& ctx) override {
        auto groups = match_valid_url(url).first;
        std::string domain = groups.at("domain");
        std::string serie_kind = groups.at("serie_kind");
        std::string serie = groups.at("serie");
        std::string season_id = groups.count("id") ? groups.at("id")
                                                   : groups.at("id_2");
        std::string display_id = serie + "/" + season_id;

        auto data = call_api(ctx,
                             domain + "/catalog/" +
                                 catalog_name(serie_kind) + "/" + serie +
                                 "/seasons/" + season_id,
                             display_id, std::string("season"), std::nullopt,
                             true, {{"pageSize", "50"}});
        if (!data)
            throw ExtractorError("Unable to download season JSON", false, "",
                                 display_id);
        std::string title =
            nrk_path_str(*data, {"titles", "title"}).value_or(display_id);
        Value entries_out = Value::array({});
        entries(ctx, *data, display_id, entries_out);
        return playlist_result(entries_out, display_id, title);
    }
};

// ---- NRKTVSeriesIE ----
// Python suitable() excludes NRKTVIE / NRKTVEpisodeIE /
// NRKRadioPodkastIE / NRKTVSeasonIE URLs (this pattern is a prefix of
// all of theirs); register this class LAST of the NRK group.

class NRKTVSeriesIE : public InfoExtractor, public NRKTVSerieBase {
public:
    std::string ie_key() const override { return "NRKTVSeries"; }
    std::string valid_url() const override {
        return R"RE(https?://(?P<domain>(?:tv|radio)\.nrk|(?:tv\.)?nrksuper)\.no/(?P<serie_kind>serie|pod[ck]ast)/(?P<id>[^/]+))RE";
    }
    Value real_extract(const std::string& url, ExtractContext& ctx) override {
        auto groups = match_valid_url(url).first;
        std::string site = groups.at("domain");
        std::string serie_kind = groups.at("serie_kind");
        std::string series_id = groups.at("id");
        bool is_radio = site == "radio.nrk";
        std::string domain = is_radio ? "radio" : "tv";

        // 'pageSize' for radio, 'embeddedInstalmentsPageSize' for tv.
        std::string size_key =
            std::string(is_radio ? "p" : "embeddedInstalmentsP") + "ageSize";
        auto series = call_api(ctx,
                               domain + "/catalog/" +
                                   catalog_name(serie_kind) + "/" + series_id,
                               series_id, std::string("serie"), std::nullopt,
                               true, {{size_key, "50"}});
        if (!series)
            throw ExtractorError("Unable to download serie JSON", false, "",
                                 series_id);

        // titles, else series[series['type']]['titles'], else
        // series[series['seriesType']]['titles'].
        Value titles = Value::object({});
        if (const Value* t = nrk_get(*series, "titles");
            t && t->is_object()) {
            titles = t->deep_copy();
        } else {
            for (const char* type_key : {"type", "seriesType"}) {
                auto type_name = nrk_str(*series, type_key);
                if (!type_name) continue;
                if (const Value* t =
                        nrk_path(*series, {*type_name, "titles"});
                    t && t->is_object()) {
                    titles = t->deep_copy();
                    break;
                }
            }
        }

        Value entries_out = Value::array({});
        entries(ctx, *series, series_id, entries_out);
        const Value* embedded_ptr = nrk_get(*series, "_embedded");
        Value embedded = embedded_ptr ? embedded_ptr->deep_copy()
                                      : Value::object({});
        const Value* linked_ptr = nrk_path(*series, {"_links", "seasons"});
        Value linked_seasons =
            (linked_ptr && linked_ptr->is_array()) ? linked_ptr->deep_copy()
                                                   : Value::array({});
        const Value* embedded_seasons_ptr = nrk_get(embedded, "seasons");
        Value embedded_seasons =
            (embedded_seasons_ptr && embedded_seasons_ptr->is_array())
                ? embedded_seasons_ptr->deep_copy()
                : Value::array({});

        if (linked_seasons.as_array().size() >
            embedded_seasons.as_array().size()) {
            for (const auto& season : linked_seasons.as_array()) {
                if (!season.is_object()) continue;
                std::optional<std::string> season_url;
                if (auto href = nrk_str(season, "href");
                    href && !href->empty())
                    season_url = urljoin(url, *href);
                if (!season_url) {
                    if (auto name = nrk_str(season, "name");
                        name && !name->empty())
                        season_url = "https://" + domain + ".nrk.no/serie/" +
                                     series_id + "/sesong/" + *name;
                }
                if (season_url)
                    entries_out.as_array().push_back(url_result(
                        *season_url, std::string("NRKTVSeason"), std::nullopt,
                        nrk_str(season, "title")));
            }
        } else {
            for (const auto& season : embedded_seasons.as_array())
                entries(ctx, season, series_id, entries_out);
        }
        if (const Value* extra = nrk_get(embedded, "extraMaterial");
            extra && extra->truthy())
            entries(ctx, *extra, series_id, entries_out);

        return playlist_result(entries_out, series_id,
                               nrk_str(titles, "title"),
                               nrk_str(titles, "subtitle"));
    }
};

// ---- NRKTVDirekteIE ----
// Python subclasses NRKTVIE (XXX upstream) and inherits its
// _real_extract: url_result('nrk:<id>', NRKIE, <id>).

class NRKTVDirekteIE : public InfoExtractor {
public:
    std::string ie_key() const override { return "NRKTVDirekte"; }
    std::string valid_url() const override {
        return R"RE(https?://(?:tv|radio)\.nrk\.no/direkte/(?P<id>[^/?#&]+))RE";
    }
    Value real_extract(const std::string& url, ExtractContext&) override {
        std::string video_id = match_id(url).value_or("");
        return url_result("nrk:" + video_id, std::string("NRK"), video_id);
    }
};

// ---- NRKRadioPodkastIE ----

class NRKRadioPodkastIE : public InfoExtractor {
public:
    std::string ie_key() const override { return "NRKRadioPodkast"; }
    std::string valid_url() const override {
        return R"RE(https?://radio\.nrk\.no/pod[ck]ast/(?:[^/]+/)+(?P<id>l_[\da-f]{8}-[\da-f]{4}-[\da-f]{4}-[\da-f]{4}-[\da-f]{12}))RE";
    }
    Value real_extract(const std::string& url, ExtractContext&) override {
        std::string video_id = match_id(url).value_or("");
        return url_result("nrk:" + video_id, std::string("NRK"), video_id);
    }
};

// ---- NRKPlaylistBaseIE (plain struct, not registered) ----

struct NRKPlaylistBase {
    // Python _real_extract shared by NRKPlaylistIE (og title +
    // og description) and NRKTVEpisodesIE (<h1> title, no
    // description). item_re's group 1 is the video id.
    static Value extract(ExtractContext& ctx, const std::string& url,
                         const std::string& playlist_id,
                         const std::string& item_re, bool og_metadata) {
        auto webpage = ctx.webpage(url, playlist_id);
        if (!webpage)
            throw ExtractorError("Unable to download webpage", false, "",
                                 playlist_id);
        Value entries_out = Value::array({});
        for (const auto& m : findall_regex(item_re, *webpage)) {
            if (m.size() < 2 || m[1].empty()) continue;
            // Python: url_result(f'nrk:{video_id}', NRKIE.ie_key())
            // (no video_id argument, unlike the serie entries).
            entries_out.as_array().push_back(
                url_result("nrk:" + m[1], std::string("NRK")));
        }
        std::optional<std::string> title, description;
        if (og_metadata) {
            SearchOpts opts;
            opts.fatal = false;
            opts.warn = ctx.warn;
            title = og_search_title(*webpage, opts);
            description = og_search_description(*webpage, opts);
        } else {
            SearchOpts opts;
            opts.default_value = Value();  // Python fatal=False
            opts.warn = ctx.warn;
            auto hit = html_search_regex({R"RE(<h1>([^<]+)</h1>)RE"},
                                         webpage, "title", opts);
            if (hit && hit->is_string()) title = hit->as_string();
        }
        return playlist_result(entries_out, playlist_id, title, description);
    }
};

// ---- NRKPlaylistIE ----
// Python _VALID_URL has (?!video|skole) after nrk.no/; dropped here
// (no lookaround in PyRegex), so NRKIE and NRKSkoleIE must be
// registered before this class or video/skole URLs land here.

class NRKPlaylistIE : public InfoExtractor, public NRKPlaylistBase {
public:
    std::string ie_key() const override { return "NRKPlaylist"; }
    std::string valid_url() const override {
        return R"RE(https?://(?:www\.)?nrk\.no/(?:[^/]+/)+(?P<id>[^/]+))RE";
    }
    Value real_extract(const std::string& url, ExtractContext& ctx) override {
        std::string playlist_id = match_id(url).value_or("");
        // Python _ITEM_RE.
        return extract(
            ctx, url, playlist_id,
            R"RE(class="[^"]*\brich\b[^"]*"[^>]+data-video-id="([^"]+)")RE",
            true);
    }
};

// ---- NRKTVEpisodesIE ----

class NRKTVEpisodesIE : public InfoExtractor, public NRKPlaylistBase {
public:
    std::string ie_key() const override { return "NRKTVEpisodes"; }
    std::string valid_url() const override {
        return R"RE(https?://tv\.nrk\.no/program/[Ee]pisodes/[^/]+/(?P<id>\d+))RE";
    }
    Value real_extract(const std::string& url, ExtractContext& ctx) override {
        std::string playlist_id = match_id(url).value_or("");
        // Python _ITEM_RE = data-episode=["'] + NRKTVIE._EPISODE_RE.
        return extract(ctx, url, playlist_id,
                       R"RE(data-episode=["']([a-zA-Z]{4}\d{8}))RE", false);
    }
};

// ---- NRKSkoleIE ----

class NRKSkoleIE : public InfoExtractor {
public:
    std::string ie_key() const override { return "NRKSkole"; }
    std::string valid_url() const override {
        return R"RE(https?://(?:www\.)?nrk\.no/skole/?\?.*\bmediaId=(?P<id>\d+))RE";
    }
    Value real_extract(const std::string& url, ExtractContext& ctx) override {
        std::string video_id = match_id(url).value_or("");
        auto data = ctx.json(
            "https://nrkno-skole-prod.kube.nrk.no/skole/api/media/" +
                video_id,
            video_id);
        auto nrk_id = data ? nrk_str_or_num(*data, "psId") : std::nullopt;
        if (!nrk_id || nrk_id->empty())
            throw ExtractorError("Unable to extract NRK ID", false, "",
                                 video_id);
        // Python: url_result(f'nrk:{nrk_id}') — no ie_key / id.
        return url_result("nrk:" + *nrk_id);
    }
};

// Registration (paste into register_group34_extractors).
//
// Upstream _extractors.py order is: NRK, NRKTV, NRKPlaylist,
// NRKRadioPodkast, NRKSkole, NRKTVDirekte, NRKTVEpisode,
// NRKTVEpisodes, NRKTVSeason, NRKTVSeries. That order is NOT safe
// verbatim here, and registration order IS load-bearing, because
// InfoExtractor::suitable() is not virtual: the Python suitable()
// exclusions in NRKTVSeasonIE / NRKTVSeriesIE and the (?!video|skole)
// lookahead in NRKPlaylistIE cannot be ported, so first-match wins
// must reproduce them:
//   - NRKPlaylist's pattern (lookahead dropped) also matches
//     nrk.no/video/... and nrk.no/skole/?...mediaId=..., so NRKIE
//     and NRKSkoleIE must precede it. Upstream has NRKSkole AFTER
//     NRKPlaylist (the lookahead did the work); move it before.
//   - NRKTVSeason's pattern is a prefix of NRKTV episode URLs
//     (serie/<x>/2018/<CODE>/...), NRKTVEpisode URLs
//     (serie/<x>/sesong/1/episode/2) and NRKRadioPodkast URLs
//     (podkast/<x>/sesong/1/l_<uuid>), so NRKTV, NRKTVEpisode and
//     NRKRadioPodkast must precede NRKTVSeason (upstream order
//     already does this).
//   - NRKTVSeries' pattern is a prefix of every serie/podkast URL
//     above, so it must be last (upstream order already does this).
//   - NRKTV before NRKTVDirekte (upstream): a direkte channel id
//     shaped like [A-Z]{4}\d{8} would match NRKTV first, exactly as
//     upstream (both then emit the same nrk:<id> url_result).
// Proposed order (= upstream except NRKSkole moved before NRKPlaylist):
//   out.push_back(std::make_shared<NRKIE>());
//   out.push_back(std::make_shared<NRKTVIE>());
//   out.push_back(std::make_shared<NRKSkoleIE>());
//   out.push_back(std::make_shared<NRKPlaylistIE>());
//   out.push_back(std::make_shared<NRKRadioPodkastIE>());
//   out.push_back(std::make_shared<NRKTVDirekteIE>());
//   out.push_back(std::make_shared<NRKTVEpisodeIE>());
//   out.push_back(std::make_shared<NRKTVEpisodesIE>());
//   out.push_back(std::make_shared<NRKTVSeasonIE>());
//   out.push_back(std::make_shared<NRKTVSeriesIE>());

// ---- rai.py: RaiBaseIE (plain struct) + RaiPlayIE / RaiPlayLiveIE /
// RaiPlayPlaylistIE / RaiPlaySoundIE / RaiPlaySoundLiveIE /
// RaiPlaySoundPlaylistIE / RaiIE / RaiNewsIE / RaiCulturaIE /
// RaiSudtirolIE (10 registered classes) ----
//
// DRAFT for extractors_group34.cpp: paste inside `namespace ytdlp {
// namespace { ... } }`. Assumes the group32 include block
// (<algorithm> <cctype> <cmath> <cstdio> <cstdlib> <cstring> <ctime>
// <map> <regex> <set> <sstream> <string> <utility> <vector>,
// extractor_common.hpp, extractor_manifests.hpp, extractor_net.hpp,
// traversal.hpp, utils_date.hpp, utils_errors.hpp, utils_html.hpp,
// utils_misc.hpp, utils_parse.hpp, utils_str.hpp, utils_url.hpp)
// PLUS xml_mini.hpp (relinker XML; group32 already includes it).
// No <openssl/evp.h> needed for this part. All free helpers are
// rai_-prefixed. Registration lines are at the bottom (commented out).
//
// RaiBase is a plain struct (not an InfoExtractor), following the
// group32 BilibiliBase precedent; concrete classes inherit both
// InfoExtractor and RaiBase. Upstream subclasses concrete IEs in three
// places (RaiPlayLiveIE(RaiPlayIE), RaiPlaySoundLiveIE(RaiPlaySoundIE),
// RaiCulturaIE(RaiNewsIE), all marked "XXX: Do not subclass"); here the
// shared _real_extract bodies are free functions (rai_play_extract /
// rai_sound_extract / rai_news_extract) and each registered class is a
// thin InfoExtractor+RaiBase with its own _VALID_URL, so no concrete IE
// is subclassed and suitable() (non-virtual in C++) is never overridden.
//
// Deviations from Python (also noted inline):
//  - Login/cookies: none upstream in rai.py; nothing to port.
//  - Geo: _GEO_COUNTRIES=['IT'] / _GEO_BYPASS=False have no plumbing in
//    ExtractContext; geo_verification_headers() is empty. The relinker
//    geo check still raises GeoRestrictedError with countries={'IT'}.
//  - Fetcher reports no HTTP status: RaiIE's expected_status=404 is
//    just fatal=False (any fetch failure -> null result, like Python's
//    media is None); _create_http_urls' HEADRequest probe becomes a
//    plain request_webpage through the injected fetcher (GET-shaped;
//    FetchRequest has no method field), success/failure semantics kept,
//    the upstream error-cause text in the screen message is dropped.
//  - No credential-like constants exist in rai.py: the relinker URL
//    comes from the site JSON, and the only constants are
//    query output=64, User-Agent 'Rai' and the overrideUserAgentRule
//    MP4 template. Nothing to placeholder (cf. group28/30 precedent).
//  - Null-valued keys Python would emit are dropped (group28/30/32
//    convention); 'formats'/'subtitles'/'thumbnails' are always
//    present where upstream sets them. is_live=false is kept
//    (filter_dict only drops None upstream too).
//  - RaiPlaySoundIE relinkers: Python iterates a set() (arbitrary
//    order); here first-seen order (downloadable_audio, audio,
//    live.cards[0].audio), deduplicated, so tests are deterministic.
//    As upstream, the last relinker's info dict wins for
//    is_live/duration and formats are concatenated.
//  - RaiNewsIE/RaiCulturaIE (?!articoli) lookahead: PyRegex has no
//    lookahead, so it is expressed as an exact prefix-trie alternation
//    (rai_not_articoli_prefix). _EMBED_REGEX is not ported (no embed
//    machinery on the C++ InfoExtractor base) -- GAP for integrator.
//  - search_json with default={} does not warn in C++, so upstream's
//    'unable to extract player_data' warning is not emitted.
//  - Python crash sites guarded instead of replicated: relinker mp4
//    bitrate missing (bitrate > 0 on None), RaiNews track_info missing,
//    RaiPlaySoundPlaylist filters/weblink missing (StopIteration ->
//    ExtractorError), _create_http_urls quality not in _QUALITY table
//    and no matching m3u8 format (KeyError -> ExtractorError).
//  - Playlists are eager (upstream RaiPlayPlaylistIE/RaiPlaySound
//    PlaylistIE also build the entry list eagerly; no pagination).

// ---- small Value helpers (rai_-prefixed) ----

const Value* rai_get(const Value& v, const std::string& key) {
    if (!v.is_object()) return nullptr;
    return v.find(key);
}
std::optional<std::string> rai_str(const Value& v, const std::string& key) {
    const Value* f = rai_get(v, key);
    if (f && f->is_string()) return f->as_string();
    return std::nullopt;
}
// Python truthiness on a possibly-missing field, as a string.
std::optional<std::string> rai_str_truthy(const Value& v,
                                          const std::string& key) {
    auto s = rai_str(v, key);
    if (s && !s->empty()) return s;
    return std::nullopt;
}
std::optional<std::string> rai_str_or_num(const Value& v,
                                          const std::string& key) {
    const Value* f = rai_get(v, key);
    if (!f) return std::nullopt;
    return str_or_none(*f);
}
std::optional<long long> rai_int(const Value& v, const std::string& key) {
    const Value* f = rai_get(v, key);
    if (!f) return std::nullopt;
    return int_or_none(*f);
}
bool rai_truthy(const Value& v, const std::string& key) {
    const Value* f = rai_get(v, key);
    return f && f->truthy();
}
bool rai_contains(const std::string& s, const std::string& sub) {
    return s.find(sub) != std::string::npos;
}
void rai_set_str(Value& out, const std::string& key,
                 const std::optional<std::string>& v) {
    if (v) out.set(key, Value(*v));
}
void rai_set_ll(Value& out, const std::string& key,
                const std::optional<long long>& v) {
    if (v) out.set(key, Value(static_cast<double>(*v)));
}
void rai_set_double(Value& out, const std::string& key,
                    const std::optional<double>& v) {
    if (v) out.set(key, Value(*v));
}
// Copy a raw field when present and non-null (nulls dropped, see header).
void rai_set_raw(Value& out, const std::string& key, const Value& src,
                 const std::string& src_key) {
    const Value* f = rai_get(src, src_key);
    if (f && !f->is_null()) out.set(key, f->deep_copy());
}
// traverse_obj(v, ('a', 'b', 'c')) as a pointer, nullptr when absent.
const Value* rai_path(const Value& v, const std::vector<std::string>& keys) {
    const Value* cur = &v;
    for (const auto& k : keys) {
        cur = rai_get(*cur, k);
        if (!cur) return nullptr;
    }
    return cur;
}
std::optional<std::string> rai_path_str(
    const Value& v, const std::vector<std::string>& keys) {
    const Value* f = rai_path(v, keys);
    if (f && f->is_string()) return f->as_string();
    return std::nullopt;
}
// strip_or_none on an optional string (Python: strip_or_none(x or None)).
std::optional<std::string> rai_strip(const std::optional<std::string>& s) {
    if (!s) return std::nullopt;
    return strip_or_none(Value(*s));
}
std::string rai_lower(std::string s) {
    for (char& c : s)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}
std::string rai_upper(std::string s) {
    for (char& c : s)
        c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return s;
}
bool rai_param_truthy(ExtractContext& ctx, const std::string& key) {
    const Value* f = ctx.params.find(key);
    return f && f->truthy();
}
// Python: _html_search_regex(..., default=None) -> optional string.
std::optional<std::string> rai_html_search(
    const std::vector<std::string>& patterns, const std::string& text,
    const std::string& name, ExtractContext& ctx) {
    SearchOpts opts;
    opts.default_value = Value();  // null default: no match -> nullopt
    opts.warn = ctx.warn;
    auto r = html_search_regex(patterns, text, name, opts);
    if (r && r->is_string()) return r->as_string();
    return std::nullopt;
}
// Merge src object keys into out (Python: {**out, **src}).
void rai_merge(Value& out, const Value& src) {
    if (!src.is_object()) return;
    for (const auto& [k, v] : src.as_object()) out.set(k, v.deep_copy());
}

std::string rai_join(
    std::initializer_list<std::optional<std::string>> values,
    const std::string& delim = "-") {
    return join_nonempty(
        std::vector<std::optional<std::string>>(values), delim);
}

// Exact equivalent of Python's (?!articoli) at the start of the path:
// a prefix trie that consumes [^?#]* but never a string starting with
// 'articoli'. (PyRegex has no lookahead; cf. group21 DiscoveryPlus.)
const char* rai_not_articoli_prefix() {
    return "(?:[^a?#][^?#]*"
           "|a(?:[^r?#][^?#]*)?"
           "|ar(?:[^t?#][^?#]*)?"
           "|art(?:[^i?#][^?#]*)?"
           "|arti(?:[^c?#][^?#]*)?"
           "|artic(?:[^o?#][^?#]*)?"
           "|artico(?:[^l?#][^?#]*)?"
           "|articol(?:[^i?#][^?#]*)?)";
}

// ---- RaiBaseIE ----

struct RaiBase {
    // Python _UUID_RE / _GEO_COUNTRIES / _GEO_BYPASS (geo: header note).
    static const char* uuid_re() {
        return R"([\da-f]{8}-[\da-f]{4}-[\da-f]{4}-[\da-f]{4}-[\da-f]{12})";
    }

    // Python raise_no_formats(msg, expected, video_id).
    static void raise_no_formats(ExtractContext& ctx, const std::string& msg,
                                 bool expected,
                                 const std::optional<std::string>& video_id) {
        if (expected && (rai_param_truthy(ctx, "ignore_no_formats_error") ||
                         rai_param_truthy(ctx, "wait_for_video"))) {
            if (ctx.warn) ctx.warn(msg);
            return;
        }
        throw ExtractorError(msg, expected, "", video_id);
    }
    // Python report_drm(video_id).
    static void report_drm(ExtractContext& ctx, const std::string& video_id) {
        raise_no_formats(ctx, "This video is DRM protected", true, video_id);
    }
    // Python raise_geo_restricted(countries=_GEO_COUNTRIES,
    // metadata_available=True).
    static void raise_geo_restricted(ExtractContext& ctx) {
        const std::string msg =
            "This video is not available from your location due to geo "
            "restriction";
        if (rai_param_truthy(ctx, "ignore_no_formats_error") ||
            rai_param_truthy(ctx, "wait_for_video")) {
            if (ctx.warn) ctx.warn(msg);
            return;
        }
        throw GeoRestrictedError(msg, {"IT"});
    }

    // Python _fix_m3u8_formats.
    static std::vector<Value> fix_m3u8_formats(ExtractContext& ctx,
                                               const std::string& media_url,
                                               const std::string& video_id) {
        M3u8Opts opts;
        opts.ext = "mp4";
        opts.m3u8_id = "hls";
        opts.fatal = false;
        auto fmts = ctx.m3u8_formats(media_url, video_id, opts);
        static const std::regex kAudioOnly(
            R"(chunklist(?:_b\d+)*_ao[_.])");
        static const std::regex kVideoOnly(
            R"(chunklist(?:_b\d+)*_vo[_.])");
        for (auto& f : fmts) {
            // Fix malformed m3u8 manifests (audio/video-only formats).
            if (!rai_str_truthy(f, "acodec")) f.set("acodec", Value("mp4a"));
            if (!rai_str_truthy(f, "vcodec")) f.set("vcodec", Value("avc1"));
            std::string man_url = rai_str(f, "url").value_or("");
            if (std::regex_search(man_url, kAudioOnly)) {
                f.set("vcodec", Value("none"));
            } else if (std::regex_search(man_url, kVideoOnly)) {
                f.set("acodec", Value("none"));
            } else {  // video+audio
                if (rai_str(f, "acodec") == std::optional<std::string>("none"))
                    f.set("acodec", Value("mp4a"));
                if (rai_str(f, "vcodec") == std::optional<std::string>("none"))
                    f.set("vcodec", Value("avc1"));
            }
        }
        return fmts;
    }

    // Python _create_http_urls.
    static std::vector<Value> create_http_urls(
        ExtractContext& ctx, const std::string& manifest_url,
        const std::string& relinker_url, std::vector<Value> fmts,
        const std::string& video_id) {
        // tbr -> (width, height)
        static const std::map<long long, std::pair<int, int>> kQuality = {
            {250, {352, 198}},   {400, {512, 288}},   {600, {512, 288}},
            {700, {512, 288}},   {800, {700, 394}},   {1200, {736, 414}},
            {1500, {920, 518}},  {1800, {1024, 576}}, {2400, {1280, 720}},
            {3200, {1440, 810}}, {3600, {1440, 810}}, {5000, {1920, 1080}},
            {10000, {1920, 1080}},
        };
        auto percentage = [](double number, double target) {
            // target within number +/- 20%, capped at 125 (upstream).
            if (number <= 0) return false;
            return std::fabs(target - number) <
                   std::min(number * 20.0 / 100.0, 125.0);
        };
        auto get_format_info = [&](const std::string& q) -> Value {
            auto br = int_or_none(Value(q));
            if (fmts.size() == 1 && !br) br = rai_int(fmts[0], "tbr");
            long long tbr = (br && *br > 300) ? (*br / 100) * 100 : 250;

            // Prefer an m3u8 format with similar bitrate, else one with
            // the table resolution for this tbr (upstream format_copy).
            const Value* by_tbr = nullptr;
            const Value* by_res = nullptr;
            auto qit = kQuality.find(tbr);
            for (const auto& f : fmts) {
                if (auto ftbr = rai_int(f, "tbr")) {
                    if (percentage(static_cast<double>(tbr),
                                   static_cast<double>(*ftbr)))
                        by_tbr = &f;
                }
                if (qit != kQuality.end() &&
                    rai_int(f, "width") == std::optional<long long>(qit->second.first) &&
                    rai_int(f, "height") == std::optional<long long>(qit->second.second))
                    by_res = &f;
            }
            Value out = Value::object({});
            out.set("format_id", Value("https-" + std::to_string(tbr)));
            const Value* copy = by_tbr ? by_tbr : by_res;
            if (copy) {
                rai_set_ll(out, "width", rai_int(*copy, "width"));
                rai_set_ll(out, "height", rai_int(*copy, "height"));
                long long copy_tbr = rai_int(*copy, "tbr").value_or(0);
                if (!by_tbr && by_res) copy_tbr = tbr;  // upstream sets it
                out.set("tbr", Value(static_cast<double>(
                                   copy_tbr ? copy_tbr : tbr)));
                out.set("vcodec",
                        Value(rai_str_truthy(*copy, "vcodec").value_or("avc1")));
                out.set("acodec",
                        Value(rai_str_truthy(*copy, "acodec").value_or("mp4a")));
                auto fps = rai_int(*copy, "fps");
                out.set("fps", Value(static_cast<double>(fps ? *fps : 25)));
            } else if (qit != kQuality.end()) {
                out.set("width", Value(qit->second.first));
                out.set("height", Value(qit->second.second));
                out.set("tbr", Value(static_cast<double>(tbr)));
                out.set("vcodec", Value("avc1"));
                out.set("acodec", Value("mp4a"));
                out.set("fps", Value(25));
            } else {
                // Upstream: _QUALITY[tbr] KeyError (header note).
                throw ExtractorError("Unknown Rai quality " +
                                     std::to_string(tbr));
            }
            return out;
        };

        // Check if MP4 download is available. Upstream: HEADRequest;
        // the fetcher has no method field (header note).
        auto probe = request_webpage(
            ctx.fetch, relinker_url + "&overrideUserAgentRule=mp4-*",
            video_id, std::string("Checking MP4 availability"), false);
        if (!probe) {
            if (ctx.screen)
                ctx.screen(video_id +
                           ": MP4 direct download is not available");
            return {};
        }

        // Filter out single-stream formats.
        std::vector<Value> combined;
        for (const auto& f : fmts) {
            if (rai_str(f, "vcodec") != std::optional<std::string>("none") &&
                rai_str(f, "acodec") != std::optional<std::string>("none"))
                combined.push_back(f);
        }
        fmts = combined;

        static const std::regex kManifestRe(
            R"(/(\w+)(?:_([\d,]+))?(?:\.mp4)?(?:\.csmil)?/playlist\.m3u8)");
        std::smatch m;
        if (!std::regex_search(manifest_url, m, kManifestRe)) return {};
        std::vector<std::string> qualities;
        if (m[2].matched && !m[2].str().empty()) {
            std::stringstream ss(m[2].str());
            std::string item;
            while (std::getline(ss, item, ','))
                if (!item.empty()) qualities.push_back(item);
        } else {
            qualities = {"*"};
        }

        std::vector<Value> formats;
        for (const auto& q : qualities) {
            Value fmt = Value::object({});
            fmt.set("url", Value(relinker_url +
                                 "&overrideUserAgentRule=mp4-" + q));
            fmt.set("protocol", Value("https"));
            fmt.set("ext", Value("mp4"));
            rai_merge(fmt, get_format_info(q));
            formats.push_back(fmt);
        }
        return formats;
    }

    // Python _extract_relinker_info. Returns an info-dict fragment
    // {is_live?, duration?, formats} (filter_dict semantics).
    static Value extract_relinker_info(ExtractContext& ctx,
                                       const std::string& relinker_url,
                                       const std::string& video_id,
                                       bool audio_only = false) {
        if (!rai_contains(relinker_url, "://") ||
            (relinker_url.rfind("http://", 0) != 0 &&
             relinker_url.rfind("https://", 0) != 0)) {
            // Python: not re.match(r'https?://', relinker_url)
            Value out = Value::object({});
            Value fmt = Value::object({});
            fmt.set("url", Value(relinker_url));
            out.set("formats", Value::array({fmt}));
            return out;
        }

        // User-Agent 'Rai' avoids quality filtering from the media
        // server (upstream comment); geo headers are empty (header).
        auto xml_text = download_xml(ctx.fetch, relinker_url, video_id,
                                     std::string("Downloading XML metadata"),
                                     true, std::nullopt,
                                     {{"User-Agent", "Rai"}},
                                     {{"output", "64"}},
                                     ctx.shared_manifest_budget(),
                                     ctx.warn);
        if (!xml_text)
            throw ExtractorError("Unable to download XML metadata", false,
                                 "", video_id);
        // Python transform_source=fix_cdata.
        std::string fixed = std::regex_replace(
            *xml_text, std::regex(R"((\]\]>)[\r\n\t]+(</))"), "$1$2");
        fixed = std::regex_replace(
            fixed, std::regex(R"((>)[\r\n\t]+(<!\[CDATA\[))"), "$1$2");
        auto doc = parse_xml(fixed);
        if (!doc)
            throw ExtractorError("Unable to parse relinker XML", false, "",
                                 video_id);

        if (doc->xpath_text({"./license_url"}).value_or("{}") != "{}")
            report_drm(ctx, video_id);

        bool is_live = doc->xpath_text({"./is_live"}).value_or("N") == "Y";
        auto duration = parse_duration(
            doc->xpath_text({"./duration"}).value_or(""));
        // xpath ./url[@type="content"]: xml_mini has no attribute
        // predicates, so scan direct children (helper request, report).
        std::optional<std::string> media_url;
        for (const auto& child : doc->children) {
            if (child.tag == "url" &&
                child.attr("type") == std::optional<std::string>("content") &&
                !child.text.empty()) {
                media_url = child.text;
                break;
            }
        }
        if (!media_url)
            raise_no_formats(ctx, "The relinker returned no media url",
                            false, video_id);

        // Geo flag is unreliable upstream; kept as-is.
        bool geoprotection =
            doc->xpath_text({"./geoprotection"}).value_or("N") == "Y";
        std::string ext = rai_lower(
            determine_ext(*media_url).value_or("unknown_video"));
        std::vector<Value> formats;
        if (ext == "mp3") {
            Value fmt = Value::object({});
            fmt.set("url", Value(*media_url));
            fmt.set("vcodec", Value("none"));
            fmt.set("acodec", Value("mp3"));
            fmt.set("format_id", Value("https-mp3"));
            formats.push_back(fmt);
        } else if (ext == "m3u8" || rai_contains(*media_url, "format=m3u8")) {
            formats = fix_m3u8_formats(ctx, *media_url, video_id);
        } else if (ext == "f4m") {
            // Very likely no longer needed upstream; kept for parity.
            std::string manifest_url = *media_url;
            const std::string from = "manifest#live_hds.f4m";
            if (auto pos = manifest_url.find(from); pos != std::string::npos)
                manifest_url.replace(pos, from.size(), "manifest.f4m");
            manifest_url = update_url_query(
                manifest_url, {{"hdcore", {"3.7.0"}},
                               {"plugin", {"aasp-3.7.0.39.44"}}});
            ManifestOpts opts;
            opts.f4m_id = "hds";
            opts.fatal = false;
            formats = ctx.f4m_formats(manifest_url, video_id, opts);
        } else if (ext == "mp4") {
            auto bitrate = int_or_none(
                Value(doc->xpath_text({"./bitrate"}).value_or("")));
            Value fmt = Value::object({});
            fmt.set("url", Value(*media_url));
            // Upstream crashes on missing bitrate (header note).
            if (bitrate && *bitrate > 0)
                fmt.set("tbr", Value(static_cast<double>(*bitrate)));
            fmt.set("format_id",
                    Value(rai_join(
                        {std::optional<std::string>("https"),
                         bitrate ? std::optional<std::string>(
                                       std::to_string(*bitrate))
                                 : std::nullopt},
                        "-")));
            formats.push_back(fmt);
        } else {
            throw ExtractorError("Unrecognized media extension \"" + ext +
                                 "\"");
        }

        if ((formats.empty() && geoprotection) ||
            rai_contains(*media_url, "/video_no_available.mp4"))
            raise_geo_restricted(ctx);

        if (!audio_only && !is_live) {
            auto http = create_http_urls(ctx, *media_url, relinker_url,
                                         formats, video_id);
            formats.insert(formats.end(), http.begin(), http.end());
        }

        Value out = Value::object({});
        out.set("is_live", Value(is_live));
        rai_set_double(out, "duration", duration);
        Value arr = Value::array({});
        for (auto& f : formats) arr.as_array().push_back(f);
        out.set("formats", arr);
        return out;
    }

    // Python _get_thumbnails_list(thumbs, url).
    static Value thumbnails_list(const Value* thumbs,
                                 const std::string& url) {
        Value out = Value::array({});
        if (thumbs && thumbs->is_object()) {
            for (const auto& [k, v] : thumbs->as_object()) {
                if (!v.is_string() || v.as_string().empty()) continue;
                auto joined = urljoin(url, v.as_string());
                if (!joined) continue;
                Value thumb = Value::object({});
                thumb.set("url", Value(*joined));
                out.as_array().push_back(thumb);
            }
        }
        return out;
    }

    // Python _extract_subtitles(url, video_data).
    static Value extract_subtitles(const std::string& url,
                                   const Value& video_data) {
        std::vector<Value> array;
        const Value* subs = rai_get(video_data, "subtitlesArray");
        if (!subs || !subs->truthy()) subs = rai_get(video_data, "subtitleList");
        if (subs && subs->is_array())
            for (const auto& s : subs->as_array()) array.push_back(s);
        for (const char* k : {"subtitles", "subtitlesUrl"}) {
            Value entry = Value::object({});
            if (const Value* v = rai_get(video_data, k))
                entry.set("url", v->deep_copy());
            array.push_back(entry);
        }
        Value subtitles = Value::object({});
        for (const auto& sub : array) {
            auto sub_url = rai_str(sub, "url");
            if (!sub_url || sub_url->empty()) continue;
            std::string lang = rai_str_truthy(sub, "language").value_or("it");
            auto joined = urljoin(url, *sub_url);
            if (!joined) continue;
            std::string sub_ext =
                determine_ext(*joined, std::string("srt")).value_or("srt");
            Value* list = subtitles.find(lang);
            if (!list) {
                subtitles.set(lang, Value::array({}));
                list = subtitles.find(lang);
            }
            Value item = Value::object({});
            item.set("ext", Value(sub_ext));
            item.set("url", Value(*joined));
            list->as_array().push_back(item);
            if (sub_ext == "stl") {
                Value srt = Value::object({});
                srt.set("ext", Value("srt"));
                srt.set("url",
                        Value(joined->substr(0, joined->size() - 3) + "srt"));
                list->as_array().push_back(srt);
            }
        }
        return subtitles;
    }
};

// ---- RaiPlayIE / RaiPlayLiveIE (shared _real_extract) ----

Value rai_play_extract(ExtractContext& ctx, const std::string& url,
                       const std::string& base, const std::string& video_id) {
    auto media = ctx.json(base + ".json", video_id,
                          true, std::string("Downloading video JSON"));
    if (!media)
        throw ExtractorError("Unable to download video JSON", false, "",
                             video_id);
    if (const Value* drm =
            rai_path(*media, {"rights_management", "rights", "drm"});
        drm && drm->truthy())
        RaiBase::report_drm(ctx, video_id);

    const Value* video = rai_get(*media, "video");
    if (!video || !video->is_object())
        throw ExtractorError("Unable to extract video data", false, "",
                             video_id);
    auto content_url = rai_str(*video, "content_url");
    if (!content_url)
        throw ExtractorError("Unable to extract content_url", false, "",
                             video_id);
    Value relinker_info =
        RaiBase::extract_relinker_info(ctx, *content_url, video_id);

    std::string date_published = rai_join(
        {rai_str(*media, "date_published"), rai_str(*media, "time_published")},
        " ");
    auto season = rai_str_or_num(*media, "season");
    std::string alt_title = rai_join(
        {rai_str(*media, "subtitle"), rai_str(*media, "toptitle")}, " - ");

    Value out = Value::object({});
    std::string media_id = remove_start(rai_str(*media, "id").value_or(""),
                                        "ContentItem-");
    out.set("id", Value(media_id.empty() ? video_id : media_id));
    out.set("display_id", Value(video_id));
    rai_set_str(out, "title", rai_str(*media, "name"));
    rai_set_str(out, "alt_title",
                rai_strip(alt_title.empty()
                              ? std::nullopt
                              : std::optional<std::string>(alt_title)));
    rai_set_raw(out, "description", *media, "description");
    rai_set_str(out, "uploader",
                rai_strip(rai_path_str(*media, {"program_info", "channel"})
                              .value_or(rai_str(*media, "channel").value_or(""))));
    rai_set_str(out, "creator",
                rai_strip(rai_path_str(*media, {"program_info", "editor"})
                              .value_or(rai_str(*media, "editor").value_or(""))));
    rai_set_double(out, "duration",
                   parse_duration(rai_get(*video, "duration")
                                      ? *rai_get(*video, "duration")
                                      : Value()));
    if (!date_published.empty())
        rai_set_ll(out, "timestamp", unified_timestamp(date_published));
    out.set("thumbnails",
            RaiBase::thumbnails_list(rai_get(*media, "images"), url));
    rai_set_str(out, "series",
                rai_path_str(*media, {"program_info", "name"}));
    rai_set_ll(out, "season_number", rai_int(*media, "season"));
    if (season && !season->empty() &&
        !std::all_of(season->begin(), season->end(),
                     [](unsigned char c) { return std::isdigit(c); }))
        out.set("season", Value(*season));
    rai_set_raw(out, "episode", *media, "episode_title");
    rai_set_ll(out, "episode_number", rai_int(*media, "episode"));
    out.set("subtitles", RaiBase::extract_subtitles(url, *video));
    if (const Value* edit_year = rai_path(*media, {"track_info", "edit_year"}))
        rai_set_ll(out, "release_year", int_or_none(*edit_year));
    // Python: **relinker_info last (duration/is_live/formats win).
    rai_merge(out, relinker_info);
    return out;
}

class RaiPlayIE : public InfoExtractor, public RaiBase {
public:
    std::string ie_key() const override { return "RaiPlay"; }
    std::string valid_url() const override {
        return std::string(
                   R"((?P<base>https?://(?:www\.)?raiplay\.it/.+?-(?P<id>)") +
               uuid_re() + R"())\.(?:html|json))";
    }
    Value real_extract(const std::string& url, ExtractContext& ctx) override {
        auto named = match_valid_url(url).first;
        return rai_play_extract(ctx, url, named.at("base"), named.at("id"));
    }
};

class RaiPlayLiveIE : public InfoExtractor, public RaiBase {
public:
    std::string ie_key() const override { return "RaiPlayLive"; }
    std::string valid_url() const override {
        return R"((?P<base>https?://(?:www\.)?raiplay\.it/dirette/(?P<id>[^/?#&]+)))";
    }
    Value real_extract(const std::string& url, ExtractContext& ctx) override {
        auto named = match_valid_url(url).first;
        return rai_play_extract(ctx, url, named.at("base"), named.at("id"));
    }
};

// ---- RaiPlayPlaylistIE ----

class RaiPlayPlaylistIE : public InfoExtractor {
public:
    std::string ie_key() const override { return "RaiPlayPlaylist"; }
    std::string valid_url() const override {
        return R"((?P<base>https?://(?:www\.)?raiplay\.it/programmi/(?P<id>[^/?#&]+))(?:/(?P<extra_id>[^?#&]+))?)";
    }
    Value real_extract(const std::string& url, ExtractContext& ctx) override {
        auto named = match_valid_url(url).first;
        std::string base = named.at("base");
        std::string playlist_id = named.at("id");
        std::optional<std::string> extra_id;
        if (auto it = named.find("extra_id"); it != named.end())
            extra_id = it->second;

        auto program = ctx.json(base + ".json", playlist_id,
                                true, std::string("Downloading program JSON"));
        if (!program)
            throw ExtractorError("Unable to download program JSON", false,
                                 "", playlist_id);
        if (extra_id) {
            *extra_id = rai_upper(*extra_id);
            while (!extra_id->empty() && extra_id->back() == '/')
                extra_id->pop_back();
        }

        auto playlist_title = rai_str(*program, "name");
        Value entries = Value::array({});
        const Value* blocks = rai_get(*program, "blocks");
        if (blocks && blocks->is_array()) {
            for (const auto& b : blocks->as_array()) {
                const Value* sets = rai_get(b, "sets");
                if (!sets || !sets->is_array()) continue;
                for (const auto& s : sets->as_array()) {
                    if (extra_id) {
                        std::string joined = rai_join(
                            {rai_str(b, "name"), rai_str(s, "name")}, "/");
                        std::replace(joined.begin(), joined.end(), ' ', '-');
                        if (*extra_id != rai_upper(joined)) continue;
                        std::string t = rai_join(
                            {playlist_title, rai_str(s, "name")}, " - ");
                        playlist_title = t.empty()
                                             ? std::nullopt
                                             : std::optional<std::string>(t);
                    }
                    auto s_id = rai_str_or_num(s, "id");
                    if (!s_id || s_id->empty()) continue;
                    auto medias = ctx.json(
                        base + "/" + *s_id + ".json", *s_id,
                        false, std::string("Downloading content set JSON"));
                    if (!medias) continue;
                    const Value* items = rai_get(*medias, "items");
                    if (!items || !items->is_array()) continue;
                    for (const auto& item : items->as_array()) {
                        auto path_id = rai_str_truthy(item, "path_id");
                        if (!path_id) continue;
                        auto video_url = urljoin(url, *path_id);
                        if (!video_url) continue;
                        entries.as_array().push_back(url_result(
                            *video_url, std::string("RaiPlay"),
                            RaiPlayIE().match_id(*video_url)));
                    }
                }
            }
        }
        return playlist_result(
            entries, playlist_id, playlist_title,
            rai_path_str(*program, {"program_info", "description"}));
    }
};

// ---- RaiPlaySoundIE / RaiPlaySoundLiveIE (shared _real_extract) ----

Value rai_sound_extract(ExtractContext& ctx, const std::string& url,
                        const std::string& base,
                        const std::string& audio_id) {
    auto media = ctx.json(base + ".json", audio_id,
                          true, std::string("Downloading audio JSON"));
    if (!media)
        throw ExtractorError("Unable to download audio JSON", false, "",
                             audio_id);
    std::optional<std::string> uid;
    if (auto uniquename = rai_str(*media, "uniquename"))
        uid = remove_start(remove_start(*uniquename, "ContentItem-"),
                           "Page-");

    // traverse_obj(media, (('downloadable_audio', 'audio',
    // ('live', 'cards', 0, 'audio')), 'url')) -- header note on order.
    std::vector<std::string> relinkers;
    auto add_relinker = [&](const std::optional<std::string>& r) {
        if (r && !r->empty() &&
            std::find(relinkers.begin(), relinkers.end(), *r) ==
                relinkers.end())
            relinkers.push_back(*r);
    };
    add_relinker(rai_path_str(*media, {"downloadable_audio", "url"}));
    add_relinker(rai_path_str(*media, {"audio", "url"}));
    if (const Value* cards = rai_path(*media, {"live", "cards"});
        cards && cards->is_array() && !cards->as_array().empty())
        add_relinker(
            rai_path_str(cards->as_array()[0], {"audio", "url"}));

    Value info = Value::object({});
    Value formats = Value::array({});
    for (const auto& r : relinkers) {
        info = RaiBase::extract_relinker_info(ctx, r, audio_id, true);
        if (const Value* fmts = rai_get(info, "formats");
            fmts && fmts->is_array())
            for (const auto& f : fmts->as_array())
                formats.as_array().push_back(f.deep_copy());
    }

    std::optional<std::string> date_published;
    if (auto create_date = rai_str(*media, "create_date"))
        date_published = *create_date + " " +
                         rai_str(*media, "create_time").value_or("");
    else
        date_published = rai_path_str(*media, {"live", "create_date"});

    Value podcast_info = Value::object({});
    if (const Value* pi = rai_get(*media, "podcast_info");
        pi && pi->is_object())
        podcast_info = pi->deep_copy();
    else if (const Value* cards = rai_path(*media, {"live", "cards"});
             cards && cards->is_array() && !cards->as_array().empty() &&
             cards->as_array()[0].is_object())
        podcast_info = cards->as_array()[0].deep_copy();

    Value out = Value::object({});
    rai_merge(out, info);  // Python: **info first, fields below win
    out.set("id", Value(uid && !uid->empty() ? *uid : audio_id));
    out.set("display_id", Value(audio_id));
    rai_set_str(out, "title",
                rai_str_truthy(*media, "title")
                    .value_or(rai_str(*media, "episode_title").value_or("")));
    if (rai_str(out, "title") == std::optional<std::string>(""))
        out.set("title", Value());  // dropped below by convention check
    rai_set_str(out, "alt_title",
                rai_strip(rai_path_str(*media, {"track_info", "media_name"})));
    rai_set_raw(out, "description", *media, "description");
    rai_set_str(out, "uploader",
                rai_strip(rai_path_str(*media, {"track_info", "channel"})));
    rai_set_str(out, "creator",
                rai_strip(rai_path_str(*media, {"track_info", "editor"})));
    if (date_published)
        rai_set_ll(out, "timestamp", unified_timestamp(*date_published));
    out.set("thumbnails", RaiBase::thumbnails_list(
                              rai_get(podcast_info, "images"), url));
    rai_set_str(out, "series", rai_str(podcast_info, "title"));
    rai_set_ll(out, "season_number", rai_int(*media, "season"));
    rai_set_raw(out, "episode", *media, "episode_title");
    rai_set_ll(out, "episode_number", rai_int(*media, "episode"));
    out.set("formats", formats);
    // Drop the null title placeholder if neither title field existed
    // (null keys dropped, header note).
    if (const Value* t = rai_get(out, "title"); t && t->is_null()) {
        auto& obj = out.as_object();
        obj.erase(std::remove_if(obj.begin(), obj.end(),
                                 [](const auto& kv) {
                                     return kv.first == "title";
                                 }),
                  obj.end());
    }
    return out;
}

class RaiPlaySoundIE : public InfoExtractor, public RaiBase {
public:
    std::string ie_key() const override { return "RaiPlaySound"; }
    std::string valid_url() const override {
        return std::string(
                   R"((?P<base>https?://(?:www\.)?raiplaysound\.it/.+?-(?P<id>)") +
               uuid_re() + R"())\.(?:html|json))";
    }
    Value real_extract(const std::string& url, ExtractContext& ctx) override {
        auto named = match_valid_url(url).first;
        return rai_sound_extract(ctx, url, named.at("base"), named.at("id"));
    }
};

class RaiPlaySoundLiveIE : public InfoExtractor, public RaiBase {
public:
    std::string ie_key() const override { return "RaiPlaySoundLive"; }
    std::string valid_url() const override {
        return R"((?P<base>https?://(?:www\.)?raiplaysound\.it/(?P<id>[^/?#&]+)$))";
    }
    Value real_extract(const std::string& url, ExtractContext& ctx) override {
        auto named = match_valid_url(url).first;
        return rai_sound_extract(ctx, url, named.at("base"), named.at("id"));
    }
};

// ---- RaiPlaySoundPlaylistIE ----

class RaiPlaySoundPlaylistIE : public InfoExtractor {
public:
    std::string ie_key() const override { return "RaiPlaySoundPlaylist"; }
    std::string valid_url() const override {
        return R"((?P<base>https?://(?:www\.)?raiplaysound\.it/(?:programmi|playlist|audiolibri)/(?P<id>[^/?#&]+))(?:/(?P<extra_id>[^?#&]+))?)";
    }
    Value real_extract(const std::string& url, ExtractContext& ctx) override {
        auto named = match_valid_url(url).first;
        std::string base = named.at("base");
        std::string playlist_id = named.at("id");
        std::optional<std::string> extra_id;
        if (auto it = named.find("extra_id"); it != named.end())
            extra_id = it->second;

        auto program = ctx.json(base + ".json", playlist_id,
                                true, std::string("Downloading program JSON"));
        if (!program)
            throw ExtractorError("Unable to download program JSON", false,
                                 "", playlist_id);

        if (extra_id) {
            while (!extra_id->empty() && extra_id->back() == '/')
                extra_id->pop_back();
            std::string suffix = *extra_id;
            std::replace(suffix.begin(), suffix.end(), '/', '_');
            playlist_id += "_" + suffix;
            std::optional<std::string> path;
            if (const Value* filters = rai_get(*program, "filters");
                filters && filters->is_array()) {
                for (const auto& c : filters->as_array()) {
                    auto weblink = rai_str(c, "weblink");
                    if (weblink && rai_contains(*weblink, *extra_id)) {
                        path = rai_str(c, "path_id");
                        break;
                    }
                }
            }
            if (!path)
                throw ExtractorError(
                    "Unable to find program filter for " + *extra_id, false,
                    "", playlist_id);
            auto joined = urljoin("https://www.raiplaysound.it", *path);
            program = ctx.json(joined.value_or(*path), playlist_id,
                               true, std::string("Downloading program secondary "
                                           "JSON"));
            if (!program)
                throw ExtractorError(
                    "Unable to download program secondary JSON", false, "",
                    playlist_id);
        }

        Value entries = Value::array({});
        const Value* cards = rai_get(*program, "cards");
        if (!cards || !cards->is_array())
            cards = rai_path(*program, {"block", "cards"});
        if (cards && cards->is_array()) {
            for (const auto& c : cards->as_array()) {
                auto path_id = rai_str_truthy(c, "path_id");
                if (!path_id) continue;
                auto entry_url = urljoin(base, *path_id);
                if (!entry_url) continue;
                entries.as_array().push_back(
                    url_result(*entry_url, std::string("RaiPlaySound")));
            }
        }
        return playlist_result(
            entries, playlist_id, rai_str(*program, "title"),
            rai_path_str(*program, {"podcast_info", "description"}));
    }
};

// ---- RaiIE (shared body; RaiNewsIE fallback calls it too) ----

// Python RaiIE._real_extract. Returns a null Value when the JSON is
// unavailable (Python: return None; fetcher status, header note).
Value rai_legacy_extract(ExtractContext& ctx, const std::string& url,
                         const std::string& content_id) {
    auto media = ctx.json(
        "https://www.rai.tv/dl/RaiTV/programmi/media/ContentItem-" +
            content_id + ".html?json",
        content_id, false, std::string("Downloading video JSON"));
    if (!media) return Value();

    std::string type = rai_str(*media, "type").value_or("");
    Value relinker_info = Value::object({});
    if (rai_contains(type, "Audio")) {
        auto formato = rai_str(*media, "formatoAudio");
        Value fmt = Value::object({});
        fmt.set("format_id",
                Value(rai_join(
                    {std::optional<std::string>("https"), formato}, "-")));
        rai_set_str(fmt, "url", rai_str(*media, "audioUrl"));
        rai_set_str(fmt, "ext", formato);
        fmt.set("vcodec", Value("none"));
        rai_set_str(fmt, "acodec", formato);
        relinker_info.set("formats", Value::array({fmt}));
    } else if (rai_contains(type, "Video")) {
        auto media_uri = rai_str(*media, "mediaUri");
        if (!media_uri)
            throw ExtractorError("Unable to extract mediaUri", false, "",
                                 content_id);
        relinker_info =
            RaiBase::extract_relinker_info(ctx, *media_uri, content_id);
    } else {
        throw ExtractorError("not a media file");
    }

    Value images = Value::object({});
    for (const char* k : {"image", "image_medium", "image_300"})
        if (const Value* v = rai_get(*media, k))
            images.set(k, v->deep_copy());

    Value out = Value::object({});
    out.set("id", Value(content_id));
    rai_set_str(out, "title",
                rai_strip(rai_str_truthy(*media, "name")
                              .value_or(rai_str(*media, "title").value_or(""))));
    rai_set_str(out, "description", rai_strip(rai_str(*media, "desc")));
    out.set("thumbnails", RaiBase::thumbnails_list(&images, url));
    rai_set_str(out, "uploader", rai_strip(rai_str(*media, "author")));
    if (auto date = rai_str(*media, "date"))
        rai_set_str(out, "upload_date", unified_strdate(*date));
    rai_set_double(out, "duration",
                   parse_duration(rai_get(*media, "length")
                                      ? *rai_get(*media, "length")
                                      : Value()));
    out.set("subtitles", RaiBase::extract_subtitles(url, *media));
    rai_merge(out, relinker_info);
    return out;
}

class RaiIE : public InfoExtractor, public RaiBase {
public:
    std::string ie_key() const override { return "Rai"; }
    std::string valid_url() const override {
        return std::string(R"(https?://[^/]+\.(?:rai\.(?:it|tv))/.+?-(?P<id>)") +
               uuid_re() + R"()(?:-.+?)?\.html)";
    }
    Value real_extract(const std::string& url, ExtractContext& ctx) override {
        auto named = match_valid_url(url).first;
        return rai_legacy_extract(ctx, url, named.at("id"));
    }
};

// ---- RaiNewsIE / RaiCulturaIE (shared body, _PLAYER_TAG differs) ----

Value rai_news_extract(ExtractContext& ctx, const std::string& url,
                       const std::string& video_id,
                       const std::string& player_tag) {
    auto webpage = ctx.webpage(url, video_id);
    if (!webpage)
        throw ExtractorError("Unable to download webpage", false, "",
                             video_id);
    // Python _search_json(..., transform_source=clean_html, default={}).
    // The no-player_data warning is not emitted (header note).
    Value player_data = search_json(
        "<rai" + player_tag + R"(-player\s*data=')", *webpage, "player_data",
        video_id, R"('(?:\s|/>))", R"({(?s:.+)})", false,
        Value::object({}),
        [](const std::string& s) {
            auto cleaned = clean_html(s);
            return cleaned ? *cleaned : s;
        },
        ctx.warn);
    Value track_info = Value::object({});
    if (const Value* ti = rai_get(player_data, "track_info");
        ti && ti->is_object())
        track_info = ti->deep_copy();
    auto relinker_url = rai_str_truthy(player_data, "mediapolis")
                            .value_or(rai_str(player_data, "content_url")
                                          .value_or(""));

    if (relinker_url.empty()) {
        // Fallback on old implementation for some old content.
        try {
            return rai_legacy_extract(ctx, url, video_id);
        } catch (const GeoRestrictedError&) {
            throw;
        } catch (const ExtractorError& e) {
            throw ExtractorError("Relinker URL not found", false, e.what(),
                                 video_id);
        }
    }

    auto joined = urljoin(url, relinker_url);
    Value relinker_info = RaiBase::extract_relinker_info(
        ctx, joined.value_or(relinker_url), video_id);

    Value out = Value::object({});
    out.set("id", Value(video_id));
    auto title = rai_str_truthy(player_data, "title");
    if (!title) title = rai_str_truthy(track_info, "title");
    if (!title) title = og_search_title(*webpage);
    rai_set_str(out, "title", title);
    if (auto date = rai_str(track_info, "date"))
        rai_set_str(out, "upload_date", unified_strdate(*date));
    rai_set_str(out, "uploader", rai_strip(rai_str(track_info, "editor")));
    rai_merge(out, relinker_info);
    return out;
}

class RaiNewsIE : public InfoExtractor, public RaiBase {
public:
    std::string ie_key() const override { return "RaiNews"; }
    std::string valid_url() const override {
        // Python: https?://(www\.)?rainews\.it/(?!articoli)[^?#]+-(id)
        // (?:-[^/?#]+)?\.html -- lookahead rewritten (header note).
        // The unnamed (www\.) group is kept, as upstream.
        return std::string(R"(https?://(www\.)?rainews\.it/)") +
               rai_not_articoli_prefix() + R"(-(?P<id>)" + uuid_re() +
               R"()(?:-[^/?#]+)?\.html)";
    }
    Value real_extract(const std::string& url, ExtractContext& ctx) override {
        auto named = match_valid_url(url).first;
        return rai_news_extract(ctx, url, named.at("id"), "news");
    }
};

class RaiCulturaIE : public InfoExtractor, public RaiBase {
public:
    std::string ie_key() const override { return "RaiCultura"; }
    std::string valid_url() const override {
        return std::string(R"(https?://(www\.)?raicultura\.it/)") +
               rai_not_articoli_prefix() + R"(-(?P<id>)" + uuid_re() +
               R"()(?:-[^/?#]+)?\.html)";
    }
    Value real_extract(const std::string& url, ExtractContext& ctx) override {
        auto named = match_valid_url(url).first;
        return rai_news_extract(ctx, url, named.at("id"), "cultura");
    }
};

// ---- RaiSudtirolIE ----

class RaiSudtirolIE : public InfoExtractor, public RaiBase {
public:
    std::string ie_key() const override { return "RaiSudtirol"; }
    std::string valid_url() const override {
        return R"(https?://rai(?:bz|sudtirol)\.rai\.it/.+media=(?P<id>\w+))";
    }
    Value real_extract(const std::string& url, ExtractContext& ctx) override {
        auto named = match_valid_url(url).first;
        std::string video_id = named.at("id");
        auto webpage = ctx.webpage(url, video_id);
        if (!webpage)
            throw ExtractorError("Unable to download webpage", false, "",
                                 video_id);

        auto video_date = rai_html_search(
            {R"(<span class="med_data">(.+?)</span>)"}, *webpage,
            "video_date", ctx);
        auto video_title = rai_html_search(
            {R"(<span class="med_title">(.+?)</span>)",
             R"(title: '(.+?)',)"},
            *webpage, "video_title", ctx);
        auto video_url = rai_html_search(
            {R"RE(sources:\s*\[\{file:\s*"(.+?)"\}\])RE",
             R"RE(<source\s+src="(.+?)"\s+type="application/x-mpegURL")RE"},
            *webpage, "video_url", ctx);

        std::string ext = video_url
                              ? determine_ext(*video_url)
                                    .value_or("unknown_video")
                              : "unknown_video";
        Value formats = Value::array({});
        if (ext == "m3u8") {
            for (auto& f : ctx.m3u8_formats(*video_url, video_id))
                formats.as_array().push_back(f);
        } else if (ext == "mp4") {
            Value fmt = Value::object({});
            fmt.set("format_id", Value("https-mp4"));
            fmt.set("url", Value(proto_relative_url(*video_url)));
            fmt.set("width", Value(1024));
            fmt.set("height", Value(576));
            fmt.set("fps", Value(25));
            fmt.set("vcodec", Value("avc1"));
            fmt.set("acodec", Value("mp4a"));
            formats.as_array().push_back(fmt);
        } else {
            // Python raise_no_formats (expected=False: always raises).
            raise_no_formats(ctx,
                             "Unrecognized media file: " +
                                 video_url.value_or("None"),
                             false, video_id);
        }

        Value out = Value::object({});
        out.set("id", Value(video_id));
        std::string title = rai_join({video_title, video_date}, " - ");
        if (!title.empty()) out.set("title", Value(title));
        if (video_date) rai_set_str(out, "series", video_title);
        if (video_date)
            rai_set_str(out, "upload_date", unified_strdate(*video_date));
        auto thumb = rai_html_search({R"(image: '(.+?)')"}, *webpage,
                                     "video_thumb", ctx);
        rai_set_str(out, "thumbnail",
                    urljoin_opt(std::string("https://raisudtirol.rai.it/"),
                                thumb));
        out.set("uploader", Value("raisudtirol"));
        out.set("formats", formats);
        return out;
    }
};

// Registration (paste into register_group34_extractors, upstream
// _extractors.py order, which is alphabetical):
//   out.push_back(std::make_shared<RaiCulturaIE>());
//   out.push_back(std::make_shared<RaiIE>());
//   out.push_back(std::make_shared<RaiNewsIE>());
//   out.push_back(std::make_shared<RaiPlayIE>());
//   out.push_back(std::make_shared<RaiPlayLiveIE>());
//   out.push_back(std::make_shared<RaiPlayPlaylistIE>());
//   out.push_back(std::make_shared<RaiPlaySoundIE>());
//   out.push_back(std::make_shared<RaiPlaySoundLiveIE>());
//   out.push_back(std::make_shared<RaiPlaySoundPlaylistIE>());
//   out.push_back(std::make_shared<RaiSudtirolIE>());
//
// Order analysis (suitable() is NOT virtual; first match wins, same as
// Python's suitable() here since no class overrides it upstream):
//  - RaiNews vs RaiCultura: distinct hosts (rainews.it/raicultura.it),
//    no overlap either way.
//  - RaiPlay vs RaiPlayLive/RaiPlayPlaylist: a dirette/ or programmi/
//    URL containing '-<uuid>.html' also matches RaiPlay's .+?-UUID
//    pattern, and RaiPlay is registered first upstream too, so such a
//    contrived URL goes to RaiPlay in both. Real live ids are channel
//    names and playlist ids are slugs, so this is not load-bearing in
//    practice; keeping upstream order preserves even the contrived case.
//  - RaiPlaySound vs RaiPlaySoundLive/RaiPlaySoundPlaylist: same
//    situation (single-segment '-<uuid>.html' or programmi/...-<uuid>
//    .html matches RaiPlaySound first, as upstream).
//  - RaiPlaySoundLive (single segment, $-anchored) vs
//    RaiPlaySoundPlaylist (programmi|playlist|audiolibri/<id>): no
//    overlap; bare /programmi would be Live, as upstream.
//  - RaiIE ([^/]+\.rai\.(it|tv)) vs RaiSudtirolIE
//    (rai{bz,sudtirol}.rai.it/...media=): host matches RaiIE's, but
//    RaiIE also needs '-<uuid>.html' in the path; a URL with both
//    would go to RaiIE, as upstream (Rai before RaiSudtirol).
//  - RaiIE vs RaiNews/RaiCultura/RaiPlay/RaiPlaySound: distinct hosts
//    (rainews.it etc. do not match [^/]+\.rai\.it).
// Conclusion: upstream alphabetical order is safe; no reordering
// needed (unlike group32 BilibiliSeriesList/CollectionList).

}  // namespace

void register_group34_extractors(
    std::vector<std::shared_ptr<InfoExtractor>>& out) {
    // NRK order is load-bearing (see NRK section registration note):
    // NRKSkole before NRKPlaylist, season/series last.
    out.push_back(std::make_shared<NRKIE>());
    out.push_back(std::make_shared<NRKTVIE>());
    out.push_back(std::make_shared<NRKSkoleIE>());
    out.push_back(std::make_shared<NRKPlaylistIE>());
    out.push_back(std::make_shared<NRKRadioPodkastIE>());
    out.push_back(std::make_shared<NRKTVDirekteIE>());
    out.push_back(std::make_shared<NRKTVEpisodeIE>());
    out.push_back(std::make_shared<NRKTVEpisodesIE>());
    out.push_back(std::make_shared<NRKTVSeasonIE>());
    out.push_back(std::make_shared<NRKTVSeriesIE>());
    // Rai: upstream alphabetical order (not load-bearing).
    out.push_back(std::make_shared<RaiCulturaIE>());
    out.push_back(std::make_shared<RaiIE>());
    out.push_back(std::make_shared<RaiNewsIE>());
    out.push_back(std::make_shared<RaiPlayIE>());
    out.push_back(std::make_shared<RaiPlayLiveIE>());
    out.push_back(std::make_shared<RaiPlayPlaylistIE>());
    out.push_back(std::make_shared<RaiPlaySoundIE>());
    out.push_back(std::make_shared<RaiPlaySoundLiveIE>());
    out.push_back(std::make_shared<RaiPlaySoundPlaylistIE>());
    out.push_back(std::make_shared<RaiSudtirolIE>());
}

}  // namespace ytdlp
