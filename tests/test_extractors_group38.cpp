// Tests for extractors_group38 (PolskieRadio + Rutube + Weverse).
// Canned fixtures only; no real site is contacted. Expected values
// from scripts/oracle_group38.py.
#include "extractors_group38.hpp"

#include "extractor_base.hpp"
#include "test_common.hpp"
#include "utils_errors.hpp"
#include <cmath>
#include <memory>
#include <string>
#include <vector>

// ===== polskie tests =====
// DRAFT tests for group38 polskieradio.py portion. Canned fixtures
// only; no real site is contacted. Fixtures/expected values mirror
// group38_draft_polskie_oracle.py.
//
// Coordinator: paste into tests/test_extractors_group38.cpp and call
// run_polskie_tests() from main(). The dispatch helper uses
// register_polskie_extractors() directly (declared below; in the
// merged tree it comes from the group38 header / registration).
// Standalone check used while drafting:
//   g++ -std=c++17 -DPOLSKIE_STANDALONE_MAIN -I<tree>/src -I<tree>/tests
//     group38_draft_polskie.cpp group38_draft_polskie_test.cpp
//     -L<tree>/build -lytdlp_cpp -lcrypto -o /tmp/test_polskie38



using namespace ytdlp;

// Declared in group38_draft_polskie.cpp (coordinator: group38 header).
namespace ytdlp {
void register_polskie_extractors(
    std::vector<std::shared_ptr<InfoExtractor>>& out);
}

static bool polskie_t_contains(const std::string& s,
                               const std::string& sub) {
    return s.find(sub) != std::string::npos;
}
static std::string polskie_t_str(const Value& v, const char* k) {
    const Value* p = v.find(k);
    return p && p->is_string() ? p->as_string() : std::string();
}
static double polskie_t_num(const Value& v, const char* k) {
    const Value* p = v.find(k);
    return p && p->is_number() ? p->as_number() : -1e18;
}
static size_t polskie_t_arr(const Value& v, const char* k) {
    const Value* p = v.find(k);
    return p && p->is_array() ? p->as_array().size() : 0;
}
static const Value& polskie_t_at(const Value& v, const char* k,
                                 size_t i) {
    return v.find(k)->as_array()[i];
}
static bool polskie_t_has(const Value& v, const char* k) {
    return v.find(k) != nullptr;
}
static bool polskie_t_any_format(const Value& v, const char* k,
                                 const std::string& sub) {
    const Value* f = v.find("formats");
    if (!f || !f->is_array()) return false;
    for (const auto& fmt : f->as_array()) {
        if (polskie_t_contains(polskie_t_str(fmt, k), sub))
            return true;
    }
    return false;
}

// Request logs for query/body/header assertions (reset by
// polskie_ctx()).
static std::vector<std::string> polskie_seen_urls;
static std::vector<std::string> polskie_seen_bodies;
static std::vector<std::string> polskie_seen_headers;

static const char* kPolskieMasterM3u8 =
    "#EXTM3U\n"
    "#EXT-X-STREAM-INF:BANDWIDTH=128000\n"
    "https://stream.example.com/pr3/high.m3u8\n"
    "#EXT-X-STREAM-INF:BANDWIDTH=64000\n"
    "https://stream.example.com/pr3/low.m3u8\n";
static const char* kPolskieMpdSingle =
    "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
    "<MPD xmlns=\"urn:mpeg:dash:schema:mpd:2011\" "
    "mediaPresentationDuration=\"PT100S\" type=\"static\">\n"
    "  <Period>\n"
    "    <AdaptationSet mimeType=\"audio/mp4\">\n"
    "      <Representation id=\"a1\" bandwidth=\"128000\" "
    "codecs=\"mp4a.40.2\">\n"
    "        <BaseURL>https://stream.example.com/pr3/full.mp4"
    "</BaseURL>\n"
    "      </Representation>\n"
    "    </AdaptationSet>\n"
    "  </Period>\n"
    "</MPD>";
static const char* kPolskieIsmAudio =
    "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
    "<SmoothStreamingMedia MajorVersion=\"2\" MinorVersion=\"0\" "
    "Duration=\"600000000\" TimeScale=\"10000000\">\n"
    "  <StreamIndex Type=\"audio\" "
    "Url=\"QualityLevels({bitrate})/Fragments(audio={start time})\" "
    "Name=\"audio\" Language=\"en\">\n"
    "    <QualityLevel Index=\"0\" Bitrate=\"128000\" FourCC=\"AACL\" "
    "SamplingRate=\"48000\" Channels=\"2\" "
    "CodecPrivateData=\"1190\"/>\n"
    "    <c t=\"0\" d=\"20000000\"/>\n"
    "    <c d=\"20000000\" r=\"1\"/>\n"
    "  </StreamIndex>\n"
    "</SmoothStreamingMedia>";

