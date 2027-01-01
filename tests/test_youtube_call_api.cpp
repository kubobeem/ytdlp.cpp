// Tests for youtube_call_api.cpp (_call_api / _extract_response
// connection layer). No network, no real credentials: the
// fetcher is a fixture and SID cookie values are dummies.
#include "youtube_call_api.hpp"

#include <string>
#include <vector>

#include "test_common.hpp"
using namespace ytdlp;

namespace {
struct Fixture {
  std::vector<FetchRequest> requests;
  std::vector<std::string> warnings;
  std::vector<std::string> cookie_lookups;
  std::vector<std::string> bodies;  // served in order, last repeats
  bool fetch_fails = false;

  ExtractContext ctx(const Value& params = Value::object({})) {
    ExtractContext c = make_context(
        [this](const FetchRequest& req) -> std::optional<FetchResult> {
          requests.push_back(req);
          if (fetch_fails) return std::nullopt;
          size_t i = std::min(requests.size() - 1, bodies.size() - 1);
          return FetchResult{bodies[i], req.url};
        },
        params,
        [this](const std::string& m) { warnings.push_back(m); });
    c.cookies_for_url =
        [this](const std::string& url)
        -> std::map<std::string, std::string> {
      cookie_lookups.push_back(url);
      return {{"SAPISID", "dummy-sid"}, {"LOGIN_INFO", "dummy"}};
    };
    return c;
  }
};

Value params_with_arg(const std::string& key, const std::string& value) {
  Value yt = Value::object({});
  yt.set(key, Value::array({Value(value)}));
  Value args = Value::object({});
  args.set("youtube", yt);
  Value params = Value::object({});
  params.set("extractor_args", args);
  return params;
}

bool has_header(const FetchRequest& req, const std::string& name) {
  return req.headers.find(name) != req.headers.end();
}
}  // namespace

