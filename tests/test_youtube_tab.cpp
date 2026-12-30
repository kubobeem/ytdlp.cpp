// Tests for youtube_tab.cpp; expected values from Python oracle
// (_tab.py _extract_video/_extract_channel_renderer/_grid_entries,
// run 2026-12-25).
#include "youtube_tab.hpp"
#include <string>
#include "test_common.hpp"
using namespace ytdlp;
static const char* kVideo = R"JSON({"videoId":"abc123","title":{"runs":[{"text":"Hello"}]},"lengthText":{"simpleText":"1:23"},"shortBylineText":{"runs":[{"text":"Chan","navigationEndpoint":{"browseEndpoint":{"browseId":"UC1234567890123456789012","canonicalBaseUrl":"/@chan"}}}]},"publishedTimeText":{"simpleText":"streamed 2 days ago"},"viewCountText":{"simpleText":"1,234 views"},"thumbnail":{"thumbnails":[{"url":"https://i.ytimg.com/vi/abc/hq.jpg","width":480,"height":360}]},"ownerBadges":[{"metadataBadgeRenderer":{"icon":{"iconType":"CHECK_CIRCLE_THICK"}}}]})JSON";
int main() {
  Value v = youtube_extract_video_renderer(parse_json(kVideo));
  CHECK_EQ(v.get_string("_type"), std::string("url"));
  CHECK_EQ(v.get_string("ie_key"), std::string("Youtube"));
  CHECK_EQ(v.get_string("url"),
           std::string("https://www.youtube.com/watch?v=abc123"));
  CHECK_EQ(v.get_string("title"), std::string("Hello"));
  CHECK(v.find("description")->is_null());
  CHECK_EQ(v.get_number("duration"), 83.0);
  CHECK_EQ(v.get_string("channel_id"),
           std::string("UC1234567890123456789012"));
  CHECK_EQ(v.get_string("channel"), std::string("Chan"));
  CHECK_EQ(v.get_string("uploader_id"), std::string("@chan"));
  CHECK_EQ(v.get_string("uploader_url"),
           std::string("https://www.youtube.com/@chan"));
  CHECK_EQ(v.get_number("view_count"), 1234.0);
  CHECK_EQ(v.get_string("live_status"), std::string("was_live"));
  CHECK(v.get_bool("channel_is_verified"));
  CHECK(v.find("timestamp")->is_null());
  CHECK_EQ(v.find("thumbnails")->as_array().size(), 1u);

  // shorts overlay + live badge + approximate date
  Value s = youtube_extract_video_renderer(
      parse_json(R"JSON({"videoId":"s1","title":{"simpleText":"S"},"thumbnailOverlays":[{"thumbnailOverlayTimeStatusRenderer":{"style":"SHORTS","text":{"simpleText":"0:30"}}}],"publishedTimeText":{"simpleText":"2 days ago"}})JSON"),
      true, 1735689600);
  CHECK_EQ(s.get_string("url"), std::string("https://www.youtube.com/shorts/s1"));
  CHECK_EQ(s.get_number("duration"), 30.0);
  CHECK_EQ(s.get_number("timestamp"), 1735689600.0 - 2 * 86400);

  // upcoming -> concurrent_view_count
  Value u = youtube_extract_video_renderer(parse_json(
      R"JSON({"videoId":"u1","upcomingEventData":{"startTime":"1735776000"},"viewCountText":{"simpleText":"No views"}})JSON"));
  CHECK_EQ(u.get_string("live_status"), std::string("is_upcoming"));
  CHECK_EQ(u.get_number("concurrent_view_count"), 0.0);
  CHECK_EQ(u.get_number("release_timestamp"), 1735776000.0);

  Value c = youtube_extract_channel_renderer(parse_json(
      R"JSON({"channelId":"UC1234567890123456789012","title":{"simpleText":"Chan"},"subscriberCountText":{"simpleText":"@chan"},"videoCountText":{"simpleText":"1.2M subscribers"},"descriptionSnippet":{"simpleText":"desc"}})JSON"));
  CHECK_EQ(c.get_string("ie_key"), std::string("YoutubeTab"));
  CHECK_EQ(c.get_string("uploader_id"), std::string("@chan"));
  CHECK_EQ(c.get_number("channel_follower_count"), 1200000.0);
  CHECK(c.find("playlist_count")->is_null());
  CHECK_EQ(c.get_string("description"), std::string("desc"));

  auto basic = youtube_extract_basic_item_renderer(
      parse_json(R"JSON({"gridVideoRenderer":{"videoId":"x"}})JSON"));
  CHECK(basic.has_value());
  CHECK_EQ(basic->get_string("videoId"), std::string("x"));
  CHECK(!youtube_extract_basic_item_renderer(
             parse_json(R"JSON({"unknownRenderer":{}})JSON"))
             .has_value());

  Value grid = parse_json(std::string(R"JSON({"items":[{"playlistRenderer":{"playlistId":"PLx","title":{"simpleText":"P"}}},{"videoRenderer":)JSON") +
                          kVideo + "}]}");
  auto entries = youtube_grid_entries(grid);
  CHECK_EQ(entries.size(), 2u);
  CHECK_EQ(entries[0].get_string("url"),
           std::string("https://www.youtube.com/playlist?list=PLx"));
  CHECK_EQ(entries[0].get_string("ie_key"), std::string("YoutubeTab"));
  CHECK_EQ(entries[1].get_string("id"), std::string("abc123"));

  // lockupViewModel (oracle 2026-12-25; channel_id/uploader_id are
  // present here where the downloader-less Python oracle dropped
  // them via _search_regex failure inside traverse_obj)
  auto lock = youtube_extract_lockup_view_model(parse_json(
      R"JSON({"contentId":"vid1","contentType":"LOCKUP_CONTENT_TYPE_VIDEO","contentImage":{"thumbnailViewModel":{"image":{"sources":[{"url":"https://i/1.jpg","width":10}]},"overlays":[{"thumbnailBottomOverlayViewModel":{"badges":[{"thumbnailBadgeViewModel":{"text":"12:34","badgeStyle":"THUMBNAIL_OVERLAY_BADGE_STYLE_DEFAULT"}}]}}]}},"metadata":{"lockupMetadataViewModel":{"title":{"content":"My Vid"},"metadata":{"contentMetadataViewModel":{"metadataRows":[{"metadataParts":[{"text":{"content":"Chan","commandRuns":[{"onTap":{"innertubeCommand":{"browseEndpoint":{"browseId":"UC1234567890123456789012","canonicalBaseUrl":"/@chan"}}}}]}}]},{"metadataParts":[{"text":{"content":"1.2K views"}},{"text":{"content":"Streamed 3 days ago"},"accessibilityLabel":"x"}]}]}}}}})JSON"),
      true, 1735689600);
  CHECK(lock.has_value());
  CHECK_EQ(lock->get_string("ie_key"), std::string("Youtube"));
  CHECK_EQ(lock->get_string("title"), std::string("My Vid"));
  CHECK_EQ(lock->get_number("duration"), 754.0);
  CHECK_EQ(lock->get_number("view_count"), 1200.0);
  CHECK_EQ(lock->get_string("live_status"), std::string("was_live"));
  CHECK_EQ(lock->get_number("timestamp"), 1735689600.0 - 3 * 86400);
  CHECK_EQ(lock->get_string("channel"), std::string("Chan"));
  CHECK_EQ(lock->get_string("channel_id"),
           std::string("UC1234567890123456789012"));
  CHECK_EQ(lock->get_string("uploader_id"), std::string("@chan"));
  CHECK_EQ(lock->find("thumbnails")->as_array().size(), 1u);
  auto lock_pl = youtube_extract_lockup_view_model(parse_json(
      R"JSON({"contentId":"PL1","contentType":"LOCKUP_CONTENT_TYPE_PLAYLIST","contentImage":{"collectionThumbnailViewModel":{"primaryThumbnail":{"thumbnailViewModel":{"image":{"sources":[{"url":"https://i/2.jpg"}]}}}}},"metadata":{"lockupMetadataViewModel":{"title":{"content":"PL title"},"metadata":{"contentMetadataViewModel":{"metadataRows":[]}}}}})JSON"));
  CHECK(lock_pl.has_value());
  CHECK_EQ(lock_pl->get_string("ie_key"), std::string("YoutubeTab"));
  CHECK_EQ(lock_pl->get_string("url"),
           std::string("https://www.youtube.com/playlist?list=PL1"));
  CHECK(!youtube_extract_lockup_view_model(parse_json(
             R"JSON({"contentId":"x","contentType":"LOCKUP_CONTENT_TYPE_X"})JSON"))
             .has_value());

  auto rich = youtube_rich_entries(parse_json(
      R"JSON({"content":{"shortsLockupViewModel":{"entityId":"e1","onTap":{"innertubeCommand":{"reelWatchEndpoint":{"videoId":"sh1"}}},"overlayMetadata":{"primaryText":{"content":"Short T"},"secondaryText":{"content":"5K views"}},"thumbnailViewModel":{"thumbnailViewModel":{"image":{"sources":[{"url":"https://i/s.jpg"}]}}}}}})JSON"));
  CHECK_EQ(rich.size(), 1u);
  CHECK_EQ(rich[0].get_string("url"),
           std::string("https://www.youtube.com/shorts/sh1"));
  CHECK_EQ(rich[0].get_string("title"), std::string("Short T"));
  CHECK_EQ(rich[0].get_number("view_count"), 5000.0);

  auto music = youtube_music_responsive_list_entry(parse_json(
      R"JSON({"playlistItemData":{"videoId":"m1"},"flexColumns":[{"musicResponsiveListItemFlexColumnRenderer":{"text":{"runs":[{"text":"Song"}]}}}]})JSON"));
  CHECK(music.has_value());
  CHECK_EQ(music->get_string("title"), std::string("Song"));
  CHECK_EQ(music->get_string("url"),
           std::string("https://music.youtube.com/watch?v=m1"));
  auto music2 = youtube_music_responsive_list_entry(parse_json(
      R"JSON({"navigationEndpoint":{"watchEndpoint":{"playlistId":"PLm","videoId":"mv"}}})JSON"));
  CHECK_EQ(music2->get_string("url"),
           std::string("https://music.youtube.com/watch?v=mv&list=PLm"));
  CHECK_EQ(music2->get_string("id"), std::string("PLm"));

  auto shelf = youtube_shelf_entries(parse_json(
      R"JSON({"title":{"simpleText":"Shelf"},"endpoint":{"commandMetadata":{"webCommandMetadata":{"url":"/playlist?list=PLs"}}},"content":{"gridRenderer":{"items":[{"playlistRenderer":{"playlistId":"PLg","title":{"simpleText":"G"}}}]}}})JSON"));
  CHECK_EQ(shelf.size(), 2u);
  CHECK_EQ(shelf[0].get_string("url"),
           std::string("https://www.youtube.com/playlist?list=PLs"));
  CHECK_EQ(shelf[0].get_string("title"), std::string("Shelf"));
  CHECK_EQ(shelf[1].get_string("id"), std::string("PLg"));

  auto ple = youtube_playlist_entries(parse_json(
      R"JSON({"contents":[{"playlistVideoRenderer":{"videoId":"pv1","title":{"simpleText":"PV"},"lengthText":{"simpleText":"0:10"}}},{"foo":{}}]})JSON"));
  CHECK_EQ(ple.size(), 1u);
  CHECK_EQ(ple[0].get_string("id"), std::string("pv1"));

  // _extract_entries dispatch (oracle 2026-12-25: rich, video,
  // hashtag, post attachment + inline link, report history)
  std::optional<Value> cont;
  auto dispatched = youtube_extract_entries(
      parse_json(
          R"JSON({"contents":[{"richItemRenderer":{"content":{"videoRenderer":{"videoId":"rich1","title":{"simpleText":"R"}}}}},{"itemSectionRenderer":{"contents":[{"videoRenderer":{"videoId":"v1","title":{"simpleText":"V1"}}},{"hashtagTileRenderer":{"hashtag":{"simpleText":"#cats"},"onTapCommand":{"commandMetadata":{"webCommandMetadata":{"url":"/hashtag/cats"}}}}},{"backstagePostThreadRenderer":{"post":{"backstagePostRenderer":{"backstageAttachment":{"videoRenderer":{"videoId":"post1","title":{"simpleText":"P"}}},"contentText":{"runs":[{"navigationEndpoint":{"urlEndpoint":{"url":"https://www.youtube.com/watch?v=link1234567"}}},{"navigationEndpoint":{"urlEndpoint":{"url":"https://example.com/x"}}},{"navigationEndpoint":{"urlEndpoint":{"url":"https://www.youtube.com/watch?v=post1"}}}]}}}}},{"unknownRenderer":{}}]}},{"reportHistorySectionRenderer":{"table":{"tableRenderer":{"rows":[{"reportHistoryTableRowRenderer":{"cells":[{"reportHistoryTableCellRenderer":{"cell":{"reportHistoryTableTextCellRenderer":{"text":{"runs":[{"navigationEndpoint":{"commandMetadata":{"webCommandMetadata":{"url":"/watch?v=rep1"}}}}]}}}}}]}}]}}}}]})JSON"),
      cont);
  CHECK_EQ(dispatched.size(), 6u);
  CHECK_EQ(dispatched[0].get_string("id"), std::string("rich1"));
  CHECK_EQ(dispatched[1].get_string("id"), std::string("v1"));
  CHECK_EQ(dispatched[2].get_string("ie_key"), std::string("YoutubeTab"));
  CHECK_EQ(dispatched[2].get_string("url"),
           std::string("https://youtube.com/hashtag/cats"));
  CHECK_EQ(dispatched[2].get_string("title"), std::string("#cats"));
  CHECK_EQ(dispatched[3].get_string("id"), std::string("post1"));
  CHECK_EQ(dispatched[4].get_string("id"), std::string("link1234567"));
  CHECK_EQ(dispatched[5].get_string("url"),
           std::string("https://www.youtube.com/watch?v=rep1"));
  CHECK(!cont.has_value());

  // continuation comes from the section renderer (oracle TOK123/CTP)
  std::optional<Value> cont2;
  auto with_cont = youtube_extract_entries(
      parse_json(
          R"JSON({"contents":[{"itemSectionRenderer":{"contents":[{"videoRenderer":{"videoId":"v2"}}],"continuations":[{"nextContinuationData":{"continuation":"TOK123","clickTrackingParams":"CTP"}}]}}]})JSON"),
      cont2);
  CHECK_EQ(with_cont.size(), 1u);
  CHECK(cont2.has_value());
  CHECK_EQ(cont2->get_string("continuation"), std::string("TOK123"));
  {
    CHECK_EQ(youtube_get_uncropped(
                 std::string("https://yt3.example/avatar=s88"))
                 .value_or(""),
             "https://yt3.example/avatar=s0");
    CHECK(!youtube_get_uncropped(std::nullopt).has_value());
    Value tabs = parse_json(
        "[{\"title\":\"Videos\",\"endpoint\":"
        "{\"commandMetadata\":{\"webCommandMetadata\":"
        "{\"url\":\"/@chan/videos\"}}}}"
        ",{\"title\":\"Home\"}"
        ",{\"title\":\"Join\","
        "\"tabIdentifier\":\"TAB_ID_SPONSORSHIPS\"}]");
    CHECK(youtube_has_tab(tabs, "videos"));
    CHECK(youtube_has_tab(tabs, "featured"));
    CHECK(youtube_has_tab(tabs, "membership"));
    CHECK(!youtube_has_tab(tabs, "shorts"));
  }
  {
    Value resp = parse_json(
        "{\"contents\":{\"twoColumnBrowseResultsRenderer\":"
        "{\"tabs\":[{\"tabRenderer\":{\"title\":\"Home\"}},"
        "{\"tabRenderer\":{\"title\":\"Videos\","
        "\"selected\":true}},"
        "{\"expandableTabRenderer\":{\"title\":\"More\"}}]}}}");
    auto renderers = youtube_extract_tab_renderers(resp);
    CHECK_EQ(renderers.size(), size_t(3));
    Value tabs{Value::Array(renderers)};
    auto selected = youtube_extract_selected_tab(tabs);
    CHECK(selected &&
          selected->get_string("title") == "Videos");
    Value data = parse_json(
        "{\"sidebar\":{\"playlistSidebarRenderer\":"
        "{\"items\":[{\"playlistSidebarPrimaryInfoRenderer\":"
        "{\"title\":{\"simpleText\":\"PL\"}}}]}}}");
    auto sidebar = youtube_extract_sidebar_info_renderer(
        data, "playlistSidebarPrimaryInfoRenderer");
    CHECK(sidebar.has_value());
    CHECK(!youtube_extract_sidebar_info_renderer(data, "nope")
               .has_value());
  }
  {
    CHECK_EQ(youtube_availability(true, std::nullopt, std::nullopt,
                                  std::nullopt, std::nullopt)
                 .value_or(""),
             "private");
    CHECK_EQ(youtube_availability(false, false, false, false, false)
                 .value_or(""),
             "public");
    Value priv = parse_json(
        "{\"header\":{\"playlistHeaderRenderer\":"
        "{\"privacy\":\"PRIVATE\"}}}");
    CHECK_EQ(youtube_extract_availability(priv).value_or(""),
             "private");
    Value unlisted = parse_json(
        "{\"microformat\":{\"microformatDataRenderer\":"
        "{\"unlisted\":true}}}");
    CHECK_EQ(youtube_extract_availability(unlisted).value_or(""),
             "unlisted");
    Value pub = parse_json(
        "{\"header\":{\"playlistHeaderRenderer\":"
        "{\"privacy\":\"PUBLIC\"}}}");
    CHECK_EQ(youtube_extract_availability(pub).value_or(""),
             "public");
    CHECK(!youtube_extract_availability(parse_json("{}")).has_value());
  }
  {
    Value contents = parse_json(
        "[{\"richItemRenderer\":{\"content\":"
        "{\"videoRenderer\":{\"videoId\":\"abc12345678\","
        "\"title\":{\"simpleText\":\"T\"}}}}},"
        "{\"richSectionRenderer\":{}}]");
    auto entries = youtube_rich_grid_entries(contents);
    CHECK_EQ(entries.size(), size_t(1));
    Value shelf = parse_json(
        "{\"content\":{\"gridRenderer\":{\"items\":"
        "[{\"gridVideoRenderer\":{\"videoId\":\"abc12345678\","
        "\"title\":{\"simpleText\":\"T\"}}}]}}}");
    auto shelf_entries = youtube_shelf_entries_from_content(shelf);
    CHECK_EQ(shelf_entries.size(), size_t(1));
    CHECK(youtube_shelf_entries_from_content(parse_json("{}"))
              .empty());
  }
  {
    Value notif = parse_json(
        "{\"navigationEndpoint\":{\"watchEndpoint\":"
        "{\"videoId\":\"abc12345678\"}},"
        "\"shortMessage\":{\"simpleText\":"
        "\"Chan uploaded: My Video\"},"
        "\"contextualMenu\":{\"menuRenderer\":{\"items\":"
        "[{}, {\"menuServiceItemRenderer\":{\"text\":"
        "{\"runs\":[{\"text\":\"x\"},"
        "{\"text\":\"Chan\"}]}}}]}}}");
    auto entry = youtube_extract_notification_renderer(notif);
    CHECK(entry &&
          entry->get_string("url") ==
              "https://www.youtube.com/watch?v=abc12345678");
    CHECK(entry && entry->get_string("title") == "My Video");
    CHECK(entry && entry->get_string("channel") == "Chan");
    Value resp = parse_json(
        "{\"actions\":[{\"appendContinuationItemsAction\":"
        "{\"continuationItems\":"
        "[{\"notificationRenderer\":"
        "{\"navigationEndpoint\":{\"watchEndpoint\":"
        "{\"videoId\":\"abc12345678\"}}}}]}}]}");
    std::optional<Value> cont;
    auto entries = youtube_extract_notification_menu(resp, &cont);
    CHECK_EQ(entries.size(), size_t(1));
    CHECK(!cont.has_value());
  }
  {
    Value data = parse_json(
        "{\"metadata\":{\"channelMetadataRenderer\":"
        "{\"title\":\"Chan\","
        "\"externalId\":\"UC1234567890123456789012\","
        "\"description\":\"about\","
        "\"vanityChannelUrl\":"
        "\"https://www.youtube.com/@chan\"}},"
        "\"microformat\":{\"microformatDataRenderer\":"
        "{\"tags\":[\"a\",\"b\"]}}}");
    Value info = youtube_extract_metadata_from_tabs("x", data);
    CHECK_EQ(info.get_string("id"), "UC1234567890123456789012");
    CHECK_EQ(info.get_string("title"), "Chan");
    CHECK_EQ(info.get_string("channel"), "Chan");
    CHECK_EQ(info.get_string("uploader_id"), "@chan");
    CHECK_EQ(info.find("tags")->as_array().size(), size_t(2));
    Value pl = youtube_extract_metadata_from_tabs(
        "PL123", parse_json("{}"));
    CHECK_EQ(pl.get_string("title"), "PL123");
  }
  {
    Value info = parse_json(
        "{\"_type\":\"url\","
        "\"url\":\"https://www.youtube.com/watch?v=x\"}");
    Value out = youtube_smuggle_info(
        info, parse_json("{\"is_music_url\":true}"));
    CHECK_EQ(out.get_string("url"),
             "https://music.youtube.com/watch?v=x");
    Value other = youtube_smuggle_info(
        parse_json("{\"_type\":\"playlist\",\"url\":\"u\"}"),
        parse_json("{\"is_music_url\":true}"));
    CHECK_EQ(other.get_string("url"), "u");
  }
  {
    Value empty = youtube_empty_playlist("PL1", parse_json("{}"));
    CHECK_EQ(empty.get_string("_type"), "playlist");
    CHECK_EQ(empty.get_string("id"), "PL1");
    CHECK(empty.find("entries")->as_array().empty());
    Value req = youtube_search_request_data("cats", "abc");
    CHECK_EQ(req.get_string("query"), "cats");
    CHECK_EQ(req.get_string("params"), "abc");
  }
  {
    CHECK(youtube_is_playlist_data(parse_json(
        "{\"metadata\":{\"playlistMetadataRenderer\":{}}}")));
    CHECK(!youtube_is_playlist_data(parse_json("{}")));
    Value query = youtube_reload_unavailable_query("PL1");
    CHECK_EQ(query.get_string("browseId"), "VLPL1");
    CHECK(youtube_playlist_authcheck_message(true, true).empty());
    CHECK(!youtube_playlist_authcheck_message(false, true).empty());
  }
  {
    CHECK_EQ(youtube_tabs_title(
                 parse_json("{\"title\":\"Channel\"}"),
                 parse_json("{\"title\":\"Videos\"}")),
             "Channel - Videos");
    CHECK_EQ(youtube_tab_endpoint_name(parse_json(
                 "{\"endpoint\":{\"browseEndpoint\":{}}}")),
             "browse");
    CHECK_EQ(youtube_tab_endpoint_name(parse_json(
                 "{\"endpoint\":{\"watchEndpoint\":{}}}")),
             "next");
  }
  CHECK_EQ(youtube_inline_playlist_start({"a", "b", "c"}, "a"), 1);
  CHECK_EQ(youtube_inline_playlist_start({"a", "b"}, "x"), 0);
  return test_finish("test_youtube_tab");
}
