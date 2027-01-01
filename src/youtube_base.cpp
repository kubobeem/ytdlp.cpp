// See youtube_base.hpp for scope/deviations.
#include "youtube_base.hpp"
#include "extractor_net.hpp"
#include "cookies.hpp"
#include <openssl/evp.h>
#include <algorithm>
#include <cctype>
#include <charconv>
#include <cmath>
#include <cstdlib>
#include <ctime>
#include <regex>
#include <openssl/evp.h>
#include "utils_date.hpp"
#include "utils_errors.hpp"
#include "utils_parse.hpp"
#include "utils_networking.hpp"
#include "utils_url.hpp"
namespace ytdlp {
namespace {
std::string lower(std::string s) {
  for (auto& c : s) c = std::tolower((unsigned char)c);
  return s;
}
const Value* dig(const Value* v, const std::vector<std::string>& ks) {
  for (auto& k : ks) {
    if (!v) return nullptr;
    v = v->find(k);
  }
  return v;
}
std::string digs(const Value* v, const std::vector<std::string>& ks) {
  auto p = dig(v, ks);
  return p && p->is_string() ? p->as_string() : "";
}
bool word_char(char c) {
  return std::isalnum((unsigned char)c) || c == '_';
}
}  // namespace

namespace {
// INNERTUBE_CLIENTS verbatim after build_innertube_clients()
// (oracle dump of the pinned upstream, 2026-12-31): 15 clients
// with defaults, priorities and PO-token policies applied.
const Value& innertube_clients_table() {
  static const Value table = parse_json(R"YTJSON({
"web":{"INNERTUBE_CONTEXT":{"client":{"clientName":"WEB","clientVersion":"2.20260708.00.00","hl":"en"}},"INNERTUBE_CONTEXT_CLIENT_NAME":1,"SUPPORTS_COOKIES":true,"GVS_PO_TOKEN_POLICY":{"https":{"required":true,"recommended":true,"not_required_for_premium":true,"not_required_with_player_token":false},"dash":{"required":true,"recommended":true,"not_required_for_premium":true,"not_required_with_player_token":false},"hls":{"required":false,"recommended":true,"not_required_for_premium":false,"not_required_with_player_token":false}},"PLAYER_PO_TOKEN_POLICY":{"required":false,"recommended":false,"not_required_for_premium":false},"SUBS_PO_TOKEN_POLICY":{"required":false,"recommended":false,"not_required_for_premium":false},"INNERTUBE_HOST":"www.youtube.com","REQUIRE_JS_PLAYER":true,"FORCE_STS_SUFFIX":false,"DISCARD_FETCHED_CONFIG":false,"REQUIRE_AUTH":false,"SUPPORTS_AD_PLAYBACK_CONTEXT":false,"PLAYER_PARAMS":null,"priority":30},
"web_safari":{"INNERTUBE_CONTEXT":{"client":{"clientName":"WEB","clientVersion":"2.20260708.00.00","userAgent":"Mozilla/5.0 (Macintosh; Intel Mac OS X 10_15_7) AppleWebKit/605.1.15 (KHTML, like Gecko) Version/15.5 Safari/605.1.15,gzip(gfe)","hl":"en"}},"INNERTUBE_CONTEXT_CLIENT_NAME":1,"SUPPORTS_COOKIES":true,"GVS_PO_TOKEN_POLICY":{"https":{"required":true,"recommended":true,"not_required_for_premium":true,"not_required_with_player_token":false},"dash":{"required":true,"recommended":true,"not_required_for_premium":true,"not_required_with_player_token":false},"hls":{"required":false,"recommended":true,"not_required_for_premium":false,"not_required_with_player_token":false}},"PLAYER_PO_TOKEN_POLICY":{"required":false,"recommended":false,"not_required_for_premium":false},"SUBS_PO_TOKEN_POLICY":{"required":false,"recommended":false,"not_required_for_premium":false},"INNERTUBE_HOST":"www.youtube.com","REQUIRE_JS_PLAYER":true,"FORCE_STS_SUFFIX":false,"DISCARD_FETCHED_CONFIG":false,"REQUIRE_AUTH":false,"SUPPORTS_AD_PLAYBACK_CONTEXT":false,"PLAYER_PARAMS":null,"priority":30},
"web_embedded":{"INNERTUBE_CONTEXT":{"client":{"clientName":"WEB_EMBEDDED_PLAYER","clientVersion":"2.20260708.00.00","userAgent":"Mozilla/5.0 (Macintosh; Intel Mac OS X 10_15_7) AppleWebKit/605.1.15 (KHTML, like Gecko) Version/15.5 Safari/605.1.15,gzip(gfe)","hl":"en"},"thirdParty":{"embedUrl":"https://www.reddit.com/"}},"INNERTUBE_CONTEXT_CLIENT_NAME":56,"SUPPORTS_COOKIES":true,"GVS_PO_TOKEN_POLICY":{"https":{"required":true,"recommended":true,"not_required_for_premium":true,"not_required_with_player_token":false},"dash":{"required":true,"recommended":true,"not_required_for_premium":true,"not_required_with_player_token":false},"hls":{"required":false,"recommended":true,"not_required_for_premium":false,"not_required_with_player_token":false}},"PLAYER_PO_TOKEN_POLICY":{"required":false,"recommended":false,"not_required_for_premium":false},"SUBS_PO_TOKEN_POLICY":{"required":false,"recommended":false,"not_required_for_premium":false},"INNERTUBE_HOST":"www.youtube.com","REQUIRE_JS_PLAYER":true,"FORCE_STS_SUFFIX":false,"DISCARD_FETCHED_CONFIG":false,"REQUIRE_AUTH":false,"SUPPORTS_AD_PLAYBACK_CONTEXT":false,"PLAYER_PARAMS":null,"priority":30},
"web_music":{"INNERTUBE_HOST":"music.youtube.com","INNERTUBE_CONTEXT":{"client":{"clientName":"WEB_REMIX","clientVersion":"1.20260707.12.00","hl":"en"}},"INNERTUBE_CONTEXT_CLIENT_NAME":67,"GVS_PO_TOKEN_POLICY":{"https":{"required":true,"recommended":true,"not_required_for_premium":true,"not_required_with_player_token":false},"dash":{"required":true,"recommended":true,"not_required_for_premium":true,"not_required_with_player_token":false},"hls":{"required":false,"recommended":true,"not_required_for_premium":false,"not_required_with_player_token":false}},"SUPPORTS_COOKIES":true,"SUPPORTS_AD_PLAYBACK_CONTEXT":true,"REQUIRE_JS_PLAYER":true,"FORCE_STS_SUFFIX":false,"DISCARD_FETCHED_CONFIG":false,"PLAYER_PO_TOKEN_POLICY":{"required":false,"recommended":false,"not_required_for_premium":false},"SUBS_PO_TOKEN_POLICY":{"required":false,"recommended":false,"not_required_for_premium":false},"REQUIRE_AUTH":false,"PLAYER_PARAMS":null,"priority":30},
"web_creator":{"INNERTUBE_CONTEXT":{"client":{"clientName":"WEB_CREATOR","clientVersion":"1.20260708.06.00","hl":"en"}},"INNERTUBE_CONTEXT_CLIENT_NAME":62,"GVS_PO_TOKEN_POLICY":{"https":{"required":true,"recommended":true,"not_required_for_premium":true,"not_required_with_player_token":false},"dash":{"required":true,"recommended":true,"not_required_for_premium":true,"not_required_with_player_token":false},"hls":{"required":false,"recommended":true,"not_required_for_premium":false,"not_required_with_player_token":false}},"REQUIRE_AUTH":true,"SUPPORTS_COOKIES":true,"INNERTUBE_HOST":"www.youtube.com","REQUIRE_JS_PLAYER":true,"FORCE_STS_SUFFIX":false,"DISCARD_FETCHED_CONFIG":false,"PLAYER_PO_TOKEN_POLICY":{"required":false,"recommended":false,"not_required_for_premium":false},"SUBS_PO_TOKEN_POLICY":{"required":false,"recommended":false,"not_required_for_premium":false},"SUPPORTS_AD_PLAYBACK_CONTEXT":false,"PLAYER_PARAMS":null,"priority":30},
"android":{"INNERTUBE_CONTEXT":{"client":{"clientName":"ANDROID","clientVersion":"21.26.364","androidSdkVersion":30,"userAgent":"com.google.android.youtube/21.26.364 (Linux; U; Android 11) gzip","osName":"Android","osVersion":"11","hl":"en"}},"INNERTUBE_CONTEXT_CLIENT_NAME":3,"REQUIRE_JS_PLAYER":false,"GVS_PO_TOKEN_POLICY":{"https":{"required":true,"recommended":true,"not_required_for_premium":false,"not_required_with_player_token":true},"dash":{"required":true,"recommended":true,"not_required_for_premium":false,"not_required_with_player_token":true},"hls":{"required":false,"recommended":true,"not_required_for_premium":false,"not_required_with_player_token":true}},"PLAYER_PO_TOKEN_POLICY":{"required":false,"recommended":true,"not_required_for_premium":false},"INNERTUBE_HOST":"www.youtube.com","FORCE_STS_SUFFIX":false,"DISCARD_FETCHED_CONFIG":false,"SUBS_PO_TOKEN_POLICY":{"required":false,"recommended":false,"not_required_for_premium":false},"REQUIRE_AUTH":false,"SUPPORTS_COOKIES":false,"SUPPORTS_AD_PLAYBACK_CONTEXT":false,"PLAYER_PARAMS":null,"priority":10},
"android_vr":{"INNERTUBE_CONTEXT":{"client":{"clientName":"ANDROID_VR","clientVersion":"1.65.10","deviceMake":"Oculus","deviceModel":"Quest 3","androidSdkVersion":32,"userAgent":"com.google.android.apps.youtube.vr.oculus/1.65.10 (Linux; U; Android 12L; eureka-user Build/SQ3A.220605.009.A1) gzip","osName":"Android","osVersion":"12L","hl":"en"}},"INNERTUBE_CONTEXT_CLIENT_NAME":28,"REQUIRE_JS_PLAYER":false,"GVS_PO_TOKEN_POLICY":{"https":{"required":true,"recommended":true,"not_required_for_premium":false,"not_required_with_player_token":true},"dash":{"required":true,"recommended":true,"not_required_for_premium":false,"not_required_with_player_token":true},"hls":{"required":false,"recommended":true,"not_required_for_premium":false,"not_required_with_player_token":true}},"PLAYER_PO_TOKEN_POLICY":{"required":false,"recommended":true,"not_required_for_premium":false},"INNERTUBE_HOST":"www.youtube.com","FORCE_STS_SUFFIX":false,"DISCARD_FETCHED_CONFIG":false,"SUBS_PO_TOKEN_POLICY":{"required":false,"recommended":false,"not_required_for_premium":false},"REQUIRE_AUTH":false,"SUPPORTS_COOKIES":false,"SUPPORTS_AD_PLAYBACK_CONTEXT":false,"PLAYER_PARAMS":null,"priority":10},
"ios":{"INNERTUBE_CONTEXT":{"client":{"clientName":"IOS","clientVersion":"21.26.4","deviceMake":"Apple","deviceModel":"iPhone16,2","userAgent":"com.google.ios.youtube/21.26.4 (iPhone16,2; U; CPU iOS 18_3_2 like Mac OS X;)","osName":"iPhone","osVersion":"18.3.2.22D82","hl":"en"}},"INNERTUBE_CONTEXT_CLIENT_NAME":5,"GVS_PO_TOKEN_POLICY":{"https":{"required":true,"recommended":true,"not_required_for_premium":false,"not_required_with_player_token":true},"hls":{"required":true,"recommended":true,"not_required_for_premium":false,"not_required_with_player_token":true},"dash":{"required":false,"recommended":false,"not_required_for_premium":false,"not_required_with_player_token":false}},"PLAYER_PO_TOKEN_POLICY":{"required":false,"recommended":true,"not_required_for_premium":false},"REQUIRE_JS_PLAYER":false,"INNERTUBE_HOST":"www.youtube.com","FORCE_STS_SUFFIX":false,"DISCARD_FETCHED_CONFIG":false,"SUBS_PO_TOKEN_POLICY":{"required":false,"recommended":false,"not_required_for_premium":false},"REQUIRE_AUTH":false,"SUPPORTS_COOKIES":false,"SUPPORTS_AD_PLAYBACK_CONTEXT":false,"PLAYER_PARAMS":null,"priority":0},
"ios_producer":{"INNERTUBE_CONTEXT":{"client":{"clientName":"IOS_PRODUCER","clientVersion":"0.147.945","deviceMake":"Apple","deviceModel":"iPhone16,2","userAgent":"com.google.ios.youtubeproducer/0.147.945 (iPhone16,2; U; CPU iOS 18_3_2 like Mac OS X;)","osName":"iPhone","osVersion":"18.3.2.22D82","hl":"en"}},"INNERTUBE_CONTEXT_CLIENT_NAME":92,"REQUIRE_JS_PLAYER":false,"INNERTUBE_HOST":"www.youtube.com","FORCE_STS_SUFFIX":false,"DISCARD_FETCHED_CONFIG":false,"GVS_PO_TOKEN_POLICY":{"https":{"required":false,"recommended":false,"not_required_for_premium":false,"not_required_with_player_token":false},"dash":{"required":false,"recommended":false,"not_required_for_premium":false,"not_required_with_player_token":false},"hls":{"required":false,"recommended":false,"not_required_for_premium":false,"not_required_with_player_token":false}},"PLAYER_PO_TOKEN_POLICY":{"required":false,"recommended":false,"not_required_for_premium":false},"SUBS_PO_TOKEN_POLICY":{"required":false,"recommended":false,"not_required_for_premium":false},"REQUIRE_AUTH":false,"SUPPORTS_COOKIES":false,"SUPPORTS_AD_PLAYBACK_CONTEXT":false,"PLAYER_PARAMS":null,"priority":0},
"visionos":{"INNERTUBE_CONTEXT":{"client":{"clientName":"VISIONOS","clientVersion":"1.02","deviceMake":"Apple","deviceModel":"RealityDevice17,1","userAgent":"Mozilla/5.0 (Macintosh; Intel Mac OS X 15_7_3) AppleWebKit/605.1.15 (KHTML, like Gecko) Version/26.0 Safari/605.1.15","osName":"visionOS","osVersion":"26.5.23O471","hl":"en"}},"INNERTUBE_CONTEXT_CLIENT_NAME":101,"REQUIRE_JS_PLAYER":false,"INNERTUBE_HOST":"www.youtube.com","FORCE_STS_SUFFIX":false,"DISCARD_FETCHED_CONFIG":false,"GVS_PO_TOKEN_POLICY":{"https":{"required":false,"recommended":false,"not_required_for_premium":false,"not_required_with_player_token":false},"dash":{"required":false,"recommended":false,"not_required_for_premium":false,"not_required_with_player_token":false},"hls":{"required":false,"recommended":false,"not_required_for_premium":false,"not_required_with_player_token":false}},"PLAYER_PO_TOKEN_POLICY":{"required":false,"recommended":false,"not_required_for_premium":false},"SUBS_PO_TOKEN_POLICY":{"required":false,"recommended":false,"not_required_for_premium":false},"REQUIRE_AUTH":false,"SUPPORTS_COOKIES":false,"SUPPORTS_AD_PLAYBACK_CONTEXT":false,"PLAYER_PARAMS":null,"priority":-10},
"mweb":{"INNERTUBE_CONTEXT":{"client":{"clientName":"MWEB","clientVersion":"2.20260708.05.00","userAgent":"Mozilla/5.0 (iPad; CPU OS 16_7_10 like Mac OS X) AppleWebKit/605.1.15 (KHTML, like Gecko) Version/16.6 Mobile/15E148 Safari/604.1,gzip(gfe)","hl":"en"}},"INNERTUBE_CONTEXT_CLIENT_NAME":2,"GVS_PO_TOKEN_POLICY":{"https":{"required":true,"recommended":true,"not_required_for_premium":true,"not_required_with_player_token":false},"dash":{"required":true,"recommended":true,"not_required_for_premium":true,"not_required_with_player_token":false},"hls":{"required":false,"recommended":true,"not_required_for_premium":false,"not_required_with_player_token":false}},"SUPPORTS_COOKIES":true,"SUPPORTS_AD_PLAYBACK_CONTEXT":true,"INNERTUBE_HOST":"www.youtube.com","REQUIRE_JS_PLAYER":true,"FORCE_STS_SUFFIX":false,"DISCARD_FETCHED_CONFIG":false,"PLAYER_PO_TOKEN_POLICY":{"required":false,"recommended":false,"not_required_for_premium":false},"SUBS_PO_TOKEN_POLICY":{"required":false,"recommended":false,"not_required_for_premium":false},"REQUIRE_AUTH":false,"PLAYER_PARAMS":null,"priority":20},
"tv":{"INNERTUBE_CONTEXT":{"client":{"clientName":"TVHTML5","clientVersion":"7.20260707.07.00","userAgent":"Mozilla/5.0 (ChromiumStylePlatform) Cobalt/25.lts.30.1034943-gold (unlike Gecko), Unknown_TV_Unknown_0/Unknown (Unknown, Unknown)","hl":"en"}},"INNERTUBE_CONTEXT_CLIENT_NAME":7,"SUPPORTS_COOKIES":true,"FORCE_STS_SUFFIX":"001","INNERTUBE_HOST":"www.youtube.com","REQUIRE_JS_PLAYER":true,"DISCARD_FETCHED_CONFIG":false,"GVS_PO_TOKEN_POLICY":{"https":{"required":false,"recommended":false,"not_required_for_premium":false,"not_required_with_player_token":false},"dash":{"required":false,"recommended":false,"not_required_for_premium":false,"not_required_with_player_token":false},"hls":{"required":false,"recommended":false,"not_required_for_premium":false,"not_required_with_player_token":false}},"PLAYER_PO_TOKEN_POLICY":{"required":false,"recommended":false,"not_required_for_premium":false},"SUBS_PO_TOKEN_POLICY":{"required":false,"recommended":false,"not_required_for_premium":false},"REQUIRE_AUTH":false,"SUPPORTS_AD_PLAYBACK_CONTEXT":false,"PLAYER_PARAMS":null,"priority":40},
"tv_downgraded":{"INNERTUBE_CONTEXT":{"client":{"clientName":"TVHTML5","clientVersion":"5.20260707","userAgent":"Mozilla/5.0 (ChromiumStylePlatform) Cobalt/Version","hl":"en"}},"INNERTUBE_CONTEXT_CLIENT_NAME":7,"SUPPORTS_COOKIES":true,"FORCE_STS_SUFFIX":"001","DISCARD_FETCHED_CONFIG":true,"INNERTUBE_HOST":"www.youtube.com","REQUIRE_JS_PLAYER":true,"GVS_PO_TOKEN_POLICY":{"https":{"required":false,"recommended":false,"not_required_for_premium":false,"not_required_with_player_token":false},"dash":{"required":false,"recommended":false,"not_required_for_premium":false,"not_required_with_player_token":false},"hls":{"required":false,"recommended":false,"not_required_for_premium":false,"not_required_with_player_token":false}},"PLAYER_PO_TOKEN_POLICY":{"required":false,"recommended":false,"not_required_for_premium":false},"SUBS_PO_TOKEN_POLICY":{"required":false,"recommended":false,"not_required_for_premium":false},"REQUIRE_AUTH":false,"SUPPORTS_AD_PLAYBACK_CONTEXT":false,"PLAYER_PARAMS":null,"priority":40},
"tv_samsung":{"INNERTUBE_CONTEXT":{"client":{"clientName":"TVHTML5","clientVersion":"5.20260707","deviceMake":"Samsung","deviceModel":"UKS9800","userAgent":"Mozilla/5.0 (SMART-TV; Linux; Tizen 2.4.0) AppleWebKit/538.1 (KHTML, like Gecko) Version/2.4.0 TV Safari/538.1","osName":"Tizen","osVersion":"2.4.0","hl":"en"}},"INNERTUBE_CONTEXT_CLIENT_NAME":7,"SUPPORTS_COOKIES":true,"DISCARD_FETCHED_CONFIG":true,"INNERTUBE_HOST":"www.youtube.com","REQUIRE_JS_PLAYER":true,"FORCE_STS_SUFFIX":false,"GVS_PO_TOKEN_POLICY":{"https":{"required":false,"recommended":false,"not_required_for_premium":false,"not_required_with_player_token":false},"dash":{"required":false,"recommended":false,"not_required_for_premium":false,"not_required_with_player_token":false},"hls":{"required":false,"recommended":false,"not_required_for_premium":false,"not_required_with_player_token":false}},"PLAYER_PO_TOKEN_POLICY":{"required":false,"recommended":false,"not_required_for_premium":false},"SUBS_PO_TOKEN_POLICY":{"required":false,"recommended":false,"not_required_for_premium":false},"REQUIRE_AUTH":false,"SUPPORTS_AD_PLAYBACK_CONTEXT":false,"PLAYER_PARAMS":null,"priority":40},
"tv_simply":{"INNERTUBE_CONTEXT":{"client":{"clientName":"TVHTML5_SIMPLY","clientVersion":"1.0","hl":"en"}},"GVS_PO_TOKEN_POLICY":{"https":{"required":true,"recommended":true,"not_required_for_premium":false,"not_required_with_player_token":false},"dash":{"required":true,"recommended":true,"not_required_for_premium":false,"not_required_with_player_token":false},"hls":{"required":false,"recommended":true,"not_required_for_premium":false,"not_required_with_player_token":false}},"INNERTUBE_CONTEXT_CLIENT_NAME":75,"FORCE_STS_SUFFIX":"001","INNERTUBE_HOST":"www.youtube.com","REQUIRE_JS_PLAYER":true,"DISCARD_FETCHED_CONFIG":false,"PLAYER_PO_TOKEN_POLICY":{"required":false,"recommended":false,"not_required_for_premium":false},"SUBS_PO_TOKEN_POLICY":{"required":false,"recommended":false,"not_required_for_premium":false},"REQUIRE_AUTH":false,"SUPPORTS_COOKIES":false,"SUPPORTS_AD_PLAYBACK_CONTEXT":false,"PLAYER_PARAMS":null,"priority":40}
})YTJSON");
  return table;
}
}  // namespace

