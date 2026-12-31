// Performance regression guards: quadratic scans, huge inputs and
// boundary values on the paths that consume untrusted remote data
// (JSON info dicts, XML manifests, HTML pages, subtitles, titles,
// query strings).  Each scaling case runs the same operation at n
// and 4n and requires the 4n time to stay well under the quadratic
// expectation (16x): linear code measures ~4x, so the 9x bound plus
// a fixed slack separates the two without being flaky on slow or
// sanitizer CI.  Correctness is checked at both sizes, so a "fast
// because it stopped doing the work" regression also fails.
//
// Sizes are chosen so the n run is measurable (>= ~1ms in Release)
// while the whole file stays ctest-friendly.  Absolute caps are
// generous on purpose: the ratio is the guard, the cap only catches
// pathological blow-ups (e.g. exponential) that a ratio could miss
// if both runs were slow.
#include <chrono>
#include <cmath>
#include <cstdio>
#include <functional>
#include <limits>
#include <optional>
#include <string>
#include <vector>

#include "test_common.hpp"
#include "infodict.hpp"
#include "utils_html.hpp"
#include "utils_misc.hpp"
#include "utils_parse.hpp"
#include "utils_url.hpp"
#include "webvtt.hpp"
#include "xml_mini.hpp"

using namespace ytdlp;

