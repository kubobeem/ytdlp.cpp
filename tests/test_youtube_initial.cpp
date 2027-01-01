// Tests for youtube_initial.cpp (initial-fetch connection layer).
// All fetching is mocked through ExtractContext::fetch; no network.
#include "youtube_initial.hpp"

#include <string>
#include <vector>

#include "test_common.hpp"
#include "utils_errors.hpp"

using namespace ytdlp;

namespace {

struct Mock {
    std::vector<FetchRequest> reqs;
    std::vector<std::string> warnings;
    ExtractContext ctx;
    YoutubeInitialState state;
    YoutubeInitialOptions options;

    explicit Mock(WebpageFetcher fn, Value params = Value::object({})) {
        ctx = make_context(
            [this, fn](const FetchRequest& req)
                -> std::optional<FetchResult> {
                reqs.push_back(req);
                return fn(req);
            },
            params,
            [this](const std::string& msg) { warnings.push_back(msg); });
    }
};

std::string watch_page(const std::string& initial) {
    return "<script>ytcfg.set({\"INNERTUBE_API_KEY\":\"TESTKEY\","
           "\"INNERTUBE_CONTEXT\":{\"client\":{\"clientName\":\"WEB\","
           "\"clientVersion\":\"2.0\",\"visitorData\":\"VD1\"}}});"
           "</script><script>var ytInitialData = " +
           initial + ";</script>";
}

Value params_with_args(const std::string& json) {
    return parse_json(json);
}

}  // namespace

