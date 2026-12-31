// Fuzz-style robustness tests for the parsers that consume untrusted
// remote input (manifests, JS player code, JSON, URLs, filenames).
//
// Deterministic: a fixed-seed xorshift PRNG mutates seed corpora, so a
// failure reproduces byte-for-byte on every machine.  The contract
// under test is only "never crash, never hang, never read/write out of
// bounds" -- a parser may return an error/empty result or throw, both
// are fine.  Under the ASan/UBSan CI job any memory/UB bug in these
// paths aborts the test binary and fails the job.
//
// Sizes are kept ctest-friendly (a few thousand small mutations per
// parser, plus a handful of large/deep boundary inputs).
#include <cstdint>
#include <cstdio>
#include <optional>
#include <string>
#include <vector>

#include "test_common.hpp"
#include "cookies.hpp"
#include "devalue.hpp"
#include "downloader_f4m.hpp"
#include "downloader_hls.hpp"
#include "extractor_common.hpp"
#include "extractor_manifests.hpp"
#include "extractor_net.hpp"
#include "infodict.hpp"
#include "jsinterp.hpp"
#include "pp_metadataparser.hpp"
#include "utils_html.hpp"
#include "utils_misc.hpp"
#include "utils_parse.hpp"
#include "utils_str.hpp"
#include "utils_url.hpp"
#include "webvtt.hpp"
#include "xml_mini.hpp"

using namespace ytdlp;

namespace {

// xorshift64*: tiny, portable, identical output everywhere.
struct Rng {
    uint64_t s;
    explicit Rng(uint64_t seed) : s(seed ? seed : 0x9e3779b97f4a7c15ULL) {}
    uint64_t next() {
        s ^= s >> 12;
        s ^= s << 25;
        s ^= s >> 27;
        return s * 0x2545F4914F6CDD1DULL;
    }
    size_t below(size_t n) { return n ? static_cast<size_t>(next() % n) : 0; }
};

// Bytes that tend to break parsers: delimiters, quotes, NUL/control,
// invalid UTF-8 lead/continuation bytes, format-string bait.
const char kInteresting[] =
    "\x00\x01\x08\x09\x0a\x0d\x1b\x7f\"'\\<>/[]{}()=,:;#?&%@!$*+-._~|^\x80\xbf\xc3\xe2\xf0\xff";

std::string mutate(Rng& rng, const std::string& seed) {
    std::string s = seed;
    size_t rounds = 1 + rng.below(8);
    for (size_t r = 0; r < rounds; ++r) {
        switch (rng.below(6)) {
            case 0:  // flip a byte
                if (!s.empty())
                    s[rng.below(s.size())] = static_cast<char>(rng.next() & 0xff);
                break;
            case 1:  // insert interesting byte(s)
                s.insert(rng.below(s.size() + 1), 1,
                         kInteresting[rng.below(sizeof(kInteresting) - 1)]);
                break;
            case 2:  // delete a span
                if (s.size() > 1) {
                    size_t at = rng.below(s.size());
                    s.erase(at, 1 + rng.below(s.size() - at > 16 ? 16 : s.size() - at));
                }
                break;
            case 3:  // duplicate a span (nesting / repetition growth)
                if (!s.empty()) {
                    size_t at = rng.below(s.size());
                    size_t len = 1 + rng.below(s.size() - at > 32 ? 32 : s.size() - at);
                    s.insert(at, s.substr(at, len));
                }
                break;
            case 4:  // truncate
                if (!s.empty()) s.resize(rng.below(s.size()));
                break;
            default:  // splice in a chunk of the seed again
                if (!seed.empty())
                    s.insert(rng.below(s.size() + 1),
                             seed.substr(rng.below(seed.size()), 1 + rng.below(24)));
                break;
        }
        if (s.size() > 8192) s.resize(8192);  // keep each case small
    }
    return s;
}

std::string repeat(const std::string& unit, size_t n) {
    std::string s;
    s.reserve(unit.size() * n);
    for (size_t i = 0; i < n; ++i) s += unit;
    return s;
}

// Run fn(input) for every corpus seed, mutated `iters` times each.
// Any exception is an acceptable parser verdict; escaping the process
// (crash/hang/sanitizer abort) is the failure this test exists for.
template <typename F>
void fuzz(const char* /*name*/, const std::vector<std::string>& corpus, int iters, F&& fn) {
    Rng rng(0xC0FFEE123456789ULL);
    for (const auto& seed : corpus) {
        fn(seed);
        for (int i = 0; i < iters; ++i) fn(mutate(rng, seed));
    }
}

template <typename F>
void swallow(F&& fn) {
    try {
        fn();
    } catch (...) {
        // Throwing on malformed input is a valid outcome.
    }
}

const std::vector<std::string>& json_corpus() {
    static const std::vector<std::string> c = {
        R"({"a":[1,2.5,"x",true,null],"b":{"c":"\u00e9\ud83d\ude00"}})",
        R"([[[[[1]]]],{"k":"v"},-1.5e+300,0.1])",
        R"({"":"", "dup":1, "dup":2, "esc":"\"\\\/\b\f\n\r\t"})",
        "123456789012345678901234567890",
        R"("lone surrogate: \ud800 and \udc00")",
    };
    return c;
}