Value youtube_innertube_clients() {
  return innertube_clients_table().deep_copy();
}
std::vector<std::string> youtube_innertube_client_names() {
  std::vector<std::string> names;
  for (const auto& [name, cfg] : innertube_clients_table().as_object())
    names.push_back(name);
  return names;
}
bool youtube_is_innertube_client(const std::string& client) {
  return innertube_clients_table().find(client) != nullptr;
}
std::vector<std::string> youtube_allowed_innertube_clients() {
  std::vector<std::string> allowed;
  for (const auto& name : youtube_innertube_client_names())
    if (name.empty() || name[0] != '_') allowed.push_back(name);
  std::stable_sort(allowed.begin(), allowed.end(),
                   [](const std::string& a, const std::string& b) {
                     return innertube_clients_table()
                                .find(a)
                                ->get_number("priority") >
                            innertube_clients_table()
                                .find(b)
                                ->get_number("priority");
                   });
  return allowed;
}

InnertubeClientSplit youtube_split_innertube_client(const std::string& name) {
  auto dot = name.rfind('.');
  if (dot != std::string::npos)
    return {name.substr(0, dot), name.substr(dot + 1), name.substr(0, dot)};
  auto us = name.find('_');
  if (us == std::string::npos) return {name, name, std::nullopt};
  return {name, name.substr(0, us), name.substr(us + 1)};
}

