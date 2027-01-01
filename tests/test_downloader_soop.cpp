// Tests for downloader_soop (SoopVodFD). Network is fake
// (UrlOpener / CliDeps fixtures) -- nothing real is fetched and
// no credentials are involved. Pure-part expectations (refresh
// decision table, private_auth request bytes, FD_NAME) were
// taken from the pinned upstream yt-dlp 2026.12.12
// downloader/soop.py + extractor/afreecatv.py run as an oracle
// with a mocked ydl/cookiejar/clock.
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include <unistd.h>

#include "cli.hpp"
#include "downloader_registry.hpp"
#include "downloader_soop.hpp"
#include "networking.hpp"
#include "test_common.hpp"

using namespace ytdlp;

namespace {

std::string tmpdir(const std::string& name) {
    std::string dir = "/tmp/soop_" + name + "_" +
                      std::to_string((long long)getpid());
    std::filesystem::create_directories(dir);
    return dir;
}

std::string read_file(const std::string& path) {
    std::ifstream fp(path, std::ios::binary);
    std::ostringstream ss;
    ss << fp.rdbuf();
    return ss.str();
}

std::vector<uint8_t> to_bytes(const std::string& s) {
    return {s.begin(), s.end()};
}

Value soop_info(double last_refresh) {
    return Value::object({
        {"id", Value("KEY3")},
        {"title", Value("Subscriber VOD")},
        {"ext", Value("mp4")},
        {"protocol", Value("soopvod")},
        {"url", Value("https://cdn.example.com/soop/sub.m3u8")},
        {"webpage_url", Value("https://vod.sooplive.com/player/333")},
        {"_cookie_refresh_params",
         Value::object({
             {"m3u8_url", Value("https://cdn.example.com/soop/sub.m3u8")},
             {"strm_id", Value("bjthree")},
             {"video_id", Value("333")},
             {"_last_refresh", Value(last_refresh)},
         })},
    });
}

const char* kManifest =
    "#EXTM3U\n"
    "#EXT-X-VERSION:3\n"
    "#EXT-X-TARGETDURATION:10\n"
    "#EXT-X-MEDIA-SEQUENCE:0\n"
    "#EXTINF:10.0,\n"
    "seg1.ts\n"
    "#EXTINF:10.0,\n"
    "seg2.ts\n"
    "#EXT-X-ENDLIST\n";

struct FakeOpener {
    std::map<std::string, std::vector<uint8_t>> bodies;
    std::vector<Request> requests;
    std::mutex mu;

