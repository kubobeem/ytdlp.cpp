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
#include <atomic>
#include <chrono>
#include <thread>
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

    // ---- Possessive groups and atomic groups ----
    {
        // (a)++ used to reach the std::regex fallback, where
        // ECMAScript read it as nested quantifiers and
        // backtracked exponentially; abandoned fallback workers
        // then poisoned the slot pool for unrelated patterns.
        // It now runs on the backtracking VM as an atomic repeat.
        PyRegex possessive_group(R"((a)++$)");
        CHECK(!possessive_group.linear());
        CHECK(possessive_group.search_match("aaa", m));
        CHECK_EQ(m[1].str(), "a");
        CHECK(!possessive_group.search_match("aaab", m));
        auto t0 = std::chrono::steady_clock::now();
        CHECK(!PyRegex(R"((a+)++$)").search_match(
            std::string(26, 'a') + "!", m));
        double secs = std::chrono::duration<double>(
                          std::chrono::steady_clock::now() - t0)
                          .count();
        CHECK(secs < 2.0);
        // No give-back into a possessive repeat or atomic group.
        CHECK(!PyRegex(R"((a)++a)").search_match("aa", m));
        CHECK(PyRegex(R"((ab)++c)").search_match("ababc", m));
        CHECK_EQ(m[1].str(), "ab");
        CHECK(!PyRegex(R"((?>a|ab)c)").search_match("abc", m));
        CHECK(PyRegex(R"((?>a|ab)c)").search_match("ac", m));
        CHECK(!PyRegex(R"((?>a+)a)").search_match("aa", m));
        CHECK(!PyRegex(R"((a|ab)++c)").search_match("abc", m));
        CHECK(PyRegex(R"((a|ab)+c)").search_match("abc", m));
        CHECK(PyRegex(R"(((?>a|ab)c)+)").search_match("acabc", m));
        CHECK_EQ(m[0].str(), "ac");
        CHECK(PyRegex(R"((a){2,3}+a)").search_match("aaaa", m));
        CHECK(!PyRegex(R"((a){2,3}+a)").search_match("aaa", m));
        // The window-edge shape from the fallback era: the 'a'
        // sits where a 256 KiB window would end and $ would
        // falsely match; over the whole text it must not.
        std::string edge = std::string((256u << 10) - 1, 'x') + "ab";
        CHECK(!possessive_group.search_match(edge, m));
        std::string real_end = std::string((256u << 10) - 1, 'x') + "a";
        CHECK(possessive_group.search_match(real_end, m));
        CHECK_EQ(m.position(), static_cast<long>((256u << 10) - 1));
        // \b/\B at that position see the real preceding byte:
        // 'x' and 'a' are both word bytes, so \b fails and \B
        // matches.
        std::string word_edge = std::string(262143, 'x') + "ab";
        CHECK(!PyRegex(R"((?:\b(a)++b)|(?:(a)++$))")
                   .search_match(word_edge, m));
        CHECK(PyRegex(R"(\B(a)++b)").search_match(word_edge, m));
        CHECK_EQ(m.position(), 262143L);
    }

    // ---- Multiple repeats are syntax errors, like Python ----
    {
        // std::regex accepts a+++ as nested quantifiers, so the
        // translation must reject it before either engine runs.
        CHECK_THROWS(PyRegex(R"(a+++b)"));
        CHECK_THROWS(PyRegex(R"(a+?+)"));
        CHECK_THROWS(PyRegex(R"(a{2}{3})"));
        CHECK_THROWS(PyRegex(R"(a**)"));
        // Bare assertions and global-flags groups are not atoms:
        // Python raises "nothing to repeat" for these, while the
        // engines accepted \b+ and read a(?i)+b as a+b.
        CHECK_THROWS(PyRegex(R"(\b+)"));
        CHECK_THROWS(PyRegex(R"(\B*)"));
        CHECK_THROWS(PyRegex(R"(^+)"));
        CHECK_THROWS(PyRegex(R"($*)"));
        CHECK_THROWS(PyRegex(R"(\A+)"));
        CHECK_THROWS(PyRegex(R"(\b{2})"));
        CHECK_THROWS(PyRegex(R"(a(?i)+b)"));
        CHECK_THROWS(PyRegex(R"(a(?i)*b)"));
        CHECK_THROWS(PyRegex(R"((?i)+)"));
        // Parenthesised assertions and plain flags stay legal.
        CHECK(PyRegex(R"((?:\b)+word)").search_match(" word", m));
        CHECK(PyRegex(R"((?i)ab)").search_match("AB", m));
        CHECK(PyRegex(R"(a(?i)b)").search_match("aB", m));
        CHECK(PyRegex(R"(a++b)").search_match("aab", m));
        CHECK(PyRegex(R"(a+?b)").search_match("aab", m));
        CHECK(PyRegex(R"(a{2,3}+b)").search_match("aaab", m));
    }

    // ---- Backtrack budget grows with the input ----
    {
        // A fixed step cap rejected legitimate long matches:
        // each of these needs more steps than the old fixed
        // budget just to walk the run once.
        std::string run9m(9000000, 'a');
        CHECK(PyRegex(R"(a++b)").search_match(run9m + "b", m));
        CHECK_EQ(m.length(), 9000001L);
        CHECK(PyRegex(R"(a*+b)")
                  .search_match(std::string(9000000, 'x') + "b", m));
        CHECK_EQ(m.position(), 9000000L);
        std::string halves = std::string(2000000, 'a') +
                             std::string(2000000, 'a') + "b";
        CHECK(PyRegex(R"(^(a+)\1b)").search_match(halves, m));
        CHECK_EQ(m[1].str().size(), 2000000u);
        // An exponential pattern on a long input still stops:
        // the budget is linear in the input, not unbounded.
        auto t0 = std::chrono::steady_clock::now();
        CHECK(!PyRegex(R"(((a+)+)b\1)")
                   .search_match(std::string(100000, 'a'), m));
        double secs = std::chrono::duration<double>(
                          std::chrono::steady_clock::now() - t0)
                          .count();
        CHECK(secs < 5.0);
    }

    // ---- subn shares one budget across all its searches ----
    {
        // Per-search budgets reset on every match: this shape
        // substituted one character per expensive search and
        // took seconds over 4000 a's. With a shared allowance
        // the substitution stops early instead.
        auto t0 = std::chrono::steady_clock::now();
        auto [out, n] =
            PyRegex(R"((?:(a+)\1b)|a)").subn("X", std::string(4000, 'a'));
        double secs = std::chrono::duration<double>(
                          std::chrono::steady_clock::now() - t0)
                          .count();
        CHECK(secs < 2.0);
        CHECK(n > 0 && n < 4000);
        CHECK_EQ(out.size(), 4000u);
        // A legitimate subn well inside the allowance is whole.
        auto [out2, n2] = PyRegex(R"((a)\1)").subn("X", "aaaaaa");
        CHECK_EQ(n2, 3);
        CHECK_EQ(out2, "XXX");
    }

    // ---- std::regex fallback: window-edge \b/\B context ----
    {
        // \Q is an unknown escape for both engines, so these
        // reach the fallback (where std::regex reads it as a
        // literal Q). The candidate 'a' at the end of the first
        // 256 KiB window is re-verified in a window starting at
        // the 'a'; \b/\B there must see the preceding 'x'.
        std::string text = std::string(262143, 'x') + "abQ";
        PyRegex word_boundary(R"((?:\b(a)b\Q)|(?:(a)$))");
        CHECK(!word_boundary.linear());
        CHECK(!word_boundary.search_match(text, m));
        PyRegex non_boundary(R"((?:\B(a)b\Q)|(?:(a)$))");
        CHECK(non_boundary.search_match(text, m));
        CHECK_EQ(m.position(), 262143L);
        CHECK_EQ(m[0].str(), "abQ");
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

    // ---- Atomic / class repeats use O(1) VM stack ----
    {
        // (?>a+)b held one stack alternative per character until
        // the atomic group exited (9M a's measured 662 MiB RSS);
        // the compressed class repeat holds one entry total.
        std::string run9m(9000000, 'a');
        auto t0 = std::chrono::steady_clock::now();
        CHECK(PyRegex(R"((?>a+)b)").search_match(run9m + "b", m));
        CHECK_EQ(m.length(), 9000001L);
        CHECK(PyRegex(R"((a)++b)").search_match(run9m + "b", m));
        CHECK_EQ(m[1].str(), "a");
        CHECK(PyRegex(R"((?>a+)b)").search_match("aaab", m));
        double secs = std::chrono::duration<double>(
                          std::chrono::steady_clock::now() - t0)
                          .count();
        CHECK(secs < 5.0);
        // Backtracking inside an atomic group still gives back
        // until the group exits; only the exit cuts.
        CHECK(PyRegex(R"((?>a+ab))").search_match("aaab", m));
        CHECK_EQ(m[0].str(), "aaab");
        CHECK(PyRegex(R"((?>a+?)b)").search_match("aab", m));
        CHECK_EQ(m[0].str(), "ab");  // cut at length 1, retry at 1
        CHECK_EQ(m.position(), 1L);
        CHECK(!PyRegex(R"((?>a++a)b)").search_match("aaab", m));
        // Group-wrapped class repeats: capture is the last
        // character, at every backtracked length too.
        CHECK(PyRegex(R"(((a))+b\2)").search_match("aaaba", m));
        CHECK_EQ(m[2].str(), "a");
        CHECK(PyRegex(R"(([ab])+c)").search_match("ababc", m));
        CHECK_EQ(m[1].str(), "b");
        CHECK(PyRegex(R"((a)+?b)").search_match("aab", m));
        CHECK_EQ(m[0].str(), "aab");
        CHECK_EQ(m[1].str(), "a");
        CHECK(PyRegex(R"((a)*b)").search_match("b", m));
        CHECK(!m[1].matched);
        CHECK(PyRegex(R"((a){2,3}+b)").search_match("aaab", m));
        CHECK(!PyRegex(R"(^(a){2,3}+b$)").search_match("aaaab", m));
        CHECK(PyRegex(R"(a{2,3}?b\b)").search_match("aab", m));
        // Shapes the compression does not cover still fail
        // closed at the stack cap instead of growing with the
        // input: one retained alternative per (?:ab) iteration.
        std::string blocks;
        for (int i = 0; i < 1200000; ++i) blocks += "ab";
        t0 = std::chrono::steady_clock::now();
        CHECK(!PyRegex(R"(^((?:ab)+)c\1$)")
                   .search_match(blocks + "!", m));
        secs = std::chrono::duration<double>(
                   std::chrono::steady_clock::now() - t0)
                   .count();
        CHECK(secs < 5.0);
        CHECK(PyRegex(R"(^((?:ab)+)c\1$)")
                  .search_match("ababcabab", m));
    }

    // ---- findall / hidden_inputs share one budget ----
    {
        // Per-search budgets reset on every match: this shape
        // found one 'a' per expensive search and took 51 s over
        // ten 4000-a blocks. One shared allowance stops it.
        std::string blocks;
        for (int i = 0; i < 10; ++i)
            blocks += std::string(4000, 'a') + "!";
        auto t0 = std::chrono::steady_clock::now();
        auto all = findall_regex(R"(((?:(a+)\1b)|a))", blocks);
        double secs = std::chrono::duration<double>(
                          std::chrono::steady_clock::now() - t0)
                          .count();
        CHECK(secs < 5.0);
        CHECK(!all.empty() && all.size() < 40000);
        // A legitimate findall well inside the allowance is whole.
        auto legit = findall_regex(R"((a)\1)", "aaaaaa");
        CHECK_EQ(legit.size(), (size_t)3);
        // hidden_inputs over many tags stays whole and fast.
        std::string page;
        for (int i = 0; i < 5000; ++i)
            page += "<input type=\"hidden\" name=\"f" +
                    std::to_string(i) + "\" value=\"v\">";
        Value inputs = hidden_inputs(page);
        CHECK_EQ(inputs.as_object().size(), (size_t)5000);
    }

    // ---- Captures are spans into one shared match copy ----
    {
        // Eight nested groups over a 1 MiB match: per-group
        // copies allocated ~8 MiB here (512 MiB over a full
        // webpage); spans share the one owner buffer.
        std::string text(1u << 20, 'a');
        CHECK(PyRegex(R"((((((((a+))))))))").search_match(text, m));
        CHECK_EQ(m[1].str().size(), text.size());
        CHECK(m[0].owner == m[1].owner);
        CHECK(m[1].owner == m[4].owner);
        CHECK(m[1].text.data() == m[0].text.data());
        // The match outlives the searched temporary.
        RegexMatch kept;
        CHECK(PyRegex(R"((a+))").search_match(std::string("aaa"), kept));
        CHECK_EQ(kept[1].str(), "aaa");
        // Backtracking VM captures are spans too.
        CHECK(PyRegex(R"(((a+))\2)").search_match("aaaa", m));
        CHECK(m[0].owner == m[1].owner);
        CHECK_EQ(m[2].str(), "aa");
    }

    // ---- Counted repeats run on the counter VM, not fallback ----
    {
        std::string ab;
        for (int i = 0; i < 50000; ++i) ab += "ab";
        PyRegex counted(R"((ab){50000})");
        CHECK(counted.search_match(ab, m));
        CHECK_EQ(m.length(), 100000L);
        CHECK_EQ(m[1].str(), "ab");
        CHECK(!PyRegex(R"(^(ab){50000}$)").search_match(ab + "x", m));
        CHECK(PyRegex(R"((ab){0,50000}c)").search_match(ab + "c", m));
        CHECK(PyRegex(R"((ab){0,50000}?c)").search_match("abc", m));
        CHECK_EQ(m[0].str(), "abc");
        CHECK(PyRegex(R"((ab){50000}+c)").search_match(ab + "c", m));
        CHECK(PyRegex(R"((a|b){100000})")
                  .search_match(std::string(100000, 'b'), m));
        CHECK(PyRegex(R"((a?){50000})").search_match("aaa", m));
        CHECK_EQ(m[0].str(), "aaa");
        CHECK(PyRegex(R"((?:|a){50000}b)")
                  .search_match(std::string(100, 'a') + "b", m));
        // A bound past the old 100000 parse cap is a run
        // instruction / counter, not a fallback pattern.
        CHECK(!PyRegex(R"(a{100000000})")
                   .search_match(std::string(1000, 'a'), m));
        CHECK(PyRegex(R"(a{100000})")
                  .search_match(std::string(100000, 'a'), m));
        // Nested counter repeats.
        std::string abab;
        for (int i = 0; i < 2500; ++i) abab += "abab";
        CHECK(PyRegex(R"(((ab){50}){50})").search_match(abab, m));
        CHECK_EQ(m.length(), 5000L);
        // A large counted repeat that still cannot run on the
        // budgeted engines (unknown escape) is refused at
        // compile time instead of reaching std::regex.
        CHECK_THROWS(PyRegex(R"(\Q(ab){50000})"));
        CHECK_THROWS(PyRegex(std::string(20000, '(') +
                             std::string(20000, ')') + R"(\Q)"));
        // Small counted repeats on the fallback still work.
        PyRegex small_fallback(R"(\Qa{2}b)");
        CHECK(small_fallback.search_match("Qaab", m));
    }

    // ---- subn expansion is charged against a cap ----
    {
        // \1 repeated 1000x over a 100k match would expand to
        // ~100 MB (the webpage-sized shape reaches GiB); the
        // cap stops the substitution and keeps the text.
        std::string text(100000, 'a');
        std::string repl;
        for (int i = 0; i < 1000; ++i) repl += R"(\1)";
        auto [out, n] = PyRegex(R"((a+))").subn(repl, text);
        CHECK_EQ(n, 0);
        CHECK_EQ(out, text);
        // A legitimate expansion inside the cap is whole.
        auto [out2, n2] = PyRegex(R"((a+))").subn(R"(\1\1)", "aaa b");
        CHECK_EQ(n2, 1);
        CHECK_EQ(out2, "aaaaaa b");
        // Many matches: the charge is cumulative, not per match.
        std::string many;
        for (int i = 0; i < 20000; ++i) many += "ab ";
        std::string repl2;
        for (int i = 0; i < 1000; ++i) repl2 += R"(\1)";
        auto [out3, n3] = PyRegex(R"((ab))").subn(repl2, many);
        CHECK(n3 > 0 && n3 < 20000);
        CHECK(out3.size() < (size_t(16) << 20) + many.size());
    }

    // ---- Search loops share one budget across searches ----
    {
        // Each search rescans to the end (the greedy tail only
        // fails there); without a shared allowance the loop
        // multiplies the scan by the match count.
        std::string text;
        for (int i = 0; i < 20000; ++i) text += "a";
        text += "b";
        PyRegex rx(R"(a.*c|a)");
        auto budget = PyRegex::make_budget(
            text.size(), std::chrono::seconds(20));
        size_t off = 0;
        int found = 0;
        RegexMatch sm;
        auto t0 = std::chrono::steady_clock::now();
        while (rx.search_match_from(text, off, sm, &budget)) {
            ++found;
            off = static_cast<size_t>(sm.position()) + sm.length();
        }
        double secs = std::chrono::duration<double>(
                          std::chrono::steady_clock::now() - t0)
                          .count();
        CHECK(secs < 20.0);
        CHECK(found > 0 && found < 20000);
        // A legitimate findall partitioning the text completes.
        PyRegex words(R"(\w+)");
        auto budget2 = PyRegex::make_budget(
            11, std::chrono::seconds(20));
        off = 0;
        found = 0;
        while (words.search_match_from("aa bb cc dd", off, sm,
                                       &budget2)) {
            ++found;
            off = static_cast<size_t>(sm.position()) + sm.length();
        }
        CHECK_EQ(found, 4);
    }

    // ---- Nested counted repeats compile via counter frames ----
    {
        // 15 levels of {2} around "ab" (139 characters with the
        // anchors): the expansion doubles per level, so counting
        // AST nodes instead of expanded size let every level
        // slip past the counter decision, both engines hit the
        // program cap, and the std::regex fallback threw
        // std::regex_error (NFA state limit) out of the PyRegex
        // constructor. Now the level whose expansion crosses
        // the threshold counter-ises and the pattern runs on
        // the backtracking VM.
        std::string nested = "ab";
        for (int i = 0; i < 15; ++i) nested = "((?:" + nested + "){2})";
        nested = "^" + nested + "$";
        CHECK_EQ(nested.size(), (size_t)139);
        PyRegex deep(nested);
        CHECK(!deep.linear());
        CHECK(!deep.fallback());
        std::string text;
        for (int i = 0; i < 32768; ++i) text += "ab";
        auto t0 = std::chrono::steady_clock::now();
        CHECK(deep.search_match(text, m));
        CHECK_EQ(m.length(), 65536L);
        CHECK(!deep.search_match(text + "x", m));
        CHECK(!deep.search_match(text.substr(0, text.size() - 2), m));
        double secs = std::chrono::duration<double>(
                          std::chrono::steady_clock::now() - t0)
                          .count();
        CHECK(secs < 5.0);
        // The same shape forced onto the fallback (unknown
        // escape) is refused by the aggregate expanded-size
        // check with the typed error, never std::regex_error.
        bool typed = false;
        try {
            PyRegex forced("\\Q" + nested);
        } catch (const std::invalid_argument&) {
            typed = true;
        } catch (const std::regex_error&) {
            typed = false;
        }
        CHECK(typed);
        // Many medium counted repeats summing past the cap
        // aggregate the same way.
        std::string many;
        for (int i = 0; i < 10; ++i) many += "(?:ab){1000}";
        CHECK_THROWS(PyRegex("\\Q" + many));
        // ...but without the unknown escape they counter-ise
        // and run.
        std::string many_text;
        for (int i = 0; i < 10000; ++i) many_text += "ab";
        CHECK(PyRegex(many).search_match(many_text, m));
        CHECK_EQ(m.length(), 20000L);
        // A pattern that is simply long is not amplification:
        // PeerTube's _VALID_URL alternates ~1300 instance
        // hostnames in 28k characters. It used to sit past
        // both engines' program cap and compile on the
        // std::regex fallback, whose thousand-branch compile
        // blew the deadline under libc++ (macOS) and silently
        // broke PeerTube dispatch there; the program cap now
        // admits it to the linear engine instead.
        std::string hosts = "https?://(?:";
        for (int i = 0; i < 1500; ++i) {
            if (i) hosts += '|';
            hosts += "tube" + std::to_string(i) + "\\.example\\.org";
        }
        hosts += ")/w/([\\da-zA-Z]{22})";
        CHECK(hosts.size() > 20000);
        PyRegex big(hosts);
        CHECK(!big.fallback());
        CHECK(big.linear());
        CHECK(big.search_match(
            "https://tube1499.example.org/w/abcdefghijklmnopqrstuv",
            m));
        CHECK_EQ(m[1].str(), "abcdefghijklmnopqrstuv");
        CHECK(!big.search_match(
            "https://nope.example.org/w/abcdefghijklmnopqrstuv", m));
        // Padding an amplified repeat with literal text does
        // not smuggle it past the check.
        std::string padded = "(?:";
        for (int i = 0; i < 1500; ++i) {
            if (i) padded += '|';
            padded += "tube" + std::to_string(i) + "\\.example\\.org";
        }
        padded += ")|\\Q" + many;
        CHECK_THROWS(PyRegex(padded));
        // A genuine syntax error on the fallback is also the
        // typed error, not a leaked std::regex_error.
        typed = false;
        try {
            PyRegex bad("\\Q(a");
        } catch (const std::invalid_argument&) {
            typed = true;
        } catch (const std::regex_error&) {
            typed = false;
        }
        CHECK(typed);
    }

    // ---- Pike VM budget charges live threads, not positions ----
    {
        // 200 alternation branches kept ~400 threads alive per
        // byte; charging one step per scanned position ran
        // this findall for ~20 s with most of the allowance
        // unspent. Per-thread charging exhausts the shared
        // budget in well under a second. The first search
        // records "a" almost immediately, but the a+b branches
        // are still alive and could still win, so exhaustion
        // reports no match rather than the provisional "a":
        // the scan stops with nothing instead of returning a
        // match the pattern would not have produced.
        std::string pat = "(?:";
        for (int i = 0; i < 200; ++i) {
            if (i) pat += '|';
            pat += "a+b";
        }
        pat += ")|a";
        auto t0 = std::chrono::steady_clock::now();
        auto all = findall_regex(pat, std::string(20000, 'a'));
        double secs = std::chrono::duration<double>(
                          std::chrono::steady_clock::now() - t0)
                          .count();
        CHECK(secs < 5.0);
        CHECK(all.empty());
    }

    // ---- findall charges materialising every group ----
    {
        // 200 nested groups over a 1 MiB text: the groups are
        // spans into one shared buffer until findall copies
        // them all out (~210 MB copied before the copies were
        // charged). Now the shared budget stops the scan with
        // a partial result instead.
        std::string pat;
        for (int i = 0; i < 200; ++i) pat += '(';
        pat += "a+";
        for (int i = 0; i < 200; ++i) pat += ')';
        std::string text;
        for (int i = 0; i < 1024; ++i) {
            text += std::string(1023, 'a');
            text += ' ';
        }
        auto t0 = std::chrono::steady_clock::now();
        auto all = findall_regex(pat, text);
        double secs = std::chrono::duration<double>(
                          std::chrono::steady_clock::now() - t0)
                          .count();
        CHECK(secs < 5.0);
        CHECK(!all.empty() && all.size() < 1024);
        size_t copied = 0;
        for (const auto& groups : all)
            for (const std::string& g : groups) copied += g.size();
        CHECK(copied < (size_t(64) << 20));
        // A legitimate many-group findall inside the allowance
        // is whole.
        auto legit = findall_regex("((a)(b))", "ab ab ab");
        CHECK_EQ(legit.size(), (size_t)3);
        if (legit.size() == 3) CHECK_EQ(legit[2][3], "b");
    }

    // ---- subn / findall empty-match scanner semantics ----
    {
        // After an empty match, a non-empty match at the same
        // offset still counts (Python): advancing one
        // character instead skipped it.
        auto [out, n] = PyRegex(R"(|a)").subn("-", "ba");
        CHECK_EQ(out, "-b---");
        CHECK_EQ(n, 4);
        auto [out2, n2] = PyRegex(R"(a*?)").subn("-", "aaa");
        CHECK_EQ(out2, "-------");
        CHECK_EQ(n2, 7);
        auto [out3, n3] = PyRegex(R"(x*)").subn("-", "abxd");
        CHECK_EQ(out3, "-a-b--d-");
        CHECK_EQ(n3, 5);
        auto all = findall_regex(R"(|a)", "ba");
        CHECK_EQ(all.size(), (size_t)4);
        if (all.size() == 4) {
            CHECK_EQ(all[0][0], "");
            CHECK_EQ(all[2][0], "a");
            CHECK_EQ(all[3][0], "");
        }
        // Backtracking VM (backreference) scanner rule too.
        auto [out4, n4] = PyRegex(R"(|(a)\1)").subn("-", "baa");
        CHECK_EQ(out4, "-b---");
        CHECK_EQ(n4, 4);
    }

    // ---- subn replacement template semantics ----
    {
        CHECK_EQ(PyRegex(R"((a)(b))").subn(R"(\g<2>\g<1>)", "ab").first,
                 "ba");
        CHECK_EQ(PyRegex(R"((a)(b))").subn(R"(\g<0>)", "ab").first,
                 "ab");
        CHECK_EQ(PyRegex(R"((a)?b)").subn(R"([\1])", "b").first, "[]");
        // \12 is group 12, not group 1 plus a literal '2'.
        CHECK_EQ(PyRegex(R"((a)(b)(c)(d)(e)(f)(g)(h)(i)(j)(k)(l))")
                     .subn(R"(\12)", "abcdefghijkl")
                     .first,
                 "l");
        CHECK_THROWS(PyRegex(R"((a))").subn(R"(\12)", "a"));
        CHECK_THROWS(PyRegex(R"((a))").subn(R"(\2)", "z"));
        CHECK_THROWS(PyRegex(R"((a))").subn(R"(\g<foo>)", "a"));
        CHECK_THROWS(PyRegex(R"((a))").subn(R"(\q)", "a"));
        CHECK_THROWS(PyRegex(R"((a))").subn("\\", "a"));
        // Octal and letter escapes; punctuation stays literal.
        CHECK_EQ(PyRegex("a").subn(R"(\101)", "a").first, "A");
        CHECK_EQ(PyRegex("a").subn(R"(\0)", "a").first,
                 std::string(1, '\0'));
        CHECK_EQ(PyRegex("a").subn(R"(\r\f\v\a)", "a").first,
                 "\r\f\v\a");
        CHECK_EQ(PyRegex("a").subn(R"(\.)", "a").first, "\\.");
    }

    // ---- Single Pike search has its own step/memory budget ----
    {
        // No shared allowance: a wide alternation of capture
        // groups copies a capture-slot set per branch per
        // position. Unbudgeted, 4500 branches over one byte
        // held ~324 MiB of slot sets and 1000 branches over
        // 2000 bytes burned seconds; now the call runs under
        // the same-sized budget a loop would share, plus a
        // hard cap on live capture memory, and fails closed.
        std::string pat = "(?:";
        for (int i = 0; i < 4500; ++i) {
            if (i) pat += '|';
            pat += "(a)";
        }
        pat += ")b";
        auto t0 = std::chrono::steady_clock::now();
        CHECK(!PyRegex(pat).search_match("a", m));
        double secs = std::chrono::duration<double>(
                          std::chrono::steady_clock::now() - t0)
                          .count();
        CHECK(secs < 5.0);
        std::string pat1000 = "(?:";
        for (int i = 0; i < 1000; ++i) {
            if (i) pat1000 += '|';
            pat1000 += "(a)";
        }
        pat1000 += ")b";
        t0 = std::chrono::steady_clock::now();
        CHECK(!PyRegex(pat1000).search_match(
            std::string(2000, 'a'), m));
        secs = std::chrono::duration<double>(
                   std::chrono::steady_clock::now() - t0)
                   .count();
        CHECK(secs < 5.0);
        // A wide alternation that fits the budget still
        // matches, including a late branch.
        std::string hosts = "(?:";
        for (int i = 0; i < 100; ++i) {
            if (i) hosts += '|';
            hosts += "(host" + std::to_string(i) + "x)";
        }
        hosts += ")";
        CHECK(PyRegex(hosts).search_match("xhost99xy", m));
        CHECK_EQ(m[100].str(), "host99x");
        // A provisional match is not returned on exhaustion:
        // "a" is recorded at once, but the a+b branch could
        // still extend it, so a tiny shared budget reports no
        // match instead of the wrong span.
        PyRegex provisional(R"((?:a+b|a))");
        auto tiny = PyRegex::make_budget(
            20000, std::chrono::seconds(20));
        tiny.steps = 1000;
        CHECK(!provisional.search_match_from(
            std::string(20000, 'a'), 0, m, &tiny));
        CHECK(provisional.search_match(
            std::string(20000, 'a') + "b", m));
        CHECK_EQ(m.length(), 20001L);
        // Non-capture wide alternation: charges inside its
        // per-byte step allowance, so the 1<<30 single-call
        // cap alone let it run ~11 s. A single unbudgeted
        // call now carries its own 4 s deadline and fails
        // closed with no match.
        std::string wide = "(?:";
        for (int i = 0; i < 4000; ++i) {
            if (i) wide += '|';
            wide += 'a';
        }
        wide += ")b";
        t0 = std::chrono::steady_clock::now();
        CHECK(!PyRegex(wide).search_match(
            std::string(100000, 'a'), m));
        secs = std::chrono::duration<double>(
                   std::chrono::steady_clock::now() - t0)
                   .count();
        CHECK(secs < 6.0);
        // Few splits but a large program over a long text
        // evaded the split-count deadline gate (2 branches,
        // prog ~10k, 200k text ran ~22 s). The gate is now
        // program size x text length, deadline capped 8 s.
        t0 = std::chrono::steady_clock::now();
        CHECK(!PyRegex(R"((?:a{5000}|a{5000})b)")
                   .search_match(std::string(200000, 'a'), m));
        secs = std::chrono::duration<double>(
                   std::chrono::steady_clock::now() - t0)
                   .count();
        CHECK(secs < 9.0);
    }

    // ---- Possessive repeat commits each iteration ----
    {
        // Not an atomic group around the repeat: the atomic
        // form backtracks inside itself to reach the minimum
        // count and matches "aba"; Python's possessive repeat
        // commits the first iteration to "a", the second
        // fails at "b" below the minimum, and the whole
        // pattern fails.
        CHECK(!PyRegex(R"((?:a|ab){2,5000}+)")
                   .search_match("aba", m));
        CHECK(!PyRegex(R"((?:a|ab){2,}+)").search_match("aba", m));
        CHECK(!PyRegex(R"((?:a|ab){2,}+)").search_match("ababa", m));
        CHECK(PyRegex(R"((?>(?:a|ab){2,}))").search_match("aba", m));
        CHECK_EQ(m[0].str(), "aba");
        CHECK(PyRegex(R"((?:a|ab)++)").search_match("aba", m));
        CHECK_EQ(m[0].str(), "a");
        CHECK(PyRegex(R"((?:ab|a)++)").search_match("aba", m));
        CHECK_EQ(m[0].str(), "aba");
        CHECK(!PyRegex(R"((?:a|ab)++c)").search_match("abc", m));
        CHECK(PyRegex(R"((?:a|ab)+c)").search_match("abc", m));
        CHECK(PyRegex(R"((?:aa|a){2,}+)").search_match("aaa", m));
        CHECK_EQ(m[0].str(), "aaa");
        // Captures from a failed final iteration roll back to
        // the last committed iteration.
        CHECK(PyRegex(R"((?:(a)b)++)").search_match("aba", m));
        CHECK_EQ(m[0].str(), "ab");
        CHECK_EQ(m[1].str(), "a");
        // Nullable bodies: an empty iteration exits the
        // repeat at once and satisfies the minimum, as in
        // Python.
        CHECK(PyRegex(R"((?:|a){2,}+)").search_match("a", m));
        CHECK_EQ(m[0].str(), "");
        CHECK(PyRegex(R"((?:a|){2,}+)").search_match("ab", m));
        CHECK_EQ(m[0].str(), "a");
        CHECK(PyRegex(R"((?:a?){2,}+)").search_match("", m));
        CHECK_EQ(m[0].str(), "");
        CHECK(PyRegex(R"((?:a*?)*+)").search_match("aaa", m));
        CHECK_EQ(m[0].str(), "");
    }

    // ---- Nullable plain repeats exit on an empty iteration ----
    {
        // Expanded to split/star copies, an empty iteration
        // looped back and explored consuming branches a
        // backtracker never reaches; inside an atomic group
        // the epsilon-run guard then killed the exit paths.
        CHECK(PyRegex(R"((?>(?:|a)*))").search_match("c", m));
        CHECK_EQ(m[0].str(), "");
        CHECK(PyRegex(R"((?>(?:|a)*))").search_match("a", m));
        CHECK_EQ(m[0].str(), "");
        CHECK(PyRegex(R"((?:|a)*)").search_match("a", m));
        CHECK_EQ(m[0].str(), "");
        CHECK(PyRegex(R"((?:a*?)+)").search_match("a", m));
        CHECK_EQ(m[0].str(), "");
        CHECK(PyRegex(R"((?:a*?)*b)").search_match("ab", m));
        CHECK_EQ(m[0].str(), "ab");
        CHECK(PyRegex(R"((?:a?)*\b)").search_match("ac", m));
        CHECK_EQ(m[0].str(), "");
    }

    // ---- Fallback shape: groups/branches/padding are charged ----
    {
        // Empty non-capturing groups used to estimate at ~0
        // each, so 8000 of them reached std::regex and
        // compiled for seconds; likewise 10000 one-character
        // branches and 10000 captures. All are refused with
        // the typed error before compiling.
        std::string empty = R"(\Q)";
        for (int i = 0; i < 8000; ++i) empty += "(?:)";
        CHECK_THROWS(PyRegex(empty));
        std::string alt = R"(\Q(?:a)";
        for (int i = 1; i < 10000; ++i) alt += "|a";
        alt += ")";
        CHECK_THROWS(PyRegex(alt));
        std::string captures = R"(\Q)";
        for (int i = 0; i < 10000; ++i) captures += "(a)";
        CHECK_THROWS(PyRegex(captures));
        // Padding with a long character class does not raise
        // the limit past the absolute cap: the amplified
        // repeats behind it are still refused.
        std::string padded = R"(\Q[)";
        padded += std::string(60000, 'a');
        padded += "]";
        for (int i = 0; i < 5; ++i) padded += "(?:ab){4096}";
        CHECK_THROWS(PyRegex(padded));
        // At the caps, a fallback pattern still compiles (on
        // the timed worker) and matches.
        std::string alt_cap = R"(\Q(?:a)";
        for (int i = 1; i < 4096; ++i) alt_cap += "|a";
        alt_cap += ")";
        PyRegex at_cap(alt_cap);
        CHECK(at_cap.fallback());
        CHECK(at_cap.search_match("Qa", m));
    }

    // ---- subn/findall advance by codepoint, not byte ----
    {
        // Empty matches belong between characters; inserting
        // between the bytes of a multi-byte character produced
        // invalid UTF-8.
        auto [out, n] = PyRegex("x*").subn("-", "\xE3\x81\x82\xE3\x81\x84");
        CHECK_EQ(out, "-\xE3\x81\x82-\xE3\x81\x84-");
        CHECK_EQ(n, 3);
        auto all = findall_regex("x*", "\xE3\x81\x82");
        CHECK_EQ(all.size(), (size_t)2);
        // The non-empty alternative at the same offset still
        // counts after an empty match, multi-byte or not.
        auto [out2, n2] = PyRegex("|\xE3\x81\x82").subn(
            "-", "\xE3\x81\x82");
        CHECK_EQ(n2, 3);
        CHECK_EQ(out2, "---");
    }

    // ---- Fallback slot pool: reservation cap + poisoning ----
    // Last: the abandoned workers below keep burning CPU for a
    // long time, which is exactly the state under test.
    {
        // \Q keeps this on the std::regex fallback, where the
        // nested quantifier backtracks exponentially and every
        // admitted worker is abandoned at its time budget.
        PyRegex evil(R"(\Q(a+)+$)");
        std::string evil_text = "Q" + std::string(30, 'a') + "!";
        std::atomic<int> no_match{0};
        std::atomic<int> errors{0};
        auto t0 = std::chrono::steady_clock::now();
        {
            std::vector<std::thread> threads;
            for (int i = 0; i < 16; ++i) {
                threads.emplace_back([&] {
                    RegexMatch mm;
                    try {
                        if (!evil.search_match(evil_text, mm))
                            ++no_match;
                    } catch (const std::runtime_error&) {
                        ++errors;
                    }
                });
            }
            for (auto& t : threads) t.join();
        }
        double secs = std::chrono::duration<double>(
                          std::chrono::steady_clock::now() - t0)
                          .count();
        // Slots are reserved before spawning, so exactly the cap
        // (4) workers are admitted and abandoned; the other 12
        // callers get a warned no-match, not a 5th..16th worker
        // and not an exception into their extraction.
        CHECK_EQ(no_match.load(), 16);
        CHECK_EQ(errors.load(), 0);
        CHECK(secs < 5.0);
        // A legitimate possessive pattern is unaffected: it runs
        // on the backtracking VM, not the poisoned fallback.
        CHECK(PyRegex(R"((a)++$)").search_match("aaa", m));
        // A legitimate fallback pattern reports a warned
        // no-match while abandoned workers hold every slot,
        // instead of taking the whole extraction down with a
        // generic runtime_error; subn likewise returns its
        // partial result rather than throwing.
        PyRegex legit_fallback(R"(\Q(a)b)");
        CHECK(!legit_fallback.search_match("Qab", m));
        CHECK(!legit_fallback.match("Qab", m));
        auto [partial, nsub] = legit_fallback.subn("X", "QabQab");
        CHECK_EQ(nsub, 0);
        CHECK_EQ(partial, "QabQab");
    }

    return test_finish("linear_regex");
}
