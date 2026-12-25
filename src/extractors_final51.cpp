// Site extractors, group 51: japandiet.py / stacommu.py / taptap.py.
// See extractors_final51.hpp for the list.
#include "extractors_final51.hpp"

#include <openssl/bio.h>
#include <openssl/evp.h>
#include <openssl/pem.h>
#include <openssl/rsa.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "cookies.hpp"  // base64_decode_str / base64_encode_bytes
#include "extractor_common.hpp"
#include "extractor_net.hpp"
#include "utils_errors.hpp"
#include "utils_html.hpp"
#include "utils_misc.hpp"
#include "utils_parse.hpp"
#include "utils_url.hpp"

namespace ytdlp {
namespace {

// ---- small helpers (same shapes as group41) ----

std::optional<std::string> rx_opt(ExtractContext& ctx,
                                  const std::vector<std::string>& pats,
                                  const std::string& text,
                                  const std::string& name) {
    SearchOpts o;
    o.fatal = false;
    o.warn = ctx.warn;
    auto v = ctx.search(pats, text, name, o);
    if (v && v->is_string()) return v->as_string();
    return std::nullopt;
}
std::string rx_fatal(ExtractContext& ctx, const std::vector<std::string>& pats,
                     const std::string& text, const std::string& name) {
    auto v = rx_opt(ctx, pats, text, name);
    if (!v) throw RegexNotFoundError("Unable to extract " + name);
    return *v;
}
// Python: _html_search_regex (clean_html applied by the core helper).
std::optional<std::string> html_rx_opt(ExtractContext& ctx,
                                       const std::vector<std::string>& pats,
                                       const std::string& text,
                                       const std::string& name) {
    SearchOpts o;
    o.fatal = false;
    o.warn = ctx.warn;
    auto v = html_search_regex(pats, text, name, o);
    if (v && v->is_string()) return v->as_string();
    return std::nullopt;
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
bool starts_with(const std::string& s, const std::string& prefix) {
    return s.rfind(prefix, 0) == 0;
}
std::string trim_ws(const std::string& s) {
    size_t a = s.find_first_not_of(" \t\r\n");
    if (a == std::string::npos) return "";
    size_t b = s.find_last_not_of(" \t\r\n");
    return s.substr(a, b - a + 1);
}
std::string lower_ascii(std::string s) {
    for (char& c : s)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}
// traverse_obj(..., {str}) / ({url_or_none}) / ({int_or_none}) leaves.
std::optional<std::string> trav_str(const Value* v) {
    if (v && v->is_string()) return v->as_string();
    return std::nullopt;
}
std::optional<std::string> trav_url(const Value* v) {
    auto s = trav_str(v);
    if (!s) return std::nullopt;
    return url_or_none(*s);
}
std::optional<long long> trav_int_or_none(const Value* v) {
    if (!v) return std::nullopt;
    return int_or_none(*v);
}
// traverse_obj(..., {int}): a type filter, not a conversion -- only
// values that already are ints pass (a "250" string or 250.9 do not).
// Deviation: the C++ Value cannot tell JSON 250 from 250.0, so an
// integral number passes where Python would drop the float.
std::optional<long long> trav_int_strict(const Value* v) {
    if (!v) return std::nullopt;
    if (v->is_bool()) return v->as_bool() ? 1 : 0;  // bool is an int in Python
    if (!v->is_number()) return std::nullopt;
    double d = v->as_number();
    if (d != std::trunc(d) || std::fabs(d) > 9e15) return std::nullopt;
    return static_cast<long long>(d);
}
// traverse_obj dict semantics: a key whose value traverses to None
// (or an empty list) is omitted from the result dict entirely.
void set_if_str(Value& info, const std::string& key,
                const std::optional<std::string>& v) {
    if (v) info.set(key, Value(*v));
}
void set_if_ll(Value& info, const std::string& key,
               const std::optional<long long>& v) {
    if (v) info.set(key, Value(static_cast<double>(*v)));
}

#define IE_CLASS(name, key, valid)                                    \
    class name : public InfoExtractor {                              \
    public:                                                          \
        std::string ie_key() const override { return key; }         \
        std::string valid_url() const override { return valid; }    \
        Value real_extract(const std::string& url, ExtractContext& ctx) override {

#define IE_END } };

// =====================================================================
// japandiet.py
// =====================================================================

// _parse_japanese_date. Note the era arithmetic is Python's, bug and
// all: the era's start year is added whole, so 令和5年 -> 2024
// (2019 + 5), not 2023.
std::optional<std::string> parse_japanese_date(
    const std::optional<std::string>& text) {
    if (!text || text->empty()) return std::nullopt;
    // re.sub(r'[\s\u3000]+', '', text)
    std::string stripped;
    for (size_t i = 0; i < text->size();) {
        unsigned char c = static_cast<unsigned char>((*text)[i]);
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\f' ||
            c == '\v') {
            ++i;
            continue;
        }
        if (text->compare(i, 3, "\xe3\x80\x80") == 0) {  // U+3000
            i += 3;
            continue;
        }
        stripped += (*text)[i++];
    }
    static const std::pair<const char*, long long> kEras[] = {
        {"\xe6\x98\x8e\xe6\xb2\xbb", 1868},  // 明治
        {"\xe5\xa4\xa7\xe6\xad\xa3", 1912},  // 大正
        {"\xe6\x98\xad\xe5\x92\x8c", 1926},  // 昭和
        {"\xe5\xb9\xb3\xe6\x88\x90", 1989},  // 平成
        {"\xe4\xbb\xa4\xe5\x92\x8c", 2019},  // 令和
    };
    std::string era_alt;
    for (const auto& [name, base] : kEras) {
        (void)base;
        if (!era_alt.empty()) era_alt += "|";
        era_alt += name;
    }
    // (ERA)?(\d+)年(\d+)月(\d+)日
    std::string pat = "(" + era_alt +
                      ")?(\\d+)\xe5\xb9\xb4(\\d+)\xe6\x9c\x88(\\d+)\xe6\x97\xa5";
    auto matches = findall_regex(pat, stripped);
    if (matches.empty() || matches[0].size() < 5) return std::nullopt;
    const auto& g = matches[0];
    long long year = std::stoll(g[2]);
    long long month = std::stoll(g[3]);
    long long day = std::stoll(g[4]);
    if (!g[1].empty()) {
        for (const auto& [name, base] : kEras)
            if (g[1] == name) year += base;
    }
    char buf[32];
    std::snprintf(buf, sizeof buf, "%04lld%02lld%02lld", year, month, day);
    return std::string(buf);
}

// _parse_japanese_duration. Python's regex has every group optional,
// so re.search always matches (possibly empty at position 0): text
// that does not start with a number yields 0, never None.
long long parse_japanese_duration(const std::optional<std::string>& text) {
    std::string s;
    if (text) {
        for (size_t i = 0; i < text->size();) {
            unsigned char c = static_cast<unsigned char>((*text)[i]);
            if (c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\f' ||
                c == '\v') {
                ++i;
                continue;
            }
            if (text->compare(i, 3, "\xe3\x80\x80") == 0) {
                i += 3;
                continue;
            }
            s += (*text)[i++];
        }
    }
    // (?:(\d+)日間?)?(?:(\d+)時間?)?(?:(\d+)分)?(?:(\d+)秒)? anchored at 0,
    // which is what the all-optional search effectively does.
    size_t pos = 0;
    auto take_num = [&]() -> std::optional<long long> {
        size_t start = pos;
        while (pos < s.size() && std::isdigit(static_cast<unsigned char>(s[pos])))
            ++pos;
        if (pos == start) return std::nullopt;
        return std::stoll(s.substr(start, pos - start));
    };
    auto take_lit = [&](const char* lit) {
        size_t n = std::string(lit).size();
        if (s.compare(pos, n, lit) == 0) {
            pos += n;
            return true;
        }
        return false;
    };
    long long days = 0, hours = 0, mins = 0, secs = 0;
    // Each unit is tried in order; on a unit mismatch the digits are
    // handed back for the next unit (regex backtracking).
    struct Unit {
        const char* lit;
        const char* optional_suffix;
        long long* out;
    };
    Unit units[] = {
        {"\xe6\x97\xa5", "\xe9\x96\x93", &days},        // 日 (間?)
        {"\xe6\x99\x82", "\xe9\x96\x93", &hours},       // 時 (間?)
        {"\xe5\x88\x86", nullptr, &mins},               // 分
        {"\xe7\xa7\x92", nullptr, &secs},               // 秒
    };
    for (const auto& u : units) {
        size_t save = pos;
        auto num = take_num();
        if (num && take_lit(u.lit)) {
            if (u.optional_suffix) take_lit(u.optional_suffix);
            *u.out = *num;
        } else {
            pos = save;
        }
    }
    return secs + mins * 60 + hours * 3600 + days * 86400;
}

// ShugiinItvBaseIE._find_rooms.
Value shugiin_find_rooms(const std::string& webpage) {
    Value rooms = Value::array({});
    for (const auto& g : findall_regex(
             R"RE((?s)<a\s+href="[^"]+\?room_id=(room\d+)"\s*class="play_live".+?class="s12_14">(.+?)</td>)RE",
             webpage)) {
        if (g.size() < 3) continue;
        Value entry = Value::object({});
        entry.set("_type", Value("url"));
        entry.set("id", Value(g[1]));
        entry.set("title",
                  Value(trim_ws(clean_html(g[2]).value_or(""))));
        // smuggle_url(..., {'g': x.groups()}): the raw title cell,
        // not the cleaned one.
        Value smuggled = Value::object({});
        smuggled.set("g", Value::array({Value(g[1]), Value(g[2])}));
        entry.set("url",
                  Value(smuggle_url(
                      "https://www.shugiintv.go.jp/jp/index.php?room_id=" + g[1],
                      smuggled)));
        // Python: ShugiinItvLiveIE.ie_key() (not the room extractor).
        entry.set("ie_key", Value("ShugiinItvLive"));
        rooms.as_array().push_back(entry);
    }
    return rooms;
}

// ShugiinItvBaseIE._fetch_rooms. Deviations: Python caches the rooms
// in a class attribute (_INDEX_ROOMS) across calls; the stateless
// injected context refetches every time (same result, one more
// fetch). The euc-jp decoding is the fetcher's job here -- the
// injected fetcher returns UTF-8 text.
Value shugiin_fetch_rooms(ExtractContext& ctx) {
    auto webpage = ctx.webpage("https://www.shugiintv.go.jp/jp/index.php",
                               std::nullopt);
    if (!webpage) throw ExtractorError("Unable to download proceedings info");
    return shugiin_find_rooms(*webpage);
}

// Registered before ShugiinItvLiveIE: Python's ShugiinItvLiveIE
// overrides suitable() to exclude the room/VOD URLs, and
// InfoExtractor::suitable is not virtual in the C++ port, so
// registration order carries the exclusion (the Live pattern's $
// anchor already keeps query URLs out).
IE_CLASS(ShugiinItvLiveRoomIE, "ShugiinItvLiveRoom",
         R"RE(https?://(?:www\.)?shugiintv\.go\.jp/(?:jp|en)/index\.php\?room_id=(?P<id>room\d+))RE")
    auto [clean_url, smuggled] =
        unsmuggle_url(url, Value::object({}));
    std::string room_id;
    std::optional<std::string> title;
    const Value* g = smuggled ? jget(*smuggled, "g") : nullptr;
    if (g && g->truthy() && g->is_array() && g->as_array().size() >= 2) {
        room_id = g->as_array()[0].is_string() ? g->as_array()[0].as_string()
                                               : "";
        title = trav_str(&g->as_array()[1]);
    } else {
        room_id = match_id(clean_url).value_or("");
        Value rooms = shugiin_fetch_rooms(ctx);
        for (const auto& room : rooms.as_array()) {
            if (jstr(room, "id").value_or("") == room_id) {
                title = jstr(room, "title");
                break;
            }
        }
    }
    M3u8Opts o;
    o.ext = std::string("mp4");
    auto [formats, subtitles] = ctx.m3u8_formats_and_subtitles(
        "https://hlslive.shugiintv.go.jp/" + room_id + "/amlst:" + room_id +
            "/playlist.m3u8",
        room_id, o);
    Value info = Value::object({});
    info.set("id", Value(room_id));
    info.set("title", str_or_null(title));
    Value fmt_arr = Value::array({});
    for (auto& f : formats) fmt_arr.as_array().push_back(f);
    info.set("formats", fmt_arr);
    info.set("subtitles", subtitles);
    info.set("is_live", Value(true));
    return info;
IE_END

IE_CLASS(ShugiinItvVodIE, "ShugiinItvVod",
         R"RE(https?://(?:www\.)?shugiintv\.go\.jp/(?:jp|en)/index\.php\?ex=VL(?:\&[^=]+=[^&]*)*\&deli_id=(?P<id>\d+))RE")
    std::string video_id = match_id(url).value_or("");
    // encoding='euc-jp' in Python; the fetcher returns UTF-8 (above).
    auto webpage = ctx.webpage(
        "https://www.shugiintv.go.jp/jp/index.php?ex=VL&media_type=&deli_id=" +
            video_id,
        video_id);
    if (!webpage) throw ExtractorError("Unable to download webpage");
    std::string m3u8_url = rx_fatal(
        ctx, {R"RE(id="vtag_src_base_vod"\s*value="(http.+?\.m3u8)")RE"},
        *webpage, "m3u8 url");
    if (starts_with(m3u8_url, "http://"))
        m3u8_url = "https://" + m3u8_url.substr(7);
    M3u8Opts o;
    o.ext = std::string("mp4");
    auto [formats, subtitles] =
        ctx.m3u8_formats_and_subtitles(m3u8_url, video_id, o);

    auto title = html_rx_opt(
        ctx,
        {R"RE(<td\s+align="left">(.+)\s*\(\d+分\))RE",
         R"RE(<TD.+?<IMG\s*src=".+?/spacer\.gif".+?height="15">(.+?)<IMG)RE"},
        *webpage, "title");
    // Python passes the name 'title' here too (a copy-paste bug in
    // upstream); only the warning text would differ.
    auto release_date = parse_japanese_date(html_rx_opt(
        ctx, {R"RE(開会日</td>\s*<td.+?/td>\s*<TD>(.+?)</TD>)RE"}, *webpage,
        "title"));

    Value chapters = Value::array({});
    // Python's pattern has a (?!<img) lookahead, which std::regex
    // cannot express; it is dropped and img-led anchors are skipped
    // manually, which is equivalent here.
    for (const auto& g : findall_regex(
             R"RE((?i)<A\s+HREF="([^"]+?)"\s*class="play_vod">(.+)</[Aa]>)RE",
             *webpage)) {
        if (g.size() < 3) continue;
        if (starts_with(lower_ascii(g[2]), "<img")) continue;
        Value chapter = Value::object({});
        chapter.set("title",
                    Value(trim_ws(clean_html(g[2]).value_or(""))));
        // try_call(lambda: float(parse_qs(href)['time'][0].strip()))
        std::optional<double> start_time;
        QueryParams qs = parse_qs(g[1]);
        if (const auto* times = qs.get("time");
            times && !times->empty()) {
            try {
                std::string t = trim_ws((*times)[0]);
                size_t used = 0;
                double v = std::stod(t, &used);
                if (used == t.size()) start_time = v;
            } catch (...) {
            }
        }
        chapter.set("start_time",
                    start_time ? Value(*start_time) : Value());
        chapters.as_array().push_back(chapter);
    }
    // Python indexes [-1] into the findall results; a page without
    // the s14_24 row raises IndexError there. Here it is an
    // ExtractorError (deviation in exception type only).
    auto last_trs = findall_regex(
        R"RE((?s)<TR\s*class="s14_24">(.+?)</TR>)RE", *webpage);
    if (last_trs.empty())
        throw ExtractorError("Unable to extract last chapter row");
    const std::string& last_tr = last_trs.back()[1];
    if (!last_tr.empty() && !chapters.as_array().empty()) {
        auto tds = findall_regex(R"RE(<TD.+?</TD>)RE", last_tr);
        if (tds.empty())
            throw ExtractorError("Unable to extract last chapter cell");
        const std::string& last_td = tds.back()[0];
        if (!last_td.empty()) {
            Value& last = chapters.as_array().back();
            const Value* start = last.find("start_time");
            // Python adds to a possibly-None start_time and raises
            // TypeError; same deviation as above.
            if (!start || !start->is_number())
                throw ExtractorError("Unable to extract chapter start_time");
            last.set("end_time",
                     Value(start->as_number() +
                           static_cast<double>(parse_japanese_duration(
                               clean_html(last_td)))));
        }
    }

    Value info = Value::object({});
    info.set("id", Value(video_id));
    info.set("title", str_or_null(title));
    info.set("release_date", str_or_null(release_date));
    info.set("chapters", chapters);
    Value fmt_arr = Value::array({});
    for (auto& f : formats) fmt_arr.as_array().push_back(f);
    info.set("formats", fmt_arr);
    info.set("subtitles", subtitles);
    return info;
IE_END

IE_CLASS(ShugiinItvLiveIE, "ShugiinItvLive",
         R"RE(https?://(?:www\.)?shugiintv\.go\.jp/(?:jp|en)(?:/index\.php)?$)RE")
    if (ctx.screen)
        ctx.screen(
            "Downloading all running proceedings. To specify one "
            "proceeding, use direct link from the website");
    return playlist_result(shugiin_fetch_rooms(ctx), std::nullopt,
                           std::string("All proceedings for today"));
IE_END

IE_CLASS(SangiinInstructionIE, "SangiinInstruction",
         R"RE(https?://www\.webtv\.sangiin\.go\.jp/webtv/index\.php)RE")
    (void)url;
    (void)ctx;
    throw ExtractorError(
        "Copy the link from the button below the video description/player "
        "and use that link to download. If there is no button in the frame, "
        "get the URL of the frame showing the video.",
        true);
IE_END

IE_CLASS(SangiinIE, "Sangiin",
         R"RE(https?://www\.webtv\.sangiin\.go\.jp/webtv/detail\.php\?sid=(?P<id>\d+))RE")
    std::string video_id = match_id(url).value_or("");
    auto webpage = ctx.webpage(url, video_id);
    if (!webpage) throw ExtractorError("Unable to download webpage");

    auto date = html_rx_opt(
        ctx, {R"RE(<dt[^>]*>\s*開会日\s*</dt>\s*<dd[^>]*>\s*(.+?)\s*</dd>)RE"},
        *webpage, "date");
    auto upload_date = parse_japanese_date(date);
    // Python passes the name 'date' for the title search too.
    auto title = html_rx_opt(
        ctx, {R"RE(<dt[^>]*>\s*会議名\s*</dt>\s*<dd[^>]*>\s*(.+?)\s*</dd>)RE"},
        *webpage, "date");
    auto description = html_rx_opt(
        ctx, {R"RE(会議の経過\s*</h3>\s*<span[^>]*>(.+?)</span>)RE"}, *webpage,
        "description");
    bool is_live = html_rx_opt(
                       ctx,
                       {R"RE(<dt[^>]*>\s*公報掲載時刻\s*</dt>\s*<dd[^>]*>\s*(.+?)\s*</dd>)RE"},
                       *webpage, "is_live")
                       .has_value();
    std::string m3u8_url;
    {
        auto groups = findall_regex(
            R"RE(var\s+videopath\s*=\s*(["'])([^"']+)\1)RE", *webpage);
        if (groups.empty() || groups[0].size() < 3)
            throw RegexNotFoundError("Unable to extract m3u8 url");
        m3u8_url = groups[0][2];
    }
    M3u8Opts o;
    o.ext = std::string("mp4");
    auto [formats, subtitles] =
        ctx.m3u8_formats_and_subtitles(m3u8_url, video_id, o);

    Value info = Value::object({});
    info.set("id", Value(video_id));
    info.set("title", Value(join_nonempty({date, title}, " ")));
    info.set("description", str_or_null(description));
    info.set("upload_date", str_or_null(upload_date));
    Value fmt_arr = Value::array({});
    for (auto& f : formats) fmt_arr.as_array().push_back(f);
    info.set("formats", fmt_arr);
    info.set("subtitles", subtitles);
    info.set("is_live", Value(is_live));
    return info;
IE_END

// =====================================================================
// stacommu.py (on WrestleUniverseBaseIE from wrestleuniverse.py;
// only the parts Stacommu/TheaterComplexTown use are ported --
// WrestleUniverseVOD/PPV themselves are not in this group)
// =====================================================================
//
// Deviations (login/token machinery): the injected context carries
// no credentials, cookies or cache, so _perform_login,
// _refresh_token and the cookie-token lookup are not ported. The
// token is always absent -- which is also StacommuBaseIE's anonymous
// state in Python (its _TOKEN getter returns None instead of
// raising) -- so no Authorization header is sent, and the
// login-required branch of _get_formats always applies. The
// hardcoded Firebase _LOGIN_QUERY keys are secrets and are not
// transcribed; a placeholder stands in below (unused while login is
// unported). _DEVICE_ID comes from the device_id extractor arg when
// given, else a fixed placeholder UUID instead of Python's cached
// random uuid4.

struct WrestleSite {
    const char* netrc_machine;
    const char* api_host;
    const char* api_path;
    // _LOGIN_QUERY / _LOGIN_HEADERS (login unported, see above).
    const char* login_query_key;
    std::map<std::string, std::string> login_headers;
};

const WrestleSite kStacommuVodSite{
    "stacommu", "api.stacommu.jp", "videoEpisodes", "PLACEHOLDER",
    {{"Accept", "*/*"},
     {"Content-Type", "application/json"},
     {"X-Client-Version", "Chrome/JsCore/9.9.4/FirebaseCore-web"},
     {"Referer", "https://www.stacommu.jp/"},
     {"Origin", "https://www.stacommu.jp"}}};
const WrestleSite kStacommuLiveSite{
    "stacommu", "api.stacommu.jp", "events", "PLACEHOLDER",
    kStacommuVodSite.login_headers};
const WrestleSite kTheaterVodSite{
    "theatercomplextown", "api.theater-complex.town", "videoEpisodes",
    "PLACEHOLDER",
    {{"Accept", "*/*"},
     {"Content-Type", "application/json"},
     {"X-Client-Version", "Chrome/JsCore/9.23.0/FirebaseCore-web"},
     {"Referer", "https://www.theater-complex.town/"},
     {"Origin", "https://www.theater-complex.town"}}};
const WrestleSite kTheaterPpvSite{
    "theatercomplextown", "api.theater-complex.town", "events",
    "PLACEHOLDER", kTheaterVodSite.login_headers};

std::string wrestle_device_id(ExtractContext& ctx, const WrestleSite& site) {
    auto args = configuration_arg(ctx.params, "device_id",
                                  site.netrc_machine, std::vector<std::string>{""});
    if (!args.empty() && !args[0].empty()) return args[0];
    return "00000000-0000-4000-8000-000000000000";
}

// WrestleUniverseBaseIE._call_api. auth=True would add the Bearer
// token; there is never a token here (see above).
std::optional<Value> wrestle_call_api(ExtractContext& ctx,
                                      const WrestleSite& site,
                                      const std::string& video_id,
                                      const std::string& param = "",
                                      const std::string& msg = "API",
                                      bool auth = true,
                                      const std::optional<Value>& data =
                                          std::nullopt,
                                      const std::map<std::string, std::string>&
                                          query = {},
                                      bool fatal = true) {
    (void)auth;
    std::map<std::string, std::string> headers{{"CA-CID", ""}};
    std::optional<std::string> body;
    if (data) {
        headers["Content-Type"] = "application/json;charset=utf-8";
        body = data->dump();
    }
    return download_json(ctx.fetch,
                         "https://" + std::string(site.api_host) + "/v1/" +
                             site.api_path + "/" + video_id + param,
                         video_id, "Failed to download " + msg + " JSON",
                         fatal, body, headers, query, nullptr, ctx.warn);
}

// RSA-2048 + PKCS1_OAEP(SHA1) decryptor, mirroring
// _call_encrypted_api's pycryptodomex use via OpenSSL (linked
// publicly by the core library; group16/17 use it the same way).
// Python raises 'pycryptodomex not found' when the dependency is
// missing; OpenSSL is always linked here, so that branch is gone.
struct RsaDecryptor {
    std::shared_ptr<EVP_PKEY> pkey;
    std::string token;  // base64(public key PEM), as Python sends it

    std::optional<std::string> decrypt(
        const std::optional<std::string>& data) const {
        if (!data || data->empty()) return std::nullopt;
        std::string cipher_bytes;
        try {
            cipher_bytes = base64_decode_str(*data);
        } catch (const std::exception& e) {
            throw ExtractorError(std::string("Could not decrypt data: ") +
                                 e.what());
        }
        std::unique_ptr<EVP_PKEY_CTX, decltype(&EVP_PKEY_CTX_free)> pctx(
            EVP_PKEY_CTX_new(pkey.get(), nullptr), &EVP_PKEY_CTX_free);
        size_t out_len = 0;
        bool ok = pctx && EVP_PKEY_decrypt_init(pctx.get()) > 0 &&
                  EVP_PKEY_CTX_set_rsa_padding(
                      pctx.get(), RSA_PKCS1_OAEP_PADDING) > 0 &&
                  EVP_PKEY_CTX_set_rsa_oaep_md(pctx.get(), EVP_sha1()) > 0 &&
                  EVP_PKEY_CTX_set_rsa_mgf1_md(pctx.get(), EVP_sha1()) > 0 &&
                  EVP_PKEY_decrypt(
                      pctx.get(), nullptr, &out_len,
                      reinterpret_cast<const unsigned char*>(
                          cipher_bytes.data()),
                      cipher_bytes.size()) > 0;
        std::string plain;
        if (ok) {
            plain.resize(out_len);
            ok = EVP_PKEY_decrypt(
                     pctx.get(),
                     reinterpret_cast<unsigned char*>(plain.data()),
                     &out_len,
                     reinterpret_cast<const unsigned char*>(
                         cipher_bytes.data()),
                     cipher_bytes.size()) > 0;
            plain.resize(out_len);
        }
        if (!ok)
            throw ExtractorError(
                "Could not decrypt data: RSA OAEP decryption failed");
        return plain;
    }
};

RsaDecryptor make_rsa_decryptor() {
    std::unique_ptr<EVP_PKEY_CTX, decltype(&EVP_PKEY_CTX_free)> kctx(
        EVP_PKEY_CTX_new_id(EVP_PKEY_RSA, nullptr), &EVP_PKEY_CTX_free);
    EVP_PKEY* raw = nullptr;
    if (!kctx || EVP_PKEY_keygen_init(kctx.get()) <= 0 ||
        EVP_PKEY_CTX_set_rsa_keygen_bits(kctx.get(), 2048) <= 0 ||
        EVP_PKEY_keygen(kctx.get(), &raw) <= 0 || !raw)
        throw ExtractorError("Could not generate RSA key");
    RsaDecryptor out;
    out.pkey = std::shared_ptr<EVP_PKEY>(raw, &EVP_PKEY_free);
    std::unique_ptr<BIO, decltype(&BIO_free)> bio(BIO_new(BIO_s_mem()),
                                                  &BIO_free);
    if (!bio || PEM_write_bio_PUBKEY(bio.get(), raw) != 1)
        throw ExtractorError("Could not export RSA public key");
    char* pem = nullptr;
    long pem_len = BIO_get_mem_data(bio.get(), &pem);
    out.token = base64_encode_bytes(
        Bytes(pem, pem + pem_len));
    return out;
}

// WrestleUniverseBaseIE._call_encrypted_api.
std::pair<Value, RsaDecryptor> wrestle_call_encrypted_api(
    ExtractContext& ctx, const WrestleSite& site,
    const std::string& video_id, const std::string& param = "",
    const std::string& msg = "API",
    const Value& data = Value::object({})) {
    RsaDecryptor decryptor = make_rsa_decryptor();
    Value body = Value::object({});
    body.set("deviceId", Value(wrestle_device_id(ctx, site)));
    body.set("token", Value(decryptor.token));
    if (data.is_object())
        for (const auto& [k, v] : data.as_object()) body.set(k, v);
    auto api_json = wrestle_call_api(ctx, site, video_id, param, msg, true,
                                     body);
    if (!api_json) throw ExtractorError("Failed to download " + msg + " JSON");
    return {*api_json, decryptor};
}

// WrestleUniverseBaseIE._download_metadata.
Value wrestle_download_metadata(ExtractContext& ctx, const WrestleSite& site,
                                const std::string& url,
                                const std::string& video_id,
                                const std::string& lang) {
    auto metadata = wrestle_call_api(ctx, site, video_id, "", "metadata",
                                     false, std::nullopt,
                                     {{"al", lang.empty() ? "ja" : lang}},
                                     false);
    if (metadata && metadata->truthy()) return *metadata;
    auto webpage = ctx.webpage(url, video_id);
    if (!webpage) throw ExtractorError("Unable to download webpage");
    // _search_nextjs_data(webpage, video_id, fatal=False), then
    // props.pageProps.dehydratedState.queries.0.state.data
    Value nextjs = search_nextjs_data(*webpage, video_id, false,
                                      Value(), ctx.warn);
    const Value* props = jget(nextjs, "props");
    const Value* page_props = props ? jget(*props, "pageProps") : nullptr;
    const Value* dehydrated =
        page_props ? jget(*page_props, "dehydratedState") : nullptr;
    const Value* queries = dehydrated ? jget(*dehydrated, "queries") : nullptr;
    if (queries && queries->is_array() && !queries->as_array().empty()) {
        const Value* state = jget(queries->as_array()[0], "state");
        const Value* data = state ? jget(*state, "data") : nullptr;
        if (data && data->is_object()) return *data;
    }
    return Value::object({});
}

bool wrestle_can_watch(const Value& data) {
    const Value* v = jget(data, "canWatch");
    return v && v->truthy();
}

bool param_truthy(ExtractContext& ctx, const std::string& key) {
    const Value* v = ctx.params.find(key);
    return v && v->truthy();
}

// StacommuBaseIE._get_formats over WrestleUniverseBaseIE._get_formats.
// hls_url is traverse_obj(data, path, get_all=False) already applied
// by the caller (first url_or_none along the path).
std::vector<Value> stacommu_get_formats(ExtractContext& ctx,
                                        const Value& data,
                                        const std::optional<std::string>&
                                            hls_url,
                                        const std::string& video_id) {
    if (!hls_url && !wrestle_can_watch(data)) {
        // raise_login_required(method='password'); the login hint
        // suffix Python appends is not reproduced (group29/33 do
        // the same).
        throw ExtractorError(
            "This video is only available for registered users", true);
    }
    if (!hls_url) {
        // raise_no_formats: the expected=True variant downgrades to
        // a warning under ignore_no_formats_error / wait_for_video
        // and _get_formats then returns [].
        if (!wrestle_can_watch(data)) {
            if (param_truthy(ctx, "ignore_no_formats_error") ||
                param_truthy(ctx, "wait_for_video")) {
                if (ctx.warn)
                    ctx.warn(
                        "This account does not have access to the "
                        "requested content");
                return {};
            }
            throw ExtractorError(
                "This account does not have access to the requested "
                "content",
                true);
        }
        throw ExtractorError("No supported formats found");
    }
    M3u8Opts o;
    o.ext = std::string("mp4");
    o.m3u8_id = std::string("hls");
    o.live = true;
    return ctx.m3u8_formats(*hls_url, video_id, o);
}

// StacommuBaseIE._extract_hls_key.
Value stacommu_extract_hls_key(const Value& data, const std::string& path,
                               const RsaDecryptor& decryptor) {
    const Value* encryption_data = jget(data, path);
    if (encryption_data) {
        auto encrypt_type = trav_int_strict(jget(*encryption_data,
                                                  "encryptType"));
        if (encrypt_type && *encrypt_type == 0) return Value();
    }
    Value out = Value::object({});
    out.set("key", str_or_null(decryptor.decrypt(
                       encryption_data
                           ? trav_str(jget(*encryption_data, "key"))
                           : std::nullopt)));
    out.set("iv", str_or_null(decryptor.decrypt(
                      encryption_data
                          ? trav_str(jget(*encryption_data, "iv"))
                          : std::nullopt)));
    return out;
}

Value formats_array(std::vector<Value>& formats) {
    Value arr = Value::array({});
    for (auto& f : formats) arr.as_array().push_back(f);
    return arr;
}

// StacommuBaseIE._extract_vod.
Value stacommu_extract_vod(ExtractContext& ctx, const WrestleSite& site,
                           const std::string& url,
                           const std::string& video_id) {
    Value video_info = wrestle_download_metadata(ctx, site, url, video_id,
                                                 "ja");
    Value method = Value::object({});
    method.set("method", Value(1));
    auto [hls_info, decryptor] = wrestle_call_encrypted_api(
        ctx, site, video_id, ":watch", "stream information", method);

    const Value* protocol_hls = jget(hls_info, "protocolHls");
    auto hls_url = protocol_hls ? trav_url(jget(*protocol_hls, "url"))
                                : std::nullopt;
    auto formats = stacommu_get_formats(ctx, hls_info, hls_url, video_id);

    Value info = Value::object({});
    info.set("id", Value(video_id));
    info.set("formats", formats_array(formats));
    info.set("hls_aes",
             stacommu_extract_hls_key(hls_info, "protocolHls", decryptor));
    set_if_str(info, "title", trav_str(jget(video_info, "displayName")));
    set_if_str(info, "description", trav_str(jget(video_info, "description")));
    set_if_ll(info, "timestamp",
              trav_int_or_none(jget(video_info, "watchStartTime")));
    set_if_str(info, "thumbnail", trav_url(jget(video_info, "keyVisualUrl")));
    Value cast = Value::array({});
    if (const Value* casts = jget(video_info, "casts");
        casts && casts->is_array()) {
        for (const auto& member : casts->as_array())
            if (auto name = trav_str(jget(member, "displayName")))
                cast.as_array().push_back(Value(*name));
    }
    if (!cast.as_array().empty()) info.set("cast", cast);
    set_if_ll(info, "duration", trav_int_strict(jget(video_info, "duration")));
    return info;
}

// StacommuBaseIE._extract_ppv.
Value stacommu_extract_ppv(ExtractContext& ctx, const WrestleSite& site,
                           const std::string& video_id) {
    auto video_info_opt = wrestle_call_api(ctx, site, video_id, "",
                                           "video information", false,
                                           std::nullopt, {{"al", "ja"}});
    Value video_info = video_info_opt ? *video_info_opt : Value::object({});
    Value method = Value::object({});
    method.set("method", Value(1));
    auto [hls_info, decryptor] = wrestle_call_encrypted_api(
        ctx, site, video_id, ":watchArchive", "stream information", method);

    // traverse_obj(hls_info, ('hls', 'urls', ..., {url_or_none}),
    // get_all=False): the first usable URL only.
    std::optional<std::string> hls_url;
    const Value* hls = jget(hls_info, "hls");
    const Value* urls = hls ? jget(*hls, "urls") : nullptr;
    if (urls && urls->is_array()) {
        for (const auto& u : urls->as_array()) {
            hls_url = trav_url(&u);
            if (hls_url) break;
        }
    }
    auto formats = stacommu_get_formats(ctx, hls_info, hls_url, video_id);
    for (auto& f : formats) {
        if (const Value* tbr = f.find("tbr"); tbr && tbr->truthy()) {
            double t = tbr->is_number() ? tbr->as_number() : 0;
            f.set("tbr", Value(static_cast<double>(
                             static_cast<long long>(t / 2.5))));
        }
        std::string fmt_url = jstr(f, "url").value_or("");
        std::string format_id = url_basename(fmt_url);
        format_id = format_id.substr(0, format_id.find('.'));
        f.set("format_id", Value(format_id));
        std::string manifest_base =
            url_basename(jstr(f, "manifest_url").value_or(""));
        manifest_base = manifest_base.substr(0, manifest_base.find('.'));
        if (!starts_with(format_id, manifest_base))
            f.set("preference", Value(-10));
    }

    Value info = Value::object({});
    info.set("id", Value(video_id));
    info.set("formats", formats_array(formats));
    info.set("hls_aes",
             stacommu_extract_hls_key(hls_info, "hls", decryptor));
    set_if_str(info, "title", trav_str(jget(video_info, "displayName")));
    set_if_ll(info, "timestamp",
              trav_int_or_none(jget(video_info, "startTime")));
    set_if_str(info, "thumbnail", trav_url(jget(video_info, "keyVisualUrl")));
    set_if_ll(info, "duration",
              trav_int_or_none(jget(video_info, "duration")));
    return info;
}

IE_CLASS(StacommuVODIE, "StacommuVOD",
         R"RE(https?://www\.stacommu\.jp/(?:en/)?videos/episodes/(?P<id>[\da-zA-Z]+))RE")
    return stacommu_extract_vod(ctx, kStacommuVodSite, url,
                                match_id(url).value_or(""));
IE_END

IE_CLASS(StacommuLiveIE, "StacommuLive",
         R"RE(https?://www\.stacommu\.jp/(?:en/)?live/(?P<id>[\da-zA-Z]+))RE")
    return stacommu_extract_ppv(ctx, kStacommuLiveSite,
                                match_id(url).value_or(""));
IE_END

IE_CLASS(TheaterComplexTownVODIE, "TheaterComplexTownVOD",
         R"RE(https?://(?:www\.)?theater-complex\.town/(?:(?:en|ja)/)?videos/episodes/(?P<id>\w+))RE")
    return stacommu_extract_vod(ctx, kTheaterVodSite, url,
                                match_id(url).value_or(""));
IE_END

IE_CLASS(TheaterComplexTownPPVIE, "TheaterComplexTownPPV",
         R"RE(https?://(?:www\.)?theater-complex\.town/(?:(?:en|ja)/)?(?:ppv|live)/(?P<id>\w+))RE")
    return stacommu_extract_ppv(ctx, kTheaterPpvSite,
                                match_id(url).value_or(""));
IE_END

// =====================================================================
// taptap.py
// =====================================================================
//
// Deviation: _X_UA embeds a fresh uuid4 per API call in Python; a
// fixed placeholder UUID is sent here (the value is not observable
// in the result).

struct TapTapSite {
    const char* x_ua;
    const char* video_api;
    const char* info_api;
    const char* info_query_key;
    const char* data_path;  // nullptr: the data dict itself
};

const char* kTapTapXUa =
    "V=1&PN=WebApp&LANG=zh_CN&VN_CODE=102&LOC=CN&PLT=PC&DS=Android&UID="
    "00000000-0000-4000-8000-000000000000&OS=Windows&OSV=10&DT=PC";
const char* kTapTapIntlXUa =
    "V=1&PN=WebAppIntl2&LANG=zh_TW&VN_CODE=115&VN=0.1.0&LOC=CN&PLT=PC&DS="
    "Android&UID=00000000-0000-4000-8000-000000000000&CURR=&DT=PC&OS="
    "Windows&OSV=NT%208.0.0";

// TapTapBaseIE._get_api: _download_json(...)['data']. A missing
// 'data' key raises KeyError in Python; ExtractorError here.
Value taptap_get_api(ExtractContext& ctx, const TapTapSite& site,
                     const std::string& api_url, const std::string& video_id,
                     std::map<std::string, std::string> query) {
    query["X-UA"] = site.x_ua;
    auto json = ctx.json(api_url, video_id, true, std::nullopt, query);
    if (!json) throw ExtractorError("Unable to download API JSON");
    const Value* data = jget(*json, "data");
    if (!data) throw ExtractorError("Unable to extract data");
    return *data;
}

// TapTapBaseIE._extract_video. video_id is the traversed ID value
// (int or string in the API response).
Value taptap_extract_video(ExtractContext& ctx, const TapTapSite& site,
                           const Value& video_id_value) {
    std::string video_id = str_or_none(video_id_value).value_or("");
    Value video_data_all = taptap_get_api(ctx, site, site.video_api, video_id,
                                          {{"video_ids", video_id}});
    const Value* list = jget(video_data_all, "list");
    if (!list || !list->is_array() || list->as_array().empty())
        throw ExtractorError("Unable to extract video list");
    const Value& video_data = list->as_array()[0];

    // traverse_obj(video_data, ('play_url', ('url_h265', 'url'),
    // {url_or_none}, any)): first usable of url_h265 / url.
    std::optional<std::string> video_url;
    if (const Value* play_url = jget(video_data, "play_url")) {
        video_url = trav_url(jget(*play_url, "url_h265"));
        if (!video_url) video_url = trav_url(jget(*play_url, "url"));
    }
    std::vector<Value> formats;
    if (video_url) {
        M3u8Opts o;
        o.fatal = false;
        formats = ctx.m3u8_formats(*video_url, video_id, o);
    }
    for (auto& fmt : formats) {
        std::string vcodec = jstr(fmt, "vcodec").value_or("");
        bool hevc = vcodec.size() > 3 &&
                    (starts_with(vcodec, "hev") ||
                     starts_with(vcodec, "hvc") ||
                     starts_with(vcodec, "hvt")) &&
                    std::isdigit(static_cast<unsigned char>(vcodec[3]));
        if (hevc) {
            fmt.set("format_id",
                    Value(join_nonempty(
                        {jstr(fmt, "format_id"), std::string("h265")}, "_")));
        }
    }

    Value info = Value::object({});
    info.set("id", Value(video_id));
    info.set("formats", formats_array(formats));
    const Value* info_obj = jget(video_data, "info");
    set_if_ll(info, "duration",
              info_obj ? trav_int_or_none(jget(*info_obj, "duration"))
                       : std::nullopt);
    std::optional<std::string> thumbnail;
    if (const Value* thumb = jget(video_data, "thumbnail")) {
        thumbnail = trav_url(jget(*thumb, "original_url"));
        if (!thumbnail) thumbnail = trav_url(jget(*thumb, "url"));
    }
    set_if_str(info, "thumbnail", thumbnail);
    return info;
}

// The ID_PATH traversals, spelled out per extractor. Python feeds
// the list through set(); the port dedupes preserving first-seen
// order (deviation: Python's set iteration order is arbitrary).
std::vector<Value> dedupe_ids(const std::vector<Value>& ids) {
    std::vector<Value> out;
    std::set<std::string> seen;
    for (const auto& id : ids) {
        if (!id.truthy() && !id.is_number()) continue;
        std::string key = id.dump();
        if (seen.insert(key).second) out.push_back(id);
    }
    return out;
}
void collect_video_ids(const Value* list, std::vector<Value>& out) {
    if (!list || !list->is_array()) return;
    for (const auto& item : list->as_array())
        if (const Value* id = jget(item, "video_id")) out.push_back(*id);
}
void collect_pin_video_id(const Value& holder, std::vector<Value>& out) {
    const Value* pin = jget(holder, "pin_video");
    if (pin)
        if (const Value* id = jget(*pin, "video_id")) out.push_back(*id);
}

// TapTapBaseIE._real_extract, with the per-extractor _ID_PATH /
// _META_PATH traversals supplied by the caller.
Value taptap_real_extract(ExtractContext& ctx, const TapTapSite& site,
                          const std::string& video_id,
                          const std::vector<Value>& ids,
                          const Value& metainfo) {
    Value entries = Value::array({});
    for (const auto& id : dedupe_ids(ids)) {
        Value entry = metainfo.deep_copy();
        Value video = taptap_extract_video(ctx, site, id);
        for (const auto& [k, v] : video.as_object()) entry.set(k, v);
        entries.as_array().push_back(entry);
    }
    // playlist_result(entries, **metainfo, id=video_id)
    return playlist_result(entries, video_id, std::nullopt, std::nullopt,
                           false, metainfo);
}

// ('author'/'user', 'name' {str}, 'id' {int} {str_or_none}) style
// uploader fields shared by Moment/PostIntl.
void set_uploader(Value& meta, const Value* user) {
    if (!user) return;
    set_if_str(meta, "uploader", trav_str(jget(*user, "name")));
    if (auto uid = trav_int_strict(jget(*user, "id")))
        meta.set("uploader_id", Value(std::to_string(*uid)));
}

IE_CLASS(TapTapMomentIE, "TapTapMoment",
         R"RE(https?://www\.taptap\.cn/moment/(?P<id>\d+))RE")
    static const TapTapSite kSite{
        kTapTapXUa,
        "https://www.taptap.cn/webapiv2/video-resource/v1/multi-get",
        "https://www.taptap.cn/webapiv2/moment/v3/detail", "id", nullptr};
    std::string video_id = match_id(url).value_or("");
    Value data = taptap_get_api(ctx, kSite, kSite.info_api, video_id,
                                {{kSite.info_query_key, video_id}});
    const Value* moment = jget(data, "moment");
    Value empty = Value::object({});
    const Value& m = moment ? *moment : empty;

    Value meta = Value::object({});
    set_if_ll(meta, "timestamp", trav_int_or_none(jget(m, "created_time")));
    set_if_ll(meta, "modified_timestamp",
              trav_int_or_none(jget(m, "edited_time")));
    const Value* author = jget(m, "author");
    set_uploader(meta, author ? jget(*author, "user") : nullptr);
    const Value* topic = jget(m, "topic");
    if (topic) {
        set_if_str(meta, "title", trav_str(jget(*topic, "title")));
        set_if_str(meta, "description", trav_str(jget(*topic, "summary")));
    }
    // ('moment', 'topic', (('videos', ...), 'pin_video'), 'video_id')
    std::vector<Value> ids;
    if (topic) {
        collect_video_ids(jget(*topic, "videos"), ids);
        collect_pin_video_id(*topic, ids);
    }
    return taptap_real_extract(ctx, kSite, video_id, ids, meta);
IE_END

// Shared by TapTapApp / TapTapAppIntl: _ID_PATH
// (('app_videos', 'videos'), ..., 'video_id') and _META_PATH
// {title, description: ('description', 'text', {str}, {clean_html})}.
Value taptap_app_extract(ExtractContext& ctx, const TapTapSite& site,
                         const std::string& video_id) {
    Value data = taptap_get_api(ctx, site, site.info_api, video_id,
                                {{site.info_query_key, video_id}});
    Value empty = Value::object({});
    const Value* sub = site.data_path ? jget(data, site.data_path) : &data;
    const Value& app = sub ? *sub : empty;

    Value meta = Value::object({});
    set_if_str(meta, "title", trav_str(jget(app, "title")));
    const Value* description = jget(app, "description");
    if (description) {
        if (auto text = trav_str(jget(*description, "text")))
            set_if_str(meta, "description", clean_html(text));
    }
    std::vector<Value> ids;
    collect_video_ids(jget(app, "app_videos"), ids);
    collect_video_ids(jget(app, "videos"), ids);
    return taptap_real_extract(ctx, site, video_id, ids, meta);
}

IE_CLASS(TapTapAppIE, "TapTapApp",
         R"RE(https?://www\.taptap\.cn/app/(?P<id>\d+))RE")
    static const TapTapSite kSite{
        kTapTapXUa,
        "https://www.taptap.cn/webapiv2/video-resource/v1/multi-get",
        "https://www.taptap.cn/webapiv2/app/v4/detail", "id", nullptr};
    return taptap_app_extract(ctx, kSite, match_id(url).value_or(""));
IE_END

IE_CLASS(TapTapAppIntlIE, "TapTapAppIntl",
         R"RE(https?://www\.taptap\.io/app/(?P<id>\d+))RE")
    static const TapTapSite kSite{
        kTapTapIntlXUa,
        "https://www.taptap.io/webapiv2/video-resource/v1/multi-get",
        "https://www.taptap.io/webapiv2/i/app/v5/detail", "id", "app"};
    return taptap_app_extract(ctx, kSite, match_id(url).value_or(""));
IE_END

IE_CLASS(TapTapPostIntlIE, "TapTapPostIntl",
         R"RE(https?://www\.taptap\.io/post/(?P<id>\d+))RE")
    static const TapTapSite kSite{
        kTapTapIntlXUa,
        "https://www.taptap.io/webapiv2/video-resource/v1/multi-get",
        "https://www.taptap.io/webapiv2/creation/post/v1/detail", "id_str",
        "post"};
    std::string video_id = match_id(url).value_or("");
    Value data = taptap_get_api(ctx, kSite, kSite.info_api, video_id,
                                {{kSite.info_query_key, video_id}});
    const Value* post = jget(data, "post");
    Value empty = Value::object({});
    const Value& p = post ? *post : empty;

    Value meta = Value::object({});
    set_if_ll(meta, "timestamp", trav_int_or_none(jget(p, "published_time")));
    set_if_ll(meta, "modified_timestamp",
              trav_int_or_none(jget(p, "edited_time")));
    set_uploader(meta, jget(p, "user"));
    set_if_str(meta, "title", trav_str(jget(p, "title")));
    const Value* list_fields = jget(p, "list_fields");
    if (list_fields)
        set_if_str(meta, "description",
                   trav_str(jget(*list_fields, "summary")));
    // ((('videos', ...), 'pin_video'), 'video_id')
    std::vector<Value> ids;
    collect_video_ids(jget(p, "videos"), ids);
    collect_pin_video_id(p, ids);
    return taptap_real_extract(ctx, kSite, video_id, ids, meta);
IE_END

}  // namespace

void register_final51_extractors(
    std::vector<std::shared_ptr<InfoExtractor>>& out) {
    // Room/VOD before Live (suitable() exclusion, see above).
    out.push_back(std::make_shared<ShugiinItvLiveRoomIE>());
    out.push_back(std::make_shared<ShugiinItvVodIE>());
    out.push_back(std::make_shared<ShugiinItvLiveIE>());
    out.push_back(std::make_shared<SangiinInstructionIE>());
    out.push_back(std::make_shared<SangiinIE>());
    out.push_back(std::make_shared<StacommuVODIE>());
    out.push_back(std::make_shared<StacommuLiveIE>());
    out.push_back(std::make_shared<TheaterComplexTownVODIE>());
    out.push_back(std::make_shared<TheaterComplexTownPPVIE>());
    out.push_back(std::make_shared<TapTapMomentIE>());
    out.push_back(std::make_shared<TapTapAppIE>());
    out.push_back(std::make_shared<TapTapAppIntlIE>());
    out.push_back(std::make_shared<TapTapPostIntlIE>());
}

}  // namespace ytdlp
