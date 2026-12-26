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
#include "../src/extractor_common.hpp"
#include "../src/extractor_net.hpp"
#include "../src/linear_regex.hpp"
#include "../src/pp_metadataparser.hpp"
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

    return test_finish("linear_regex");
}
