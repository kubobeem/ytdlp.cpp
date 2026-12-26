// Linear-time regex engine + linear HTML scans.
//
// Regression tests for the std::regex stack exhaustion: libstdc++
// recurses once per character a quantifier consumes, so greedy
// runs of a few tens of KiB over webpage-sized input segfaulted
// on a default 8 MiB stack, and nested quantifiers hung
// exponentially. These tests run on the test process's ordinary
// stack (no 512 MiB CLI thread), so a return to std::regex on
// these paths crashes or hangs here.
#include "test_common.hpp"
#include <chrono>
#include "../src/extractor_common.hpp"
#include "../src/extractor_net.hpp"
#include "../src/linear_regex.hpp"
#include "../src/pp_metadataparser.hpp"
#include "../src/utils_str.hpp"
#include "../src/webvtt.hpp"
using namespace ytdlp;

static bool search(const char* pat, const std::string& text, RegexMatch& m) {
    auto re = LinearRegex::compile(pat, false);
    return re && re->search(text, 0, m);
}

int main() {
    RegexMatch m;
    // ---- Leftmost-first semantics spot checks ----
    CHECK(search("(a+)(b+)", "xaabbb", m));
    CHECK_EQ(m[1].str(), "aa");
    CHECK_EQ(m[2].str(), "bbb");
    CHECK_EQ(m.position(), 1L);
    CHECK(search("a{2,3}?a", "aaaa", m));
    CHECK_EQ(m[0].str(), "aaa");
    CHECK(search("(a|ab)(c|bcd)", "abcd", m));
    CHECK_EQ(m[1].str(), "a");
    CHECK_EQ(m[2].str(), "bcd");
    CHECK(search("(a*)(a*)", "aaa", m));
    CHECK_EQ(m[1].str(), "aaa");
    CHECK_EQ(m[2].str(), "");
    CHECK(search("\\bword\\b", "a word here", m));
    CHECK_EQ(m.position(), 2L);
    CHECK(search("x*", "yyy", m));
    CHECK_EQ(m[0].str(), "");
    CHECK(!search("^b", "a\nb", m));
    CHECK(!search("a$", "a\n", m));  // ECMAScript $ = end of text
    {
        auto re = LinearRegex::compile("AbC", true);
        CHECK(re && re->search("xaBcY", 0, m));
        CHECK_EQ(m[0].str(), "aBc");
    }
    {
        auto re = LinearRegex::compile("[a-cx-z]+", false);
        CHECK(re && re->fullmatch("abcxyz", 0, m));
        CHECK(re && !re->fullmatch("abcxyzd", 0, m));
    }
    // Unsupported constructs fall back (nullopt), not miscompile.
    CHECK(!LinearRegex::compile("(a)\\1", false).has_value());
    CHECK(!LinearRegex::compile("a(?=b)", false).has_value());
    CHECK(!LinearRegex::compile("(?:|a)*", false).has_value());
    CHECK(!LinearRegex::compile("(a*)*", false).has_value());

    // ---- Catastrophic backtracking shapes finish instantly ----
    {
        std::string evil = std::string(200, 'a') + "!";
        CHECK(!search("(a+)+$", evil, m));
        CHECK(!search("(a|aa)+$", evil, m));
    }

    // ---- Long inputs: no segfault, no hang ----
    const size_t kLong = 300000;
    std::string big_a(kLong, 'a');
    CHECK(search("a+", big_a, m));
    CHECK_EQ(m.length(), (long)kLong);
    CHECK(search("[^<]*x", big_a + "x", m));
    CHECK_EQ(m.length(), (long)kLong + 1);
    CHECK(!search("[^<]*x", big_a, m));
    CHECK(search(".*?x", big_a + "x", m));
    CHECK(search("([\\s\\S]*?)</script>",
                 big_a + "</script>", m));
    CHECK_EQ(m[1].str().size(), kLong);

    // PyRegex (the extractor search path) on a long page.
    {
        std::string page = "<html><body>" + std::string(kLong, 'x') +
                           "<title>Found</title></body></html>";
        auto title = search_regex({"<title>([^<]+)</title>"}, page,
                                  "title", SearchOpts{});
        CHECK(title && title->is_string());
        if (title && title->is_string())
            CHECK_EQ(title->as_string(), "Found");
        // Quote-backreference patterns run on the linear engine.
        PyRegex ld(R"(<script[^>]+type=(["'])application/ld\+json\1[^>]*>([\s\S]*?)</script>)");
        CHECK(ld.linear());
        std::string ld_page = "<script type=\"application/ld+json\">" +
                              std::string(kLong, 'j') + "</script>";
        CHECK(ld.search_match(ld_page, m));
        CHECK_EQ(m[2].str().size(), kLong);
        // Quote backref with a value that can contain the other
        // quote kind must NOT be eliminated: the lazy .*? would
        // stop at the first inner double quote.
        PyRegex json_attr(R"RE(data-info=(["'])(?P<value>.*?)\1)RE");
        CHECK(!json_attr.linear());
        CHECK(json_attr.search_match(
            "data-info='{\"title\": \"hi\"}'", m));
        CHECK_EQ(m[2].str(), "{\"title\": \"hi\"}");
        // ...but a value class excluding both quotes is safe.
        PyRegex safe_attr(R"RE(data-id=(["'])(?P<value>[^"']+)\1)RE");
        CHECK(safe_attr.linear());
        CHECK(safe_attr.search_match("data-id='abc'", m));
        CHECK_EQ(m[2].str(), "abc");
        // A genuine backreference still falls back to std::regex.
        PyRegex backref(R"(<(video|audio)>([\s\S]*?)</\1>)");
        CHECK(!backref.linear());
        CHECK(backref.search_match("<video>hi</video>", m));
        CHECK_EQ(m[2].str(), "hi");
    }

    // findall over a long page with many matches (was O(n^2)
    // remainder copying on top of the regex recursion).
    {
        std::string page;
        for (int i = 0; i < 20000; ++i)
            page += "<a href=\"/v/" + std::to_string(i) + "\">x</a>";
        auto all = findall_regex(R"RE(<a href="(/v/\d+)">)RE", page);
        CHECK_EQ(all.size(), (size_t)20000);
        if (all.size() == 20000) CHECK_EQ(all[19999][1], "/v/19999");
    }

    // ---- Linear HTML scans on long values ----
    {
        std::string value(kLong, 'd');
        std::string page = "<div data-html=\"" + value +
                           "\"></div><div data-html='second'></div>";
        auto values = data_html_values(page);
        CHECK_EQ(values.size(), (size_t)2);
        if (values.size() == 2) {
            CHECK_EQ(values[0].size(), kLong);
            CHECK_EQ(values[1], "second");
        }
        // Word boundary and newline rules of the original regex.
        CHECK(data_html_values("xdata-html=\"no\"").empty());
        CHECK(data_html_values("data-html=\"a\nb\"").empty());
        CHECK(data_html_values("data-html=\"\"").empty());
    }
    {
        std::string body(kLong, 'j');
        std::string page =
            "<script src=\"x.js\">var a=1;</script>"
            "<script type='application/ld+json'>" + body + "</script>"
            "<script type=\"application/ld+json\">{\"a\":1}</script>";
        auto blocks = ld_json_blocks(page);
        CHECK_EQ(blocks.size(), (size_t)2);
        if (blocks.size() == 2) {
            CHECK_EQ(blocks[0].size(), kLong);
            CHECK_EQ(blocks[1], "{\"a\":1}");
        }
    }
    {
        std::string url = "https://example.com/" + std::string(kLong, 'u');
        std::string page = "<iframe width=\"560\" src=\"" + url +
                           "\"></iframe><iframe src='/embed/1'></iframe>";
        auto srcs = iframe_src_values(page);
        CHECK_EQ(srcs.size(), (size_t)2);
        if (srcs.size() == 2) {
            CHECK_EQ(srcs[0], url);
            CHECK_EQ(srcs[1], "/embed/1");
        }
    }

    // ---- WebVTT with a very long cue line ----
    {
        std::string frag = "WEBVTT\n\n00:00:01.000 --> 00:00:02.000\n" +
                           std::string(kLong, 'c') + "\n";
        auto blocks = parse_fragment(frag);
        int cues = 0;
        for (const Block& b : blocks)
            if (b.kind == BlockKind::Cue) {
                ++cues;
                CHECK_EQ(b.text.size(), kLong + 1);
            }
        CHECK_EQ(cues, 1);
    }


    // ---- Backtracking VM: backreferences with a step budget ----
    {
        auto bt = LinearRegex::compile_backtracking(R"(<(video|audio)>([\s\S]*?)</\1>)", false);
        CHECK(bt && bt->backtracking());
        CHECK(bt && bt->search("<audio>hi</audio>", 0, m));
        CHECK_EQ(m[2].str(), "hi");
        // Nullable repeats the Pike VM rejects.
        auto nullable = LinearRegex::compile_backtracking(R"((a*)*b)", false);
        CHECK(nullable && nullable->search("aaab", 0, m));
        CHECK_EQ(m[0].str(), "aaab");
        CHECK(nullable && nullable->search("b", 0, m));
        // Case-insensitive backreference.
        auto icase = LinearRegex::compile_backtracking(R"((Ab)\1)", true);
        CHECK(icase && icase->search("xabAB", 0, m));
        // Nested quantifiers plus a backreference: exponential in
        // std::regex (a x22 took seconds, a x26 tens of seconds).
        // The step budget must cut it off promptly with no match.
        PyRegex evil(R"(((a+)+)b\1)");
        CHECK(!evil.linear());
        auto t0 = std::chrono::steady_clock::now();
        CHECK(!evil.search_match(std::string(30, 'a'), m));
        double secs = std::chrono::duration<double>(
                          std::chrono::steady_clock::now() - t0)
                          .count();
        CHECK(secs < 10.0);
        // A long legitimate backreference match still works and
        // does not recurse on the C++ stack.
        PyRegex quoted(R"RE(data-info=(["'])(?P<value>.*?)\1)RE");
        std::string page = "data-info='" + std::string(kLong, 'v') + "'";
        CHECK(quoted.search_match(page, m));
        CHECK_EQ(m[2].str().size(), kLong);
        // Input/pattern caps on the remaining std::regex path.
        CHECK_THROWS(run_with_regex_stack(kRegexStackMaxInput + 1, [] {}));
        CHECK_THROWS(PyRegex(std::string((size_t(1) << 20) + 1, 'a')));
    }

    // ---- Backreference comparison cost is charged to the budget ----
    {
        // ^(a+)\1b over a run of a's: O(n) VM steps but O(n^2)
        // compared bytes if the comparison is uncharged
        // (measured 31 ms at 10k, 1245 ms at 80k before charging).
        PyRegex backref_run(R"(^(a+)\1b)");
        auto t0 = std::chrono::steady_clock::now();
        CHECK(!backref_run.search_match(std::string(80000, 'a'), m));
        double secs = std::chrono::duration<double>(
                          std::chrono::steady_clock::now() - t0)
                          .count();
        CHECK(secs < 2.0);
        // A legitimate long backreference match still works.
        std::string legit = std::string(100, 'a') + std::string(100, 'a') + "b";
        CHECK(backref_run.search_match(legit, m));
        CHECK_EQ(m[1].str().size(), 100u);
    }

    // ---- Possessive quantifiers over a single class ----
    {
        // a++ is possessive in Python; handing it to std::regex
        // made ECMAScript read it as nested (a+)+ and backtrack
        // exponentially. It now runs on the backtracking VM as a
        // maximal-run instruction with no backtracking into it.
        PyRegex possessive(R"(a++a)");
        CHECK(!possessive.linear());
        CHECK(!possessive.search_match("aa", m));  // no give-back
        PyRegex possessive_ok(R"(a++)");
        CHECK(possessive_ok.search_match("aaa", m));
        CHECK_EQ(m[0].str(), "aaa");
        PyRegex possessive_counted(R"(a{2,3}+a)");
        CHECK(possessive_counted.search_match("aaaa", m));
        CHECK(!possessive_counted.search_match("aaa", m));
        PyRegex possessive_nested(R"((a++)+$)");
        auto t0 = std::chrono::steady_clock::now();
        CHECK(!possessive_nested.search_match(
            std::string(30, 'a') + "!", m));
        double secs = std::chrono::duration<double>(
                          std::chrono::steady_clock::now() - t0)
                          .count();
        CHECK(secs < 2.0);
    }

    // ---- std::regex fallback: time budget + window-edge matches ----
    {
        // Possessive group: neither engine accepts it, so this is
        // the std::regex fallback, where (a+)++$ backtracks
        // exponentially (17.7 s at 26 a's unbudgeted). The time
        // budget must cut it off and report no match.
        PyRegex fallback_evil(R"((a+)++$)");
        auto t0 = std::chrono::steady_clock::now();
        CHECK(!fallback_evil.search_match(std::string(26, 'a') + "!", m));
        double secs = std::chrono::duration<double>(
                          std::chrono::steady_clock::now() - t0)
                          .count();
        CHECK(secs < 5.0);
        // Window-edge false match: the 'a' sits at the end of the
        // 256 KiB fallback window, where $ would falsely match;
        // the real text continues with 'b'. Verification with a
        // shifted window must reject it.
        PyRegex fallback_dollar(R"((a)++$)");
        std::string edge = std::string((256u << 10) - 1, 'x') + "ab";
        CHECK(!fallback_dollar.search_match(edge, m));
        // The same shape at the real end of text matches.
        std::string real_end = std::string((256u << 10) - 1, 'x') + "a";
        CHECK(fallback_dollar.search_match(real_end, m));
        CHECK_EQ(m.position(), static_cast<long>((256u << 10) - 1));
    }

    // ---- utils_str helpers on long server-controlled input ----
    {
        std::string attrs = "BANDWIDTH=123,CODECS=\"avc1.640028,mp4a.40.2\",URI=\"" +
                            std::string(kLong, 'u') + "\"";
        auto parsed = parse_m3u8_attributes(attrs);
        CHECK_EQ(parsed["BANDWIDTH"], "123");
        CHECK_EQ(parsed["CODECS"], "avc1.640028,mp4a.40.2");
        CHECK_EQ(parsed["URI"].size(), kLong);

        CHECK_EQ(strip_jsonp("window.cb({\"a\":1});"), "{\"a\":1}");
        CHECK_EQ(strip_jsonp(std::string(kLong, 'a') + "({})"), "{}");
        CHECK_EQ(strip_jsonp("not-a-callback({})"), "not-a-callback({})");

        auto packed = decode_packed_codes(
            "}('11 10',2,4,'a|b|Y|Z'.split('|'))");
        CHECK(packed && *packed == "Z Y");
        std::string long_packed = "}('11 " + std::string(kLong, 'x') +
                                  "',2,4,'a|b|Y|Z'.split('|'))";
        auto packed2 = decode_packed_codes(long_packed);
        CHECK(packed2 && packed2->size() == kLong + 2);
        // Bogus radix/count must not spin.
        CHECK(!decode_packed_codes("}('0',1,1,'hello'.split('|'))"));
        auto packed3 = decode_packed_codes(
            "}('11',2,999999999,'a|b|Y|Z'.split('|'))");
        CHECK(packed3 && *packed3 == "Z");

        std::string js = "{a: Array(1,2), b: new Map([[\"x\",1]]), c: '" +
                         std::string(kLong, 's') + "'}";
        std::string json = js_to_json(js);
        CHECK(json.find("[1,2]") != std::string::npos);
        CHECK(json.size() > kLong);
    }

    return test_finish("linear_regex");
}