    UrlOpener as_opener() {
        return [this](const Request& req) {
            std::lock_guard<std::mutex> lock(mu);
            requests.push_back(req);
            auto it = bodies.find(req.url());
            if (it == bodies.end())
                throw DownloadError("unexpected url: " + req.url());
            return std::make_shared<Response>(
                it->second, req.url(),
                std::vector<std::pair<std::string, std::string>>{}, 200);
        };
    }
};

Cookie cookie(const std::string& name, std::optional<int64_t> expires) {
    Cookie c;
    c.name = name;
    c.value = "v";
    c.domain = ".example.com";
    c.expires = expires;
    return c;
}

bool wait_until(const std::function<bool()>& pred, int ms = 3000) {
    for (int i = 0; i < ms; ++i) {
        if (pred()) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    return pred();
}

}  // namespace

int main() {
    constexpr double NOW = 1000000.0;

    // ---- refresh decision (oracle table) ----
    // (expiration, last_refresh, expected) at now=NOW.
    CHECK(!soop_should_refresh(NOW, NOW + 1000, 0));   // exp_far
    CHECK(!soop_should_refresh(NOW, NOW + 16, 0));     // exp_16
    CHECK(soop_should_refresh(NOW, NOW + 15, 0));      // exp_15
    CHECK(soop_should_refresh(NOW, NOW + 14, 0));      // exp_14
    CHECK(!soop_should_refresh(NOW, 0, NOW - 74));     // exp_none_recent
    CHECK(soop_should_refresh(NOW, 0, NOW - 75));      // exp_none_75
    CHECK(soop_should_refresh(NOW, 0, NOW - 76));      // exp_none_old
    CHECK(!soop_should_refresh(NOW, 0, NOW - 10));     // exp_zero

    // ---- cloudfront expiration: min over CloudFront cookies ----
    CHECK_EQ(soop_cloudfront_expiration({}), 0.0);
    CHECK_EQ(soop_cloudfront_expiration(
                 {cookie("CloudFront-Policy", (int64_t)NOW + 1000),
                  cookie("CloudFront-Signature", (int64_t)NOW + 10),
                  cookie("Other", (int64_t)NOW + 1)}),
             NOW + 10);
    CHECK_EQ(soop_cloudfront_expiration(
                 {cookie("CloudFront-X", std::nullopt)}),
             0.0);
    CHECK_EQ(soop_cloudfront_expiration({cookie("CloudFront-X", 0)}), 0.0);
    CHECK_EQ(soop_cloudfront_expiration(
                 {cookie("xCloudFronty", (int64_t)NOW + 5)}),
             NOW + 5);  // substring match, like upstream `in`

    // ---- private_auth request (oracle bytes) ----
    {
        SoopRefreshParams p{"https://cdn.example.com/x.m3u8", "bj1", "123", 0};
        Request req = soop_cloudfront_auth_request(
            p, "https://vod.sooplive.com/player/123");
        CHECK_EQ(req.url(),
                 "https://live.sooplive.com/api/private_auth.php");
        CHECK_EQ(req.method(), "POST");
        CHECK_EQ(req.headers().get("Referer").value_or(""),
                 "https://vod.sooplive.com/player/123");
        CHECK_EQ(req.headers().get("Origin").value_or(""),
                 "https://vod.sooplive.com");
        CHECK_EQ(req.headers().get("Content-Type").value_or(""),
                 "application/x-www-form-urlencoded");
        std::string body(req.data()->begin(), req.data()->end());
        CHECK_EQ(body, "type=vod&strm_id=bj1&title_no=123&url="
                       "https%3A%2F%2Fcdn.example.com%2Fx.m3u8");
        // Escaping matches urlencode_postdata (oracle).
        SoopRefreshParams q{"https://cdn.example.com/a b.m3u8?x=1&y=2",
                            "bj/1", "123", 0};
        Request req2 = soop_cloudfront_auth_request(
            q, "https://vod.sooplive.com/player/123");
        std::string body2(req2.data()->begin(), req2.data()->end());
        CHECK_EQ(body2, "type=vod&strm_id=bj%2F1&title_no=123&url="
                        "https%3A%2F%2Fcdn.example.com%2Fa+b.m3u8%3Fx%3D1"
                        "%26y%3D2");
    }

    // ---- params parsing / validation (fail-closed) ----
    {
        std::string err;
        auto ok = soop_refresh_params(soop_info(42), &err);
        CHECK(ok.has_value());
        CHECK_EQ(ok->m3u8_url, "https://cdn.example.com/soop/sub.m3u8");
        CHECK_EQ(ok->strm_id, "bjthree");
        CHECK_EQ(ok->video_id, "333");
        CHECK_EQ(ok->last_refresh, 42.0);

        CHECK(!soop_refresh_params(Value::object({}), &err));
        CHECK(err.find("_cookie_refresh_params") != std::string::npos);

        Value bad = soop_info(0);
        bad.set("_cookie_refresh_params", Value("nope"));
        CHECK(!soop_refresh_params(bad, &err));

        Value bad2 = soop_info(0);
        Value rp = *bad2.find("_cookie_refresh_params");
        rp.set("m3u8_url", Value("file:///etc/passwd"));
        bad2.set("_cookie_refresh_params", rp);
        CHECK(!soop_refresh_params(bad2, &err));

        Value bad3 = soop_info(0);
        Value rp3 = *bad3.find("_cookie_refresh_params");
        rp3.erase("strm_id");
        bad3.set("_cookie_refresh_params", rp3);
        CHECK(!soop_refresh_params(bad3, &err));

        Value bad4 = soop_info(-1);
        CHECK(!soop_refresh_params(bad4, &err));

        // Numeric video_id stringifies like Python urlencode.
        Value num = soop_info(0);
        Value rpn = *num.find("_cookie_refresh_params");
        rpn.set("video_id", Value(333.0));
        num.set("_cookie_refresh_params", rpn);
        auto okn = soop_refresh_params(num, &err);
        CHECK(okn.has_value());
        CHECK_EQ(okn->video_id, "333");
    }

    // ---- refresher thread: refresh, stamp, failure logging ----
    {
        std::atomic<double> now{NOW};
        std::atomic<int> calls{0};
        std::vector<std::string> logs;
        std::mutex log_mu;
        SoopRefreshParams p{"https://cdn.example.com/x.m3u8", "bj1", "123",
                            NOW - 100};
        SoopCookieRefresher r(
            p, [] { return 0.0; },
            [&] { ++calls; },
            [&](const std::string& m) {
                std::lock_guard<std::mutex> lock(log_mu);
                logs.push_back(m);
            },
            std::chrono::milliseconds(1), [&] { return now.load(); });
        r.start();
        CHECK(wait_until([&] { return calls.load() >= 1; }));
        r.stop();
        CHECK_EQ(r.last_refresh(), NOW);
        int after_stop = calls.load();
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
        CHECK_EQ(calls.load(), after_stop);  // joined: no late calls
        CHECK(logs.empty());
    }
    {
        // Not due: no refresh.
        std::atomic<int> calls{0};
        SoopRefreshParams p{"https://cdn.example.com/x.m3u8", "bj1", "123",
                            NOW};
        SoopCookieRefresher r(
            p, [] { return NOW + 1000; }, [&] { ++calls; },
            [](const std::string&) {}, std::chrono::milliseconds(1),
            [] { return NOW; });
        r.start();
        std::this_thread::sleep_for(std::chrono::milliseconds(30));
        r.stop();
        CHECK_EQ(calls.load(), 0);
    }
    {
        // Failure: logged upstream-style, last_refresh not stamped,
        // loop keeps retrying.
        std::vector<std::string> logs;
        std::mutex log_mu;
        SoopRefreshParams p{"https://cdn.example.com/x.m3u8", "bj1", "123",
                            0};
        SoopCookieRefresher r(
            p, [] { return 0.0; },
            [] { throw std::runtime_error("boom"); },
            [&](const std::string& m) {
                std::lock_guard<std::mutex> lock(log_mu);
                logs.push_back(m);
            },
            std::chrono::milliseconds(1), [] { return NOW; });
        r.start();
        CHECK(wait_until([&] { return r.refresh_attempts() >= 2; }));
        r.stop();
        CHECK_EQ(r.last_refresh(), 0.0);
        std::lock_guard<std::mutex> lock(log_mu);
        CHECK(!logs.empty());
        CHECK_EQ(logs[0],
                 "[soop_vod] Cookie refresh attempt failed: boom");
    }

    // ---- registry wiring ----
    {
        auto fd = make_downloader("soopvod", YdlHooks(), Value::object({}),
                                  nullptr);
        CHECK(fd != nullptr);
        CHECK_EQ(fd->fd_name(), "soop_vod");
        Value info = soop_info(0);
        CHECK_EQ(get_suitable_downloader_name(info, Value::object({})),
                 "soopvod");
    }

    // ---- SoopVodFD end-to-end over fake HLS ----
    {
        std::string dir = tmpdir("e2e");
        FakeOpener opener;
        opener.bodies["https://cdn.example.com/soop/sub.m3u8"] =
            to_bytes(kManifest);
        opener.bodies["https://cdn.example.com/soop/seg1.ts"] =
            to_bytes("AAAA");
        opener.bodies["https://cdn.example.com/soop/seg2.ts"] =
            to_bytes("BBBB");
        auto jar = std::make_shared<YoutubeDLCookieJar>();
        std::vector<std::string> screen;
        YdlHooks hooks;
        hooks.to_screen = [&](const std::string& m) { screen.push_back(m); };
        SoopVodFD fd(hooks, Value::object({}), opener.as_opener(),
                     default_process_runner(), jar);
        std::atomic<int> progress{0};
        fd.add_progress_hook([&](Value&) { ++progress; });
        double now = std::chrono::duration<double>(
                         std::chrono::system_clock::now()
                             .time_since_epoch())
                         .count();
        std::string out = dir + "/out.mp4";
        CHECK(fd.real_download(out, soop_info(now)));
        CHECK_EQ(read_file(out), "AAAABBBB");
        CHECK(!screen.empty());
        CHECK_EQ(screen[0],
                 "[soop_vod] Downloading Soop subscription VOD HLS");
        CHECK(progress.load() > 0);  // hooks forwarded to HlsFD
    }

    // ---- fail-closed: missing params / opener / jar / referer ----
    {
        std::string dir = tmpdir("failclosed");
        auto jar = std::make_shared<YoutubeDLCookieJar>();
        std::vector<std::string> errors;
        YdlHooks hooks;
        hooks.report_error = [&](const std::string& m) {
            errors.push_back(m);
        };
        FakeOpener opener;
        SoopVodFD fd(hooks, Value::object({}), opener.as_opener(),
                     default_process_runner(), jar);
        Value no_params = soop_info(0);
        no_params.erase("_cookie_refresh_params");
        CHECK(!fd.real_download(dir + "/a.mp4", no_params));
        CHECK(!errors.empty());
        CHECK(errors.back().find("_cookie_refresh_params") !=
              std::string::npos);
        CHECK(opener.requests.empty());  // nothing fetched

        Value no_ref = soop_info(0);
        no_ref.erase("webpage_url");
        CHECK(!fd.real_download(dir + "/b.mp4", no_ref));
        CHECK(errors.back().find("webpage_url") != std::string::npos);

        SoopVodFD no_opener(hooks, Value::object({}), nullptr,
                            default_process_runner(), jar);
        CHECK(!no_opener.real_download(dir + "/c.mp4", soop_info(0)));
        CHECK(errors.back().find("no URL opener") != std::string::npos);

        SoopVodFD no_jar(hooks, Value::object({}), opener.as_opener(),
                         default_process_runner(), nullptr);
        CHECK(!no_jar.real_download(dir + "/d.mp4", soop_info(0)));
        CHECK(errors.back().find("no cookie jar") != std::string::npos);
    }

    // ---- CLI end-to-end: extractor -> soopvod -> HLS download ----
    {
        std::string dir = tmpdir("cli");
        std::atomic<int> auth_posts{0};
        CliDeps deps;
        deps.cookie_jar = std::make_shared<YoutubeDLCookieJar>();
        deps.fetch = [&](const FetchRequest& req)
            -> std::optional<FetchResult> {
            if (req.url.find("api.m.sooplive.com/station/video/a/view") !=
                std::string::npos) {
                return FetchResult{
                    "{\"data\": {\"title\": \"Subscriber VOD\", "
                    "\"writer_nick\": \"Nick Three\", \"bj_id\": \"bjthree\", "
                    "\"sub_upload_type\": \"subscriber\", "
                    "\"total_file_duration\": 600000, \"files\": [{\"file\": "
                    "\"https://cdn.example.com/soop/sub.m3u8\", "
                    "\"file_info_key\": \"KEY3\", \"duration\": 600000, "
                    "\"file_start\": \"2024-03-04 05:06:07\"}]}}",
                    req.url};
            }
            if (req.url ==
                "https://live.sooplive.com/api/private_auth.php") {
                ++auth_posts;
                // Body must arrive intact (not dropped).
                if (!req.data ||
                    req.data->find("strm_id=bjthree") == std::string::npos ||
                    req.data->find("title_no=333") == std::string::npos)
                    return std::nullopt;
                return FetchResult{"ok", req.url};
            }
            if (req.url == "https://cdn.example.com/soop/sub.m3u8")
                return FetchResult{kManifest, req.url};
            return std::nullopt;
        };
        deps.get_bytes = [](const std::string& url,
                            const std::map<std::string, std::string>&)
            -> std::optional<std::string> {
            if (url == "https://cdn.example.com/soop/sub.m3u8")
                return std::string(kManifest);
            if (url == "https://cdn.example.com/soop/seg1.ts")
                return std::string("AAAA");
            if (url == "https://cdn.example.com/soop/seg2.ts")
                return std::string("BBBB");
            return std::nullopt;
        };
        std::ostringstream out, err;
        int rc = run_cli({"-o", dir + "/%(id)s.%(ext)s",
                          "https://vod.sooplive.com/player/333"},
                         deps, out, err);
        CHECK_EQ(rc, 0);
        CHECK_EQ(read_file(dir + "/KEY3.ts"), "AAAABBBB");
        CHECK(auth_posts.load() >= 1);  // extractor's initial auth
        CHECK(err.str().find("[soop_vod]") != std::string::npos);

        // Without the session jar the CLI refuses explicitly
        // instead of downloading without refresh.
        CliDeps no_jar = deps;
        no_jar.cookie_jar = nullptr;
        std::ostringstream out2, err2;
        int rc2 = run_cli({"-o", dir + "/x.%(ext)s",
                           "https://vod.sooplive.com/player/333"},
                          no_jar, out2, err2);
        CHECK(rc2 != 0);
        CHECK(err2.str().find("soopvod") != std::string::npos);
    }

    return test_finish("downloader_soop");
}
