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

  // badge precedence / label fallback (oracle 2026-12-31)
  auto one_badge = [](const char* json) {
    return youtube_extract_badges(parse_json(json));
  };
  CHECK_EQ(one_badge(R"([{"metadataBadgeRenderer":{"icon":{"iconType":"PRIVACY_PRIVATE"},"style":"BADGE_STYLE_TYPE_PREMIUM","label":"Premium"}}])")[0],
           std::string("AVAILABILITY_PRIVATE"));
  CHECK_EQ(one_badge(R"([{"metadataBadgeRenderer":{"icon":{"iconType":"UNKNOWN"},"style":"BADGE_STYLE_TYPE_MEMBERS_ONLY","label":"Premium"}}])")[0],
           std::string("AVAILABILITY_SUBSCRIPTION"));
  // empty label blocks tooltip fallback upstream
  CHECK(one_badge(R"([{"metadataBadgeRenderer":{"label":"","tooltip":"Premium"}}])").empty());
  CHECK_EQ(one_badge(R"([{"metadataBadgeRenderer":{"label":"Private members only premium"}}])")[0],
           std::string("AVAILABILITY_PRIVATE"));
  CHECK_EQ(one_badge(R"([{"metadataBadgeRenderer":{"accessibilityData":{"label":"Unlisted"},"tooltip":"Premium"}}])")[0],
           std::string("AVAILABILITY_UNLISTED"));
  CHECK(one_badge(R"([{"metadataBadgeRenderer":{"label":"New"}}])").empty());
  // nested badgeRenderer is not collected upstream
  CHECK(one_badge(R"([{"x":{"metadataBadgeRenderer":{"style":"BADGE_STYLE_TYPE_PREMIUM"}}}])").empty());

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
    CHECK_EQ(h2.size(), size_t(3));  // web defaults + Origin
    CHECK_EQ(h2["X-YouTube-Client-Name"], "1");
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
    // Oracle 2026-12-31 (yt-dlp 2026.12.12 extract_ytcfg /
    // extract_yt_initial_data, 43 cases): alt-script guards.
    // data-id / <scriptx / <script-foo / -id are not the alt
    // element upstream; extraction falls through to ytInitialData.
    for (const char* page :
         {"<script data-id=\"yt-initial-data\">{\"x\":2}</script>"
          "var ytInitialData={\"m\":1};",
          "<scriptx id=\"yt-initial-data\">{\"x\":2}</scriptx>"
          "var ytInitialData={\"m\":1};",
          "<script-foo id=\"yt-initial-data\">{\"x\":2}</script-foo>"
          "var ytInitialData={\"m\":1};",
          "<script -id=\"yt-initial-data\">{\"x\":2}</script>"
          "var ytInitialData={\"m\":1};"}) {
      auto r = youtube_extract_yt_initial_data(page);
      CHECK(r && r->find("m") && !r->find("x"));
    }
    CHECK(!youtube_extract_yt_initial_data(
               "<script data-id=\"yt-initial-data\">{\"x\":2}</script>")
               .has_value());
    // Forms upstream does accept as the alt element.
    for (const char* page :
         {"<script/id=\"yt-initial-data\">{\"x\":10}</script>",
          "<script .id=\"yt-initial-data\">{\"x\":11}</script>"
          "var ytInitialData={\"m\":1};",
          "<script\n id=\"yt-initial-data\">{\"x\":8}</script>"}) {
      auto r = youtube_extract_yt_initial_data(page);
      CHECK(r && r->find("x") && !r->find("m"));
    }
    // Empty/invalid alt object falls through (upstream falsy).
    for (const char* page :
         {"<script id=\"yt-initial-data\">{}</script>"
          "var ytInitialData={\"m\":1};",
          "<script id=\"yt-initial-data\">{bad}</script>"
          "var ytInitialData={\"m\":1};"}) {
      auto r = youtube_extract_yt_initial_data(page);
      CHECK(r && r->find("m"));
    }
    // Documented ytcfg superset: upstream ({.+?}, no DOTALL)
    // returns {} for both of these; see youtube_base.cpp.
    Value multi = youtube_extract_ytcfg(
        "ytcfg.set({\"a\":1,\n\"b\":2});");
    CHECK(multi.find("b") && multi.find("b")->as_number() == 2);
    Value instr = youtube_extract_ytcfg(
        "ytcfg.set({\"a\":\"});\"});");
    CHECK_EQ(instr.get_string("a"), "});");
  }
  {
    Value built = youtube_build_innertube_client(
        "web", parse_json("{\"INNERTUBE_CONTEXT\":{\"client\":{}}}"));
    CHECK_EQ(built.get_string("INNERTUBE_HOST"),
             "www.youtube.com");
    CHECK(built.get_bool("REQUIRE_JS_PLAYER"));
    CHECK_EQ(built.find("priority")->as_number(), 30.0);
    CHECK_EQ(built.find("INNERTUBE_CONTEXT")
                 ->find("client")
                 ->get_string("hl"),
             "en");
    Value tv = youtube_build_innertube_client(
        "tv_embedded", parse_json("{}"));
    CHECK_EQ(tv.find("priority")->as_number(), 40.0);
    CHECK(tv.find("INNERTUBE_CONTEXT")
              ->find("thirdParty"));
  }
  {
    // PO token policy table (oracle: upstream INNERTUBE_CLIENTS
    // after build_innertube_clients, 15 clients).
    using P = YoutubeStreamingProtocol;
    auto pol = [](bool r, bool rec, bool prem = false,
                  bool ptok = false) {
      return YoutubePoTokenPolicy{r, rec, prem, ptok};
    };
    auto web = youtube_client_po_token_policies("web");
    CHECK(web.gvs[P::Https] == pol(true, true, true));
    CHECK(web.gvs[P::Dash] == pol(true, true, true));
    CHECK(web.gvs[P::Hls] == pol(false, true));
    CHECK(web.player == pol(false, false));
    CHECK(web.subs == pol(false, false));
    for (const char* c :
         {"web_safari", "web_embedded", "web_music", "web_creator",
          "mweb"}) {
      auto p = youtube_client_po_token_policies(c);
      CHECK(p.gvs[P::Https] == pol(true, true, true));
      CHECK(p.gvs[P::Hls] == pol(false, true));
      CHECK(p.player == pol(false, false));
    }
    for (const char* c : {"android", "android_vr"}) {
      auto p = youtube_client_po_token_policies(c);
      CHECK(p.gvs[P::Https] == pol(true, true, false, true));
      CHECK(p.gvs[P::Dash] == pol(true, true, false, true));
      CHECK(p.gvs[P::Hls] == pol(false, true, false, true));
      CHECK(p.player == pol(false, true));
      CHECK(p.subs == pol(false, false));
    }
    auto ios = youtube_client_po_token_policies("ios");
    CHECK(ios.gvs[P::Https] == pol(true, true, false, true));
    CHECK(ios.gvs[P::Dash] == pol(false, false));
    CHECK(ios.gvs[P::Hls] == pol(true, true, false, true));
    CHECK(ios.player == pol(false, true));
    auto simply = youtube_client_po_token_policies("tv_simply");
    CHECK(simply.gvs[P::Https] == pol(true, true));
    CHECK(simply.gvs[P::Hls] == pol(false, true));
    for (const char* c : {"ios_producer", "visionos", "tv",
                          "tv_downgraded", "tv_samsung", "unknown"}) {
      auto p = youtube_client_po_token_policies(c);
      CHECK(p.gvs[P::Https] == pol(false, false));
      CHECK(p.gvs[P::Dash] == pol(false, false));
      CHECK(p.gvs[P::Hls] == pol(false, false));
      CHECK(p.player == pol(false, false));
      CHECK(p.subs == pol(false, false));
    }
    CHECK(youtube_gvs_po_token_policy("ios", P::Hls).required);
    CHECK_EQ(youtube_po_token_context_name(
                 YoutubePoTokenContext::Player),
             std::string("player"));
    CHECK_EQ(youtube_streaming_protocol_name(P::Dash),
             std::string("dash"));
    // Decision helpers.
    CHECK(youtube_gvs_pot_required(web.gvs[P::Https], false, false));
    CHECK(!youtube_gvs_pot_required(web.gvs[P::Https], true, false));
    CHECK(youtube_gvs_pot_required(web.gvs[P::Https], false, true));
    auto android = youtube_client_po_token_policies("android");
    CHECK(!youtube_gvs_pot_required(android.gvs[P::Https], false,
                                    true));
    CHECK(!youtube_subs_pot_required(web.subs, false, {}));
    CHECK(youtube_subs_pot_required(web.subs, false, {"xpe"}));
    CHECK(youtube_subs_pot_required(web.subs, true, {"xpv"}));
    CHECK(!youtube_subs_pot_required(pol(true, false, true), true,
                                     {}));
    CHECK(youtube_pot_fetch_required_arg(false, web.gvs[P::Hls]));
    CHECK(!youtube_pot_fetch_required_arg(false, web.player));
    CHECK(!youtube_fetch_pot_allowed("never", true));
    CHECK(!youtube_fetch_pot_allowed("auto", false));
    CHECK(youtube_fetch_pot_allowed("auto", true));
    CHECK(youtube_fetch_pot_allowed("always", false));
    CHECK(!youtube_fetch_pot_allowed("", false));
    CHECK(youtube_fetch_pot_allowed("bogus", true));
    // _fetch_po_token policy decision (oracle 2026.12.12:
    // never/auto/always/empty/bogus x required).
    using D = YoutubeFetchPotDecision;
    CHECK(youtube_fetch_po_token_policy("never", true).decision ==
          D::SkipNever);
    CHECK(youtube_fetch_po_token_policy("never", false).decision ==
          D::SkipNever);
    CHECK(youtube_fetch_po_token_policy("auto", true).decision ==
          D::Fetch);
    CHECK(youtube_fetch_po_token_policy("auto", false).decision ==
          D::SkipNotRequired);
    CHECK(youtube_fetch_po_token_policy("always", false).decision ==
          D::Fetch);
    CHECK_EQ(youtube_fetch_po_token_policy("", true).normalized,
             std::string("auto"));
    CHECK_EQ(youtube_fetch_po_token_policy("bogus", false).normalized,
             std::string("auto"));
    CHECK(youtube_fetch_po_token_policy("bogus", false).decision ==
          D::SkipNotRequired);
    // Case-sensitive like upstream gate (configuration_arg
    // lowercases before this point).
    CHECK_EQ(youtube_fetch_po_token_policy("NEVER", true).normalized,
             std::string("auto"));
    // Embedded in built client ytcfg.
    Value built = youtube_build_innertube_client(
        "android", parse_json("{}"));
    const Value* gvs = built.find("GVS_PO_TOKEN_POLICY");
    CHECK(gvs && gvs->find("https")->get_bool("required"));
    CHECK(gvs->find("https")
              ->get_bool("not_required_with_player_token"));
    CHECK(built.find("PLAYER_PO_TOKEN_POLICY")
              ->get_bool("recommended"));
    CHECK(!built.find("SUBS_PO_TOKEN_POLICY")->get_bool("required"));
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
  {
    // _download_ytcfg URL table (oracle 2026.12.12)
    CHECK_EQ(youtube_download_ytcfg_url("web", "v").value(),
             std::string("https://www.youtube.com"));
    CHECK_EQ(youtube_download_ytcfg_url("mweb", "v").value(),
             std::string("https://m.youtube.com"));
    CHECK_EQ(youtube_download_ytcfg_url("web_music", "v").value(),
             std::string("https://music.youtube.com"));
    CHECK_EQ(youtube_download_ytcfg_url("web_creator", "v").value(),
             std::string("https://studio.youtube.com"));
    CHECK_EQ(youtube_download_ytcfg_url("web_embedded", "VID").value(),
             std::string("https://www.youtube.com/embed/VID?html5=1"));
    CHECK_EQ(youtube_download_ytcfg_url("tv_samsung", "v").value(),
             std::string("https://www.youtube.com/tv"));
    CHECK(!youtube_download_ytcfg_url("ios", "v").has_value());
  }
  {
    CHECK(youtube_initialize_cookie_auth(true).passed_auth_cookies);
    CHECK(!youtube_initialize_cookie_auth(false).passed_auth_cookies);
    // _get_sid_cookies fallback (placeholder values only)
    auto sid = youtube_get_sid_cookies(
        {{"__Secure-3PAPISID", "P3"}, {"__Secure-1PAPISID", "P1"}});
    CHECK(sid.sapisid && *sid.sapisid == "P3");
    CHECK(sid.sapisid_1p && *sid.sapisid_1p == "P1");
    auto sid2 = youtube_get_sid_cookies(
        {{"SAPISID", "PS"}, {"__Secure-3PAPISID", "P3"}});
    CHECK(sid2.sapisid && *sid2.sapisid == "PS");
    // _make_sid_authorization (oracle, fixed timestamp/placeholder)
    CHECK_EQ(youtube_make_sid_authorization(
                 "SAPISIDHASH", "PLACEHOLDER_SID",
                 "https://www.youtube.com",
                 std::vector<std::pair<std::string, std::string>>{},
                 1700000000),
             std::string("SAPISIDHASH "
                         "1700000000_d8a0e728e2b867e3432e7993a551cf56c5537d18"));
    CHECK_EQ(youtube_make_sid_authorization(
                 "SAPISIDHASH", "PLACEHOLDER_SID",
                 "https://www.youtube.com",
                 std::vector<std::pair<std::string, std::string>>{
                     {"u", "USER1"}},
                 1700000000),
             std::string("SAPISIDHASH "
                         "1700000000_1c143d4f7c5d895b2da7b7debb1a9162a23123ac_u"));
    auto header = youtube_get_sid_authorization_header(
        {{"SAPISID", "PLACEHOLDER_SID"}}, "https://www.youtube.com",
        std::nullopt, 1700000000);
    CHECK(header && header->rfind("SAPISIDHASH ", 0) == 0);
    CHECK(!youtube_get_sid_authorization_header(
               {}, "https://www.youtube.com", std::nullopt, 1700000000)
               .has_value());
  }
  {
    auto headers = youtube_generate_cookie_auth_headers(
        std::string("PAGE1"), std::nullopt, std::string("AUTH"),
        "https://www.youtube.com", true);
    CHECK_EQ(headers["X-Goog-PageId"], std::string("PAGE1"));
    CHECK_EQ(headers["X-Goog-AuthUser"], std::string("0"));
    CHECK_EQ(headers["Authorization"], std::string("AUTH"));
    CHECK_EQ(headers["X-Youtube-Bootstrap-Logged-In"],
             std::string("true"));
    auto crlf = youtube_generate_cookie_auth_headers(
        std::string("P\r\nX-Evil: 1"), 2, std::string("A\r\nB"),
        "https://www.youtube.com", false);
    CHECK(crlf.find("X-Goog-PageId") == crlf.end());
    CHECK(crlf.find("Authorization") == crlf.end());
    CHECK_EQ(crlf["X-Goog-AuthUser"], std::string("2"));
  }
  {
    // _download_webpage_with_retries decision (upstream inversion:
    // 403/429 break out, other network errors retry)
    CHECK(youtube_download_should_retry(true, false, 0, {}));
    CHECK(!youtube_download_should_retry(true, true, 403, {}));
    CHECK(!youtube_download_should_retry(true, true, 429, {}));
    CHECK(youtube_download_should_retry(true, true, 500, {}));
    CHECK(!youtube_download_should_retry(false, true, 500, {}));
    CHECK(!youtube_download_should_retry(true, true, 503, {503}));
  }
  // --- innertube client table / api headers parity (oracle
  // 2026-12-31, pinned upstream; frozen ts 1700000000) ---
  {
    auto names = youtube_innertube_client_names();
    CHECK_EQ(names.size(), size_t(15));
    CHECK_EQ(names.front(), "web");
    CHECK_EQ(names.back(), "tv_simply");
    auto allowed = youtube_allowed_innertube_clients();
    CHECK_EQ(allowed.size(), size_t(15));
    CHECK_EQ(allowed[0], "tv");
    CHECK_EQ(allowed[3], "tv_simply");
    CHECK_EQ(allowed[4], "web");
    CHECK_EQ(allowed[9], "mweb");
    CHECK_EQ(allowed[14], "visionos");
    Value web = youtube_get_default_ytcfg("web");
    CHECK_EQ(web.get_number("priority"), 30.0);
    CHECK_EQ(web.get_number("INNERTUBE_CONTEXT_CLIENT_NAME"), 1.0);
    CHECK(web.get_bool("SUPPORTS_COOKIES"));
    CHECK_EQ(youtube_get_default_ytcfg("visionos")
                 .get_number("priority"),
             -10.0);
    CHECK_EQ(youtube_get_default_ytcfg("web_music")
                 .get_string("INNERTUBE_HOST"),
             "music.youtube.com");
    CHECK(youtube_get_default_ytcfg("nope").is_null());
    CHECK(youtube_get_innertube_host("nope").empty());
    CHECK_EQ(youtube_get_innertube_host("web_music"),
             "music.youtube.com");
    // deep copy: mutating a copy must not leak into the table
    web.set("priority", Value(999));
    CHECK_EQ(youtube_get_default_ytcfg("web").get_number("priority"),
             30.0);
    // split / short names (oracle)
    auto s1 = youtube_split_innertube_client("web_embedded.tv");
    CHECK_EQ(s1.first, "web_embedded");
    CHECK_EQ(s1.base, "tv");
    CHECK(s1.variant && *s1.variant == "web_embedded");
    CHECK_EQ(youtube_short_client_name("web_safari"), "WEB-S");
    CHECK_EQ(youtube_short_client_name("visionos"), "VISI");
    CHECK_EQ(youtube_short_client_name("_foo"), "F");
    CHECK_EQ(youtube_short_client_name("a.b.c"), "A.B");
    // extract client name/version fallbacks (oracle ECN)
    CHECK_EQ(youtube_extract_client_name(obj({})).value_or(""),
             "WEB");
    CHECK_EQ(youtube_extract_client_name(obj({}), "android")
                 .value_or(""),
             "ANDROID");
    Value top = parse_json(
        "{\"INNERTUBE_CLIENT_NAME\":\"TOP\",\"INNERTUBE_CONTEXT\":"
        "{\"client\":{\"clientName\":\"CTX\",\"clientVersion\":"
        "\"cv\"}}}");
    CHECK_EQ(youtube_extract_client_name(top, "android").value_or(""),
             "TOP");
    CHECK_EQ(youtube_extract_client_version(top, "android")
                 .value_or(""),
             "cv");
    Value num = parse_json(
        "{\"INNERTUBE_CLIENT_NAME\":123,\"INNERTUBE_CONTEXT\":"
        "{\"client\":{\"clientName\":\"CTX\"}}}");
    CHECK_EQ(youtube_extract_client_name(num).value_or(""), "CTX");
    CHECK_EQ(youtube_extract_client_version(num, "android")
                 .value_or(""),
             "21.26.364");
    // context (oracle CTX-*)
    Value ctxa = youtube_extract_context(obj({}), "", "android");
    CHECK_EQ(ctxa.find("client")->get_string("clientName"),
             "ANDROID");
    CHECK_EQ(ctxa.find("client")->get_string("hl"), "en");
    Value ctxn = youtube_extract_context(
        parse_json("{\"INNERTUBE_CONTEXT\":{\"request\":{}}}"), "");
    CHECK(!ctxn.find("client"));
    CHECK(ctxn.find("request"));
    Value ctxe = youtube_extract_context(
        parse_json("{\"INNERTUBE_CONTEXT\":{\"client\":{}}}"), "",
        "android");
    CHECK(ctxe.find("client")->as_object().empty());
    // ytcfg_get_safe falsy fallback
    CHECK_EQ(youtube_ytcfg_get_safe(
                 parse_json("{\"INNERTUBE_HOST\":\"\"}"),
                 {"INNERTUBE_HOST"})
                 .as_string(),
             "www.youtube.com");
  }
  {
    auto headers = [](YoutubeApiHeaderOptions o) {
      o.timestamp = 1700000000;
      return youtube_generate_api_headers(o);
    };
    YoutubeApiHeaderOptions o;
    auto h = headers(o);
    CHECK_EQ(h.size(), size_t(3));
    CHECK_EQ(h["X-YouTube-Client-Version"], "2.20260708.00.00");
    o.default_client = "android";
    h = headers(o);
    CHECK_EQ(h["X-YouTube-Client-Name"], "3");
    CHECK_EQ(h["User-Agent"],
             "com.google.android.youtube/21.26.364 (Linux; U; "
             "Android 11) gzip");
    o.default_client = "web_music";
    h = headers(o);
    CHECK_EQ(h["Origin"], "https://music.youtube.com");
    CHECK_EQ(h["X-YouTube-Client-Name"], "67");
    o.api_hostname = "api.test";
    CHECK_EQ(headers(o)["Origin"], "https://api.test");
    o.params = parse_json(
        "{\"extractor_args\":{\"youtube\":{\"innertube_host\":"
        "[\"example.test\"]}}}");
    CHECK_EQ(headers(o)["Origin"], "https://example.test");
    // ytcfg overrides + zero client id falls back (oracle)
    YoutubeApiHeaderOptions p;
    p.ytcfg = parse_json(
        "{\"INNERTUBE_CONTEXT_CLIENT_NAME\":56,"
        "\"INNERTUBE_CONTEXT\":{\"client\":{"
        "\"clientName\":\"WEB_EMBEDDED_PLAYER\","
        "\"clientVersion\":\"9.9\",\"userAgent\":\"UA-X\","
        "\"visitorData\":\"VD1\"}}}");
    h = headers(p);
    CHECK_EQ(h["X-YouTube-Client-Name"], "56");
    CHECK_EQ(h["X-Goog-Visitor-Id"], "VD1");
    p.ytcfg = parse_json(
        "{\"INNERTUBE_CONTEXT_CLIENT_NAME\":0,"
        "\"INNERTUBE_CONTEXT\":{\"client\":{"
        "\"clientVersion\":\"\",\"userAgent\":\"\"}}}");
    p.default_client = "android";
    h = headers(p);
    CHECK_EQ(h["X-YouTube-Client-Name"], "3");
    CHECK_EQ(h["X-YouTube-Client-Version"], "21.26.364");
    // visitor explicit empty -> ytcfg; config wins (oracle)
    YoutubeApiHeaderOptions v;
    v.ytcfg = parse_json("{\"VISITOR_DATA\":\"VD2\"}");
    v.visitor_data = "";
    CHECK_EQ(headers(v)["X-Goog-Visitor-Id"], "VD2");
    v.params = parse_json(
        "{\"extractor_args\":{\"youtube\":{\"visitor_data\":"
        "[\"VD-CFG\"]}}}");
    v.visitor_data = std::nullopt;
    CHECK_EQ(headers(v)["X-Goog-Visitor-Id"], "VD-CFG");
    // cookie-auth headers (oracle auth-*)
    YoutubeApiHeaderOptions a;
    a.ytcfg = parse_json(
        "{\"DELEGATED_SESSION_ID\":\"DELEG\","
        "\"SESSION_INDEX\":2,\"LOGGED_IN\":true}");
    h = headers(a);
    CHECK_EQ(h["X-Goog-PageId"], "DELEG");
    CHECK_EQ(h["X-Goog-AuthUser"], "2");
    CHECK_EQ(h["X-Youtube-Bootstrap-Logged-In"], "true");
    a.ytcfg = parse_json("{\"SESSION_INDEX\":0}");
    h = headers(a);
    CHECK_EQ(h["X-Goog-AuthUser"], "0");
    CHECK(!h.count("X-Goog-PageId"));
    a.ytcfg = parse_json("{\"SESSION_INDEX\":\"3\"}");
    CHECK_EQ(headers(a)["X-Goog-AuthUser"], "3");
    a.ytcfg = obj({});
    a.delegated_session_id = "D2";
    a.session_index = 0;
    a.user_session_id = "U2";
    h = headers(a);
    CHECK_EQ(h["X-Goog-PageId"], "D2");
    CHECK_EQ(h["X-Goog-AuthUser"], "0");
    CHECK(!h.count("Authorization"));  // no SID cookies
    // SID authorization (oracle sid-*, fake fixture values)
    YoutubeApiHeaderOptions s;
    s.ytcfg = obj({});
    s.sid_cookies = {{"SAPISID", "sid-a"},
                     {"__Secure-1PAPISID", "sid-1"},
                     {"__Secure-3PAPISID", "sid-3"}};
    h = headers(s);
    CHECK_EQ(h["Authorization"],
             "SAPISIDHASH 1700000000_"
             "cd856425a1c50f8fa8497cd6fd5d270c05af3986 "
             "SAPISID1PHASH 1700000000_"
             "e285f56f69d4d22ae7cee5b7b68db512c2b0e165 "
             "SAPISID3PHASH 1700000000_"
             "446cc5990a20dfdd041753d178675628301bda95");
    CHECK_EQ(h["X-Origin"], "https://www.youtube.com");
    s.sid_cookies = {{"__Secure-3PAPISID", "sid-3"}};
    h = headers(s);
    CHECK_EQ(h["Authorization"],
             "SAPISIDHASH 1700000000_"
             "446cc5990a20dfdd041753d178675628301bda95 "
             "SAPISID3PHASH 1700000000_"
             "446cc5990a20dfdd041753d178675628301bda95");
    auto sid = youtube_get_sid_cookies(s.sid_cookies);
    CHECK(sid.sapisid && *sid.sapisid == "sid-3");
    CHECK(!sid.sapisid_1p);
    s.sid_cookies = {{"SAPISID", "sid-a"}};
    s.user_session_id = "USER1";
    h = headers(s);
    CHECK_EQ(h["Authorization"],
             "SAPISIDHASH 1700000000_"
             "7bf634ca3f64171c649d3e1ad011cce1ef0bb086_u");
    CHECK(youtube_has_auth_cookie_values(
        std::map<std::string, std::string>{{"LOGIN_INFO", "x"},
                                           {"SAPISID", "y"}}));
    CHECK(!youtube_has_auth_cookie_values(
        std::map<std::string, std::string>{{"LOGIN_INFO", "x"},
                                           {"SAPISID", ""}}));
  }
  {
    // _download_ytcfg plan (oracle DLCFG)
    auto plan = youtube_ytcfg_download_plan("web_embedded", "VID123",
                                            false);
    CHECK(plan && plan->url ==
                      "https://www.youtube.com/embed/VID123?html5=1");
    CHECK_EQ(plan->headers["Referer"], "https://www.reddit.com/");
    CHECK(plan->headers.count("User-Agent"));
    CHECK(!youtube_ytcfg_download_plan("android", "V", false));
    CHECK(!youtube_ytcfg_download_plan("web_creator", "V", false));
    auto creator = youtube_ytcfg_download_plan("web_creator", "V",
                                               true);
    CHECK(creator && creator->url == "https://studio.youtube.com");
    CHECK_EQ(creator->note, "Downloading web creator client config");
    auto tv = youtube_ytcfg_download_plan("tv_samsung", "V", false);
    CHECK(tv && tv->url == "https://www.youtube.com/tv");
    // finalize: embedded thirdParty + tv appInstallData
    Value fin = youtube_finalize_downloaded_ytcfg(
        "web_embedded",
        parse_json("{\"INNERTUBE_CONTEXT\":{\"client\":{}}}"),
        false);
    CHECK_EQ(fin.find("INNERTUBE_CONTEXT")
                 ->find("thirdParty")
                 ->get_string("embedUrl"),
             "https://www.reddit.com/");
    Value tv_cfg = parse_json(
        "{\"INNERTUBE_CONTEXT\":{\"client\":{\"configInfo\":{"
        "\"appInstallData\":\"x\",\"keep\":1}}}}");
    Value fin2 = youtube_finalize_downloaded_ytcfg("tv", tv_cfg,
                                                   false);
    const Value* ci = fin2.find("INNERTUBE_CONTEXT")
                          ->find("client")
                          ->find("configInfo");
    CHECK(ci && !ci->find("appInstallData") && ci->find("keep"));
    Value fin3 = youtube_finalize_downloaded_ytcfg("tv", tv_cfg,
                                                   true);
    CHECK(fin3.find("INNERTUBE_CONTEXT")
              ->find("client")
              ->find("configInfo")
              ->find("appInstallData"));
  }
  return test_finish("test_youtube_base");
}
