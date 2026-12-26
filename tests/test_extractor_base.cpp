// Tests for src/extractor_base.{hpp,cpp}: URL matching, match_id,
// match_valid_url, and the registry/dispatch helpers.
#include "extractor_base.hpp"

#include "test_common.hpp"

using namespace ytdlp;

namespace {
class DummyIE : public InfoExtractor {
public:
    std::string ie_key() const override { return "Dummy"; }
    std::string valid_url() const override {
        return R"(https?://(?:www\.)?example\.com/watch/(?P<id>[a-z0-9]+))";
    }
    Value real_extract(const std::string& url, ExtractContext&) override {
        return Value::object({{"id", Value(match_id(url).value_or(""))}});
    }
};
class NeverIE : public InfoExtractor {
public:
    std::string ie_key() const override { return "Never"; }
    std::string valid_url() const override { return ""; }
    Value real_extract(const std::string&, ExtractContext&) override { return Value(); }
};
}  // namespace

int main() {
    DummyIE ie;
    CHECK(ie.suitable("https://www.example.com/watch/abc123"));
    CHECK(ie.suitable("http://example.com/watch/abc123"));
    // re.match semantics: anchored at the start, trailing junk is allowed.
    CHECK(ie.suitable("https://example.com/watch/abc123/extra/ignored"));
    CHECK(!ie.suitable("https://www.example.com/other/abc123"));
    CHECK(!ie.suitable("https://www.example.com.evil.com/watch/abc123"));
    CHECK_EQ(ie.match_id("https://www.example.com/watch/abc123").value_or(""), "abc123");
    CHECK(!ie.match_id("https://www.example.com/other/abc123"));
    auto [named, groups] = ie.match_valid_url("https://www.example.com/watch/abc123");
    CHECK_EQ(named["id"], "abc123");
    CHECK_EQ(groups.size(), 2u);
    CHECK_EQ(groups[0], "https://www.example.com/watch/abc123");
    CHECK_EQ(groups[1], "abc123");
    CHECK_THROWS(ie.match_valid_url("https://www.example.com/other/abc123"));
    NeverIE never;
    CHECK(!never.suitable("https://example.com/anything"));
    CHECK_THROWS(never.match_valid_url("https://example.com/anything"));
    // Registry is non-empty and every entry has a usable key + pattern.
    // Embed-only extractors (Python _VALID_URL = False) have no pattern.
    static const std::vector<std::string> kEmbedOnly = {
        "SibnetEmbed", "Viously", "CamtasiaEmbed", "ElementorEmbed",
        "HTML5MediaEmbed", "QuotedHTML", "WordpressPlaylistEmbed",
        "WordpressMiniAudioPlayerEmbed", "DetikEmbed",
        "AMP", "AWS", "DaumList",  // base classes, no _VALID_URL upstream
    };
    CHECK(!all_extractors().empty());
    for (const auto& e : all_extractors()) {
        CHECK(!e->ie_key().empty());
        bool embed_only = false;
        for (const auto& k : kEmbedOnly) embed_only |= (e->ie_key() == k);
        CHECK(embed_only || !e->valid_url().empty());
    }
    // Dispatch through a real registered extractor.
    auto ctx = make_context([](const FetchRequest&) -> std::optional<FetchResult> {
        return std::nullopt;
    });
    Value r = extract_url("https://href.li/?https://example.com/v", ctx);
    CHECK_EQ(r.get_string("url"), "https://example.com/v");

    // ---- host index ----
    {
        auto keys = extractor_host_keys(R"(https?://(?:www\.)?youtube\.com/watch)");
        CHECK(keys && keys->size() == 1 && (*keys)[0] == "youtube.com");
        keys = extractor_host_keys(R"(https?://(?:youtu\.be|youtube\.com)/)");
        CHECK(keys && keys->size() == 2);
        keys = extractor_host_keys(R"(https?://(?:www\.)?(?:spiegel|manager-magazin)\.de/)");
        CHECK(keys && keys->size() == 2);
        keys = extractor_host_keys(R"(https?://(?:[^/]+\.)?businessinsider\.(?:com|nl)/)");
        CHECK(keys && keys->size() == 2);
        // Unprovable shapes stay always-checked.
        CHECK(!extractor_host_keys(R"(ytsearch:(?P<query>.+))"));
        CHECK(!extractor_host_keys(R"(https?://.+\.example\.com/)").has_value() == false);
        CHECK(!extractor_host_keys(R"(https?://(?:example\.com|[^/]+)/)"));
        CHECK(!extractor_host_keys(R"(https?://(?:example\.com)?/watch)"));
        CHECK(!extractor_host_keys(R"(https?://example\.com|https?://other\.net/)"));
        auto never = extractor_host_keys("");
        CHECK(never && never->empty());
        CHECK_EQ(extractor_url_host("https://user@WWW.YouTube.com:443/watch").value_or(""),
                 "www.youtube.com");
        // Glued prefixes / multi-branch schemes must not index a
        // domain that is not a label suffix of the real host.
        CHECK(!extractor_host_keys(
            R"(https?://(?:www\.)?polsat(?:box)?go\.pl/.+)"));
        CHECK(!extractor_host_keys(
            R"(https?://video(?:\.word)?press\.com/embed/)"));
        CHECK(!extractor_host_keys(
            R"(https?://(?:www\.)?bili(?:bili\.tv|intl\.com)/)"));
        CHECK(!extractor_host_keys(
            R"((?:https?://(?:content\.jwplatform|cdn\.jwplayer)\.com/|jwplatform:))"));
        CHECK(!extractor_host_keys(
            R"((?:https?://api\.spreaker\.com/episode|https?://spreaker\.com/episode))"));
        CHECK(!extractor_url_host("ytsearch:lofi"));
        CHECK(!extractor_url_host("https://exa_mple.com/"));
    }
    {
        // Candidates keep registration order and include every
        // extractor that could match; dispatch result is identical
        // to a linear suitable() scan on representative URLs.
        const auto& ies = all_extractors();
        std::vector<std::optional<std::string>> patterns;
        for (const auto& e : ies) patterns.push_back(e->valid_url());
        ExtractorHostIndex index;
        index.build_patterns(patterns);
        CHECK(index.indexed_count() > 1000);
        CHECK(index.always_count() < ies.size() / 2);
        const char* urls[] = {
            "https://www.youtube.com/watch?v=dQw4w9WgXcQ",
            "https://youtu.be/dQw4w9WgXcQ",
            "https://www.twitch.tv/somechannel",
            "https://vimeo.com/123456789",
            "https://www.bilibili.com/video/BV1xx411c7mD",
            "https://example.com/watch/abc",
            "https://href.li/?https://example.com/v",
            "ytsearch:lofi beats",
            "https://www.nicovideo.jp/watch/sm9",
            "https://polsatgo.pl/wideo/5024045/4121",
            "https://videopress.com/embed/kUJmAcSf",
            "http://content.jwplatform.com/players/nPripu9l-ALJ3XQCI.js",
            "https://www.spreaker.com/episode/title--60269615",
            "https://www.bilibili.tv/en/play/34613/999002",
            "https://www.jiosaavn.com/album/96/buIOjYZDrNA_",
            "https://www.svtplay.se/video/abc123?modalId=vid1",
        };
        for (const char* url : urls) {
            auto cand = index.candidates(url, ies.size());
            // Host URLs prune; host-less (ytsearch:) scans all.
            if (extractor_url_host(url)) {
                CHECK(cand.size() < ies.size());
            } else {
                CHECK_EQ(cand.size(), ies.size());
            }
            std::string via_index, via_linear;
            for (size_t i : cand) {
                if (ies[i]->suitable(url)) {
                    via_index = ies[i]->ie_key();
                    break;
                }
            }
            for (const auto& e : ies) {
                if (e->suitable(url)) {
                    via_linear = e->ie_key();
                    break;
                }
            }
            CHECK_EQ(via_index, via_linear);
        }
        // YouTube dispatch checks far fewer than all extractors.
        auto yt = index.candidates("https://www.youtube.com/watch?v=x", ies.size());
        CHECK(yt.size() * 3 < ies.size());
    }
    return test_finish("extractor_base");
}
