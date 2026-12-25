// Tests for extractors_group32 (Bilibili). Canned fixtures only;
// no real site is contacted.
#include "extractors_group32.hpp"

#include <cmath>
#include <string>
#include <vector>

#include "extractor_base.hpp"
#include "test_common.hpp"
#include "utils_errors.hpp"
#include "utils_url.hpp"

using namespace ytdlp;

// ---- bilibili part A tests (main / bangumi / cheese) ----
static bool bb_contains(const std::string& s, const std::string& sub) {
    return s.find(sub) != std::string::npos;
}
static std::string bb_tstr(const Value& v, const char* k) {
    const Value* p = v.find(k);
    return p && p->is_string() ? p->as_string() : std::string();
}
static double bb_tnum(const Value& v, const char* k) {
    const Value* p = v.find(k);
    return p && p->is_number() ? p->as_number() : -1e18;
}
static size_t bb_tarr(const Value& v, const char* k) {
    const Value* p = v.find(k);
    return p && p->is_array() ? p->as_array().size() : 0;
}
static const char* kBbNav = R"J({"code":0,"data":{"wbi_img":{"img_url":"https://i0.hdslb.com/bfs/wbi/7cd084941338484aae1ad9425b84077c.png","sub_url":"https://i0.hdslb.com/bfs/wbi/4932caff0ff746eab6f01bf08b70ac45.png"}}})J";
static const char* kBbPlay = R"J({"code":0,"data":{"timelength":123456,"quality":80,"accept_quality":[80,64],"support_formats":[{"quality":80,"new_description":"1080P"},{"quality":64,"display_desc":"720P"},{"quality":120,"new_description":"4K"}],"dash":{"video":[{"id":80,"baseUrl":"https://cdn.example.com/v-80.m4s?x=1","mimeType":"video/mp4","codecs":"avc1.640032","width":1920,"height":1080,"frameRate":"30.000","bandwidth":2000000,"size":1000},{"id":64,"base_url":"https://cdn.example.com/v64.m4s","mime_type":"video/mp4","codecs":"hev1","width":1280,"height":720,"frame_rate":30,"bandwidth":1000000}],"audio":[{"id":30280,"baseUrl":"https://cdn.example.com/a.m4s","mimeType":"audio/mp4","codecs":"MP4A.40.2","bandwidth":128000,"size":500}],"dolby":{"audio":[{"id":30250,"baseUrl":"https://cdn.example.com/dolby.m4s","mimeType":"audio/mp4","codecs":"ec-3","bandwidth":256000,"size":600}]},"flac":{"audio":{"id":30251,"baseUrl":"https://cdn.example.com/flac.m4s","mimeType":"audio/flac","codecs":"fLaC","bandwidth":900000,"size":700}}}}})J";
static const char* kBbPage = R"J(<html><script>window.__INITIAL_STATE__={"videoData":{"bvid":"BV13x41117TL","aid":8903802,"cid":111,"title":"Main Title","desc":"Desc","pic":"//i0.hdslb.com/cover.jpg","pubdate":1700000000,"stat":{"view":999,"like":42,"reply":7},"pages":[{"cid":111,"page":1,"part":"One"}]},"upData":{"name":"Uploader","mid":12345},"tags":[{"tag_name":"tag1"},{"tag_name":"tag2"}]};</script></html>)J";
static const char* kBbAnthPage = R"J(<html><script>window.__INITIAL_STATE__={"videoData":{"bvid":"BV1anthology","aid":222,"cid":201,"title":"Anthology","pages":[{"cid":201,"page":1,"part":"First"},{"cid":202,"page":2,"part":"Second"}]},"upData":{"name":"Up","mid":9}};</script></html>)J";
static ExtractContext bb_ctx(Value params = Value::object({})) {
    WebpageFetcher fetch = [](const FetchRequest& req) -> std::optional<FetchResult> {
        std::string u = req.url;
        for (const auto& [k, v] : req.query) u += (u.find('?') == std::string::npos ? "?" : "&") + k + "=" + v;
        auto mk = [&](const char* c) { return FetchResult{c, u}; };
        if (bb_contains(u, "/x/web-interface/nav")) return mk(kBbNav);
        if (bb_contains(u, "/x/player/wbi/playurl")) return mk(kBbPlay);
        if (bb_contains(u, "/x/player/pagelist")) {
            if (bb_contains(u, "BV1anthology"))
                return mk(R"J({"code":0,"data":[{"page":1,"part":"First","cid":201},{"page":2,"part":"Second","cid":202}]})J");
            return mk(R"J({"code":0,"data":[{"page":1,"part":"One","cid":111}]})J");
        }
        if (bb_contains(u, "/x/player/wbi/v2"))
            return mk(R"J({"code":0,"data":{"view_points":[{"content":"Intro","from":0,"to":10},{"content":"Main","from":10,"to":120}],"subtitle":{"need_login_subtitle":false,"subtitles":[{"lan":"zh-CN","subtitle_url":"//cdn.example.com/sub.json"}]}}})J");
        if (bb_contains(u, "cdn.example.com/sub.json"))
            return mk(R"J({"body":[{"from":0.5,"to":2.25,"content":"hello"},{"from":65,"to":67.5,"content":"world"}]})J");
        if (bb_contains(u, "/x/v2/reply")) {
            if (!bb_contains(u, "pn=1&")) return mk(R"J({"code":0,"data":{"replies":[]}})J");
            return mk(R"J({"code":0,"data":{"replies":[{"rpid":1,"member":{"uname":"Alice","mid":10},"content":{"message":"hi"},"ctime":1700000000,"replies":[{"rpid":2,"member":{"uname":"Bob","mid":11},"content":{"message":"re"},"ctime":1700000100}]}]}})J");
        }
        if (bb_contains(u, "video/BV13x41117TL")) return mk(kBbPage);
        if (bb_contains(u, "video/BV1anthology")) return mk(kBbAnthPage);
        if (bb_contains(u, "/pgc/player/web/v2/playurl")) return mk(R"J({"code":0,"data":{"video_info":{"timelength":123456,"support_formats":[{"quality":80,"new_description":"1080P"}],"dash":{"video":[{"id":80,"baseUrl":"https://cdn.example.com/v-80.m4s?x=1","mimeType":"video/mp4","codecs":"avc1","width":1920,"height":1080,"bandwidth":2000000}],"audio":[{"id":30280,"baseUrl":"https://cdn.example.com/a.m4s","mimeType":"audio/mp4","codecs":"mp4a.40.2","bandwidth":128000}]}}}})J");
        if (bb_contains(u, "/pgc/view/web/season"))
            return mk(R"J({"code":0,"result":{"season_id":555,"season_title":"Season Title","square_cover":"https://i0.hdslb.com/sq.jpg","series":{"series_title":"Series","series_id":77},"episodes":[{"id":341736,"aid":333,"cid":444,"title":"12","long_title":"forever","pub_time":1700000000}]}})J");
        if (bb_contains(u, "bangumi/play/ep341736")) return mk("<html>bangumi</html>");
        if (bb_contains(u, "bangumi/media/md123"))
            return mk(R"J(<html><script>window.__INITIAL_STATE__={"mediaInfo":{"season_id":555,"title":"Media Title","evaluate":"Eval"}};</script></html>)J");
        if (bb_contains(u, "/pgc/web/season/section"))
            return mk(R"J({"code":0,"result":{"main_section":{"episodes":[{"id":341736,"share_url":"https://www.bilibili.com/bangumi/play/ep341736"}]}}})J");
        if (bb_contains(u, "bangumi/play/ss555"))
            return mk(R"J(<html><script type="application/ld+json">{"itemListElement":[{"item":{"name":"Season Name","description":"Season Desc"}}]}</script></html>)J");
        if (bb_contains(u, "/pugv/player/web/playurl")) return mk(kBbPlay);
        if (bb_contains(u, "/pugv/view/web/season"))
            return mk(R"J({"code":0,"data":{"title":"Course","subtitle":"Course Sub","up_info":{"uname":"Teacher","mid":66},"episodes":[{"id":1001,"aid":888,"cid":999,"index":1,"title":"Lesson","subtitle":"Alt","duration":600,"cover":"https://i0.hdslb.com/c.jpg","release_date":1700000000,"play":1234,"episode_can_view":true,"playable":true,"up_info":{"uname":"Teacher","mid":66}}]}})J");
        if (bb_contains(u, "cheese/play/")) return mk("<html>cheese</html>");
        return std::nullopt;
    };
    return make_context(fetch, params, nullptr, nullptr);
}
static void test_bilibili_a() {
    // suitable / match
    CHECK(find_extractor("https://www.bilibili.com/video/BV13x41117TL") != nullptr);
    CHECK_EQ(find_extractor("https://www.bilibili.com/video/BV13x41117TL")->ie_key(), std::string("BiliBili"));
    CHECK_EQ(find_extractor("https://www.bilibili.com/bangumi/play/ep341736")->ie_key(), std::string("BiliBiliBangumi"));
    CHECK_EQ(find_extractor("https://www.bilibili.com/bangumi/media/md123")->ie_key(), std::string("BiliBiliBangumiMedia"));
    CHECK_EQ(find_extractor("https://www.bilibili.com/bangumi/play/ss555")->ie_key(), std::string("BiliBiliBangumiSeason"));
    CHECK_EQ(find_extractor("https://www.bilibili.com/cheese/play/ep1001")->ie_key(), std::string("BilibiliCheese"));
    CHECK_EQ(find_extractor("https://www.bilibili.com/cheese/play/ss42")->ie_key(), std::string("BilibiliCheeseSeason"));
    // main video
    {
        auto ctx = bb_ctx(Value::object({{"writesubtitles", Value(true)}, {"getcomments", Value(true)}}));
        Value v = extract_url("https://www.bilibili.com/video/BV13x41117TL", ctx);
        CHECK_EQ(bb_tstr(v, "id"), std::string("BV13x41117TL"));
        CHECK_EQ(bb_tstr(v, "title"), std::string("Main Title"));
        CHECK_EQ(bb_tstr(v, "description"), std::string("Desc"));
        CHECK_EQ(bb_tstr(v, "uploader"), std::string("Uploader"));
        CHECK_EQ(bb_tstr(v, "uploader_id"), std::string("12345"));
        CHECK_NEAR(bb_tnum(v, "view_count"), 999, 0.1);
        CHECK_NEAR(bb_tnum(v, "like_count"), 42, 0.1);
        CHECK_NEAR(bb_tnum(v, "duration"), 123.456, 0.001);
        CHECK_EQ(bb_tarr(v, "tags"), size_t(2));
        CHECK_EQ(bb_tarr(v, "formats"), size_t(5));
        const Value& fmts = v.find("formats")->as_array()[0];
        CHECK_EQ(bb_tstr(fmts, "format_id"), std::string("30280"));
        CHECK_EQ(bb_tstr(fmts, "acodec"), std::string("mp4a.40.2"));
        const Value& vfmt = v.find("formats")->as_array()[3];
        CHECK_EQ(bb_tstr(vfmt, "format_id"), std::string("80"));
        CHECK_NEAR(bb_tnum(vfmt, "height"), 1080, 0.1);
        CHECK_EQ(bb_tarr(v, "chapters"), size_t(2));
        const Value* subs = v.find("subtitles");
        CHECK(subs && subs->is_object() && subs->contains("danmaku"));
        CHECK(subs && subs->contains("zh-CN"));
        CHECK(bb_tarr(v, "comments") >= 1);
        const Value* old = v.find("_old_archive_ids");
        CHECK(old && old->is_array() && old->as_array()[0].as_string() == "bilibili 8903802_part1");
    }
    // anthology playlist + part
    {
        auto ctx = bb_ctx();
        Value v = extract_url("https://www.bilibili.com/video/BV1anthology", ctx);
        CHECK_EQ(bb_tstr(v, "_type"), std::string("playlist"));
        CHECK_EQ(bb_tarr(v, "entries"), size_t(2));
        auto ctx2 = bb_ctx();
        Value p = extract_url("https://www.bilibili.com/video/BV1anthology?p=2", ctx2);
        CHECK(bb_contains(bb_tstr(p, "title"), "p02"));
        CHECK(bb_contains(bb_tstr(p, "title"), "Second"));
    }
    // bangumi episode
    {
        auto ctx = bb_ctx();
        Value v = extract_url("https://www.bilibili.com/bangumi/play/ep341736", ctx);
        CHECK_EQ(bb_tstr(v, "id"), std::string("341736"));
        CHECK(bb_contains(bb_tstr(v, "title"), "forever"));
        CHECK_EQ(bb_tarr(v, "formats"), size_t(2));
        CHECK_EQ(bb_tstr(v, "series"), std::string("Series"));
    }
    // bangumi media / season playlists
    {
        auto ctx = bb_ctx();
        Value v = extract_url("https://www.bilibili.com/bangumi/media/md123", ctx);
        CHECK_EQ(bb_tstr(v, "_type"), std::string("playlist"));
        auto ctx2 = bb_ctx();
        Value s = extract_url("https://www.bilibili.com/bangumi/play/ss555", ctx2);
        CHECK_EQ(bb_tstr(s, "_type"), std::string("playlist"));
        CHECK_EQ(bb_tarr(s, "entries"), size_t(1));
    }
    // cheese episode / season
    {
        auto ctx = bb_ctx();
        Value v = extract_url("https://www.bilibili.com/cheese/play/ep1001", ctx);
        CHECK_EQ(bb_tstr(v, "id"), std::string("1001"));
        CHECK(bb_contains(bb_tstr(v, "title"), "Lesson"));
        CHECK_EQ(bb_tarr(v, "formats"), size_t(5));
        CHECK_EQ(bb_tstr(v, "uploader"), std::string("Teacher"));
        auto ctx2 = bb_ctx();
        Value s = extract_url("https://www.bilibili.com/cheese/play/ss42", ctx2);
        CHECK_EQ(bb_tstr(s, "_type"), std::string("playlist"));
        CHECK_EQ(bb_tarr(s, "entries"), size_t(1));
    }
}

// ---- bilibili part B test fragment for tests/test_extractors_group32.cpp ----
// Paste the fixtures + test_bilibili_b() into the group32 test file and
// call test_bilibili_b() from main(). Assumes test_common.hpp CHECK /
// CHECK_EQ / CHECK_NEAR / CHECK_THROWS, `using namespace ytdlp;`, and
// that the part B extractors are registered (extract_url /
// find_extractor), with BilibiliSeriesList registered BEFORE
// BilibiliCollectionList (see draft registration note). Fixtures are the
// same canned pages/JSON as group32_draft_b_oracle.py; expected values
// are from that oracle. The fetcher serves everything from memory; no
// real site is contacted. Unknown URLs return nullopt, so a missing
// fixture fails loudly instead of silently passing.
//
// Fixture URLs the fetcher expects (substring-matched, query appended):
//   https://api.bilibili.com/x/web-interface/nav   (wbi sign key, part A)
//   .../x/space/wbi/arc/search?...&pn={1,2}        (space videos; mid=666 -> -352)
//   .../audio/music-service/web/song/upper?...&pn={1,2}
//   https://space.bilibili.com/{2142762,1958703906} (uploader title scrape)
//   .../x/polymer/web-space/seasons_archives_list?...&page_num={1,2}
//   .../x/series/series?series_id=547718, .../x/series/archives?...&pn={1,2}
//   .../x/v3/fav/resource/{list,ids}?media_id={1103407912,999}
//   .../x/v2/history/toview/web?jsonp=jsonp
//   https://www.bilibili.com/list/{1958703906?sid=547718,ml1103407912,
//       watchlater,private1,gone1}                 (__INITIAL_STATE__)
//   .../x/v2/medialist/resource/list?...           (cursor pages)
//   .../x/web-interface/newlist?rid=26...&pn={1,2} (category)
//   .../x/web-interface/search/type?...&page={1,2,3}&...
//   https://www.bilibili.com/audio/music-service-c/web/{url,song/info,
//       song/of-menu,menu/info}?sid=...
//   .../x/polymer/web-dynamic/v1/detail?id={998134289197432852,111,222}

static const char* kBb2Nav =
    R"BB({"code":0,"data":{"wbi_img":{"img_url":"https://i0.hdslb.com/bfs/wbi/0123456789abcdef0123456789abcdef.png","sub_url":"https://i0.hdslb.com/bfs/wbi/fedcba9876543210fedcba9876543210.png"}}})BB";

// Space videos: count=3, ps=2 -> 2 pages. Page 1 has a hidden-mode
// collection (meta.attribute=156); page 2 a plain video.
static const char* kBb2SpaceVideoPage1 =
    R"BB({"code":0,"data":{"list":{"vlist":[{"bvid":"BV1aaa111111","mid":3985676},{"bvid":"BV1hidden000","mid":3985676,"meta":{"attribute":156,"id":3958082}}]},"page":{"ps":2,"count":3}}})BB";
static const char* kBb2SpaceVideoPage2 =
    R"BB({"code":0,"data":{"list":{"vlist":[{"bvid":"BV1bbb222222","mid":3985676}]},"page":{"ps":2,"count":3}}})BB";
static const char* kBb2SpaceVideoBlocked =
    R"BB({"code":-352,"message":"risk control"})BB";

// Space audios: pageCount=2.
static const char* kBb2SpaceAudioPage1 =
    R"BB({"code":0,"data":{"pageCount":2,"pageSize":2,"data":[{"id":1001},{"id":1002}]}})BB";
static const char* kBb2SpaceAudioPage2 =
    R"BB({"code":0,"data":{"pageCount":2,"pageSize":2,"data":[{"id":1003}]}})BB";

static const char* kBb2SpacePageCollection =
    "<html><head><title>老戴在此的个人空间-哔哩哔哩</title></head></html>";
static const char* kBb2SpacePageSeries =
    "<html><head><title>靡烟miya的个人空间-哔哩哔哩</title></head></html>";

// Collection: total=3, page_size=2 -> 2 pages.
static const char* kBb2CollectionPage1 =
    R"BB({"code":0,"data":{"archives":[{"bvid":"BV1col111111"},{"bvid":"BV1col222222"}],"page":{"page_size":2,"total":3},"meta":{"name":"合集·《黑神话悟空》流程解说","description":"黑神话悟空 相关节目","mid":2142762,"ptime":1700000000,"cover":"https://archive.biliimg.com/bfs/archive/cover.jpg"}}})BB";
static const char* kBb2CollectionPage2 =
    R"BB({"code":0,"data":{"archives":[{"bvid":"BV1col333333"}],"page":{"page_size":2,"total":3},"meta":{"name":"合集·《黑神话悟空》流程解说","description":"黑神话悟空 相关节目","mid":2142762,"ptime":1700000000,"cover":"https://archive.biliimg.com/bfs/archive/cover.jpg"}}})BB";

// Series: meta endpoint + archives total=3, size=2 -> 2 pages.
static const char* kBb2SeriesMeta =
    R"BB({"code":0,"data":{"meta":{"name":"直播回放","description":"直播回放","mid":1958703906,"ctime":1637985853,"mtime":1700000001}}})BB";
static const char* kBb2SeriesPage1 =
    R"BB({"code":0,"data":{"archives":[{"bvid":"BV1ser111111"},{"bvid":"BV1ser222222"}],"page":{"size":2,"total":3}}})BB";
static const char* kBb2SeriesPage2 =
    R"BB({"code":0,"data":{"archives":[{"bvid":"BV1ser333333"}],"page":{"size":2,"total":3}}})BB";

// Favorites: metadata + ids; media_id=999 is private (-403).
static const char* kBb2FavInfo =
    R"BB({"code":0,"data":{"info":{"title":"【V2】（旧）","intro":"","upper":{"name":"晓月春日","mid":84912},"ctime":1604905176,"mtime":1700000002,"cover":"http://i0.hdslb.com/bfs/archive/fav.jpg","cnt_info":{"play":12345,"thumb_up":678}}}})BB";
static const char* kBb2FavIds =
    R"BB({"code":0,"data":[{"bvid":"BV1fav111111"},{"bvid":"BV1fav222222"}]})BB";
static const char* kBb2FavPrivate =
    R"BB({"code":-403,"message":"private"})BB";

// Watchlater (logged-in fixture; code -101 would be login-required).
static const char* kBb2Watchlater =
    R"BB({"code":0,"data":{"list":[{"bvid":"BV1later1111"},{"bvid":"BV1later2222"}]}})BB";

// Playlist pages (__INITIAL_STATE__) + medialist cursor pages.
static const char* kBb2PlaylistSeriesPage =
    R"BB(<html><script>window.__INITIAL_STATE__={"playlist":{"type":5,"id":547718},"tid":0,"sortFiled":1,"desc":true,"mediaListInfo":{"title":"直播回放","upper":{"name":"靡烟miya","mid":1958703906},"ctime":1637985853,"cover":"https://i0.hdslb.com/bfs/archive/pl.jpg"}};</script></html>)BB";
static const char* kBb2PlaylistFavPage =
    R"BB(<html><script>window.__INITIAL_STATE__={"playlist":{"type":3,"id":1103407912},"tid":0,"sortFiled":1,"desc":false,"mediaListInfo":{"title":"【V2】（旧）","upper":{"name":"晓月春日","mid":84912},"ctime":1604905176,"cover":"http://i0.hdslb.com/bfs/archive/fav.jpg"}};</script></html>)BB";
static const char* kBb2PlaylistWatchlaterError =
    R"BB(<html><script>window.__INITIAL_STATE__={"error":{"code":404,"trueCode":-400,"message":"login"}};</script></html>)BB";
static const char* kBb2PlaylistPrivateError =
    R"BB(<html><script>window.__INITIAL_STATE__={"listError":{"code":403,"trueCode":-403,"message":"private"}};</script></html>)BB";
static const char* kBb2PlaylistGoneError =
    R"BB(<html><script>window.__INITIAL_STATE__={"error":{"code":404,"trueCode":11010,"message":"gone"}};</script></html>)BB";
// biz_id=547718: two cursor pages (has_more, then not).
static const char* kBb2MedialistPage1 =
    R"BB({"code":0,"data":{"media_list":[{"id":11,"bv_id":"BV1med111111"},{"id":12,"bv_id":"BV1med222222"}],"has_more":true}})BB";
static const char* kBb2MedialistPage2 =
    R"BB({"code":0,"data":{"media_list":[{"id":13,"bv_id":"BV1med333333"}],"has_more":false}})BB";
static const char* kBb2MedialistFav =
    R"BB({"code":0,"data":{"media_list":[{"id":21,"bv_id":"BV1fav111111"}],"has_more":false}})BB";

// Category kichiku/mad (rid=26): count=3, size=2 -> 2 pages.
static const char* kBb2CategoryPage1 =
    R"BB({"code":0,"data":{"archives":[{"bvid":"BV1cat111111"},{"bvid":"BV1cat222222"}],"page":{"count":3,"size":2}}})BB";
static const char* kBb2CategoryPage2 =
    R"BB({"code":0,"data":{"archives":[{"bvid":"BV1cat333333"}],"page":{"count":3,"size":2}}})BB";

// Search: page 1 two results, page 2 one, page 3 empty (result null).
static const char* kBb2SearchPage1 =
    R"BB({"code":0,"data":{"result":[{"arcurl":"https://www.bilibili.com/video/BV1sea111111","aid":111},{"arcurl":"https://www.bilibili.com/video/BV1sea222222","aid":222}]}})BB";
static const char* kBb2SearchPage2 =
    R"BB({"code":0,"data":{"result":[{"arcurl":"https://www.bilibili.com/video/BV1sea333333","aid":333}]}})BB";
static const char* kBb2SearchPage3 =
    R"BB({"code":0,"data":{"result":null}})BB";

// Audio au1003142 + album am10624 (2 songs, one without id) + empty am999.
static const char* kBb2AudioUrl =
    R"BB({"code":0,"data":{"cdns":["https://cdn.example.com/audio/1003142.m4a"],"size":4567890}})BB";
static const char* kBb2AudioInfo =
    R"BB({"code":0,"data":{"title":"【tsukimi】YELLOW / 神山羊","author":"tsukimi","intro":"YELLOW的mp3版！","duration":183,"lyric":"https://cdn.example.com/audio/1003142.lrc","cover":"https://i0.hdslb.com/bfs/audio/cover.jpg","passtime":1564836614,"uname":"十六夜tsukimiつきみぐ","statistic":{"comment":42,"play":98765}}})BB";
static const char* kBb2AlbumSongs =
    R"BB({"code":0,"data":{"data":[{"id":1003142},{"id":1003143},{"title":"no id"}]}})BB";
static const char* kBb2AlbumInfo =
    R"BB({"code":0,"data":{"title":"新曲推荐","intro":"每天11:00更新，为你推送最新音乐"}})BB";
static const char* kBb2AlbumEmpty =
    R"BB({"code":0,"data":{"data":[]}})BB";

// Dynamic: archive jump_url; orig additional jump_url (proto-relative);
// no video at all.
static const char* kBb2DynamicVideo =
    R"BB({"code":0,"data":{"item":{"modules":{"module_dynamic":{"major":{"archive":{"jump_url":"https://www.bilibili.com/video/BV1TAmBYVEJr"}}}}}}})BB";
static const char* kBb2DynamicOrig =
    R"BB({"code":0,"data":{"item":{"modules":{"module_dynamic":{}},"orig":{"modules":{"module_dynamic":{"additional":{"common":{"jump_url":"//www.bilibili.com/video/BV1orig11111"}}}}}}}})BB";
static const char* kBb2DynamicNone =
    R"BB({"code":0,"data":{"item":{"modules":{"module_dynamic":{}}}}})BB";

static bool bb2_test_contains(const std::string& s, const std::string& sub) {
    return s.find(sub) != std::string::npos;
}
static std::string bb2_test_str(const Value& v, const char* key) {
    const Value* f = v.find(key);
    return (f && f->is_string()) ? f->as_string() : std::string();
}
static double bb2_test_num(const Value& v, const char* key) {
    const Value* f = v.find(key);
    return (f && f->is_number()) ? f->as_number() : -1;
}
static size_t bb2_test_arr_size(const Value& v, const char* key) {
    const Value* f = v.find(key);
    return (f && f->is_array()) ? f->as_array().size() : 0;
}
static std::string bb2_test_entry_str(const Value& v, size_t i,
                                      const char* key) {
    const Value* e = v.find("entries");
    if (!e || !e->is_array() || i >= e->as_array().size())
        return std::string("\x01");
    return bb2_test_str(e->as_array()[i], key);
}

static ExtractContext bb2_test_ctx(
    const Value& params = Value::object({})) {
    WebpageFetcher fetch = [](const FetchRequest& req)
        -> std::optional<FetchResult> {
        std::string url = req.url;
        if (!req.query.empty()) {
            url += (url.find('?') == std::string::npos) ? "?" : "&";
            bool first = true;
            for (const auto& [k, v] : req.query) {
                if (!first) url += "&";
                first = false;
                url += k + "=" + v;
            }
        }
        auto serve = [&url](const char* content) {
            return std::optional<FetchResult>(FetchResult{content, url});
        };
        auto has = [&url](const char* sub) {
            return bb2_test_contains(url, sub);
        };
        if (has("x/web-interface/nav")) return serve(kBb2Nav);
        // Space videos (signed query; mid/pn are plain params).
        if (has("x/space/wbi/arc/search")) {
            if (has("mid=666")) return serve(kBb2SpaceVideoBlocked);
            if (has("pn=2")) return serve(kBb2SpaceVideoPage2);
            return serve(kBb2SpaceVideoPage1);
        }
        if (has("audio/music-service/web/song/upper")) {
            if (has("pn=2")) return serve(kBb2SpaceAudioPage2);
            return serve(kBb2SpaceAudioPage1);
        }
        if (url == "https://space.bilibili.com/2142762")
            return serve(kBb2SpacePageCollection);
        if (url == "https://space.bilibili.com/1958703906")
            return serve(kBb2SpacePageSeries);
        if (has("seasons_archives_list")) {
            if (has("page_num=2")) return serve(kBb2CollectionPage2);
            return serve(kBb2CollectionPage1);
        }
        if (has("x/series/series?series_id=")) return serve(kBb2SeriesMeta);
        if (has("x/series/archives")) {
            if (has("pn=2")) return serve(kBb2SeriesPage2);
            return serve(kBb2SeriesPage1);
        }
        if (has("x/v3/fav/resource/list")) {
            if (has("media_id=999")) return serve(kBb2FavPrivate);
            return serve(kBb2FavInfo);
        }
        if (has("x/v3/fav/resource/ids")) return serve(kBb2FavIds);
        if (has("x/v2/history/toview/web")) return serve(kBb2Watchlater);
        // Playlist webpages (exact input URLs).
        if (has("bilibili.com/list/1958703906"))
            return serve(kBb2PlaylistSeriesPage);
        if (has("bilibili.com/list/ml1103407912"))
            return serve(kBb2PlaylistFavPage);
        if (has("bilibili.com/list/watchlater"))
            return serve(kBb2PlaylistWatchlaterError);
        if (has("bilibili.com/list/private1"))
            return serve(kBb2PlaylistPrivateError);
        if (has("bilibili.com/list/gone1"))
            return serve(kBb2PlaylistGoneError);
        if (has("x/v2/medialist/resource/list")) {
            if (has("biz_id=1103407912")) return serve(kBb2MedialistFav);
            if (has("oid=12")) return serve(kBb2MedialistPage2);
            return serve(kBb2MedialistPage1);
        }
        if (has("x/web-interface/newlist")) {
            if (has("&pn=2")) return serve(kBb2CategoryPage2);
            return serve(kBb2CategoryPage1);
        }
        if (has("x/web-interface/search/type")) {
            if (has("&page=3&")) return serve(kBb2SearchPage3);
            if (has("&page=2&")) return serve(kBb2SearchPage2);
            return serve(kBb2SearchPage1);
        }
        if (has("audio/music-service-c/web/url")) return serve(kBb2AudioUrl);
        if (has("audio/music-service-c/web/song/info"))
            return serve(kBb2AudioInfo);
        if (has("audio/music-service-c/web/song/of-menu")) {
            if (has("sid=999")) return serve(kBb2AlbumEmpty);
            return serve(kBb2AlbumSongs);
        }
        if (has("audio/music-service-c/web/menu/info"))
            return serve(kBb2AlbumInfo);
        if (has("x/polymer/web-dynamic/v1/detail")) {
            if (has("id=111")) return serve(kBb2DynamicNone);
            if (has("id=222")) return serve(kBb2DynamicOrig);
            return serve(kBb2DynamicVideo);
        }
        return std::nullopt;
    };
    return make_context(fetch, params);
}

static std::string bb2_ie_key(const std::string& url) {
    auto* ie = find_extractor(url);
    return ie ? ie->ie_key() : std::string("(null)");
}
static std::string bb2_match_id(const std::string& url) {
    auto* ie = find_extractor(url);
    if (!ie) return std::string("(null)");
    return ie->match_id(url).value_or("(none)");
}

static void test_bilibili_b() {
    auto ctx = bb2_test_ctx();

    // ---- suitable() dispatch / match_id (13 registered) ----
    CHECK_EQ(bb2_ie_key("https://space.bilibili.com/3985676/video"),
             std::string("BilibiliSpaceVideo"));
    CHECK_EQ(bb2_ie_key("https://space.bilibili.com/3985676"),
             std::string("BilibiliSpaceVideo"));
    CHECK_EQ(bb2_match_id("https://space.bilibili.com/3985676/video"),
             std::string("3985676"));
    CHECK_EQ(bb2_ie_key("https://space.bilibili.com/313580179/upload/audio"),
             std::string("BilibiliSpaceAudio"));
    CHECK_EQ(bb2_match_id("https://space.bilibili.com/313580179/audio"),
             std::string("313580179"));
    CHECK_EQ(bb2_ie_key(
                 "https://space.bilibili.com/2142762/lists/3662502?type=season"),
             std::string("BilibiliCollectionList"));
    CHECK_EQ(bb2_ie_key(
                 "https://space.bilibili.com/2142762/channel/collectiondetail?sid=57445"),
             std::string("BilibiliCollectionList"));
    CHECK_EQ(bb2_ie_key(
                 "https://space.bilibili.com/1958703906/lists/547718?type=series"),
             std::string("BilibiliSeriesList"));
    CHECK_EQ(bb2_ie_key(
                 "https://space.bilibili.com/1958703906/channel/seriesdetail?sid=547718&ctype=0"),
             std::string("BilibiliSeriesList"));
    CHECK_EQ(bb2_ie_key(
                 "https://space.bilibili.com/84912/favlist?fid=1103407912&ftype=create"),
             std::string("BilibiliFavoritesList"));
    CHECK_EQ(bb2_match_id("https://www.bilibili.com/medialist/detail/ml1103407912"),
             std::string("1103407912"));
    CHECK_EQ(bb2_ie_key("https://www.bilibili.com/watchlater/#/list"),
             std::string("BilibiliWatchlater"));
    CHECK_EQ(bb2_ie_key("https://www.bilibili.com/list/1958703906?sid=547718"),
             std::string("BilibiliPlaylist"));
    CHECK_EQ(bb2_match_id("https://www.bilibili.com/medialist/play/ml1103407912"),
             std::string("ml1103407912"));
    CHECK_EQ(bb2_ie_key("https://www.bilibili.com/v/kichiku/mad"),
             std::string("BilibiliCategory"));
    CHECK_EQ(bb2_ie_key("bilisearch3:test query"),
             std::string("BiliBiliSearch"));
    CHECK_EQ(bb2_ie_key("https://www.bilibili.com/audio/au1003142"),
             std::string("BilibiliAudio"));
    CHECK_EQ(bb2_match_id("https://www.bilibili.com/audio/au1003142"),
             std::string("1003142"));
    CHECK_EQ(bb2_ie_key("https://www.bilibili.com/audio/am10624"),
             std::string("BilibiliAudioAlbum"));
    CHECK_EQ(bb2_match_id("https://www.bilibili.com/audio/am10624"),
             std::string("10624"));
    CHECK_EQ(bb2_ie_key(
                 "http://player.bilibili.com/player.html?aid=92494333&cid=157926707&page=1"),
             std::string("BiliBiliPlayer"));
    CHECK_EQ(bb2_match_id(
                 "http://player.bilibili.com/player.html?aid=92494333"),
             std::string("92494333"));
    CHECK_EQ(bb2_ie_key("https://t.bilibili.com/998134289197432852"),
             std::string("BiliBiliDynamic"));
    CHECK_EQ(bb2_match_id("https://www.bilibili.com/opus/998134289197432852"),
             std::string("998134289197432852"));

    // ---- SpaceVideo: 2 eager pages, hidden collection entry ----
    {
        auto info = extract_url("https://space.bilibili.com/3985676/video", ctx);
        CHECK_EQ(bb2_test_str(info, "_type"), std::string("playlist"));
        CHECK_EQ(bb2_test_str(info, "id"), std::string("3985676"));
        CHECK_EQ(bb2_test_arr_size(info, "entries"), 3u);
        CHECK_EQ(bb2_test_entry_str(info, 0, "url"),
                 std::string("https://www.bilibili.com/video/BV1aaa111111"));
        CHECK_EQ(bb2_test_entry_str(info, 0, "ie_key"),
                 std::string("BiliBili"));
        CHECK_EQ(bb2_test_entry_str(info, 0, "id"),
                 std::string("BV1aaa111111"));
        CHECK_EQ(bb2_test_entry_str(info, 1, "url"),
                 std::string("https://space.bilibili.com/3985676/lists/"
                             "3958082?type=season"));
        CHECK_EQ(bb2_test_entry_str(info, 1, "ie_key"),
                 std::string("BilibiliCollectionList"));
        CHECK_EQ(bb2_test_entry_str(info, 1, "id"),
                 std::string("3985676_3958082"));
        CHECK_EQ(bb2_test_entry_str(info, 2, "id"),
                 std::string("BV1bbb222222"));
        // Blocked (code -352) raises.
        CHECK_THROWS(extract_url("https://space.bilibili.com/666/video", ctx));
    }

    // ---- SpaceAudio: 2 eager pages ----
    {
        auto info =
            extract_url("https://space.bilibili.com/313580179/upload/audio", ctx);
        CHECK_EQ(bb2_test_str(info, "id"), std::string("313580179"));
        CHECK_EQ(bb2_test_arr_size(info, "entries"), 3u);
        CHECK_EQ(bb2_test_entry_str(info, 0, "url"),
                 std::string("https://www.bilibili.com/audio/au1001"));
        CHECK_EQ(bb2_test_entry_str(info, 0, "ie_key"),
                 std::string("BilibiliAudio"));
        CHECK_EQ(bb2_test_entry_str(info, 2, "id"), std::string("1003"));
    }

    // ---- CollectionList: metadata + 2 pages ----
    {
        auto info = extract_url(
            "https://space.bilibili.com/2142762/lists/3662502?type=season",
            ctx);
        CHECK_EQ(bb2_test_str(info, "id"), std::string("2142762_3662502"));
        CHECK_EQ(bb2_test_str(info, "title"),
                 std::string("合集·《黑神话悟空》流程解说"));
        CHECK_EQ(bb2_test_str(info, "description"),
                 std::string("黑神话悟空 相关节目"));
        CHECK_EQ(bb2_test_str(info, "uploader"), std::string("老戴在此"));
        CHECK_EQ(bb2_test_str(info, "uploader_id"), std::string("2142762"));
        CHECK_NEAR(bb2_test_num(info, "timestamp"), 1700000000, 0.001);
        CHECK_EQ(bb2_test_str(info, "thumbnail"),
                 std::string("https://archive.biliimg.com/bfs/archive/"
                             "cover.jpg"));
        CHECK_EQ(bb2_test_arr_size(info, "entries"), 3u);
        CHECK_EQ(bb2_test_entry_str(info, 2, "id"),
                 std::string("BV1col333333"));
        CHECK(info.find("page_count") == nullptr);
    }

    // ---- SeriesList: meta endpoint + uploader scrape + 2 pages ----
    {
        auto info = extract_url(
            "https://space.bilibili.com/1958703906/lists/547718?type=series",
            ctx);
        CHECK_EQ(bb2_test_str(info, "id"), std::string("1958703906_547718"));
        CHECK_EQ(bb2_test_str(info, "title"), std::string("直播回放"));
        CHECK_EQ(bb2_test_str(info, "description"), std::string("直播回放"));
        CHECK_EQ(bb2_test_str(info, "uploader"), std::string("靡烟miya"));
        CHECK_EQ(bb2_test_str(info, "uploader_id"),
                 std::string("1958703906"));
        CHECK_NEAR(bb2_test_num(info, "timestamp"), 1637985853, 0.001);
        CHECK_NEAR(bb2_test_num(info, "modified_timestamp"), 1700000001,
                   0.001);
        CHECK_EQ(bb2_test_arr_size(info, "entries"), 3u);
        CHECK_EQ(bb2_test_entry_str(info, 0, "id"),
                 std::string("BV1ser111111"));
    }

    // ---- FavoritesList + private ----
    {
        auto info = extract_url(
            "https://space.bilibili.com/84912/favlist?fid=1103407912", ctx);
        CHECK_EQ(bb2_test_str(info, "id"), std::string("1103407912"));
        CHECK_EQ(bb2_test_str(info, "title"), std::string("【V2】（旧）"));
        CHECK_EQ(bb2_test_str(info, "uploader"), std::string("晓月春日"));
        CHECK_EQ(bb2_test_str(info, "uploader_id"), std::string("84912"));
        CHECK_NEAR(bb2_test_num(info, "timestamp"), 1604905176, 0.001);
        CHECK_NEAR(bb2_test_num(info, "view_count"), 12345, 0.001);
        CHECK_NEAR(bb2_test_num(info, "like_count"), 678, 0.001);
        CHECK_EQ(bb2_test_arr_size(info, "entries"), 2u);
        CHECK_EQ(bb2_test_entry_str(info, 1, "id"),
                 std::string("BV1fav222222"));
        CHECK_THROWS(extract_url(
            "https://space.bilibili.com/84912/favlist?fid=999", ctx));
    }

    // ---- Watchlater ----
    {
        auto info = extract_url("https://www.bilibili.com/watchlater/", ctx);
        CHECK_EQ(bb2_test_str(info, "id"), std::string("watchlater"));
        CHECK_EQ(bb2_test_str(info, "title"), std::string("稍后再看"));
        CHECK_EQ(bb2_test_arr_size(info, "entries"), 2u);
        CHECK_EQ(bb2_test_entry_str(info, 0, "id"),
                 std::string("BV1later1111"));
    }

    // ---- Playlist: series (cursor pages) + favorites + errors ----
    {
        auto info = extract_url(
            "https://www.bilibili.com/list/1958703906?sid=547718", ctx);
        CHECK_EQ(bb2_test_str(info, "id"), std::string("5_547718"));
        CHECK_EQ(bb2_test_str(info, "title"), std::string("直播回放"));
        CHECK_EQ(bb2_test_str(info, "uploader"), std::string("靡烟miya"));
        CHECK_EQ(bb2_test_str(info, "uploader_id"),
                 std::string("1958703906"));
        CHECK_NEAR(bb2_test_num(info, "timestamp"), 1637985853, 0.001);
        CHECK_EQ(bb2_test_arr_size(info, "entries"), 3u);
        CHECK_EQ(bb2_test_entry_str(info, 2, "id"),
                 std::string("BV1med333333"));
        CHECK_EQ(bb2_test_entry_str(info, 2, "ie_key"),
                 std::string("BiliBili"));

        auto fav =
            extract_url("https://www.bilibili.com/list/ml1103407912", ctx);
        CHECK_EQ(bb2_test_str(fav, "id"), std::string("3_1103407912"));
        CHECK_EQ(bb2_test_str(fav, "title"), std::string("【V2】（旧）"));
        CHECK_EQ(bb2_test_arr_size(fav, "entries"), 1u);

        CHECK_THROWS(
            extract_url("https://www.bilibili.com/list/watchlater", ctx));
        CHECK_THROWS(
            extract_url("https://www.bilibili.com/list/private1", ctx));
        CHECK_THROWS(extract_url("https://www.bilibili.com/list/gone1", ctx));

        // noplaylist + bvid -> single video url_result.
        auto nopl_ctx = bb2_test_ctx(
            Value::object({{"noplaylist", Value(true)}}));
        auto single = extract_url(
            "https://www.bilibili.com/list/1958703906?sid=547718&"
            "bvid=BV1DU4y1r7tz",
            nopl_ctx);
        CHECK_EQ(bb2_test_str(single, "_type"), std::string("url"));
        CHECK_EQ(bb2_test_str(single, "url"),
                 std::string("https://www.bilibili.com/video/BV1DU4y1r7tz"));
        CHECK_EQ(bb2_test_str(single, "ie_key"), std::string("BiliBili"));
    }

    // ---- Category ----
    {
        auto info = extract_url("https://www.bilibili.com/v/kichiku/mad", ctx);
        CHECK_EQ(bb2_test_str(info, "id"), std::string("kichiku: mad"));
        CHECK_EQ(bb2_test_str(info, "title"), std::string("kichiku: mad"));
        CHECK_EQ(bb2_test_arr_size(info, "entries"), 3u);
        CHECK_EQ(bb2_test_entry_str(info, 0, "id"),
                 std::string("BV1cat111111"));
        CHECK_EQ(bb2_test_entry_str(info, 2, "id"),
                 std::string("BV1cat333333"));
        CHECK_THROWS(
            extract_url("https://www.bilibili.com/v/anime/mad", ctx));
        CHECK_THROWS(
            extract_url("https://www.bilibili.com/v/kichiku/nope", ctx));
    }

    // ---- Search: limit slicing + all ----
    {
        auto info = extract_url("bilisearch2:test", ctx);
        CHECK_EQ(bb2_test_arr_size(info, "entries"), 2u);
        CHECK_EQ(bb2_test_entry_str(info, 0, "url"),
                 std::string("https://www.bilibili.com/video/BV1sea111111"));
        CHECK_EQ(bb2_test_entry_str(info, 0, "ie_key"),
                 std::string("BiliBili"));
        CHECK_EQ(bb2_test_entry_str(info, 0, "id"), std::string("111"));
        CHECK_EQ(bb2_test_entry_str(info, 1, "id"), std::string("222"));

        auto all = extract_url("bilisearchall:test", ctx);
        CHECK_EQ(bb2_test_arr_size(all, "entries"), 3u);
        CHECK_EQ(bb2_test_entry_str(all, 2, "id"), std::string("333"));
    }

    // ---- Audio ----
    {
        auto info =
            extract_url("https://www.bilibili.com/audio/au1003142", ctx);
        CHECK_EQ(bb2_test_str(info, "id"), std::string("1003142"));
        CHECK_EQ(bb2_test_str(info, "title"),
                 std::string("【tsukimi】YELLOW / 神山羊"));
        CHECK_EQ(bb2_test_str(info, "artist"), std::string("tsukimi"));
        CHECK_EQ(bb2_test_str(info, "description"),
                 std::string("YELLOW的mp3版！"));
        CHECK_NEAR(bb2_test_num(info, "duration"), 183, 0.001);
        CHECK_NEAR(bb2_test_num(info, "timestamp"), 1564836614, 0.001);
        CHECK_EQ(bb2_test_str(info, "uploader"),
                 std::string("十六夜tsukimiつきみぐ"));
        CHECK_NEAR(bb2_test_num(info, "comment_count"), 42, 0.001);
        CHECK_NEAR(bb2_test_num(info, "view_count"), 98765, 0.001);
        CHECK_EQ(bb2_test_arr_size(info, "formats"), 1u);
        const Value* formats = info.find("formats");
        const Value& format = formats->as_array()[0];
        CHECK_EQ(bb2_test_str(format, "url"),
                 std::string("https://cdn.example.com/audio/1003142.m4a"));
        CHECK_NEAR(bb2_test_num(format, "filesize"), 4567890, 0.001);
        CHECK_EQ(bb2_test_str(format, "vcodec"), std::string("none"));
        const Value* dl = format.find("downloader_options");
        CHECK(dl != nullptr);
        CHECK_NEAR(bb2_test_num(*dl, "http_chunk_size"), 10485760, 0.001);
        const Value* headers = format.find("http_headers");
        CHECK(headers != nullptr);
        CHECK_EQ(bb2_test_str(*headers, "Referer"),
                 std::string("https://www.bilibili.com/audio/au1003142"));
        const Value* subs = info.find("subtitles");
        CHECK(subs != nullptr && subs->is_object());
        const Value* origin = subs ? subs->find("origin") : nullptr;
        CHECK(origin != nullptr && origin->is_array() &&
              origin->as_array().size() == 1u);
        CHECK_EQ(bb2_test_str(origin->as_array()[0], "url"),
                 std::string("https://cdn.example.com/audio/1003142.lrc"));
    }

    // ---- AudioAlbum + empty album ----
    {
        auto info =
            extract_url("https://www.bilibili.com/audio/am10624", ctx);
        CHECK_EQ(bb2_test_str(info, "id"), std::string("10624"));
        CHECK_EQ(bb2_test_str(info, "title"), std::string("新曲推荐"));
        CHECK_EQ(bb2_test_str(info, "description"),
                 std::string("每天11:00更新，为你推送最新音乐"));
        CHECK_EQ(bb2_test_arr_size(info, "entries"), 2u);
        CHECK_EQ(bb2_test_entry_str(info, 0, "url"),
                 std::string("https://www.bilibili.com/audio/au1003142"));
        CHECK_EQ(bb2_test_entry_str(info, 0, "ie_key"),
                 std::string("BilibiliAudio"));
        CHECK_EQ(bb2_test_entry_str(info, 0, "album"),
                 std::string("新曲推荐"));
        CHECK_EQ(bb2_test_entry_str(info, 1, "id"), std::string("1003143"));

        auto empty = extract_url("https://www.bilibili.com/audio/am999", ctx);
        CHECK_EQ(bb2_test_str(empty, "id"), std::string("999"));
        CHECK_EQ(bb2_test_arr_size(empty, "entries"), 0u);
        CHECK(empty.find("title") == nullptr);
    }

    // ---- Player redirect ----
    {
        auto info = extract_url(
            "http://player.bilibili.com/player.html?aid=92494333&cid=157926707",
            ctx);
        CHECK_EQ(bb2_test_str(info, "_type"), std::string("url"));
        CHECK_EQ(bb2_test_str(info, "url"),
                 std::string("http://www.bilibili.tv/video/av92494333/"));
        CHECK_EQ(bb2_test_str(info, "ie_key"), std::string("BiliBili"));
        CHECK_EQ(bb2_test_str(info, "id"), std::string("92494333"));
    }

    // ---- Dynamic / opus ----
    {
        auto info =
            extract_url("https://t.bilibili.com/998134289197432852", ctx);
        CHECK_EQ(bb2_test_str(info, "_type"), std::string("url"));
        CHECK_EQ(bb2_test_str(info, "url"),
                 std::string("https://www.bilibili.com/video/BV1TAmBYVEJr"));
        CHECK(info.find("ie_key") == nullptr);

        auto orig = extract_url("https://www.bilibili.com/opus/222", ctx);
        CHECK_EQ(bb2_test_str(orig, "url"),
                 std::string("https://www.bilibili.com/video/BV1orig11111"));

        CHECK_THROWS(extract_url("https://t.bilibili.com/111", ctx));
    }
}

// ---- bilibili part C test fragment for tests/test_extractors_group32.cpp ----
// Paste fixtures + test_bilibili_c() into the group32 test file and call
// test_bilibili_c() from main(). Assumes test_common.hpp CHECK / CHECK_EQ /
// CHECK_NEAR / CHECK_THROWS, `using namespace ytdlp;`, the usual test
// includes (<string> <utility> <vector> <functional>), and that BiliIntl /
// biliIntl:series / BiliLive are registered (extract_url / find_extractor).
// Fixtures are the same canned pages/JSON as group32_draft_c_oracle.py;
// expected values are from that oracle. The fetcher serves everything from
// memory; no real site is contacted. Unknown URLs return nullopt.
//
// Fixture routes (substring / query matched):
//   bilibili.tv/en/play/34613/341736   __INITIAL_DATA__ OgvVideo page
//   bilibili.tv/en/video/2045730385    __INITIAL_DATA__ UgcVideo page
//   bilibili.tv/... (other)            og: meta fallback page
//   gateway/web/v2/ogv/play/episode?episode_id=341736  skip chapters
//   gateway/web/v2/ogv/play/episode?episode_id=999001  login code
//   gateway/web/v2/ogv/play/episode?episode_id=999002  geo code
//   gateway/web/v2/ogv/play/episode?episode_id=341737  code+message (warn)
//   gateway/web/v2/ogv/play/episodes?season_id=34613   series episodes
//   gateway/web/v2/ogv/play/episodes?season_id=1033760 fallback episodes
//   gateway/web/v2/ogv/play/season_info?season_id=34613
//   gateway/web/playurl                dash-style video/audio formats
//   gateway/web/v2/subtitle            ass/json/vtt subtitle list
//   cdn.example.com/subs/en.json       json subtitle body
//   api.bilibili.tv/reply/web/root     comment pages pn=0,1
//   api.bilibili.tv/reply/web/detail   nested replies
//   api.live.bilibili.com/room/v1/Room/get_info?id=196|999|555
//   api.live.bilibili.com/xlive/.../getRoomPlayInfo?qn=80|400|10000|30000

static const char* kBb3EpPage = R"BB3(<html><head><meta property="og:title" content="OG Title Should Lose"></head><body><script>window.__INITIAL_DATA__ = {"OgvVideo": {"epDetail": {"title_display": "E2 - The First Night", "title": "Plain Title", "desc": "Episode description.", "cover": "https://pic.bstarstatic.com/ogv/cover.png", "formatted_pub_date": "2020-10-09 16:05:00"}}};</script></body></html>)BB3";
static const char* kBb3UgcPage = R"BB3(<html><body><script>window.__INITIAL_STATE__ = {"UgcVideo": {"videoData": {"title": "UGC Trailer", "desc": "UGC description.", "cover": "https://pic.bstarstatic.com/ugc/thumb.jpg", "formatted_pub_date": "2022-11-08 12:38:44"}}};</script></body></html>)BB3";
static const char* kBb3OgPage = R"BB3(<html><head><meta property="og:title" content="OG Fallback Title"><meta property="og:description" content="OG fallback description."></head><body><div class="bstar-meta__title">Bstar Title</div></body></html>)BB3";

static const char* kBb3IntroSkip = R"BB3({"code": 0, "message": "0", "data": {"skip": {"opening_start_time": 76242, "opening_end_time": 161161, "ending_start_time": 1325742, "ending_end_time": 1403903}}})BB3";
static const char* kBb3IntroEmpty = R"BB3({"code": 0, "data": {}})BB3";
static const char* kBb3LoginCode = R"BB3({"code": 10004004, "message": "login required", "data": null})BB3";
static const char* kBb3GeoCode = R"BB3({"code": 10004001, "message": "geo", "data": null})BB3";
static const char* kBb3WarnCode = R"BB3({"code": 12345, "message": "something odd", "data": {}})BB3";

static const char* kBb3Playurl = R"BB3({"code": 0, "data": {"playurl": {"video": [{"video_resource": {"url": "https://cdn.example.com/v1080.mp4", "width": 1920, "height": 1080, "bandwidth": 4500000, "codecs": "avc1.640028", "size": 123456789}, "stream_info": {"desc_words": "1080P"}}, {"video_resource": {"url": "https://cdn.example.com/v720.mp4", "width": 1280, "height": 720, "bandwidth": 2000000, "codecs": "avc1.64001F", "size": 54321098}, "stream_info": {"desc_words": "720P"}}, {"video_resource": {"width": 640, "height": 360}, "stream_info": {"desc_words": "360P"}}], "audio_resource": [{"url": "https://cdn.example.com/a128.mp4", "bandwidth": 128000, "codecs": "mp4a.40.2", "size": 3456789}, {"bandwidth": 64000, "codecs": "mp4a.40.5"}]}}})BB3";

static const char* kBb3SubtitleList = R"BB3({"code": 0, "data": {"subtitles": [{"lang_key": "en", "lang": "English", "url": "https://cdn.example.com/subs/en.ass", "ass": {"url": "https://cdn.example.com/subs/en.ass"}, "srt": {"url": "https://cdn.example.com/subs/en.json"}}, {"lang_key": "fr", "url": "https://cdn.example.com/subs/fr.vtt"}], "video_subtitle": [{"lang_key": "id", "url": "https://cdn.example.com/subs/id.ass"}]}})BB3";
static const char* kBb3SubtitleJson = R"BB3({"body": [{"from": 0, "to": 1.0, "content": "dropped: from=0"}, {"from": 1.5, "to": 3.25, "content": "Hello"}, {"from": 4.0, "to": 5.0, "content": ""}, {"from": 65.0, "to": 66.5, "content": "World"}]})BB3";

static const char* kBb3SeasonInfo = R"BB3({"code": 0, "data": {"season": {"title": "TONIKAWA: Over the Moon For You", "description": "Series description.", "styles": [{"title": "Slice of life"}, {"title": "Comedy"}, {"title": "Romance"}], "horizontal_cover": "https://pic.bstarstatic.com/ogv/season.png", "view": "123,456"}}})BB3";
static const char* kBb3SeriesEpisodes = R"BB3({"code": 0, "data": {"sections": [{"episodes": [{"episode_id": 341736, "title_display": "E2 - The First Night", "desc": "Episode description.", "cover": "https://pic.bstarstatic.com/ogv/cover.png", "formatted_pub_date": "2020-10-09 16:05:00"}, {"episode_id": 341737, "title_display": "E3 - Next", "desc": "Third.", "cover": "https://pic.bstarstatic.com/ogv/cover3.png", "formatted_pub_date": "2020-10-16 16:05:00"}]}, {"episodes": [{"episode_id": 341738, "title": "Special", "desc": "Special desc."}]}]}})BB3";
static const char* kBb3FallbackEpisodes = R"BB3({"code": 0, "data": {"sections": [{"episodes": [{"episode_id": 11005005, "title_display": "E2 - Other"}, {"episode_id": 11005006, "title_display": "E3 - Who?", "desc": "Fallback description.", "cover": "https://pic.bstarstatic.com/ogv/fallback.png", "formatted_pub_date": "2021-12-19 16:05:00"}]}]}})BB3";

static const char* kBb3CommentsRoot0 = R"BB3({"code": 0, "data": {"replies": [{"rpid": 9001, "member": {"name": "Alice", "mid": 111, "face": "https://cdn.example.com/alice.jpg", "type": 1}, "content": {"message": "First!"}, "like_count": 42, "count": 1, "ctime_text": "2020-10-10 00:00:00"}], "cursor": {"is_end": false}}})BB3";
static const char* kBb3CommentsRoot1 = R"BB3({"code": 0, "data": {"replies": [{"rpid": 9002, "member": {"name": "Bob", "mid": 222, "face": "https://cdn.example.com/bob.jpg", "type": 0}, "content": {"message": "Second page"}, "like_count": 3, "count": 0, "ctime_text": "2020-10-11 00:00:00"}], "cursor": {"is_end": true}}})BB3";
static const char* kBb3CommentsDetail = R"BB3({"code": 0, "data": {"replies": [{"rpid": 9003, "parent": 9001, "member": {"name": "Carol", "mid": 333, "face": "https://cdn.example.com/carol.jpg"}, "content": {"message": "Reply!"}, "like_count": 5, "ctime_text": "2020-10-10 01:00:00"}], "cursor": {"is_end": true, "next": 0}}})BB3";

static const char* kBb3LiveRoom = R"BB3({"code": 0, "message": "0", "data": {"live_status": 1, "title": "Live Title", "description": "Live description.", "user_cover": "https://i0.hdslb.com/bfs/live/cover.jpg"}})BB3";
static const char* kBb3LiveRoomOff = R"BB3({"code": 0, "data": {"live_status": 0, "title": "Offline"}})BB3";
static const char* kBb3LiveRoomError = R"BB3({"code": -404, "message": "room not found", "data": null})BB3";
static const char* kBb3LivePlay80 = R"BB3({"code": 0, "data": {"playurl_info": {"playurl": {"stream": [{"format": [{"format_name": "flv", "codec": [{"codec_name": "avc", "current_qn": 80, "base_url": "/live/196.flv?", "url_info": [{"host": "https://cdn1.example.com", "extra": "token=a"}, {"host": "https://cdn2.example.com", "extra": "token=b"}]}, {"codec_name": "hevc", "current_qn": 400, "base_url": "/live/196-hevc.flv?", "url_info": [{"host": "https://cdn1.example.com", "extra": "token=c"}]}]}]}]}}}})BB3";
static const char* kBb3LivePlay400 = R"BB3({"code": 0, "data": {"playurl_info": {"playurl": {"stream": [{"format": [{"format_name": "ts", "codec": [{"codec_name": "avc", "current_qn": 400, "base_url": "/live/196.m3u8?", "url_info": [{"host": "https://cdn1.example.com", "extra": "token=d"}]}]}]}]}}}})BB3";
static const char* kBb3LivePlay10000 = R"BB3({"code": 0, "data": {"playurl_info": {"playurl": {"stream": [{"format": [{"format_name": "flv", "codec": [{"codec_name": "avc", "current_qn": 10000, "base_url": "/live/196-source.flv?", "url_info": [{"host": "https://cdn1.example.com", "extra": "token=e"}]}]}]}]}}}})BB3";
static const char* kBb3LivePlayEmpty = R"BB3({"code": 0, "data": {"playurl_info": {"playurl": {"stream": []}}}})BB3";
static const char* kBb3LivePlayLast = R"BB3({"code": 0, "data": {"live_time": 1650802769, "playurl_info": {"playurl": {"stream": []}}}})BB3";

static bool bb3t_contains(const std::string& s, const std::string& sub) {
    return s.find(sub) != std::string::npos;
}
static std::string bb3t_str(const Value& v, const char* key) {
    const Value* f = v.find(key);
    return (f && f->is_string()) ? f->as_string() : std::string("\x01");
}
static double bb3t_num(const Value& v, const char* key) {
    const Value* f = v.find(key);
    return (f && f->is_number()) ? f->as_number() : -1;
}
static size_t bb3t_arr_size(const Value& v, const char* key) {
    const Value* f = v.find(key);
    return (f && f->is_array()) ? f->as_array().size() : 0;
}
static const Value& bb3t_arr_at(const Value& v, const char* key, size_t i) {
    static const Value kNull;
    const Value* f = v.find(key);
    if (!f || !f->is_array() || i >= f->as_array().size()) return kNull;
    return f->as_array()[i];
}
static std::string bb3t_ie_key(const std::string& url) {
    InfoExtractor* ie = find_extractor(url);
    return ie ? ie->ie_key() : std::string("\x01");
}

static ExtractContext bb3t_ctx(const Value& params,
                               std::vector<std::string>* warnings) {
    WebpageFetcher fetch = [](const FetchRequest& req)
        -> std::optional<FetchResult> {
        const std::string& url = req.url;
        auto serve = [&url](const char* content) {
            return std::optional<FetchResult>(FetchResult{content, url});
        };
        auto query = [&req](const char* key) {
            auto it = req.query.find(key);
            return it == req.query.end() ? std::string() : it->second;
        };
        // BiliLive API
        if (bb3t_contains(url, "api.live.bilibili.com/room/v1/Room/get_info")) {
            if (query("id") == "196") return serve(kBb3LiveRoom);
            if (query("id") == "999") return serve(kBb3LiveRoomOff);
            if (query("id") == "555") return serve(kBb3LiveRoomError);
            return std::nullopt;
        }
        if (bb3t_contains(url, "getRoomPlayInfo")) {
            if (query("qn") == "80") return serve(kBb3LivePlay80);
            if (query("qn") == "400") return serve(kBb3LivePlay400);
            if (query("qn") == "10000") return serve(kBb3LivePlay10000);
            if (query("qn") == "30000") return serve(kBb3LivePlayLast);
            return serve(kBb3LivePlayEmpty);
        }
        // Comments
        if (bb3t_contains(url, "api.bilibili.tv/reply/web/root"))
            return serve(query("pn") == "0" ? kBb3CommentsRoot0
                                            : kBb3CommentsRoot1);
        if (bb3t_contains(url, "api.bilibili.tv/reply/web/detail"))
            return serve(kBb3CommentsDetail);
        // Intl gateway
        if (bb3t_contains(url, "/web/v2/ogv/play/episode?")) {
            if (bb3t_contains(url, "episode_id=341736")) return serve(kBb3IntroSkip);
            if (bb3t_contains(url, "episode_id=999001")) return serve(kBb3LoginCode);
            if (bb3t_contains(url, "episode_id=999002")) return serve(kBb3GeoCode);
            if (bb3t_contains(url, "episode_id=341737")) return serve(kBb3WarnCode);
            return serve(kBb3IntroEmpty);
        }
        if (bb3t_contains(url, "/web/v2/ogv/play/episodes?")) {
            if (bb3t_contains(url, "season_id=34613")) return serve(kBb3SeriesEpisodes);
            if (bb3t_contains(url, "season_id=1033760")) return serve(kBb3FallbackEpisodes);
            return std::nullopt;
        }
        if (bb3t_contains(url, "/web/v2/ogv/play/season_info?"))
            return serve(kBb3SeasonInfo);
        if (bb3t_contains(url, "/web/playurl")) return serve(kBb3Playurl);
        if (bb3t_contains(url, "/web/v2/subtitle")) return serve(kBb3SubtitleList);
        if (bb3t_contains(url, "cdn.example.com/subs/en.json"))
            return serve(kBb3SubtitleJson);
        // Webpages
        if (bb3t_contains(url, "bilibili.tv/en/play/34613/341736"))
            return serve(kBb3EpPage);
        if (bb3t_contains(url, "bilibili.tv/en/video/2045730385"))
            return serve(kBb3UgcPage);
        if (bb3t_contains(url, "bilibili.tv/") ||
            bb3t_contains(url, "biliintl.com/"))
            return serve(kBb3OgPage);
        return std::nullopt;
    };
    WarnFn2 warn = [warnings](const std::string& msg) {
        if (warnings) warnings->push_back(msg);
    };
    return make_context(fetch, params, warn);
}

static void test_bilibili_c() {
    // ---- suitable / match ----
    CHECK_EQ(bb3t_ie_key("https://www.bilibili.tv/en/play/34613/341736"),
             std::string("BiliIntl"));
    CHECK_EQ(bb3t_ie_key("https://www.biliintl.com/en/play/34613/341736"),
             std::string("BiliIntl"));
    CHECK_EQ(bb3t_ie_key("https://bilibili.tv/en/video/2019955076"),
             std::string("BiliIntl"));
    CHECK_EQ(bb3t_ie_key("https://www.bilibili.tv/video/2019955076"),
             std::string("BiliIntl"));
    CHECK_EQ(bb3t_ie_key("https://www.bilibili.tv/EN/video/2019955076"),
             std::string("BiliIntl"));
    CHECK_EQ(bb3t_ie_key("https://www.bilibili.tv/en/play/34613"),
             std::string("biliIntl:series"));
    CHECK_EQ(bb3t_ie_key("https://www.bilibili.tv/en/media/1048837"),
             std::string("biliIntl:series"));
    CHECK_EQ(bb3t_ie_key("https://www.biliintl.com/EN/play/34613"),
             std::string("biliIntl:series"));
    CHECK_EQ(bb3t_ie_key("https://live.bilibili.com/196"),
             std::string("BiliLive"));
    CHECK_EQ(bb3t_ie_key("https://live.bilibili.com/blanc/196"),
             std::string("BiliLive"));
    CHECK_EQ(bb3t_ie_key("https://live.bilibili.com/196?broadcast_type=0"),
             std::string("BiliLive"));

    // ---- BiliIntl episode (formats + subtitles + chapters) ----
    {
        std::vector<std::string> warnings;
        Value params = Value::object({{"writesubtitles", Value(true)}});
        ExtractContext ctx = bb3t_ctx(params, &warnings);
        Value info = extract_url(
            "https://www.bilibili.tv/en/play/34613/341736", ctx);
        CHECK_EQ(bb3t_str(info, "id"), std::string("341736"));
        CHECK_EQ(bb3t_str(info, "title"), std::string("E2 - The First Night"));
        CHECK_EQ(bb3t_str(info, "description"),
                 std::string("Episode description."));
        CHECK_EQ(bb3t_str(info, "thumbnail"),
                 std::string("https://pic.bstarstatic.com/ogv/cover.png"));
        CHECK_EQ(bb3t_num(info, "timestamp"), 1602259500);
        CHECK_EQ(bb3t_num(info, "episode_number"), 2);
        // formats: 2 video (no-url skipped) + 1 audio (no-url skipped)
        CHECK_EQ(bb3t_arr_size(info, "formats"), size_t(3));
        const Value& v0 = bb3t_arr_at(info, "formats", 0);
        CHECK_EQ(bb3t_str(v0, "url"),
                 std::string("https://cdn.example.com/v1080.mp4"));
        CHECK_EQ(bb3t_str(v0, "ext"), std::string("mp4"));
        CHECK_EQ(bb3t_str(v0, "format_note"), std::string("1080P"));
        CHECK_EQ(bb3t_num(v0, "width"), 1920);
        CHECK_EQ(bb3t_num(v0, "height"), 1080);
        CHECK_EQ(bb3t_num(v0, "vbr"), 4500000);
        CHECK_EQ(bb3t_str(v0, "acodec"), std::string("none"));
        CHECK_EQ(bb3t_str(v0, "vcodec"), std::string("avc1.640028"));
        CHECK_EQ(bb3t_num(v0, "filesize"), 123456789);
        const Value& a0 = bb3t_arr_at(info, "formats", 2);
        CHECK_EQ(bb3t_str(a0, "url"),
                 std::string("https://cdn.example.com/a128.mp4"));
        CHECK_EQ(bb3t_num(a0, "abr"), 128000);
        CHECK_EQ(bb3t_str(a0, "acodec"), std::string("mp4a.40.2"));
        CHECK_EQ(bb3t_str(a0, "vcodec"), std::string("none"));
        // chapters from skip ms
        CHECK_EQ(bb3t_arr_size(info, "chapters"), size_t(2));
        CHECK_NEAR(bb3t_num(bb3t_arr_at(info, "chapters", 0), "start_time"),
                   76.242, 1e-9);
        CHECK_NEAR(bb3t_num(bb3t_arr_at(info, "chapters", 0), "end_time"),
                   161.161, 1e-9);
        CHECK_EQ(bb3t_str(bb3t_arr_at(info, "chapters", 0), "title"),
                 std::string("Intro"));
        CHECK_NEAR(bb3t_num(bb3t_arr_at(info, "chapters", 1), "start_time"),
                   1325.742, 1e-9);
        CHECK_EQ(bb3t_str(bb3t_arr_at(info, "chapters", 1), "title"),
                 std::string("Outro"));
        // subtitles: en ass (deduped) + en srt from json, id ass, fr vtt warn
        const Value* subs = info.find("subtitles");
        CHECK(subs && subs->is_object());
        CHECK_EQ(bb3t_arr_size(*subs, "en"), size_t(2));
        CHECK_EQ(bb3t_str(bb3t_arr_at(*subs, "en", 0), "ext"),
                 std::string("ass"));
        CHECK_EQ(bb3t_str(bb3t_arr_at(*subs, "en", 0), "url"),
                 std::string("https://cdn.example.com/subs/en.ass"));
        CHECK_EQ(bb3t_str(bb3t_arr_at(*subs, "en", 1), "ext"),
                 std::string("srt"));
        CHECK_EQ(bb3t_str(bb3t_arr_at(*subs, "en", 1), "data"),
                 std::string("1\n00:00:01,500 --> 00:00:03,250\nHello\n\n"
                             "2\n00:01:05,000 --> 00:01:06,500\nWorld"));
        CHECK_EQ(bb3t_arr_size(*subs, "id"), size_t(1));
        CHECK(subs->find("fr") == nullptr ||
              bb3t_arr_size(*subs, "fr") == 0);
        CHECK_EQ(warnings.size(), size_t(1));
        CHECK(bb3t_contains(warnings[0], "Unexpected subtitle extension"));
        const Value* headers = info.find("http_headers");
        CHECK(headers && bb3t_str(*headers, "Referer") ==
                             "https://www.bilibili.tv/");
        CHECK(info.find("comments") == nullptr);
    }

    // ---- BiliIntl UGC (aid), subtitles gated off, no chapters ----
    {
        std::vector<std::string> warnings;
        ExtractContext ctx = bb3t_ctx(Value::object({}), &warnings);
        Value info = extract_url(
            "https://www.bilibili.tv/en/video/2045730385", ctx);
        CHECK_EQ(bb3t_str(info, "id"), std::string("2045730385"));
        CHECK_EQ(bb3t_str(info, "title"), std::string("UGC Trailer"));
        CHECK_EQ(bb3t_num(info, "timestamp"), 1667911124);
        CHECK(info.find("episode_number") == nullptr);
        const Value* chapters = info.find("chapters");
        CHECK(chapters && chapters->is_null());
        const Value* subs = info.find("subtitles");
        CHECK(subs && subs->is_object() && subs->as_object().empty());
        CHECK_EQ(bb3t_arr_size(info, "formats"), size_t(3));
    }

    // ---- BiliIntl non-Bstation fallback via episode list ----
    {
        std::vector<std::string> warnings;
        ExtractContext ctx = bb3t_ctx(Value::object({}), &warnings);
        Value info = extract_url(
            "https://www.bilibili.tv/en/play/1033760/11005006", ctx);
        CHECK_EQ(bb3t_str(info, "title"), std::string("E3 - Who?"));
        CHECK_EQ(bb3t_num(info, "episode_number"), 3);
        CHECK_EQ(bb3t_str(info, "description"),
                 std::string("Fallback description."));
    }

    // ---- BiliIntl comments (getcomments) ----
    {
        std::vector<std::string> warnings;
        Value params = Value::object({{"getcomments", Value(true)}});
        ExtractContext ctx = bb3t_ctx(params, &warnings);
        Value info = extract_url(
            "https://www.bilibili.tv/en/play/34613/341736", ctx);
        CHECK_EQ(bb3t_arr_size(info, "comments"), size_t(3));
        const Value& c0 = bb3t_arr_at(info, "comments", 0);
        CHECK_EQ(bb3t_str(c0, "author"), std::string("Alice"));
        CHECK_EQ(bb3t_num(c0, "author_id"), 111);
        CHECK_EQ(bb3t_str(c0, "text"), std::string("First!"));
        CHECK_EQ(bb3t_num(c0, "id"), 9001);
        CHECK_EQ(bb3t_num(c0, "like_count"), 42);
        CHECK_EQ(bb3t_num(c0, "timestamp"), 1602288000);
        const Value* uploader = c0.find("author_is_uploader");
        CHECK(uploader && uploader->is_bool() && uploader->as_bool());
        const Value& c1 = bb3t_arr_at(info, "comments", 1);
        CHECK_EQ(bb3t_str(c1, "author"), std::string("Carol"));
        CHECK_EQ(bb3t_num(c1, "parent"), 9001);
        CHECK(c1.find("author_is_uploader") == nullptr);
        const Value& c2 = bb3t_arr_at(info, "comments", 2);
        CHECK_EQ(bb3t_str(c2, "author"), std::string("Bob"));
        const Value* bob_up = c2.find("author_is_uploader");
        CHECK(bob_up && bob_up->is_bool() && !bob_up->as_bool());
    }

    // ---- _call_api code handling: login / geo / warn ----
    {
        std::vector<std::string> warnings;
        ExtractContext ctx = bb3t_ctx(Value::object({}), &warnings);
        CHECK_THROWS(extract_url(
            "https://www.bilibili.tv/en/play/34613/999001", ctx));
        ExtractContext ctx2 = bb3t_ctx(Value::object({}), &warnings);
        bool geo = false;
        try {
            extract_url("https://www.bilibili.tv/en/play/34613/999002", ctx2);
        } catch (const GeoRestrictedError&) {
            geo = true;
        } catch (...) {
        }
        CHECK(geo);
        // Non-fatal code: warns with "<errnote>: BiliIntl said: <message>"
        // and extraction continues (og fallback page title).
        std::vector<std::string> warnings3;
        ExtractContext ctx3 = bb3t_ctx(Value::object({}), &warnings3);
        Value info = extract_url(
            "https://www.bilibili.tv/en/play/1033760/341737", ctx3);
        CHECK_EQ(warnings3.size(), size_t(1));
        CHECK(bb3t_contains(warnings3[0], "BiliIntl said: something odd"));
        CHECK_EQ(bb3t_str(info, "title"), std::string("Bstar Title"));
        const Value* chapters = info.find("chapters");
        CHECK(chapters && chapters->is_null());
    }

    // ---- BiliIntlSeries playlist + smuggled entry ----
    std::string smuggled_url;
    {
        std::vector<std::string> warnings;
        ExtractContext ctx = bb3t_ctx(Value::object({}), &warnings);
        Value info = extract_url("https://www.bilibili.tv/en/play/34613", ctx);
        CHECK_EQ(bb3t_str(info, "_type"), std::string("playlist"));
        CHECK_EQ(bb3t_str(info, "id"), std::string("34613"));
        CHECK_EQ(bb3t_str(info, "title"),
                 std::string("TONIKAWA: Over the Moon For You"));
        CHECK_EQ(bb3t_str(info, "description"),
                 std::string("Series description."));
        CHECK_EQ(bb3t_str(info, "thumbnail"),
                 std::string("https://pic.bstarstatic.com/ogv/season.png"));
        CHECK_EQ(bb3t_num(info, "view_count"), 123456);
        CHECK_EQ(bb3t_arr_size(info, "categories"), size_t(3));
        CHECK_EQ(bb3t_arr_at(info, "categories", 0).as_string(),
                 std::string("Slice of life"));
        CHECK_EQ(bb3t_arr_at(info, "categories", 2).as_string(),
                 std::string("Romance"));
        CHECK_EQ(bb3t_arr_size(info, "entries"), size_t(3));
        const Value& e0 = bb3t_arr_at(info, "entries", 0);
        CHECK_EQ(bb3t_str(e0, "_type"), std::string("url"));
        CHECK_EQ(bb3t_str(e0, "ie_key"), std::string("BiliIntl"));
        CHECK_EQ(bb3t_str(e0, "id"), std::string("341736"));
        smuggled_url = bb3t_str(e0, "url");
        CHECK(bb3t_contains(smuggled_url,
                            "https://www.bilibili.tv/en/play/34613/341736"));
        CHECK_EQ(bb3t_str(bb3t_arr_at(info, "entries", 2), "id"),
                 std::string("341738"));
    }
    {
        // Smuggled metadata shortcut: title/episode_number from the
        // series entry, no webpage metadata needed.
        std::vector<std::string> warnings;
        ExtractContext ctx = bb3t_ctx(Value::object({}), &warnings);
        Value info = extract_url(smuggled_url, ctx);
        CHECK_EQ(bb3t_str(info, "title"), std::string("E2 - The First Night"));
        CHECK_EQ(bb3t_num(info, "episode_number"), 2);
        CHECK_EQ(bb3t_arr_size(info, "formats"), size_t(3));
    }

    // ---- BiliLive ----
    {
        std::vector<std::string> warnings;
        ExtractContext ctx = bb3t_ctx(Value::object({}), &warnings);
        Value info = extract_url("https://live.bilibili.com/196", ctx);
        CHECK_EQ(bb3t_str(info, "id"), std::string("196"));
        CHECK_EQ(bb3t_str(info, "title"), std::string("Live Title"));
        CHECK_EQ(bb3t_str(info, "description"),
                 std::string("Live description."));
        CHECK_EQ(bb3t_str(info, "thumbnail"),
                 std::string("https://i0.hdslb.com/bfs/live/cover.jpg"));
        // timestamp from the LAST getRoomPlayInfo response (qn=30000)
        CHECK_EQ(bb3t_num(info, "timestamp"), 1650802769);
        const Value* is_live = info.find("is_live");
        CHECK(is_live && is_live->is_bool() && is_live->as_bool());
        // qn80: 2 hosts (hevc current_qn=400 skipped), qn400: 1, qn10000: 1
        CHECK_EQ(bb3t_arr_size(info, "formats"), size_t(4));
        const Value& f0 = bb3t_arr_at(info, "formats", 0);
        CHECK_EQ(bb3t_str(f0, "url"),
                 std::string("https://cdn1.example.com/live/196.flv?token=a"));
        CHECK_EQ(bb3t_str(f0, "ext"), std::string("flv"));
        CHECK_EQ(bb3t_str(f0, "vcodec"), std::string("avc"));
        CHECK_EQ(bb3t_num(f0, "quality"), 0);
        CHECK_EQ(bb3t_str(f0, "format_id"), std::string("low"));
        CHECK_EQ(bb3t_str(f0, "format_note"), std::string("流畅"));
        const Value& f1 = bb3t_arr_at(info, "formats", 1);
        CHECK_EQ(bb3t_str(f1, "url"),
                 std::string("https://cdn2.example.com/live/196.flv?token=b"));
        const Value& f2 = bb3t_arr_at(info, "formats", 2);
        CHECK_EQ(bb3t_str(f2, "ext"), std::string("ts"));
        CHECK_EQ(bb3t_num(f2, "quality"), 3);
        CHECK_EQ(bb3t_str(f2, "format_id"), std::string("blue_ray"));
        CHECK_EQ(bb3t_str(f2, "format_note"), std::string("蓝光"));
        const Value& f3 = bb3t_arr_at(info, "formats", 3);
        CHECK_EQ(bb3t_num(f3, "quality"), 4);
        CHECK_EQ(bb3t_str(f3, "format_id"), std::string("source"));
        CHECK_EQ(bb3t_str(f3, "format_note"), std::string("原画"));
        const Value* headers = info.find("http_headers");
        CHECK(headers && bb3t_str(*headers, "Referer") ==
                             "https://live.bilibili.com/196");
    }
    {
        std::vector<std::string> warnings;
        ExtractContext ctx = bb3t_ctx(Value::object({}), &warnings);
        bool not_live = false;
        try {
            extract_url("https://live.bilibili.com/999", ctx);
        } catch (const ExtractorError& e) {
            not_live = bb3t_contains(e.what(), "Streamer is not live") &&
                       e.expected;
        }
        CHECK(not_live);
        ExtractContext ctx2 = bb3t_ctx(Value::object({}), &warnings);
        bool api_error = false;
        try {
            extract_url("https://live.bilibili.com/555", ctx2);
        } catch (const ExtractorError& e) {
            api_error = bb3t_contains(e.what(), "room not found");
        }
        CHECK(api_error);
    }
}

int main() {
    test_bilibili_a();
    test_bilibili_b();
    test_bilibili_c();
    return test_finish("extractors_group32");
}