static ExtractContext polskie_ctx() {
    polskie_seen_urls.clear();
    polskie_seen_bodies.clear();
    polskie_seen_headers.clear();
    WebpageFetcher fetch = [](const FetchRequest& req)
        -> std::optional<FetchResult> {
        std::string u = req.url;
        for (const auto& [k, v] : req.query)
            u += (u.find('?') == std::string::npos ? "?" : "&") + k +
                 "=" + v;
        polskie_seen_urls.push_back(u);
        if (req.data) polskie_seen_bodies.push_back(*req.data);
        std::string hdrs = u;
        for (const auto& [k, v] : req.headers) hdrs += " " + k + "=" + v;
        polskie_seen_headers.push_back(hdrs);
        auto mk = [&](const char* c) { return FetchResult{c, u}; };
        auto mk_final = [&](const char* c, const char* final_url) {
            return FetchResult{c, final_url};
        };
        auto has = [&](const char* sub) {
            return polskie_t_contains(u, sub);
        };
        auto query = [&](const char* k) {
            auto it = req.query.find(k);
            return it == req.query.end() ? std::string() : it->second;
        };

        // --- player manifests / bundle / stations ---
        if (has("stream.example.com/pr3/playlist.m3u8"))
            return mk(kPolskieMasterM3u8);
        if (has("stream.example.com/pr3/manifest.f4m"))
            return mk(kPolskieMpdSingle);
        if (has("stream.example.com/pr3/Manifest"))
            return mk(kPolskieIsmAudio);
        if (has("player.polskieradio.pl/main.bundle.js"))
            return mk(R"J(var x=1;var r="anteny",a=[{"id":3,"url":"trojka","name":"Trójka","streamName":"PR3"},{"id":1,"url":"jedynka","name":"Jedynka"},{"id":4,"url":"czworka","streamName":"PR4"}]},y=2;)J");
        if (has("apipr.polskieradio.pl/api/stacje"))
            return mk(R"J([{"Name":"PR3","Streams":["//stream.example.com/pr3/playlist.m3u8","https://stream.example.com/pr3/manifest.f4m","https://stream.example.com/pr3/Manifest","https://stream.example.com/pr3/direct.mp3"]},{"Name":"PR4","Streams":["https://stream.example.com/pr4/direct.mp3"]},{"Name":"Other","Streams":["https://stream.example.com/other.mp3"]}])J");

        // --- audition lp3 API ---
        if (has("lp3test.polskieradio.pl/AudioArticle/"
                "GetListByCategoryId")) {
            if (query("categoryId") == "8906" && query("skip") == "0")
                return mk(R"J({"data":[{"id":101,"file":"https://static.prsa.pl/ep1.mp3","title":"Ep One","duration":"600","datePublic":"2024-01-02T03:04:05Z"},{"id":"102","file":"https://static.prsa.pl/ep2.mp3","title":"Ep Two","duration":61.9,"datePublic":"2024-01-02T03:04:05+01:00"}]})J");
            return mk(R"J({"data":[]})J");
        }
        if (has("lp3test.polskieradio.pl/Article/"
                "GetListByCategoryId")) {
            if (query("categoryId") == "8906" && query("skip") == "0")
                return mk(R"J({"data":[{"id":201,"url":"https://jedynka.polskieradio.pl/artykul/201","shortTitle":"Art One","description":{"lead":"Lead one"},"datePublic":"2024-01-03T00:00:00Z"}]})J");
            if (query("categoryId") == "8906")
                return mk(R"J({})J");
            if (query("categoryId") == "5102" && query("skip") == "0")
                return mk(R"J({"data":[{"id":301,"url":"https://jedynka.polskieradio.pl/artykul/301","shortTitle":"Art Only","description":{"lead":"Only lead"},"datePublic":"2024-01-04T00:00:00Z"}]})J");
            return mk(R"J({"data":[]})J");
        }

        // --- podcast API ---
        if (has("apipodcasts.polskieradio.pl/api/Podcasts/8/")) {
            if (has("page=2"))
                return mk(R"J({"id":8,"title":"Śniadanie w Trójce","description":"Podcast desc","announcer":"Beata Michniewicz","itemCount":12,"items":[{"guid":"aaaaaaaa-1111-2222-3333-444444444444","url":"https://static.prsa.pl/pod3.mp3","title":"Pod Three","description":"Third","length":180,"publishDate":"2024-02-03T04:05:06Z","image":"https://static.prsa.pl/pod3.jpg","podcastTitle":"Śniadanie w Trójce","fileSize":333}]})J");
            return mk(R"J({"id":8,"title":"Śniadanie w Trójce","description":"Podcast desc","announcer":"Beata Michniewicz","itemCount":12,"items":[{"guid":"6eafe403-cb8f-4756-b896-4455c3713c32","url":"https://static.prsa.pl/pod1.mp3","title":"Pod One","description":"First","length":2893,"publishDate":"2019-05-24T10:00:00Z","image":"https://static.prsa.pl/pod1.jpg","podcastTitle":"Śniadanie w Trójce","fileSize":"123456"},{"guid":"bbbbbbbb-1111-2222-3333-444444444444","url":"https://static.prsa.pl/pod2.mp3","title":"Pod Two","description":"Second","publishDate":"2024-02-02T00:00:00Z","image":"not-a-url","podcastTitle":"Śniadanie w Trójce"}]})J");
        }
        if (has("apipodcasts.polskieradio.pl/api/Podcasts/9/"))
            return mk(R"J({"id":9,"title":"Empty Podcast","description":"No items counted","announcer":"Nobody","itemCount":0,"items":[{"guid":"cccccccc-1111-2222-3333-444444444444","url":"https://static.prsa.pl/podx.mp3","title":"Uncounted"}]})J");
        if (has("apipodcasts.polskieradio.pl/api/audio")) {
            if (req.data && polskie_t_contains(
                                *req.data,
                                "6eafe403-cb8f-4756-b896-4455c3713c32"))
                return mk(R"J([{"guid":"6eafe403-cb8f-4756-b896-4455c3713c32","url":"https://static.prsa.pl/pod1.mp3","title":"Theresa May rezygnuje. Co dalej z brexitem?","description":"Single desc","length":2893,"publishDate":"2019-05-24T10:00:00Z","image":"https://static.prsa.pl/images/58649376-c8a0-4ba2-a714-78b383285f5f.jpg","podcastTitle":"Raport o stanie świata","fileSize":987654}])J");
            return mk(R"J([])J");
        }

        // --- category billennium tab POST ---
        if (has("TemplateBoxTabContent.aspx/GetTabContent")) {
            if (req.data &&
                polskie_t_contains(*req.data, "\"pageNumber\":2"))
                return mk(R"J({"d":{"Content":"<article class=\"x\"><a href=\"/10/4930/Artykul/3002\" title=\"Tab Two\">x</a></article>","PagerContent":"<div class=\"next\"><a onclick=\"TB_LoadTab(11, 22, 'audio', 33, 4930, 1, [1,2], 0, '', 'name', true, 8, 0, false, 3)\">Next</a></div>"}})J");
            return mk(R"J({"d":{"Content":"<article class=\"x\"><a href=\"/10/4930/Artykul/3003\" title=\"Tab Three\">x</a></article>","PagerContent":""}})J");
        }

        // --- legacy article pages ---
        if (has("polskieradio.pl/8/1111/Artykul/2222"))
            return mk_final("<html>redirected</html>",
                            "https://jedynka.polskieradio.pl/artykul/"
                            "2222");
        if (has("polskieradio.pl/8/2382/Artykul/2534482"))
            return mk(R"J(<html><head>
<meta property="og:title" content="  Żagaryści. Poezja jak spoiwo  ">
<meta property="og:description" content="Opis&nbsp;testowy">
<meta property="og:image" content="https://static.prsa.pl/images/legacy.jpg">
</head><body>
<span id="datetime2">20.06.2020 12:00</span>
<div class=" this-article ">
<div data-media="{"id":2516679,"file":"//static.prsa.pl/a.mp3","desc":"Tytu%C5%82%20jeden","length":"1430","provider":"audio"}"></div>
<div data-media="{"id":999,"file":"//static.prsa.pl/a.mp3","desc":"Duplicate","length":1,"provider":"audio"}"></div>
<div data-media="{"id":888,"file":"//static.prsa.pl/nodesc.mp3","length":2,"provider":"audio"}"></div>
<div data-media="{"id":"vid1","file":"https://static.prsa.pl/v.mp4","desc":"Video title","length":60,"provider":"video"}"></div>
<div data-media="{notjson}"></div>
<div data-media="{&quot;id&quot;:777,&quot;file&quot;:&quot;//static.prsa.pl/b.mp3&quot;,&quot;desc&quot;:&quot;Escaped%20title&quot;,&quot;length&quot;:30,&quot;provider&quot;:&quot;audio&quot;}"></div>
</div>
<div class="tags">tags</div>
</body></html>)J");
        if (has("polskieradio.pl/10/6071/Artykul/2610977"))
            return mk(R"J(<html><head>
<meta property="og:title" content="Pogłos 29 października godz. 23:01">
<meta property="og:description" content="Single desc">
<meta property="og:image" content="https://static.prsa.pl/images/single.jpg">
</head><body>
<span id="datetime2">29.10.2020 23:01</span>
<script>var p = {source: '//static.prsa.pl/record.mp3'};</script>
</body></html>)J");
        if (has("polskieradio.pl/8/3333/Artykul/4444"))
            return mk(R"J(<html><head><meta property="og:title" content="No Source"></head><body>nothing</body></html>)J");

        // --- new article pages (next.js) ---
        if (has("jedynka.polskieradio.pl/artykul/1587943"))
            return mk(R"J(<html><script id="__NEXT_DATA__" type="application/json">{"props":{"pageProps":{"data":{"articleData":{"title":"  Prof. Andrzej Nowak  ","lead":"  Article lead  ","attachments":[{"fileType":"Audio","file":"https://static.prsa.pl/7a85d429-5356-4def-a347-925e4ae7406b.mp3","fileName":"audycja.mp3","description":"  Załącznik jeden  "},{"fileType":"Video","file":"https://static.prsa.pl/aaaaaaaa-bbbb-cccc-dddd-eeeeeeeeeeee.mp4","fileName":"film.mp4","description":"Video"},{"fileType":"Audio","file":"https://static.prsa.pl/aaaaaaaa-bbbb-cccc-dddd-eeeeeeeeeeee","fileName":"bez-rozszerzenia","description":""},{"file":{"x":1}}]}}}}}</script></html>)J");
        if (has("trojka.polskieradio.pl/artykul/2589163"))
            return mk(R"J(<html><script id="__NEXT_DATA__" type="application/json">{"props":{"pageProps":{"post":{"title":"Czy wciąż otrzymujemy zdjęcia z sond Voyager?","lead":"Post lead","content":"<div data-media=\"{\"id\":2577880,\"file\":\"//static.prsa.pl/post.mp3\",\"desc\":\"Post%20title\",\"length\":321,\"provider\":\"audio\"}\"></div>"}}}}</script></html>)J");
        if (has("radiokierowcow.pl/artykul/2694529"))
            return mk(R"J(<html><script id="__NEXT_DATA__" type="application/json">{"props":{"pageProps":{"data":{"title":"Zielona fala reliktem przeszłości?","lead":"Data lead","attachments":[{"fileType":"Audio","file":"https://static.prsa.pl/12345678-1234-1234-1234-123456789abc.mp3","fileName":"zielona.mp3","description":"Zielona"}]}}}}</script></html>)J");
        if (has("jedynka.polskieradio.pl/artykul/5555"))
            return mk(R"J(<html><script id="__NEXT_DATA__" type="application/json">{"props":{"pageProps":{"data":{"articleData":{"title":"Empty Article","attachments":[]}}}}}</script></html>)J");
        if (has("jedynka.polskieradio.pl/artykul/6666"))
            return mk(R"J(<html><script id="__NEXT_DATA__" type="application/json">{"props":{"pageProps":{"data":{"articleData":{"title":"No UUID","lead":"x","attachments":[{"fileType":"Audio","file":"https://static.prsa.pl/no-uuid.mp3","fileName":"x.mp3","description":"x"}]}}}}}</script></html>)J");

        // --- audition pages (next.js) ---
        if (has("trojka.polskieradio.pl/audycja/8906"))
            return mk(R"J(<html><script id="__NEXT_DATA__" type="application/json">{"props":{"pageProps":{"data":{"details":{"name":"Trójka budzi","description":{"lead":"Audition lead"},"photo":"https://static.prsa.pl/images/audition.jpg"},"episodes":{"audios":[{"id":1}]},"articles":[{"id":2}]}}}}</script></html>)J");
        if (has("jedynka.polskieradio.pl/audycje/5102"))
            return mk(R"J(<html><script id="__NEXT_DATA__" type="application/json">{"props":{"pageProps":{"details":{"name":"Historia żywa","description":{"lead":"History lead"},"photo":"https://static.prsa.pl/images/history.jpg"},"articles":[{"id":3}]}}}</script></html>)J");
        if (has("jedynka.polskieradio.pl/audycje/9999"))
            return mk(R"J(<html><script id="__NEXT_DATA__" type="application/json">{"props":{"pageProps":{"data":{"details":{"name":"Empty Audition"},"episodes":{"audios":[]},"articles":[]}}}}</script></html>)J");

        // --- category pages ---
        if (has("polskieradio.pl/8/2385"))
            return mk_final("<html>redirected</html>",
                            "https://jedynka.polskieradio.pl/audycje/"
                            "2385");
        if (has("4143,Kierunek-Krakow?page=2"))
            return mk(R"J(<html><head><title>Kierunek Kraków - Jedynka - PolskieRadio.pl</title></head><body>
<article class="x"><a href="/8/2382/Artykul/2534484" title="Artykuł czwarty">x</a></article>
</body></html>)J");
        if (has("polskieradio.pl/37,RedakcjaKatolicka/4143"))
            return mk(R"J(<html><head><title>Kierunek Kraków - Jedynka - PolskieRadio.pl</title></head><body>
<article class="x"><a href="/8/2382/Artykul/2534482,Slug" title="Artykuł jeden">x</a></article>
<article class="x"><a href="https://www.polskieradio.pl/10/6071/Artykul/2610977" title="Artykuł drugi">x</a></article>
<article class="x"><a href="http://www.polskieradio.pl/8/2382/Artykul/2534483">x</a></article>
<span data-media={"file":"https://static.prsa.pl/cat.mp3","uid":12345,"length":321,"title":"Tytu%C5%82","desc":"Opis%20x"}></span>
<div class="next"><a href="/37,RedakcjaKatolicka/4143,Kierunek-Krakow?page=2">Next</a></div>
</body></html>)J");
        if (has("Krzysztof-Dziuba/Tag175458"))
            return mk(R"J(<html><head><title>Krzysztof Dziuba w PolskieRadio.pl </title></head><body>none</body></html>)J");
        if (has("polskieradio.pl/10/4930"))
            return mk(R"J(<html><head><title>Teraz K-pop! - Czwórka - PolskieRadio.pl</title></head><body>
<article class="x"><a href="/10/4930/Artykul/3001" title="Tab One">x</a></article>
<div class="next"><a onclick="TB_LoadTab(11, 22, 'audio', 33, 4930, 1, [1,2], 0, '', 'name', true, 8, 0, false, 2)">Next</a></div>
</body></html>)J");
        if (has("7376,nowa-mowa")) {
            if (req.data)
                return mk(R"J(<html><head><title>Nowa mowa - Dwójka - PolskieRadio.pl</title></head><body>
<article class="x"><a href="/8/7376/Artykul/4002" title="Postback Two">x</a></article>
<a onclick="__doPostBack('ctl00$Prev','Prev')" href="#">Prev</a>
</body></html>)J");
            return mk(R"J(<html><head><title>Nowa mowa - Dwójka - PolskieRadio.pl</title></head><body>
<input type="hidden" name="__VIEWSTATE" value="abc123">
<input type="hidden" name="__EVENTTARGET" value="old">
<article class="x"><a href="/8/7376/Artykul/4001" title="Postback One">x</a></article>
<a onclick="__doPostBack('ctl00$Next','Next')" href="#">Next</a>
</body></html>)J");
        }

        return std::nullopt;
    };
    return make_context(fetch, Value::object({}), nullptr, nullptr);
}

// First-suitable dispatch over the draft registration (coordinator:
// extract_url once merged). Pins registration order.
static std::string polskie_t_dispatch_key(const std::string& url) {
    std::vector<std::shared_ptr<InfoExtractor>> extractors;
    register_polskie_extractors(extractors);
    for (auto& e : extractors) {
        if (e->suitable(url)) return e->ie_key();
    }
    return "";
}
static Value polskie_t_extract(const std::string& url,
                               ExtractContext& ctx) {
    std::vector<std::shared_ptr<InfoExtractor>> extractors;
    register_polskie_extractors(extractors);
    for (auto& e : extractors) {
        if (e->suitable(url)) return e->real_extract(url, ctx);
    }
    throw UnsupportedError(url);
}
static int polskie_t_seen_count(const std::string& sub) {
    int n = 0;
    for (const auto& u : polskie_seen_urls) {
        if (polskie_t_contains(u, sub)) ++n;
    }
    return n;
}
static bool polskie_t_seen(const std::string& sub) {
    return polskie_t_seen_count(sub) > 0;
}
static bool polskie_t_body_contains(const std::string& sub) {
    for (const auto& b : polskie_seen_bodies) {
        if (polskie_t_contains(b, sub)) return true;
    }
    return false;
}
static bool polskie_t_header_contains(const std::string& url_sub,
                                      const std::string& hdr_sub) {
    for (const auto& h : polskie_seen_headers) {
        if (polskie_t_contains(h, url_sub) &&
            polskie_t_contains(h, hdr_sub))
            return true;
    }
    return false;
}

static void test_polskie_dispatch() {
    // Load-bearing: legacy must not dispatch to Category (upstream
    // suitable() exclusion; category pattern matches with id=2382).
    CHECK_EQ(polskie_t_dispatch_key(
                 "https://www.polskieradio.pl/8/2382/Artykul/2534482,"
                 "Zagarysci"),
             std::string("PolskieRadioLegacy"));
    CHECK_EQ(polskie_t_dispatch_key(
                 "https://polskieradio24.pl/130/4503/Artykul/2621876"),
             std::string("PolskieRadioLegacy"));
    CHECK_EQ(polskie_t_dispatch_key(
                 "https://www.polskieradio.pl/8/2382/artykul/2534482"),
             std::string("PolskieRadioLegacy"));
    CHECK_EQ(polskie_t_dispatch_key(
                 "https://jedynka.polskieradio.pl/artykul/1587943"),
             std::string("PolskieRadio"));
    CHECK_EQ(polskie_t_dispatch_key(
                 "https://radiokierowcow.pl/artykul/2694529"),
             std::string("PolskieRadio"));
    CHECK_EQ(polskie_t_dispatch_key(
                 "https://www.polskieradio24.pl/artykul/1234567"),
             std::string("PolskieRadio"));
    CHECK_EQ(polskie_t_dispatch_key(
                 "https://jedynka.polskieradio.pl/audycje/5102"),
             std::string("PolskieRadioAudition"));
    CHECK_EQ(polskie_t_dispatch_key(
                 "https://trojka.polskieradio.pl/audycja/8906"),
             std::string("PolskieRadioAudition"));
    CHECK_EQ(polskie_t_dispatch_key(
                 "http://www.polskieradio.pl/37,RedakcjaKatolicka/"
                 "4143,Kierunek-Krakow"),
             std::string("PolskieRadioCategory"));
    CHECK_EQ(polskie_t_dispatch_key(
                 "https://www.polskieradio.pl/8/2385"),
             std::string("PolskieRadioCategory"));
    CHECK_EQ(polskie_t_dispatch_key(
                 "https://www.polskieradio.pl/Krzysztof-Dziuba/"
                 "Tag175458"),
             std::string("PolskieRadioCategory"));
    CHECK_EQ(polskie_t_dispatch_key(
                 "https://player.polskieradio.pl/anteny/trojka"),
             std::string("PolskieRadioPlayer"));
    CHECK_EQ(polskie_t_dispatch_key(
                 "https://podcasty.polskieradio.pl/podcast/8/"),
             std::string("PolskieRadioPodcastList"));
    CHECK_EQ(polskie_t_dispatch_key(
                 "https://podcasty.polskieradio.pl/track/"
                 "6eafe403-cb8f-4756-b896-4455c3713c32"),
             std::string("PolskieRadioPodcast"));
    CHECK_EQ(polskie_t_dispatch_key("https://example.com/artykul/1"),
             std::string(""));
    std::vector<std::shared_ptr<InfoExtractor>> extractors;
    register_polskie_extractors(extractors);
    CHECK_EQ(extractors.size(), size_t(7));
    int not_working = 0;
    for (auto& e : extractors) {
        if (!e->working()) ++not_working;
    }
    CHECK_EQ(not_working, 0);
}

static void test_polskie_legacy() {
    {
        auto ctx = polskie_ctx();
        Value v = polskie_t_extract(
            "https://www.polskieradio.pl/8/2382/Artykul/2534482,"
            "Zagarysci-Poezja-jak-spoiwo",
            ctx);
        CHECK_EQ(polskie_t_str(v, "_type"), std::string("playlist"));
        CHECK_EQ(polskie_t_str(v, "id"), std::string("2534482"));
        CHECK_EQ(polskie_t_str(v, "title"),
                 std::string("Żagaryści. Poezja jak spoiwo"));
        // &nbsp; in og:description -> plain space.
        CHECK_EQ(polskie_t_str(v, "description"),
                 std::string("Opis testowy"));
        // duplicate file, missing desc and invalid JSON skipped:
        CHECK_EQ(polskie_t_arr(v, "entries"), size_t(3));
        const Value& e0 = polskie_t_at(v, "entries", 0);
        CHECK_EQ(polskie_t_str(e0, "id"), std::string("2516679"));
        CHECK_EQ(polskie_t_str(e0, "url"),
                 std::string("https://static.prsa.pl/a.mp3"));
        CHECK_EQ(polskie_t_str(e0, "title"),
                 std::string("Tytuł jeden"));
        CHECK_NEAR(polskie_t_num(e0, "duration"), 1430, 0.001);
        CHECK_NEAR(polskie_t_num(e0, "timestamp"), 1592654400,
                   0.001);
        CHECK_EQ(polskie_t_str(e0, "thumbnail"),
                 std::string(
                     "https://static.prsa.pl/images/legacy.jpg"));
        CHECK_EQ(polskie_t_str(e0, "vcodec"), std::string("none"));
        const Value& e1 = polskie_t_at(v, "entries", 1);
        CHECK_EQ(polskie_t_str(e1, "id"), std::string("vid1"));
        CHECK_EQ(polskie_t_str(e1, "title"),
                 std::string("Video title"));
        CHECK_NEAR(polskie_t_num(e1, "duration"), 60, 0.001);
        CHECK(!polskie_t_has(e1, "vcodec"));
        const Value& e2 = polskie_t_at(v, "entries", 2);
        CHECK_EQ(polskie_t_str(e2, "id"), std::string("777"));
        CHECK_EQ(polskie_t_str(e2, "url"),
                 std::string("https://static.prsa.pl/b.mp3"));
        CHECK_EQ(polskie_t_str(e2, "title"),
                 std::string("Escaped title"));
        CHECK_NEAR(polskie_t_num(e2, "duration"), 30, 0.001);
    }
    {
        // No this-article content -> single audition record.
        auto ctx = polskie_ctx();
        Value v = polskie_t_extract(
            "https://www.polskieradio.pl/10/6071/Artykul/2610977,"
            "Poglos",
            ctx);
        CHECK_EQ(polskie_t_str(v, "id"), std::string("2610977"));
        CHECK_EQ(polskie_t_str(v, "url"),
                 std::string("https://static.prsa.pl/record.mp3"));
        CHECK_EQ(polskie_t_str(v, "title"),
                 std::string("Pogłos 29 października godz. 23:01"));
        CHECK_EQ(polskie_t_str(v, "description"),
                 std::string("Single desc"));
        CHECK_NEAR(polskie_t_num(v, "timestamp"), 1604012460,
                   0.001);
        CHECK_EQ(polskie_t_str(v, "thumbnail"),
                 std::string(
                     "https://static.prsa.pl/images/single.jpg"));
        CHECK(!polskie_t_has(v, "entries"));
    }
    {
        // Redirect to the new frontend -> url_result.
        auto ctx = polskie_ctx();
        Value v = polskie_t_extract(
            "https://www.polskieradio.pl/8/1111/Artykul/2222", ctx);
        CHECK_EQ(polskie_t_str(v, "_type"), std::string("url"));
        CHECK_EQ(polskie_t_str(v, "url"),
                 std::string(
                     "https://jedynka.polskieradio.pl/artykul/2222"));
        CHECK_EQ(polskie_t_str(v, "ie_key"),
                 std::string("PolskieRadio"));
        CHECK_EQ(polskie_t_str(v, "id"), std::string("2222"));
    }
    {
        auto ctx = polskie_ctx();
        CHECK_THROWS(polskie_t_extract(
            "https://www.polskieradio.pl/8/3333/Artykul/4444", ctx));
    }
}

static void test_polskie_article() {
    {
        // data.articleData + attachments (Audio only).
        auto ctx = polskie_ctx();
        Value v = polskie_t_extract(
            "https://jedynka.polskieradio.pl/artykul/1587943", ctx);
        CHECK_EQ(polskie_t_str(v, "_type"), std::string("playlist"));
        CHECK_EQ(polskie_t_str(v, "id"), std::string("1587943"));
        CHECK_EQ(polskie_t_str(v, "title"),
                 std::string("Prof. Andrzej Nowak"));
        CHECK_EQ(polskie_t_str(v, "description"),
                 std::string("Article lead"));
        CHECK_EQ(polskie_t_arr(v, "entries"), size_t(2));
        const Value& e0 = polskie_t_at(v, "entries", 0);
        CHECK_EQ(polskie_t_str(e0, "id"),
                 std::string(
                     "7a85d429-5356-4def-a347-925e4ae7406b"));
        CHECK_EQ(polskie_t_str(e0, "ext"), std::string("mp3"));
        CHECK_EQ(polskie_t_str(e0, "title"),
                 std::string("Załącznik jeden"));
        CHECK_EQ(polskie_t_str(e0, "url"),
                 std::string("https://static.prsa.pl/"
                             "7a85d429-5356-4def-a347-925e4ae7406b."
                             "mp3"));
        const Value& e1 = polskie_t_at(v, "entries", 1);
        CHECK_EQ(polskie_t_str(e1, "id"),
                 std::string(
                     "aaaaaaaa-bbbb-cccc-dddd-eeeeeeeeeeee"));
        // determine_ext('bez-rozszerzenia') -> unknown_video;
        // empty description -> article title.
        CHECK_EQ(polskie_t_str(e1, "ext"),
                 std::string("unknown_video"));
        CHECK_EQ(polskie_t_str(e1, "title"),
                 std::string("Prof. Andrzej Nowak"));
    }
    {
        // post + legacy html players in content.
        auto ctx = polskie_ctx();
        Value v = polskie_t_extract(
            "https://trojka.polskieradio.pl/artykul/2589163,Czy-wciaz",
            ctx);
        CHECK_EQ(polskie_t_str(v, "id"), std::string("2589163"));
        CHECK_EQ(polskie_t_str(v, "description"),
                 std::string("Post lead"));
        CHECK_EQ(polskie_t_arr(v, "entries"), size_t(1));
        const Value& e0 = polskie_t_at(v, "entries", 0);
        CHECK_EQ(polskie_t_str(e0, "id"), std::string("2577880"));
        CHECK_EQ(polskie_t_str(e0, "url"),
                 std::string("https://static.prsa.pl/post.mp3"));
        CHECK_EQ(polskie_t_str(e0, "title"),
                 std::string("Post title"));
        CHECK_NEAR(polskie_t_num(e0, "duration"), 321, 0.001);
        CHECK_EQ(polskie_t_str(e0, "vcodec"), std::string("none"));
    }
    {
        // data directly (no articleData wrapper).
        auto ctx = polskie_ctx();
        Value v = polskie_t_extract(
            "https://radiokierowcow.pl/artykul/2694529", ctx);
        CHECK_EQ(polskie_t_str(v, "title"),
                 std::string("Zielona fala reliktem przeszłości?"));
        CHECK_EQ(polskie_t_arr(v, "entries"), size_t(1));
        CHECK_EQ(polskie_t_str(polskie_t_at(v, "entries", 0), "ext"),
                 std::string("mp3"));
    }
    {
        // Empty attachments and no content -> empty playlist.
        auto ctx = polskie_ctx();
        Value v = polskie_t_extract(
            "https://jedynka.polskieradio.pl/artykul/5555", ctx);
        CHECK_EQ(polskie_t_str(v, "title"),
                 std::string("Empty Article"));
        CHECK_EQ(polskie_t_arr(v, "entries"), size_t(0));
        CHECK(!polskie_t_has(v, "description"));
    }
    {
        // Attachment file without a uuid -> fatal entry id search.
        auto ctx = polskie_ctx();
        CHECK_THROWS(polskie_t_extract(
            "https://jedynka.polskieradio.pl/artykul/6666", ctx));
    }
}

static void test_polskie_audition() {
    {
        // Both episodes and articles; episodes first, eager pages
        // until an empty/missing data page.
        auto ctx = polskie_ctx();
        Value v = polskie_t_extract(
            "https://trojka.polskieradio.pl/audycja/8906", ctx);
        CHECK_EQ(polskie_t_str(v, "_type"), std::string("playlist"));
        CHECK_EQ(polskie_t_str(v, "id"), std::string("8906"));
        CHECK_EQ(polskie_t_str(v, "title"),
                 std::string("Trójka budzi"));
        CHECK_EQ(polskie_t_str(v, "description"),
                 std::string("Audition lead"));
        CHECK_EQ(polskie_t_str(v, "thumbnail"),
                 std::string(
                     "https://static.prsa.pl/images/audition.jpg"));
        CHECK_EQ(polskie_t_arr(v, "entries"), size_t(3));
        const Value& e0 = polskie_t_at(v, "entries", 0);
        CHECK_EQ(polskie_t_str(e0, "id"), std::string("101"));
        CHECK_EQ(polskie_t_str(e0, "url"),
                 std::string("https://static.prsa.pl/ep1.mp3"));
        CHECK_EQ(polskie_t_str(e0, "title"), std::string("Ep One"));
        CHECK_NEAR(polskie_t_num(e0, "duration"), 600, 0.001);
        CHECK_NEAR(polskie_t_num(e0, "timestamp"), 1704164645,
                   0.001);
        const Value& e1 = polskie_t_at(v, "entries", 1);
        CHECK_EQ(polskie_t_str(e1, "id"), std::string("102"));
        CHECK_NEAR(polskie_t_num(e1, "duration"), 61, 0.001);
        CHECK_NEAR(polskie_t_num(e1, "timestamp"), 1704161045,
                   0.001);
        const Value& e2 = polskie_t_at(v, "entries", 2);
        CHECK_EQ(polskie_t_str(e2, "_type"),
                 std::string("url_transparent"));
        CHECK_EQ(polskie_t_str(e2, "id"), std::string("201"));
        CHECK_EQ(polskie_t_str(e2, "url"),
                 std::string(
                     "https://jedynka.polskieradio.pl/artykul/201"));
        CHECK_EQ(polskie_t_str(e2, "title"), std::string("Art One"));
        CHECK_EQ(polskie_t_str(e2, "description"),
                 std::string("Lead one"));
        CHECK_NEAR(polskie_t_num(e2, "timestamp"), 1704240000,
                   0.001);
        // skip is the page index; PageSize 10 episodes / 9 articles.
        CHECK(polskie_t_seen("AudioArticle/GetListByCategoryId?"
                             "PageSize=10&categoryId=8906&format=400&"
                             "skip=0"));
        CHECK(polskie_t_seen("AudioArticle/GetListByCategoryId?"
                             "PageSize=10&categoryId=8906&format=400&"
                             "skip=1"));
        CHECK(polskie_t_seen("Article/GetListByCategoryId?"
                             "PageSize=9&categoryId=8906&format=400&"
                             "skip=1"));
        // Placeholder API key, never the upstream literal.
        CHECK(polskie_t_header_contains(
            "lp3test.polskieradio.pl",
            "x-api-key=PLACEHOLDER_LP3_API_KEY"));
    }
    {
        // Articles only, pageProps without a data wrapper.
        auto ctx = polskie_ctx();
        Value v = polskie_t_extract(
            "https://jedynka.polskieradio.pl/audycje/5102", ctx);
        CHECK_EQ(polskie_t_str(v, "title"),
                 std::string("Historia żywa"));
        CHECK_EQ(polskie_t_str(v, "thumbnail"),
                 std::string(
                     "https://static.prsa.pl/images/history.jpg"));
        CHECK_EQ(polskie_t_arr(v, "entries"), size_t(1));
        CHECK_EQ(polskie_t_str(polskie_t_at(v, "entries", 0), "id"),
                 std::string("301"));
        CHECK_EQ(polskie_t_seen_count("AudioArticle"), 0);
        CHECK_EQ(polskie_t_seen_count("Article/GetListByCategoryId"),
                 2);
    }
    {
        // Neither episodes nor articles -> no lp3 calls.
        auto ctx = polskie_ctx();
        Value v = polskie_t_extract(
            "https://jedynka.polskieradio.pl/audycje/9999", ctx);
        CHECK_EQ(polskie_t_str(v, "title"),
                 std::string("Empty Audition"));
        CHECK_EQ(polskie_t_arr(v, "entries"), size_t(0));
        CHECK_EQ(polskie_t_seen_count("lp3test"), 0);
        CHECK(!polskie_t_has(v, "thumbnail"));
    }
}

static void test_polskie_category() {
    {
        // Plain next-link pagination + article/span entries.
        auto ctx = polskie_ctx();
        Value v = polskie_t_extract(
            "http://www.polskieradio.pl/37,RedakcjaKatolicka/4143,"
            "Kierunek-Krakow",
            ctx);
        CHECK_EQ(polskie_t_str(v, "_type"), std::string("playlist"));
        CHECK_EQ(polskie_t_str(v, "id"), std::string("4143"));
        CHECK_EQ(polskie_t_str(v, "title"),
                 std::string("Kierunek Kraków"));
        CHECK_EQ(polskie_t_arr(v, "entries"), size_t(5));
        const Value& e0 = polskie_t_at(v, "entries", 0);
        CHECK_EQ(polskie_t_str(e0, "_type"), std::string("url"));
        CHECK_EQ(polskie_t_str(e0, "ie_key"),
                 std::string("PolskieRadioLegacy"));
        CHECK_EQ(polskie_t_str(e0, "id"), std::string("2534482"));
        CHECK_EQ(polskie_t_str(e0, "url"),
                 std::string("http://www.polskieradio.pl/8/2382/"
                             "Artykul/2534482,Slug"));
        CHECK_EQ(polskie_t_str(e0, "title"),
                 std::string("Artykuł jeden"));
        const Value& e1 = polskie_t_at(v, "entries", 1);
        CHECK_EQ(polskie_t_str(e1, "id"), std::string("2610977"));
        CHECK_EQ(polskie_t_str(e1, "title"),
                 std::string("Artykuł drugi"));
        const Value& e2 = polskie_t_at(v, "entries", 2);
        CHECK_EQ(polskie_t_str(e2, "id"), std::string("2534483"));
        CHECK_EQ(polskie_t_str(e2, "url"),
                 std::string("http://www.polskieradio.pl/8/2382/"
                             "Artykul/2534483"));
        CHECK(!polskie_t_has(e2, "title"));
        const Value& e3 = polskie_t_at(v, "entries", 3);
        CHECK_EQ(polskie_t_str(e3, "url"),
                 std::string("https://static.prsa.pl/cat.mp3"));
        CHECK_NEAR(polskie_t_num(e3, "id"), 12345, 0.001);
        CHECK_NEAR(polskie_t_num(e3, "duration"), 321, 0.001);
        CHECK_EQ(polskie_t_str(e3, "title"), std::string("Tytuł"));
        CHECK_EQ(polskie_t_str(e3, "description"),
                 std::string("Opis x"));
        const Value& e4 = polskie_t_at(v, "entries", 4);
        CHECK_EQ(polskie_t_str(e4, "id"), std::string("2534484"));
        CHECK_EQ(polskie_t_str(e4, "title"),
                 std::string("Artykuł czwarty"));
        CHECK(polskie_t_seen("4143,Kierunek-Krakow?page=2"));
    }
    {
        // Tag category, 'w PolskieRadio.pl' title form, no entries.
        auto ctx = polskie_ctx();
        Value v = polskie_t_extract(
            "https://www.polskieradio.pl/Krzysztof-Dziuba/Tag175458",
            ctx);
        CHECK_EQ(polskie_t_str(v, "id"), std::string("175458"));
        CHECK_EQ(polskie_t_str(v, "title"),
                 std::string("Krzysztof Dziuba"));
        CHECK_EQ(polskie_t_arr(v, "entries"), size_t(0));
    }
    {
        // Redirect to the new audition frontend.
        auto ctx = polskie_ctx();
        Value v = polskie_t_extract(
            "https://www.polskieradio.pl/8/2385", ctx);
        CHECK_EQ(polskie_t_str(v, "_type"), std::string("url"));
        CHECK_EQ(polskie_t_str(v, "url"),
                 std::string(
                     "https://jedynka.polskieradio.pl/audycje/2385"));
        CHECK_EQ(polskie_t_str(v, "ie_key"),
                 std::string("PolskieRadioAudition"));
        CHECK_EQ(polskie_t_str(v, "id"), std::string("2385"));
    }
    {
        // Billennium tabs: TB_LoadTab params zipped into the POST.
        auto ctx = polskie_ctx();
        Value v = polskie_t_extract(
            "https://www.polskieradio.pl/10/4930", ctx);
        CHECK_EQ(polskie_t_str(v, "id"), std::string("4930"));
        CHECK_EQ(polskie_t_str(v, "title"),
                 std::string("Teraz K-pop!"));
        CHECK_EQ(polskie_t_arr(v, "entries"), size_t(3));
        CHECK_EQ(polskie_t_str(polskie_t_at(v, "entries", 0), "id"),
                 std::string("3001"));
        CHECK_EQ(polskie_t_str(polskie_t_at(v, "entries", 1), "id"),
                 std::string("3002"));
        CHECK_EQ(polskie_t_str(polskie_t_at(v, "entries", 2), "id"),
                 std::string("3003"));
        CHECK_EQ(polskie_t_seen_count("GetTabContent"), 2);
        CHECK(polskie_t_body_contains("\"boxInstanceId\":11"));
        CHECK(polskie_t_body_contains("\"tabId\":22"));
        CHECK(polskie_t_body_contains("\"categoryType\":\"audio\""));
        CHECK(polskie_t_body_contains("\"categoryId\":4930"));
        CHECK(polskie_t_body_contains("\"subjectIds\":[1,2]"));
        CHECK(polskie_t_body_contains("\"name\":\"name\""));
        CHECK(polskie_t_body_contains(
            "\"openArticlesInParentTemplate\":true"));
        CHECK(polskie_t_body_contains("\"pageNumber\":2"));
        CHECK(polskie_t_body_contains("\"pageNumber\":3"));
        CHECK(polskie_t_header_contains(
            "GetTabContent", "content-type=application/json"));
    }
    {
        // Post-back pagination with hidden inputs.
        auto ctx = polskie_ctx();
        Value v = polskie_t_extract(
            "https://www.polskieradio.pl/8,dwojka/7376,nowa-mowa",
            ctx);
        CHECK_EQ(polskie_t_str(v, "id"), std::string("7376"));
        CHECK_EQ(polskie_t_str(v, "title"), std::string("Nowa mowa"));
        CHECK_EQ(polskie_t_arr(v, "entries"), size_t(2));
        CHECK_EQ(polskie_t_str(polskie_t_at(v, "entries", 0), "id"),
                 std::string("4001"));
        CHECK_EQ(polskie_t_str(polskie_t_at(v, "entries", 1), "id"),
                 std::string("4002"));
        CHECK(polskie_t_body_contains("__VIEWSTATE=abc123"));
        CHECK(polskie_t_body_contains("__EVENTTARGET=ctl00%24Next"));
        CHECK(polskie_t_body_contains("__EVENTARGUMENT=Next"));
        CHECK(!polskie_t_body_contains("__EVENTTARGET=old"));
    }
}

static void test_polskie_player() {
    {
        auto ctx = polskie_ctx();
        Value v = polskie_t_extract(
            "https://player.polskieradio.pl/anteny/trojka", ctx);
        CHECK_EQ(polskie_t_str(v, "id"), std::string("3"));
        CHECK_EQ(polskie_t_str(v, "title"), std::string("Trójka"));
        CHECK_EQ(polskie_t_str(v, "display_id"),
                 std::string("trojka"));
        CHECK_EQ(polskie_t_str(v, "thumbnail"),
                 std::string("https://player.polskieradio.pl/"
                             "images/trojka-color-logo.png"));
        CHECK(v.find("is_live") && v.find("is_live")->as_bool());
        // m3u8 master (2) + manifest.f4m via mpd (1) + ISM
        // Manifest (1) + direct (1).
        CHECK_EQ(polskie_t_arr(v, "formats"), size_t(5));
        CHECK(polskie_t_any_format(v, "url", "pr3/high.m3u8"));
        CHECK(polskie_t_any_format(v, "url", "pr3/low.m3u8"));
        CHECK(polskie_t_any_format(v, "url", "pr3/full.mp4"));
        CHECK(polskie_t_any_format(v, "format_id", "audio-128"));
        const Value& last = polskie_t_at(v, "formats", 4);
        CHECK_EQ(polskie_t_str(last, "url"),
                 std::string(
                     "https://stream.example.com/pr3/direct.mp3"));
        CHECK(!polskie_t_has(last, "ext"));
        CHECK(polskie_t_header_contains("apipr.polskieradio.pl",
                                        "Accept=application/json"));
        CHECK(polskie_t_header_contains(
            "apipr.polskieradio.pl",
            "Referer=https://player.polskieradio.pl/anteny/trojka"));
        CHECK(polskie_t_header_contains(
            "apipr.polskieradio.pl",
            "Origin=https://player.polskieradio.pl"));
    }
    {
        // No name -> title falls back to streamName.
        auto ctx = polskie_ctx();
        Value v = polskie_t_extract(
            "https://player.polskieradio.pl/anteny/czworka", ctx);
        CHECK_EQ(polskie_t_str(v, "id"), std::string("4"));
        CHECK_EQ(polskie_t_str(v, "title"), std::string("PR4"));
        CHECK_EQ(polskie_t_arr(v, "formats"), size_t(1));
        CHECK_EQ(polskie_t_str(v, "thumbnail"),
                 std::string("https://player.polskieradio.pl/"
                             "images/czworka-color-logo.png"));
    }
    {
        auto ctx = polskie_ctx();
        CHECK_THROWS(polskie_t_extract(
            "https://player.polskieradio.pl/anteny/brak", ctx));
    }
    {
        // Channel exists, station list has no match.
        auto ctx = polskie_ctx();
        CHECK_THROWS(polskie_t_extract(
            "https://player.polskieradio.pl/anteny/jedynka", ctx));
    }
}

static void test_polskie_podcast() {
    {
        // ceil(12/10) = 2 pages, eager.
        auto ctx = polskie_ctx();
        Value v = polskie_t_extract(
            "https://podcasty.polskieradio.pl/podcast/8/", ctx);
        CHECK_EQ(polskie_t_str(v, "_type"), std::string("playlist"));
        CHECK_EQ(polskie_t_str(v, "id"), std::string("8"));
        CHECK_EQ(polskie_t_str(v, "title"),
                 std::string("Śniadanie w Trójce"));
        CHECK_EQ(polskie_t_str(v, "description"),
                 std::string("Podcast desc"));
        CHECK_EQ(polskie_t_str(v, "uploader"),
                 std::string("Beata Michniewicz"));
        CHECK_EQ(polskie_t_arr(v, "entries"), size_t(3));
        const Value& e0 = polskie_t_at(v, "entries", 0);
        CHECK_EQ(polskie_t_str(e0, "id"),
                 std::string(
                     "6eafe403-cb8f-4756-b896-4455c3713c32"));
        CHECK_EQ(polskie_t_str(e0, "title"), std::string("Pod One"));
        CHECK_EQ(polskie_t_str(e0, "episode"),
                 std::string("Pod One"));
        CHECK_EQ(polskie_t_str(e0, "series"),
                 std::string("Śniadanie w Trójce"));
        CHECK_EQ(polskie_t_str(e0, "description"),
                 std::string("First"));
        CHECK_NEAR(polskie_t_num(e0, "duration"), 2893, 0.001);
        CHECK_NEAR(polskie_t_num(e0, "timestamp"), 1558692000,
                   0.001);
        CHECK_EQ(polskie_t_str(e0, "thumbnail"),
                 std::string("https://static.prsa.pl/pod1.jpg"));
        CHECK_EQ(polskie_t_arr(e0, "formats"), size_t(1));
        const Value& f0 = polskie_t_at(e0, "formats", 0);
        CHECK_EQ(polskie_t_str(f0, "url"),
                 std::string("https://static.prsa.pl/pod1.mp3"));
        CHECK_NEAR(polskie_t_num(f0, "filesize"), 123456, 0.001);
        const Value& e1 = polskie_t_at(v, "entries", 1);
        CHECK(!polskie_t_has(e1, "duration"));
        // url_or_none('not-a-url') -> thumbnail dropped.
        CHECK(!polskie_t_has(e1, "thumbnail"));
        CHECK(!polskie_t_has(polskie_t_at(e1, "formats", 0),
                             "filesize"));
        CHECK_EQ(polskie_t_str(polskie_t_at(v, "entries", 2),
                               "title"),
                 std::string("Pod Three"));
        CHECK(polskie_t_seen("Podcasts/8/?pageSize=10&page=1"));
        CHECK(polskie_t_seen("Podcasts/8/?pageSize=10&page=2"));
        CHECK_EQ(polskie_t_seen_count("Podcasts/8/"), 2);
    }
    {
        // itemCount=0 -> InAdvancePagedList length 0, items unused.
        auto ctx = polskie_ctx();
        Value v = polskie_t_extract(
            "https://podcasty.polskieradio.pl/podcast/9/", ctx);
        CHECK_EQ(polskie_t_str(v, "title"),
                 std::string("Empty Podcast"));
        CHECK_EQ(polskie_t_arr(v, "entries"), size_t(0));
        CHECK_EQ(polskie_t_seen_count("Podcasts/9/"), 1);
    }
    {
        auto ctx = polskie_ctx();
        Value v = polskie_t_extract(
            "https://podcasty.polskieradio.pl/track/"
            "6eafe403-cb8f-4756-b896-4455c3713c32",
            ctx);
        CHECK_EQ(polskie_t_str(v, "id"),
                 std::string(
                     "6eafe403-cb8f-4756-b896-4455c3713c32"));
        CHECK_EQ(polskie_t_str(v, "title"),
                 std::string(
                     "Theresa May rezygnuje. Co dalej z brexitem?"));
        CHECK_EQ(polskie_t_str(v, "episode"),
                 std::string(
                     "Theresa May rezygnuje. Co dalej z brexitem?"));
        CHECK_EQ(polskie_t_str(v, "series"),
                 std::string("Raport o stanie świata"));
        CHECK_NEAR(polskie_t_num(v, "duration"), 2893, 0.001);
        CHECK_EQ(polskie_t_str(v, "thumbnail"),
                 std::string("https://static.prsa.pl/images/"
                             "58649376-c8a0-4ba2-a714-78b383285f5f."
                             "jpg"));
        CHECK_NEAR(polskie_t_num(polskie_t_at(v, "formats", 0),
                                 "filesize"),
                   987654, 0.001);
        CHECK(polskie_t_body_contains(
            "{\"guids\":[\"6eafe403-cb8f-4756-b896-"
            "4455c3713c32\"]}"));
        CHECK(polskie_t_header_contains(
            "apipodcasts.polskieradio.pl/api/audio",
            "Content-Type=application/json"));
    }
    {
        auto ctx = polskie_ctx();
        CHECK_THROWS(polskie_t_extract(
            "https://podcasty.polskieradio.pl/track/"
            "11111111-2222-3333-4444-555555555555",
            ctx));
    }
}

void run_polskie_tests() {
    test_polskie_dispatch();
    test_polskie_legacy();
    test_polskie_article();
    test_polskie_audition();
    test_polskie_category();
    test_polskie_player();
    test_polskie_podcast();
}

// ===== rutube tests =====
// DRAFT tests for group38 rutube.py portion. Canned fixtures only;
// no real site is contacted. Fixtures/expected values mirror
// group38_draft_rutube_oracle.py.
//
// Coordinator: paste into tests/test_extractors_group38.cpp, call
// run_rutube_tests() from main(), and (once
// register_rutube_extractors is merged into the group38
// registration) optionally switch rutube_t_extract() to
// extract_url(); the dispatch checks below pin the load-bearing
// Rutube-before-RutubeEmbed order either way. Standalone check
// used while drafting:
//   g++ -std=c++17 -DRUTUBE38_STANDALONE_MAIN -I<tree>/src
//     -I<tree>/tests group38_draft_rutube.cpp
//     group38_draft_rutube_test.cpp -L<tree>/build -lytdlp_cpp
//     -lcrypto -o /tmp/test_rutube38



namespace ytdlp {
// Declared in group38_draft_rutube.cpp (coordinator: group38 header).
void register_rutube_extractors(
    std::vector<std::shared_ptr<InfoExtractor>>& out);
}  // namespace ytdlp

using namespace ytdlp;

static bool rutube_t_contains(const std::string& s,
                              const std::string& sub) {
    return s.find(sub) != std::string::npos;
}
static bool rutube_t_has(const Value& v, const char* k) {
    return v.find(k) != nullptr;
}
static std::string rutube_t_str(const Value& v, const char* k) {
    const Value* p = v.find(k);
    return p && p->is_string() ? p->as_string() : std::string();
}
static double rutube_t_num(const Value& v, const char* k) {
    const Value* p = v.find(k);
    return p && p->is_number() ? p->as_number() : -1e18;
}
static bool rutube_t_bool(const Value& v, const char* k) {
    const Value* p = v.find(k);
    return p && p->is_bool() && p->as_bool();
}
static size_t rutube_t_arr(const Value& v, const char* k) {
    const Value* p = v.find(k);
    return p && p->is_array() ? p->as_array().size() : 0;
}
static const Value& rutube_t_at(const Value& v, const char* k,
                                size_t i) {
    return v.find(k)->as_array()[i];
}

// Request log for query/template assertions (reset by rutube_ctx()).
static std::vector<std::string> rutube_seen_urls;

static const char* kRutubeMasterM3u8 =
    "#EXTM3U\n"
    "#EXT-X-STREAM-INF:BANDWIDTH=4000000,RESOLUTION=1920x1080\n"
    "https://cdn.example.com/v1080.m3u8\n"
    "#EXT-X-STREAM-INF:BANDWIDTH=2000000,RESOLUTION=1280x720\n"
    "https://cdn.example.com/v720.m3u8\n";
static const char* kRutubeSingleM3u8 =
    "#EXTM3U\n"
    "#EXT-X-STREAM-INF:BANDWIDTH=1000000,RESOLUTION=640x360\n"
    "https://cdn.example.com/live360.m3u8\n";
static const char* kRutubeF4m =
    "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
    "<manifest xmlns=\"http://ns.adobe.com/f4m/1.0\">\n"
    "  <baseURL>https://cdn.example.com/vod/</baseURL>\n"
    "  <mimeType>video/mp4</mimeType>\n"
    "  <media bitrate=\"800\" width=\"640\" height=\"360\" "
    "url=\"low.mp4\"/>\n"
    "  <media bitrate=\"2500\" width=\"1280\" height=\"720\" "
    "url=\"https://other.example.com/high.mp4\"/>\n"
    "</manifest>";

static ExtractContext rutube_ctx() {
    rutube_seen_urls.clear();
    WebpageFetcher fetch = [](const FetchRequest& req)
        -> std::optional<FetchResult> {
        std::string u = req.url;
        for (const auto& [k, v] : req.query)
            u += (u.find('?') == std::string::npos ? "?" : "&") + k +
                 "=" + v;
        rutube_seen_urls.push_back(u);
        auto mk = [&](const char* c) { return FetchResult{c, u}; };
        auto has = [&](const char* sub) {
            return rutube_t_contains(u, sub);
        };

        // --- manifests ---
        if (has("cdn.example.com/balancer/master.m3u8"))
            return mk(kRutubeMasterM3u8);
        if (has("cdn.example.com/live/stream.m3u8") ||
            has("cdn.example.com/embed/master.m3u8"))
            return mk(kRutubeSingleM3u8);
        if (has("cdn.example.com/movie.f4m")) return mk(kRutubeF4m);

        // --- Rutube main video ---
        if (has("api/video/3eac3b4561676c17df9132a9a1e62e3e/"))
            return mk(R"J({"id":"3eac3b4561676c17df9132a9a1e62e3e","title":"Kangaroo title","description":"Intro line\n00:00 Intro\n00:30 Middle\n","thumbnail_url":"https://pic.example.com/thumb.jpg","duration":81,"author":{"id":29790,"name":"NTDRussian"},"category":{"name":"News"},"created_ts":"2013-10-16T17:13:22+00:00","is_adult":false,"hits":12345,"comments_count":67,"is_livestream":false})J");
        if (has("api/play/options/3eac3b4561676c17df9132a9a1e62e3e/"))
            return mk(R"J({"video_balancer":{"default":"https://cdn.example.com/balancer/master.m3u8","hds":"https://cdn.example.com/movie.f4m","mp4":"https://cdn.example.com/plain.mp4","bad":123},"live_streams":{"hls":[{"url":"https://cdn.example.com/live/stream.m3u8"},{"url":"/relative.m3u8"},{"url":123},{}]},"captions":[{"code":"en","file":"https://cdn.example.com/subs/en.vtt","langTitle":"English"},{"file":"https://cdn.example.com/subs/ru.vtt","langTitle":"Russian"},{"code":"","file":"https://cdn.example.com/subs/ru2.vtt"},{"code":"fr","file":"/rel.vtt","langTitle":"French"},{"code":"de","langTitle":"German"}]})J");

        // --- adult / sparse video (id falls back to URL id) ---
        if (has("api/video/aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa/"))
            return mk(R"J({"title":"Adult title","is_adult":true,"hits":"42","created_ts":123,"is_livestream":"yes"})J");
        if (has("api/play/options/aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa/"))
            return mk(R"J({"video_balancer":{"mp4":"https://cdn.example.com/adult.mp4"}})J");

        // --- blocked options (with / without language title) ---
        if (has("api/video/bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb/") ||
            has("api/video/dddddddddddddddddddddddddddddddd/"))
            return mk(R"J({"id":"x","title":"Blocked title"})J");
        if (has("api/play/options/bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb/"))
            return mk(R"J({"detail":{"type":"blocking_rule","languages":[{"title":"Blocked in your region"}]}})J");
        if (has("api/play/options/dddddddddddddddddddddddddddddddd/"))
            return mk(R"J({"detail":{"type":"blocking_rule","languages":[]}})J");

        // --- missing title / missing balancer ---
        if (has("api/video/cccccccccccccccccccccccccccccccc/"))
            return mk(R"J({"id":"cccccccccccccccccccccccccccccccc"})J");
        if (has("api/video/eeeeeeeeeeeeeeeeeeeeeeeeeeeeeeee/"))
            return mk(R"J({"id":"eeeeeeeeeeeeeeeeeeeeeeeeeeeeeeee","title":"No balancer"})J");
        if (has("api/play/options/eeeeeeeeeeeeeeeeeeeeeeeeeeeeeeee/"))
            return mk(R"J({"captions":[]})J");

        // --- RutubeEmbed ---
        if (has("api/play/options/6722881/"))
            return mk(R"J({"effective_video":"a10e53b86e8f349080f718582ce4c661","video_balancer":{"default":"https://cdn.example.com/embed/master.m3u8"},"captions":[{"code":"ru","file":"https://cdn.example.com/subs/embed-ru.vtt","langTitle":"Russian"}]})J");
        if (has("api/video/a10e53b86e8f349080f718582ce4c661/"))
            return mk(R"J({"id":"a10e53b86e8f349080f718582ce4c661","title":"Embed title","duration":1395,"author":{"id":"297833","name":"subziro89"},"created_ts":"2013-12-23T20:29:42+00:00","is_adult":false})J");
        if (has("api/play/options/9999/"))
            return mk(R"J({"video_balancer":{}})J");

        // --- RutubeTags (2 pages; bad entries skipped) ---
        if (has("api/tags/video/1800/") && has("page=2"))
            return mk(R"J({"results":[{"id":"22222222222222222222222222222222","video_url":"https://rutube.ru/video/22222222222222222222222222222222/","duration":10}],"has_next":false,"next":null})J");
        if (has("api/tags/video/1800/"))
            return mk(R"J({"results":[{"id":"11111111111111111111111111111111","title":"Tag one","description":"d","duration":60,"author":{"id":7,"name":"Tagger"},"category":{"name":"Cats"},"created_ts":"2024-01-02T03:04:05+00:00","is_adult":true,"hits":5,"comments_count":1,"is_livestream":true,"video_url":"https://rutube.ru/video/11111111111111111111111111111111/"},{"id":"33333333333333333333333333333333","title":"Relative URL","video_url":"/video/3333/"},{"title":"No id","video_url":"https://rutube.ru/video/44444444444444444444444444444444/"}],"has_next":true,"next":"https://rutube.ru/api/tags/video/1800/?page=2&format=json"})J");

        // --- RutubeMovie ---
        if (has("api/metainfo/tv/555/video"))
            return mk(R"J({"results":[{"id":"55555555555555555555555555555555","title":"Episode 1","video_url":"https://rutube.ru/video/55555555555555555555555555555555/"}],"has_next":false,"next":null})J");
        if (has("api/metainfo/tv/555/"))
            return mk(R"J({"name":"Movie Name"})J");
        if (has("api/metainfo/tv/556/video"))
            return mk(R"J({"results":[],"has_next":false,"next":null})J");
        if (has("api/metainfo/tv/556/")) return mk(R"J({})J");

        // --- RutubePerson (has_next but no next -> stops) ---
        if (has("api/video/person/313878/"))
            return mk(R"J({"results":[{"id":"66666666666666666666666666666666","title":"Person one","video_url":"https://rutube.ru/video/66666666666666666666666666666666/"}],"has_next":true,"next":null})J");

        // --- RutubePlaylist ---
        if (has("api/playlist/custom/308547/videos"))
            return mk(R"J({"results":[{"id":"77777777777777777777777777777777","title":"PL one","video_url":"https://rutube.ru/video/77777777777777777777777777777777/"},{"id":"88888888888888888888888888888888","title":"PL two","video_url":"https://rutube.ru/video/88888888888888888888888888888888/"}],"has_next":false,"next":null})J");
        if (has("api/playlist/custom/111/videos"))
            return mk(R"J({"results":null,"has_next":false,"next":null})J");

        // --- RutubeChannel numeric sections ---
        if (has("api/video/person/639184/"))
            return mk(R"J({"results":[{"id":"99999999999999999999999999999999","title":"Channel one","video_url":"https://rutube.ru/video/99999999999999999999999999999999/"}],"has_next":false,"next":null})J");
        if (has("api/video/person/25902603/"))
            return mk(R"J({"results":[{"id":"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaab","title":"Short one","video_url":"https://rutube.ru/video/aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaab/"}],"has_next":false,"next":null})J");
        if (has("api/video/person/25902604/"))
            return mk(R"J({"results":[],"has_next":false,"next":null})J");
        if (has("api/video/person/23704195/"))
            return mk(R"J({"results":[{"id":"bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbc","title":"Slug one","video_url":"https://rutube.ru/video/bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbc/"}],"has_next":false,"next":null})J");

        // --- RutubeChannel slug pages ---
        if (has("rutube.ru/u/rutube"))
            return mk(R"J(<html><script>window.reduxState = {"api":{"queries":{"otherQuery":{"data":{"channel_id":111}},"channelIdBySlug({\"slug\":\"rutube\"})":{"data":{"channel_id":23704195}}}}}; </script></html>)J");
        if (has("rutube.ru/u/nobody"))
            return mk(R"J(<html><script>window.reduxState = {"api":{"queries":{}}};</script></html>)J");

        return std::nullopt;
    };
    return make_context(fetch, Value::object({}), nullptr, nullptr);
}

// First-suitable dispatch over the draft registration (coordinator:
// extract_url once merged). Pins registration order.
static std::string rutube_t_dispatch_key(const std::string& url) {
    std::vector<std::shared_ptr<InfoExtractor>> extractors;
    register_rutube_extractors(extractors);
    for (auto& e : extractors) {
        if (e->suitable(url)) return e->ie_key();
    }
    return "";
}
static Value rutube_t_extract(const std::string& url,
                              ExtractContext& ctx) {
    std::vector<std::shared_ptr<InfoExtractor>> extractors;
    register_rutube_extractors(extractors);
    for (auto& e : extractors) {
        if (e->suitable(url)) return e->real_extract(url, ctx);
    }
    throw UnsupportedError(url);
}
static bool rutube_t_seen(const std::string& sub) {
    for (const auto& u : rutube_seen_urls) {
        if (rutube_t_contains(u, sub)) return true;
    }
    return false;
}
static std::string rutube_t_throw_msg(const std::string& url,
                                      ExtractContext& ctx) {
    try {
        (void)rutube_t_extract(url, ctx);
    } catch (const std::exception& e) {
        return e.what();
    }
    return "";
}

static void test_rutube_dispatch() {
    CHECK_EQ(rutube_t_dispatch_key(
                 "https://rutube.ru/video/"
                 "3eac3b4561676c17df9132a9a1e62e3e/"),
             std::string("Rutube"));
    CHECK_EQ(rutube_t_dispatch_key(
                 "https://rutube.ru/live/video/"
                 "c58f502c7bb34a8fcdd976b221fca292/"),
             std::string("Rutube"));
    CHECK_EQ(rutube_t_dispatch_key(
                 "https://rutube.ru/video/private/"
                 "884fb55f07a97ab673c7d654553e0f48/?p=token"),
             std::string("Rutube"));
    CHECK_EQ(rutube_t_dispatch_key(
                 "https://rutube.ru/live/video/private/"
                 "c58f502c7bb34a8fcdd976b221fca292/"),
             std::string("Rutube"));
    CHECK_EQ(rutube_t_dispatch_key(
                 "https://rutube.ru/play/embed/"
                 "a10e53b86e8f349080f718582ce4c661"),
             std::string("Rutube"));
    CHECK_EQ(rutube_t_dispatch_key(
                 "https://rutube.ru/embed/"
                 "a10e53b86e8f349080f718582ce4c661"),
             std::string("Rutube"));
    // Load-bearing order: 32-digit play/embed id matches both
    // Rutube and RutubeEmbed; Rutube is registered first.
    CHECK_EQ(rutube_t_dispatch_key(
                 "https://rutube.ru/play/embed/"
                 "12345678901234567890123456789012/"),
             std::string("Rutube"));
    CHECK_EQ(rutube_t_dispatch_key(
                 "https://rutube.ru/video/embed/6722881?vk_puid37="),
             std::string("RutubeEmbed"));
    CHECK_EQ(rutube_t_dispatch_key(
                 "https://rutube.ru/play/embed/8083783"),
             std::string("RutubeEmbed"));
    CHECK_EQ(rutube_t_dispatch_key("https://rutube.ru/tags/video/1800/"),
             std::string("RutubeTags"));
    CHECK_EQ(rutube_t_dispatch_key(
                 "https://rutube.ru/metainfo/tv/12345/"),
             std::string("RutubeMovie"));
    CHECK_EQ(rutube_t_dispatch_key(
                 "https://rutube.ru/video/person/313878/"),
             std::string("RutubePerson"));
    CHECK_EQ(rutube_t_dispatch_key("https://rutube.ru/plst/308547/"),
             std::string("RutubePlaylist"));
    CHECK_EQ(rutube_t_dispatch_key(
                 "https://rutube.ru/channel/639184/videos/"),
             std::string("RutubeChannel"));
    CHECK_EQ(rutube_t_dispatch_key(
                 "https://rutube.ru/channel/25902603/shorts/"),
             std::string("RutubeChannel"));
    CHECK_EQ(rutube_t_dispatch_key("https://rutube.ru/channel/25902603/"),
             std::string("RutubeChannel"));
    CHECK_EQ(rutube_t_dispatch_key(
                 "https://rutube.ru/u/rutube/videos/"),
             std::string("RutubeChannel"));
    CHECK_EQ(rutube_t_dispatch_key(
                 "https://rutube.ru/channel/123/playlists/"),
             std::string("RutubeChannel"));
    CHECK_EQ(rutube_t_dispatch_key("https://rutube.ru/video/short/"),
             std::string(""));
    CHECK_EQ(rutube_t_dispatch_key("https://example.com/video/"
                                   "3eac3b4561676c17df9132a9a1e62e3e/"),
             std::string(""));
}

static void test_rutube_video() {
    auto ctx = rutube_ctx();
    Value v = rutube_t_extract(
        "https://rutube.ru/video/3eac3b4561676c17df9132a9a1e62e3e/"
        "?p=privtoken&pl_id=4252",
        ctx);
    CHECK_EQ(rutube_t_str(v, "id"),
             std::string("3eac3b4561676c17df9132a9a1e62e3e"));
    CHECK_EQ(rutube_t_str(v, "title"), std::string("Kangaroo title"));
    CHECK(rutube_t_contains(rutube_t_str(v, "description"),
                            "00:30 Middle"));
    CHECK_EQ(rutube_t_str(v, "thumbnail"),
             std::string("https://pic.example.com/thumb.jpg"));
    CHECK_NEAR(rutube_t_num(v, "duration"), 81, 0.5);
    CHECK_EQ(rutube_t_str(v, "uploader"), std::string("NTDRussian"));
    CHECK_EQ(rutube_t_str(v, "uploader_id"), std::string("29790"));
    CHECK_NEAR(rutube_t_num(v, "timestamp"), 1381943602, 0.5);
    CHECK_EQ(rutube_t_arr(v, "categories"), size_t(1));
    CHECK_EQ(rutube_t_at(v, "categories", 0).as_string(),
             std::string("News"));
    CHECK_NEAR(rutube_t_num(v, "age_limit"), 0, 0.5);
    CHECK_NEAR(rutube_t_num(v, "view_count"), 12345, 0.5);
    CHECK_NEAR(rutube_t_num(v, "comment_count"), 67, 0.5);
    CHECK(rutube_t_has(v, "is_live"));
    CHECK(!rutube_t_bool(v, "is_live"));
    // Chapters from description.
    CHECK_EQ(rutube_t_arr(v, "chapters"), size_t(2));
    CHECK_NEAR(rutube_t_num(rutube_t_at(v, "chapters", 0),
                            "start_time"),
               0, 0.5);
    CHECK_EQ(rutube_t_str(rutube_t_at(v, "chapters", 0), "title"),
             std::string("Intro"));
    CHECK_NEAR(rutube_t_num(rutube_t_at(v, "chapters", 1),
                            "start_time"),
               30, 0.5);
    CHECK_EQ(rutube_t_str(rutube_t_at(v, "chapters", 1), "title"),
             std::string("Middle"));
    // Formats: m3u8 x2 + f4m x2 + plain + live hls x1 (non-string
    // balancer entry and bad live urls skipped).
    CHECK_EQ(rutube_t_arr(v, "formats"), size_t(6));
    const Value& f0 = rutube_t_at(v, "formats", 0);
    CHECK_EQ(rutube_t_str(f0, "url"),
             std::string("https://cdn.example.com/v1080.m3u8"));
    CHECK_EQ(rutube_t_str(f0, "ext"), std::string("mp4"));
    CHECK(rutube_t_contains(rutube_t_str(f0, "format_id"), "default"));
    CHECK_NEAR(rutube_t_num(f0, "height"), 1080, 0.5);
    const Value& f2 = rutube_t_at(v, "formats", 2);
    CHECK_EQ(rutube_t_str(f2, "format_id"), std::string("hds-800"));
    CHECK_EQ(rutube_t_str(f2, "url"),
             std::string("https://cdn.example.com/vod//low.mp4"));
    CHECK_NEAR(rutube_t_num(f2, "tbr"), 800, 0.5);
    const Value& f4 = rutube_t_at(v, "formats", 4);
    CHECK_EQ(rutube_t_str(f4, "url"),
             std::string("https://cdn.example.com/plain.mp4"));
    CHECK_EQ(rutube_t_str(f4, "format_id"), std::string("mp4"));
    const Value& f5 = rutube_t_at(v, "formats", 5);
    CHECK_EQ(rutube_t_str(f5, "url"),
             std::string("https://cdn.example.com/live360.m3u8"));
    CHECK(rutube_t_contains(rutube_t_str(f5, "format_id"), "hls"));
    // Subtitles from captions (subs_list_to_dict lang='ru').
    const Value* subs = v.find("subtitles");
    CHECK(subs && subs->is_object());
    CHECK(subs && subs->find("en") &&
          subs->find("en")->as_array().size() == 1);
    CHECK(subs && subs->find("ru") &&
          subs->find("ru")->as_array().size() == 2);
    CHECK(subs && !subs->find("fr"));
    CHECK(subs && !subs->find("de"));
    if (subs && subs->find("en")) {
        const Value& en = subs->find("en")->as_array()[0];
        CHECK_EQ(rutube_t_str(en, "url"),
                 std::string("https://cdn.example.com/subs/en.vtt"));
        CHECK_EQ(rutube_t_str(en, "name"), std::string("English"));
        CHECK(!rutube_t_has(en, "id"));
    }
    if (subs && subs->find("ru")) {
        CHECK_EQ(rutube_t_str(subs->find("ru")->as_array()[0], "name"),
                 std::string("Russian"));
        CHECK(!rutube_t_has(subs->find("ru")->as_array()[1], "name"));
    }
    // Query forwarding (private token + format/no_404 injection).
    CHECK(rutube_t_seen(
        "api/video/3eac3b4561676c17df9132a9a1e62e3e/"));
    CHECK(rutube_t_seen("p=privtoken"));
    CHECK(rutube_t_seen("pl_id=4252"));
    CHECK(rutube_t_seen("format=json"));
    CHECK(rutube_t_seen("no_404=true"));
}

static void test_rutube_sparse_and_errors() {
    {
        auto ctx = rutube_ctx();
        Value v = rutube_t_extract(
            "https://rutube.ru/video/"
            "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa/",
            ctx);
        CHECK_EQ(rutube_t_str(v, "id"),
                 std::string("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"));
        CHECK_NEAR(rutube_t_num(v, "age_limit"), 18, 0.5);
        CHECK_NEAR(rutube_t_num(v, "view_count"), 42, 0.5);
        CHECK(!rutube_t_has(v, "duration"));
        CHECK(!rutube_t_has(v, "chapters"));
        CHECK(!rutube_t_has(v, "uploader"));
        CHECK(!rutube_t_has(v, "uploader_id"));
        CHECK(!rutube_t_has(v, "timestamp"));
        CHECK(!rutube_t_has(v, "categories"));
        CHECK(!rutube_t_has(v, "is_live"));
        CHECK(!rutube_t_has(v, "comment_count"));
        CHECK_EQ(rutube_t_arr(v, "formats"), size_t(1));
        const Value* subs = v.find("subtitles");
        CHECK(subs && subs->is_object() && subs->as_object().empty());
    }
    {
        auto ctx = rutube_ctx();
        std::string msg = rutube_t_throw_msg(
            "https://rutube.ru/video/"
            "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb/",
            ctx);
        CHECK_EQ(msg, std::string("Blocked in your region"));
    }
    {
        auto ctx = rutube_ctx();
        std::string msg = rutube_t_throw_msg(
            "https://rutube.ru/video/"
            "dddddddddddddddddddddddddddddddd/",
            ctx);
        CHECK_EQ(msg,
                 std::string("Request is blocked for unknown reasons"));
    }
    {
        auto ctx = rutube_ctx();
        CHECK_THROWS(rutube_t_extract(
            "https://rutube.ru/video/"
            "cccccccccccccccccccccccccccccccc/",
            ctx));
    }
    {
        auto ctx = rutube_ctx();
        CHECK_THROWS(rutube_t_extract(
            "https://rutube.ru/video/"
            "eeeeeeeeeeeeeeeeeeeeeeeeeeeeeeee/",
            ctx));
    }
}

static void test_rutube_embed() {
    {
        auto ctx = rutube_ctx();
        Value v = rutube_t_extract(
            "https://rutube.ru/video/embed/6722881?p=embedtoken", ctx);
        CHECK_EQ(rutube_t_str(v, "id"),
                 std::string("a10e53b86e8f349080f718582ce4c661"));
        CHECK_EQ(rutube_t_str(v, "extractor_key"),
                 std::string("Rutube"));
        CHECK_EQ(rutube_t_str(v, "title"), std::string("Embed title"));
        CHECK_NEAR(rutube_t_num(v, "duration"), 1395, 0.5);
        CHECK_EQ(rutube_t_str(v, "uploader_id"), std::string("297833"));
        CHECK_NEAR(rutube_t_num(v, "timestamp"), 1387830582, 0.5);
        CHECK_NEAR(rutube_t_num(v, "age_limit"), 0, 0.5);
        CHECK_EQ(rutube_t_arr(v, "chapters"), size_t(0));
        CHECK_EQ(rutube_t_arr(v, "formats"), size_t(1));
        const Value* subs = v.find("subtitles");
        CHECK(subs && subs->find("ru") &&
              subs->find("ru")->as_array().size() == 1);
        CHECK(rutube_t_seen("api/play/options/6722881/"));
        CHECK(rutube_t_seen("p=embedtoken"));
        CHECK(rutube_t_seen(
            "api/video/a10e53b86e8f349080f718582ce4c661/"));
    }
    {
        auto ctx = rutube_ctx();
        CHECK_THROWS(rutube_t_extract(
            "https://rutube.ru/play/embed/9999", ctx));
    }
}

static void test_rutube_playlists() {
    // Tags: eager 2-page pagination via next/has_next.
    {
        auto ctx = rutube_ctx();
        Value v = rutube_t_extract("https://rutube.ru/tags/video/1800/",
                                   ctx);
        CHECK_EQ(rutube_t_str(v, "_type"), std::string("playlist"));
        CHECK_EQ(rutube_t_str(v, "id"), std::string("1800"));
        CHECK(!rutube_t_has(v, "title"));
        // Relative video_url and id-less entries skipped.
        CHECK_EQ(rutube_t_arr(v, "entries"), size_t(2));
        const Value& e0 = rutube_t_at(v, "entries", 0);
        CHECK_EQ(rutube_t_str(e0, "_type"), std::string("url"));
        CHECK_EQ(rutube_t_str(e0, "ie_key"), std::string("Rutube"));
        CHECK_EQ(rutube_t_str(e0, "url"),
                 std::string("https://rutube.ru/video/"
                             "11111111111111111111111111111111/"));
        CHECK_EQ(rutube_t_str(e0, "title"), std::string("Tag one"));
        CHECK_NEAR(rutube_t_num(e0, "age_limit"), 18, 0.5);
        CHECK(rutube_t_bool(e0, "is_live"));
        CHECK_EQ(rutube_t_str(e0, "uploader_id"), std::string("7"));
        CHECK_NEAR(rutube_t_num(e0, "timestamp"), 1704164645, 0.5);
        const Value& e1 = rutube_t_at(v, "entries", 1);
        CHECK_EQ(rutube_t_str(e1, "id"),
                 std::string("22222222222222222222222222222222"));
        CHECK(!rutube_t_has(e1, "title"));  // require_title=False
        CHECK(rutube_t_seen("api/tags/video/1800/?page=1&format=json"));
        CHECK(rutube_t_seen("api/tags/video/1800/?page=2&format=json"));
    }
    // Movie: name becomes playlist title.
    {
        auto ctx = rutube_ctx();
        Value v = rutube_t_extract("https://rutube.ru/metainfo/tv/555/",
                                   ctx);
        CHECK_EQ(rutube_t_str(v, "id"), std::string("555"));
        CHECK_EQ(rutube_t_str(v, "title"), std::string("Movie Name"));
        CHECK_EQ(rutube_t_arr(v, "entries"), size_t(1));
        CHECK_EQ(rutube_t_str(rutube_t_at(v, "entries", 0), "title"),
                 std::string("Episode 1"));
        CHECK(rutube_t_seen("api/metainfo/tv/555/?format=json"));
        CHECK(rutube_t_seen(
            "api/metainfo/tv/555/video?page=1&format=json"));
    }
    {
        auto ctx = rutube_ctx();
        Value v = rutube_t_extract("https://rutube.ru/metainfo/tv/556/",
                                   ctx);
        CHECK_EQ(rutube_t_str(v, "id"), std::string("556"));
        CHECK(!rutube_t_has(v, "title"));
        CHECK_EQ(rutube_t_arr(v, "entries"), size_t(0));
    }
    // Person.
    {
        auto ctx = rutube_ctx();
        Value v = rutube_t_extract(
            "https://rutube.ru/video/person/313878/", ctx);
        CHECK_EQ(rutube_t_str(v, "id"), std::string("313878"));
        CHECK_EQ(rutube_t_arr(v, "entries"), size_t(1));
        CHECK(rutube_t_seen(
            "api/video/person/313878/?page=1&format=json"));
        CHECK(!rutube_t_seen("page=2"));  // next=null stops paging
    }
    // Playlist.
    {
        auto ctx = rutube_ctx();
        Value v =
            rutube_t_extract("https://rutube.ru/plst/308547/", ctx);
        CHECK_EQ(rutube_t_str(v, "id"), std::string("308547"));
        CHECK_EQ(rutube_t_arr(v, "entries"), size_t(2));
        CHECK(rutube_t_seen(
            "api/playlist/custom/308547/videos?page=1&format=json"));
    }
    {
        auto ctx = rutube_ctx();
        Value v = rutube_t_extract("https://rutube.ru/plst/111/", ctx);
        CHECK_EQ(rutube_t_str(v, "id"), std::string("111"));
        CHECK_EQ(rutube_t_arr(v, "entries"), size_t(0));
    }
}

static void test_rutube_channel() {
    {
        auto ctx = rutube_ctx();
        Value v = rutube_t_extract(
            "https://rutube.ru/channel/639184/videos/", ctx);
        CHECK_EQ(rutube_t_str(v, "id"), std::string("639184_videos"));
        CHECK_EQ(rutube_t_arr(v, "entries"), size_t(1));
        CHECK(rutube_t_seen(
            "api/video/person/639184/?page=1&format=json"
            "&origin__type=rtb,rst,ifrm,rspa"));
    }
    {
        auto ctx = rutube_ctx();
        Value v = rutube_t_extract(
            "https://rutube.ru/channel/25902603/shorts/", ctx);
        CHECK_EQ(rutube_t_str(v, "id"),
                 std::string("25902603_shorts"));
        CHECK_EQ(rutube_t_arr(v, "entries"), size_t(1));
        CHECK(rutube_t_seen("origin__type=rshorts"));
    }
    {
        auto ctx = rutube_ctx();
        Value v =
            rutube_t_extract("https://rutube.ru/channel/25902604/", ctx);
        CHECK_EQ(rutube_t_str(v, "id"), std::string("25902604"));
        CHECK_EQ(rutube_t_arr(v, "entries"), size_t(0));
        CHECK(rutube_t_seen(
            "api/video/person/25902604/?page=1&format=json"
            "&origin__type="));
    }
    {
        // Slug resolved via window.reduxState channelIdBySlug query.
        auto ctx = rutube_ctx();
        Value v =
            rutube_t_extract("https://rutube.ru/u/rutube/videos/", ctx);
        CHECK_EQ(rutube_t_str(v, "id"),
                 std::string("23704195_videos"));
        CHECK_EQ(rutube_t_arr(v, "entries"), size_t(1));
        CHECK_EQ(rutube_t_str(rutube_t_at(v, "entries", 0), "title"),
                 std::string("Slug one"));
        CHECK(rutube_t_seen("api/video/person/23704195/"));
        CHECK(rutube_t_seen("origin__type=rtb,rst,ifrm,rspa"));
    }
    {
        auto ctx = rutube_ctx();
        CHECK_THROWS(
            rutube_t_extract("https://rutube.ru/u/nobody/", ctx));
    }
    {
        // playlists section is UnsupportedError upstream, no fetch.
        auto ctx = rutube_ctx();
        CHECK_THROWS(rutube_t_extract(
            "https://rutube.ru/channel/123/playlists/", ctx));
        CHECK(rutube_seen_urls.empty());
    }
}

void run_rutube_tests() {
    test_rutube_dispatch();
    test_rutube_video();
    test_rutube_sparse_and_errors();
    test_rutube_embed();
    test_rutube_playlists();
    test_rutube_channel();
}

// ===== weverse tests =====
// DRAFT tests for group38 weverse.py portion. Canned fixtures only;
// no real site is contacted. Fixtures/expected values mirror
// group38_draft_weverse_oracle.py.
//
// Coordinator: paste into tests/test_extractors_group38.cpp, call
// run_weverse_tests() from main(), and (once
// register_group38_extractors is merged) optionally switch
// wv38_t_extract() to extract_url(); the dispatch checks below pin
// the registration set/order either way. Standalone check used
// while drafting:
//   g++ -std=c++17 -DWEV38_STANDALONE_MAIN -I<tree>/src -I<tree>/tests
//     group38_draft_weverse.cpp group38_draft_weverse_test.cpp
//     -L<tree>/build -lytdlp_cpp -lcrypto -o /tmp/test_weverse38


namespace ytdlp {
// Declared in group38_draft_weverse.cpp (coordinator: group38 header).
void register_weverse_extractors(
    std::vector<std::shared_ptr<InfoExtractor>>& out);
}  // namespace ytdlp

using namespace ytdlp;

static bool wv38_t_contains(const std::string& s,
                            const std::string& sub) {
    return s.find(sub) != std::string::npos;
}
static std::string wv38_t_str(const Value& v, const char* k) {
    const Value* p = v.find(k);
    return p && p->is_string() ? p->as_string() : std::string();
}
static bool wv38_t_has(const Value& v, const char* k) {
    return v.find(k) != nullptr;
}
static double wv38_t_num(const Value& v, const char* k) {
    const Value* p = v.find(k);
    return p && p->is_number() ? p->as_number() : -1e18;
}
static size_t wv38_t_arr(const Value& v, const char* k) {
    const Value* p = v.find(k);
    return p && p->is_array() ? p->as_array().size() : 0;
}
static const Value& wv38_t_at(const Value& v, const char* k, size_t i) {
    return v.find(k)->as_array()[i];
}
static size_t wv38_t_sub_count(const Value& v, const char* kind,
                               const char* lang) {
    const Value* subs = v.find(kind);
    if (!subs) return 0;
    const Value* track = subs->find(lang);
    return track && track->is_array() ? track->as_array().size() : 0;
}
static std::string wv38_t_sub_url(const Value& v, const char* kind,
                                  const char* lang, size_t i) {
    const Value* subs = v.find(kind);
    const Value* track = subs ? subs->find(lang) : nullptr;
    if (!track || !track->is_array() || i >= track->as_array().size())
        return "";
    return wv38_t_str(track->as_array()[i], "url");
}
static std::string wv38_t_sub_name(const Value& v, const char* kind,
                                   const char* lang, size_t i) {
    const Value* subs = v.find(kind);
    const Value* track = subs ? subs->find(lang) : nullptr;
    if (!track || !track->is_array() || i >= track->as_array().size())
        return "<missing>";
    return wv38_t_str(track->as_array()[i], "name");
}

// Request logs for query/body/header assertions (reset by wv38_ctx()).
static std::vector<std::string> wv38_seen_urls;
static std::vector<std::string> wv38_seen_bodies;
static std::vector<std::string> wv38_seen_headers;
static std::vector<std::string> wv38_seen_warnings;

static const char* kWv38MasterM3u8 =
    "#EXTM3U\n"
    "#EXT-X-STREAM-INF:BANDWIDTH=4000000,RESOLUTION=1920x1080\n"
    "https://cdn.example.com/v1080.m3u8\n"
    "#EXT-X-STREAM-INF:BANDWIDTH=2000000,RESOLUTION=1280x720\n"
    "https://cdn.example.com/v720.m3u8\n";
static const char* kWv38SingleM3u8 =
    "#EXTM3U\n"
    "#EXT-X-STREAM-INF:BANDWIDTH=1000000,RESOLUTION=640x360\n"
    "https://cdn.example.com/v360.m3u8\n";

static ExtractContext wv38_ctx(
    const Value& params = Value::object({})) {
    wv38_seen_urls.clear();
    wv38_seen_bodies.clear();
    wv38_seen_headers.clear();
    wv38_seen_warnings.clear();
    WebpageFetcher fetch = [](const FetchRequest& req)
        -> std::optional<FetchResult> {
        std::string u = req.url;
        for (const auto& [k, v] : req.query)
            u += (u.find('?') == std::string::npos ? "?" : "&") + k +
                 "=" + v;
        wv38_seen_urls.push_back(u);
        if (req.data) wv38_seen_bodies.push_back(*req.data);
        for (const auto& [k, v] : req.headers)
            wv38_seen_headers.push_back(k + ": " + v);
        auto mk = [&](const char* c) { return FetchResult{c, u}; };
        auto has = [&](const char* sub) {
            return wv38_t_contains(u, sub);
        };

        // --- manifests ---
        if (has("cdn.example.com/master.m3u8") ||
            has("cdn.example.com/live.m3u8"))
            return mk(kWv38MasterM3u8);
        if (has("cdn.example.com/v1080.m3u8") ||
            has("cdn.example.com/v720.m3u8") ||
            has("cdn.example.com/v360.m3u8"))
            return mk(kWv38SingleM3u8);

        // --- community id lookup ---
        if (has("communityIdUrlPathByUrlPathArtistCode")) {
            if (has("keyword=billlie"))
                return mk(R"J({"communityId":72})J");
            if (has("keyword=lesserafim"))
                return mk(R"J({"communityId":"47"})J");
            if (has("keyword=emptychan"))
                return mk(R"J({"communityId":1})J");
            if (has("keyword=purplekiss"))
                return mk(R"J({"communityId":35})J");
            if (has("keyword=reservedchan"))
                return mk(R"J({"communityId":36})J");
            if (has("keyword=quietchan"))
                return mk(R"J({"communityId":37})J");
            if (has("keyword=weirdchan"))
                return mk(R"J({"communityId":38})J");
            return std::nullopt;
        }

        // --- tabs (before generic liveTab) ---
        if (has("community-72/liveTabPosts") && has("after=cursor1"))
            return mk(R"J({"data":[{"postId":"0-803"},{"title":"no id"},{"postId":""}],"paging":{}})J");
        if (has("community-72/liveTabPosts"))
            return mk(R"J({"data":[{"postId":"0-801","publishedAt":1666262062000,"commentCount":3,"author":{"profileName":"Billlie","memberId":"m801","profileImageUrl":"https://img.example.com/profile.jpg"},"community":{"communityName":"Billlie","communityId":72},"extension":{"mediaInfo":{"title":"Post A","body":"Body A"},"video":{"type":"LIVE","status":"DONE","paid":true,"playTime":60}}},{"postId":"0-802","author":{"profileName":"Billlie"},"community":{"communityName":"Billlie","communityId":72},"extension":{"mediaInfo":{"title":"Post B"},"video":{"liveToVod":true}}}],"paging":{"nextParams":{"after":"cursor1"}}})J");
        if (has("community-1/liveTabPosts"))
            return mk(R"J({"data":[],"paging":{}})J");
        if (has("community-47/more"))
            return mk(R"J({"data":[{"postId":"4-901","extension":{"mediaInfo":{"title":"Media A"}}},{"postId":"4-902","extension":{"mediaInfo":{"title":"Media B"}}}],"paging":{}})J");

        // --- WeverseLive root ---
        if (has("debugMessage=true") && has("community-35/liveTab"))
            return mk(R"J({"onAirLivePosts":{"data":[{"postId":"3-1001","extension":{"video":{"type":"LIVE","status":"DONE"}}},{"postId":"3-1002","extension":{"video":{"type":"LIVE","status":"ONAIR"}}}]},"reservedLivePosts":{"data":[{"postId":"3-1003","extension":{"video":{"type":"LIVE","status":"STANDBY"}}}]}})J");
        if (has("debugMessage=true") && has("community-36/liveTab"))
            return mk(R"J({"onAirLivePosts":{"data":[]},"reservedLivePosts":{"data":[{"postId":"3-2001","extension":{"video":{"type":"LIVE","status":"STANDBY"}}}]}})J");
        if (has("debugMessage=true") && has("community-37/liveTab"))
            return mk(R"J({"onAirLivePosts":{"data":[{"postId":"3-3001","extension":{"video":{"type":"LIVE","status":"DONE"}}}]},"reservedLivePosts":{"data":[]}})J");
        if (has("debugMessage=true") && has("community-38/liveTab"))
            return mk(R"J({"onAirLivePosts":{"data":[{"postId":"3-4001","extension":{"video":{"type":"LIVE","status":"WEIRD"}}}]},"reservedLivePosts":{"data":[]}})J");

        // --- post API: Weverse VOD (was_live) ---
        if (has("post-0-111/preview"))
            return mk(R"J({"publishedAt":1666262062000,"commentCount":42,"membershipOnly":false,"author":{"profileName":"Billlie","memberId":"member123"},"community":{"communityName":"Billlie","communityId":72},"extension":{"mediaInfo":{"title":"Live Title","body":"Live body","thumbnail":{"url":"https://img.example.com/media-thumb.jpg"}},"video":{"videoId":"vid111","infraVideoId":"infra111","serviceId":"9999","liveToVod":true,"playTime":3102.5,"onAirStartAt":1666262058000,"thumb":"https://img.example.com/thumb.jpg","playCount":12345,"likeCount":678,"paid":false,"membershipOnly":false}}})J");
        if (has("vod/vid111/inKey"))
            return mk(R"J({"inKey":"inkey123"})J");
        if (has("vod/play/v2.0/infra111"))
            return mk(R"J({"meta":{"provider":{"name":"naver"}},"videos":{"list":[{"source":"https://cdn.example.com/v1080.mp4","encodingOption":{"width":1920,"height":1080,"id":"1080p"},"type":"avc1","bitrate":{"video":4000,"audio":128},"size":1234567},{"source":"https://cdn.example.com/v360.mp4","encodingOption":{"width":640,"height":360,"id":360},"type":"avc1","bitrate":{"video":800},"size":"555"},{"source":"not-a-url","encodingOption":{"id":"bad"}},{"encodingOption":{"id":"nosource"}}]},"streams":[{"type":"HLS","source":"https://cdn.example.com/master.m3u8","keys":[{"type":"param","name":"token","value":"abc"},{"type":"param","name":"exp","value":"999"},{"type":"other","name":"skip","value":"x"},{"type":"param","value":"noname"}]},{"type":"DASH","source":"https://cdn.example.com/dash.mpd"}],"captions":{"list":[{"locale":"en_US","source":"https://cdn.example.com/en.ttml","label":"English"},{"locale":"ko_KR","source":"https://cdn.example.com/ko.vtt?sig=1","label":"Korean","fanName":"FanTeam"},{"type":"auto","language":"ja","country":"JP","source":"https://cdn.example.com/ja.srt"},{"locale":"en_US_fan1","source":"https://cdn.example.com/fanpre.vtt","label":"Preexisting"},{"type":"fan","locale":"en_US","source":"https://cdn.example.com/fan1.vtt","fanName":"FanA"},{"type":"fan","locale":"en_US","source":"https://cdn.example.com/fan2.ttml","label":"Fan sub"},{"locale":"fr_FR"},{"source":"https://cdn.example.com/nolang.vtt"}]}})J");

        // --- post API: Weverse is_live ---
        if (has("post-2-222/preview"))
            return mk(R"J({"title":"Fallback Title","body":"Fallback body","publishedAt":1659353400000,"author":{"profileName":"Singer","memberId":"m2","communityId":"47"},"community":{"communityName":"Group"},"extension":{"video":{"videoId":"live222","type":"LIVE","status":"ONAIR","playTime":100}}})J");
        if (has("lives/live222/playInfo"))
            return mk(R"J({"lipPlayback":"{\"media\":[{\"protocol\":\"DASH\",\"path\":\"https://cdn.example.com/live.mpd\"},{\"protocol\":\"HLS\",\"path\":\"https://cdn.example.com/live.m3u8\"}]}"})J");

        // --- upcoming / post_live variants ---
        if (has("post-2-333/preview"))
            return mk(R"J({"extension":{"video":{"videoId":"v333","type":"LIVE","status":"STANDBY"}}})J");
        if (has("post-2-444/preview"))
            return mk(R"J({"extension":{"video":{"videoId":"v444","type":"LIVE","status":"DONE","paid":true}}})J");
        if (has("post-2-445/preview"))
            return mk(R"J({"extension":{"video":{"videoId":"v445","type":"LIVE","status":"DONE","membershipOnly":true}}})J");
        if (has("post-2-446/preview"))
            return mk(R"J({"extension":{"video":{"videoId":"v446","type":"LIVE","status":"DELAY"}}})J");

        // --- DRM VOD: no formats / preview formats ---
        if (has("post-0-555/preview"))
            return mk(R"J({"extension":{"video":{"videoId":"vid555","infraVideoId":"infra555","liveToVod":true}}})J");
        if (has("vod/vid555/inKey"))
            return mk(R"J({"inKey":"inkey555"})J");
        if (has("vod/play/v2.0/infra555"))
            return mk(R"J({"meta":{"provider":{"name":"DRM"}},"videos":{"list":[]},"streams":[]})J");
        if (has("post-0-556/preview"))
            return mk(R"J({"membershipOnly":true,"extension":{"mediaInfo":{"title":"DRM Preview"},"video":{"videoId":"vid556","infraVideoId":"infra556","liveToVod":true}}})J");
        if (has("vod/vid556/inKey"))
            return mk(R"J({"inKey":"inkey556"})J");
        if (has("vod/play/v2.0/infra556"))
            return mk(R"J({"meta":{"provider":{"name":"drm"}},"videos":{"list":[{"source":"https://cdn.example.com/preview.mp4","encodingOption":{"id":"preview"}}]},"streams":[]})J");

        // --- WeverseMedia variants ---
        if (has("post-3-601/preview"))
            return mk(R"J({"extension":{"mediaInfo":{"mediaType":"VOD"}}})J");
        if (has("post-3-602/preview"))
            return mk(R"J({"extension":{"mediaInfo":{"mediaType":"YouTube"},"youtube":{"youtubeVideoId":"e-C9wLSQs6o"}}})J");
        if (has("post-3-603/preview"))
            return mk(R"J({"extension":{"mediaInfo":{"mediaType":"image"}}})J");
        if (has("post-3-604/preview"))
            return mk(R"J({"extension":{"mediaInfo":{"mediaType":"AUDIO"}}})J");
        if (has("post-3-605/preview"))
            return mk(R"J({"extension":{}})J");

        // --- WeverseMoment ---
        if (has("post-1-701/preview"))
            return mk(R"J({"publishedAt":1680653968000,"commentCount":7,"emotionCount":99,"author":{"profileName":"Lea"},"community":{"communityName":"SECRET NUMBER","communityId":56},"extension":{"video":{"membershipOnly":true},"moment":{"body":"Moment body","video":{"videoId":"mom701","uploadInfo":{"playTime":10.5,"imageUrl":"https://img.example.com/moment.jpg"}}}}})J");
        if (has("cvideo-mom701/playInfo"))
            return mk(R"J({"playInfo":{"videos":{"list":[{"source":"https://cdn.example.com/moment.mp4","encodingOption":{"width":720,"height":1280,"id":"720p"},"type":"avc1","bitrate":{"video":1500,"audio":96},"size":9999}]},"streams":[],"captions":{"list":[{"locale":"en_US","source":"https://cdn.example.com/moment-en.vtt","label":"English"}]}}})J");

        return std::nullopt;
    };
    return make_context(
        fetch, params,
        [](const std::string& msg) {
            wv38_seen_warnings.push_back(msg);
        },
        nullptr);
}

// First-suitable dispatch over the draft registration (coordinator:
// extract_url once merged). Pins registration order.
static std::string wv38_t_dispatch_key(const std::string& url) {
    std::vector<std::shared_ptr<InfoExtractor>> extractors;
    register_weverse_extractors(extractors);
    for (auto& e : extractors) {
        if (e->suitable(url)) return e->ie_key();
    }
    return "";
}
static Value wv38_t_extract(const std::string& url,
                            ExtractContext& ctx) {
    std::vector<std::shared_ptr<InfoExtractor>> extractors;
    register_weverse_extractors(extractors);
    for (auto& e : extractors) {
        if (e->suitable(url)) return e->real_extract(url, ctx);
    }
    throw UnsupportedError(url);
}
static bool wv38_t_seen(const std::string& sub) {
    for (const auto& u : wv38_seen_urls)
        if (wv38_t_contains(u, sub)) return true;
    return false;
}
static bool wv38_t_header_seen(const std::string& sub) {
    for (const auto& h : wv38_seen_headers)
        if (wv38_t_contains(h, sub)) return true;
    return false;
}
static bool wv38_t_throws_with(const std::string& url,
                               ExtractContext& ctx,
                               const std::string& sub) {
    try {
        (void)wv38_t_extract(url, ctx);
    } catch (const std::exception& e) {
        return wv38_t_contains(e.what(), sub);
    }
    return false;
}

static void test_weverse_dispatch() {
    CHECK_EQ(wv38_t_dispatch_key(
                 "https://weverse.io/billlie/live/0-107323480"),
             std::string("Weverse"));
    CHECK_EQ(wv38_t_dispatch_key(
                 "https://www.weverse.io/billlie/media/4-116372884"),
             std::string("WeverseMedia"));
    CHECK_EQ(wv38_t_dispatch_key(
                 "https://m.weverse.io/secretnumber/moment/"
                 "66a07e164b56a696ee71c99315ffe27b/post/1-117229444"),
             std::string("WeverseMoment"));
    CHECK_EQ(wv38_t_dispatch_key("https://weverse.io/billlie/live/"),
             std::string("WeverseLiveTab"));
    CHECK_EQ(wv38_t_dispatch_key("https://weverse.io/billlie/live"),
             std::string("WeverseLiveTab"));
    CHECK_EQ(wv38_t_dispatch_key(
                 "https://weverse.io/billlie/live?tab=1"),
             std::string("WeverseLiveTab"));
    CHECK_EQ(wv38_t_dispatch_key("https://weverse.io/billlie/media/"),
             std::string("WeverseMediaTab"));
    CHECK_EQ(wv38_t_dispatch_key(
                 "https://weverse.io/lesserafim/media/all"),
             std::string("WeverseMediaTab"));
    CHECK_EQ(wv38_t_dispatch_key(
                 "https://weverse.io/lesserafim/media/new"),
             std::string("WeverseMediaTab"));
    CHECK_EQ(wv38_t_dispatch_key(
                 "https://weverse.io/lesserafim/media"),
             std::string("WeverseMediaTab"));
    CHECK_EQ(wv38_t_dispatch_key("https://weverse.io/purplekiss"),
             std::string("WeverseLive"));
    CHECK_EQ(wv38_t_dispatch_key("https://weverse.io/billlie/"),
             std::string("WeverseLive"));
    CHECK_EQ(wv38_t_dispatch_key("https://weverse.io/"),
             std::string(""));
    CHECK_EQ(wv38_t_dispatch_key(
                 "https://weverse.io/billlie/live/abc"),
             std::string(""));
    CHECK_EQ(wv38_t_dispatch_key("https://example.com/billlie"),
             std::string(""));
    std::vector<std::shared_ptr<InfoExtractor>> extractors;
    register_weverse_extractors(extractors);
    CHECK_EQ(extractors.size(), size_t(6));
    int not_working = 0;
    for (auto& e : extractors)
        if (!e->working()) ++not_working;
    CHECK_EQ(not_working, 0);
}

static void test_weverse_vod() {
    auto ctx = wv38_ctx();
    Value v = wv38_t_extract("https://weverse.io/billlie/live/0-111",
                             ctx);
    CHECK_EQ(wv38_t_str(v, "id"), std::string("0-111"));
    CHECK_EQ(wv38_t_str(v, "channel"), std::string("billlie"));
    CHECK_EQ(wv38_t_str(v, "channel_url"),
             std::string("https://weverse.io/billlie"));
    CHECK_EQ(wv38_t_str(v, "title"), std::string("Live Title"));
    CHECK_EQ(wv38_t_str(v, "description"), std::string("Live body"));
    CHECK_EQ(wv38_t_str(v, "uploader"), std::string("Billlie"));
    CHECK_EQ(wv38_t_str(v, "uploader_id"),
             std::string("member123"));
    CHECK_EQ(wv38_t_arr(v, "creators"), size_t(1));
    CHECK_EQ(wv38_t_at(v, "creators", 0).as_string(),
             std::string("Billlie"));
    CHECK_EQ(wv38_t_str(v, "channel_id"), std::string("72"));
    CHECK_NEAR(wv38_t_num(v, "duration"), 3102.5, 0.001);
    CHECK_NEAR(wv38_t_num(v, "timestamp"), 1666262062, 0.001);
    CHECK_NEAR(wv38_t_num(v, "release_timestamp"), 1666262058,
               0.001);
    CHECK_EQ(wv38_t_str(v, "thumbnail"),
             std::string("https://img.example.com/media-thumb.jpg"));
    CHECK_NEAR(wv38_t_num(v, "view_count"), 12345, 0.001);
    CHECK_NEAR(wv38_t_num(v, "like_count"), 678, 0.001);
    CHECK_NEAR(wv38_t_num(v, "comment_count"), 42, 0.001);
    CHECK_EQ(wv38_t_str(v, "availability"),
             std::string("needs_auth"));
    CHECK_EQ(wv38_t_str(v, "live_status"), std::string("was_live"));

    // 2 direct (bad/no-source skipped) + 2 HLS variants (DASH stream
    // skipped).
    CHECK_EQ(wv38_t_arr(v, "formats"), size_t(4));
    const Value& f0 = wv38_t_at(v, "formats", 0);
    CHECK_EQ(wv38_t_str(f0, "url"),
             std::string("https://cdn.example.com/v1080.mp4"));
    CHECK_NEAR(wv38_t_num(f0, "width"), 1920, 0.001);
    CHECK_NEAR(wv38_t_num(f0, "height"), 1080, 0.001);
    CHECK_EQ(wv38_t_str(f0, "vcodec"), std::string("avc1"));
    CHECK_NEAR(wv38_t_num(f0, "vbr"), 4000, 0.001);
    CHECK_NEAR(wv38_t_num(f0, "abr"), 128, 0.001);
    CHECK_NEAR(wv38_t_num(f0, "filesize"), 1234567, 0.001);
    CHECK_EQ(wv38_t_str(f0, "format_id"), std::string("1080p"));
    const Value& f1 = wv38_t_at(v, "formats", 1);
    CHECK_EQ(wv38_t_str(f1, "format_id"), std::string("360"));
    CHECK(!wv38_t_has(f1, "abr"));
    CHECK_NEAR(wv38_t_num(f1, "filesize"), 555, 0.001);
    const Value& hls = wv38_t_at(v, "formats", 2);
    CHECK(wv38_t_contains(wv38_t_str(hls, "url"), "v1080.m3u8"));
    CHECK(wv38_t_contains(wv38_t_str(hls, "url"), "token=abc"));
    CHECK(wv38_t_contains(wv38_t_str(hls, "url"), "exp=999"));
    CHECK_EQ(wv38_t_str(hls, "extra_param_to_segment_url"),
             std::string("exp=999&token=abc"));
    CHECK_NEAR(wv38_t_num(hls, "height"), 1080, 0.001);

    // Subtitles: ttml/vtt expansion, fan counters skipping the
    // pre-existing en_US_fan1, auto captions, und fallback.
    CHECK_EQ(wv38_t_sub_count(v, "subtitles", "en_US"), size_t(2));
    CHECK_EQ(wv38_t_sub_url(v, "subtitles", "en_US", 0),
             std::string("https://cdn.example.com/en.ttml"));
    CHECK_EQ(wv38_t_sub_url(v, "subtitles", "en_US", 1),
             std::string("https://cdn.example.com/en.vtt"));
    CHECK_EQ(wv38_t_sub_name(v, "subtitles", "en_US", 0),
             std::string("English"));
    CHECK_EQ(wv38_t_sub_url(v, "subtitles", "ko_KR", 0),
             std::string("https://cdn.example.com/ko.ttml?sig=1"));
    CHECK_EQ(wv38_t_sub_url(v, "subtitles", "ko_KR", 1),
             std::string("https://cdn.example.com/ko.vtt?sig=1"));
    CHECK_EQ(wv38_t_sub_name(v, "subtitles", "ko_KR", 0),
             std::string("Korean - FanTeam"));
    CHECK_EQ(wv38_t_sub_count(v, "automatic_captions", "ja-JP"),
             size_t(1));
    CHECK_EQ(wv38_t_sub_url(v, "automatic_captions", "ja-JP", 0),
             std::string("https://cdn.example.com/ja.srt"));
    CHECK_EQ(wv38_t_sub_name(v, "automatic_captions", "ja-JP", 0),
             std::string(""));
    CHECK_EQ(wv38_t_sub_count(v, "subtitles", "en_US_fan1"),
             size_t(2));
    CHECK_EQ(wv38_t_sub_count(v, "subtitles", "en_US_fan2"),
             size_t(2));
    CHECK_EQ(wv38_t_sub_name(v, "subtitles", "en_US_fan2", 0),
             std::string("FanA"));
    CHECK_EQ(wv38_t_sub_count(v, "subtitles", "en_US_fan3"),
             size_t(2));
    CHECK_EQ(wv38_t_sub_count(v, "subtitles", "und"), size_t(2));
    CHECK_EQ(wv38_t_sub_count(v, "subtitles", "fr_FR"), size_t(0));

    // API request shape: preview post, signed query, inKey POST,
    // VOD play query.
    CHECK(wv38_t_seen("wevweb/post/v1.0/post-0-111/preview"));
    CHECK(wv38_t_seen("fieldSet=postV1"));
    CHECK(wv38_t_seen(
        "appId=be4d79eb8fc7bd008ee82c8ec4ff6fd4"));
    CHECK(wv38_t_seen("language=en"));
    CHECK(wv38_t_seen("platform=WEB"));
    CHECK(wv38_t_seen("wmsgpad="));
    CHECK(wv38_t_seen("wmd="));
    CHECK(wv38_t_seen("vod/vid111/inKey"));
    CHECK(wv38_t_seen("preview=false"));
    CHECK(wv38_t_seen("vod/play/v2.0/infra111"));
    CHECK(wv38_t_seen("key=inkey123"));
    CHECK(wv38_t_seen("sid=9999"));
    CHECK(wv38_t_seen("prv=N"));
    CHECK(wv38_t_seen("devt=html5_pc"));
    CHECK_EQ(wv38_seen_bodies.size(), size_t(1));
    CHECK_EQ(wv38_seen_bodies[0], std::string("{}"));
    CHECK(wv38_t_header_seen("Accept: application/json"));
    CHECK(wv38_t_header_seen("Origin: https://weverse.io"));
    CHECK(wv38_t_header_seen("Referer: https://weverse.io/"));
    CHECK(wv38_t_header_seen("WEV-device-Id: "));
    CHECK(wv38_t_header_seen("Content-Type: application/json"));
    // wmd is base64(HMAC-SHA1) = 28 chars including padding.
    bool wmd_shape = false;
    for (const auto& u : wv38_seen_urls) {
        size_t pos = u.find("wmd=");
        if (pos == std::string::npos) continue;
        std::string wmd = u.substr(pos + 4);
        size_t amp = wmd.find('&');
        if (amp != std::string::npos) wmd = wmd.substr(0, amp);
        wmd_shape = wmd.size() == 28 && wmd.back() == '=';
        break;
    }
    CHECK(wmd_shape);
}

static void test_weverse_live_and_errors() {
    {
        auto ctx = wv38_ctx();
        Value v = wv38_t_extract(
            "https://weverse.io/lesserafim/live/2-222", ctx);
        CHECK_EQ(wv38_t_str(v, "id"), std::string("2-222"));
        CHECK_EQ(wv38_t_str(v, "live_status"),
                 std::string("is_live"));
        CHECK_EQ(wv38_t_str(v, "availability"),
                 std::string("needs_auth"));
        // title/body fallbacks, channel_id from author fallback.
        CHECK_EQ(wv38_t_str(v, "title"),
                 std::string("Fallback Title"));
        CHECK_EQ(wv38_t_str(v, "description"),
                 std::string("Fallback body"));
        CHECK_EQ(wv38_t_str(v, "channel_id"), std::string("47"));
        CHECK_EQ(wv38_t_arr(v, "formats"), size_t(2));
        CHECK(wv38_t_contains(
            wv38_t_str(wv38_t_at(v, "formats", 0), "url"),
            "v1080.m3u8"));
        CHECK(wv38_t_has(v, "subtitles"));
        CHECK(wv38_t_has(v, "automatic_captions"));
        CHECK(wv38_t_seen("lives/live222/playInfo"));
        CHECK(wv38_t_seen("preview.format=json"));
        CHECK(wv38_t_seen("preview.version=v2"));
    }
    {
        auto ctx = wv38_ctx();
        CHECK(wv38_t_throws_with(
            "https://weverse.io/billlie/live/2-333", ctx,
            "Livestream has not yet started"));
        auto ctx2 = wv38_ctx(Value::object(
            {{"ignore_no_formats_error", Value(true)}}));
        Value v = wv38_t_extract(
            "https://weverse.io/billlie/live/2-333", ctx2);
        CHECK_EQ(wv38_t_str(v, "live_status"),
                 std::string("is_upcoming"));
        CHECK_EQ(wv38_t_arr(v, "formats"), size_t(0));
    }
    {
        // DELAY is also is_upcoming.
        auto ctx = wv38_ctx();
        CHECK(wv38_t_throws_with(
            "https://weverse.io/billlie/live/2-446", ctx,
            "Livestream has not yet started"));
    }
    {
        auto ctx = wv38_ctx();
        CHECK(wv38_t_throws_with(
            "https://weverse.io/billlie/live/2-444", ctx,
            "DRM protected"));
        auto ctx2 = wv38_ctx();
        CHECK(wv38_t_throws_with(
            "https://weverse.io/billlie/live/2-445", ctx2,
            "DRM protected"));
    }
    {
        auto ctx = wv38_ctx();
        CHECK(wv38_t_throws_with(
            "https://weverse.io/billlie/live/0-555", ctx,
            "DRM protected"));
        // sid falls back to the public default 2070.
        CHECK(wv38_t_seen("sid=2070"));
    }
    {
        auto ctx = wv38_ctx();
        Value v = wv38_t_extract(
            "https://weverse.io/billlie/live/0-556", ctx);
        CHECK_EQ(wv38_t_arr(v, "formats"), size_t(1));
        CHECK_EQ(wv38_t_str(v, "title"),
                 std::string("DRM Preview"));
        CHECK(wv38_t_seen("prv=Y"));
        bool warned = false;
        for (const auto& w : wv38_seen_warnings)
            if (wv38_t_contains(w, "30-second preview"))
                warned = true;
        CHECK(warned);
    }
}

static void test_weverse_media() {
    {
        auto ctx = wv38_ctx();
        Value v = wv38_t_extract(
            "https://weverse.io/billlie/media/3-601", ctx);
        CHECK_EQ(wv38_t_str(v, "_type"), std::string("url"));
        CHECK_EQ(wv38_t_str(v, "url"),
                 std::string("https://weverse.io/billlie/live/3-601"));
        CHECK_EQ(wv38_t_str(v, "ie_key"), std::string("Weverse"));
    }
    {
        auto ctx = wv38_ctx();
        Value v = wv38_t_extract(
            "https://weverse.io/billlie/media/3-602", ctx);
        CHECK_EQ(wv38_t_str(v, "url"),
                 std::string("e-C9wLSQs6o"));
        CHECK_EQ(wv38_t_str(v, "ie_key"), std::string("Youtube"));
    }
    {
        auto ctx = wv38_ctx();
        CHECK(wv38_t_throws_with(
            "https://weverse.io/billlie/media/3-603", ctx,
            "No video content found in webpage"));
        // Even with ignore_no_formats_error, upstream falls through
        // to the non-expected raise.
        auto ctx2 = wv38_ctx(Value::object(
            {{"ignore_no_formats_error", Value(true)}}));
        CHECK(wv38_t_throws_with(
            "https://weverse.io/billlie/media/3-603", ctx2,
            "No video content found in webpage"));
    }
    {
        auto ctx = wv38_ctx();
        CHECK(wv38_t_throws_with(
            "https://weverse.io/billlie/media/3-604", ctx,
            "Unsupported media type \"audio\""));
    }
    {
        auto ctx = wv38_ctx();
        CHECK(wv38_t_throws_with(
            "https://weverse.io/billlie/media/3-605", ctx,
            "No video content found in webpage"));
    }
}

static void test_weverse_moment() {
    auto ctx = wv38_ctx();
    Value v = wv38_t_extract(
        "https://weverse.io/secretnumber/moment/"
        "66a07e164b56a696ee71c99315ffe27b/post/1-701",
        ctx);
    CHECK_EQ(wv38_t_str(v, "id"), std::string("1-701"));
    CHECK_EQ(wv38_t_str(v, "channel"), std::string("secretnumber"));
    CHECK_EQ(wv38_t_str(v, "uploader_id"),
             std::string("66a07e164b56a696ee71c99315ffe27b"));
    CHECK(!wv38_t_has(v, "channel_url"));
    CHECK_EQ(wv38_t_str(v, "title"), std::string("Moment body"));
    CHECK_EQ(wv38_t_str(v, "uploader"), std::string("Lea"));
    CHECK_EQ(wv38_t_str(v, "creator"),
             std::string("SECRET NUMBER"));
    CHECK_EQ(wv38_t_str(v, "channel_id"), std::string("56"));
    CHECK_NEAR(wv38_t_num(v, "duration"), 10.5, 0.001);
    CHECK_NEAR(wv38_t_num(v, "timestamp"), 1680653968, 0.001);
    CHECK_EQ(wv38_t_str(v, "thumbnail"),
             std::string("https://img.example.com/moment.jpg"));
    CHECK_NEAR(wv38_t_num(v, "like_count"), 99, 0.001);
    CHECK_NEAR(wv38_t_num(v, "comment_count"), 7, 0.001);
    CHECK_EQ(wv38_t_str(v, "availability"),
             std::string("subscriber_only"));
    CHECK_EQ(wv38_t_arr(v, "formats"), size_t(1));
    CHECK_EQ(wv38_t_str(wv38_t_at(v, "formats", 0), "format_id"),
             std::string("720p"));
    CHECK_EQ(wv38_t_sub_count(v, "subtitles", "en_US"), size_t(2));
    CHECK(wv38_t_seen("cvideo-mom701/playInfo"));
    CHECK(wv38_t_seen("videoId=mom701"));
}

static void test_weverse_tabs() {
    {
        auto ctx = wv38_ctx();
        Value v = wv38_t_extract("https://weverse.io/billlie/live/",
                                 ctx);
        CHECK_EQ(wv38_t_str(v, "_type"), std::string("playlist"));
        CHECK_EQ(wv38_t_str(v, "id"), std::string("billlie-live"));
        CHECK_EQ(wv38_t_str(v, "title"), std::string("Billlie"));
        CHECK_EQ(wv38_t_str(v, "thumbnail"),
                 std::string("https://img.example.com/profile.jpg"));
        // Page 1 (2 posts) + page 2 (1 valid post; missing/empty
        // postId skipped).
        CHECK_EQ(wv38_t_arr(v, "entries"), size_t(3));
        const Value& e0 = wv38_t_at(v, "entries", 0);
        CHECK_EQ(wv38_t_str(e0, "_type"), std::string("url"));
        CHECK_EQ(wv38_t_str(e0, "ie_key"), std::string("Weverse"));
        CHECK_EQ(wv38_t_str(e0, "url"),
                 std::string("https://weverse.io/billlie/live/0-801"));
        CHECK_EQ(wv38_t_str(e0, "id"), std::string("0-801"));
        CHECK_EQ(wv38_t_str(e0, "title"), std::string("Post A"));
        CHECK_EQ(wv38_t_str(e0, "channel"), std::string("billlie"));
        CHECK_EQ(wv38_t_str(e0, "channel_url"),
                 std::string("https://weverse.io/billlie"));
        CHECK_EQ(wv38_t_str(e0, "availability"),
                 std::string("premium_only"));
        CHECK_EQ(wv38_t_str(e0, "live_status"),
                 std::string("post_live"));
        CHECK_NEAR(wv38_t_num(e0, "timestamp"), 1666262062, 0.001);
        const Value& e1 = wv38_t_at(v, "entries", 1);
        CHECK_EQ(wv38_t_str(e1, "live_status"),
                 std::string("was_live"));
        CHECK_EQ(wv38_t_str(e1, "availability"),
                 std::string("needs_auth"));
        const Value& e2 = wv38_t_at(v, "entries", 2);
        CHECK_EQ(wv38_t_str(e2, "id"), std::string("0-803"));
        CHECK(!wv38_t_has(e2, "title"));
        CHECK_EQ(wv38_t_str(e2, "live_status"),
                 std::string("not_live"));
        CHECK(wv38_t_seen("communityIdUrlPathByUrlPathArtistCode"));
        CHECK(wv38_t_seen("keyword=billlie"));
        CHECK(wv38_t_seen("community-72/liveTabPosts"));
        CHECK(wv38_t_seen("fieldSet=postsV1"));
        CHECK(wv38_t_seen("after=cursor1"));
    }
    {
        auto ctx = wv38_ctx();
        Value v = wv38_t_extract(
            "https://weverse.io/lesserafim/media/all", ctx);
        CHECK_EQ(wv38_t_str(v, "id"),
                 std::string("lesserafim-media"));
        CHECK_EQ(wv38_t_arr(v, "entries"), size_t(2));
        const Value& e0 = wv38_t_at(v, "entries", 0);
        CHECK_EQ(wv38_t_str(e0, "ie_key"),
                 std::string("WeverseMedia"));
        CHECK_EQ(wv38_t_str(e0, "url"),
                 std::string(
                     "https://weverse.io/lesserafim/media/4-901"));
        CHECK_EQ(wv38_t_str(e0, "title"), std::string("Media A"));
        CHECK(wv38_t_seen("community-47/more"));
        CHECK(wv38_t_seen("filterType=RECENT"));
    }
    {
        auto ctx = wv38_ctx();
        Value v = wv38_t_extract("https://weverse.io/emptychan/live",
                                 ctx);
        CHECK_EQ(wv38_t_str(v, "id"), std::string("emptychan-live"));
        CHECK_EQ(wv38_t_arr(v, "entries"), size_t(0));
        CHECK(!wv38_t_has(v, "title"));
        CHECK(!wv38_t_has(v, "thumbnail"));
    }
}

static void test_weverse_live_root() {
    {
        auto ctx = wv38_ctx();
        Value v = wv38_t_extract("https://weverse.io/purplekiss",
                                 ctx);
        CHECK_EQ(wv38_t_str(v, "_type"), std::string("url"));
        CHECK_EQ(wv38_t_str(v, "url"),
                 std::string(
                     "https://weverse.io/purplekiss/live/3-1002"));
        CHECK_EQ(wv38_t_str(v, "ie_key"), std::string("Weverse"));
        CHECK(wv38_t_seen("community-35/liveTab"));
        CHECK(wv38_t_seen("debugMessage=true"));
    }
    {
        auto ctx = wv38_ctx();
        Value v = wv38_t_extract("https://weverse.io/reservedchan",
                                 ctx);
        CHECK_EQ(wv38_t_str(v, "url"),
                 std::string(
                     "https://weverse.io/reservedchan/live/3-2001"));
    }
    {
        // Unknown LIVE status maps to is_live upstream.
        auto ctx = wv38_ctx();
        Value v = wv38_t_extract("https://weverse.io/weirdchan",
                                 ctx);
        CHECK_EQ(wv38_t_str(v, "url"),
                 std::string(
                     "https://weverse.io/weirdchan/live/3-4001"));
    }
    {
        auto ctx = wv38_ctx();
        bool user_not_live = false;
        try {
            (void)wv38_t_extract("https://weverse.io/quietchan",
                                 ctx);
        } catch (const UserNotLive&) {
            user_not_live = true;
        }
        CHECK(user_not_live);
    }
}

void run_weverse_tests() {
    test_weverse_dispatch();
    test_weverse_vod();
    test_weverse_live_and_errors();
    test_weverse_media();
    test_weverse_moment();
    test_weverse_tabs();
    test_weverse_live_root();
}

int main() {
    run_polskie_tests();
    run_rutube_tests();
    run_weverse_tests();
    return test_finish("extractors_group38");
}
