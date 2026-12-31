// See youtube_base.hpp for scope/deviations.
#include "youtube_base.hpp"
#include "extractor_net.hpp"
#include "cookies.hpp"
#include <algorithm>
#include <cctype>
#include <ctime>
#include <regex>
#include "utils_date.hpp"
#include "utils_parse.hpp"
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
  if (!initials.empty()) out += "-" + initials;  // join_nonempty default delim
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
void collect_badges(const Value& v, std::vector<const Value*>& out) {
  if (v.is_object()) {
    for (auto& [k, val] : v.as_object()) {
      bool is_badge = k.size() >= 13 &&
                      (k.compare(k.size() - 13, 13, "badgeRenderer") == 0 ||
                       k.compare(k.size() - 13, 13, "BadgeRenderer") == 0);
      if (is_badge && val.is_object()) out.push_back(&val);
      collect_badges(val, out);
    }
  } else if (v.is_array()) {
    for (auto& e : v.as_array()) collect_badges(e, out);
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
    std::string label = badge->get_string("label");
    if (label.empty()) label = digs(badge, {"accessibilityData", "label"});
    if (label.empty()) label = badge->get_string("tooltip");
    if (label.empty()) label = badge->get_string("iconTooltip");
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

std::optional<std::string> youtube_extract_client_name(
    const Value& ytcfg) {
  if (auto v = nested_str(ytcfg, {"INNERTUBE_CLIENT_NAME"}))
    return v;
  return nested_str(ytcfg,
                    {"INNERTUBE_CONTEXT", "client", "clientName"});
}

std::optional<std::string> youtube_extract_client_version(
    const Value& ytcfg) {
  if (auto v = nested_str(ytcfg, {"INNERTUBE_CLIENT_VERSION"}))
    return v;
  return nested_str(ytcfg,
                    {"INNERTUBE_CONTEXT", "client", "clientVersion"});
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

std::map<std::string, std::string> youtube_generate_api_headers(
    const Value& params, const Value& ytcfg,
    const std::optional<std::string>& visitor_data,
    const std::string& default_host) {
  std::map<std::string, std::string> headers;
  auto put = [&headers](const std::string& k,
                        const std::optional<std::string>& v) {
    if (v && !v->empty() &&
        v->find_first_of("\r\n") == std::string::npos)
      headers[k] = *v;
  };
  // INNERTUBE_CONTEXT_CLIENT_NAME is the numeric client id.
  std::optional<std::string> client_id;
  if (const Value* v = ytcfg.find("INNERTUBE_CONTEXT_CLIENT_NAME")) {
    if (v->is_number())
      client_id = std::to_string(
          static_cast<long long>(v->as_number()));
    else if (v->is_string())
      client_id = v->as_string();
  }
  put("X-YouTube-Client-Name", client_id);
  put("X-YouTube-Client-Version",
      youtube_extract_client_version(ytcfg));
  std::string host =
      youtube_select_api_hostname(params, std::nullopt, default_host);
  put("Origin", "https://" + host);
  if (auto vh = youtube_visitor_id_header(params, ytcfg, visitor_data))
    put(vh->first, vh->second);
  put("User-Agent",
      nested_str(ytcfg,
                 {"INNERTUBE_CONTEXT", "client", "userAgent"}));
  return headers;
}

Value youtube_extract_context(const Value& ytcfg,
                              const std::string& preferred_lang) {
  const Value* ctx = ytcfg.find("INNERTUBE_CONTEXT");
  Value context = ctx && ctx->is_object() ? ctx->deep_copy()
                                          : Value::object({});
  Value client = Value::object({});
  if (const Value* c = context.find("client");
      c && c->is_object())
    client = c->deep_copy();
  client.set("hl", Value(preferred_lang.empty() ? "en"
                                                : preferred_lang));
  client.set("timeZone", Value("UTC"));
  client.set("utcOffsetMinutes", Value(0));
  context.set("client", client);
  return context;
}

Value youtube_fix_embedded_ytcfg(Value ytcfg) {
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
  Value v = search_json(R"(ytcfg\.set\s*\(\s*)", webpage, "ytcfg",
                        std::nullopt, R"(\s*\)\s*;)",
                        R"({(?s:.+)})", false,
                        Value::object({}));
  return v.is_object() ? v : Value::object({});
}

std::optional<Value> youtube_extract_yt_initial_data(
    const std::string& webpage) {
  Value alt = search_json(
      R"(<script[^>]+\bid=["']yt-initial-data["'][^>]*>)",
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

Value youtube_build_innertube_client(const std::string& client,
                                     Value ytcfg) {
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
  static const std::vector<std::string> kBase = {
      "ios", "android", "mweb", "web", "tv"};
  auto split = youtube_split_innertube_client(client);
  int priority = 0;
  for (size_t i = 0; i < kBase.size(); ++i)
    if (kBase[i] == split.base) priority = static_cast<int>(i) + 1;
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
    else if (c == '/') out += "%2F";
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
  return youtube_build_innertube_client(client, Value::object({}));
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
    return *cur;
  };
  Value value = dig(ytcfg);
  if (!value.is_null()) return value;
  return dig(youtube_get_default_ytcfg(default_client));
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
  std::vector<std::pair<std::string, std::string>> pairs;
  size_t start = 0;
  while (start < existing.size()) {
    size_t amp = existing.find('&', start);
    std::string part = existing.substr(
        start, amp == std::string::npos ? std::string::npos
                                        : amp - start);
    size_t eq = part.find('=');
    if (eq != std::string::npos)
      pairs.emplace_back(part.substr(0, eq), part.substr(eq + 1));
    if (amp == std::string::npos) break;
    start = amp + 1;
  }
  auto set = [&](const std::string& key, const std::string& value) {
    for (auto& pair : pairs) {
      if (pair.first == key) {
        pair.second = value;
        return;
      }
    }
    pairs.emplace_back(key, value);
  };
  set("hl", lang.empty() ? "en" : lang);
  set("tz", "UTC");
  std::string out;
  for (const auto& pair : pairs) {
    if (!out.empty()) out += "&";
    out += pair.first + "=" + pair.second;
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

std::string youtube_login_hint(const std::string& cookie_hint) {
  return cookie_hint +
         ". Also see  https://github.com/yt-dlp/yt-dlp/wiki/"
         "Extractors#exporting-youtube-cookies  for tips on "
         "effectively exporting YouTube cookies";
}
}  // namespace ytdlp
