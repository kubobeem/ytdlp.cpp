// See youtube_video.hpp for scope/deviations.
#include "youtube_video.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <regex>

#include "extractor_net.hpp"
#include "utils_parse.hpp"
#include "utils_misc.hpp"
#include "utils_url.hpp"
#include "youtube_base.hpp"
#include "utils_html.hpp"
#include "utils_str.hpp"
#include "cookies.hpp"

namespace ytdlp {
namespace {

const Value* dig(const Value& v, std::initializer_list<const char*> keys) {
  const Value* cur = &v;
  for (const char* k : keys) {
    if (!cur) return nullptr;
    cur = cur->find(k);
  }
  return cur;
}
std::optional<std::string> dig_str(const Value& v,
                                   std::initializer_list<const char*> keys) {
  const Value* p = dig(v, keys);
  if (p && p->is_string()) return p->as_string();
  return std::nullopt;
}
bool starts_with(const std::string& s, const std::string& p) {
  return s.rfind(p, 0) == 0;
}
std::string replace_all(std::string s, const std::string& from,
                        const std::string& to) {
  size_t pos = 0;
  while ((pos = s.find(from, pos)) != std::string::npos) {
    s.replace(pos, from.size(), to);
    pos += to.size();
  }
  return s;
}
std::vector<std::string> split(const std::string& s, char delim) {
  std::vector<std::string> out;
  size_t start = 0;
  while (true) {
    size_t pos = s.find(delim, start);
    out.push_back(s.substr(start, pos == std::string::npos
                                      ? std::string::npos
                                      : pos - start));
    if (pos == std::string::npos) break;
    start = pos + 1;
  }
  return out;
}

const std::vector<std::pair<std::string, std::string>> kVariantMapV5 = {
    {"main", "player_ias.vflset/en_US/base.js"},
    {"tcc", "player_ias_tcc.vflset/en_US/base.js"},
    {"tce", "player_ias_tce.vflset/en_US/base.js"},
    {"es6", "player_es6.vflset/en_US/base.js"},
    {"es6_tcc", "player_es6_tcc.vflset/en_US/base.js"},
    {"es6_tce", "player_es6_tce.vflset/en_US/base.js"},
    {"tv", "tv-player-ias.vflset/tv-player-ias.js"},
    {"tv_tcc", "tv-player-ias-tcc.vflset/tv-player-ias-tcc.js"},
    {"tv_tce", "tv-player-ias-tce.vflset/tv-player-ias-tce.js"},
    {"tv_es6", "tv-player-es6.vflset/tv-player-es6.js"},
    {"tv_es6_tcc", "tv-player-es6-tcc.vflset/tv-player-es6-tcc.js"},
    {"tv_es6_tce", "tv-player-es6-tce.vflset/tv-player-es6-tce.js"},
    {"phone", "player-plasma-ias-phone-en_US.vflset/base.js"},
    {"phone_tcc", "player-plasma-ias-phone-tcc-en_US.vflset/base.js"},
    {"phone_tce", "player-plasma-ias-phone-tce-en_US.vflset/base.js"},
    {"plasma_es6", "player-plasma-es6-en_US.vflset/base.js"},
    {"plasma_es6_tcc", "player-plasma-es6-tcc-en_US.vflset/base.js"},
    {"plasma_es6_tce", "player-plasma-es6-tce-en_US.vflset/base.js"},
    {"embed", "player_embed.vflset/en_US/base.js"},
    {"embed_tcc", "player_embed_tcc.vflset/en_US/base.js"},
    {"embed_tce", "player_embed_tce.vflset/en_US/base.js"},
    {"embed_es6", "player_embed_es6.vflset/en_US/base.js"},
    {"embed_es6_tcc", "player_embed_es6_tcc.vflset/en_US/base.js"},
    {"embed_es6_tce", "player_embed_es6_tce.vflset/en_US/base.js"},
    {"house", "house_brand_player.vflset/en_US/base.js"},
    {"house_es6", "house_brand_player_es6.vflset/en_US/base.js"},
};
const std::vector<std::pair<std::string, std::string>> kVariantMapV8 = {
    {"tcl", "player_ias_tcl.vflset/en_US/base.js"},
    {"es6_tcl", "player_es6_tcl.vflset/en_US/base.js"},
    {"tv_tcl", "tv-player-ias-tcl.vflset/tv-player-ias-tcl.js"},
    {"tv_es6_tcl", "tv-player-es6-tcl.vflset/tv-player-es6-tcl.js"},
    {"phone_tcl", "player-plasma-ias-phone-tcl-en_US.vflset/base.js"},
    {"plasma_es6_tcl", "player-plasma-es6-tcl-en_US.vflset/base.js"},
    {"embed_tcl", "player_embed_tcl.vflset/en_US/base.js"},
    {"embed_es6_tcl", "player_embed_es6_tcl.vflset/en_US/base.js"},
};
std::optional<std::string> map_get(
    const std::vector<std::pair<std::string, std::string>>& m,
    const std::string& k) {
  for (auto& kv : m)
    if (kv.first == k) return kv.second;
  return std::nullopt;
}
bool map_has(const std::vector<std::pair<std::string, std::string>>& m,
             const std::string& k) {
  return map_get(m, k).has_value();
}
}  // namespace

const std::vector<std::pair<std::string, std::string>>&
youtube_player_js_variant_map() {
  static const std::vector<std::pair<std::string, std::string>> all = [] {
    auto v = kVariantMapV5;
    v.insert(v.end(), kVariantMapV8.begin(), kVariantMapV8.end());
    return v;
  }();
  return all;
}

std::pair<std::optional<std::string>, std::optional<std::string>>
youtube_get_player_js_version(const std::string& config_value) {
  if (config_value == "actual") return {std::nullopt, std::nullopt};
  static const std::regex re(R"([0-9]{5,}@[0-9a-f]{8,})");
  if (!std::regex_match(config_value, re))
    return {std::nullopt, std::nullopt};
  size_t at = config_value.find('@');
  return {config_value.substr(0, at), config_value.substr(at + 1)};
}

std::string youtube_player_js_variant(const std::string& config_value) {
  std::string variant = config_value.empty() ? "recommended" : config_value;
  if (variant == "recommended" || variant == "actual" ||
      map_has(youtube_player_js_variant_map(), variant))
    return variant;
  return "recommended";
}

std::optional<std::string> youtube_extract_player_info(
    const std::string& player_url) {
  if (player_url.empty()) return std::nullopt;
  static const std::regex re(R"(/s/player/([a-fA-F0-9]{8,})/)");
  std::smatch m;
  if (std::regex_search(player_url, m, re)) return m[1].str();
  return std::nullopt;
}

PlayerIdVariantPath youtube_get_player_id_variant_and_path(
    const std::string& player_url) {
  PlayerIdVariantPath out;
  out.player_id = youtube_extract_player_info(player_url);
  // urlparse(player_url).path
  std::string path = player_url;
  size_t scheme = path.find("://");
  if (scheme != std::string::npos) {
    size_t slash = path.find('/', scheme + 3);
    path = slash == std::string::npos ? "" : path.substr(slash);
  }
  size_t q = path.find_first_of("?#");
  if (q != std::string::npos) path = path.substr(0, q);
  std::string prefix = "/s/player/" + out.player_id.value_or("") + "/";
  out.player_path =
      starts_with(path, prefix) ? path.substr(prefix.size()) : path;
  for (auto& kv : youtube_player_js_variant_map())
    if (kv.second == out.player_path) out.variant = kv.first;
  if (!out.variant) {
    for (auto& kv : youtube_player_js_variant_map()) {
      std::string pat = replace_all(kv.second, ".", "\\.");
      pat = replace_all(pat, "en_US", "[a-zA-Z0-9_]+");
      if (std::regex_match(out.player_path, std::regex(pat))) {
        out.variant = kv.first;
        break;
      }
    }
  }
  return out;
}

std::string youtube_player_js_cache_key(const std::string& player_url) {
  auto info = youtube_get_player_id_variant_and_path(player_url);
  std::string variant = info.variant.value_or("");
  if (variant.empty()) {
    std::string p = info.player_path;
    if (p.size() >= 3 && p.substr(p.size() - 3) == ".js")
      p = p.substr(0, p.size() - 3);
    for (char& c : p)
      if (!std::isalnum(static_cast<unsigned char>(c))) c = '_';
    variant = p;
  }
  return info.player_id.value_or("") + "-" + variant;
}

std::optional<std::string> youtube_construct_player_url(
    const std::optional<std::string>& player_id_in,
    const std::optional<std::string>& variant_in,
    const std::optional<std::string>& player_url_in,
    const std::string& variant_config, const std::string& version_config) {
  std::string player_id, player_path, player_url;
  std::optional<std::string> variant = variant_in;
  if (player_url_in && !player_url_in->empty()) {
    player_url = *player_url_in;
    auto info = youtube_get_player_id_variant_and_path(player_url);
    if (!info.player_id) return std::nullopt;
    player_id = *info.player_id;
    variant = info.variant;
    player_path = info.player_path;
  } else if (player_id_in && variant_in) {
    player_id = *player_id_in;
    auto p = map_get(youtube_player_js_variant_map(), *variant_in);
    if (!p) return std::nullopt;
    player_path = *p;
    player_url = "https://www.youtube.com/s/player/" + player_id + "/" +
                 player_path;
  } else {
    return std::nullopt;
  }

  bool force_player_id = false, force_variant = false;
  auto override_id = youtube_get_player_js_version(version_config).second;
  if (override_id && *override_id != player_id) {
    force_player_id = true;
    player_id = *override_id;
  }
  std::string cfg_variant = youtube_player_js_variant(variant_config);
  if (cfg_variant != "actual" && cfg_variant != variant.value_or("")) {
    // Pick the STS family containing the actual variant.
    std::string default_variant = "tv";
    const std::vector<std::pair<std::string, std::string>>* target = nullptr;
    if (variant && map_has(kVariantMapV5, *variant)) {
      default_variant = "tv";
      target = &kVariantMapV5;
    } else if (variant && map_has(kVariantMapV8, *variant)) {
      default_variant = "tcl";
      target = &kVariantMapV8;
    }
    if (cfg_variant == "recommended") {
      force_variant = true;
      player_path =
          map_get(youtube_player_js_variant_map(), default_variant).value();
    } else if (target && map_has(*target, cfg_variant)) {
      force_variant = true;
      player_path = map_get(*target, cfg_variant).value();
    }
    // else: upstream warns (no target) or KeyErrors (cross-family);
    // keep original path (see header).
  }
  if (!force_player_id && !force_variant) return player_url;
  return "https://www.youtube.com/s/player/" + player_id + "/" + player_path;
}

std::optional<std::string> youtube_extract_player_url(
    const std::vector<Value>& ytcfgs, bool raw,
    const std::string& variant_config, const std::string& version_config) {
  std::optional<std::string> player_url;
  for (auto& cfg : ytcfgs) {
    if (auto u = dig_str(cfg, {"PLAYER_JS_URL"})) {
      player_url = u;
      break;
    }
    const Value* configs = dig(cfg, {"WEB_PLAYER_CONTEXT_CONFIGS"});
    if (configs && configs->is_object()) {
      for (auto& kv : configs->as_object()) {
        if (auto u = dig_str(kv.second, {"jsUrl"})) {
          player_url = u;
          break;
        }
      }
    }
    if (player_url) break;
  }
  if (!player_url) return std::nullopt;
  if (raw) return player_url;
  return youtube_construct_player_url(std::nullopt, std::nullopt, player_url,
                                      variant_config, version_config);
}

std::optional<Value> youtube_extract_chapters_from_json(
    const Value& data, std::optional<double> duration) {
  const Value* list = dig(data, {"playerOverlays", "playerOverlayRenderer",
                                 "decoratedPlayerBarRenderer",
                                 "decoratedPlayerBarRenderer", "playerBar",
                                 "chapteredPlayerBarRenderer", "chapters"});
  std::vector<std::pair<std::optional<double>, std::optional<std::string>>>
      chapters;
  if (list && list->is_array()) {
    for (auto& ch : list->as_array()) {
      std::optional<double> start;
      if (const Value* ms =
              dig(ch, {"chapterRenderer", "timeRangeStartMillis"}))
        start = float_or_none(*ms, 1000.0);
      // Upstream title is simpleText only (runs -> None -> null).
      chapters.emplace_back(
          start, dig_str(ch, {"chapterRenderer", "title", "simpleText"}));
    }
  }
  return extract_chapters_helper(chapters, duration);
}

Value youtube_extract_chapters_from_engagement_panel(
    const Value& data, std::optional<double> duration) {
  const Value* panels = dig(data, {"engagementPanels"});
  if (panels && panels->is_array()) {
    for (auto& panel : panels->as_array()) {
      const Value* contents =
          dig(panel, {"engagementPanelSectionListRenderer", "content",
                      "macroMarkersListRenderer", "contents"});
      if (!contents || !contents->is_array()) continue;
      std::vector<std::pair<std::optional<double>, std::optional<std::string>>>
          chapters;
      for (auto& item : contents->as_array()) {
        const Value* r = dig(item, {"macroMarkersListItemRenderer"});
        if (!r) continue;
        auto time_text = youtube_get_text(*r, {{"timeDescription"}});
        auto title = youtube_get_text(*r, {{"title"}});
        chapters.emplace_back(
            time_text ? parse_duration(*time_text) : std::nullopt, title);
      }
      auto result = extract_chapters_helper(chapters, duration);
      if (result && result->truthy()) return *result;
    }
  }
  return Value::array({});
}

std::optional<Value> youtube_extract_heatmap(const Value& data) {
  const Value* mutations =
      dig(data, {"frameworkUpdates", "entityBatchUpdate", "mutations"});
  if (!mutations || !mutations->is_array()) return std::nullopt;
  Value::Array out;
  for (auto& mut : mutations->as_array()) {
    auto type = dig_str(mut, {"payload", "macroMarkersListEntity",
                              "markersList", "markerType"});
    if (type != "MARKER_TYPE_HEATMAP") continue;
    const Value* markers = dig(mut, {"payload", "macroMarkersListEntity",
                                     "markersList", "markers"});
    if (!markers || !markers->is_array()) continue;
    for (auto& mk : markers->as_array()) {
      Value entry = Value::object({});
      if (const Value* s = mk.find("startMillis"))
        if (auto f = float_or_none(*s, 1000.0))
          entry.set("start_time", Value(*f));
      auto start_ms = mk.find("startMillis")
                          ? int_or_none(*mk.find("startMillis"))
                          : std::nullopt;
      auto dur_ms = mk.find("durationMillis")
                        ? int_or_none(*mk.find("durationMillis"))
                        : std::nullopt;
      if (start_ms && dur_ms)
        entry.set("end_time", Value((*start_ms + *dur_ms) / 1000.0));
      if (const Value* v = mk.find("intensityScoreNormalized"))
        if (auto f = float_or_none(*v)) entry.set("value", Value(*f));
      // traverse_obj dict template: an all-None marker becomes None
      // and is filtered out of the branching result.
      if (!entry.as_object().empty()) out.push_back(entry);
    }
  }
  if (out.empty()) return std::nullopt;
  return Value(std::move(out));
}

namespace {
Value opt_str_value(const std::optional<std::string>& s) {
  return s ? Value(*s) : Value();
}
// Upstream: parent or 'root' (empty string also becomes 'root').
std::string parent_or_root(const std::optional<std::string>& parent) {
  return parent && !parent->empty() ? *parent : "root";
}
std::optional<std::string> author_url_of(const Value& endpoint_holder,
                                         std::initializer_list<const char*> pre) {
  // (browseEndpoint.canonicalBaseUrl) or (commandMetadata...url)
  const Value* holder = dig(endpoint_holder, pre);
  if (!holder) return std::nullopt;
  // traverse_obj branches: a present canonicalBaseUrl is the result
  // (urljoin then rejects non-strings); only None/{} fall through
  // to the commandMetadata alternative.
  const Value* canonical =
      dig(*holder, {"browseEndpoint", "canonicalBaseUrl"});
  std::optional<std::string> rel;
  if (canonical && !canonical->is_null() &&
      !(canonical->is_object() && !canonical->truthy())) {
    if (!canonical->is_string()) return std::nullopt;
    rel = canonical->as_string();
  } else {
    rel = dig_str(*holder,
                  {"commandMetadata", "webCommandMetadata", "url"});
  }
  if (!rel) return std::nullopt;
  return urljoin("https://www.youtube.com", *rel);
}
}  // namespace

std::optional<Value> youtube_extract_comment(
    const Value& entities, const std::optional<std::string>& parent,
    long long now) {
  const Value* payload = nullptr;
  const Value* toolbar = nullptr;
  if (entities.is_array()) {
    for (auto& e : entities.as_array()) {
      // get_first(..., {dict}): non-dicts and {} are discarded, so
      // the first non-empty object payload of each kind wins.
      if (!payload) {
        const Value* p = dig(e, {"payload", "commentEntityPayload"});
        if (p && p->is_object() && p->truthy()) payload = p;
      }
      if (!toolbar) {
        const Value* t =
            dig(e, {"payload", "engagementToolbarStateEntityPayload"});
        if (t && t->is_object() && t->truthy()) toolbar = t;
      }
    }
  }
  if (!payload) return std::nullopt;
  auto comment_id = dig_str(*payload, {"properties", "commentId"});
  if (!comment_id || comment_id->empty()) return std::nullopt;
  std::string time_text =
      dig_str(*payload, {"properties", "publishedTime"}).value_or("");
  Value info = Value::object({});
  info.set("id", Value(*comment_id));
  info.set("parent", Value(parent_or_root(parent)));
  if (auto t = dig_str(*payload, {"properties", "content", "content"}))
    info.set("text", Value(*t));
  if (auto likes = dig_str(*payload, {"toolbar", "likeCountA11y"}))
    if (auto c = parse_count(*likes)) info.set("like_count", Value(*c));
  if (auto cid = dig_str(*payload, {"author", "channelId"}))
    if (auto u = youtube_ucid_or_none(*cid)) info.set("author_id", Value(*u));
  if (auto a = dig_str(*payload, {"author", "displayName"}))
    info.set("author", Value(*a));
  if (auto th = dig_str(*payload, {"author", "avatarThumbnailUrl"}))
    if (auto u = url_or_none(*th)) info.set("author_thumbnail", Value(*u));
  if (const Value* v = dig(*payload, {"author", "isCreator"});
      v && v->is_bool())
    info.set("author_is_uploader", Value(v->as_bool()));
  if (const Value* v = dig(*payload, {"author", "isVerified"});
      v && v->is_bool())
    info.set("author_is_verified", Value(v->as_bool()));
  if (auto u = author_url_of(*payload, {"author", "channelCommand",
                                         "innertubeCommand"}))
    info.set("author_url", Value(*u));
  if (!toolbar) {
    info.set("is_favorited", Value());
  } else {
    info.set("is_favorited",
             Value(dig_str(*toolbar, {"heartState"}) ==
                   "TOOLBAR_HEART_STATE_HEARTED"));
  }
  info.set("_time_text", Value(time_text));
  auto ts = youtube_parse_time_text(time_text, now);
  info.set("timestamp", ts ? Value(*ts) : Value());
  return info;
}

std::optional<Value> youtube_extract_comment_old(
    const Value& r, const std::optional<std::string>& parent, long long now) {
  auto comment_id = dig_str(r, {"commentId"});
  if (!comment_id || comment_id->empty()) return std::nullopt;
  Value info = Value::object({});
  info.set("id", Value(*comment_id));
  info.set("text", opt_str_value(youtube_get_text(r, {{"contentText"}})));
  auto likes = youtube_get_count(r, {{"voteCount"}});
  info.set("like_count", likes ? Value(*likes) : Value());
  std::optional<std::string> author_id;
  if (auto bid = dig_str(r, {"authorEndpoint", "browseEndpoint", "browseId"}))
    author_id = youtube_ucid_or_none(*bid);
  info.set("author_id", opt_str_value(author_id));
  info.set("author", opt_str_value(youtube_get_text(r, {{"authorText"}})));
  std::optional<std::string> thumb;
  if (const Value* thumbs = dig(r, {"authorThumbnail", "thumbnails"});
      thumbs && thumbs->is_array() && !thumbs->as_array().empty())
    if (auto u = dig_str(thumbs->as_array().back(), {"url"}))
      thumb = url_or_none(*u);
  info.set("author_thumbnail", opt_str_value(thumb));
  info.set("parent", Value(parent_or_root(parent)));
  std::string time_text =
      youtube_get_text(r, {{"publishedTimeText"}}).value_or("");
  info.set("_time_text", Value(time_text));
  auto ts = youtube_parse_time_text(time_text, now);
  info.set("timestamp", ts ? Value(*ts) : Value());
  info.set("author_url", opt_str_value(author_url_of(r, {"authorEndpoint"})));
  if (const Value* v = r.find("authorIsChannelOwner");
      v && !v->is_null())
    info.set("author_is_uploader", *v);
  if (const Value* abr =
          dig(r, {"actionButtons", "commentActionButtonsRenderer"});
      abr && abr->is_object() && abr->truthy())
    info.set("is_favorited", Value(abr->contains("creatorHeart")));
  Value badge_list = Value::array({});
  if (const Value* b = r.find("authorCommentBadge"))
    badge_list.as_array().push_back(*b);
  else
    badge_list.as_array().push_back(Value());
  if (youtube_has_badge(youtube_extract_badges(badge_list), "VERIFIED"))
    info.set("author_is_verified", Value(true));
  if (const Value* pinned = r.find("pinnedCommentBadge");
      pinned && pinned->truthy())
    info.set("is_pinned", Value(true));
  return info;
}

Value youtube_get_checkok_params() {
  return Value::object(
      {{"contentCheckOk", Value(true)}, {"racyCheckOk", Value(true)}});
}

Value youtube_generate_player_context(
    std::optional<long long> sts, bool use_ad_playback_context,
    const std::optional<std::string>& encrypted_context) {
  Value context = Value::object(
      {{"html5Preference", Value("HTML5_PREF_WANTS")}});
  if (sts) context.set("signatureTimestamp", Value(*sts));
  if (encrypted_context && !encrypted_context->empty())
    context.set("encryptedHostFlags", Value(*encrypted_context));
  Value playback = Value::object({{"contentPlaybackContext", context}});
  if (use_ad_playback_context)
    playback.set("adPlaybackContext",
                 Value::object({{"pyv", Value(true)}}));
  Value out = Value::object({{"playbackContext", playback}});
  out.set("contentCheckOk", Value(true));
  out.set("racyCheckOk", Value(true));
  return out;
}

bool youtube_is_agegated(const Value& pr) {
  if (const Value* v = dig(pr, {"playabilityStatus",
                                "desktopLegacyAgeGateReason"});
      v && v->truthy())
    return true;
  static const char* reasons[] = {"confirm your age", "age-restricted",
                                  "inappropriate", "age_verification_required",
                                  "age_check_required"};
  for (const char* key : {"status", "reason"}) {
    auto val = dig_str(pr, {"playabilityStatus", key});
    if (!val) continue;
    for (const char* expected : reasons)
      if (val->find(expected) != std::string::npos) return true;
  }
  return false;
}
bool youtube_is_gated_community(const Value& pr) {
  return dig_str(pr, {"playabilityStatus", "status"}) == "LOGIN_REQUIRED" &&
         dig_str(pr, {"playabilityStatus", "reason"}) == "Please sign in";
}
bool youtube_is_unplayable(const Value& pr) {
  return dig_str(pr, {"playabilityStatus", "status"}) == "UNPLAYABLE";
}
bool youtube_is_error_response(const Value& pr) {
  return dig_str(pr, {"playabilityStatus", "status"}) == "ERROR";
}

int youtube_age_limit(std::optional<bool> is_family_safe,
                      const std::optional<std::string>& meta_family_friendly,
                      const std::optional<std::string>& og_age_restriction) {
  return (is_family_safe == std::optional<bool>(false) ||
          meta_family_friendly == std::optional<std::string>("false") ||
          og_age_restriction == std::optional<std::string>("18+"))
             ? 18
             : 0;
}

std::optional<std::string> youtube_video_availability(
    const std::vector<std::string>& badges,
    std::optional<bool> is_private_detail,
    std::optional<bool> is_unlisted_micro, bool has_initial_data,
    int age_limit) {
  auto has = [&](const char* t) { return youtube_has_badge(badges, t); };
  if (has("AVAILABILITY_PUBLIC")) return std::string("public");
  // is_private = badge or get_first(isPrivate, bool): a present
  // badge forces True, otherwise the detail value (or unknown).
  std::optional<bool> is_private =
      has("AVAILABILITY_PRIVATE") ? std::optional<bool>(true)
                                  : is_private_detail;
  auto needs = [&](const char* t) -> std::optional<bool> {
    if (has_initial_data && is_private) return has(t);
    return std::nullopt;
  };
  std::optional<bool> is_unlisted;
  if (is_private)
    is_unlisted = has("AVAILABILITY_UNLISTED")
                      ? std::optional<bool>(true)
                      : is_unlisted_micro;
  return availability(is_private, needs("AVAILABILITY_PREMIUM"),
                      needs("AVAILABILITY_SUBSCRIPTION"), age_limit >= 18,
                      is_unlisted);
}

std::optional<YoutubeNoFormatsError> youtube_classify_no_formats(
    const std::vector<Value>& statuses, bool is_authenticated) {
  auto first_obj = [&](std::initializer_list<const char*> path)
      -> const Value* {
    for (const auto& st : statuses) {
      const Value* v = dig(st, path);
      if (v && v->is_object()) return v;
    }
    return nullptr;
  };
  const Value* pemr = first_obj({"errorScreen", "playerErrorMessageRenderer"});
  const Value* ivm = first_obj({"errorScreen", "playerInterstitialRenderer",
                                "content", "interstitialViewModel"});
  std::string reason;
  if (pemr)
    if (auto t = youtube_get_text(*pemr, {{"reason"}})) reason = *t;
  if (reason.empty())
    for (const auto& st : statuses)
      if (auto r = dig_str(st, {"reason"}); r && !r->empty()) {
        reason = *r;
        break;
      }
  if (reason.empty() && ivm)
    if (auto t = dig_str(*ivm, {"title", "content"})) reason = *t;
  std::optional<std::string> subreason;
  if (pemr) subreason = clean_html(youtube_get_text(*pemr, {{"subreason"}}));
  if ((!subreason || subreason->empty()) && ivm)
    subreason = clean_html(dig_str(*ivm, {"description", "content"}));
  if (subreason && !subreason->empty()) {
    if (starts_with(*subreason,
                    "The uploader has not made this video available in "
                    "your country"))
      return YoutubeNoFormatsError{"geo", *subreason};
    if (*subreason != reason) reason += ". " + *subreason;
  }
  if (reason.empty()) return std::nullopt;
  std::string lower_reason = reason;
  std::transform(lower_reason.begin(), lower_reason.end(),
                 lower_reason.begin(),
                 [](unsigned char ch) { return std::tolower(ch); });
  auto strip = [](std::string v) {
    size_t b = v.find_first_not_of(" \t\r\n");
    if (b == std::string::npos) return std::string();
    size_t e = v.find_last_not_of(" \t\r\n");
    return v.substr(b, e - b + 1);
  };
  if (lower_reason.find("sign in") != std::string::npos) {
    reason = remove_end(reason, "This helps protect our community. Learn more");
    reason = remove_end(strip(reason), ".") + ". " +
             youtube_login_hint(
                 "Use --cookies-from-browser or --cookies for the "
                 "authentication. See  https://github.com/yt-dlp/yt-dlp/"
                 "wiki/FAQ#how-do-i-pass-cookies-to-yt-dlp  for how to "
                 "manually pass cookies");
    return YoutubeNoFormatsError{"sign_in", reason};
  }
  if (first_obj({"errorScreen", "playerCaptchaViewModel"}))
    return YoutubeNoFormatsError{
        "captcha",
        reason + ". YouTube is requiring a captcha challenge before playback"};
  if (reason.find("This content isn't available, try again later") !=
      std::string::npos)
    return YoutubeNoFormatsError{
        "rate_limited",
        remove_end(strip(reason), ".") + ". " +
            (is_authenticated ? "Your account" : "The current session") +
            " has been rate-limited by YouTube for up to an hour. It is "
            "recommended to use `-t sleep` to add a delay between video "
            "requests to avoid exceeding the rate limit. For more "
            "information, refer to  https://github.com/yt-dlp/yt-dlp/wiki/"
            "Extractors#this-content-isnt-available-try-again-later"};
  return YoutubeNoFormatsError{"generic", reason};
}

std::vector<Value> youtube_extract_storyboard(
    const std::vector<Value>& player_responses, double duration) {
  std::string spec;
  for (auto& pr : player_responses) {
    if (auto s = dig_str(pr, {"storyboards", "playerStoryboardSpecRenderer",
                              "spec"})) {
      spec = *s;
      break;
    }
  }
  auto parts = split(spec, '|');
  std::reverse(parts.begin(), parts.end());
  std::string base = parts.empty() ? "" : parts.back();
  if (!parts.empty()) parts.pop_back();
  auto base_url = base.empty()
                      ? std::nullopt
                      : url_or_none(urljoin("https://i.ytimg.com/", base)
                                        .value_or(""));
  std::vector<Value> out;
  if (!base_url) return out;
  long long L = static_cast<long long>(parts.size()) - 1;
  for (size_t i = 0; i < parts.size(); i++) {
    auto args = split(parts[i], '#');
    if (args.size() != 8) continue;
    std::vector<std::optional<long long>> counts;
    bool ok = true;
    for (int j = 0; j < 5; j++) {
      counts.push_back(int_or_none(Value(args[j])));
      if (!counts.back() || *counts.back() == 0) ok = false;
    }
    if (!ok) continue;
    long long width = *counts[0], height = *counts[1],
              frame_count = *counts[2], cols = *counts[3], rows = *counts[4];
    std::string url = replace_all(*base_url, "$L", std::to_string(L - (long long)i));
    url = replace_all(url, "$N", args[6]) + "&sigh=" + args[7];
    double fragment_count =
        static_cast<double>(frame_count) / (cols * rows);
    double fragment_duration = duration / fragment_count;
    Value::Array fragments;
    for (long long j = 0; j < std::ceil(fragment_count); j++) {
      fragments.push_back(Value::object({
          {"url", Value(replace_all(url, "$M", std::to_string(j)))},
          {"duration", Value(std::min(fragment_duration,
                                       duration - j * fragment_duration))},
      }));
    }
    out.push_back(Value::object({
        {"format_id", Value("sb" + std::to_string(i))},
        {"format_note", Value("storyboard")},
        {"ext", Value("mhtml")},
        {"protocol", Value("mhtml")},
        {"acodec", Value("none")},
        {"vcodec", Value("none")},
        {"url", Value(url)},
        {"width", Value(width)},
        {"height", Value(height)},
        {"fps", Value(frame_count / duration)},
        {"rows", Value(rows)},
        {"columns", Value(cols)},
        {"fragments", Value(std::move(fragments))},
    }));
  }
  return out;
}

WebpageEmbeds youtube_extract_embeds_from_webpage(const std::string& webpage) {
  WebpageEmbeds out;
  static const std::regex invidious(
      R"RE(<link rel="alternate" href="(https://www\.youtube\.com/watch\?v=[0-9A-Za-z_-]{11})")RE");
  std::smatch m;
  if (std::regex_search(webpage, m, invidious)) {
    out.invidious_url = m[1].str();
    return out;
  }
  static const std::regex lazy(R"RE(class="lazyYT" data-youtube-id="([^"]+)")RE");
  for (auto it = std::sregex_iterator(webpage.begin(), webpage.end(), lazy);
       it != std::sregex_iterator(); ++it)
    out.video_ids.push_back((*it)[1].str());
  static const std::regex yvii(
      R"RE(<div[^>]+class=(['"])[^'"]*\byvii_single_video_player\b[^'"]*\1[^>]+data-video_id=(['"])([^'"]+)\2)RE");
  for (auto it = std::sregex_iterator(webpage.begin(), webpage.end(), yvii);
       it != std::sregex_iterator(); ++it)
    out.video_ids.push_back((*it)[3].str());
  return out;
}
// ---- _extract_formats_and_subtitles pure parts ----
int youtube_format_quality_value(const std::optional<std::string>& quality) {
  static const std::vector<std::string> kQualities = {
      "tiny", "audio_quality_ultralow", "audio_quality_low",
      "audio_quality_medium", "audio_quality_high", "small", "medium",
      "large", "hd720", "hd1080", "hd1440", "hd2160", "hd2880", "highres"};
  if (!quality) return -1;
  for (size_t i = 0; i < kQualities.size(); i++)
    if (kQualities[i] == *quality) return static_cast<int>(i);
  return -1;
}
bool youtube_is_super_resolution(const std::string& url) {
  auto qs = parse_qs(url);
  const auto* xtags = qs.get("xtags");
  if (!xtags) return false;
  for (const auto& xtag : *xtags) {
    // urllib.parse.parse_qs on the xtags value ('sr=1' style).
    auto inner = parse_qs("?" + xtag);
    const auto* sr = inner.get("sr");
    if (sr)
      for (const auto& v : *sr)
        if (v == "1") return true;
  }
  return false;
}
std::string youtube_solve_sig(const std::string& s,
                              const std::vector<int>& spec) {
  std::string out;
  for (int i : spec)
    if (i >= 0 && static_cast<size_t>(i) < s.size()) out += s[i];
  return out;
}
std::vector<Value> youtube_build_fragments(const Value& fmt) {
  const long long kChunk = 10LL << 20;
  std::vector<Value> out;
  auto filesize = int_or_none(fmt.contains("filesize") ? *fmt.find("filesize")
                                                       : Value());
  std::string url = fmt.get_string("url");
  if (!filesize) return out;
  for (long long start = 0; start < *filesize; start += kChunk) {
    long long end = std::min(start + kChunk - 1, *filesize);
    out.push_back(Value::object(
        {{"url", Value(update_url_query(
                     url, {{"range", {std::to_string(start) + "-" +
                                        std::to_string(end)}}}))}}));
  }
  return out;
}
bool youtube_gvs_pot_required(bool required,
                              bool not_required_with_player_token,
                              bool not_required_for_premium,
                              bool is_premium_subscriber,
                              bool has_player_token) {
  return required &&
         !(not_required_with_player_token && has_player_token) &&
         !(not_required_for_premium && is_premium_subscriber);
}
std::optional<std::string> youtube_manifest_n_challenge(
    const std::string& manifest_url) {
  if (!url_or_none(manifest_url)) return std::nullopt;
  std::string path = manifest_url;
  size_t qpos = path.find('?');
  if (qpos != std::string::npos) path = path.substr(0, qpos);
  static const std::regex kRe(R"(/n/([^/]+)/)");
  std::smatch m;
  if (std::regex_search(path, m, kRe)) return m[1].str();
  return std::nullopt;
}

namespace {
const Value& field_or_null(const Value& v, const char* key) {
  static const Value kNull;
  const Value* p = v.find(key);
  return p ? *p : kNull;
}
std::optional<std::string> str_field(const Value& v, const char* key) {
  const Value* p = v.find(key);
  if (p && p->is_string() && !p->as_string().empty()) return p->as_string();
  return std::nullopt;
}
std::string lower_str(std::string s) {
  for (char& c : s) c = static_cast<char>(std::tolower((unsigned char)c));
  return s;
}
template <typename T>
Value opt_num_value(const std::optional<T>& v) {
  return v ? Value(static_cast<double>(*v)) : Value();
}
}  // namespace

std::pair<std::optional<std::string>, int>
YoutubeFormatProcessor::language_code_and_preference(const Value& fmt_stream) {
  const Value& track = field_or_null(fmt_stream, "audioTrack");
  std::string display = track.get_string("displayName");
  std::optional<std::string> code;
  std::string id = track.get_string("id");
  std::string first = id.substr(0, id.find('.'));
  if (!first.empty()) code = first;
  std::string lower = lower_str(display);
  if (lower.find("descriptive") != std::string::npos) {
    std::string joined = join_nonempty({code, std::string("desc")});
    return {joined.empty() ? std::nullopt
                           : std::optional<std::string>(joined),
            -10};
  }
  if (lower.find("original") != std::string::npos) {
    if (code && !original_language) original_language = code;
    return {code, 10};
  }
  if (field_or_null(track, "audioIsDefault").truthy()) {
    if (code && !default_language) default_language = code;
    return {code, 5};
  }
  return {code, -1};
}

std::tuple<std::optional<std::string>, std::optional<std::string>, bool>
YoutubeFormatProcessor::stream_id(const Value& fmt_stream) const {
  return {str_or_none(field_or_null(fmt_stream, "itag")),
          str_field(field_or_null(fmt_stream, "audioTrack"), "id"),
          field_or_null(fmt_stream, "isDrc").truthy()};
}

std::optional<Value> YoutubeFormatProcessor::process_format_stream(
    const Value& fmt_stream, const std::string& proto, bool missing_pot,
    const std::string& client_name, std::optional<double> duration,
    bool super_resolution) {
  auto itag = str_or_none(field_or_null(fmt_stream, "itag"));
  const Value& track = field_or_null(fmt_stream, "audioTrack");
  std::optional<std::string> quality = str_field(fmt_stream, "quality");
  auto height = int_or_none(field_or_null(fmt_stream, "height"));
  if (!quality || *quality == "tiny") {
    std::string aq = lower_str(fmt_stream.get_string("audioQuality"));
    if (!aq.empty()) quality = aq;
  }
  if (itag && *itag == "17") quality = "tiny";
  if (quality) {
    if (itag && !itag->empty()) itag_qualities[*itag] = *quality;
    if (height && *height != 0) {
      // dict assignment: update in place, keep insertion position.
      bool found = false;
      for (auto& [res, rq] : res_qualities)
        if (res == *height) { rq = quality; found = true; break; }
      if (!found) res_qualities.emplace_back(*height, quality);
    }
  }
  auto [language_code, language_preference] =
      language_code_and_preference(fmt_stream);
  bool has_drm = field_or_null(fmt_stream, "drmFamilies").truthy();
  const Value& avg = field_or_null(fmt_stream, "averageBitrate");
  auto tbr = float_or_none(avg.truthy() ? avg
                                        : field_or_null(fmt_stream, "bitrate"),
                           1000);
  auto format_duration =
      float_or_none(field_or_null(fmt_stream, "approxDurationMs"), 1000);
  bool is_damaged = format_duration && duration &&
                    *format_duration < std::floor(*duration / 2);
  if (missing_pot && !missing_pot_allowed) {
    // Upstream _report_pot_format_skipped, then skip.
    emit_pot_report(
        youtube_report_pot_format_skipped(video_id, client_name, proto));
    return std::nullopt;
  }
  std::string name = fmt_stream.get_string("qualityLabel");
  if (name.empty())
    name = replace_all(quality.value_or(""), "audio_quality_", "");
  auto fps = int_or_none(field_or_null(fmt_stream, "fps")).value_or(0);
  bool is_drc = field_or_null(fmt_stream, "isDrc").truthy();
  std::string format_id = join_nonempty(
      {itag, is_drc ? std::optional<std::string>("drc")
                    : super_resolution
                          ? std::optional<std::string>("sr")
                          : std::nullopt});
  std::string track_note = join_nonempty(
      {str_field(track, "displayName"),
       field_or_null(track, "audioIsDefault").truthy()
           ? std::optional<std::string>("(default)")
           : std::nullopt},
      " ");
  std::optional<std::string> projection;
  if (auto p = str_field(fmt_stream, "projectionType"))
    projection = lower_str(replace_all(*p, "RECTANGULAR", ""));
  std::optional<std::string> spatial;
  if (auto p = str_field(fmt_stream, "spatialAudioType"))
    spatial = lower_str(replace_all(*p, "SPATIAL_AUDIO_TYPE_", ""));
  std::string format_note = join_nonempty(
      {track_note.empty() ? std::nullopt
                          : std::optional<std::string>(track_note),
       name.empty() ? std::nullopt : std::optional<std::string>(name),
       is_drc ? std::optional<std::string>("DRC") : std::nullopt,
       super_resolution ? std::optional<std::string>("AI-upscaled")
                        : std::nullopt,
       projection && !projection->empty() ? projection : std::nullopt,
       spatial && !spatial->empty() ? spatial : std::nullopt,
       is_damaged ? std::optional<std::string>("DAMAGED") : std::nullopt,
       missing_pot ? std::optional<std::string>("MISSING POT") : std::nullopt,
       (verbose || all_formats)
           ? std::optional<std::string>(youtube_short_client_name(client_name))
           : std::nullopt},
      ", ");
  std::optional<long long> filesize_approx;
  if (tbr && format_duration) {
    double v = *format_duration * *tbr * (1000.0 / 8);
    if (std::isfinite(v))
      filesize_approx =
          static_cast<long long>(std::clamp(v, -9.0e18, 9.0e18));
  }
  Value dct = Value::object({
      {"asr", opt_num_value(int_or_none(
                  field_or_null(fmt_stream, "audioSampleRate")))},
      {"filesize",
       opt_num_value(int_or_none(field_or_null(fmt_stream, "contentLength")))},
      {"format_id", Value(format_id)},
      {"format_note", Value(format_note)},
      {"source_preference",
       Value((itag && *itag == "22" ? -5 : -1) +
             (name.find("Premium") != std::string::npos ? 100 : 0))},
      {"fps", fps > 1 ? Value(static_cast<double>(fps)) : Value()},
      {"audio_channels", field_or_null(fmt_stream, "audioChannels")},
      {"height", opt_num_value(height)},
      {"quality", Value(youtube_format_quality_value(quality) -
                        (is_drc ? 0.5 : 0.0))},
      {"has_drm", Value(has_drm)},
      {"tbr", opt_num_value(tbr)},
      {"filesize_approx", opt_num_value(filesize_approx)},
      {"width", opt_num_value(int_or_none(field_or_null(fmt_stream, "width")))},
      {"language", opt_str_value(language_code)},
      {"language_preference", Value(language_preference)},
      {"preference", is_damaged ? Value(-10)
                                : (itag && *itag == "17") ? Value(-2)
                                                          : Value()},
  });
  static const std::regex kMime(R"RE(((?:[^/]+)/(?:[^;]+))(?:;\s*codecs="([^"]+)")?)RE");
  std::smatch m;
  std::string mime = fmt_stream.get_string("mimeType");
  if (std::regex_search(mime, m, kMime) && m.position() == 0) {
    auto ext = mimetype2ext(m[1].str());
    dct.set("ext", opt_str_value(ext));
    auto codecs = parse_codecs(m[2].matched ? m[2].str() : "");
    if (codecs.present || codecs.two_unknown) {
      // Upstream parse_codecs fills the missing side with 'none'
      // (the C++ result leaves it nullopt).
      dct.set("vcodec", Value(codecs.vcodec.value_or(
                            codecs.two_unknown ? "" : "none")));
      dct.set("acodec", Value(codecs.acodec.value_or(
                            codecs.two_unknown ? "" : "none")));
      if (codecs.present)
        dct.set("dynamic_range", opt_str_value(codecs.dynamic_range));
      if (codecs.scodec) dct.set("scodec", Value(*codecs.scodec));
    }
  }
  auto acodec = str_field(dct, "acodec");
  auto vcodec = str_field(dct, "vcodec");
  bool single_stream = (acodec && *acodec == "none") ||
                       (vcodec && *vcodec == "none");
  if (single_stream) {
    if (auto ext = str_field(dct, "ext"))
      dct.set("container", Value(*ext + "_dash"));
  }
  return dct;
}

bool YoutubeFormatProcessor::process_manifest_format(
    Value& f, const std::string& proto, const std::string& client_name,
    const std::optional<std::string>& itag, bool missing_pot) {
  std::optional<std::string> language = str_field(f, "language");
  auto key = std::make_pair(proto, language);
  auto& seen = itags[itag];
  if (!all_formats && seen.count(key)) return false;
  if (live_status != "is_live" && live_status != "post_live")
    f.set("available_at", opt_num_value(available_at));
  auto source_pref = float_or_none(field_or_null(f, "source_preference"));
  double sp = source_pref.value_or(-1);
  if ((client_name == "web_safari" || client_name == "web_embedded") &&
      proto == "hls" && live_status != "is_live")
    sp -= 1;
  std::string note = f.get_string("format_note");
  if (missing_pot) {
    note = join_nonempty(
        {note.empty() ? std::nullopt : std::optional<std::string>(note),
         std::string("MISSING POT")},
        " ");
    sp -= 20;
  }
  seen.insert(key);
  bool other_proto = false;
  for (const auto& [p, lang] : seen)
    if (p != proto) other_proto = true;
  if (itag && !itag->empty() && all_formats) {
    f.set("format_id", Value(*itag + "-" + proto));
  } else if (other_proto) {
    // Upstream f'{itag}-{proto}' stringifies a missing itag as 'None'.
    f.set("format_id",
          Value((itag ? *itag : std::string("None")) + "-" + proto));
  } else if (itag && !itag->empty()) {
    f.set("format_id", Value(*itag));
  }
  if (language && original_language && *language == *original_language) {
    note = join_nonempty(
        {note.empty() ? std::nullopt : std::optional<std::string>(note),
         std::string("(original)")},
        " ");
    f.set("language_preference", Value(10));
  } else if (language && default_language && *language == *default_language) {
    note = join_nonempty(
        {note.empty() ? std::nullopt : std::optional<std::string>(note),
         std::string("(default)")},
        " ");
    f.set("language_preference", Value(5));
  }
  if (itag && (*itag == "616" || *itag == "235")) {
    note = join_nonempty(
        {note.empty() ? std::nullopt : std::optional<std::string>(note),
         std::string("Premium")},
        " ");
    sp += 100;
  }
  std::string fid = f.get_string("format_id");
  std::string fid_head = fid.substr(0, fid.find('-'));
  std::optional<std::string> qid;
  auto iq = itag_qualities.find(fid_head);
  if (iq != itag_qualities.end()) qid = iq->second;
  int quality = youtube_format_quality_value(qid);
  if (quality == -1) {
    auto height = int_or_none(field_or_null(f, "height"));
    if (height && *height != 0) {
      // min(res_qualities, key=distance): earliest inserted wins ties.
      std::optional<std::string> best_quality;
      long long best_diff = -1;
      for (const auto& [res, rq] : res_qualities) {
        long long diff = std::llabs(res - *height);
        if (best_diff < 0 || diff < best_diff) {
          best_diff = diff;
          best_quality = rq;
        }
      }
      quality = youtube_format_quality_value(best_quality);
    }
  }
  f.set("quality", Value(quality));
  if (verbose || all_formats) {
    note = join_nonempty(
        {note.empty() ? std::nullopt : std::optional<std::string>(note),
         youtube_short_client_name(client_name)},
        ", ");
  }
  if (!note.empty()) f.set("format_note", Value(note));
  auto fps = float_or_none(field_or_null(f, "fps"));
  if (fps && *fps != 0 && *fps <= 1) f.erase("fps");
  if (proto == "hls" && field_or_null(f, "has_drm").truthy()) {
    f.set("has_drm", Value("maybe"));
    sp -= 5;
  }
  f.set("source_preference", Value(sp));
  return true;
}
// ---- _extract_formats_and_subtitles body (https loop / manifests) ----
namespace {
// urllib.parse.parse_qs on a bare query string (signatureCipher).
// Parsed directly: routing through parse_qs("?" + qs) misdetects a
// scheme in values containing ':' (the cipher's url=https%3A...
// made urlparse treat "?s=...&url=https%3A" as a scheme, yielding
// no items and dropping every real cipher format).
QueryParams parse_qs_bare(const std::string& qs) {
  QueryParams out;
  size_t pos = 0;
  while (pos <= qs.size()) {
    size_t amp = qs.find('&', pos);
    std::string field =
        qs.substr(pos, amp == std::string::npos ? std::string::npos
                                                : amp - pos);
    size_t eq = field.find('=');
    if (eq != std::string::npos) {
      std::string name = url_unquote_plus(field.substr(0, eq));
      std::string value = url_unquote_plus(field.substr(eq + 1));
      if (!value.empty()) {
        auto* ex = out.get(name);
        if (ex)
          const_cast<std::vector<std::string>*>(ex)->push_back(value);
        else
          out.items.emplace_back(name, std::vector<std::string>{value});
      }
    }
    if (amp == std::string::npos) break;
    pos = amp + 1;
  }
  return out;
}
std::optional<std::string> qs_first(const QueryParams& q,
                                    const std::string& key) {
  const auto* v = q.get(key);
  if (v && !v->empty()) return (*v)[0];
  return std::nullopt;
}
// urlparse(url).path
std::string url_path(const std::string& url) {
  size_t scheme = url.find("://");
  size_t start = scheme == std::string::npos ? 0 : scheme + 3;
  size_t slash = url.find('/', start);
  if (slash == std::string::npos) return "";
  size_t end = url.find_first_of("?#", slash);
  return url.substr(slash, end == std::string::npos ? std::string::npos
                                                    : end - slash);
}
// update_url(url, path=new_path): keep scheme/authority/query/fragment.
std::string url_with_path(const std::string& url, const std::string& path) {
  size_t scheme = url.find("://");
  size_t start = scheme == std::string::npos ? 0 : scheme + 3;
  size_t slash = url.find('/', start);
  size_t qpos = url.find_first_of("?#", slash == std::string::npos ? start
                                                                    : slash);
  std::string head =
      slash == std::string::npos ? url.substr(0, qpos) : url.substr(0, slash);
  std::string tail =
      qpos == std::string::npos ? "" : url.substr(qpos);
  return head + path + tail;
}
std::string rstrip_slash(std::string s) {
  while (!s.empty() && s.back() == '/') s.pop_back();
  return s;
}
}  // namespace

YoutubeChallenges youtube_collect_challenges(
    const std::vector<Value>& player_responses,
    const std::map<std::string, std::optional<std::string>>& player_url_map) {
  YoutubeChallenges out;
  for (const Value& pr : player_responses) {
    const Value* sd = pr.find("streamingData");
    if (!sd || !sd->is_object()) continue;
    std::string client = sd->get_string("__yt_dlp_client");
    std::optional<std::string> player_url;
    auto it = player_url_map.find(client);
    if (it != player_url_map.end()) player_url = it->second;
    for (const char* key : {"formats", "adaptiveFormats"}) {
      const Value* arr = sd->find(key);
      if (!arr || !arr->is_array()) continue;
      for (const Value& fmt_stream : arr->as_array()) {
        if (!fmt_stream.is_object()) continue;
        std::optional<std::string> fmt_url =
            str_field(fmt_stream, "url");
        std::optional<std::string> s_challenge;
        if (!fmt_url) {
          auto sc = parse_qs_bare(fmt_stream.get_string("signatureCipher"));
          if (auto u = qs_first(sc, "url")) fmt_url = url_or_none(*u);
          s_challenge = qs_first(sc, "s");
        }
        if (s_challenge)
          out.s[player_url].insert(
              static_cast<long long>(s_challenge->size()));
        if (fmt_url) {
          if (auto n = qs_first(parse_qs(*fmt_url), "n"))
            out.n[player_url].insert(*n);
        }
      }
    }
    for (const char* key : {"hlsManifestUrl", "dashManifestUrl"}) {
      std::string manifest = sd->get_string(key);
      if (manifest.empty()) continue;
      if (auto n = youtube_manifest_n_challenge(manifest))
        out.n[player_url].insert(*n);
    }
  }
  return out;
}

void YoutubeFormatProcessor::emit_pot_report(
    const YoutubePotReport& report) {
  if (!pot_report) return;
  // Upstream only_once: one emission per distinct message.
  if (!pot_reports_sent.insert(report.message).second) return;
  pot_report(report);
}
namespace {
// GVS PO token for one client: cached token first (bypasses
// the fetch_pot gate, as a configured token does upstream),
// then the external provider callback, gated by the
// _fetch_po_token fetch_pot policy. No callback = no
// provider wired, token absent.
std::optional<std::string> gvs_pot_for(
    YoutubeFormatProcessor& proc, const std::string& client_name,
    bool required_arg, const YoutubeFormatCallbacks& callbacks) {
  auto cached = proc.gvs_pots.find(client_name);
  if (cached != proc.gvs_pots.end()) return cached->second;
  if (!callbacks.fetch_pot) return std::nullopt;
  if (!youtube_fetch_po_token_policy(proc.fetch_pot_arg, required_arg)
           .allowed())
    return std::nullopt;
  auto pot = callbacks.fetch_pot(required_arg);
  if (pot && !pot->empty()) proc.gvs_pots[client_name] = *pot;
  if (pot && pot->empty()) pot = std::nullopt;
  return pot;
}
}  // namespace

bool YoutubeFormatProcessor::needs_live_processing() const {
  return live_status == "post_live" ||
         (live_status == "is_live" && live_from_start);
}

std::vector<Value> YoutubeFormatProcessor::process_https_formats(
    const std::vector<Value>& streaming_formats,
    const std::string& client_name,
    const std::optional<std::string>& player_url,
    std::optional<double> duration, const YoutubePotPolicy& policy,
    bool is_premium_subscriber, bool player_token_provided,
    const YoutubeFormatCallbacks& callbacks) {
  const long long kChunk = 10LL << 20;
  std::vector<Value> https_fmts;
  for (const Value& fmt_stream : streaming_formats) {
    if (!fmt_stream.is_object()) continue;
    bool target_duration =
        field_or_null(fmt_stream, "targetDurationSec").truthy();
    if (target_duration && skip_bad_formats && !needs_live_processing())
      continue;
    if (fmt_stream.get_string("type") == "FORMAT_STREAM_TYPE_OTF" &&
        !field_or_null(fmt_stream, "drmFamilies").truthy())
      continue;
    auto sid = stream_id(fmt_stream);
    if (!all_formats && stream_ids.count(sid)) continue;
    bool require_pot =
        !(std::get<0>(sid) && *std::get<0>(sid) == "18") &&
        youtube_gvs_pot_required(policy.required,
                                 policy.not_required_with_player_token,
                                 policy.not_required_for_premium,
                                 is_premium_subscriber, player_token_provided);
    std::optional<std::string> pot = gvs_pot_for(
        *this, client_name, require_pot || policy.recommended,
        callbacks);

    std::optional<std::string> fmt_url = str_field(fmt_stream, "url");
    std::optional<std::string> encrypted_sig;
    std::optional<QueryParams> sc;
    if (!fmt_url) {
      // Register original/default language even for skipped formats.
      language_code_and_preference(fmt_stream);
      sc = parse_qs_bare(fmt_stream.get_string("signatureCipher"));
      if (auto u = qs_first(*sc, "url")) fmt_url = url_or_none(*u);
      encrypted_sig = qs_first(*sc, "s");
      bool ok = !sc->items.empty() && fmt_url &&
                (skip_player_js || player_url) && encrypted_sig;
      if (!ok) continue;  // SABR/missing-URL warning dropped
    }
    auto fmt = process_format_stream(fmt_stream, "https",
                                     require_pot && !pot, client_name,
                                     duration,
                                     youtube_is_super_resolution(*fmt_url));
    if (!fmt) continue;
    std::string url = *fmt_url;
    if (encrypted_sig) {
      if (skip_player_js) continue;
      std::optional<std::vector<int>> spec;
      if (callbacks.sig_spec)
        spec = callbacks.sig_spec(
            player_url, static_cast<long long>(encrypted_sig->size()));
      if (!spec) continue;
      std::string sp = "signature";
      if (sc) {
        const auto* spv = sc->get("sp");
        if (spv && !spv->empty()) sp = spv->back();
      }
      url += "&" + sp + "=" + youtube_solve_sig(*encrypted_sig, *spec);
    }
    if (auto n = qs_first(parse_qs(url), "n")) {
      if (skip_player_js) continue;
      std::optional<std::string> n_result;
      if (callbacks.n_result) n_result = callbacks.n_result(player_url, *n);
      if (!n_result) continue;
      url = update_url_query(url, {{"n", {*n_result}}});
    }
    if (pot) url = update_url_query(url, {{"pot", {*pot}}});
    fmt->set("url", Value(url));
    if (std::get<0>(sid) && !std::get<0>(sid)->empty()) {
      itags[std::get<0>(sid)].insert(
          {"https", str_field(*fmt, "language")});
      stream_ids.insert(sid);
    }
    if (live_status != "is_live" && live_status != "post_live")
      fmt->set("available_at", opt_num_value(available_at));
    if (target_duration && needs_live_processing()) {
      fmt->set("is_from_start", Value(true));
      fmt->set("target_duration",
               field_or_null(fmt_stream, "targetDurationSec"));
      fmt->set("_itag", opt_str_value(std::get<0>(sid)));
      fmt->set("_client", Value(client_name));
    }
    https_fmts.push_back(*fmt);
  }
  std::vector<Value> out;
  for (Value& fmt : https_fmts) {
    if (field_or_null(fmt, "is_from_start").truthy()) {
      out.push_back(fmt);
      continue;
    }
    auto filesize = int_or_none(field_or_null(fmt, "filesize"));
    if ((all_formats || dashy) && filesize && *filesize != 0) {
      Value dashy_fmt = fmt.shallow_copy();
      if (all_formats)
        dashy_fmt.set("format_id",
                      Value(fmt.get_string("format_id") + "-dashy"));
      dashy_fmt.set("protocol", Value("http_dash_segments"));
      Value frags = Value::array({});
      for (Value& fr : youtube_build_fragments(fmt))
        frags.as_array().push_back(fr);
      dashy_fmt.set("fragments", frags);
      out.push_back(dashy_fmt);
    }
    if (all_formats || !dashy) {
      fmt.set("downloader_options",
              Value::object({{"http_chunk_size", Value(kChunk)}}));
      out.push_back(fmt);
    }
  }
  return out;
}

std::set<std::string> YoutubeFormatProcessor::skip_manifests(
    std::set<std::string> config_skip,
    std::optional<double> duration) const {
  if (needs_live_processing() && skip_bad_formats) config_skip.insert("hls");
  if (skip_bad_formats &&
      (live_status == "is_live" ||
       (live_status == "post_live" && duration.value_or(0) > 2 * 3600)))
    config_skip.insert("dash");
  return config_skip;
}

std::optional<std::string> YoutubeFormatProcessor::transform_manifest_url(
    const std::string& manifest_url, const std::string& proto,
    const std::string& client_name,
    const std::optional<std::string>& player_url,
    const YoutubePotPolicy& policy, bool is_premium_subscriber,
    bool player_token_provided, const YoutubeFormatCallbacks& callbacks,
    bool& missing_pot_out) {
  missing_pot_out = false;
  std::string path = url_path(manifest_url);
  std::string suffix;
  if (proto == "hls") {
    static const std::regex kSuffix(R"RE((.+)(/(?:file|playlist)/index\.m3u8))RE");
    std::smatch m;
    if (std::regex_match(path, m, kSuffix)) {
      std::string head = m[1].str();
      suffix = m[2].str();
      path = head;
    }
  }
  bool solved_n = false;
  auto n_challenge = youtube_manifest_n_challenge(manifest_url);
  if (n_challenge && !skip_player_js) {
    std::optional<std::string> n_result;
    if (callbacks.n_result)
      n_result = callbacks.n_result(player_url, *n_challenge);
    if (n_result) {
      path = replace_all(path, "/n/" + *n_challenge, "/n/" + *n_result);
      solved_n = path.find(*n_result) != std::string::npos;
    }
  }
  bool require_pot = youtube_gvs_pot_required(
      policy.required, policy.not_required_with_player_token,
      policy.not_required_for_premium, is_premium_subscriber,
      player_token_provided);
  std::optional<std::string> pot = gvs_pot_for(
      *this, client_name, require_pot || policy.recommended,
      callbacks);
  if (pot) path = rstrip_slash(path) + "/pot/" + *pot;
  missing_pot_out = require_pot && !pot;
  if (missing_pot_out && !missing_pot_allowed) {
    // Upstream _report_pot_format_skipped, then the manifest
    // is skipped entirely (elif branch).
    emit_pot_report(
        youtube_report_pot_format_skipped(video_id, client_name, proto));
    return std::nullopt;
  }
  if (!solved_n && n_challenge) return std::nullopt;
  return url_with_path(manifest_url, path + suffix);
}

namespace {
// get_first over a list of dicts: first present non-null value.
const Value* get_first_key(const Value& list, const char* key) {
  if (!list.is_array()) return nullptr;
  for (const auto& e : list.as_array()) {
    const Value* v = e.find(key);
    if (v && !v->is_null()) return v;
  }
  return nullptr;
}
bool truthy_or(const Value* v) { return v && v->truthy(); }
}  // namespace

YoutubeListFormatsMeta youtube_list_formats_meta(const Value& microformats,
                                                 const Value& video_details) {
  YoutubeListFormatsMeta out;
  Value::Array lbd;
  if (microformats.is_array())
    for (const auto& e : microformats.as_array())
      if (const Value* v = e.find("liveBroadcastDetails")) lbd.push_back(*v);
  out.live_broadcast_details = Value(lbd);
  const Value* is_live = get_first_key(video_details, "isLive");
  if (!is_live) is_live = get_first_key(out.live_broadcast_details, "isLiveNow");
  const Value* live_content = get_first_key(video_details, "isLiveContent");
  const Value* is_upcoming = get_first_key(video_details, "isUpcoming");
  const Value* post_live = get_first_key(video_details, "isPostLiveDvr");
  auto is_false = [](const Value* v) {
    return v && v->is_bool() && !v->as_bool();
  };
  if (truthy_or(post_live)) out.live_status = "post_live";
  else if (truthy_or(is_live)) out.live_status = "is_live";
  else if (truthy_or(is_upcoming)) out.live_status = "is_upcoming";
  else if (truthy_or(live_content)) out.live_status = "was_live";
  else if (is_false(is_live) || is_false(live_content))
    out.live_status = "not_live";
  return out;
}

void youtube_apply_all_drm(std::vector<Value>& formats) {
  for (const auto& f : formats) {
    const Value* d = f.find("has_drm");
    if (!d || !d->truthy()) return;
  }
  for (auto& f : formats) f.set("has_drm", Value(true));
}

bool youtube_is_premium_subscriber(const Value& initial_data,
                                   bool is_authenticated) {
  if (!is_authenticated || !initial_data.truthy()) return false;
  const Value* tlr = dig(initial_data, {"topbar", "desktopTopbarRenderer",
                                        "logo", "topbarLogoRenderer"});
  if (!tlr) return false;
  if (dig_str(*tlr, {"iconImage", "iconType"}) ==
      std::optional<std::string>("YOUTUBE_PREMIUM_LOGO"))
    return true;
  auto tooltip = youtube_get_text(*tlr, {{"tooltipText"}});
  if (!tooltip) return false;
  std::string lower = *tooltip;
  std::transform(lower.begin(), lower.end(), lower.begin(),
                 [](unsigned char ch) { return std::tolower(ch); });
  return lower.find("premium") != std::string::npos;
}

double youtube_available_at_timestamp(const Value& player_response,
                                      double now) {
  std::vector<const Value*> renderers;
  auto add_renderer = [&](const Value* content) {
    if (!content) return;
    if (const Value* r = content->find("instreamVideoAdRenderer"))
      if (r->is_object()) renderers.push_back(r);
    const Value* seq = dig(*content, {"playerBytesSequentialLayoutRenderer",
                                      "sequentialLayouts"});
    if (seq && seq->is_array())
      for (const auto& layout : seq->as_array()) {
        const Value* r = dig(layout, {"playerBytesAdLayoutRenderer",
                                      "renderingContent",
                                      "instreamVideoAdRenderer"});
        if (r && r->is_object()) renderers.push_back(r);
      }
  };
  if (const Value* ads = player_response.find("adPlacements");
      ads && ads->is_array())
    for (const auto& ad : ads->as_array()) {
      if (dig_str(ad, {"adPlacementRenderer", "config",
                       "adPlacementConfig", "kind"}) !=
          std::optional<std::string>("AD_PLACEMENT_KIND_START"))
        continue;
      add_renderer(dig(ad, {"adPlacementRenderer", "renderer"}));
    }
  if (const Value* slots = player_response.find("adSlots");
      slots && slots->is_array())
    for (const auto& slot : slots->as_array()) {
      if (dig_str(slot, {"adSlotRenderer", "adSlotMetadata",
                         "triggerEvent"}) !=
          std::optional<std::string>("SLOT_TRIGGER_EVENT_BEFORE_CONTENT"))
        continue;
      add_renderer(dig(slot, {"adSlotRenderer", "fulfillmentContent",
                              "fulfilledLayout",
                              "playerBytesAdLayoutRenderer",
                              "renderingContent"}));
    }
  double wait_seconds = 0;
  for (const Value* r : renderers) {
    std::optional<double> duration;
    if (auto vars = dig_str(*r, {"playerVars"})) {
      // parse_qs(...)['length_seconds'][-1] through int_or_none
      std::optional<std::string> last;
      for (const auto& pair : split(*vars, '&')) {
        auto eq = pair.find('=');
        if (eq != std::string::npos &&
            pair.substr(0, eq) == "length_seconds")
          last = pair.substr(eq + 1);
      }
      if (last) {
        try {
          size_t used = 0;
          long long v = std::stoll(*last, &used);
          if (used == last->size()) duration = static_cast<double>(v);
        } catch (...) {
        }
      }
    }
    if (const Value* skip = r->find("skipOffsetMilliseconds");
        skip && skip->is_number())
      duration = skip->as_number() / 1000.0;
    if (duration) wait_seconds += *duration;
  }
  if (wait_seconds) return std::ceil(now) + wait_seconds;
  return static_cast<double>(static_cast<long long>(now));
}

YoutubeSubsResult youtube_extract_subtitles(
    const std::vector<Value>& player_responses, Value automatic_captions,
    std::vector<Value>& formats, const YoutubeSubsOptions& options) {
  YoutubeSubsResult out;
  std::set<std::string> pot_reports_sent;
  auto emit_pot_report = [&](const YoutubePotReport& report) {
    if (!options.pot_report) return;
    if (!pot_reports_sent.insert(report.message).second) return;
    options.pot_report(report);
  };
  out.automatic_captions = automatic_captions.is_object()
                               ? automatic_captions
                               : Value::object({});
  auto get_lang_code = [](const Value& track) -> std::string {
    std::string vss = track.get_string("vssId");
    if (starts_with(vss, ".")) vss = vss.substr(1);
    vss = replace_all(vss, ".", "-");
    if (!vss.empty()) return vss;
    return track.get_string("languageCode");
  };
  auto process_language = [](Value& container, const std::string& base_url,
                             const std::string& lang_code,
                             const std::optional<std::string>& sub_name,
                             const std::string& client_name,
                             std::vector<std::pair<std::string, std::vector<std::string>>> query) {
    if (!container.contains(lang_code))
      container.set(lang_code, Value(Value::Array{}));
    static const char* kFmts[] = {"json3", "srv1", "srv2", "srv3",
                                  "ttml",  "srt",  "vtt"};
    for (const char* fmt : kFmts) {
      // Apply in upstream dict order (map-based update would sort keys).
      std::string updated = base_url;
      for (const auto& kv : query)
        updated = update_url_query(updated, {{kv.first, kv.second}});
      updated = update_url_query(updated, {{"fmt", {fmt}}, {"xosf", {}}});
      std::string url =
          urljoin("https://www.youtube.com", updated).value_or("");
      container.find(lang_code)->as_array().push_back(Value::object({
          {"ext", Value(std::string(fmt))},
          {"url", Value(url)},
          {"name", sub_name ? Value(*sub_name) : Value()},
          {"impersonate", Value(true)},
          {"__yt_dlp_client", Value(client_name)},
      }));
    }
  };
  auto set_audio_lang = [&](const std::string& lang) {
    for (auto& f : formats) {
      const Value* ac = f.find("acodec");
      bool acodec_none = ac && ac->is_string() && ac->as_string() == "none";
      const Value* language = f.find("language");
      if (!acodec_none && (!language || !language->truthy()))
        f.set("language", Value(lang));
    }
  };

  // translation_languages over all player_responses (later wins).
  std::vector<std::pair<std::string, std::string>> translation_languages;
  for (const auto& pr : player_responses) {
    const Value* langs = dig(pr, {"captions", "playerCaptionsTracklistRenderer",
                                  "translationLanguages"});
    if (!langs || !langs->is_array()) continue;
    for (const auto& lang : langs->as_array()) {
      auto code = lang.get_string("languageCode");
      const Value* name = lang.find("languageName");
      if (code.empty() || !name || !name->truthy()) continue;
      auto text = youtube_get_text(lang, {{"languageName"}}, 1).value_or("");
      bool replaced = false;
      for (auto& kv : translation_languages)
        if (kv.first == code) { kv.second = text; replaced = true; }
      if (!replaced) translation_languages.emplace_back(code, text);
    }
  }

  std::vector<const Value*> prs;
  for (const auto& pr : player_responses) {
    const Value* sd = pr.find("streamingData");
    const Value* pctr = dig(pr, {"captions", "playerCaptionsTracklistRenderer"});
    if (sd && sd->truthy() && pctr && pctr->truthy()) prs.push_back(&pr);
  }
  for (const Value* pr : prs) {
    const Value* tracks = dig(*pr, {"captions", "playerCaptionsTracklistRenderer",
                                    "captionTracks"});
    if (!tracks || !tracks->is_array()) continue;
    for (const auto& track : tracks->as_array()) {
      if (!track.is_object()) continue;
      if (track.get_string("kind") != "asr")
        out.need_subs_langs.insert(get_lang_code(track));
      else {
        std::string code = get_lang_code(track);
        if (starts_with(code, "a-")) code = code.substr(2);
        out.need_caps_langs.insert(code);
      }
    }
  }

  for (const Value* pr : prs) {
    const Value* pctr = dig(*pr, {"captions", "playerCaptionsTracklistRenderer"});
    const Value* sd = pr->find("streamingData");
    std::string client_name = sd ? sd->get_string("__yt_dlp_client") : "";
    std::string innertube_name =
        sd ? dig_str(*sd, {"__yt_dlp_innertube_context", "client", "clientName"})
                 .value_or("")
           : "";
    YoutubePotPolicy policy;
    if (auto it = options.pot_policy_by_client.find(client_name);
        it != options.pot_policy_by_client.end())
      policy = it->second;
    std::vector<std::pair<std::string, std::vector<std::string>>> pot_params;
    bool already_fetched_pot = false;

    const Value* tracks = pctr ? pctr->find("captionTracks") : nullptr;
    if (tracks && tracks->is_array())
      for (const auto& track : tracks->as_array()) {
        std::string base_url = track.get_string("baseUrl");
        if (base_url.empty()) continue;
        auto qs = parse_qs(base_url);
        std::string lang_code = get_lang_code(track);
        bool exp_pot = false;
        if (const auto* exp = qs.get("exp"))
          for (const auto& e : *exp)
            if (e == "xpe" || e == "xpv") exp_pot = true;
        bool requires_pot =
            exp_pot || (policy.required &&
                        !(policy.not_required_for_premium &&
                          options.is_premium_subscriber));
        if (!already_fetched_pot) {
          already_fetched_pot = true;
          bool required_arg = requires_pot || policy.recommended;
          if (options.fetch_subs_pot &&
              youtube_fetch_po_token_policy(options.fetch_pot_arg,
                                            required_arg)
                  .allowed()) {
            if (auto pot =
                    options.fetch_subs_pot(client_name, required_arg);
                pot && !pot->empty())
              pot_params = {{"pot", {*pot}},
                            {"potc", {"1"}},
                            {"c", {innertube_name}}};
          }
        }
        if (pot_params.empty() && requires_pot) {
          out.skipped_clients.insert(client_name);
          emit_pot_report(youtube_report_pot_subtitles_skipped(
              options.video_id, client_name, options.subs_wanted));
          break;
        }
        std::optional<std::string> orig_lang;
        if (const auto* lang = qs.get("lang"); lang && !lang->empty())
          orig_lang = lang->back();
        auto lang_name = youtube_get_text(track, {{"name"}}, 1);
        bool is_manual = track.get_string("kind") != "asr";
        if (is_manual) {
          if (lang_code.empty()) continue;
          process_language(out.subtitles, base_url, lang_code, lang_name,
                           client_name, pot_params);
          if (!track.get_bool("isTranslatable")) continue;
        }
        for (auto [trans_code, trans_name] : translation_languages) {
          if (trans_code.empty()) continue;
          std::string orig_trans_code = trans_code;
          if (is_manual && trans_code != "und") {
            if (!options.get_translated_subs) continue;
            trans_code += "-" + lang_code;
            if (lang_name && !lang_name->empty())
              trans_name += " from " + *lang_name;
          }
          if (lang_code == "a-" + orig_trans_code) {
            set_audio_lang(orig_trans_code);
            process_language(out.automatic_captions, base_url,
                             trans_code + "-orig", trans_name + " (Original)",
                             client_name, pot_params);
          }
          std::vector<std::pair<std::string, std::vector<std::string>>> query;
          if (orig_lang != std::optional<std::string>(orig_trans_code))
            query.emplace_back("tlang", std::vector<std::string>{trans_code});
          query.insert(query.end(), pot_params.begin(), pot_params.end());
          process_language(out.automatic_captions, base_url, trans_code,
                           trans_name, client_name, query);
        }
        std::string bare_code = lang_code;
        if (starts_with(bare_code, "a-")) bare_code = bare_code.substr(2);
        if (is_manual || bare_code.empty() ||
            out.automatic_captions.contains(bare_code))
          continue;
        std::string bare_name = lang_name.value_or("");
        const std::string suffix = " (auto-generated)";
        if (bare_name.size() >= suffix.size() &&
            bare_name.compare(bare_name.size() - suffix.size(),
                              suffix.size(), suffix) == 0)
          bare_name.resize(bare_name.size() - suffix.size());
        if (track.get_bool("isTranslatable")) {
          set_audio_lang(bare_code);
          process_language(out.automatic_captions, base_url,
                           bare_code + "-orig", bare_name + " (Original)",
                           client_name, pot_params);
        }
        process_language(out.automatic_captions, base_url, bare_code,
                         bare_name, client_name, pot_params);
      }
    for (const auto& kv : out.subtitles.as_object())
      out.need_subs_langs.erase(kv.first);
    for (const auto& kv : out.automatic_captions.as_object())
      out.need_caps_langs.erase(kv.first);
    if (out.need_subs_langs.empty() && out.need_caps_langs.empty()) break;
  }
  if (!out.skipped_clients.empty() &&
      (!out.need_subs_langs.empty() || !out.need_caps_langs.empty()))
    emit_pot_report(youtube_report_pot_subtitles_missing_languages(
        options.video_id, out.need_subs_langs, out.need_caps_langs,
        options.subs_wanted));
  return out;
}
std::string youtube_generate_comment_continuation(
    const std::string& video_id) {
  std::string token;
  token += "\x12\r\x12\x0b";
  token += video_id;
  token += "\x18\x06";
  token += "2'\"\x11\"\x0b";
  token += video_id;
  token += "0";
  token.push_back('\0');
  token += "x\x02";
  token += "0";
  token.push_back('\0');
  token += "B\x10";
  token += "comments-section";
  Bytes b(token.begin(), token.end());
  return base64_encode_bytes(b);
}

std::optional<Value> youtube_live_chat_subtitle(
    const Value& initial_data, const std::string& video_id,
    const std::string& live_status) {
  const Value* conts = dig(initial_data,
      {"contents", "twoColumnWatchNextResults",
       "conversationBar", "liveChatRenderer", "continuations"});
  if (!conts || !conts->is_array() || conts->as_array().empty())
    return std::nullopt;
  const Value* cont = dig(conts->as_array()[0],
      {"reloadContinuationData", "continuation"});
  if (!cont) return std::nullopt;
  bool live = live_status == "is_live" ||
              live_status == "is_upcoming";
  return Value::object({
      {"url", Value("https://www.youtube.com/watch?v=" +
                    video_id +
                    "&bpctr=9999999999&has_verified=1")},
      {"video_id", Value(video_id)},
      {"ext", Value("json")},
      {"protocol", Value(live ? "youtube_live_chat"
                               : "youtube_live_chat_replay")},
  });
}

std::optional<Value> youtube_comment_sort_continuation(
    const Value& contents, const std::string& comment_sort) {
  if (!contents.is_array()) return std::nullopt;
  // upstream: index 1 = new, 0 = top; anything but 'top' is new.
  size_t idx = comment_sort == "top" ? 0 : 1;
  for (const auto& content : contents.as_array()) {
    const Value* header = content.find("commentsHeaderRenderer");
    if (!header) continue;
    const Value* items = dig(*header, {"sortMenu",
        "sortFilterSubMenuRenderer", "subMenuItems"});
    if (!items || !items->is_array() ||
        idx >= items->as_array().size())
      continue;
    const Value& item = items->as_array()[idx];
    if (const Value* ep = item.find("serviceEndpoint")) {
      if (auto q = youtube_extract_continuation_ep_data(*ep))
        return q;
    }
    if (auto q = youtube_extract_continuation(item)) return q;
  }
  return std::nullopt;
}

std::vector<Value> youtube_comment_thread_entries(
    const Value& contents, const Value& entity_payloads,
    const std::optional<std::string>& parent, long long now,
    YoutubeCommentTracker& tracker) {
  std::vector<Value> out;
  if (!contents.is_array()) return out;
  // Upstream mutations are traverse_obj(..., {dict}): non-dicts and
  // {} are discarded; none left means the old comment format.
  bool has_entities = false;
  if (entity_payloads.is_array())
    for (const auto& e : entity_payloads.as_array())
      if (e.is_object() && e.truthy()) has_entities = true;
  // Index entities by key once (was O(comments x entities)).
  std::map<std::string, std::vector<Value>> entity_index;
  if (has_entities) {
    for (const auto& e : entity_payloads.as_array()) {
      if (auto ek = dig_str(e, {"entityKey"}))
        entity_index[*ek].push_back(e);
    }
  }
  for (const auto& content : contents.as_array()) {
    const Value* thread = content.find("commentThreadRenderer");
    std::optional<Value> comment;
    if (!has_entities) {
      // get_first(..., expected_type=dict): skip non-dicts and {}.
      const Value* candidates[4] = {
          thread ? thread->find("commentRenderer") : nullptr,
          thread ? dig(*thread, {"comment", "commentRenderer"})
                 : nullptr,
          content.find("commentRenderer"),
          dig(content, {"comment", "commentRenderer"})};
      const Value* renderer = nullptr;
      for (const Value* candidate : candidates) {
        if (candidate && candidate->is_object() &&
            candidate->truthy()) {
          renderer = candidate;
          break;
        }
      }
      if (renderer)
        comment = youtube_extract_comment_old(*renderer, parent, now);
    } else {
      const Value* view_model = nullptr;
      if (thread)
        view_model = dig(*thread, {"commentViewModel",
                                   "commentViewModel"});
      // traverse_obj(..., {dict}) or ...: {} / non-dict falls back.
      if (!view_model || !view_model->is_object() ||
          !view_model->truthy())
        view_model = content.find("commentViewModel");
      if (!view_model || !view_model->is_object()) continue;
      std::set<std::string> keys;
      for (const char* k : {"commentKey", "toolbarStateKey"}) {
        if (auto v = dig_str(*view_model, {k})) keys.insert(*v);
      }
      if (keys.empty()) continue;
      std::vector<Value> entities;
      for (const auto& k : keys) {
        auto it = entity_index.find(k);
        if (it != entity_index.end())
          entities.insert(entities.end(), it->second.begin(),
                          it->second.end());
      }
      comment = youtube_extract_comment(
          Value(Value::Array(entities)), parent, now);
      if (comment) {
        const Value* pinned = view_model->find("pinnedText");
        comment->set("is_pinned",
                     Value(pinned && pinned->is_string()));
      }
    }
    if (!comment) continue;
    std::string id = comment->get_string("id");
    bool pinned = comment->get_bool("is_pinned");
    if (pinned) tracker.pinned_comment_ids.insert(id);
    if (tracker.seen_comment_ids.count(id)) {
      // Pinned comments may reappear in newest-first sort.
      if (tracker.pinned_comment_ids.count(id) && !pinned)
        continue;
      tracker.looping_detected = true;
      break;
    }
    tracker.seen_comment_ids.insert(id);
    tracker.running_total += 1;
    if (parent) tracker.total_reply_comments += 1;
    else tracker.total_parent_comments += 1;
    out.push_back(*comment);
  }
  return out;
}

namespace {
// upstream dict_get(skip_false_values=True): falsy values
// (null/false/0/""/[]/{}) do not stop the search.
const Value* dict_get_any(const Value& v,
                          std::initializer_list<const char*> keys) {
  for (const char* k : keys) {
    if (const Value* p = v.find(k); p && p->truthy()) return p;
  }
  return nullptr;
}
// upstream int_or_none(v, scale=divisor): int(v) // divisor, i.e.
// bool counts as 1/0, floats truncate first, division floors
// (not truncates) for negatives, and int(str) accepts surrounding
// whitespace, a sign, and single underscores between digits.
// Non-ASCII digits/whitespace and >int64 values are not accepted
// (upstream Python accepts both; the struct cannot hold them).
std::optional<long long> int_or_none_div(const Value* v,
                                         long long divisor) {
  if (!v || divisor == 0) return std::nullopt;
  auto floor_div = [divisor](long long n) {
    long long q = n / divisor;
    if (n % divisor != 0 && ((n < 0) != (divisor < 0))) --q;
    return q;
  };
  if (v->is_bool()) return floor_div(v->as_bool() ? 1 : 0);
  if (v->is_number()) {
    double d = v->as_number();
    if (!std::isfinite(d) || d >= 9223372036854775808.0 ||
        d < -9223372036854775808.0)
      return std::nullopt;
    return floor_div(static_cast<long long>(std::trunc(d)));
  }
  if (v->is_string()) {
    const std::string& s = v->as_string();
    size_t i = 0;
    const size_t n = s.size();
    auto ws = [](char c) {
      return c == ' ' || c == '\t' || c == '\n' || c == '\v' ||
             c == '\f' || c == '\r';
    };
    auto digit = [](char c) { return c >= '0' && c <= '9'; };
    while (i < n && ws(s[i])) ++i;
    std::string cleaned;
    if (i < n && (s[i] == '+' || s[i] == '-')) cleaned += s[i++];
    bool any = false;
    bool prev_digit = false;
    for (; i < n; ++i) {
      char c = s[i];
      if (digit(c)) {
        cleaned += c;
        any = true;
        prev_digit = true;
      } else if (c == '_' && prev_digit && i + 1 < n &&
                 digit(s[i + 1])) {
        prev_digit = false;
      } else {
        break;
      }
    }
    if (!any) return std::nullopt;
    while (i < n && ws(s[i])) ++i;
    if (i != n) return std::nullopt;
    try {
      return floor_div(std::stoll(cleaned));
    } catch (...) {
      return std::nullopt;
    }
  }
  return std::nullopt;
}
// upstream json.dumps(v, ensure_ascii=False) separators.
std::string dump_python_json(const Value& v) {
  if (v.is_array()) {
    std::string out = "[";
    bool first = true;
    for (const auto& item : v.as_array()) {
      if (!first) out += ", ";
      first = false;
      out += dump_python_json(item);
    }
    out += "]";
    return out;
  }
  if (v.is_object()) {
    std::string out = "{";
    bool first = true;
    for (const auto& kv : v.as_object()) {
      if (!first) out += ", ";
      first = false;
      out += json_escape(kv.first);
      out += ": ";
      out += dump_python_json(kv.second);
    }
    out += "}";
    return out;
  }
  return v.dump();
}
}  // namespace

std::optional<long long> youtube_parse_live_timestamp(
    const Value& action) {
  const Value* content = dict_get_any(
      action, {"addChatItemAction", "addLiveChatTickerItemAction",
               "addBannerToLiveChatCommand"});
  if (!content || !content->is_object()) return std::nullopt;
  const Value* item = dict_get_any(*content, {"item", "bannerRenderer"});
  if (!item || !item->is_object()) return std::nullopt;
  const Value* renderer = dict_get_any(
      *item, {"liveChatTextMessageRenderer",
              "liveChatPaidMessageRenderer",
              "liveChatMembershipItemRenderer",
              "liveChatPaidStickerRenderer",
              "liveChatTickerPaidMessageItemRenderer",
              "liveChatTickerSponsorItemRenderer",
              "liveChatBannerRenderer"});
  if (!renderer || !renderer->is_object()) return std::nullopt;
  // upstream try_get(..., dict): a non-dict first getter falls
  // through to contents; an empty dict stops the search but is
  // falsy, so the original renderer is kept either way.
  const Value* parent = dig(*renderer, {"showItemEndpoint",
      "showLiveChatItemEndpoint", "renderer"});
  if (!parent || !parent->is_object())
    parent = renderer->find("contents");
  if (parent && parent->is_object() && parent->truthy()) {
    renderer = dict_get_any(
        *parent, {"liveChatTextMessageRenderer",
                  "liveChatPaidMessageRenderer",
                  "liveChatMembershipItemRenderer",
                  "liveChatPaidStickerRenderer"});
    if (!renderer || !renderer->is_object()) return std::nullopt;
  }
  return int_or_none_div(renderer->find("timestampUsec"), 1000);
}

YoutubeLiveChatFragment youtube_parse_live_chat_replay(
    const Value& live_chat_continuation) {
  YoutubeLiveChatFragment r;
  std::optional<long long> offset;
  if (const Value* actions = live_chat_continuation.find("actions");
      actions && actions->is_array()) {
    for (const auto& action : actions->as_array()) {
      if (const Value* replay = action.find("replayChatItemAction")) {
        // upstream int(replay['videoOffsetTimeMsec']) raises on a
        // missing/non-int value; flag it instead of silently
        // keeping the previous offset (see header).
        auto o = replay->is_object()
                     ? int_or_none_div(
                           replay->find("videoOffsetTimeMsec"), 1)
                     : std::nullopt;
        if (o) offset = o;
        else r.offset_malformed = true;
      }
      r.fragment += dump_python_json(action);
      r.fragment += "\n";
    }
  }
  if (offset) {
    r.offset = *offset;
    r.has_offset = true;
    const Value* cont = dig(live_chat_continuation,
        {"continuations"});
    if (cont && cont->is_array() && !cont->as_array().empty()) {
      const Value* data = cont->as_array()[0].find(
          "liveChatReplayContinuationData");
      if (data && data->is_object()) {
        r.continuation_id = dig_str(*data, {"continuation"});
        r.click_tracking_params =
            dig_str(*data, {"clickTrackingParams"});
      }
    }
  }
  return r;
}

YoutubeLiveChatFragment youtube_parse_live_chat_live(
    const Value& live_chat_continuation, long long start_time_ms,
    long long live_offset) {
  YoutubeLiveChatFragment r;
  if (const Value* actions = live_chat_continuation.find("actions");
      actions && actions->is_array()) {
    for (const auto& action : actions->as_array()) {
      if (auto ts = youtube_parse_live_timestamp(action))
        live_offset = *ts - start_time_ms;
      Value pseudo = Value::object({
          {"replayChatItemAction",
           Value::object({{"actions",
                           Value(Value::Array{action})}})},
          {"videoOffsetTimeMsec", Value(std::to_string(live_offset))},
          {"isLive", Value(true)},
      });
      r.fragment += dump_python_json(pseudo);
      r.fragment += "\n";
    }
  }
  r.offset = live_offset;
  r.has_offset = true;
  const Value* conts = live_chat_continuation.find("continuations");
  if (conts && conts->is_array() && !conts->as_array().empty()) {
    // upstream try_get over both getters with expected dict: a
    // non-dict invalidation value falls through to timed, while
    // an empty dict wins and then yields no continuation/timeout.
    const Value* data = nullptr;
    for (const char* k : {"invalidationContinuationData",
                          "timedContinuationData"}) {
      const Value* cand = conts->as_array()[0].find(k);
      if (cand && cand->is_object()) {
        data = cand;
        break;
      }
    }
    if (data && data->truthy()) {
      r.continuation_id = dig_str(*data, {"continuation"});
      r.click_tracking_params = dig_str(*data, {"clickTrackingParams"});
      r.timeout_ms = int_or_none_div(data->find("timeoutMs"), 1);
    }
  }
  return r;
}

std::optional<YoutubeLiveChatFragment>
youtube_live_chat_refresh_beginning(
    const Value& live_chat_continuation) {
  const Value* items = dig(live_chat_continuation,
      {"header", "liveChatHeaderRenderer", "viewSelector",
       "sortFilterSubMenuRenderer", "subMenuItems"});
  if (!items || !items->is_array() || items->as_array().size() < 2)
    return std::nullopt;
  const Value* refresh = dig(items->as_array()[1],
      {"continuation", "reloadContinuationData"});
  // upstream: only a truthy dict refreshes; anything else falls
  // back to parse_actions_replay, signalled here by nullopt.
  if (!refresh || !refresh->is_object() || !refresh->truthy())
    return std::nullopt;
  YoutubeLiveChatFragment r;
  r.continuation_id = dig_str(*refresh, {"continuation"});
  r.offset = 0;
  r.has_offset = true;
  r.click_tracking_params = dig_str(*refresh, {"trackingParams"});
  return r;
}

YoutubeLiveChatParseMode youtube_live_chat_parse_mode(
    const std::string& protocol, long long frag_index) {
  if (protocol == "youtube_live_chat")
    return YoutubeLiveChatParseMode::Live;
  if (frag_index == 1)
    return YoutubeLiveChatParseMode::RefreshBeginning;
  return YoutubeLiveChatParseMode::Replay;
}

std::optional<std::string> youtube_live_chat_initial_continuation(
    const Value& initial_data) {
  const Value* conts = dig(initial_data,
      {"contents", "twoColumnWatchNextResults",
       "conversationBar", "liveChatRenderer", "continuations"});
  if (!conts || !conts->is_array() || conts->as_array().empty())
    return std::nullopt;
  return dig_str(conts->as_array()[0],
                 {"reloadContinuationData", "continuation"});
}

Value youtube_live_chat_continuation_contents(const Value& data) {
  const Value* cont = dig(data, {"continuationContents",
                                 "liveChatContinuation"});
  if (!cont || !cont->is_object()) return Value::object({});
  return *cont;
}

std::optional<YoutubeLiveChatEndpoints> youtube_live_chat_endpoints(
    const std::string& protocol, const std::string& api_key,
    const std::string& continuation_id) {
  if (protocol == "youtube_live_chat_replay") {
    return YoutubeLiveChatEndpoints{
        "https://www.youtube.com/youtubei/v1/live_chat/"
        "get_live_chat_replay?key=" + api_key,
        "https://www.youtube.com/live_chat_replay?continuation=" +
            continuation_id};
  }
  if (protocol == "youtube_live_chat") {
    return YoutubeLiveChatEndpoints{
        "https://www.youtube.com/youtubei/v1/live_chat/"
        "get_live_chat?key=" + api_key,
        "https://www.youtube.com/live_chat?continuation=" +
            continuation_id};
  }
  return std::nullopt;
}

Value youtube_live_chat_request_body(
    const Value& innertube_context,
    const std::string& continuation_id, long long frag_index,
    long long offset,
    const std::optional<std::string>& click_tracking_params) {
  // Value copies share storage; deep-copy so clickTracking
  // injection never mutates the caller's context.
  Value context = innertube_context.deep_copy();
  Value body = Value::object({
      {"context", context},
      {"continuation", Value(continuation_id)},
  });
  if (frag_index > 1) {
    long long player_offset = offset > 5000 ? offset - 5000 : 0;
    body.set("currentPlayerState",
             Value::object({{"playerOffsetMs",
                             Value(std::to_string(player_offset))}}));
    if (click_tracking_params) {
      if (context.is_object()) {
        context.set("clickTracking",
                    Value::object({{"clickTrackingParams",
                                    Value(*click_tracking_params)}}));
        body.set("context", context);
      }
    }
  }
  return body;
}

std::optional<long long> youtube_live_chat_sleep_ms(
    std::optional<long long> timeout_ms) {
  if (!timeout_ms || *timeout_ms <= 0) return std::nullopt;
  const long long kCapMs = 120000;
  return *timeout_ms > kCapMs ? kCapMs : *timeout_ms;
}

YoutubeLiveChatLoopState youtube_live_chat_begin(
    const std::string& protocol,
    std::optional<std::string> initial_continuation) {
  YoutubeLiveChatLoopState state;
  state.protocol = protocol;
  state.continuation_id = initial_continuation;
  if (initial_continuation)
    state.seen_continuations.insert(*initial_continuation);
  return state;
}

std::optional<YoutubeLiveChatRequest> youtube_live_chat_next_request(
    YoutubeLiveChatLoopState& state, const std::string& api_key,
    const Value& innertube_context) {
  if (!state.continuation_id) return std::nullopt;
  auto endpoints = youtube_live_chat_endpoints(
      state.protocol, api_key, *state.continuation_id);
  if (!endpoints) return std::nullopt;
  state.frag_index += 1;
  YoutubeLiveChatRequest req;
  req.frag_index = state.frag_index;
  req.parse_mode =
      youtube_live_chat_parse_mode(state.protocol, state.frag_index);
  if (state.frag_index == 1) {
    req.url = endpoints->chat_page_url;
  } else {
    req.url = endpoints->api_url;
    req.body = youtube_live_chat_request_body(
        innertube_context, *state.continuation_id,
        state.frag_index, state.offset,
        state.click_tracking_params);
  }
  return req;
}

YoutubeLiveChatLoopStep youtube_live_chat_advance(
    YoutubeLiveChatLoopState& state,
    const YoutubeLiveChatFragment& fragment, bool success,
    bool test) {
  if (!success) return YoutubeLiveChatLoopStep::Fail;
  state.continuation_id = fragment.continuation_id;
  state.offset = fragment.offset;
  state.click_tracking_params = fragment.click_tracking_params;
  if (test) return YoutubeLiveChatLoopStep::TestBreak;
  if (!state.continuation_id) return YoutubeLiveChatLoopStep::Finish;
  if (state.seen_continuations.count(*state.continuation_id)) {
    state.looping_detected = true;
    return YoutubeLiveChatLoopStep::Looping;
  }
  state.seen_continuations.insert(*state.continuation_id);
  return YoutubeLiveChatLoopStep::Continue;
}

std::optional<std::string> youtube_invalid_player_response(
    const Value& pr, const std::string& video_id) {
  auto pr_id = dig_str(pr, {"videoDetails", "videoId"});
  if (!pr_id || *pr_id != video_id) return pr_id.value_or("");
  return std::nullopt;
}

bool youtube_needs_live_processing(const std::string& live_status,
                                   bool live_from_start) {
  return live_status == "post_live" ||
         (live_status == "is_live" && live_from_start);
}


Value youtube_adjust_incomplete_format(Value fmt,
                                       const std::string& note_suffix,
                                       long long pref_adjustment) {
  long long pref = -1;
  if (const Value* p = fmt.find("preference");
      p && p->is_number() && p->as_number() != 0)
    pref = static_cast<long long>(p->as_number());
  fmt.set("preference", Value(static_cast<double>(pref + pref_adjustment)));
  std::string note = fmt.get_string("format_note");
  if (!note.empty() && !note_suffix.empty()) note += " ";
  note += note_suffix;
  fmt.set("format_note", Value(note));
  return fmt;
}

Value youtube_set_audio_lang_from_orig_subs_lang(
    Value formats, const std::string& lang_code) {
  if (!formats.is_array()) return formats;
  Value::Array out;
  for (auto fmt : formats.as_array()) {
    if (fmt.is_object() && fmt.get_string("acodec") != "none" &&
        fmt.get_string("language").empty())
      fmt.set("language", Value(lang_code));
    out.push_back(fmt);
  }
  return Value(out);
}

YoutubeRequestedClients youtube_get_requested_clients(
    const std::vector<std::string>& configured,
    const std::vector<std::string>& default_clients,
    const std::vector<std::string>& allowed_clients) {
  YoutubeRequestedClients out;
  for (const auto& client : configured) {
    if (client == "default") {
      out.requested.insert(out.requested.end(), default_clients.begin(),
                           default_clients.end());
    } else if (client == "all") {
      out.requested.insert(out.requested.end(), allowed_clients.begin(),
                           allowed_clients.end());
    } else if (!client.empty() && client[0] == '-') {
      out.excluded.push_back(client.substr(1));
    } else if (std::find(allowed_clients.begin(), allowed_clients.end(),
                         client) != allowed_clients.end()) {
      out.requested.push_back(client);
    }
  }
  return out;
}

YoutubeResolvedClients youtube_resolve_requested_clients(
    const std::vector<std::string>& configured, bool authenticated,
    bool premium, bool js_runtime_available, const std::string& url,
    bool smuggled_is_music_url) {
  // _DEFAULT_CLIENTS / _DEFAULT_JSLESS_CLIENTS /
  // _DEFAULT_AUTHED_CLIENTS / _DEFAULT_PREMIUM_CLIENTS
  std::vector<std::string> default_clients;
  bool jsless_default = false;
  if (premium)
    default_clients = {"tv_downgraded", "web"};
  else if (authenticated)
    default_clients = {"tv_downgraded", "web"};
  else if (!js_runtime_available) {
    default_clients = {"visionos"};
    jsless_default = true;
  } else
    default_clients = {"tv_samsung", "visionos"};
  std::vector<std::string> allowed =
      youtube_allowed_innertube_clients();
  YoutubeResolvedClients out;
  std::vector<std::string> requested, excluded;
  for (const auto& client : configured) {
    if (client == "default") {
      requested.insert(requested.end(), default_clients.begin(),
                       default_clients.end());
    } else if (client == "all") {
      requested.insert(requested.end(), allowed.begin(),
                       allowed.end());
    } else if (!client.empty() && client[0] == '-') {
      excluded.push_back(client.substr(1));
    } else if (std::find(allowed.begin(), allowed.end(), client) ==
               allowed.end()) {
      out.warnings.push_back("Skipping unsupported client \"" +
                             client + "\"");
    } else {
      requested.push_back(client);
    }
  }
  if (requested.empty() && excluded.empty() && jsless_default)
    out.warnings.push_back(
        "No supported JavaScript runtime could be found. Only deno "
        "is enabled by default; to use another runtime add  "
        "--js-runtimes RUNTIME[:PATH]  to your command/config. "
        "YouTube extraction without a JS runtime has been "
        "deprecated, and some formats may be missing. See  "
        "https://github.com/yt-dlp/yt-dlp/wiki/EJS  for details on "
        "installing one");
  if (requested.empty())
    requested.insert(requested.end(), default_clients.begin(),
                     default_clients.end());
  for (const auto& client : excluded) {
    auto it = std::find(requested.begin(), requested.end(), client);
    if (it != requested.end()) requested.erase(it);
  }
  if (requested.empty()) {
    out.error = "No player clients have been requested";
    return out;
  }
  if (authenticated) {
    if ((smuggled_is_music_url || youtube_is_music_url(url)) &&
        std::find(requested.begin(), requested.end(), "web_music") ==
            requested.end())
      requested.push_back("web_music");
    Value table = youtube_innertube_clients();
    std::vector<std::string> unsupported;
    for (const auto& client : requested)
      if (const Value* cfg = table.find(client);
          cfg && !cfg->get_bool("SUPPORTS_COOKIES"))
        unsupported.push_back(client);
    for (const auto& client : unsupported) {
      std::string warning = "Skipping client \"" + client +
                            "\" since it does not support cookies";
      if (std::find(out.warnings.begin(), out.warnings.end(),
                    warning) == out.warnings.end())
        out.warnings.push_back(warning);  // report_warning only_once
      auto it = std::find(requested.begin(), requested.end(), client);
      if (it != requested.end()) requested.erase(it);
    }
  }
  // orderedSet
  for (const auto& client : requested)
    if (std::find(out.clients.begin(), out.clients.end(), client) ==
        out.clients.end())
      out.clients.push_back(client);
  return out;
}

std::string youtube_extract_header_continuation(const Value& contents,
                                              bool sort_new) {
  if (!contents.is_array()) return {};
  for (const auto& content : contents.as_array()) {
    const Value* header = content.find("commentsHeaderRenderer");
    if (!header) continue;
    const Value* sort_menu = header->find("sortMenu");
    const Value* renderer =
        sort_menu ? sort_menu->find("sortFilterSubMenuRenderer")
                  : nullptr;
    const Value* items = renderer ? renderer->find("subMenuItems")
                                  : nullptr;
    if (!items || !items->is_array()) continue;
    size_t index = sort_new ? 1 : 0;
    if (index >= items->as_array().size()) continue;
    const Value& item = items->as_array()[index];
    if (const Value* ep = item.find("serviceEndpoint")) {
      auto token = youtube_extract_continuation_ep_data(*ep);
      if (token && !token->as_string().empty())
        return token->as_string();
    }
    auto token = youtube_extract_continuation(item);
    if (token && !token->as_string().empty())
      return token->as_string();
  }
  return {};
}

std::string youtube_feed_entry(const Value& feed_data,
                               const std::string& name) {
  const Value* values = feed_data.find(name);
  if (!values || !values->is_array() || values->as_array().empty())
    return {};
  return values->as_array()[0].as_string();
}

namespace {
// PO_TOKEN_GUIDE_URL (upstream _video.py).
const char* kPoTokenGuideUrl =
    "https://github.com/yt-dlp/yt-dlp/wiki/PO-Token-Guide";
}  // namespace
std::string youtube_pot_format_skipped_message(
    const std::string& video_id, const std::string& client_name,
    const std::string& proto) {
  // Exact upstream text, including the two spaces before the
  // guide URL; XXX is upstream's placeholder, not a token.
  return video_id + ": " + client_name + " client " + proto +
         " formats require a GVS PO Token which was not provided. "
         "They will be skipped as they may yield HTTP Error 403. "
         "You can manually pass a GVS PO Token for this client with "
         "--extractor-args \"youtube:po_token=" +
         client_name +
         ".gvs+XXX\". "
         "For more information, refer to  " +
         kPoTokenGuideUrl;
}

std::string youtube_pot_subtitles_skipped_message(
    const std::string& video_id, const std::string& client_name) {
  // Exact upstream text, including the stray space before the
  // full stop after the quoted extractor-arg.
  return video_id + ": Some " + client_name +
         " client subtitles require a PO Token which was not "
         "provided. They will be discarded since they are not "
         "downloadable as-is. "
         "You can manually pass a Subtitles PO Token for this "
         "client with --extractor-args \"youtube:po_token=" +
         client_name +
         ".subs+XXX\" . "
         "For more information, refer to  " +
         kPoTokenGuideUrl;
}

std::string youtube_append_client(
    const std::vector<std::string>& candidates,
    const std::vector<std::string>& known_clients,
    const std::vector<std::string>& excluded_clients,
    const std::vector<std::string>& used_clients) {
  auto contains = [](const std::vector<std::string>& list,
                     const std::string& value) {
    return std::find(list.begin(), list.end(), value) != list.end();
  };
  for (const auto& candidate : candidates) {
    std::string actual = candidate.substr(
        0, candidate.find_first_of("._"));
    if (!contains(known_clients, actual)) continue;
    if (contains(excluded_clients, actual)) continue;
    if (!contains(used_clients, actual)) return candidate;
  }
  return {};
}

bool youtube_player_js_variant_is_actual(
    const std::vector<std::string>& input_values) {
  return std::find(input_values.begin(), input_values.end(),
                   "actual") != input_values.end();
}

bool youtube_live_lack_early_segments(long long download_start,
                                      long long live_start) {
  if (live_start == 0) live_start = download_start;
  return download_start - live_start > 432000;
}

YoutubeWebpageClient youtube_webpage_client(
    const std::optional<std::string>& configured) {
  // _WEBPAGE_CLIENTS / _DEFAULT_WEBPAGE_CLIENT (oracle 2026.12.12).
  std::string client = configured.value_or("web");
  if (client == "web" || client == "web_safari") return {client, std::nullopt};
  return {"web", "Invalid webpage_client \"" + client +
                     "\" requested; falling back to web"};
}

namespace {
// Python base64.urlsafe_b64decode + urlsafe_b64encode round-trip:
// unquote first (caller), discard non-alphabet characters, require
// canonical padding. Embedded '=' quirks of binascii are not
// reproduced (documented divergence); sane tokens round-trip exact.
std::optional<std::string> normalize_po_token(const std::string& raw) {
  std::string cleaned;
  for (char c : url_unquote(raw)) {
    if (std::isalnum(static_cast<unsigned char>(c)) || c == '-' ||
        c == '_' || c == '+' || c == '/' || c == '=')
      cleaned += c;
  }
  if (cleaned.empty()) return std::string("");
  // '=' only as trailing padding, total length a multiple of 4.
  size_t pad = cleaned.find('=');
  std::string data =
      pad == std::string::npos ? cleaned : cleaned.substr(0, pad);
  if (pad != std::string::npos &&
      cleaned.find_first_not_of('=', pad) != std::string::npos)
    return std::nullopt;
  if (cleaned.size() % 4 != 0) return std::nullopt;
  if (data.size() % 4 == 1) return std::nullopt;
  std::string std_b64 = data;
  for (char& c : std_b64) {
    if (c == '-') c = '+';
    if (c == '_') c = '/';
  }
  while (std_b64.size() % 4) std_b64 += '=';
  Bytes bytes;
  try {
    bytes = base64_decode_bytes(std_b64);
  } catch (...) {
    return std::nullopt;
  }
  std::string out = base64_encode_bytes(bytes);
  for (char& c : out) {
    if (c == '+') c = '-';
    if (c == '/') c = '_';
  }
  return out;
}
bool is_default_pot_client(const std::string& client_name) {
  // _DEFAULT_CLIENTS + _DEFAULT_AUTHED_CLIENTS (oracle 2026.12.12).
  return client_name == "tv_samsung" || client_name == "visionos" ||
         client_name == "tv_downgraded" || client_name == "web";
}
}  // namespace

YoutubeConfigPoToken youtube_get_config_po_token(
    const std::vector<std::string>& token_strs,
    const std::string& client, const std::string& context) {
  YoutubeConfigPoToken result;
  for (const std::string& token_str : token_strs) {
    size_t plus = token_str.find('+');
    if (plus == std::string::npos) {
      result.warnings.push_back(
          "Invalid po_token configuration format. Expected "
          "\"CLIENT.CONTEXT+PO_TOKEN\"");
      continue;
    }
    std::string meta = token_str.substr(0, plus);
    std::string token = token_str.substr(plus + 1);
    size_t dot = meta.find('.');
    std::string token_client = meta.substr(0, dot);
    if (lower_str(token_client) != client) continue;
    std::string token_context;
    if (dot == std::string::npos) {
      result.debug.push_back(
          "po_token configuration for " + client +
          " client is missing a context; assuming GVS. You can "
          "provide a context with the format "
          "\"CLIENT.CONTEXT+PO_TOKEN\"");
      token_context = "gvs";
    } else {
      token_context = meta.substr(dot + 1);
    }
    if (lower_str(token_context) != context) continue;
    auto normalized = normalize_po_token(token);
    if (!normalized) {
      result.warnings.push_back(
          "Invalid po_token configuration for " + client + " client: " +
          token_context +
          " PO Token should be a base64url-encoded string.");
      continue;
    }
    result.token = *normalized;
    return result;
  }
  return result;
}

bool youtube_pot_format_skipped_is_warning(
    const std::string& client_name) {
  return !is_default_pot_client(client_name);
}
bool youtube_pot_subtitles_skipped_is_warning(
    const std::string& client_name, bool subs_wanted) {
  return subs_wanted && !is_default_pot_client(client_name);
}
YoutubePotReport youtube_report_pot_format_skipped(
    const std::string& video_id, const std::string& client_name,
    const std::string& proto) {
  return {youtube_pot_format_skipped_is_warning(client_name), true,
          youtube_pot_format_skipped_message(video_id, client_name,
                                             proto)};
}
YoutubePotReport youtube_report_pot_subtitles_skipped(
    const std::string& video_id, const std::string& client_name,
    bool subs_wanted,
    const std::optional<std::string>& custom_message) {
  return {youtube_pot_subtitles_skipped_is_warning(client_name,
                                                   subs_wanted),
          true,
          custom_message.value_or(
              youtube_pot_subtitles_skipped_message(video_id,
                                                    client_name))};
}
YoutubePotReport youtube_report_pot_subtitles_missing_languages(
    const std::string& video_id,
    const std::set<std::string>& need_subs_langs,
    const std::set<std::string>& need_caps_langs, bool subs_wanted) {
  std::string msg = video_id +
      ": There are missing subtitles languages because a PO "
      "token was not provided.";
  if (!need_subs_langs.empty()) {
    msg += " Subtitles for these languages are missing: ";
    bool first = true;
    for (const auto& lang : need_subs_langs) {
      if (!first) msg += ", ";
      first = false;
      msg += lang;
    }
    msg += ".";
  }
  if (!need_caps_langs.empty())
    msg += " Automatic captions for " +
           std::to_string(need_caps_langs.size()) +
           " languages are missing.";
  // Upstream client_name=True: never a default client.
  return {subs_wanted, true, msg};
}

std::vector<Value> youtube_prepare_live_from_start_formats(
    const std::vector<Value>& formats, bool is_live) {
  std::vector<Value> out;
  for (const Value& f : formats) {
    const Value* from_start = f.find("is_from_start");
    if (!from_start || !from_start->truthy()) continue;
    Value copy = f.deep_copy();
    copy.set("is_live", Value(is_live));
    copy.set("protocol", Value(is_live ? "http_dash_segments_generator"
                                       : "http_dash_segments"));
    if (!is_live) copy.erase("is_from_start");
    out.push_back(std::move(copy));
  }
  return out;
}

int youtube_live_adaptive_url_feed_delay(int no_fragment_score) {
  return no_fragment_score > 15 ? 5 : 18000;
}
bool youtube_live_adaptive_should_stop(int no_fragment_score) {
  return no_fragment_score > 30;
}

std::pair<std::string, std::string> youtube_player_data_cache_id(
    const std::string& name, const std::string& player_url,
    const std::vector<std::optional<std::string>>& cache_keys) {
  std::vector<std::optional<std::string>> parts;
  parts.push_back(youtube_player_js_cache_key(player_url));
  parts.insert(parts.end(), cache_keys.begin(), cache_keys.end());
  return {"youtube-" + name, join_nonempty(parts)};
}

// ---- Player JS / player-data cache ----
namespace {
// Length-prefixed memory key: None, "" and "0" cache keys stay
// distinct, and no component can forge another tuple.
std::string player_memory_key(
    const std::string& section, const std::string& player_key,
    const std::vector<std::optional<std::string>>& cache_keys) {
  std::string out;
  auto add = [&out](const std::optional<std::string>& v) {
    if (!v) {
      out += "N;";
      return;
    }
    out += "S" + std::to_string(v->size()) + ":" + *v + ";";
  };
  add(section);
  add(player_key);
  for (const auto& k : cache_keys) add(k);
  return out;
}
// Upstream repr(player_url) in the ExtractorError, with control
// characters escaped so a page-controlled URL cannot forge log
// lines.
std::string player_url_repr(const std::string& url) {
  std::string out = "'";
  for (char c : url) {
    unsigned char u = static_cast<unsigned char>(c);
    if (c == '\'') out += "\\'";
    else if (c == '\\') out += "\\\\";
    else if (c == '\n') out += "\\n";
    else if (c == '\r') out += "\\r";
    else if (c == '\t') out += "\\t";
    else if (u < 0x20 || u == 0x7f) {
      const char* hex = "0123456789abcdef";
      out += "\\x";
      out += hex[u >> 4];
      out += hex[u & 0xf];
    } else out += c;
  }
  return out + "'";
}
std::optional<std::string> player_url_error(
    const std::string& player_url) {
  if (player_url.empty()) return std::string("No player URL available");
  if (!youtube_extract_player_info(player_url))
    return "Cannot identify player " + player_url_repr(player_url);
  return std::nullopt;
}
// int_or_none over a Value (bool counts, float truncates, a
// string must parse in full after stripping whitespace).
std::optional<long long> int_or_none_value(const Value& v) {
  if (v.is_bool()) return v.as_bool() ? 1 : 0;
  if (v.is_number()) {
    double d = v.as_number();
    if (!std::isfinite(d)) return std::nullopt;
    return static_cast<long long>(d);
  }
  if (v.is_string()) {
    const std::string& s = v.as_string();
    size_t b = s.find_first_not_of(" \t\n\r\f\v");
    size_t e = s.find_last_not_of(" \t\n\r\f\v");
    if (b == std::string::npos) return std::nullopt;
    std::string t = s.substr(b, e - b + 1);
    try {
      size_t pos = 0;
      long long n = std::stoll(t, &pos);
      if (pos == t.size()) return n;
    } catch (...) {
    }
  }
  return std::nullopt;
}
std::string url_path_of(const std::string& url) {
  std::string path = url;
  size_t scheme = path.find("://");
  if (scheme != std::string::npos) {
    size_t slash = path.find('/', scheme + 3);
    path = slash == std::string::npos ? "" : path.substr(slash);
  }
  size_t q = path.find_first_of("?#");
  if (q != std::string::npos) path = path.substr(0, q);
  return path;
}
bool config_contains(const Value& params, const std::string& key,
                     const std::string& value) {
  for (const auto& v : configuration_arg(params, key, "youtube"))
    if (v == value) return true;
  return false;
}
}  // namespace

YoutubePlayerLoadResult YoutubePlayerCache::load_player(
    const std::string& video_id, const std::string& player_url,
    bool fatal, const Downloader& download) {
  YoutubePlayerLoadResult result;
  if (auto err = player_url_error(player_url)) {
    result.error = err;
    return result;
  }
  result.cache_key = youtube_player_js_cache_key(player_url);
  result.note = "Downloading player " + result.cache_key;
  result.errnote = "Download of " + result.cache_key + " failed";
  auto it = code_cache_.find(result.cache_key);
  if (it != code_cache_.end()) {
    result.code = it->second;
    result.from_cache = true;
    return result;
  }
  if (!download) {
    result.error = "no player downloader configured for " +
                   result.cache_key;
    return result;
  }
  auto code = download(player_url, video_id, fatal, result.note,
                       result.errnote);
  if (code && !code->empty()) {
    code_cache_[result.cache_key] = *code;
    result.code = code;
  } else if (fatal) {
    result.error = result.errnote;
  }
  return result;
}

YoutubePlayerDataResult YoutubePlayerCache::load_player_data(
    const std::string& name, const std::string& player_url,
    const std::vector<std::optional<std::string>>& cache_keys,
    bool use_disk_cache) {
  YoutubePlayerDataResult result;
  if (auto err = player_url_error(player_url)) {
    result.error = err;
    return result;
  }
  auto [section, key] =
      youtube_player_data_cache_id(name, player_url, cache_keys);
  result.section = section;
  result.key = key;
  std::string mem_key = player_memory_key(
      section, youtube_player_js_cache_key(player_url), cache_keys);
  auto it = player_cache_.find(mem_key);
  if (it != player_cache_.end()) {
    result.data = it->second.deep_copy();
    result.from_memory = true;
    return result;
  }
  if (!use_disk_cache) return result;
  if (!disk_cache_) {
    result.error =
        "disk player-data cache requested but not configured (" +
        section + "." + key + ")";
    return result;
  }
  std::optional<std::string> raw;
  try {
    raw = disk_cache_->load(section, key, "json",
                            std::string("2025.07.21"));
  } catch (const std::exception& e) {
    result.error = e.what();
    return result;
  }
  if (!raw) return result;
  try {
    result.data = parse_json_capped(*raw);
  } catch (const std::exception& e) {
    result.error = std::string("corrupt player-data cache entry ") +
                   section + "." + key + ": " + e.what();
    return result;
  }
  result.from_disk = true;
  if (result.data->truthy())
    player_cache_[mem_key] = result.data->deep_copy();
  return result;
}

YoutubePlayerDataStoreResult YoutubePlayerCache::store_player_data(
    const Value& data, const std::string& name,
    const std::string& player_url,
    const std::vector<std::optional<std::string>>& cache_keys,
    bool use_disk_cache) {
  YoutubePlayerDataStoreResult result;
  if (auto err = player_url_error(player_url)) {
    result.error = err;
    return result;
  }
  auto [section, key] =
      youtube_player_data_cache_id(name, player_url, cache_keys);
  result.section = section;
  result.key = key;
  std::string mem_key = player_memory_key(
      section, youtube_player_js_cache_key(player_url), cache_keys);
  if (player_cache_.count(mem_key)) return result;
  player_cache_[mem_key] = data.deep_copy();
  result.stored_memory = true;
  if (!use_disk_cache) return result;
  if (!disk_cache_) {
    result.error =
        "disk player-data cache requested but not configured (" +
        section + "." + key + ")";
    return result;
  }
  if (!disk_cache_->enabled()) return result;
  try {
    disk_cache_->store(section, key, data.dump());
    result.stored_disk = true;
  } catch (const std::exception& e) {
    result.error = e.what();
  }
  return result;
}

YoutubeStsResult YoutubePlayerCache::extract_signature_timestamp(
    const std::string& video_id,
    const std::optional<std::string>& player_url, const Value& ytcfg,
    bool fatal, const std::string& version_config,
    const Downloader& download) {
  YoutubeStsResult result;
  auto [sts_override, hash_override] =
      youtube_get_player_js_version(version_config);
  (void)hash_override;
  if (!version_config.empty() && version_config != "actual" &&
      !sts_override)
    result.warnings.push_back(
        "Invalid player JS version \"" + version_config +
        "\" specified. It should be \"actual\" or in the format of "
        "STS@HASH");
  if (sts_override) {
    if (auto n = int_or_none_value(Value(*sts_override))) {
      result.sts = n;
      return result;
    }
  }
  if (const Value* sts = ytcfg.find("STS")) {
    if (auto n = int_or_none_value(*sts); n && *n != 0) {
      result.sts = n;
      return result;
    }
  }
  if (!player_url || player_url->empty()) {
    const std::string msg =
        "Cannot extract signature timestamp without player url";
    if (fatal) result.error = msg;
    else result.warnings.push_back(msg);
    return result;
  }
  auto cached = load_player_data("sts", *player_url, {});
  if (cached.data && cached.data->truthy()) {
    // A poisoned entry of the wrong type is ignored and the
    // player code below re-derives the value.
    if (auto n = int_or_none_value(*cached.data); n && *n != 0) {
      result.sts = n;
      result.from_cache = true;
      return result;
    }
  }
  auto loaded = load_player(video_id, *player_url, fatal, download);
  if (loaded.error && fatal) {
    result.error = loaded.error;
    return result;
  }
  if (!loaded.code) return result;
  static const std::regex re(
      R"((?:signatureTimestamp|sts)\s*:\s*([0-9]{5,8}))");
  std::smatch m;
  if (!std::regex_search(*loaded.code, m, re)) {
    if (fatal)
      result.error =
          "Unable to extract JS player signature timestamp";
    return result;
  }
  long long sts = std::stoll(m[1].str());
  result.sts = sts;
  std::string suffix = std::to_string(sts).substr(5);
  if (!suffix.empty() && suffix != "001")
    result.warnings.push_back(
        "Unknown STS suffix \"" + suffix + "\" detected (" +
        std::to_string(sts) + ")\n        player = " +
        url_path_of(*player_url));
  store_player_data(Value(sts), "sts", *player_url, {});
  return result;
}

// ---- _extract_player_response ----
YoutubePlayerResponseRequest youtube_build_player_response_request(
    const std::string& client, const std::string& video_id,
    const Value& webpage_ytcfg, const Value& player_ytcfg,
    const std::optional<std::string>& player_url,
    const std::optional<Value>& initial_pr,
    const std::optional<std::string>& visitor_data,
    const std::optional<std::string>& data_sync_id,
    const YoutubePlayerResponseOptions& options,
    YoutubePlayerCache* player_cache,
    const YoutubePlayerCache::Downloader& download) {
  YoutubePlayerResponseRequest request;
  request.client = client;
  request.video_id = video_id;
  Value initial = initial_pr.value_or(Value::object({}));
  auto parsed_sync = youtube_parse_data_sync_id(data_sync_id);
  YoutubeApiHeaderOptions header_options;
  header_options.params = options.params;
  header_options.ytcfg = player_ytcfg;
  header_options.default_client = client;
  header_options.visitor_data = visitor_data;
  header_options.session_index =
      youtube_extract_session_index({webpage_ytcfg, player_ytcfg});
  header_options.delegated_session_id =
      parsed_sync.first && !parsed_sync.first->empty()
          ? parsed_sync.first
          : youtube_extract_delegated_session_id(
                {webpage_ytcfg, initial, player_ytcfg});
  header_options.user_session_id =
      parsed_sync.second && !parsed_sync.second->empty()
          ? parsed_sync.second
          : youtube_extract_user_session_id(
                {webpage_ytcfg, initial, player_ytcfg});
  header_options.sid_cookies = options.sid_cookies;
  header_options.timestamp = options.timestamp;
  request.headers = youtube_generate_api_headers(header_options);

  Value query = Value::object({{"videoId", Value(video_id)}});
  Value clients = youtube_innertube_clients();
  std::string split_first =
      youtube_split_innertube_client(client).first;
  std::string default_pp;
  if (const Value* entry = clients.find(split_first)) {
    if (const Value* pp = entry->find("PLAYER_PARAMS");
        pp && pp->is_string())
      default_pp = pp->as_string();
  }
  auto player_params = configuration_arg(
      options.params, "player_params", "youtube",
      std::vector<std::string>{default_pp}, true);
  if (!player_params.empty() && !player_params[0].empty())
    query.set("params", Value(player_params[0]));
  if (options.po_token && !options.po_token->empty())
    query.set("serviceIntegrityDimensions",
              Value::object({{"poToken", Value(*options.po_token)}}));

  std::optional<long long> sts = options.sts;
  if (player_url && !player_url->empty() && !sts) {
    if (player_cache) {
      auto version = configuration_arg(
          options.params, "player_js_version", "youtube",
          std::vector<std::string>{"actual"}, true);
      std::string version_config =
          version.empty() || version[0].empty() ? "actual"
                                                : version[0];
      auto resolved = player_cache->extract_signature_timestamp(
          video_id, player_url, player_ytcfg, false, version_config,
          download);
      sts = resolved.sts;
      request.warnings.insert(request.warnings.end(),
                              resolved.warnings.begin(),
                              resolved.warnings.end());
      if (resolved.error)
        request.warnings.push_back(*resolved.error);
    } else {
      request.warnings.push_back(
          "signatureTimestamp not resolved for player response: "
          "no sts or player cache supplied");
    }
  }
  request.sts = sts;

  auto ad_config = configuration_arg(
      options.params, "use_ad_playback_context", "youtube",
      std::vector<std::string>{"false"});
  bool supports_ad = false;
  if (const Value* entry = clients.find(client)) {
    if (const Value* v = entry->find("SUPPORTS_AD_PLAYBACK_CONTEXT");
        v && v->is_bool())
      supports_ad = v->as_bool();
  }
  request.use_ad_playback_context =
      !ad_config.empty() && ad_config[0] != "false" && supports_ad;

  std::optional<std::string> encrypted_context;
  if (youtube_split_innertube_client(client).variant ==
      std::optional<std::string>("embedded"))
    encrypted_context = dig_str(
        player_ytcfg,
        {"WEB_PLAYER_CONTEXT_CONFIGS",
         "WEB_PLAYER_CONTEXT_CONFIG_ID_EMBEDDED_PLAYER",
         "encryptedHostFlags"});
  Value context = youtube_generate_player_context(
      sts, request.use_ad_playback_context, encrypted_context);
  for (const auto& [k, v] : context.as_object()) query.set(k, v);
  request.query = query;

  std::string note_client = client;
  std::replace(note_client.begin(), note_client.end(), '_', ' ');
  size_t b = note_client.find_first_not_of(' ');
  size_t e = note_client.find_last_not_of(' ');
  note_client =
      b == std::string::npos ? "" : note_client.substr(b, e - b + 1);
  request.note =
      "Downloading " + note_client + " player API JSON";
  return request;
}

// ---- _extract_player_responses ----
YoutubePlayerClientPlan youtube_plan_player_client(
    const Value& params, const std::string& client,
    const std::string& webpage_client, const Value& webpage_ytcfg,
    const std::optional<Value>& fetched_ytcfg,
    const std::set<std::string>& skipped_webpage_data,
    const std::string& variant_config,
    const std::string& version_config) {
  YoutubePlayerClientPlan plan;
  auto split = youtube_split_innertube_client(client);
  plan.client = split.first;
  plan.base_client = split.base;
  plan.variant = split.variant;
  bool skip_configs = config_contains(params, "player_skip", "configs");
  if (plan.client == webpage_client) {
    plan.player_ytcfg = webpage_ytcfg.deep_copy();
  } else if (skip_configs) {
    plan.player_ytcfg = Value::object({});
  } else if (fetched_ytcfg) {
    plan.player_ytcfg = fetched_ytcfg->deep_copy();
  } else {
    plan.error = "no fetched ytcfg supplied for client " + plan.client;
    return plan;
  }
  Value default_ytcfg = youtube_get_default_ytcfg(plan.client);
  const Value* require = default_ytcfg.find("REQUIRE_JS_PLAYER");
  plan.require_js_player = require && require->truthy();
  if (config_contains(params, "player_skip", "js"))
    plan.require_js_player = false;
  if (plan.require_js_player) {
    std::string forced_suffix;
    if (const Value* forced = default_ytcfg.find("FORCE_STS_SUFFIX");
        forced && forced->is_string() && forced->truthy())
      forced_suffix = forced->as_string();
    if (!forced_suffix.empty()) {
      auto raw_url = youtube_extract_player_url(
          {plan.player_ytcfg, webpage_ytcfg}, true);
      auto player_id =
          raw_url ? youtube_extract_player_info(*raw_url)
                  : std::nullopt;
      std::string variant =
          forced_suffix == "001" ? "tcl" : "tv";
      if (!player_id) {
        plan.error = raw_url
                         ? "Cannot identify player " +
                               player_url_repr(*raw_url)
                         : "No player URL available";
        return plan;
      }
      plan.player_url = youtube_construct_player_url(
          player_id, variant, std::nullopt, variant_config,
          version_config);
      if (!plan.player_url) {
        plan.error =
            "cannot construct forced-STS player URL for client " +
            plan.client;
        return plan;
      }
    } else {
      plan.player_url = youtube_extract_player_url(
          {plan.player_ytcfg, webpage_ytcfg}, false, variant_config,
          version_config);
    }
  }
  if (const Value* discard =
          default_ytcfg.find("DISCARD_FETCHED_CONFIG");
      discard && discard->truthy())
    plan.player_ytcfg = Value::object({});
  plan.use_initial_pr =
      plan.client == webpage_client &&
      !skipped_webpage_data.count("player_response");
  return plan;
}

namespace {
// _invalid_player_response: only a truthy videoId that differs
// from the requested one invalidates the response.
std::optional<std::string> invalid_player_response_id(
    const Value& pr, const std::string& video_id) {
  const Value* id = dig(pr, {"videoDetails", "videoId"});
  if (!id || !id->truthy()) return std::nullopt;
  if (id->is_string() && id->as_string() == video_id)
    return std::nullopt;
  return id->is_string() ? id->as_string() : id->dump();
}
bool pr_is_live(const Value& pr) {
  const Value* a = dig(pr, {"videoDetails", "isLive"});
  if (a && a->is_bool() && a->as_bool()) return true;
  const Value* b = dig(pr, {"microformat", "playerMicroformatRenderer",
                            "liveBroadcastDetails", "isLiveNow"});
  return b && b->is_bool() && b->as_bool();
}
}  // namespace

YoutubePlayerResponsesState::YoutubePlayerResponsesState(
    const std::vector<std::string>& clients,
    const std::string& video_id,
    const std::optional<Value>& initial_pr,
    const std::set<std::string>& excluded_clients)
    : video_id_(video_id), excluded_clients_(excluded_clients) {
  stack_.assign(clients.rbegin(), clients.rend());
  all_clients_.insert(clients.begin(), clients.end());
  if (initial_pr && initial_pr->truthy() &&
      !invalid_player_response_id(*initial_pr, video_id_)) {
    Value stripped = initial_pr->deep_copy();
    if (stripped.is_object())
      stripped.set("streamingData", Value());
    prs_.push_back(std::move(stripped));
  }
}

std::optional<std::string>
YoutubePlayerResponsesState::next_client() {
  if (stack_.empty()) return std::nullopt;
  std::string client = stack_.back();
  stack_.pop_back();
  return client;
}

void YoutubePlayerResponsesState::note_player_url(
    const std::string& client, const std::string& player_url) {
  player_url_map_.emplace(client, player_url);
}

std::optional<std::string> YoutubePlayerResponsesState::append_client(
    const std::vector<std::string>& candidates) {
  for (const std::string& candidate : candidates) {
    std::string actual =
        youtube_split_innertube_client(candidate).first;
    if (!youtube_is_innertube_client(actual)) continue;
    if (excluded_clients_.count(actual)) continue;
    if (all_clients_.count(actual)) continue;
    stack_.push_back(candidate);
    all_clients_.insert(actual);
    return candidate;
  }
  return std::nullopt;
}

YoutubePlayerResponsesState::Record
YoutubePlayerResponsesState::record_response(
    const std::string& client, const std::optional<Value>& pr,
    bool is_premium_subscriber, bool player_token_provided,
    const std::optional<Value>& innertube_context, double now) {
  if (!pr || !pr->truthy()) return Record::Empty;
  if (auto pr_id = invalid_player_response_id(*pr, video_id_)) {
    skipped_clients_.emplace_back(client, *pr_id);
    return Record::Invalid;
  }
  Value annotated = pr->deep_copy();
  if (!annotated.is_object()) annotated = Value::object({});
  const Value* sd = annotated.find("streamingData");
  Value streaming = sd && sd->is_object() ? sd->deep_copy()
                                           : Value::object({});
  streaming.set("__yt_dlp_client", Value(client));
  streaming.set("__yt_dlp_player_token_provided",
                Value(player_token_provided));
  streaming.set("__yt_dlp_innertube_context",
                innertube_context ? innertube_context->deep_copy()
                                  : Value());
  streaming.set("__yt_dlp_is_premium_subscriber",
                Value(is_premium_subscriber));
  streaming.set("__yt_dlp_available_at_timestamp",
                Value(youtube_available_at_timestamp(*pr, now)));
  for (const char* key : {"formats", "adaptiveFormats"}) {
    const Value* arr = streaming.find(key);
    if (!arr || !arr->is_array()) continue;
    Value formats = arr->deep_copy();
    for (Value& f : formats.as_array()) {
      if (!f.is_object()) continue;
      f.set("__yt_dlp_client", Value(client));
      f.set("__yt_dlp_is_premium_subscriber",
            Value(is_premium_subscriber));
      f.set("__yt_dlp_player_token_provided",
            Value(player_token_provided));
    }
    streaming.set(key, formats);
  }
  annotated.set("streamingData", streaming);
  prs_.push_back(std::move(annotated));
  return Record::Valid;
}

YoutubePlayerFollowups YoutubePlayerResponsesState::apply_followups(
    const std::string& client, const std::string& base_client,
    const std::optional<std::string>& variant,
    const std::optional<Value>& pr,
    const std::optional<std::string>& webpage,
    bool is_authenticated, bool jsc_enabled, bool require_auth,
    const std::string& login_hint) {
  YoutubePlayerFollowups out;
  auto append = [&](const std::vector<std::string>& candidates) {
    if (auto added = append_client(candidates))
      out.appended.push_back(*added);
  };
  auto warn_once = [&](const std::string& msg) {
    if (warned_.insert(msg).second) out.warnings.push_back(msg);
  };
  Value empty = Value::object({});
  const Value& response = pr ? *pr : empty;

  bool live = false;
  for (const Value& accepted : prs_) live = live || pr_is_live(accepted);
  if (live) {
    if (!is_authenticated) append({"android"});
    else if (jsc_enabled) append({"mweb"});
  }
  if ((client == "android_vr" || client == "visionos") &&
      (youtube_is_unplayable(response) ||
       youtube_is_error_response(response)) &&
      webpage && webpage->find("made for kids") != std::string::npos) {
    append({"ios_producer"});
    if (jsc_enabled) append({"web_embedded"});
  }
  if (youtube_is_gated_community(response) && !require_auth) {
    if (jsc_enabled) append({"web_embedded"});
    warn_once(video_id_ +
              ": One or more player clients are being asked to sign "
              "in; some (or all) formats may be missing without "
              "authentication. " +
              login_hint);
  }
  bool agegated = youtube_is_agegated(response);
  if (agegated && variant != std::optional<std::string>("web_embedded"))
    append({"web_embedded." + base_client});
  if (agegated && !is_authenticated)
    warn_once(video_id_ +
              ": This video is age-restricted; some (or all) formats "
              "may be missing without authentication. " +
              login_hint);
  bool embedding_disabled =
      variant == std::optional<std::string>("web_embedded") &&
      youtube_is_unplayable(response);
  if (is_authenticated && (agegated || embedding_disabled)) {
    warn_once(video_id_ +
              ": This video is age-restricted and YouTube is "
              "requiring account age-verification; some (or all) "
              "formats may be missing");
    append({"web_creator"});
  }
  auto status = dig_str(response, {"playabilityStatus", "status"});
  if (status != std::optional<std::string>("OK") &&
      status != std::optional<std::string>("LIVE_STREAM_OFFLINE") &&
      status != std::optional<std::string>("AGE_CHECK_REQUIRED") &&
      status != std::optional<std::string>("AGE_VERIFICATION_REQUIRED"))
    out.debug.push_back(video_id_ + ": " + client +
                        " player response playability status: " +
                        status.value_or("None"));
  return out;
}

YoutubePlayerResponsesFinish YoutubePlayerResponsesState::finish() {
  YoutubePlayerResponsesFinish out;
  out.player_url_map = player_url_map_;
  if (!finished_) {
    finished_ = true;
    prs_.insert(prs_.end(), deprioritized_prs_.begin(),
                deprioritized_prs_.end());
  }
  out.player_responses = prs_;
  if (!skipped_clients_.empty()) {
    std::string clients;
    std::set<std::string> ids;
    for (const auto& [client, pr_id] : skipped_clients_) {
      if (!clients.empty()) clients += "/";
      clients += client;
      ids.insert(pr_id);
    }
    std::string id_list;
    for (const std::string& id : ids) {
      if (!id_list.empty()) id_list += "/";
      id_list += id;
    }
    out.warnings.push_back(
        "Skipping player responses from " + clients +
        " clients (got player responses for video \"" + id_list +
        "\" instead of \"" + video_id_ + "\")");
    if (prs_.empty())
      out.error =
          "All player responses are invalid. Your IP is likely "
          "being blocked by Youtube";
  } else if (prs_.empty()) {
    out.error = "Failed to extract any player response";
  }
  return out;
}

}  // namespace ytdlp
