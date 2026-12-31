// Site extractors, group 53: afreecatv.py / vrt.py / mixcloud.py /
// ted.py. See extractors_final53.hpp for the list and the secret /
// login policy.
#include "extractors_final53.hpp"

#include <algorithm>
#include <cctype>
#include <ctime>
#include <map>
#include <optional>
#include <regex>
#include <string>
#include <utility>
#include <vector>

#include "cookies.hpp"  // base64_decode_bytes
#include "extractor_common.hpp"
#include "extractor_manifests.hpp"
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
// traverse_obj(..., {str}) leaf.
std::optional<std::string> trav_str(const Value& v, const std::string& key) {
    const Value* f = jget(v, key);
    if (f && f->is_string()) return f->as_string();
    return std::nullopt;
}
// Python dict.get(key) as a string, numbers stringified (str_or_none).
std::optional<std::string> jstr_or_num(const Value& v, const std::string& key) {
    const Value* f = jget(v, key);
    if (!f || f->is_null()) return std::nullopt;
    return str_or_none(*f);
}
std::optional<long long> trav_int(const Value& v, const std::string& key,
                                  double scale = 1) {
    const Value* f = jget(v, key);
    if (!f) return std::nullopt;
    return int_or_none(*f, scale);
}
bool truthy_field(const Value& v, const std::string& key) {
    const Value* f = jget(v, key);
    return f && f->truthy();
}
// traverse_obj dict semantics: a None leaf drops the key entirely.
void set_if_str(Value& out, const std::string& key,
                const std::optional<std::string>& v) {
    if (v) out.set(key, Value(*v));
}
void set_if_ll(Value& out, const std::string& key,
               const std::optional<long long>& v) {
    if (v) out.set(key, Value(static_cast<double>(*v)));
}
void set_if_num(Value& out, const std::string& key,
                const std::optional<double>& v) {
    if (v) out.set(key, Value(*v));
}
bool starts_with(const std::string& s, const std::string& prefix) {
    return s.rfind(prefix, 0) == 0;
}
bool contains(const std::string& s, const std::string& sub) {
    return s.find(sub) != std::string::npos;
}
std::string to_upper(std::string s) {
    for (char& c : s) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return s;
}
std::string to_lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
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
// Python urlencode_postdata({...}) as a request body string.
std::string postdata(
    const std::vector<std::pair<std::string, std::string>>& params) {
    std::vector<std::pair<std::string, std::vector<std::string>>> wrapped;
    for (const auto& [k, v] : params) wrapped.push_back({k, {v}});
    auto bytes = urlencode_postdata(wrapped);
    return std::string(bytes.begin(), bytes.end());
}
std::optional<std::string> param_str(ExtractContext& ctx, const std::string& key) {
    if (!ctx.params.is_object()) return std::nullopt;
    const Value* v = ctx.params.find(key);
    if (v && v->is_string() && !v->as_string().empty()) return v->as_string();
    return std::nullopt;
}
bool param_bool(ExtractContext& ctx, const std::string& key) {
    if (!ctx.params.is_object()) return false;
    const Value* v = ctx.params.find(key);
    return v && v->truthy();
}

// Python: _login_hint. netrc is the extractor's _NETRC_MACHINE.
std::string login_hint(const std::string& method, const std::string& netrc) {
    std::string password_hint =
        "--username and --password, --netrc-cmd, or --netrc (" + netrc +
        ") to provide account credentials";
    std::string cookies_hint =
        "See  https://github.com/yt-dlp/yt-dlp/wiki/FAQ#how-do-i-pass-cookies-to-yt-dlp  "
        "for how to manually pass cookies";
    if (method == "password") return "Use " + password_hint;
    if (method == "cookies")
        return "Use --cookies-from-browser or --cookies for the authentication. " +
               cookies_hint;
    // 'any' (supports_login with cookies also possible)
    return "Use --cookies, --cookies-from-browser, " + password_hint + ". " +
           cookies_hint;
}
// Python: raise_login_required. Returns (after warning) only when
// metadata_available and ignore_no_formats_error / wait_for_video.
void raise_login_required(ExtractContext& ctx, const std::string& msg,
                          const std::string& method, const std::string& netrc,
                          bool metadata_available = false) {
    if (metadata_available &&
        (param_bool(ctx, "ignore_no_formats_error") ||
         param_bool(ctx, "wait_for_video"))) {
        if (ctx.warn) ctx.warn(msg);
        return;
    }
    throw ExtractorError(msg + ". " + login_hint(method, netrc), true);
}
// Python: raise_no_formats / report_drm. Returns (after warning) only
// when expected and ignore_no_formats_error / wait_for_video.
void raise_no_formats(ExtractContext& ctx, const std::string& msg, bool expected,
                      const std::optional<std::string>& video_id = std::nullopt) {
    if (expected && (param_bool(ctx, "ignore_no_formats_error") ||
                     param_bool(ctx, "wait_for_video"))) {
        if (ctx.warn) ctx.warn(msg);
        return;
    }
    // Python prefixes the video id in the formatted message.
    std::string full = video_id ? *video_id + ": " + msg : msg;
    throw ExtractorError(full, expected, "", video_id);
}

