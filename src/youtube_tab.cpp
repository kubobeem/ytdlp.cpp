#include "youtube_tab.hpp"
#include <algorithm>
#include <cctype>
#include <ctime>
#include <functional>
#include "utils_date.hpp"
#include "utils_parse.hpp"
#include "youtube_base.hpp"
#include "utils_url.hpp"
namespace ytdlp {
namespace {
const Value* dig(const Value* v, std::initializer_list<const char*> path) {
  for (auto k : path) {
    if (!v) return nullptr;
    v = v->find(k);
  }
  return v;
}
std::string digs(const Value& v, std::initializer_list<const char*> path) {
  auto p = dig(&v, path);
  return p && p->is_string() ? p->as_string() : "";
}
std::string lower(std::string s) {
  for (auto& c : s) c = std::tolower((unsigned char)c);
  return s;
}
Value opt_str(const std::optional<std::string>& s) {
  return s ? Value(*s) : Value();
}
Value opt_num(const std::optional<long long>& n) {
  return n ? Value(*n) : Value();
}
// First string at path...<key> scanning arrays (traverse_obj ...).
std::optional<std::string> scan_str(const Value& v,
                                    std::vector<std::string> path) {
  if (path.empty())
    return v.is_string() ? std::optional<std::string>(v.as_string())
                         : std::nullopt;
  if (v.is_array()) {
    for (auto& e : v.as_array())
      if (auto r = scan_str(e, path)) return r;
    return std::nullopt;
  }
  auto p = v.find(path[0]);
  if (!p) return std::nullopt;
  path.erase(path.begin());
  return scan_str(*p, path);
}
// urllib.parse.urljoin for the shapes used here; urljoin(base,
// None) == base in Python, so empty ep yields the base itself.
std::string join_url(const std::string& base, const std::string& ep) {
  if (ep.empty()) return base;
  if (ep.rfind("http://", 0) == 0 || ep.rfind("https://", 0) == 0) return ep;
  std::string b = base;
  while (!b.empty() && b.back() == '/') b.pop_back();
  return b + (ep[0] == '/' ? ep : "/" + ep);
}
}  // namespace

std::optional<Value> youtube_extract_basic_item_renderer(const Value& item) {
  static const char* kKnown[] = {"playlistRenderer", "videoRenderer",
                                 "channelRenderer", "showRenderer",
                                 "reelItemRenderer"};
  if (!item.is_object()) return std::nullopt;
  for (auto& [key, renderer] : item.as_object()) {
    if (!renderer.is_object()) continue;
    for (auto k : kKnown)
      if (key == k) return renderer;
    if (key.rfind("grid", 0) == 0 &&
        key.size() > 8 && key.substr(key.size() - 8) == "Renderer")
      return renderer;
  }
  return std::nullopt;
}

Value youtube_extract_video_renderer(const Value& r, bool approximate_date,
                                     long long now) {
  std::string video_id = r.get_string("videoId");
  Value empty = Value::object({});
  const Value* reel_p = dig(&r, {"navigationEndpoint", "reelWatchEndpoint",
                                 "overlay", "reelPlayerOverlayRenderer",
                                 "reelPlayerHeaderSupportedRenderers",
                                 "reelPlayerHeaderRenderer"});
  const Value& reel = reel_p ? *reel_p : empty;

  auto title = youtube_get_text(r, {{"title"}, {"headline"}});
  if (!title) title = youtube_get_text(reel, {{"reelTitleText"}});
  auto description = youtube_get_text(r, {{"descriptionSnippet"}});
  if (!description) {
    if (auto snippets = r.find("detailedMetadataSnippets");
        snippets && snippets->is_array())
      for (auto& s : snippets->as_array())
        if ((description = youtube_get_text(s, {{"snippetText"}}))) break;
  }

  std::optional<long long> duration;
  if (auto ls = r.find("lengthSeconds")) duration = int_or_none(*ls);
  if (!duration) {
    auto lt = youtube_get_text(r, {{"lengthText"}});
    if (!lt)
      if (auto ov = r.find("thumbnailOverlays"); ov && ov->is_array())
        for (auto& o : ov->as_array())
          if ((lt = youtube_get_text(
                   o, {{"thumbnailOverlayTimeStatusRenderer", "text"}})))
            break;
    if (lt)
      if (auto d = parse_duration(*lt)) duration = (long long)*d;
  }
  if (!duration) {  // accessibility label fallback (simplified, see header)
    std::string label = lower(
        digs(r, {"title", "accessibility", "accessibilityData", "label"}));
    auto pos = label.rfind("ago");
    if (pos != std::string::npos)
      if (auto d = parse_duration(label.substr(pos + 3)))
        duration = (long long)*d;
  }

  std::optional<std::string> channel_id;
  if (auto sbt = r.find("shortBylineText"))
    channel_id = scan_str(*sbt, {"runs", "navigationEndpoint",
                                 "browseEndpoint", "browseId"});
  if (!channel_id || channel_id->empty()) {
    auto s = digs(reel, {"channelNavigationEndpoint", "browseEndpoint",
                          "browseId"});
    if (!s.empty()) channel_id = s;
  }
  channel_id = channel_id ? youtube_ucid_or_none(*channel_id) : std::nullopt;

  std::string overlay_style;
  if (auto ov = r.find("thumbnailOverlays"); ov && ov->is_array())
    for (auto& o : ov->as_array()) {
      overlay_style =
          digs(o, {"thumbnailOverlayTimeStatusRenderer", "style"});
      if (!overlay_style.empty()) break;
    }
  auto badges = youtube_extract_badges(
      r.find("badges") ? *r.find("badges") : Value());
  auto owner_badges = youtube_extract_badges(
      r.find("ownerBadges") ? *r.find("ownerBadges") : Value());
  std::string nav_url = digs(r, {"navigationEndpoint", "commandMetadata",
                                 "webCommandMetadata", "url"});
  std::string url = "https://www.youtube.com/watch?v=" + video_id;
  if (overlay_style == "SHORTS" ||
      nav_url.find("/shorts/") != std::string::npos)
    url = "https://www.youtube.com/shorts/" + video_id;

  std::string time_text =
      youtube_get_text(r, {{"publishedTimeText"}, {"videoInfo"}})
          .value_or(youtube_get_text(reel, {{"timestampText"}}).value_or(""));
  std::optional<long long> scheduled;
  if (auto st = dig(&r, {"upcomingEventData", "startTime"}))
    scheduled = str_to_int(*st);

  std::optional<std::string> live_status;
  if (scheduled) live_status = "is_upcoming";
  else if (lower(time_text).find("streamed") != std::string::npos)
    live_status = "was_live";
  else if (overlay_style == "LIVE" || youtube_has_badge(badges, "LIVE_NOW"))
    live_status = "is_live";

  std::string view_text =
      youtube_get_text(
          r, {{"viewCountText"}, {"shortViewCountText"}, {"videoInfo"}})
          .value_or("");
  std::optional<long long> view_count =
      lower(view_text).find("no views") != std::string::npos
          ? std::optional<long long>(0)
          : youtube_get_count(
                Value::object({{"simpleText", Value(view_text)}}));
  std::string view_field =
      (live_status && (*live_status == "is_live" ||
                       *live_status == "is_upcoming"))
          ? "concurrent_view_count"
          : "view_count";

  auto channel = youtube_get_text(r, {{"ownerText"}, {"shortBylineText"}});
  if (!channel) channel = youtube_get_text(reel, {{"channelTitleText"}});

  std::optional<std::string> handle;
  if (auto sbt = r.find("shortBylineText")) {
    for (auto path : {std::vector<std::string>{"runs", "navigationEndpoint",
                                               "commandMetadata",
                                               "webCommandMetadata", "url"},
                      std::vector<std::string>{"runs", "navigationEndpoint",
                                               "browseEndpoint",
                                               "canonicalBaseUrl"}}) {
      if (auto u = scan_str(*sbt, path))
        if ((handle = youtube_handle_from_url(*u))) break;
    }
  }

  Value out = Value::object({});
  out.set("_type", Value("url"));
  out.set("ie_key", Value("Youtube"));
  out.set("id", Value(video_id));
  out.set("url", Value(url));
  out.set("title", opt_str(title));
  out.set("description", opt_str(description));
  out.set("duration", opt_num(duration));
  out.set("channel_id", opt_str(channel_id));
  out.set("channel", opt_str(channel));
  out.set("channel_url",
          channel_id ? Value("https://www.youtube.com/channel/" + *channel_id)
                     : Value());
  out.set("uploader", opt_str(channel));
  out.set("uploader_id", opt_str(handle));
  out.set("uploader_url",
          handle ? Value("https://www.youtube.com/" + *handle) : Value());
  out.set("thumbnails", youtube_extract_thumbnails(r, {{"thumbnail"}}));
  out.set("timestamp",
          approximate_date
              ? opt_num(youtube_parse_time_text(time_text, now))
              : Value());
  out.set("release_timestamp", opt_num(scheduled));
  auto opt_bool = [](bool b) -> std::optional<bool> {
    return b ? std::optional<bool>(true) : std::nullopt;
  };
  out.set("availability",
          youtube_has_badge(badges, "AVAILABILITY_PUBLIC")
              ? Value("public")
              : opt_str(availability(
                    opt_bool(youtube_has_badge(badges, "AVAILABILITY_PRIVATE")),
                    opt_bool(youtube_has_badge(badges, "AVAILABILITY_PREMIUM")),
                    opt_bool(
                        youtube_has_badge(badges, "AVAILABILITY_SUBSCRIPTION")),
                    std::nullopt,
                    opt_bool(
                        youtube_has_badge(badges, "AVAILABILITY_UNLISTED")))));
  out.set(view_field, opt_num(view_count));
  out.set("live_status", opt_str(live_status));
  out.set("channel_is_verified",
          youtube_has_badge(owner_badges, "VERIFIED") ? Value(true) : Value());
  return out;
}

Value youtube_extract_channel_renderer(const Value& r) {
  auto channel_id = youtube_ucid_or_none(r.get_string("channelId"));
  auto title = youtube_get_text(r, {{"title"}});
  std::optional<std::string> channel_url =
      channel_id
          ? std::optional<std::string>(
                "https://www.youtube.com/channel/" + *channel_id)
          : std::nullopt;
  std::optional<std::string> handle;
  for (auto path :
       {std::vector<std::string>{"navigationEndpoint", "commandMetadata",
                                 "webCommandMetadata", "url"},
        std::vector<std::string>{"navigationEndpoint", "browseEndpoint",
                                 "canonicalBaseUrl"}}) {
    if (auto u = scan_str(r, path))
      if ((handle = youtube_handle_from_url(*u))) break;
  }
  if (!handle)
    handle = youtube_handle_or_none(
        youtube_get_text(r, {{"subscriberCountText"}}).value_or(""));
  auto follower = youtube_get_count(r, {{"subscriberCountText"}});
  if (!follower) follower = youtube_get_count(r, {{"videoCountText"}});
  auto sub_count = youtube_get_count(r, {{"subscriberCountText"}});

  Value out = Value::object({});
  out.set("_type", Value("url"));
  out.set("url", opt_str(channel_url));
  out.set("id", opt_str(channel_id));
  out.set("ie_key", Value("YoutubeTab"));
  out.set("channel", opt_str(title));
  out.set("uploader", opt_str(title));
  out.set("channel_id", opt_str(channel_id));
  out.set("channel_url", opt_str(channel_url));
  out.set("title", opt_str(title));
  out.set("uploader_id", opt_str(handle));
  out.set("uploader_url",
          handle ? Value("https://www.youtube.com/" + *handle) : Value());
  out.set("channel_follower_count", opt_num(follower));
  out.set("thumbnails", youtube_extract_thumbnails(r, {{"thumbnail"}}));
  out.set("playlist_count",
          sub_count ? opt_num(youtube_get_count(r, {{"videoCountText"}}))
                    : Value());
  out.set("description", opt_str(youtube_get_text(r, {{"descriptionSnippet"}})));
  out.set("channel_is_verified",
          youtube_has_badge(youtube_extract_badges(
                                r.find("ownerBadges") ? *r.find("ownerBadges")
                                                      : Value()),
                            "VERIFIED")
              ? Value(true)
              : Value());
  return out;
}

std::vector<Value> youtube_grid_entries(const Value& grid,
                                        bool approximate_date, long long now) {
  std::vector<Value> out;
  auto items = grid.find("items");
  if (!items || !items->is_array()) return out;
  for (auto& item : items->as_array()) {
    if (!item.is_object()) continue;
    if (auto lv = item.find("lockupViewModel");
        lv && lv->is_object()) {
      if (auto e = youtube_extract_lockup_view_model(
              *lv, approximate_date, now))
        out.push_back(*e);
      continue;
    }
    auto renderer = youtube_extract_basic_item_renderer(item);
    if (!renderer) continue;
    auto title = youtube_get_text(*renderer, {{"title"}});
    if (auto pid = renderer->get_string("playlistId"); !pid.empty()) {
      out.push_back(url_result("https://www.youtube.com/playlist?list=" + pid,
                               "YoutubeTab", pid, title));
      continue;
    }
    if (!renderer->get_string("videoId").empty()) {
      out.push_back(
          youtube_extract_video_renderer(*renderer, approximate_date, now));
      continue;
    }
    if (!renderer->get_string("channelId").empty()) {
      out.push_back(youtube_extract_channel_renderer(*renderer));
      continue;
    }
    // Generic endpoint URL support: Tab, then Playlist, then
    // Video suitable()/_match_id reduced to common shapes.
    std::string ep = digs(*renderer, {"navigationEndpoint",
                                      "commandMetadata",
                                      "webCommandMetadata", "url"});
    std::string ep_url = join_url("https://www.youtube.com/", ep);
    if (ep.empty()) continue;
    auto query_param = [&](const std::string& name) {
      std::string needle = name + "=";
      size_t p = ep_url.find_first_of("?&");
      while (p != std::string::npos) {
        if (ep_url.compare(p + 1, needle.size(), needle) == 0) {
          size_t begin = p + 1 + needle.size();
          size_t end = ep_url.find_first_of("&#", begin);
          return ep_url.substr(begin, end - begin);
        }
        p = ep_url.find('&', p + 1);
      }
      return std::string();
    };
    std::string path = ep_url;
    if (size_t p = path.find("youtube.com"); p != std::string::npos)
      path = path.substr(p + 11);
    if (size_t q = path.find_first_of("?#"); q != std::string::npos)
      path = path.substr(0, q);
    std::vector<std::string> seg;
    for (size_t i = 0; i < path.size();) {
      size_t j = path.find('/', i + 1);
      std::string s = path.substr(i + 1, j - i - 1);
      if (!s.empty()) seg.push_back(s);
      if (j == std::string::npos) break;
      i = j;
    }
    std::string list_id = query_param("list");
    std::string video_id = query_param("v");
    bool is_watch = !seg.empty() &&
                    (seg[0] == "watch" || seg[0] == "shorts" ||
                     seg[0] == "live" || seg[0] == "embed" ||
                     seg[0] == "v");
    if (!list_id.empty() && video_id.empty()) {
      out.push_back(url_result(ep_url, "YoutubeTab", list_id, title));
    } else if (is_watch) {
      std::string vid = video_id;
      if (vid.empty() && seg.size() > 1) vid = seg[1];
      if (!vid.empty())
        out.push_back(url_result(ep_url, "Youtube", vid, title));
    } else if (seg.size() >= 2 && (seg[0] == "channel" || seg[0] == "c" ||
                                   seg[0] == "user" || seg[0] == "browse" ||
                                   seg[0] == "feed" ||
                                   seg[0] == "hashtag")) {
      out.push_back(url_result(ep_url, "YoutubeTab", seg[1], title));
    } else if (!seg.empty() && seg[0][0] == '@') {
      out.push_back(url_result(ep_url, "YoutubeTab", seg[0], title));
    } else if (!list_id.empty()) {
      out.push_back(url_result(ep_url, "YoutubeTab", list_id, title));
    }
  }
  return out;
}

namespace {
// Collect strings at key under any depth of arrays/objects matching
// traverse_obj(..., key, {str}) for the badge/text scans below.
void collect_str(const Value& v, const std::string& key,
                 std::vector<std::string>& out) {
  if (v.is_array()) {
    for (auto& e : v.as_array()) collect_str(e, key, out);
  } else if (v.is_object()) {
    for (auto& [k, val] : v.as_object()) {
      if (k == key && val.is_string()) out.push_back(val.as_string());
      else collect_str(val, key, out);
    }
  }
}
// channel_traversal_dict applied to a text dict {content, commandRuns}
Value channel_info_from_text(const Value& text) {
  Value info = Value::object({});
  std::string content = text.get_string("content");
  if (!content.empty()) {
    info.set("channel", Value(content));
    info.set("uploader", Value(content));
  }
  std::string browse = digs(text, {"commandRuns", "onTap", "innertubeCommand",
                                   "browseEndpoint", "browseId"});
  // commandRuns is a list; dig() above cannot index it, scan instead.
  if (browse.empty())
    browse = scan_str(text, {"commandRuns", "onTap", "innertubeCommand",
                             "browseEndpoint", "browseId"})
                 .value_or("");
  if (auto id = youtube_ucid_or_none(browse))
    info.set("channel_id", Value(*id));
  std::string canon = scan_str(text, {"commandRuns", "onTap",
                                      "innertubeCommand", "browseEndpoint",
                                      "canonicalBaseUrl"})
                          .value_or("");
  if (auto handle = youtube_handle_from_url(canon))
    info.set("uploader_id", Value(*handle));
  return info;
}
bool has_key(const Value& v, const char* k) { return v.find(k) != nullptr; }
}  // namespace

std::optional<Value> youtube_extract_lockup_view_model(
    const Value& vm, bool approximate_date, long long now) {
  std::string content_id = vm.get_string("contentId");
  if (content_id.empty()) return std::nullopt;
  std::string type = vm.get_string("contentType");
  std::string ie, url;
  std::vector<std::string> thumb_path{"contentImage"};
  if (type == "LOCKUP_CONTENT_TYPE_VIDEO") {
    ie = "Youtube";
    url = "https://www.youtube.com/watch?v=" + content_id;
  } else if (type == "LOCKUP_CONTENT_TYPE_PLAYLIST" ||
             type == "LOCKUP_CONTENT_TYPE_PODCAST" ||
             type == "LOCKUP_CONTENT_TYPE_SHOW" ||
             type == "LOCKUP_CONTENT_TYPE_COURSE") {
    ie = "YoutubeTab";
    url = "https://www.youtube.com/playlist?list=" + content_id;
    thumb_path.push_back("collectionThumbnailViewModel");
    thumb_path.push_back("primaryThumbnail");
  } else {
    return std::nullopt;  // upstream report_warning(only_once)
  }
  thumb_path.push_back("thumbnailViewModel");
  thumb_path.push_back("image");

  Value empty = Value::object({});
  const Value* mdvm_p = dig(&vm, {"metadata", "lockupMetadataViewModel"});
  const Value& mdvm = mdvm_p ? *mdvm_p : empty;
  const Value* cmdvm_p = dig(&mdvm, {"metadata", "contentMetadataViewModel"});
  const Value& cmdvm = cmdvm_p ? *cmdvm_p : empty;

  // thumbnail badge view models under contentImage...overlays
  std::vector<std::string> badge_texts, badge_styles_thumb;
  if (auto ci = vm.find("contentImage")) {
    std::vector<Value> badges;
    std::function<void(const Value&)> walk = [&](const Value& v) {
      if (v.is_array()) { for (auto& e : v.as_array()) walk(e); return; }
      if (!v.is_object()) return;
      for (auto& [k, val] : v.as_object()) {
        if (k == "thumbnailBadgeViewModel" && val.is_object())
          badges.push_back(val);
        else walk(val);
      }
    };
    walk(*ci);
    for (auto& b : badges) {
      if (!b.get_string("text").empty())
        badge_texts.push_back(lower(b.get_string("text")));
      if (!b.get_string("badgeStyle").empty())
        badge_styles_thumb.push_back(b.get_string("badgeStyle"));
    }
  }
  std::string duration_text = badge_texts.empty() ? "" : badge_texts[0];

  // channel_info: first metadataPart whose text has browseEndpoint
  Value channel_info = Value::object({});
  std::vector<Value> views_and_time;
  std::vector<std::string> badge_styles;
  if (auto rows = cmdvm.find("metadataRows"); rows && rows->is_array()) {
    for (auto& row : rows->as_array()) {
      auto parts = row.find("metadataParts");
      if (!parts || !parts->is_array()) continue;
      for (auto& part : parts->as_array()) {
        if (channel_info.as_object().empty())
          if (auto text = part.find("text");
              text && scan_str(*text, {"commandRuns", "onTap",
                                       "innertubeCommand", "browseEndpoint",
                                       "browseId"}))
            channel_info = channel_info_from_text(*text);
      }
      if (views_and_time.empty() && !parts->as_array().empty() &&
          has_key(parts->as_array().back(), "accessibilityLabel"))
        views_and_time = parts->as_array();
    }
    collect_str(*rows, "badgeStyle", badge_styles);
  }
  // collaborators
  std::vector<Value> collaborator_titles;
  {
    const Value* lv = dig(&mdvm, {"image", "avatarStackViewModel",
                                   "rendererContext", "commandContext",
                                   "onTap", "innertubeCommand",
                                   "showDialogCommand",
                                   "panelLoadingStrategy", "inlineContent",
                                   "dialogViewModel", "customContent",
                                   "listViewModel", "listItems"});
    if (lv && lv->is_array())
      for (auto& it : lv->as_array())
        if (auto t = dig(&it, {"listItemViewModel", "title"});
            t && t->is_object())
          collaborator_titles.push_back(*t);
  }
  if (channel_info.as_object().empty() && !collaborator_titles.empty())
    channel_info = channel_info_from_text(collaborator_titles[0]);

  std::string relative_time;
  if (!views_and_time.empty())
    relative_time = lower(digs(views_and_time.back(), {"text", "content"}));

  Value out = Value::object({});
  out.set("_type", Value("url"));
  out.set("ie_key", Value(ie));
  out.set("id", Value(content_id));
  out.set("url", Value(url));
  std::string title = digs(mdvm, {"title", "content"});
  out.set("title", title.empty() ? Value() : Value(title));
  out.set("thumbnails",
          youtube_extract_thumbnails(vm, {thumb_path}, "sources"));
  std::optional<long long> duration;
  if (auto d = parse_duration(duration_text)) duration = (long long)*d;
  out.set("duration", opt_num(duration));
  std::optional<long long> view_count;
  if (views_and_time.size() == 2)
    view_count = parse_count(digs(views_and_time[0], {"text", "content"}));
  out.set("view_count", opt_num(view_count));
  out.set("timestamp", approximate_date
                           ? opt_num(youtube_parse_time_text(relative_time, now))
                           : Value());
  std::optional<std::string> live;
  if (duration_text == "upcoming") live = "is_upcoming";
  else if (std::find(badge_styles_thumb.begin(), badge_styles_thumb.end(),
                     "THUMBNAIL_OVERLAY_BADGE_STYLE_LIVE") !=
           badge_styles_thumb.end())
    live = "is_live";
  else if (relative_time.find("streamed") != std::string::npos)
    live = "was_live";
  out.set("live_status", opt_str(live));
  bool members = std::find(badge_styles.begin(), badge_styles.end(),
                           "BADGE_MEMBERS_ONLY") != badge_styles.end();
  out.set("availability",
          opt_str(availability(std::nullopt, std::nullopt,
                               members ? std::optional<bool>(true)
                                       : std::optional<bool>(false))));
  std::string cid = channel_info.get_string("channel_id");
  std::string uid = channel_info.get_string("uploader_id");
  out.set("channel_url", cid.empty() ? Value()
                                     : Value("https://www.youtube.com/channel/" + cid));
  out.set("uploader_url",
          uid.empty() ? Value() : Value("https://www.youtube.com/" + uid));
  Value creators = Value::array({});
  for (auto& t : collaborator_titles)
    if (!t.get_string("content").empty())
      creators.as_array().push_back(Value(t.get_string("content")));
  out.set("creators", creators.as_array().empty() ? Value() : creators);
  for (auto& [k, v] : channel_info.as_object()) out.set(k, v);
  return out;
}

std::vector<Value> youtube_rich_entries(const Value& rich,
                                        bool approximate_date,
                                        long long now) {
  std::vector<Value> out;
  if (auto lv = dig(&rich, {"content", "lockupViewModel"});
      lv && lv->is_object()) {
    if (auto e = youtube_extract_lockup_view_model(*lv, approximate_date, now))
      out.push_back(*e);
    return out;
  }
  Value empty = Value::object({});
  const Value* renderer_p = nullptr;
  for (auto k : {"videoRenderer", "reelItemRenderer", "playlistRenderer",
                 "shortsLockupViewModel"})
    if ((renderer_p = dig(&rich, {"content", k}))) break;
  const Value& r = renderer_p ? *renderer_p : empty;
  if (!r.get_string("videoId").empty()) {
    out.push_back(youtube_extract_video_renderer(r, approximate_date, now));
    return out;
  }
  if (!r.get_string("playlistId").empty()) {
    out.push_back(url_result(
        "https://www.youtube.com/playlist?list=" + r.get_string("playlistId"),
        "YoutubeTab", r.get_string("playlistId"),
        youtube_get_text(r, {{"title"}})));
    return out;
  }
  if (!r.get_string("entityId").empty()) {
    std::string vid = digs(r, {"onTap", "innertubeCommand",
                               "reelWatchEndpoint", "videoId"});
    if (vid.empty()) return out;
    std::string title = digs(r, {"overlayMetadata", "primaryText", "content"});
    if (title.empty()) {  // accessibilityText fallback, simplified
      title = r.get_string("accessibilityText");
      auto pos = title.rfind(", ");
      if (pos != std::string::npos &&
          title.find("views - play Short", pos) != std::string::npos)
        title = title.substr(0, pos);
      else if (title.find(" - play Short") == std::string::npos)
        title = "";
    }
    Value extra = Value::object({});
    extra.set("title", title.empty() ? Value() : Value(title));
    extra.set("view_count",
              opt_num(parse_count(digs(r, {"overlayMetadata", "secondaryText",
                                           "content"}))));
    extra.set("thumbnails", youtube_extract_thumbnails(
                                r, {{"thumbnailViewModel",
                                     "thumbnailViewModel", "image"}},
                                "sources"));
    out.push_back(url_result("https://www.youtube.com/shorts/" + vid,
                             "Youtube", vid, std::nullopt, false, extra));
  }
  return out;
}

std::vector<Value> youtube_shelf_entries(const Value& shelf,
                                         bool skip_channels,
                                         bool approximate_date,
                                         long long now) {
  std::vector<Value> out;
  std::string ep = digs(shelf, {"endpoint", "commandMetadata",
                                "webCommandMetadata", "url"});
  std::string shelf_url = join_url("https://www.youtube.com", ep);
  if (!shelf_url.empty()) {
    if (skip_channels &&
        shelf_url.find("/channels?") != std::string::npos)
      return out;
    out.push_back(url_result(shelf_url, std::nullopt, std::nullopt,
                             youtube_get_text(shelf, {{"title"}})));
  }
  if (auto content = shelf.find("content");
      content && content->is_object()) {
    for (auto k : {"gridRenderer", "expandedShelfContentsRenderer"})
      if (auto renderer = content->find(k); renderer && renderer->is_object()) {
        auto entries = youtube_grid_entries(*renderer, approximate_date, now);
        out.insert(out.end(), entries.begin(), entries.end());
        break;
      }
    // horizontalListRenderer: upstream TODO, no-op
  }
  return out;
}

std::vector<Value> youtube_playlist_entries(const Value& vlr,
                                            bool approximate_date,
                                            long long now) {
  std::vector<Value> out;
  auto contents = vlr.find("contents");
  if (!contents || !contents->is_array()) return out;
  for (auto& content : contents->as_array()) {
    if (!content.is_object()) continue;
    const Value* r = content.find("playlistVideoRenderer");
    if (!r || !r->is_object()) r = content.find("playlistPanelVideoRenderer");
    if (!r || !r->is_object() || r->get_string("videoId").empty()) continue;
    out.push_back(youtube_extract_video_renderer(*r, approximate_date, now));
  }
  return out;
}

std::optional<Value> youtube_music_responsive_list_entry(const Value& r) {
  std::string vid = digs(r, {"playlistItemData", "videoId"});
  if (!vid.empty()) {
    std::string title;
    if (auto cols = r.find("flexColumns");
        cols && cols->is_array() && !cols->as_array().empty())
      title = digs(cols->as_array()[0],
                   {"musicResponsiveListItemFlexColumnRenderer", "text",
                    "runs"});
    if (title.empty())
      title = scan_str(r, {"flexColumns",
                           "musicResponsiveListItemFlexColumnRenderer",
                           "text", "runs", "text"})
                  .value_or("");
    Value extra = Value::object({});
    extra.set("title", title.empty() ? Value() : Value(title));
    return url_result("https://music.youtube.com/watch?v=" + vid, "Youtube",
                      vid, std::nullopt, false, extra);
  }
  std::string pid = digs(r, {"navigationEndpoint", "watchEndpoint",
                             "playlistId"});
  if (!pid.empty()) {
    std::string v = digs(r, {"navigationEndpoint", "watchEndpoint",
                             "videoId"});
    if (!v.empty())
      return url_result("https://music.youtube.com/watch?v=" + v +
                            "&list=" + pid,
                        "YoutubeTab", pid);
    return url_result("https://music.youtube.com/playlist?list=" + pid,
                      "YoutubeTab", pid);
  }
  std::string bid = digs(r, {"navigationEndpoint", "browseEndpoint",
                             "browseId"});
  if (!bid.empty())
    return url_result("https://music.youtube.com/browse/" + bid,
                      "YoutubeTab", bid);
  return std::nullopt;
}

namespace {
// YoutubeIE.suitable + _match_id reduced to common shapes (see
// header note): a non-empty list= query makes YoutubeIE unsuitable
// (YoutubeTabIE takes it), and the video id is exactly 11 chars.
std::optional<std::string> youtube_match_id(const std::string& url) {
  auto id_from = [](const std::string& s, size_t pos) {
    size_t end = pos;
    while (end < s.size() &&
           (std::isalnum((unsigned char)s[end]) || s[end] == '_' ||
            s[end] == '-'))
      ++end;
    if (end - pos < 11) return std::optional<std::string>();
    return std::optional<std::string>(s.substr(pos, 11));
  };
  // list= anywhere in the query (parse_qs in upstream suitable()).
  for (size_t q = url.find_first_of("?&#"); q != std::string::npos;) {
    size_t begin = q + 1;
    if (url.compare(begin, 5, "list=") == 0 &&
        begin + 5 < url.size() &&
        url.find_first_of("&#", begin + 5) != begin + 5)
      return std::nullopt;
    q = url.find_first_of("&#", begin);
  }
  std::string rest = url;
  if (auto p = rest.find("://"); p != std::string::npos)
    rest = rest.substr(p + 3);
  else if (rest.rfind("//", 0) == 0)
    rest = rest.substr(2);
  else  // naked 11-char id is suitable upstream
    return url.size() == 11 ? id_from(url, 0) : std::nullopt;
  size_t slash = rest.find('/');
  std::string host = lower(rest.substr(0, slash));
  std::string path =
      slash == std::string::npos ? "" : rest.substr(slash);
  auto host_is = [&](const char* domain) {
    std::string d = domain;
    return host == d ||
           (host.size() > d.size() + 1 &&
            host.compare(host.size() - d.size() - 1, d.size() + 1,
                         "." + d) == 0);
  };
  if (host_is("youtu.be")) return id_from(path, 1);
  if (!host_is("youtube.com") && !host_is("youtube-nocookie.com") &&
      !host_is("youtubekids.com"))
    return std::nullopt;
  for (auto seg : {"/shorts/", "/live/", "/embed/", "/v/", "/e/"})
    if (path.rfind(seg, 0) == 0)
      return id_from(path, std::string(seg).size());
  // watch/movie (optional _popup/.php) or bare /?v=, v= not first.
  size_t q = path.find_first_of("?#");
  std::string base = q == std::string::npos ? path : path.substr(0, q);
  if (base != "/" && base != "/watch" && base != "/watch_popup" &&
      base != "/watch.php" && base != "/movie" &&
      base != "/movie_popup" && base != "/movie.php")
    return std::nullopt;
  if (q == std::string::npos) return std::nullopt;
  for (size_t begin = q + 1; begin < path.size();) {
    size_t end = path.find_first_of("&#;", begin);
    std::string param = path.substr(
        begin, end == std::string::npos ? end : end - begin);
    if (param.rfind("v=", 0) == 0) return id_from(param, 2);
    if (end == std::string::npos) break;
    begin = end + 1;
  }
  return std::nullopt;
}
// traverse_obj with ... wildcards: collect strings at the path end.
void collect_path(const Value& v, const std::vector<std::string>& path,
                  size_t i, std::vector<std::string>& out) {
  if (i == path.size()) {
    if (v.is_string()) out.push_back(v.as_string());
    return;
  }
  if (path[i] == "...") {
    if (v.is_array())
      for (auto& e : v.as_array()) collect_path(e, path, i + 1, out);
    return;
  }
  if (auto p = v.find(path[i])) collect_path(*p, path, i + 1, out);
}
}  // namespace

std::optional<Value> youtube_video_entry(const Value& r,
                                         bool approximate_date,
                                         long long now) {
  if (r.get_string("videoId").empty()) return std::nullopt;
  return youtube_extract_video_renderer(r, approximate_date, now);
}

std::optional<Value> youtube_hashtag_tile_entry(const Value& r) {
  // urljoin(base, None) == base upstream, so this always yields.
  std::string url = join_url(
      "https://youtube.com",
      digs(r, {"onTapCommand", "commandMetadata", "webCommandMetadata",
               "url"}));
  return url_result(url, "YoutubeTab", std::nullopt,
                    youtube_get_text(r, {{"hashtag"}}));
}

std::vector<Value> youtube_post_thread_entries(const Value& r,
                                               bool approximate_date,
                                               long long now) {
  std::vector<Value> out;
  auto post = dig(&r, {"post", "backstagePostRenderer"});
  if (!post || !post->is_object()) return out;
  std::string video_id;
  if (auto vr = dig(post, {"backstageAttachment", "videoRenderer"});
      vr && vr->is_object()) {
    video_id = vr->get_string("videoId");
    if (!video_id.empty())
      out.push_back(
          youtube_extract_video_renderer(*vr, approximate_date, now));
  }
  std::string pid = digs(*post, {"backstageAttachment", "playlistRenderer",
                                 "playlistId"});
  if (!pid.empty())
    out.push_back(url_result(
        "https://www.youtube.com/playlist?list=" + pid, "YoutubeTab", pid));
  if (auto runs = dig(post, {"contentText", "runs"});
      runs && runs->is_array())
    for (auto& run : runs->as_array()) {
      if (!run.is_object()) continue;
      std::string ep =
          digs(run, {"navigationEndpoint", "urlEndpoint", "url"});
      if (ep.empty()) continue;
      auto ep_id = youtube_match_id(ep);
      if (!ep_id || *ep_id == video_id) continue;
      out.push_back(url_result(ep, "Youtube", *ep_id));
    }
  return out;
}

std::vector<Value> youtube_post_thread_continuation_entries(
    const Value& cont, bool approximate_date, long long now) {
  std::vector<Value> out;
  auto contents = cont.find("contents");
  if (!contents || !contents->is_array()) return out;
  for (auto& content : contents->as_array()) {
    if (!content.is_object()) continue;
    if (auto r = content.find("backstagePostThreadRenderer");
        r && r->is_object()) {
      auto entries = youtube_post_thread_entries(*r, approximate_date, now);
      out.insert(out.end(), entries.begin(), entries.end());
      continue;
    }
    if (auto r = content.find("videoRenderer"); r && r->is_object())
      if (auto e = youtube_video_entry(*r, approximate_date, now))
        out.push_back(*e);
  }
  return out;
}

std::vector<Value> youtube_report_history_entries(const Value& r) {
  std::vector<std::string> urls;
  collect_path(r,
               {"rows", "...", "reportHistoryTableRowRenderer", "cells",
                "...", "reportHistoryTableCellRenderer", "cell",
                "reportHistoryTableTextCellRenderer", "text", "runs", "...",
                "navigationEndpoint", "commandMetadata",
                "webCommandMetadata", "url"},
               0, urls);
  std::vector<Value> out;
  for (auto& url : urls)
    out.push_back(
        url_result(join_url("https://www.youtube.com", url), "Youtube"));
  return out;
}

std::vector<Value> youtube_extract_entries(const Value& parent,
                                           std::optional<Value>& continuation,
                                           bool approximate_date,
                                           long long now) {
  continuation = std::nullopt;
  std::vector<Value> out;
  auto append = [&](std::vector<Value> entries) {
    for (auto& e : entries)
      if (!e.is_null()) out.push_back(std::move(e));
  };
  // _extract_continuation(parent) is a full-tree scan whose result
  // cannot change during this loop (parent is const); the rich-item
  // branch below used to recompute it per item, making a rich grid
  // O(items x tree). Compute it at most once, lazily, and reuse the
  // identical value at every overwrite/fallback point.
  std::optional<Value> parent_continuation;
  bool parent_continuation_done = false;
  auto get_parent_continuation = [&]() -> const std::optional<Value>& {
    if (!parent_continuation_done) {
      parent_continuation = youtube_extract_continuation(parent);
      parent_continuation_done = true;
    }
    return parent_continuation;
  };
  auto contents = parent.find("contents");
  if (contents && contents->is_array()) {
    out.reserve(contents->as_array().size());
    for (auto& content : contents->as_array()) {
      if (!content.is_object()) continue;
      const Value* is_renderer = nullptr;
      for (auto k : {"itemSectionRenderer", "musicShelfRenderer",
                     "musicShelfContinuation"})
        if (auto p = content.find(k); p && p->is_object()) {
          is_renderer = p;
          break;
        }
      if (!is_renderer) {
        if (auto rich = content.find("richItemRenderer");
            rich && rich->is_object()) {
          append(youtube_rich_entries(*rich, approximate_date, now));
          continuation = get_parent_continuation();
        } else if (auto rep = content.find("reportHistorySectionRenderer");
                   rep && rep->is_object()) {
          const Value* table = dig(rep, {"table", "tableRenderer"});
          Value empty = Value::object({});
          append(youtube_report_history_entries(table ? *table : empty));
          // Upstream overwrites even when table is None
          // (_extract_continuation(None) is None).
          continuation = table ? youtube_extract_continuation(*table)
                               : std::nullopt;
        }
        continue;
      }
      if (auto isr = is_renderer->find("contents");
          isr && isr->is_array()) {
        for (auto& isr_content : isr->as_array()) {
          if (!isr_content.is_object()) continue;
          for (auto& [key, renderer] : isr_content.as_object()) {
            bool known = true;
            if (key == "playlistVideoListRenderer")
              append(youtube_playlist_entries(renderer, approximate_date,
                                              now));
            else if (key == "gridRenderer" || key == "reelShelfRenderer")
              append(youtube_grid_entries(renderer, approximate_date, now));
            else if (key == "shelfRenderer")
              append(youtube_shelf_entries(renderer, false, approximate_date,
                                           now));
            else if (key == "musicResponsiveListItemRenderer") {
              if (auto e = youtube_music_responsive_list_entry(renderer))
                out.push_back(std::move(*e));
            } else if (key == "backstagePostThreadRenderer")
              append(youtube_post_thread_entries(renderer, approximate_date,
                                                 now));
            else if (key == "videoRenderer") {
              if (auto e = youtube_video_entry(renderer, approximate_date,
                                               now))
                out.push_back(std::move(*e));
            } else if (key == "playlistRenderer" ||
                       key == "channelRenderer") {
              Value items = Value::array({isr_content});
              Value grid = Value::object({});
              grid.set("items", items);
              append(youtube_grid_entries(grid, approximate_date, now));
            } else if (key == "hashtagTileRenderer") {
              if (auto e = youtube_hashtag_tile_entry(renderer))
                out.push_back(std::move(*e));
            } else if (key == "richGridRenderer") {
              std::optional<Value> inner_cont;
              append(youtube_extract_entries(renderer, inner_cont,
                                             approximate_date, now));
              continuation = inner_cont;
            } else if (key == "lockupViewModel") {
              if (auto e = youtube_extract_lockup_view_model(
                      renderer, approximate_date, now))
                out.push_back(std::move(*e));
            } else
              known = false;
            if (!known) continue;
            // Python overwrites with _extract_continuation(renderer)
            // even when that is None, except richGrid keeps the inner
            // list; the overwrite below matches upstream order.
            continuation = youtube_extract_continuation(renderer);
            break;
          }
        }
      }
      if (!continuation)
        continuation = youtube_extract_continuation(*is_renderer);
    }
  }
  if (!continuation) continuation = get_parent_continuation();
  return out;
}

std::optional<std::string> youtube_get_uncropped(
    const std::optional<std::string>& url) {
  std::string base = url ? url->substr(0, url->find('=')) : "";
  std::string out = base + "=s0";
  // url_or_none: only http(s) URLs survive.
  if (out.rfind("http://", 0) != 0 && out.rfind("https://", 0) != 0)
    return std::nullopt;
  return out;
}

std::pair<std::string, std::string> youtube_extract_tab_id_and_name(
    const Value& tab) {
  std::string tab_name = lower(digs(tab, {"title"}));
  std::string tab_url = digs(tab, {"endpoint", "commandMetadata",
                                   "webCommandMetadata", "url"});
  std::string tab_id;
  if (!tab_url.empty()) {
    // Last path segment is the tab slug in channel tab URLs
    // (upstream _get_url_mobj()['tab'][1:]).
    std::string path = tab_url;
    size_t q = path.find_first_of("?#");
    if (q != std::string::npos) path = path.substr(0, q);
    while (!path.empty() && path.back() == '/') path.pop_back();
    size_t slash = path.rfind('/');
    std::string last =
        slash == std::string::npos ? path : path.substr(slash + 1);
    // Channel handle/id segments are not tabs.
    if (!last.empty() && last[0] != '@' &&
        last.rfind("UC", 0) != 0)
      tab_id = last;
  }
  if (tab_id.empty()) tab_id = digs(tab, {"tabIdentifier"});
  if (!tab_id.empty()) {
    if (tab_id == "TAB_ID_SPONSORSHIPS") tab_id = "membership";
    return {tab_id, tab_name};
  }
  std::string fallback = tab_name;
  if (fallback == "home") fallback = "featured";
  else if (fallback == "live") fallback = "streams";
  return {fallback, tab_name};
}

bool youtube_has_tab(const Value& tabs, const std::string& tab_id) {
  if (!tabs.is_array()) return false;
  for (const auto& tab : tabs.as_array()) {
    if (youtube_extract_tab_id_and_name(tab).first == tab_id)
      return true;
  }
  return false;
}

std::vector<Value> youtube_extract_tab_renderers(const Value& response) {
  std::vector<Value> out;
  const Value* tabs = dig(&response,
      {"contents", "twoColumnBrowseResultsRenderer", "tabs"});
  if (!tabs || !tabs->is_array()) return out;
  for (const auto& item : tabs->as_array()) {
    for (const char* k : {"tabRenderer", "expandableTabRenderer"}) {
      if (const Value* r = item.find(k);
          r && r->is_object())
        out.push_back(*r);
    }
  }
  return out;
}

std::optional<Value> youtube_extract_selected_tab(const Value& tabs) {
  if (!tabs.is_array()) return std::nullopt;
  for (const auto& tab : tabs.as_array()) {
    if (tab.get_bool("selected")) return tab;
  }
  return std::nullopt;
}

std::optional<Value> youtube_extract_sidebar_info_renderer(
    const Value& data, const std::string& info_renderer) {
  const Value* items = dig(&data,
      {"sidebar", "playlistSidebarRenderer", "items"});
  if (!items || !items->is_array()) return std::nullopt;
  for (const auto& item : items->as_array()) {
    if (const Value* r = item.find(info_renderer);
        r && r->is_object())
      return *r;
  }
  return std::nullopt;
}

std::optional<std::string> youtube_availability(
    std::optional<bool> is_private, std::optional<bool> needs_premium,
    std::optional<bool> needs_subscription,
    std::optional<bool> needs_auth, std::optional<bool> is_unlisted) {
  bool all_known = is_private && needs_premium && needs_subscription &&
                   needs_auth && is_unlisted;
  if (is_private && *is_private) return std::string("private");
  if (needs_premium && *needs_premium)
    return std::string("premium_only");
  if (needs_subscription && *needs_subscription)
    return std::string("subscriber_only");
  if (needs_auth && *needs_auth) return std::string("needs_auth");
  if (is_unlisted && *is_unlisted) return std::string("unlisted");
  if (all_known) return std::string("public");
  return std::nullopt;
}

std::optional<std::string> youtube_extract_availability(
    const Value& data) {
  // Upstream bug parity: _extract_availability passes a tuple
  // ('playlistSidebarPrimaryInfoRenderer', {dict}) as info_renderer,
  // so _extract_sidebar_info_renderer never matches and the sidebar
  // (badges + its privacy dropdown) is always {} here.
  const Value* header = dig(&data, {"header", "playlistHeaderRenderer"});
  std::optional<std::string> header_privacy;
  if (header && header->is_object() && header->find("privacy") &&
      header->find("privacy")->is_string())
    header_privacy = header->get_string("privacy");
  std::vector<std::string> badges;
  auto has = [&](const char* t) {
    return youtube_has_badge(badges, t);
  };
  std::optional<std::string> privacy_icon;
  const Value* roots[1] = {header};
  for (const Value* root : roots) {
    if (!root || !root->is_object()) continue;
    const Value* entries = dig(root,
        {"privacyForm", "dropdownFormFieldRenderer", "dropdown",
         "dropdownRenderer", "entries"});
    if (!entries || !entries->is_array()) continue;
    for (const auto& e : entries->as_array()) {
      const Value* item = e.find("privacyDropdownItemRenderer");
      // get_first(..., lambda isSelected, ..., expected_type=str):
      // the first selected entry with a string icon wins.
      if (!privacy_icon && item && item->get_bool("isSelected")) {
        if (const Value* icon = dig(item, {"icon", "iconType"});
            icon && icon->is_string())
          privacy_icon = icon->as_string();
      }
    }
    if (privacy_icon) break;
  }
  const Value* micro = dig(&data, {"microformat", "microformatDataRenderer"});
  auto micro_bool = [&](const char* k) -> std::optional<bool> {
    if (micro && micro->find(k) && micro->find(k)->is_bool())
      return micro->find(k)->as_bool();
    return std::nullopt;
  };
  // Upstream conditional-expression precedence: the badge only
  // counts when header privacy is present; with only a dropdown
  // icon the icon alone decides, and with neither is_private is
  // unknown (None) regardless of badges.
  std::optional<bool> is_private, is_unlisted;
  if (header_privacy)
    is_private = has("AVAILABILITY_PRIVATE") ||
                 *header_privacy == "PRIVATE";
  else if (privacy_icon)
    is_private = *privacy_icon == "PRIVACY_PRIVATE";
  if (header_privacy)
    is_unlisted = has("AVAILABILITY_UNLISTED") ||
                  *header_privacy == "UNLISTED";
  else if (privacy_icon)
    is_unlisted = *privacy_icon == "PRIVACY_UNLISTED";
  else
    is_unlisted = micro_bool("unlisted");
  std::optional<bool> needs_sub, needs_prem;
  if (has("AVAILABILITY_SUBSCRIPTION")) needs_sub = true;
  if (has("AVAILABILITY_PREMIUM")) needs_prem = true;
  if (auto a = youtube_availability(is_private, needs_prem, needs_sub,
                                    false, is_unlisted))
    return a;
  if (has("AVAILABILITY_PUBLIC") ||
      (header_privacy && *header_privacy == "PUBLIC") ||
      (privacy_icon && *privacy_icon == "PRIVACY_PUBLIC") ||
      micro_bool("noindex") == std::optional<bool>(false))
    return std::string("public");
  return std::nullopt;
}

std::vector<Value> youtube_rich_grid_entries(const Value& contents,
                                             bool approximate_date,
                                             long long now) {
  std::vector<Value> out;
  if (!contents.is_array()) return out;
  for (const auto& content : contents.as_array()) {
    const Value* renderer = dig(&content,
        {"richItemRenderer", "content", "videoRenderer"});
    if (!renderer || !renderer->is_object()) continue;
    if (auto entry = youtube_video_entry(*renderer, approximate_date,
                                         now))
      out.push_back(*entry);
  }
  return out;
}

std::vector<Value> youtube_shelf_entries_from_content(
    const Value& shelf_renderer, bool approximate_date, long long now) {
  std::vector<Value> out;
  const Value* content = shelf_renderer.find("content");
  if (!content || !content->is_object()) return out;
  const Value* renderer = content->find("gridRenderer");
  if (!renderer) renderer = content->find("expandedShelfContentsRenderer");
  if (renderer && renderer->is_object())
    return youtube_grid_entries(*renderer, approximate_date, now);
  return out;
}

std::optional<Value> youtube_extract_notification_renderer(
    const Value& notification, bool approximate_date, long long now) {
  if (!notification.is_object()) return std::nullopt;
  std::string video_id = digs(notification,
      {"navigationEndpoint", "watchEndpoint", "videoId"});
  std::string url = "https://www.youtube.com/watch?v=" + video_id;
  std::optional<std::string> channel_id;
  if (video_id.empty()) {
    const Value* browse = dig(&notification,
        {"navigationEndpoint", "browseEndpoint"});
    if (browse && browse->is_object()) {
      channel_id = youtube_ucid_or_none(browse->get_string("browseId"));
      std::string canonical = browse->get_string("canonicalBaseUrl");
      std::string post_id;
      size_t pos = canonical.find("/post/");
      if (pos != std::string::npos)
        post_id = canonical.substr(pos + 6);
      if (!channel_id || post_id.empty()) return std::nullopt;
      url = "https://www.youtube.com/channel/" + *channel_id +
            "/community?lb=" + post_id;
    } else {
      return std::nullopt;
    }
  }
  std::optional<std::string> channel;
  if (const Value* items = dig(&notification,
          {"contextualMenu", "menuRenderer", "items"});
      items && items->is_array() && items->as_array().size() > 1) {
    const Value* runs = dig(&items->as_array()[1],
        {"menuServiceItemRenderer", "text", "runs"});
    if (runs && runs->is_array() && runs->as_array().size() > 1) {
      std::string text = runs->as_array()[1].get_string("text");
      if (!text.empty()) channel = text;
    }
  }
  auto title_text = youtube_get_text(notification, {{"shortMessage"}});
  std::optional<std::string> title;
  if (title_text) {
    std::string clean;
    for (size_t i = 0; i < title_text->size();) {
      if (title_text->compare(i, 2, "\xc2\xad") == 0) { i += 2; continue; }
      clean += (*title_text)[i++];
    }
    std::string prefix = channel.value_or("");
    size_t pos = clean.find(prefix);
    if (pos != std::string::npos) {
      size_t colon = clean.find(": ", pos + prefix.size());
      if (colon != std::string::npos)
        title = clean.substr(colon + 2);
    }
  }
  std::optional<long long> timestamp;
  if (approximate_date) {
    if (auto sent = youtube_get_text(notification, {{"sentTimeText"}}))
      timestamp = youtube_parse_time_text(*sent, now);
  }
  Value entry = Value::object({});
  entry.set("_type", Value("url"));
  entry.set("url", Value(url));
  entry.set("ie_key", Value(video_id.empty() ? "YoutubeTab" : "Youtube"));
  entry.set("video_id",
            video_id.empty() ? Value() : Value(video_id));
  entry.set("title", title ? Value(*title) : Value());
  entry.set("channel_id",
            channel_id ? Value(*channel_id) : Value());
  entry.set("channel", channel ? Value(*channel) : Value());
  entry.set("uploader", channel ? Value(*channel) : Value());
  entry.set("thumbnails", youtube_extract_thumbnails(
                              notification, {{"videoThumbnail"}}));
  entry.set("timestamp",
            timestamp ? Value(static_cast<double>(*timestamp))
                      : Value());
  return entry;
}

std::vector<Value> youtube_extract_notification_menu(
    const Value& response, std::optional<Value>* continuation,
    bool approximate_date, long long now) {
  std::vector<Value> out;
  if (continuation) *continuation = std::nullopt;
  const Value* list = nullptr;
  if (const Value* actions = response.find("actions");
      actions && actions->is_array() && !actions->as_array().empty()) {
    list = dig(&actions->as_array()[0],
        {"openPopupAction", "popup", "multiPageMenuRenderer",
         "sections"});
    if (list && list->is_array() && !list->as_array().empty())
      list = dig(&list->as_array()[0],
          {"multiPageMenuNotificationSectionRenderer", "items"});
    else
      list = dig(&actions->as_array()[0],
          {"appendContinuationItemsAction", "continuationItems"});
  }
  if (!list || !list->is_array()) return out;
  for (const auto& item : list->as_array()) {
    if (const Value* renderer = item.find("notificationRenderer")) {
      if (auto entry = youtube_extract_notification_renderer(
              *renderer, approximate_date, now))
        out.push_back(*entry);
    }
    if (const Value* cont = item.find("continuationItemRenderer");
        cont && continuation)
      *continuation = *cont;
  }
  return out;
}

namespace {
// traverse_obj(root, ('header', ..., key)) approximations: DFS in
// object order, collecting every value stored under key.
void collect_key(const Value& v, const std::string& key,
                 std::vector<const Value*>& out) {
  if (v.is_array()) {
    for (auto& e : v.as_array()) collect_key(e, key, out);
  } else if (v.is_object()) {
    for (auto& [k, val] : v.as_object()) {
      if (k == key) out.push_back(&val);
      collect_key(val, key, out);
    }
  }
}
std::vector<const Value*> collect_key(const Value& v,
                                      const std::string& key) {
  std::vector<const Value*> out;
  collect_key(v, key, out);
  return out;
}
// shlex.split (posix) for channel keywords.
std::vector<std::string> shlex_split(const std::string& text) {
  std::vector<std::string> out;
  std::string cur;
  bool in_token = false;
  char quote = 0;
  for (size_t i = 0; i < text.size(); ++i) {
    char c = text[i];
    if (quote) {
      if (c == quote) quote = 0;
      else if (c == '\\' && quote == '"' && i + 1 < text.size() &&
               (text[i + 1] == '"' || text[i + 1] == '\\'))
        cur += text[++i];
      else cur += c;
    } else if (c == '\'' || c == '"') {
      quote = c;
      in_token = true;
    } else if (c == '\\' && i + 1 < text.size()) {
      cur += text[++i];
      in_token = true;
    } else if (std::isspace((unsigned char)c)) {
      if (in_token) { out.push_back(cur); cur.clear(); in_token = false; }
    } else {
      cur += c;
      in_token = true;
    }
  }
  if (in_token) out.push_back(cur);
  return out;
}
void append_thumbs(Value& dst, const Value& src) {
  if (!src.is_array()) return;
  for (auto& t : src.as_array()) dst.as_array().push_back(t);
}
}  // namespace

Value youtube_extract_metadata_from_tabs(const std::string& item_id,
                                         const Value& data,
                                         long long now) {
  if (now == 0) now = (long long)std::time(nullptr);
  Value info = Value::object({});
  info.set("id", Value(item_id));
  const Value* metadata = dig(&data, {"metadata", "channelMetadataRenderer"});
  bool is_channel = metadata && metadata->is_object();
  std::optional<std::string> channel, channel_id;
  if (is_channel) {
    channel_id = youtube_ucid_or_none(metadata->get_string("externalId"));
    if (!channel_id)
      channel_id = youtube_ucid_from_url(metadata->get_string("channelUrl"));
    if (auto t = metadata->find("title"); t && t->is_string())
      channel = t->as_string();
    if (channel_id) info.set("id", Value(*channel_id));
  } else {
    metadata = dig(&data, {"metadata", "playlistMetadataRenderer"});
    if (!metadata || !metadata->is_object()) metadata = nullptr;
  }
  const Value* header = data.find("header");
  Value empty_obj = Value::object({});
  const Value& header_v = header ? *header : empty_obj;
  const Value* page_header = dig(&data, {"header", "pageHeaderRenderer",
                                         "content", "pageHeaderViewModel"});
  if (page_header && !page_header->is_object()) page_header = nullptr;

  // Thumbnails: (primary or playlist) + avatar(+uncropped) +
  // banners(preference -10, +uncropped -5).
  Value avatar_thumbs = metadata
      ? youtube_extract_thumbnails(*metadata, {{"avatar"}})
      : Value::array({});
  if (!avatar_thumbs.as_array().empty()) {
    if (auto uncropped = youtube_get_uncropped(
            avatar_thumbs.as_array()[0].get_string("url"))) {
      Value t = Value::object({});
      t.set("url", Value(*uncropped));
      t.set("id", Value("avatar_uncropped"));
      t.set("preference", Value(1LL));
      avatar_thumbs.as_array().push_back(t);
    }
  }
  Value banners = Value::array({});
  for (auto key : {"banner", "mobileBanner", "tvBanner"})
    for (auto* b : collect_key(header_v, key)) {
      Value thumbs = youtube_extract_thumbnails(*b);
      for (auto& t : thumbs.as_array()) {
        t.set("preference", Value(-10LL));
        banners.as_array().push_back(t);
      }
    }
  if (banners.as_array().empty() && page_header) {
    banners = youtube_extract_thumbnails(
        *page_header,
        {{"banner", "imageBannerViewModel", "image"}}, "sources");
    for (auto& t : banners.as_array()) t.set("preference", Value(-10LL));
  }
  if (!banners.as_array().empty()) {
    if (auto uncropped = youtube_get_uncropped(
            banners.as_array()[0].get_string("url"))) {
      Value t = Value::object({});
      t.set("url", Value(*uncropped));
      t.set("id", Value("banner_uncropped"));
      t.set("preference", Value(-5LL));
      banners.as_array().push_back(t);
    }
  }
  auto sidebar_primary = youtube_extract_sidebar_info_renderer(
      data, "playlistSidebarPrimaryInfoRenderer");
  const Value* playlist_header =
      dig(&data, {"header", "playlistHeaderRenderer"});
  if (playlist_header && !playlist_header->is_object())
    playlist_header = nullptr;
  Value primary_thumbs = Value::array({});
  if (sidebar_primary)
    primary_thumbs = youtube_extract_thumbnails(
        *sidebar_primary,
        {{"thumbnailRenderer", "playlistVideoThumbnailRenderer",
          "thumbnail"},
         {"thumbnailRenderer", "playlistCustomThumbnailRenderer",
          "thumbnail"}});
  Value playlist_thumbs = playlist_header
      ? youtube_extract_thumbnails(
            *playlist_header,
            {{"playlistHeaderBanner", "heroPlaylistThumbnailRenderer",
              "thumbnail"}})
      : Value::array({});
  Value thumbnails = Value::array({});
  append_thumbs(thumbnails, primary_thumbs.as_array().empty()
                                ? playlist_thumbs : primary_thumbs);
  append_thumbs(thumbnails, avatar_thumbs);
  append_thumbs(thumbnails, banners);

  // channel_follower_count: header subscriberCountText, 0 counts as
  // missing upstream (`or`), then page-header "... subscribers".
  std::optional<long long> follower;
  for (auto* v : collect_key(header_v, "subscriberCountText")) {
    follower = youtube_get_count(*v);
    if (follower) break;
  }
  if (!follower || *follower == 0) {
    follower = std::nullopt;
    if (page_header)
      for (auto* part : collect_key(*page_header, "metadataParts"))
        if (part->is_array())
          for (auto& item : part->as_array()) {
            std::string content = digs(item, {"text", "content"});
            if (content.find("subscribers") != std::string::npos)
              if (auto c = parse_count(content)) follower = c;
          }
    if (!follower && page_header) {
      std::vector<std::string> contents;
      collect_str(*page_header, "content", contents);
      for (auto& c : contents)
        if (lower(c).find("subscribers") != std::string::npos) {
          follower = parse_count(c);
          if (follower) break;
        }
    }
  }

  std::string title;
  if (metadata) title = metadata->get_string("title");
  if (title.empty()) {
    if (auto hashtag = youtube_get_text(
            data, {{"header", "hashtagHeaderRenderer", "hashtag"}}))
      title = *hashtag;
  }
  if (title.empty()) title = info.get_string("id");
  info.set("title", Value(title));
  auto availability = youtube_extract_availability(data);
  info.set("availability",
           availability ? Value(*availability) : Value());
  info.set("channel_follower_count", opt_num(follower));
  // description: '' when a metadata renderer exists, else null.
  if (metadata) {
    auto d = metadata->find("description");
    info.set("description",
             d && d->is_string() ? Value(d->as_string()) : Value(""));
  } else {
    info.set("description", Value());
  }
  Value tags = Value::array({});
  if (const Value* t = dig(&data,
          {"microformat", "microformatDataRenderer", "tags"});
      t && t->is_array())
    for (auto& e : t->as_array())
      if (e.is_string()) tags.as_array().push_back(e);
  if (tags.as_array().empty() && metadata)
    for (auto& kw : shlex_split(metadata->get_string("keywords")))
      tags.as_array().push_back(Value(kw));
  info.set("tags", tags);
  info.set("thumbnails", thumbnails);

  std::optional<std::string> handle;
  if (metadata) {
    handle = youtube_handle_from_url(
        metadata->get_string("vanityChannelUrl"));
    if (!handle) {
      if (const Value* urls = metadata->find("ownerUrls");
          urls && urls->is_array()) {
        for (const auto& u : urls->as_array()) {
          if (u.is_string()) {
            handle = youtube_handle_from_url(u.as_string());
            if (handle) break;
          }
        }
      }
    }
  }
  if (!handle) {
    // header ... channelHandleText, string form only upstream
    // (handle_or_none on a {simpleText} dict yields None).
    for (auto* v : collect_key(header_v, "channelHandleText"))
      if (v->is_string() &&
          (handle = youtube_handle_or_none(v->as_string())))
        break;
  }
  if (handle) info.set("uploader_id", Value(*handle));

  bool verified = false;
  for (auto* b : collect_key(header_v, "badges")) {
    verified = youtube_has_badge(youtube_extract_badges(*b), "VERIFIED");
    break;  // get_all=False: first badges list only
  }
  if (!verified && page_header)
    for (auto* v : collect_key(*page_header, "imageName"))
      if (v->is_string() &&
          (v->as_string() == "CHECK_CIRCLE_FILLED" ||
           v->as_string() == "AUDIO_BADGE"))
        verified = true;
  if (verified) info.set("channel_is_verified", Value(true));

  // Playlist stats: [video count, view count, last updated].
  const Value* stats = nullptr;
  const Value* stat_roots[2] = {
      sidebar_primary ? &*sidebar_primary : nullptr, playlist_header};
  for (auto* root : stat_roots) {
    if (!root || stats) continue;
    for (auto key : {"stats", "briefStats", "numVideosText"})
      if (auto v = root->find(key)) { stats = v; break; }
  }
  auto stats_text = [&](size_t i) -> std::optional<std::string> {
    if (stats && stats->is_array() && i < stats->as_array().size())
      return youtube_get_text(stats->as_array()[i]);
    return std::nullopt;
  };
  auto stats_count = [&](size_t i) -> std::optional<long long> {
    if (stats && stats->is_array() && i < stats->as_array().size())
      return youtube_get_count(stats->as_array()[i]);
    return std::nullopt;
  };
  auto byline_text = [&](size_t i) -> std::optional<std::string> {
    if (!playlist_header) return std::nullopt;
    auto byline = playlist_header->find("byline");
    if (byline && byline->is_array() && i < byline->as_array().size())
      return youtube_get_text(byline->as_array()[i],
                              {{"playlistBylineRenderer", "text"}});
    return std::nullopt;
  };
  auto byline_count = [&](size_t i) -> std::optional<long long> {
    if (!playlist_header) return std::nullopt;
    auto byline = playlist_header->find("byline");
    if (byline && byline->is_array() && i < byline->as_array().size())
      return youtube_get_count(byline->as_array()[i],
                               {{"playlistBylineRenderer", "text"}});
    return std::nullopt;
  };
  std::optional<std::string> modified;
  {
    auto text = stats_text(2);
    if (!text) text = byline_text(1);
    if (text)
      if (auto ts = youtube_parse_time_text(*text, now))
        modified = strftime_or_none(*ts);
  }
  info.set("modified_date", opt_str(modified));
  auto view_count = stats_count(1);
  if (!view_count && playlist_header)
    view_count = youtube_get_count(*playlist_header,
                                   {{"viewCountText"}});
  if (!view_count)
    for (auto* about :
         collect_key(data, "channelAboutFullMetadataRenderer")) {
      view_count = youtube_get_count(*about, {{"viewCountText"}});
      if (view_count) break;
    }
  info.set("view_count", opt_num(view_count));
  auto playlist_count = stats_count(0);
  if (!playlist_count) playlist_count = byline_count(0);
  info.set("playlist_count", opt_num(playlist_count));

  if (!channel_id) {
    const Value* owner = playlist_header
        ? playlist_header->find("ownerText") : nullptr;
    Value sidebar_owner;
    if (!owner) {
      if (auto secondary = youtube_extract_sidebar_info_renderer(
              data, "playlistSidebarSecondaryInfoRenderer")) {
        if (auto t = dig(&*secondary, {"videoOwner",
                                       "videoOwnerRenderer", "title"}))
          sidebar_owner = *t;
      }
      if (sidebar_owner.is_object()) owner = &sidebar_owner;
    }
    std::optional<std::string> owner_text;
    std::string browse_id, canonical;
    if (owner && owner->is_object()) {
      owner_text = youtube_get_text(*owner);
      if (auto runs = owner->find("runs");
          runs && runs->is_array() && !runs->as_array().empty()) {
        browse_id = digs(runs->as_array()[0],
                         {"navigationEndpoint", "browseEndpoint",
                          "browseId"});
        canonical = digs(runs->as_array()[0],
                         {"navigationEndpoint", "browseEndpoint",
                          "canonicalBaseUrl"});
      }
    }
    channel = owner_text;
    if (owner_text) {
      // ^by (.+) and \d+ others?$
      const std::string& t = *owner_text;
      if (t.rfind("by ", 0) == 0) {
        for (auto suffix : {" others", " other"}) {
          std::string suf = suffix;
          if (t.size() > suf.size() &&
              t.compare(t.size() - suf.size(), suf.size(), suf) == 0) {
            std::string head = t.substr(0, t.size() - suf.size());
            size_t sp = head.rfind(' ');
            if (sp != std::string::npos &&
                head.find_first_not_of("0123456789", sp + 1) ==
                    std::string::npos &&
                head.compare(sp >= 4 ? sp - 4 : 0, 4, " and") == 0 &&
                sp > 7)
              channel = head.substr(3, sp - 7);
          }
        }
      }
    }
    channel_id = youtube_ucid_or_none(browse_id);
    handle = youtube_handle_from_url(
        join_url("https://www.youtube.com", canonical));
    info.set("uploader_id", opt_str(handle));
  }
  info.set("channel", opt_str(channel));
  info.set("channel_id", opt_str(channel_id));
  info.set("uploader", opt_str(channel));
  info.set("channel_url",
           channel_id
               ? Value("https://www.youtube.com/channel/" + *channel_id)
               : Value());
  info.set("uploader_url",
           handle ? Value("https://www.youtube.com/" + *handle)
                  : Value());
  return info;
}

Value youtube_smuggle_info(Value info, Value smuggled_data) {
  std::string type = info.get_string("_type");
  if (type != "url" && type != "url_transparent") return info;
  if (!smuggled_data.is_object()) return info;
  std::string url = info.get_string("url");
  if (smuggled_data.get_bool("is_music_url")) {
    for (const char* host : {"www.youtube.com", "music.youtube.com"}) {
      std::string prefix = std::string("https://") + host;
      if (url.rfind(prefix, 0) == 0) {
        smuggled_data.erase("is_music_url");
        url = "https://music.youtube.com" + url.substr(prefix.size());
        break;
      }
    }
  }
  if (!smuggled_data.as_object().empty())
    url = smuggle_url(url, smuggled_data);
  info.set("url", Value(url));
  return info;
}

Value youtube_empty_playlist(const std::string& item_id,
                             const Value& data, long long now) {
  Value result = youtube_extract_metadata_from_tabs(item_id, data, now);
  if (!result.is_object()) result = Value::object({});
  result.set("_type", Value("playlist"));
  result.set("id", Value(item_id));
  result.set("entries", Value(Value::Array{}));
  return result;
}

Value youtube_search_request_data(const std::string& query,
                                  const std::string& params) {
  Value data = Value::object({{"query", Value(query)}});
  if (!params.empty()) data.set("params", Value(params));
  return data;
}

std::vector<Value> youtube_search_entries_from_response(
    const Value& response, std::optional<Value>& continuation,
    bool approximate_date, long long now) {
  // _search_results content_keys, in upstream order. traverse_obj
  // returns the first path with a valid (non-empty) result;
  // variadic() wraps a dict/scalar result as a single content.
  const Value* contents = nullptr;
  auto pick = [&](const Value* v) {
    if (!contents && v && v->truthy()) contents = v;
  };
  pick(dig(&response, {"contents", "twoColumnSearchResultsRenderer",
                       "primaryContents", "sectionListRenderer",
                       "contents"}));
  if (const Value* cmds = response.find("onResponseReceivedCommands");
      cmds && cmds->is_array() && !cmds->as_array().empty())
    pick(dig(&cmds->as_array()[0],
             {"appendContinuationItemsAction", "continuationItems"}));
  if (const Value* tabs = dig(&response, {"contents",
                                          "tabbedSearchResultsRenderer",
                                          "tabs"});
      tabs && tabs->is_array() && !tabs->as_array().empty())
    pick(dig(&tabs->as_array()[0],
             {"tabRenderer", "content", "sectionListRenderer",
              "contents"}));
  pick(response.find("continuationContents"));
  Value parent = Value::object({});
  if (contents && contents->is_array())
    parent.set("contents", *contents);
  else if (contents)
    parent.set("contents", Value::array({*contents}));
  else
    parent.set("contents", Value::array({}));
  return youtube_extract_entries(parent, continuation,
                                 approximate_date, now);
}

bool youtube_is_playlist_data(const Value& data) {
  auto has = [&](const char* a, const char* b) {
    const Value* first = data.find(a);
    return first && first->find(b);
  };
  return has("metadata", "playlistMetadataRenderer") ||
         has("header", "playlistHeaderRenderer");
}

Value youtube_reload_unavailable_query(const std::string& item_id) {
  return Value::object({{"params", Value("wgYCCAA=")},
                        {"browseId", Value("VL" + item_id)}});
}

std::string youtube_playlist_authcheck_message(bool has_ytcfg,
                                               bool authenticated) {
  if (has_ytcfg || !authenticated) return {};
  return "Playlists that require authentication may not extract "
         "correctly without a successful webpage download";
}

std::string youtube_tabs_title(const Value& metadata,
                               const Value& selected_tab) {
  std::string title = metadata.get_string("title");
  for (const char* key : {"title", "expandedText"}) {
    std::string value = selected_tab.get_string(key);
    if (!value.empty()) title += " - " + value;
  }
  return title;
}

std::string youtube_tab_endpoint_name(const Value& resolve_response) {
  const Value* endpoint = resolve_response.find("endpoint");
  if (!endpoint) return {};
  if (endpoint->find("browseEndpoint")) return "browse";
  if (endpoint->find("watchEndpoint")) return "next";
  return {};
}

int youtube_inline_playlist_start(
    const std::vector<std::string>& ids, const std::string& last_id) {
  for (size_t i = 0; i < ids.size(); ++i)
    if (ids[i] == last_id) return static_cast<int>(i) + 1;
  return 0;
}

Value youtube_inline_playlist_query(const Value& playlist,
                                    const std::string& playlist_id,
                                    const std::string& last_id,
                                    long long video_count) {
  const Value* watch = nullptr;
  if (const Value* contents = playlist.find("contents");
      contents && contents->is_array() && !contents->as_array().empty()) {
    const Value& last = contents->as_array().back();
    if (const Value* renderer = last.find("playlistPanelVideoRenderer"))
      if (const Value* endpoint = renderer->find("navigationEndpoint"))
        watch = endpoint->find("watchEndpoint");
  }
  std::string video_id = last_id;
  std::string params = "OAE%3D";
  Value index = Value(video_count);
  if (watch) {
    if (std::string v = watch->get_string("videoId"); !v.empty())
      video_id = v;
    if (std::string p = watch->get_string("params"); !p.empty())
      params = p;
    if (const Value* i = watch->find("index"); i && i->truthy())
      index = *i;
  }
  return Value::object({{"playlistId", Value(playlist_id)},
                        {"videoId", Value(video_id)},
                        {"index", index},
                        {"params", Value(params)}});
}

Value youtube_notification_menu_query(
    const std::optional<Value>& continuation) {
  if (continuation) {
    if (const Value* endpoint = continuation->find("continuationEndpoint"))
      if (const Value* menu = endpoint->find("getNotificationMenuEndpoint"))
        if (std::string ctoken = menu->get_string("ctoken");
            !ctoken.empty())
          return Value::object({{"ctoken", Value(ctoken)}});
  }
  return Value::object({});
}
}  // namespace ytdlp