void test_json() {
    fuzz("json", json_corpus(), 500, [](const std::string& s) {
        swallow([&] {
            Value v = parse_json(s);
            (void)v.dump();  // serializer must survive whatever parsed
        });
    });
    // Boundary: deep nesting must error out, not overflow the stack
    // (parser, serializer and Value destructor are all recursive).
    for (size_t depth : {100, 1000, 100000}) {
        std::string deep = repeat("[", depth) + "1" + repeat("]", depth);
        swallow([&] { (void)parse_json(deep).dump(); });
        std::string deep_obj = repeat("{\"a\":", depth) + "1" + repeat("}", depth);
        swallow([&] { (void)parse_json(deep_obj).dump(); });
        std::string unclosed = repeat("[", depth);
        swallow([&] { (void)parse_json(unclosed); });
    }
    // Huge flat inputs.
    swallow([] { (void)parse_json("[" + repeat("1,", 200000) + "1]"); });
    swallow([] { (void)parse_json("\"" + std::string(1000000, 'a') + "\""); });
    swallow([] { (void)parse_json(repeat("{\"k\":1,", 50000) + "\"z\":2}"); });
    // devalue resolution over fuzzed JSON values (index-graph walker).
    fuzz("devalue", json_corpus(), 300, [](const std::string& s) {
        swallow([&] { (void)devalue_parse_iter(parse_json(s)); });
    });
    swallow([] {
        (void)devalue_parse_iter(parse_json(
            R"([["Date",1],["RegExp",2,3],-1,999999999,"x"])"));
    });
    CHECK(true);  // reached here without crashing
}

void test_m3u8() {
    static const std::vector<std::string> corpus = {
        "#EXTM3U\n#EXT-X-VERSION:3\n#EXT-X-TARGETDURATION:10\n"
        "#EXTINF:9.009,\nseg1.ts\n#EXTINF:9.009,\nseg2.ts\n#EXT-X-ENDLIST\n",
        "#EXTM3U\n#EXT-X-STREAM-INF:BANDWIDTH=1280000,RESOLUTION=640x360,CODECS=\"avc1.4d401f,mp4a.40.2\"\n"
        "low.m3u8\n#EXT-X-STREAM-INF:BANDWIDTH=2560000\nmid.m3u8\n"
        "#EXT-X-MEDIA:TYPE=AUDIO,GROUP-ID=\"aud\",NAME=\"en\",URI=\"a.m3u8\"\n",
        "#EXTM3U\n#EXT-X-KEY:METHOD=AES-128,URI=\"key.bin\",IV=0x1234\n"
        "#EXT-X-MAP:URI=\"init.mp4\",BYTERANGE=\"720@0\"\n#EXTINF:4,\n#EXT-X-BYTERANGE:1000@2000\nseg.m4s\n",
        "#EXTM3U\n#EXT-X-DISCONTINUITY\n#EXTINF:-1,\nhttp://x/y.ts?a=b&c=d\n"
        "#EXT-X-PROGRAM-DATE-TIME:2026-01-01T00:00:00Z\n",
    };
    HlsFD hls;
    fuzz("m3u8", corpus, 400, [&](const std::string& s) {
        swallow([&] { (void)parse_m3u8_formats_and_subtitles(s, "https://example.com/v.m3u8"); });
        swallow([&] { (void)parse_m3u8_vod_duration(s); });
        swallow([&] { (void)HlsFD::count_fragments(s); });
        swallow([&] { (void)HlsFD::has_drm(s); });
        swallow([&] { (void)HlsFD::can_download(s, Value::object({})); });
        swallow([&] {
            std::vector<Fragment> out;
            (void)hls.build_fragments(s, "https://example.com/v.m3u8",
                                      Value::object({}), -1, out);
        });
    });
    // Boundary: giant attribute values / counts / line counts.
    swallow([] {
        (void)parse_m3u8_formats_and_subtitles(
            "#EXTM3U\n#EXT-X-STREAM-INF:BANDWIDTH=99999999999999999999,RESOLUTION=99999x99999\nx.m3u8\n",
            "https://example.com/v.m3u8");
    });
    swallow([] {
        (void)parse_m3u8_formats_and_subtitles(
            "#EXTM3U\n" + repeat("#EXTINF:1,\nseg.ts\n", 50000),
            "https://example.com/v.m3u8");
    });
    swallow([] {
        (void)HlsFD::count_fragments("#EXTM3U\n" + std::string(1000000, '#'));
    });
    CHECK(true);
}

