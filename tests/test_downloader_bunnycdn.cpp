// Tests for downloader_bunnycdn (BunnyCdnFD).  Network is a fake
// UrlOpener -- nothing real is fetched and no real token is used.
// Pure-part expectations (ping hash / URL / time formatting) were
// taken from the pinned upstream yt-dlp 2026.12.12 formulas
// (hashlib.md5(f'{secret}_{context_id}_{time}_false_1080')) as an
// oracle.
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include <unistd.h>

#include "downloader_bunnycdn.hpp"
#include "downloader_registry.hpp"
#include "networking.hpp"
#include "test_common.hpp"

using namespace ytdlp;

namespace {

std::string tmpdir(const std::string& name) {
    std::string dir =
        "/tmp/bunnycdn_" + name + "_" + std::to_string((long long)getpid());
    std::string cmd = "mkdir -p " + dir;
    (void)std::system(cmd.c_str());
    return dir;
}

std::string read_file(const std::string& path) {
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) return "";
    std::string out;
    char buf[4096];
    size_t n;
    while ((n = std::fread(buf, 1, sizeof buf, f)) > 0) out.append(buf, n);
    std::fclose(f);
    return out;
}

std::vector<uint8_t> to_bytes(const std::string& s) { return {s.begin(), s.end()}; }

const char* kManifest =
    "#EXTM3U\n"
    "#EXT-X-VERSION:3\n"
    "#EXT-X-TARGETDURATION:10\n"
    "#EXT-X-MEDIA-SEQUENCE:0\n"
    "#EXTINF:10.0,\n"
    "seg1.ts\n"
    "#EXTINF:10.0,\n"
    "seg2.ts\n";

// Thread-safe fake transport: exact-URL bodies for manifest and
// segments, pattern match for ping URLs.  The manifest handler
// sleeps briefly so the ping thread (10ms cadence in tests) is
// guaranteed to fire while the download is in flight.
struct FakeOpener {
    std::map<std::string, std::vector<uint8_t>> bodies;
    std::vector<std::string> requested;
    std::vector<std::string> ping_urls;
    std::vector<std::string> ping_referers;
    bool ping_throws_http = false;
    bool ping_throws_generic = false;
    std::mutex mutex;

    UrlOpener as_opener() {
        return [this](const Request& req) {
            std::string url = req.url();
            {
                std::lock_guard<std::mutex> lock(mutex);
                requested.push_back(url);
                if (url.find("/ping?hash=") != std::string::npos) {
                    ping_urls.push_back(url);
                    ping_referers.push_back(
                        req.headers().get("Referer").value_or(""));
                }
            }
            if (url.find("/ping?hash=") != std::string::npos) {
                if (ping_throws_http) {
                    auto resp = std::make_shared<Response>(
                        std::vector<uint8_t>{}, url,
                        std::vector<std::pair<std::string, std::string>>{}, 403);
                    throw HTTPError(resp);
                }
                if (ping_throws_generic)
                    throw DownloadError("failed to fetch " + url);
                return std::make_shared<Response>(
                    to_bytes("ok"), url,
                    std::vector<std::pair<std::string, std::string>>{}, 200);
            }
            if (url.find(".m3u8") != std::string::npos)
                std::this_thread::sleep_for(std::chrono::milliseconds(60));
            auto it = bodies.find(url);
            if (it == bodies.end()) throw DownloadError("unexpected url: " + url);
            return std::make_shared<Response>(
                it->second, url,
                std::vector<std::pair<std::string, std::string>>{}, 200);
        };
    }

    void add_hls_fixture() {
        bodies["https://cdn.example/dir/v.m3u8"] = to_bytes(kManifest);
        bodies["https://cdn.example/dir/seg1.ts"] = to_bytes("AAAA");
        bodies["https://cdn.example/dir/seg2.ts"] = to_bytes("BBBB");
    }
};

Value ping_data_value() {
    return Value::object({
        {"url", Value("https://ping.example/ping")},
        {"headers", Value::object({{"Referer", Value("https://player.example/embed/1/abc")}})},
        {"secret", Value("s3cr3t")},
        {"context_id", Value("ctx-1")},
    });
}

Value bunny_info() {
    return Value::object({
        {"url", Value("https://cdn.example/dir/v.m3u8")},
        {"id", Value("abc")},
        {"ext", Value("mp4")},
        {"title", Value("test")},
        {"protocol", Value("bunnycdn")},
        {"_bunnycdn_ping_data", ping_data_value()},
    });
}

