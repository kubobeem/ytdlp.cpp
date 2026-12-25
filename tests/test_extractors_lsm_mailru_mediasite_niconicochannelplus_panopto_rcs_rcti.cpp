// DRAFT tests for batch3 part A: lsm.py + mailru.py +
// mediasite.py. Canned fixtures only; no real site is contacted.
// Fixtures/expected values mirror batch3_draft_a_oracle.py.
//
// Coordinator: paste into the batch3 test file as a self-contained
// section (all names a_/Lsm/MailRu/Mediasite-prefixed to avoid
// collisions with other parts) and call
// run_a_lsm_mailru_mediasite_tests() from main(). Registration
// order IS load-bearing for these nine classes (MailRu swallows
// crafted music/Mediasite URLs; see batch3_draft_a.cpp header),
// and the dispatch checks pin the registration set/order.
// Standalone check used while drafting:
//   g++ -std=c++17 -DBATCH3_A_STANDALONE_MAIN -I<tree>/src
//     -I<tree>/tests batch3_draft_a.cpp batch3_draft_a_test.cpp
//     -L<tree>/build -lytdlp_cpp -lcrypto -o /tmp/test_batch3_a
#include <algorithm>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "extractor_base.hpp"
#include "test_common.hpp"
#include "utils_errors.hpp"
#include "utils_url.hpp"

namespace ytdlp {
// Declared in batch3_draft_a.cpp (coordinator: group header).
void register_lsm_mailru_mediasite_extractors(
    std::vector<std::shared_ptr<InfoExtractor>>& out);
}  // namespace ytdlp

using namespace ytdlp;

static bool a_t_contains(const std::string& s,
                         const std::string& sub) {
    return s.find(sub) != std::string::npos;
}
static bool a_t_has(const Value& v, const char* k) {
    return v.find(k) != nullptr;
}
static std::string a_t_str(const Value& v, const char* k) {
    const Value* p = v.find(k);
    return p && p->is_string() ? p->as_string() : std::string();
}
static double a_t_num(const Value& v, const char* k) {
    const Value* p = v.find(k);
    return p && p->is_number() ? p->as_number() : -1;
}
static size_t a_t_arr(const Value& v, const char* k) {
    const Value* p = v.find(k);
    return p && p->is_array() ? p->as_array().size() : 0;
}
static const Value& a_t_at(const Value& v, const char* k,
                           size_t i) {
    return v.find(k)->as_array()[i];
}

// Request log ("url|vid=..|data=..|q:k=v,..|h:k=v,..") +
// warnings (reset by a_t_ctx()).
static std::vector<std::string> a_seen;
static std::vector<std::string> a_warnings;
static int a_t_seen_count(const std::string& sub) {
    int n = 0;
    for (const auto& u : a_seen)
        if (a_t_contains(u, sub)) ++n;
    return n;
}
static bool a_t_seen_any(const std::string& sub) {
    return a_t_seen_count(sub) > 0;
}

static const char* kAMasterM3u8 =
    "#EXTM3U\n"
    "#EXT-X-STREAM-INF:BANDWIDTH=2000000,RESOLUTION=1280x720\n"
    "https://cdn.example.com/hls/720.m3u8\n"
    "#EXT-X-STREAM-INF:BANDWIDTH=800000,RESOLUTION=640x360\n"
    "https://cdn.example.com/hls/360.m3u8\n";

static std::string a_t_mailru_video(const std::string& title,
                                    const std::string& extra_meta) {
    return std::string(
               R"J({"videos":[{"url":"https://cdn.example.com/mail/720.mp4","key":"720p"},{"url":"https://cdn.example.com/mail/hd.mp4","key":"HD"},{"url":"","key":"360p"},{"key":"240p"}],"meta":{"title":")J") +
           title + R"J(","poster":"https://img.example.com/mail.jpg","duration":184,"timestamp":1393235077)J" +
           extra_meta +
           R"J(},"author":{"name":"sonypicturesrus","id":"sonypicturesrus@mail.ru"},"viewsCount":"1234"})J";
}