void test_js() {
    static const std::vector<std::string> corpus = {
        "function f(a){var b=a.split('');b.reverse();return b.join('');}",
        "var o={x:1,y:[1,2,3],z:function(n){return n*n;}};",
        "function g(a){for(var i=0;i<3;i++){a=a.slice(1)+a[0];}return a;}",
        "function h(a){return a.replace(/x/g,'y').substring(1,3);}",
    };
    fuzz("js", corpus, 60, [](const std::string& s) {
        swallow([&] {
            JSInterpreter js(s);
            js.set_loop_limits(50000, 0.5);
            (void)js.call_function("f", {JSValue::string("hello")});
        });
        swallow([&] {
            JSInterpreter js(s);
            js.set_loop_limits(50000, 0.5);
            (void)js.extract_object("o");
        });
        swallow([&] { (void)js_to_json(s); });
        swallow([&] { (void)strip_jsonp(s); });
    });
    // Boundary: deep expression nesting / huge literals / long chains.
    // The interpreter has recursion + loop budgets; these must trip a
    // budget (throw), not the C++ stack or an endless loop.
    swallow([] {
        JSInterpreter js("function f(){return " + repeat("(", 5000) + "1" +
                         repeat(")", 5000) + ";}");
        (void)js.call_function("f");
    });
    swallow([] {
        JSInterpreter js("function f(){return " + repeat("1+", 2000) + "1;}");
        (void)js.call_function("f");
    });
    swallow([] {
        JSInterpreter js("var o=" + repeat("[", 5000) + "1" + repeat("]", 5000) + ";");
        (void)js.extract_object("o");
    });
    swallow([] {
        JSInterpreter js("function f(){var s='';for(var i=0;i<999999999;i++){s+='x';}return s;}");
        js.set_loop_limits(100000, 2.0);
        (void)js.call_function("f");
    });
    swallow([] {
        JSInterpreter js(std::string(20000000, 'a'));  // over code-size cap
        (void)js.call_function("f");
    });
    CHECK(true);
}