struct ScreenLog {
    std::vector<std::string> lines;
    std::vector<std::string> errors;
    std::mutex mutex;
    YdlHooks hooks() {
        YdlHooks h;
        h.to_screen = [this](const std::string& msg) {
            std::lock_guard<std::mutex> lock(mutex);
            lines.push_back(msg);
        };
        h.report_error = [this](const std::string& msg) {
            std::lock_guard<std::mutex> lock(mutex);
            errors.push_back(msg);
        };
        return h;
    }
    bool any_contains(const std::string& needle) {
        std::lock_guard<std::mutex> lock(mutex);
        for (const auto& l : lines)
            if (l.find(needle) != std::string::npos) return true;
        for (const auto& l : errors)
            if (l.find(needle) != std::string::npos) return true;
        return false;
    }
};

std::unique_ptr<BunnyCdnFD> make_fd(ScreenLog& log, FakeOpener& opener,
                                    Value params = Value::object({})) {
    auto fd = std::make_unique<BunnyCdnFD>(log.hooks(), params,
                                           opener.as_opener());
    fd->set_ping_interval_seconds(0.01);
    fd->set_random_fraction_source([] { return 0.123456; });
    return fd;
}

}  // namespace

int main() {
    // ---- format_ping_time (oracle: Python str(float)) ----
    CHECK_EQ(BunnyCdnFD::format_ping_time(2.0), "2.0");
    CHECK_EQ(BunnyCdnFD::format_ping_time(2.1), "2.1");
    CHECK_EQ(BunnyCdnFD::format_ping_time(2.123456), "2.123456");
    CHECK_EQ(BunnyCdnFD::format_ping_time(10.000001), "10.000001");
    CHECK_EQ(BunnyCdnFD::format_ping_time(100.999999), "100.999999");
    CHECK_EQ(BunnyCdnFD::format_ping_time(0.133456), "0.133456");

    // ---- ping_hash / ping_url (oracle: pinned upstream formula) ----
    CHECK_EQ(BunnyCdnFD::ping_hash("s3cr3t", "ctx-1", "2.123456"),
             "38ed73b83fafb780cb359e3fd2b28848");
    CHECK_EQ(BunnyCdnFD::ping_hash("", "", "2.0"),
             "c18b04a0b8534eaf59ed9e0ea7f50f95");
    CHECK_EQ(BunnyCdnFD::ping_hash("abc", "xyz", "4.5"),
             "f4d4b24595b90308552eb608e7e51be4");
    {
        auto data = BunnyCdnFD::parse_ping_data(bunny_info());
        CHECK(data.has_value());
        CHECK_EQ(data->url, "https://ping.example/ping");
        CHECK_EQ(data->secret, "s3cr3t");
        CHECK_EQ(data->context_id, "ctx-1");
        CHECK_EQ(data->headers.get("Referer").value_or(""),
                 "https://player.example/embed/1/abc");
        CHECK_EQ(BunnyCdnFD::ping_url(*data, 2.123456),
                 "https://ping.example/ping?hash="
                 "38ed73b83fafb780cb359e3fd2b28848"
                 "&time=2.123456&paused=false&resolution=1080");
    }

    // ---- parse_ping_data: fail-closed validation ----
    {
        Value info = bunny_info();
        info.set("_bunnycdn_ping_data", Value());
        CHECK(!BunnyCdnFD::parse_ping_data(info).has_value());
    }
    CHECK(!BunnyCdnFD::parse_ping_data(Value::object({})).has_value());
    auto reject = [](Value ping) {
        Value info = bunny_info();
        info.set("_bunnycdn_ping_data", ping);
        return !BunnyCdnFD::parse_ping_data(info).has_value();
    };
    {
        Value p = ping_data_value();
        p.set("url", Value("ftp://ping.example/ping"));
        CHECK(reject(p));
        p = ping_data_value();
        p.set("url", Value("https://ping.example/ping?x=1"));
        CHECK(reject(p));
        p = ping_data_value();
        p.set("url", Value("https://ping.example/ping#frag"));
        CHECK(reject(p));
        p = ping_data_value();
        p.set("secret", Value(""));
        CHECK(reject(p));
        p = ping_data_value();
        p.set("secret", Value(std::string("a\nb")));
        CHECK(reject(p));
        p = ping_data_value();
        p.set("context_id", Value(42));
        CHECK(reject(p));
        p = ping_data_value();
        p.set("headers", Value::object({{"Referer", Value(std::string("x\r\nInjected: y"))}}));
        CHECK(reject(p));
        p = ping_data_value();
        p.set("headers", Value::object({{"Bad Header", Value("x")}}));
        CHECK(reject(p));
        p = ping_data_value();
        p.set("headers", Value("Referer: x"));
        CHECK(reject(p));
        // headers absent is accepted (ping may still work).
        Value bare = Value::object({
            {"url", Value("https://ping.example/ping")},
            {"secret", Value("s")},
            {"context_id", Value("c")},
        });
        Value info = bunny_info();
        info.set("_bunnycdn_ping_data", bare);
        CHECK(BunnyCdnFD::parse_ping_data(info).has_value());
    }

    // ---- registry wiring ----
    {
        auto fd = make_downloader("bunnycdn", YdlHooks(), Value::object({}), nullptr);
        CHECK(fd != nullptr);
        CHECK_EQ(fd->fd_name(), "bunny_cdn");
        CHECK_EQ(protocol_map().at("bunnycdn"), "bunnycdn");
        Value info = bunny_info();
        CHECK_EQ(get_suitable_downloader_name(info, Value::object({})), "bunnycdn");
    }

    // ---- real_download: HLS segments + concurrent pings ----
    {
        std::string dir = tmpdir("ok");
        FakeOpener opener;
        opener.add_hls_fixture();
        ScreenLog log;
        auto fd = make_fd(log, opener);
        std::string out = dir + "/out.mp4";
        CHECK(fd->real_download(out, bunny_info()));
        CHECK_EQ(read_file(out), "AAAABBBB");
        CHECK(log.any_contains("[bunny_cdn] Downloading from BunnyCDN"));
        std::lock_guard<std::mutex> lock(opener.mutex);
        CHECK(!opener.ping_urls.empty());
        // First ping: elapsed 0.01 + fraction 0.123456 = 0.133456,
        // hash from the upstream oracle.
        CHECK_EQ(opener.ping_urls[0],
                 "https://ping.example/ping?hash="
                 "d430c714dfa92ad9278b86b53d1738f4"
                 "&time=0.133456&paused=false&resolution=1080");
        CHECK_EQ(opener.ping_referers[0],
                 "https://player.example/embed/1/abc");
        // The secret itself never appears in any requested URL.
        for (const auto& u : opener.requested)
            CHECK(u.find("s3cr3t") == std::string::npos);
        CHECK(!log.any_contains("s3cr3t"));
    }

    // ---- ping failure does not fail the download, leaks nothing ----
    for (int mode = 0; mode < 2; ++mode) {
        std::string dir = tmpdir(mode ? "ping_generic" : "ping_http");
        FakeOpener opener;
        opener.add_hls_fixture();
        opener.ping_throws_http = mode == 0;
        opener.ping_throws_generic = mode == 1;
        ScreenLog log;
        auto fd = make_fd(log, opener);
        std::string out = dir + "/out.mp4";
        CHECK(fd->real_download(out, bunny_info()));
        CHECK_EQ(read_file(out), "AAAABBBB");
        CHECK(log.any_contains("[bunny_cdn] Ping failed"));
        if (mode == 0) CHECK(log.any_contains("Ping failed: HTTP 403"));
        // Neither the secret nor the session hash reaches the log,
        // even when the transport error embeds the ping URL.
        CHECK(!log.any_contains("s3cr3t"));
        CHECK(!log.any_contains("hash="));
        CHECK(!log.any_contains("d430c714dfa92ad9278b86b53d1738f4"));
    }

    // ---- missing ping data: explicit error, no requests at all ----
    {
        std::string dir = tmpdir("nopd");
        FakeOpener opener;
        opener.add_hls_fixture();
        ScreenLog log;
        auto fd = make_fd(log, opener);
        Value info = bunny_info();
        info.set("_bunnycdn_ping_data", Value());
        CHECK(!fd->real_download(dir + "/out.mp4", info));
        CHECK(log.any_contains("Missing or invalid _bunnycdn_ping_data"));
        std::lock_guard<std::mutex> lock(opener.mutex);
        CHECK(opener.requested.empty());
    }

    // ---- no url opener: explicit error ----
    {
        ScreenLog log;
        BunnyCdnFD fd(log.hooks(), Value::object({}), nullptr);
        CHECK(!fd.real_download("/tmp/bunnycdn_noopener.mp4", bunny_info()));
        CHECK(log.any_contains("No URL opener"));
    }

    // ---- max_filesize budget is forwarded to the inner HlsFD ----
    {
        std::string dir = tmpdir("budget");
        FakeOpener opener;
        opener.add_hls_fixture();
        ScreenLog log;
        auto fd = make_fd(log, opener,
                          Value::object({{"max_filesize", Value(4)}}));
        auto budget = std::make_shared<SharedDownloadBudget>();
        fd->set_download_budget(budget);
        bool ok = false;
        try {
            ok = fd->real_download(dir + "/out.mp4", bunny_info());
        } catch (...) {
            ok = false;
        }
        // 8 bytes of segments against a 4-byte limit must not
        // silently succeed with the full file.
        CHECK(!ok || read_file(dir + "/out.mp4").size() <= 4);
        CHECK(budget->committed_bytes() > 0);
    }

    return test_finish("downloader_bunnycdn");
}