static ExtractContext a_t_ctx() {
    a_seen.clear();
    a_warnings.clear();
    WebpageFetcher fetch = [](const FetchRequest& req)
        -> std::optional<FetchResult> {
        std::string u = req.url;
        std::string log = u + "|vid=" + req.video_id.value_or("");
        if (req.data) log += "|data=" + *req.data;
        for (const auto& [k, v] : req.query)
            log += "|q:" + k + "=" + v;
        for (const auto& [k, v] : req.headers)
            log += "|h:" + k + "=" + v;
        a_seen.push_back(log);
        auto mk = [&](const std::string& c) {
            return FetchResult{c, u};
        };
        auto has = [&](const char* sub) {
            return a_t_contains(u, sub);
        };
        std::string data = req.data.value_or("");
        auto data_has = [&](const char* sub) {
            return a_t_contains(data, sub);
        };
        auto query = [&](const char* key) -> std::string {
            auto it = req.query.find(key);
            return it == req.query.end() ? "" : it->second;
        };

        // --- shared manifests ---
        if (has("cdn.example.com/master.m3u8") ||
            has("cdn.example.com/replay.m3u8") ||
            has("cdn.example.com/media.m3u8"))
            return mk(kAMasterM3u8);
        // missing.m3u8 / dash.mpd / smooth.ism: fetch failure
        // (fatal=False upstream).

        // --- lsm LR embed pages ---
        if (has("latvijasradio.lsm.lv/lv/embed"))
            return mk(
                "LR.audio.Player({poster:\"/poster.jpg\"},"
                "{audio:[{id:\"a342781\",title:\"Episode title\","
                "duration:1823,sources:["
                "{file:\"https://cdn.example.com/a.mp3\"},"
                "{file:\"not a url\"},"
                "{file:\"https://cdn.example.com/master.m3u8\"}"
                "]}]});");
        if (has("lr1.lsm.lv/lv/embed"))
            return mk(
                "LR.audio.Player({poster:"
                "\"https://img.example.com/show.jpg\"},"
                "{audio:[{id:\"a303104\",title:\"Show\","
                "duration:3222,sources:["
                "{file:\"https://cdn.example.com/show.mp3\"}]}],"
                "video:[{id:\"v303104\",duration:3222,sources:["
                "{file:\"https://cdn.example.com/show.mp4\"}]}]});");
        if (has("radioteatris.lsm.lv/lv/embed"))
            return mk(
                "LR.audio.Player({poster:},"
                "{audio:[{id:\"a297397\",title:\"Play part 1\","
                "duration:3300,sources:["
                "{file:\"https://cdn.example.com/missing.m3u8\"}"
                "]}]});");
        if (has("pieci.lv/lv/embed"))
            return mk("LR.audio.Player({},{});");

        // --- lsm LTV embed pages (keyed by c= value) ---
        if (has("ltv.lsm.lv/embed")) {
            if (has("c=backscreen1"))
                return mk(
                    "window.ltvEmbedPayload = {\"source\":"
                    "{\"name\":\"backscreen\",\"embed_url\":"
                    "\"https://cdn.example.com/embed/1\","
                    "\"poster\":\"https://img.example.com/p.jpg\"},"
                    "\"parentInfo\":{\"title\":\"Show\","
                    "\"duration\":1442}};");
            if (has("c=telia1"))
                return mk(
                    "window.ltvEmbedPayload = {\"source\":"
                    "{\"name\":\"telia\",\"embed_url\":"
                    "\"https://cdn.example.com/embed/2\"},"
                    "\"parentInfo\":{}};");
            if (has("c=youtube1"))
                return mk(
                    "window.ltvEmbedPayload = {\"source\":"
                    "{\"name\":\"youtube\",\"id\":\"wUnFArIPDSY\","
                    "\"poster\":\"https://img.example.com/yt.jpg\"},"
                    "\"parentInfo\":{\"title\":\"Eurovision\","
                    "\"duration\":\"5269\"}};");
            if (has("c=vimeo1"))
                return mk(
                    "window.ltvEmbedPayload = {\"source\":"
                    "{\"name\":\"vimeo\",\"id\":\"123\"}};");
            if (has("c=noembed1"))
                return mk(
                    "window.ltvEmbedPayload = {\"source\":"
                    "{\"name\":\"backscreen\"}};");
            return std::nullopt;
        }

        // --- lsm replay pages (Nuxt) ---
        if (has("replay.lsm.lv/lv/klausies/ieraksts"))
            return mk(
                "<script>window.__REPLAY__=(function(a){return "
                "{data:[{playback:{type:\"playable_audio_lr\","
                "service:{hls_url:"
                "\"https://cdn.example.com/replay.m3u8\"}},"
                "mediaItem:{title:\"Radio episode\",lead:\"\","
                "body:\"Body text\",duration:1823,"
                "aired_at:\"2023-11-21T00:00:00Z\","
                "largeThumbnail:"
                "\"https://img.example.com/large.jpg\"},"
                "extra2:Object.create(null),"
                "extra:Object.create(null,{foo:1})}]};}"
                "(\"x\"))</script>");
        if (has("replay.lsm.lv/lv/skaties/ieraksts"))
            return mk(
                "<script>window.__REPLAY__=(function(a){return "
                "{data:[{playback:{type:\"embed\",service:{url:"
                "\"https://ltv.lsm.lv/embed?c=xyz\"}},"
                "mediaItem:{title:\"TV episode\","
                "body:\"Only body\",duration:1442,"
                "aired_at:\"not a date\","
                "largeThumbnail:\"/relative.jpg\"}}]};}"
                "(\"x\"))</script>");
        if (has("replay.lsm.lv/ru/skaties/statja"))
            return mk(
                "<script>window.__REPLAY__=(function(a){return "
                "{data:[{playback:{type:\"dash\",service:{}},"
                "mediaItem:{title:\"Nope\"}}]};}"
                "(\"x\"))</script>");

        // --- mailru video ---
        if (has("my.mail.ru/+/video/meta/7949340477499637815"))
            return mk(a_t_mailru_video(
                "Movie.mp4",
                ",\"accId\":46301138,\"itemId\":76"));
        if (has("my.mail.ru/+/video/meta/111"))
            return mk(a_t_mailru_video("Relative Meta", ""));
        if (has("my.mail.ru/+/video/meta/222"))
            return std::nullopt;  // non-fatal, then fallback
        if (has("my.mail.ru/+/video/meta/333"))
            return mk(a_t_mailru_video("Second Regex.mp4.backup",
                                       ""));
        if (has("my.mail.ru/+/video/meta/444"))
            return mk(a_t_mailru_video("Nested Meta", ""));
        if (has("api.video.mail.ru/videos/"))
            return mk(a_t_mailru_video("Fallback Title", ""));
        if (has("my.mail.ru/video/top"))
            return mk(
                "<script class=\"sp-video__page-config\">"
                "{\"metaUrl\":\"/+/video/meta/111\"}</script>");
        if (has("corp/hitech/video/"))
            return mk("<html>no config here</html>");
        if (has("failcase/video/"))
            return mk(
                "<script class=\"sp-video__page-config\">"
                "{\"metaUrl\":\"https://my.mail.ru/+/video/"
                "meta/222\"}</script>");
        if (has("secondregex/video/"))
            return mk(
                "<html>{\"video\": {\"metaUrl\": "
                "\"https://my.mail.ru/+/video/meta/333\"},"
                "\"other\":1}</html>");
        if (has("nested/video/"))
            return mk(
                "<script class=\"sp-video__page-config\">"
                "{\"video\":{\"metaUrl\":"
                "\"https://my.mail.ru/+/video/meta/444\"}}"
                "</script>");

        // --- mailru music pages + ajax search ---
        if (has("my.mail.ru/music/songs/")) {
            if (has("aaaa1111"))
                return mk(
                    "<meta property=\"og:title\" "
                    "content=\"NotFound\">");
            return mk(
                "<meta property=\"og:title\" "
                "content=\"Artist - Track\">");
        }
        if (has("my.mail.ru/cgi-bin/my/ajax")) {
            std::string q = query("arg_query");
            std::string offset = query("arg_offset");
            if (q == "Artist - Track")
                return mk(
                    R"J(["junk",{"MusicData":[{"File":"other1","URL":"https://cdn.example.com/other.mp3"},{"File":"4e31f7125d0dfaef505d947642366893","URL":"https://cdn.example.com/track.mp3","AlbumCoverURL":"https://img.example.com/cover.jpg","OwnerName":"Igor","UploaderID":"1459196328","DurationInSeconds":280,"PlayCount":99,"Name":"Track","Author":"Artist","Album":"Album Name","BitRate":320}]}])J");
            if (q == "NotFound")
                return mk(R"J([{"MusicData":[]}])J");
            if (q == "black shadow") {
                if (offset == "0")
                    return mk(
                        R"J([{"MusicData":[{"File":"bad1"},{"File":"song1","URL":"https://cdn.example.com/song1.mp3","FiledAlbumCover":"https://img.example.com/filed.jpg","OwnerName_Text_HTML":"Owner","Duration":"4:40","PlayCount_hr":"42","Name":"Shadow","Author":"Black","BitRate":"192"}],"Results":{"music":{"Total":100}}}])J");
                if (offset == "100")
                    return mk(
                        R"J([{"MusicData":[{"File":"song2","URL":"https://cdn.example.com/song2.mp3"}],"Results":{"music":{"Total":100}}}])J");
                if (offset == "200")
                    return mk(
                        R"J([{"MusicData":[{"File":"song3","URL":"https://cdn.example.com/song3.mp3","Name_Text_HTML":"Third","Author_Text_HTML":"Singer","DurationStr":"1:02"}],"Results":{"music":{"Total":100}}}])J");
                return mk(R"J([{"MusicData":[]}])J");
            }
            if (q == "emptyquery")
                return mk(R"J([{"MusicData":[]}])J");
            if (q == "endless")
                return mk(
                    R"J([{"MusicData":[{"File":"loop1","URL":"https://cdn.example.com/loop.mp3"}]}])J");
            return std::nullopt;
        }

        // --- mediasite play pages + player options ---
        if (has("/Mediasite/Play/aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"))
            return FetchResult{
                "<div id=\"ServicePath\">/custom/service</div>",
                "https://redirect.example.com/Mediasite/Play/"
                "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"};
        if (has("/Mediasite/Showcase/live/Presentation/"
                "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb"))
            return mk(
                "<div id='ServicePath'>"
                "/Mediasite/PlayerService/PlayerService.svc/json"
                "</div>");
        if (has("/Mediasite/Play/cccccccccccccccccccccccccccccccc") ||
            has("/Mediasite/Play/dddddddddddddddddddddddddddddddd"))
            return mk("<html>no service path</html>");
        if (has("/GetPlayerOptions")) {
            if (data_has("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"))
                return mk(
                    R"J({"d":{"Presentation":{"Title":"Lecture","Description":"About","Duration":7713088,"UnixTime":1413309600000,"Streams":[{"StreamType":0,"ThumbnailUrl":"/thumb0.jpg","VideoUrls":[{"Location":"https://cdn.example.com/lecture.mp4","MimeType":"video/mp4"},{"Location":"https://cdn.example.com/media.m3u8","MimeType":"application/x-mpegURL"},{"Location":"https://cdn.example.com/dash.mpd","MediaType":"Dash"},{"Location":"https://cdn.example.com/smooth.ism","MediaType":"SS"},{"Location":"","MimeType":"video/mp4"}]},{"StreamType":2,"HasSlideContent":true,"SlideBaseUrl":"https://cdn.example.com/slides/","SlideImageFileNameTemplate":"slide_{0:D4}.jpg","Slides":[{"Number":1,"Time":5000},{"Number":2,"Time":65000},{"Time":125000}],"ThumbnailUrl":"thumb2.jpg","VideoUrls":[]},{"StreamType":null,"VideoUrls":[{"Location":"https://cdn.example.com/skip.mp4"}]},{"StreamType":9,"VideoUrls":[{"Location":"https://cdn.example.com/old.wmv","MimeType":"video/x-ms-wmv"}]}]},"PlayerLayoutOptions":{"Images":{"DefaultSlide":{"ImageFilename":"default.jpg"}}}}})J");
            if (data_has("bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb"))
                return mk(
                    R"J({"d":{"Presentation":{"Title":"Slides Only","Duration":5000,"Streams":[{"StreamType":2,"HasSlideContent":true,"SlideBaseUrl":"https://cdn.example.com/s2/","SlideImageFileNameTemplate":"s-{0}.jpg","Slides":[{"Time":2000},{"Number":10,"Time":3000}],"VideoUrls":[]}]},"PlayerLayoutOptions":{"Images":{"DefaultStreamImage":{"ImageFilename":"stream-default.jpg"}}}}})J");
            if (data_has("cccccccccccccccccccccccccccccccc"))
                return mk(
                    R"J({"d":{"Presentation":null,"PlayerPresentationStatusMessage":"gone"}})J");
            if (data_has("dddddddddddddddddddddddddddddddd"))
                return mk(
                    R"J({"d":{"Presentation":{"Title":"Empty Streams","Streams":[]}}})J");
            return std::nullopt;
        }

        // --- mediasite catalogs ---
        if (has("/Mediasite/Catalog/Full/"
                "eeeeeeeeeeeeeeeeeeeeeeeeeeeeeeee") &&
            !has("GetPresentationsForFolder"))
            return mk(
                "<script>AntiForgeryToken: "
                "'placeholder-token', AntiForgeryHeaderName: "
                "\"X-Custom-Token\"</script>");
        if (has("/Mediasite/Catalog/Full/"
                "ffffffffffffffffffffffffffffffff") &&
            !has("GetPresentationsForFolder"))
            return mk("<html>no token</html>");
        if (has("/Catalog/Data/GetPresentationsForFolder")) {
            if (data_has("eeeeeeeeeeeeeeeeeeeeeeeeeeeeeeee"))
                return mk(
                    R"J({"PresentationDetailsList":[{"Id":"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"},{"Id":12345},"junk",{"Id":""},{}],"CurrentFolder":{"Name":"Catalog Title"}})J");
            return mk(R"J({"PresentationDetailsList":[]})J");
        }
        if (has("/Mediasite/Catalog/catalogs/my-name"))
            return mk(
                "<script>CatalogId: "
                "'33333333333333333333333333333333'</script>");

        return std::nullopt;
    };
    ExtractContext ctx = make_context(
        fetch, Value::object({}),
        [](const std::string& w) { a_warnings.push_back(w); });
    return ctx;
}

static std::vector<std::shared_ptr<InfoExtractor>> a_t_extractors() {
    std::vector<std::shared_ptr<InfoExtractor>> out;
    register_lsm_mailru_mediasite_extractors(out);
    return out;
}
static InfoExtractor* a_t_find(const std::string& url) {
    static auto extractors = a_t_extractors();
    for (auto& e : extractors)
        if (e->suitable(url)) return e.get();
    return nullptr;
}
static std::string a_t_dispatch(const std::string& url) {
    InfoExtractor* e = a_t_find(url);
    return e ? e->ie_key() : std::string();
}
static Value a_t_extract(const std::string& url,
                         ExtractContext& ctx) {
    InfoExtractor* e = a_t_find(url);
    if (!e) throw ExtractorError("no extractor for " + url);
    return e->real_extract(url, ctx);
}
static std::string a_t_error(
    const std::function<Value()>& fn) {
    try {
        (void)fn();
    } catch (const ExtractorError& e) {
        return e.what();
    }
    return std::string();
}

static void test_a_dispatch() {
    auto extractors = a_t_extractors();
    CHECK_EQ(extractors.size(), size_t(9));
    std::vector<std::string> keys;
    for (auto& e : extractors) keys.push_back(e->ie_key());
    CHECK(keys == std::vector<std::string>(
                      {"LSMLREmbed", "LSMLTVEmbed", "LSMReplay",
                       "MailRu", "MailRuMusic",
                       "MailRuMusicSearch", "MediasiteCatalog",
                       "Mediasite", "MediasiteNamedCatalog"}));

    // Upstream only_matching URLs.
    CHECK_EQ(a_t_dispatch("https://lr1.lsm.lv/lv/embed/"
                          "?id=183522&show=0"),
             std::string("LSMLREmbed"));
    CHECK_EQ(a_t_dispatch("https://pieci.lv/lv/embed/?id=168896"),
             std::string("LSMLREmbed"));
    CHECK_EQ(a_t_dispatch("https://lr1.lsm.lv/lv/pleijeris/"
                          "?embed=0&id=48205"),
             std::string("LSMLREmbed"));
    CHECK_EQ(a_t_dispatch("https://ltv.lsm.lv/embed?c=abc%3D%3D"),
             std::string("LSMLTVEmbed"));
    CHECK_EQ(a_t_dispatch("https://ltv.lsm.lv/embed?"
                          "enablesdkjs=1&c=abc"),
             std::string("LSMLTVEmbed"));
    CHECK_EQ(a_t_dispatch("https://replay.lsm.lv/ru/skaties/"
                          "statja/ltv/355067/slug"),
             std::string("LSMReplay"));
    CHECK_EQ(a_t_dispatch("https://replay.lsm.lv/lv/ieraksts/"
                          "ltv/311130/slug"),
             std::string("LSMReplay"));
    CHECK_EQ(a_t_dispatch("http://m.my.mail.ru/mail/3sktvtr/"
                          "video/_myvideo/138.html"),
             std::string("MailRu"));
    CHECK_EQ(a_t_dispatch("https://my.mail.ru/video/embed/"
                          "7949340477499637815"),
             std::string("MailRu"));
    CHECK_EQ(a_t_dispatch("http://my.mail.ru/+/video/meta/"
                          "7949340477499637815"),
             std::string("MailRu"));
    CHECK_EQ(a_t_dispatch("https://my.mail.ru//list/sinyutin10/"
                          "video/_myvideo/4.html"),
             std::string("MailRu"));
    CHECK_EQ(a_t_dispatch("https://my.mail.ru/mail/cloud-strife/"
                          "video/embed/Games/2009"),
             std::string("MailRu"));
    CHECK_EQ(a_t_dispatch("https://videoapi.my.mail.ru/videos/"
                          "embed/mail/cloud-strife/Games/2009.html"),
             std::string("MailRu"));
    CHECK_EQ(a_t_dispatch("https://my.mail.ru/music/songs/"
                          "slug-4e31f7125d0dfaef505d947642366893"),
             std::string("MailRuMusic"));
    CHECK_EQ(a_t_dispatch("https://my.mail.ru/music/search/"
                          "black%20shadow"),
             std::string("MailRuMusicSearch"));
    CHECK_EQ(a_t_dispatch("https://media.example.com/Mediasite/"
                          "Play/aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"),
             std::string("Mediasite"));
    CHECK_EQ(a_t_dispatch("https://media.example.com/mediasite/"
                          "Play/2db6c271-681e-4f19-9af3-"
                          "c60d1f82869b1d"),
             std::string("Mediasite"));
    CHECK_EQ(a_t_dispatch("https://media.example.com/Mediasite/"
                          "Showcase/live/Presentation/"
                          "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb"),
             std::string("Mediasite"));
    CHECK_EQ(a_t_dispatch("http://events.example.com/Mediasite/"
                          "Catalog/Full/"
                          "eeeeeeeeeeeeeeeeeeeeeeeeeeeeeeee"),
             std::string("MediasiteCatalog"));
    CHECK_EQ(a_t_dispatch("https://media.example.com/Mediasite/"
                          "Catalog/Full/"
                          "ffffffffffffffffffffffffffffffff/"
                          "11111111111111111111111111111111/"
                          "22222222222222222222222222222222"),
             std::string("MediasiteCatalog"));
    CHECK_EQ(a_t_dispatch("https://media.example.com/Mediasite/"
                          "Catalog/catalogs/my-name"),
             std::string("MediasiteNamedCatalog"));

    // Load-bearing overlaps: MailRu registered first wins.
    CHECK_EQ(a_t_dispatch("https://my.mail.ru/music/search/"
                          "foo/123"),
             std::string("MailRu"));
    CHECK_EQ(a_t_dispatch("https://my.mail.ru/music/songs/"
                          "foo-abc123/456"),
             std::string("MailRu"));
    CHECK_EQ(a_t_dispatch("https://my.mail.ru/Mediasite/Play/"
                          "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa/123"),
             std::string("MailRu"));

    // Non-matching.
    CHECK_EQ(a_t_dispatch("https://example.com/video/123"),
             std::string());
    CHECK_EQ(a_t_dispatch("https://lr1.lsm.lv/lv/embed/?id="),
             std::string());
    CHECK_EQ(a_t_dispatch("https://my.mail.ru/music/songs/slug"),
             std::string());
    CHECK_EQ(a_t_dispatch("https://media.example.com/Mediasite/"
                          "Play/short"),
             std::string());
}

static void test_a_lsm_lr() {
    auto ctx = a_t_ctx();
    Value entry = a_t_extract(
        "https://latvijasradio.lsm.lv/lv/embed/?theme=black&id=183522",
        ctx);
    CHECK_EQ(a_t_str(entry, "id"), std::string("a342781"));
    CHECK_EQ(a_t_str(entry, "title"),
             std::string("Episode title"));
    CHECK_EQ(a_t_num(entry, "duration"), 1823.0);
    CHECK_EQ(a_t_str(entry, "thumbnail"),
             std::string("https://latvijasradio.lsm.lv/"
                         "poster.jpg"));
    // mp3 + 2 m3u8 variants; the non-URL source is dropped.
    CHECK_EQ(a_t_arr(entry, "formats"), size_t(3));
    CHECK_EQ(a_t_str(a_t_at(entry, "formats", 0), "url"),
             std::string("https://cdn.example.com/a.mp3"));
    CHECK(a_t_seen_any("id=183522|vid=183522"));

    // show=0 falls through to id; audio+video playlist with
    // the '- Video Version' title fallback.
    auto ctx2 = a_t_ctx();
    Value playlist = a_t_extract(
        "https://lr1.lsm.lv/lv/embed/?id=166557&show=0", ctx2);
    CHECK_EQ(a_t_str(playlist, "_type"),
             std::string("playlist"));
    CHECK_EQ(a_t_str(playlist, "id"), std::string("166557"));
    CHECK_EQ(a_t_arr(playlist, "entries"), size_t(2));
    CHECK_EQ(a_t_str(a_t_at(playlist, "entries", 1), "title"),
             std::string("Show - Video Version"));
    CHECK_EQ(a_t_str(a_t_at(playlist, "entries", 1), "id"),
             std::string("v303104"));

    // show wins over blank id; broken player JSON is
    // non-fatal (thumbnail dropped); missing m3u8 is
    // fatal=False (no formats).
    auto ctx3 = a_t_ctx();
    Value play = a_t_extract(
        "https://radioteatris.lsm.lv/lv/embed/?id=&show=1270",
        ctx3);
    CHECK_EQ(a_t_str(play, "id"), std::string("a297397"));
    CHECK(!a_t_has(play, "thumbnail"));
    CHECK_EQ(a_t_arr(play, "formats"), size_t(0));
    CHECK(a_t_seen_any("show=1270|vid=1270"));

    // No media items: empty playlist, not a single entry.
    auto ctx4 = a_t_ctx();
    Value empty = a_t_extract(
        "https://pieci.lv/lv/embed/?id=168896&show=0", ctx4);
    CHECK_EQ(a_t_str(empty, "_type"), std::string("playlist"));
    CHECK_EQ(a_t_str(empty, "id"), std::string("168896"));
    CHECK_EQ(a_t_arr(empty, "entries"), size_t(0));
}

static void test_a_lsm_ltv() {
    auto ctx = a_t_ctx();
    Value back = a_t_extract(
        "https://ltv.lsm.lv/embed?c=backscreen1", ctx);
    CHECK_EQ(a_t_str(back, "_type"), std::string("url"));
    CHECK_EQ(a_t_str(back, "url"),
             std::string("https://cdn.example.com/embed/1"));
    CHECK_EQ(a_t_str(back, "ie_key"), std::string("CloudyCDN"));
    CHECK_EQ(a_t_str(back, "id"), std::string("backscreen1"));
    CHECK_EQ(a_t_str(back, "title"), std::string("Show"));
    CHECK_EQ(a_t_num(back, "duration"), 1442.0);
    CHECK_EQ(a_t_str(back, "thumbnail"),
             std::string("https://img.example.com/p.jpg"));

    auto ctx2 = a_t_ctx();
    Value telia = a_t_extract("https://ltv.lsm.lv/embed?c=telia1",
                              ctx2);
    CHECK_EQ(a_t_str(telia, "ie_key"), std::string("CloudyCDN"));
    CHECK(!a_t_has(telia, "title"));
    CHECK(!a_t_has(telia, "thumbnail"));

    auto ctx3 = a_t_ctx();
    Value yt = a_t_extract("https://ltv.lsm.lv/embed?c=youtube1",
                           ctx3);
    CHECK_EQ(a_t_str(yt, "url"), std::string("wUnFArIPDSY"));
    CHECK_EQ(a_t_str(yt, "ie_key"), std::string("Youtube"));
    CHECK_EQ(a_t_num(yt, "duration"), 5269.0);

    auto ctx4 = a_t_ctx();
    CHECK_EQ(a_t_error([&] {
                 return a_t_extract(
                     "https://ltv.lsm.lv/embed?c=vimeo1", ctx4);
             }),
             std::string("Unsupported embed type 'vimeo'"));
    auto ctx5 = a_t_ctx();
    CHECK_EQ(a_t_error([&] {
                 return a_t_extract(
                     "https://ltv.lsm.lv/embed?c=noembed1", ctx5);
             }),
             std::string("Unable to extract embed url"));
}

static void test_a_lsm_replay() {
    auto ctx = a_t_ctx();
    Value audio = a_t_extract(
        "https://replay.lsm.lv/lv/klausies/ieraksts/lr/183522/"
        "slug",
        ctx);
    CHECK_EQ(a_t_str(audio, "id"), std::string("183522"));
    CHECK_EQ(a_t_str(audio, "title"),
             std::string("Radio episode"));
    // lead '' is present, so it wins over body (get_all=False).
    CHECK(a_t_has(audio, "description"));
    CHECK_EQ(a_t_str(audio, "description"), std::string());
    CHECK_EQ(a_t_num(audio, "duration"), 1823.0);
    CHECK_EQ(a_t_num(audio, "timestamp"), 1700524800.0);
    CHECK_EQ(a_t_str(audio, "thumbnail"),
             std::string("https://img.example.com/large.jpg"));
    CHECK_EQ(a_t_arr(audio, "formats"), size_t(2));

    auto ctx2 = a_t_ctx();
    Value embed = a_t_extract(
        "https://replay.lsm.lv/lv/skaties/ieraksts/ltv/311130/"
        "slug",
        ctx2);
    CHECK_EQ(a_t_str(embed, "_type"),
             std::string("url_transparent"));
    CHECK_EQ(a_t_str(embed, "url"),
             std::string("https://ltv.lsm.lv/embed?c=xyz"));
    CHECK_EQ(a_t_str(embed, "description"),
             std::string("Only body"));
    CHECK(!a_t_has(embed, "timestamp"));
    // Relative thumbnail is not a URL: url_or_none drops it.
    CHECK(!a_t_has(embed, "thumbnail"));

    auto ctx3 = a_t_ctx();
    CHECK_EQ(a_t_error([&] {
                 return a_t_extract(
                     "https://replay.lsm.lv/ru/skaties/statja/ltv/"
                     "355067/slug",
                     ctx3);
             }),
             std::string("Unsupported playback type \"dash\""));
}

static void test_a_mailru() {
    // Direct meta id.
    auto ctx = a_t_ctx();
    Value direct = a_t_extract(
        "https://my.mail.ru/video/embed/7949340477499637815",
        ctx);
    CHECK_EQ(a_t_str(direct, "id"),
             std::string("46301138_76"));
    CHECK_EQ(a_t_str(direct, "title"), std::string("Movie"));
    CHECK_EQ(a_t_num(direct, "duration"), 184.0);
    CHECK_EQ(a_t_num(direct, "timestamp"), 1393235077.0);
    CHECK_EQ(a_t_num(direct, "view_count"), 1234.0);
    CHECK_EQ(a_t_str(direct, "uploader"),
             std::string("sonypicturesrus"));
    CHECK_EQ(a_t_str(direct, "uploader_id"),
             std::string("sonypicturesrus@mail.ru"));
    CHECK_EQ(a_t_arr(direct, "formats"), size_t(2));
    CHECK_EQ(a_t_str(a_t_at(direct, "formats", 0), "format_id"),
             std::string("720p"));
    CHECK_EQ(a_t_num(a_t_at(direct, "formats", 0), "height"),
             720.0);
    CHECK(!a_t_has(a_t_at(direct, "formats", 1), "height"));
    CHECK(a_t_seen_any(
        "https://my.mail.ru/+/video/meta/7949340477499637815"));

    // Page config with host-relative metaUrl; no acc/item, so
    // id falls back to the URL-derived video_id.
    auto ctx2 = a_t_ctx();
    Value relative = a_t_extract(
        "http://my.mail.ru/video/top#video=/mail/sonypicturesrus/"
        "75/76",
        ctx2);
    CHECK_EQ(a_t_str(relative, "id"),
             std::string("mail/sonypicturesrus/75/76"));
    CHECK_EQ(a_t_str(relative, "title"),
             std::string("Relative Meta"));
    CHECK(a_t_seen_any("https://my.mail.ru/+/video/meta/111"));

    // No page config: documented fallback API (upstream
    // crashes on meta_url=None here; see header).
    auto ctx3 = a_t_ctx();
    Value fallback = a_t_extract(
        "http://my.mail.ru/corp/hitech/video/"
        "news_hi-tech_mail_ru/1263.html",
        ctx3);
    CHECK_EQ(a_t_str(fallback, "title"),
             std::string("Fallback Title"));
    CHECK_EQ(a_t_str(fallback, "id"),
             std::string("corp/hitech/news_hi-tech_mail_ru/1263"));
    CHECK(a_t_seen_any(
        "http://api.video.mail.ru/videos/corp/hitech/"
        "news_hi-tech_mail_ru/1263.json?new=1"));

    // Meta fetch failure is non-fatal when a video_id exists.
    auto ctx4 = a_t_ctx();
    Value meta_fail = a_t_extract(
        "https://my.mail.ru/failcase/video/clip/42.html", ctx4);
    CHECK_EQ(a_t_str(meta_fail, "title"),
             std::string("Fallback Title"));
    CHECK(a_t_seen_any("api.video.mail.ru"));

    // Second config regex; '.mp4' only stripped at the end.
    auto ctx5 = a_t_ctx();
    Value second = a_t_extract(
        "https://my.mail.ru/secondregex/video/clip/43.html",
        ctx5);
    CHECK_EQ(a_t_str(second, "title"),
             std::string("Second Regex.mp4.backup"));

    // Nested video.metaUrl.
    auto ctx6 = a_t_ctx();
    Value nested = a_t_extract(
        "https://my.mail.ru/nested/video/clip/44.html", ctx6);
    CHECK_EQ(a_t_str(nested, "title"),
             std::string("Nested Meta"));
}

static void test_a_mailru_music() {
    auto ctx = a_t_ctx();
    Value track = a_t_extract(
        "https://my.mail.ru/music/songs/slug-"
        "4e31f7125d0dfaef505d947642366893",
        ctx);
    CHECK_EQ(a_t_str(track, "extractor_key"),
             std::string("MailRuMusic"));
    CHECK_EQ(a_t_str(track, "id"),
             std::string("4e31f7125d0dfaef505d947642366893"));
    // og:title overwrites the composed track title.
    CHECK_EQ(a_t_str(track, "title"),
             std::string("Artist - Track"));
    CHECK_EQ(a_t_str(track, "track"), std::string("Track"));
    CHECK_EQ(a_t_str(track, "artist"), std::string("Artist"));
    CHECK_EQ(a_t_str(track, "album"),
             std::string("Album Name"));
    CHECK_EQ(a_t_str(track, "uploader"), std::string("Igor"));
    CHECK_EQ(a_t_str(track, "uploader_id"),
             std::string("1459196328"));
    CHECK_EQ(a_t_num(track, "duration"), 280.0);
    CHECK_EQ(a_t_num(track, "view_count"), 99.0);
    CHECK_EQ(a_t_num(track, "abr"), 320.0);
    CHECK_EQ(a_t_str(track, "vcodec"), std::string("none"));
    CHECK_EQ(a_t_str(track, "url"),
             std::string("https://cdn.example.com/track.mp3"));
    CHECK(a_t_seen_any("q:func_name=music.search"));
    CHECK(a_t_seen_any("q:arg_query=Artist - Track"));
    CHECK(a_t_seen_any("\"limit\": 100"));
    CHECK(a_t_seen_any("h:X-Requested-With=XMLHttpRequest"));
    CHECK(a_t_seen_any("h:Referer=https://my.mail.ru/music/"));

    auto ctx2 = a_t_ctx();
    CHECK_EQ(a_t_error([&] {
                 return a_t_extract(
                     "https://my.mail.ru/music/songs/slug-"
                     "aaaa1111",
                     ctx2);
             }),
             std::string("Unable to extract track"));

    // Search pagination: total=100 still fetches offsets
    // 0/100/200 (offset > total quirk); invalid track skipped;
    // title falls back to File id; duration from Duration /
    // DurationStr.
    auto ctx3 = a_t_ctx();
    Value search = a_t_extract(
        "https://my.mail.ru/music/search/black%20shadow", ctx3);
    CHECK_EQ(a_t_str(search, "_type"), std::string("playlist"));
    CHECK_EQ(a_t_str(search, "id"),
             std::string("black shadow"));
    CHECK_EQ(a_t_arr(search, "entries"), size_t(3));
    const Value& e0 = a_t_at(search, "entries", 0);
    CHECK_EQ(a_t_str(e0, "title"),
             std::string("Black - Shadow"));
    CHECK_EQ(a_t_num(e0, "duration"), 280.0);
    CHECK_EQ(a_t_num(e0, "view_count"), 42.0);
    CHECK_EQ(a_t_num(e0, "abr"), 192.0);
    CHECK_EQ(a_t_str(e0, "thumbnail"),
             std::string("https://img.example.com/filed.jpg"));
    CHECK_EQ(a_t_str(e0, "uploader"), std::string("Owner"));
    const Value& e1 = a_t_at(search, "entries", 1);
    CHECK_EQ(a_t_str(e1, "title"), std::string("song2"));
    CHECK(!a_t_has(e1, "track"));
    const Value& e2 = a_t_at(search, "entries", 2);
    CHECK_EQ(a_t_str(e2, "title"),
             std::string("Singer - Third"));
    CHECK_EQ(a_t_num(e2, "duration"), 62.0);
    CHECK_EQ(a_t_seen_count("q:arg_offset=0"), 1);
    CHECK_EQ(a_t_seen_count("q:arg_offset=100"), 1);
    CHECK_EQ(a_t_seen_count("q:arg_offset=200"), 1);
    CHECK_EQ(a_t_seen_count("cgi-bin/my/ajax"), 3);

    auto ctx4 = a_t_ctx();
    Value empty = a_t_extract(
        "https://my.mail.ru/music/search/emptyquery", ctx4);
    CHECK_EQ(a_t_arr(empty, "entries"), size_t(0));
    CHECK_EQ(a_t_seen_count("cgi-bin/my/ajax"), 1);

    // Pagination cap: endless pages truncate with a warning.
    auto ctx5 = a_t_ctx();
    Value endless = a_t_extract(
        "https://my.mail.ru/music/search/endless", ctx5);
    CHECK_EQ(a_t_arr(endless, "entries"), size_t(1000));
    CHECK_EQ(a_t_seen_count("cgi-bin/my/ajax"), 1000);
    CHECK_EQ(a_warnings.size(), size_t(1));
}

static void test_a_mediasite() {
    auto ctx = a_t_ctx();
    Value info = a_t_extract(
        "https://media.example.com/Mediasite/Play/"
        "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa?catalog=abc",
        ctx);
    CHECK_EQ(a_t_str(info, "id"),
             std::string("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"));
    CHECK_EQ(a_t_str(info, "title"), std::string("Lecture"));
    CHECK_EQ(a_t_str(info, "description"),
             std::string("About"));
    CHECK_NEAR(a_t_num(info, "duration"), 7713.088, 1e-9);
    CHECK_EQ(a_t_num(info, "timestamp"), 1413309600.0);
    // ServicePath resolved against the redirect URL; query
    // string forwarded in the POST body.
    CHECK(a_t_seen_any("https://redirect.example.com/custom/"
                       "service/GetPlayerOptions"));
    CHECK(a_t_seen_any("\"QueryString\":\"?catalog=abc\""));
    CHECK(a_t_seen_any("\"UrlReferrer\":\"\""));
    CHECK(a_t_seen_any(
        "h:Content-type=application/json; charset=utf-8"));

    // Formats: plain mp4, 2 m3u8 variants (Dash/SS fetches
    // fail non-fatally), slides, unknown-type wmv. The
    // StreamType:null stream is skipped.
    CHECK_EQ(a_t_arr(info, "formats"), size_t(5));
    const Value& f0 = a_t_at(info, "formats", 0);
    CHECK_EQ(a_t_str(f0, "format_id"),
             std::string("video1-0.0"));
    CHECK_EQ(a_t_str(f0, "ext"), std::string("mp4"));
    CHECK(!a_t_has(f0, "quality"));
    const Value& slides = a_t_at(info, "formats", 3);
    CHECK_EQ(a_t_str(slides, "format_id"),
             std::string("slide-1.slides"));
    CHECK_EQ(a_t_str(slides, "ext"), std::string("mhtml"));
    CHECK_EQ(a_t_str(slides, "protocol"),
             std::string("mhtml"));
    CHECK_EQ(a_t_str(slides, "format_note"),
             std::string("Slides"));
    CHECK_EQ(a_t_num(slides, "quality"), -10.0);
    CHECK_EQ(a_t_arr(slides, "fragments"), size_t(4));
    CHECK_EQ(a_t_str(a_t_at(slides, "fragments", 0), "path"),
             std::string("default.jpg"));
    CHECK_EQ(a_t_num(a_t_at(slides, "fragments", 0),
                     "duration"),
             5.0);
    CHECK_EQ(a_t_str(a_t_at(slides, "fragments", 1), "path"),
             std::string("slide_0001.jpg"));
    CHECK_EQ(a_t_num(a_t_at(slides, "fragments", 1),
                     "duration"),
             60.0);
    CHECK_EQ(a_t_str(a_t_at(slides, "fragments", 3), "path"),
             std::string("slide_0003.jpg"));
    CHECK_NEAR(a_t_num(a_t_at(slides, "fragments", 3),
                       "duration"),
               7588.088, 1e-9);
    const Value& wmv = a_t_at(info, "formats", 4);
    CHECK_EQ(a_t_str(wmv, "format_id"), std::string("type9-3.0"));
    CHECK_EQ(a_t_str(wmv, "ext"), std::string("wmv"));
    CHECK_EQ(a_t_num(wmv, "quality"), -10.0);

    CHECK_EQ(a_t_arr(info, "thumbnails"), size_t(2));
    const Value& t0 = a_t_at(info, "thumbnails", 0);
    CHECK_EQ(a_t_str(t0, "id"), std::string("video1-0"));
    CHECK_EQ(a_t_str(t0, "url"),
             std::string("https://redirect.example.com/"
                         "thumb0.jpg"));
    CHECK_EQ(a_t_num(t0, "preference"), 0.0);
    const Value& t1 = a_t_at(info, "thumbnails", 1);
    CHECK_EQ(a_t_str(t1, "id"), std::string("slide-1"));
    CHECK_EQ(a_t_str(t1, "url"),
             std::string("https://redirect.example.com/"
                         "Mediasite/Play/thumb2.jpg"));
    CHECK_EQ(a_t_num(t1, "preference"), -1.0);
    CHECK(a_warnings.empty());

    // Smuggled UrlReferrer is forwarded (embed-url half).
    auto ctx2 = a_t_ctx();
    InfoExtractor* mediasite = a_t_find(
        "https://media.example.com/Mediasite/Play/"
        "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa");
    Value smuggled = mediasite->real_extract(
        smuggle_url("https://media.example.com/Mediasite/Play/"
                    "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa",
                    Value::object(
                        {{"UrlReferrer",
                          Value("https://referrer.example.com/"
                                "page")}})),
        ctx2);
    CHECK_EQ(a_t_str(smuggled, "title"),
             std::string("Lecture"));
    CHECK(a_t_seen_any(
        "\"UrlReferrer\":\"https://referrer.example.com/page\""));

    // Unusual slide template warns; DefaultStreamImage
    // fallback; {0} template; last slide runs to Duration.
    auto ctx3 = a_t_ctx();
    Value slides_only = a_t_extract(
        "https://media.example.com/Mediasite/Showcase/live/"
        "Presentation/bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb",
        ctx3);
    CHECK_EQ(a_t_arr(slides_only, "formats"), size_t(1));
    const Value& sf = a_t_at(slides_only, "formats", 0);
    CHECK_EQ(a_t_arr(sf, "fragments"), size_t(3));
    CHECK_EQ(a_t_str(a_t_at(sf, "fragments", 0), "path"),
             std::string("stream-default.jpg"));
    CHECK_EQ(a_t_num(a_t_at(sf, "fragments", 0), "duration"),
             2.0);
    CHECK_EQ(a_t_str(a_t_at(sf, "fragments", 1), "path"),
             std::string("s-1.jpg"));
    CHECK_EQ(a_t_str(a_t_at(sf, "fragments", 2), "path"),
             std::string("s-10.jpg"));
    CHECK_EQ(a_t_num(a_t_at(sf, "fragments", 2), "duration"),
             2.0);
    CHECK_EQ(a_warnings.size(), size_t(1));
    CHECK(a_t_contains(a_warnings[0],
                       "Unusual slide file name template"));

    // Null Presentation: intended expected error (upstream
    // crashes before the check; see header).
    auto ctx4 = a_t_ctx();
    std::string err;
    bool expected = false;
    try {
        (void)a_t_extract(
            "https://media.example.com/Mediasite/Play/"
            "cccccccccccccccccccccccccccccccc",
            ctx4);
    } catch (const ExtractorError& e) {
        err = e.what();
        expected = e.expected;
    }
    CHECK_EQ(err, std::string("Mediasite says: gone"));
    CHECK(expected);
    // Default service path when the page has no ServicePath.
    CHECK(a_t_seen_any("/Mediasite/PlayerService/"
                       "PlayerService.svc/json/GetPlayerOptions"));

    auto ctx5 = a_t_ctx();
    Value empty = a_t_extract(
        "https://media.example.com/Mediasite/Play/"
        "dddddddddddddddddddddddddddddddd",
        ctx5);
    CHECK_EQ(a_t_str(empty, "title"),
             std::string("Empty Streams"));
    CHECK_EQ(a_t_arr(empty, "formats"), size_t(0));
    CHECK_EQ(a_t_arr(empty, "thumbnails"), size_t(0));
    CHECK(!a_t_has(empty, "description"));
    CHECK(!a_t_has(empty, "duration"));
}

static void test_a_mediasite_catalog() {
    auto ctx = a_t_ctx();
    Value catalog = a_t_extract(
        "https://media.example.com/Mediasite/Catalog/Full/"
        "eeeeeeeeeeeeeeeeeeeeeeeeeeeeeeee",
        ctx);
    CHECK_EQ(a_t_str(catalog, "_type"),
             std::string("playlist"));
    CHECK_EQ(a_t_str(catalog, "id"),
             std::string("eeeeeeeeeeeeeeeeeeeeeeeeeeeeeeee"));
    CHECK_EQ(a_t_str(catalog, "title"),
             std::string("Catalog Title"));
    // Non-dict / empty-Id / missing-Id entries are skipped;
    // numeric Id is stringified.
    CHECK_EQ(a_t_arr(catalog, "entries"), size_t(2));
    const Value& e0 = a_t_at(catalog, "entries", 0);
    CHECK_EQ(a_t_str(e0, "_type"), std::string("url"));
    CHECK_EQ(a_t_str(e0, "url"),
             std::string("https://media.example.com/Mediasite/"
                         "Play/"
                         "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"));
    CHECK_EQ(a_t_str(e0, "ie_key"), std::string("Mediasite"));
    CHECK_EQ(a_t_str(a_t_at(catalog, "entries", 1), "id"),
             std::string("12345"));
    // Page-issued anti-forgery token forwarded under the
    // page-declared header name (placeholder fixture value).
    CHECK(a_t_seen_any("h:X-Custom-Token=placeholder-token"));
    CHECK(a_t_seen_any("\"CatalogId\":"
                       "\"eeeeeeeeeeeeeeeeeeeeeeeeeeeeeeee\""));
    CHECK(a_t_seen_any("\"CurrentFolderId\":"
                       "\"eeeeeeeeeeeeeeeeeeeeeeeeeeeeeeee\""));
    CHECK(a_t_seen_any("\"RootDynamicFolderId\":null"));
    CHECK(a_t_seen_any("\"ItemsPerPage\":1000"));
    CHECK(a_t_seen_any("h:Referer=https://media.example.com/"
                       "Mediasite/Catalog/Full/"));

    // Folder ids from the URL; no token on the page.
    auto ctx2 = a_t_ctx();
    Value folder = a_t_extract(
        "https://media.example.com/Mediasite/Catalog/Full/"
        "ffffffffffffffffffffffffffffffff/"
        "11111111111111111111111111111111/"
        "22222222222222222222222222222222",
        ctx2);
    CHECK_EQ(a_t_arr(folder, "entries"), size_t(0));
    CHECK(!a_t_has(folder, "title"));
    CHECK(a_t_seen_any("\"CurrentFolderId\":"
                       "\"11111111111111111111111111111111\""));
    CHECK(a_t_seen_any("\"RootDynamicFolderId\":"
                       "\"22222222222222222222222222222222\""));
    CHECK(!a_t_seen_any("AntiForgery"));

    // Named catalog redirects to the full catalog.
    auto ctx3 = a_t_ctx();
    Value named = a_t_extract(
        "https://media.example.com/Mediasite/Catalog/catalogs/"
        "my-name",
        ctx3);
    CHECK_EQ(a_t_str(named, "_type"), std::string("url"));
    CHECK_EQ(a_t_str(named, "url"),
             std::string("https://media.example.com/Mediasite/"
                         "Catalog/Full/"
                         "33333333333333333333333333333333"));
    CHECK_EQ(a_t_str(named, "ie_key"),
             std::string("MediasiteCatalog"));
    CHECK_EQ(a_t_str(named, "id"),
             std::string("33333333333333333333333333333333"));
}

static void run_a_lsm_mailru_mediasite_tests() {
    test_a_dispatch();
    test_a_lsm_lr();
    test_a_lsm_ltv();
    test_a_lsm_replay();
    test_a_mailru();
    test_a_mailru_music();
    test_a_mediasite();
    test_a_mediasite_catalog();
}


// DRAFT tests for batch3 part B (niconicochannelplus + panopto).
// Canned fixtures only; no real site is contacted. Fixtures and
// expected values mirror batch3_draft_b_oracle.py.
// Coordinator: paste into the batch3 test file, call
// run_batch3b_tests() from main(). Names are b_t_-prefixed.
// Standalone check:
//   g++ -std=c++17 -DBATCH3_B_STANDALONE_MAIN -I<tree>/src
//     -I<tree>/tests batch3_draft_b.cpp batch3_draft_b_test.cpp
//     -L<tree>/build -lytdlp_cpp -lcrypto -o /tmp/test_batch3_b
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "extractor_base.hpp"
#include "test_common.hpp"
#include "utils_errors.hpp"

namespace ytdlp {
void register_niconicochannelplus_panopto_extractors(
    std::vector<std::shared_ptr<InfoExtractor>>& out);
}  // namespace ytdlp

using namespace ytdlp;

static bool b_t_contains(const std::string& s, const std::string& sub) {
    return s.find(sub) != std::string::npos;
}
static bool b_t_has(const Value& v, const char* k) {
    return v.find(k) != nullptr;
}
static std::string b_t_str(const Value& v, const char* k) {
    const Value* p = v.find(k);
    return p && p->is_string() ? p->as_string() : std::string();
}
static double b_t_num(const Value& v, const char* k) {
    const Value* p = v.find(k);
    return p && p->is_number() ? p->as_number() : -1;
}
static size_t b_t_arr(const Value& v, const char* k) {
    const Value* p = v.find(k);
    return p && p->is_array() ? p->as_array().size() : 0;
}
static const Value& b_t_at(const Value& v, const char* k, size_t i) {
    return v.find(k)->as_array()[i];
}

// Request log + warnings (reset by b_t_ctx()).
struct BReq {
    std::string url;
    std::string video_id;
    std::string data;
    bool has_data = false;
    std::map<std::string, std::string> query;
    std::map<std::string, std::string> headers;
};
static std::vector<BReq> b_seen;
static std::vector<std::string> b_warnings;
static int b_t_seen_count(const std::string& sub) {
    int n = 0;
    for (const auto& r : b_seen)
        if (b_t_contains(r.url, sub)) ++n;
    return n;
}
static const BReq* b_t_seen_first(const std::string& sub) {
    for (const auto& r : b_seen)
        if (b_t_contains(r.url, sub)) return &r;
    return nullptr;
}
static int b_t_warning_count(const std::string& sub) {
    int n = 0;
    for (const auto& w : b_warnings)
        if (b_t_contains(w, sub)) ++n;
    return n;
}

static const char* kBNicoM3u8 =
    "#EXTM3U\n"
    "#EXT-X-STREAM-INF:BANDWIDTH=2000000,RESOLUTION=1280x720\n"
    "https://cdn.example.com/nico/720.m3u8\n"
    "#EXT-X-STREAM-INF:BANDWIDTH=800000,RESOLUTION=640x360\n"
    "https://cdn.example.com/nico/360.m3u8\n";
static const char* kBPanoptoM3u8 =
    "#EXTM3U\n"
    "#EXT-X-STREAM-INF:BANDWIDTH=1500000,RESOLUTION=1280x720\n"
    "https://cdn.example.com/pano/hls720.m3u8\n";

static ExtractContext b_t_ctx(
    const Value& params = Value::object({})) {
    b_seen.clear();
    b_warnings.clear();
    WebpageFetcher fetch = [](const FetchRequest& req)
        -> std::optional<FetchResult> {
        std::string u = req.url;
        BReq log;
        log.url = u;
        log.video_id = req.video_id.value_or("");
        log.has_data = req.data.has_value();
        log.data = req.data.value_or("");
        log.query = req.query;
        log.headers = req.headers;
        b_seen.push_back(log);
        auto mk = [&](const std::string& c) {
            return FetchResult{c, u};
        };
        auto has = [&](const char* sub) {
            return b_t_contains(u, sub);
        };
        std::string data = req.data.value_or("");
        auto data_has = [&](const char* sub) {
            return b_t_contains(data, sub);
        };

        // --- niconicochannelplus ---
        if (has("nfc-api.nicochannel.jp/fc/content_providers/channels"))
            return mk(
                R"J({"data":{"content_providers":[{"domain":"https://nicochannel.jp/other","id":1},{"domain":"https://nicochannel.jp/kaorin","id":74},{"domain":"https://nicochannel.jp/testman","id":99},{"id":100}]}})J");
        if (has("fanclub_sites/74/page_base_info"))
            return mk(
                R"J({"data":{"fanclub_site":{"fanclub_site_name":"Kaorin Channel"}}})J");
        if (has("fanclub_sites/99/page_base_info"))
            return std::nullopt;  // fatal=False upstream
        if (has("fanclub_sites/74/user_info"))
            return mk(
                R"J({"data":{"fanclub_site":{"content_provider":{"age_limit":18}}}})J");
        if (has("fanclub_sites/99/user_info"))
            return mk(R"J({"data":{"fanclub_site":{}}})J");
        if (has("/session_ids"))
            return mk(R"J({"data":{"session_id":"sess123"}})J");
        if (has("/comments_user_token"))
            return mk(R"J({"data":{"access_token":"tok-fixture"}})J");
        if (has("comm-api.sheeta.com/messages.history"))
            return mk(
                R"J([{"nickname":"owner","sender_id":"-1","id":7,"message":"hi","sent_at":"2022-01-05T09:31:16+09:00"},{"nickname":"fan","sender_id":42,"message":"yo","updated_at":"bogus","created_at":"2022-01-06T00:00:00Z"},{}])J");
        if (has("video_pages/smVOD1"))
            return mk(
                R"J({"data":{"video_page":{"type":"vod","live_finished_at":null,"live_scheduled_start_at":null,"title":"VOD Title","thumbnail_url":"https://img.example.com/thumb.jpg","description":"A description","released_at":"2022-01-05T09:31:16+09:00","active_video_filename":{"length":4097},"video_aggregate_info":{"number_of_comments":12,"total_views":345},"video_tags":[{"tag":"alpha"},{"tag":1},{"other":"x"},{"tag":"beta"}],"video_stream":{"authenticated_url":"https://cdn.example.com/nico/master.m3u8?session={session_id}"},"video_comment_setting":{"comment_group_id":"grp1"}}}})J");
        if (has("video_pages/smLIVE1"))
            return mk(
                R"J({"data":{"video_page":{"type":"live","live_started_at":"2022-01-01T00:00:00Z","live_finished_at":"2022-01-01T01:00:00Z","title":"Live Archive","video":{"allow_dvr_flg":true,"convert_to_vod_flg":true},"video_stream":{"authenticated_url":"https://cdn.example.com/nico/master.m3u8?session={session_id}"}}}})J");
        if (has("video_pages/smUP1"))
            return mk(
                R"J({"data":{"video_page":{"type":"live","live_scheduled_start_at":"2027-01-01T00:00:00+09:00","title":"Upcoming"}}})J");
        if (has("video_pages/smEND1"))
            return mk(
                R"J({"data":{"video_page":{"type":"live","live_started_at":"2022-01-01T00:00:00Z","live_finished_at":"2022-01-01T01:00:00Z","video":{"allow_dvr_flg":true,"convert_to_vod_flg":false}}}})J");
        if (has("video_pages/smUNK1"))
            return mk(
                R"J({"data":{"video_page":{"type":"movie"}}})J");
        if (has("cdn.example.com/nico/master.m3u8")) {
            if (!has("session=sess123")) return std::nullopt;
            return mk(kBNicoM3u8);
        }
        if (has("fanclub_sites/74/video_pages")) {
            auto page_it = req.query.find("page");
            std::string page =
                page_it == req.query.end() ? "" : page_it->second;
            if (page == "1") {
                std::string items;
                for (int i = 1; i <= 12; ++i) {
                    if (i > 1) items += ",";
                    items += "{\"content_code\":\"smP" +
                             std::to_string(i) + "\"}";
                }
                // One entry without content_code is dropped by
                // traverse, so this page yields 12 of 13.
                items += ",{\"other\":true}";
                return mk("{\"data\":{\"video_pages\":{\"list\":[" +
                          items + "]}}}");
            }
            if (page == "2")
                return mk(
                    R"J({"data":{"video_pages":{"list":[{"content_code":"smP13"},{"content_code":"smP14"}]}}})J");
            return std::nullopt;
        }
        if (has("fanclub_sites/99/live_pages"))
            return mk(
                R"J({"data":{"video_pages":{"list":[{"content_code":"smL1"},{"content_code":"smL2"}]}}})J");

        // --- panopto ---
        if (has("/Pages/Viewer/DeliveryInfo.aspx")) {
            auto cap_it = req.query.find("getCaptions");
            if (cap_it != req.query.end()) {
                std::string lang = req.query.at("language");
                if (lang == "0")
                    return mk(
                        R"J([{"Time":0,"Duration":1.5,"Caption":"Hello"},{"Time":1.5,"Caption":"World"}])J");
                if (lang == "99")
                    return mk(
                        R"J([{"Time":0,"Duration":2,"Caption":"Default line"}])J");
                if (lang == "1")
                    return mk(
                        R"J({"ErrorCode":5,"ErrorMessage":"capfail"})J");
                return mk("[]");
            }
            std::string delivery_id = req.query.at("deliveryId");
            if (b_t_contains(delivery_id, "0002"))
                return mk(R"J({"ErrorCode":2})J");
            if (b_t_contains(delivery_id, "0005"))
                return mk(
                    R"J({"ErrorCode":5,"ErrorMessage":"boom"})J");
            return mk(
                R"J({"InvocationId":"inv1","Delivery":{"SessionName":"Panopto for Business","Contributors":[{"DisplayName":"Alice"},{"DisplayName":""},{},{"DisplayName":"Bob"}],"SessionStartTime":13099184200,"Duration":88.171,"AverageRating":4,"OwnerDisplayName":"Panopto Support","OwnerId":"owner1","SessionAbstract":"Abstract","Tags":[{"Content":"Viewer"},{},{"Content":"Enterprise"}],"SessionGroupPublicID":"group1","SessionGroupLongName":"","SessionGroupShortName":"Product","AvailableLanguages":[0,99,1],"Timestamps":[{"Caption":"Intro","Time":0,"Duration":10,"EventTargetType":"PowerPoint","ObjectIdentifier":"slide1","ObjectSequenceNumber":1,"ObjectPublicIdentifier":"pid1","SessionID":"sess1","AbsoluteTime":123},{"Caption":"","Time":10,"Duration":5},{"Caption":"Next","Time":10.9,"Duration":5.5},{"Caption":"NoTime"}],"PodcastStreams":[{"StreamHttpUrl":"https://cdn.example.com/pano/podcast.mp4","StreamUrl":"https://cdn.example.com/pano/podcast.mp4","ViewerMediaFileTypeName":"mp4","Tag":"PODTAG"}],"Streams":[{"StreamHttpUrl":"https://cdn.example.com/pano/master.m3u8","StreamUrl":"https://cdn.example.com/pano/master.m3u8","ViewerMediaFileTypeName":"hls","Tag":"HLS","PublicID":"stream1"},{"StreamUrl":"https://cdn.example.com/pano/audio.mp4","ViewerMediaFileTypeName":"mp4","Tag":"AUDIO"},{"ViewerMediaFileTypeName":"mp4","Tag":"NOURL"}]}})J");
        }
        if (has("cdn.example.com/pano/master.m3u8"))
            return mk(kBPanoptoM3u8);
        if (has("/Services/Analytics.svc/AddStreamRequests"))
            return mk("ok");
        if (has("/Api/Playlists/"))
            return mk(
                R"J({"Name":"Featured Video Tutorials","Description":"","SessionListId":"list1"})J");
        if (has("/Api/SessionLists/list1"))
            return mk(
                R"J({"Items":[{"TypeName":"Session","Id":"sess-a","ViewerUri":"https://demo.hosted.panopto.com/Panopto/Pages/Viewer.aspx?id=sess-a","Name":"First","Description":"Desc A","Duration":60.5,"Parent":{"Name":"Folder A","Id":"folder-a"}},{"TypeName":"Folder","Id":"skip1"},{"TypeName":"Playlist","Id":"skip2"},{"TypeName":"Session","Id":"sess-b","ViewerUri":"https://demo.hosted.panopto.com/Panopto/Pages/Viewer.aspx?id=sess-b","Name":"Second"}]})J");
        if (has("/Services/Data.svc/GetFolderInfo"))
            return mk(R"J({"d":{"Name":"Showcase Videos"}})J");
        if (has("/Services/Data.svc/GetSessions")) {
            if (data_has("isSharedWithMe"))
                return std::nullopt;  // fatal=False upstream
            if (data_has("isSubscriptionsPage"))
                // Top-level Results: get_first searches one level
                // down, so this yields no entries (upstream quirk).
                return mk(
                    R"J({"Results":[{"DeliveryID":"hidden1","SessionName":"Hidden"}]})J");
            return mk(
                R"J({"d":{"Results":[{"DeliveryID":"vid1","SessionName":"One","ViewerUrl":"https://demo.hosted.panopto.com/Panopto/Pages/Viewer.aspx?id=vid1","Duration":30,"FolderName":"Showcase Videos","FolderID":"folder1"},{"DeliveryID":"vid2","SessionName":"Two","EmbedUrl":"https://demo.hosted.panopto.com/Panopto/Pages/Embed.aspx?id=vid2"}],"Subfolders":[{"ID":"sub1","Name":"Sub Folder"}]}})J");
        }
        return std::nullopt;
    };
    ExtractContext ctx = make_context(
        fetch, params,
        [](const std::string& w) { b_warnings.push_back(w); });
    return ctx;
}

static std::vector<std::shared_ptr<InfoExtractor>> b_t_extractors() {
    std::vector<std::shared_ptr<InfoExtractor>> out;
    register_niconicochannelplus_panopto_extractors(out);
    return out;
}
static InfoExtractor* b_t_find(const std::string& url) {
    static auto extractors = b_t_extractors();
    for (auto& ie : extractors)
        if (ie->suitable(url)) return ie.get();
    return nullptr;
}
static Value b_t_extract(const std::string& url, ExtractContext& ctx) {
    InfoExtractor* ie = b_t_find(url);
    if (!ie) throw UnsupportedError(url);
    return ie->real_extract(url, ctx);
}
static std::string b_t_error(const std::function<void()>& fn) {
    try {
        fn();
    } catch (const std::exception& e) {
        return e.what();
    }
    return "";
}

static const char* kBPanoptoId =
    "26b3ae9e-4a48-4dcc-96ba-0befba08a0fb";
static const char* kBPanoptoPid =
    "f3b39fcf-882f-4849-93d6-a9f401236d36";

static void test_b_dispatch() {
    auto extractors = b_t_extractors();
    CHECK_EQ(extractors.size(), size_t(6));
    std::vector<std::string> keys;
    for (auto& ie : extractors) keys.push_back(ie->ie_key());
    CHECK(keys == std::vector<std::string>({
                      "NiconicoChannelPlusChannelLives",
                      "NiconicoChannelPlusChannelVideos",
                      "NiconicoChannelPlus",
                      "PanoptoPlaylist",
                      "Panopto",
                      "PanoptoList",
                  }));
    auto key_of = [](const std::string& url) {
        InfoExtractor* ie = b_t_find(url);
        return ie ? ie->ie_key() : std::string();
    };
    CHECK_EQ(key_of("https://nicochannel.jp/kaorin/video/smABC123"),
             std::string("NiconicoChannelPlus"));
    CHECK_EQ(key_of("https://nicochannel.jp/Kaorin/live/smABC123"),
             std::string("NiconicoChannelPlus"));
    CHECK_EQ(key_of("https://nicochannel.jp/testman/videos?tag=x"),
             std::string("NiconicoChannelPlusChannelVideos"));
    CHECK_EQ(key_of("https://nicochannel.jp/testman/lives"),
             std::string("NiconicoChannelPlusChannelLives"));
    CHECK_EQ(key_of("https://nicochannel.jp/TestMan/videos"),
             std::string());
    CHECK_EQ(key_of(std::string("https://demo.hosted.panopto.com"
                                "/Panopto/Pages/Viewer.aspx?id=") +
                    kBPanoptoId),
             std::string("Panopto"));
    CHECK_EQ(key_of(std::string("https://ucc.cloud.panopto.eu"
                                "/Panopto/Pages/Embed.aspx?id=") +
                    kBPanoptoId),
             std::string("Panopto"));
    // pid+id: PanoptoPlaylist wins (suitable() emulation).
    CHECK_EQ(key_of(std::string("https://howtovideos.hosted."
                                "panopto.com/Panopto/Pages/Viewer"
                                ".aspx?pid=") +
                    kBPanoptoPid + "&id=" + kBPanoptoId),
             std::string("PanoptoPlaylist"));
    CHECK_EQ(key_of(std::string("https://howtovideos.hosted."
                                "panopto.com/Panopto/Pages/Viewer"
                                ".aspx?id=") +
                    kBPanoptoId + "&pid=" + kBPanoptoPid),
             std::string("PanoptoPlaylist"));
    CHECK_EQ(key_of("https://demo.hosted.panopto.com/Panopto/Pages"
                    "/Sessions/List.aspx#folderID=%22abc%22"),
             std::string("PanoptoList"));
    // Unescaped '.' quirk kept verbatim.
    CHECK_EQ(key_of(std::string("https://demo.hosted.panoptoXcom"
                                "/Panopto/Pages/Viewer.aspx?id=") +
                    kBPanoptoId),
             std::string("Panopto"));
    CHECK_EQ(key_of("https://www.nicovideo.jp/watch/sm12345678"),
             std::string());
    // match_id: main niconico has channel/code groups, no id.
    InfoExtractor* main_ie =
        b_t_find("https://nicochannel.jp/kaorin/video/smABC123");
    CHECK(main_ie && !main_ie->match_id(
                         "https://nicochannel.jp/kaorin/video/smABC123"));
    InfoExtractor* videos_ie =
        b_t_find("https://nicochannel.jp/testman/videos");
    CHECK(videos_ie &&
          videos_ie->match_id("https://nicochannel.jp/testman/videos") ==
              std::optional<std::string>("testman"));
    InfoExtractor* panopto_ie = b_t_find(
        std::string("https://demo.hosted.panopto.com/Panopto/Pages"
                    "/Viewer.aspx?id=") +
        kBPanoptoId);
    CHECK(panopto_ie &&
          panopto_ie->match_id(
              std::string("https://demo.hosted.panopto.com/Panopto"
                          "/Pages/Viewer.aspx?id=") +
              kBPanoptoId) == std::optional<std::string>(kBPanoptoId));
}

static void test_b_niconico_main() {
    auto ctx = b_t_ctx();
    Value v = b_t_extract(
        "https://nicochannel.jp/kaorin/video/smVOD1", ctx);
    CHECK_EQ(b_t_str(v, "id"), std::string("smVOD1"));
    CHECK_EQ(b_t_str(v, "title"), std::string("VOD Title"));
    CHECK_EQ(b_t_str(v, "channel"), std::string("Kaorin Channel"));
    CHECK_EQ(b_t_str(v, "channel_id"), std::string("kaorin"));
    CHECK_EQ(b_t_str(v, "channel_url"),
             std::string("https://nicochannel.jp/kaorin"));
    CHECK_EQ(b_t_num(v, "age_limit"), 18);
    CHECK_EQ(b_t_str(v, "live_status"), std::string("not_live"));
    CHECK(!b_t_has(v, "release_timestamp"));
    CHECK_EQ(b_t_str(v, "thumbnail"),
             std::string("https://img.example.com/thumb.jpg"));
    CHECK_EQ(b_t_num(v, "timestamp"), 1641342676);
    CHECK_EQ(b_t_num(v, "duration"), 4097);
    CHECK_EQ(b_t_num(v, "comment_count"), 12);
    CHECK_EQ(b_t_num(v, "view_count"), 345);
    CHECK_EQ(b_t_arr(v, "tags"), size_t(2));
    CHECK_EQ(b_t_at(v, "tags", 0).as_string(), std::string("alpha"));
    CHECK_EQ(b_t_at(v, "tags", 1).as_string(), std::string("beta"));
    CHECK_EQ(b_t_arr(v, "_format_sort_fields"), size_t(3));
    CHECK_EQ(b_t_arr(v, "formats"), size_t(2));
    CHECK(b_t_contains(b_t_str(b_t_at(v, "formats", 0), "url"),
                       "720.m3u8"));
    // No comments without getcomments; token endpoint untouched.
    CHECK(!b_t_has(v, "comments"));
    CHECK_EQ(b_t_seen_count("comments_user_token"), 0);
    // Request shape/order: channels, video_page, session, m3u8,
    // base info, user info.
    CHECK_EQ(b_seen.size(), size_t(6));
    CHECK(b_t_contains(b_seen[0].url, "content_providers/channels"));
    CHECK(b_t_contains(b_seen[1].url, "video_pages/smVOD1"));
    CHECK_EQ(b_seen[1].headers.at("fc_use_device"),
             std::string("null"));
    CHECK(b_t_contains(b_seen[2].url, "video_pages/smVOD1/session_ids"));
    CHECK_EQ(b_seen[2].data, std::string("{}"));
    CHECK_EQ(b_seen[2].headers.at("origin"),
             std::string("https://nicochannel.jp"));
    CHECK(b_t_contains(b_seen[3].url, "session=sess123"));
    CHECK(b_t_contains(b_seen[4].url,
                       "fanclub_sites/74/page_base_info"));
    CHECK(b_t_contains(b_seen[5].url, "fanclub_sites/74/user_info"));
    CHECK_EQ(b_seen[5].data, std::string("\"null\""));

    // Was-live DVR archive: broadcast_type payload.
    auto ctx2 = b_t_ctx();
    Value live = b_t_extract(
        "https://nicochannel.jp/kaorin/live/smLIVE1", ctx2);
    CHECK_EQ(b_t_str(live, "live_status"), std::string("was_live"));
    CHECK_EQ(b_t_arr(live, "formats"), size_t(2));
    CHECK_EQ(b_t_arr(live, "tags"), size_t(0));
    const BReq* session = b_t_seen_first("/session_ids");
    CHECK(session != nullptr);
    CHECK_EQ(session->data,
             std::string("{\"broadcast_type\":\"dvr\"}"));

    // Upcoming: raise_no_formats, no session/m3u8 request.
    auto ctx3 = b_t_ctx();
    std::string err = b_t_error([&] {
        b_t_extract("https://nicochannel.jp/kaorin/live/smUP1", ctx3);
    });
    CHECK_EQ(err, std::string("This live event will begin at "
                              "2027-01-01T00:00:00+09:00 UTC"));
    CHECK_EQ(b_t_seen_count("/session_ids"), 0);
    // ...but ignore_no_formats_error warns and continues.
    auto ctx4 = b_t_ctx(Value::object(
        {{"ignore_no_formats_error", Value(true)}}));
    Value upcoming = b_t_extract(
        "https://nicochannel.jp/kaorin/live/smUP1", ctx4);
    CHECK_EQ(b_t_str(upcoming, "live_status"),
             std::string("is_upcoming"));
    CHECK_EQ(b_t_arr(upcoming, "formats"), size_t(0));
    CHECK(b_t_has(upcoming, "release_timestamp"));
    CHECK_EQ(b_t_warning_count("will begin at"), 1);

    // Ended live without DVR / unknown type / unknown channel.
    auto ctx5 = b_t_ctx();
    CHECK_EQ(b_t_error([&] {
                 b_t_extract(
                     "https://nicochannel.jp/kaorin/live/smEND1", ctx5);
             }),
             std::string("Live was ended, there is no video for "
                         "download."));
    auto ctx6 = b_t_ctx();
    CHECK_EQ(b_t_error([&] {
                 b_t_extract(
                     "https://nicochannel.jp/kaorin/video/smUNK1", ctx6);
             }),
             std::string("Unknown type: movie"));
    auto ctx7 = b_t_ctx();
    CHECK_EQ(b_t_error([&] {
                 b_t_extract(
                     "https://nicochannel.jp/nosuch/video/smVOD1",
                     ctx7);
             }),
             std::string("Channel nosuch does not exist"));
}

static void test_b_niconico_comments() {
    Value params = Value::object({
        {"getcomments", Value(true)},
        {"extractor_args",
         Value::object({{"niconicochannelplus",
                         Value::object({{"max_comments",
                                         Value::array({Value("5")})}})}})},
    });
    auto ctx = b_t_ctx(params);
    Value v = b_t_extract(
        "https://nicochannel.jp/kaorin/video/smVOD1", ctx);
    CHECK_EQ(b_t_arr(v, "comments"), size_t(3));
    // comment_count overwritten by the post-extractor count.
    CHECK_EQ(b_t_num(v, "comment_count"), 3);
    const Value& c0 = b_t_at(v, "comments", 0);
    CHECK_EQ(b_t_str(c0, "author"), std::string("owner"));
    CHECK_EQ(b_t_str(c0, "author_id"), std::string("-1"));
    CHECK_EQ(b_t_str(c0, "id"), std::string("7"));
    CHECK(c0.find("author_is_uploader")->as_bool());
    CHECK_EQ(b_t_num(c0, "timestamp"), 1641342676);
    const Value& c1 = b_t_at(v, "comments", 1);
    CHECK_EQ(b_t_str(c1, "author_id"), std::string("42"));
    CHECK(!c1.find("author_is_uploader")->as_bool());
    // updated_at bogus -> created_at branch wins.
    CHECK_EQ(b_t_num(c1, "timestamp"), 1641427200);
    const Value& c2 = b_t_at(v, "comments", 2);
    CHECK(!b_t_has(c2, "author"));
    CHECK(b_t_has(c2, "author_is_uploader"));
    CHECK(!c2.find("author_is_uploader")->as_bool());
    const BReq* history = b_t_seen_first("messages.history");
    CHECK(history != nullptr);
    CHECK_EQ(history->query.at("limit"), std::string("5"));
    CHECK_EQ(history->query.at("sort_direction"), std::string("asc"));
    CHECK(b_t_contains(history->data, "\"token\":\"tok-fixture\""));
    CHECK(b_t_contains(history->data, "\"group_id\":\"grp1\""));
}

static void test_b_niconico_channel_lists() {
    auto ctx = b_t_ctx();
    Value pl = b_t_extract(
        "https://nicochannel.jp/kaorin/videos?tag=alpha&vodType=1",
        ctx);
    CHECK_EQ(b_t_str(pl, "id"), std::string("kaorin-videos"));
    CHECK_EQ(b_t_str(pl, "title"),
             std::string("Kaorin Channel-videos"));
    CHECK_EQ(b_t_arr(pl, "entries"), size_t(14));
    CHECK_EQ(b_t_str(b_t_at(pl, "entries", 0), "url"),
             std::string("https://nicochannel.jp/kaorin/video/smP1"));
    CHECK_EQ(b_t_str(b_t_at(pl, "entries", 0), "ie_key"),
             std::string("NiconicoChannelPlus"));
    CHECK_EQ(b_t_str(b_t_at(pl, "entries", 13), "url"),
             std::string("https://nicochannel.jp/kaorin/video/smP14"));
    // Two pages fetched (12 yielded, then 2 < 12 stops).
    CHECK_EQ(b_t_seen_count("fanclub_sites/74/video_pages"), 2);
    const BReq* page1 = b_t_seen_first("fanclub_sites/74/video_pages");
    CHECK(page1 != nullptr);
    CHECK_EQ(page1->query.at("page"), std::string("1"));
    CHECK_EQ(page1->query.at("per_page"), std::string("12"));
    CHECK_EQ(page1->query.at("tag"), std::string("alpha"));
    CHECK_EQ(page1->query.at("sort"), std::string("-released_at"));
    CHECK_EQ(page1->query.at("vod_type"), std::string("1"));

    // Lives: live_type=4; base-info failure -> 'None-lives' title.
    auto ctx2 = b_t_ctx();
    Value lives = b_t_extract("https://nicochannel.jp/testman/lives",
                              ctx2);
    CHECK_EQ(b_t_str(lives, "id"), std::string("testman-lives"));
    CHECK_EQ(b_t_str(lives, "title"), std::string("None-lives"));
    CHECK_EQ(b_t_arr(lives, "entries"), size_t(2));
    CHECK_EQ(b_t_str(b_t_at(lives, "entries", 0), "url"),
             std::string("https://nicochannel.jp/testman/video/smL1"));
    const BReq* live_page = b_t_seen_first("live_pages");
    CHECK(live_page != nullptr);
    CHECK_EQ(live_page->query.at("live_type"), std::string("4"));
}

static std::string b_t_panopto_url(const std::string& id) {
    return "https://demo.hosted.panopto.com/Panopto/Pages/"
           "Viewer.aspx?id=" +
           id;
}

static void test_b_panopto_main() {
    auto ctx = b_t_ctx();
    Value v = b_t_extract(b_t_panopto_url(kBPanoptoId), ctx);
    CHECK_EQ(b_t_str(v, "id"), std::string(kBPanoptoId));
    CHECK_EQ(b_t_str(v, "title"),
             std::string("Panopto for Business"));
    CHECK_EQ(b_t_arr(v, "cast"), size_t(2));
    CHECK_EQ(b_t_at(v, "cast", 0).as_string(), std::string("Alice"));
    CHECK_EQ(b_t_at(v, "cast", 1).as_string(), std::string("Bob"));
    CHECK_EQ(b_t_num(v, "timestamp"), 1459184200);
    CHECK_NEAR(b_t_num(v, "duration"), 88.171, 1e-9);
    CHECK(b_t_contains(b_t_str(v, "thumbnail"),
                       "FrameRedirect?objectId=" +
                           std::string(kBPanoptoId) +
                           "&mode=Delivery&random="));
    CHECK_EQ(b_t_num(v, "average_rating"), 4);
    CHECK_EQ(b_t_arr(v, "chapters"), size_t(2));
    CHECK_EQ(b_t_num(b_t_at(v, "chapters", 0), "start_time"), 0);
    CHECK_EQ(b_t_num(b_t_at(v, "chapters", 0), "end_time"), 10);
    CHECK_EQ(b_t_str(b_t_at(v, "chapters", 1), "title"),
             std::string("Next"));
    CHECK_EQ(b_t_num(b_t_at(v, "chapters", 1), "start_time"), 10);
    CHECK_EQ(b_t_num(b_t_at(v, "chapters", 1), "end_time"), 15);
    CHECK_EQ(b_t_str(v, "uploader"), std::string("Panopto Support"));
    CHECK_EQ(b_t_str(v, "uploader_id"), std::string("owner1"));
    CHECK_EQ(b_t_arr(v, "tags"), size_t(2));
    CHECK_EQ(b_t_str(v, "channel_id"), std::string("group1"));
    // Empty long name wins over short name (traverse semantics).
    CHECK(b_t_has(v, "channel"));
    CHECK_EQ(b_t_str(v, "channel"), std::string(""));
    // Formats: podcast (note overridden), hls, direct, mhtml x2.
    CHECK_EQ(b_t_arr(v, "formats"), size_t(5));
    const Value& podcast = b_t_at(v, "formats", 0);
    CHECK_EQ(b_t_str(podcast, "format_note"), std::string("PODCAST"));
    CHECK_EQ(b_t_str(podcast, "ext"), std::string("mp4"));
    const Value& hls = b_t_at(v, "formats", 1);
    CHECK_EQ(b_t_str(hls, "format_note"), std::string("HLS"));
    CHECK_EQ(b_t_num(hls, "preference"), -10);
    CHECK(b_t_contains(b_t_str(hls, "url"), "hls720.m3u8"));
    const Value& direct = b_t_at(v, "formats", 2);
    CHECK_EQ(b_t_str(direct, "format_note"), std::string("AUDIO"));
    CHECK_EQ(b_t_num(direct, "preference"), -10);
    const Value& slides = b_t_at(v, "formats", 3);
    CHECK_EQ(b_t_str(slides, "format_id"), std::string("slides"));
    CHECK_EQ(b_t_str(slides, "ext"), std::string("mhtml"));
    CHECK_EQ(b_t_str(slides, "url"), std::string("about:invalid"));
    CHECK_EQ(b_t_arr(slides, "fragments"), size_t(1));
    CHECK(b_t_contains(b_t_str(b_t_at(slides, "fragments", 0), "url"),
                       "Image.aspx?id=slide1&number=1"));
    const Value& chapter = b_t_at(v, "formats", 4);
    CHECK_EQ(b_t_str(chapter, "format_id"), std::string("chapter"));
    CHECK(b_t_contains(
        b_t_str(b_t_at(chapter, "fragments", 0), "url"),
        "Thumb.aspx?eventTargetPID=pid1&sessionPID=sess1&number=1"
        "&isPrimary=false&absoluteTime=123"));
    // No subtitles without writesubtitles; no caption requests,
    // no mark-watched request.
    const Value* subs = v.find("subtitles");
    CHECK(subs && subs->is_object() && subs->as_object().empty());
    CHECK_EQ(b_t_seen_count("getCaptions"), 0);
    CHECK_EQ(b_t_seen_count("AddStreamRequests"), 0);
    const BReq* delivery = b_t_seen_first("DeliveryInfo.aspx");
    CHECK(delivery != nullptr);
    CHECK_EQ(delivery->query.at("deliveryId"),
             std::string(kBPanoptoId));
    CHECK_EQ(delivery->query.at("responseType"), std::string("json"));
    CHECK(!delivery->has_data);

    // Subtitles with writesubtitles: en-US + default, lang 1
    // errors non-fatally (warning, skipped).
    auto ctx2 = b_t_ctx(
        Value::object({{"writesubtitles", Value(true)}}));
    Value v2 = b_t_extract(b_t_panopto_url(kBPanoptoId), ctx2);
    const Value* subs2 = v2.find("subtitles");
    CHECK(subs2 && subs2->find("en-US") != nullptr);
    CHECK(subs2 && subs2->find("default") != nullptr);
    CHECK(subs2 && subs2->find("en-GB") == nullptr);
    const Value& en = subs2->find("en-US")->as_array()[0];
    CHECK_EQ(b_t_str(en, "ext"), std::string("srt"));
    CHECK_EQ(b_t_str(en, "data"),
             std::string("1\n00:00:00,000 --> 00:00:01,500\nHello"
                         "\n\n2\n00:00:01,500 --> 00:01:28,171\n"
                         "World"));
    CHECK_EQ(b_t_warning_count("Panopto said: capfail"), 1);

    // mark_watched needs the param AND cookies passed.
    auto ctx3 = b_t_ctx(
        Value::object({{"mark_watched", Value(true)}}));
    b_t_extract(b_t_panopto_url(kBPanoptoId), ctx3);
    CHECK_EQ(b_t_seen_count("AddStreamRequests"), 0);
    auto ctx4 = b_t_ctx(Value::object({
        {"mark_watched", Value(true)},
        {"cookiefile", Value("/tmp/cookies.txt")},
    }));
    b_t_extract(b_t_panopto_url(kBPanoptoId), ctx4);
    const BReq* watched = b_t_seen_first("AddStreamRequests");
    CHECK(watched != nullptr);
    CHECK(b_t_contains(watched->data, "\"InvocationID\":\"inv1\""));
    CHECK(b_t_contains(watched->data, "\"StreamID\":\"stream1\""));
    CHECK(b_t_contains(watched->data, "\"SecondsListened\":87.17"));
    CHECK(b_t_contains(watched->data, "/Date("));
    CHECK(b_t_contains(watched->data, "000)/"));

    // ErrorCode 2 -> login required; 5 -> Panopto said.
    auto ctx5 = b_t_ctx();
    std::string err = b_t_error([&] {
        b_t_extract(b_t_panopto_url(
                        "deadbeef-0000-4000-8000-000000000002"),
                    ctx5);
    });
    CHECK(b_t_contains(err, "only available for registered users"));
    CHECK(b_t_contains(err, "--cookies-from-browser"));
    auto ctx6 = b_t_ctx();
    CHECK_EQ(b_t_error([&] {
                 b_t_extract(b_t_panopto_url(
                                 "deadbeef-0000-4000-8000-"
                                 "000000000005"),
                             ctx6);
             }),
             std::string("Panopto said: boom"));
}

static void test_b_panopto_playlist() {
    std::string url =
        "https://howtovideos.hosted.panopto.com/Panopto/Pages/"
        "Viewer.aspx?pid=" +
        std::string(kBPanoptoPid) + "&id=" + kBPanoptoId +
        "&advance=true";
    auto ctx = b_t_ctx();
    Value pl = b_t_extract(url, ctx);
    CHECK_EQ(b_t_str(pl, "id"), std::string(kBPanoptoPid));
    CHECK_EQ(b_t_str(pl, "title"),
             std::string("Featured Video Tutorials"));
    // Empty description is kept (playlist_description is not None).
    CHECK(b_t_has(pl, "description"));
    CHECK_EQ(b_t_str(pl, "description"), std::string(""));
    CHECK_EQ(b_t_arr(pl, "entries"), size_t(2));
    const Value& e0 = b_t_at(pl, "entries", 0);
    CHECK_EQ(b_t_str(e0, "_type"), std::string("url"));
    CHECK_EQ(b_t_str(e0, "id"), std::string("sess-a"));
    CHECK_EQ(b_t_str(e0, "title"), std::string("First"));
    CHECK_EQ(b_t_str(e0, "channel"), std::string("Folder A"));
    CHECK_EQ(b_t_str(e0, "channel_id"), std::string("folder-a"));
    CHECK_NEAR(b_t_num(e0, "duration"), 60.5, 1e-9);
    // Non-Session warning fires once for two skipped items.
    CHECK_EQ(b_t_warning_count("not a Session"), 1);
    const BReq* session_list = b_t_seen_first("/Api/SessionLists/");
    CHECK(session_list != nullptr);
    CHECK(b_t_contains(session_list->url,
                       "collections[0].maxCount=500"));

    // --no-playlist is dead upstream (get_first quirk): still a
    // playlist even with id= present.
    auto ctx2 = b_t_ctx(
        Value::object({{"noplaylist", Value(true)}}));
    Value pl2 = b_t_extract(url, ctx2);
    CHECK_EQ(b_t_str(pl2, "_type"), std::string("playlist"));
    CHECK_EQ(b_t_arr(pl2, "entries"), size_t(2));
}

static void test_b_panopto_list() {
    auto ctx = b_t_ctx();
    Value pl = b_t_extract(
        "https://demo.hosted.panopto.com/Panopto/Pages/Sessions/"
        "List.aspx#folderID=%22e4c6a2fc-1214-4ca0-8fb7-"
        "aef2e29ff63a%22",
        ctx);
    CHECK_EQ(b_t_str(pl, "_type"), std::string("playlist"));
    CHECK_EQ(b_t_str(pl, "id"),
             std::string("e4c6a2fc-1214-4ca0-8fb7-aef2e29ff63a"));
    CHECK_EQ(b_t_str(pl, "title"), std::string("Showcase Videos"));
    CHECK_EQ(b_t_arr(pl, "entries"), size_t(3));
    const Value& e0 = b_t_at(pl, "entries", 0);
    CHECK_EQ(b_t_str(e0, "id"), std::string("vid1"));
    CHECK(b_t_contains(b_t_str(e0, "url"), "Viewer.aspx?id=vid1"));
    CHECK_EQ(b_t_str(e0, "channel"), std::string("Showcase Videos"));
    const Value& e1 = b_t_at(pl, "entries", 1);
    CHECK(b_t_contains(b_t_str(e1, "url"), "Embed.aspx?id=vid2"));
    const Value& folder = b_t_at(pl, "entries", 2);
    CHECK_EQ(b_t_str(folder, "ie_key"), std::string("PanoptoList"));
    CHECK_EQ(b_t_str(folder, "id"), std::string("sub1"));
    CHECK_EQ(b_t_str(folder, "title"), std::string("Sub Folder"));
    CHECK(b_t_contains(b_t_str(folder, "url"),
                       "List.aspx#folderID=\"sub1\""));
    const BReq* sessions = b_t_seen_first("GetSessions");
    CHECK(sessions != nullptr);
    CHECK(b_t_contains(sessions->data, "\"sortColumn\":1"));
    CHECK(b_t_contains(sessions->data, "\"getFolderData\":true"));
    CHECK(b_t_contains(
        sessions->data,
        "\"folderID\":\"e4c6a2fc-1214-4ca0-8fb7-aef2e29ff63a\""));
    CHECK(b_t_contains(sessions->data, "\"page\":0"));
    CHECK(b_t_contains(sessions->data, "\"maxResults\":250"));
    CHECK_EQ(b_t_seen_count("GetFolderInfo"), 1);

    // Subscriptions: default subscribableTypes; top-level Results
    // shape yields no entries (get_first quirk).
    auto ctx2 = b_t_ctx();
    Value subs = b_t_extract(
        "https://demo.hosted.panopto.com/Panopto/Pages/Sessions/"
        "List.aspx#isSubscriptionsPage=true",
        ctx2);
    CHECK_EQ(b_t_str(subs, "id"), std::string("subscriptions"));
    CHECK_EQ(b_t_str(subs, "title"), std::string("subscriptions"));
    CHECK_EQ(b_t_arr(subs, "entries"), size_t(0));
    const BReq* sub_sessions = b_t_seen_first("GetSessions");
    CHECK(sub_sessions != nullptr);
    CHECK(b_t_contains(sub_sessions->data,
                       "\"subscribableTypes\":[0,1,2]"));

    // Shared-with-me + query; GetSessions failure is non-fatal.
    auto ctx3 = b_t_ctx();
    Value shared = b_t_extract(
        "https://demo.hosted.panopto.com/Panopto/Pages/Sessions/"
        "List.aspx#isSharedWithMe=true&query=%22abc%22",
        ctx3);
    CHECK_EQ(b_t_str(shared, "id"),
             std::string("sharedwithme: query \"abc\""));
    CHECK_EQ(b_t_arr(shared, "entries"), size_t(0));

    // Bare list: panopto_list id/title.
    auto ctx4 = b_t_ctx();
    Value bare = b_t_extract(
        "https://demo.hosted.panopto.com/Panopto/Pages/Sessions/"
        "List.aspx",
        ctx4);
    CHECK_EQ(b_t_str(bare, "id"), std::string("panopto_list"));
    CHECK_EQ(b_t_arr(bare, "entries"), size_t(3));

    // Malformed fragment JSON -> ExtractorError.
    auto ctx5 = b_t_ctx();
    CHECK(b_t_contains(
        b_t_error([&] {
            b_t_extract(
                "https://demo.hosted.panopto.com/Panopto/Pages/"
                "Sessions/List.aspx#folderID=notjson",
                ctx5);
        }),
        "Unable to parse fragment"));
}

void run_batch3b_tests() {
    test_b_dispatch();
    test_b_niconico_main();
    test_b_niconico_comments();
    test_b_niconico_channel_lists();
    test_b_panopto_main();
    test_b_panopto_playlist();
    test_b_panopto_list();
}


// DRAFT tests for batch3 part C: rcs.py + rcti.py.
// Canned fixtures only; no real site is contacted.
// Fixtures/expected values mirror batch3_draft_c_oracle.py.
//
// Coordinator: paste into the batch3 test file as a self-contained
// section (all names c_t_/C-prefixed to avoid collisions with
// parts A/B) and call run_c_rcs_rcti_tests() from main().
// Registration order IS load-bearing here (RCSEmbeds before RCS,
// RCTIPlus before RCTIPlusSeries/RCTIPlusTV; see
// batch3_draft_c.cpp header), and the dispatch checks pin the
// registration set/order and the residual suitable() deviations.
// Standalone check used while drafting:
//   g++ -std=c++17 -DBATCH3_C_STANDALONE_MAIN -I<tree>/src
//     -I<tree>/tests batch3_draft_c.cpp batch3_draft_c_test.cpp
//     -L<tree>/build -lytdlp_cpp -lcrypto -o /tmp/test_batch3_c
#include <algorithm>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "extractor_base.hpp"
#include "test_common.hpp"
#include "utils_errors.hpp"

namespace ytdlp {
// Declared in batch3_draft_c.cpp (coordinator: group header).
void register_rcs_rcti_extractors(
    std::vector<std::shared_ptr<InfoExtractor>>& out);
}  // namespace ytdlp

using namespace ytdlp;

static bool c_t_contains(const std::string& s,
                         const std::string& sub) {
    return s.find(sub) != std::string::npos;
}
static bool c_t_has(const Value& v, const char* k) {
    return v.find(k) != nullptr;
}
static std::string c_t_str(const Value& v, const char* k) {
    const Value* p = v.find(k);
    return p && p->is_string() ? p->as_string() : std::string();
}
static double c_t_num(const Value& v, const char* k) {
    const Value* p = v.find(k);
    return p && p->is_number() ? p->as_number() : -1;
}
static size_t c_t_arr(const Value& v, const char* k) {
    const Value* p = v.find(k);
    return p && p->is_array() ? p->as_array().size() : 0;
}
static const Value& c_t_at(const Value& v, const char* k, size_t i) {
    return v.find(k)->as_array()[i];
}

// Request log ("url|vid=..|data=..|q:k=v,..|h:k=v,..") +
// warnings (reset by c_t_ctx()).
static std::vector<std::string> c_seen;
static std::vector<std::string> c_warnings;
static int c_t_seen_count(const std::string& sub) {
    int n = 0;
    for (const auto& u : c_seen)
        if (c_t_contains(u, sub)) ++n;
    return n;
}
static bool c_t_seen_any(const std::string& sub) {
    return c_t_seen_count(sub) > 0;
}

static const char* kCMasterM3u8 =
    "#EXTM3U\n"
    "#EXT-X-MEDIA:TYPE=AUDIO,GROUP-ID=\"aud\",NAME=\"a\","
    "URI=\"https://vod.rcsobjects.it/hls/corriere/aud.mp4/"
    "audio.m3u8\"\n"
    "#EXT-X-STREAM-INF:BANDWIDTH=2000000,RESOLUTION=1280x720,"
    "CODECS=\"avc1.640028,mp4a.40.2\",AUDIO=\"aud\"\n"
    "https://vod.rcsobjects.it/hls/corriere/foo.mp4/"
    "chunklist.m3u8\n"
    "#EXT-X-STREAM-INF:BANDWIDTH=800000,RESOLUTION=640x360\n"
    "https://vod.rcsobjects.it/hls/corriere/foo.mp4/"
    "chunklist2.m3u8?x=1\n";
static const char* kCSimpleM3u8 =
    "#EXTM3U\n"
    "#EXT-X-STREAM-INF:BANDWIDTH=1000000,RESOLUTION=854x480\n"
    "https://cdn.example.com/rcti/480.m3u8\n"
    "#EXT-X-STREAM-INF:BANDWIDTH=500000,RESOLUTION=640x360\n"
    "https://cdn.example.com/rcti/360.m3u8\n";
static const char* kCAkamaizedM3u8 =
    "#EXTM3U\n"
    "#EXT-X-STREAM-INF:BANDWIDTH=1000000,RESOLUTION=854x480\n"
    "https://x.akamaized.net/rcti/480.m3u8\n";
static const char* kCCloudfrontM3u8 =
    "#EXTM3U\n"
    "#EXT-X-STREAM-INF:BANDWIDTH=1000000,RESOLUTION=854x480\n"
    "https://d123.cloudfront.net/rcti/480.m3u8\n";

static ExtractContext c_t_ctx(const std::string& mode = "",
                              const Value& params = Value::object({})) {
    c_seen.clear();
    c_warnings.clear();
    WebpageFetcher fetch = [mode](const FetchRequest& req)
        -> std::optional<FetchResult> {
        std::string u = req.url;
        std::string log = u + "|vid=" + req.video_id.value_or("");
        if (req.data) log += "|data=" + *req.data;
        for (const auto& [k, v] : req.query)
            log += "|q:" + k + "=" + v;
        for (const auto& [k, v] : req.headers)
            log += "|h:" + k + "=" + v;
        c_seen.push_back(log);
        auto mk = [&](const std::string& c) {
            return FetchResult{c, u};
        };
        auto has = [&](const char* sub) {
            return c_t_contains(u, sub);
        };
        std::string data = req.data.value_or("");

        // --- rcs ---
        if (u == "https://video.rcs.it/video-json/iodonna-0001585037")
            return mk(
                "<html><head><meta name=\"description\" "
                "content=\"meta desc\"></head><body>"
                "##start-video## {\"title\":\"Madonna\","
                "\"description\":\"<p>Sky <b>Arte</b> &amp; co</p>\","
                "\"provider\":null,\"mediaProfile\":{"
                "\"geoblocking\":false,\"mediaFile\":["
                "{\"mimeType\":\"application/x-mpegurl\","
                "\"value\":\"http://vod.rcsobjects.it/hls/corriere/"
                "foo.mp4.csmil/master.m3u8\"},"
                "{\"mimeType\":\"audio/mpeg\",\"bitrate\":128,"
                "\"value\":\"http://media2vam-corriere-it."
                "akamaized.net/audio.mp3\"},"
                "{\"mimeType\":\"video/mp4\","
                "\"value\":\"https://cdn.example.com/ignored.mp4\"},"
                "{\"value\":\"https://cdn.example.com/no-mime\"}"
                "]}} ##end-video##</body></html>");
        if (has("vod.rcsobjects.it/hls/corriere/foo.mp4.urlset/"
                "master.m3u8"))
            return mk(kCMasterM3u8);
        if (u == "https://vod.rcsobjects.it/corriere/foo.mp4")
            return mk("");  // HEAD probe succeeds (no headers)
        if (has("/video-json/b727632a-f9d0-11ea-91b0-38d50a849abb"))
            return mk(
                "##start-video## {title:'Vettel',description:'',"
                "htmlDescription:'<p>Leclerc</p>',"
                "provider:'Corriere Tv',mediaProfile:{"
                "geoblocking:true,mediaFile:["
                "{mimeType:'application/x-mpegurl',value:"
                "'https://corrierevam-vh.akamaihd.net/i/corriere/"
                "old.csmil/master.m3u8'},"
                "{mimeType:'application/x-mpegurl',value:"
                "'https://vod.rcsobjects.it/hls/fcs.quotidiani_!/"
                "geo.m3u8'}]}} ##end-video##");
        if (has("vod-it.rcsobjects.it/hls/corriere/corriere/"
                "old.urlset/master.m3u8"))
            return mk(
                "#EXTM3U\n#EXT-X-STREAM-INF:BANDWIDTH=1500000,"
                "RESOLUTION=1024x576\n"
                "https://vod-it.rcsobjects.it/hls/corriere/"
                "old.mp4/chunk.m3u8\n");
        // vod-it.../corriere/old.mp4 HEAD probe: fetch failure.
        if (has("vod-it.rcsobjects.it/hls/fcs.quotidiani_!/geo.m3u8"))
            return mk(
                "#EXTM3U\n#EXT-X-STREAM-INF:BANDWIDTH=700000\n"
                "https://vod-it.rcsobjects.it/hls/plain.m3u8\n");
        if (has("viaggi.corriere.it/video/norvegia-slug"))
            return mk(
                "<div id=\"divVideoPlayer\" data-config='"
                "{\"uuid\":\"5b7cd134-e2c1-11ea-89b3-b56dd0df2aa2\","
                "\"newspaper\":\"gazzetta\"}'></div>");
        if (u == "https://video.gazzetta.it/video-json/"
                 "5b7cd134-e2c1-11ea-89b3-b56dd0df2aa2")
            return mk(
                "##start-video## {\"title\":\"Ponte\","
                "\"provider\":\"DOVE Viaggi\",\"mediaProfile\":{"
                "\"mediaFile\":[{\"mimeType\":\"audio/mpeg\","
                "\"value\":\"https://cdn.example.com/ponte.mp3\"}]}}"
                " ##end-video##");
        if (has("www.leitv.it/benessere/mal-di-testa"))
            return mk(
                "<div class=\"divVideoPlayer\" data-config='"
                "{\"uuid\":\"leitv-0000125151\"}'></div>");
        if (u == "https://video.leitv.it/video-json/"
                 "leitv-0000125151")
            return mk(
                "##start-video## {\"title\":\"Cervicalgia\","
                "\"mediaProfile\":{\"mediaFile\":[]}}"
                " ##end-video##");
        if (has("www.youreporter.it/fiume-sesia-3-ottobre-2020"))
            return mk(
                "<meta name=\"description\" content=\"Fiume desc\">"
                "<script>url = '//video.rcs.it/fragment-includes/"
                "video-includes/abc.json';</script>");
        if (u == "https://video.rcs.it/fragment-includes/"
                 "video-includes/abc.json")
            return mk(
                "{\"id\":\"youreporter-0000332574\","
                "\"title\":\"Fiume Sesia\",\"mediaProfile\":{"
                "\"mediaFile\":[{\"mimeType\":\"audio/mpeg\","
                "\"bitrate\":64,\"value\":\"https://cdn.example.com/"
                "fiume.mp3\"}]}}");
        if (has("video.corriere.it/cronaca/embed-page/slug-one"))
            return mk(
                "<iframe src=\"//video.corriere.it/video-embed/"
                "proto-relative-0000000001\"></iframe>"
                "<div data-frame-src=\"https://video.gazzetta.it/"
                "video-embed/gazzanet-mo05-0000260789?foo=bar\">"
                "</div>");
        if (has("www.amica.it/video-post/saint-omer"))
            return mk("<html>no video here</html>");
        if (has("/video-json/unknown-0000000001"))
            return mk(
                "##start-video## {\"title\":\"Old\","
                "\"mediaProfile\":{\"mediaFile\":[{"
                "\"mimeType\":\"application/x-mpegurl\",\"value\":"
                "\"https://unknown-vh.akamaihd.net/i/x/master.m3u8\""
                "}]}} ##end-video##");

        // --- rcti ---
        if (has("api.rctiplus.com/api/v1/visitor")) {
            if (mode == "bad-visitor") return mk("{}");
            return mk(
                "{\"status\":{\"code\":0},\"data\":{"
                "\"access_token\":\"fixture-token\"}}");
        }
        if (has("cws.conviva.com")) {
            if (c_t_contains(data, "missed"))
                return mk("{\"err\":\"bad-session\"}");
            return mk("{\"err\":\"ok\"}");
        }
        // RCTIPlus video-url API: /api/v{1,2}/<type>/<id>/url
        if (has("/episode/22124/url"))
            return mk(
                "{\"status\":{\"code\":0},\"data\":{"
                "\"url\":\"https://cdn.example.com/rcti/master.m3u8\","
                "\"product_id\":\"v_e22124\",\"current_date\":100,"
                "\"live_at\":50,\"start_date\":40,"
                "\"program_title\":\"Fallback Series\","
                "\"tv_name\":\"RCTI\",\"tv_id\":1}}");
        if (has("/clip/3921/url"))
            return mk(
                "{\"status\":{\"code\":0},\"data\":{"
                "\"url\":\"https://x.akamaized.net/rcti/master.m3u8\","
                "\"product_id\":\"v_c3921\",\"current_date\":100,"
                "\"live_at\":50,\"content_name\":\"Make A Wish\","
                "\"tv_name\":\"RCTI\",\"tv_id\":4}}");
        if (has("/missed-event/2507/url"))
            return mk(
                "{\"status\":{\"code\":0},\"data\":{"
                "\"url\":\"https://x.akamaized.net/missed/master.m3u8\","
                "\"product_id\":\"v_pe2507\",\"current_date\":100,"
                "\"live_at\":50,\"start_date\":40}}");
        if (has("/live-event/2530/url"))
            return mk(
                "{\"status\":{\"code\":0},\"data\":{"
                "\"url\":\"https://cdn.example.com/rcti/master.m3u8\","
                "\"product_id\":\"v_le2530\",\"current_date\":100,"
                "\"live_at\":200,\"live_label\":\"tomorrow\"}}");
        if (has("/live-event/1/url"))
            return mk(
                "{\"status\":{\"code\":0},\"data\":{"
                "\"url\":\"https://d123.cloudfront.net/rcti/"
                "master.m3u8\",\"product_id\":\"v_lt1\"}}");
        if (has("/episode/9999/url"))
            return mk(
                "{\"status\":{\"code\":1,\"message_client\":"
                "\"Video not found\"},\"data\":null}");
        if (has("/episode/4030/url"))
            return mk(
                "{\"status\":{\"code\":0},\"data\":{"
                "\"url\":\"https://cdn.example.com/rcti/missing.m3u8\","
                "\"product_id\":\"v_e4030\"}}");
        // RCTIPlus metadata API: /api/v1/<type>/<id> (no /url)
        if (u == "https://api.rctiplus.com/api/v1/episode/22124")
            return mk(
                "{\"status\":{\"code\":0},\"data\":{"
                "\"title\":\"Untuk Lola\",\"summary\":\"Ep summary\","
                "\"release_date\":1615978800,\"duration\":1400,"
                "\"genre\":\"Drama\",\"star_rating\":4.5,"
                "\"program_title\":\"Kiko : Untuk Lola\",\"season\":1,"
                "\"episode\":1,"
                "\"portrait_image\":\"/portrait.jpg\","
                "\"landscape_image\":\"/landscape.jpg\"},"
                "\"meta\":{\"image_path\":"
                "\"https://static.example.com/media/\"}}");
        if (u == "https://api.rctiplus.com/api/v1/clip/3921")
            return mk(
                "{\"status\":{\"code\":0},\"data\":{"
                "\"title\":null,\"name\":\"\",\"summary\":\"Make A Wish\","
                "\"duration\":288},\"meta\":null}");
        if (u == "https://api.rctiplus.com/api/v1/missed-event/2507")
            return mk(
                "{\"status\":{\"code\":0},\"data\":{"
                "\"title\":\"MOU Signing\",\"release_date\":1627142400}}");
        if (u == "https://api.rctiplus.com/api/v1/live-event/2530")
            return mk(
                "{\"status\":{\"code\":0},\"data\":{"
                "\"title\":\"Dai Muda\"}}");
        if (u == "https://api.rctiplus.com/api/v1/live-event/1")
            return mk(
                "{\"status\":{\"code\":0},\"data\":{"
                "\"title\":\"RCTI\",\"portrait_image\":\"/logo.png\"}}");
        if (u == "https://api.rctiplus.com/api/v1/episode/4030")
            return mk(
                "{\"status\":{\"code\":0},\"data\":{\"title\":\"Geo\"}}");
        if (has("cdn.example.com/rcti/master.m3u8"))
            return mk(kCSimpleM3u8);
        if (has("akamaized.net/rcti/master.m3u8") ||
            has("akamaized.net/missed/master.m3u8"))
            return mk(kCAkamaizedM3u8);
        if (has("cloudfront.net/rcti/master.m3u8"))
            return mk(kCCloudfrontM3u8);
        // cdn.example.com/rcti/missing.m3u8: fetch failure.

        // RCTIPlusSeries
        if (has("/program/829/detail"))
            return mk(
                "{\"status\":{\"code\":0},\"data\":{"
                "\"title\":\"Putri Untuk Pangeran\","
                "\"summary\":\"Series summary\","
                "\"age_restriction\":[{\"code\":\"R-R/1\"}],"
                "\"starring\":[{\"name\":\" Verrel \"},{\"name\":\"\"}],"
                "\"creator\":[{\"name\":\"Creator\"}],"
                "\"writer\":[{\"name\":\"Writer\"}],"
                "\"tag\":[{\"name\":\" drama \"},{\"name\":\"  \"}]}}");
        if (has("/program/829/season"))
            return mk(
                "{\"status\":{\"code\":0},\"data\":[{\"season\":1},"
                "{\"season\":2}]}");
        if (has("/program/829/episode?season=1&length=20&page=0"))
            return mk(
                "{\"status\":{\"code\":0},\"data\":[],\"meta\":{"
                "\"pagination\":{\"total_page\":2}}}");
        if (has("/program/829/episode?season=1&length=20&page=1"))
            return mk(
                "{\"status\":{\"code\":0},\"data\":[{"
                "\"share_link\":\"https://www.rctiplus.com/programs/"
                "829/x/episode/101/ep-one\",\"product_id\":\"v_e101\","
                "\"title\":\"Ep One\",\"title_code\":\"ep_one\","
                "\"summary\":\"s1\",\"release_date\":111,"
                "\"duration\":600,\"season\":1,\"episode\":1}]}");
        if (has("/program/829/episode?season=1&length=20&page=2"))
            return mk(
                "{\"status\":{\"code\":0},\"data\":[{"
                "\"share_link\":\"https://www.rctiplus.com/programs/"
                "829/x/episode/102/ep-two\",\"product_id\":\"v_e102\","
                "\"title\":\"Ep Two\",\"title_code\":\"ep_two\","
                "\"season\":1,\"episode\":2}]}");
        if (has("/program/829/episode?season=2&length=20&page=0"))
            return mk(
                "{\"status\":{\"code\":0},\"data\":[],\"meta\":{"
                "\"pagination\":{\"total_page\":1}}}");
        if (has("/program/829/episode?season=2&length=20&page=1"))
            return mk(
                "{\"status\":{\"code\":0},\"data\":[{"
                "\"share_link\":\"https://www.rctiplus.com/programs/"
                "829/x/episode/201/ep-three\",\"title\":\"Ep Three\","
                "\"title_code\":\"ep_three\",\"season\":2,"
                "\"episode\":1}]}");
        if (has("/program/829/extra?content_id=0&length=20&page=0"))
            return mk(
                "{\"status\":{\"code\":0},\"data\":[],\"meta\":{"
                "\"pagination\":{\"total_page\":1}}}");
        if (has("/program/829/extra?content_id=0&length=20&page=1"))
            return mk(
                "{\"status\":{\"code\":0},\"data\":[{"
                "\"share_link\":\"https://www.rctiplus.com/programs/"
                "829/x/extra/301/extra-one\",\"title\":\"Extra One\","
                "\"title_code\":\"extra_one\"}]}");
        if (has("/program/829/clip?content_id=0"))
            return mk(
                "{\"status\":{\"code\":1,\"message_client\":"
                "\"Clips not found\"},\"data\":null}");
        if (has("/program/615/detail"))
            return mk(
                "{\"status\":{\"code\":0},\"data\":{"
                "\"title\":\"iNews Pagi\",\"summary\":\"News\","
                "\"age_restriction\":[{\"code\":\"X\"}]}}");
        if (has("/program/615/extra?content_id=0&length=20&page=0"))
            return mk(
                "{\"status\":{\"code\":0},\"data\":[],\"meta\":{"
                "\"pagination\":{\"total_page\":1}}}");
        if (has("/program/615/extra?content_id=0&length=20&page=1"))
            return mk(
                "{\"status\":{\"code\":0},\"data\":[{"
                "\"share_link\":\"https://www.rctiplus.com/programs/"
                "615/x/extra/401/news-extra\",\"title\":\"News Extra\","
                "\"title_code\":\"news_extra\"}]}");
        if (has("/program/700/detail"))
            return mk(
                "{\"status\":{\"code\":0},\"data\":{"
                "\"title\":\"No Season\"}}");
        if (has("/program/700/season"))
            return mk(
                "{\"status\":{\"code\":1,\"message_client\":"
                "\"Season not found\"},\"data\":null}");
        if (has("/program/700/extra?content_id=0") ||
            has("/program/700/clip?content_id=0"))
            return mk(
                "{\"status\":{\"code\":0},\"data\":[],\"meta\":{"
                "\"pagination\":{\"total_page\":0}}}");

        // RCTIPlusTV webpages
        if (u == "https://www.rctiplus.com/tv/rcti")
            return mk(
                "<script>var x = {url: 'https://api.rctiplus.com/"
                "api/v1/live-event/1/url'};</script>");
        if (u == "https://www.rctiplus.com/live-event")
            return mk(
                "<script>var x = {url: \"https://api.rctiplus.com/"
                "api/v2/missed-event/2507/url\"};</script>");
        if (u == "https://www.rctiplus.com/tv/inews")
            return mk("<html>no api url</html>");
        return std::nullopt;
    };
    return make_context(
        fetch, params,
        [](const std::string& msg) { c_warnings.push_back(msg); });
}

static std::vector<std::shared_ptr<InfoExtractor>> c_t_registry() {
    std::vector<std::shared_ptr<InfoExtractor>> out;
    register_rcs_rcti_extractors(out);
    return out;
}
static InfoExtractor* c_t_dispatch(
    std::vector<std::shared_ptr<InfoExtractor>>& reg,
    const std::string& url) {
    for (auto& ie : reg)
        if (ie->suitable(url)) return ie.get();
    return nullptr;
}
static Value c_t_extract(const std::string& url, ExtractContext& ctx) {
    auto reg = c_t_registry();
    InfoExtractor* ie = c_t_dispatch(reg, url);
    if (!ie) throw UnsupportedError(url);
    return ie->real_extract(url, ctx);
}

static void run_c_rcs_rcti_tests() {
    // ---- registration order / dispatch ----
    {
        auto reg = c_t_registry();
        std::vector<std::string> keys;
        for (auto& ie : reg) keys.push_back(ie->ie_key());
        CHECK(keys == std::vector<std::string>(
                          {"RCSEmbeds", "RCS", "RCSVarious",
                           "RCTIPlus", "RCTIPlusSeries",
                           "RCTIPlusTV"}));
        struct Case {
            const char* url;
            const char* key;  // nullptr = no dispatch
            const char* id;   // nullptr = do not check
        };
        const Case cases[] = {
            {"https://video.rcs.it/video-embed/iodonna-0001585037",
             "RCSEmbeds", "iodonna-0001585037"},
            {"https://video.gazzanet.gazzetta.it/video-embed/"
             "gazzanet-mo05-0000260789",
             "RCSEmbeds", "gazzanet-mo05-0000260789"},
            {"https://video.gazzetta.it/video-embed/"
             "49612410-00ca-11eb-bcd8-30d4253e0140",
             "RCSEmbeds", "49612410-00ca-11eb-bcd8-30d4253e0140"},
            // Embeds before RCS (dropped lookahead): an embed URL
            // on a corriere host is RCSEmbeds, not RCS.
            {"https://video.corriere.it/video-embed/abc-1234567890",
             "RCSEmbeds", "abc-1234567890"},
            {"https://video.corriere.it/sport/formula-1/slug/"
             "b727632a-f9d0-11ea-91b0-38d50a849abb",
             "RCS", "b727632a-f9d0-11ea-91b0-38d50a849abb"},
            {"https://viaggi.corriere.it/video/norvegia-slug/",
             "RCS", "norvegia-slug"},
            {"https://video.corrieredelmezzogiorno.corriere.it/a/b",
             "RCS", "b"},
            {"https://video.gazzanet.gazzetta.it/a/b?x=1", "RCS",
             "b"},
            // Residual deviation: no extractor upstream.
            {"https://video.corriere.it/video-embed/a/b", "RCS",
             "b"},
            {"https://www.leitv.it/benessere/mal-di-testa/",
             "RCSVarious", "mal-di-testa"},
            {"https://www.youreporter.it/fiume-sesia-3-ottobre-2020/",
             "RCSVarious", "fiume-sesia-3-ottobre-2020"},
            {"https://www.amica.it/video-post/saint-omer/",
             "RCSVarious", "saint-omer"},
            {"https://www.rctiplus.com/programs/1259/kiko/episode/"
             "22124/untuk-lola",
             "RCTIPlus", "22124"},
            {"https://www.rctiplus.com/missed-event/2507/slug",
             "RCTIPlus", "2507"},
            {"https://www.rctiplus.com/live-event/1/rcti",
             "RCTIPlus", "1"},
            {"https://www.rctiplus.com/programs/829/"
             "putri-untuk-pangeran",
             "RCTIPlusSeries", "829"},
            {"https://www.rctiplus.com/programs/615/inews-pagi/"
             "extras",
             "RCTIPlusSeries", "615"},
            {"https://www.rctiplus.com/tv/rcti", "RCTIPlusTV",
             nullptr},
            {"https://www.rctiplus.com/live-event", "RCTIPlusTV",
             nullptr},
            {"https://www.rctiplus.com/missed-event", "RCTIPlusTV",
             nullptr},
            {"https://example.com/video/123", nullptr, nullptr},
            {"https://video.rcs.it/other/abc", nullptr, nullptr},
            {"https://www.rctiplus.com/programs/", nullptr, nullptr},
        };
        for (const Case& c : cases) {
            InfoExtractor* ie = c_t_dispatch(reg, c.url);
            if (!c.key) {
                CHECK(ie == nullptr);
            } else {
                CHECK(ie != nullptr);
                if (ie) {
                    CHECK_EQ(ie->ie_key(), std::string(c.key));
                    if (c.id)
                        CHECK_EQ(ie->match_id(c.url).value_or(""),
                                 std::string(c.id));
                }
            }
        }
        // Residual suitable() breadth (documented deviations):
        // RCS alone matches embed URLs, Series/TV alone match
        // RCTIPlus URLs; dispatch order fixes the result.
        CHECK(reg[1]->suitable(
            "https://video.corriere.it/video-embed/abc-1234567890"));
        CHECK(reg[4]->suitable(
            "https://www.rctiplus.com/programs/1259/kiko/episode/"
            "22124/untuk-lola"));
        CHECK(reg[5]->suitable(
            "https://www.rctiplus.com/live-event/1/rcti"));
    }

    // ---- RCSEmbeds direct id: m3u8 + http + mp3 formats ----
    {
        auto ctx = c_t_ctx();
        Value info = c_t_extract(
            "https://video.rcs.it/video-embed/iodonna-0001585037",
            ctx);
        CHECK_EQ(c_t_str(info, "id"),
                 std::string("iodonna-0001585037"));
        CHECK(!c_t_has(info, "display_id"));
        CHECK_EQ(c_t_str(info, "title"), std::string("Madonna"));
        CHECK_EQ(c_t_str(info, "description"),
                 std::string("Sky Arte & co"));
        CHECK_EQ(c_t_str(info, "uploader"), std::string("rcs.it"));
        CHECK(c_t_seen_any(
            "https://video.rcs.it/video-json/iodonna-0001585037"));
        // .csmil -> .urlset, http -> https on the master URL.
        CHECK(c_t_seen_any("https://vod.rcsobjects.it/hls/corriere/"
                           "foo.mp4.urlset/master.m3u8"));
        CHECK_EQ(c_t_arr(info, "formats"), size_t(6));
        CHECK_EQ(c_t_str(c_t_at(info, "formats", 0), "format_id"),
                 std::string("hls-aud-a"));
        CHECK_EQ(c_t_str(c_t_at(info, "formats", 0), "vcodec"),
                 std::string("none"));
        CHECK_EQ(c_t_str(c_t_at(info, "formats", 1), "format_id"),
                 std::string("hls-2000"));
        CHECK_EQ(c_t_num(c_t_at(info, "formats", 1), "height"), 720);
        CHECK_EQ(c_t_str(c_t_at(info, "formats", 2), "format_id"),
                 std::string("hls-800"));
        // Derived http formats (audio-only skipped, HEAD ok).
        const Value& http720 = c_t_at(info, "formats", 3);
        CHECK_EQ(c_t_str(http720, "format_id"),
                 std::string("https-2000"));
        CHECK_EQ(c_t_str(http720, "url"),
                 std::string("https://vod.rcsobjects.it/corriere/"
                             "foo.mp4"));
        CHECK_EQ(c_t_str(http720, "protocol"), std::string("https"));
        CHECK(!c_t_has(http720, "manifest_url"));
        CHECK(!c_t_has(http720, "filesize_approx"));
        CHECK_EQ(c_t_str(c_t_at(info, "formats", 4), "format_id"),
                 std::string("https-800"));
        CHECK_EQ(c_t_seen_count(
                     "https://vod.rcsobjects.it/corriere/foo.mp4|"),
                 2);
        const Value& mp3 = c_t_at(info, "formats", 5);
        CHECK_EQ(c_t_str(mp3, "format_id"), std::string("https-mp3"));
        CHECK_EQ(c_t_str(mp3, "ext"), std::string("mp3"));
        CHECK_EQ(c_t_num(mp3, "abr"), 128);
        CHECK_EQ(c_t_str(mp3, "url"),
                 std::string("https://vod.rcsobjects.it/corriere/"
                             "audio.mp3"));
    }

    // ---- RCS UUID: migration + geoblocking, HEAD failure ----
    {
        auto ctx = c_t_ctx();
        Value info = c_t_extract(
            "https://video.corriere.it/sport/formula-1/slug/"
            "b727632a-f9d0-11ea-91b0-38d50a849abb",
            ctx);
        CHECK_EQ(c_t_str(info, "title"), std::string("Vettel"));
        // description '' -> htmlDescription fallback.
        CHECK_EQ(c_t_str(info, "description"),
                 std::string("Leclerc"));
        CHECK_EQ(c_t_str(info, "uploader"),
                 std::string("Corriere Tv"));
        CHECK(c_t_seen_any("https://vod-it.rcsobjects.it/hls/"
                           "corriere/corriere/old.urlset/"
                           "master.m3u8"));
        CHECK(c_t_seen_any("https://vod-it.rcsobjects.it/hls/"
                           "fcs.quotidiani_!/geo.m3u8"));
        // Two hls formats; both http derivations skipped (HEAD
        // failure for old.mp4, no .mp4 in plain.m3u8).
        CHECK_EQ(c_t_arr(info, "formats"), size_t(2));
        CHECK_EQ(c_t_str(c_t_at(info, "formats", 0), "format_id"),
                 std::string("hls-1500"));
        CHECK_EQ(c_t_str(c_t_at(info, "formats", 1), "format_id"),
                 std::string("hls-700"));
    }

    // ---- RCS slug via data-config (newspaper overrides cdn) ----
    {
        auto ctx = c_t_ctx();
        Value info = c_t_extract(
            "https://viaggi.corriere.it/video/norvegia-slug/", ctx);
        CHECK_EQ(c_t_str(info, "id"),
                 std::string("5b7cd134-e2c1-11ea-89b3-b56dd0df2aa2"));
        CHECK_EQ(c_t_str(info, "display_id"),
                 std::string("norvegia-slug"));
        CHECK_EQ(c_t_str(info, "uploader"),
                 std::string("DOVE Viaggi"));
        CHECK(c_t_seen_any("https://video.gazzetta.it/video-json/"
                           "5b7cd134-e2c1-11ea-89b3-b56dd0df2aa2"));
        CHECK_EQ(c_t_arr(info, "formats"), size_t(1));
        CHECK(!c_t_has(c_t_at(info, "formats", 0), "abr"));
    }

    // ---- RCSVarious via class data-config, empty formats ----
    {
        auto ctx = c_t_ctx();
        Value info = c_t_extract(
            "https://www.leitv.it/benessere/mal-di-testa/", ctx);
        CHECK_EQ(c_t_str(info, "id"),
                 std::string("leitv-0000125151"));
        CHECK_EQ(c_t_str(info, "display_id"),
                 std::string("mal-di-testa"));
        CHECK_EQ(c_t_str(info, "uploader"), std::string("leitv.it"));
        CHECK_EQ(c_t_arr(info, "formats"), size_t(0));
        CHECK(c_t_seen_any(
            "https://video.leitv.it/video-json/leitv-0000125151"));
    }

    // ---- RCSVarious via fragment-includes JSON ----
    {
        auto ctx = c_t_ctx();
        Value info = c_t_extract(
            "https://www.youreporter.it/fiume-sesia-3-ottobre-2020/",
            ctx);
        CHECK_EQ(c_t_str(info, "id"),
                 std::string("youreporter-0000332574"));
        CHECK_EQ(c_t_str(info, "display_id"),
                 std::string("fiume-sesia-3-ottobre-2020"));
        // Meta description from the original webpage.
        CHECK_EQ(c_t_str(info, "description"),
                 std::string("Fiume desc"));
        CHECK_EQ(c_t_str(info, "uploader"),
                 std::string("youreporter.it"));
        CHECK(c_t_seen_any("https://video.rcs.it/fragment-"
                           "includes/video-includes/abc.json"));
        CHECK_EQ(c_t_arr(info, "formats"), size_t(1));
        CHECK_EQ(c_t_num(c_t_at(info, "formats", 0), "abr"), 64);
    }

    // ---- RCS embed fallback (url_transparent) ----
    {
        auto ctx = c_t_ctx();
        Value info = c_t_extract(
            "https://video.corriere.it/cronaca/embed-page/slug-one",
            ctx);
        CHECK_EQ(c_t_str(info, "_type"),
                 std::string("url_transparent"));
        // Protocol-relative iframe skipped (upstream suitable()
        // rejects it); query stripped by _sanitize_url.
        CHECK_EQ(c_t_str(info, "url"),
                 std::string("https://video.gazzetta.it/video-embed/"
                             "gazzanet-mo05-0000260789"));
        CHECK_EQ(c_t_str(info, "ie_key"), std::string("RCSEmbeds"));
    }

    // ---- RCS no video data / unknown migration host ----
    {
        auto ctx = c_t_ctx();
        bool threw = false;
        try {
            c_t_extract("https://www.amica.it/video-post/saint-omer/",
                        ctx);
        } catch (const ExtractorError& e) {
            threw = c_t_contains(e.what(), "Video data not found");
        }
        CHECK(threw);
    }
    {
        auto ctx = c_t_ctx();
        CHECK_THROWS(c_t_extract(
            "https://video.rcs.it/video-embed/unknown-0000000001",
            ctx));
    }

    // ---- RCTIPlus episode ----
    {
        auto reg = c_t_registry();
        auto ctx = c_t_ctx();
        const std::string url =
            "https://www.rctiplus.com/programs/1259/kiko/episode/"
            "22124/untuk-lola";
        Value info = reg[3]->real_extract(url, ctx);
        CHECK_EQ(c_t_str(info, "id"), std::string("v_e22124"));
        CHECK_EQ(c_t_str(info, "title"), std::string("Untuk Lola"));
        CHECK_EQ(c_t_str(info, "display_id"),
                 std::string("untuk-lola"));
        CHECK_EQ(c_t_str(info, "description"),
                 std::string("Ep summary"));
        CHECK_EQ(c_t_num(info, "timestamp"), 1615978800);
        CHECK_EQ(c_t_num(info, "duration"), 1400);
        CHECK_EQ(c_t_arr(info, "categories"), size_t(1));
        CHECK_EQ(c_t_at(info, "categories", 0).as_string(),
                 std::string("Drama"));
        CHECK_EQ(c_t_num(info, "average_rating"), 4.5);
        CHECK_EQ(c_t_str(info, "series"),
                 std::string("Kiko : Untuk Lola"));
        CHECK_EQ(c_t_num(info, "season_number"), 1);
        CHECK_EQ(c_t_num(info, "episode_number"), 1);
        CHECK_EQ(c_t_str(info, "channel"), std::string("RCTI"));
        CHECK_EQ(c_t_str(info, "channel_id"), std::string("1"));
        CHECK_EQ(c_t_arr(info, "thumbnails"), size_t(2));
        CHECK_EQ(c_t_str(c_t_at(info, "thumbnails", 0), "id"),
                 std::string("portrait_image"));
        CHECK_EQ(c_t_str(c_t_at(info, "thumbnails", 0), "url"),
                 std::string("https://static.example.com/media/"
                             "2000/portrait.jpg"));
        CHECK_EQ(c_t_str(c_t_at(info, "thumbnails", 1), "url"),
                 std::string("https://static.example.com/media/"
                             "2000/landscape.jpg"));
        CHECK_EQ(c_t_arr(info, "formats"), size_t(2));
        CHECK(!c_t_has(c_t_at(info, "formats", 0), "http_headers"));
        CHECK(info.find("is_live") && !info.find("is_live")->as_bool());
        CHECK(info.find("was_live") &&
              !info.find("was_live")->as_bool());
        CHECK(!c_t_has(info, "live_status"));
        CHECK_EQ(c_t_num(info, "release_timestamp"), 50);
        // Visitor token fetched once, sent as Authorization;
        // appierid keeps the public prefix + random suffix.
        CHECK_EQ(c_t_seen_count("api/v1/visitor"), 1);
        CHECK(c_t_seen_any("h:Authorization=fixture-token"));
        CHECK(c_t_seen_any("/episode/22124/url?appierid=23984824_"));
        CHECK(c_t_seen_any("h:Referer=https://www.rctiplus.com/"));
        // Second extract on the same instance: token cached.
        Value again = reg[3]->real_extract(url, ctx);
        CHECK_EQ(c_t_str(again, "id"), std::string("v_e22124"));
        CHECK_EQ(c_t_seen_count("api/v1/visitor"), 1);
    }

    // ---- RCTIPlus clip: akamaized + Conviva ok ----
    {
        auto ctx = c_t_ctx();
        Value info = c_t_extract(
            "https://www.rctiplus.com/programs/316/x/clip/3921/"
            "make-a-wish",
            ctx);
        CHECK_EQ(c_t_str(info, "id"), std::string("v_c3921"));
        // title/name falsy -> content_name fallback.
        CHECK_EQ(c_t_str(info, "title"), std::string("Make A Wish"));
        CHECK_EQ(c_t_str(info, "channel_id"), std::string("4"));
        CHECK_EQ(c_t_arr(info, "thumbnails"), size_t(0));
        CHECK(c_t_seen_any("cws.conviva.com/0/wsg"));
        CHECK(c_t_seen_any("\"t\":\"CwsSessionHb\""));
        CHECK(c_t_seen_any(
            "\"url\":\"https://x.akamaized.net/rcti/master.m3u8\""));
        CHECK(c_warnings.empty());
        const Value& fmt = c_t_at(info, "formats", 0);
        const Value* headers = fmt.find("http_headers");
        CHECK(headers && headers->is_object());
        if (headers)
            CHECK_EQ(headers->get_string("Referer"),
                     std::string("https://www.rctiplus.com/"));
    }

    // ---- RCTIPlus missed-event: v2 API, Conviva warning ----
    {
        auto ctx = c_t_ctx();
        Value info = c_t_extract(
            "https://www.rctiplus.com/missed-event/2507/slug", ctx);
        CHECK_EQ(c_t_str(info, "id"), std::string("v_pe2507"));
        CHECK(info.find("was_live") && info.find("was_live")->as_bool());
        CHECK(info.find("is_live") && !info.find("is_live")->as_bool());
        CHECK(c_t_seen_any("/api/v2/missed-event/2507/url"));
        CHECK_EQ(c_warnings.size(), size_t(1));
        if (!c_warnings.empty())
            CHECK_EQ(c_warnings[0],
                     std::string("Conviva said: bad-session"));
    }

    // ---- RCTIPlus upcoming live-event ----
    {
        auto ctx = c_t_ctx();
        bool threw = false;
        try {
            c_t_extract(
                "https://www.rctiplus.com/live-event/2530/slug",
                ctx);
        } catch (const ExtractorError& e) {
            threw = e.expected &&
                    c_t_contains(e.what(),
                                 "This event will start at "
                                 "tomorrow.");
        }
        CHECK(threw);
    }
    {
        auto ctx = c_t_ctx(
            "", Value::object({{"ignore_no_formats_error",
                                Value(true)}}));
        Value info = c_t_extract(
            "https://www.rctiplus.com/live-event/2530/slug", ctx);
        CHECK_EQ(c_t_str(info, "live_status"),
                 std::string("is_upcoming"));
        CHECK(info.find("is_live") && !info.find("is_live")->as_bool());
        CHECK_EQ(c_warnings.size(), size_t(1));
    }

    // ---- RCTIPlus live TV event (cloudfront Referer) ----
    {
        auto ctx = c_t_ctx();
        Value info = c_t_extract(
            "https://www.rctiplus.com/live-event/1/rcti", ctx);
        CHECK_EQ(c_t_str(info, "id"), std::string("v_lt1"));
        CHECK(info.find("is_live") && info.find("is_live")->as_bool());
        CHECK(!c_t_has(info, "release_timestamp"));
        // meta absent -> default image_path.
        CHECK_EQ(c_t_str(c_t_at(info, "thumbnails", 0), "url"),
                 std::string("https://rstatic.akamaized.net/media/"
                             "2000/logo.png"));
        const Value* headers =
            c_t_at(info, "formats", 0).find("http_headers");
        CHECK(headers && headers->is_object());
        if (headers)
            CHECK_EQ(headers->get_string("Referer"),
                     std::string("https://www.rctiplus.com/"));
    }

    // ---- RCTIPlus API error / m3u8 failure / bad visitor ----
    {
        auto ctx = c_t_ctx();
        bool threw = false;
        try {
            c_t_extract(
                "https://www.rctiplus.com/episode/9999/nope", ctx);
        } catch (const ExtractorError& e) {
            threw = c_t_contains(e.what(),
                                 "RCTIPlus said: Video not found");
        }
        CHECK(threw);
    }
    {
        // 403 geo branch unreachable (no HTTP status): the m3u8
        // ExtractorError propagates (documented deviation).
        auto ctx = c_t_ctx();
        CHECK_THROWS(c_t_extract(
            "https://www.rctiplus.com/episode/4030/geo", ctx));
    }
    {
        auto ctx = c_t_ctx("bad-visitor");
        CHECK_THROWS(c_t_extract(
            "https://www.rctiplus.com/episode/22124/untuk-lola",
            ctx));
    }

    // ---- RCTIPlusSeries full (seasons+extras, clips 404) ----
    {
        auto ctx = c_t_ctx();
        Value info = c_t_extract(
            "https://www.rctiplus.com/programs/829/"
            "putri-untuk-pangeran",
            ctx);
        CHECK_EQ(c_t_str(info, "_type"), std::string("playlist"));
        CHECK_EQ(c_t_str(info, "id"), std::string("829"));
        CHECK_EQ(c_t_str(info, "title"),
                 std::string("Putri Untuk Pangeran"));
        CHECK_EQ(c_t_str(info, "description"),
                 std::string("Series summary"));
        CHECK_EQ(c_t_str(info, "display_id"),
                 std::string("putri-untuk-pangeran"));
        CHECK_EQ(c_t_num(info, "age_limit"), 17);
        CHECK_EQ(c_t_arr(info, "cast"), size_t(3));
        CHECK_EQ(c_t_at(info, "cast", 0).as_string(),
                 std::string("Verrel"));
        CHECK_EQ(c_t_at(info, "cast", 1).as_string(),
                 std::string("Creator"));
        CHECK_EQ(c_t_at(info, "cast", 2).as_string(),
                 std::string("Writer"));
        CHECK_EQ(c_t_arr(info, "tags"), size_t(1));
        CHECK_EQ(c_t_at(info, "tags", 0).as_string(),
                 std::string("drama"));
        CHECK_EQ(c_t_arr(info, "entries"), size_t(4));
        const Value& e0 = c_t_at(info, "entries", 0);
        CHECK_EQ(c_t_str(e0, "_type"), std::string("url"));
        CHECK_EQ(c_t_str(e0, "ie_key"), std::string("RCTIPlus"));
        CHECK_EQ(c_t_str(e0, "id"), std::string("v_e101"));
        CHECK_EQ(c_t_str(e0, "display_id"), std::string("ep-one"));
        CHECK_EQ(c_t_num(e0, "age_limit"), 17);
        CHECK_EQ(c_t_arr(e0, "cast"), size_t(3));
        CHECK_EQ(c_t_str(c_t_at(info, "entries", 1), "display_id"),
                 std::string("ep-two"));
        CHECK_EQ(c_t_str(c_t_at(info, "entries", 2), "display_id"),
                 std::string("ep-three"));
        CHECK(!c_t_has(c_t_at(info, "entries", 2), "id"));
        CHECK_EQ(c_t_str(c_t_at(info, "entries", 3), "display_id"),
                 std::string("extra-one"));
        // Pagination: page=0 probe, then pages 1..total_page.
        CHECK(c_t_seen_any("season=1&length=20&page=0"));
        CHECK(c_t_seen_any("season=1&length=20&page=2"));
        CHECK(c_t_seen_any("season=2&length=20&page=1"));
        CHECK(c_t_seen_any("/extra?content_id=0&length=20&page=1"));
        CHECK(c_t_seen_any("/clip?content_id=0&length=20&page=0"));
        CHECK_EQ(c_t_seen_count("api/v1/visitor"), 1);
    }

    // ---- RCTIPlusSeries type filter + warning ----
    {
        auto ctx = c_t_ctx();
        Value info = c_t_extract(
            "https://www.rctiplus.com/programs/615/inews-pagi/"
            "extras",
            ctx);
        CHECK_EQ(c_t_arr(info, "entries"), size_t(1));
        CHECK_EQ(c_t_str(c_t_at(info, "entries", 0), "display_id"),
                 std::string("news-extra"));
        CHECK(!c_t_has(info, "age_limit"));  // unknown code X
        CHECK_EQ(c_t_arr(info, "cast"), size_t(0));
        CHECK_EQ(c_t_arr(info, "tags"), size_t(0));
        CHECK(!c_t_seen_any("/program/615/season"));
        CHECK_EQ(c_warnings.size(), size_t(1));
        if (!c_warnings.empty())
            CHECK_EQ(c_warnings[0],
                     std::string("Only extras will be downloaded. "
                                 "To download everything from the "
                                 "series, remove \"/extras\" from "
                                 "the URL"));
    }

    // ---- RCTIPlusSeries seasons not found, empty lists ----
    {
        auto ctx = c_t_ctx();
        Value info = c_t_extract(
            "https://www.rctiplus.com/programs/700/no-season", ctx);
        CHECK_EQ(c_t_str(info, "title"), std::string("No Season"));
        CHECK(!c_t_has(info, "description"));
        CHECK_EQ(c_t_arr(info, "entries"), size_t(0));
    }

    // ---- RCTIPlusTV ----
    {
        auto ctx = c_t_ctx();
        Value info =
            c_t_extract("https://www.rctiplus.com/tv/rcti", ctx);
        CHECK_EQ(c_t_str(info, "_type"), std::string("url"));
        CHECK_EQ(c_t_str(info, "url"),
                 std::string("https://www.rctiplus.com/live-event/"
                             "1/rcti"));
        CHECK_EQ(c_t_str(info, "ie_key"), std::string("RCTIPlus"));
        // _real_initialize still ran upstream.
        CHECK_EQ(c_t_seen_count("api/v1/visitor"), 1);
    }
    {
        auto ctx = c_t_ctx();
        Value info =
            c_t_extract("https://www.rctiplus.com/live-event", ctx);
        CHECK_EQ(c_t_str(info, "url"),
                 std::string("https://www.rctiplus.com/"
                             "missed-event/2507/live-event"));
    }
    {
        auto ctx = c_t_ctx();
        CHECK_THROWS(
            c_t_extract("https://www.rctiplus.com/tv/inews", ctx));
    }
}


namespace ytdlp {
void register_lsm_mailru_mediasite_niconicochannelplus_panopto_rcs_rcti_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);
}

int main() {
    run_a_lsm_mailru_mediasite_tests();
    run_batch3b_tests();
    run_c_rcs_rcti_tests();
    std::vector<std::shared_ptr<InfoExtractor>> all;
    ytdlp::register_lsm_mailru_mediasite_niconicochannelplus_panopto_rcs_rcti_extractors(all);
    CHECK_EQ(all.size(), size_t(21));
    return test_finish("extractors_lsm_mailru_mediasite_niconicochannelplus_panopto_rcs_rcti");
}