std::string youtube_short_client_name(const std::string& name) {
  std::string first = youtube_split_innertube_client(name).first;
  std::vector<std::string> parts;
  size_t pos = 0;
  while (true) {
    auto us = first.find('_', pos);
    parts.push_back(first.substr(pos, us == std::string::npos
                                          ? std::string::npos
                                          : us - pos));
    if (us == std::string::npos) break;
    pos = us + 1;
  }
  std::string out = parts[0].substr(0, 4);
  std::string initials;
  for (size_t i = 1; i < parts.size(); i++)
    if (!parts[i].empty()) initials += parts[i][0];
  // join_nonempty(main[:4], initials): empty parts are dropped,
  // so "_foo" -> "F", not "-F".
  if (!initials.empty())
    out = out.empty() ? initials : out + "-" + initials;
  return [&] {
    for (auto& c : out) c = std::toupper((unsigned char)c);
    return out;
  }();
}

std::optional<std::string> youtube_ucid_or_none(const std::string& ucid) {
  if (ucid.size() != 24 || ucid.rfind("UC", 0) != 0) return std::nullopt;
  for (size_t i = 2; i < ucid.size(); i++)
    if (!word_char(ucid[i]) && ucid[i] != '-') return std::nullopt;
  return ucid;
}
std::optional<std::string> youtube_handle_or_none(const std::string& handle) {
  std::string h = url_unquote(handle);
  if (h.size() < 4 || h.size() > 31 || h[0] != '@') return std::nullopt;
  for (size_t i = 1; i < h.size(); i++)
    if (!word_char(h[i]) && h[i] != '.' && h[i] != '-') return std::nullopt;
  return h;
}
namespace {
std::optional<std::string> from_url(const std::string& url, bool handle) {
  std::string u = handle ? url_unquote(url) : url;
  std::string rest = u;
  for (auto prefix : {"https://www.youtube.com", "http://www.youtube.com",
                      "https://youtube.com", "http://youtube.com"})
    if (rest.rfind(prefix, 0) == 0) rest = rest.substr(std::string(prefix).size());
  if (rest.empty() || rest[0] != '/') return std::nullopt;
  rest = rest.substr(1);
  // take the longest valid token at the start (regex is not anchored at end)
  if (handle) {
    size_t n = 0;
    while (n < rest.size() &&
           (word_char(rest[n]) || rest[n] == '.' || rest[n] == '-' ||
            rest[n] == '@'))
      n++;
    // regex @[\w.-]{3,30} is greedy but capped at 30 after @
    std::string cand = rest.substr(0, std::min<size_t>(n, 31));
    if (cand.size() >= 4 && cand[0] == '@') return cand;
    return std::nullopt;
  }
  if (rest.size() >= 24) return youtube_ucid_or_none(rest.substr(0, 24));
  return std::nullopt;
}
}  // namespace
std::optional<std::string> youtube_handle_from_url(const std::string& url) {
  return from_url(url, true);
}
std::optional<std::string> youtube_ucid_from_url(const std::string& url) {
  return from_url(url, false);
}
bool youtube_is_music_url(const std::string& url) {
  return std::regex_search(
      url, std::regex(R"(^(https?://)?music\.youtube\.com/)"));
}

std::optional<std::string> youtube_get_text(
    const Value& data, const std::vector<std::vector<std::string>>& paths,
    std::optional<size_t> max_runs) {
  std::vector<const Value*> items;
  if (paths.empty()) items.push_back(&data);
  for (auto& p : paths)
    if (auto v = dig(&data, p)) items.push_back(v);
  for (auto item : items) {
    if (auto t = item->find("simpleText"); t && t->is_string() &&
                                             !t->as_string().empty())
      return t->as_string();
    const Value* runs = item->find("runs");
    std::vector<Value> run_list;
    if (runs && runs->is_array()) run_list = runs->as_array();
    else if (item->is_array()) run_list = item->as_array();
    size_t n = run_list.size();
    if (max_runs) n = std::min(n, *max_runs);
    std::string text;
    for (size_t i = 0; i < n; i++) text += run_list[i].get_string("text");
    if (!text.empty()) return text;
  }
  return std::nullopt;
}

std::optional<long long> youtube_get_count(
    const Value& data, const std::vector<std::vector<std::string>>& paths) {
  std::string text = youtube_get_text(data, paths).value_or("");
  if (lower(text).rfind("no ", 0) == 0) return 0;
  if (auto c = parse_count(text)) return c;
  std::string nospace;
  for (char c : text)
    if (!std::isspace((unsigned char)c)) nospace += c;
  std::smatch m;
  if (std::regex_search(nospace, m, std::regex(R"(^([\d,]+))")))
    return str_to_int(m[1].str());
  return std::nullopt;
}

Value youtube_extract_thumbnails(
    const Value& data, const std::vector<std::vector<std::string>>& paths,
    const std::string& final_key) {
  Value out = Value::array({});
  std::vector<const Value*> roots;
  if (paths.empty()) roots.push_back(&data);
  for (auto& p : paths)
    if (auto v = dig(&data, p)) roots.push_back(v);
  for (auto root : roots) {
    auto list = root->find(final_key);
    if (!list || !list->is_array()) continue;
    for (auto& thumb : list->as_array()) {
      auto url = url_or_none(thumb.get_string("url"));
      if (!url) continue;
      if (url->find("maxresdefault") != std::string::npos)
        *url = url->substr(0, url->find('?'));
      Value t = Value::object({});
      t.set("url", Value(*url));
      auto h = thumb.find("height") ? int_or_none(*thumb.find("height"))
                                    : std::nullopt;
      auto w = thumb.find("width") ? int_or_none(*thumb.find("width"))
                                   : std::nullopt;
      t.set("height", h ? Value(*h) : Value());
      t.set("width", w ? Value(*w) : Value());
      out.as_array().push_back(t);
    }
  }
  return out;
}

namespace {
// Upstream traverse_obj(badge_list, (..., lambda key, _:
// re.search(r'[bB]adgeRenderer$', key))) only sees *badgeRenderer
// keys directly on list elements; deeper nesting is not collected.
void collect_badges(const Value& v, std::vector<const Value*>& out) {
  if (!v.is_array()) return;
  for (const auto& e : v.as_array()) {
    if (!e.is_object()) continue;
    for (auto& [k, val] : e.as_object()) {
      bool is_badge = k.size() >= 13 &&
                      (k.compare(k.size() - 13, 13, "badgeRenderer") == 0 ||
                       k.compare(k.size() - 13, 13, "BadgeRenderer") == 0);
      if (is_badge && val.is_object()) out.push_back(&val);
    }
  }
}
}  // namespace

std::vector<std::string> youtube_extract_badges(const Value& badge_list) {
  static const std::vector<std::pair<std::string, std::string>> kIcon = {
      {"PRIVACY_UNLISTED", "AVAILABILITY_UNLISTED"},
      {"PRIVACY_PRIVATE", "AVAILABILITY_PRIVATE"},
      {"PRIVACY_PUBLIC", "AVAILABILITY_PUBLIC"},
      {"CHECK_CIRCLE_THICK", "VERIFIED"},
      {"OFFICIAL_ARTIST_BADGE", "VERIFIED"},
      {"CHECK", "VERIFIED"}};
  static const std::vector<std::pair<std::string, std::string>> kStyle = {
      {"BADGE_STYLE_TYPE_MEMBERS_ONLY", "AVAILABILITY_SUBSCRIPTION"},
      {"BADGE_STYLE_TYPE_PREMIUM", "AVAILABILITY_PREMIUM"},
      {"BADGE_STYLE_TYPE_LIVE_NOW", "LIVE_NOW"},
      {"BADGE_STYLE_TYPE_VERIFIED", "VERIFIED"},
      {"BADGE_STYLE_TYPE_VERIFIED_ARTIST", "VERIFIED"}};
  static const std::vector<std::pair<std::string, std::string>> kLabel = {
      {"unlisted", "AVAILABILITY_UNLISTED"},
      {"private", "AVAILABILITY_PRIVATE"},
      {"members only", "AVAILABILITY_SUBSCRIPTION"},
      {"live", "LIVE_NOW"},
      {"premium", "AVAILABILITY_PREMIUM"},
      {"verified", "VERIFIED"},
      {"official artist channel", "VERIFIED"}};
  std::vector<const Value*> badges;
  collect_badges(badge_list, badges);
  std::vector<std::string> out;
  for (auto badge : badges) {
    std::string type;
    std::string icon = digs(badge, {"icon", "iconType"});
    for (auto& [k, v] : kIcon)
      if (k == icon) type = v;
    if (type.empty()) {
      std::string style = badge->get_string("style");
      for (auto& [k, v] : kStyle)
        if (k == style) type = v;
    }
    if (!type.empty()) {
      out.push_back(type);
      continue;
    }
    // Upstream traverse_obj(get_all=False, expected_type=str): the
    // first string wins, even when empty; non-strings are skipped.
    std::string label;
    const Value* label_v = badge->find("label");
    if (!label_v || !label_v->is_string())
      label_v = dig(badge, {"accessibilityData", "label"});
    if (!label_v || !label_v->is_string())
      label_v = badge->find("tooltip");
    if (!label_v || !label_v->is_string())
      label_v = badge->find("iconTooltip");
    if (label_v && label_v->is_string()) label = label_v->as_string();
    label = lower(label);
    for (auto& [k, v] : kLabel)
      if (label.find(k) != std::string::npos) {
        out.push_back(v);
        break;
      }
  }
  return out;
}
bool youtube_has_badge(const std::vector<std::string>& badges,
                       const std::string& badge_type) {
  return std::find(badges.begin(), badges.end(), badge_type) != badges.end();
}

std::vector<std::pair<std::string, std::string>> youtube_extract_alerts(
    const Value& data) {
  std::vector<std::pair<std::string, std::string>> out;
  auto alerts = data.find("alerts");
  if (!alerts || !alerts->is_array()) return out;
  for (auto& alert_dict : alerts->as_array()) {
    if (!alert_dict.is_object()) continue;
    for (auto& [_, alert] : alert_dict.as_object()) {
      if (!alert.is_object()) continue;
      std::string type = alert.get_string("type");
      if (type.empty()) continue;
      auto message = youtube_get_text(alert, {{"text"}});
      if (message) out.emplace_back(type, *message);
    }
  }
  return out;
}

Value youtube_build_api_continuation_query(
    const std::string& continuation, const std::optional<std::string>& ctp) {
  Value q = Value::object({});
  q.set("continuation", Value(continuation));
  if (ctp) {
    Value ct = Value::object({});
    ct.set("clickTrackingParams", Value(*ctp));
    q.set("clickTracking", ct);
  }
  return q;
}

