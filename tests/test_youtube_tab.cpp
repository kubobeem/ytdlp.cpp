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
    // Sidebar badges/dropdown never seen (upstream tuple bug);
    // header dropdown: first selected entry wins (oracle 2026-12-31).
    auto sidebar_priv = parse_json(
        "{\"sidebar\":{\"playlistSidebarRenderer\":{\"items\":"
        "[{\"playlistSidebarPrimaryInfoRenderer\":{\"badges\":"
        "[{\"metadataBadgeRenderer\":{\"icon\":{\"iconType\":"
        "\"PRIVACY_PRIVATE\"}}}]}}]}}}");
    CHECK(!youtube_extract_availability(sidebar_priv).has_value());
    auto header_form = [](const char* first, const char* second) {
      std::string entries =
          std::string("{\"privacyDropdownItemRenderer\":{\"isSelected\":"
                      "true,\"icon\":{\"iconType\":\"") +
          first + "\"}}}";
      if (second)
        entries += std::string(",{\"privacyDropdownItemRenderer\":{"
                               "\"isSelected\":true,\"icon\":"
                               "{\"iconType\":\"") +
                   second + "\"}}}";
      return parse_json(
          "{\"header\":{\"playlistHeaderRenderer\":{\"privacyForm\":"
          "{\"dropdownFormFieldRenderer\":{\"dropdown\":"
          "{\"dropdownRenderer\":{\"entries\":[" +
          entries + "]}}}}}}}");
    };
    CHECK_EQ(youtube_extract_availability(
                 header_form("PRIVACY_PRIVATE", "PRIVACY_PUBLIC"))
                 .value_or(""),
             "private");
    CHECK_EQ(youtube_extract_availability(
                 header_form("PRIVACY_PUBLIC", "PRIVACY_PRIVATE"))
                 .value_or(""),
             "public");
    CHECK_EQ(youtube_extract_availability(
                 header_form("PRIVACY_UNLISTED", nullptr))
                 .value_or(""),
             "unlisted");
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
  {
    // _extract_inline_playlist query construction
    Value playlist = parse_json(
        R"({"contents":[{"playlistPanelVideoRenderer":{"navigationEndpoint":{"watchEndpoint":{"videoId":"NEXT1","index":7,"params":"XYZ"}}}}]})");
    Value q = youtube_inline_playlist_query(playlist, "PL1", "LAST1", 5);
    CHECK_EQ(q.get_string("playlistId"), std::string("PL1"));
    CHECK_EQ(q.get_string("videoId"), std::string("NEXT1"));
    CHECK_EQ(q.get_number("index"), 7.0);
    CHECK_EQ(q.get_string("params"), std::string("XYZ"));
    Value q2 = youtube_inline_playlist_query(parse_json("{}"), "PL1",
                                            "LAST1", 5);
    CHECK_EQ(q2.get_string("videoId"), std::string("LAST1"));
    CHECK_EQ(q2.get_number("index"), 5.0);
    CHECK_EQ(q2.get_string("params"), std::string("OAE%3D"));
  }
  {
    // _notification_menu_entries continuation query
    Value cont = parse_json(
        R"({"continuationEndpoint":{"getNotificationMenuEndpoint":{"ctoken":"CT1"}}})");
    CHECK_EQ(youtube_notification_menu_query(cont).get_string("ctoken"),
             std::string("CT1"));
    CHECK(youtube_notification_menu_query(std::nullopt)
              .as_object()
              .empty());
  }
  {
    // _extract_metadata_from_tabs full fields (oracle fixture,
    // upstream yt-dlp 2026.12.12, now pinned for modified_date)
    Value chan = youtube_extract_metadata_from_tabs(
        "x",
        parse_json(
            "{\"metadata\":{\"channelMetadataRenderer\":{\"title\":"
            "\"Chan\",\"externalId\":\"UC1234567890123456789012\","
            "\"description\":\"about\",\"keywords\":\"alpha \\\"beta "
            "gamma\\\" delta\",\"vanityChannelUrl\":"
            "\"https://www.youtube.com/@chan\",\"avatar\":"
            "{\"thumbnails\":[{\"url\":"
            "\"https://yt3.example/avatar=s88-c\",\"width\":88}]}}},"
            "\"header\":{\"c4TabbedHeaderRenderer\":"
            "{\"subscriberCountText\":{\"simpleText\":"
            "\"1.23M subscribers\"},\"banner\":{\"thumbnails\":"
            "[{\"url\":\"https://yt3.example/banner=w1060\","
            "\"width\":1060}]},\"badges\":[{\"metadataBadgeRenderer\":"
            "{\"icon\":{\"iconType\":\"CHECK_CIRCLE_THICK\"}}}]}}"
            ",\"microformat\":{\"microformatDataRenderer\":"
            "{\"tags\":[],\"noindex\":false}}}"),
        1798716860);
    CHECK_EQ(chan.get_number("channel_follower_count"), 1230000.0);
    CHECK(chan.get_bool("channel_is_verified"));
    CHECK_EQ(chan.get_string("availability"), "public");
    CHECK_EQ(chan.find("tags")->as_array().size(), size_t(3));
    CHECK_EQ(chan.find("tags")->as_array()[1].as_string(),
             "beta gamma");
    CHECK_EQ(chan.find("thumbnails")->as_array().size(), size_t(4));
    CHECK_EQ(chan.find("thumbnails")->as_array()[1].get_string("id"),
             "avatar_uncropped");
    CHECK_EQ(chan.find("thumbnails")->as_array()[1].get_string("url"),
             "https://yt3.example/avatar=s0");
    CHECK_EQ(chan.find("thumbnails")->as_array()[2].get_number(
                 "preference"),
             -10.0);
    CHECK_EQ(chan.find("thumbnails")->as_array()[3].get_string("id"),
             "banner_uncropped");
    CHECK_EQ(chan.get_string("channel_url"),
             "https://www.youtube.com/channel/"
             "UC1234567890123456789012");
    CHECK_EQ(chan.get_string("uploader"), "Chan");
    CHECK(chan.find("view_count")->is_null());
    CHECK(chan.find("modified_date")->is_null());

    Value pl = youtube_extract_metadata_from_tabs(
        "PL123",
        parse_json(
            "{\"metadata\":{\"playlistMetadataRenderer\":"
            "{\"title\":\"My PL\",\"description\":\"pldesc\"}},"
            "\"header\":{\"playlistHeaderRenderer\":"
            "{\"privacy\":\"UNLISTED\",\"viewCountText\":"
            "{\"simpleText\":\"1,234 views\"},\"byline\":"
            "[{\"playlistBylineRenderer\":{\"text\":"
            "{\"simpleText\":\"42 videos\"}}},"
            "{\"playlistBylineRenderer\":{\"text\":"
            "{\"simpleText\":\"Updated today\"}}}],\"ownerText\":"
            "{\"runs\":[{\"text\":\"Owner Chan\","
            "\"navigationEndpoint\":{\"browseEndpoint\":"
            "{\"browseId\":\"UC1234567890123456789012\","
            "\"canonicalBaseUrl\":\"/@owner\"}}}]},"
            "\"playlistHeaderBanner\":"
            "{\"heroPlaylistThumbnailRenderer\":{\"thumbnail\":"
            "{\"thumbnails\":[{\"url\":"
            "\"https://i.example/pl.jpg\"}]}}}}}}"),
        1798716860);
    CHECK_EQ(pl.get_string("availability"), "unlisted");
    CHECK_EQ(pl.get_string("channel"), "Owner Chan");
    CHECK_EQ(pl.get_string("channel_id"),
             "UC1234567890123456789012");
    CHECK_EQ(pl.get_string("uploader_id"), "@owner");
    CHECK_EQ(pl.get_number("view_count"), 1234.0);
    CHECK_EQ(pl.get_number("playlist_count"), 42.0);
    CHECK_EQ(pl.get_string("modified_date"), "20261231");
    CHECK_EQ(pl.find("thumbnails")->as_array().size(), size_t(1));
    CHECK(pl.find("channel_follower_count")->is_null());
  }
  {
    // _grid_entries generic endpoint branch (oracle fixture)
    auto grid = youtube_grid_entries(parse_json(
        "{\"items\":["
        "{\"gridRenderer\":{\"navigationEndpoint\":"
        "{\"commandMetadata\":{\"webCommandMetadata\":"
        "{\"url\":\"/@chan/videos\"}}},\"title\":"
        "{\"simpleText\":\"Vids\"}}},"
        "{\"gridRenderer\":{\"navigationEndpoint\":"
        "{\"commandMetadata\":{\"webCommandMetadata\":"
        "{\"url\":\"/playlist?list=PLxyz\"}}},\"title\":"
        "{\"simpleText\":\"PL\"}}},"
        "{\"gridRenderer\":{\"navigationEndpoint\":"
        "{\"commandMetadata\":{\"webCommandMetadata\":"
        "{\"url\":\"/watch?v=abc12345678\"}}},\"title\":"
        "{\"simpleText\":\"W\"}}}]}"));
    CHECK_EQ(grid.size(), size_t(3));
    CHECK_EQ(grid[0].get_string("ie_key"), "YoutubeTab");
    CHECK_EQ(grid[0].get_string("id"), "@chan");
    CHECK_EQ(grid[1].get_string("id"), "PLxyz");
    CHECK_EQ(grid[2].get_string("ie_key"), "Youtube");
    CHECK_EQ(grid[2].get_string("id"), "abc12345678");
    // urljoin(base, None) == base upstream for shelf/hashtag
    auto shelf = youtube_shelf_entries(parse_json(
        "{\"title\":{\"simpleText\":\"S\"},\"content\":{}}"));
    CHECK_EQ(shelf.size(), size_t(1));
    CHECK_EQ(shelf[0].get_string("url"), "https://www.youtube.com");
    auto tag = youtube_hashtag_tile_entry(parse_json("{}"));
    CHECK(tag.has_value());
    CHECK_EQ(tag->get_string("url"), "https://youtube.com");
  }
  {
    // _search_results content_keys: first non-empty path wins.
    std::optional<Value> scont;
    auto vid = [](const char* id) {
      return std::string(
                 "{\"itemSectionRenderer\":{\"contents\":"
                 "[{\"videoRenderer\":{\"videoId\":\"") +
             id + "\",\"title\":{\"simpleText\":\"T\"}}}]}}";
    };
    auto sentries = youtube_search_entries_from_response(
        parse_json(
            "{\"contents\":{\"twoColumnSearchResultsRenderer\":"
            "{\"primaryContents\":{\"sectionListRenderer\":"
            "{\"contents\":[" +
            vid("s1") +
            ",{\"continuationItemRenderer\":"
            "{\"continuationEndpoint\":"
            "{\"continuationCommand\":{\"token\":\"TOK2\"},"
            "\"clickTrackingParams\":\"CTP2\"}}}]}}}},"
            "\"onResponseReceivedCommands\":"
            "[{\"appendContinuationItemsAction\":"
            "{\"continuationItems\":[" +
            vid("other") + "]}}]}"),
        scont);
    CHECK_EQ(sentries.size(), size_t(1));
    CHECK_EQ(sentries[0].get_string("id"), "s1");
    CHECK(scont.has_value());
    CHECK_EQ(scont->get_string("continuation"), "TOK2");
    CHECK_EQ(scont->find("clickTracking")
                 ->get_string("clickTrackingParams"),
             "CTP2");
    // Continuation page shape (onResponseReceivedCommands).
    sentries = youtube_search_entries_from_response(
        parse_json(
            "{\"onResponseReceivedCommands\":"
            "[{\"appendContinuationItemsAction\":"
            "{\"continuationItems\":[" +
            vid("s2") + "]}}]}"),
        scont);
    CHECK_EQ(sentries.size(), size_t(1));
    CHECK_EQ(sentries[0].get_string("id"), "s2");
    CHECK(!scont.has_value());
    // ytmusic tabbed shape.
    sentries = youtube_search_entries_from_response(
        parse_json(
            "{\"contents\":{\"tabbedSearchResultsRenderer\":"
            "{\"tabs\":[{\"tabRenderer\":{\"content\":"
            "{\"sectionListRenderer\":{\"contents\":[" +
            vid("m1") + "]}}}}]}}}"),
        scont);
    CHECK_EQ(sentries.size(), size_t(1));
    CHECK_EQ(sentries[0].get_string("id"), "m1");
    // continuationContents dict is variadic-wrapped.
    sentries = youtube_search_entries_from_response(
        parse_json(
            "{\"continuationContents\":"
            "{\"musicShelfContinuation\":{\"contents\":"
            "[{\"videoRenderer\":{\"videoId\":\"m2\","
            "\"title\":{\"simpleText\":\"T\"}}}]}}}"),
        scont);
    CHECK_EQ(sentries.size(), size_t(1));
    CHECK_EQ(sentries[0].get_string("id"), "m2");
    // reportHistorySectionRenderer without a table overwrites
    // an earlier continuation with None (upstream order).
    std::optional<Value> rcont;
    youtube_extract_entries(
        parse_json(
            "{\"contents\":[{\"itemSectionRenderer\":"
            "{\"contents\":[{\"videoRenderer\":"
            "{\"videoId\":\"r1\"}}],\"continuations\":"
            "[{\"nextContinuationData\":"
            "{\"continuation\":\"TOK\"}}]}},"
            "{\"reportHistorySectionRenderer\":{}}]}"),
        rcont);
    CHECK(!rcont.has_value());
  }

  // channel/community/post semantics (fixture oracle vs upstream
  // _tab.py 2026.12.12, run 2026-12-31; no credentials/network)
  {
    Value data = parse_json(
        R"JSON({"metadata":{"channelMetadataRenderer":{"title":"Chan","externalId":"UC1234567890123456789012","description":"about","vanityChannelUrl":"https://www.youtube.com/@chan","keywords":"alpha \"beta gamma\" delta","avatar":{"thumbnails":[{"url":"https://yt3.example/avatar=s88-c","width":88,"height":88}]}}},"header":{"c4TabbedHeaderRenderer":{"subscriberCountText":{"simpleText":"1.23M subscribers"},"channelHandleText":{"simpleText":"@headerhandle"},"badges":[{"metadataBadgeRenderer":{"icon":{"iconType":"CHECK_CIRCLE_THICK"}}}],"banner":{"thumbnails":[{"url":"https://yt3.example/banner=w1060","width":1060}]},"mobileBanner":{"thumbnails":[{"url":"https://yt3.example/mbanner=w640"}]}}},"microformat":{"microformatDataRenderer":{"tags":[]}},"contents":{"twoColumnBrowseResultsRenderer":{"tabs":[{"tabRenderer":{"content":{"sectionListRenderer":{"contents":[{"itemSectionRenderer":{"contents":[{"channelAboutFullMetadataRenderer":{"viewCountText":{"simpleText":"9,876 views"}}}]}}]}}}}]}}})JSON");
    Value info = youtube_extract_metadata_from_tabs("x", data, 1735689600);
    CHECK_EQ(info.get_number("channel_follower_count"), 1230000.0);
    CHECK(info.get_bool("channel_is_verified"));
    CHECK_EQ(info.get_string("channel_url"),
             "https://www.youtube.com/channel/UC1234567890123456789012");
    CHECK_EQ(info.get_string("uploader"), "Chan");
    CHECK_EQ(info.get_string("uploader_id"), "@chan");
    CHECK_EQ(info.get_number("view_count"), 9876.0);
    CHECK(info.find("playlist_count")->is_null());
    CHECK(info.find("modified_date")->is_null());
    auto& tags = info.find("tags")->as_array();
    CHECK_EQ(tags.size(), size_t(3));
    CHECK_EQ(tags[1].as_string(), "beta gamma");
    auto& thumbs = info.find("thumbnails")->as_array();
    CHECK_EQ(thumbs.size(), size_t(5));
    CHECK_EQ(thumbs[1].get_string("id"), "avatar_uncropped");
    CHECK_EQ(thumbs[1].get_number("preference"), 1.0);
    CHECK_EQ(thumbs[2].get_number("preference"), -10.0);
    CHECK_EQ(thumbs[4].get_string("id"), "banner_uncropped");
    CHECK_EQ(thumbs[4].get_string("url"),
             "https://yt3.example/banner=s0");
  }
  {
    // pageHeaderViewModel: subscribers part + CHECK_CIRCLE_FILLED +
    // banner sources; no handle anywhere -> uploader_id absent
    Value info = youtube_extract_metadata_from_tabs(
        "y",
        parse_json(
            R"JSON({"metadata":{"channelMetadataRenderer":{"title":"Chan2","externalId":"UC1234567890123456789012","description":"d"}},"header":{"pageHeaderRenderer":{"content":{"pageHeaderViewModel":{"title":{"dynamicTextViewModel":{"text":{"attachmentRuns":[{"element":{"type":{"imageType":{"image":{"sources":[{"clientResource":{"imageName":"CHECK_CIRCLE_FILLED"}}]}}}}}]}}},"metadata":{"contentMetadataViewModel":{"metadataRows":[{"metadataParts":[{"text":{"content":"@h2"}},{"text":{"content":"45.6K subscribers"}}]}]}},"banner":{"imageBannerViewModel":{"image":{"sources":[{"url":"https://yt3.example/b2=w100","width":100}]}}}}}}}})JSON"),
        1735689600);
    CHECK_EQ(info.get_number("channel_follower_count"), 45600.0);
    CHECK(info.get_bool("channel_is_verified"));
    CHECK(info.find("uploader_id") == nullptr);
    CHECK(info.find("uploader_url")->is_null());
    CHECK_EQ(info.find("thumbnails")->as_array().size(), size_t(2));
    CHECK_EQ(info.find("tags")->as_array().size(), size_t(0));
  }
  {
    // empty data: every channel field null, description null
    Value info = youtube_extract_metadata_from_tabs(
        "PL9", parse_json("{}"), 1735689600);
    CHECK(info.find("channel")->is_null());
    CHECK(info.find("channel_id")->is_null());
    CHECK(info.find("channel_url")->is_null());
    CHECK(info.find("uploader")->is_null());
    CHECK(info.find("uploader_id")->is_null());
    CHECK(info.find("description")->is_null());
    CHECK(info.find("channel_follower_count")->is_null());
    CHECK(info.find("channel_is_verified") == nullptr);
    // 0 subscribers counts as missing upstream; {simpleText} handle
    // text does not yield a handle
    Value zero = youtube_extract_metadata_from_tabs(
        "x",
        parse_json(
            R"JSON({"metadata":{"channelMetadataRenderer":{"title":"C","externalId":"UC1234567890123456789012"}},"header":{"c4TabbedHeaderRenderer":{"channelHandleText":{"simpleText":"@hdr"},"subscriberCountText":{"simpleText":"0 subscribers"}}}})JSON"),
        1735689600);
    CHECK(zero.find("channel_follower_count")->is_null());
    CHECK(zero.find("uploader_id") == nullptr);
    CHECK_EQ(zero.get_string("description"), "");
  }
  {
    // playlist header owner fallback + byline stats
    Value info = youtube_extract_metadata_from_tabs(
        "PL1",
        parse_json(
            R"JSON({"metadata":{"playlistMetadataRenderer":{"title":"PL","description":"pd"}},"header":{"playlistHeaderRenderer":{"ownerText":{"runs":[{"text":"by Alice and 2 others","navigationEndpoint":{"browseEndpoint":{"browseId":"UC1234567890123456789012","canonicalBaseUrl":"/@alice"}}}]},"viewCountText":{"simpleText":"1,000 views"},"byline":[{"playlistBylineRenderer":{"text":{"simpleText":"12 videos"}}},{"playlistBylineRenderer":{"text":{"simpleText":"Updated 3 days ago"}}}]}}})JSON"),
        1735689600);
    CHECK_EQ(info.get_string("channel"), "Alice");
    CHECK_EQ(info.get_string("uploader_id"), "@alice");
    CHECK_EQ(info.get_number("view_count"), 1000.0);
    CHECK_EQ(info.get_number("playlist_count"), 12.0);
    CHECK_EQ(info.get_string("modified_date"), "20241229");
    // sidebar stats + secondary owner ("by Bob" kept verbatim)
    Value side = youtube_extract_metadata_from_tabs(
        "PL2",
        parse_json(
            R"JSON({"metadata":{"playlistMetadataRenderer":{"title":"PL"}},"sidebar":{"playlistSidebarRenderer":{"items":[{"playlistSidebarPrimaryInfoRenderer":{"stats":[{"simpleText":"7 videos"},{"simpleText":"8,000 views"},{"simpleText":"Updated 2 days ago"}],"thumbnailRenderer":{"playlistVideoThumbnailRenderer":{"thumbnail":{"thumbnails":[{"url":"https://i/pl.jpg","width":10}]}}}}},{"playlistSidebarSecondaryInfoRenderer":{"videoOwner":{"videoOwnerRenderer":{"title":{"runs":[{"text":"by Bob","navigationEndpoint":{"browseEndpoint":{"browseId":"UC1234567890123456789012","canonicalBaseUrl":"/@bob"}}}]}}}}}]}}})JSON"),
        1735689600);
    CHECK_EQ(side.get_string("channel"), "by Bob");
    CHECK_EQ(side.get_number("playlist_count"), 7.0);
    CHECK_EQ(side.get_number("view_count"), 8000.0);
    CHECK_EQ(side.get_string("modified_date"), "20241230");
    CHECK_EQ(side.find("thumbnails")->as_array().size(), size_t(1));
  }
  {
    // community post: playlist attachment + inline links; duplicates
    // kept, /post + community?lb + watch&list + foreign host dropped
    auto post = youtube_post_thread_entries(parse_json(
        R"JSON({"post":{"backstagePostRenderer":{"backstageAttachment":{"playlistRenderer":{"playlistId":"PLpost"}},"contentText":{"runs":[{"navigationEndpoint":{"urlEndpoint":{"url":"https://www.youtube.com/watch?v=aaaaaaaaaaa"}}},{"navigationEndpoint":{"urlEndpoint":{"url":"https://www.youtube.com/watch?v=aaaaaaaaaaa"}}},{"navigationEndpoint":{"urlEndpoint":{"url":"https://youtu.be/bbbbbbbbbbb?t=3"}}},{"navigationEndpoint":{"urlEndpoint":{"url":"https://www.youtube.com/shorts/ccccccccccc"}}},{"navigationEndpoint":{"urlEndpoint":{"url":"https://www.youtube.com/live/ddddddddddd"}}},{"navigationEndpoint":{"urlEndpoint":{"url":"https://www.youtube.com/embed/eeeeeeeeeee"}}},{"navigationEndpoint":{"urlEndpoint":{"url":"https://music.youtube.com/watch?v=fffffffffff"}}},{"navigationEndpoint":{"urlEndpoint":{"url":"https://www.youtube.com/post/Ugkx123"}}},{"navigationEndpoint":{"urlEndpoint":{"url":"https://www.youtube.com/channel/UC1234567890123456789012/community?lb=Ugkx123"}}},{"navigationEndpoint":{"urlEndpoint":{"url":"https://www.youtube.com/watch?v=ggggggggggg&list=PLx"}}},{"navigationEndpoint":{"urlEndpoint":{"url":"https://www.youtube.com/watch?list=PLx&v=ggggggggggg"}}},{"navigationEndpoint":{"urlEndpoint":{"url":"https://example.com/watch?v=hhhhhhhhhhh"}}},{"navigationEndpoint":{"urlEndpoint":{"url":"https://www.youtube.com/watch?v=short"}}},{"text":"plain"}]}}}})JSON"));
    CHECK_EQ(post.size(), size_t(8));
    CHECK_EQ(post[0].get_string("id"), "PLpost");
    CHECK_EQ(post[0].get_string("ie_key"), "YoutubeTab");
    CHECK_EQ(post[1].get_string("id"), "aaaaaaaaaaa");
    CHECK_EQ(post[2].get_string("id"), "aaaaaaaaaaa");
    CHECK_EQ(post[7].get_string("id"), "fffffffffff");
    // video attachment: same id inline dropped, watch&list dropped
    auto attach = youtube_post_thread_entries(parse_json(
        R"JSON({"post":{"backstagePostRenderer":{"backstageAttachment":{"videoRenderer":{"videoId":"attach12345","title":{"simpleText":"A"}}},"contentText":{"runs":[{"navigationEndpoint":{"urlEndpoint":{"url":"https://www.youtube.com/watch?v=attach12345"}}},{"navigationEndpoint":{"urlEndpoint":{"url":"https://www.youtube.com/watch?v=other123456&list=PLx"}}}]}}}})JSON"));
    CHECK_EQ(attach.size(), size_t(1));
    CHECK_EQ(attach[0].get_string("id"), "attach12345");
    // continuation mixes post threads and plain videos
    auto cont_entries = youtube_post_thread_continuation_entries(
        parse_json(
            R"JSON({"contents":[{"backstagePostThreadRenderer":{"post":{"backstagePostRenderer":{"backstageAttachment":{"videoRenderer":{"videoId":"attach12345"}}}}}},{"videoRenderer":{"videoId":"vvvvvvvvvvv","title":{"simpleText":"V"}}},{"backstagePostThreadRenderer":{"post":{}}}]})JSON"));
    CHECK_EQ(cont_entries.size(), size_t(2));
    CHECK_EQ(cont_entries[1].get_string("id"), "vvvvvvvvvvv");
  }
  return test_finish("test_youtube_tab");
}