void test_url_and_filename() {
    static const std::vector<std::string> corpus = {
        "https://user:pass@example.com:8080/a/b/c.mp4?x=1&y=%20#frag",
        "http://[::1]:80/%e2%82%ac?q=a+b&r=%zz",
        "//cdn.example.com/path/../file.m3u8?token=abc%3D%3D",
        "https://example.com/\"'><script>alert(1)</script>",
        "ftp://example.com/a b\\c|d<e>f:g*h?i",
    };
    fuzz("url", corpus, 500, [](const std::string& s) {
        swallow([&] { (void)sanitize_url(s); });
        swallow([&] { (void)urljoin("https://example.com/a/b/", s); });
        swallow([&] { (void)urljoin(s, "rel/path"); });
        swallow([&] { (void)parse_qs(s); });
        swallow([&] { (void)extract_basic_auth(s); });
        swallow([&] { (void)get_domain(s); });
        swallow([&] { (void)url_basename(s); });
        swallow([&] { (void)determine_ext(s); });
        swallow([&] { (void)url_unquote(s); });
        swallow([&] { (void)url_quote(s); });
        swallow([&] { (void)iri_to_uri(s); });
        swallow([&] { (void)disposition_filename(s); });
        swallow([&] { (void)unsmuggle_url(s); });
        // Filename sanitizers: the result must never contain a path
        // separator or control character, whatever went in.
        for (bool restricted : {false, true}) {
            std::string out = sanitize_filename(s, restricted);
            CHECK(out.find('/') == std::string::npos);
            CHECK(out.find('\\') == std::string::npos);
            for (unsigned char ch : out) CHECK(ch >= 0x20 && ch != 0x7f);
        }
        swallow([&] { (void)sanitize_path(s, true, true); });
        swallow([&] { (void)sanitize_path(s, true, false); });
        swallow([&] { (void)replace_extension(s, s); });
        swallow([&] { (void)prepend_extension(s, s, std::nullopt); });
    });
    // Boundary: very long names/URLs, dot-only and device names.
    std::string huge(100000, 'a');
    CHECK(sanitize_filename(huge).size() <= huge.size());
    swallow([&] { (void)sanitize_url("https://example.com/" + huge); });
    swallow([&] { (void)urljoin("https://example.com/", huge); });
    swallow([&] { (void)urljoin(huge, "rel/path"); });
    swallow([&] { (void)base_url("https://example.com/" + huge); });
    swallow([&] { (void)determine_ext("https://example.com/f." + huge); });
    swallow([&] { (void)clean_podcast_url(huge); });
    for (const char* name : {"..", ".", "...", "CON", "con.txt", "COM1", "aux",
                             "..\\..\\evil", "/etc/passwd", "a/b/../../c"}) {
        std::string out = sanitize_filename(name);
        CHECK(out != ".." && out != ".");
        CHECK(out.find('/') == std::string::npos);
    }
    CHECK(true);
}

void test_xml_html_vtt_cookies() {
    static const std::vector<std::string> xml_corpus = {
        R"(<?xml version="1.0"?><MPD xmlns="urn:mpeg:dash:schema:mpd:2011" mediaPresentationDuration="PT1H"><Period><AdaptationSet mimeType="video/mp4"><Representation id="v1" bandwidth="1000"/></AdaptationSet></Period></MPD>)",
        R"(<root a="1" b='&amp;&lt;&#65;&#x42;'><child>text<![CDATA[<raw>]]></child><!-- c --></root>)",
        R"(<SmoothStreamingMedia Duration="10000000"><StreamIndex Type="video"><c d="2000000"/></StreamIndex></SmoothStreamingMedia>)",
    };
    fuzz("xml", xml_corpus, 400, [](const std::string& s) {
        swallow([&] {
            auto doc = parse_xml(s);
            if (doc) {
                (void)doc->findall_path(".//{urn:mpeg:dash:schema:mpd:2011}Representation");
                (void)parse_mpd_formats(*doc);
            }
        });
        swallow([&] { (void)fix_xml_ampersands(s); });
        swallow([&] { (void)unescape_html(s); });
        swallow([&] { (void)extract_attributes(s); });
        swallow([&] { (void)clean_html(s); });
        swallow([&] { (void)get_elements_by_class("x", s); });
        swallow([&] { (void)get_element_by_id("x", s); });
    });
    std::printf("[fuzz] xml boundary\n"); std::fflush(stdout);
    // Boundary: deep XML nesting must fail cleanly, not overflow.
    swallow([] { (void)parse_xml(repeat("<a>", 100000) + repeat("</a>", 100000)); });
    swallow([] { (void)parse_xml("<r>" + repeat("<a x=\"1\"/>", 100000) + "</r>"); });
    swallow([] { (void)unescape_html(repeat("&#x110000;", 10000)); });
    swallow([] { (void)unescape_html(repeat("&", 100000)); });

    std::printf("[fuzz] webvtt\n"); std::fflush(stdout);
    static const std::vector<std::string> vtt_corpus = {
        "WEBVTT\n\n00:00:01.000 --> 00:00:04.000\nHello <b>world</b>\n\n"
        "00:00:05.000 --> 00:00:08.000 align:start\nSecond\n",
        "1\n00:00:01,000 --> 00:00:02,000\nsrt style\n",
    };
    fuzz("webvtt", vtt_corpus, 400, [](const std::string& s) {
        swallow([&] { (void)parse_fragment(s); });
        swallow([&] {
            (void)parse_fragment_bytes(std::vector<uint8_t>(s.begin(), s.end()));
        });
        swallow([&] { (void)dfxp2srt(s); });
    });

    std::printf("[fuzz] cookies\n"); std::fflush(stdout);
    // Cookie header / base64: classic attacker-controlled byte soup.
    fuzz("cookies", {"a=b; c=d; Path=/; Expires=Wed, 21 Oct 2026 07:28:00 GMT",
                     "session=abc123; Secure; HttpOnly"},
         600, [](const std::string& s) {
             swallow([&] { (void)parse_lenient_simple_cookie(s); });
             swallow([&] {
                 YoutubeDLCookieJar jar;
                 (void)add_set_cookie_header(jar, "https://example.com/", s);
             });
             swallow([&] { (void)base64_decode_bytes(s); });
             swallow([&] { (void)parse_browser_specification(s); });
         });
    CHECK(true);
}

