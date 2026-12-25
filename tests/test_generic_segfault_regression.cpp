// Regression test: Generic extraction segfaulted on a real ~1.4MB
// YouTube watch page (2026-12-25). Root cause was in rta_search():
// the marker regexes >[^<]*you acknowledge... and >\s*...2257 were
// run with std::regex over the whole page, and libstdc++'s
// backtracking matcher recurses once per character consumed by
// [^<]* / \s*, overflowing the stack on a >50k-char text run with
// no '<' (the page's inline script). No real site is contacted;
// the long runs are generated here.
#include <string>

#include "extractor_base.hpp"
#include "extractor_common.hpp"
#include "test_common.hpp"

using namespace ytdlp;

int main() {
    const std::string long_text(200000, 'a');
    const std::string long_space(200000, ' ');

    // The exact crash shape: '>' + long run without '<', no marker.
    CHECK(!rta_search("<html><script>" + long_text + "</script></html>"));
    // Long whitespace run after '>' (the \s* marker).
    CHECK(!rta_search("<html>" + long_space + "x</html>"));

    // Marker semantics preserved, including after a long run.
    CHECK_EQ(*rta_search(">you acknowledge you are at least 21 years old"), 21);
    CHECK_EQ(*rta_search("<script>" + long_text +
                         "</script><p>you acknowledge you are at least 18 years old"),
             18);
    // Phrase inside a tag (a '<' between the last '>' and the phrase)
    // must not match.
    CHECK(!rta_search("<a title=\"you acknowledge you are at least 21 years old\">"));
    CHECK_EQ(*rta_search("<p>2257</p>"), 18);
    CHECK_EQ(*rta_search("<p> 18 U.S.C. 2257</p>"), 18);
    CHECK_EQ(*rta_search("<p>18 USC \xc2\xa7 2257.</p>"), 18);
    CHECK(!rta_search("<p>22570</p>"));
    CHECK(!rta_search("<p>18 2257</p>"));

    // End to end through GenericIE with a watch-page-shaped fixture:
    // og:video embed plus a huge inline script. Must return the
    // embed result instead of segfaulting.
    std::string page =
        "<html><head><title>Some Video - Example</title>"
        "<meta property=\"og:video:url\" "
        "content=\"https://www.youtube.com/embed/abc123XYZ_-\">"
        "<script>var data = \"" +
        long_text +
        "\";</script></head><body>"
        "<iframe src=\"https://www.youtube.com/embed/abc123XYZ_-\"></iframe>"
        "</body></html>";
    WebpageFetcher fetch = [&](const FetchRequest& req) -> std::optional<FetchResult> {
        return FetchResult{page, req.url};
    };
    auto ctx = make_context(fetch);
    Value info = extract_url("https://example.com/watch?v=abc123XYZ_-", ctx);
    const Value* url = info.find("url");
    CHECK(url && url->is_string());
    if (url && url->is_string())
        CHECK(url->as_string().find("youtube.com/embed/abc123XYZ_-") !=
              std::string::npos);

    return test_finish("generic_segfault_regression");
}
