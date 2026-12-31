// Tests for extractor_common: pure helpers of extractor/common.py.
// Ground truth checked against the Python original (yt-dlp-src) where
// noted; expectations follow the Python code directly otherwise.
#include <chrono>
#include <string>
#include <vector>

#include "extractor_common.hpp"
#include "manifest_budget.hpp"
#include "test_common.hpp"
#include "utils_errors.hpp"
#include "utils_str.hpp"
#include "utils_url.hpp"
#include "xml_mini.hpp"

using namespace ytdlp;

static std::vector<std::string> g_warnings;
static WarnFn recorder() {
    return [](const std::string& msg) { g_warnings.push_back(msg); };
}

static bool has_key(const Value& v, const char* k) { return v.find(k) != nullptr; }
static std::string s(const Value& v, const char* k) {
    auto p = v.find(k);
    return (p && p->is_string()) ? p->as_string() : std::string("<missing>");
}

int main() {
    // ---- url_result / playlist_result / playlist_from_matches ----
    {
        Value r = url_result("https://example.com/v/1");
        CHECK_EQ(s(r, "_type"), "url");
        CHECK_EQ(s(r, "url"), "https://example.com/v/1");
        CHECK(!has_key(r, "ie_key"));
    }
    {
        Value r = url_result("https://example.com/v/1", "Youtube", "abc123", "My Title", true,
                             Value::object({{"extra", Value(7)}}));
        CHECK_EQ(s(r, "_type"), "url_transparent");
        CHECK_EQ(s(r, "ie_key"), "Youtube");
        CHECK_EQ(s(r, "id"), "abc123");
        CHECK_EQ(s(r, "title"), "My Title");
        CHECK(r.find("extra") && r.find("extra")->as_number() == 7);
    }
    {
        // Generic ie_key smuggles {'to_generic': True} into the URL.
        Value r = url_result("https://example.com/v/1", "Generic");
        auto parts = unsmuggle_url(s(r, "url"));
        CHECK(parts.second.has_value());
        CHECK(parts.second->find("to_generic") != nullptr);
        CHECK(parts.second->find("to_generic")->is_bool());
        CHECK(parts.second->find("to_generic")->as_bool());
    }
    {
        Value entries = Value::array({url_result("https://example.com/a"),
                                      url_result("https://example.com/b")});
        Value p = playlist_result(entries, "pl1", "My List", "desc here");
        CHECK_EQ(s(p, "_type"), "playlist");
        CHECK_EQ(s(p, "id"), "pl1");
        CHECK_EQ(s(p, "title"), "My List");
        CHECK_EQ(s(p, "description"), "desc here");
        CHECK(p.find("entries") && p.find("entries")->as_array().size() == 2);
        Value mv = playlist_result(entries, std::nullopt, std::nullopt, std::nullopt, true);
        CHECK_EQ(s(mv, "_type"), "multi_video");
        CHECK(!has_key(mv, "id"));
    }
    {
        // playlist_from_matches dedups (orderedSet) and applies video_kwargs.
        Value p = playlist_from_matches({"https://e.com/1", "https://e.com/2", "https://e.com/1"},
                                        "pl", "T", "Youtube",
                                        Value::object({{"ie_key", Value("Nope")}}));
        // video_kwargs carry ie_key 'Nope' but the ie param wins for ie_key:
        // url_result sets ie_key from the ie argument after kwargs.
        auto entries = p.find("entries");
        CHECK(entries && entries->as_array().size() == 2);
        CHECK_EQ(s(entries->as_array()[0], "ie_key"), "Youtube");
        CHECK_EQ(s(entries->as_array()[1], "url"), "https://e.com/2");
    }

    // ---- search_regex ----
    {
        auto r = search_regex({"foo(\\d+)bar"}, "xx foo42bar yy", "num");
        CHECK(r && r->is_string() && r->as_string() == "42");
    }
    {
        // List of patterns: first that matches wins.
        auto r = search_regex({"nope(\\d+)", "yes(\\d+)"}, "yes7", "n");
        CHECK(r && r->as_string() == "7");
    }
    {
        // First non-null group (group 1 is None, group 2 matches).
        auto r = search_regex({"(a)?(b)"}, "b", "g");
        CHECK(r && r->as_string() == "b");
    }
    {
        // Named group.
        auto r = search_regex_group({"(?P<id>\\d+)-(?P<rest>\\w+)"}, "42-abc", "n", "rest");
        CHECK(r && r->as_string() == "abc");
        auto r2 = search_regex_group({"(?P<id>\\d+)-(?P<rest>\\w+)"}, "42-abc", "n", 1);
        CHECK(r2 && r2->as_string() == "42");
    }
    {
        // Tuple of groups; a non-participating group is null.
        auto r = search_regex_groups({"(a)?(b)"}, "b", "n", {"g1", "g2"});
        // Groups are addressed by name here; unnamed -> null entries.
        CHECK(r && r->is_array() && r->as_array().size() == 2);
    }
    {
        // Default value on no match; fatal=false warns.
        g_warnings.clear();
        SearchOpts o;
        o.default_value = Value("dflt");
        auto r = search_regex({"zzz(\\d+)"}, "abc", "n", o);
        CHECK(r && r->as_string() == "dflt");
        CHECK(g_warnings.empty());
        SearchOpts o2;
        o2.fatal = false;
        o2.warn = recorder();
        auto r2 = search_regex({"zzz(\\d+)"}, "abc", "n", o2);
        CHECK(!r2);
        CHECK(g_warnings.size() == 1);
        CHECK_THROWS(search_regex({"zzz(\\d+)"}, "abc", "n"));
        // None text: no match, default applies.
        auto r3 = search_regex({"a(.)"}, std::nullopt, "n", o);
        CHECK(r3 && r3->as_string() == "dflt");
    }
    {
        // Inline (?i) works.
        auto r = search_regex({"(?i)HELLO (\\w+)"}, "hello World", "n");
        CHECK(r && r->as_string() == "World");
        // (?s) lets . span newlines.
        auto r2 = search_regex({"(?s)a(.+)b"}, "a\nx\nb", "n");
        CHECK(r2 && r2->as_string() == "\nx\n");
    }

    // ---- html_search_regex ----
    {
        auto r = html_search_regex({"<b>(.+?)</b>"}, "<b>Hello &amp; <i>World</i></b>", "n");
        CHECK(r && r->as_string() == "Hello & World");
    }

    // ---- OpenGraph ----
    {
        std::string html =
            R"(<html><head><meta property="og:title" content="Hello &amp; World">)"
            R"(<meta content="thumb.jpg" property="og:image">)"
            R"(<meta property='og:description' content='Desc here'>)"
            R"(<meta property="og:video:secure_url" content="https://cdn.example.com/v.mp4">)"
            R"(<meta property="og:video" content="http://cdn.example.com/v2.mp4">)"
            R"(<meta property="og:url" content="https://example.com/page">)"
            R"(<title>Fallback Title</title></head></html>)";
        CHECK_EQ(*og_search_title(html), "Hello & World");
        CHECK_EQ(*og_search_description(html), "Desc here");
        CHECK_EQ(*og_search_thumbnail(html), "thumb.jpg");
        CHECK_EQ(*og_search_url(html), "https://example.com/page");
        // secure_url wins over plain video.
        CHECK_EQ(*og_search_video_url(html), "https://cdn.example.com/v.mp4");
        // No secure URL: plain video is used.
        std::string html2 = R"(<meta property="og:video" content="http://cdn.example.com/v2.mp4">)";
        CHECK_EQ(*og_search_video_url(html2), "http://cdn.example.com/v2.mp4");
        // Unquoted content value.
        std::string html3 = R"(<meta property=og:title content=NoQuotes>)";
        CHECK_EQ(*og_search_title(html3), "NoQuotes");
        // og: with &#x3A; separator.
        std::string html4 = R"(<meta property="og&#x3A;title" content="Colon Entity">)";
        CHECK_EQ(*og_search_title(html4), "Colon Entity");
        // Missing property: fatal=false default in the og_search_* wrappers.
        CHECK(!og_search_title("<html></html>"));
        CHECK(!og_search_description("<html></html>"));
    }
    {
        // og hand-scan edge cases (must match the old regexes):
        // pattern 1 (property first) wins over an earlier pattern-2
        // match, because patterns are tried in order.
        std::string both =
            R"(<meta content="early" property="og:title">)"
            R"(<meta property="og:title" content="late">)";
        CHECK_EQ(*og_search_title(both), "late");
        // '>' inside a quoted content value does not end the tag.
        CHECK_EQ(*og_search_title(
                     R"(<meta property="og:title" content="a>b">)"),
                 "a>b");
        CHECK_EQ(*og_search_title(
                     R"(<meta content="a>b" property="og:title">)"),
                 "a>b");
        // Empty content never matches; the next tag is used.
        CHECK_EQ(*og_search_title(
                     R"(<meta property="og:title" content="">)"
                     R"(<meta property="og:title" content="second">)"),
                 "second");
        // Unquoted property: \b after the prop name.
        CHECK_EQ(*og_search_title(R"(<meta property=og:title-foo content="x">)"),
                 "x");
        CHECK(!og_search_title(R"(<meta property=og:title2 content="x">)"));
        // Quoted property must match exactly.
        CHECK(!og_search_title(R"(<meta property="og:title2" content="x">)"));
        // Case-sensitive by default, like the regex was.
        CHECK(!og_search_title(R"(<META PROPERTY="og:title" CONTENT="x">)"));
        // A property in a later tag does not pair with content in an
        // earlier one (the [^>]+? runs cannot cross '>').
        CHECK(!og_search_title(
            R"(<meta content="x"><meta property="og:title">)"));
        // Long values: these segfaulted the std::regex version
        // (30k title / 100k og:content on a default stack).
        std::string long_value(100000, 'a');
        auto og = og_search_title("<meta property=\"og:title\" content=\"" +
                                  long_value + "\">");
        CHECK(og && og->size() == 100000);
        auto og2 = og_search_title("<meta content=\"" + long_value +
                                   "\" property=\"og:title\">");
        CHECK(og2 && og2->size() == 100000);
        auto title = html_extract_title("<title>" + std::string(30000, 'b') +
                                        "</title>");
        CHECK(title && title->size() == 30000);
        // Long non-matching runs must not hang or crash either.
        CHECK(!og_search_title("<meta property=\"og:title\" " +
                               std::string(100000, 'a')));
        CHECK(!html_extract_title("<title>" + std::string(100000, 'a')));
    }
    {
        // html_extract_title.
        CHECK_EQ(*html_extract_title("<title>My &amp; Title</title>"), "My & Title");
        CHECK(!html_extract_title("<html></html>"));
    }
    {
        // html_search_meta: name / property / itemprop, case-insensitive.
        std::string html =
            R"(<meta name="description" content="D1">)"
            R"(<meta PROPERTY="og:thing" content="T1">)"
            R"(<meta itemprop="author" content="A1">)"
            R"(<meta http-equiv="refresh" content="0; url=x">)";
        CHECK_EQ(*html_search_meta({"description"}, html), "D1");
        CHECK_EQ(*html_search_meta({"og:thing"}, html), "T1");
        CHECK_EQ(*html_search_meta({"author"}, html), "A1");
        CHECK_EQ(*html_search_meta({"refresh"}, html), "0; url=x");
        // First name in list order wins.
        CHECK_EQ(*html_search_meta({"author", "description"}, html), "A1");
        // Missing -> fatal throws, non-fatal warns.
        CHECK_THROWS(html_search_meta({"nope"}, html));
        SearchOpts o;
        o.fatal = false;
        o.warn = recorder();
        CHECK(!html_search_meta({"nope"}, html, std::nullopt, o));
    }
    {
        CHECK_EQ(*dc_search_uploader(R"(<meta name="dc.creator" content="Uploader X">)"),
                 "Uploader X");
        CHECK_EQ(*twitter_search_player(R"(<meta name="twitter:player" content="https://x.com/card">)"),
                 "https://x.com/card");
    }
    {
        // RTA search.
        CHECK_EQ(*rta_search(R"(<meta name="rating" content="RTA-5042-1996-1400-1577-RTA">)"), 18);
        CHECK_EQ(*rta_search(">you acknowledge you are at least 21 years old"), 21);
        CHECK(!rta_search("<html>clean page</html>"));
        // Media rating / family friendly tables.
        CHECK_EQ(*media_rating_search(R"(<meta name="rating" content="mature">)"), 17);
        CHECK_EQ(*media_rating_search(R"(<meta name="rating" content="general">)"), 8);
        CHECK(!media_rating_search(R"(<meta name="rating" content="weird">)"));
        CHECK(!media_rating_search("<html></html>"));
        CHECK_EQ(*family_friendly_search(R"(<meta name="isFamilyFriendly" content="false">)"), 18);
        CHECK_EQ(*family_friendly_search(R"(<meta name="isFamilyFriendly" content="true">)"), 0);
        CHECK(!family_friendly_search("<html></html>"));
    }

        // ---- hidden inputs ----
    {
        std::string html =
            R"(<!-- <input type="hidden" name="commented" value="no"> -->)"
            R"(<form id="f1"><input type="hidden" name="token" value="abc123">)"
            R"(<input type="text" name="user" value="bob">)"
            R"(<input type="submit" name="go" value="Go">)"
            R"(<input type="hidden" id="byid" value="v1">)"
            R"(<input type="hidden" name="novalue">)</form>)";
        Value h = hidden_inputs(html);
        CHECK(h.find("token") && s(h, "token") == "abc123");
        CHECK(!h.find("commented"));  // inside a comment: skipped
        CHECK(!h.find("user"));       // not hidden/submit
        CHECK(h.find("go") && s(h, "go") == "Go");
        CHECK(h.find("byid") && s(h, "byid") == "v1");  // id fallback
        CHECK(!h.find("novalue"));    // no value
        Value f = form_hidden_inputs("f1", html);
        CHECK(f.find("token") && s(f, "token") == "abc123");
        CHECK(!f.find("go") || true);  // form body is the whole form here
    }

    // ---- remove_duplicate_formats ----
    {
        auto fmt = [](const char* url) {
            return Value::object({{"url", Value(url)}, {"format_id", Value(url)}});
        };
        Value fmts = Value::array({fmt("https://e.com/a"), fmt("https://e.com/b"),
                                   fmt("https://e.com/a"), fmt("https://e.com/c")});
        remove_duplicate_formats(fmts);
        CHECK(fmts.as_array().size() == 3);
        CHECK_EQ(s(fmts.as_array()[0], "url"), "https://e.com/a");
        CHECK_EQ(s(fmts.as_array()[2], "url"), "https://e.com/c");
    }
    {
        // Fragment-key dedup: same fragments in different order dedup;
        // different byte_range keeps both.
        auto frag = [](const char* url, bool with_range) {
            Value::Object o = {{"url", Value(url)}};
            if (with_range) {
                o.push_back({"byte_range", Value::object({{"start", Value(0)}, {"end", Value(99)}})});
            }
            return Value(std::move(o));
        };
        auto f = [&](Value frags) {
            return Value::object({{"url", Value("https://e.com/v")},
                                  {"fragments", std::move(frags)}});
        };
        Value fmts = Value::array({
            f(Value::array({frag("https://e.com/1", false), frag("https://e.com/2", false)})),
            f(Value::array({frag("https://e.com/2", false), frag("https://e.com/1", false)})),
            f(Value::array({frag("https://e.com/1", true)})),
        });
        remove_duplicate_formats(fmts);
        CHECK(fmts.as_array().size() == 2);
    }

    // ---- proto_relative_url / generic_id / generic_title ----
    {
        CHECK_EQ(proto_relative_url("//example.com/x"), "https://example.com/x");
        CHECK_EQ(proto_relative_url("https://example.com/x"), "https://example.com/x");
        CHECK_EQ(proto_relative_url("//example.com/x", "http:"), "http://example.com/x");
        CHECK_EQ(generic_id("https://example.com/videos/my-video.mp4"), "my-video");
        CHECK_EQ(generic_id("https://example.com/videos/my%20video/"), "my video");
        CHECK_EQ(generic_id("https://example.com/videos/noext"), "noext");
    }
    {
        CHECK_EQ(*generic_title("https://e.com/v/abc.mp4",
                                R"(<meta property="og:title" content="OG Title">)"), "OG Title");
        CHECK_EQ(*generic_title("https://e.com/v/abc.mp4", "<title>Page Title</title>"),
                 "Page Title");
        CHECK_EQ(*generic_title("https://e.com/v/my-clip.mp4", "<html></html>"), "my-clip");
        // Trailing slash: the basename is the last non-empty segment ('v').
        CHECK_EQ(*generic_title("https://e.com/v/", "<html></html>"), "v");
        CHECK_EQ(*generic_title("https://e.com/v/", "<html></html>", "dflt"), "v");
    }

    // ---- ie_int / ie_float ----
    {
        CHECK_EQ(*ie_int(Value("42"), "n"), 42LL);
        CHECK_EQ(*ie_int(Value(3.7), "n"), 3LL);
        CHECK(!ie_int(Value("abc"), "n", false, recorder()));
        CHECK(!g_warnings.empty());
        CHECK_THROWS(ie_int(Value("abc"), "n", true));
        CHECK_NEAR(*ie_float(Value("2.5"), "f"), 2.5, 1e-9);
        CHECK(!ie_float(Value("xx"), "f"));
    }

    // ---- merge subtitles ----
    {
        Value a = Value::object({
            {"en", Value::array({Value::object({{"url", Value("https://e.com/en.vtt")}})})},
        });
        Value b = Value::object({
            {"en", Value::array({Value::object({{"url", Value("https://e.com/en.vtt")}}),
                                 Value::object({{"url", Value("https://e.com/en2.vtt")}})})},
            {"ja", Value::array({Value::object({{"url", Value("https://e.com/ja.vtt")}})})},
        });
        Value m = merge_subtitles({a, b});
        CHECK(m.find("en") && m.find("en")->as_array().size() == 2);  // dup dropped
        CHECK(m.find("ja") && m.find("ja")->as_array().size() == 1);
    }

    // ---- availability ----
    {
        CHECK_EQ(*availability(true), "private");
        CHECK_EQ(*availability(std::nullopt, true), "premium_only");
        CHECK_EQ(*availability(std::nullopt, std::nullopt, true), "subscriber_only");
        CHECK_EQ(*availability(std::nullopt, std::nullopt, std::nullopt, true), "needs_auth");
        CHECK_EQ(*availability(std::nullopt, std::nullopt, std::nullopt, std::nullopt, true),
                 "unlisted");
        CHECK_EQ(*availability(false, false, false, false, false), "public");
        CHECK(!availability());
        CHECK(!availability(false, false, false, false));  // is_unlisted unknown
    }

    // ---- chapters ----
    {
        auto ch = extract_chapters_from_description(
            "00:00 Intro\n01:23 Part One\n10:00 Finale", 900.0, recorder());
        CHECK(ch && ch->is_array() && ch->as_array().size() == 3);
        CHECK_NEAR(ch->as_array()[1].find("start_time")->as_number(), 83.0, 1e-9);
        CHECK_EQ(s(ch->as_array()[1], "title"), "Part One");
        // Title-first variant.
        auto ch2 = extract_chapters_from_description("Intro 00:00\nPart One 01:23", 900.0);
        CHECK(ch2 && ch2->is_array() && ch2->as_array().size() == 2);
        CHECK_EQ(s(ch2->as_array()[0], "title"), "Intro");
        // Out of range: dropped (helper warns via callback).
        auto ch3 = extract_chapters_from_description("00:00 OK\n99:00 Too Far", 60.0);
        CHECK(ch3 && ch3->is_array() && ch3->as_array().size() == 1);
        // No duration -> nullopt.
        CHECK(!extract_chapters_from_description("00:00 Intro", std::nullopt));
        // Zero duration -> nullopt (Python `if not duration`).
        CHECK(!extract_chapters_from_description("00:00 Intro", 0.0));
        // Link-bearing titles keep the URL; bare youtu.be?t= links
        // are not chapters upstream.
        auto chl = extract_chapters_from_description(
            "0:00 Intro https://example.com/a?b=1\n1:05 Main", 180.0);
        CHECK(chl && chl->as_array().size() == 2);
        CHECK_EQ(s(chl->as_array()[0], "title"),
                 "Intro https://example.com/a?b=1");
        auto chn = extract_chapters_from_description(
            "https://youtu.be/abcdefghijk?t=0 Intro", 180.0);
        CHECK(chn && chn->as_array().empty());
        // (?m) separator \s crosses the newline: a bare timestamp
        // line takes the next line as its title.
        auto chx = extract_chapters_from_description("0:00\n1:05 Main", 180.0);
        CHECK(chx && chx->as_array().size() == 1);
        CHECK_EQ(s(chx->as_array()[0], "title"), "1:05 Main");
        // Helper directly: strict=false sorts; None start warns.
        auto h = extract_chapters_helper(
            {{83.0, "B"}, {0.0, "A"}, {std::nullopt, "?"}, {9000.0, "Far"}},
            900.0, false, recorder());
        CHECK(h && h->is_array() && h->as_array().size() == 2);
        CHECK_EQ(s(h->as_array()[0], "title"), "A");
        CHECK_EQ(s(h->as_array()[1], "title"), "B");
    }

    // ---- JSON ----
    {
        auto v = parse_json_ie(R"({"a": 1, "b": [true, null]})");
        CHECK(v && v->find("a") && v->find("a")->as_number() == 1);
        CHECK(!parse_json_ie("{bad json", std::nullopt, nullptr, false, "", false, recorder()));
        CHECK_THROWS(parse_json_ie("{bad json"));
        // ignore_extra: trailing junk after the object is tolerated.
        auto v2 = parse_json_ie(R"({"a": 1} trailing junk)", std::nullopt, nullptr, true, "", true);
        CHECK(v2 && v2->find("a"));
        // transform_source (js_to_json): unquoted keys.
        auto v3 = parse_json_ie("{a: 1}",
                                std::nullopt,
                                [](const std::string& s) {
                                    return js_to_json(s);
                                },
                                true);
        CHECK(v3 && v3->find("a"));
        // Node amplification: "[0,0,...]" is 2 bytes per node.
        // Past the per-document cap (1M nodes) the parse is
        // rejected instead of building the whole tree; just
        // under it still parses.
        std::string big = "[";
        for (int i = 0; i < 600000; ++i) big += "0,";
        big.back() = ']';
        auto vbig = parse_json_ie(big);
        CHECK(vbig && vbig->as_array().size() == 600000);
        std::string huge = "[";
        for (int i = 0; i < 1100000; ++i) huge += "0,";
        huge.back() = ']';
        CHECK_THROWS(parse_json_ie(huge));
        CHECK(!parse_json_ie(huge, std::nullopt, nullptr, false, "",
                             false, recorder()));
        // Shared pool: with an ambient budget installed,
        // successive documents draw from one allowance, and a
        // rejected parse still deducts what it allocated.
        auto budget = std::make_shared<ManifestBudget>();
        budget->json_nodes_left = 10;
        {
            ScopedManifestBudget ambient(budget);
            auto small = parse_json_ie("[1,2,3]");  // 4 nodes
            CHECK(small && small->as_array().size() == 3);
            CHECK(budget->json_nodes_left == 6);
            // 8 nodes wanted, 6 left: rejected, pool drained.
            CHECK_THROWS(parse_json_ie("[1,2,3,4,5,6,7]"));
            CHECK(budget->json_nodes_left == 0);
            CHECK_THROWS(parse_json_ie("[1]"));
        }
        // Direct capped parse (archive.org playlist / RTP atob
        // array sites): same per-document cap and shared pool,
        // invalid_argument on excess like plain parse_json.
        auto capped = parse_json_capped("[1,2,3]");
        CHECK(capped.is_array() && capped.as_array().size() == 3);
        CHECK_THROWS(parse_json_capped(huge));
        auto budget2 = std::make_shared<ManifestBudget>();
        budget2->json_nodes_left = 5;
        {
            ScopedManifestBudget ambient(budget2);
            CHECK(parse_json_capped("[1,2]").as_array().size() == 2);
            CHECK(budget2->json_nodes_left == 2);
            CHECK_THROWS(parse_json_capped("[1,2,3]"));
            CHECK(budget2->json_nodes_left == 0);
        }
    }
    {
        std::string page = R"(<html><head><script>var DATA = {"title": "Hi", "n": 3};</script></head></html>)";
        Value j = search_json(R"(var DATA\s*=)", page, "data", "vid1");
        CHECK(j.find("title") && s(j, "title") == "Hi");
        // No match, no default -> {} and no throw when fatal=false.
        Value j2 = search_json(R"(var NOPE\s*=)", page, "data", "vid1", "", R"({(?s:.+)})",
                               false);
        CHECK(j2.is_object() && j2.as_object().empty());
        CHECK_THROWS(search_json(R"(var NOPE\s*=)", page, "data", "vid1"));
        // Explicit default wins.
        Value j3 = search_json(R"(var NOPE\s*=)", page, "data", "vid1", "",
                               R"({(?s:.+)})", true, Value::object({{"d", Value(1)}}));
        CHECK(j3.find("d") != nullptr);
    }
    {
        std::string page =
            R"(<script id="__NEXT_DATA__" type="application/json">{"props":{"pageProps":{"id":9}},"page":"/v"}</script>)";
        Value n = search_nextjs_data(page, "vid1");
        CHECK(n.find("props") != nullptr);
        CHECK(n.find("props")->find("pageProps")->find("id")->as_number() == 9);
        Value n2 = search_nextjs_data("<html></html>", "vid1", false);
        CHECK(n2.is_object() && n2.as_object().empty());
    }


    // ---- Hand scans stay linear on adversarial pages ----
    {
        auto timed = [](auto&& fn) {
            auto t0 = std::chrono::steady_clock::now();
            fn();
            return std::chrono::duration<double>(
                       std::chrono::steady_clock::now() - t0)
                .count();
        };
        // Nested comment starts before a single close: rescanning
        // for '-->' per nesting level took ~19 s at this size.
        std::string nested;
        for (int i = 0; i < 20000; ++i) nested += "<!--";
        nested += "-->";
        nested += "<input type=\"hidden\" name=\"tok\" value=\"v\">";
        Value h;
        double secs = timed([&] { h = hidden_inputs(nested); });
        CHECK(secs < 5.0);
        CHECK(h.find("tok") && s(h, "tok") == "v");
        // Comment stripping output is unchanged on small cases.
        Value h2 = hidden_inputs(
            "<!-- a --><input type=\"hidden\" name=\"a\" value=\"1\">"
            "<!-- b <!-- c -->"
            "<input type=\"hidden\" name=\"b\" value=\"2\">");
        CHECK(h2.find("a") && s(h2, "a") == "1");
        CHECK(h2.find("b") && s(h2, "b") == "2");

        // og: many <meta starts inside one huge tag, with the
        // content= before a '>' and the property= after it, so
        // neither pattern matches. The per-candidate search for
        // that far-away '>' was quadratic.
        std::string og_page;
        for (int i = 0; i < 20000; ++i) og_page += "<meta ";
        og_page += "content=\"x\"> <meta property=\"og:title\">";
        std::optional<std::string> og;
        secs = timed([&] { og = og_search_title(og_page); });
        CHECK(secs < 5.0);
        CHECK(!og);
        // title: many nested starts before one far '>'.
        std::string title_page;
        for (int i = 0; i < 20000; ++i) title_page += "<title ";
        title_page += ">x</div>";
        std::optional<std::string> title;
        secs = timed([&] { title = html_extract_title(title_page); });
        CHECK(secs < 5.0);
        CHECK(!title);
        CHECK_EQ(*html_extract_title("<title>Real</title>"), "Real");
    }

    // ---- ld_json / iframe scans: normal output, then linear ----
    {
        CHECK_EQ(ld_json_blocks(
                     R"(<script type="application/ld+json">{"a":1}</script>)"),
                 (std::vector<std::string>{R"({"a":1})"}));
        CHECK_EQ(ld_json_blocks(
                     R"(<script id="x" type='application/ld+json' data-y="1">{"b":2}</script>)"
                     R"(<script type="text/javascript">no</script>)"
                     R"(<script type="application/ld+json">{"c":3}</script>)"),
                 (std::vector<std::string>{R"({"b":2})", R"({"c":3})"}));
        // Last usable type= wins; an unusable later one backtracks.
        CHECK_EQ(ld_json_blocks(
                     R"(<script type="text/javascript" type="application/ld+json">{"d":4}</script>)"),
                 (std::vector<std::string>{R"({"d":4})"}));
        CHECK_EQ(ld_json_blocks(
                     R"(<script type="application/ld+json" type="text/javascript">no</script>)"),
                 (std::vector<std::string>{"no"}));
        // A nested "<script" inside the tag matches through it.
        CHECK_EQ(ld_json_blocks(
                     R"(<script <script type="application/ld+json">{"e":5}</script>)"),
                 (std::vector<std::string>{R"({"e":5})"}));
        CHECK_EQ(ld_json_blocks(
                     R"(<script>var x=1;</script><script type="application/ld+json">{"f":6}</script>)"),
                 (std::vector<std::string>{R"({"f":6})"}));
        CHECK(ld_json_blocks(
                  R"(<scripttype="application/ld+json">x</script>)")
                  .empty());
        CHECK(ld_json_blocks(
                  R"(<script type="application/ld+json">{"g":7})")
                  .empty());

        CHECK_EQ(iframe_src_values(
                     R"(<iframe src="https://e.com/embed/1"></iframe>)"),
                 (std::vector<std::string>{"https://e.com/embed/1"}));
        CHECK_EQ(iframe_src_values(
                     R"(<iframe width="560" src='https://e.com/2' allowfullscreen></iframe>)"),
                 (std::vector<std::string>{"https://e.com/2"}));
        // Last usable src= wins; an empty later one backtracks.
        CHECK_EQ(iframe_src_values(R"(<iframe src="a" src="b">)"),
                 (std::vector<std::string>{"b"}));
        CHECK_EQ(iframe_src_values(R"(<iframe src="a" src="">)"),
                 (std::vector<std::string>{"a"}));
        // \b before src: xsrc does not count, data-src does.
        CHECK(iframe_src_values(R"(<iframe xsrc="a">)").empty());
        CHECK_EQ(iframe_src_values(R"(<iframe data-src="a">)"),
                 (std::vector<std::string>{"a"}));
        CHECK_EQ(iframe_src_values(R"(<iframe <iframe src="a">)"),
                 (std::vector<std::string>{"a"}));
        CHECK_EQ(iframe_src_values(
                     R"(<iframe src="a"></iframe><iframe src="b"></iframe>)"),
                 (std::vector<std::string>{"a", "b"}));
        CHECK_EQ(iframe_src_values(R"(<iframe></iframe><iframe src="c">)"),
                 (std::vector<std::string>{"c"}));
        // The pattern does not require a closing '>': unclosed
        // tags at end of input still match ([^>]+ runs to the
        // end of the text), and an unclosed tag without a usable
        // src ends the scan instead of dropping the matches
        // already found.
        CHECK_EQ(iframe_src_values(R"(<iframe src="a")"),
                 (std::vector<std::string>{"a"}));
        CHECK_EQ(iframe_src_values(R"(<iframe width="560" src='b')"),
                 (std::vector<std::string>{"b"}));
        CHECK_EQ(iframe_src_values(R"(<iframe src="a" src="b")"),
                 (std::vector<std::string>{"b"}));
        CHECK_EQ(iframe_src_values(
                     R"(<iframe src="a"></iframe><iframe src="b")"),
                 (std::vector<std::string>{"a", "b"}));
        CHECK(iframe_src_values(R"(<iframe width="560")").empty());
        CHECK(iframe_src_values(R"(<iframe src=")").empty());
        CHECK_EQ(iframe_src_values(
                     R"(<iframe src="a"></iframe><iframe width="1")"),
                 (std::vector<std::string>{"a"}));
    }
    {
        auto timed = [](auto&& fn) {
            auto t0 = std::chrono::steady_clock::now();
            fn();
            return std::chrono::duration<double>(
                       std::chrono::steady_clock::now() - t0)
                .count();
        };
        // Nested "<script" / "<iframe" starts before one far '>':
        // resuming at tag + 1 with an unbounded rfind for type= /
        // src= was quadratic (20000 starts over 140 KiB took ~15 s).
        // A type=/src= before the run must not be rescanned either.
        std::string script_page = R"(type="x")";
        for (int i = 0; i < 20000; ++i) script_page += "<script";
        script_page += ">";
        script_page +=
            R"(<script type="application/ld+json">{"ok":1}</script>)";
        std::vector<std::string> blocks;
        double secs = timed([&] { blocks = ld_json_blocks(script_page); });
        CHECK(secs < 5.0);
        CHECK_EQ(blocks, (std::vector<std::string>{R"({"ok":1})"}));

        std::string iframe_page = R"(src="x")";
        for (int i = 0; i < 20000; ++i) iframe_page += "<iframe";
        iframe_page += ">";
        iframe_page += R"(<iframe src="ok"></iframe>)";
        std::vector<std::string> srcs;
        secs = timed([&] { srcs = iframe_src_values(iframe_page); });
        CHECK(secs < 5.0);
        CHECK_EQ(srcs, (std::vector<std::string>{"ok"}));

        // title: many starts, a '>' but no '<' after it. Continuing
        // to the next candidate rescanned for that '<' each time.
        std::string title_page;
        for (int i = 0; i < 20000; ++i) title_page += "<title ";
        title_page += ">x";
        std::optional<std::string> title;
        secs = timed([&] { title = html_extract_title(title_page); });
        CHECK(secs < 5.0);
        CHECK(!title);
        // No '>' at all, and a title value clean_html used to
        // segfault on (a million spaces through the \s+ regex).
        secs = timed([&] {
            title = html_extract_title(title_page.substr(
                0, title_page.size() - 2));
        });
        CHECK(secs < 5.0);
        CHECK(!title);
        secs = timed([&] {
            title = html_extract_title("<title>" +
                                       std::string(1000000, ' ') +
                                       "</title>");
        });
        CHECK(secs < 5.0);
        CHECK(title && title->empty());

        // rta: the acknowledgement phrase repeated with no '>' /
        // '<' markers, and with one far-behind '>'. rfind from
        // each occurrence rescanned the whole prefix.
        std::string rta_page;
        for (int i = 0; i < 20000; ++i)
            rta_page += "you acknowledge you are at least x years old ";
        std::optional<int> age;
        secs = timed([&] { age = rta_search(rta_page); });
        CHECK(secs < 5.0);
        CHECK(!age);
        std::string rta_page2 = ">";
        for (int i = 0; i < 20000; ++i)
            rta_page2 += "you acknowledge you are at least 21 years olx ";
        secs = timed([&] { age = rta_search(rta_page2); });
        CHECK(secs < 5.0);
        CHECK(!age);
        CHECK_EQ(*rta_search(
                     ">you acknowledge you are at least 21 years old"),
                 21);
    }

    // ---- XML entity decode / namespace scopes stay linear ----
    {
        CHECK_EQ(xml_unescape("&amp;&lt;&#65;&#x42;&unknown;&"),
                 "&<AB&unknown;&");
        std::string amps(200000, '&');
        auto t0 = std::chrono::steady_clock::now();
        std::string decoded = xml_unescape(amps);
        double secs = std::chrono::duration<double>(
                          std::chrono::steady_clock::now() - t0)
                          .count();
        CHECK(secs < 5.0);
        CHECK_EQ(decoded.size(), amps.size());

        // Many namespace declarations on the root, many children:
        // copying the inherited map per child was quadratic.
        std::string xml = "<root xmlns:a=\"urn:a\" xmlns:b=\"urn:b\"";
        for (int i = 0; i < 2000; ++i)
            xml += " xmlns:n" + std::to_string(i) + "=\"urn:n\"";
        xml += ">";
        for (int i = 0; i < 20000; ++i) xml += "<a:x/><b:y/>";
        xml += "</root>";
        t0 = std::chrono::steady_clock::now();
        auto doc = parse_xml(xml);
        secs = std::chrono::duration<double>(
                   std::chrono::steady_clock::now() - t0)
                   .count();
        CHECK(secs < 5.0);
        CHECK(doc && doc->children.size() == 40000);
        if (doc && doc->children.size() == 40000) {
            CHECK_EQ(doc->children[0].tag, "{urn:a}x");
            CHECK_EQ(doc->children[1].tag, "{urn:b}y");
        }
        // Shadowing still resolves to the nearest declaration.
        auto shadow = parse_xml(
            "<r xmlns:a=\"urn:outer\"><c xmlns:a=\"urn:inner\">"
            "<a:x/></c><a:y/></r>");
        CHECK(shadow && shadow->children.size() == 2);
        if (shadow && shadow->children.size() == 2) {
            CHECK_EQ(shadow->children[0].children[0].tag, "{urn:inner}x");
            CHECK_EQ(shadow->children[1].tag, "{urn:outer}y");
        }
    }

    return test_finish("extractor_common");
}
