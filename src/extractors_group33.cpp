// Site extractors, group 33: TikTok / Douyin (tiktok.py) and
// CBC / CBC Gem / CBC Listen (cbc.py).
// See extractors_group33.hpp for the list.
//
// Deviations from Python (also noted inline):
//  - No cookie jar / impersonation in the injected-fetcher model:
//    cookies Python would set (odin_tt, sid_tt, WAF challenge cookies)
//    are sent as a Cookie header on the follow-up request instead of
//    being stored; auth cookies are not propagated to format URLs.
//  - CBC Gem login (OAuth/claims token) is not ported: no credentials
//    reach ExtractContext, so _fetch_claims_token's no-login path is
//    always taken. The upstream OAuth client id is not transcribed.
//  - Geo-bypass X-Forwarded-For injection is core machinery and is
//    not done here; _GEO_COUNTRIES only surfaces via geo errors.
//  - Random API query fields (device_id, cdid, openudid, ...) are
//    generated with the same shape as Python but different values.
#include "extractors_group33.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <map>
#include <random>
#include <set>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#include <openssl/sha.h>

#include "cookies.hpp"  // base64_decode_bytes / base64_encode_bytes
#include "extractor_common.hpp"
#include "extractor_manifests.hpp"
#include "extractor_net.hpp"
#include "pp_metadataparser.hpp"  // PyRegex
#include "traversal.hpp"
#include "utils_date.hpp"
#include "utils_errors.hpp"
#include "utils_html.hpp"
#include "utils_legacy.hpp"  // random_uuidv4
#include "utils_misc.hpp"
#include "utils_networking.hpp"  // url_parse
#include "utils_parse.hpp"
#include "utils_str.hpp"
#include "utils_url.hpp"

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
Value jval_or_null(const Value* v) { return v ? *v : Value(); }
// traverse_obj dict-spec semantics: missing / null results are omitted.
void set_traversed(Value& out, const std::string& key, const Value& v) {
    if (!v.is_null()) out.set(key, v);
}
void set_traversed_str(Value& out, const std::string& key,
                       const std::optional<std::string>& s) {
    if (s) out.set(key, Value(*s));
}
void set_traversed_ll(Value& out, const std::string& key,
                      const std::optional<long long>& v) {
    if (v) out.set(key, Value(static_cast<double>(*v)));
}
std::optional<std::string> jstr(const Value& v, const std::string& key) {
    const Value* f = jget(v, key);
    if (f && f->is_string()) return f->as_string();
    return std::nullopt;
}
// Python {str} in traverse_obj: only real strings pass.
std::optional<std::string> jstr_typed(const Value* f) {
    if (f && f->is_string()) return f->as_string();
    return std::nullopt;
}
std::optional<std::string> jstr_or_num(const Value& v, const std::string& key) {
    const Value* f = jget(v, key);
    if (!f) return std::nullopt;
    return str_or_none(*f);
}
std::optional<long long> jint(const Value* v, double scale = 1) {
    if (!v) return std::nullopt;
    return int_or_none(*v, scale);
}
std::optional<long long> jint_key(const Value& v, const std::string& key,
                                  double scale = 1) {
    return jint(jget(v, key), scale);
}
bool starts_with(const std::string& s, const std::string& prefix) {
    return s.rfind(prefix, 0) == 0;
}
bool contains(const std::string& s, const std::string& sub) {
    return s.find(sub) != std::string::npos;
}
std::string lower_str(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}
std::string trim_ws(const std::string& s) {
    size_t a = s.find_first_not_of(" \t\r\n");
    if (a == std::string::npos) return "";
    size_t b = s.find_last_not_of(" \t\r\n");
    return s.substr(a, b - a + 1);
}
std::vector<std::string> split_char(const std::string& s, char sep) {
    std::vector<std::string> out;
    size_t pos = 0;
    while (pos <= s.size()) {
        size_t p = s.find(sep, pos);
        out.push_back(p == std::string::npos ? s.substr(pos) : s.substr(pos, p - pos));
        if (p == std::string::npos) break;
        pos = p + 1;
    }
    return out;
}
// Python re.split(r'(?:, | & )', s)
Value split_artists(const std::optional<std::string>& s) {
    if (!s || s->empty()) return Value();
    Value out = Value::array({});
    size_t pos = 0;
    while (pos <= s->size()) {
        size_t comma = s->find(", ", pos);
        size_t amp = s->find(" & ", pos);
        size_t next = std::min(comma, amp);
        if (next == std::string::npos) {
            out.as_array().push_back(Value(s->substr(pos)));
            break;
        }
        out.as_array().push_back(Value(s->substr(pos, next - pos)));
        pos = next + (next == comma ? 2 : 3);
    }
    return out;
}
std::mt19937_64& rng() {
    static std::mt19937_64 gen{std::random_device{}()};
    return gen;
}
std::string random_hex(size_t n) {
    static const char* hex = "0123456789abcdef";
    std::uniform_int_distribution<int> dist(0, 15);
    std::string out;
    for (size_t i = 0; i < n; ++i) out += hex[dist(rng())];
    return out;
}
long long now_seconds() { return static_cast<long long>(std::time(nullptr)); }
long long now_millis() {
    return static_cast<long long>(std::time(nullptr)) * 1000;
}
// Python _generate_blockbuster_headers: random junk headers.
std::map<std::string, std::string> blockbuster_headers() {
    static const char* letters = "bcdfghjklmnpqrstvwxz";
    std::uniform_int_distribution<int> count_dist(2, 8);
    std::uniform_int_distribution<int> name_len(8, 24);
    std::uniform_int_distribution<int> value_len(16, 32);
    std::uniform_int_distribution<int> pick(0, 19);
    std::map<std::string, std::string> out;
    int count = count_dist(rng());
    for (int i = 0; i < count; ++i) {
        std::string name, value;
        for (int j = 0, n = name_len(rng()); j < n; ++j) name += letters[pick(rng())];
        for (int j = 0, n = value_len(rng()); j < n; ++j) value += letters[pick(rng())];
        out[name] = value;
    }
    return out;
}
bool param_bool(ExtractContext& ctx, const std::string& key) {
    const Value* v = ctx.params.find(key);
    return v && v->is_bool() && v->as_bool();
}
void warn(ExtractContext& ctx, const std::string& msg) {
    if (ctx.warn) ctx.warn(msg);
}
// Python raise_login_required (message only; no login hint suffix).
[[noreturn]] void raise_login_required(const std::string& msg) {
    throw ExtractorError(msg, true);
}