std::optional<Value> youtube_extract_next_continuation_data(
    const Value& renderer) {
  const Value* next = dig(&renderer, {"continuations"});
  const Value* data = nullptr;
  if (next && next->is_array() && !next->as_array().empty())
    data = next->as_array()[0].find("nextContinuationData");
  if (!data || !data->is_object())
    data = dig(&renderer, {"continuation", "reloadContinuationData"});
  if (!data || !data->is_object()) return std::nullopt;
  std::string cont = data->get_string("continuation");
  if (cont.empty()) return std::nullopt;
  std::string ctp = data->get_string("clickTrackingParams");
  return youtube_build_api_continuation_query(
      cont, ctp.empty() ? std::nullopt : std::optional<std::string>(ctp));
}

std::optional<Value> youtube_extract_continuation_ep_data(
    const Value& continuation_ep) {
  std::vector<const Value*> commands;
  if (auto cmds = dig(&continuation_ep, {"commandExecutorCommand", "commands"});
      cmds && cmds->is_array())
    for (auto& c : cmds->as_array())
      if (c.is_object()) commands.push_back(&c);
  commands.push_back(&continuation_ep);
  for (auto cmd : commands) {
    std::string token = digs(cmd, {"continuationCommand", "token"});
    if (token.empty()) continue;
    std::string ctp = cmd->get_string("clickTrackingParams");
    return youtube_build_api_continuation_query(
        token, ctp.empty() ? std::nullopt : std::optional<std::string>(ctp));
  }
  return std::nullopt;
}

namespace {
std::optional<Value> find_continuation_ep(const Value& v) {
  if (v.is_object()) {
    if (auto r = v.find("continuationItemRenderer")) {
      if (auto ep = dig(r, {"continuationEndpoint"})) {
        if (auto q = youtube_extract_continuation_ep_data(*ep)) return q;
        // button/buttonRenderer/command alternate path
        if (auto cmd = dig(ep, {"button", "buttonRenderer", "command"}))
          if (auto q = youtube_extract_continuation_ep_data(*cmd)) return q;
      }
    }
    if (auto r = v.find("continuationItemViewModel")) {
      if (auto cmd = dig(r, {"continuationCommand", "innertubeCommand"}))
        if (auto q = youtube_extract_continuation_ep_data(*cmd)) return q;
    }
    for (auto& [_, val] : v.as_object())
      if (auto q = find_continuation_ep(val)) return q;
  } else if (v.is_array()) {
    for (auto& e : v.as_array())
      if (auto q = find_continuation_ep(e)) return q;
  }
  return std::nullopt;
}
}  // namespace

std::optional<Value> youtube_extract_continuation(const Value& renderer) {
  if (auto q = youtube_extract_next_continuation_data(renderer)) return q;
  // Upstream only searches contents/items/rows/subThreads subtrees;
  // searching the whole renderer is a superset (deviation, harmless
  // for well-formed renderers).
  return find_continuation_ep(renderer);
}

std::optional<long long> youtube_extract_relative_time(
    const std::string& text, long long now) {
  std::smatch m;
  static const std::regex re(
      R"((today|yesterday|now)|(\d+)\s*(second|minute|hour|month|year|week|day|sec|min|hr|wk|mo|yr|s|h|d|w|y)s?\s*ago)");
  if (!std::regex_search(text, m, re)) return std::nullopt;
  if (m[1].matched) {
    if (m[1].str() == "yesterday") return now - 86400;
    return now;  // today / now: datetime_from_str gives start-of-day for
                 // 'today'; deviation noted in header (now-based).
  }
  long long n = std::stoll(m[2].str());
  std::string unit = m[3].str();
  auto secs = [&](long long s) { return now - n * s; };
  if (unit == "s" || unit == "sec" || unit == "second") return secs(1);
  if (unit == "min" || unit == "minute") return secs(60);
  if (unit == "h" || unit == "hr" || unit == "hour") return secs(3600);
  if (unit == "d" || unit == "day") return secs(86400);
  if (unit == "w" || unit == "wk" || unit == "week") return secs(604800);
  // month/year: calendar arithmetic like dateutil relativedelta
  std::time_t t = (std::time_t)now;
  std::tm tmv{};
  gmtime_r(&t, &tmv);
  if (unit == "mo" || unit == "month") tmv.tm_mon -= (int)n;
  else tmv.tm_year -= (int)n;
  return (long long)timegm(&tmv);
}

std::optional<long long> youtube_parse_time_text(const std::string& text,
                                                 long long now) {
  if (text.empty()) return std::nullopt;
  if (auto ts = youtube_extract_relative_time(text, now)) return ts;
  if (auto ts = unified_timestamp(text)) return ts;
  std::string low = lower(text);
  std::smatch m;
  if (std::regex_search(low, m,
                        std::regex(R"(([a-z]+\s*\d{1,2},?\s*20\d{2}))")))
    if (auto ts = unified_timestamp(m[1].str())) return ts;
  if (std::regex_search(
          low, m,
          std::regex(
              R"((?:.+|^)(?:live|premieres|ed|ing)(?:\s*(?:on|for))?\s*(.+\d))")))
    if (auto ts = unified_timestamp(m[1].str())) return ts;
  return std::nullopt;
}
namespace {
// traverse_obj(args, (..., KEY, {str}, any)): first string
// found under KEY in any arg (top level only, like the
// ytcfg/response shapes upstream passes).
std::optional<std::string> first_str_key(
    const std::vector<Value>& args, const std::string& key) {
  for (const auto& a : args)
    if (const Value* v = a.find(key))
      if (v->is_string() && !v->as_string().empty())
        return v->as_string();
  return std::nullopt;
}
std::optional<std::string> nested_str(
    const Value& v, const std::vector<std::string>& path) {
  const Value* cur = &v;
  for (const auto& k : path) {
    cur = cur->find(k);
    if (!cur) return std::nullopt;
  }
  if (cur->is_string() && !cur->as_string().empty())
    return cur->as_string();
  return std::nullopt;
}
}  // namespace

std::optional<std::string> youtube_extract_visitor_data(
    const std::vector<Value>& args) {
  // get_first(args, [VISITOR_DATA,
  //   INNERTUBE_CONTEXT.client.visitorData,
  //   responseContext.visitorData])
  // Upstream get_first is pattern-priority across all args.
  for (const auto& a : args)
    if (auto v = nested_str(a, {"VISITOR_DATA"})) return v;
  for (const auto& a : args)
    if (auto v = nested_str(
            a, {"INNERTUBE_CONTEXT", "client", "visitorData"}))
      return v;
  for (const auto& a : args)
    if (auto v = nested_str(a, {"responseContext", "visitorData"}))
      return v;
  return std::nullopt;
}

std::optional<std::string> youtube_extract_data_sync_id(
    const std::vector<Value>& args) {
  for (const auto& a : args)
    if (auto v = nested_str(a, {"DATASYNC_ID"})) return v;
  for (const auto& a : args)
    if (auto v = nested_str(a, {"responseContext",
                                "mainAppWebResponseContext",
                                "datasyncId"}))
      return v;
  return std::nullopt;
}

std::pair<std::optional<std::string>, std::optional<std::string>>
youtube_parse_data_sync_id(
    const std::optional<std::string>& data_sync_id) {
  if (!data_sync_id || data_sync_id->empty())
    return {std::nullopt, std::nullopt};
  size_t pos = data_sync_id->find("||");
  if (pos == std::string::npos)
    return {std::nullopt, *data_sync_id};
  std::string first = data_sync_id->substr(0, pos);
  std::string second = data_sync_id->substr(pos + 2);
  if (!second.empty()) return {first, second};
  return {std::nullopt, first};
}

std::optional<std::string> youtube_extract_delegated_session_id(
    const std::vector<Value>& args) {
  if (auto v = first_str_key(args, "DELEGATED_SESSION_ID"))
    return v;
  return youtube_parse_data_sync_id(
             youtube_extract_data_sync_id(args))
      .first;
}

std::optional<std::string> youtube_extract_user_session_id(
    const std::vector<Value>& args) {
  if (auto v = first_str_key(args, "USER_SESSION_ID")) return v;
  return youtube_parse_data_sync_id(
             youtube_extract_data_sync_id(args))
      .second;
}

std::optional<std::string> youtube_resolve_visitor_data(
    const Value& params, const std::vector<Value>& args) {
  auto override_vals = configuration_arg(
      params, "visitor_data", "youtube",
      std::vector<std::string>{""}, true);
  if (!override_vals.empty() && !override_vals[0].empty())
    return override_vals[0];
  return youtube_extract_visitor_data(args);
}

std::optional<std::string> youtube_resolve_data_sync_id(
    const Value& params, const std::vector<Value>& args) {
  auto override_vals = configuration_arg(
      params, "data_sync_id", "youtube",
      std::vector<std::string>{""}, true);
  if (!override_vals.empty() && !override_vals[0].empty())
    return override_vals[0];
  return youtube_extract_data_sync_id(args);
}

std::optional<std::pair<std::string, std::string>>
youtube_visitor_id_header(
    const Value& params, const Value& ytcfg,
    const std::optional<std::string>& explicit_visitor_data) {
  std::optional<std::string> v = explicit_visitor_data;
  if (!v || v->empty())
    v = youtube_resolve_visitor_data(params, {ytcfg});
  if (!v || v->empty()) return std::nullopt;
  return std::make_pair(std::string("X-Goog-Visitor-Id"), *v);
}

std::optional<long long> youtube_extract_session_index(
    const std::vector<Value>& args) {
  for (const auto& a : args) {
    const Value* v = a.find("SESSION_INDEX");
    if (!v) continue;
    if (v->is_number())
      return static_cast<long long>(v->as_number());
    if (v->is_string()) {
      try {
        size_t pos = 0;
        long long n = std::stoll(v->as_string(), &pos);
        if (pos == v->as_string().size()) return n;
      } catch (...) {
      }
    }
  }
  return std::nullopt;
}

namespace {
// _ytcfg_get_safe with several getters: first truthy string
// from ytcfg, else from the default client's table entry.
std::optional<std::string> ytcfg_get_safe_str(
    const Value& ytcfg,
    const std::vector<std::vector<std::string>>& paths,
    const std::string& default_client) {
  for (const auto& path : paths)
    if (auto v = nested_str(ytcfg, path)) return v;
  Value fallback = youtube_get_default_ytcfg(default_client);
  for (const auto& path : paths)
    if (auto v = nested_str(fallback, path)) return v;
  return std::nullopt;
}
}  // namespace

std::optional<std::string> youtube_extract_client_name(
    const Value& ytcfg, const std::string& default_client) {
  return ytcfg_get_safe_str(
      ytcfg,
      {{"INNERTUBE_CLIENT_NAME"},
       {"INNERTUBE_CONTEXT", "client", "clientName"}},
      default_client);
}

std::optional<std::string> youtube_extract_client_version(
    const Value& ytcfg, const std::string& default_client) {
  return ytcfg_get_safe_str(
      ytcfg,
      {{"INNERTUBE_CLIENT_VERSION"},
       {"INNERTUBE_CONTEXT", "client", "clientVersion"}},
      default_client);
}

std::string youtube_select_api_hostname(
    const Value& params,
    const std::optional<std::string>& req_api_hostname,
    const std::string& default_host) {
  auto cfg = configuration_arg(params, "innertube_host", "youtube",
                               std::vector<std::string>{""}, false);
  if (!cfg.empty() && !cfg[0].empty()) return cfg[0];
  if (req_api_hostname && !req_api_hostname->empty())
    return *req_api_hostname;
  return default_host;
}

YoutubeSidCookies youtube_get_sid_cookies(
    const std::map<std::string, std::string>& cookies) {
  auto get = [&cookies](const char* name)
      -> std::optional<std::string> {
    auto it = cookies.find(name);
    if (it == cookies.end() || it->second.empty())
      return std::nullopt;
    return it->second;
  };
  YoutubeSidCookies out;
  out.sapisid_3p = get("__Secure-3PAPISID");
  out.sapisid_1p = get("__Secure-1PAPISID");
  out.sapisid = get("SAPISID");
  if (!out.sapisid) out.sapisid = out.sapisid_3p;
  return out;
}

