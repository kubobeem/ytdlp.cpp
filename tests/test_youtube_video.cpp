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
           std::string("Eg0SC2RRdzR3OVdnWGNRGAYyIhEiC2RRdzR3OVdn"
                       "WGNRMAB4AjAAQhBjb21tZW50cy1zZWN0aW9u"));
  CHECK_EQ(youtube_generate_comment_continuation("abc"),
           std::string("Eg0SC2FiYxgGMiIRIgthYmMwAHgCMABCEGNvbW1l"
                       "bnRzLXNlY3Rpb24="));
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
    CHECK(lf.fragment.find("\"isLive\":true") !=
          std::string::npos);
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
  CHECK(youtube_live_lack_early_segments(1000000, 0) == false);
  CHECK(youtube_live_lack_early_segments(1000000, 500000) == true);
  return test_finish("youtube_video");

}
