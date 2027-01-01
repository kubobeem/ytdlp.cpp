// Tests for src/extractors_youtube_redirect.cpp. No site contacted;
// expected values from the Python oracle (_redirect.py _TESTS URLs).
#include "extractor_base.hpp"
#include "extractors_youtube_redirect.hpp"
#include <string>
#include "test_common.hpp"
using namespace ytdlp;
static std::string strf(const Value& v, const char* k) {
    const Value* f = v.find(k);
    return f && f->is_string() ? f->as_string() : std::string("<null>");
}
int main() {
    auto ctx = make_context(
        [](const FetchRequest&) -> std::optional<FetchResult> {
            return std::nullopt;
        });
    // Favourites/Subscriptions/History are _LOGIN_REQUIRED
    // upstream; give the context placeholder account cookies.
    // (Anonymous refusal is covered in test_youtube_auth.)
    ctx.cookie_jar = std::make_shared<YoutubeDLCookieJar>();
    for (const char* name : {"LOGIN_INFO", "SAPISID"}) {
        Cookie c;
        c.name = name;
        c.value = "placeholder";
        c.domain = ".youtube.com";
        c.domain_specified = true;
        c.domain_initial_dot = true;
        c.secure = true;
        ctx.cookie_jar->set_cookie(c);
    }
    auto check = [&](const char* in, const char* out_url,
                     const char* ie, const char* id) {
        auto info = extract_url(in, ctx);
        CHECK_EQ(strf(info, "url"), std::string(out_url));
        CHECK_EQ(strf(info, "ie_key"), std::string(ie));
        if (id) CHECK_EQ(strf(info, "id"), std::string(id));
    };
    check("https://youtu.be/yeWKywCrFtk?list=PL2qgrgXsNUG5ig9cat4ohreBjYLAPC0J5",
          "https://www.youtube.com/watch?v=yeWKywCrFtk&list=PL2qgrgXsNUG5ig9cat4ohreBjYLAPC0J5&feature=youtu.be",
          "YoutubeTab", "PL2qgrgXsNUG5ig9cat4ohreBjYLAPC0J5");
    check("https://www.youtube.com/embed/live_stream?channel=UC2_KI6RB__jGdlnK6dvFEZA",
          "https://www.youtube.com/channel/UC2_KI6RB__jGdlnK6dvFEZA/live",
          "YoutubeTab", "UC2_KI6RB__jGdlnK6dvFEZA");
    check("ytuser:phihag", "https://www.youtube.com/user/phihag",
          "YoutubeTab", "phihag");
    check(":ytfav", "https://www.youtube.com/playlist?list=LL",
          "YoutubeTab", nullptr);
    check(":ytfavorites", "https://www.youtube.com/playlist?list=LL",
          "YoutubeTab", nullptr);
    check(":ytwatchlater", "https://www.youtube.com/playlist?list=WL",
          "YoutubeTab", nullptr);
    check(":ytrec", "https://www.youtube.com/feed/recommended",
          "YoutubeTab", nullptr);
    check(":ytrecommended", "https://www.youtube.com/feed/recommended",
          "YoutubeTab", nullptr);
    check("https://youtube.com",
          "https://www.youtube.com/feed/recommended", "YoutubeTab",
          nullptr);
    check(":ytsubs", "https://www.youtube.com/feed/subscriptions",
          "YoutubeTab", nullptr);
    check(":ytsubscriptions",
          "https://www.youtube.com/feed/subscriptions", "YoutubeTab",
          nullptr);
    check(":ythistory", "https://www.youtube.com/feed/history",
          "YoutubeTab", nullptr);
    check("https://www.youtube.com/source/Lyj-MZSAA9o/shorts",
          "https://www.youtube.com/feed/sfv_audio_pivot?bp=8gUrCikSJwoLTHlqLU1aU0FBOW8SC0x5ai1NWlNBQTlvGgtMeWotTVpTQUE5bw%3D%3D",
          "YoutubeTab", nullptr);
    {
        auto info = extract_url(
            "https://consent.youtube.com/m?continue=https%3A%2F%2Fwww.youtube.com%2Flive%2FqVv6vCqciTM%3Fcbrd%3D1&gl=NL&m=0&pc=yt&hl=en&src=1",
            ctx);
        CHECK_EQ(strf(info, "url"),
                 std::string("https://www.youtube.com/live/qVv6vCqciTM?cbrd=1"));
    }
    CHECK_THROWS(extract_url("https://consent.youtube.com/m?gl=NL", ctx));
    CHECK_EQ(all_extractors().size(), 1769u);
    return test_finish("test_extractors_youtube_redirect");
}
