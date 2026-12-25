// Tests for extractors_final91 (tver/tvplay/wordpress + wppilot/
// adobepass/unsupported). AdobePass is a base class upstream and is
// deliberately not registered; the rest are.
#include "extractor_base.hpp"
#include "extractors_final91.hpp"
#include <memory>
#include <string>
#include <vector>
#include "test_common.hpp"
#include "utils_errors.hpp"
using namespace ytdlp;

int main() {
    std::vector<std::shared_ptr<InfoExtractor>> out;
    register_group91_extractors(out);
    CHECK_EQ(out.size(), size_t(11));

    std::vector<std::string> keys;
    for (auto& e : out) keys.push_back(e->ie_key());
    std::vector<std::string> want = {
        "TVer", "TVerOlympic", "TVPlay", "TVPlayHome",
        "WordpressPlaylistEmbed", "WordpressMiniAudioPlayerEmbed",
        "WPPilot", "WPPilotChannels", "KnownDRM", "KnownPiracy",
        "KnownLiability",
    };
    CHECK(keys == want);
    // AdobePass must stay unregistered (no _VALID_URL upstream).
    for (auto& k : keys) CHECK(k != "AdobePass");

    auto by_key = [&](const std::string& k) -> InfoExtractor* {
        for (auto& e : out)
            if (e->ie_key() == k) return e.get();
        return nullptr;
    };

    // URL matching / id extraction.
    auto* tver = by_key("TVer");
    CHECK(tver->suitable("https://tver.jp/episodes/ep12345"));
    CHECK_EQ(tver->match_id("https://tver.jp/episodes/ep12345").value_or(""),
             std::string("ep12345"));
    CHECK(!tver->suitable("https://example.com/episodes/ep12345"));

    auto* olympic = by_key("TVerOlympic");
    CHECK(olympic->suitable(
        "https://tver.jp/olympic/milanocortina2026/video/play/abc123"));
    CHECK_EQ(olympic->match_id(
                 "https://tver.jp/olympic/milanocortina2026/live/play/xyz")
                 .value_or(""),
             std::string("xyz"));

    auto* wppilot = by_key("WPPilot");
    CHECK(wppilot->suitable("wppilot:tvp1"));
    CHECK_EQ(wppilot->match_id("https://pilot.wp.pl/tv#tvp2").value_or(""),
             std::string("tvp2"));

    auto* channels = by_key("WPPilotChannels");
    CHECK(channels->suitable("wppilot:"));
    CHECK(!channels->suitable("wppilot:tvp1"));

    // Embed-only wordpress extractors never match a URL directly and
    // refuse a direct extract.
    ExtractContext ctx = make_context(
        [](const FetchRequest&) -> std::optional<FetchResult> {
            return std::nullopt;
        });
    for (const char* k :
         {"WordpressPlaylistEmbed", "WordpressMiniAudioPlayerEmbed"}) {
        auto* e = by_key(k);
        CHECK(e->valid_url().empty());
        CHECK_THROWS(e->real_extract("https://example.com/", ctx));
    }

    // Unsupported-site extractors match and raise instead of extracting.
    auto* drm = by_key("KnownDRM");
    CHECK(drm->suitable("https://www.hulu.com/watch/123"));
    CHECK_THROWS(drm->real_extract("https://www.hulu.com/watch/123", ctx));
    auto* piracy = by_key("KnownPiracy");
    CHECK(piracy->suitable("https://dood.watch/e/abc"));
    CHECK_THROWS(piracy->real_extract("https://dood.watch/e/abc", ctx));
    auto* liability = by_key("KnownLiability");
    CHECK(liability->suitable("https://motherless.com/ABC123"));
    CHECK_THROWS(
        liability->real_extract("https://motherless.com/ABC123", ctx));

    // WPPilot channel parsing helper.
    Value chan = Value::object({});
    chan.set("id", Value(42));
    chan.set("name", Value("TVP1"));
    chan.set("thumbnail", Value("https://cdn.example.com/t.jpg"));
    Value parsed = frag91B::frag91B_wppilot_parse_channel(chan);
    CHECK_EQ(parsed.get_string("id"), std::string("42"));
    CHECK_EQ(parsed.get_string("title"), std::string("TVP1"));
    CHECK(parsed.get_bool("is_live"));
    CHECK_EQ(parsed.find("thumbnails")->as_array().size(), size_t(1));

    // AdobePass helpers: unknown MSO gives null, the MVPD
    // resource string is a well-formed XML-ish payload.
    CHECK(frag91B::frag91B_adobepass_mso_info("no-such-mso").is_null());
    Value mso = frag91B::frag91B_adobepass_mso_info("DTV");
    CHECK(mso.is_object());
    CHECK_EQ(mso.get_string("name"), std::string("DIRECTV"));
    std::string resource = frag91B::frag91B_adobepass_mvpd_resource(
        "provider", "Title", "guid-1", "TV-PG");
    CHECK(resource.find("guid-1") != std::string::npos);
    CHECK(resource.find("Title") != std::string::npos);

    // Wordpress webpage helpers tolerate a page with no embeds.
    auto entries = frag91A::frag91A_wordpress_playlist_extract_from_webpage(
        ctx, "https://example.com/post", "<html><body>none</body></html>");
    CHECK(entries.empty());

    return test_finish("extractors_final91");
}