void test_numeric_parsers() {
    static const std::vector<std::string> corpus = {
        "1:02:03", "10MiB", "1.5k", "1920x1080@60", "128kbps", "18+",
        "999999999999999999999999999", "-0", "1e999", "0x10", "12:34:56.789",
    };
    fuzz("numeric", corpus, 500, [](const std::string& s) {
        swallow([&] { (void)parse_duration(s); });
        swallow([&] { (void)parse_filesize(s); });
        swallow([&] { (void)parse_count(s); });
        swallow([&] { (void)parse_resolution(s, true, true); });
        swallow([&] { (void)parse_bitrate(s); });
        swallow([&] { (void)str_to_int(s); });
        swallow([&] { (void)parse_dfxp_time_expr(s); });
        swallow([&] { (void)jwt_decode_hs256(s); });
        swallow([&] { (void)match_str(s, Value::object({{"title", Value("x")}})); });
        swallow([&] { (void)parse_http_range(s); });
    });
    // Extreme magnitudes straight into the formatters.
    for (double d : {0.0, -1.0, 1e300, -1e300, 1e-300}) {
        swallow([&] { (void)format_bytes(d); });
        swallow([&] { (void)srt_subtitles_timecode(d); });
        swallow([&] { (void)ass_subtitles_timecode(d); });
        swallow([&] { (void)js_number_to_string(d, 36); });
        swallow([&] { (void)int_or_none(Value(d)); });
    }
    CHECK(true);
}