std::string youtube_make_sid_authorization(
    const std::string& scheme, const std::string& sid,
    const std::string& origin,
    const std::optional<std::string>& user_session_id,
    long long timestamp) {
  std::string ts = std::to_string(timestamp);
  std::string hash_input;
  if (user_session_id && !user_session_id->empty())
    hash_input += *user_session_id + " ";
  hash_input += ts + " " + sid + " " + origin;
  unsigned char digest[20];
  unsigned int digest_len = 0;
  EVP_Digest(hash_input.data(), hash_input.size(), digest,
             &digest_len, EVP_sha1(), nullptr);
  static const char* kHex = "0123456789abcdef";
  std::string hex;
  for (unsigned int i = 0; i < digest_len; ++i) {
    hex += kHex[digest[i] >> 4];
    hex += kHex[digest[i] & 0xf];
  }
  std::string out = scheme + " " + ts + "_" + hex;
  if (user_session_id && !user_session_id->empty()) out += "_u";
  return out;
}

std::optional<std::string> youtube_get_sid_authorization_header(
    const std::map<std::string, std::string>& cookies,
    const std::string& origin,
    const std::optional<std::string>& user_session_id,
    long long timestamp) {
  YoutubeSidCookies sid = youtube_get_sid_cookies(cookies);
  std::string out;
  const std::pair<const char*, const std::optional<std::string>*> schemes[] = {
      {"SAPISIDHASH", &sid.sapisid},
      {"SAPISID1PHASH", &sid.sapisid_1p},
      {"SAPISID3PHASH", &sid.sapisid_3p}};
  for (const auto& [scheme, value] : schemes) {
    if (!*value) continue;
    if (!out.empty()) out += " ";
    out += youtube_make_sid_authorization(
        scheme, **value, origin, user_session_id, timestamp);
  }
  if (out.empty()) return std::nullopt;
  return out;
}

std::map<std::string, std::string> youtube_generate_api_headers(
    const YoutubeApiHeaderOptions& options) {
  Value ytcfg = options.ytcfg.value_or(Value::object({}));
  std::map<std::string, std::string> headers;
  auto put = [&headers](const std::string& k,
                        const std::optional<std::string>& v) {
    // Same gate as the fetcher/external downloaders: dropping
    // only this header beats failing the whole request in
    // prepare() when ytcfg carries a stray control character.
    if (v && !v->empty() && valid_http_header_value(*v))
      headers[k] = *v;
  };
  std::string host = youtube_select_api_hostname(
      options.params, options.api_hostname,
      youtube_get_innertube_host(options.default_client));
  std::string origin = "https://" + host;
  // str(_ytcfg_get_safe(INNERTUBE_CONTEXT_CLIENT_NAME)): a falsy
  // id (0 / "") falls back to the default client's numeric id.
  std::optional<std::string> client_id;
  auto client_id_of = [](const Value& cfg)
      -> std::optional<std::string> {
    const Value* v = cfg.find("INNERTUBE_CONTEXT_CLIENT_NAME");
    if (!v || !v->truthy()) return std::nullopt;
    if (v->is_number())
      return std::to_string(
          static_cast<long long>(v->as_number()));
    if (v->is_string()) return v->as_string();
    return std::nullopt;
  };
  client_id = client_id_of(ytcfg);
  if (!client_id)
    client_id = client_id_of(
        youtube_get_default_ytcfg(options.default_client));
  put("X-YouTube-Client-Name", client_id);
  put("X-YouTube-Client-Version", youtube_extract_client_version(
                                      ytcfg, options.default_client));
  put("Origin", origin);
  if (auto vh = youtube_visitor_id_header(options.params, ytcfg,
                                          options.visitor_data))
    put(vh->first, vh->second);
  put("User-Agent",
      ytcfg_get_safe_str(
          ytcfg, {{"INNERTUBE_CONTEXT", "client", "userAgent"}},
          options.default_client));
  // _generate_cookie_auth_headers
  std::optional<std::string> delegated = options.delegated_session_id;
  if (!delegated || delegated->empty())
    delegated = youtube_extract_delegated_session_id({ytcfg});
  put("X-Goog-PageId", delegated);
  std::optional<long long> session_index = options.session_index;
  if (!session_index)
    session_index = youtube_extract_session_index({ytcfg});
  if ((delegated && !delegated->empty()) || session_index)
    headers["X-Goog-AuthUser"] =
        std::to_string(session_index.value_or(0));
  std::optional<std::string> user_session = options.user_session_id;
  if (!user_session || user_session->empty())
    user_session = youtube_extract_user_session_id({ytcfg});
  if (auto auth = youtube_get_sid_authorization_header(
          options.sid_cookies, origin, user_session,
          options.timestamp)) {
    put("Authorization", auth);
    put("X-Origin", origin);
  }
  if (const Value* logged = ytcfg.find("LOGGED_IN");
      logged && logged->is_bool() && logged->as_bool())
    headers["X-Youtube-Bootstrap-Logged-In"] = "true";
  return headers;
}

std::map<std::string, std::string> youtube_generate_api_headers(
    const Value& params, const Value& ytcfg,
    const std::optional<std::string>& visitor_data,
    const std::string& default_host) {
  YoutubeApiHeaderOptions options;
  options.params = params;
  options.ytcfg = ytcfg;
  options.visitor_data = visitor_data;
  if (!default_host.empty()) options.api_hostname = default_host;
  return youtube_generate_api_headers(options);
}

Value youtube_extract_context(const Value& ytcfg,
                              const std::string& preferred_lang,
                              const std::string& default_client) {
  const Value* ctx = ytcfg.find("INNERTUBE_CONTEXT");
  Value context;
  if (ctx && ctx->is_object() && ctx->truthy()) {
    context = ctx->deep_copy();
  } else {
    Value fallback = youtube_get_default_ytcfg(default_client);
    const Value* fctx = fallback.find("INNERTUBE_CONTEXT");
    context = fctx && fctx->is_object() ? fctx->deep_copy()
                                        : Value::object({});
  }
  // Only an existing client object is updated; upstream updates
  // a detached default {} when "client" is absent.
  if (const Value* c = context.find("client");
      c && c->is_object() && c->truthy()) {
    Value client = c->deep_copy();
    client.set("hl", Value(preferred_lang.empty() ? "en"
                                                  : preferred_lang));
    client.set("timeZone", Value("UTC"));
    client.set("utcOffsetMinutes", Value(0));
    context.set("client", client);
  }
  return context;
}

Value youtube_fix_embedded_ytcfg(Value ytcfg) {
  ytcfg = ytcfg.deep_copy();  // Value copies share objects
  Value context = Value::object({});
  if (const Value* c = ytcfg.find("INNERTUBE_CONTEXT");
      c && c->is_object())
    context = c->deep_copy();
  Value third = Value::object({});
  if (const Value* t = context.find("thirdParty");
      t && t->is_object())
    third = t->deep_copy();
  third.set("embedUrl", Value("https://www.reddit.com/"));
  context.set("thirdParty", third);
  ytcfg.set("INNERTUBE_CONTEXT", context);
  return ytcfg;
}

std::set<std::string> youtube_skipped_webpage_data(
    const Value& params, const std::string& player_js_version) {
  std::set<std::string> skipped;
  for (const auto& v : configuration_arg(params, "webpage_skip",
                                         "youtube", std::nullopt,
                                         false))
    skipped.insert(v);
  if (player_js_version != "actual")
    skipped.insert("player_response");
  return skipped;
}

std::optional<long long> youtube_extract_signature_timestamp(
    const Value& ytcfg,
    const std::optional<std::string>& sts_override) {
  if (sts_override && !sts_override->empty()) {
    try {
      return std::stoll(*sts_override);
    } catch (...) {
      return std::nullopt;
    }
  }
  const Value* sts = ytcfg.find("STS");
  if (sts && sts->is_number() && sts->as_number() != 0)
    return static_cast<long long>(sts->as_number());
  if (sts && sts->is_string() && !sts->as_string().empty()) {
    try {
      long long n = std::stoll(sts->as_string());
      if (n != 0) return n;
    } catch (...) {
    }
  }
  return std::nullopt;
}

Value youtube_extract_ytcfg(const std::string& webpage) {
  if (webpage.empty()) return Value::object({});
  // Deviation (measured 2026-12-31, oracle yt-dlp 2026.12.12):
  // upstream extract_ytcfg captures ({.+?}) with no DOTALL, so a
  // multi-line object, or a string containing "});", fails there
  // and yields {}. The greedy DOTALL capture here plus
  // search_json's ignore-extra truncation returns the object in
  // those cases instead (a strict superset on well-formed pages:
  // trailing calls / nested objects extract identically). Kept
  // deliberately; do not "fix" to the upstream regex without
  // re-measuring. One ordering consequence: a multi-line first
  // ytcfg.set wins here, while upstream skips it and takes a
  // later single-line one.
  Value v = search_json(R"(ytcfg\.set\s*\(\s*)", webpage, "ytcfg",
                        std::nullopt, R"(\s*\)\s*;)",
                        R"({(?s:.+)})", false,
                        Value::object({}));
  return v.is_object() ? v : Value::object({});
}

std::optional<Value> youtube_extract_yt_initial_data(
    const std::string& webpage) {
  // Upstream _YT_INITIAL_DATA_ALT_RE is
  //   <script\b(?!-)[^>]+(?<!-)\bid=["']yt-initial-data["'][^>]*>
  // PyRegex has no lookaround, so the two guards are spelled out:
  // [^-A-Za-z0-9_>] is "\b and not '-'" after "script" (rejects
  // <scriptx and <script-foo), and the optional [^>]*[^->] before
  // \bid rejects data-id= / -id= while still allowing the minimal
  // <script id=, <script/id= and <script .id= forms upstream
  // accepts. Verified equivalent on 540 generated tag shapes.
  // Fallthrough matches upstream: an empty/invalid alt object is
  // falsy there, so extraction continues to ytInitialData below;
  // a missing/invalid main object is nullopt here where upstream
  // raises (fatal) or returns {} (fatal=False).
  Value alt = search_json(
      R"(<script[^-A-Za-z0-9_>](?:[^>]*[^->])?\bid=["']yt-initial-data["'][^>]*>)",
      webpage, "data", std::nullopt, "", R"({(?s:.+)})", false,
      Value());
  if (alt.is_object() && !alt.as_object().empty()) return alt;
  Value v = search_json(
      R"((?:window\s*\[\s*["']ytInitialData["']\s*\]|ytInitialData)\s*=)",
      webpage, "yt initial data", std::nullopt, "",
      R"({(?s:.+)})", false, Value());
  if (v.is_object()) return v;
  return std::nullopt;
}