namespace {

std::string repeat(const std::string& unit, size_t n) {
    std::string s;
    s.reserve(unit.size() * n);
    for (size_t i = 0; i < n; ++i) s += unit;
    return s;
}

double time_once(const std::function<void()>& fn) {
    auto t0 = std::chrono::steady_clock::now();
    fn();
    return std::chrono::duration<double>(std::chrono::steady_clock::now() -
                                         t0)
        .count();
}

// fn(n) must do the operation at size n and CHECK its own result.
// Warm up once (lazy regex/entity tables) before timing.
void check_scaling(const char* name, size_t n,
                   const std::function<void(size_t)>& fn) {
    fn(8);
    // Interleave the sizes and keep the best of each, so a
    // scheduling hiccup during one phase cannot fake a ratio.
    double t1 = std::numeric_limits<double>::max();
    double t4 = std::numeric_limits<double>::max();
    for (int i = 0; i < 3; ++i) {
        double a = time_once([&] { fn(n); });
        double b = time_once([&] { fn(4 * n); });
        if (a < t1) t1 = a;
        if (b < t4) t4 = b;
    }
    std::printf("perf %-28s n=%zu %.4fs 4n=%.4fs ratio=%.2f\n", name, n,
                t1, t4, t1 > 0 ? t4 / t1 : 0.0);
#if defined(__SANITIZE_ADDRESS__) || defined(__SANITIZE_THREAD__)
    // Sanitizer overhead is not linear in n; timing ratios under
    // ASan/TSan measure the instrumentation, not the algorithm.
    // The fn() result checks above still run.
    (void)t1;
    (void)t4;
#else
    CHECK(t4 < 9.0 * t1 + 0.5);  // linear ~4x, quadratic ~16x
    CHECK(t4 < 10.0);            // absolute blow-up cap
#endif
}

std::string json_object(size_t n) {
    std::string s = "{";
    for (size_t i = 0; i < n; ++i) {
        if (i) s += ",";
        s += "\"k" + std::to_string(i) + "\":" + std::to_string(i);
    }
    return s + "}";
}

void test_json_scaling() {
    check_scaling("parse_json object", 10000, [](size_t n) {
        Value v = parse_json(json_object(n));
        CHECK_EQ(v.as_object().size(), n);
        CHECK_EQ(v.get_number("k" + std::to_string(n - 1)),
                 static_cast<double>(n - 1));
    });
    check_scaling("parse_json array", 25000, [](size_t n) {
        std::string s = "[";
        for (size_t i = 0; i < n; ++i) {
            if (i) s += ",";
            s += "123";
        }
        Value v = parse_json(s + "]");
        CHECK_EQ(v.as_array().size(), n);
    });
    check_scaling("Value::dump object", 25000, [](size_t n) {
        Value::Object obj;
        obj.reserve(n);
        for (size_t i = 0; i < n; ++i)
            obj.emplace_back("k" + std::to_string(i), Value(1));
        std::string s = Value(std::move(obj)).dump();
        CHECK(s.size() > n);
    });
    // Duplicate keys: last wins, one entry (dict semantics), even
    // when the same key repeats at scale.
    {
        std::string s = "{";
        for (size_t i = 0; i < 5000; ++i) {
            if (i) s += ",";
            s += "\"dup\":" + std::to_string(i);
        }
        Value v = parse_json(s + "}");
        CHECK_EQ(v.as_object().size(), 1u);
        CHECK_EQ(v.get_number("dup"), 4999.0);
    }
}

void test_dict_helpers_scaling() {
    // ordered_set_values / merge_dicts / filter_dict all used to
    // rescan the accumulated output per item (O(n^2), and for
    // ordered_set_values a full dump() per comparison).
    check_scaling("ordered_set_values", 1500, [](size_t n) {
        std::vector<Value> items;
        items.reserve(n);
        for (size_t i = 0; i < n; ++i)
            items.emplace_back("v" + std::to_string(i));
        CHECK_EQ(ordered_set_values(items).size(), n);
    });
    check_scaling("merge_dicts", 2500, [](size_t n) {
        std::vector<Value> dicts;
        dicts.reserve(n);
        for (size_t i = 0; i < n; ++i)
            dicts.push_back(Value::object(
                {{"k" + std::to_string(i), Value(1)}}));
        CHECK_EQ(merge_dicts(dicts).as_object().size(), n);
    });
    check_scaling("filter_dict", 5000, [](size_t n) {
        Value::Object obj;
        obj.reserve(n);
        for (size_t i = 0; i < n; ++i)
            obj.emplace_back("k" + std::to_string(i), Value(1));
        CHECK_EQ(filter_dict(Value(std::move(obj))).as_object().size(), n);
    });
    // Semantics the indexed versions must keep: first occurrence
    // wins in ordered_set_values (order preserved), merge_dicts
    // keeps the first non-null / fills empty strings, filter_dict
    // drops nulls by default.
    {
        auto out = ordered_set_values(
            {Value("b"), Value("a"), Value("b"), Value(1), Value(1.0)});
        CHECK_EQ(out.size(), 3u);
        CHECK_EQ(out[0].as_string(), "b");
        CHECK_EQ(out[1].as_string(), "a");
        CHECK_EQ(ordered_set_values({}).size(), 0u);
        // A lone non-finite number never reaches dump() comparison.
        auto lone = ordered_set_values(
            {Value(std::numeric_limits<double>::quiet_NaN())});
        CHECK_EQ(lone.size(), 1u);
    }
    {
        Value merged = merge_dicts({
            Value::object({{"a", Value("first")}, {"b", Value("")}}),
            Value::object({{"a", Value("second")}, {"b", Value("filled")},
                           {"c", Value()}}),
            Value("not a dict"),
        });
        CHECK_EQ(merged.get_string("a"), "first");
        CHECK_EQ(merged.get_string("b"), "filled");
        CHECK(!merged.contains("c"));
        CHECK_EQ(merge_dicts({}).as_object().size(), 0u);
    }
    {
        Value filtered = filter_dict(Value::object(
            {{"a", Value(1)}, {"b", Value()}, {"c", Value("x")}}));
        CHECK_EQ(filtered.as_object().size(), 2u);
        CHECK(!filtered.contains("b"));
    }
}

void test_html_scaling() {
    check_scaling("clean_html tags", 10000, [](size_t n) {
        auto out = clean_html(repeat("<p>hello <b>world</b> &amp; bye</p>", n));
        CHECK(out && out->size() > n);
    });
    check_scaling("clean_html unclosed", 10000, [](size_t n) {
        auto out = clean_html(repeat("<div", n));
        CHECK(out.has_value());
    });
    check_scaling("unescape_html entities", 10000, [](size_t n) {
        std::string out = unescape_html(repeat("&amp;&lt;&#65;&#x42;", n));
        CHECK_EQ(out.size(), 4 * n);
    });
    check_scaling("unescape_html bare &", 25000, [](size_t n) {
        CHECK_EQ(unescape_html(repeat("&", n)).size(), n);
    });
    check_scaling("fix_xml_ampersands", 10000, [](size_t n) {
        CHECK(fix_xml_ampersands(repeat("a & b &amp; c ", n)).size() > n);
    });
    check_scaling("get_elements_by_class", 2500, [](size_t n) {
        std::string html;
        for (size_t i = 0; i < n; ++i)
            html += "<div class=\"x\">t" + std::to_string(i) + "</div>";
        CHECK_EQ(get_elements_by_class("x", html).size(), n);
    });
    check_scaling("extract_attributes", 2500, [](size_t n) {
        std::string el = "<div";
        for (size_t i = 0; i < n; ++i)
            el += " a" + std::to_string(i) + "=\"v\"";
        CHECK_EQ(extract_attributes(el + ">").as_object().size(), n);
    });
    // Boundary: incomplete entity / tag at end of a huge input.
    CHECK_EQ(unescape_html(repeat("x", 100000) + "&am").size(), 100003u);
    CHECK(!clean_html(std::nullopt).has_value());
    CHECK_EQ(clean_html(std::string("")).value_or("?"), "");
}

void test_xml_scaling() {
    check_scaling("parse_xml siblings", 10000, [](size_t n) {
        std::string s = "<root>";
        for (size_t i = 0; i < n; ++i)
            s += "<item id=\"" + std::to_string(i) + "\">v</item>";
        auto doc = parse_xml(s + "</root>");
        CHECK(doc && doc->children.size() == n);
    });
    check_scaling("parse_xml attributes", 5000, [](size_t n) {
        std::string s = "<root";
        for (size_t i = 0; i < n; ++i)
            s += " a" + std::to_string(i) + "=\"v\"";
        auto doc = parse_xml(s + "/>");
        CHECK(doc && doc->attrib.size() == n);
    });
    check_scaling("xml findall_path .//item", 10000, [](size_t n) {
        std::string s = "<root>";
        for (size_t i = 0; i < n; ++i) s += "<item>v</item>";
        auto doc = parse_xml(s + "</root>");
        CHECK(doc && doc->findall_path(".//item").size() == n);
    });
    // Long namespace URI shared by many children must not be copied
    // per node (interned names); correctness at scale is the guard
    // here, memory blow-up would show as time/RSS in CI.
    {
        std::string uri = "urn:" + repeat("x", 4000);
        std::string s = "<root xmlns:p=\"" + uri + "\">";
        for (int i = 0; i < 2000; ++i) s += "<p:item>v</p:item>";
        auto doc = parse_xml(s + "</root>");
        CHECK(doc && doc->children.size() == 2000u);
        CHECK(doc && doc->children[0].tag.same_copy(doc->children[1999].tag));
        // Namespace URIs over the 4096-byte cap are rejected, not
        // retained/copied per element.
        std::string huge = "<root xmlns:p=\"urn:" + repeat("x", 5000) +
                           "\"><p:item>v</p:item></root>";
        CHECK(!parse_xml(huge).has_value());
    }
}

void test_subtitles_scaling() {
    check_scaling("webvtt cues", 5000, [](size_t n) {
        std::string s = "WEBVTT\n\n";
        for (size_t i = 0; i < n; ++i)
            s += "00:00:01.000 --> 00:00:02.000\nhello world\n\n";
        size_t cues = 0;
        for (auto& b : parse_fragment(s))
            if (b.kind == BlockKind::Cue) ++cues;
        CHECK_EQ(cues, n);
    });
    check_scaling("dfxp2srt cues", 2500, [](size_t n) {
        std::string s = "<tt><body><div>";
        for (size_t i = 0; i < n; ++i)
            s += "<p begin=\"00:00:01.000\" end=\"00:00:02.000\">hi</p>";
        CHECK(dfxp2srt(s + "</div></body></tt>").size() > n);
    });
}

void test_filename_and_url_scaling() {
    check_scaling("sanitize_filename _ run", 10000, [](size_t n) {
        std::string out =
            sanitize_filename("a" + repeat("_", n) + "b", false, false);
        CHECK_EQ(out, "a_b");
    });
    check_scaling("sanitize_filename long", 10000, [](size_t n) {
        CHECK(sanitize_filename(repeat("hello world: test? ", n)).size() > n);
    });
    check_scaling("sanitize_path components", 5000, [](size_t n) {
        CHECK(sanitize_path(repeat("dir/", n) + "file.txt").size() > n);
    });
    check_scaling("parse_qs params", 5000, [](size_t n) {
        std::string url = "https://example.com/?";
        for (size_t i = 0; i < n; ++i) {
            if (i) url += "&";
            url += "k" + std::to_string(i) + "=v";
        }
        CHECK_EQ(parse_qs(url).items.size(), n);
    });
    check_scaling("url_unquote escapes", 10000, [](size_t n) {
        CHECK_EQ(url_unquote(repeat("%41%42", n)).size(), 2 * n);
    });
    // parse_qs semantics: repeated keys group, order kept.
    {
        auto q = parse_qs("https://example.com/?a=1&b=2&a=3");
        CHECK_EQ(q.items.size(), 2u);
        CHECK(q.get("a") && q.get("a")->size() == 2u);
        CHECK_EQ(q.items[0].first, "a");
    }
    // Filename boundaries.
    CHECK_EQ(sanitize_filename(""), "");
    CHECK_EQ(sanitize_filename(repeat("_", 100000), false, false), "_");
    CHECK_EQ(sanitize_filename(repeat(".", 100000)), "_");
}

void test_huge_and_boundary() {
    // 1 MiB JSON string value, round-trip through dump/parse.
    {
        std::string big(1 << 20, 'x');
        Value v = parse_json("{\"s\":\"" + big + "\"}");
        CHECK_EQ(v.get_string("s").size(), big.size());
        CHECK_EQ(parse_json(v.dump()).get_string("s").size(), big.size());
    }
    // Nesting at the parser depth limit parses; beyond it throws
    // (never stack-overflows), for both arrays and objects.
    for (int depth : {100, 500, 2000, 100000}) {
        std::string s = repeat("[", depth) + "1" + repeat("]", depth);
        bool threw = false;
        try {
            (void)parse_json(s);
        } catch (const std::exception&) {
            threw = true;
        }
        CHECK(depth <= 500 ? !threw : threw);
    }
    // Budgeted parse: exactly at budget passes, one node over throws.
    {
        size_t nodes = 0, bytes = 0;
        Value v = parse_json_budgeted("[1,2,3]", 4, 0, &nodes, &bytes);
        CHECK_EQ(v.as_array().size(), 3u);
        CHECK_EQ(nodes, 4u);
        CHECK_THROWS(parse_json_budgeted("[1,2,3]", 3, 0));
        CHECK_THROWS(parse_json_budgeted("\"abcdef\"", 1, 5));
        CHECK_EQ(parse_json_budgeted("\"abcdef\"", 1, 6).as_string().size(),
                 6u);
    }
    // Deep XML: parses or cleanly rejects, never crashes/hangs.
    {
        std::string s = repeat("<a>", 5000) + "x" + repeat("</a>", 5000);
        auto doc = parse_xml(s);  // either outcome is acceptable
        CHECK(!doc || doc->children.size() == 1u);
        CHECK(!parse_xml(repeat("<a>", 5000)).has_value());
    }
    // Huge single text node / attribute value.
    {
        std::string big(1 << 20, 'y');
        auto doc = parse_xml("<root a=\"" + big + "\">" + big + "</root>");
        CHECK(doc && doc->text.size() == big.size());
        CHECK(doc && doc->attr("a") && doc->attr("a")->size() == big.size());
    }
    // Empty / minimal inputs everywhere.
    CHECK(parse_json("null").is_null());
    CHECK_EQ(parse_json("[]").as_array().size(), 0u);
    CHECK_EQ(parse_json("{}").as_object().size(), 0u);
    CHECK_EQ(unescape_html(""), "");
    CHECK_EQ(url_unquote(""), "");
    CHECK_EQ(parse_qs("https://example.com/").items.size(), 0u);
    CHECK_THROWS(dfxp2srt(""));  // invalid TTML, not empty output
}

}  // namespace

int main() {
    test_json_scaling();
    test_dict_helpers_scaling();
    test_html_scaling();
    test_xml_scaling();
    test_subtitles_scaling();
    test_filename_and_url_scaling();
    test_huge_and_boundary();
    return test_finish("perf_regression");
}
