// Tests for youtube_video.cpp; expected values from Python oracle
// (_video.py, run 2026-12-25). Cross-family forced variant: upstream
// KeyErrors, C++ keeps original path (documented deviation).
#include "youtube_video.hpp"
#include <cstdio>
#include <string>
#include "test_common.hpp"
using namespace ytdlp;
static const std::string kMain =
    "https://www.youtube.com/s/player/abcdef12/player_ias.vflset/en_US/base.js";
static const std::string kTcl =
    "https://www.youtube.com/s/player/abcdef12/player_ias_tcl.vflset/en_US/base.js";
static const std::string kTv =
    "https://www.youtube.com/s/player/abcdef12/tv-player-ias.vflset/tv-player-ias.js";
int main() {
  CHECK_EQ(youtube_player_js_variant_map().size(), 34u);
  CHECK_EQ(youtube_get_player_js_version("12345@deadbeef99").first.value(),
           std::string("12345"));
  CHECK_EQ(youtube_get_player_js_version("12345@deadbeef99").second.value(),
           std::string("deadbeef99"));
  CHECK(!youtube_get_player_js_version("actual").first.has_value());
  CHECK(!youtube_get_player_js_version("bogus").second.has_value());
  CHECK_EQ(youtube_player_js_variant(""), std::string("recommended"));
  CHECK_EQ(youtube_player_js_variant("bogus"), std::string("recommended"));
  CHECK_EQ(youtube_player_js_variant("main"), std::string("main"));

  auto c = [](const std::string& url, const std::string& cfg,
              const std::string& ver = "actual") {
    return youtube_construct_player_url(std::nullopt, std::nullopt, url, cfg,
                                        ver)
        .value_or("<none>");
  };
  CHECK_EQ(c(kMain, "recommended"), kTv);
  CHECK_EQ(c(kTcl, "recommended"), kTcl);
  CHECK_EQ(c(kMain, "actual"), kMain);
  CHECK_EQ(c(kMain, "main"), kMain);
  CHECK_EQ(c(kMain, "bogus"), kTv);
  CHECK_EQ(c(kTcl, "tcl"), kTcl);
  CHECK_EQ(c(kMain, "tcl"), kMain);  // upstream KeyError; deviation
  CHECK_EQ(c(kMain, "recommended", "12345@deadbeef99"),
           std::string("https://www.youtube.com/s/player/deadbeef99/"
                       "tv-player-ias.vflset/tv-player-ias.js"));
  CHECK_EQ(youtube_construct_player_url(std::string("abcdef12"),
                                        std::string("tv"), std::nullopt,
                                        "actual")
               .value(),
           kTv);
  CHECK_EQ(youtube_construct_player_url(std::string("abcdef12"),
                                        std::string("tv"), std::nullopt,
                                        "main")
               .value(),
           kMain);

  auto info = youtube_get_player_id_variant_and_path(
      "https://www.youtube.com/s/player/abcdef12/player_ias.vflset/ja_JP/base.js");
  CHECK_EQ(info.player_id.value(), std::string("abcdef12"));
  CHECK_EQ(info.variant.value(), std::string("main"));
  CHECK_EQ(info.player_path,
           std::string("player_ias.vflset/ja_JP/base.js"));
  CHECK_EQ(youtube_player_js_cache_key(
               "https://www.youtube.com/s/player/abcdef12/unknown/path.js"),
           std::string("abcdef12-unknown_path"));
  CHECK(!youtube_extract_player_info("https://example.com/x").has_value());

  Value cfg = parse_json(
      R"JSON({"WEB_PLAYER_CONTEXT_CONFIGS":{"a":{"jsUrl":"https://www.youtube.com/s/player/abcdef12/player_ias.vflset/en_US/base.js"}}})JSON");
  CHECK_EQ(youtube_extract_player_url({cfg}, true).value(), kMain);
  CHECK_EQ(youtube_extract_player_url({cfg}).value(), kTv);

  Value chapters = youtube_extract_chapters_from_json(
      parse_json(
          R"JSON({"playerOverlays":{"playerOverlayRenderer":{"decoratedPlayerBarRenderer":{"decoratedPlayerBarRenderer":{"playerBar":{"chapteredPlayerBarRenderer":{"chapters":[{"chapterRenderer":{"timeRangeStartMillis":0,"title":{"simpleText":"Intro"}}},{"chapterRenderer":{"timeRangeStartMillis":65000,"title":{"simpleText":"Main"}}}]}}}}}}})JSON"),
      120)
                       .value();
  CHECK_EQ(chapters.as_array().size(), 2u);
  CHECK_EQ(chapters.as_array()[1].get_number("start_time"), 65.0);
  CHECK_EQ(chapters.as_array()[1].get_string("title"), std::string("Main"));

  Value ep = youtube_extract_chapters_from_engagement_panel(
      parse_json(
          R"JSON({"engagementPanels":[{"engagementPanelSectionListRenderer":{"content":{"macroMarkersListRenderer":{"contents":[{"macroMarkersListItemRenderer":{"title":{"simpleText":"A"},"timeDescription":{"simpleText":"0:00"}}},{"macroMarkersListItemRenderer":{"title":{"simpleText":"B"},"timeDescription":{"simpleText":"1:05"}}}]}}}}]})JSON"),
      120);
  CHECK_EQ(ep.as_array().size(), 2u);
  CHECK_EQ(ep.as_array()[1].get_number("start_time"), 65.0);

  auto hm = youtube_extract_heatmap(parse_json(
      R"JSON({"frameworkUpdates":{"entityBatchUpdate":{"mutations":[{"payload":{"macroMarkersListEntity":{"markersList":{"markerType":"MARKER_TYPE_HEATMAP","markers":[{"startMillis":"0","durationMillis":"5000","intensityScoreNormalized":0.5},{"startMillis":"5000","durationMillis":"5000","intensityScoreNormalized":"0.9"}]}}}}]}}})JSON"));
  CHECK(hm.has_value());
  CHECK_EQ(hm->as_array().size(), 2u);
  CHECK_EQ(hm->as_array()[1].get_number("end_time"), 10.0);
  CHECK_NEAR(hm->as_array()[1].get_number("value"), 0.9, 1e-9);
  CHECK(!youtube_extract_heatmap(parse_json("{}")).has_value());

  // Oracle parity (2026-12-31 fixture run): missing/runs title is
  // null, zero duration yields no chapters, all-None heatmap
  // markers are dropped.
  Value notitle = youtube_extract_chapters_from_json(
      parse_json(
          R"JSON({"playerOverlays":{"playerOverlayRenderer":{"decoratedPlayerBarRenderer":{"decoratedPlayerBarRenderer":{"playerBar":{"chapteredPlayerBarRenderer":{"chapters":[{"chapterRenderer":{"timeRangeStartMillis":0}},{"chapterRenderer":{"timeRangeStartMillis":10000,"title":{"runs":[{"text":"Run"}]}}}]}}}}}}})JSON"),
      120)
                      .value();
  CHECK_EQ(notitle.as_array().size(), 2u);
  CHECK(notitle.as_array()[0].find("title")->is_null());
  CHECK(notitle.as_array()[1].find("title")->is_null());
  CHECK(!youtube_extract_chapters_from_json(parse_json("{}"), 0.0)
             .has_value());
  auto hm2 = youtube_extract_heatmap(parse_json(
      R"JSON({"frameworkUpdates":{"entityBatchUpdate":{"mutations":[{"payload":{"macroMarkersListEntity":{"markersList":{"markerType":"MARKER_TYPE_HEATMAP","markers":[{"startMillis":"0","intensityScoreNormalized":0.5},{"startMillis":"bogus","durationMillis":"5000","intensityScoreNormalized":"bogus"},{}]}}}}]}}})JSON"));
  CHECK(hm2.has_value());
  CHECK_EQ(hm2->as_array().size(), 1u);
  CHECK(!hm2->as_array()[0].find("end_time"));  // no durationMillis

  const long long now = 1735689600;
  auto comment = youtube_extract_comment(
      parse_json(
          R"JSON([{"payload":{"commentEntityPayload":{"properties":{"commentId":"c1","publishedTime":"2 days ago","content":{"content":"hi"}},"toolbar":{"likeCountA11y":"1.2K likes"},"author":{"channelId":"UC1234567890123456789012","displayName":"Bob","avatarThumbnailUrl":"https://x/y.jpg","isCreator":true,"isVerified":false,"channelCommand":{"innertubeCommand":{"browseEndpoint":{"canonicalBaseUrl":"/@bob"}}}}}}},{"payload":{"engagementToolbarStateEntityPayload":{"heartState":"TOOLBAR_HEART_STATE_HEARTED"}}}])JSON"),
      std::nullopt, now);
  CHECK(comment.has_value());
  CHECK_EQ(comment->get_string("text"), std::string("hi"));
  CHECK_EQ(comment->get_number("like_count"), 1200.0);
  CHECK_EQ(comment->get_string("author_url"),
           std::string("https://www.youtube.com/@bob"));
  CHECK(comment->get_bool("is_favorited"));
  CHECK_EQ(comment->get_number("timestamp"), (double)(now - 2 * 86400));

  auto old = youtube_extract_comment_old(
      parse_json(
          R"JSON({"commentId":"c2","contentText":{"simpleText":"yo"},"voteCount":{"simpleText":"42"},"authorEndpoint":{"browseEndpoint":{"browseId":"UC1234567890123456789012","canonicalBaseUrl":"/@bob"}},"authorText":{"simpleText":"Bob"},"authorThumbnail":{"thumbnails":[{"url":"https://x/a.jpg"}]},"publishedTimeText":{"simpleText":"3 hours ago"},"authorIsChannelOwner":true,"actionButtons":{"commentActionButtonsRenderer":{"creatorHeart":{}}},"authorCommentBadge":{"metadataBadgeRenderer":{"icon":{"iconType":"CHECK_CIRCLE_THICK"}}},"pinnedCommentBadge":{"x":1}})JSON"),
      std::string("c1"), now);
  CHECK(old.has_value());
  CHECK_EQ(old->get_number("like_count"), 42.0);
  CHECK_EQ(old->get_string("parent"), std::string("c1"));
  CHECK(old->get_bool("is_favorited"));
  CHECK(old->get_bool("author_is_verified"));
  CHECK(old->get_bool("is_pinned"));
  CHECK_EQ(old->get_number("timestamp"), (double)(now - 3 * 3600));
  {
    // New format: {}/non-dict payloads are discarded by get_first;
    // emoji text passes through; empty parent becomes 'root'.
    auto c = youtube_extract_comment(
        parse_json(
            R"JSON([{"payload":{"commentEntityPayload":{},"engagementToolbarStateEntityPayload":{}}},{"payload":{"commentEntityPayload":{"properties":{"commentId":"c3","publishedTime":"1 hour ago","content":{"content":"hi 😀 :custom:"}}},"engagementToolbarStateEntityPayload":{"heartState":"TOOLBAR_HEART_STATE_HEARTED"}}}])JSON"),
        std::string(""), now);
    CHECK(c.has_value());
    CHECK_EQ(c->get_string("text"),
             std::string("hi \xF0\x9F\x98\x80 :custom:"));
    CHECK_EQ(c->get_string("parent"), std::string("root"));
    CHECK(c->get_bool("is_favorited"));
    // Unhearted toolbar: is_favorited present and false. A present
    // non-string canonicalBaseUrl blocks the commandMetadata URL.
    auto unhearted = youtube_extract_comment(
        parse_json(
            R"JSON([{"payload":{"commentEntityPayload":{"properties":{"commentId":"c4","content":{"content":"x"}},"author":{"channelCommand":{"innertubeCommand":{"browseEndpoint":{"canonicalBaseUrl":123},"commandMetadata":{"webCommandMetadata":{"url":"/@bob"}}}}}},"engagementToolbarStateEntityPayload":{"heartState":"TOOLBAR_HEART_STATE_UNHEARTED"}}}])JSON"),
        std::nullopt, now);
    CHECK(unhearted.has_value());
    CHECK(unhearted->contains("is_favorited"));
    CHECK(!unhearted->get_bool("is_favorited"));
    CHECK(!unhearted->contains("author_url"));
    // canonicalBaseUrl null falls through to commandMetadata.
    auto fallback = youtube_extract_comment(
        parse_json(
            R"JSON([{"payload":{"commentEntityPayload":{"properties":{"commentId":"c5","content":{"content":"x"}},"author":{"channelCommand":{"innertubeCommand":{"browseEndpoint":{"canonicalBaseUrl":null},"commandMetadata":{"webCommandMetadata":{"url":"/@bob"}}}}}}}}])JSON"),
        std::nullopt, now);
    CHECK(fallback.has_value());
    CHECK_EQ(fallback->get_string("author_url"),
             std::string("https://www.youtube.com/@bob"));
    CHECK(fallback->find("is_favorited")->is_null());
  }
  {
    // Old format: emoji runs join by text (emoji-only run drops),
    // empty simpleText falls back to runs, {} pinned badge and {}
    // action buttons and null authorIsChannelOwner set nothing,
    // and an empty badge label blocks the tooltip fallback.
    auto o = youtube_extract_comment_old(
        parse_json(
            R"JSON({"commentId":"c6","contentText":{"simpleText":"","runs":[{"text":"a "},{"text":"😀","emoji":{"emojiId":"e1"}},{"text":":custom:"},{"emoji":{}}]},"authorIsChannelOwner":null,"actionButtons":{"commentActionButtonsRenderer":{}},"authorCommentBadge":{"metadataBadgeRenderer":{"label":"","tooltip":"Verified"}},"pinnedCommentBadge":{}})JSON"),
        std::string(""), now);
    CHECK(o.has_value());
    CHECK_EQ(o->get_string("text"),
             std::string("a \xF0\x9F\x98\x80:custom:"));
    CHECK_EQ(o->get_string("parent"), std::string("root"));
    CHECK(!o->contains("is_pinned"));
    CHECK(!o->contains("is_favorited"));
    CHECK(!o->contains("author_is_uploader"));
    CHECK(!o->contains("author_is_verified"));
    auto verified = youtube_extract_comment_old(
        parse_json(
            R"JSON({"commentId":"c7","authorCommentBadge":{"metadataBadgeRenderer":{"tooltip":"Verified"}}})JSON"),
        std::nullopt, now);
    CHECK(verified.has_value() &&
          verified->get_bool("author_is_verified"));
  }
  {
    // Thread page: non-dict old renderer candidate is skipped.
    YoutubeCommentTracker tracker;
    auto entries = youtube_comment_thread_entries(
        parse_json(
            R"JSON([{"commentThreadRenderer":{"commentRenderer":"x","comment":{"commentRenderer":{"commentId":"c9","contentText":{"simpleText":"hi"}}}}}])JSON"),
        Value::array({}), std::nullopt, now, tracker);
    CHECK_EQ(entries.size(), size_t(1));
    CHECK_EQ(entries[0].get_string("id"), std::string("c9"));
    // Mutations of only {} mean the old format, not new.
    YoutubeCommentTracker tracker2;
    auto old_entries = youtube_comment_thread_entries(
        parse_json(
            R"JSON([{"commentThreadRenderer":{"comment":{"commentRenderer":{"commentId":"c10"}}}}])JSON"),
        parse_json("[{}]"), std::nullopt, now, tracker2);
    CHECK_EQ(old_entries.size(), size_t(1));
    // Nested {} view model falls back to content view model;
    // pinnedText "" still counts as pinned; no toolbar -> null.
    YoutubeCommentTracker tracker3;
    auto pinned = youtube_comment_thread_entries(
        parse_json(
            R"JSON([{"commentThreadRenderer":{"commentViewModel":{"commentViewModel":{}}},"commentViewModel":{"commentKey":"k1","pinnedText":""}},{"commentViewModel":{"commentKey":"k1"}}])JSON"),
        parse_json(
            R"JSON([{"entityKey":"k1","payload":{"commentEntityPayload":{"properties":{"commentId":"c11","content":{"content":"p"}}}}}])JSON"),
        std::nullopt, now, tracker3);
    CHECK_EQ(pinned.size(), size_t(1));
    CHECK(pinned[0].get_bool("is_pinned"));
    CHECK(pinned[0].find("is_favorited")->is_null());
    CHECK(!tracker3.looping_detected);
    CHECK_EQ(tracker3.pinned_comment_ids.size(), size_t(1));
  }

  Value ctx = youtube_generate_player_context(123, true, std::string("enc"));
  CHECK_EQ(ctx.find("playbackContext")
               ->find("contentPlaybackContext")
               ->get_number("signatureTimestamp"),
           123.0);
  CHECK(ctx.get_bool("contentCheckOk"));
  CHECK(ctx.find("playbackContext")->contains("adPlaybackContext"));

  CHECK(youtube_is_agegated(parse_json(
      R"JSON({"playabilityStatus":{"status":"LOGIN_REQUIRED","reason":"Sign in to confirm your age"}})JSON")));
  CHECK(youtube_is_gated_community(parse_json(
      R"JSON({"playabilityStatus":{"status":"LOGIN_REQUIRED","reason":"Please sign in"}})JSON")));
  CHECK(youtube_is_unplayable(parse_json(
      R"JSON({"playabilityStatus":{"status":"UNPLAYABLE"}})JSON")));
  CHECK(youtube_is_error_response(parse_json(
      R"JSON({"playabilityStatus":{"status":"ERROR"}})JSON")));
  CHECK(!youtube_is_agegated(parse_json("{}")));

  // age-gate status case sensitivity (oracle 2026-12-31)
  CHECK(!youtube_is_agegated(parse_json(
      R"JSON({"playabilityStatus":{"status":"AGE_CHECK_REQUIRED"}})JSON")));
  CHECK(youtube_is_agegated(parse_json(
      R"JSON({"playabilityStatus":{"status":"age_check_required"}})JSON")));
  CHECK(!youtube_is_gated_community(parse_json(
      R"JSON({"playabilityStatus":{"status":"LOGIN_REQUIRED","reason":"Sign in to confirm you're not a bot"}})JSON")));

  // age_limit expression (oracle 2026-12-31)
  CHECK_EQ(youtube_age_limit(true, std::nullopt, std::nullopt), 0);
  CHECK_EQ(youtube_age_limit(false, std::nullopt, std::nullopt), 18);
  CHECK_EQ(youtube_age_limit(std::nullopt, std::nullopt, std::nullopt), 0);
  CHECK_EQ(youtube_age_limit(true, std::string("false"), std::nullopt), 18);
  CHECK_EQ(youtube_age_limit(true, std::string("True"), std::nullopt), 0);
  CHECK_EQ(youtube_age_limit(std::nullopt, std::nullopt,
                             std::string("18+")), 18);
  CHECK_EQ(youtube_age_limit(std::nullopt, std::nullopt,
                             std::string("18")), 0);

  // video availability expression (oracle 2026-12-31)
  auto vavail = [](std::vector<std::string> b, std::optional<bool> priv,
                   std::optional<bool> unl, bool init, int age) {
    return youtube_video_availability(b, priv, unl, init, age)
        .value_or("<null>");
  };
  CHECK_EQ(vavail({"AVAILABILITY_PUBLIC", "AVAILABILITY_PRIVATE"}, true,
                  true, true, 18),
           std::string("public"));
  CHECK_EQ(vavail({"AVAILABILITY_PREMIUM"}, false, false, false, 0),
           std::string("<null>"));
  CHECK_EQ(vavail({"AVAILABILITY_PREMIUM"}, false, false, true, 0),
           std::string("premium_only"));
  CHECK_EQ(vavail({"AVAILABILITY_PREMIUM"}, std::nullopt, false, true, 0),
           std::string("<null>"));
  CHECK_EQ(vavail({"AVAILABILITY_SUBSCRIPTION"}, false, false, true, 0),
           std::string("subscriber_only"));
  CHECK_EQ(vavail({}, false, false, true, 0), std::string("public"));
  CHECK_EQ(vavail({}, false, false, false, 0), std::string("<null>"));
  CHECK_EQ(vavail({}, false, false, true, 18), std::string("needs_auth"));
  CHECK_EQ(vavail({}, false, true, true, 0), std::string("unlisted"));
  CHECK_EQ(vavail({}, true, false, true, 0), std::string("private"));
  CHECK_EQ(vavail({}, std::nullopt, std::nullopt, true, 0),
           std::string("<null>"));
  CHECK_EQ(vavail({"AVAILABILITY_UNLISTED"}, std::nullopt, std::nullopt,
                  true, 0),
           std::string("<null>"));

  // no-formats classification (oracle 2026-12-31)
  auto classify = [](const char* json, bool auth = false) {
    return youtube_classify_no_formats({parse_json(json)}, auth);
  };
  {
    auto e = classify(
        R"JSON({"status":"LOGIN_REQUIRED","reason":"Sign in to confirm you're not a bot. This helps protect our community. Learn more"})JSON");
    CHECK(e && e->kind == "sign_in");
    CHECK(e->message.rfind("Sign in to confirm you're not a bot. Use "
                           "--cookies-from-browser", 0) == 0);
    CHECK(e->message.find("exporting-youtube-cookies") !=
          std::string::npos);
  }
  {
    auto e = classify(
        R"JSON({"status":"LOGIN_REQUIRED","reason":"Please sign in","errorScreen":{"playerErrorMessageRenderer":{"reason":{"simpleText":"Sign in to confirm your age"},"subreason":{"simpleText":"This video may be inappropriate for some users."}}}})JSON");
    CHECK(e && e->kind == "sign_in");
    CHECK(e->message.rfind("Sign in to confirm your age. This video may "
                           "be inappropriate for some users. Use ", 0) == 0);
  }
  {
    auto e = classify(
        R"JSON({"status":"LOGIN_REQUIRED","reason":"Please complete the captcha","errorScreen":{"playerCaptchaViewModel":{"x":1}}})JSON");
    CHECK(e && e->kind == "captcha");
    CHECK_EQ(e->message,
             std::string("Please complete the captcha. YouTube is "
                         "requiring a captcha challenge before playback"));
    auto e2 = classify(
        R"JSON({"status":"LOGIN_REQUIRED","reason":"Sign in to continue","errorScreen":{"playerCaptchaViewModel":{"x":1}}})JSON");
    CHECK(e2 && e2->kind == "sign_in");
  }
  {
    auto e = classify(
        R"JSON({"status":"UNPLAYABLE","reason":"This content isn't available, try again later."})JSON");
    CHECK(e && e->kind == "rate_limited");
    CHECK(e->message.find(". The current session has been rate-limited") !=
          std::string::npos);
    auto e2 = classify(
        R"JSON({"status":"UNPLAYABLE","reason":"This content isn't available, try again later."})JSON",
        true);
    CHECK(e2->message.find(". Your account has been rate-limited") !=
          std::string::npos);
  }
  {
    auto e = classify(
        R"JSON({"status":"UNPLAYABLE","reason":"Video unavailable","errorScreen":{"playerErrorMessageRenderer":{"subreason":{"simpleText":"The uploader has not made this video available in your country"}}}})JSON");
    CHECK(e && e->kind == "geo");
    CHECK_EQ(e->message,
             std::string("The uploader has not made this video available "
                         "in your country"));
  }
  {
    auto e = classify(
        R"JSON({"status":"ERROR","reason":"This video is unavailable","errorScreen":{"playerErrorMessageRenderer":{"subreason":{"simpleText":"This video has been removed by the uploader"}}}})JSON");
    CHECK(e && e->kind == "generic");
    CHECK_EQ(e->message,
             std::string("This video is unavailable. This video has been "
                         "removed by the uploader"));
    CHECK(!classify(R"JSON({"status":"OK"})JSON").has_value());
    auto multi = youtube_classify_no_formats(
        {parse_json(R"JSON({"status":"ERROR"})JSON"),
         parse_json(R"JSON({"status":"UNPLAYABLE","reason":"Private video"})JSON")},
        false);
    CHECK(multi && multi->kind == "generic" &&
          multi->message == "Private video");
  }

  auto sb = youtube_extract_storyboard(
      {parse_json(
          R"JSON({"storyboards":{"playerStoryboardSpecRenderer":{"spec":"https://i.ytimg.com/sb/$L/$N/$M.jpg|48#27#100#5#5#0#default#sigh1|80#45#100#5#5#0#default#sigh2"}}})JSON")},
      100);
  CHECK_EQ(sb.size(), 2u);
  CHECK_EQ(sb[0].get_string("format_id"), std::string("sb0"));
  CHECK_EQ(sb[0].get_string("url"),
           std::string("https://i.ytimg.com/sb/1/default/$M.jpg&sigh=sigh2"));
  CHECK_EQ(sb[0].get_number("width"), 80.0);
  CHECK_EQ(sb[0].find("fragments")->as_array().size(), 4u);
  CHECK_EQ(sb[0].find("fragments")->as_array()[3].get_number("duration"),
           25.0);
  CHECK_EQ(sb[1].get_string("url"),
           std::string("https://i.ytimg.com/sb/0/default/$M.jpg&sigh=sigh1"));

  auto embeds = youtube_extract_embeds_from_webpage(
      R"HTML(<div class="lazyYT" data-youtube-id="abc123"></div><div class="yvii_single_video_player" data-video_id="xyz789"></div>)HTML");
  CHECK_EQ(embeds.video_ids.size(), 2u);
  CHECK_EQ(embeds.video_ids[0], std::string("abc123"));
  CHECK_EQ(embeds.video_ids[1], std::string("xyz789"));
  auto inv = youtube_extract_embeds_from_webpage(
      R"HTML(<link rel="alternate" href="https://www.youtube.com/watch?v=abcdefghijk">)HTML");
  CHECK_EQ(inv.invidious_url.value(),
           std::string("https://www.youtube.com/watch?v=abcdefghijk"));

  // _extract_formats_and_subtitles pure parts (oracle 2026-12-25)
  CHECK_EQ(youtube_format_quality_value(std::string("tiny")), 0);
  CHECK_EQ(youtube_format_quality_value(std::string("hd1080")), 9);
  CHECK_EQ(youtube_format_quality_value(std::string("bogus")), -1);
  CHECK_EQ(youtube_format_quality_value(std::nullopt), -1);
  CHECK(youtube_is_super_resolution("https://x/v?xtags=sr%3D1"));
  CHECK(!youtube_is_super_resolution("https://x/v?xtags=sr%3D0"));
  CHECK(!youtube_is_super_resolution("https://x/v"));
  CHECK_EQ(youtube_solve_sig("abcdef", {5, 0, 2}), std::string("fac"));
  auto frags = youtube_build_fragments(
      parse_json(R"JSON({"url":"https://x/v?a=1","filesize":26214400})JSON"));
  CHECK_EQ(frags.size(), 3u);
  CHECK_EQ(frags[0].get_string("url"),
           std::string("https://x/v?a=1&range=0-10485759"));
  CHECK_EQ(frags[2].get_string("url"),
           std::string("https://x/v?a=1&range=20971520-26214400"));
  CHECK(youtube_gvs_pot_required(true, false, false, false, false));
  CHECK(!youtube_gvs_pot_required(true, true, false, false, true));
  CHECK(!youtube_gvs_pot_required(true, false, true, true, false));
  CHECK(!youtube_gvs_pot_required(false, false, false, false, false));
  CHECK_EQ(youtube_manifest_n_challenge(
               "https://x/n/ABC123/itag/137/index.m3u8")
               .value(),
           std::string("ABC123"));
  CHECK(!youtube_manifest_n_challenge("https://x/itag/137").has_value());
  CHECK(!youtube_manifest_n_challenge("").has_value());

  YoutubeFormatProcessor proc;
  proc.available_at = 999;
  Value f1 = proc.process_format_stream(
      parse_json(
          R"JSON({"itag":137,"quality":"hd1080","qualityLabel":"1080p","height":1080,"width":1920,"fps":30,"mimeType":"video/mp4; codecs=\"avc1.640028\"","contentLength":"12345678","bitrate":4500000,"approxDurationMs":"120000","audioTrack":{"id":"en.4","displayName":"English original","audioIsDefault":true}})JSON"),
      "https", false, "web", 120)
                 .value();
  CHECK_EQ(f1.get_string("format_id"), std::string("137"));
  CHECK_EQ(f1.get_string("format_note"),
           std::string("English original (default), 1080p"));
  CHECK_EQ(f1.get_number("quality"), 9.0);
  CHECK_EQ(f1.get_number("tbr"), 4500.0);
  CHECK_EQ(f1.get_number("filesize"), 12345678.0);
  CHECK_EQ(f1.get_number("filesize_approx"), 67500000.0);
  CHECK_EQ(f1.get_string("ext"), std::string("mp4"));
  CHECK_EQ(f1.get_string("vcodec"), std::string("avc1.640028"));
  CHECK_EQ(f1.get_string("acodec"), std::string("none"));
  CHECK_EQ(f1.get_string("container"), std::string("mp4_dash"));
  CHECK_EQ(f1.get_string("language"), std::string("en"));
  CHECK_EQ(f1.get_number("language_preference"), 10.0);
  CHECK_EQ(proc.original_language.value(), std::string("en"));

  Value f2 = proc.process_format_stream(
      parse_json(
          R"JSON({"itag":251,"quality":"tiny","audioQuality":"AUDIO_QUALITY_MEDIUM","mimeType":"audio/webm; codecs=\"opus\"","audioSampleRate":"48000","audioChannels":2,"averageBitrate":160000,"approxDurationMs":"120000","isDrc":true,"audioTrack":{"id":"ja.1","displayName":"Japanese descriptive"}})JSON"),
      "https", false, "android", 120)
                 .value();
  CHECK_EQ(f2.get_string("format_id"), std::string("251-drc"));
  CHECK_EQ(f2.get_string("format_note"),
           std::string("Japanese descriptive, medium, DRC"));
  CHECK_EQ(f2.get_number("quality"), 2.5);
  CHECK_EQ(f2.get_string("language"), std::string("ja-desc"));
  CHECK_EQ(f2.get_number("language_preference"), -10.0);
  CHECK_EQ(f2.get_string("container"), std::string("webm_dash"));

  proc.missing_pot_allowed = true;
  Value f3 = proc.process_format_stream(
      parse_json(
          R"JSON({"itag":22,"quality":"hd720","qualityLabel":"720p Premium","height":720,"width":1280,"fps":1,"mimeType":"video/mp4; codecs=\"avc1.64001F, mp4a.40.2\"","approxDurationMs":"10000","projectionType":"RECTANGULAR","spatialAudioType":"SPATIAL_AUDIO_TYPE_AMBISONICS"})JSON"),
      "https", true, "tv", 120)
                 .value();
  CHECK_EQ(f3.get_string("format_note"),
           std::string("720p Premium, ambisonics, DAMAGED, MISSING POT"));
  CHECK_EQ(f3.get_number("source_preference"), 95.0);
  CHECK_EQ(f3.get_number("preference"), -10.0);
  CHECK(f3.find("fps")->is_null());
  CHECK(!f3.contains("container"));
  proc.missing_pot_allowed = false;
  CHECK(!proc.process_format_stream(parse_json(R"JSON({"itag":137})JSON"),
                                    "https", true, "web", 120)
             .has_value());

  Value mf1 = parse_json(
      R"JSON({"format_id":"137","language":"en","height":1080,"fps":30,"url":"https://x/itag/137"})JSON");
  CHECK(proc.process_manifest_format(mf1, "hls", "web_safari",
                                     std::string("137"), false));
  CHECK_EQ(mf1.get_string("format_id"), std::string("137"));
  CHECK_EQ(mf1.get_string("format_note"), std::string("(original)"));
  CHECK_EQ(mf1.get_number("language_preference"), 10.0);
  CHECK_EQ(mf1.get_number("quality"), 9.0);
  CHECK_EQ(mf1.get_number("source_preference"), -2.0);
  CHECK_EQ(mf1.get_number("available_at"), 999.0);
  Value dup = parse_json(R"JSON({"format_id":"137","language":"en"})JSON");
  CHECK(!proc.process_manifest_format(dup, "hls", "web", std::string("137"),
                                      false));
  Value mf2 = parse_json(
      R"JSON({"format_id":"616","height":1000,"has_drm":true,"fps":1,"format_note":"x"})JSON");
  CHECK(proc.process_manifest_format(mf2, "hls", "web", std::string("616"),
                                     true));
  CHECK_EQ(mf2.get_string("format_note"),
           std::string("x MISSING POT Premium"));
  CHECK_EQ(mf2.get_string("has_drm"), std::string("maybe"));
  CHECK_EQ(mf2.get_number("source_preference"), 74.0);
  CHECK_EQ(mf2.get_number("quality"), 9.0);
  CHECK(!mf2.contains("fps"));
  Value mf3 = parse_json(R"JSON({"format_id":"999","height":700})JSON");
  CHECK(proc.process_manifest_format(mf3, "dash", "web", std::string("999"),
                                     false));
  CHECK_EQ(mf3.get_number("quality"), 8.0);
  CHECK_EQ(mf3.get_number("source_preference"), -1.0);

  // Parity: join_nonempty yields '' (not None) for format_id/note,
  // empty itag / height 0 are not registered, res_qualities ties keep
  // insertion order, manifest fps=0 and empty format_note survive,
  // missing itag stringifies as 'None-<proto>' on the 2nd protocol.
  {
    YoutubeFormatProcessor pp;
    Value bare = pp.process_format_stream(
        parse_json(R"JSON({"height":0})JSON"), "https", false, "web", 120)
                     .value();
    CHECK_EQ(bare.get_string("format_id"), std::string(""));
    CHECK(bare.find("format_id")->is_string());
    CHECK_EQ(bare.get_string("format_note"), std::string(""));
    CHECK(bare.find("format_note")->is_string());
    pp.process_format_stream(
        parse_json(R"JSON({"quality":"hd720","height":0})JSON"), "https",
        false, "web", 120);
    CHECK_EQ(pp.res_qualities.size(), 1u);  // height 0 not registered
    // Register 1080 before 720: height 900 is equidistant, upstream
    // min() over the dict picks the earliest inserted (hd1080=9).
    pp.process_format_stream(
        parse_json(R"JSON({"itag":137,"quality":"hd1080","height":1080})JSON"),
        "https", false, "web", 120);
    pp.process_format_stream(
        parse_json(R"JSON({"itag":136,"quality":"hd720","height":720})JSON"),
        "https", false, "web", 120);
    // Re-registering 720 updates in place, order unchanged.
    pp.process_format_stream(
        parse_json(R"JSON({"itag":247,"quality":"hd720","height":720})JSON"),
        "https", false, "web", 120);
    CHECK_EQ(pp.res_qualities.size(), 3u);
    Value tie = parse_json(
        R"JSON({"format_id":"999","height":900,"fps":0,"format_note":""})JSON");
    CHECK(pp.process_manifest_format(tie, "dash", "web",
                                     std::string("999"), false));
    CHECK_EQ(tie.get_number("quality"), 9.0);
    CHECK(tie.contains("fps"));  // fps=0 is falsy upstream, kept
    CHECK_EQ(tie.get_string("format_note"), std::string(""));
    Value no_note = parse_json(R"JSON({"format_id":"998","height":720})JSON");
    CHECK(pp.process_manifest_format(no_note, "dash", "web",
                                     std::string("998"), false));
    CHECK(!no_note.contains("format_note"));
    Value n1 = parse_json(R"JSON({"format_id":"hls1"})JSON");
    CHECK(pp.process_manifest_format(n1, "hls", "web", std::nullopt, false));
    CHECK_EQ(n1.get_string("format_id"), std::string("hls1"));
    Value n2 = parse_json(R"JSON({"format_id":"dash1"})JSON");
    CHECK(pp.process_manifest_format(n2, "dash", "web", std::nullopt, false));
    CHECK_EQ(n2.get_string("format_id"), std::string("None-dash"));
    // Empty-string itag formats are never deduped upstream.
    YoutubeFormatProcessor pe;
    auto empties = pe.process_https_formats(
        {parse_json(R"JSON({"itag":"","url":"https://x/a"})JSON"),
         parse_json(R"JSON({"itag":"","url":"https://x/b"})JSON")},
        "web", std::nullopt, 120, YoutubePotPolicy{}, false, false, {});
    CHECK_EQ(empties.size(), 2u);
    // Storyboard: malformed middle entry keeps sb indices of the rest.
    auto sb2 = youtube_extract_storyboard(
        {parse_json(
            R"JSON({"storyboards":{"playerStoryboardSpecRenderer":{"spec":"https://i.ytimg.com/sb/$L/$N/$M.jpg|48#27#100#5#5#0#default#sigh1|bogus|80#45#100#5#5#0#default#sigh2"}}})JSON")},
        100);
    CHECK_EQ(sb2.size(), 2u);
    CHECK_EQ(sb2[0].get_string("format_id"), std::string("sb0"));
    CHECK_EQ(sb2[1].get_string("format_id"), std::string("sb2"));
  }


  // ---- collect challenges / https loop / manifests ----
  {
    Value pr = parse_json(
        R"JSON({"streamingData":{"__yt_dlp_client":"web","formats":[{"itag":137,"url":"https://x/v137?n=abc"},{"itag":140,"signatureCipher":"s=12345&sp=sig&url=https%3A%2F%2Fx%2Fv140%3Fn%3Dxyz"}],"hlsManifestUrl":"https://x/n/mani/file/index.m3u8"}})JSON");
    auto ch = youtube_collect_challenges(
        {pr}, {{"web", std::string("https://player/base.js")}});
    auto key = std::optional<std::string>("https://player/base.js");
    CHECK_EQ(ch.n[key].size(), 3u);
    CHECK(ch.n[key].count("abc") && ch.n[key].count("xyz") &&
          ch.n[key].count("mani"));
    CHECK_EQ(ch.s[key].size(), 1u);
    CHECK(ch.s[key].count(5));
  }
  {
    YoutubeFormatProcessor p;
    p.available_at = 999;
    YoutubePotPolicy policy;
    policy.required = true;
    YoutubeFormatCallbacks cb;
    cb.fetch_pot = [](bool required) -> std::optional<std::string> {
      return required ? std::optional<std::string>("POT1") : std::nullopt;
    };
    cb.sig_spec = [](const std::optional<std::string>&, long long len)
        -> std::optional<std::vector<int>> {
      if (len == 5) return std::vector<int>{4, 3, 2, 1, 0};
      return std::nullopt;
    };
    cb.n_result = [](const std::optional<std::string>&,
                     const std::string& n) -> std::optional<std::string> {
      if (n == "old") return std::string("new");
      return std::nullopt;
    };
    std::vector<Value> streams = {
        parse_json(R"JSON({"itag":18,"quality":"medium","url":"https://x/v18"})JSON"),
        parse_json(R"JSON({"itag":137,"quality":"hd1080","url":"https://x/v137?n=old"})JSON"),
        parse_json(R"JSON({"itag":137,"quality":"hd1080","url":"https://x/dup"})JSON"),
        parse_json(R"JSON({"itag":140,"quality":"tiny","audioQuality":"AUDIO_QUALITY_MEDIUM","signatureCipher":"s=abcde&sp=sig&url=https%3A%2F%2Fx%2Fv140"})JSON"),
        parse_json(R"JSON({"itag":999,"type":"FORMAT_STREAM_TYPE_OTF","url":"https://x/otf"})JSON"),
        parse_json(R"JSON({"itag":998,"targetDurationSec":5,"url":"https://x/live"})JSON"),
        parse_json(R"JSON({"itag":997,"audioTrack":{"id":"ja.1","displayName":"Japanese original"}})JSON"),
    };
    auto fmts = p.process_https_formats(streams, "web",
                                        std::string("https://player/base.js"),
                                        120, policy, false, false, cb);
    CHECK_EQ(fmts.size(), 3u);
    CHECK_EQ(fmts[0].get_string("url"), std::string("https://x/v18"));
    CHECK_EQ(fmts[1].get_string("url"),
             std::string("https://x/v137?n=new&pot=POT1"));
    CHECK_EQ(fmts[2].get_string("url"),
             std::string("https://x/v140&sig=edcba?pot=POT1"));
    CHECK_EQ(fmts[1].get_number("available_at"), 999.0);
    CHECK(fmts[1].find("downloader_options") != nullptr);
    CHECK_EQ(p.original_language.value(), std::string("ja"));
    CHECK_EQ(p.gvs_pots["web"], std::string("POT1"));

    // dashy-only variant
    YoutubeFormatProcessor p2;
    p2.dashy = true;
    YoutubePotPolicy no_pot;
    auto dashy = p2.process_https_formats(
        {parse_json(R"JSON({"itag":137,"quality":"hd1080","contentLength":"30000000","url":"https://x/v137"})JSON")},
        "web", std::nullopt, 120, no_pot, false, false, {});
    CHECK_EQ(dashy.size(), 1u);
    CHECK_EQ(dashy[0].get_string("format_id"), std::string("137"));
    CHECK_EQ(dashy[0].get_string("protocol"),
             std::string("http_dash_segments"));
    CHECK_EQ(dashy[0].find("fragments")->as_array().size(), 3u);

    // skip_manifests
    YoutubeFormatProcessor p3;
    p3.live_status = "is_live";
    CHECK(p3.skip_manifests({}, 100).count("dash"));
    CHECK(!p3.skip_manifests({}, 100).count("hls"));
    p3.live_from_start = true;
    auto sk = p3.skip_manifests({"hls"}, 100);
    CHECK(sk.count("hls") && sk.count("dash"));
    p3.live_status = "post_live";
    p3.live_from_start = false;
    CHECK(p3.skip_manifests({}, 8000).count("dash"));
    CHECK(!p3.skip_manifests({}, 100).count("dash"));
    CHECK(p3.skip_manifests({}, 100).count("hls"));

    // manifest URL transform
    YoutubeFormatProcessor p4;
    YoutubeFormatCallbacks cb2;
    cb2.fetch_pot = [](bool) -> std::optional<std::string> {
      return std::string("POT2");
    };
    cb2.n_result = [](const std::optional<std::string>&,
                      const std::string& n) -> std::optional<std::string> {
      if (n == "CH") return std::string("SOLVED");
      return std::nullopt;
    };
    bool missing = false;
    auto hls = p4.transform_manifest_url(
        "https://x/api/manifest/hls_variant/n/CH/itag/0/file/index.m3u8?x=1",
        "hls", "web", std::string("https://player/base.js"), policy, false,
        false, cb2, missing);
    CHECK(hls.has_value());
    CHECK_EQ(*hls, std::string("https://x/api/manifest/hls_variant/n/"
                               "SOLVED/itag/0/pot/POT2/file/index.m3u8?x=1"));
    CHECK(!missing);
    auto dash_unsolved = p4.transform_manifest_url(
        "https://x/api/manifest/dash/n/NOPE/", "dash", "web", std::nullopt,
        policy, false, false, cb2, missing);
    CHECK(!dash_unsolved.has_value());
    YoutubeFormatCallbacks cb3;  // no pot available
    auto no_pot_url = p4.transform_manifest_url(
        "https://x/api/manifest/dash/itag/0/", "dash", "android",
        std::nullopt, policy, false, false, cb3, missing);
    CHECK(!no_pot_url.has_value());
    CHECK(missing);
    p4.missing_pot_allowed = true;
    auto allowed = p4.transform_manifest_url(
        "https://x/api/manifest/dash/itag/0/", "dash", "android",
        std::nullopt, policy, false, false, cb3, missing);
    CHECK(allowed.has_value());
    CHECK_EQ(*allowed, std::string("https://x/api/manifest/dash/itag/0/"));
    CHECK(missing);
  }


  {
    // _list_formats meta / DRM tail / premium / available_at
    // (Python oracle 2026-12-25, now=1000.2)
    auto meta = youtube_list_formats_meta(
        parse_json(R"JSON([{"liveBroadcastDetails":{"isLiveNow":true}}])JSON"),
        parse_json(R"JSON([{"isLiveContent":true}])JSON"));
    CHECK_EQ(meta.live_status.value(), std::string("is_live"));
    CHECK_EQ(meta.live_broadcast_details.as_array().size(), 1u);
    CHECK_EQ(youtube_list_formats_meta(
                 parse_json("[]"),
                 parse_json(R"JSON([{"isLive":false}])JSON"))
                 .live_status.value(),
             std::string("not_live"));
    CHECK(!youtube_list_formats_meta(parse_json("[]"),
                                     parse_json("[{}]"))
               .live_status.has_value());
    CHECK_EQ(youtube_list_formats_meta(
                 parse_json("[]"),
                 parse_json(R"JSON([{"isPostLiveDvr":true,"isLive":true}])JSON"))
                 .live_status.value(),
             std::string("post_live"));
    CHECK_EQ(youtube_list_formats_meta(
                 parse_json("[]"),
                 parse_json(R"JSON([{"isUpcoming":true}])JSON"))
                 .live_status.value(),
             std::string("is_upcoming"));
    CHECK_EQ(youtube_list_formats_meta(
                 parse_json("[]"),
                 parse_json(R"JSON([{"isLiveContent":true}])JSON"))
                 .live_status.value(),
             std::string("was_live"));

    std::vector<Value> fmts = {parse_json(R"JSON({"has_drm":true})JSON"),
                               parse_json("{}")};
    youtube_apply_all_drm(fmts);
    CHECK(!fmts[1].contains("has_drm"));
    std::vector<Value> drm = {parse_json(R"JSON({"has_drm":true})JSON")};
    youtube_apply_all_drm(drm);
    CHECK(drm[0].get_bool("has_drm"));

    auto premium_icon = parse_json(
        R"JSON({"topbar":{"desktopTopbarRenderer":{"logo":{"topbarLogoRenderer":{"iconImage":{"iconType":"YOUTUBE_PREMIUM_LOGO"}}}}}})JSON");
    CHECK(youtube_is_premium_subscriber(premium_icon, true));
    CHECK(!youtube_is_premium_subscriber(premium_icon, false));
    CHECK(youtube_is_premium_subscriber(
        parse_json(R"JSON({"topbar":{"desktopTopbarRenderer":{"logo":{"topbarLogoRenderer":{"tooltipText":{"simpleText":"YouTube Premium"}}}}}})JSON"),
        true));
    CHECK(!youtube_is_premium_subscriber(parse_json("{}"), true));

    auto placement = parse_json(
        R"JSON({"adPlacements":[{"adPlacementRenderer":{"config":{"adPlacementConfig":{"kind":"AD_PLACEMENT_KIND_START"}},"renderer":{"instreamVideoAdRenderer":{"playerVars":"length_seconds=30","skipOffsetMilliseconds":5500}}}}]})JSON");
    CHECK_EQ(youtube_available_at_timestamp(placement, 1000.2), 1006.5);
    CHECK_EQ(youtube_available_at_timestamp(parse_json("{}"), 1000.2),
             1000.0);
    auto slot = parse_json(
        R"JSON({"adSlots":[{"adSlotRenderer":{"adSlotMetadata":{"triggerEvent":"SLOT_TRIGGER_EVENT_BEFORE_CONTENT"},"fulfillmentContent":{"fulfilledLayout":{"playerBytesAdLayoutRenderer":{"renderingContent":{"instreamVideoAdRenderer":{"playerVars":"length_seconds=15"}}}}}}}]})JSON");
    CHECK_EQ(youtube_available_at_timestamp(slot, 1000.2), 1016.0);
    auto seq = parse_json(
        R"JSON({"adSlots":[{"adSlotRenderer":{"adSlotMetadata":{"triggerEvent":"SLOT_TRIGGER_EVENT_BEFORE_CONTENT"},"fulfillmentContent":{"fulfilledLayout":{"playerBytesAdLayoutRenderer":{"renderingContent":{"playerBytesSequentialLayoutRenderer":{"sequentialLayouts":[{"playerBytesAdLayoutRenderer":{"renderingContent":{"instreamVideoAdRenderer":{"playerVars":"length_seconds=7"}}}}]}}}}}}}]})JSON");
    CHECK_EQ(youtube_available_at_timestamp(seq, 1000.2), 1008.0);
  }

{
    // subtitle/automatic-caption construction (oracle URLs above)
    auto pr = parse_json(R"JSON({
      "streamingData":{"__yt_dlp_client":"web",
        "__yt_dlp_innertube_context":{"client":{"clientName":"WEB"}}},
      "captions":{"playerCaptionsTracklistRenderer":{
        "translationLanguages":[
          {"languageCode":"ja","languageName":{"simpleText":"Japanese"}},
          {"languageCode":"en","languageName":{"simpleText":"English"}}],
        "captionTracks":[
          {"baseUrl":"https://www.youtube.com/api/timedtext?v=1&lang=en&xosf=1",
           "vssId":".en","languageCode":"en","isTranslatable":true,
           "name":{"simpleText":"English"}},
          {"baseUrl":"https://www.youtube.com/api/timedtext?v=1&lang=ja",
           "vssId":"a.ja","languageCode":"ja","kind":"asr",
           "isTranslatable":true,"name":{"simpleText":"Japanese (auto-generated)"}}
        ]}}})JSON");
    std::vector<Value> fmts = {parse_json(R"JSON({"acodec":"mp4a"})JSON"),
                               parse_json(R"JSON({"acodec":"none"})JSON")};
    YoutubeSubsOptions opts;
    opts.get_translated_subs = true;
    auto subs = youtube_extract_subtitles({pr}, Value::object({}), fmts, opts);
    CHECK_EQ(subs.subtitles.find("en")->as_array().size(), 7u);
    CHECK_EQ(subs.subtitles.find("en")->as_array()[0].get_string("url"),
             std::string("https://www.youtube.com/api/timedtext?v=1&lang=en&fmt=json3"));
    CHECK_EQ(subs.subtitles.find("en")->as_array()[6].get_string("ext"),
             std::string("vtt"));
    CHECK(subs.automatic_captions.contains("ja-en"));
    CHECK_EQ(subs.automatic_captions.find("ja-en")->as_array()[0].get_string("url"),
             std::string("https://www.youtube.com/api/timedtext?v=1&lang=en&tlang=ja-en&fmt=json3"));
    CHECK_EQ(subs.automatic_captions.find("ja-en")->as_array()[0].get_string("name"),
             std::string("Japanese from English"));
    CHECK(subs.automatic_captions.contains("ja-orig"));
    CHECK_EQ(subs.automatic_captions.find("ja-orig")->as_array()[0].get_string("name"),
             std::string("Japanese (Original)"));
    CHECK(subs.automatic_captions.contains("ja"));
    CHECK(subs.automatic_captions.contains("en"));
    CHECK_EQ(fmts[0].get_string("language"), std::string("ja"));
    CHECK(!fmts[1].contains("language"));
    CHECK(subs.need_subs_langs.empty());
    CHECK(subs.need_caps_langs.empty());
    CHECK(subs.skipped_clients.empty());

    // POT required but unavailable: client skipped, needs remain.
    YoutubeSubsOptions pot_opts;
    pot_opts.pot_policy_by_client["web"].required = true;
    std::vector<Value> fmts2;
    auto skipped = youtube_extract_subtitles({pr}, Value::object({}), fmts2, pot_opts);
    CHECK(skipped.skipped_clients.count("web") == 1);
    CHECK(skipped.subtitles.as_object().empty());
    CHECK(skipped.need_subs_langs.count("en") == 1);
    CHECK(skipped.need_caps_langs.count("ja") == 1);

    // POT provided: pot/potc/c appended.
    pot_opts.fetch_subs_pot = [](const std::string&) {
      return std::optional<std::string>("POT");
    };
    std::vector<Value> fmts3;
    auto with_pot = youtube_extract_subtitles({pr}, Value::object({}), fmts3, pot_opts);
    CHECK_EQ(with_pot.subtitles.find("en")->as_array()[0].get_string("url"),
             std::string("https://www.youtube.com/api/timedtext?v=1&lang=en&pot=POT&potc=1&c=WEB&fmt=json3"));

    // ASR language absent from translationLanguages (yue case).
    auto pr_yue = parse_json(R"JSON({
      "streamingData":{"__yt_dlp_client":"web"},
      "captions":{"playerCaptionsTracklistRenderer":{"captionTracks":[
        {"baseUrl":"https://www.youtube.com/api/timedtext?v=1&lang=yue",
         "vssId":"a.yue","languageCode":"yue","kind":"asr",
         "isTranslatable":true,"name":{"simpleText":"Cantonese (auto-generated)"}}
      ]}}})JSON");
    std::vector<Value> fmts4 = {parse_json(R"JSON({"acodec":"opus"})JSON")};
    auto yue = youtube_extract_subtitles({pr_yue}, Value::object({}), fmts4, YoutubeSubsOptions{});
    CHECK(yue.automatic_captions.contains("yue-orig"));
    CHECK(yue.automatic_captions.contains("yue"));
    CHECK_EQ(yue.automatic_captions.find("yue")->as_array()[0].get_string("name"),
             std::string("Cantonese"));
    CHECK_EQ(fmts4[0].get_string("language"), std::string("yue"));
  }

    // comment continuation + live_chat (oracle 2026.12.12)
  CHECK_EQ(youtube_generate_comment_continuation("dQw4w9WgXcQ"),
           std::string("Eg0SC2RRdzR3OVdnWGNRGAYyJyIRIgtkUXc0dzlX"
                       "Z1hjUTAAeAIwAEIQY29tbWVudHMtc2VjdGlvbg=="));
  CHECK_EQ(youtube_generate_comment_continuation("abc"),
           std::string("Eg0SC2FiYxgGMiciESILYWJjMAB4AjAAQhBjb21t"
                       "ZW50cy1zZWN0aW9u"));
  {
    Value init = parse_json(
        "{\"contents\":{\"twoColumnWatchNextResults\":"
        "{\"conversationBar\":{\"liveChatRenderer\":"
        "{\"continuations\":[{\"reloadContinuationData\":"
        "{\"continuation\":\"tok\"}}]}}}}}");
    auto sub = youtube_live_chat_subtitle(init, "vid1", "is_live");
    CHECK(sub.has_value());
    CHECK_EQ(sub->find("protocol")->as_string(),
             std::string("youtube_live_chat"));
    auto sub2 = youtube_live_chat_subtitle(init, "vid1", "was_live");
    CHECK_EQ(sub2->find("protocol")->as_string(),
             std::string("youtube_live_chat_replay"));
    CHECK(!youtube_live_chat_subtitle(Value::object({}), "v",
                                       "is_live")
               .has_value());
  }
  {
    // comment thread page: old format + dedup/looping stop
    auto thread = [](const char* id) {
      return std::string(
                 "{\"commentThreadRenderer\":{\"comment\":"
                 "{\"commentRenderer\":{\"commentId\":\"") +
             id +
             "\",\"contentText\":{\"simpleText\":\"hi\"},"
             "\"authorText\":{\"simpleText\":\"Bob\"},"
             "\"publishedTimeText\":{\"simpleText\":"
             "\"3 hours ago\"}}}}}";
    };
    Value contents = parse_json("[" + thread("c1") + "," +
                                thread("c2") + "," + thread("c1") +
                                "," + thread("c3") + "]");
    YoutubeCommentTracker tracker;
    auto entries = youtube_comment_thread_entries(
        contents, Value::array({}), std::nullopt, 1700000000,
        tracker);
    CHECK_EQ(entries.size(), size_t(2));
    CHECK(tracker.looping_detected);
    CHECK_EQ(tracker.total_parent_comments, 2LL);
    // sort continuation: top=index0, new=index1
    Value header = parse_json(
        "[{\"commentsHeaderRenderer\":{\"sortMenu\":"
        "{\"sortFilterSubMenuRenderer\":{\"subMenuItems\":["
        "{\"serviceEndpoint\":{\"continuationCommand\":"
        "{\"token\":\"TOPTOK\"}}},"
        "{\"serviceEndpoint\":{\"continuationCommand\":"
        "{\"token\":\"NEWTOK\"}}}]}}}}]");
    auto top = youtube_comment_sort_continuation(header, "top");
    auto newest = youtube_comment_sort_continuation(header, "new");
    CHECK(top.has_value() && newest.has_value());
    CHECK(top->dump().find("TOPTOK") != std::string::npos);
    CHECK(newest->dump().find("NEWTOK") != std::string::npos);
  }
  {
    // live chat fragment parsing
    Value replay = parse_json(
        "{\"actions\":[{\"replayChatItemAction\":"
        "{\"videoOffsetTimeMsec\":\"1234\"}}],"
        "\"continuations\":[{\"liveChatReplayContinuationData\":"
        "{\"continuation\":\"NEXT\","
        "\"clickTrackingParams\":\"CTP\"}}]}");
    auto rf = youtube_parse_live_chat_replay(replay);
    CHECK_EQ(rf.offset, 1234LL);
    CHECK(rf.continuation_id && *rf.continuation_id == "NEXT");
    CHECK(rf.fragment.find("replayChatItemAction") !=
          std::string::npos);
    Value live = parse_json(
        "{\"actions\":[{\"addChatItemAction\":{\"item\":"
        "{\"liveChatTextMessageRenderer\":"
        "{\"timestampUsec\":\"1700000005000000\"}}}}],"
        "\"continuations\":[{\"timedContinuationData\":"
        "{\"continuation\":\"LIVE\",\"timeoutMs\":5000}}]}");
    auto lf = youtube_parse_live_chat_live(live, 1700000000000LL, 0);
    CHECK_EQ(lf.offset, 5000LL);
    CHECK(lf.continuation_id && *lf.continuation_id == "LIVE");
    CHECK(lf.timeout_ms && *lf.timeout_ms == 5000);
    CHECK(lf.fragment.find("\"isLive\": true") !=
          std::string::npos);
    CHECK(rf.has_offset && !rf.offset_malformed);
    // upstream json.dumps separators in fragment lines
    CHECK_EQ(rf.fragment, std::string(
        "{\"replayChatItemAction\": "
        "{\"videoOffsetTimeMsec\": \"1234\"}}\n"));
  }
  {
    // live_chat action semantics (fixture oracle vs upstream
    // dict_get/int_or_none/try_get): falsy placeholders skip,
    // empty parent dict keeps the renderer, int() string forms.
    auto ts = [](const char* json) {
      return youtube_parse_live_timestamp(parse_json(json));
    };
    CHECK_EQ(ts("{\"addChatItemAction\":{},"
                "\"addLiveChatTickerItemAction\":{\"item\":"
                "{\"liveChatTextMessageRenderer\":"
                "{\"timestampUsec\":\"1700000005000000\"}}}}")
                 .value_or(-1),
             1700000005000LL);
    CHECK_EQ(ts("{\"addChatItemAction\":{\"item\":"
                "{\"liveChatTextMessageRenderer\":{},"
                "\"liveChatPaidMessageRenderer\":"
                "{\"timestampUsec\":\"2000\"}}}}")
                 .value_or(-1),
             2LL);
    CHECK_EQ(ts("{\"addChatItemAction\":{\"item\":"
                "{\"liveChatTextMessageRenderer\":"
                "{\"timestampUsec\":\"3000\",\"contents\":{}}}}}").value_or(-1),
             3LL);
    CHECK_EQ(ts("{\"addChatItemAction\":{\"item\":"
                "{\"liveChatTickerSponsorItemRenderer\":"
                "{\"timestampUsec\":\"1000\","
                "\"showItemEndpoint\":{\"showLiveChatItemEndpoint\":"
                "{\"renderer\":\"x\"}},\"contents\":"
                "{\"liveChatTextMessageRenderer\":"
                "{\"timestampUsec\":\"4000\"}}}}}}").value_or(-1),
             4LL);
    CHECK_EQ(ts("{\"addChatItemAction\":{\"item\":"
                "{\"liveChatTextMessageRenderer\":"
                "{\"timestampUsec\":\"-1500\"}}}}").value_or(0),
             -2LL);  // floor division, not truncation
    CHECK_EQ(ts("{\"addChatItemAction\":{\"item\":"
                "{\"liveChatTextMessageRenderer\":"
                "{\"timestampUsec\":true}}}}").value_or(-1),
             0LL);  // int(True) // 1000
    CHECK_EQ(ts("{\"addChatItemAction\":{\"item\":"
                "{\"liveChatTextMessageRenderer\":"
                "{\"timestampUsec\":\" +1_700_000 \"}}}}")
                 .value_or(-1),
             1700LL);
    // replay: offset=None vs 0, malformed offset flagged
    auto none_page = youtube_parse_live_chat_replay(parse_json(
        "{\"actions\":[{\"addChatItemAction\":{}}],"
        "\"continuations\":[{\"liveChatReplayContinuationData\":"
        "{\"continuation\":\"NEXT\"}}]}"));
    CHECK(!none_page.has_offset);
    CHECK(!none_page.continuation_id.has_value());
    auto bad_page = youtube_parse_live_chat_replay(parse_json(
        "{\"actions\":[{\"replayChatItemAction\":{}}]}"));
    CHECK(bad_page.offset_malformed && !bad_page.has_offset);
    auto bool_page = youtube_parse_live_chat_replay(parse_json(
        "{\"actions\":[{\"replayChatItemAction\":"
        "{\"videoOffsetTimeMsec\":true}}]}"));
    CHECK(bool_page.has_offset && bool_page.offset == 1);
    // live: non-dict invalidation falls through to timed; an
    // empty invalidation dict blocks it (upstream try_get).
    auto fall = youtube_parse_live_chat_live(parse_json(
        "{\"actions\":[],\"continuations\":[{"
        "\"invalidationContinuationData\":null,"
        "\"timedContinuationData\":{\"continuation\":\"L\","
        "\"timeoutMs\":\"5_000\"}}]}"), 0, 0);
    CHECK(fall.continuation_id && *fall.continuation_id == "L");
    CHECK(fall.timeout_ms && *fall.timeout_ms == 5000);
    auto blocked = youtube_parse_live_chat_live(parse_json(
        "{\"actions\":[],\"continuations\":[{"
        "\"invalidationContinuationData\":{},"
        "\"timedContinuationData\":{\"continuation\":\"L\"}}]}"),
        0, 0);
    CHECK(!blocked.continuation_id.has_value());
    // refresh: empty/non-dict reload data means fall back
    auto hdr = [](const char* second) {
      return parse_json(
          std::string("{\"header\":{\"liveChatHeaderRenderer\":"
                      "{\"viewSelector\":{\"sortFilterSubMenuRenderer\":"
                      "{\"subMenuItems\":[{\"x\":1},") +
          second + "]}}}}}");
    };
    CHECK(!youtube_live_chat_refresh_beginning(hdr(
        "{\"continuation\":{\"reloadContinuationData\":{}}}"))
               .has_value());
    CHECK(!youtube_live_chat_refresh_beginning(hdr(
        "{\"continuation\":{\"reloadContinuationData\":\"x\"}}"))
               .has_value());
    auto refresh = youtube_live_chat_refresh_beginning(hdr(
        "{\"continuation\":{\"reloadContinuationData\":"
        "{\"continuation\":\"R\",\"trackingParams\":\"TP\"}}}"));
    CHECK(refresh && refresh->has_offset && refresh->offset == 0);
    CHECK(refresh && refresh->continuation_id &&
          *refresh->continuation_id == "R");
  }
  {
    // live chat loop decisions (pure; oracle 2026.12.12
    // YoutubeLiveChatFD.real_download)
    using Mode = YoutubeLiveChatParseMode;
    using Step = YoutubeLiveChatLoopStep;
    CHECK(youtube_live_chat_parse_mode("youtube_live_chat", 1) ==
          Mode::Live);
    CHECK(youtube_live_chat_parse_mode(
              "youtube_live_chat_replay", 1) ==
          Mode::RefreshBeginning);
    CHECK(youtube_live_chat_parse_mode(
              "youtube_live_chat_replay", 2) == Mode::Replay);
    Value init = parse_json(
        "{\"contents\":{\"twoColumnWatchNextResults\":"
        "{\"conversationBar\":{\"liveChatRenderer\":"
        "{\"continuations\":[{\"reloadContinuationData\":"
        "{\"continuation\":\"TOK0\"}}]}}}}}");
    CHECK_EQ(youtube_live_chat_initial_continuation(init)
                 .value_or(""),
             std::string("TOK0"));
    CHECK(!youtube_live_chat_initial_continuation(
               Value::object({}))
               .has_value());
    Value resp = parse_json(
        "{\"continuationContents\":{\"liveChatContinuation\":"
        "{\"actions\":[]}}}");
    CHECK(youtube_live_chat_continuation_contents(resp)
              .find("actions") != nullptr);
    CHECK(youtube_live_chat_continuation_contents(
              Value::object({}))
              .is_object());
    auto ep = youtube_live_chat_endpoints(
        "youtube_live_chat_replay", "KEY", "TOK0");
    CHECK(ep.has_value());
    CHECK_EQ(ep->api_url,
             std::string("https://www.youtube.com/youtubei/v1/"
                         "live_chat/get_live_chat_replay?key=KEY"));
    CHECK_EQ(ep->chat_page_url,
             std::string("https://www.youtube.com/"
                         "live_chat_replay?continuation=TOK0"));
    CHECK(!youtube_live_chat_endpoints("https", "K", "T")
               .has_value());
    // request body: frag>1 offset-5000 floored, clickTracking
    Value ctx = parse_json("{\"client\":{\"visitorData\":\"VD\"}}");
    Value body = youtube_live_chat_request_body(
        ctx, "TOK1", 2, 3000, std::string("CTP"));
    CHECK_EQ(body.find("currentPlayerState")
                 ->find("playerOffsetMs")
                 ->as_string(),
             std::string("0"));
    CHECK_EQ(body.find("context")
                 ->find("clickTracking")
                 ->find("clickTrackingParams")
                 ->as_string(),
             std::string("CTP"));
    Value body2 = youtube_live_chat_request_body(
        ctx, "TOK2", 3, 12345, std::nullopt);
    CHECK_EQ(body2.find("currentPlayerState")
                 ->find("playerOffsetMs")
                 ->as_string(),
             std::string("7345"));
    CHECK(body2.find("context")->find("clickTracking") ==
          nullptr);
    // frag 1 body has no player state (page fetch upstream)
    Value body1 = youtube_live_chat_request_body(
        ctx, "TOK0", 1, 99999, std::string("CTP"));
    CHECK(body1.find("currentPlayerState") == nullptr);
    // sleep decision: verbatim, capped, non-positive dropped
    CHECK_EQ(youtube_live_chat_sleep_ms(5000).value_or(-1),
             5000LL);
    CHECK_EQ(youtube_live_chat_sleep_ms(999999999).value_or(-1),
             120000LL);
    CHECK(!youtube_live_chat_sleep_ms(0).has_value());
    CHECK(!youtube_live_chat_sleep_ms(-5).has_value());
    CHECK(!youtube_live_chat_sleep_ms(std::nullopt).has_value());
    // loop: page -> api -> finish; repeat -> looping; test/fail
    auto state = youtube_live_chat_begin(
        "youtube_live_chat_replay", std::string("TOK0"));
    auto req1 = youtube_live_chat_next_request(state, "KEY", ctx);
    CHECK(req1.has_value() && !req1->body.has_value());
    CHECK(req1->parse_mode == Mode::RefreshBeginning);
    YoutubeLiveChatFragment frag;
    frag.continuation_id = "TOK1";
    frag.offset = 8000;
    frag.click_tracking_params = "CTP";
    CHECK(youtube_live_chat_advance(state, frag, true, false) ==
          Step::Continue);
    auto req2 = youtube_live_chat_next_request(state, "KEY", ctx);
    CHECK(req2.has_value() && req2->body.has_value());
    CHECK(req2->parse_mode == Mode::Replay);
    frag.continuation_id = std::nullopt;
    CHECK(youtube_live_chat_advance(state, frag, true, false) ==
          Step::Finish);
    CHECK(!youtube_live_chat_next_request(state, "KEY", ctx)
               .has_value());
    auto loop_state = youtube_live_chat_begin(
        "youtube_live_chat", std::string("A"));
    YoutubeLiveChatFragment repeat;
    repeat.continuation_id = "A";
    CHECK(youtube_live_chat_advance(loop_state, repeat, true,
                                    false) == Step::Looping);
    CHECK(loop_state.looping_detected);
    auto test_state = youtube_live_chat_begin(
        "youtube_live_chat", std::string("A"));
    CHECK(youtube_live_chat_advance(test_state, repeat, true,
                                    true) == Step::TestBreak);
    CHECK(youtube_live_chat_advance(test_state, repeat, false,
                                    false) == Step::Fail);
  }
  {
    Value pr = parse_json(
        "{\"videoDetails\":{\"videoId\":\"abc\"}}");
    CHECK(!youtube_invalid_player_response(pr, "abc").has_value());
    CHECK_EQ(youtube_invalid_player_response(pr, "xyz")
                 .value_or("?"),
             "abc");
    CHECK(youtube_needs_live_processing("post_live", false));
    CHECK(youtube_needs_live_processing("is_live", true));
    CHECK(!youtube_needs_live_processing("is_live", false));
  }
  {
    Value fmt = youtube_adjust_incomplete_format(
        parse_json("{\"preference\":5,\"format_note\":\"720p\"}"));
    CHECK_EQ(fmt.find("preference")->as_number(), -5.0);
    CHECK_EQ(fmt.get_string("format_note"), "720p (Last 2 hours)");
    Value fmts = youtube_set_audio_lang_from_orig_subs_lang(
        parse_json("[{\"acodec\":\"mp4a\"},"
                   "{\"acodec\":\"none\"},"
                   "{\"acodec\":\"opus\",\"language\":\"en\"}]"),
        "ja");
    CHECK_EQ(fmts.as_array()[0].get_string("language"), "ja");
    CHECK(fmts.as_array()[1].get_string("language").empty());
    CHECK_EQ(fmts.as_array()[2].get_string("language"), "en");
  }
  {
    auto clients = youtube_get_requested_clients(
        {"default", "-web", "ios", "bogus"}, {"web", "ios"},
        {"web", "ios", "android"});
    CHECK_EQ(clients.requested.size(), 3u);
    CHECK_EQ(clients.excluded.size(), 1u);
    CHECK_EQ(clients.excluded[0], "web");
  }
  {
    CHECK_EQ(youtube_feed_entry(
                 parse_json("{\"id\":[\"abc\"]}"), "id"),
             "abc");
    CHECK(youtube_feed_entry(parse_json("{}"), "id").empty());
    CHECK(youtube_extract_header_continuation(parse_json("[]"), false)
              .empty());
  }
  {
    CHECK(youtube_pot_format_skipped_message("v", "web", "https")
              .find("GVS PO Token") != std::string::npos);
    CHECK(youtube_pot_subtitles_skipped_message("v", "web")
              .find("subtitles") != std::string::npos);
  }
  {
    CHECK_EQ(youtube_append_client({"web", "ios"}, {"web", "ios"},
                                   {"web"}, {}),
             "ios");
    CHECK(youtube_append_client({"web"}, {"web"}, {}, {"web"})
              .empty());
  }
  {
    CHECK(youtube_player_js_variant_is_actual({"actual"}));
    CHECK(!youtube_player_js_variant_is_actual({"default"}));
  }
  {
    // _get_requested_clients full parity (oracle 2026-12-31)
    const std::string url = "https://www.youtube.com/watch?v=x";
    auto join = [](const std::vector<std::string>& v) {
      std::string out;
      for (const auto& s : v) out += (out.empty() ? "" : ",") + s;
      return out;
    };
    auto r = youtube_resolve_requested_clients({}, false, false,
                                               true, url);
    CHECK_EQ(join(r.clients), "tv_samsung,visionos");
    CHECK(r.warnings.empty() && !r.error);
    r = youtube_resolve_requested_clients({}, false, false, false,
                                          url);
    CHECK_EQ(join(r.clients), "visionos");
    CHECK_EQ(r.warnings.size(), size_t(1));
    CHECK(r.warnings[0].find("No supported JavaScript runtime") ==
          0);
    r = youtube_resolve_requested_clients({}, true, false, true,
                                          url);
    CHECK_EQ(join(r.clients), "tv_downgraded,web");
    r = youtube_resolve_requested_clients({"all"}, false, false,
                                          true, url);
    CHECK_EQ(join(r.clients),
             "tv,tv_downgraded,tv_samsung,tv_simply,web,web_safari,"
             "web_embedded,web_music,web_creator,mweb,android,"
             "android_vr,ios,ios_producer,visionos");
    r = youtube_resolve_requested_clients({"all"}, true, false,
                                          true, url);
    CHECK_EQ(join(r.clients),
             "tv,tv_downgraded,tv_samsung,web,web_safari,"
             "web_embedded,web_music,web_creator,mweb");
    CHECK_EQ(r.warnings.size(), size_t(6));
    r = youtube_resolve_requested_clients(
        {"web", "android", "web"}, false, false, true, url);
    CHECK_EQ(join(r.clients), "web,android");
    r = youtube_resolve_requested_clients({"default", "-visionos"},
                                          false, false, true, url);
    CHECK_EQ(join(r.clients), "tv_samsung");
    r = youtube_resolve_requested_clients(
        {"-visionos", "-tv_samsung"}, false, false, true, url);
    CHECK(r.error && *r.error == "No player clients have been "
                                 "requested");
    r = youtube_resolve_requested_clients(
        {"bogus", "_hidden", "WEB"}, false, false, true, url);
    CHECK_EQ(join(r.clients), "tv_samsung,visionos");
    CHECK_EQ(r.warnings.size(), size_t(3));
    CHECK_EQ(r.warnings[0], "Skipping unsupported client \"bogus\"");
    r = youtube_resolve_requested_clients({"android"}, true, false,
                                          true, url);
    CHECK(r.clients.empty() && !r.error);
    CHECK_EQ(r.warnings.size(), size_t(1));
    r = youtube_resolve_requested_clients(
        {}, true, false, true, "https://music.youtube.com/watch?v=x");
    CHECK_EQ(join(r.clients), "tv_downgraded,web,web_music");
    r = youtube_resolve_requested_clients({"web"}, true, false,
                                          true, url, true);
    CHECK_EQ(join(r.clients), "web,web_music");
    r = youtube_resolve_requested_clients(
        {"-web_music"}, true, false, true,
        "https://music.youtube.com/watch?v=x");
    CHECK_EQ(join(r.clients), "tv_downgraded,web,web_music");
    r = youtube_resolve_requested_clients(
        {"default", "all", "-web"}, false, false, true, url);
    CHECK_EQ(join(r.clients),
             "tv_samsung,visionos,tv,tv_downgraded,tv_simply,"
             "web_safari,web_embedded,web_music,web_creator,mweb,"
             "android,android_vr,ios,ios_producer");
    r = youtube_resolve_requested_clients({""}, false, false, true,
                                          url);
    CHECK_EQ(join(r.clients), "tv_samsung,visionos");
    CHECK_EQ(r.warnings[0], "Skipping unsupported client \"\"");
  }
  CHECK(youtube_live_lack_early_segments(1000000, 0) == false);
  CHECK(youtube_live_lack_early_segments(1000000, 500000) == true);
  {
    // _webpage_client (oracle 2026.12.12)
    CHECK_EQ(youtube_webpage_client(std::nullopt).client,
             std::string("web"));
    CHECK_EQ(youtube_webpage_client(std::string("web_safari")).client,
             std::string("web_safari"));
    auto bad = youtube_webpage_client(std::string("ios"));
    CHECK_EQ(bad.client, std::string("web"));
    CHECK(bad.warning.has_value());
  }
  {
    // _get_config_po_token (oracle cases, placeholder tokens only)
    auto ok = youtube_get_config_po_token({"web.gvs+QUJD"}, "web", "gvs");
    CHECK(ok.token && *ok.token == "QUJD");
    auto legacy = youtube_get_config_po_token({"web+QUJD"}, "web", "gvs");
    CHECK(legacy.token && *legacy.token == "QUJD");
    CHECK_EQ(legacy.debug.size(), 1u);
    auto upper =
        youtube_get_config_po_token({"WEB.GVS+QUJDRA=="}, "web", "gvs");
    CHECK(upper.token && *upper.token == "QUJDRA==");
    CHECK(!youtube_get_config_po_token({"ios.gvs+QUJD"}, "web", "gvs")
               .token.has_value());
    CHECK(!youtube_get_config_po_token({"web.player+QUJD"}, "web", "gvs")
               .token.has_value());
    auto empty = youtube_get_config_po_token({"web.gvs+!!!"}, "web", "gvs");
    CHECK(empty.token && empty.token->empty());
    auto badfmt = youtube_get_config_po_token({"bogus"}, "web", "gvs");
    CHECK(!badfmt.token.has_value());
    CHECK_EQ(badfmt.warnings.size(), 1u);
    auto badpad =
        youtube_get_config_po_token({"web.gvs+QUJD-_"}, "web", "gvs");
    CHECK(!badpad.token.has_value());
    CHECK_EQ(badpad.warnings.size(), 1u);
  }
  {
    // _report_pot_* severity (oracle defaults)
    CHECK(!youtube_pot_format_skipped_is_warning("web"));
    CHECK(!youtube_pot_format_skipped_is_warning("tv_samsung"));
    CHECK(youtube_pot_format_skipped_is_warning("ios"));
    CHECK(!youtube_pot_subtitles_skipped_is_warning("ios", false));
    CHECK(youtube_pot_subtitles_skipped_is_warning("ios", true));
    CHECK(!youtube_pot_subtitles_skipped_is_warning("web", true));
  }
  {
    // _prepare_live_from_start_formats transform
    std::vector<Value> formats = {
        parse_json(R"({"format_id":"a","is_from_start":true})"),
        parse_json(R"({"format_id":"b"})"),
        parse_json(R"({"format_id":"c","is_from_start":false})")};
    auto live = youtube_prepare_live_from_start_formats(formats, true);
    CHECK_EQ(live.size(), 1u);
    CHECK_EQ(live[0].get_string("protocol"),
             std::string("http_dash_segments_generator"));
    CHECK(live[0].get_bool("is_live"));
    auto done = youtube_prepare_live_from_start_formats(formats, false);
    CHECK_EQ(done.size(), 1u);
    CHECK_EQ(done[0].get_string("protocol"),
             std::string("http_dash_segments"));
    CHECK(!done[0].contains("is_from_start"));
  }
  CHECK_EQ(youtube_live_adaptive_url_feed_delay(0), 18000);
  CHECK_EQ(youtube_live_adaptive_url_feed_delay(16), 5);
  CHECK(!youtube_live_adaptive_should_stop(30));
  CHECK(youtube_live_adaptive_should_stop(31));
  {
    auto id = youtube_player_data_cache_id(
        "sts", kMain, {std::string("extra"), std::nullopt});
    CHECK_EQ(id.first, std::string("youtube-sts"));
    CHECK(id.second.find("extra") != std::string::npos);
  }
  return test_finish("youtube_video");

}