#define IE_CLASS(name, key, valid)                                    \
    class name : public InfoExtractor {                              \
    public:                                                          \
        std::string ie_key() const override { return key; }         \
        std::string valid_url() const override { return valid; }    \
        Value real_extract(const std::string& url, ExtractContext& ctx) override {

#define IE_END } };

// =====================================================================
// afreecatv.py
// =====================================================================
// Deviation: AfreecaTVBaseIE._perform_login (netrc username/password
// login) is not ported; there is no login/cookie machinery in the
// core, so extraction is anonymous and login-gated content raises
// raise_login_required exactly like Python without credentials.

// AfreecaTVBaseIE._call_api. (Python also passes
// extensions={'legacy_ssl': True}; the injected fetcher has no such
// knob, so it is dropped.)
Value afreeca_call_api(ExtractContext& ctx, const std::string& endpoint,
                       const std::string& display_id,
                       const std::optional<std::string>& data = std::nullopt,
                       const std::map<std::string, std::string>& headers = {},
                       const std::map<std::string, std::string>& query = {}) {
    auto resp = download_json(ctx.fetch, "https://api.m.sooplive.com/" + endpoint,
                              display_id, "Unable to download API JSON", true,
                              data, headers, query, nullptr, ctx.warn);
    if (!resp) throw ExtractorError("Unable to download API JSON");
    return *resp;
}

// AfreecaTVBaseIE._fixup_thumb.
std::optional<Value> afreeca_fixup_thumb(const std::optional<std::string>& thumb) {
    if (!thumb || !url_or_none(*thumb)) return std::nullopt;
    return Value::array(
        {Value::object({{"url", Value(*thumb)}, {"ext", Value("jpg")}} )});
}

IE_CLASS(AfreecaTVIE, "AfreecaTV",
         R"RE(https?://vod\.sooplive\.com/(?:PLAYER/STATION|player)/(?P<id>\d+)/?(?:$|[?#&]))RE")
    std::string video_id = match_id(url).value_or("");
    Value resp = afreeca_call_api(
        ctx, "station/video/a/view", video_id,
        postdata({{"nTitleNo", video_id}, {"nApiLevel", "10"}}),
        {{"Referer", url}});
    const Value* data_ptr = jget(resp, "data");
    if (!data_ptr || !data_ptr->is_object())
        throw ExtractorError("Unable to extract data");
    Value data = *data_ptr;

    double initial_refresh_time = 0;
    std::optional<std::string> strm_id;
    // For subscriber-only VODs, private_auth.php gives CloudFront cookies.
    auto needs_private_auth = trav_str(data, "sub_upload_type");
    if (needs_private_auth) {
        strm_id = trav_str(data, "bj_id");
        if (!strm_id) throw ExtractorError("Unable to extract stream ID");
    }

    auto error_code = trav_int(data, "code");
    if (error_code && *error_code == -6221)
        throw ExtractorError("The VOD does not exist", true);
    if (error_code && *error_code == -6205)
        throw ExtractorError("This VOD is private", true);

    Value common_info = Value::object({});
    set_if_str(common_info, "title", trav_str(data, "title"));
    set_if_str(common_info, "uploader", trav_str(data, "writer_nick"));
    set_if_str(common_info, "uploader_id", trav_str(data, "bj_id"));
    set_if_ll(common_info, "duration",
              trav_int(data, "total_file_duration", 1000));
    if (auto thumbs = afreeca_fixup_thumb(trav_str(data, "thumb")))
        common_info.set("thumbnails", *thumbs);

    Value entries = Value::array({});
    const Value* files = jget(data, "files");
    int file_num = 0;
    if (files && files->is_array()) {
        for (const Value& file_element : files->as_array()) {
            // Python: traverse_obj(data, ('files', lambda _, v:
            // url_or_none(v['file']))) — a missing 'file' key raises
            // KeyError there; here such elements are skipped.
            auto file_url = trav_str(file_element, "file");
            if (!file_url || !url_or_none(*file_url)) continue;
            ++file_num;
            Value formats = Value::array({});
            auto ext = determine_ext(*file_url);
            if (ext && *ext == "m3u8") {
                if (needs_private_auth) {
                    // _cloudfront_auth_request
                    request_webpage(
                        ctx.fetch, "https://live.sooplive.com/api/private_auth.php",
                        video_id, "Failed to get CloudFront cookies", true,
                        postdata({{"type", "vod"},
                                  {"strm_id", *strm_id},
                                  {"title_no", video_id},
                                  {"url", *file_url}}),
                        {{"Referer", url},
                         {"Origin", "https://vod.sooplive.com"}});
                    initial_refresh_time =
                        static_cast<double>(std::time(nullptr));
                }
                M3u8Opts o;
                o.ext = "mp4";
                o.m3u8_id = "hls";
                for (auto& fmt : ctx.m3u8_formats(*file_url, video_id, o)) {
                    if (needs_private_auth) {
                        fmt.set("protocol", Value("soopvod"));
                        fmt.set("_cookie_refresh_params",
                                Value::object({
                                    {"m3u8_url", Value(*file_url)},
                                    {"strm_id", Value(*strm_id)},
                                    {"video_id", Value(video_id)},
                                    {"_last_refresh",
                                     Value(initial_refresh_time)},
                                }));
                    }
                    formats.as_array().push_back(fmt);
                }
            } else {
                formats.as_array().push_back(Value::object(
                    {{"url", Value(*file_url)}, {"format_id", Value("http")}}));
            }

            Value entry = common_info.deep_copy();
            auto file_key = trav_str(file_element, "file_info_key");
            entry.set("id", Value(file_key && !file_key->empty()
                                      ? *file_key
                                      : video_id + "_" +
                                            std::to_string(file_num)));
            std::string common_title =
                trav_str(common_info, "title").value_or("Untitled");
            entry.set("title", Value(common_title + " (part " +
                                     std::to_string(file_num) + ")"));
            entry.set("formats", formats);
            set_if_ll(entry, "duration",
                      trav_int(file_element, "duration", 1000));
            if (auto file_start = trav_str(file_element, "file_start")) {
                // parse_iso8601(delimiter=' ', timezone=+09:00)
                set_if_ll(entry, "timestamp",
                          parse_iso8601(*file_start, ' ', 9 * 3600));
            }
            entries.as_array().push_back(entry);
        }
    }

    if (trav_str(data, "adult_status").value_or("") == "notLogin") {
        if (entries.as_array().empty())
            raise_login_required(
                ctx, "Only users older than 19 are able to watch this video",
                "password", "afreecatv");
        if (ctx.warn)
            ctx.warn(
                "In accordance with local laws and regulations, underage users "
                "are restricted from watching adult content. Only content "
                "suitable for all ages will be downloaded. " +
                login_hint("password", "afreecatv"));
    }

    if (entries.as_array().empty() && trav_str(data, "sub_upload_type"))
        raise_login_required(ctx, "This VOD is for subscribers only",
                             "password", "afreecatv");

    if (entries.as_array().size() == 1) {
        Value entry = entries.as_array()[0];
        entry.set("title", str_or_null(trav_str(common_info, "title")));
        return entry;
    }

    Value extra = common_info.deep_copy();
    // traverse_obj(entries, (..., 'timestamp'), get_all=False)
    for (const Value& e : entries.as_array()) {
        if (const Value* ts = jget(e, "timestamp")) {
            extra.set("timestamp", *ts);
            break;
        }
    }
    return playlist_result(entries, video_id, std::nullopt, std::nullopt,
                           /*multi_video=*/true, extra);
IE_END

IE_CLASS(AfreecaTVCatchStoryIE, "AfreecaTVCatchStory",
         R"RE(https?://vod\.sooplive\.com/player/(?P<id>\d+)/catchstory)RE")
    std::string video_id = match_id(url).value_or("");
    Value data = afreeca_call_api(
        ctx, "catchstory/a/view", video_id, std::nullopt,
        {{"Referer", url}},
        {{"aStoryListIdx", ""}, {"nStoryIdx", video_id}});

    Value entries = Value::array({});
    const Value* stories = jget(data, "data");
    if (stories && stories->is_array()) {
        for (const Value& story : stories->as_array()) {
            if (trav_str(story, "story_type").value_or("") != "catch")
                continue;
            const Value* catch_list = jget(story, "catch_list");
            if (!catch_list || !catch_list->is_array()) continue;
            for (const Value& item : catch_list->as_array()) {
                // lambda _, v: v['files'][0]['file']
                const Value* item_files = jget(item, "files");
                if (!item_files || !item_files->is_array() ||
                    item_files->as_array().empty())
                    continue;
                const Value& file0 = item_files->as_array()[0];
                auto file_url = trav_str(file0, "file");
                if (!file_url || file_url->empty()) continue;
                Value entry = Value::object({});
                set_if_str(entry, "id", trav_str(file0, "file_info_key"));
                if (auto u = url_or_none(*file_url))
                    entry.set("url", Value(*u));
                set_if_ll(entry, "duration",
                          trav_int(file0, "duration", 1000));
                set_if_str(entry, "title", trav_str(item, "title"));
                set_if_str(entry, "uploader", trav_str(item, "writer_nick"));
                set_if_str(entry, "uploader_id", trav_str(item, "writer_id"));
                if (auto thumbs =
                        afreeca_fixup_thumb(trav_str(item, "thumb")))
                    entry.set("thumbnails", *thumbs);
                set_if_ll(entry, "timestamp",
                          trav_int(item, "write_timestamp"));
                entries.as_array().push_back(entry);
            }
        }
    }
    return playlist_result(entries, video_id);
IE_END

// AfreecaTVLiveIE._extract_formats.
std::vector<Value> afreeca_live_formats(ExtractContext& ctx,
                                        const Value& channel_info,
                                        const std::string& broadcast_no,
                                        const std::string& aid) {
    static const std::vector<std::string> kWorkingCdns = {
        "gcp_cdn", "gs_cdn_mobile_web", "gs_cdn_pc_web", "lg_cdn_pc_web",
        "lg_cdn_mobile_web", "azure_cdn", "aws_cf",
    };
    static const std::vector<std::string> kBadCdns = {
        "gs_cdn", "gs_cdn_chromecast", "lg_cdn_chromecast",
        "gs_cdn_pc_app", "kt_cdn",
    };
    std::string stream_base_url = trav_str(channel_info, "RMD").value_or(
        "https://livestream-manager.sooplive.com");
    if (stream_base_url.empty())
        stream_base_url = "https://livestream-manager.sooplive.com";

    std::vector<std::string> default_cdn_ids;
    if (const Value* cdn = jget(channel_info, "CDN")) {
        // traverse_obj(channel_info, ('CDN', {str}, all, not in BAD))
        if (cdn->is_array()) {
            for (const Value& v : cdn->as_array()) {
                if (!v.is_string()) continue;
                if (std::find(kBadCdns.begin(), kBadCdns.end(),
                              v.as_string()) == kBadCdns.end())
                    default_cdn_ids.push_back(v.as_string());
            }
        }
    }
    default_cdn_ids.insert(default_cdn_ids.end(), kWorkingCdns.begin(),
                           kWorkingCdns.end());
    default_cdn_ids = ordered_set(default_cdn_ids);
    std::vector<std::string> cdn_ids = configuration_arg(
        ctx.params, "cdn", "AfreecaTVLive", default_cdn_ids);

    std::string assign_url =
        urljoin(stream_base_url, "broad_stream_assign.html")
            .value_or(stream_base_url + "/broad_stream_assign.html");
    for (size_t attempt = 0; attempt < cdn_ids.size(); ++attempt) {
        const std::string& cdn_id = cdn_ids[attempt];
        auto assign = download_json(
            ctx.fetch, assign_url, broadcast_no,
            "Unable to download " + cdn_id + " stream info", false,
            std::nullopt, {},
            {{"return_type", cdn_id},
             {"broad_key", broadcast_no + "-common-master-hls"}},
            nullptr, ctx.warn);
        std::optional<std::string> m3u8_url;
        if (assign) {
            if (auto view_url = trav_str(*assign, "view_url"))
                m3u8_url = url_or_none(*view_url);
        }
        try {
            if (!m3u8_url)
                throw ExtractorError("Unable to extract m3u8 URL");
            M3u8Opts o;
            o.ext = "mp4";
            o.m3u8_id = "hls";
            return extract_m3u8_formats(
                ctx.fetch, *m3u8_url, broadcast_no, o, std::nullopt,
                std::nullopt, {{"Referer", "https://play.sooplive.com/"}},
                {{"aid", aid}}, ctx.warn);
        } catch (const ExtractorError& e) {
            if (attempt + 1 == cdn_ids.size()) throw;
            if (ctx.warn)
                ctx.warn(std::string(e.cause.empty() ? e.what() : e.cause) +
                         ". Retrying... (attempt " +
                         std::to_string(attempt + 1) + " of " +
                         std::to_string(cdn_ids.size()) + ")");
        }
    }
    throw ExtractorError("Unable to extract formats");
}

IE_CLASS(AfreecaTVLiveIE, "AfreecaTVLive",
         R"RE(https?://play\.sooplive\.com/(?P<id>[^/?#]+)(?:/(?P<bno>\d+))?)RE")
    auto [named, groups] = match_valid_url(url);
    std::string broadcaster_id = named.count("id") ? named["id"] : "";
    std::optional<std::string> broadcast_no;
    if (named.count("bno") && !named["bno"].empty())
        broadcast_no = named["bno"];

    const std::string kLiveApi =
        "https://live.sooplive.com/afreeca/player_live_api.php";
    auto channel_resp = download_json(
        ctx.fetch, kLiveApi, broadcaster_id, std::nullopt, true,
        postdata({{"bid", broadcaster_id}}), {}, {}, nullptr, ctx.warn);
    Value channel_info = Value::object({});
    if (channel_resp) {
        if (const Value* ch = jget(*channel_resp, "CHANNEL"))
            if (ch->is_object()) channel_info = *ch;
    }

    if (auto bjid = trav_str(channel_info, "BJID"); bjid && !bjid->empty())
        broadcaster_id = *bjid;
    if (auto bno = jstr_or_num(channel_info, "BNO"); bno && !bno->empty())
        broadcast_no = *bno;
    if (!broadcast_no) {
        auto result = trav_int(channel_info, "RESULT");
        if (result && *result == 0)
            throw UserNotLive(broadcaster_id +
                              ": The channel is not currently live");
        if (result && *result == -6)
            raise_login_required(
                ctx, "This channel is streaming for subscribers only",
                "password", "afreecatv");
        throw ExtractorError("Unable to extract broadcast number");
    }

    auto password = param_str(ctx, "videopassword");
    if (trav_str(channel_info, "BPWD").value_or("") == "Y" && !password)
        throw ExtractorError(
            "This livestream is protected by a password, use the "
            "--video-password option",
            true);

    // filter_dict drops the pwd field when no password is set.
    std::vector<std::pair<std::string, std::string>> token_form = {
        {"bno", *broadcast_no},
        {"stream_type", "common"},
        {"type", "aid"},
        {"quality", "master"},
    };
    if (password) token_form.push_back({"pwd", *password});
    auto token_resp = download_json(
        ctx.fetch, kLiveApi, *broadcast_no,
        "Unable to download access token for stream", true,
        postdata(token_form), {}, {}, nullptr, ctx.warn);
    Value token_info = Value::object({});
    if (token_resp) {
        if (const Value* ch = jget(*token_resp, "CHANNEL"))
            if (ch->is_object()) token_info = *ch;
    }
    auto aid = trav_str(token_info, "AID");
    if (!aid || aid->empty()) {
        auto result = trav_int(token_info, "RESULT");
        if (result && *result == 0)
            throw ExtractorError("This livestream has ended", true);
        if (result && *result == -6)
            raise_login_required(
                ctx, "This livestream is for subscribers only", "password",
                "afreecatv");
        throw ExtractorError("Unable to extract access token");
    }

    auto formats = afreeca_live_formats(ctx, channel_info, *broadcast_no, *aid);

    Value station_info = Value::object({});
    auto station_resp = ctx.json(
        "https://st.sooplive.com/api/get_station_status.php", *broadcast_no,
        false, "Unable to download channel metadata",
        {{"szBjId", broadcaster_id}});
    if (station_resp && station_resp->is_object())
        station_info = *station_resp;

    auto title = trav_str(channel_info, "TITLE");
    if (!title || title->empty()) title = trav_str(station_info, "station_title");
    auto uploader = trav_str(channel_info, "BJNICK");
    if (!uploader || uploader->empty())
        uploader = trav_str(station_info, "station_name");
    std::optional<long long> timestamp;
    if (auto start = trav_str(station_info, "broad_start"))
        timestamp = parse_iso8601(*start, ' ', 9 * 3600);

    Value formats_arr = Value::array({});
    for (auto& f : formats) formats_arr.as_array().push_back(f);
    return Value::object({
        {"id", Value(*broadcast_no)},
        {"title", str_or_null(title)},
        {"uploader", str_or_null(uploader)},
        {"uploader_id", Value(broadcaster_id)},
        {"timestamp", ll_or_null(timestamp)},
        {"formats", formats_arr},
        {"is_live", Value(true)},
        {"http_headers",
         Value::object({{"Referer", Value(url)}})},
    });
IE_END

IE_CLASS(AfreecaTVUserIE, "AfreecaTVUser",
         R"RE(https?://(?:www\.)?sooplive\.com/station/(?P<id>[^/?#]+)/vod/?(?P<slug_type>[^/?#]+)?)RE")
    auto [named, groups] = match_valid_url(url);
    std::string user_id = named.count("id") ? named["id"] : "";
    std::string user_type =
        named.count("slug_type") && !named["slug_type"].empty()
            ? named["slug_type"]
            : "all";
    // Deviation: Python returns an OnDemandPagedList (pages fetched
    // lazily, 60 per page); the port materializes entries eagerly,
    // stopping at the first short page like OnDemandPagedList does.
    const int kPerPage = 60;
    Value entries = Value::array({});
    for (int page = 1;; ++page) {
        auto info = ctx.json(
            "https://chapi.sooplive.com/api/" + user_id + "/vods/" + user_type,
            user_id, true, std::nullopt,
            {{"page", std::to_string(page)},
             {"per_page", std::to_string(kPerPage)},
             {"orderby", "reg_date"}});
        if (!info) throw ExtractorError("Unable to download user videos");
        const Value* data = jget(*info, "data");
        size_t count = 0;
        if (data && data->is_array()) {
            count = data->as_array().size();
            for (const Value& item : data->as_array()) {
                auto title_no = jstr_or_num(item, "title_no");
                entries.as_array().push_back(url_result(
                    "https://vod.sooplive.com/player/" +
                        title_no.value_or("") + "/",
                    "AfreecaTV", title_no, trav_str(item, "title_name")));
            }
        }
        if (count < static_cast<size_t>(kPerPage)) break;
    }
    return playlist_result(entries, user_id, user_id + " - " + user_type);
IE_END

// =====================================================================
// vrt.py
// =====================================================================
// Deviation: VRTBaseIE._JWT_KEY_ID / _JWT_SIGNING_KEY are hardcoded
// secrets in vrt.py and are not transcribed; placeholders are sent
// instead, so the token request will fail against the real API.
// VrtNUIE's login/cookie/cache token flow (_fetch_tokens,
// _perform_login) is likewise not ported: extraction is anonymous
// (public GraphQL endpoint, empty identity token), and the
// 404-specific raise_login_required conversion in VrtNUIE cannot be
// reproduced because the injected fetcher carries no HTTP status.

const char* kVrtJwtKeyId = "PLACEHOLDER_JWT_KEY_ID";
const char* kVrtJwtSigningKey = "PLACEHOLDER_JWT_SIGNING_KEY";

// VRTBaseIE._extract_formats_and_subtitles.
std::pair<Value, Value> vrt_formats_and_subtitles(ExtractContext& ctx,
                                                  const Value& data,
                                                  const std::string& video_id) {
    if (truthy_field(data, "drm"))
        raise_no_formats(ctx, "This video is DRM protected", true, video_id);

    Value formats = Value::array({});
    Value subtitles = Value::object({});
    const Value* targets = jget(data, "targetUrls");
    if (targets && targets->is_array()) {
        for (const Value& target : targets->as_array()) {
            auto target_url = trav_str(target, "url");
            auto target_type = trav_str(target, "type");
            if (!target_url || !url_or_none(*target_url) || !target_type ||
                target_type->empty())
                continue;
            std::string format_type = to_upper(*target_type);
            if (format_type == "HLS" || format_type == "HLS_AES") {
                M3u8Opts o;
                o.ext = "mp4";
                o.m3u8_id = format_type;
                o.fatal = false;
                auto [fmts, subs] =
                    ctx.m3u8_formats_and_subtitles(*target_url, video_id, o);
                for (auto& f : fmts) formats.as_array().push_back(f);
                subtitles = merge_subtitles({subs}, subtitles);
            } else if (format_type == "HDS") {
                ManifestOpts o;
                o.f4m_id = format_type;
                o.fatal = false;
                for (auto& f : ctx.f4m_formats(*target_url, video_id, o))
                    formats.as_array().push_back(f);
            } else if (format_type == "MPEG_DASH") {
                ManifestOpts o;
                o.mpd_id = format_type;
                o.fatal = false;
                auto [fmts, subs] =
                    ctx.mpd_formats_and_subtitles(*target_url, video_id, o);
                for (auto& f : fmts) formats.as_array().push_back(f);
                subtitles = merge_subtitles({subs}, subtitles);
            } else if (format_type == "HSS") {
                // ExtractContext has no ism+subtitles wrapper; use the
                // manifest core directly.
                ManifestDeps deps = ctx.manifest_deps();
                deps.dynamic_mpd = !ctx.params.is_object() ||
                                   !ctx.params.find("dynamic_mpd") ||
                                   ctx.params.find("dynamic_mpd")->truthy();
                deps.ignore_no_formats_error =
                    param_bool(ctx, "ignore_no_formats_error");
                ManifestOpts o;
                o.ism_id = "mss";
                o.fatal = false;
                auto [fmts, subs] = extract_ism_formats_and_subtitles(
                    ctx.fetch, *target_url, video_id, deps, o);
                for (auto& f : fmts) formats.as_array().push_back(f);
                subtitles = merge_subtitles({subs}, subtitles);
            } else {
                formats.as_array().push_back(Value::object({
                    {"format_id", Value(format_type)},
                    {"url", Value(*target_url)},
                }));
            }
        }
    }

    const Value* subtitle_urls = jget(data, "subtitleUrls");
    if (subtitle_urls && subtitle_urls->is_array()) {
        for (const Value& sub : subtitle_urls->as_array()) {
            auto sub_url = trav_str(sub, "url");
            if (!sub_url || sub_url->empty() ||
                trav_str(sub, "type").value_or("") != "CLOSED")
                continue;
            Value* nl = subtitles.find("nl");
            if (!nl) {
                subtitles.set("nl", Value::array({}));
                nl = subtitles.find("nl");
            }
            nl->as_array().push_back(
                Value::object({{"url", Value(*sub_url)}}));
        }
    }
    return {formats, subtitles};
}

// VRTBaseIE._call_api. Deviation: geo_verification_headers() has no
// core equivalent and contributes no headers here; expected_status=400
// on the second request is dropped (no status in the fetcher).
Value vrt_call_api(ExtractContext& ctx, const std::string& video_id,
                   const std::string& client = "null",
                   const std::string& id_token = "",
                   const std::string& version = "v2") {
    // _PLAYER_INFO, with exp = round(time.time(), 3) + 900.
    Value player_info = Value::object({
        {"exp", Value(static_cast<double>(std::time(nullptr)) + 900)},
        {"platform", Value("desktop")},
        {"app", Value::object({{"type", Value("browser")},
                               {"name", Value("Chrome")}})},
        {"device", Value("undefined (undefined)")},
        {"os", Value::object({{"name", Value("Windows")},
                              {"version", Value("10")}})},
        {"player",
         Value::object({{"name", Value("VRT web player")},
                        {"version", Value("5.1.1-prod-2025-02-14T08:44:16\"")}})},
    });
    std::string player_jwt = jwt_encode(
        player_info, kVrtJwtSigningKey, "HS256",
        Value::object({{"kid", Value(kVrtJwtKeyId)}}));
    Value token_body = Value::object({
        {"identityToken", Value(id_token)},
        {"playerInfo", Value(player_jwt)},
    });
    auto token_resp = download_json(
        ctx.fetch,
        "https://media-services-public.vrt.be/vualto-video-aggregator-web/"
        "rest/external/" +
            version + "/tokens",
        video_id, "Failed to download player token", true, token_body.dump(),
        {{"Content-Type", "application/json"}}, {}, nullptr, ctx.warn);
    auto player_token =
        token_resp ? trav_str(*token_resp, "vrtPlayerToken") : std::nullopt;
    if (!player_token)
        throw ExtractorError("Unable to extract player token");

    auto resp = ctx.json(
        "https://media-services-public.vrt.be/vualto-video-aggregator-web/"
        "rest/external/" +
            version + "/videos/" + video_id,
        video_id, true, "Failed to download API JSON",
        {{"vrtPlayerToken", *player_token}, {"client", client}});
    if (!resp) throw ExtractorError("Failed to download API JSON");
    return *resp;
}

IE_CLASS(VRTIE, "VRT",
         R"RE(https?://(?:www\.)?(?P<site>vrt\.be/vrtnws|sporza\.be)/[a-z]{2}/\d{4}/\d{2}/\d{2}/(?P<id>[^/?&#]+))RE")
    auto [named, groups] = match_valid_url(url);
    std::string site = named.count("site") ? named["site"] : "";
    std::string display_id = named.count("id") ? named["id"] : "";
    std::string webpage = ctx.webpage(url, display_id).value_or("");
    Value attrs = extract_attributes(
        get_element_html_by_class("vrtvideo", webpage).value_or(""));

    auto asset_id = trav_str(attrs, "data-video-id");
    if (!asset_id || asset_id->empty())
        asset_id = trav_str(attrs, "data-videoid");
    if (!asset_id) throw ExtractorError("Unable to extract video id");
    // traverse_obj(attrs, 'data-publication-id', 'data-publicationid')
    auto publication_id = trav_str(attrs, "data-publication-id");
    if (!publication_id || publication_id->empty())
        publication_id = trav_str(attrs, "data-publicationid");
    if (publication_id && !publication_id->empty())
        *asset_id = *publication_id + "$" + *asset_id;
    auto client = trav_str(attrs, "data-client-code");
    if (!client || client->empty()) client = trav_str(attrs, "data-client");
    if (!client || client->empty())
        client = site == "sporza.be" ? "sporza" : "vrtnieuws";

    Value data = vrt_call_api(ctx, *asset_id, *client);
    auto [formats, subtitles] =
        vrt_formats_and_subtitles(ctx, data, *asset_id);

    auto description = html_search_meta(
        {"og:description", "twitter:description", "description"}, webpage,
        std::nullopt, nonfatal_opts(ctx));
    if (description && *description == "\xE2\x80\xA6")  // '…'
        description = std::nullopt;

    Value info = Value::object({});
    info.set("id", Value(*asset_id));
    info.set("formats", formats);
    info.set("subtitles", subtitles);
    info.set("description", str_or_null(description));
    std::optional<std::string> thumbnail;
    if (auto poster = trav_str(attrs, "data-posterimage"))
        thumbnail = url_or_none(*poster);
    info.set("thumbnail", str_or_null(thumbnail));
    std::optional<double> duration;
    if (const Value* d = jget(attrs, "data-duration"))
        duration = float_or_none(*d, 1000);
    info.set("duration", num_or_null(duration));
    // make_archive_id('Canvas', asset_id)
    info.set("_old_archive_ids",
             Value::array({Value("canvas " + *asset_id)}));
    set_if_str(info, "title", trav_str(data, "title"));
    set_if_str(info, "description", trav_str(data, "shortDescription"));
    if (const Value* d = jget(data, "duration"))
        set_if_num(info, "duration", float_or_none(*d, 1000));
    if (auto poster = trav_str(data, "posterImageUrl"))
        set_if_str(info, "thumbnail", url_or_none(*poster));
    return info;
IE_END

// ---- common.py _json_ld (local port, same subset as group5 plus the
// TVEpisode/Movie/Article branches VrtNU's ldjson can carry) ----

bool json_ld_is_type(const Value& e, const std::vector<std::string>& types) {
    const Value* t = jget(e, "@type");
    if (!t) return false;
    if (t->is_string())
        return std::find(types.begin(), types.end(), t->as_string()) !=
               types.end();
    if (t->is_array()) {
        for (const Value& v : t->as_array())
            if (v.is_string() &&
                std::find(types.begin(), types.end(), v.as_string()) !=
                    types.end())
                return true;
    }
    return false;
}
std::optional<std::string> json_ld_unescaped(const Value& e,
                                             const std::string& key) {
    auto s = trav_str(e, key);
    if (!s) return std::nullopt;
    return unescape_html(*s);
}

void json_ld_video_object(Value& info, const Value& e) {
    if (auto u = trav_str(e, "contentUrl"))
        set_if_str(info, "url", url_or_none(*u));
    if (auto enc = trav_str(e, "encodingFormat"))
        set_if_str(info, "ext", mimetype2ext(enc));
    set_if_str(info, "title", json_ld_unescaped(e, "name"));
    set_if_str(info, "description", json_ld_unescaped(e, "description"));
    for (const char* key : {"thumbnailUrl", "thumbnailURL", "thumbnail_url"}) {
        const Value* tv = jget(e, key);
        if (!tv || tv->is_null()) continue;
        std::vector<Value> items =
            tv->is_array() ? tv->as_array() : std::vector<Value>{*tv};
        Value thumbs = Value::array({});
        for (const Value& item : items) {
            std::optional<std::string> u;
            if (item.is_string()) u = item.as_string();
            else if (item.is_object()) u = trav_str(item, "url");
            if (!u) continue;
            std::string thumb_url =
                proto_relative_url(unescape_html(*u), "https:");
            if (auto ok = url_or_none(thumb_url))
                thumbs.as_array().push_back(
                    Value::object({{"url", Value(*ok)}}));
        }
        if (!thumbs.as_array().empty()) info.set("thumbnails", thumbs);
        break;
    }
    if (const Value* d = jget(e, "duration"))
        set_if_num(info, "duration", parse_duration(*d));
    if (auto up = trav_str(e, "uploadDate"))
        set_if_ll(info, "timestamp", unified_timestamp(*up));
    if (const Value* author = jget(e, "author")) {
        if (author->is_object())
            set_if_str(info, "uploader", trav_str(*author, "name"));
        else if (author->is_string())
            info.set("uploader", Value(author->as_string()));
    }
    if (const Value* by = jget(e, "byArtist"))
        set_if_str(info, "artist", trav_str(*by, "name"));
    if (const Value* cs = jget(e, "contentSize")) {
        if (auto f = float_or_none(*cs))
            set_if_ll(info, "filesize", int_or_none(Value(*f)));
    }
    set_if_ll(info, "tbr", trav_int(e, "bitrate"));
    set_if_ll(info, "width", trav_int(e, "width"));
    set_if_ll(info, "height", trav_int(e, "height"));
    set_if_ll(info, "view_count", trav_int(e, "interactionCount"));
    if (auto kw = trav_str(e, "keywords")) {
        // Python: keywords.split(',') (no stripping)
        Value tags = Value::array({});
        size_t start = 0;
        while (true) {
            size_t comma = kw->find(',', start);
            tags.as_array().push_back(Value(kw->substr(
                start, comma == std::string::npos ? std::string::npos
                                                  : comma - start)));
            if (comma == std::string::npos) break;
            start = comma + 1;
        }
        info.set("tags", tags);
    }
    if (json_ld_is_type(e, {"AudioObject"})) {
        info.set("vcodec", Value("none"));
        set_if_ll(info, "abr", trav_int(e, "bitrate"));
    }
    // interactionStatistic -> {comment,like,dislike,view}_count
    static const std::map<std::string, std::string> kInteraction = {
        {"CommentAction", "comment"}, {"AgreeAction", "like"},
        {"DisagreeAction", "dislike"}, {"LikeAction", "like"},
        {"DislikeAction", "dislike"}, {"ListenAction", "view"},
        {"WatchAction", "view"},     {"ViewAction", "view"},
    };
    if (const Value* stats = jget(e, "interactionStatistic")) {
        std::vector<Value> list =
            stats->is_array() ? stats->as_array() : std::vector<Value>{*stats};
        for (const Value& s : list) {
            if (!json_ld_is_type(s, {"InteractionCounter"})) continue;
            std::optional<std::string> itype;
            if (const Value* it = jget(s, "interactionType")) {
                if (it->is_string()) itype = it->as_string();
                else if (it->is_object()) itype = trav_str(*it, "@type");
            }
            if (!itype) continue;
            std::string last =
                itype->substr(itype->find_last_of('/') + 1);
            auto kind = kInteraction.find(last);
            if (kind == kInteraction.end()) continue;
            std::string count_key = kind->second + "_count";
            if (info.contains(count_key)) continue;
            if (const Value* c = jget(s, "userInteractionCount"))
                set_if_ll(info, count_key, str_to_int(*c));
        }
    }
    // hasPart Clip chapters.
    if (const Value* parts = jget(e, "hasPart")) {
        std::vector<Value> arr =
            parts->is_array() ? parts->as_array() : std::vector<Value>{*parts};
        std::vector<Value> clips;
        for (const Value& p : arr)
            if (p.is_object() && json_ld_is_type(p, {"Clip"}))
                clips.push_back(p);
        if (!clips.empty()) {
            Value chapters = Value::array({});
            std::optional<double> prev_end;
            bool broken = false;
            for (size_t i = 0; i < clips.size(); ++i) {
                const Value& c = clips[i];
                std::optional<double> start, end;
                if (const Value* v = jget(c, "startOffset"))
                    start = float_or_none(*v);
                if (const Value* v = jget(c, "endOffset"))
                    end = float_or_none(*v);
                if (!end && i + 1 < clips.size()) {
                    if (const Value* v = jget(clips[i + 1], "startOffset"))
                        end = float_or_none(*v);
                }
                if (!end && i + 1 == clips.size()) {
                    if (const Value* dur = info.find("duration"))
                        end = float_or_none(*dur);
                }
                if (!start) start = prev_end;
                if (!start || !end || !trav_str(c, "name")) {
                    broken = true;
                    break;
                }
                prev_end = end;
                chapters.as_array().push_back(Value::object({
                    {"title", Value(*trav_str(c, "name"))},
                    {"start_time", Value(*start)},
                    {"end_time", Value(*end)},
                }));
            }
            if (!broken && !chapters.as_array().empty())
                info.set("chapters", chapters);
        }
    }
}

void json_ld_traverse(Value& info, const std::vector<Value>& items,
                      bool at_top_level) {
    for (const Value& e : items) {
        if (!e.is_object()) continue;
        if (at_top_level && !jget(e, "@context")) continue;
        if (at_top_level && e.as_object().size() == 2 && jget(e, "@context") &&
            jget(e, "@graph")) {
            const Value* graph = jget(e, "@graph");
            if (graph->is_array())
                json_ld_traverse(info, graph->as_array(), false);
            continue;
        }
        if (const Value* rating_obj = jget(e, "aggregateRating")) {
            if (const Value* rating = jget(*rating_obj, "ratingValue"))
                set_if_num(info, "average_rating", float_or_none(*rating));
        }
        if (json_ld_is_type(e, {"TVEpisode", "Episode", "PodcastEpisode"})) {
            auto episode_name = json_ld_unescaped(e, "name");
            set_if_str(info, "episode", episode_name);
            set_if_ll(info, "episode_number", trav_int(e, "episodeNumber"));
            set_if_str(info, "description",
                       json_ld_unescaped(e, "description"));
            if (!truthy_field(info, "title") && episode_name)
                info.set("title", Value(*episode_name));
            if (const Value* season = jget(e, "partOfSeason")) {
                if (json_ld_is_type(
                        *season, {"TVSeason", "Season", "CreativeWorkSeason"})) {
                    set_if_str(info, "season",
                               json_ld_unescaped(*season, "name"));
                    set_if_ll(info, "season_number",
                              trav_int(*season, "seasonNumber"));
                }
            }
            const Value* series = jget(e, "partOfSeries");
            if (!series || !series->truthy()) series = jget(e, "partOfTVSeries");
            if (series && json_ld_is_type(
                              *series,
                              {"TVSeries", "Series", "CreativeWorkSeries"}))
                set_if_str(info, "series", json_ld_unescaped(*series, "name"));
        } else if (json_ld_is_type(e, {"Movie"})) {
            set_if_str(info, "title", json_ld_unescaped(e, "name"));
            set_if_str(info, "description",
                       json_ld_unescaped(e, "description"));
            if (const Value* d = jget(e, "duration"))
                set_if_num(info, "duration", parse_duration(*d));
            if (auto created = trav_str(e, "dateCreated"))
                set_if_ll(info, "timestamp", unified_timestamp(*created));
        } else if (json_ld_is_type(e, {"Article", "NewsArticle"})) {
            if (auto published = trav_str(e, "datePublished"))
                set_if_ll(info, "timestamp", parse_iso8601(*published));
            set_if_str(info, "title", json_ld_unescaped(e, "headline"));
            auto body = json_ld_unescaped(e, "articleBody");
            if (!body) body = json_ld_unescaped(e, "description");
            set_if_str(info, "description", body);
            for (const char* key : {"video", "subjectOf"}) {
                const Value* v = jget(e, key);
                if (v && v->is_array() && !v->as_array().empty() &&
                    json_ld_is_type(v->as_array()[0], {"VideoObject"})) {
                    json_ld_video_object(info, v->as_array()[0]);
                    break;
                }
            }
        } else if (json_ld_is_type(e, {"VideoObject", "AudioObject"})) {
            json_ld_video_object(info, e);
        }
    }
}

// Python: _json_ld(list_of_parsed, video_id, fatal=False); the result
// is filter_dict'ed (None leaves dropped, as set_if_* does).
Value json_ld_list(const std::vector<Value>& items) {
    Value info = Value::object({});
    json_ld_traverse(info, items, true);
    return info;
}

IE_CLASS(VrtNUIE, "VrtNU",
         R"RE(https?://(?:www\.)?vrt\.be/(?:vrtnu|vrtmax)/a-z/(?:[^/]+/){2}(?P<id>[^/?#&]+))RE")
    std::string display_id = match_id(url).value_or("");
    // Deviation: anonymous only (see the vrt.py header comment);
    // Python would use login/cookie tokens when available and call
    // the authenticated GraphQL endpoint instead.
    static const char* kVideoPageQuery = R"GQL(
    query VideoPage($pageId: ID!) {
        page(id: $pageId) {
            ... on EpisodePage {
                episode {
                    ageRaw
                    description
                    durationRaw
                    episodeNumberRaw
                    id
                    name
                    onTimeRaw
                    program {
                        title
                    }
                    season {
                        id
                        titleRaw
                    }
                    title
                    brand
                }
                ldjson
                player {
                    image {
                        templateUrl
                    }
                    modes {
                        streamId
                    }
                }
            }
        }
    }
    )GQL";
    // urllib.parse.urlparse(url).path
    std::string path = url;
    if (auto scheme = path.find("://"); scheme != std::string::npos) {
        auto slash = path.find('/', scheme + 3);
        path = slash == std::string::npos ? "" : path.substr(slash);
    }
    if (auto q = path.find_first_of("?#"); q != std::string::npos)
        path = path.substr(0, q);
    Value gql_body = Value::object({
        {"operationName", Value("VideoPage")},
        {"query", Value(kVideoPageQuery)},
        {"variables", Value::object({{"pageId", Value(path)}})},
    });
    auto gql_resp = download_json(
        ctx.fetch, "https://www.vrt.be/vrtnu-api/graphql/public/v1",
        display_id, "Unable to download asset JSON", true, gql_body.dump(),
        {{"Content-Type", "application/json"},
         {"x-vrt-client-name", "WEB"},
         {"x-vrt-client-version", "1.5.9"},
         {"x-vrt-zone", "default"}},
        {}, nullptr, ctx.warn);
    const Value* metadata_ptr = nullptr;
    if (gql_resp) {
        if (const Value* data = jget(*gql_resp, "data"))
            metadata_ptr = jget(*data, "page");
    }
    if (!metadata_ptr || !metadata_ptr->is_object())
        throw ExtractorError("Unable to extract asset JSON");
    Value metadata = *metadata_ptr;

    std::optional<std::string> video_id;
    if (const Value* player = jget(metadata, "player")) {
        if (const Value* modes = jget(*player, "modes")) {
            if (modes->is_array() && !modes->as_array().empty())
                video_id = trav_str(modes->as_array()[0], "streamId");
        }
    }
    if (!video_id) throw ExtractorError("Unable to extract stream id");

    // Python converts a 404 here into raise_login_required when
    // anonymous; the fetcher has no status, so failures propagate.
    Value streaming_info = vrt_call_api(ctx, *video_id, "vrtnu-web@PROD", "");
    auto [formats, subtitles] =
        vrt_formats_and_subtitles(ctx, streaming_info, *video_id);

    auto code = trav_str(streaming_info, "code");
    if (formats.as_array().empty() && code && !code->empty()) {
        if (*code == "CONTENT_AVAILABLE_ONLY_FOR_BE_RESIDENTS" ||
            *code == "CONTENT_AVAILABLE_ONLY_IN_BE" ||
            *code == "CONTENT_UNAVAILABLE_VIA_PROXY")
            throw GeoRestrictedError(
                "This video is not available from your location due to "
                "geo restriction",
                {"BE"});
        if (*code == "CONTENT_AVAILABLE_ONLY_FOR_BE_RESIDENTS_AND_EXPATS" ||
            *code == "CONTENT_IS_AGE_RESTRICTED" ||
            *code == "CONTENT_REQUIRES_AUTHENTICATION")
            raise_login_required(
                ctx, "This video is only available for registered users",
                "any", "vrtnu");
        raise_no_formats(ctx, "Unable to extract formats: " + *code, false);
    }

    Value info = Value::object({});
    std::optional<double> duration;
    if (const Value* d = jget(streaming_info, "duration"))
        duration = float_or_none(*d, 1000);
    info.set("duration", num_or_null(duration));
    std::optional<std::string> thumbnail;
    if (auto poster = trav_str(streaming_info, "posterImageUrl"))
        thumbnail = url_or_none(*poster);
    info.set("thumbnail", str_or_null(thumbnail));

    // **_json_ld(traverse_obj(metadata, ('ldjson', ..., {json.loads})),
    //           video_id, fatal=False)
    std::vector<Value> ld_items;
    if (const Value* ldjson = jget(metadata, "ldjson")) {
        std::vector<Value> raw =
            ldjson->is_array() ? ldjson->as_array() : std::vector<Value>{*ldjson};
        for (const Value& item : raw) {
            if (item.is_string()) {
                auto parsed = parse_json_ie(item.as_string(), *video_id,
                                            nullptr, false, "", false,
                                            ctx.warn);
                if (parsed) ld_items.push_back(*parsed);
            } else {
                ld_items.push_back(item);
            }
        }
    }
    Value ld_info = json_ld_list(ld_items);
    for (const auto& [k, v] : ld_info.as_object()) info.set(k, v);

    // **traverse_obj(metadata, ('episode', {...}))
    if (const Value* episode = jget(metadata, "episode")) {
        set_if_str(info, "title", trav_str(*episode, "title"));
        set_if_str(info, "description", trav_str(*episode, "description"));
        if (auto on_time = trav_str(*episode, "onTimeRaw"))
            set_if_ll(info, "timestamp", parse_iso8601(*on_time));
        if (const Value* program = jget(*episode, "program"))
            set_if_str(info, "series", trav_str(*program, "title"));
        if (const Value* season = jget(*episode, "season")) {
            set_if_str(info, "season", trav_str(*season, "titleRaw"));
            if (const Value* title_raw = jget(*season, "titleRaw"))
                set_if_ll(info, "season_number", int_or_none(*title_raw));
        }
        set_if_str(info, "season_id", jstr_or_num(*episode, "id"));
        set_if_str(info, "episode", trav_str(*episode, "title"));
        if (const Value* num = jget(*episode, "episodeNumberRaw"))
            set_if_ll(info, "episode_number", int_or_none(*num));
        set_if_str(info, "episode_id", jstr_or_num(*episode, "id"));
        if (const Value* age = jget(*episode, "ageRaw")) {
            if (auto limit = parse_age_limit(*age))
                info.set("age_limit", Value(*limit));
        }
        set_if_str(info, "channel", trav_str(*episode, "brand"));
        if (const Value* dur = jget(*episode, "durationRaw"))
            set_if_num(info, "duration", parse_duration(*dur));
    }

    info.set("id", Value(*video_id));
    info.set("display_id", Value(display_id));
    info.set("formats", formats);
    info.set("subtitles", subtitles);
    info.set("_old_archive_ids",
             Value::array({Value("canvas " + *video_id),
                           Value("ketnet " + *video_id)}));
    return info;
IE_END

IE_CLASS(DagelijkseKostIE, "DagelijkseKost",
         R"RE(https?://dagelijksekost\.een\.be/gerechten/(?P<id>[^/?#&]+))RE")
    std::string display_id = match_id(url).value_or("");
    std::string webpage = ctx.webpage(url, display_id).value_or("");
    // Python: r'data-url=(["\'])(?P<id>(?:(?!\1).)+)\1' — PyRegex has
    // no lookahead/backreference, so the two quote forms are separate
    // patterns (a quote character inside the id is not supported).
    SearchOpts html_opts;
    html_opts.warn = ctx.warn;
    auto video_id_v = html_search_regex_group(
        {R"RE(data-url="(?P<id>[^"]+)")RE", R"RE(data-url='(?P<id>[^']+)')RE"},
        webpage, "video id", "id", html_opts);
    if (!video_id_v || !video_id_v->is_string())
        throw RegexNotFoundError("Unable to extract video id");
    std::string video_id = video_id_v->as_string();

    Value data = vrt_call_api(ctx, video_id, "dako@prod", "", "v1");
    auto [formats, subtitles] =
        vrt_formats_and_subtitles(ctx, data, video_id);

    auto title_el = get_element_by_class("dish-metadata__title", webpage);
    std::optional<std::string> title;
    if (title_el && !title_el->empty())
        title = strip_or_none(Value(*title_el));
    else {
        auto meta = html_search_meta({"twitter:title"}, webpage, std::nullopt,
                                     nonfatal_opts(ctx));
        if (meta) title = strip_or_none(Value(*meta));
    }
    auto description = clean_html(
        get_element_by_class("dish-description", webpage));
    if (!description || description->empty())
        description = html_search_meta(
            {"description", "twitter:description", "og:description"}, webpage,
            std::nullopt, nonfatal_opts(ctx));

    Value info = Value::object({});
    info.set("id", Value(video_id));
    info.set("formats", formats);
    info.set("subtitles", subtitles);
    info.set("display_id", Value(display_id));
    info.set("title", str_or_null(title));
    info.set("description", str_or_null(description));
    info.set("_old_archive_ids",
             Value::array({Value("canvas " + video_id)}));
    return info;
IE_END

IE_CLASS(Radio1BeIE, "Radio1Be",
         R"RE(https?://radio1\.be/(?:lees|luister/select)/(?P<id>[\w/-]+))RE")
    std::string display_id = match_id(url).value_or("");
    std::string webpage = ctx.webpage(url, display_id).value_or("");
    Value next_js = search_nextjs_data(webpage, display_id, true, std::nullopt,
                                       ctx.warn);
    const Value* item_ptr = nullptr;
    if (const Value* props = jget(next_js, "props")) {
        if (const Value* page_props = jget(*props, "pageProps"))
            item_ptr = jget(*page_props, "item");
    }
    if (!item_ptr || !item_ptr->is_object())
        throw ExtractorError("Unable to extract item data");
    Value item = *item_ptr;

    Value entries = Value::array({});
    // traverse_obj(item, ((None, ('paragraphs', ...)),
    //                     {lambda x: x if x['mediaReference'] else None}))
    std::vector<Value> paragraphs;
    if (const Value* paras = jget(item, "paragraphs")) {
        if (paras->is_array()) paragraphs = paras->as_array();
    }
    for (const Value& para : paragraphs) {
        auto media_reference = trav_str(para, "mediaReference");
        if (!media_reference || media_reference->empty()) continue;
        Value streaming = vrt_call_api(ctx, *media_reference);
        auto [formats, subtitles] =
            vrt_formats_and_subtitles(ctx, streaming, display_id);
        Value entry = Value::object({});
        entry.set("id", Value(*media_reference));
        entry.set("formats", formats);
        entry.set("subtitles", subtitles);
        set_if_str(entry, "title", trav_str(para, "title"));
        if (auto body = trav_str(para, "body"))
            set_if_str(entry, "description", clean_html(body));
        entries.as_array().push_back(entry);
    }

    Value first = Value::object({});
    set_if_str(first, "id", trav_str(item, "id"));
    set_if_str(first, "title", trav_str(item, "title"));
    // (('description', 'content'), {clean_html}), get_all=False
    std::optional<std::string> description;
    for (const char* key : {"description", "content"}) {
        if (auto raw = trav_str(item, key)) {
            description = clean_html(raw);
            break;
        }
    }
    set_if_str(first, "description", description);

    Value second = Value::object({});
    second.set("display_id", Value(display_id));
    set_if_str(second, "title",
               html_search_meta({"name", "og:title", "twitter:title"},
                                webpage, std::nullopt, nonfatal_opts(ctx)));
    set_if_str(second, "description",
               html_search_meta(
                   {"description", "og:description", "twitter:description"},
                   webpage, std::nullopt, nonfatal_opts(ctx)));
    set_if_str(second, "thumbnail",
               html_search_meta({"og:image", "twitter:image"}, webpage,
                                std::nullopt, nonfatal_opts(ctx)));

    Value merged = merge_dicts({first, second});
    return playlist_result(entries, std::nullopt, std::nullopt, std::nullopt,
                           false, merged);
IE_END

// =====================================================================
// mixcloud.py
// =====================================================================
// Deviation: MixcloudIE._DECRYPTION_KEY is a hardcoded secret in
// mixcloud.py and is not transcribed; a placeholder is used for the
// XOR decryption instead, so real stream URLs will not decrypt.
// _call_api's impersonate=True is dropped (no impersonation in the
// injected fetcher).

const char* kMixcloudDecryptionKey = "PLACEHOLDER_DECRYPTION_KEY";

// MixcloudBaseIE._call_api.
Value mixcloud_call_api(ExtractContext& ctx, const std::string& object_type,
                        const std::string& object_fields,
                        const std::string& display_id,
                        const std::string& username,
                        const std::optional<std::string>& slug = std::nullopt) {
    std::string lookup_key = object_type + "Lookup";
    std::string query = "{\n  " + lookup_key + "(lookup: {username: \"" +
                        username + "\"" +
                        (slug ? ", slug: \"" + *slug + "\"" : "") +
                        "}) {\n    " + object_fields + "\n  }\n}";
    auto resp = ctx.json("https://app.mixcloud.com/graphql", display_id, true,
                         std::nullopt, {{"query", query}});
    if (!resp) throw ExtractorError("Unable to download API JSON");
    const Value* data = jget(*resp, "data");
    if (!data) throw ExtractorError("Unable to extract API data");
    const Value* result = jget(*data, lookup_key);
    if (!result) throw ExtractorError("Unable to extract API data");
    return *result;
}

// MixcloudIE._decrypt_xor_cipher over base64-decoded bytes.
std::string mixcloud_decrypt(const std::string& ciphertext_b64) {
    Bytes cipher = base64_decode_bytes(ciphertext_b64);
    std::string key = kMixcloudDecryptionKey;
    std::string out;
    out.reserve(cipher.size());
    for (size_t i = 0; i < cipher.size(); ++i)
        out.push_back(static_cast<char>(
            cipher[i] ^ static_cast<unsigned char>(key[i % key.size()])));
    return out;
}

class MixcloudIE : public InfoExtractor {
public:
    std::string ie_key() const override { return "Mixcloud"; }
    std::string valid_url() const override {
        return R"RE(https?://(?:(?:www|beta|m)\.)?mixcloud\.com/([^/]+)/([^/]+))RE";
    }
    // Python has a (?!stream|uploads|favorites|listens|playlists)
    // negative lookahead before the slug; PyRegex has no lookahead,
    // so suitable() applies the prefix exclusion instead.
    bool suitable(const std::string& url) const override {
        if (!InfoExtractor::suitable(url)) return false;
        auto groups = match_valid_url(url).second;
        std::string slug = groups.size() > 2 ? groups[2] : "";
        for (const char* word :
             {"stream", "uploads", "favorites", "listens", "playlists"})
            if (slug.rfind(word, 0) == 0) return false;
        return true;
    }
    Value real_extract(const std::string& url, ExtractContext& ctx) override {
    auto [named, groups] = match_valid_url(url);
    std::string username = url_unquote(groups.size() > 1 ? groups[1] : "");
    std::string slug = url_unquote(groups.size() > 2 ? groups[2] : "");
    std::string track_id = username + "_" + slug;

    Value cloudcast = mixcloud_call_api(
        ctx, "cloudcast",
        R"GQL(audioLength
    comments(first: 100) {
      edges {
        node {
          comment
          created
          user {
            displayName
            username
          }
        }
      }
      totalCount
    }
    description
    favorites {
      totalCount
    }
    featuringArtistList
    isExclusive
    name
    owner {
      displayName
      url
      username
    }
    picture(width: 1024, height: 1024) {
        url
    }
    plays
    publishDate
    reposts {
      totalCount
    }
    streamInfo {
      dashUrl
      hlsUrl
      url
    }
    tags {
      tag {
        name
      }
    }
    restrictedReason
    id)GQL",
        track_id, username, slug);

    if (!cloudcast.truthy())
        throw ExtractorError("Track not found", true);

    auto reason = trav_str(cloudcast, "restrictedReason");
    if (reason && *reason == "tracklist")
        throw ExtractorError(
            "Track unavailable in your country due to licensing "
            "restrictions",
            true);
    if (reason && *reason == "repeat_play")
        throw ExtractorError("You have reached your play limit for this track",
                             true);
    if (reason && !reason->empty())
        throw ExtractorError("Track is restricted", true);

    const Value* stream_info = jget(cloudcast, "streamInfo");
    if (!stream_info || !stream_info->is_object())
        throw ExtractorError("Unable to extract stream info");
    Value formats = Value::array({});
    for (const char* url_key : {"url", "hlsUrl", "dashUrl"}) {
        auto format_url = trav_str(*stream_info, url_key);
        if (!format_url || format_url->empty()) continue;
        std::string decrypted = mixcloud_decrypt(*format_url);
        if (std::string(url_key) == "hlsUrl") {
            M3u8Opts o;
            o.ext = "mp4";
            o.entry_protocol = "m3u8_native";
            o.m3u8_id = "hls";
            o.fatal = false;
            for (auto& f : ctx.m3u8_formats(decrypted, track_id, o))
                formats.as_array().push_back(f);
        } else if (std::string(url_key) == "dashUrl") {
            ManifestOpts o;
            o.mpd_id = "dash";
            o.fatal = false;
            for (auto& f : ctx.mpd_formats(decrypted, track_id, o))
                formats.as_array().push_back(f);
        } else {
            formats.as_array().push_back(Value::object({
                {"format_id", Value("http")},
                {"url", Value(decrypted)},
                {"vcodec", Value("none")},
                {"downloader_options",
                 Value::object({{"http_chunk_size", Value(5242880)}})},
            }));
        }
    }

    if (formats.as_array().empty() && truthy_field(cloudcast, "isExclusive"))
        raise_login_required(
            ctx, "This video is only available for registered users",
            "cookies", "", /*metadata_available=*/true);

    Value comments = Value::array({});
    if (const Value* comments_obj = jget(cloudcast, "comments")) {
        if (const Value* edges = jget(*comments_obj, "edges")) {
            if (edges->is_array()) {
                for (const Value& edge : edges->as_array()) {
                    const Value* node = jget(edge, "node");
                    if (!node || !node->is_object()) continue;
                    std::optional<std::string> text;
                    if (const Value* comment = jget(*node, "comment"))
                        text = strip_or_none(*comment);
                    if (!text || text->empty()) continue;
                    Value entry = Value::object({{"text", Value(*text)}});
                    if (const Value* user = jget(*node, "user")) {
                        set_if_str(entry, "author",
                                   trav_str(*user, "displayName"));
                        set_if_str(entry, "author_id",
                                   trav_str(*user, "username"));
                    }
                    if (auto created = trav_str(*node, "created"))
                        set_if_ll(entry, "timestamp",
                                  parse_iso8601(*created));
                    comments.as_array().push_back(entry);
                }
            }
        }
    }

    Value info = Value::object({});
    info.set("id", Value(track_id));
    info.set("formats", formats);
    info.set("comments", comments);
    set_if_str(info, "title", trav_str(cloudcast, "name"));
    set_if_str(info, "description", trav_str(cloudcast, "description"));
    if (const Value* picture = jget(cloudcast, "picture")) {
        if (auto pic_url = trav_str(*picture, "url"))
            set_if_str(info, "thumbnail", url_or_none(*pic_url));
    }
    if (auto published = trav_str(cloudcast, "publishDate"))
        set_if_ll(info, "timestamp", parse_iso8601(*published));
    set_if_ll(info, "duration", trav_int(cloudcast, "audioLength"));
    if (const Value* owner = jget(cloudcast, "owner")) {
        set_if_str(info, "uploader", trav_str(*owner, "displayName"));
        set_if_str(info, "uploader_id", trav_str(*owner, "username"));
        if (auto owner_url = trav_str(*owner, "url"))
            set_if_str(info, "uploader_url", url_or_none(*owner_url));
    }
    set_if_ll(info, "view_count", trav_int(cloudcast, "plays"));
    if (const Value* favorites = jget(cloudcast, "favorites"))
        set_if_ll(info, "like_count", trav_int(*favorites, "totalCount"));
    if (const Value* reposts = jget(cloudcast, "reposts"))
        set_if_ll(info, "repost_count", trav_int(*reposts, "totalCount"));
    if (const Value* comments_obj = jget(cloudcast, "comments"))
        set_if_ll(info, "comment_count",
                  trav_int(*comments_obj, "totalCount"));
    // ('tags', ..., 'tag', 'name', {str}, filter, all, filter)
    if (const Value* tags = jget(cloudcast, "tags")) {
        if (tags->is_array()) {
            Value tag_list = Value::array({});
            for (const Value& t : tags->as_array()) {
                if (const Value* tag = jget(t, "tag")) {
                    auto name = trav_str(*tag, "name");
                    if (name && !name->empty())
                        tag_list.as_array().push_back(Value(*name));
                }
            }
            if (!tag_list.as_array().empty()) info.set("tags", tag_list);
        }
    }
    if (const Value* artists = jget(cloudcast, "featuringArtistList")) {
        if (artists->is_array()) {
            Value artist_list = Value::array({});
            for (const Value& a : artists->as_array())
                if (a.is_string() && !a.as_string().empty())
                    artist_list.as_array().push_back(a);
            if (!artist_list.as_array().empty())
                info.set("artists", artist_list);
        }
    }
    return info;
IE_END

// MixcloudPlaylistBaseIE._real_extract, parameterized by the
// subclass constants. is_playlist_type distinguishes
// MixcloudPlaylistIE (node.cloudcast unwrap, slug passed to the API)
// from MixcloudUserIE (slug is the list type).
Value mixcloud_playlist_extract(ExtractContext& ctx, const std::string& username_in,
                                const std::optional<std::string>& slug_in,
                                const std::string& root_type,
                                const std::string& title_key,
                                const std::string& description_key,
                                const std::string& node_template,
                                bool is_playlist_type) {
    std::string username = url_unquote(username_in);
    std::string slug = slug_in && !slug_in->empty() ? url_unquote(*slug_in)
                                                    : "uploads";
    std::string playlist_id = username + "_" + slug;
    std::string playlist_type = is_playlist_type ? "items" : slug;
    std::string list_filter;

    Value entries = Value::array({});
    Value playlist;
    bool has_next_page = true;
    while (has_next_page) {
        std::string fields = title_key + "\n    " + description_key +
                             "\n    " + playlist_type + "(first: 100" +
                             list_filter +
                             ") {\n      edges {\n        node {\n          " +
                             node_template +
                             "\n        }\n      }\n      pageInfo {\n"
                             "        endCursor\n        hasNextPage\n"
                             "      }\n    }";
        playlist = mixcloud_call_api(
            ctx, root_type, fields, playlist_id, username,
            is_playlist_type ? std::optional<std::string>(slug)
                             : std::nullopt);
        if (!playlist.is_object())
            throw ExtractorError("Unable to extract playlist data");
        const Value* items = jget(playlist, playlist_type);
        Value items_obj = items && items->is_object() ? *items
                                                      : Value::object({});
        if (const Value* edges = jget(items_obj, "edges")) {
            if (edges->is_array()) {
                for (const Value& edge : edges->as_array()) {
                    const Value* node = jget(edge, "node");
                    Value cloudcast = Value::object({});
                    if (node && node->is_object()) {
                        if (is_playlist_type) {
                            if (const Value* cc = jget(*node, "cloudcast"))
                                if (cc->is_object()) cloudcast = *cc;
                        } else {
                            cloudcast = *node;
                        }
                    }
                    auto cloudcast_url = trav_str(cloudcast, "url");
                    if (!cloudcast_url || cloudcast_url->empty()) continue;
                    auto item_slug = trav_str(cloudcast, "slug");
                    std::optional<std::string> owner_username;
                    if (const Value* owner = jget(cloudcast, "owner"))
                        owner_username = trav_str(*owner, "username");
                    std::optional<std::string> video_id;
                    if (item_slug && owner_username)
                        video_id = *owner_username + "_" + *item_slug;
                    entries.as_array().push_back(url_result(
                        *cloudcast_url, "Mixcloud", video_id));
                }
            }
        }
        const Value* page_info = jget(items_obj, "pageInfo");
        if (!page_info || !page_info->is_object())
            throw ExtractorError("Unable to extract page info");
        has_next_page = truthy_field(*page_info, "hasNextPage");
        list_filter = ", after: \"" +
                      trav_str(*page_info, "endCursor").value_or("") + "\"";
    }

    std::string title = trav_str(playlist, title_key).value_or("");
    if (!is_playlist_type) title = title + " (" + slug + ")";
    return playlist_result(entries, playlist_id, title,
                           trav_str(playlist, description_key));
}

IE_CLASS(MixcloudUserIE, "MixcloudUser",
         R"RE(https?://(?:www\.)?mixcloud\.com/(?P<id>[^/]+)/(?P<type>uploads|favorites|listens|stream)?/?$)RE")
    auto [named, groups] = match_valid_url(url);
    std::optional<std::string> slug;
    if (named.count("type") && !named["type"].empty()) slug = named["type"];
    return mixcloud_playlist_extract(
        ctx, named.count("id") ? named["id"] : "", slug, "user",
        "displayName", "biog",
        "slug\n          url\n          owner { username }", false);
IE_END

IE_CLASS(MixcloudPlaylistIE, "MixcloudPlaylist",
         R"RE(https?://(?:www\.)?mixcloud\.com/(?P<user>[^/]+)/playlists/(?P<playlist>[^/]+)/?$)RE")
    auto [named, groups] = match_valid_url(url);
    std::optional<std::string> slug;
    if (named.count("playlist")) slug = named["playlist"];
    return mixcloud_playlist_extract(
        ctx, named.count("user") ? named["user"] : "", slug, "playlist",
        "name", "description",
        "cloudcast {\n            slug\n            url\n"
        "            owner { username }\n          }",
        true);
IE_END

// =====================================================================
// ted.py
// =====================================================================

// TedBaseIE._parse_playlist.
Value ted_parse_playlist(const Value& playlist) {
    Value entries = Value::array({});
    const Value* videos = jget(playlist, "videos");
    if (!videos) return entries;
    const Value* nodes = jget(*videos, "nodes");
    if (!nodes || !nodes->is_array()) return entries;
    for (const Value& entry : nodes->as_array()) {
        if (trav_str(entry, "__typename").value_or("") == "Video") {
            if (auto canonical = trav_str(entry, "canonicalUrl");
                canonical && !canonical->empty())
                entries.as_array().push_back(
                    url_result(*canonical, "TedTalk"));
        }
    }
    return entries;
}

// _search_nextjs_data(webpage, display_id)['props']['pageProps']
Value ted_page_props(ExtractContext& ctx, const std::string& webpage,
                     const std::string& display_id) {
    Value next_js = search_nextjs_data(webpage, display_id, true,
                                       std::nullopt, ctx.warn);
    if (const Value* props = jget(next_js, "props")) {
        if (const Value* page_props = jget(*props, "pageProps"))
            if (page_props->is_object()) return *page_props;
    }
    throw ExtractorError("Unable to extract page data");
}

IE_CLASS(TedTalkIE, "TedTalk",
         R"RE(https?://www\.ted\.com/(?:talks)(?:/lang/[^/#?]+)?/(?P<id>[\w-]+))RE")
    std::string display_id = match_id(url).value_or("");
    std::string webpage = ctx.webpage(url, display_id).value_or("");
    Value page_props = ted_page_props(ctx, webpage, display_id);
    const Value* talk_ptr = jget(page_props, "videoData");
    if (!talk_ptr || !talk_ptr->is_object())
        throw ExtractorError("Unable to extract talk data");
    Value talk_info = *talk_ptr;
    Value video_id_value =
        jget(talk_info, "id") ? *jget(talk_info, "id") : Value();
    std::string video_id = str_or_none(video_id_value).value_or("");
    Value player_data = Value::object({});
    if (const Value* pd = jget(talk_info, "videoPlayerData"))
        if (pd->is_object()) player_data = *pd;

    std::optional<std::string> http_url;
    Value formats = Value::array({});
    Value subtitles = Value::object({});
    const Value* resources_obj = jget(player_data, "resources");
    if (resources_obj && resources_obj->is_object()) {
        for (const auto& [format_id, resources] :
             resources_obj->as_object()) {
            if (format_id == "hls") {
                std::optional<std::string> stream_url;
                if (auto stream = trav_str(resources, "stream"))
                    stream_url = url_or_none(*stream);
                if (!stream_url) continue;
                M3u8Opts o;
                o.ext = "mp4";
                o.m3u8_id = format_id;
                o.fatal = false;
                auto [m3u8_formats, m3u8_subs] =
                    ctx.m3u8_formats_and_subtitles(*stream_url, video_id, o);
                for (auto& f : m3u8_formats)
                    formats.as_array().push_back(f);
                subtitles = merge_subtitles({subtitles, m3u8_subs});
                continue;
            }
            if (!resources.is_array()) continue;
            if (format_id == "h264") {
                for (const Value& resource : resources.as_array()) {
                    auto h264_url = trav_str(resource, "file");
                    if (!h264_url || h264_url->empty()) continue;
                    auto bitrate = trav_int(resource, "bitrate");
                    formats.as_array().push_back(Value::object({
                        {"url", Value(*h264_url)},
                        {"format_id",
                         Value(format_id + "-" +
                               (bitrate ? std::to_string(*bitrate)
                                        : std::string("None")) +
                               "k")},
                        {"tbr", ll_or_null(bitrate)},
                    }));
                    if (std::regex_search(*h264_url,
                                          std::regex(R"(\d+k)")))
                        http_url = *h264_url;
                }
            } else if (format_id == "rtmp") {
                auto streamer = trav_str(talk_info, "streamer");
                if (!streamer || streamer->empty()) continue;
                for (const Value& resource : resources.as_array()) {
                    auto file = trav_str(resource, "file");
                    if (!file || file->empty()) continue;
                    auto name = trav_str(resource, "name");
                    formats.as_array().push_back(Value::object({
                        {"format_id",
                         Value(format_id + "-" +
                               name.value_or("None"))},
                        {"url", Value(*streamer)},
                        {"play_path", Value(*file)},
                        {"ext", Value("flv")},
                        {"width", ll_or_null(trav_int(resource, "width"))},
                        {"height",
                         ll_or_null(trav_int(resource, "height"))},
                        {"tbr", ll_or_null(trav_int(resource, "bitrate"))},
                    }));
                }
            }
        }
    }

    if (http_url) {
        // Python filters protocol == 'm3u8'; the m3u8 parser emits
        // 'm3u8_native', so this derivation normally adds nothing —
        // kept verbatim for fidelity.
        std::vector<Value> m3u8_formats;
        for (const Value& f : formats.as_array()) {
            if (trav_str(f, "protocol").value_or("") == "m3u8" &&
                trav_str(f, "vcodec").value_or("") != "none")
                m3u8_formats.push_back(f);
        }
        for (const Value& m3u8_format : m3u8_formats) {
            auto fmt_url = trav_str(m3u8_format, "url");
            if (!fmt_url) continue;
            std::smatch m;
            if (!std::regex_search(*fmt_url, m, std::regex(R"((\d+k))")))
                continue;
            std::string bitrate = m[1].str();
            std::string bitrate_url = std::regex_replace(
                *http_url, std::regex(R"(\d+k)"), bitrate);
            if (!is_valid_url(ctx.fetch, bitrate_url, video_id,
                              bitrate + " bitrate", {}, ctx.screen))
                continue;
            Value f = m3u8_format.deep_copy();
            f.set("url", Value(bitrate_url));
            f.set("format_id",
                  Value(replace_all(
                      trav_str(m3u8_format, "format_id").value_or(""),
                      "hls", "http")));
            f.set("protocol", Value("http"));
            if (trav_str(f, "acodec").value_or("") == "none")
                f.erase("acodec");
            formats.as_array().push_back(f);
        }
    }

    if (auto audio = trav_str(talk_info, "audioDownload");
        audio && !audio->empty()) {
        formats.as_array().push_back(Value::object({
            {"url", Value(*audio)},
            {"format_id", Value("audio")},
            {"vcodec", Value("none")},
        }));
    }

    if (formats.as_array().empty()) {
        Value external = Value::object({});
        if (const Value* ext = jget(player_data, "external"))
            if (ext->is_object()) external = *ext;
        std::string service =
            to_lower(trav_str(external, "service").value_or(""));
        std::optional<std::string> ext_url;
        if (service == "youtube") ext_url = trav_str(external, "code");
        if (!ext_url || ext_url->empty())
            ext_url = trav_str(external, "uri");
        if (!ext_url) throw ExtractorError("Unable to extract external URL");
        return url_result(*ext_url);
    }

    auto thumbnail = trav_str(player_data, "thumb");
    if (!thumbnail || thumbnail->empty()) {
        // _og_search_property('image', webpage) is fatal by default.
        thumbnail = og_search_property({"image"}, webpage, std::nullopt,
                                       SearchOpts{});
        if (!thumbnail)
            throw RegexNotFoundError("Unable to extract OpenGraph image");
    }
    // trim thumbnail resize parameters
    thumbnail = thumbnail->substr(0, thumbnail->find('?'));

    auto title = trav_str(talk_info, "title");
    if (!title || title->empty())
        title = og_search_title(webpage, nonfatal_opts(ctx));
    auto description = trav_str(talk_info, "description");
    if (!description || description->empty())
        description = og_search_description(webpage, nonfatal_opts(ctx));

    Value info = Value::object({});
    info.set("id", video_id_value);
    info.set("title", str_or_null(title));
    info.set("uploader", str_or_null(trav_str(talk_info,
                                              "presenterDisplayName")));
    info.set("thumbnail", str_or_null(thumbnail));
    info.set("description", str_or_null(description));
    info.set("subtitles", subtitles);
    info.set("formats", formats);
    if (const Value* dur = jget(talk_info, "duration");
        dur && dur->truthy()) {
        info.set("duration", *dur);
    } else {
        // parse_duration(_og_search_property('video:duration', ...)),
        // fatal when the meta tag is absent.
        auto og_duration = og_search_property({"video:duration"}, webpage,
                                              std::nullopt, SearchOpts{});
        if (!og_duration)
            throw RegexNotFoundError(
                "Unable to extract OpenGraph video:duration");
        info.set("duration", num_or_null(parse_duration(*og_duration)));
    }
    std::optional<long long> view_count;
    if (const Value* viewed = jget(talk_info, "viewedCount"))
        view_count = str_to_int(*viewed);
    info.set("view_count", ll_or_null(view_count));
    std::optional<std::string> upload_date, release_date;
    if (auto published = trav_str(talk_info, "publishedAt"))
        upload_date = unified_strdate(*published);
    if (auto recorded = trav_str(talk_info, "recordedOn"))
        release_date = unified_strdate(*recorded);
    info.set("upload_date", str_or_null(upload_date));
    info.set("release_date", str_or_null(release_date));
    // try_get(player_data, lambda x: x['targeting']['tag'].split(','))
    Value tags = Value();
    if (const Value* targeting = jget(player_data, "targeting")) {
        if (auto tag = trav_str(*targeting, "tag")) {
            tags = Value::array({});
            size_t start = 0;
            while (true) {
                size_t comma = tag->find(',', start);
                tags.as_array().push_back(Value(tag->substr(
                    start, comma == std::string::npos ? std::string::npos
                                                      : comma - start)));
                if (comma == std::string::npos) break;
                start = comma + 1;
            }
        }
    }
    info.set("tags", tags);
    return info;
IE_END

IE_CLASS(TedSeriesIE, "TedSeries",
         R"RE(https?://www\.ted\.com/(?:series)(?:/lang/[^/#?]+)?/(?P<id>[\w-]+)(?:#season_(?P<season>\d+))?)RE")
    auto [named, groups] = match_valid_url(url);
    std::string display_id = named.count("id") ? named["id"] : "";
    std::optional<std::string> season;
    if (named.count("season") && !named["season"].empty())
        season = named["season"];
    std::string webpage =
        ctx.webpage(url, display_id).value_or("");
    Value info = ted_page_props(ctx, webpage, display_id);

    Value entries = Value::array({});
    if (const Value* seasons = jget(info, "seasons")) {
        if (seasons->is_array()) {
            for (const Value& s : seasons->as_array()) {
                // season in [None, s.get('seasonNumber')]
                if (season &&
                    trav_str(s, "seasonNumber").value_or("") != *season)
                    continue;
                Value season_entries = ted_parse_playlist(s);
                for (auto& e : season_entries.as_array())
                    entries.as_array().push_back(e);
            }
        }
    }

    std::optional<std::string> series_id, series_name;
    if (const Value* series = jget(info, "series")) {
        series_id = jstr_or_num(*series, "id");
        series_name = trav_str(*series, "name");
    }
    if (!series_name || series_name->empty())
        series_name = og_search_title(webpage, nonfatal_opts(ctx));

    std::optional<std::string> playlist_id = series_id;
    if (season && series_id && !series_id->empty())
        playlist_id = *series_id + "_" + *season;
    std::optional<std::string> title = series_name;
    if (season)
        title = series_name.value_or("None") + " Season " + *season;
    Value extra = Value::object({});
    extra.set("series", str_or_null(series_name));
    std::optional<long long> season_number;
    if (season) season_number = int_or_none(Value(*season));
    extra.set("season_number", ll_or_null(season_number));
    return playlist_result(
        entries, playlist_id, title,
        og_search_description(webpage, nonfatal_opts(ctx)), false, extra);
IE_END

IE_CLASS(TedPlaylistIE, "TedPlaylist",
         R"RE(https?://www\.ted\.com/(?:playlists(?:/\d+)?)(?:/lang/[^/#?]+)?/(?P<id>[\w-]+))RE")
    std::string display_id = match_id(url).value_or("");
    std::string webpage = ctx.webpage(url, display_id).value_or("");
    Value page_props = ted_page_props(ctx, webpage, display_id);
    const Value* playlist_ptr = jget(page_props, "playlist");
    if (!playlist_ptr || !playlist_ptr->is_object())
        throw ExtractorError("Unable to extract playlist data");
    Value playlist = *playlist_ptr;

    auto title = trav_str(playlist, "title");
    if (!title || title->empty()) {
        std::string og_title =
            og_search_title(webpage, nonfatal_opts(ctx))
                .value_or("");
        og_title = replace_all(og_title, " | TED Talks", "");
        title = og_title.empty() ? std::nullopt
                                 : std::optional<std::string>(og_title);
    }
    return playlist_result(
        ted_parse_playlist(playlist), jstr_or_num(playlist, "id"), title,
        og_search_description(webpage, nonfatal_opts(ctx)));
IE_END

IE_CLASS(TedEmbedIE, "TedEmbed", R"RE(https?://embed(?:-ssl)?\.ted\.com/)RE")
    // re.sub(r'://embed(-ssl)?', '://www', url)
    std::string rewritten = url;
    if (auto pos = rewritten.find("://embed"); pos != std::string::npos) {
        size_t len = std::string("://embed").size();
        if (rewritten.compare(pos + len, 4, "-ssl") == 0) len += 4;
        rewritten.replace(pos, len, "://www");
    }
    return url_result(rewritten, "TedTalk");
IE_END

}  // namespace

void register_final53_extractors(
    std::vector<std::shared_ptr<InfoExtractor>>& out) {
    out.push_back(std::make_shared<AfreecaTVIE>());
    out.push_back(std::make_shared<AfreecaTVCatchStoryIE>());
    out.push_back(std::make_shared<AfreecaTVLiveIE>());
    out.push_back(std::make_shared<AfreecaTVUserIE>());
    out.push_back(std::make_shared<VRTIE>());
    out.push_back(std::make_shared<VrtNUIE>());
    out.push_back(std::make_shared<DagelijkseKostIE>());
    out.push_back(std::make_shared<Radio1BeIE>());
    // MixcloudUser/Playlist before Mixcloud: the dropped negative
    // lookahead (see MixcloudIE) would otherwise swallow their URLs.
    out.push_back(std::make_shared<MixcloudUserIE>());
    out.push_back(std::make_shared<MixcloudPlaylistIE>());
    out.push_back(std::make_shared<MixcloudIE>());
    out.push_back(std::make_shared<TedTalkIE>());
    out.push_back(std::make_shared<TedSeriesIE>());
    out.push_back(std::make_shared<TedPlaylistIE>());
    out.push_back(std::make_shared<TedEmbedIE>());
}

}  // namespace ytdlp