int main() {
  // ---- auth-host predicate ----
  CHECK(youtube_is_api_auth_host("www.youtube.com"));
  CHECK(youtube_is_api_auth_host("music.youtube.com"));
  CHECK(youtube_is_api_auth_host("youtube.com"));
  CHECK(youtube_is_api_auth_host("WWW.YouTube.COM:443"));
  CHECK(youtube_is_api_auth_host("www.youtube-nocookie.com"));
  CHECK(youtube_is_api_auth_host("www.youtubekids.com"));
  CHECK(!youtube_is_api_auth_host("youtube.com.evil.example"));
  CHECK(!youtube_is_api_auth_host("notyoutube.com"));
  CHECK(!youtube_is_api_auth_host("evil.example"));
  CHECK(!youtube_is_api_auth_host(""));

  // ---- basic _call_api wiring ----
  {
    Fixture f;
    f.bodies = {R"({"contents":{},"responseContext":{}})"};
    auto ctx = f.ctx();
    YoutubeCallApiOptions o;
    o.ep = "browse";
    o.video_id = "item1";
    o.query.set("browseId", Value("VL123"));
    o.visitor_data = "VIS";
    o.timestamp = 1700000000;
    auto r = youtube_call_api(ctx, o);
    CHECK(r.has_value());
    CHECK_EQ(f.requests.size(), size_t(1));
    const auto& req = f.requests[0];
    CHECK_EQ(req.url,
             std::string("https://www.youtube.com/youtubei/v1/browse"));
    CHECK_EQ(req.query.at("prettyPrint"), std::string("false"));
    CHECK(req.query.find("key") == req.query.end());
    CHECK(req.data->find("\"browseId\":\"VL123\"") != std::string::npos);
    CHECK(req.data->find("\"clientName\":\"WEB\"") != std::string::npos);
    CHECK(req.data->find("\"hl\":\"en\"") != std::string::npos);
    CHECK_EQ(req.headers.at("X-YouTube-Client-Name"), std::string("1"));
    CHECK(has_header(req, "X-YouTube-Client-Version"));
    CHECK_EQ(req.headers.at("Origin"),
             std::string("https://www.youtube.com"));
    CHECK_EQ(req.headers.at("X-Goog-Visitor-Id"), std::string("VIS"));
    CHECK_EQ(req.headers.at("Content-Type"),
             std::string("application/json"));
    CHECK(req.max_bytes > 0);
    // Cookie auth: SID looked up scoped to www.youtube.com,
    // SAPISIDHASH generated with the pinned timestamp.
    CHECK_EQ(f.cookie_lookups.size(), size_t(1));
    CHECK_EQ(f.cookie_lookups[0],
             std::string("https://www.youtube.com"));
    CHECK(req.headers.at("Authorization").rfind(
              "SAPISIDHASH 1700000000_", 0) == 0);
    CHECK_EQ(req.headers.at("X-Origin"),
             std::string("https://www.youtube.com"));
    // The dummy SID itself never appears in the request.
    CHECK(req.headers.at("Authorization").find("dummy-sid") ==
          std::string::npos);
    CHECK(req.data->find("dummy-sid") == std::string::npos);
  }

  // Query context wins over the built context (upstream
  // data.update(query)); explicit context is used as-is.
  {
    Fixture f;
    f.bodies = {"{}"};
    auto ctx = f.ctx();
    YoutubeCallApiOptions o;
    o.ep = "player";
    o.context = Value::object(
        {{"client", Value::object({{"clientName", Value("IOS")}})}});
    o.query.set("videoId", Value("abc12345678"));
    CHECK(youtube_call_api(ctx, o).has_value());
    CHECK(f.requests[0].data->find("\"clientName\":\"IOS\"") !=
          std::string::npos);
  }

  // ---- innertube_key: extractor-arg wins, invalid dropped ----
  {
    Fixture f;
    f.bodies = {"{}"};
    auto ctx = f.ctx(params_with_arg("innertube_key", "ARGKEY_1-2"));
    YoutubeCallApiOptions o;
    o.ep = "search";
    o.api_key = "callerkey";
    CHECK(youtube_call_api(ctx, o).has_value());
    CHECK_EQ(f.requests[0].query.at("key"), std::string("ARGKEY_1-2"));
  }
  {
    Fixture f;
    f.bodies = {"{}"};
    auto ctx = f.ctx();
    YoutubeCallApiOptions o;
    o.ep = "search";
    o.api_key = "bad key&x=1";
    CHECK(youtube_call_api(ctx, o).has_value());
    CHECK(f.requests[0].query.find("key") == f.requests[0].query.end());
    CHECK_EQ(f.warnings.size(), size_t(1));  // not silent
  }

  // ---- non-YouTube innertube_host: no credentials cross ----
  {
    Fixture f;
    f.bodies = {"{}"};
    auto ctx = f.ctx(params_with_arg("innertube_host", "evil.example"));
    YoutubeCallApiOptions o;
    o.ep = "browse";
    o.headers = {{"Authorization", "Bearer x"},
                 {"Cookie", "SAPISID=dummy"},
                 {"X-Custom", "kept"}};
    o.ytcfg = parse_json(
        R"({"DELEGATED_SESSION_ID":"delegated","SESSION_INDEX":2})");
    CHECK(youtube_call_api(ctx, o).has_value());
    const auto& req = f.requests[0];
    CHECK_EQ(req.url,
             std::string("https://evil.example/youtubei/v1/browse"));
    CHECK(!has_header(req, "Authorization"));
    CHECK(!has_header(req, "Cookie"));
    CHECK(!has_header(req, "X-Origin"));
    CHECK(!has_header(req, "X-Goog-PageId"));
    CHECK(!has_header(req, "X-Goog-AuthUser"));
    CHECK_EQ(req.headers.at("X-Custom"), std::string("kept"));
    CHECK(f.cookie_lookups.empty());  // SID never even read
  }

  // ---- invalid host / endpoint refused before fetch ----
  for (const char* host :
       {"evil.example/path", "user@evil.example", "https://evil.example",
        "evil example", "-bad-.example", "a..b.example"}) {
    Fixture f;
    f.bodies = {"{}"};
    auto ctx = f.ctx(params_with_arg("innertube_host", host));
    YoutubeCallApiOptions o;
    o.ep = "browse";
    CHECK_THROWS(youtube_call_api(ctx, o));
    CHECK(f.requests.empty());
  }
  for (const char* ep : {"", "../player", "/player", "player?x=1",
                         "player#frag", "a//b"}) {
    // "a//b" is a valid path shape; only the rest must refuse.
    Fixture f;
    f.bodies = {"{}"};
    auto ctx = f.ctx();
    YoutubeCallApiOptions o;
    o.ep = ep;
    o.fatal = false;
    auto r = youtube_call_api(ctx, o);
    if (std::string(ep) == "a//b") {
      CHECK(r.has_value());
    } else {
      CHECK(!r.has_value());
      CHECK(f.requests.empty());
      CHECK_EQ(f.warnings.size(), size_t(1));
    }
  }

  // ---- budget: charged before fetch, fail-closed ----
  {
    Fixture f;
    f.bodies = {"{}"};
    auto ctx = f.ctx();
    YoutubeApiBudget budget{1};
    YoutubeCallApiOptions o;
    o.ep = "next";
    o.budget = &budget;
    CHECK(youtube_call_api(ctx, o).has_value());
    o.fatal = false;
    CHECK(!youtube_call_api(ctx, o).has_value());
    CHECK_EQ(f.requests.size(), size_t(1));
    CHECK_EQ(budget.used, 1LL);
  }

  // ---- response size cap ----
  {
    Fixture f;
    f.bodies = {std::string("{\"x\":\"") + std::string(100, 'a') + "\"}"};
    auto ctx = f.ctx();
    YoutubeCallApiOptions o;
    o.ep = "next";
    o.max_bytes = 16;
    o.fatal = false;
    CHECK(!youtube_call_api(ctx, o).has_value());
    CHECK_EQ(f.requests[0].max_bytes, 16LL);
  }

  // ---- fetch / parse failures: fatal throws, else warns ----
  {
    Fixture f;
    f.bodies = {"{}"};
    f.fetch_fails = true;
    auto ctx = f.ctx();
    YoutubeCallApiOptions o;
    o.ep = "next";
    CHECK_THROWS(youtube_call_api(ctx, o));
    o.fatal = false;
    CHECK(!youtube_call_api(ctx, o).has_value());
    CHECK_EQ(f.warnings.size(), size_t(1));
    o.warn_on_failure = false;
    CHECK(!youtube_call_api(ctx, o).has_value());
    CHECK_EQ(f.warnings.size(), size_t(1));  // caller aggregates
  }
  for (const char* body : {"not json", "[1,2]", "\"str\"", ""}) {
    Fixture f;
    f.bodies = {body};
    auto ctx = f.ctx();
    YoutubeCallApiOptions o;
    o.ep = "next";
    o.fatal = false;
    CHECK(!youtube_call_api(ctx, o).has_value());
  }

  // ---- _extract_response: alerts ----
  {
    Fixture f;
    f.bodies = {R"({"alerts":[{"alertRenderer":{"type":"WARNING",)"
                R"("text":{"simpleText":"careful"}}}]})"};
    auto ctx = f.ctx();
    YoutubeExtractResponseOptions o;
    o.call.ep = "browse";
    CHECK(youtube_extract_response(ctx, o).has_value());
    CHECK_EQ(f.warnings.size(), size_t(1));
  }
  {
    Fixture f;
    f.bodies = {R"({"alerts":[{"alertRenderer":{"type":"ERROR",)"
                R"("text":{"simpleText":"Sign in required"}}}]})"};
    auto ctx = f.ctx();
    YoutubeExtractResponseOptions o;
    o.call.ep = "notification/get_notification_menu";
    CHECK_THROWS(youtube_extract_response(ctx, o));
    o.call.fatal = false;
    CHECK(!youtube_extract_response(ctx, o).has_value());
  }
  // 'unknown error' alert is retried, then succeeds.
  {
    Fixture f;
    f.bodies = {R"({"alerts":[{"alertRenderer":{"type":"ERROR",)"
                R"("text":{"simpleText":"An unknown error occurred"}}}]})",
                R"({"contents":{}})"};
    auto ctx = f.ctx();
    YoutubeExtractResponseOptions o;
    o.call.ep = "browse";
    o.max_retries = 2;
    CHECK(youtube_extract_response(ctx, o).has_value());
    CHECK_EQ(f.requests.size(), size_t(2));
  }
  // Fetch failure is retried within the bound.
  {
    Fixture f;
    f.bodies = {R"({"contents":{}})"};
    auto ctx = f.ctx();
    int calls = 0;
    ctx.fetch = [&](const FetchRequest& req)
        -> std::optional<FetchResult> {
      f.requests.push_back(req);
      if (++calls < 3) return std::nullopt;
      return FetchResult{f.bodies[0], req.url};
    };
    YoutubeExtractResponseOptions o;
    o.call.ep = "browse";
    o.max_retries = 3;
    CHECK(youtube_extract_response(ctx, o).has_value());
    CHECK_EQ(calls, 3);
  }

  // ---- _extract_response: incomplete data ----
  {
    Fixture f;
    f.bodies = {"{}", R"({"contents":{"x":1}})"};
    auto ctx = f.ctx();
    YoutubeExtractResponseOptions o;
    o.call.ep = "browse";
    o.check_get_keys = {{"contents"}, {"onResponseReceivedCommands"}};
    o.max_retries = 2;
    CHECK(youtube_extract_response(ctx, o).has_value());
    CHECK_EQ(f.requests.size(), size_t(2));
  }
  {
    Fixture f;
    f.bodies = {"{}"};
    auto ctx = f.ctx();
    YoutubeExtractResponseOptions o;
    o.call.ep = "browse";
    o.check_get_keys = {{"actions"}};
    o.max_retries = 1;
    CHECK_THROWS(youtube_extract_response(ctx, o));
    CHECK_EQ(f.requests.size(), size_t(2));  // 1 try + 1 retry
    o.call.fatal = false;
    CHECK(!youtube_extract_response(ctx, o).has_value());
    CHECK(!f.warnings.empty());
  }
  // raise_incomplete_data makes even non-fatal callers throw.
  {
    Fixture f;
    f.bodies = {"{}"};
    auto ctx = f.ctx(params_with_arg("raise_incomplete_data", "1"));
    YoutubeExtractResponseOptions o;
    o.call.ep = "browse";
    o.call.fatal = false;
    o.check_get_keys = {{"actions"}};
    o.max_retries = 0;
    CHECK_THROWS(youtube_extract_response(ctx, o));
  }
  // Budget exhaustion is not retried.
  {
    Fixture f;
    f.bodies = {"{}"};
    auto ctx = f.ctx();
    YoutubeApiBudget budget{0};
    YoutubeExtractResponseOptions o;
    o.call.ep = "browse";
    o.call.budget = &budget;
    o.max_retries = 5;
    CHECK_THROWS(youtube_extract_response(ctx, o));
    CHECK(f.requests.empty());
  }

  return test_finish("test_youtube_call_api");
}