int main() {
    // ---- IE_NAME / extract_id ----
    CHECK_EQ(youtube_ie_name("Youtube"), std::string("youtube"));
    CHECK_EQ(youtube_ie_name("YoutubeTab"), std::string("youtube:tab"));
    CHECK_EQ(youtube_ie_name("YoutubePlaylist"),
             std::string("youtube:playlist"));
    CHECK_EQ(youtube_ie_name("YoutubeSearchURL"),
             std::string("youtube:search_url"));
    CHECK_EQ(youtube_ie_name("YoutubeNotifications"),
             std::string("youtube:notif"));
    CHECK_EQ(youtube_ie_name("YoutubeYtBe"), std::string("YoutubeYtBe"));
    CHECK_EQ(youtube_extract_id(
                 "https://www.youtube.com/watch?v=dQw4w9WgXcQ&t=1"),
             std::string("dQw4w9WgXcQ"));
    CHECK_EQ(youtube_extract_id("https://youtu.be/dQw4w9WgXcQ"),
             std::string("dQw4w9WgXcQ"));
    CHECK_EQ(youtube_extract_id("dQw4w9WgXcQ"),
             std::string("dQw4w9WgXcQ"));
    // list= defers to playlist extractors: not a YoutubeIE id.
    CHECK_THROWS(youtube_extract_id(
        "https://www.youtube.com/watch?v=dQw4w9WgXcQ&list=PL1234567890"));
    CHECK_THROWS(youtube_extract_id("https://example.com/watch?v=x"));
    try {
        youtube_extract_id("https://example.com/");
        CHECK(false);
    } catch (const ExtractorError& e) {
        CHECK(std::string(e.what()).find("Invalid URL:") == 0);
    }

    // ---- _real_initialize: pref/consent/auth/webpage_client ----
    {
        Mock m([](const FetchRequest&) { return std::nullopt; });
        youtube_real_initialize(m.ctx, m.state, m.options);
        CHECK(m.state.initialized);
        CHECK_EQ(m.state.webpage_client, std::string("web"));
        CHECK(!m.state.passed_auth_cookies);
        CHECK(m.state.set_cookies.count("PREF"));
        CHECK(m.state.set_cookies.at("PREF").find("hl=en") !=
              std::string::npos);
        CHECK_EQ(m.state.set_cookies.at("SOCS"), std::string("CAI"));
    }
    {
        // Auth cookies: no consent mutation, passed_auth set.
        Mock m([](const FetchRequest&) { return std::nullopt; });
        m.options.cookies_known = true;
        m.options.cookies = {{"LOGIN_INFO", "x"}, {"SAPISID", "y"}};
        youtube_real_initialize(m.ctx, m.state, m.options);
        CHECK(m.state.authenticated);
        CHECK(m.state.passed_auth_cookies);
        CHECK(!m.state.set_cookies.count("SOCS"));
    }
    {
        // Non-consented SOCS is left alone; invalid webpage_client
        // warns and falls back to web.
        Mock m([](const FetchRequest&) { return std::nullopt; },
               params_with_args(
                   R"({"extractor_args":{"youtube":{"webpage_client":["bogus"]}}})"));
        m.options.cookies_known = true;
        m.options.cookies = {{"SOCS", "XYZ"}};
        youtube_real_initialize(m.ctx, m.state, m.options);
        CHECK_EQ(m.state.webpage_client, std::string("web"));
        CHECK(!m.state.set_cookies.count("SOCS"));
        CHECK_EQ(m.warnings.size(), 1u);
    }
    {
        // login_required without auth throws explicitly.
        Mock m([](const FetchRequest&) { return std::nullopt; });
        m.options.login_required = true;
        CHECK_THROWS(
            youtube_real_initialize(m.ctx, m.state, m.options));
    }

    // ---- _request_webpage: fatal/non-fatal + rotation warning ----
    {
        Mock m([](const FetchRequest&) { return std::nullopt; });
        FetchRequest req;
        req.url = "https://www.youtube.com/watch?v=dQw4w9WgXcQ";
        req.video_id = "dQw4w9WgXcQ";
        auto res = youtube_request_webpage(m.ctx, m.state, m.options,
                                           req, false);
        CHECK(!res);
        CHECK_EQ(m.warnings.size(), 1u);
        CHECK_THROWS(youtube_request_webpage(m.ctx, m.state, m.options,
                                             req, true));
        CHECK_EQ(m.state.requests, 2LL);
    }
    {
        Mock m([](const FetchRequest& req) {
            return std::optional<FetchResult>(
                FetchResult{"page", req.url});
        });
        m.state.passed_auth_cookies = true;
        m.options.cookie_provider = [] {
            return std::map<std::string, std::string>{};
        };
        FetchRequest req;
        req.url = "https://www.youtube.com/";
        auto res = youtube_request_webpage(m.ctx, m.state, m.options,
                                           req, false);
        CHECK(res.has_value());
        CHECK_EQ(m.warnings.size(), 1u);
        CHECK(m.warnings[0].find("no longer valid") !=
              std::string::npos);
    }

    // ---- _download_initial_webpage: query/headers/skip/retries ----
    {
        Mock m([](const FetchRequest& req) {
            return std::optional<FetchResult>(
                FetchResult{"<html>watch</html>", req.url});
        });
        youtube_real_initialize(m.ctx, m.state, m.options);
        auto page = youtube_download_initial_webpage(
            m.ctx, m.state, m.options,
            "https://www.youtube.com/watch?v=dQw4w9WgXcQ", "web_safari",
            "dQw4w9WgXcQ");
        CHECK(page && *page == "<html>watch</html>");
        CHECK_EQ(m.reqs.size(), 1u);
        CHECK_EQ(m.reqs[0].query.at("bpctr"), std::string("9999999999"));
        CHECK_EQ(m.reqs[0].query.at("has_verified"), std::string("1"));
        CHECK(m.reqs[0].headers.count("User-Agent"));
        CHECK(m.reqs[0].headers.at("Cookie").find("SOCS=CAI") !=
              std::string::npos);
    }
    {
        // player_skip=webpage: no request spent.
        Mock m([](const FetchRequest& req) {
            return std::optional<FetchResult>(FetchResult{"x", req.url});
        },
               params_with_args(
                   R"({"extractor_args":{"youtube":{"player_skip":["webpage"]}}})"));
        auto page = youtube_download_initial_webpage(
            m.ctx, m.state, m.options,
            "https://www.youtube.com/watch?v=dQw4w9WgXcQ", "web",
            "dQw4w9WgXcQ");
        CHECK(!page);
        CHECK(m.reqs.empty());
    }
    {
        // player_params extractor arg becomes pp=.
        Mock m([](const FetchRequest& req) {
            return std::optional<FetchResult>(FetchResult{"x", req.url});
        },
               params_with_args(
                   R"({"extractor_args":{"youtube":{"player_params":["PPVAL"]}}})"));
        youtube_download_initial_webpage(
            m.ctx, m.state, m.options,
            "https://www.youtube.com/watch?v=dQw4w9WgXcQ", "web",
            "dQw4w9WgXcQ");
        CHECK_EQ(m.reqs[0].query.at("pp"), std::string("PPVAL"));
    }
    {
        // Retries: extractor_retries=2 -> 3 attempts, one warning.
        Mock m([](const FetchRequest&) { return std::nullopt; },
               params_with_args(R"({"extractor_retries":2})"));
        auto page = youtube_download_initial_webpage(
            m.ctx, m.state, m.options,
            "https://www.youtube.com/watch?v=dQw4w9WgXcQ", "web",
            "dQw4w9WgXcQ");
        CHECK(!page);
        CHECK_EQ(m.reqs.size(), 3u);
        CHECK_EQ(m.warnings.size(), 1u);
        // Huge retries are capped (budget): at most 11 attempts.
        Mock big([](const FetchRequest&) { return std::nullopt; },
                 params_with_args(R"({"extractor_retries":100000})"));
        youtube_download_initial_webpage(
            big.ctx, big.state, big.options,
            "https://www.youtube.com/watch?v=dQw4w9WgXcQ", "web",
            "dQw4w9WgXcQ");
        CHECK_EQ(big.reqs.size(), 11u);
    }

    // ---- _initial_extract: embedded initial data, no API spend ----
    {
        std::string page = watch_page(R"({"contents":{"x":1}})");
        Mock m([&](const FetchRequest& req) {
            return std::optional<FetchResult>(FetchResult{page, req.url});
        });
        youtube_real_initialize(m.ctx, m.state, m.options);
        auto out = youtube_initial_extract(
            m.ctx, m.state, m.options,
            "https://www.youtube.com/watch?v=dQw4w9WgXcQ",
            Value::object({}),
            "https://www.youtube.com/watch?v=dQw4w9WgXcQ", "web",
            "dQw4w9WgXcQ");
        CHECK(out.webpage.has_value());
        CHECK_EQ(out.webpage_ytcfg.get_string("INNERTUBE_API_KEY"),
                 std::string("TESTKEY"));
        CHECK(out.initial_data && out.initial_data->find("contents"));
        CHECK_EQ(m.reqs.size(), 1u);  // webpage only
        CHECK(!out.is_premium_subscriber);
    }
    {
        // Incomplete embedded data -> warning + `next` API fetch
        // with context/checkok/key; contents required.
        std::string page = watch_page(R"({"nope":1})");
        Mock m([&](const FetchRequest& req)
                   -> std::optional<FetchResult> {
            if (req.url.find("youtubei/v1/next") != std::string::npos)
                return FetchResult{R"({"contents":{"from":"api"}})",
                                   req.url};
            return FetchResult{page, req.url};
        });
        auto out = youtube_initial_extract(
            m.ctx, m.state, m.options,
            "https://www.youtube.com/watch?v=dQw4w9WgXcQ",
            Value::object({}),
            "https://www.youtube.com/watch?v=dQw4w9WgXcQ", "web",
            "dQw4w9WgXcQ");
        CHECK(out.initial_data &&
              out.initial_data->find("contents")->get_string("from") ==
                  "api");
        CHECK_EQ(m.reqs.size(), 2u);
        const auto& api = m.reqs[1];
        CHECK(api.data && api.data->find("\"videoId\":\"dQw4w9WgXcQ\"") !=
                              std::string::npos);
        CHECK(api.data->find("\"context\"") != std::string::npos);
        CHECK_EQ(api.query.at("key"), std::string("TESTKEY"));
        CHECK_EQ(api.query.at("prettyPrint"), std::string("false"));
        bool warned = false;
        for (auto& w : m.warnings)
            if (w.find("Incomplete data") != std::string::npos)
                warned = true;
        CHECK(warned);
    }
    {
        // player_skip=initial_data + webpage_skip: embedded ignored
        // and no API request; initial_data stays absent explicitly.
        std::string page = watch_page(R"({"contents":{"x":1}})");
        Mock m([&](const FetchRequest& req) {
            return std::optional<FetchResult>(FetchResult{page, req.url});
        },
               params_with_args(
                   R"({"extractor_args":{"youtube":{"webpage_skip":["initial_data"],"player_skip":["initial_data"]}}})"));
        auto out = youtube_initial_extract(
            m.ctx, m.state, m.options,
            "https://www.youtube.com/watch?v=dQw4w9WgXcQ",
            Value::object({}),
            "https://www.youtube.com/watch?v=dQw4w9WgXcQ", "web",
            "dQw4w9WgXcQ");
        CHECK(!out.initial_data);
        CHECK_EQ(m.reqs.size(), 1u);
    }
    {
        // Webpage-only variant spends no initial-data request even
        // when embedded data is incomplete.
        std::string page = watch_page(R"({"nope":1})");
        Mock m([&](const FetchRequest& req) {
            return std::optional<FetchResult>(FetchResult{page, req.url});
        });
        auto out = youtube_initial_extract(
            m.ctx, m.state, m.options,
            "https://www.youtube.com/watch?v=dQw4w9WgXcQ",
            Value::object({}),
            "https://www.youtube.com/watch?v=dQw4w9WgXcQ", "web",
            "dQw4w9WgXcQ", /*fetch_initial_data=*/false);
        CHECK(!out.initial_data);
        CHECK_EQ(m.reqs.size(), 1u);
    }
    {
        // No ytcfg on page -> default webpage-client ytcfg fallback.
        Mock m([](const FetchRequest& req) {
            return std::optional<FetchResult>(
                FetchResult{"<html></html>", req.url});
        },
               params_with_args(R"({"extractor_retries":0})"));
        auto out = youtube_initial_extract(
            m.ctx, m.state, m.options,
            "https://www.youtube.com/watch?v=dQw4w9WgXcQ",
            Value::object({}),
            "https://www.youtube.com/watch?v=dQw4w9WgXcQ", "web",
            "dQw4w9WgXcQ", /*fetch_initial_data=*/false);
        CHECK(out.webpage_ytcfg.find("INNERTUBE_CONTEXT"));
    }

    // ---- _extract_webpage (tab): incomplete retry, alerts ----
    {
        int calls = 0;
        std::string good = watch_page(R"({"contents":{"x":1}})");
        Mock m([&](const FetchRequest& req)
                   -> std::optional<FetchResult> {
            ++calls;
            if (calls == 1)
                return FetchResult{watch_page(R"({"nope":1})"), req.url};
            return FetchResult{good, req.url};
        });
        auto [page, data] = youtube_extract_webpage(
            m.ctx, m.state, m.options,
            "https://www.youtube.com/@chan/videos", "chan", true);
        CHECK(page.has_value());
        CHECK(data.find("contents"));
        CHECK_EQ(calls, 2);
    }
    {
        // Fatal alert: throws when fatal, warns+returns otherwise.
        std::string alert_page = watch_page(
            R"({"contents":{},"alerts":[{"alertWithButtonRenderer":{"type":"ERROR","text":{"simpleText":"boom"}}}]})");
        Mock m([&](const FetchRequest& req) {
            return std::optional<FetchResult>(
                FetchResult{alert_page, req.url});
        });
        CHECK_THROWS(youtube_extract_webpage(
            m.ctx, m.state, m.options, "https://www.youtube.com/@c",
            "c", true));
        Mock m2([&](const FetchRequest& req) {
            return std::optional<FetchResult>(
                FetchResult{alert_page, req.url});
        });
        auto [page, data] = youtube_extract_webpage(
            m2.ctx, m2.state, m2.options, "https://www.youtube.com/@c",
            "c", false);
        CHECK(page.has_value());
        CHECK(!m2.warnings.empty());
    }
    {
        // Fetch failure, fatal=false: (nullopt, {}) after retries.
        Mock m([](const FetchRequest&) { return std::nullopt; },
               params_with_args(R"({"extractor_retries":1})"));
        auto [page, data] = youtube_extract_webpage(
            m.ctx, m.state, m.options, "https://www.youtube.com/@c",
            "c", false);
        CHECK(!page);
        CHECK(data.is_object() && data.as_object().empty());
        CHECK_EQ(m.reqs.size(), 2u);
    }

    // ---- _extract_from_playlist: delegate vs inline ----
    {
        Mock m([](const FetchRequest&) { return std::nullopt; });
        Value playlist = parse_json(
            R"({"title":"Mix","playlistId":"RD1234567890","endpoint":{"commandMetadata":{"webCommandMetadata":{"url":"/playlist?list=RD1234567890"}}}})");
        Value out = youtube_extract_from_playlist(
            m.ctx, m.state, m.options, "RD1234567890",
            "https://www.youtube.com/watch?v=dQw4w9WgXcQ&list=RD1234567890",
            Value::object({}), playlist, Value::object({}));
        CHECK_EQ(out.get_string("_type"), std::string("url"));
        CHECK_EQ(out.get_string("ie_key"), std::string("YoutubeTab"));
        CHECK_EQ(out.get_string("url"),
                 std::string("https://www.youtube.com/playlist?list="
                             "RD1234567890"));
        CHECK(m.reqs.empty());
    }
    {
        // Known-unviewable MLCT: inline entries, paged once via
        // next API, dedup of the overlapping last video.
        auto panel = [](const char* id) {
            return std::string(
                       "{\"playlistPanelVideoRenderer\":{\"videoId\":\"") +
                   id + "\",\"title\":{\"simpleText\":\"t" + id +
                   "\"},\"navigationEndpoint\":{\"watchEndpoint\":"
                   "{\"videoId\":\"" +
                   id + "\"}}}}";
        };
        Value playlist = parse_json(
            "{\"title\":\"ML\",\"playlistId\":\"MLCT\",\"contents\":[" +
            panel("AAAAAAAAAAA") + "," + panel("BBBBBBBBBBB") + "]}");
        std::string page2 =
            "{\"contents\":{\"twoColumnWatchNextResults\":{\"playlist\":"
            "{\"playlist\":{\"title\":\"ML\",\"playlistId\":\"MLCT\","
            "\"contents\":[" +
            panel("BBBBBBBBBBB") + "," + panel("CCCCCCCCCCC") +
            "]}}}}}";
        int api_calls = 0;
        Mock m([&](const FetchRequest& req)
                   -> std::optional<FetchResult> {
            ++api_calls;
            if (api_calls == 1) return FetchResult{page2, req.url};
            return std::nullopt;  // paging stops explicitly
        });
        Value out = youtube_extract_from_playlist(
            m.ctx, m.state, m.options, "MLCT",
            "https://www.youtube.com/watch?v=AAAAAAAAAAA&list=MLCT",
            Value::object({}), playlist, Value::object({}));
        CHECK_EQ(out.get_string("_type"), std::string("playlist"));
        const Value* entries = out.find("entries");
        CHECK(entries && entries->is_array());
        CHECK_EQ(entries->as_array().size(), 3u);
        CHECK_EQ(out.get_string("id"), std::string("MLCT"));
        CHECK(api_calls >= 1);
        // Next-page query carries playlistId/videoId/params.
        CHECK(m.reqs[0].data &&
              m.reqs[0].data->find("\"playlistId\":\"MLCT\"") !=
                  std::string::npos);
    }
    {
        // Page cap truncates with an explicit warning.
        auto panel = [](const std::string& id) {
            return "{\"playlistPanelVideoRenderer\":{\"videoId\":\"" +
                   id + "\",\"title\":{\"simpleText\":\"t\"}}}";
        };
        Value playlist = parse_json(
            "{\"playlistId\":\"MLCT\",\"contents\":[" +
            panel("AAAAAAAAAAA") + "]}");
        int n = 0;
        Mock m([&](const FetchRequest& req)
                   -> std::optional<FetchResult> {
            ++n;
            std::string id = "VID" + std::to_string(10000000 + n);
            return FetchResult{
                "{\"contents\":{\"twoColumnWatchNextResults\":"
                "{\"playlist\":{\"playlist\":{\"playlistId\":\"MLCT\","
                "\"contents\":[" +
                    panel(id) + "]}}}}}",
                req.url};
        });
        m.options.max_inline_pages = 3;
        Value out = youtube_extract_from_playlist(
            m.ctx, m.state, m.options, "MLCT",
            "https://www.youtube.com/watch?v=AAAAAAAAAAA&list=MLCT",
            Value::object({}), playlist, Value::object({}));
        const Value* entries = out.find("entries");
        CHECK(entries && entries->as_array().size() == 3u);
        bool warned = false;
        for (auto& w : m.warnings)
            if (w.find("truncated at page cap") != std::string::npos)
                warned = true;
        CHECK(warned);
    }

    return test_finish("youtube_initial");
}
