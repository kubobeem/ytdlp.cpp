// Tests for src/extractor_net.{hpp,cpp} (network-dependent parts of
// yt_dlp/extractor/common.py). Expected values come from the Python oracle
// (/tmp/oracle_net.py, /tmp/oracle_nuxt.py); the fetcher is a fake that
// serves canned manifests, so no real site is contacted.
#include "extractor_net.hpp"

#include <chrono>

#include "test_common.hpp"
#include "utils_str.hpp"

using namespace ytdlp;

static const char* kM3u8Master = R"M3U8(#EXTM3U
#EXT-X-VERSION:3
#EXT-X-MEDIA:TYPE=AUDIO,GROUP-ID="aac",NAME="English",DEFAULT=YES,AUTOSELECT=YES,LANGUAGE="en",URI="audio-en.m3u8"
#EXT-X-MEDIA:TYPE=AUDIO,GROUP-ID="aac",NAME="Deutsch",DEFAULT=NO,AUTOSELECT=NO,LANGUAGE="de",URI="audio-de.m3u8"
#EXT-X-MEDIA:TYPE=SUBTITLES,GROUP-ID="subs",NAME="English",DEFAULT=YES,AUTOSELECT=YES,FORCED=NO,LANGUAGE="en",URI="subs-en.m3u8"
#EXT-X-STREAM-INF:BANDWIDTH=800000,RESOLUTION=640x360,CODECS="avc1.4d401e,mp4a.40.2",AUDIO="aac"
low.m3u8
#EXT-X-STREAM-INF:BANDWIDTH=2800000,AVERAGE-BANDWIDTH=2500000,RESOLUTION=1280x720,FRAME-RATE=30,CODECS="avc1.4d401f,mp4a.40.2",AUDIO="aac"
mid.m3u8
#EXT-X-STREAM-INF:BANDWIDTH=5000000,RESOLUTION=1920x1080,CODECS="avc1.640028,mp4a.40.2"
https://cdn.example.com/high.m3u8
)M3U8";

static const char* kM3u8Media = R"M3U8(#EXTM3U
#EXT-X-VERSION:3
#EXT-X-TARGETDURATION:10
#EXT-X-MEDIA-SEQUENCE:0
#EXTINF:10.0,
seg0.ts
#EXTINF:10.0,
seg1.ts
#EXT-X-ENDLIST
)M3U8";

static const char* kNextjs = R"HTML(<html><head></head><body>
<script>self.__next_f.push([1,"a:[\"$\",\"$Labc\",0,{\"title\":\"Hello\",\"children\":[\"$\",\"div\",null,{\"children\":\"kid\"}]}]\n"])</script>
<script>self.__next_f.push([1,"b:{\"plain\":42}\n"])</script>
<script>self.__next_f.push([0,"ignored"])</script>
</body></html>)HTML";

static const char* kNuxt = R"HTML(<html><body>
<script>window.__NUXT__=(function(a,b){return {data:[{title:"T",count:3}],first:a,second:b};}("x",42))</script>
</body></html>)HTML";

static const char* kNuxtJson = R"HTML(<html><body>
<script id="__NUXT_DATA__" data-ssr="true" type="application/json">[["Reactive",1],{"title":2,"n":3},"Hello",42]</script>
</body></html>)HTML";

static const char* kJwplayer = R"HTML(<html><body>
<script>jwplayer("player").setup({playlist:[{title:"Vid Title",description:"<p>Desc</p>",image:"https://example.com/t.jpg",mediaid:"abc123",duration:61.5,sources:[{file:"https://cdn.example.com/v.mp4",label:"720p",height:720,bitrate:1500000},{file:"https://cdn.example.com/a.mp3",type:"audio/mp3"}],tracks:[{file:"https://cdn.example.com/en.vtt",kind:"captions",label:"English"}]}]});</script>
</body></html>)HTML";

static const char* kJwplayerFlat = R"HTML(<html><body><script>
jwplayer("p").setup({title:"Solo",file:"https://cdn.example.com/solo.mp4",image:"https://example.com/i.png"});
</script></body></html>)HTML";

static WebpageFetcher fake_fetch(const std::map<std::string, std::string>& pages) {
    return [pages](const FetchRequest& req) -> std::optional<FetchResult> {
        auto it = pages.find(req.url);
        if (it == pages.end()) return std::nullopt;
        return FetchResult{it->second, req.url};
    };
}