std::string youtube_po_token_context_name(YoutubePoTokenContext context) {
  switch (context) {
    case YoutubePoTokenContext::Player: return "player";
    case YoutubePoTokenContext::Gvs: return "gvs";
    case YoutubePoTokenContext::Subs: return "subs";
  }
  return "gvs";
}
std::string youtube_streaming_protocol_name(
    YoutubeStreamingProtocol protocol) {
  switch (protocol) {
    case YoutubeStreamingProtocol::Https: return "https";
    case YoutubeStreamingProtocol::Dash: return "dash";
    case YoutubeStreamingProtocol::Hls: return "hls";
  }
  return "https";
}
namespace {
// (required, recommended, not_required_for_premium,
//  not_required_with_player_token)
YoutubePoTokenPolicy pot_policy(bool required, bool recommended,
                                bool premium_exempt = false,
                                bool player_token_exempt = false) {
  return {required, recommended, premium_exempt, player_token_exempt};
}
}  // namespace
YoutubeClientPoTokenPolicies youtube_client_po_token_policies(
    const std::string& client) {
  using P = YoutubeStreamingProtocol;
  YoutubeClientPoTokenPolicies out;
  for (auto proto : {P::Https, P::Dash, P::Hls})
    out.gvs[proto] = YoutubePoTokenPolicy{};
  // WEB_PO_TOKEN_POLICIES (web/web_safari/web_embedded) and the
  // identical GVS tables of web_music/web_creator/mweb.
  auto web_gvs = [&] {
    out.gvs[P::Https] = pot_policy(true, true, true, false);
    out.gvs[P::Dash] = pot_policy(true, true, true, false);
    out.gvs[P::Hls] = pot_policy(false, true);
  };
  if (client == "web" || client == "web_safari" ||
      client == "web_embedded") {
    web_gvs();
    // player/subs: required=False, rest default.
  } else if (client == "web_music" || client == "web_creator" ||
             client == "mweb") {
    web_gvs();
  } else if (client == "android" || client == "android_vr") {
    out.gvs[P::Https] = pot_policy(true, true, false, true);
    out.gvs[P::Dash] = pot_policy(true, true, false, true);
    out.gvs[P::Hls] = pot_policy(false, true, false, true);
    out.player = pot_policy(false, true);
  } else if (client == "ios") {
    out.gvs[P::Https] = pot_policy(true, true, false, true);
    // No DASH entry upstream: default all-false.
    out.gvs[P::Hls] = pot_policy(true, true, false, true);
    out.player = pot_policy(false, true);
  } else if (client == "tv_simply") {
    out.gvs[P::Https] = pot_policy(true, true);
    out.gvs[P::Dash] = pot_policy(true, true);
    out.gvs[P::Hls] = pot_policy(false, true);
  }
  // ios_producer/visionos/tv/tv_downgraded/tv_samsung and
  // unknown clients: upstream defaults, all flags false.
  return out;
}
YoutubePoTokenPolicy youtube_gvs_po_token_policy(
    const std::string& client, YoutubeStreamingProtocol protocol) {
  return youtube_client_po_token_policies(client).gvs[protocol];
}
bool youtube_gvs_pot_required(const YoutubePoTokenPolicy& policy,
                              bool is_premium_subscriber,
                              bool has_player_token) {
  return policy.required &&
         !(policy.not_required_with_player_token && has_player_token) &&
         !(policy.not_required_for_premium && is_premium_subscriber);
}
bool youtube_subs_pot_required(
    const YoutubePoTokenPolicy& policy, bool is_premium_subscriber,
    const std::vector<std::string>& exp_values) {
  for (const auto& exp : exp_values)
    if (exp == "xpe" || exp == "xpv") return true;
  return policy.required &&
         !(policy.not_required_for_premium && is_premium_subscriber);
}
bool youtube_pot_fetch_required_arg(bool effective_required,
                                    const YoutubePoTokenPolicy& policy) {
  return effective_required || policy.recommended;
}
YoutubeFetchPotPolicy youtube_fetch_po_token_policy(
    const std::string& fetch_pot_arg, bool required_arg) {
  std::string mode = fetch_pot_arg;
  if (mode != "never" && mode != "auto" && mode != "always")
    mode = "auto";
  if (mode == "never")
    return {mode, YoutubeFetchPotDecision::SkipNever};
  if (mode == "auto" && !required_arg)
    return {mode, YoutubeFetchPotDecision::SkipNotRequired};
  return {mode, YoutubeFetchPotDecision::Fetch};
}
bool youtube_fetch_pot_allowed(const std::string& fetch_pot_arg,
                               bool required_arg) {
  return youtube_fetch_po_token_policy(fetch_pot_arg, required_arg)
      .allowed();
}
Value youtube_po_token_policy_value(const YoutubePoTokenPolicy& policy) {
  return Value::object({
      {"required", Value(policy.required)},
      {"recommended", Value(policy.recommended)},
      {"not_required_for_premium",
       Value(policy.not_required_for_premium)},
      {"not_required_with_player_token",
       Value(policy.not_required_with_player_token)},
  });
}

Value youtube_build_innertube_client(const std::string& client,
                                     Value ytcfg) {
  ytcfg = ytcfg.deep_copy();
  auto set_default = [&](const char* k, Value v) {
    if (!ytcfg.find(k)) ytcfg.set(k, v);
  };
  set_default("INNERTUBE_HOST", Value("www.youtube.com"));
  set_default("REQUIRE_JS_PLAYER", Value(true));
  set_default("FORCE_STS_SUFFIX", Value(false));
  set_default("DISCARD_FETCHED_CONFIG", Value(false));
  set_default("REQUIRE_AUTH", Value(false));
  set_default("SUPPORTS_COOKIES", Value(false));
  set_default("SUPPORTS_AD_PLAYBACK_CONTEXT", Value(false));
  set_default("PLAYER_PARAMS", Value());
  {
    // PO-token policy defaults from the per-client table; fill
    // any protocol missing from a caller-supplied GVS object.
    auto policies = youtube_client_po_token_policies(client);
    Value gvs = Value::object({});
    if (const Value* existing = ytcfg.find("GVS_PO_TOKEN_POLICY");
        existing && existing->is_object())
      gvs = existing->deep_copy();
    for (const auto& [proto, policy] : policies.gvs) {
      std::string name = youtube_streaming_protocol_name(proto);
      if (!gvs.find(name))
        gvs.set(name, youtube_po_token_policy_value(policy));
    }
    ytcfg.set("GVS_PO_TOKEN_POLICY", gvs);
    set_default("PLAYER_PO_TOKEN_POLICY",
                youtube_po_token_policy_value(policies.player));
    set_default("SUBS_PO_TOKEN_POLICY",
                youtube_po_token_policy_value(policies.subs));
  }
  Value context = Value::object({});
  if (const Value* c = ytcfg.find("INNERTUBE_CONTEXT");
      c && c->is_object())
    context = c->deep_copy();
  Value client_obj = Value::object({});
  if (const Value* c = context.find("client"); c && c->is_object())
    client_obj = c->deep_copy();
  if (!client_obj.find("hl")) client_obj.set("hl", Value("en"));
  context.set("client", client_obj);
  ytcfg.set("INNERTUBE_CONTEXT", context);
  // BASE_CLIENTS reversed through qualities(): ios 0, android
  // 10, mweb 20, web 30, tv 40; unknown base (visionos) -10.
  static const std::vector<std::string> kBase = {
      "ios", "android", "mweb", "web", "tv"};
  auto split = youtube_split_innertube_client(client);
  int priority = -1;
  for (size_t i = 0; i < kBase.size(); ++i)
    if (kBase[i] == split.base) priority = static_cast<int>(i);
  ytcfg.set("priority", Value(10 * priority));
  if (split.variant && *split.variant == "embedded")
    ytcfg = youtube_fix_embedded_ytcfg(ytcfg);
  return ytcfg;
}

std::string youtube_generate_audio_pivot_params(
    const std::string& video_id) {
  std::string pb;
  pb += '\xf2'; pb += '\x05'; pb += '+'; pb += '\n'; pb += ')';
  pb += '\x12'; pb += '\'';
  for (char tag : {'\n', '\x12', '\x1a'}) {
    pb += tag;
    pb += '\x0b';
    pb += video_id;
  }
  std::string b64 = base64_encode_bytes(
      Bytes(pb.begin(), pb.end()));
  std::string out;
  for (char c : b64) {
    if (c == '=') out += "%3D";
    else if (c == '+') out += "%2B";
    // Upstream urllib.parse.quote defaults to safe='/'; keep '/'
    // literal to match _generate_audio_pivot_params exactly.
    else out += c;
  }
  return out;
}

bool youtube_supported_lang_code(const std::string& code) {
  static const std::set<std::string> kCodes = {
      "af","az","id","ms","bs","ca","cs","da","de","et","en-IN",
      "en-GB","en","es","es-419","es-US","eu","fil","fr","fr-CA",
      "gl","hr","zu","is","it","sw","lv","lt","hu","nl","no","uz",
      "pl","pt-PT","pt","ro","sq","sk","sl","sr-Latn","fi","sv",
      "vi","tr","be","bg","ky","kk","mk","mn","ru","sr","uk","el",
      "hy","iw","ur","ar","fa","ne","mr","hi","as","bn","pa","gu",
      "or","ta","te","kn","ml","si","th","lo","my","ka","am","km",
      "zh-CN","zh-TW","zh-HK","ja","ko"};
  return kCodes.count(code) > 0;
}

std::optional<std::string> youtube_preferred_lang(const Value& params) {
  auto langs = configuration_arg(params, "lang", "youtube",
                                 std::nullopt, true);
  if (langs.empty() || langs[0].empty()) return std::nullopt;
  if (!youtube_supported_lang_code(langs[0])) return std::nullopt;
  return langs[0];
}

YoutubeAlertReport youtube_report_alerts(
    const std::vector<std::pair<std::string, std::string>>& alerts,
    bool fatal) {
  static const std::set<std::string> kIgnored = {
      "Unavailable videos will be hidden during playback"};
  std::vector<std::pair<std::string, std::string>> errors, warnings;
  for (const auto& [type, message] : alerts) {
    std::string lower = type;
    for (auto& c : lower) c = std::tolower((unsigned char)c);
    if (lower == "error" && fatal)
      errors.push_back({type, message});
    else if (!kIgnored.count(message))
      warnings.push_back({type, message});
  }
  YoutubeAlertReport report;
  for (const auto& [type, message] : warnings)
    report.warnings.push_back("YouTube said: " + type + " - " + message);
  for (size_t i = 0; i + 1 < errors.size(); ++i)
    report.warnings.push_back("YouTube said: " + errors[i].first +
                              " - " + errors[i].second);
  if (!errors.empty())
    report.error = "YouTube said: " + errors.back().second;
  return report;
}

YoutubeAlertReport youtube_extract_and_report_alerts(
    const Value& data, bool fatal) {
  return youtube_report_alerts(youtube_extract_alerts(data), fatal);
}

Value youtube_get_default_ytcfg(const std::string& client) {
  const Value* cfg = innertube_clients_table().find(client);
  if (!cfg) return Value();  // upstream: KeyError
  return cfg->deep_copy();
}

std::string youtube_get_innertube_host(const std::string& client) {
  return youtube_get_default_ytcfg(client).get_string("INNERTUBE_HOST");
}

Value youtube_ytcfg_get_safe(const Value& ytcfg,
                             const std::vector<std::string>& path,
                             const std::string& default_client) {
  auto dig = [&](const Value& root) -> Value {
    const Value* cur = &root;
    for (const auto& key : path) {
      if (!cur->is_object()) return Value();
      cur = cur->find(key);
      if (!cur) return Value();
    }
    return cur->deep_copy();
  };
  Value value = dig(ytcfg);
  if (value.truthy()) return value;  // upstream: `or` fallback
  return dig(youtube_get_default_ytcfg(default_client));
}

