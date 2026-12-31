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
  // visitorData / dataSyncId (oracle: yt-dlp 2026.12.12
  // _base.py, 13 cases executed against the pinned tree)
  {
    Value vd1 = obj({{"VISITOR_DATA", Value("vd1")}});
    CHECK_EQ(youtube_extract_visitor_data({vd1}).value_or(""),
             "vd1");
    Value vd2 = obj({{"INNERTUBE_CONTEXT",
        obj({{"client", obj(
            {{"visitorData", Value("vd2")}})}})}});
    CHECK_EQ(youtube_extract_visitor_data({vd2}).value_or(""),
             "vd2");
    Value vd3 = obj({{"responseContext", obj(
        {{"visitorData", Value("vd3")}})}});
    CHECK_EQ(youtube_extract_visitor_data({vd3}).value_or(""),
             "vd3");
    Value empty = obj({});
    Value vd4 = obj({{"VISITOR_DATA", Value("vd4")}});
    CHECK_EQ(
        youtube_extract_visitor_data({empty, vd4}).value_or(""),
        "vd4");
    CHECK(!youtube_extract_visitor_data({empty}).has_value());
    // Pattern priority across args (upstream get_first): a later
    // arg's VISITOR_DATA beats an earlier arg's responseContext.
    CHECK_EQ(
        youtube_extract_visitor_data({vd3, vd1}).value_or(""),
        "vd1");
    Value ds1 = obj({{"DATASYNC_ID", Value("a||b")}});
    CHECK_EQ(youtube_extract_data_sync_id({ds1}).value_or(""),
             "a||b");
    auto p1 = youtube_parse_data_sync_id("a||b");
    CHECK_EQ(p1.first.value_or(""), "a");
    CHECK_EQ(p1.second.value_or(""), "b");
    auto p2 = youtube_parse_data_sync_id("a||");
    CHECK(!p2.first.has_value());
    CHECK_EQ(p2.second.value_or(""), "a");
    auto p3 = youtube_parse_data_sync_id(std::nullopt);
    CHECK(!p3.first.has_value() && !p3.second.has_value());
    Value d1 = obj(
        {{"DELEGATED_SESSION_ID", Value("d1")}});
    CHECK_EQ(
        youtube_extract_delegated_session_id({d1}).value_or(""),
        "d1");
    Value u1 = obj({{"USER_SESSION_ID", Value("u1")}});
    CHECK_EQ(youtube_extract_user_session_id({u1}).value_or(""),
             "u1");
    CHECK_EQ(
        youtube_extract_delegated_session_id({ds1}).value_or(""),
        "a");
    CHECK_EQ(youtube_extract_user_session_id({ds1}).value_or(""),
             "b");
  }
  {
    // extractor-args override + X-Goog-Visitor-Id header
    Value params = parse_json(
        "{\"extractor_args\":{\"youtube\":"
        "{\"visitor_data\":[\"OVERRIDE\"],"
        "\"data_sync_id\":[\"x||y\"]}}}");
    Value vd = obj({{"VISITOR_DATA", Value("fromcfg")}});
    CHECK_EQ(youtube_resolve_visitor_data(params, {vd})
                 .value_or(""),
             "OVERRIDE");
    CHECK_EQ(youtube_resolve_data_sync_id(params, {vd})
                 .value_or(""),
             "x||y");
    Value no_params = obj({});
    CHECK_EQ(youtube_resolve_visitor_data(no_params, {vd})
                 .value_or(""),
             "fromcfg");
    auto hdr = youtube_visitor_id_header(params, vd, std::nullopt);
    CHECK(hdr && hdr->first == "X-Goog-Visitor-Id" &&
          hdr->second == "OVERRIDE");
    auto hdr2 = youtube_visitor_id_header(no_params, vd,
                                          std::string("EXPLICIT"));
    CHECK(hdr2 && hdr2->second == "EXPLICIT");
    CHECK(!youtube_visitor_id_header(no_params, obj({}),
                                     std::nullopt)
               .has_value());
  }
  {
    Value ytcfg = parse_json(
        "{\"SESSION_INDEX\":\"2\","
        "\"INNERTUBE_CONTEXT\":{\"client\":"
        "{\"clientName\":\"WEB\","
        "\"clientVersion\":\"2.20260101\"}}}");
    CHECK_EQ(youtube_extract_session_index({obj({}), ytcfg})
                 .value_or(-1),
             2LL);
    CHECK_EQ(youtube_extract_client_name(ytcfg).value_or(""),
             "WEB");
    CHECK_EQ(youtube_extract_client_version(ytcfg).value_or(""),
             "2.20260101");
    Value params = parse_json(
        "{\"extractor_args\":{\"youtube\":"
        "{\"innertube_host\":[\"music.youtube.com\"]}}}");
    CHECK_EQ(youtube_select_api_hostname(
                 params, std::string("www.youtube.com"),
                 "www.youtube.com"),
             "music.youtube.com");
    CHECK_EQ(youtube_select_api_hostname(obj({}), std::nullopt,
                                         "www.youtube.com"),
             "www.youtube.com");
  }
  {
    Value ytcfg = parse_json(
        "{\"INNERTUBE_CONTEXT_CLIENT_NAME\":1,"
        "\"INNERTUBE_CONTEXT\":{\"client\":"
        "{\"clientVersion\":\"2.1\","
        "\"userAgent\":\"UA-TEST\","
        "\"visitorData\":\"VD\"}}}");
    auto h = youtube_generate_api_headers(
        obj({}), ytcfg, std::nullopt, "www.youtube.com");
    CHECK_EQ(h["X-YouTube-Client-Name"], "1");
    CHECK_EQ(h["X-YouTube-Client-Version"], "2.1");
    CHECK_EQ(h["Origin"], "https://www.youtube.com");
    CHECK_EQ(h["X-Goog-Visitor-Id"], "VD");
    CHECK_EQ(h["User-Agent"], "UA-TEST");
    auto h2 = youtube_generate_api_headers(
        obj({}), obj({}), std::nullopt, "www.youtube.com");
    CHECK_EQ(h2.size(), size_t(1));  // Origin only
  }
  {
    Value ytcfg = parse_json(
        "{\"INNERTUBE_CONTEXT\":{\"client\":"
        "{\"clientName\":\"WEB\",\"hl\":\"ja\"},"
        "\"request\":{}}}");
    Value ctx = youtube_extract_context(ytcfg, "");
    const Value* client = ctx.find("client");
    CHECK(client && client->get_string("hl") == "en" &&
          client->get_string("timeZone") == "UTC" &&
          client->get_number("utcOffsetMinutes") == 0 &&
          client->get_string("clientName") == "WEB");
    Value ctx2 = youtube_extract_context(obj({}), "ja");
    CHECK_EQ(ctx2.find("client")->get_string("hl"), "ja");
  }
  {
    Value fixed = youtube_fix_embedded_ytcfg(obj({}));
    CHECK_EQ(fixed.find("INNERTUBE_CONTEXT")
                 ->find("thirdParty")
                 ->get_string("embedUrl"),
             "https://www.reddit.com/");
    Value params = parse_json(
        "{\"extractor_args\":{\"youtube\":"
        "{\"webpage_skip\":[\"initial_data\"]}}}");
    auto skipped = youtube_skipped_webpage_data(params, "actual");
    CHECK(skipped.count("initial_data") &&
          !skipped.count("player_response"));
    auto skipped2 = youtube_skipped_webpage_data(params, "12345");
    CHECK(skipped2.count("player_response"));
    Value ytcfg = parse_json("{\"STS\":19876}");
    CHECK_EQ(youtube_extract_signature_timestamp(ytcfg, std::nullopt)
                 .value_or(0),
             19876LL);
    CHECK_EQ(youtube_extract_signature_timestamp(
                 ytcfg, std::string("20000"))
                 .value_or(0),
             20000LL);
  }
  {
    Value cfg = youtube_extract_ytcfg(
        "ytcfg.set({\"INNERTUBE_API_KEY\":\"k\",\"STS\":123});");
    CHECK_EQ(cfg.get_string("INNERTUBE_API_KEY"), "k");
    CHECK(youtube_extract_ytcfg("").as_object().empty());
    CHECK(youtube_extract_ytcfg("nope").as_object().empty());
    auto data = youtube_extract_yt_initial_data(
        "var ytInitialData = {\"contents\":{\"a\":1}};");
    CHECK(data && data->find("contents"));
    auto alt = youtube_extract_yt_initial_data(
        "<script id=\"yt-initial-data\">{\"x\":2}</script>");
    CHECK(alt && alt->find("x")->as_number() == 2);
    CHECK(!youtube_extract_yt_initial_data("nope").has_value());
  }
  {
    Value built = youtube_build_innertube_client(
        "web", parse_json("{\"INNERTUBE_CONTEXT\":{\"client\":{}}}"));
    CHECK_EQ(built.get_string("INNERTUBE_HOST"),
             "www.youtube.com");
    CHECK(built.get_bool("REQUIRE_JS_PLAYER"));
    CHECK_EQ(built.find("priority")->as_number(), 40.0);
    CHECK_EQ(built.find("INNERTUBE_CONTEXT")
                 ->find("client")
                 ->get_string("hl"),
             "en");
    Value tv = youtube_build_innertube_client(
        "tv_embedded", parse_json("{}"));
    CHECK_EQ(tv.find("priority")->as_number(), 50.0);
    CHECK(tv.find("INNERTUBE_CONTEXT")
              ->find("thirdParty"));
  }
  {
    CHECK_EQ(youtube_generate_audio_pivot_params("abc12345678"),
             "8gUrCikSJwoLYWJjMTIzNDU2NzgSC2FiYzEyMzQ1Njc4"
             "GgthYmMxMjM0NTY3OA%3D%3D");
    CHECK(youtube_supported_lang_code("ja"));
    CHECK(!youtube_supported_lang_code("xx"));
    Value params = parse_json(
        "{\"extractor_args\":{\"youtube\":{\"lang\":[\"ja\"]}}}");
    CHECK_EQ(youtube_preferred_lang(params).value_or(""), "ja");
    CHECK(!youtube_preferred_lang(parse_json("{}")).has_value());
  }
  {
    auto report = youtube_report_alerts(
        {{"INFO", "hello"}, {"ERROR", "bad"}, {"ERROR", "worse"}});
    CHECK_EQ(report.warnings.size(), size_t(2));
    CHECK_EQ(report.error.value_or(""), "YouTube said: worse");
    auto ignored = youtube_report_alerts(
        {{"WARNING",
          "Unavailable videos will be hidden during playback"}});
    CHECK(ignored.warnings.empty() && !ignored.error);
    auto nonfatal = youtube_report_alerts({{"ERROR", "bad"}}, false);
    CHECK_EQ(nonfatal.warnings.size(), size_t(1));
    CHECK(!nonfatal.error);
  }
  {
    CHECK(!youtube_get_innertube_host("web").empty());
    Value safe = youtube_ytcfg_get_safe(
        parse_json("{}"), {"INNERTUBE_HOST"});
    CHECK(!safe.as_string().empty());
    Value direct = youtube_ytcfg_get_safe(
        parse_json("{\"INNERTUBE_HOST\":\"example.test\"}"),
        {"INNERTUBE_HOST"});
    CHECK_EQ(direct.as_string(), "example.test");
  }
  {
    CHECK(youtube_login_required(true, false));
    CHECK(!youtube_login_required(true, true));
    CHECK(youtube_skip_webpage({"webpage"}));
    CHECK(!youtube_skip_webpage({"authcheck"}));
  }
  {
    CHECK(youtube_should_set_consent(false, ""));
    CHECK(!youtube_should_set_consent(true, ""));
    CHECK(!youtube_should_set_consent(false, "XYZ"));
    CHECK_EQ(youtube_pref_cookie_value("f1=1", "ja"),
             "f1=1&hl=ja&tz=UTC");
  }
  {
    CHECK(youtube_has_auth_cookies({"LOGIN_INFO", "SAPISID"}));
    CHECK(!youtube_has_auth_cookies({"SAPISID"}));
    CHECK(!youtube_has_auth_cookies({"LOGIN_INFO"}));
  }
  CHECK(youtube_login_hint("Use --cookies").find("exporting") !=
        std::string::npos);
  return test_finish("test_youtube_base");
}