int main() {
    // ---- m3u8 master playlist ----
    {
        auto [fmts, subs] = parse_m3u8_formats_and_subtitles(
            kM3u8Master, "https://example.com/master.m3u8", M3u8Opts{std::string("mp4")});
        CHECK_EQ(fmts.size(), 5u);
        // Audio renditions.
        CHECK_EQ(fmts[0].get_string("format_id"), "aac-English");
        CHECK_EQ(fmts[0].get_string("url"), "https://example.com/audio-en.m3u8");
        CHECK_EQ(fmts[0].get_string("vcodec"), "none");
        CHECK(fmts[0].find("source_preference")->is_null());
        CHECK(!fmts[0].contains("_audio_group_id"));  // popped by Python too
        CHECK_EQ(fmts[1].get_string("format_id"), "aac-Deutsch");
        CHECK_NEAR(fmts[1].get_number("source_preference"), -2, 0);
        // Stream variants: tbr from AVERAGE-BANDWIDTH when present.
        CHECK_EQ(fmts[2].get_string("format_id"), "800");
        CHECK_NEAR(fmts[2].get_number("tbr"), 800, 0);
        CHECK_NEAR(fmts[2].get_number("width"), 640, 0);
        CHECK_EQ(fmts[2].get_string("vcodec"), "avc1.4d401e");
        CHECK_EQ(fmts[2].get_string("acodec"), "none");  // audio group has URI
        CHECK_EQ(fmts[3].get_string("format_id"), "2500");
        CHECK_NEAR(fmts[3].get_number("tbr"), 2500, 0);
        CHECK_NEAR(fmts[3].get_number("fps"), 30, 0);
        CHECK_EQ(fmts[4].get_string("format_id"), "5000");
        CHECK_EQ(fmts[4].get_string("url"), "https://cdn.example.com/high.m3u8");
        CHECK_EQ(fmts[4].get_string("acodec"), "mp4a.40.2");  // no AUDIO group
        // Subtitles: m3u8 ext becomes vtt.
        const Value* en = subs.find("en");
        CHECK(en && en->is_array() && en->as_array().size() == 1);
        CHECK_EQ(en->as_array()[0].get_string("url"), "https://example.com/subs-en.m3u8");
        CHECK_EQ(en->as_array()[0].get_string("ext"), "vtt");
        CHECK_EQ(en->as_array()[0].get_string("protocol"), "m3u8_native");
    }
    // ---- m3u8 media playlist: returned as-is, one format ----
    {
        auto [fmts, subs] = parse_m3u8_formats_and_subtitles(
            kM3u8Media, "https://example.com/media.m3u8",
            M3u8Opts{std::string("mp4"), "m3u8_native", std::nullopt, std::nullopt,
                     std::string("hls")});
        CHECK_EQ(fmts.size(), 1u);
        CHECK_EQ(fmts[0].get_string("format_id"), "hls");
        CHECK_EQ(fmts[0].get_string("url"), "https://example.com/media.m3u8");
        CHECK(subs.is_object() && subs.as_object().empty());
    }
    // ---- m3u8 VOD duration ----
    {
        auto d = parse_m3u8_vod_duration(kM3u8Media, "x");
        CHECK(d && *d == 20.0);
        CHECK(!parse_m3u8_vod_duration(kM3u8Master, "x"));
    }
    // ---- m3u8 fetch wrapper (fake fetcher) ----
    {
        auto fetch = fake_fetch({{"https://example.com/master.m3u8", kM3u8Master},
                                 {"https://example.com/media.m3u8", kM3u8Media}});
        auto fmts = extract_m3u8_formats(fetch, "https://example.com/master.m3u8", "x",
                                         M3u8Opts{std::string("mp4")});
        CHECK_EQ(fmts.size(), 5u);
        // Missing manifest: fatal throws, non-fatal returns empty.
        CHECK_THROWS(extract_m3u8_formats(fetch, "https://example.com/nope.m3u8", "x",
                                          M3u8Opts{std::string("mp4")}));
        M3u8Opts nf{std::string("mp4")};
        nf.fatal = false;
        CHECK(extract_m3u8_formats(fetch, "https://example.com/nope.m3u8", "x", nf).empty());
        // Not an m3u8 at all.
        auto fetch2 = fake_fetch({{"https://example.com/bad.m3u8", "<html>nope</html>"}});
        CHECK_THROWS(extract_m3u8_formats(fetch2, "https://example.com/bad.m3u8", "x",
                                          M3u8Opts{std::string("mp4")}));
        // Empty URL, non-fatal.
        CHECK(extract_m3u8_formats(fetch, "", "x", nf).empty());
    }
    // ---- Next.js v13 flight data ----
    {
        Value d = search_nextjs_v13_data(kNextjs, "x");
        CHECK_EQ(d.get_string("b"), "");  // "b" is an object, not a string
        const Value* b = d.find("b");
        CHECK(b && b->is_object());
        CHECK_NEAR(b->get_number("plain"), 42, 0);
        const Value* abc = d.find("abc");
        CHECK(abc && abc->is_object());
        CHECK_EQ(abc->get_string("title"), "Hello");
        // Non-fatal on a page without flight data.
        Value empty = search_nextjs_v13_data("<html></html>", "x", false);
        CHECK(empty.is_object() && empty.as_object().empty());
    }
    // ---- Nuxt ----
    {
        Value d = search_nuxt_data(kNuxt, "x");
        CHECK_EQ(d.get_string("title"), "T");
        CHECK_NEAR(d.get_number("count"), 3, 0);
        Value j = search_nuxt_json(kNuxtJson, "x");
        CHECK_EQ(j.get_string("title"), "Hello");
        CHECK_NEAR(j.get_number("n"), 42, 0);
        // Missing data, non-fatal.
        CHECK(search_nuxt_data("<html></html>", "x", "__NUXT__", false).as_object().empty());
        CHECK(search_nuxt_json("<html></html>", "x", false).as_object().empty());
        // resolve_nuxt_array errors: fatal throws, non-fatal warns + {}.
        CHECK_THROWS(resolve_nuxt_array(parse_json(R"([["Nope",1],"x"])"), "x", true));
        Value def = resolve_nuxt_array(parse_json(R"([["Nope",1],"x"])"), "x", false,
                                       Value::object({{"d", Value(1)}}));
        CHECK_NEAR(def.get_number("d"), 1, 0);
        // EmptyRef embedded-JSON amplification: ~4 MB of
        // "[[0],[0],...]" used to allocate ~370 MB inside the
        // reviver before devalue's budget rejected it. It must
        // now fail fast (fatal) / fall back (non-fatal).
        {
            std::string embedded = "[";
            for (int i = 0; i < 1000000; ++i) {
                if (i) embedded += ',';
                embedded += "[0]";
            }
            embedded += ']';
            Value::Array parsed;
            parsed.push_back(
                Value::array({Value("EmptyRef"), Value(1.0)}));
            parsed.push_back(Value(embedded));
            auto t0 = std::chrono::steady_clock::now();
            CHECK_THROWS(resolve_nuxt_array(Value(parsed), "x", true));
            double secs = std::chrono::duration<double>(
                              std::chrono::steady_clock::now() - t0)
                              .count();
            CHECK(secs < 10.0);
            Value fb = resolve_nuxt_array(
                Value(std::move(parsed)), "x", false,
                Value::object({{"d", Value(2)}}));
            CHECK_NEAR(fb.get_number("d"), 2, 0);
        }
        // A normal EmptyRef payload still resolves.
        {
            Value v = resolve_nuxt_array(
                parse_json(R"([["EmptyRef",1],"{\"k\": [1, 2]}"])"), "x", true);
            CHECK(v.is_object());
            CHECK_EQ(v.find("k")->as_array().size(), 2u);
        }
        // Many medium EmptyRefs share one budget: 100 x 20000-node
        // documents exceed it together though each fits alone.
        {
            std::string embedded = "[";
            for (int i = 0; i < 10000; ++i) {
                if (i) embedded += ',';
                embedded += "[0]";
            }
            embedded += ']';
            Value::Array root;
            Value::Array parsed;
            for (int i = 0; i < 100; ++i) root.push_back(Value((double)(i + 1)));
            parsed.push_back(Value(std::move(root)));
            for (int i = 0; i < 100; ++i)
                parsed.push_back(Value::array(
                    {Value("EmptyRef"), Value((double)(101 + i))}));
            for (int i = 0; i < 100; ++i) parsed.push_back(Value(embedded));
            CHECK_THROWS(resolve_nuxt_array(Value(std::move(parsed)), "x", true));
        }
    }
    // ---- JWPlayer ----
    {
        Value e = extract_jwplayer_data(kJwplayer, "x");
        CHECK_EQ(e.get_string("id"), "x");
        CHECK_EQ(e.get_string("title"), "Vid Title");
        CHECK_EQ(e.get_string("description"), "Desc");
        CHECK_EQ(e.get_string("thumbnail"), "https://example.com/t.jpg");
        CHECK_NEAR(e.get_number("duration"), 61.5, 1e-9);
        const Value* fmts = e.find("formats");
        CHECK(fmts && fmts->as_array().size() == 2);
        CHECK_EQ(fmts->as_array()[0].get_string("url"), "https://cdn.example.com/v.mp4");
        CHECK_EQ(fmts->as_array()[0].get_string("format_id"), "720p");
        CHECK_NEAR(fmts->as_array()[0].get_number("height"), 720, 0);
        CHECK_NEAR(fmts->as_array()[0].get_number("tbr"), 1500, 0);
        CHECK_EQ(fmts->as_array()[1].get_string("vcodec"), "none");
        const Value* subs = e.find("subtitles");
        const Value* en = subs ? subs->find("English") : nullptr;
        CHECK(en && en->as_array().size() == 1);
        CHECK_EQ(en->as_array()[0].get_string("url"), "https://cdn.example.com/en.vtt");
        // Flattened (no playlist) form.
        Value f = extract_jwplayer_data(kJwplayerFlat, "vid9");
        CHECK_EQ(f.get_string("id"), "vid9");
        CHECK_EQ(f.get_string("title"), "Solo");
        CHECK(f.find("formats")->as_array().size() == 1);
        CHECK_EQ(f.find("formats")->as_array()[0].get_string("url"),
                 "https://cdn.example.com/solo.mp4");
        // No jwplayer on the page.
        Value none = extract_jwplayer_data("<html></html>", "x");
        CHECK(none.is_array() && none.as_array().empty());
    }
    // ---- download helpers over the fake fetcher ----
    {
        auto fetch = fake_fetch({{"https://example.com/p", "<html>hi</html>"},
                                 {"https://example.com/j", "{\"a\": 1}"},
                                 {"https://example.com/x", "<config><file>http://cdn/x.mp4</file><title>T &amp; U</title></config>"}});
        auto page = download_webpage(fetch, "https://example.com/p", "v");
        CHECK(page && *page == "<html>hi</html>");
        CHECK(!download_webpage(fetch, "https://example.com/missing", "v", std::nullopt, false));
        CHECK_THROWS(download_webpage(fetch, "https://example.com/missing", "v"));
        auto j = download_json(fetch, "https://example.com/j", "v");
        CHECK(j && j->get_number("a") == 1.0);
        auto xml = download_xml(fetch, "https://example.com/x", "v");
        CHECK(xml);
        CHECK_EQ(xml_find_text(*xml, "file").value_or(""), "http://cdn/x.mp4");
        CHECK_EQ(xml_find_text(*xml, "title").value_or(""), "T & U");
        CHECK(!xml_find_text(*xml, "nope"));
        // is_valid_url: non-HTTP always valid; HTTP goes through the fetcher.
        CHECK(is_valid_url(fetch, "rtmp://example.com/live"));
        CHECK(is_valid_url(fetch, "https://example.com/p", "v"));
        CHECK(!is_valid_url(fetch, "https://example.com/missing", "v"));
    }
    // ---- yes_playlist / configuration_arg ----
    {
        Value params = parse_json(R"({"noplaylist": true, "extractor_args": {"myie": {"lang": ["EN", "FR"]}}})");
        CHECK(!yes_playlist(params, "pl1", "vid1"));
        Value params2 = parse_json(R"({})");
        CHECK(yes_playlist(params2, "pl1", "vid1"));
        CHECK(!yes_playlist(params2, std::nullopt, "vid1"));  // no playlist id
        CHECK(yes_playlist(params2, "pl1", std::nullopt));    // no video id
        auto langs = configuration_arg(params, "lang", "MyIE");
        CHECK_EQ(langs.size(), 2u);
        CHECK_EQ(langs[0], "en");  // lowercased by default
        CHECK_EQ(langs[1], "fr");
        auto langs_cs = configuration_arg(params, "lang", "myie", std::nullopt, true);
        CHECK_EQ(langs_cs[0], "EN");
        CHECK(configuration_arg(params, "nope", "myie").empty());
        auto def = configuration_arg(params, "nope", "myie", std::vector<std::string>{"d"});
        CHECK_EQ(def.size(), 1u);
        CHECK_EQ(def[0], "d");
    }

    // ---- m3u8 aggregate budget: variant count and the shared
    // manifest-URL bytes retained per format are capped. ----
    {
        std::string master = "#EXTM3U\n";
        for (int i = 0; i < 10000; ++i) {
            master += "#EXT-X-STREAM-INF:BANDWIDTH=" +
                      std::to_string(100000 + i) + "\nv" +
                      std::to_string(i) + ".m3u8\n";
        }
        auto [fmts, subs] = parse_m3u8_formats_and_subtitles(
            master, "https://example.com/master.m3u8",
            M3u8Opts{std::string("mp4")});
        CHECK_EQ(fmts.size(), (size_t)ManifestBudget::kMaxFormats);
        // Long shared base: retained-byte budget binds before
        // the count cap.
        std::string long_url = "https://example.com/" +
                               std::string(20000, 'a') +
                               "/master.m3u8";
        auto [fmts2, subs2] = parse_m3u8_formats_and_subtitles(
            master, long_url, M3u8Opts{std::string("mp4")});
        CHECK(!fmts2.empty());
        CHECK(fmts2.size() < (size_t)ManifestBudget::kMaxFormats);
    }


    // ---- m3u8 NAME / attribute charging: a long NAME copied
    // into every format_id (and format_note) used to be charged
    // nothing, so NAME x variant count retained gigabytes.
    // A pre-seeded small retained budget makes the charge
    // observable with a small fixture. ----
    {
        std::string name(256 << 10, 'n');
        std::string master = "#EXTM3U\n";
        for (int i = 0; i < 20; ++i) {
            master += "#EXT-X-STREAM-INF:BANDWIDTH=100000,NAME=\"" +
                      name + "\"\nv" + std::to_string(i) + ".m3u8\n";
        }
        M3u8Opts opts{std::string("mp4")};
        opts.budget = std::make_shared<ManifestBudget>();
        opts.budget->retained_bytes_left = 2 << 20;
        auto [fmts, subs] = parse_m3u8_formats_and_subtitles(
            master, "https://example.com/master.m3u8", opts);
        // 2 MiB / 256 KiB of NAME per format_id.
        CHECK(!fmts.empty());
        CHECK(fmts.size() <= 8u);
        CHECK(fmts[0].get_string("format_id").size() >= name.size());
    }
    {
        // Distinct audio groups, each retaining a long NAME in
        // the group table plus format_id/format_note copies.
        std::string name(256 << 10, 'n');
        std::string master = "#EXTM3U\n";
        for (int i = 0; i < 20; ++i) {
            master += "#EXT-X-MEDIA:TYPE=AUDIO,GROUP-ID=\"g" +
                      std::to_string(i) + "\",NAME=\"" + name +
                      "\",URI=\"a" + std::to_string(i) + ".m3u8\"\n";
        }
        M3u8Opts opts{std::string("mp4")};
        opts.budget = std::make_shared<ManifestBudget>();
        opts.budget->retained_bytes_left = 2 << 20;
        auto [fmts, subs] = parse_m3u8_formats_and_subtitles(
            master, "https://example.com/master.m3u8", opts);
        CHECK(!fmts.empty());
        CHECK(fmts.size() <= 4u);
    }
    {
        // One group NAME referenced by every variant via VIDEO=.
        std::string name(256 << 10, 'n');
        std::string master =
            "#EXTM3U\n#EXT-X-MEDIA:TYPE=VIDEO,GROUP-ID=\"g\",NAME=\"" +
            name + "\"\n";
        for (int i = 0; i < 20; ++i) {
            master += "#EXT-X-STREAM-INF:BANDWIDTH=100000,VIDEO=\"g\"\nv" +
                      std::to_string(i) + ".m3u8\n";
        }
        M3u8Opts opts{std::string("mp4")};
        opts.budget = std::make_shared<ManifestBudget>();
        opts.budget->retained_bytes_left = 2 << 20;
        auto [fmts, subs] = parse_m3u8_formats_and_subtitles(
            master, "https://example.com/master.m3u8", opts);
        CHECK(!fmts.empty());
        CHECK(fmts.size() <= 8u);
    }


    // ---- hls_split_discontinuity: variant playlists are
    // fetched once per URL, charged as sub-manifest hops, and
    // the index count is capped by the format budget. ----
    {
        // 200 variants sharing one media playlist: one fetch
        // for it, not one per variant.
        std::string media =
            "#EXTM3U\n#EXT-X-TARGETDURATION:10\n#EXTINF:10,\na.ts\n"
            "#EXT-X-DISCONTINUITY\n#EXTINF:10,\nb.ts\n"
            "#EXT-X-DISCONTINUITY\n#EXTINF:10,\nc.ts\n#EXT-X-ENDLIST\n";
        std::string master = "#EXTM3U\n";
        for (int i = 0; i < 200; ++i)
            master += "#EXT-X-STREAM-INF:BANDWIDTH=" +
                      std::to_string(100000 + i) + "\nv.m3u8\n";
        int fetches = 0;
        WebpageFetcher fetch =
            [&](const FetchRequest& req) -> std::optional<FetchResult> {
            ++fetches;
            if (req.url == "https://example.com/master.m3u8")
                return FetchResult{master, req.url};
            if (req.url == "https://example.com/v.m3u8")
                return FetchResult{media, req.url};
            return std::nullopt;
        };
        M3u8Opts opts{std::string("mp4")};
        opts.hls_split_discontinuity = true;
        opts.budget = std::make_shared<ManifestBudget>();
        auto [fmts, subs] = extract_m3u8_formats_and_subtitles(
            fetch, "https://example.com/master.m3u8", "x", opts);
        CHECK_EQ(fetches, 2);  // master + the shared variant
        CHECK_EQ(fmts.size(), 600u);  // 200 variants x 3 indices
        // The master document charges a hop and its bytes
        // too, like every other manifest fetch.
        CHECK_EQ(opts.budget->hops_left,
                 ManifestBudget::kMaxSubManifestHops - 2);
        CHECK_EQ(opts.budget->hop_bytes_left,
                 ManifestBudget::kMaxSubManifestBytes -
                     (long long)master.size() -
                     (long long)media.size());
    }
    {
        // Distinct variant URLs are bounded by the hop pool:
        // past it, variants are skipped instead of fetched.
        std::string media =
            "#EXTM3U\n#EXT-X-TARGETDURATION:10\n#EXTINF:10,\na.ts\n"
            "#EXT-X-DISCONTINUITY\n#EXTINF:10,\nb.ts\n#EXT-X-ENDLIST\n";
        std::string master = "#EXTM3U\n";
        for (int i = 0; i < 300; ++i)
            master += "#EXT-X-STREAM-INF:BANDWIDTH=100000\nv" +
                      std::to_string(i) + ".m3u8\n";
        int fetches = 0;
        WebpageFetcher fetch =
            [&](const FetchRequest& req) -> std::optional<FetchResult> {
            ++fetches;
            if (req.url == "https://example.com/master.m3u8")
                return FetchResult{master, req.url};
            return FetchResult{media, req.url};
        };
        M3u8Opts opts{std::string("mp4")};
        opts.hls_split_discontinuity = true;
        auto [fmts, subs] = extract_m3u8_formats_and_subtitles(
            fetch, "https://example.com/master.m3u8", "x", opts);
        // Master + variants together are the hop pool.
        CHECK_EQ(fetches,
                 (int)ManifestBudget::kMaxSubManifestHops);
        CHECK_EQ(fmts.size(),
                 (size_t)(ManifestBudget::kMaxSubManifestHops - 1) * 2);
    }
    {
        // A media playlist of nothing but discontinuities:
        // indices materialise only up to the format budget.
        std::string media = "#EXTM3U\n#EXT-X-TARGETDURATION:10\n";
        for (int i = 0; i < 200000; ++i)
            media += "#EXT-X-DISCONTINUITY\n#EXTINF:10,\na.ts\n";
        std::string master =
            "#EXTM3U\n#EXT-X-STREAM-INF:BANDWIDTH=100000\nv.m3u8\n";
        int fetches = 0;
        WebpageFetcher fetch =
            [&](const FetchRequest& req) -> std::optional<FetchResult> {
            ++fetches;
            if (req.url == "https://example.com/master.m3u8")
                return FetchResult{master, req.url};
            return FetchResult{media, req.url};
        };
        M3u8Opts opts{std::string("mp4")};
        opts.hls_split_discontinuity = true;
        auto t0 = std::chrono::steady_clock::now();
        auto [fmts, subs] = extract_m3u8_formats_and_subtitles(
            fetch, "https://example.com/master.m3u8", "x", opts);
        double secs = std::chrono::duration<double>(
                          std::chrono::steady_clock::now() - t0)
                          .count();
        if (secs >= 10.0)
            std::printf("m3u8 index case took %.2f s\n", secs);
        CHECK(secs < 5.0);
        CHECK_EQ(fetches, 2);
        CHECK_EQ(fmts.size(), (size_t)ManifestBudget::kMaxFormats);
    }
    {
        // Format budget already spent: nothing is fetched,
        // not even the master.
        std::string master = "#EXTM3U\n";
        for (int i = 0; i < 50; ++i)
            master += "#EXT-X-STREAM-INF:BANDWIDTH=100000\nv" +
                      std::to_string(i) + ".m3u8\n";
        int fetches = 0;
        WebpageFetcher fetch =
            [&](const FetchRequest& req) -> std::optional<FetchResult> {
            ++fetches;
            return FetchResult{master, req.url};
        };
        M3u8Opts opts{std::string("mp4")};
        opts.hls_split_discontinuity = true;
        opts.budget = std::make_shared<ManifestBudget>();
        opts.budget->formats_left = 0;
        auto [fmts, subs] = extract_m3u8_formats_and_subtitles(
            fetch, "https://example.com/master.m3u8", "x", opts);
        CHECK_EQ(fetches, 0);  // not even the master
        CHECK(fmts.empty());
    }

    // ---- JWPlayer plain sources / tracks are format-capped.
    {
        // 20000 plain sources used to produce 20000 formats:
        // plain entries bypassed the format budget that
        // manifest sources were charged against.
        Value::Array sources;
        for (int i = 0; i < 20000; ++i)
            sources.push_back(Value::object(
                {{"file", Value("https://cdn.example.com/v" +
                                std::to_string(i) + ".mp4")},
                 {"label", Value("720p")}}));
        Value data = Value::object(
            {{"title", Value("T")},
             {"sources", Value(std::move(sources))}});
        Value entry = parse_jwplayer_data(data, "x");
        const Value* fmts = entry.find("formats");
        CHECK(fmts && fmts->is_array());
        CHECK_EQ(fmts->as_array().size(),
                 (size_t)ManifestBudget::kMaxFormats);
    }
    {
        // Subtitle tracks draw from the same pool.
        Value::Array tracks;
        for (int i = 0; i < 20000; ++i)
            tracks.push_back(Value::object(
                {{"file", Value("https://cdn.example.com/s" +
                                std::to_string(i) + ".vtt")},
                 {"kind", Value("captions")},
                 {"label", Value("en")}}));
        Value data = Value::object(
            {{"title", Value("T")},
             {"file", Value("https://cdn.example.com/v.mp4")},
             {"tracks", Value(std::move(tracks))}});
        Value entry = parse_jwplayer_data(data, "x");
        const Value* subs = entry.find("subtitles");
        const Value* en = subs ? subs->find("en") : nullptr;
        CHECK(en && en->is_array());
        CHECK(en->as_array().size() <=
              (size_t)ManifestBudget::kMaxFormats);
    }

    // ---- m3u8 discontinuity indices are a count, not a
    // per-variant materialised list. ----
    {
        // A shared 256 KiB group NAME makes each format
        // expensive; 50000 variants over one variant playlist
        // with 5000 discontinuities used to rebuild (and
        // walk) a ~4000-entry index list per variant.
        std::string name(256 << 10, 'n');
        std::string master =
            "#EXTM3U\n#EXT-X-MEDIA:TYPE=VIDEO,GROUP-ID=\"g\","
            "NAME=\"" +
            name + "\"\n";
        for (int i = 0; i < 50000; ++i)
            master +=
                "#EXT-X-STREAM-INF:BANDWIDTH=100000,VIDEO=\"g\"\n"
                "v.m3u8\n";
        std::string media =
            "#EXTM3U\n#EXT-X-TARGETDURATION:10\n";
        for (int i = 0; i < 5000; ++i)
            media += "#EXT-X-DISCONTINUITY\n#EXTINF:10,\na.ts\n";
        int fetches = 0;
        WebpageFetcher fetch =
            [&](const FetchRequest& req) -> std::optional<FetchResult> {
            ++fetches;
            if (req.url == "https://example.com/master.m3u8")
                return FetchResult{master, req.url};
            return FetchResult{media, req.url};
        };
        M3u8Opts opts{std::string("mp4")};
        opts.hls_split_discontinuity = true;
        auto t0 = std::chrono::steady_clock::now();
        auto [fmts, subs] = extract_m3u8_formats_and_subtitles(
            fetch, "https://example.com/master.m3u8", "x", opts);
        double secs = std::chrono::duration<double>(
                          std::chrono::steady_clock::now() - t0)
                          .count();
        if (secs >= 5.0)
            std::printf("m3u8 index case took %.2f s\n", secs);
        // 10 s, not 5: under ASan this case measures ~5 s on
        // a loaded runner (the quadratic shape it guards
        // against took 13.1 s in a release build).
        CHECK(secs < 10.0);
        CHECK_EQ(fetches, 2);
        CHECK(!fmts.empty());
        CHECK(fmts.size() < 1000u);
    }

    // ---- is_valid_url validation fetches are hop/byte
    // charged when a budget is supplied. ----
    {
        int fetches = 0;
        WebpageFetcher fetch =
            [&](const FetchRequest& req) -> std::optional<FetchResult> {
            ++fetches;
            CHECK(req.max_bytes >= 0);
            return FetchResult{std::string(1000, 'x'), req.url};
        };
        auto budget = std::make_shared<ManifestBudget>();
        budget->hops_left = 2;
        CHECK(is_valid_url(fetch, "https://example.com/a.mp4",
                           "x", "video", {}, nullptr, budget));
        CHECK(is_valid_url(fetch, "https://example.com/b.mp4",
                           "x", "video", {}, nullptr, budget));
        // Hop pool spent: reported invalid, not fetched.
        CHECK(!is_valid_url(fetch, "https://example.com/c.mp4",
                            "x", "video", {}, nullptr, budget));
        CHECK_EQ(fetches, 2);
        CHECK_EQ(budget->hop_bytes_left,
                 ManifestBudget::kMaxSubManifestBytes - 2000);
    }

    // ---- raw download_xml is charged to the ambient budget
    // like download_xml_doc (it used to fetch outside the pool).
    {
        int fetches = 0;
        WebpageFetcher fetch =
            [&](const FetchRequest& req) -> std::optional<FetchResult> {
            ++fetches;
            CHECK(req.max_bytes >= 0);
            return FetchResult{std::string(1000, 'x'), req.url};
        };
        auto budget = std::make_shared<ManifestBudget>();
        budget->hops_left = 2;
        {
            ScopedManifestBudget scoped(budget);
            CHECK(download_xml(fetch, "https://example.com/a.xml", "x"));
            CHECK(download_xml(fetch, "https://example.com/b.xml", "x"));
            // Hop pool spent: refused, not fetched, no throw
            // even though fatal defaults to true.
            CHECK(!download_xml(fetch, "https://example.com/c.xml", "x"));
        }
        CHECK_EQ(fetches, 2);
        CHECK_EQ(budget->hop_bytes_left,
                 ManifestBudget::kMaxSubManifestBytes - 2000);
    }


    // ---- hls_split_discontinuity: master-scoped headers/data/
    // query are not resent to a cross-origin variant playlist.
    {
        std::string media =
            "#EXTM3U\n#EXT-X-TARGETDURATION:10\n#EXTINF:10,\na.ts\n"
            "#EXT-X-DISCONTINUITY\n#EXTINF:10,\nb.ts\n#EXT-X-ENDLIST\n";
        std::string master =
            "#EXTM3U\n"
            "#EXT-X-STREAM-INF:BANDWIDTH=100000\nsame.m3u8\n"
            "#EXT-X-STREAM-INF:BANDWIDTH=200000\n"
            "https://cdn.example.net/cross.m3u8\n";
        std::map<std::string, FetchRequest> seen;
        WebpageFetcher fetch =
            [&](const FetchRequest& req) -> std::optional<FetchResult> {
            seen[req.url] = req;
            if (req.url == "https://example.com/master.m3u8")
                return FetchResult{master, req.url};
            return FetchResult{media, req.url};
        };
        M3u8Opts opts{std::string("mp4")};
        opts.hls_split_discontinuity = true;
        std::map<std::string, std::string> headers = {
            {"Authorization", "Bearer secret"},
            {"Cookie", "sid=secret"},
            {"User-Agent", "UA"},
            {"Referer", "https://example.com/watch?v=1"},
        };
        auto [fmts, subs] = extract_m3u8_formats_and_subtitles(
            fetch, "https://example.com/master.m3u8", "x", opts,
            std::nullopt, std::string("token=secret"), headers,
            {{"token", "secret"}});
        CHECK_EQ(seen.size(), 3u);  // master + 2 variants
        const auto& m = seen["https://example.com/master.m3u8"];
        CHECK(m.headers.count("Authorization"));
        CHECK(m.data && *m.data == "token=secret");
        CHECK(m.query.count("token"));
        // Same-origin variant: master scope still applies.
        const auto& same = seen["https://example.com/same.m3u8"];
        CHECK(same.headers.count("Authorization"));
        CHECK(same.headers.count("Cookie"));
        CHECK(same.data && *same.data == "token=secret");
        CHECK(same.query.count("token"));
        // Cross-origin variant: sensitive headers, POST body and
        // query token all drop; safe headers survive and the
        // Referer shrinks to origin form.
        const auto& cross = seen["https://cdn.example.net/cross.m3u8"];
        CHECK(!cross.headers.count("Authorization"));
        CHECK(!cross.headers.count("Cookie"));
        CHECK_EQ(cross.headers.at("User-Agent"), "UA");
        CHECK_EQ(cross.headers.at("Referer"), "https://example.com/");
        CHECK(!cross.data.has_value());
        CHECK(cross.query.empty());
    }
    // ---- manifest Content-Type classification ----
    {
        using K = ManifestKind;
        CHECK(classify_manifest_content_type(
                  "application/vnd.apple.mpegurl") == K::Hls);
        CHECK(classify_manifest_content_type(
                  "Application/X-MpegURL; charset=utf-8") == K::Hls);
        CHECK(classify_manifest_content_type("audio/x-mpegurl") ==
              K::Hls);
        CHECK(classify_manifest_content_type(
                  "application/dash+xml") == K::Dash);
        CHECK(classify_manifest_content_type(
                  "application/f4m+xml") == K::F4m);
        CHECK(classify_manifest_content_type(
                  "application/smil+xml") == K::Smil);
        CHECK(classify_manifest_content_type(
                  "application/vnd.ms-sstr+xml") == K::Ism);
        CHECK(classify_manifest_content_type("text/xml") == K::Xml);
        CHECK(classify_manifest_content_type(
                  "application/rss+xml") == K::Xml);
        CHECK(classify_manifest_content_type("text/html") ==
              K::NotManifest);
        CHECK(classify_manifest_content_type(
                  "application/json; charset=utf-8") ==
              K::NotManifest);
        CHECK(classify_manifest_content_type("video/mp4") ==
              K::NotManifest);
        CHECK(classify_manifest_content_type("image/png") ==
              K::NotManifest);
        // Mislabelled / missing types stay acceptable.
        CHECK(classify_manifest_content_type("") == K::Unknown);
        CHECK(classify_manifest_content_type("text/plain") ==
              K::Unknown);
        CHECK(classify_manifest_content_type(
                  "application/octet-stream") == K::Unknown);
        CHECK(classify_manifest_content_type("not a type") ==
              K::Unknown);
        CHECK(classify_manifest_content_type(
                  std::string(2000, 'x')) == K::Unknown);
        // Duplicate headers joined with ", ": last wins.
        CHECK(classify_manifest_content_type(
                  "text/html, application/vnd.apple.mpegurl") ==
              K::Hls);
        CHECK(classify_manifest_content_type(
                  "application/vnd.apple.mpegurl, text/html") ==
              K::NotManifest);
        // Acceptability: specific vs generic XML vs mismatch.
        CHECK(manifest_content_type_acceptable(K::Dash, "text/xml"));
        CHECK(manifest_content_type_acceptable(K::Xml,
                                               "application/dash+xml"));
        CHECK(!manifest_content_type_acceptable(
            K::Hls, "application/dash+xml"));
        CHECK(!manifest_content_type_acceptable(K::Xml,
                                                "application/x-mpegurl"));
        CHECK(manifest_content_type_acceptable(K::Hls, "text/plain"));
        CHECK(manifest_content_type_acceptable(K::Unknown,
                                               "text/html"));
    }

    // ---- per-manifest size cap + Content-Type gate +
    // charge-at-least-retained, in the budgeted fetch ----
    {
        auto budget = std::make_shared<ManifestBudget>();
        long long seen_cap = -2;
        WebpageFetcher big =
            [&](const FetchRequest& req) -> std::optional<FetchResult> {
            seen_cap = req.max_bytes;
            FetchResult r{std::string(1001, 'x'), req.url};
            r.downloaded_bytes = 10;  // under-reports retained body
            return r;
        };
        auto res = request_webpage_budgeted(
            big, "https://example.com/m.m3u8", "x", std::nullopt,
            true, std::nullopt, {}, {}, budget, nullptr,
            ManifestKind::Hls, 1000);
        CHECK(!res);  // discarded, not thrown, even when fatal
        CHECK_EQ(seen_cap, 1000LL);  // cap passed to the fetcher
        // Charged the retained 1001 bytes, not the reported 10.
        CHECK_EQ(budget->hop_bytes_left,
                 ManifestBudget::kMaxSubManifestBytes - 1001);
        CHECK_EQ(budget->hops_left,
                 ManifestBudget::kMaxSubManifestHops - 1);
    }
    {
        // Valid HLS body, wrong Content-Type: no formats.
        // Same body as text/plain (mislabelled CDN): formats.
        for (const char* ct :
             {"text/html", "application/dash+xml", "video/mp4"}) {
            WebpageFetcher fetch =
                [ct](const FetchRequest& req)
                -> std::optional<FetchResult> {
                FetchResult r{std::string(kM3u8Media), req.url};
                r.content_type = ct;
                return r;
            };
            int warnings = 0;
            auto [fmts, subs] = extract_m3u8_formats_and_subtitles(
                fetch, "https://example.com/m.m3u8", "x",
                M3u8Opts{}, std::nullopt, std::nullopt, {}, {},
                [&](const std::string&) { ++warnings; });
            CHECK(fmts.empty());
            CHECK_EQ(warnings, 1);
        }
        WebpageFetcher fetch =
            [](const FetchRequest& req) -> std::optional<FetchResult> {
            FetchResult r{std::string(kM3u8Media), req.url};
            r.content_type = "text/plain";
            return r;
        };
        auto [fmts, subs] = extract_m3u8_formats_and_subtitles(
            fetch, "https://example.com/m.m3u8", "x", M3u8Opts{});
        CHECK_EQ(fmts.size(), 1u);
    }
    {
        // download_xml rejects an HLS Content-Type, accepts XML.
        WebpageFetcher fetch =
            [](const FetchRequest& req) -> std::optional<FetchResult> {
            FetchResult r{std::string("<x/>"), req.url};
            r.content_type = req.url.find("hls") != std::string::npos
                                 ? "application/x-mpegurl"
                                 : "application/rss+xml";
            return r;
        };
        CHECK(!download_xml(fetch, "https://example.com/hls.xml",
                            "x"));
        CHECK(download_xml(fetch, "https://example.com/feed.xml",
                           "x"));
    }
    // ---- m3u8 variant parity (oracle: yt-dlp 2026.12.12
    // _parse_m3u8_formats_and_subtitles on these fixtures) ----
    {
        auto parse1 = [](const std::string& doc) {
            return parse_m3u8_formats_and_subtitles(
                doc, "https://ex.com/master.m3u8", M3u8Opts{});
        };
        // Audio-only CODECS: vcodec='none' fill, ext m4a,
        // dynamic_range present (null).
        {
            auto [fmts, subs] = parse1(
                "#EXTM3U\n#EXT-X-STREAM-INF:BANDWIDTH=128000,"
                "CODECS=\"mp4a.40.2\"\na.m3u8\n");
            CHECK_EQ(fmts.size(), 1u);
            CHECK_EQ(fmts[0].get_string("vcodec"), "none");
            CHECK_EQ(fmts[0].get_string("acodec"), "mp4a.40.2");
            CHECK_EQ(fmts[0].get_string("ext"), "m4a");
            CHECK(fmts[0].contains("dynamic_range"));
            CHECK(fmts[0].find("dynamic_range")->is_null());
        }
        // Video-only CODECS: acodec='none' fill.
        {
            auto [fmts, subs] = parse1(
                "#EXTM3U\n#EXT-X-STREAM-INF:BANDWIDTH=800000,"
                "CODECS=\"avc1.640028\"\nv.m3u8\n");
            CHECK_EQ(fmts[0].get_string("acodec"), "none");
            CHECK_EQ(fmts[0].get_string("ext"), "mp4");
        }
        // Subtitle-codec-only: both sides 'none', ext m4a.
        {
            auto [fmts, subs] = parse1(
                "#EXTM3U\n#EXT-X-STREAM-INF:BANDWIDTH=1000,"
                "CODECS=\"wvtt\"\ns.m3u8\n");
            CHECK_EQ(fmts[0].get_string("vcodec"), "none");
            CHECK_EQ(fmts[0].get_string("acodec"), "none");
            CHECK_EQ(fmts[0].get_string("scodec"), "wvtt");
            CHECK_EQ(fmts[0].get_string("ext"), "m4a");
        }
        // Two unknown codecs: no dynamic_range key at all.
        {
            auto [fmts, subs] = parse1(
                "#EXTM3U\n#EXT-X-STREAM-INF:BANDWIDTH=1000,"
                "CODECS=\"foo,bar\"\nv.m3u8\n");
            CHECK_EQ(fmts[0].get_string("vcodec"), "foo");
            CHECK_EQ(fmts[0].get_string("acodec"), "bar");
            CHECK(!fmts[0].contains("dynamic_range"));
        }
        // Empty NAME on STREAM-INF falls through to VIDEO group.
        {
            auto [fmts, subs] = parse1(
                "#EXTM3U\n#EXT-X-MEDIA:TYPE=VIDEO,GROUP-ID=\"g\","
                "NAME=\"HD\"\n#EXT-X-STREAM-INF:BANDWIDTH=800000,"
                "NAME=\"\",VIDEO=\"g\"\nv.m3u8\n");
            CHECK_EQ(fmts.size(), 1u);
            CHECK_EQ(fmts[0].get_string("format_id"), "HD");
        }
        // Empty MEDIA fields / URIs produce no formats or subs.
        {
            auto [fmts, subs] = parse1(
                "#EXTM3U\n"
                "#EXT-X-MEDIA:TYPE=AUDIO,GROUP-ID=\"a\",NAME=\"\","
                "URI=\"a.m3u8\"\n"
                "#EXT-X-MEDIA:TYPE=AUDIO,GROUP-ID=\"\",NAME=\"X\","
                "URI=\"b.m3u8\"\n"
                "#EXT-X-MEDIA:TYPE=SUBTITLES,GROUP-ID=\"s\","
                "NAME=\"S\",LANGUAGE=\"\",URI=\"\"\n"
                "#EXT-X-MEDIA:TYPE=AUDIO,GROUP-ID=\"a2\","
                "NAME=\"Y\",URI=\"\"\n"
                "#EXT-X-STREAM-INF:BANDWIDTH=800000\nv.m3u8\n");
            CHECK_EQ(fmts.size(), 1u);
            CHECK_EQ(fmts[0].get_string("format_id"), "800");
            CHECK(subs.as_object().empty());
        }
        // BANDWIDTH=0: format_id falls back to len(formats).
        {
            auto [fmts, subs] = parse1(
                "#EXTM3U\n#EXT-X-STREAM-INF:BANDWIDTH=0\nv0.m3u8\n"
                "#EXT-X-STREAM-INF:BANDWIDTH=0\nv1.m3u8\n");
            CHECK_EQ(fmts.size(), 2u);
            CHECK_EQ(fmts[0].get_string("format_id"), "0");
            CHECK_EQ(fmts[1].get_string("format_id"), "1");
            CHECK_NEAR(fmts[1].get_number("tbr"), 0, 0);
        }
        // PROGRESSIVE-URI: every "hls-" is replaced; an empty
        // PROGRESSIVE-URI adds no format.
        {
            M3u8Opts opts;
            opts.m3u8_id = "hls";
            auto [fmts, subs] = parse_m3u8_formats_and_subtitles(
                "#EXTM3U\n#EXT-X-STREAM-INF:BANDWIDTH=800000,"
                "NAME=\"hls-x\","
                "PROGRESSIVE-URI=\"https://ex.com/p.mp4\"\nv.m3u8\n",
                "https://ex.com/master.m3u8", opts);
            CHECK_EQ(fmts.size(), 2u);
            CHECK_EQ(fmts[0].get_string("format_id"), "hls-hls-x");
            CHECK_EQ(fmts[1].get_string("format_id"), "http-http-x");
            auto [fmts2, subs2] = parse1(
                "#EXTM3U\n#EXT-X-STREAM-INF:BANDWIDTH=800000,"
                "PROGRESSIVE-URI=\"\"\nv.m3u8\n");
            CHECK_EQ(fmts2.size(), 1u);
        }
        // Huge RESOLUTION saturates instead of throwing;
        // BANDWIDTH=inf yields no tbr and a len() format_id.
        {
            auto [fmts, subs] = parse1(
                "#EXTM3U\n#EXT-X-STREAM-INF:BANDWIDTH=800000,"
                "RESOLUTION=99999999999999999999x1080\nv.m3u8\n");
            CHECK_NEAR(fmts[0].get_number("width"), 1.0e15, 0);
            CHECK_NEAR(fmts[0].get_number("height"), 1080, 0);
            auto [fmts2, subs2] = parse1(
                "#EXTM3U\n#EXT-X-STREAM-INF:BANDWIDTH=inf\nv.m3u8\n");
            CHECK_EQ(fmts2.size(), 1u);
            CHECK(fmts2[0].find("tbr")->is_null());
            CHECK_EQ(fmts2[0].get_string("format_id"), "0");
        }
        // Audio-group quality tie: stable order (g2 low, g1 high).
        {
            auto [fmts, subs] = parse1(
                "#EXTM3U\n"
                "#EXT-X-MEDIA:TYPE=AUDIO,GROUP-ID=\"g2\","
                "NAME=\"A2\",URI=\"a2.m3u8\"\n"
                "#EXT-X-MEDIA:TYPE=AUDIO,GROUP-ID=\"g1\","
                "NAME=\"A1\",URI=\"a1.m3u8\"\n"
                "#EXT-X-STREAM-INF:BANDWIDTH=800000,"
                "CODECS=\"avc1.1,mp4a.1\",AUDIO=\"g2\"\nv2.m3u8\n"
                "#EXT-X-STREAM-INF:BANDWIDTH=800000,"
                "CODECS=\"avc1.1,mp4a.1\",AUDIO=\"g1\"\nv1.m3u8\n");
            CHECK_EQ(fmts.size(), 4u);
            CHECK_EQ(fmts[0].get_string("format_note"), "A2, low");
            CHECK_NEAR(fmts[0].get_number("source_preference"), 0, 0);
            CHECK_EQ(fmts[1].get_string("format_note"), "A1, high");
            CHECK_NEAR(fmts[1].get_number("source_preference"), 1, 0);
        }
        // VOD duration: whole-token, finite only.
        {
            auto d = parse_m3u8_vod_duration(
                "#EXTM3U\n#EXT-X-TARGETDURATION:10\n#EXTINF:10abc,\n"
                "a.ts\n#EXTINF:5,\nb.ts\n#EXT-X-ENDLIST\n", "x");
            CHECK(d && *d == 5.0);
            CHECK(!parse_m3u8_vod_duration(
                "#EXTM3U\n#EXTINF:inf,\na.ts\n#EXT-X-ENDLIST\n",
                "x"));
        }
    }
    // ---- m3u8 Python-falsy attributes (worker8 live audit):
    // empty NAME/URI/LANGUAGE/group, zero BANDWIDTH, huge
    // RESOLUTION, idx 0 and progressive replace-all. ----
    {
        const char* master =
            "#EXTM3U\n"
            "#EXT-X-MEDIA:TYPE=SUBTITLES,GROUP-ID=\"s\",NAME=\"x\","
            "LANGUAGE=\"\",URI=\"subs.m3u8\"\n"
            "#EXT-X-MEDIA:TYPE=AUDIO,GROUP-ID=\"\",NAME=\"a\","
            "URI=\"a.m3u8\"\n"
            "#EXT-X-MEDIA:TYPE=AUDIO,GROUP-ID=\"g\",NAME=\"a\",URI=\"\"\n"
            "#EXT-X-STREAM-INF:BANDWIDTH=0,NAME=\"\","
            "RESOLUTION=99999999999999999999x720,"
            "PROGRESSIVE-URI=\"https://example.com/p.mp4\","
            "YT-EXT-AUDIO-CONTENT-ID=\"\"\n"
            "https://example.com/v.m3u8\n";
        M3u8Opts opts{std::string("mp4")};
        opts.m3u8_id = "hls-hls";
        auto [fmts, subs] = parse_m3u8_formats_and_subtitles(
            master, "https://example.com/master.m3u8", opts);
        CHECK_EQ(fmts.size(), 2u);  // variant + progressive only
        CHECK_EQ(fmts[0].get_string("format_id"), "hls-hls-0");
        CHECK_EQ(fmts[1].get_string("format_id"), "http-http-0");
        CHECK_NEAR(fmts[0].get_number("width"), 1.0e15, 0);  // maintained cap
        CHECK(!fmts[0].contains("language"));
        const Value* und = subs.find("und");
        CHECK(und && und->is_array() && und->as_array().size() == 1);
        // join_nonempty drops idx 0 (filter(None, ...)).
        M3u8Opts split{std::string("mp4")};
        split.m3u8_id = "hls";
        split.hls_split_discontinuity = true;
        auto [parts, no_subs] = parse_m3u8_formats_and_subtitles(
            "#EXTM3U\n#EXT-X-TARGETDURATION:10\n#EXTINF:10,\na.ts\n"
            "#EXT-X-DISCONTINUITY\n#EXTINF:10,\nb.ts\n#EXT-X-ENDLIST\n",
            "https://example.com/media.m3u8", split);
        CHECK_EQ(parts.size(), 2u);
        CHECK_EQ(parts[0].get_string("format_id"), "hls");
        CHECK_EQ(parts[1].get_string("format_id"), "hls-1");
    }
    // ---- m3u8 master: RESOLUTION / USP bitrate scans ----
    // (hand scans replacing per-variant regex compilation; the
    // expected values are the regexes' leftmost-match results)
    {
        auto one = [](const std::string& stream_inf,
                      const std::string& url_line) {
            std::string doc = "#EXTM3U\n#EXT-X-STREAM-INF:" + stream_inf +
                              "\n" + url_line + "\n";
            auto [fmts, subs] = parse_m3u8_formats_and_subtitles(
                doc, "https://example.com/master.m3u8", M3u8Opts{});
            return fmts;
        };
        // RESOLUTION: first digit-run pair wins, junk around it ok.
        auto f = one("BANDWIDTH=1000,RESOLUTION=1280X720", "v.m3u8");
        CHECK_EQ(f.size(), 1u);
        CHECK_NEAR(f[0].get_number("width"), 1280, 0);
        CHECK_NEAR(f[0].get_number("height"), 720, 0);
        f = one("BANDWIDTH=1000,RESOLUTION=12xb34x56", "v.m3u8");
        CHECK_NEAR(f[0].get_number("width"), 34, 0);
        CHECK_NEAR(f[0].get_number("height"), 56, 0);
        f = one("BANDWIDTH=1000,RESOLUTION=1280x", "v.m3u8");
        CHECK(!f[0].contains("width"));
        // USP: audio bitrate, with and without the -video group.
        f = one("BANDWIDTH=1000",
                "https://cdn.example.com/audio%3D128000-video%3D2500000.m3u8");
        CHECK_NEAR(f[0].get_number("abr"), 128, 0);
        CHECK_NEAR(f[0].get_number("vbr"), 2500, 0);
        f = one("BANDWIDTH=1000", "https://cdn.example.com/audio=64000.m3u8");
        CHECK_NEAR(f[0].get_number("abr"), 64, 0);
        CHECK(f[0].find("vbr")->is_null());
        // '=' not followed by a digit does not match; a later one does.
        f = one("BANDWIDTH=1000",
                "https://cdn.example.com/audio=x&b=96000.m3u8");
        CHECK_NEAR(f[0].get_number("abr"), 96, 0);
        // No audio marker: no abr/vbr keys at all.
        f = one("BANDWIDTH=1000", "https://cdn.example.com/video=2500000.m3u8");
        CHECK(!f[0].contains("abr"));
        // Many variants past the format cap: truncated, first ones kept.
        std::string doc = "#EXTM3U\n";
        for (int i = 0; i < 6000; ++i) {
            doc += "#EXT-X-STREAM-INF:BANDWIDTH=" +
                   std::to_string(1000000 + i) +
                   ",RESOLUTION=640x360\nvariant" + std::to_string(i) +
                   ".m3u8\n";
        }
        auto [fmts, subs] = parse_m3u8_formats_and_subtitles(
            doc, "https://example.com/master.m3u8", M3u8Opts{});
        CHECK_EQ(fmts.size(), (size_t)ManifestBudget::kMaxFormats);
        CHECK_EQ(fmts.front().get_string("url"),
                 "https://example.com/variant0.m3u8");
        CHECK_NEAR(fmts.back().get_number("width"), 640, 0);
    }
    // ---- m3u8 VOD duration: EXTINF number shapes ----
    {
        auto dur = [](const std::string& extinf) {
            return parse_m3u8_vod_duration(
                "#EXTM3U\n#EXTINF:" + extinf + ",\nseg.ts\n#EXT-X-ENDLIST\n",
                "x");
        };
        auto d = dur("6.006");
        CHECK(d && *d == 6.0);
        d = dur(" 6.5");  // stod fallback: leading space
        CHECK(d && *d == 6.0);
        d = dur("+6.5");  // stod fallback: leading '+'
        CHECK(d && *d == 6.0);
        CHECK(!dur("abc"));   // bad duration counts as 0
        CHECK(!dur(""));      // empty counts as 0
        d = dur("1e2");
        CHECK(d && *d == 100.0);
    }


    // parse_m3u8_attributes: regex-equivalence shapes.
    {
        auto a = parse_m3u8_attributes(
            "BANDWIDTH=1000,CODECS=\"avc1.64001f,mp4a.40.2\",RESOLUTION=640x360");
        CHECK_EQ(a["BANDWIDTH"], "1000");
        CHECK_EQ(a["CODECS"], "avc1.64001f,mp4a.40.2");
        CHECK_EQ(a["RESOLUTION"], "640x360");
        a = parse_m3u8_attributes("URI=\"key\\\"x.bin\",METHOD=AES-128");
        CHECK_EQ(a["URI"], "key\\\"x.bin");
        CHECK_EQ(a["METHOD"], "AES-128");
        a = parse_m3u8_attributes("URI=\"unclosed,METHOD=NONE");
        CHECK_EQ(a["URI"], "\"unclosed");
        CHECK_EQ(a["METHOD"], "NONE");
        a = parse_m3u8_attributes("junk A=1,,B=,C=3");
        CHECK_EQ(a["A"], "1");
        CHECK_EQ(a["B"], "");
        CHECK_EQ(a["C"], "3");
        CHECK(a.find("junk") == a.end());
        a = parse_m3u8_attributes("A=1,A=2");
        CHECK_EQ(a["A"], "2");  // last duplicate wins
        a = parse_m3u8_attributes("A=b=c");
        CHECK_EQ(a["A"], "b=c");
    }

    return test_finish("extractor_net");
}