std::optional<YoutubeYtcfgDownloadPlan> youtube_ytcfg_download_plan(
    const std::string& client, const std::string& video_id,
    bool authenticated) {
  static const std::map<std::string, std::string> kUrls = {
      {"mweb", "https://m.youtube.com"},
      {"web", "https://www.youtube.com"},
      {"web_safari", "https://www.youtube.com"},
      {"web_music", "https://music.youtube.com"},
      {"web_creator", "https://studio.youtube.com"},
      {"tv", "https://www.youtube.com/tv"},
      {"tv_downgraded", "https://www.youtube.com/tv"},
      {"tv_samsung", "https://www.youtube.com/tv"}};
  std::string url;
  if (client == "web_embedded")
    url = "https://www.youtube.com/embed/" + video_id + "?html5=1";
  else if (auto it = kUrls.find(client); it != kUrls.end())
    url = it->second;
  else
    return std::nullopt;
  Value default_ytcfg = youtube_get_default_ytcfg(client);
  if (default_ytcfg.get_bool("REQUIRE_AUTH") && !authenticated)
    return std::nullopt;
  YoutubeYtcfgDownloadPlan plan;
  plan.url = url;
  std::string label = client;
  for (auto& c : label)
    if (c == '_') c = ' ';
  size_t b = label.find_first_not_of(' ');
  size_t e = label.find_last_not_of(' ');
  plan.note = "Downloading " +
              (b == std::string::npos
                   ? std::string()
                   : label.substr(b, e - b + 1)) +
              " client config";
  if (auto ua = nested_str(
          default_ytcfg,
          {"INNERTUBE_CONTEXT", "client", "userAgent"}))
    plan.headers["User-Agent"] = *ua;
  if (auto ref = nested_str(
          default_ytcfg,
          {"INNERTUBE_CONTEXT", "thirdParty", "embedUrl"}))
    plan.headers["Referer"] = *ref;
  return plan;
}

Value youtube_finalize_downloaded_ytcfg(const std::string& client,
                                        Value ytcfg,
                                        bool authenticated) {
  ytcfg = ytcfg.deep_copy();
  auto split = youtube_split_innertube_client(client);
  if (split.variant && *split.variant == "embedded")
    ytcfg = youtube_fix_embedded_ytcfg(ytcfg);
  if (client == "tv" && !authenticated) {
    if (const Value* ctx = ytcfg.find("INNERTUBE_CONTEXT");
        ctx && ctx->is_object()) {
      Value context = ctx->deep_copy();
      if (const Value* cl = context.find("client");
          cl && cl->is_object()) {
        Value client_obj = cl->deep_copy();
        if (const Value* ci = client_obj.find("configInfo");
            ci && ci->is_object()) {
          Value config_info = ci->deep_copy();
          config_info.erase("appInstallData");
          client_obj.set("configInfo", config_info);
          context.set("client", client_obj);
          ytcfg.set("INNERTUBE_CONTEXT", context);
        }
      }
    }
  }
  return ytcfg;
}

bool youtube_login_required(bool login_required_flag,
                            bool authenticated) {
  return login_required_flag && !authenticated;
}

bool youtube_skip_webpage(const std::vector<std::string>& skip_args) {
  return std::find(skip_args.begin(), skip_args.end(), "webpage") !=
         skip_args.end();
}

bool youtube_should_set_consent(bool has_auth_cookies,
                                const std::string& socs_value) {
  if (has_auth_cookies) return false;
  if (!socs_value.empty() && socs_value.rfind("CAA", 0) != 0)
    return false;
  return true;
}

std::string youtube_pref_cookie_value(const std::string& existing,
                                      const std::string& lang) {
  // dict(parse_qsl(existing)) then update + urlencode: values
  // are percent/plus-decoded and re-encoded, blank values are
  // dropped, a repeated key keeps its first position with the
  // last value (Python dict assignment).
  std::vector<std::pair<std::string, std::string>> pairs;
  auto set = [&](const std::string& key, const std::string& value) {
    for (auto& pair : pairs) {
      if (pair.first == key) {
        pair.second = value;
        return;
      }
    }
    pairs.emplace_back(key, value);
  };
  size_t start = 0;
  while (start < existing.size()) {
    size_t amp = existing.find('&', start);
    std::string part = existing.substr(
        start, amp == std::string::npos ? std::string::npos
                                        : amp - start);
    size_t eq = part.find('=');
    if (eq != std::string::npos && eq + 1 < part.size())
      set(url_unquote_plus(part.substr(0, eq)),
          url_unquote_plus(part.substr(eq + 1)));
    if (amp == std::string::npos) break;
    start = amp + 1;
  }
  set("hl", lang.empty() ? "en" : lang);
  set("tz", "UTC");
  std::string out;
  for (const auto& pair : pairs) {
    if (!out.empty()) out += "&";
    out += url_quote_plus(pair.first) + "=" +
           url_quote_plus(pair.second);
  }
  return out;
}

bool youtube_has_auth_cookies(
    const std::vector<std::string>& cookie_names) {
  auto has = [&](const char* name) {
    return std::find(cookie_names.begin(), cookie_names.end(),
                     name) != cookie_names.end();
  };
  return has("LOGIN_INFO") &&
         (has("SAPISID") || has("__Secure-1PAPISID") ||
          has("__Secure-3PAPISID"));
}

bool youtube_has_auth_cookie_values(
    const std::map<std::string, std::string>& cookies) {
  if (!cookies.count("LOGIN_INFO")) return false;
  YoutubeSidCookies sid = youtube_get_sid_cookies(cookies);
  return sid.sapisid || sid.sapisid_1p || sid.sapisid_3p;
}

std::string youtube_login_hint(const std::string& cookie_hint) {
  return cookie_hint +
         ". Also see  https://github.com/yt-dlp/yt-dlp/wiki/"
         "Extractors#exporting-youtube-cookies  for tips on "
         "effectively exporting YouTube cookies";
}

std::optional<std::string> youtube_download_ytcfg_url(
    const std::string& client, const std::string& video_id) {
  if (client == "mweb") return std::string("https://m.youtube.com");
  if (client == "web" || client == "web_safari")
    return std::string("https://www.youtube.com");
  if (client == "web_music") return std::string("https://music.youtube.com");
  if (client == "web_creator")
    return std::string("https://studio.youtube.com");
  if (client == "web_embedded")
    return "https://www.youtube.com/embed/" + video_id + "?html5=1";
  if (client == "tv" || client == "tv_downgraded" ||
      client == "tv_samsung")
    return std::string("https://www.youtube.com/tv");
  return std::nullopt;
}

YoutubeCookieAuthInit youtube_initialize_cookie_auth(
    bool has_auth_cookies) {
  if (!has_auth_cookies) return {};
  return {true, "Found YouTube account cookies"};
}


namespace {
std::string sha1_hex(const std::string& data) {
  unsigned char digest[EVP_MAX_MD_SIZE];
  unsigned int len = 0;
  EVP_Digest(data.data(), data.size(), digest, &len, EVP_sha1(), nullptr);
  static const char* hex = "0123456789abcdef";
  std::string out;
  for (unsigned int i = 0; i < len; ++i) {
    out += hex[digest[i] >> 4];
    out += hex[digest[i] & 15];
  }
  return out;
}
bool header_value_safe(const std::string& v) {
  return v.find_first_of("\r\n") == std::string::npos;
}
}  // namespace

std::string youtube_make_sid_authorization(
    const std::string& scheme, const std::string& sid,
    const std::string& origin,
    const std::vector<std::pair<std::string, std::string>>&
        additional_parts,
    long long timestamp) {
  std::string ts = std::to_string(timestamp);
  std::vector<std::string> hash_parts;
  if (!additional_parts.empty()) {
    std::string joined;
    for (size_t i = 0; i < additional_parts.size(); ++i) {
      if (i) joined += ':';
      joined += additional_parts[i].second;
    }
    hash_parts.push_back(joined);
  }
  hash_parts.push_back(ts);
  hash_parts.push_back(sid);
  hash_parts.push_back(origin);
  std::string hash_input;
  for (size_t i = 0; i < hash_parts.size(); ++i) {
    if (i) hash_input += ' ';
    hash_input += hash_parts[i];
  }
  std::string out = scheme + " " + ts + "_" + sha1_hex(hash_input);
  if (!additional_parts.empty()) {
    out += '_';
    for (const auto& part : additional_parts) out += part.first;
  }
  return out;
}


std::map<std::string, std::string> youtube_generate_cookie_auth_headers(
    const std::optional<std::string>& delegated_session_id,
    const std::optional<long long>& session_index,
    const std::optional<std::string>& authorization,
    const std::string& origin, bool logged_in) {
  std::map<std::string, std::string> headers;
  bool has_delegated =
      delegated_session_id && !delegated_session_id->empty() &&
      header_value_safe(*delegated_session_id);
  if (has_delegated) headers["X-Goog-PageId"] = *delegated_session_id;
  if (has_delegated || session_index)
    headers["X-Goog-AuthUser"] =
        std::to_string(session_index.value_or(0));
  if (authorization && header_value_safe(*authorization) &&
      header_value_safe(origin)) {
    headers["Authorization"] = *authorization;
    headers["X-Origin"] = origin;
  }
  if (logged_in) headers["X-Youtube-Bootstrap-Logged-In"] = "true";
  return headers;
}

bool youtube_download_should_retry(
    bool is_network_error, bool is_http_error, int http_status,
    const std::vector<int>& retry_on_status) {
  if (!is_network_error) return false;
  if (!is_http_error) return true;
  const std::vector<int> fallback = {403, 429};
  const std::vector<int>& statuses =
      retry_on_status.empty() ? fallback : retry_on_status;
  // Upstream retries when the status is NOT in retry_on_status
  // (default 403/429): those statuses break out immediately.
  return std::find(statuses.begin(), statuses.end(), http_status) ==
         statuses.end();
}

// ---- YouTube authentication (see youtube_base.hpp) ----
namespace {
const char* kCookieHowtoWikiUrl =
    "https://github.com/yt-dlp/yt-dlp/wiki/Extractors"
    "#exporting-youtube-cookies";
bool param_present(const Value& params, const char* key) {
  const Value* v = params.find(key);
  return v && !v->is_null();
}
Cookie youtube_domain_cookie(const std::string& name,
                             const std::string& value, bool secure) {
  // _set_cookie('.youtube.com', ...): a domain cookie for
  // youtube.com and its subdomains, never any other origin;
  // the jar's matching enforces that on every send.
  Cookie c;
  c.name = name;
  c.value = value;
  c.domain = ".youtube.com";
  c.domain_specified = true;
  c.domain_initial_dot = true;
  c.path = "/";
  c.path_specified = true;
  c.secure = secure;
  c.host_only = false;
  return c;
}
// Python str(float): shortest round-trip, always with a '.'
// (or exponent/inf/nan spelling).
std::string python_float_str(double v) {
  if (std::isnan(v)) return "nan";
  if (std::isinf(v)) return v < 0 ? "-inf" : "inf";
  char buf[64];
  auto res = std::to_chars(buf, buf + sizeof(buf), v);
  std::string out(buf, res.ptr);
  if (out.find_first_of(".eE") == std::string::npos) out += ".0";
  return out;
}
bool youtube_https_origin(const std::string& url) {
  size_t scheme_end = url.find("://");
  if (scheme_end == std::string::npos) return false;
  if (lower(url.substr(0, scheme_end)) != "https") return false;
  std::string rest = url.substr(scheme_end + 3);
  size_t auth_end = rest.find_first_of("/?#");
  std::string authority = rest.substr(0, auth_end);
  size_t at = authority.rfind('@');
  if (at != std::string::npos) authority = authority.substr(at + 1);
  size_t colon = authority.rfind(':');
  if (colon != std::string::npos) authority = authority.substr(0, colon);
  std::string host = lower(authority);
  if (!host.empty() && host.back() == '.') host.pop_back();
  const std::string suffix = ".youtube.com";
  return host == "youtube.com" ||
         (host.size() > suffix.size() &&
          host.compare(host.size() - suffix.size(), suffix.size(),
                       suffix) == 0);
}
}  // namespace