// Boilerplate for the common one-class-per-file extractors.
#define IE_CLASS(name, key, valid)                                    \
    class name : public InfoExtractor {                              \
    public:                                                          \
        std::string ie_key() const override { return key; }         \
        std::string valid_url() const override { return valid; }    \
        Value real_extract(const std::string& url, ExtractContext& ctx) override {

#define IE_CLASS_WORKING(name, key, valid, is_working)                \
    class name : public InfoExtractor {                              \
    public:                                                          \
        std::string ie_key() const override { return key; }         \
        std::string valid_url() const override { return valid; }    \
        bool working() const override { return is_working; }        \
        Value real_extract(const std::string& url, ExtractContext& ctx) override {

#define IE_END } };

// =====================================================================
// TikTok base (TikTokBaseIE + TikTokBaseListIE helpers)
// =====================================================================

const char* kTikTokUploaderUrlFormat = "https://www.tiktok.com/@%s";

std::string tt_create_url(const std::optional<std::string>& user_id,
                          const std::string& video_id) {
    return "https://www.tiktok.com/@" + (user_id && !user_id->empty() ? *user_id : "_") +
           "/video/" + video_id;
}
// Python format_field(author_info, field(s), _UPLOADER_URL_FORMAT, default=None)
std::optional<std::string> tt_format_uploader_url(
    const Value& author_info, const std::vector<std::string>& fields,
    const std::string& format) {
    for (const auto& field : fields) {
        auto v = jstr(author_info, field);
        if (v && !v->empty()) {
            std::string out = format;
            size_t pos = out.find("%s");
            if (pos != std::string::npos) out.replace(pos, 2, *v);
            return out;
        }
    }
    return std::nullopt;
}

struct TikTokSession {
    ExtractContext& ctx;
    std::string uploader_url_format = kTikTokUploaderUrlFormat;
    std::string webpage_host = "https://www.tiktok.com/";

    // App-API state (Python class/instance attrs on TikTokBaseIE).
    bool app_pool_init = false;
    std::vector<std::map<std::string, std::string>> app_pool;
    std::optional<std::map<std::string, std::string>> app_info;
    std::string app_user_agent;
    std::optional<std::string> device_id_cache;

    explicit TikTokSession(ExtractContext& c) : ctx(c) {}

    std::optional<std::string> known_device_id() {
        auto v = configuration_arg(ctx.params, "device_id", "TikTok",
                                   std::vector<std::string>{""});
        if (!v.empty() && !v[0].empty()) return v[0];
        return std::nullopt;
    }
    std::vector<std::string> known_app_info() {
        // Python: default [''] if a genuine device ID is known, else [].
        std::vector<std::string> def;
        if (known_device_id()) def = {""};
        return configuration_arg(ctx.params, "app_info", "TikTok", def);
    }
    std::string device_id() {
        if (!device_id_cache) {
            if (auto known = known_device_id()) {
                device_id_cache = known;
            } else {
                std::uniform_int_distribution<long long> dist(
                    7250000000000000000LL, 7325099899999994577LL);
                device_id_cache = std::to_string(dist(rng()));
            }
        }
        return *device_id_cache;
    }
    void reset_device_id() { device_id_cache.reset(); }
    std::string api_hostname() {
        auto v = configuration_arg(ctx.params, "api_hostname", "TikTok",
                                   std::vector<std::string>{
                                       "api16-normal-c-useast1a.tiktokv.com"});
        return v.empty() ? "api16-normal-c-useast1a.tiktokv.com" : v[0];
    }

    bool get_next_app_info() {
        static const std::vector<std::pair<std::string, std::string>> kDefaults = {
            {"iid", ""}, {"app_name", "musical_ly"}, {"app_version", "35.1.3"},
            {"manifest_app_version", "2023501030"}, {"aid", "0"},
        };
        if (!app_pool_init) {
            app_pool_init = true;
            std::map<std::string, std::string> defaults;
            for (const auto& [key, def] : kDefaults) {
                if (key == "iid") continue;
                auto v = configuration_arg(ctx.params, key, "TikTok",
                                           std::vector<std::string>{def});
                defaults[key] = v.empty() ? def : v[0];
            }
            for (const auto& info : known_app_info()) {
                auto entry = defaults;
                auto parts = split_char(info, '/');
                for (size_t i = 0; i < parts.size() && i < kDefaults.size(); ++i) {
                    if (!parts[i].empty()) entry[kDefaults[i].first] = parts[i];
                }
                app_pool.push_back(entry);
            }
        }
        if (app_pool.empty()) return false;
        app_info = app_pool.front();
        app_pool.erase(app_pool.begin());
        const std::string& app_name = (*app_info)["app_name"];
        const std::string& version = (*app_info)["manifest_app_version"];
        std::string package = app_name == "musical_ly"
                                  ? "com.zhiliaoapp.musically/" + version
                                  : "com.ss.android.ugc." + app_name + "/" + version;
        app_user_agent = package +
                         " (Linux; U; Android 13; en_US; Pixel 7; "
                         "Build/TD1A.220804.031; Cronet/58.0.2991.0)";
        return true;
    }

    std::map<std::string, std::string> build_api_query(
        const std::map<std::string, std::string>& query) {
        std::map<std::string, std::string> out = query;
        const auto& info = *app_info;
        auto get = [&info](const std::string& k) {
            auto it = info.find(k);
            return it == info.end() ? std::string() : it->second;
        };
        std::string version_code;
        for (const auto& part : split_char(get("app_version"), '.')) {
            char buf[8];
            std::snprintf(buf, sizeof(buf), "%02d", std::atoi(part.c_str()));
            version_code += buf;
        }
        std::uniform_int_distribution<long long> install_dist(86400, 1123200);
        out["device_platform"] = "android";
        out["os"] = "android";
        out["ssmix"] = "a";
        out["_rticket"] = std::to_string(now_millis());
        out["cdid"] = random_uuidv4();
        out["channel"] = "googleplay";
        out["aid"] = get("aid");
        out["app_name"] = get("app_name");
        out["version_code"] = version_code;
        out["version_name"] = get("app_version");
        out["manifest_version_code"] = get("manifest_app_version");
        out["update_version_code"] = get("manifest_app_version");
        out["ab_version"] = get("app_version");
        out["resolution"] = "1080*2400";
        out["dpi"] = "420";
        out["device_type"] = "Pixel 7";
        out["device_brand"] = "Google";
        out["language"] = "en";
        out["os_api"] = "29";
        out["os_version"] = "13";
        out["ac"] = "wifi";
        out["is_pad"] = "0";
        out["current_region"] = "US";
        out["app_type"] = "normal";
        out["sys_region"] = "US";
        out["last_install_time"] =
            std::to_string(now_seconds() - install_dist(rng()));
        out["timezone_name"] = "America/New_York";
        out["residence"] = "US";
        out["app_language"] = "en";
        out["timezone_offset"] = "-14400";
        out["host_abi"] = "armeabi-v7a";
        out["locale"] = "en";
        out["ac2"] = "wifi5g";
        out["uoo"] = "1";
        out["carrier_region"] = "US";
        out["op_region"] = "US";
        out["build_number"] = get("app_version");
        out["region"] = "US";
        out["ts"] = std::to_string(now_seconds());
        if (!get("iid").empty()) out["iid"] = get("iid");
        out["device_id"] = device_id();
        out["openudid"] = random_hex(16);
        return out;
    }

    std::optional<Value> call_api_impl(
        const std::string& ep, const std::string& video_id,
        const std::map<std::string, std::string>& query,
        const std::optional<std::string>& data,
        const std::map<std::string, std::string>& headers, bool fatal) {
        std::map<std::string, std::string> hdrs = {
            {"User-Agent", app_user_agent},
            {"Accept", "application/json"},
            // Deviation: no cookie jar; odin_tt goes as a Cookie header.
            {"Cookie", "odin_tt=" + random_hex(160)},
        };
        for (const auto& [k, v] : headers) hdrs[k] = v;
        return download_json(ctx.fetch,
                             "https://" + api_hostname() + "/aweme/v1/" + ep + "/",
                             video_id, std::string("Unable to download API page"),
                             fatal, data, hdrs, query, nullptr, ctx.warn);
    }

    std::optional<Value> call_api(
        const std::string& ep, const std::string& video_id,
        const std::map<std::string, std::string>& query = {},
        const std::optional<std::string>& data = std::nullopt,
        const std::map<std::string, std::string>& headers = {}, bool fatal = true) {
        if (!app_info && !get_next_app_info()) {
            if (fatal) throw ExtractorError("No working app info is available", true);
            warn(ctx, "No working app info is available");
            return std::nullopt;
        }
        size_t max_tries = app_pool.size() + 1;
        for (size_t count = 1;; ++count) {
            try {
                return call_api_impl(ep, video_id, build_api_query(query), data,
                                     headers, fatal);
            } catch (const ExtractorError& e) {
                // Python retries with the next app info only on a JSON
                // decode error at position 0; approximated by matching
                // the parse-failure message.
                std::string msg = e.what();
                bool json_error = contains(msg, "JSON") || contains(e.cause, "JSON") ||
                                  contains(msg, "parse");
                if (!json_error) throw;
                if (!get_next_app_info()) {
                    if (fatal) throw;
                    warn(ctx, msg);
                    return std::nullopt;
                }
                warn(ctx, msg + ". Retrying... (attempt " + std::to_string(count) +
                              " of " + std::to_string(max_tries) + ")");
            }
        }
    }

    Value extract_aweme_app(const std::string& aweme_id) {
        std::string body = "aweme_ids=" + url_quote_plus("[" + aweme_id + "]") +
                           "&request_source=0";
        auto response = call_api("multi/aweme/detail", aweme_id, {}, body,
                                 {{"X-Argus", ""}});
        const Value* detail = nullptr;
        if (response) {
            const Value* details = jget(*response, "aweme_details");
            if (details && details->is_array() && !details->as_array().empty() &&
                details->as_array()[0].is_object())
                detail = &details->as_array()[0];
        }
        if (!detail)
            throw ExtractorError("Unable to extract aweme detail info", false, "",
                                 aweme_id);
        return parse_aweme_video_app(*detail);
    }

    Value get_sigi_state(const std::string& webpage, const std::string& display_id) {
        Value data = search_json(
            R"RE(<script[^>]+\bid="(?:SIGI_STATE|sigi-persisted-data)"[^>]*>)RE",
            webpage, "sigi state", display_id, "</script>",
            R"RE({(?s:.+)})RE", false, Value::object({}), nullptr, ctx.warn);
        return data.is_object() ? data : Value::object({});
    }
    Value get_universal_data(const std::string& webpage,
                             const std::string& display_id) {
        Value data = search_json(
            R"RE(<script[^>]+\bid="__UNIVERSAL_DATA_FOR_REHYDRATION__"[^>]*>)RE",
            webpage, "universal data", display_id, "</script>",
            R"RE({(?s:.+)})RE", false, Value::object({}), nullptr, ctx.warn);
        const Value* scope = jget(data, "__DEFAULT_SCOPE__");
        if (scope && scope->is_object()) return *scope;
        return Value::object({});
    }

    // Python _solve_challenge_and_set_cookies; returns Cookie header
    // value instead of setting cookies (no cookie jar).
    std::string solve_challenge(const std::string& webpage) {
        auto class_of_id = [&webpage](const std::string& id) -> std::optional<std::string> {
            // find_element(id=..., html=True) + extract_attributes
            std::string needle = "id=\"" + id + "\"";
            size_t pos = webpage.find(needle);
            if (pos == std::string::npos) {
                needle = "id='" + id + "'";
                pos = webpage.find(needle);
            }
            if (pos == std::string::npos) return std::nullopt;
            size_t start = webpage.rfind('<', pos);
            size_t end = webpage.find('>', pos);
            if (start == std::string::npos || end == std::string::npos)
                return std::nullopt;
            Value attrs = extract_attributes(webpage.substr(start, end - start + 1));
            return jstr(attrs, "class");
        };
        auto cs_class = class_of_id("cs");
        std::optional<Value> challenge;
        if (cs_class) {
            try {
                std::string decoded = base64_decode_str(*cs_class + "===");
                auto parsed = parse_json_ie(decoded, std::nullopt, nullptr, false);
                if (parsed && parsed->is_object()) challenge = parsed;
            } catch (...) {
            }
        }
        if (!challenge) {
            if (contains(webpage, "Please wait..."))
                throw ExtractorError("Unable to extract challenge data");
            throw ExtractorError("Unexpected response from webpage request");
        }
        if (ctx.screen)
            ctx.screen("Solving JS challenge using native Python implementation");
        const Value* v = jget(*challenge, "v");
        auto expected_b64 = v ? jstr(*v, "c") : std::nullopt;
        auto base_b64 = v ? jstr(*v, "a") : std::nullopt;
        if (!expected_b64 || !base_b64)
            throw ExtractorError("Unable to extract challenge data");
        Bytes expected = base64_decode_bytes(*expected_b64);
        Bytes base = base64_decode_bytes(*base_b64);
        SHA256_CTX base_hash;
        SHA256_Init(&base_hash);
        SHA256_Update(&base_hash, base.data(), base.size());
        bool solved = false;
        for (long long i = 0; i <= 1000000; ++i) {
            std::string number = std::to_string(i);
            SHA256_CTX test = base_hash;
            SHA256_Update(&test, number.data(), number.size());
            unsigned char digest[SHA256_DIGEST_LENGTH];
            SHA256_Final(digest, &test);
            if (expected.size() == SHA256_DIGEST_LENGTH &&
                std::memcmp(digest, expected.data(), SHA256_DIGEST_LENGTH) == 0) {
                challenge->set("d", Value(base64_encode_bytes(
                                        Bytes(number.begin(), number.end()))));
                solved = true;
                break;
            }
        }
        if (!solved) throw ExtractorError("Unable to solve JS challenge");
        std::string wci_value = base64_encode_bytes(
            Bytes(challenge->dump().begin(), challenge->dump().end()));
        auto wci_name = class_of_id("wci");
        if (!wci_name) throw ExtractorError("Unable to extract challenge cookie name");
        std::string cookie = *wci_name + "=" + wci_value;
        auto rci_name = class_of_id("rci");
        auto rci_value = class_of_id("rs");
        if (rci_name && rci_value) cookie += "; " + *rci_name + "=" + *rci_value;
        return cookie;
    }

    // Python _extract_web_data_and_status. Returns {video_data, status};
    // video_data is null when absent.
    std::pair<Value, long long> extract_web_data_and_status(
        const std::string& url, const std::string& video_id, bool fatal = true) {
        auto headers = blockbuster_headers();
        auto get_webpage = [&](const std::map<std::string, std::string>& hdrs)
            -> std::optional<std::string> {
            auto res = request_webpage(ctx.fetch, url, video_id, std::nullopt, fatal,
                                       std::nullopt, hdrs, {});
            if (!res) return std::nullopt;
            if (url_parse(res->final_url).path == "/login") {
                std::string message =
                    "TikTok is requiring login for access to this content";
                if (fatal) raise_login_required(message);
                warn(ctx, message);
                return std::nullopt;
            }
            return res->content;
        };
        auto webpage = get_webpage(headers);
        if (!webpage) return {Value(), -1};
        Value universal = get_universal_data(*webpage, video_id);
        if (!universal.truthy()) {
            std::string cookie;
            try {
                cookie = solve_challenge(*webpage);
            } catch (const ExtractorError& e) {
                if (fatal) throw;
                warn(ctx, e.what());
                return {Value(), -1};
            }
            auto hdrs = headers;
            hdrs["Cookie"] = cookie;
            webpage = get_webpage(hdrs);
            if (!webpage) return {Value(), -1};
            universal = get_universal_data(*webpage, video_id);
        }
        if (!universal.truthy()) {
            std::string message = "Unable to extract universal data for rehydration";
            if (fatal) throw ExtractorError(message);
            warn(ctx, message);
            return {Value(), -1};
        }
        const Value* detail = jget(universal, "webapp.video-detail");
        long long status = 0;
        Value video_data;
        if (detail) {
            status = jint_key(*detail, "statusCode").value_or(0);
            const Value* item_info = jget(*detail, "itemInfo");
            if (item_info) {
                const Value* item = jget(*item_info, "itemStruct");
                if (item && item->is_object()) video_data = *item;
            }
        }
        const Value* video = video_data.is_object() ? jget(video_data, "video") : nullptr;
        const Value* classified =
            video_data.is_object() ? jget(video_data, "isContentClassified") : nullptr;
        if ((!video || !video->is_object()) && classified && classified->is_bool() &&
            classified->as_bool()) {
            std::string message =
                "This post may not be comfortable for some audiences. Log in for access";
            if (fatal) raise_login_required(message);
            warn(ctx, message);
        }
        return {video_data, status};
    }

    // Python extract_subtitles: only when writesubtitles/listsubtitles.
    Value extract_subtitles(const Value& aweme_detail, const std::string& aweme_id,
                            const std::optional<std::string>& user_name) {
        if (!param_bool(ctx, "writesubtitles") && !param_bool(ctx, "listsubtitles"))
            return Value::object({});
        return get_subtitles(aweme_detail, aweme_id, user_name);
    }

    Value get_subtitles(const Value& aweme_detail_in, const std::string& aweme_id,
                        const std::optional<std::string>& user_name) {
        static const std::map<std::string, std::string> kExtMap = {
            {"creator_caption", "json"}, {"srt", "srt"}, {"webvtt", "vtt"}};
        Value aweme_detail = aweme_detail_in;
        std::map<std::string, std::vector<Value>> subtitles;
        auto add_sub = [&subtitles](const std::string& lang, const Value& sub) {
            subtitles[lang].push_back(sub);
        };
        // aweme/detail endpoint subs
        const Value* stickers = jget(aweme_detail, "interaction_stickers");
        if (stickers && stickers->is_array()) {
            for (const auto& sticker : stickers->as_array()) {
                const Value* info = jget(sticker, "auto_video_caption_info");
                const Value* captions = info ? jget(*info, "auto_captions") : nullptr;
                if (!captions || !captions->is_array()) continue;
                for (const auto& caption : captions->as_array()) {
                    if (!caption.is_object()) continue;
                    std::optional<std::string> caption_url;
                    const Value* url_obj = jget(caption, "url");
                    const Value* url_list = url_obj ? jget(*url_obj, "url_list") : nullptr;
                    if (url_list && url_list->is_array()) {
                        for (const auto& u : url_list->as_array()) {
                            if (u.is_string()) {
                                caption_url = url_or_none(u.as_string());
                                if (caption_url) break;
                            }
                        }
                    }
                    if (!caption_url) continue;
                    auto caption_json = download_json(
                        ctx.fetch, *caption_url, aweme_id,
                        std::string("Unable to download captions"), false,
                        std::nullopt, {}, {}, nullptr, ctx.warn);
                    if (!caption_json) continue;
                    const Value* utterances = jget(*caption_json, "utterances");
                    if (!utterances || !utterances->is_array()) continue;
                    std::string data;
                    size_t i = 0;
                    for (const auto& line : utterances->as_array()) {
                        ++i;
                        auto text = jstr(line, "text");
                        if (!text || text->empty()) continue;
                        double start = 0, end = 0;
                        if (const Value* s = jget(line, "start_time");
                            s && s->is_number())
                            start = s->as_number() / 1000;
                        if (const Value* e = jget(line, "end_time");
                            e && e->is_number())
                            end = e->as_number() / 1000;
                        if (!data.empty()) data += "\n\n";
                        data += std::to_string(i) + "\n" +
                                srt_subtitles_timecode(start) + " --> " +
                                srt_subtitles_timecode(end) + "\n" + *text;
                    }
                    std::string lang = jstr(caption, "language").value_or("en");
                    add_sub(lang, Value::object({{"ext", Value("srt")},
                                                 {"data", Value(data)}}));
                }
            }
        }
        // feed endpoint subs
        if (subtitles.empty()) {
            const Value* video = jget(aweme_detail, "video");
            const Value* cla = video ? jget(*video, "cla_info") : nullptr;
            const Value* infos = cla ? jget(*cla, "caption_infos") : nullptr;
            if (infos && infos->is_array()) {
                for (const auto& caption : infos->as_array()) {
                    auto url = jstr(caption, "url");
                    if (!url || url->empty()) continue;
                    std::string lang = jstr(caption, "lang").value_or("en");
                    if (lang.empty()) lang = "en";
                    auto format = jstr(caption, "Format");
                    Value sub = Value::object({{"url", Value(*url)}});
                    auto it = format ? kExtMap.find(*format) : kExtMap.end();
                    sub.set("ext", it == kExtMap.end() ? Value() : Value(it->second));
                    add_sub(lang, sub);
                }
            }
        }
        // webpage subs
        if (subtitles.empty()) {
            if (user_name) {
                auto [web_data, status] = extract_web_data_and_status(
                    tt_create_url(user_name, aweme_id), aweme_id, false);
                (void)status;
                if (web_data.is_object()) aweme_detail = web_data;
            }
            const Value* video = jget(aweme_detail, "video");
            const Value* infos = video ? jget(*video, "subtitleInfos") : nullptr;
            if (infos && infos->is_array()) {
                for (const auto& caption : infos->as_array()) {
                    auto url = jstr(caption, "Url");
                    if (!url || url->empty()) continue;
                    std::string lang =
                        jstr(caption, "LanguageCodeName").value_or("en");
                    if (lang.empty()) lang = "en";
                    auto format = jstr(caption, "Format");
                    Value sub = Value::object({{"url", Value(*url)}});
                    auto it = format ? kExtMap.find(*format) : kExtMap.end();
                    sub.set("ext", it == kExtMap.end() ? Value() : Value(it->second));
                    add_sub(lang, sub);
                }
            }
        }
        Value out = Value::object({});
        for (auto& [lang, subs] : subtitles) {
            std::stable_sort(subs.begin(), subs.end(),
                             [](const Value& a, const Value& b) {
                                 auto ext_of = [](const Value& s) {
                                     auto e = jstr(s, "ext");
                                     return qualities_quality(
                                         {"json", "srt", "vtt"}, e.value_or(""));
                                 };
                                 return ext_of(a) < ext_of(b);
                             });
            out.set(lang, Value(Value::Array(subs.begin(), subs.end())));
        }
        return out;
    }

    // Python _parse_url_key -> {format fields, res}
    std::pair<Value, std::optional<std::string>> parse_url_key(
        const std::string& url_key) {
        SearchOpts o = nonfatal_opts(ctx);
        auto groups = search_regex_groups(
            {R"RE(v[^_]+_(?P<id>(?P<codec>[^_]+)_(?P<res>\d+p)_(?P<bitrate>\d+)))RE"},
            url_key, "url key", {"id", "codec", "res", "bitrate"}, o);
        if (!groups || !groups->is_array() || groups->as_array().empty() ||
            !groups->as_array()[0].is_string())
            return {Value::object({}), std::nullopt};
        const auto& g = groups->as_array();
        std::string format_id = g[0].as_string();
        std::string codec = g[1].is_string() ? g[1].as_string() : "";
        std::string res = g[2].is_string() ? g[2].as_string() : "";
        std::string bitrate = g[3].is_string() ? g[3].as_string() : "";
        Value out = Value::object({});
        out.set("format_id", Value(format_id));
        out.set("vcodec", Value(codec == "bytevc1" ? "h265" : codec));
        auto tbr = int_or_none(Value(bitrate), 1000);
        out.set("tbr", (tbr && *tbr != 0) ? Value(static_cast<double>(*tbr)) : Value());
        out.set("quality", Value(static_cast<double>(qualities_quality(
                               {"360p", "540p", "720p", "1080p"}, res))));
        return {out, res};
    }

    Value parse_aweme_video_app(const Value& aweme_detail) {
        std::string aweme_id = jstr_or_num(aweme_detail, "aweme_id").value_or("");
        const Value* video_ptr = jget(aweme_detail, "video");
        Value video_info = video_ptr && video_ptr->is_object() ? *video_ptr
                                                               : Value::object({});
        std::map<std::string, std::pair<std::optional<long long>,
                                        std::optional<long long>>>
            known_resolutions;  // res -> {height, width}

        auto audio_meta = [](const std::string& url) {
            std::string ext = determine_ext(url, std::string("m4a")).value_or("m4a");
            if (ext != "mp3" && !contains(url, "-music-")) return Value::object({});
            Value meta = Value::object({});
            meta.set("format_note", Value("Music track"));
            meta.set("ext", Value(ext));
            meta.set("acodec", Value(ext == "m4a" ? "aac" : ext));
            meta.set("vcodec", Value("none"));
            meta.set("width", Value());
            meta.set("height", Value());
            return meta;
        };

        std::function<std::vector<Value>(const Value&, Value)> extract_addr =
            [&](const Value& addr, Value add_meta) {
                auto [parsed_meta, res] =
                    parse_url_key(jstr(addr, "url_key").value_or(""));
                bool is_bytevc2 = jstr(parsed_meta, "vcodec").value_or("") == "bytevc2";
                if (res) {
                    auto& known = known_resolutions[*res];
                    if (!known.first) known.first = jint_key(addr, "height");
                    if (!known.second) known.second = jint_key(addr, "width");
                    if (known.first)
                        parsed_meta.set("height",
                                        Value(static_cast<double>(*known.first)));
                    if (known.second)
                        parsed_meta.set("width",
                                        Value(static_cast<double>(*known.second)));
                    if (!add_meta.contains("height")) {
                        long long dim = std::atoll(res->c_str());
                        add_meta.set("height", Value(static_cast<double>(dim)));
                    }
                }
                std::vector<Value> out;
                const Value* url_list = jget(addr, "url_list");
                if (!url_list || !url_list->is_array()) return out;
                for (const auto& url_v : url_list->as_array()) {
                    if (!url_v.is_string()) continue;
                    std::string url = url_v.as_string();
                    Value fmt = Value::object({});
                    fmt.set("url", Value(url));
                    fmt.set("filesize", ll_or_null(jint_key(addr, "data_size")));
                    fmt.set("ext", Value("mp4"));
                    fmt.set("acodec", Value("aac"));
                    fmt.set("source_preference",
                            Value(contains(url, "aweme/v1") ? -2 : -1));
                    for (const auto& [k, v] : add_meta.as_object()) fmt.set(k, v);
                    for (const auto& [k, v] : parsed_meta.as_object()) fmt.set(k, v);
                    fmt.set("preference", Value(is_bytevc2 ? -100 : -1));
                    auto note = join_nonempty(
                        {jstr(add_meta, "format_note"),
                         contains(url, "aweme/v1")
                             ? std::optional<std::string>("(API)")
                             : std::nullopt,
                         is_bytevc2 ? std::optional<std::string>("(UNPLAYABLE)")
                                    : std::nullopt},
                        " ");
                    fmt.set("format_note", note.empty() ? Value() : Value(note));
                    Value am = audio_meta(url);
                    for (const auto& [k, v] : am.as_object()) fmt.set(k, v);
                    out.push_back(fmt);
                }
                return out;
            };

        Value formats = Value::array({});
        auto extend = [&formats](const std::vector<Value>& fs) {
            for (const auto& f : fs) formats.as_array().push_back(f);
        };
        auto width = jint_key(video_info, "width");
        auto height = jint_key(video_info, "height");
        double ratio = (width && height && *height != 0)
                           ? static_cast<double>(*width) / *height
                           : 0.5625;
        if (ratio == 0) ratio = 0.5625;
        auto truthy_key = [](const Value& v, const std::string& key) {
            const Value* f = jget(v, key);
            return f && f->truthy();
        };
        if (const Value* play_addr = jget(video_info, "play_addr");
            play_addr && play_addr->truthy()) {
            Value meta = Value::object({});
            meta.set("format_id", Value("play_addr"));
            meta.set("format_note", Value("Direct video"));
            meta.set("vcodec",
                     Value((truthy_key(video_info, "is_bytevc1") ||
                            truthy_key(video_info, "is_h265"))
                               ? "h265"
                               : "h264"));
            meta.set("width", ll_or_null(width));
            meta.set("height", ll_or_null(height));
            extend(extract_addr(*play_addr, meta));
        }
        if (const Value* download_addr = jget(video_info, "download_addr");
            download_addr && download_addr->truthy()) {
            auto dl_width = jint_key(*download_addr, "width");
            Value meta = Value::object({});
            meta.set("format_id", Value("download_addr"));
            meta.set("format_note",
                     Value(std::string("Download video") +
                           (truthy_key(video_info, "has_watermark")
                                ? ", watermarked"
                                : "")));
            meta.set("vcodec", Value("h264"));
            meta.set("width", ll_or_null(dl_width));
            meta.set("height",
                     dl_width ? Value(static_cast<double>(
                                    static_cast<long long>(*dl_width / ratio)))
                              : Value());
            meta.set("preference",
                     Value(truthy_key(video_info, "has_watermark") ? -2 : -1));
            extend(extract_addr(*download_addr, meta));
        }
        if (const Value* addr = jget(video_info, "play_addr_h264");
            addr && addr->truthy()) {
            Value meta = Value::object({});
            meta.set("format_id", Value("play_addr_h264"));
            meta.set("format_note", Value("Direct video"));
            meta.set("vcodec", Value("h264"));
            extend(extract_addr(*addr, meta));
        }
        if (const Value* addr = jget(video_info, "play_addr_bytevc1");
            addr && addr->truthy()) {
            Value meta = Value::object({});
            meta.set("format_id", Value("play_addr_bytevc1"));
            meta.set("format_note", Value("Direct video"));
            meta.set("vcodec", Value("h265"));
            extend(extract_addr(*addr, meta));
        }
        if (const Value* bit_rates = jget(video_info, "bit_rate");
            bit_rates && bit_rates->is_array()) {
            for (const auto& bitrate : bit_rates->as_array()) {
                const Value* addr = jget(bitrate, "play_addr");
                if (!addr || !addr->truthy()) continue;
                Value meta = Value::object({});
                meta.set("format_id", str_or_null(jstr(bitrate, "gear_name")));
                meta.set("format_note", Value("Playback video"));
                const Value* br = jget(bitrate, "bit_rate");
                meta.set("tbr", (br && br->is_number())
                                    ? Value(br->as_number() / 1000)
                                    : Value());
                meta.set("vcodec",
                         Value((truthy_key(bitrate, "is_bytevc1") ||
                                truthy_key(bitrate, "is_h265"))
                                   ? "h265"
                                   : "h264"));
                meta.set("fps", jval_or_null(jget(bitrate, "FPS")));
                extend(extract_addr(*addr, meta));
            }
        }
        remove_duplicate_formats(formats);
        // Deviation: sid_tt auth cookie is not propagated to format
        // hosts (no cookie jar in the fetcher model).

        const Value* stats_ptr = jget(aweme_detail, "statistics");
        Value stats = stats_ptr && stats_ptr->is_object() ? *stats_ptr
                                                          : Value::object({});
        const Value* music_ptr = jget(aweme_detail, "music");
        Value music = music_ptr && music_ptr->is_object() ? *music_ptr
                                                          : Value::object({});
        std::vector<std::string> labels;
        if (const Value* hybrid = jget(aweme_detail, "hybrid_label");
            hybrid && hybrid->is_array()) {
            for (const auto& label : hybrid->as_array()) {
                if (auto text = jstr(label, "text")) labels.push_back(*text);
            }
        }
        auto has_label = [&labels](const std::string& s) {
            return std::find(labels.begin(), labels.end(), s) != labels.end();
        };
        auto contained = [&music](const std::string& key) {
            for (const char* sub : {"matched_song", "matched_pgc_sound"}) {
                const Value* obj = jget(music, sub);
                if (obj) {
                    if (auto v = jstr(*obj, key)) return v;
                }
            }
            return std::optional<std::string>();
        };
        auto contained_track = contained("title");
        auto contained_author = contained("author");
        if (!contained_author) contained_author = jstr(music, "author");
        bool generic_og = truthy_key(music, "is_original_sound") &&
                          jstr(music, "title").value_or("") ==
                              "original sound - " +
                                  jstr(music, "owner_handle").value_or("");
        std::optional<std::string> music_track, music_author;
        if (generic_og) {
            music_track = contained_track.value_or("original sound");
            music_author = contained_author;
        } else {
            music_track = jstr(music, "title");
            music_author = jstr(music, "author");
        }

        Value author_info = Value::object({});
        if (const Value* author = jget(aweme_detail, "author");
            author && author->is_object()) {
            set_traversed_str(author_info, "uploader", jstr(*author, "unique_id"));
            const Value* uid = jget(*author, "uid");
            if (uid) set_traversed_str(author_info, "uploader_id", str_or_none(*uid));
            set_traversed_str(author_info, "channel", jstr(*author, "nickname"));
            set_traversed_str(author_info, "channel_id", jstr(*author, "sec_uid"));
        }

        Value info = Value::object({});
        info.set("id", Value(aweme_id));
        if (auto desc = jstr(aweme_detail, "desc")) {
            info.set("title", Value(truncate_string(*desc, 72)));
            info.set("description", Value(*desc));
        }
        set_traversed_ll(info, "timestamp", jint_key(aweme_detail, "create_time"));
        set_traversed_ll(info, "view_count", jint_key(stats, "play_count"));
        set_traversed_ll(info, "like_count", jint_key(stats, "digg_count"));
        set_traversed_ll(info, "repost_count", jint_key(stats, "share_count"));
        set_traversed_ll(info, "comment_count", jint_key(stats, "comment_count"));
        set_traversed_ll(info, "save_count", jint_key(stats, "collect_count"));
        for (const auto& [k, v] : author_info.as_object()) info.set(k, v);
        info.set("channel_url",
                 str_or_null(tt_format_uploader_url(author_info, {"channel_id"},
                                                    uploader_url_format)));
        info.set("uploader_url",
                 str_or_null(tt_format_uploader_url(
                     author_info, {"uploader", "uploader_id"}, uploader_url_format)));
        info.set("track", str_or_null(music_track));
        auto album = jstr(music, "album");
        info.set("album", (album && !album->empty()) ? Value(*album) : Value());
        info.set("artists", split_artists(music_author));
        info.set("formats", formats);
        std::optional<std::string> sub_user;
        for (const char* field : {"uploader", "uploader_id", "channel_id"}) {
            sub_user = jstr(author_info, field);
            if (sub_user) break;
        }
        info.set("subtitles", extract_subtitles(aweme_detail, aweme_id, sub_user));
        Value thumbnails = Value::array({});
        for (const char* cover_id :
             {"cover", "ai_dynamic_cover", "animated_cover", "ai_dynamic_cover_bak",
              "origin_cover", "dynamic_cover"}) {
            const Value* cover = jget(video_info, cover_id);
            const Value* url_list = cover ? jget(*cover, "url_list") : nullptr;
            if (!url_list || !url_list->is_array()) continue;
            for (const auto& cover_url : url_list->as_array()) {
                if (!cover_url.is_string()) continue;
                Value thumb = Value::object({});
                thumb.set("id", Value(cover_id));
                thumb.set("url", cover_url);
                thumb.set("preference",
                          Value(std::string(cover_id) == "cover" ||
                                        std::string(cover_id) == "origin_cover"
                                    ? -1
                                    : -2));
                thumbnails.as_array().push_back(thumb);
            }
        }
        info.set("thumbnails", thumbnails);
        std::optional<long long> duration = jint_key(video_info, "duration", 1000);
        if (!duration || *duration == 0) {
            const Value* download_addr = jget(video_info, "download_addr");
            if (download_addr) duration = jint_key(*download_addr, "duration", 1000);
        }
        if (!duration || *duration == 0) duration = jint_key(music, "duration");
        info.set("duration", ll_or_null(duration));
        auto avail = availability(has_label("Private"), std::nullopt,
                                  has_label("Friends only"), std::nullopt,
                                  has_label("Followers only"));
        info.set("availability", str_or_null(avail));
        info.set("_format_sort_fields",
                 Value::array({Value("quality"), Value("codec"), Value("size"),
                               Value("br")}));
        return info;
    }

    std::vector<Value> extract_web_formats(const Value& aweme_detail) {
        const Value* video_ptr = jget(aweme_detail, "video");
        Value video_info = video_ptr && video_ptr->is_object() ? *video_ptr
                                                               : Value::object({});
        auto play_width = jint_key(video_info, "width");
        auto play_height = jint_key(video_info, "height");
        double ratio = (play_width && play_height && *play_height != 0)
                           ? static_cast<double>(*play_width) / *play_height
                           : 0.5625;
        if (ratio == 0) ratio = 0.5625;
        Value formats = Value::array({});
        auto common = [](Value fmt) {
            Value out = Value::object({});
            out.set("ext", Value("mp4"));
            out.set("vcodec", Value("h264"));
            out.set("acodec", Value("aac"));
            for (const auto& [k, v] : fmt.as_object()) out.set(k, v);
            return out;
        };
        if (const Value* bitrate_infos = jget(video_info, "bitrateInfo");
            bitrate_infos && bitrate_infos->is_array()) {
            for (const auto& bitrate_info : bitrate_infos->as_array()) {
                const Value* play_addr = jget(bitrate_info, "PlayAddr");
                const Value* url_list = play_addr ? jget(*play_addr, "UrlList") : nullptr;
                if (!url_list || !url_list->truthy()) continue;
                auto [format_info, res] =
                    parse_url_key(jstr(*play_addr, "UrlKey").value_or(""));
                bool is_bytevc2 =
                    jstr(format_info, "vcodec").value_or("") == "bytevc2";
                format_info.set("format_note",
                                is_bytevc2 ? Value("UNPLAYABLE") : Value());
                format_info.set("preference", Value(is_bytevc2 ? -100 : -1));
                format_info.set("filesize",
                                ll_or_null(jint_key(*play_addr, "DataSize")));
                if (res) {
                    long long dimension = std::atoll(res->c_str());
                    if (dimension == 540) dimension = 576;  // 540p is actually 576p
                    if (dimension != 0) {
                        if (ratio < 1) {  // portrait: dimension is width
                            long long y = static_cast<long long>(dimension / ratio);
                            format_info.set("width",
                                            Value(static_cast<double>(dimension)));
                            format_info.set("height",
                                            Value(static_cast<double>(y - (y % 2))));
                        } else {  // landscape: dimension is height
                            long long x = static_cast<long long>(dimension * ratio);
                            format_info.set("width",
                                            Value(static_cast<double>(x + (x % 2))));
                            format_info.set("height",
                                            Value(static_cast<double>(dimension)));
                        }
                    }
                }
                if (!url_list->is_array()) continue;
                for (const auto& url_v : url_list->as_array()) {
                    if (!url_v.is_string()) continue;
                    auto video_url = url_or_none(url_v.as_string());
                    if (!video_url) continue;
                    Value fmt = common(format_info);
                    fmt.set("url", Value(proto_relative_url(*video_url)));
                    if (url_parse(*video_url).path.size() >= 17 &&
                        url_parse(*video_url).path.compare(
                            url_parse(*video_url).path.size() - 17, 17,
                            "/media-video-hvc1/") == 0) {
                        fmt.set("acodec", Value("none"));
                        fmt.set("__needs_testing", Value(true));
                    }
                    formats.as_array().push_back(fmt);
                }
            }
        }
        // Quality for play formats: first format with matching width.
        Value play_quality;
        if (play_width) {
            for (const auto& fmt : formats.as_array()) {
                auto w = jint_key(fmt, "width");
                if (w && *w == *play_width) {
                    play_quality = jval_or_null(jget(fmt, "quality"));
                    break;
                }
            }
        }
        std::vector<std::string> play_urls;
        if (const Value* play_addr = jget(video_info, "playAddr")) {
            if (play_addr->is_string()) {
                if (auto u = url_or_none(play_addr->as_string())) play_urls.push_back(*u);
            } else if (play_addr->is_array()) {
                for (const auto& entry : play_addr->as_array()) {
                    auto src = jstr(entry, "src");
                    if (src) {
                        if (auto u = url_or_none(*src)) play_urls.push_back(*u);
                    }
                }
            }
        }
        for (const auto& play_url : play_urls) {
            Value fmt = common(Value::object({}));
            fmt.set("format_id", Value("play"));
            fmt.set("url", Value(proto_relative_url(play_url)));
            fmt.set("width", ll_or_null(play_width));
            fmt.set("height", ll_or_null(play_height));
            fmt.set("quality", play_quality);
            formats.as_array().push_back(fmt);
        }
        std::vector<std::string> download_urls;
        if (auto u = jstr(video_info, "downloadAddr")) {
            if (auto valid = url_or_none(*u)) download_urls.push_back(*valid);
        }
        if (const Value* download = jget(video_info, "download")) {
            if (auto u = jstr(*download, "url")) {
                if (auto valid = url_or_none(*u)) download_urls.push_back(*valid);
            }
        }
        for (const auto& download_url : download_urls) {
            Value fmt = common(Value::object({}));
            fmt.set("format_id", Value("download"));
            fmt.set("url", Value(proto_relative_url(download_url)));
            fmt.set("format_note", Value("watermarked"));
            fmt.set("preference", Value(-2));
            fmt.set("__needs_testing", Value(true));
            formats.as_array().push_back(fmt);
        }
        remove_duplicate_formats(formats);
        const Value* music = jget(aweme_detail, "music");
        auto audio_url = music ? jstr(*music, "playUrl") : std::nullopt;
        if (audio_url && url_or_none(*audio_url)) {
            std::string ext = "m4a";
            auto query = parse_qs(*audio_url);
            if (const auto* mime = query.get("mime_type");
                mime && !mime->empty()) {
                std::string mime_type = mime->back();
                std::replace(mime_type.begin(), mime_type.end(), '_', '/');
                if (auto e = mimetype2ext(mime_type)) ext = *e;
            }
            Value fmt = Value::object({});
            fmt.set("format_id", Value("audio"));
            fmt.set("url", Value(proto_relative_url(*audio_url)));
            fmt.set("ext", Value(ext));
            fmt.set("acodec", Value(ext == "m4a" ? "aac" : ext));
            fmt.set("vcodec", Value("none"));
            formats.as_array().push_back(fmt);
        }
        std::vector<Value> out;
        for (const auto& fmt : formats.as_array()) {
            auto url = jstr(fmt, "url").value_or("");
            std::string host = url_parse(url).netloc;
            size_t at = host.rfind('@');
            if (at != std::string::npos) host = host.substr(at + 1);
            size_t colon = host.find(':');
            if (colon != std::string::npos) host = host.substr(0, colon);
            if (host != "www.tiktok.com") out.push_back(fmt);
        }
        return out;
    }

    Value parse_aweme_video_web(const Value& aweme_detail,
                                const std::string& webpage_url,
                                const std::string& video_id, bool extract_flat = false) {
        Value author_info = Value::object({});
        const Value* author = jget(aweme_detail, "authorInfo");
        if (!author || !author->is_object()) author = jget(aweme_detail, "author");
        if (author && author->is_object()) {
            set_traversed_str(author_info, "channel", jstr(*author, "nickname"));
            auto channel_id = jstr(*author, "authorSecId");
            if (!channel_id) channel_id = jstr(*author, "secUid");
            set_traversed_str(author_info, "channel_id", channel_id);
            auto uploader = jstr(*author, "uniqueId");
            if (!uploader) uploader = jstr(*author, "author");
            set_traversed_str(author_info, "uploader", uploader);
            std::optional<std::string> uploader_id;
            for (const char* field : {"authorId", "uid", "id"}) {
                const Value* v = jget(*author, field);
                if (v) {
                    uploader_id = str_or_none(*v);
                    if (uploader_id) break;
                }
            }
            set_traversed_str(author_info, "uploader_id", uploader_id);
        }
        Value info = Value::object({});
        info.set("id", Value(video_id));
        if (extract_flat) {
            info.set("formats", Value());
            info.set("subtitles", Value());
        } else {
            Value formats = Value::array({});
            for (const auto& f : extract_web_formats(aweme_detail))
                formats.as_array().push_back(f);
            info.set("formats", formats);
            info.set("subtitles",
                     extract_subtitles(aweme_detail, video_id, std::nullopt));
        }
        info.set("http_headers",
                 Value::object({{"Referer", Value(webpage_url)}}));
        for (const auto& [k, v] : author_info.as_object()) info.set(k, v);
        info.set("channel_url",
                 str_or_null(tt_format_uploader_url(author_info, {"channel_id"},
                                                    kTikTokUploaderUrlFormat)));
        info.set("uploader_url",
                 str_or_null(tt_format_uploader_url(
                     author_info, {"uploader", "uploader_id"},
                     kTikTokUploaderUrlFormat)));
        if (const Value* music = jget(aweme_detail, "music");
            music && music->is_object()) {
            set_traversed_str(info, "track", jstr(*music, "title"));
            auto album = jstr(*music, "album");
            if (album && !album->empty()) info.set("album", Value(*album));
            if (auto author_name = jstr(*music, "authorName")) {
                Value artists = split_artists(author_name);
                if (!artists.is_null()) info.set("artists", artists);
            }
            set_traversed_ll(info, "duration", jint_key(*music, "duration"));
        }
        if (auto desc = jstr(aweme_detail, "desc")) {
            info.set("title", Value(truncate_string(*desc, 72)));
            info.set("description", Value(*desc));
        }
        if (const Value* video = jget(aweme_detail, "video")) {
            auto duration = jint_key(*video, "duration");
            if (duration && *duration != 0)
                info.set("duration", Value(static_cast<double>(*duration)));
        }
        set_traversed_ll(info, "timestamp", jint_key(aweme_detail, "createTime"));
        if (const Value* stats = jget(aweme_detail, "stats");
            stats && stats->is_object()) {
            set_traversed_ll(info, "view_count", jint_key(*stats, "playCount"));
            set_traversed_ll(info, "like_count", jint_key(*stats, "diggCount"));
            set_traversed_ll(info, "repost_count", jint_key(*stats, "shareCount"));
            set_traversed_ll(info, "comment_count", jint_key(*stats, "commentCount"));
            set_traversed_ll(info, "save_count", jint_key(*stats, "collectCount"));
        }
        Value thumbnails = Value::array({});
        const Value* video = jget(aweme_detail, "video");
        for (const char* cover_id : {"thumbnail", "cover", "dynamicCover", "originCover"}) {
            std::vector<std::string> urls;
            if (auto u = jstr(aweme_detail, cover_id)) {
                if (url_or_none(*u)) urls.push_back(*u);
            }
            if (video) {
                if (auto u = jstr(*video, cover_id)) {
                    if (url_or_none(*u)) urls.push_back(*u);
                }
            }
            for (const auto& cover_url : urls) {
                Value thumb = Value::object({});
                thumb.set("id", Value(cover_id));
                thumb.set("url", Value(proto_relative_url(cover_url)));
                thumb.set("preference",
                          Value(std::string(cover_id) == "dynamicCover" ? -2 : -1));
                thumbnails.as_array().push_back(thumb);
            }
        }
        info.set("thumbnails", thumbnails);
        return info;
    }
};

// ---- TikTok ----

IE_CLASS(TikTokIE, "TikTok",
         R"RE(https?://www\.tiktokv?\.com/(?:embed|(?:share|@(?P<user_id>[\w\.-]+)?)/video)/(?P<id>\d+))RE")
    auto [named, groups] = match_valid_url(url);
    std::string video_id = named["id"];
    std::optional<std::string> user_id;
    if (auto it = named.find("user_id"); it != named.end()) user_id = it->second;
    TikTokSession session(ctx);
    if (!session.known_app_info().empty()) {
        try {
            return session.extract_aweme_app(video_id);
        } catch (const ExtractorError& e) {
            warn(ctx, std::string(e.what()) + "; trying with webpage");
        }
    }
    std::string webpage_url = tt_create_url(user_id, video_id);
    auto [video_data, status] =
        session.extract_web_data_and_status(webpage_url, video_id);
    if (video_data.truthy() && status == 0) {
        return session.parse_aweme_video_web(video_data, webpage_url, video_id);
    }
    if (status == 10216 || status == 10222) {
        raise_login_required(
            "You do not have permission to view this post. Log into an account "
            "that has access");
    }
    if (status == 10204) {
        throw ExtractorError("Your IP address is blocked from accessing this post",
                             true);
    }
    throw ExtractorError("Video not available, status code " +
                             std::to_string(status),
                         false, "", video_id);
IE_END

// Shared _entries for TikTokUser / TikTokCollection style web lists is
// inlined in each class below (different pagination).

IE_CLASS(TikTokUserIE, "TikTokUser",
         R"RE((?:tiktokuser:|https?://(?:www\.)?tiktok\.com/@)(?P<id>[\w.-]+)/?(?:$|[#?]))RE")
    TikTokSession session(ctx);
    std::string user_name = match_id(url).value_or("");
    std::optional<std::string> sec_uid;
    bool fail_early = false;
    auto is_sec_uid = [](const std::string& s) {
        if (s.size() != 12 + 64 || !starts_with(s, "MS4wLjABAAAA")) return false;
        return std::all_of(s.begin() + 12, s.end(), [](unsigned char c) {
            return std::isalnum(c) || c == '-' || c == '_';
        });
    };
    if (is_sec_uid(user_name)) {
        sec_uid = user_name;
        user_name.clear();
        fail_early = true;
    } else {
        auto webpage = ctx.webpage(std::string("https://www.tiktok.com/@") + user_name,
                                   user_name, false, std::nullopt, {},
                                   blockbuster_headers());
        Value universal = session.get_universal_data(webpage.value_or(""), user_name);
        const Value* detail_ptr = jget(universal, "webapp.user-detail");
        Value detail = detail_ptr && detail_ptr->is_object() ? *detail_ptr
                                                             : Value::object({});
        std::optional<long long> video_count;
        if (const Value* user_info = jget(detail, "userInfo")) {
            for (const char* stats_key : {"stats", "statsV2"}) {
                const Value* stats = jget(*user_info, stats_key);
                if (stats) {
                    const Value* count = jget(*stats, "videoCount");
                    if (count && count->is_number()) {
                        video_count = static_cast<long long>(count->as_number());
                        break;
                    }
                }
            }
        }
        if ((!video_count || *video_count == 0) &&
            jint_key(detail, "statusCode").value_or(0) == 10222) {
            raise_login_required(
                "This user's account is private. Log into an account that has access");
        }
        if (video_count && *video_count == 0) {
            throw ExtractorError("This account does not have any videos posted", true);
        }
        if (const Value* user_info = jget(detail, "userInfo")) {
            const Value* user = jget(*user_info, "user");
            if (user) sec_uid = jstr(*user, "secUid");
            if (sec_uid) {
                const Value* item_list = jget(*user_info, "itemList");
                fail_early = !(item_list && item_list->is_array() &&
                               !item_list->as_array().empty());
            }
        }
        if (!sec_uid) {
            // _extract_sec_uid_from_embed
            auto embed = ctx.webpage("https://www.tiktok.com/embed/@" + user_name,
                                     user_name, false);
            if (!embed) {
                warn(ctx, "This user's account is either private or has embedding "
                          "disabled");
            } else {
                Value data = search_json(
                    R"RE(<script[^>]+\bid=['"]__FRONTITY_CONNECT_STATE__['"][^>]*>)RE",
                    *embed, "data", user_name, "", R"RE({(?s:.+)})RE", false,
                    Value::object({}), nullptr, ctx.warn);
                const Value* source = jget(data, "source");
                const Value* source_data = source ? jget(*source, "data") : nullptr;
                const Value* embed_data =
                    source_data ? jget(*source_data, "/embed/@" + user_name) : nullptr;
                const Value* video_list =
                    embed_data ? jget(*embed_data, "videoList") : nullptr;
                if (video_list && video_list->is_array()) {
                    for (const auto& entry : video_list->as_array()) {
                        auto aweme_id = jstr_or_num(entry, "id");
                        if (!aweme_id) continue;
                        std::string webpage_url = tt_create_url(user_name, *aweme_id);
                        auto [video_data, status] =
                            session.extract_web_data_and_status(webpage_url, *aweme_id,
                                                                false);
                        (void)status;
                        if (!video_data.is_object()) continue;
                        Value parsed = session.parse_aweme_video_web(
                            video_data, webpage_url, *aweme_id, true);
                        sec_uid = jstr(parsed, "channel_id");
                        if (sec_uid) break;
                    }
                }
            }
            fail_early = false;
        }
    }
    if (!sec_uid) {
        throw ExtractorError(
            "Unable to extract secondary user ID. If you are able to get the "
            "channel_id from a video posted by this user, try using "
            "\"tiktokuser:channel_id\" as the input URL (replacing `channel_id` "
            "with its actual value)",
            true);
    }
    // _entries
    std::string display_id = user_name.empty() ? *sec_uid : user_name;
    Value entries = Value::array({});
    std::set<std::string> seen_ids;
    long long cursor = now_millis();
    for (int page = 1;; ++page) {
        (void)page;
        Value response;
        // RetryManager: one retry with a fresh device_id when the API
        // repeats the same page.
        for (int attempt = 0;; ++attempt) {
            std::map<std::string, std::string> query = {
                {"aid", "1988"},
                {"app_language", "en"},
                {"app_name", "tiktok_web"},
                {"browser_language", "en-US"},
                {"browser_name", "Mozilla"},
                {"browser_online", "true"},
                {"browser_platform", "Win32"},
                {"browser_version", "5.0 (Windows)"},
                {"channel", "tiktok_web"},
                {"cookie_enabled", "true"},
                {"count", "15"},
                {"cursor", std::to_string(cursor)},
                {"device_id", session.device_id()},
                {"device_platform", "web_pc"},
                {"focus_state", "true"},
                {"from_page", "user"},
                {"history_len", "2"},
                {"is_fullscreen", "false"},
                {"is_page_visible", "true"},
                {"language", "en"},
                {"os", "windows"},
                {"priority_region", ""},
                {"referer", ""},
                {"region", "US"},
                {"screen_height", "1080"},
                {"screen_width", "1920"},
                {"secUid", *sec_uid},
                {"type", "1"},
                {"tz_name", "UTC"},
                {"verifyFp", "verify_" + random_hex(7)},
                {"webcast_language", "en"},
            };
            auto resp = ctx.json("https://www.tiktok.com/api/creator/item_list/",
                                 display_id, true, std::nullopt, query);
            response = resp ? *resp : Value::object({});
            std::vector<std::string> current_batch;
            if (const Value* item_list = jget(response, "itemList");
                item_list && item_list->is_array()) {
                for (const auto& video : item_list->as_array()) {
                    if (auto id = jstr(video, "id")) current_batch.push_back(*id);
                }
            }
            std::sort(current_batch.begin(), current_batch.end());
            std::vector<std::string> seen_sorted(seen_ids.begin(), seen_ids.end());
            std::sort(seen_sorted.begin(), seen_sorted.end());
            if (!current_batch.empty() && current_batch == seen_sorted) {
                std::string message = "TikTok API keeps sending the same page";
                if (session.known_device_id()) {
                    throw ExtractorError(
                        message + ". Try again with a different device_id", true);
                }
                if (attempt >= 1) throw ExtractorError(message, true);
                session.reset_device_id();
                warn(ctx, message +
                              ". Taking measures to avoid an infinite loop");
                continue;
            }
            break;
        }
        const Value* item_list = jget(response, "itemList");
        std::optional<long long> last_create;
        if (item_list && item_list->is_array()) {
            for (const auto& video : item_list->as_array()) {
                auto video_id = jstr_or_num(video, "id");
                if (!video_id || video_id->empty()) continue;
                if (const Value* ct = jget(video, "createTime");
                    ct && ct->is_number())
                    last_create = static_cast<long long>(ct->as_number() * 1000);
                if (seen_ids.count(*video_id)) continue;
                seen_ids.insert(*video_id);
                std::string webpage_url = tt_create_url(display_id, *video_id);
                Value extra = session.parse_aweme_video_web(video, webpage_url,
                                                            *video_id, true);
                entries.as_array().push_back(
                    url_result(webpage_url, std::string("TikTok"), std::nullopt,
                               std::nullopt, false, extra));
            }
        }
        long long old_cursor = cursor;
        cursor = last_create.value_or(0);
        if (cursor == 0 || old_cursor == cursor) cursor = old_cursor - 7LL * 86400000LL;
        const Value* has_more = jget(response, "hasMorePrevious");
        if (cursor < 1472706000000LL || !(has_more && has_more->truthy())) break;
        if (fail_early && seen_ids.empty()) {
            raise_login_required(
                "This user's account is likely either private or all of their "
                "videos are private. Log into an account that has access");
        }
    }
    return playlist_result(entries, sec_uid,
                           user_name.empty() ? std::nullopt
                                             : std::optional<std::string>(user_name));
IE_END

// TikTokBaseListIE._entries, shared by Sound / Effect / Tag.
Value tt_base_list_entries(TikTokSession& session, const std::string& endpoint,
                           const std::string& query_name, const std::string& list_id,
                           const std::string& display_id) {
    Value entries = Value::array({});
    std::map<std::string, std::string> query = {
        {query_name, list_id},
        {"cursor", "0"},
        {"count", "20"},
        {"type", "5"},
        {"device_id", session.device_id()},
    };
    for (;;) {
        auto post_list = session.call_api(endpoint, display_id, query);
        Value list = post_list ? *post_list : Value::object({});
        if (const Value* aweme_list = jget(list, "aweme_list");
            aweme_list && aweme_list->is_array()) {
            for (const auto& video : aweme_list->as_array()) {
                Value entry = session.parse_aweme_video_app(video);
                std::string aweme_id = jstr_or_num(video, "aweme_id").value_or("");
                entry.set("extractor_key", Value("TikTok"));
                entry.set("extractor", Value("TikTok"));
                entry.set("webpage_url",
                          Value("https://tiktok.com/@_/video/" + aweme_id));
                entries.as_array().push_back(entry);
            }
        }
        const Value* has_more = jget(list, "has_more");
        if (!(has_more && has_more->truthy())) break;
        // Python indexes post_list['cursor'] (KeyError stops the
        // loop); a missing/unchanged cursor must not spin forever
        // in this eager port.
        auto next_cursor = jstr_or_num(list, "cursor");
        if (!next_cursor || *next_cursor == query["cursor"])
            throw ExtractorError("Unable to extract cursor", true, "",
                                 display_id);
        query["cursor"] = *next_cursor;
    }
    return entries;
}

IE_CLASS_WORKING(TikTokSoundIE, "TikTokSound",
                 R"RE(https?://(?:www\.)?tiktok\.com/music/[\w\.-]+-(?P<id>[\d]+)[/?#&]?)RE",
                 false)
    TikTokSession session(ctx);
    std::string list_id = match_id(url).value_or("");
    return playlist_result(
        tt_base_list_entries(session, "music/aweme", "music_id", list_id, list_id),
        list_id);
IE_END

IE_CLASS_WORKING(TikTokEffectIE, "TikTokEffect",
                 R"RE(https?://(?:www\.)?tiktok\.com/sticker/[\w\.-]+-(?P<id>[\d]+)[/?#&]?)RE",
                 false)
    TikTokSession session(ctx);
    std::string list_id = match_id(url).value_or("");
    return playlist_result(
        tt_base_list_entries(session, "sticker/aweme", "sticker_id", list_id, list_id),
        list_id);
IE_END

IE_CLASS_WORKING(TikTokTagIE, "TikTokTag",
                 R"RE(https?://(?:www\.)?tiktok\.com/tag/(?P<id>[^/?#&]+))RE", false)
    TikTokSession session(ctx);
    std::string display_id = match_id(url).value_or("");
    auto webpage = ctx.webpage(
        url, display_id, true, std::nullopt, {},
        {{"User-Agent",
          "facebookexternalhit/1.1 (+http://www.facebook.com/externalhit_uatext.php)"}});
    if (!webpage) throw ExtractorError("Unable to download webpage");
    auto tag_id = rx_opt(ctx, {R"RE(snssdk\d*://challenge/detail/(\d+))RE"}, *webpage,
                         "tag ID");
    // rx_opt returns group 1 via search_regex when present; fall back to
    // extracting the digits from the whole match.
    if (tag_id && !std::all_of(tag_id->begin(), tag_id->end(),
                               [](unsigned char c) { return std::isdigit(c); })) {
        size_t slash = tag_id->rfind('/');
        if (slash != std::string::npos) tag_id = tag_id->substr(slash + 1);
    }
    if (!tag_id) throw RegexNotFoundError("Unable to extract tag ID");
    return playlist_result(tt_base_list_entries(session, "challenge/aweme", "ch_id",
                                                *tag_id, display_id),
                           tag_id, display_id);
IE_END

IE_CLASS(TikTokCollectionIE, "TikTokCollection",
         R"RE(https?://www\.tiktok\.com/@(?P<user_id>[\w.-]+)/collection/(?P<title>[^/?#]+)-(?P<id>\d+)/?(?:[?#]|$))RE")
    auto [named, groups] = match_valid_url(url);
    std::string collection_id = named["id"];
    std::string title = named["title"];
    std::string user_name = named["user_id"];
    TikTokSession session(ctx);
    Value entries = Value::array({});
    long long cursor = 0;
    const long long page_count = 30;
    for (;;) {
        std::map<std::string, std::string> query = {
            {"aid", "1988"},
            {"collectionId", collection_id},
            {"count", std::to_string(page_count)},
            {"cursor", std::to_string(cursor)},
            {"sourceType", "113"},
        };
        auto response = ctx.json("https://www.tiktok.com/api/collection/item_list/",
                                 collection_id, true, std::nullopt, query);
        Value resp = response ? *response : Value::object({});
        if (const Value* item_list = jget(resp, "itemList");
            item_list && item_list->is_array()) {
            for (const auto& video : item_list->as_array()) {
                auto video_id = jstr_or_num(video, "id");
                if (!video_id || video_id->empty()) continue;
                std::string author = "_";
                if (const Value* author_obj = jget(video, "author")) {
                    for (const char* field : {"uniqueId", "secUid", "id"}) {
                        if (auto v = jstr(*author_obj, field)) {
                            author = *v;
                            break;
                        }
                    }
                }
                std::string webpage_url = tt_create_url(author, *video_id);
                Value extra = session.parse_aweme_video_web(video, webpage_url,
                                                            *video_id, true);
                entries.as_array().push_back(
                    url_result(webpage_url, std::string("TikTok"), std::nullopt,
                               std::nullopt, false, extra));
            }
        }
        const Value* has_more = jget(resp, "hasMore");
        if (!(has_more && has_more->truthy())) break;
        cursor += page_count;
    }
    return playlist_result(entries, collection_id, user_name + "-" + title);
IE_END

IE_CLASS(DouyinIE, "Douyin",
         R"RE(https?://(?:www\.)?douyin\.com/video/(?P<id>[0-9]+))RE")
    std::string video_id = match_id(url).value_or("");
    TikTokSession session(ctx);
    session.uploader_url_format = "https://www.douyin.com/user/%s";
    session.webpage_host = "https://www.douyin.com/";
    auto response = download_json(
        ctx.fetch, "https://www.douyin.com/aweme/v1/web/aweme/detail/", video_id,
        std::string("Failed to download web detail JSON"), false, std::nullopt, {},
        {{"aweme_id", video_id}}, nullptr, ctx.warn);
    const Value* detail = response ? jget(*response, "aweme_detail") : nullptr;
    if (!detail || !detail->is_object() || !detail->truthy()) {
        // TODO(upstream): verification challenge signature cookies.
        // Deviation: no cookie jar, so expected=true always.
        throw ExtractorError("Fresh cookies (not necessarily logged in) are needed",
                             true);
    }
    return session.parse_aweme_video_app(*detail);
IE_END

IE_CLASS(TikTokVMIE, "TikTokVM",
         R"RE(https?://(?:(?:vm|vt)\.tiktok\.com|(?:www\.)tiktok\.com/t)/(?P<id>\w+))RE")
    std::string video_id = match_id(url).value_or("");
    auto res = request_webpage(ctx.fetch, url, video_id, std::nullopt, true,
                               std::nullopt,
                               {{"User-Agent", "facebookexternalhit/1.1"}}, {});
    if (!res) throw ExtractorError("Unable to download webpage");
    if (suitable(res->final_url)) throw UnsupportedError(res->final_url);
    return url_result(res->final_url);
IE_END

IE_CLASS(TikTokLiveIE, "TikTokLive",
         R"RE(https?://(?:(?:www\.)?tiktok\.com/@(?P<uploader>[\w.-]+)/live|m\.tiktok\.com/share/live/(?P<id>\d+)))RE")
    auto [named, groups] = match_valid_url(url);
    std::optional<std::string> uploader, room_id;
    if (auto it = named.find("uploader"); it != named.end()) uploader = it->second;
    if (auto it = named.find("id"); it != named.end()) room_id = it->second;
    TikTokSession session(ctx);
    if (!room_id) {
        std::string user_url = "https://www.tiktok.com/@" + uploader.value_or("");
        auto webpage = ctx.webpage(user_url, uploader, true, std::nullopt, {},
                                   blockbuster_headers());
        if (!webpage) throw ExtractorError("Unable to download webpage");
        Value universal = session.get_universal_data(*webpage, uploader.value_or(""));
        const Value* detail = jget(universal, "webapp.user-detail");
        const Value* user_info = detail ? jget(*detail, "userInfo") : nullptr;
        const Value* user = user_info ? jget(*user_info, "user") : nullptr;
        if (user) room_id = jstr(*user, "roomId");
        if (room_id && room_id->empty()) room_id.reset();
    }
    if (!uploader || !room_id) {
        auto webpage = ctx.webpage(url, uploader ? uploader : room_id, !room_id);
        if (webpage) {
            Value data = session.get_sigi_state(*webpage,
                                                uploader.value_or(room_id.value_or("")));
            auto sigi_field = [&data](const std::string& field) {
                const Value* live_room = jget(data, "LiveRoom");
                const Value* info = live_room ? jget(*live_room, "liveRoomUserInfo")
                                              : nullptr;
                const Value* user = info ? jget(*info, "user") : nullptr;
                if (user) {
                    if (auto v = jstr(*user, field)) return v;
                }
                const Value* module = jget(data, "UserModule");
                const Value* users = module ? jget(*module, "users") : nullptr;
                if (users && users->is_object()) {
                    for (const auto& [k, v] : users->as_object()) {
                        if (auto field_v = jstr(v, field)) return field_v;
                    }
                }
                if (users && users->is_array()) {
                    for (const auto& v : users->as_array()) {
                        if (auto field_v = jstr(v, field)) return field_v;
                    }
                }
                return std::optional<std::string>();
            };
            if (!room_id) room_id = sigi_field("roomId");
            if (!uploader) uploader = sigi_field("uniqueId");
        }
    }
    if (!room_id) throw UserNotLive(uploader.value_or(""));

    auto call_live_api = [&](const std::string& api_url, const std::string& param,
                             const std::string& key) {
        auto response = download_json(ctx.fetch, api_url, room_id, std::nullopt,
                                      false, std::nullopt, {},
                                      {{"aid", "1988"}, {param, *room_id}},
                                      nullptr, ctx.warn);
        Value info = Value::object({});
        if (response) {
            const Value* inner = jget(*response, key);
            if (inner && inner->is_object()) info = *inner;
        }
        if (jint_key(info, "status").value_or(0) == 2) return info;
        if (!uploader)
            throw ExtractorError("This livestream has ended", true);
        throw UserNotLive(*uploader);
    };

    Value formats = Value::array({});
    Value live_info = call_live_api("https://webcast.tiktok.com/webcast/room/info",
                                    "room_id", "data");
    auto get_quality = [](const std::string& q) {
        return qualities_quality(
            {"SD1", "ld", "SD2", "sd", "HD1", "hd", "FULL_HD1", "uhd", "ORIGION",
             "origin"},
            q);
    };
    auto parse_inner = [&ctx](const Value* v) {
        if (!v || !v->is_string()) return Value::object({});
        auto parsed = parse_json_ie(v->as_string(), std::nullopt, nullptr, false,
                                    "", false, ctx.warn);
        return parsed && parsed->is_object() ? *parsed : Value::object({});
    };
    const Value* stream_url = jget(live_info, "stream_url");
    const Value* sdk_data = stream_url ? jget(*stream_url, "live_core_sdk_data")
                                       : nullptr;
    const Value* pull_data = sdk_data ? jget(*sdk_data, "pull_data") : nullptr;
    Value stream_data = parse_inner(pull_data ? jget(*pull_data, "stream_data")
                                              : nullptr);
    const Value* stream_map = jget(stream_data, "data");
    if (stream_map && stream_map->is_object()) {
        for (const auto& [quality, stream] : stream_map->as_object()) {
            const Value* main_obj = jget(stream, "main");
            if (!main_obj) continue;
            Value sdk_params = parse_inner(jget(*main_obj, "sdk_params"));
            Value sdk_out = Value::object({});
            set_traversed_str(sdk_out, "vcodec", jstr(sdk_params, "VCodec"));
            set_traversed_ll(sdk_out, "tbr", jint_key(sdk_params, "vbitrate", 1000));
            if (auto resolution = jstr(sdk_params, "resolution")) {
                auto matched = rx_opt(
                    ctx, {R"RE((?i)\d+x\d+|\d+p)RE"}, *resolution, "resolution");
                if (matched) sdk_out.set("resolution", Value(lower_str(*matched)));
            }
            auto flv_url = jstr(*main_obj, "flv");
            if (flv_url && url_or_none(*flv_url)) {
                Value fmt = Value::object({});
                fmt.set("url", Value(*flv_url));
                fmt.set("ext", Value("flv"));
                fmt.set("format_id", Value("flv-" + quality));
                fmt.set("quality", Value(static_cast<double>(get_quality(quality))));
                for (const auto& [k, v] : sdk_out.as_object()) fmt.set(k, v);
                formats.as_array().push_back(fmt);
            }
            auto hls_url = jstr(*main_obj, "hls");
            if (hls_url && url_or_none(*hls_url)) {
                Value fmt = Value::object({});
                fmt.set("url", Value(*hls_url));
                fmt.set("ext", Value("mp4"));
                fmt.set("protocol", Value("m3u8_native"));
                fmt.set("format_id", Value("hls-" + quality));
                fmt.set("quality", Value(static_cast<double>(get_quality(quality))));
                for (const auto& [k, v] : sdk_out.as_object()) fmt.set(k, v);
                formats.as_array().push_back(fmt);
            }
        }
    }
    auto get_vcodec = [&](const std::vector<std::string>& keys) {
        const Value* node = jget(live_info, "stream_url");
        for (const auto& key : keys) {
            if (!node) return std::optional<std::string>();
            node = jget(*node, key);
        }
        Value params = parse_inner(node);
        return jstr(params, "VCodec");
    };
    for (const char* stream : {"hls", "rtmp"}) {
        const Value* su = jget(live_info, "stream_url");
        auto stream_url_v =
            su ? jstr(*su, std::string(stream) + "_pull_url") : std::nullopt;
        if (!stream_url_v || !url_or_none(*stream_url_v)) continue;
        Value fmt = Value::object({});
        fmt.set("url", Value(*stream_url_v));
        fmt.set("ext", Value(std::string(stream) == "hls" ? "mp4" : "flv"));
        fmt.set("protocol",
                Value(std::string(stream) == "hls" ? "m3u8_native" : "https"));
        fmt.set("format_id", Value(std::string(stream) + "-pull"));
        fmt.set("vcodec",
                str_or_null(get_vcodec({std::string(stream) + "_pull_url_params"})));
        fmt.set("quality", Value(static_cast<double>(get_quality("ORIGION"))));
        formats.as_array().push_back(fmt);
    }
    if (const Value* su = jget(live_info, "stream_url")) {
        if (const Value* flv_pull = jget(*su, "flv_pull_url");
            flv_pull && flv_pull->is_object()) {
            for (const auto& [f_id, f_url] : flv_pull->as_object()) {
                if (!f_url.is_string() || !url_or_none(f_url.as_string())) continue;
                Value fmt = Value::object({});
                fmt.set("url", f_url);
                fmt.set("ext", Value("flv"));
                fmt.set("format_id", Value(lower_str("flv-" + f_id)));
                fmt.set("vcodec",
                        str_or_null(get_vcodec({"flv_pull_url_params", f_id})));
                fmt.set("quality",
                        Value(static_cast<double>(get_quality(f_id))));
                formats.as_array().push_back(fmt);
            }
        }
    }
    bool has_mp4 = false;
    for (const auto& fmt : formats.as_array()) {
        if (jstr(fmt, "ext").value_or("") == "mp4") has_mp4 = true;
    }
    if (!has_mp4) {
        Value fallback = call_live_api("https://www.tiktok.com/api/live/detail/",
                                       "roomID", "LiveRoomInfo");
        // merge_dicts(live_info, fallback): live_info wins on conflicts.
        for (const auto& [k, v] : fallback.as_object()) {
            if (!live_info.contains(k)) live_info.set(k, v);
        }
        auto live_url = jstr(live_info, "liveUrl");
        if (live_url && url_or_none(*live_url)) {
            Value fmt = Value::object({});
            fmt.set("url", Value(*live_url));
            fmt.set("ext", Value("mp4"));
            fmt.set("protocol", Value("m3u8_native"));
            fmt.set("format_id", Value("hls-fallback"));
            fmt.set("vcodec", Value("h264"));
            fmt.set("quality", Value(static_cast<double>(get_quality("origin"))));
            formats.as_array().push_back(fmt);
        }
    }
    if (!uploader) {
        if (const Value* owner_info = jget(live_info, "ownerInfo"))
            uploader = jstr(*owner_info, "uniqueId");
    }
    if (!uploader) {
        if (const Value* owner = jget(live_info, "owner"))
            uploader = jstr(*owner, "display_id");
    }
    Value info = Value::object({});
    info.set("id", Value(*room_id));
    info.set("uploader", str_or_null(uploader));
    Value author_for_url = Value::object({});
    if (uploader) author_for_url.set("uploader", Value(*uploader));
    auto uploader_url = tt_format_uploader_url(author_for_url, {"uploader"},
                                               kTikTokUploaderUrlFormat);
    info.set("uploader_url",
             (uploader_url && !uploader_url->empty()) ? Value(*uploader_url)
                                                      : Value());
    info.set("is_live", Value(true));
    info.set("formats", formats);
    info.set("_format_sort_fields",
             Value::array({Value("quality"), Value("ext")}));
    set_traversed(info, "title", jval_or_null(jget(live_info, "title")));
    const Value* owner_info = jget(live_info, "ownerInfo");
    const Value* owner = jget(live_info, "owner");
    const Value* owner_id_obj = owner_info ? owner_info : owner;
    if (owner_id_obj) {
        const Value* id_v = jget(*owner_id_obj, "id");
        if (id_v) set_traversed_str(info, "uploader_id", str_or_none(*id_v));
        set_traversed_str(info, "creator", jstr(*owner_id_obj, "nickname"));
    }
    std::optional<long long> viewers = jint_key(live_info, "user_count");
    if (!viewers) {
        const Value* stats = jget(live_info, "liveRoomStats");
        if (stats) viewers = jint_key(*stats, "userCount");
    }
    set_traversed_ll(info, "concurrent_view_count", viewers);
    return info;
IE_END

// =====================================================================
// CBC (cbc.py)
// =====================================================================

std::string strip_query(const std::string& url) {
    // Python update_url(url, query=None)
    size_t q = url.find('?');
    size_t h = url.find('#');
    size_t cut = std::min(q == std::string::npos ? url.size() : q,
                          h == std::string::npos ? url.size() : h);
    return url.substr(0, cut);
}

Value cbc_extract_player_init(ExtractContext& ctx, const std::string& player_init,
                              const std::string& display_id) {
    auto parsed = parse_json_ie(player_init, display_id,
                                [](const std::string& s) { return js_to_json(s); },
                                true, "", false, ctx.warn);
    Value player_info = parsed ? *parsed : Value::object({});
    auto media_id = jstr_or_num(player_info, "mediaId");
    if (!media_id || media_id->empty()) {
        std::string clip_id = jstr_or_num(player_info, "clipId").value_or("");
        auto feed = download_json(
            ctx.fetch,
            "http://tpfeed.cbc.ca/f/ExhSPC/vms_5akSXx4Ng_Zn?byCustomValue="
            "{:mpsReleases}{" +
                clip_id + "}",
            clip_id, std::nullopt, false, std::nullopt, {}, {}, nullptr, ctx.warn);
        if (feed) {
            const Value* entries = jget(*feed, "entries");
            if (entries && entries->is_array() && !entries->as_array().empty()) {
                media_id = jstr(entries->as_array()[0], "guid");
            }
        }
        if (!media_id || media_id->empty()) {
            auto tp_feed = ctx.json(
                "http://feed.theplatform.com/f/h9dtGB/punlNGjMlc1F?fields=id&"
                "byContent=byReleases%3DbyId%253D" +
                    clip_id,
                clip_id);
            const Value* entries = tp_feed ? jget(*tp_feed, "entries") : nullptr;
            std::string entry_id;
            if (entries && entries->is_array() && !entries->as_array().empty())
                entry_id = jstr(entries->as_array()[0], "id").value_or("");
            auto parts = split_char(entry_id, '/');
            media_id = parts.empty() ? "" : parts.back();
        }
    }
    return url_result("cbcplayer:" + *media_id, std::string("CBCPlayer"), media_id);
}

// Python's (?!player/|listen/|i/caffeine/syndicate/) lookahead is
// dropped (PyRegex has no lookahead); CBCPlayer / CBCPlayerPlaylist /
// CBCListen are registered before CBC so dispatch stays equivalent.
IE_CLASS(CBCIE, "CBC",
         R"RE(https?://(?:www\.)?cbc\.ca/(?:[^/?#]+/)+(?P<id>[^/?#]+))RE")
    std::string display_id = match_id(url).value_or("");
    auto webpage = ctx.webpage(url, display_id);
    if (!webpage) throw ExtractorError("Unable to download webpage");
    auto title = og_search_title(*webpage, nonfatal_opts(ctx));
    if (!title) {
        title = html_search_meta({"twitter:title"}, *webpage, "title",
                                 nonfatal_opts(ctx));
    }
    if (!title) title = html_extract_title(*webpage, "title", nonfatal_opts(ctx));
    if (title) {
        // Python: strip a trailing "| CBC ..." / "- CBC ..." suffix.
        auto cleaned = rx_opt(
            ctx, {R"RE(^(?P<title>.+?)(?:\s*[|–-]\s*CBC.*)?$)RE"}, *title,
            "cleaned title");
        // rx_opt may return the whole match; prefer the named group.
        SearchOpts o = nonfatal_opts(ctx);
        auto group = search_regex_group(
            {R"RE(^(?P<title>.+?)(?:\s*[|–-]\s*CBC.*)?$)RE"}, *title,
            "cleaned title", "title", o);
        if (group && group->is_string()) title = group->as_string();
        else if (cleaned) title = cleaned;
    }
    Value data = search_json(R"RE(window\.__INITIAL_STATE__\s*=)RE", *webpage,
                             "initial state", display_id, "", R"RE({(?s:.+)})RE",
                             false, Value::object({}),
                             [](const std::string& s) { return js_to_json(s); },
                             ctx.warn);
    Value entries = Value::array({});
    for (const auto& match :
         findall_regex(R"RE(CBC\.APP\.Caffeine\.initInstance\(({.+?})\);)RE", *webpage)) {
        if (match.size() > 1)
            entries.as_array().push_back(
                cbc_extract_player_init(ctx, match[1], display_id));
    }
    std::vector<std::string> media_ids;
    for (const char* pattern :
         {R"RE(<iframe[^>]+src="[^"]+?mediaId=(\d+)")RE",
          R"RE(<div[^>]+\bid=["']player-(\d+))RE",
          R"RE(guid["']\s*:\s*["'](\d+))RE"}) {
        for (const auto& match : findall_regex(pattern, *webpage)) {
            if (match.size() > 1) media_ids.push_back(match[1]);
        }
    }
    // detail.content.body[].content[] polopoly_media sourceId
    const Value* detail = jget(data, "detail");
    const Value* content = detail ? jget(*detail, "content") : nullptr;
    const Value* body = content ? jget(*content, "body") : nullptr;
    if (body && body->is_array()) {
        for (const auto& block : body->as_array()) {
            const Value* inner = jget(block, "content");
            if (!inner || !inner->is_array()) continue;
            for (const auto& item : inner->as_array()) {
                if (jstr(item, "type").value_or("") != "polopoly_media") continue;
                const Value* item_content = jget(item, "content");
                if (item_content) {
                    if (auto source_id = jstr_or_num(*item_content, "sourceId"))
                        media_ids.push_back(*source_id);
                }
            }
        }
    }
    const Value* app = jget(data, "app");
    if (app) {
        if (auto content_id = jstr(*app, "contentId")) media_ids.push_back(*content_id);
    }
    for (const auto& media_id : ordered_set(media_ids)) {
        entries.as_array().push_back(url_result("cbcplayer:" + media_id,
                                                std::string("CBCPlayer"), media_id));
    }
    std::optional<std::string> clean_title;
    if (title) {
        std::string trimmed = trim_ws(*title);
        if (!trimmed.empty()) clean_title = trimmed;
    }
    return playlist_result(entries, display_id, clean_title,
                           og_search_description(*webpage, nonfatal_opts(ctx)));
IE_END

std::optional<std::string> cbc_parse_param(const Value& asset_data,
                                           const std::string& name) {
    const Value* params = jget(asset_data, "params");
    if (!params || !params->is_array()) return std::nullopt;
    for (const auto& param : params->as_array()) {
        if (jstr(param, "name").value_or("") == name) return jstr(param, "value");
    }
    return std::nullopt;
}

IE_CLASS(CBCPlayerIE, "CBCPlayer",
         R"RE((?:cbcplayer:|https?://(?:www\.)?cbc\.ca/(?:player/play/(?:video/)?|i/caffeine/syndicate/\?mediaId=))(?P<id>(?:\d\.)?\d+))RE")
    std::string video_id = match_id(url).value_or("");
    auto webpage = ctx.webpage("https://www.cbc.ca/player/play/" + video_id, video_id);
    if (!webpage) throw ExtractorError("Unable to download webpage");
    Value state = search_json(R"RE(window\.__INITIAL_STATE__\s*=)RE", *webpage,
                              "initial state", video_id, "", R"RE({(?s:.+)})RE",
                              true, std::nullopt,
                              [](const std::string& s) { return js_to_json(s); },
                              ctx.warn);
    const Value* video = jget(state, "video");
    const Value* clip = video ? jget(*video, "currentClip") : nullptr;
    if (!clip || !clip->is_object())
        throw ExtractorError("Unable to extract current clip");
    Value data = *clip;
    const Value* media_ptr = jget(data, "media");
    Value media = media_ptr && media_ptr->is_object() ? *media_ptr
                                                      : Value::object({});
    std::vector<Value> assets;
    if (const Value* asset_list = jget(media, "assets");
        asset_list && asset_list->is_array()) {
        for (const auto& asset : asset_list->as_array()) {
            auto key = jstr(asset, "key");
            auto type = jstr(asset, "type");
            if (key && url_or_none(*key) && type && !type->empty())
                assets.push_back(asset);
        }
    }
    if (assets.empty()) {
        if (auto media_id = jstr(data, "mediaId")) {
            // XXX(upstream): deprecated ThePlatform fallback.
            Value info = Value::object({});
            info.set("_type", Value("url_transparent"));
            info.set("ie_key", Value("ThePlatform"));
            info.set("url",
                     Value(smuggle_url(
                         "http://link.theplatform.com/s/ExhSPC/media/guid/"
                         "2655402169/" +
                             *media_id + "?mbr=true&formats=MPEG4,FLV,MP3",
                         Value::object({{"force_smil_url", Value(true)}}))));
            info.set("id", Value(*media_id));
            info.set("_format_sort_fields",
                     Value::array({Value("res"), Value("proto")}));
            return info;
        }
    }
    bool is_live = jstr(media, "streamType").value_or("") == "Live";
    Value formats = Value::array({});
    Value subtitles = Value::object({});
    if (const Value* tracks = jget(media, "textTracks");
        tracks && tracks->is_array()) {
        for (const auto& sub : tracks->as_array()) {
            auto src = jstr(sub, "src");
            if (!src || !url_or_none(*src)) continue;
            std::string lang = jstr(sub, "language").value_or("und");
            if (lang.empty()) lang = "und";
            Value entry = Value::object({});
            entry.set("url", Value(*src));
            entry.set("name", str_or_null(jstr(sub, "label")));
            if (!subtitles.contains(lang)) subtitles.set(lang, Value::array({}));
            subtitles.find(lang)->as_array().push_back(entry);
        }
    }
    for (const auto& asset : assets) {
        std::string asset_key = jstr(asset, "key").value_or("");
        std::string asset_type = jstr(asset, "type").value_or("");
        if (asset_type != "medianet") {
            warn(ctx, "Skipping unsupported asset type \"" + asset_type + "\": " +
                          asset_key);
            continue;
        }
        auto asset_data = ctx.json(asset_key, video_id);
        if (!asset_data) throw ExtractorError("Unable to download asset JSON");
        auto ext = mimetype2ext(cbc_parse_param(*asset_data, "contentType"));
        std::string asset_url = jstr(*asset_data, "url").value_or("");
        if (ext && *ext == "m3u8") {
            M3u8Opts opts;
            opts.ext = "mp4";
            opts.m3u8_id = "hls";
            opts.live = is_live;
            auto [fmts, subs] = ctx.m3u8_formats_and_subtitles(asset_url, video_id,
                                                               opts);
            for (const auto& fmt : fmts) formats.as_array().push_back(fmt);
            if (!subtitles.truthy()) {
                subtitles = merge_subtitles({subs}, subtitles);
            }
            if (is_live || fmts.empty()) continue;
            // Direct https mp4 derived from the best variant URL.
            const Value* best = nullptr;
            double best_tbr = -1;
            for (const auto& fmt : fmts) {
                auto vcodec = jstr(fmt, "vcodec");
                const Value* tbr = jget(fmt, "tbr");
                if (vcodec && *vcodec != "none" && tbr && tbr->is_number() &&
                    tbr->as_number() != 0 && tbr->as_number() > best_tbr) {
                    best_tbr = tbr->as_number();
                    best = &fmt;
                }
            }
            if (!best) continue;
            std::string best_url = jstr(*best, "url").value_or("");
            auto base_url = rx_opt(ctx, {R"RE((https?://[^?#]+?/)hdntl=)RE"}, best_url,
                                   "base url");
            if (base_url && !contains(*base_url, "hdntl=")) {
                // rx_opt returns group 1 when present; nothing to fix.
            } else if (base_url) {
                size_t pos = base_url->find("hdntl=");
                if (pos != std::string::npos) base_url = base_url->substr(0, pos);
            }
            if (!base_url || contains(*base_url, "/live/")) continue;
            std::string mp4_url =
                *base_url + replace_extension(url_basename(best_url), "mp4");
            auto head = request_webpage(ctx.fetch, mp4_url, video_id, std::nullopt,
                                        false);
            if (head) {
                Value fmt = best->deep_copy();
                fmt.set("url", Value(mp4_url));
                fmt.set("format_id", Value("https-mp4"));
                fmt.set("protocol", Value("https"));
                fmt.set("manifest_url", Value());
                fmt.set("acodec", Value());
                formats.as_array().push_back(fmt);
            }
        } else {
            Value fmt = Value::object({});
            fmt.set("url", Value(asset_url));
            fmt.set("ext", str_or_null(ext));
            fmt.set("vcodec",
                    cbc_parse_param(*asset_data, "mediaType").value_or("") == "audio"
                        ? Value("none")
                        : Value());
            formats.as_array().push_back(fmt);
        }
    }
    Value chapters = Value::array({});
    if (const Value* chapter_list = jget(media, "chapters");
        chapter_list && chapter_list->is_array()) {
        for (const auto& chapter : chapter_list->as_array()) {
            const Value* start = jget(chapter, "startTime");
            // Python lambda: float(v['startTime']) is not None
            bool ok = false;
            if (start && start->is_number()) ok = true;
            if (start && start->is_string()) {
                ok = float_or_none(*start).has_value();
            }
            if (!ok) continue;
            Value entry = Value::object({});
            auto start_time = start ? float_or_none(*start, 1000) : std::nullopt;
            const Value* end = jget(chapter, "endTime");
            auto end_time = end ? float_or_none(*end, 1000) : std::nullopt;
            if (start_time) entry.set("start_time", Value(*start_time));
            if (end_time) entry.set("end_time", Value(*end_time));
            set_traversed_str(entry, "title", jstr(chapter, "name"));
            chapters.as_array().push_back(entry);
        }
    }
    if (chapters.as_array().size() == 1) {
        const Value& only = chapters.as_array()[0];
        auto start = jget(only, "start_time");
        auto end = jget(only, "end_time");
        bool pointless = !(start && start->truthy()) && !(end && end->truthy());
        if (pointless) chapters = Value::array({});
    }
    Value info = Value::object({});
    set_traversed_str(info, "title", jstr(data, "title"));
    if (auto desc = jstr(data, "description"))
        info.set("description", Value(trim_ws(*desc)));
    if (const Value* image = jget(data, "image")) {
        if (auto image_url = jstr(*image, "url")) {
            if (url_or_none(*image_url))
                info.set("thumbnail", Value(strip_query(*image_url)));
        }
    }
    if (const Value* published = jget(data, "publishedAt")) {
        if (auto ts = float_or_none(*published, 1000))
            info.set("timestamp", Value(*ts));
    }
    set_traversed_str(info, "media_type", jstr(media, "clipType"));
    set_traversed_str(info, "series", jstr(data, "showName"));
    set_traversed_ll(info, "season_number", jint_key(media, "season"));
    if (!is_live) {
        if (const Value* duration = jget(media, "duration")) {
            if (auto d = float_or_none(*duration)) info.set("duration", Value(*d));
        }
    }
    set_traversed_str(info, "location", jstr(media, "region"));
    if (const Value* tags = jget(data, "tags"); tags && tags->is_array()) {
        Value tag_list = Value::array({});
        for (const auto& tag : tags->as_array()) {
            if (auto name = jstr(tag, "name")) tag_list.as_array().push_back(Value(*name));
        }
        if (!tag_list.as_array().empty()) info.set("tags", tag_list);
    }
    if (const Value* genre = jget(media, "genre")) {
        // Upstream quirk: ('media', 'genre', all) wraps the list.
        if (genre->truthy()) {
            Value genres = Value::array({});
            genres.as_array().push_back(*genre);
            info.set("genres", genres);
        }
    }
    if (const Value* categories = jget(data, "categories");
        categories && categories->is_array()) {
        Value category_list = Value::array({});
        for (const auto& category : categories->as_array()) {
            if (auto name = jstr(category, "name"))
                category_list.as_array().push_back(Value(*name));
        }
        if (!category_list.as_array().empty()) info.set("categories", category_list);
    }
    info.set("id", Value(video_id));
    info.set("formats", formats);
    info.set("subtitles", subtitles);
    info.set("chapters", chapters);
    info.set("is_live", Value(is_live));
    return info;
IE_END

// Python's (?!play/) lookahead dropped (no lookahead in PyRegex);
// CBCPlayer is registered first and claims player/play/ URLs.
IE_CLASS(CBCPlayerPlaylistIE, "CBCPlayerPlaylist",
         R"RE(https?://(?:www\.)?cbc\.ca/(?:player/)(?P<id>[^?#]+))RE")
    std::string playlist_id = lower_str(url_unquote(match_id(url).value_or("")));
    auto webpage = ctx.webpage(url, playlist_id);
    if (!webpage) throw ExtractorError("Unable to download webpage");
    Value json_content = search_json(R"RE(window\.__INITIAL_STATE__\s*=)RE", *webpage,
                                     "initial state", playlist_id, "",
                                     R"RE({(?s:.+)})RE", true, std::nullopt,
                                     nullptr, ctx.warn);
    Value entries = Value::array({});
    const Value* video = jget(json_content, "video");
    const Value* by_category = video ? jget(*video, "clipsByCategory") : nullptr;
    if (by_category && by_category->is_object()) {
        for (const auto& [category, clips] : by_category->as_object()) {
            if (lower_str(category) != playlist_id) continue;
            const Value* items = jget(clips, "items");
            if (!items || !items->is_array()) continue;
            for (const auto& item : items->as_array()) {
                auto video_id = jstr_or_num(item, "id");
                if (!video_id) continue;
                entries.as_array().push_back(url_result(
                    "https://www.cbc.ca/player/play/" + *video_id,
                    std::string("CBCPlayer")));
            }
        }
    }
    return playlist_result(entries, playlist_id);
IE_END

// CBCGemBaseIE helpers.
Value cbc_gem_call_show_api(ExtractContext& ctx, const std::string& item_id,
                            const std::optional<std::string>& display_id = std::nullopt) {
    auto response = ctx.json(
        "https://services.radio-canada.ca/ott/catalog/v2/gem/show/" + item_id,
        display_id.value_or(item_id), true, std::nullopt, {{"device", "web"}});
    if (!response) throw ExtractorError("Unable to download show JSON");
    return *response;
}
Value cbc_gem_call_media_api(ExtractContext& ctx, const std::string& media_id,
                             const std::string& app_code = "gem",
                             const std::optional<std::string>& display_id = std::nullopt,
                             const std::map<std::string, std::string>& headers = {}) {
    std::map<std::string, std::string> query = {
        {"appCode", app_code},
        {"connectionType", "hd"},
        {"deviceType", "ipad"},
        {"multibitrate", "true"},
        {"output", "json"},
        {"tech", "hls"},
        {"manifestVersion", "2"},
        {"manifestType", "desktop"},
        {"idMedia", media_id},
    };
    auto response = download_json(
        ctx.fetch, "https://services.radio-canada.ca/media/validation/v2/",
        display_id.value_or(media_id), std::nullopt, true, std::nullopt, headers,
        query, nullptr, ctx.warn);
    if (!response) throw ExtractorError("Unable to download media JSON");
    Value media_data = *response;
    auto error_code = jint_key(media_data, "errorCode");
    if (error_code && *error_code == 1) {
        throw GeoRestrictedError(
            "This video is not available from your location due to geo restriction",
            {"CA"});
    }
    if (error_code && *error_code == 35) {
        raise_login_required("This video is only available for registered users");
    }
    if (!error_code || *error_code != 0) {
        std::string message = join_nonempty(
            {error_code ? std::optional<std::string>(std::to_string(*error_code))
                        : std::nullopt,
             jstr(media_data, "message")},
            " - ");
        throw ExtractorError("gem.cbc.ca said: " + message);
    }
    return media_data;
}
Value cbc_gem_extract_item_info(const Value& item_info) {
    std::optional<long long> episode_number;
    auto title = jstr(item_info, "title");
    if (title) {
        SearchOpts o;
        o.fatal = false;
        auto groups = search_regex_groups(
            {R"RE((?P<episode>\d+)\. (?P<title>.+))RE"}, *title, "episode title",
            {"episode", "title"}, o);
        // Python re.match anchors at the start.
        if (groups && groups->is_array() && groups->as_array().size() == 2 &&
            groups->as_array()[0].is_string() && groups->as_array()[1].is_string()) {
            std::string episode = groups->as_array()[0].as_string();
            std::string rest = groups->as_array()[1].as_string();
            if (starts_with(*title, episode + ". ")) {
                episode_number = int_or_none(Value(episode));
                title = rest;
            }
        }
    }
    Value info = Value::object({});
    info.set("episode_number", ll_or_null(episode_number));
    set_traversed_str(info, "id", jstr(item_info, "url"));
    set_traversed_str(info, "episode_id", jstr(item_info, "url"));
    set_traversed_str(info, "description", jstr(item_info, "description"));
    if (const Value* images = jget(item_info, "images")) {
        const Value* card = jget(*images, "card");
        if (card) {
            if (auto image_url = jstr(*card, "url")) {
                if (url_or_none(*image_url))
                    info.set("thumbnail", Value(strip_query(*image_url)));
            }
        }
    }
    set_traversed_ll(info, "episode_number", jint_key(item_info, "episodeNumber"));
    const Value* metadata = jget(item_info, "metadata");
    if (metadata && metadata->is_object()) {
        set_traversed_ll(info, "duration", jint_key(*metadata, "duration"));
        if (auto air_date = jstr(*metadata, "airDate")) {
            if (auto ts = unified_timestamp(*air_date))
                info.set("release_timestamp", Value(static_cast<double>(*ts)));
        }
        if (auto availability_date = jstr(*metadata, "availabilityDate")) {
            if (auto ts = unified_timestamp(*availability_date))
                info.set("timestamp", Value(static_cast<double>(*ts)));
        }
        if (auto rating = jstr(*metadata, "rating")) {
            std::string trimmed = rating->rfind("C", 0) == 0 ? rating->substr(1)
                                                             : *rating;
            if (auto age = parse_age_limit(Value(trimmed)))
                info.set("age_limit", Value(*age));
        }
    }
    info.set("episode", str_or_null(title));
    info.set("title", str_or_null(title));
    return info;
}
// Find content[].lineups[].items[] matching a predicate.
const Value* cbc_gem_find_item(const Value& show_info,
                               const std::string& field,
                               const std::string& wanted) {
    const Value* content = jget(show_info, "content");
    if (!content || !content->is_array()) return nullptr;
    for (const auto& section : content->as_array()) {
        const Value* lineups = jget(section, "lineups");
        if (!lineups || !lineups->is_array()) continue;
        for (const auto& lineup : lineups->as_array()) {
            const Value* items = jget(lineup, "items");
            if (!items || !items->is_array()) continue;
            for (const auto& item : items->as_array()) {
                if (jstr_or_num(item, field).value_or("") == wanted) return &item;
            }
        }
    }
    return nullptr;
}
std::vector<Value> cbc_gem_m3u8_formats(ExtractContext& ctx, const std::string& url,
                                        const std::string& video_id, bool live,
                                        bool with_query) {
    M3u8Opts opts;
    opts.ext = "mp4";
    opts.m3u8_id = "hls";
    opts.live = live;
    std::map<std::string, std::string> query;
    if (with_query) query["manifestType"] = "";
    return extract_m3u8_formats(ctx.fetch, url, video_id, opts, std::nullopt,
                                std::nullopt, {}, query, ctx.warn);
}

IE_CLASS(CBCGemIE, "CBCGem",
         R"RE(https?://gem\.cbc\.ca/(?:media/)?(?P<id>[0-9a-z-]+/s(?P<season>[0-9]+)[a-z][0-9]{2,4})/?(?:[?#]|$))RE")
    auto [named, groups] = match_valid_url(url);
    std::string video_id = named["id"];
    std::string season_number = named["season"];
    Value video_info = cbc_gem_call_show_api(ctx, video_id);
    const Value* item_ptr = cbc_gem_find_item(video_info, "url", video_id);
    if (!item_ptr) throw ExtractorError("Unable to extract item info");
    Value item_info = *item_ptr;
    // Deviation: claims-token login is not ported (no credentials in
    // ExtractContext); headers stay empty like the no-login path.
    std::string media_id = jstr_or_num(item_info, "idMedia").value_or("");
    Value media_data = cbc_gem_call_media_api(ctx, media_id, "gem", video_id);
    std::string m3u8_url = jstr(media_data, "url").value_or("");
    auto fmt_list = cbc_gem_m3u8_formats(ctx, m3u8_url, video_id, false, true);
    Value formats = Value::array({});
    for (const auto& fmt : fmt_list) formats.as_array().push_back(fmt);
    remove_duplicate_formats(formats);
    for (auto& fmt : formats.as_array()) {
        if (jstr(fmt, "vcodec").value_or("") != "none") continue;
        const Value* ext = jget(fmt, "ext");
        if (!ext || ext->is_null()) fmt.set("ext", Value("m4a"));
        const Value* acodec = jget(fmt, "acodec");
        if (!acodec || acodec->is_null()) fmt.set("acodec", Value("mp4a.40.2"));
        std::string format_id = lower_str(jstr(fmt, "format_id").value_or(""));
        if (contains(format_id, "descriptive")) fmt.set("preference", Value(-2));
    }
    Value info = Value::object({});
    info.set("season_number",
             ll_or_null(int_or_none(Value(season_number))));
    set_traversed_str(info, "series", jstr(video_info, "title"));
    if (const Value* structured = jget(video_info, "structuredMetadata")) {
        const Value* part_of = jget(*structured, "partofSeason");
        if (part_of)
            set_traversed_ll(info, "season_number",
                             jint_key(*part_of, "seasonNumber"));
        if (const Value* genre = jget(*structured, "genre");
            genre && genre->is_array()) {
            Value genres = Value::array({});
            for (const auto& g : genre->as_array()) {
                if (g.is_string()) genres.as_array().push_back(g);
            }
            if (!genres.as_array().empty()) info.set("genres", genres);
        }
    }
    Value item = cbc_gem_extract_item_info(item_info);
    for (const auto& [k, v] : item.as_object()) info.set(k, v);
    info.set("id", Value(video_id));
    info.set("episode_id", Value(video_id));
    info.set("formats", formats);
    return info;
IE_END

IE_CLASS(CBCGemPlaylistIE, "CBCGemPlaylist",
         R"RE(https?://gem\.cbc\.ca/(?:media/)?(?P<id>(?P<show>[0-9a-z-]+)/s(?P<season>[0-9]+))/?(?:[?#]|$))RE")
    auto [named, groups] = match_valid_url(url);
    std::string season_id = named["id"];
    std::string show = named["show"];
    long long season = std::atoll(named["season"].c_str());
    Value show_info = cbc_gem_call_show_api(ctx, show, season_id);
    const Value* season_info = nullptr;
    if (const Value* content = jget(show_info, "content");
        content && content->is_array()) {
        for (const auto& section : content->as_array()) {
            const Value* lineups = jget(section, "lineups");
            if (!lineups || !lineups->is_array()) continue;
            for (const auto& lineup : lineups->as_array()) {
                if (jint_key(lineup, "seasonNumber").value_or(-1) == season) {
                    season_info = &lineup;
                    break;
                }
            }
            if (season_info) break;
        }
    }
    if (!season_info) throw ExtractorError("Unable to extract season info");
    Value entries = Value::array({});
    if (const Value* items = jget(*season_info, "items");
        items && items->is_array()) {
        for (const auto& episode : items->as_array()) {
            auto episode_url = jstr(episode, "url");
            if (!episode_url || episode_url->empty()) continue;
            Value extra = cbc_gem_extract_item_info(episode);
            entries.as_array().push_back(url_result(
                "https://gem.cbc.ca/media/" + *episode_url,
                std::string("CBCGem"), std::nullopt, std::nullopt, false, extra));
        }
    }
    Value extra = Value::object({});
    set_traversed_str(extra, "season", jstr(*season_info, "title"));
    set_traversed_ll(extra, "season_number",
                     jint_key(*season_info, "seasonNumber"));
    set_traversed_str(extra, "series", jstr(show_info, "title"));
    return playlist_result(entries, season_id, jstr(*season_info, "title"),
                           std::nullopt, false, extra);
IE_END

IE_CLASS(CBCGemContentIE, "CBCGemContent",
         R"RE(https?://gem\.cbc\.ca/(?P<id>[0-9a-z-]+)/?(?:[?#]|$))RE")
    std::string display_id = match_id(url).value_or("");
    auto webpage = ctx.webpage(url, display_id);
    if (!webpage) throw ExtractorError("Unable to download webpage");
    Value nextjs = search_nextjs_data(*webpage, display_id, true, std::nullopt,
                                      ctx.warn);
    const Value* props = jget(nextjs, "props");
    const Value* page_props = props ? jget(*props, "pageProps") : nullptr;
    const Value* data_ptr = page_props ? jget(*page_props, "data") : nullptr;
    if (!data_ptr || !data_ptr->is_object())
        throw ExtractorError("Unable to extract next.js data");
    Value data = *data_ptr;
    std::string content_type = jstr(data, "contentType").value_or("");
    if (content_type == "Standalone") {
        std::optional<std::string> new_url;
        const Value* header = jget(data, "header");
        const Value* cta = header ? jget(*header, "cta") : nullptr;
        const Value* media = cta ? jget(*cta, "media") : nullptr;
        if (media) {
            if (auto media_url = jstr(*media, "url"))
                new_url = urljoin("https://gem.cbc.ca/", *media_url);
        }
        if (new_url) {
            // CBCGemOlympicsIE.suitable (class defined below).
            auto rx = PyRegex::cached(
                R"RE(https?://gem\.cbc\.ca/(?P<id>(?:[0-9a-z]+-)+[0-9]{5,})/s01e(?P<media_id>[0-9]{5,}))RE");
            RegexMatch m;
            if (rx->search_match(*new_url, m) && m.position() == 0)
                return url_result(*new_url, std::string("CBCGemOlympics"));
        }
        return url_result("https://gem.cbc.ca/" + display_id + "/s01e01",
                          std::string("CBCGem"));
    }
    Value entries = Value::array({});
    if (const Value* content = jget(data, "content");
        content && content->is_array()) {
        for (const auto& section : content->as_array()) {
            const Value* lineups = jget(section, "lineups");
            if (!lineups || !lineups->is_array()) continue;
            for (const auto& lineup : lineups->as_array()) {
                auto lineup_url = jstr(lineup, "url");
                if (!lineup_url) continue;
                auto joined = urljoin("https://gem.cbc.ca/", *lineup_url);
                if (!joined) continue;
                CBCGemPlaylistIE playlist;
                if (!playlist.suitable(*joined)) continue;
                entries.as_array().push_back(
                    url_result(*joined, std::string("CBCGemPlaylist")));
            }
        }
    }
    return playlist_result(entries, display_id);
IE_END

IE_CLASS(CBCGemOlympicsIE, "CBCGemOlympics",
         R"RE(https?://gem\.cbc\.ca/(?P<id>(?:[0-9a-z]+-)+[0-9]{5,})/s01e(?P<media_id>[0-9]{5,}))RE")
    auto [named, groups] = match_valid_url(url);
    std::string video_id = named["id"];
    std::string media_id = named["media_id"];
    Value video_info = cbc_gem_call_show_api(ctx, video_id);
    const Value* item_ptr = cbc_gem_find_item(video_info, "formattedIdMedia", media_id);
    if (!item_ptr) throw ExtractorError("Unable to extract item info");
    Value item_info = *item_ptr;
    std::string type = jstr(item_info, "type").value_or("");
    std::optional<std::string> live_status;
    if (type == "LiveEvent") live_status = "is_live";
    else if (type == "Replay") live_status = "was_live";
    std::optional<long long> release_timestamp;
    if (const Value* metadata = jget(item_info, "metadata")) {
        for (const auto& [sub, field] :
             {std::pair<std::string, std::string>{"live", "startDate"},
              {"replay", "airDate"}}) {
            const Value* obj = jget(*metadata, sub);
            if (obj) {
                if (auto date = jstr(*obj, field)) {
                    release_timestamp = parse_iso8601(*date);
                    if (release_timestamp) break;
                }
            }
        }
    }
    Value formats = Value::array({});
    if (live_status && *live_status == "is_live" && release_timestamp &&
        *release_timestamp > now_seconds()) {
        // Python raise_no_formats(..., expected=True)
        if (param_bool(ctx, "ignore_no_formats_error") ||
            param_bool(ctx, "wait_for_video")) {
            warn(ctx, "This livestream has not yet started");
            live_status = "is_upcoming";
        } else {
            throw ExtractorError("This livestream has not yet started", true);
        }
    } else {
        Value media_data =
            cbc_gem_call_media_api(ctx, media_id, "medianetlive", video_id);
        std::string m3u8_url = jstr(media_data, "url").value_or("");
        for (const auto& fmt : cbc_gem_m3u8_formats(
                 ctx, m3u8_url, video_id,
                 live_status && *live_status == "is_live", false))
            formats.as_array().push_back(fmt);
    }
    Value info = Value::object({});
    info.set("id", Value(video_id));
    info.set("formats", formats);
    info.set("live_status", str_or_null(live_status));
    info.set("release_timestamp", ll_or_null(release_timestamp));
    set_traversed_str(info, "title", jstr(item_info, "title"));
    set_traversed_str(info, "description", jstr(item_info, "description"));
    if (const Value* images = jget(item_info, "images")) {
        const Value* card = jget(*images, "card");
        if (card) {
            if (auto image_url = jstr(*card, "url")) {
                if (url_or_none(*image_url))
                    info.set("thumbnail", Value(*image_url));
            }
        }
    }
    if (const Value* metadata = jget(item_info, "metadata")) {
        const Value* replay = jget(*metadata, "replay");
        if (replay)
            set_traversed_ll(info, "duration", jint_key(*replay, "duration"));
    }
    return info;
IE_END

IE_CLASS(CBCGemLiveIE, "CBCGemLive",
         R"RE(https?://gem\.cbc\.ca/live(?:-event)?/(?P<id>\d+))RE")
    std::string video_id = match_id(url).value_or("");
    auto webpage = ctx.webpage(url, video_id);
    if (!webpage) throw ExtractorError("Unable to download webpage");
    Value nextjs = search_nextjs_data(*webpage, video_id, true, std::nullopt,
                                      ctx.warn);
    const Value* props = jget(nextjs, "props");
    const Value* page_props = props ? jget(*props, "pageProps") : nullptr;
    const Value* data_ptr = page_props ? jget(*page_props, "data") : nullptr;
    if (!data_ptr || !data_ptr->is_object())
        throw ExtractorError("Unable to extract next.js data");
    Value video_info = *data_ptr;
    if (!jstr_or_num(video_info, "formattedIdMedia")) {
        const Value* event = jget(video_info, "event");
        if (event && jstr_or_num(*event, "key").value_or("") == video_id) {
            video_info = *event;
        } else {
            Value found = Value::object({});
            // traverse (('freeTv', ('streams', ...)), 'items', key match)
            std::vector<const Value*> item_lists;
            if (const Value* free_tv = jget(video_info, "freeTv")) {
                if (const Value* items = jget(*free_tv, "items"))
                    item_lists.push_back(items);
            }
            if (const Value* streams = jget(video_info, "streams");
                streams && streams->is_array()) {
                for (const auto& stream : streams->as_array()) {
                    if (const Value* items = jget(stream, "items"))
                        item_lists.push_back(items);
                }
            }
            for (const Value* items : item_lists) {
                if (!items->is_array()) continue;
                for (const auto& item : items->as_array()) {
                    std::string key = jstr(item, "key").value_or("");
                    if (split_char(key, '-')[0] == video_id) found = item;
                }
            }
            video_info = found;
        }
    }
    auto video_stream_id = jstr_or_num(video_info, "formattedIdMedia");
    if (!video_stream_id || video_stream_id->empty()) {
        throw ExtractorError(
            "Couldn't find video metadata, maybe this livestream is now offline",
            true);
    }
    const Value* vod = jget(video_info, "isVodEnabled");
    std::string live_status = (vod && vod->truthy()) ? "was_live" : "is_live";
    std::optional<long long> release_timestamp;
    if (auto air_date = jstr(video_info, "airDate"))
        release_timestamp = parse_iso8601(*air_date);
    Value formats = Value::array({});
    if (live_status == "is_live" && release_timestamp &&
        *release_timestamp > now_seconds()) {
        if (param_bool(ctx, "ignore_no_formats_error") ||
            param_bool(ctx, "wait_for_video")) {
            warn(ctx, "This livestream has not yet started");
            live_status = "is_upcoming";
        } else {
            throw ExtractorError("This livestream has not yet started", true);
        }
    } else {
        Value media_data =
            cbc_gem_call_media_api(ctx, *video_stream_id, "medianetlive", video_id);
        std::string m3u8_url = jstr(media_data, "url").value_or("");
        for (const auto& fmt : cbc_gem_m3u8_formats(ctx, m3u8_url, video_id,
                                                    live_status == "is_live",
                                                    false))
            formats.as_array().push_back(fmt);
    }
    Value info = Value::object({});
    info.set("id", Value(video_id));
    info.set("formats", formats);
    info.set("live_status", Value(live_status));
    info.set("release_timestamp", ll_or_null(release_timestamp));
    set_traversed_str(info, "title", jstr(video_info, "title"));
    set_traversed_str(info, "description", jstr(video_info, "description"));
    if (const Value* images = jget(video_info, "images")) {
        const Value* card = jget(*images, "card");
        if (card) set_traversed_str(info, "thumbnail", jstr(*card, "url"));
    }
    return info;
IE_END

IE_CLASS(CBCListenIE, "CBCListen",
         R"RE(https?://(?:www\.)?cbc\.ca/listen/(?:cbc-podcasts|live-radio)/[\w-]+/[\w-]+/(?P<id>\d+))RE")
    std::string video_id = match_id(url).value_or("");
    auto response = download_json(
        ctx.fetch, "https://www.cbc.ca/listen/api/v1/clips/" + video_id, video_id,
        std::nullopt, false, std::nullopt, {}, {}, nullptr, ctx.warn);
    const Value* data_ptr = response ? jget(*response, "data") : nullptr;
    Value data = data_ptr && data_ptr->is_object() ? *data_ptr : Value();
    if (!data.truthy()) {
        warn(ctx, "API failed to return data. Falling back to webpage parsing");
        auto webpage = ctx.webpage(url, video_id);
        if (!webpage) throw ExtractorError("Unable to download webpage");
        Value preloaded = search_json(
            R"RE(window\.__PRELOADED_STATE__\s*=)RE", *webpage, "preloaded state",
            video_id, "", R"RE({(?s:.+)})RE", true, std::nullopt,
            [](const std::string& s) { return js_to_json(s); }, ctx.warn);
        bool found = false;
        for (const char* key : {"podcastDetailData", "showDetailData"}) {
            const Value* section = jget(preloaded, key);
            if (!section) continue;
            std::vector<const Value*> containers;
            if (section->is_array()) {
                for (const auto& entry : section->as_array()) containers.push_back(&entry);
            } else if (section->is_object()) {
                containers.push_back(section);
                for (const auto& [k, v] : section->as_object())
                    containers.push_back(&v);
            }
            for (const Value* container : containers) {
                const Value* episodes = jget(*container, "episodes");
                if (!episodes || !episodes->is_array()) continue;
                for (const auto& episode : episodes->as_array()) {
                    if (jstr_or_num(episode, "clipID").value_or("") == video_id) {
                        data = episode;
                        found = true;
                    }
                }
            }
        }
        if (!found) throw ExtractorError("Unable to extract episode data");
    }
    Value info = Value::object({});
    info.set("id", Value(video_id));
    auto media_url = jstr(data, "src");
    if (!media_url) media_url = jstr(data, "url");
    if (media_url && url_or_none(*media_url)) info.set("url", Value(*media_url));
    set_traversed_str(info, "title", jstr(data, "title"));
    set_traversed_str(info, "description", jstr(data, "description"));
    set_traversed_ll(info, "release_timestamp",
                     jint_key(data, "releasedAt", 1000));
    set_traversed_ll(info, "timestamp", jint_key(data, "airdate", 1000));
    set_traversed_ll(info, "duration", jint_key(data, "duration"));
    return info;
IE_END

}  // namespace

void register_group33_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out) {
    out.push_back(std::make_shared<TikTokIE>());
    out.push_back(std::make_shared<TikTokUserIE>());
    out.push_back(std::make_shared<TikTokSoundIE>());
    out.push_back(std::make_shared<TikTokEffectIE>());
    out.push_back(std::make_shared<TikTokTagIE>());
    out.push_back(std::make_shared<TikTokCollectionIE>());
    out.push_back(std::make_shared<DouyinIE>());
    out.push_back(std::make_shared<TikTokVMIE>());
    out.push_back(std::make_shared<TikTokLiveIE>());
    // Specific CBC extractors before CBCIE (see lookahead note there).
    out.push_back(std::make_shared<CBCPlayerIE>());
    out.push_back(std::make_shared<CBCPlayerPlaylistIE>());
    out.push_back(std::make_shared<CBCListenIE>());
    out.push_back(std::make_shared<CBCIE>());
    out.push_back(std::make_shared<CBCGemIE>());
    out.push_back(std::make_shared<CBCGemPlaylistIE>());
    out.push_back(std::make_shared<CBCGemContentIE>());
    out.push_back(std::make_shared<CBCGemOlympicsIE>());
    out.push_back(std::make_shared<CBCGemLiveIE>());
}

}  // namespace ytdlp