// Targeted hostile inputs from the security audit: each of these
// segfaulted, hung or allocated without bound before its fix.
void test_hostile_inputs() {
    // std::regex stack overflow via long title / og:content / meta.
    {
        std::string long_value(100000, 'a');
        auto og = og_search_title("<meta property=\"og:title\" content=\"" +
                                  long_value + "\">");
        CHECK(og && og->size() == 100000);
        auto title = html_extract_title("<title>" + std::string(30000, 'b') +
                                        "</title>");
        CHECK(title && title->size() == 30000);
        SearchOpts nf;
        nf.fatal = false;
        auto meta = html_search_meta(
            {"description"},
            "<meta name=\"description\" content=\"" + std::string(50000, 'c') +
                "\">",
            std::nullopt, nf);
        CHECK(meta && meta->size() == 50000);
    }
    // PyRegex over long text (metadataparser / search_regex /
    // suitable paths): greedy and alternation patterns.
    {
        std::string text = std::string(200000, 'a') + "b";
        PyRegex greedy(R"((a+)b)");
        RegexMatch m;
        CHECK(greedy.search_match(text, m));
        CHECK(m[1].length() == 200000);
        PyRegex alt(R"((a|aa)+b)");
        CHECK(alt.search_match(text, m));
        std::string mid = std::string(30000, 'a') + "b";
        CHECK(greedy.search_match(mid, m));
        CHECK(m[1].length() == 30000);
        auto [subbed, n] = greedy.subn("x", text);
        CHECK(n == 1 && subbed == "x");
        // Backreference patterns fall back to std::regex; matching
        // them over long text runs on a stack sized to the input.
        PyRegex backref(R"((a+)b\1)");
        CHECK(!backref.linear());
        std::string halves = std::string(30000, 'a') + "b" +
                             std::string(30000, 'a');
        CHECK(backref.search_match(halves, m));
        CHECK(m[1].length() == 30000);
    }
    // devalue: cycle, deep chain and exponential DAG must be
    // rejected, not crash dump/destruction.
    {
        auto [v1, e1] = devalue_parse_iter(parse_json(R"([[1],{"a":0}])"));
        CHECK(!e1.empty());
        std::string chain = "[";
        for (int i = 0; i < 5000; ++i) {
            if (i) chain += ",";
            chain += "[" + std::to_string(i + 1) + "]";
        }
        chain += ",\"x\"]";
        auto [v2, e2] = devalue_parse_iter(parse_json(chain));
        CHECK(!e2.empty());
        std::string dag = "[";
        for (int i = 0; i < 40; ++i) {
            if (i) dag += ",";
            dag += "[" + std::to_string(i + 1) + "," + std::to_string(i + 1) + "]";
        }
        dag += ",\"x\"]";
        auto [v3, e3] = devalue_parse_iter(parse_json(dag));
        CHECK(!e3.empty());
        // A normal payload still resolves.
        auto [v4, e4] = devalue_parse_iter(parse_json(R"([{"a":1},"hello"])"));
        CHECK(e4.empty());
        CHECK(v4.find("a") && v4.find("a")->as_string() == "hello");
    }
    // dfxp/TTML deep nesting is depth-capped instead of
    // overflowing the stack (best-effort output, no crash/hang).
    {
        std::string deep = repeat("<a>", 100000) + repeat("</a>", 100000);
        swallow([&] { (void)dfxp2srt(deep); });
        CHECK(true);
    }
    // TTML style parent chain / cycle: resolution is iterative.
    // A recursive resolve segfaulted on a 20000-style cycle
    // (~0.7 MB) and a long chain recursed once per style.
    for (bool cycle : {false, true}) {
        std::string doc =
            "<tt xmlns=\"http://www.w3.org/ns/ttml\"><head><styling>";
        for (int i = 0; i < 20000; ++i) {
            doc += "<style id=\"s" + std::to_string(i) + "\"";
            if (cycle)
                doc += " style=\"s" +
                       std::to_string((i + 1) % 20000) + "\"";
            else if (i)
                doc += " style=\"s" + std::to_string(i - 1) + "\"";
            doc += "/>";
        }
        doc += "</styling></head><body><div>"
               "<p begin=\"0s\" end=\"1s\">x</p>"
               "</div></body></tt>";
        CHECK(!dfxp2srt(doc).empty());
    }
    // XML namespace lookup must not walk every ancestor level:
    // 511 nested elements with many children at the bottom was
    // quadratic in empty scope-map probes (~10 s for 103 KiB).
    {
        std::string doc = repeat("<a>", 511) +
                          repeat("<b x=\"1\"/>", 20000) +
                          repeat("</a>", 511);
        auto parsed = parse_xml(doc);
        CHECK(parsed.has_value());
    }
    // js_to_json nested new Map recursion is capped.
    {
        std::string code;
        for (int i = 0; i < 5000; ++i) code += "new Map([[\"k\",";
        code += "1";
        for (int i = 0; i < 5000; ++i) code += "]])";
        swallow([&] { (void)js_to_json(code); });
        CHECK(true);
    }
    // F4M bootstrap segment-run amplification is rejected before
    // allocating per claimed fragment.
    {
        FlvReader::BootInfo boot;
        FlvReader::AsrtInfo asrt;
        asrt.segment_run.emplace_back(1, 4000000000u);
        boot.segments.push_back(asrt);
        FlvReader::AfrtInfo afrt;
        FlvReader::AfrtFragment frag;
        frag.first = 1;
        afrt.fragments.push_back(frag);
        boot.fragments.push_back(afrt);
        CHECK_THROWS(build_fragments_list(boot));
    }
    CHECK(true);
}

}  // namespace

int main() {
    std::printf("[fuzz] test_json\n"); std::fflush(stdout);
    test_json();
    std::printf("[fuzz] test_m3u8\n"); std::fflush(stdout);
    test_m3u8();
    std::printf("[fuzz] test_js\n"); std::fflush(stdout);
    test_js();
    std::printf("[fuzz] test_url_and_filename\n"); std::fflush(stdout);
    test_url_and_filename();
    std::printf("[fuzz] test_xml_html_vtt_cookies\n"); std::fflush(stdout);
    test_xml_html_vtt_cookies();
    std::printf("[fuzz] test_numeric_parsers\n"); std::fflush(stdout);
    test_numeric_parsers();
    std::printf("[fuzz] test_hostile_inputs\n"); std::fflush(stdout);
    test_hostile_inputs();
    return test_finish("fuzz_parsers");
}