std::string youtube_login_hint_for_method(
    const std::optional<std::string>& method,
    const std::string& netrc_machine) {
  const std::string cookies_hint =
      "See  https://github.com/yt-dlp/yt-dlp/wiki/FAQ"
      "#how-do-i-pass-cookies-to-yt-dlp  for how to manually "
      "pass cookies";
  const std::string password_hint =
      "--username and --password, --netrc-cmd, or --netrc (" +
      netrc_machine + ") to provide account credentials";
  if (!method) return "";
  if (*method == "any")
    return "Use --cookies, --cookies-from-browser, " +
           password_hint + ". " + cookies_hint;
  if (*method == "password") return "Use " + password_hint;
  if (*method == "cookies")
    return "Use --cookies-from-browser or --cookies for the "
           "authentication. " +
           cookies_hint;
  if (*method == "session_cookies")
    return "Use --cookies for the authentication "
           "(--cookies-from-browser might not work). " +
           cookies_hint;
  throw std::invalid_argument("unknown login hint method: " +
                              *method);
}

std::string youtube_login_hint() {
  return youtube_login_hint(youtube_login_hint_for_method("cookies"));
}

YoutubePerformLoginDecision youtube_perform_login_decision(
    const std::optional<std::string>& username) {
  if (!username || username->empty()) return {};
  if (username->rfind("oauth", 0) == 0)
    return {YoutubePerformLoginAction::kOAuthError,
            "Login with OAuth is no longer supported. " +
                youtube_login_hint()};
  return {YoutubePerformLoginAction::kPasswordWarning,
          "Login with password is not supported for YouTube. " +
              youtube_login_hint()};
}

std::map<std::string, std::string> youtube_cookies(
    const YoutubeDLCookieJar& jar, long long now_seconds) {
  std::map<std::string, std::string> out;
  for (const Cookie& c : jar.get_cookies_for_url(
           "https://www.youtube.com", now_seconds))
    out[c.name] = c.value.value_or("");
  return out;
}

bool youtube_is_authenticated(
    const std::map<std::string, std::string>& cookies) {
  return youtube_has_auth_cookie_values(cookies);
}

bool youtube_is_authenticated(const YoutubeDLCookieJar& jar,
                              long long now_seconds) {
  return youtube_is_authenticated(youtube_cookies(jar, now_seconds));
}

std::optional<std::string> youtube_check_login_required(
    bool login_required_flag, bool authenticated) {
  if (!youtube_login_required(login_required_flag, authenticated))
    return std::nullopt;
  // raise_login_required(..., method=None) appends no hint of
  // its own; the message already carries _youtube_login_hint.
  return "Login details are needed to download this content. " +
         youtube_login_hint();
}

std::optional<std::string> youtube_cookie_rotation_warning(
    bool passed_auth_cookies, bool has_auth_cookies_now) {
  if (!passed_auth_cookies || has_auth_cookies_now)
    return std::nullopt;
  return "The provided YouTube account cookies are no longer "
         "valid. They have likely been rotated in the browser "
         "as a security measure. For tips on how to effectively "
         "export YouTube cookies, refer to  " +
         std::string(kCookieHowtoWikiUrl) + " .";
}

YoutubeAuthInit youtube_initialize_auth(YoutubeDLCookieJar& jar,
                                        const Value& params,
                                        bool login_required_flag,
                                        long long now_seconds) {
  YoutubeAuthInit init;
  // initialize(): _perform_login only with a truthy username.
  // The password param is never read.
  std::optional<std::string> username;
  if (const Value* u = params.find("username");
      u && u->is_string())
    username = u->as_string();
  auto decision = youtube_perform_login_decision(username);
  if (decision.action == YoutubePerformLoginAction::kOAuthError) {
    init.error = decision.message;
    return init;
  }
  if (decision.action ==
      YoutubePerformLoginAction::kPasswordWarning)
    init.warnings.push_back(decision.message);
  else if (param_present(params, "username"))
    // Present but empty/non-string: upstream's gate skips
    // _perform_login for '' and would crash on a non-string;
    // warn explicitly instead of silently ignoring it. (An
    // empty username with cookies is the mark_watched gate's
    // business, not a login attempt, so only non-strings and
    // non-empty values reach here -- empty is skipped.)
    if (const Value* u = params.find("username");
        u && !u->is_string())
      init.warnings.push_back(
          youtube_perform_login_decision("user").message);
  if (!username || username->empty()) {
    const Value* usenetrc = params.find("usenetrc");
    if ((usenetrc && usenetrc->truthy()) ||
        param_present(params, "netrc_location") ||
        param_present(params, "netrc_cmd"))
      // Deviation: upstream reads the netrc entry and then
      // _perform_login warns/errors as above; netrc reading is
      // not ported, so say so instead of silently doing
      // nothing. (The CLI already explicit-errors these.)
      init.warnings.push_back(
          "Login with netrc is not supported for YouTube. " +
          youtube_login_hint());
  }
  // _preferred_lang (evaluated by _initialize_pref).
  std::string lang;
  auto langs = configuration_arg(params, "lang", "youtube",
                                 std::nullopt, true);
  if (!langs.empty() && !langs[0].empty()) {
    lang = langs[0];
    if (!youtube_supported_lang_code(lang)) {
      init.error =
          "Unsupported language code: " + lang +
          ". Supported language codes (case-sensitive): "
          "af, az, id, ms, bs, ca, cs, da, de, et, en-IN, "
          "en-GB, en, es, es-419, es-US, eu, fil, fr, fr-CA, "
          "gl, hr, zu, is, it, sw, lv, lt, hu, nl, no, uz, "
          "pl, pt-PT, pt, ro, sq, sk, sl, sr-Latn, fi, sv, "
          "vi, tr, be, bg, ky, kk, mk, mn, ru, sr, uk, el, "
          "hy, iw, ur, ar, fa, ne, mr, hi, as, bn, pa, gu, "
          "or, ta, te, kn, ml, si, th, lo, my, ka, am, km, "
          "zh-CN, zh-TW, zh-HK, ja, ko.";
      return init;
    }
    if (lang != "en")
      init.warnings.push_back(
          "Preferring \"" + lang +
          "\" translated fields. Note that some metadata "
          "extraction may fail or be incorrect.");
  }
  auto cookies = youtube_cookies(jar, now_seconds);
  bool has_auth = youtube_is_authenticated(cookies);
  // _initialize_pref, then _initialize_consent.
  auto pref = cookies.find("PREF");
  jar.set_cookie(youtube_domain_cookie(
      "PREF",
      youtube_pref_cookie_value(
          pref == cookies.end() ? "" : pref->second, lang),
      /*secure=*/false));
  auto socs = cookies.find("SOCS");
  if (youtube_should_set_consent(
          has_auth, socs == cookies.end() ? "" : socs->second))
    jar.set_cookie(
        youtube_domain_cookie("SOCS", "CAI", /*secure=*/true));
  // _initialize_cookie_auth + _check_login_required.
  auto cookie_auth = youtube_initialize_cookie_auth(has_auth);
  init.passed_auth_cookies = cookie_auth.passed_auth_cookies;
  init.debug = cookie_auth.debug;
  init.authenticated = has_auth;
  init.error =
      youtube_check_login_required(login_required_flag, has_auth);
  return init;
}

YoutubeAuthInit youtube_initialize_auth_ctx(
    std::shared_ptr<YoutubeDLCookieJar>& jar, const Value& params,
    bool login_required_flag,
    const std::function<void(const std::string&)>& warn) {
  if (!jar) jar = std::make_shared<YoutubeDLCookieJar>();
  YoutubeAuthInit init =
      youtube_initialize_auth(*jar, params, login_required_flag);
  if (warn)
    for (const std::string& w : init.warnings) warn(w);
  if (init.error) throw ExtractorError(*init.error, true);
  return init;
}

bool youtube_mark_watched_gate(const Value& params) {
  const Value* mw = params.find("mark_watched");
  if (!mw || !mw->truthy()) return false;
  return param_present(params, "username") ||
         param_present(params, "cookiefile") ||
         param_present(params, "cookiesfrombrowser");
}

std::optional<std::string> youtube_mark_watched_skip_warning(
    const Value& params) {
  const Value* mw = params.find("mark_watched");
  if (!mw || !mw->truthy() || youtube_mark_watched_gate(params))
    return std::nullopt;
  return "Not marking watched: no YouTube account cookies or "
         "login were provided. " +
         youtube_login_hint();
}

std::string youtube_generate_cpn(const unsigned char bytes[16]) {
  static const char* kAlphabet =
      "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ"
      "0123456789-_";
  std::string out;
  for (int i = 0; i < 16; ++i) out += kAlphabet[bytes[i] & 63];
  return out;
}

std::vector<YoutubeMarkWatchedStep> youtube_mark_watched_plan(
    const std::vector<Value>& player_responses,
    const std::string& cpn) {
  std::vector<YoutubeMarkWatchedStep> steps;
  const char* keys[2] = {"videostatsPlaybackUrl",
                         "videostatsWatchtimeUrl"};
  for (int is_full = 0; is_full < 2; ++is_full) {
    std::string label = is_full ? "fully " : "";
    YoutubeMarkWatchedStep step;
    step.note = "Marking " + label + "watched";
    // get_first(player_responses, ('playbackTracking', key,
    // 'baseUrl'), expected_type=url_or_none)
    std::optional<std::string> base_url;
    for (const Value& pr : player_responses) {
      const Value* tracking = pr.find("playbackTracking");
      const Value* entry =
          tracking ? tracking->find(keys[is_full]) : nullptr;
      const Value* url = entry ? entry->find("baseUrl") : nullptr;
      if (url && url->is_string()) {
        if (auto valid = url_or_none(url->as_string())) {
          base_url = valid;
          break;
        }
      }
    }
    if (!base_url || !youtube_https_origin(*base_url)) {
      step.warning = "Unable to mark " + label + "watched";
      steps.push_back(std::move(step));
      return steps;
    }
    QueryParams qs = parse_qs(*base_url);
    std::string len_str = "1.5";
    if (const auto* len = qs.get("len");
        len && !len->empty())
      len_str = len->front();
    // float(len) - 1; upstream raises ValueError on a
    // non-numeric len, here it is the same explicit warning as
    // a missing URL (marking watched is non-fatal upstream).
    char* end = nullptr;
    double video_length = std::strtod(len_str.c_str(), &end);
    bool len_ok = end != len_str.c_str();
    if (len_ok) {
      while (*end == ' ' || *end == '\t') ++end;
      len_ok = *end == '\0';
    }
    if (!len_ok) {
      step.warning = "Unable to mark " + label + "watched";
      steps.push_back(std::move(step));
      return steps;
    }
    std::string cmt = python_float_str(video_length - 1);
    qs.set("ver", {"2"});
    qs.set("cpn", {cpn});
    qs.set("cmt", {cmt});
    qs.set("el", {"detailpage"});
    if (is_full) {
      qs.set("st", {"0"});
      qs.set("et", {cmt});
    }
    std::string url = *base_url;
    std::string fragment;
    if (size_t hash = url.find('#'); hash != std::string::npos) {
      fragment = url.substr(hash);
      url.erase(hash);
    }
    if (size_t q = url.find('?'); q != std::string::npos)
      url.erase(q);
    step.url = url + "?" + urlencode_query(qs) + fragment;
    steps.push_back(std::move(step));
  }
  return steps;
}
}  // namespace ytdlp
