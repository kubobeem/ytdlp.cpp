// Tests for youtube_base.cpp; expected values cross-checked against
// yt_dlp/extractor/youtube/_base.py (oracle run 2026-12-25).
#include "youtube_base.hpp"
#include <string>
#include "test_common.hpp"
using namespace ytdlp;
static Value obj(std::initializer_list<std::pair<std::string, Value>> kv) {
  return Value::object(kv);
}
int main() {
  // client names (oracle-verified)
  CHECK_EQ(youtube_short_client_name("web"), std::string("WEB"));
  CHECK_EQ(youtube_short_client_name("web_embedded"), std::string("WEB-E"));
  CHECK_EQ(youtube_short_client_name("android_vr"), std::string("ANDR-V"));
  CHECK_EQ(youtube_short_client_name("tv_embedded.web"), std::string("TV-E"));
  auto sp = youtube_split_innertube_client("ios_music");
  CHECK_EQ(sp.base, std::string("ios"));
  CHECK(sp.variant && *sp.variant == "music");
  sp = youtube_split_innertube_client("mweb");
  CHECK(!sp.variant);

  // ucid / handle
  CHECK(youtube_ucid_or_none("UC1234567890123456789012").has_value());
  CHECK(!youtube_ucid_or_none("UC123").has_value());
  CHECK(!youtube_ucid_or_none("XX1234567890123456789012").has_value());
  CHECK(youtube_handle_or_none("@foo.bar-1").has_value());
  CHECK(!youtube_handle_or_none("@ab").has_value());
  CHECK(!youtube_handle_or_none("foo").has_value());
  CHECK_EQ(youtube_handle_from_url("https://www.youtube.com/@foo/videos")
               .value_or(""),
           std::string("@foo"));
  CHECK_EQ(youtube_ucid_from_url("/UC1234567890123456789012/videos")
               .value_or(""),
           std::string("UC1234567890123456789012"));
  CHECK(youtube_is_music_url("https://music.youtube.com/watch?v=x"));
  CHECK(youtube_is_music_url("music.youtube.com/"));
  CHECK(!youtube_is_music_url("https://www.youtube.com/"));

  // _get_text / _get_count
  CHECK_EQ(youtube_get_text(obj({{"simpleText", Value("hi")}})).value_or(""),
           std::string("hi"));
  Value runs = obj({{"runs", Value::array({obj({{"text", Value("a")}}),
                                           obj({{"text", Value("b")}})})}});
  CHECK_EQ(youtube_get_text(runs).value_or(""), std::string("ab"));
  CHECK_EQ(youtube_get_text(runs, {}, 1).value_or(""), std::string("a"));
  CHECK_EQ(youtube_get_count(obj({{"simpleText", Value("No views")}}))
               .value_or(-1),
           0LL);
  CHECK_EQ(youtube_get_count(obj({{"simpleText", Value("1.2M views")}}))
               .value_or(-1),
           1200000LL);
  CHECK_EQ(youtube_get_count(obj({{"simpleText", Value("1,234")}}))
               .value_or(-1),
           1234LL);

  // thumbnails: maxresdefault query stripped, bad url dropped
  Value thumbs = youtube_extract_thumbnails(obj(
      {{"thumbnails",
        Value::array(
            {obj({{"url", Value("https://i.ytimg.com/vi/x/"
                                "maxresdefault.jpg?sqp=1")},
                  {"width", Value(1280)},
                  {"height", Value(720)}}),
             obj({{"url", Value("notaurl")}})})}}));
  CHECK_EQ(thumbs.as_array().size(), 1u);
  CHECK_EQ(thumbs.as_array()[0].get_string("url"),
           std::string("https://i.ytimg.com/vi/x/maxresdefault.jpg"));
  CHECK_EQ(thumbs.as_array()[0].get_number("width"), 1280.0);

  // badges
  Value badge_list = parse_json(R"([
    {"metadataBadgeRenderer":{"icon":{"iconType":"CHECK_CIRCLE_THICK"}}},
    {"metadataBadgeRenderer":{"style":"BADGE_STYLE_TYPE_LIVE_NOW"}},
    {"metadataBadgeRenderer":{"label":"Members only"}}])");
  auto badges = youtube_extract_badges(badge_list);
  CHECK_EQ(badges.size(), 3u);
  CHECK(youtube_has_badge(badges, "VERIFIED"));
  CHECK(youtube_has_badge(badges, "LIVE_NOW"));
  CHECK(youtube_has_badge(badges, "AVAILABILITY_SUBSCRIPTION"));

  // alerts
  Value data = parse_json(R"({"alerts":[{"alertRenderer":{"type":"ERROR","text":{"simpleText":"boom"}}}]})");
  auto alerts = youtube_extract_alerts(data);
  CHECK_EQ(alerts.size(), 1u);
  CHECK_EQ(alerts[0].second, std::string("boom"));

  // continuation
  Value renderer = parse_json(R"({"continuations":[{"nextContinuationData":{"continuation":"TOK","clickTrackingParams":"CTP"}}]})");
  auto q = youtube_extract_continuation(renderer);
  CHECK(q.has_value());
  CHECK_EQ(q->get_string("continuation"), std::string("TOK"));
  CHECK_EQ(q->find("clickTracking")->get_string("clickTrackingParams"),
           std::string("CTP"));
  Value ep = parse_json(R"({"commandExecutorCommand":{"commands":[{"continuationCommand":{"token":"T2"}}]}})");
  q = youtube_extract_continuation_ep_data(ep);
  CHECK(q.has_value());
  CHECK_EQ(q->get_string("continuation"), std::string("T2"));
  CHECK(!youtube_extract_continuation(Value::object({})).has_value());

  // relative time / parse_time_text (now fixed)
  const long long now = 1735689600;  // 2025-01-01T00:00:00Z
  CHECK_EQ(youtube_extract_relative_time("streamed 6 days ago", now)
               .value_or(-1),
           now - 6 * 86400);
  CHECK_EQ(youtube_extract_relative_time("5 seconds ago (edited)", now)
               .value_or(-1),
           now - 5);
  CHECK_EQ(youtube_extract_relative_time("8 yr ago", now).value_or(-1),
           1483228800LL);  // 2017-01-01
  CHECK_EQ(youtube_extract_relative_time("3 months ago", now).value_or(-1),
           1727740800LL);  // 2024-10-01
  CHECK(!youtube_extract_relative_time("no time here", now).has_value());
  CHECK_EQ(youtube_parse_time_text("Jan 5, 2024", now).value_or(-1),
           1704412800LL);
  CHECK_EQ(youtube_parse_time_text("2 hours ago", now).value_or(-1),
           now - 7200);
  return test_finish("test_youtube_base");
}
