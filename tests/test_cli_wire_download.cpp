// Tests for src/cli_wire_download.{hpp,cpp}: download-family
// CLI options (fragment/ratelimit/retry/buffer/chunk/external).
#include "cli.hpp"
#include "cli_wire_download.hpp"
#include "test_common.hpp"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <thread>

using namespace ytdlp;

namespace {
bool parse_ok(const std::vector<std::string>& args, CliOptions* out) {
    auto r = parse_cli_args(args);
    if (r.options && out) *out = *r.options;
    return r.options.has_value();
}
std::string parse_err(const std::vector<std::string>& args) {
    auto r = parse_cli_args(args);
    return r.options ? "" : r.error;
}
}  // namespace

int main() {
    CliOptions o;
    // All 36 long options parse (no longer "unknown option").
    CHECK(parse_ok({"--concurrent-fragments", "1", "--limit-rate", "50K",
                    "--rate-limit", "4.2M", "--throttled-rate", "100K",
                    "--retries", "3", "--file-access-retries", "3",
                    "--fragment-retries", "5", "--extractor-retries", "2",
                    "--retry-sleep", "linear=1::2", "--retry-sleep",
                    "fragment:exp=1:20", "--skip-unavailable-fragments",
                    "--no-abort-on-unavailable-fragments",
                    "--abort-on-unavailable-fragments",
                    "--no-skip-unavailable-fragments", "--keep-fragments",
                    "--no-keep-fragments", "--buffer-size", "16K",
                    "--resize-buffer", "--no-resize-buffer",
                    "--http-chunk-size", "10M", "--hls-prefer-native",
                    "--hls-prefer-ffmpeg", "--hls-use-mpegts",
                    "--no-hls-use-mpegts", "--hls-split-discontinuity",
                    "--no-hls-split-discontinuity", "--downloader",
                    "native", "--external-downloader", "http:native",
                    "--downloader-args", "curl:--retry 3",
                    "--external-downloader-args", "aria2c:-x 4",
                    "--part", "--no-overwrites",
                    "--yes-overwrites", "--no-force-overwrites",
                    "--min-filesize", "50k", "--max-downloads", "7",
                    "https://example.com/v"},
                   &o));
    CHECK_EQ(o.download_wire.ratelimit.value_or(0),
             static_cast<long long>(4.2 * 1024 * 1024));
    CHECK_EQ(o.download_wire.retries.value_or(-1), 3LL);
    CHECK_EQ(o.download_wire.buffer_size.value_or(0), 16LL * 1024);
    CHECK_EQ(o.download_wire.http_chunk_size.value_or(0),
             10LL * 1024 * 1024);
    CHECK_EQ(o.download_wire.max_downloads.value_or(0), 7LL);
    CHECK(o.download_wire.retry_sleep.count("http") == 1);
    CHECK(o.download_wire.retry_sleep.count("fragment") == 1);
    CHECK(o.download_wire.external_downloader_args["curl"].size() == 2);
    // Last flag wins; --no-force-overwrites clears overwrites.
    CHECK(!o.download_wire.overwrites.has_value());
    // --no-part is a parse error (cli_wire_files: downloads
    // always use a temp sibling), so --part leaves nopart off.
    CHECK(o.download_wire.nopart.has_value() &&
          !*o.download_wire.nopart);

    // Short forms -N/-r/-R/-w, attached and clustered.
    CHECK(parse_ok({"-N1", "-r", "100K", "-R2", "-w",
                    "https://example.com/v"},
                   &o));
    CHECK_EQ(o.download_wire.concurrent_fragments.value_or(0), 1LL);
    CHECK_EQ(o.download_wire.ratelimit.value_or(0), 100LL * 1024);
    CHECK_EQ(o.download_wire.retries.value_or(-1), 2LL);
    CHECK(o.download_wire.overwrites.has_value() &&
          !*o.download_wire.overwrites);
    CHECK(!o.force_overwrites);

    // --yes-overwrites implies force + no-continue.
    CHECK(parse_ok({"--yes-overwrites", "https://example.com/v"}, &o));
    CHECK(o.force_overwrites);
    CHECK(!o.continue_dl);

    // Inline values, including empty (must not eat the URL).
    CHECK(parse_ok({"--limit-rate=1M", "https://example.com/v"}, &o));
    CHECK(o.urls.size() == 1);
    CHECK(!parse_err({"--limit-rate=", "https://example.com/v"}).empty());
    CHECK(!parse_err({"--part=x", "https://example.com/v"}).empty());
    CHECK(!parse_err({"--retries"}).empty());

    // Upstream-oracle values parse (the hand-written parser is
    // authoritative for these dests): infinite/large retry
    // counts, concurrent > 64 (consumers cap workers),
    // max-downloads 0 = unlimited, retry-sleep END < START,
    // bare --downloader-args (upstream compat remap).
    CHECK(parse_err({"--retries", "infinite", "u"}).empty());
    CHECK(parse_err({"--fragment-retries", "21", "u"}).empty());
    CHECK(!parse_err({"--concurrent-fragments", "0", "u"}).empty());
    CHECK(parse_err({"--concurrent-fragments", "65", "u"}).empty());
    CHECK(!parse_err({"--buffer-size", "1M", "u"}).empty());
    CHECK(!parse_err({"--buffer-size", "512", "u"}).empty());
    CHECK(!parse_err({"--http-chunk-size", "100M", "u"}).empty());
    CHECK(!parse_err({"--limit-rate", "0", "u"}).empty());
    CHECK(parse_err({"--max-downloads", "0", "u"}).empty());
    CHECK(!parse_err({"--retry-sleep", "999999", "u"}).empty());
    CHECK(parse_err({"--retry-sleep", "linear=5:1", "u"}).empty());
    CHECK(!parse_err({"--downloader", "bogus", "u"}).empty());
    CHECK(!parse_err({"--downloader", "bogusproto:curl", "u"}).empty());
    CHECK(parse_err({"--downloader-args", "curl", "u"}).empty());
    CHECK(!parse_err({"--downloader-args", "curl:'open", "u"}).empty());
    CHECK(parse_ok({"--downloader", "dash,m3u8:native", "u"}, &o));
    CHECK(o.download_wire.external_downloader.size() == 2);

    // Retry-sleep evaluation (upstream semantics + cap).
    DownloadRetrySleepSpec lin{DownloadRetrySleepSpec::Kind::kLinear, 1, 0, 2};
    CHECK_NEAR(retry_sleep_seconds(lin, 1), 1, 1e-9);
    CHECK_NEAR(retry_sleep_seconds(lin, 3), 5, 1e-9);
    DownloadRetrySleepSpec exp{DownloadRetrySleepSpec::Kind::kExp, 1, 20, 2};
    CHECK_NEAR(retry_sleep_seconds(exp, 3), 4, 1e-9);
    CHECK_NEAR(retry_sleep_seconds(exp, 10), 20, 1e-9);

    // Bucket 3: non-default values with no CLI consumer error
    // explicitly; defaults / already-behaviour pass.
    // Concurrent fragments and external downloaders have
    // integrated CLI consumers, so they are not gated.
    CHECK(parse_ok({"--concurrent-fragments", "4", "u"}, &o));
    CHECK(download_wire_cli_error(o.download_wire).empty());
    CHECK(parse_ok({"--downloader", "aria2c", "u"}, &o));
    CHECK(download_wire_cli_error(o.download_wire).empty());
    CHECK(parse_ok({"--keep-fragments", "u"}, &o));
    CHECK(!download_wire_cli_error(o.download_wire).empty());
    CHECK(!parse_err({"--no-part", "u"}).empty());
    CHECK(parse_ok({"--part", "--abort-on-unavailable-fragments",
                    "--hls-prefer-native", "--no-keep-fragments",
                    "--no-resize-buffer", "--downloader", "native", "u"},
                   &o));
    CHECK(download_wire_cli_error(o.download_wire).empty());

    // Params carry upstream dest names.
    CHECK(parse_ok({"--limit-rate", "1M", "--buffer-size", "16K",
                    "--http-chunk-size", "1M", "--retries", "3",
                    "--downloader", "curl", "--downloader-args",
                    "curl:--retry 3", "--min-filesize", "1K", "u"},
                   &o));
    Value params = Value::object({});
    apply_download_wire_params(o.download_wire, params);
    CHECK(params.find("ratelimit") &&
          params.find("ratelimit")->as_number() == 1024 * 1024);
    CHECK(params.find("buffersize") &&
          params.find("buffersize")->as_number() == 16 * 1024);
    CHECK(params.find("http_chunk_size") != nullptr);
    CHECK(params.find("external_downloader") != nullptr);
    CHECK(params.find("external_downloader_args") != nullptr);
    CHECK(params.find("min_filesize") != nullptr);

    // Wrap: retries + retry-sleep on download_file, pacing on
    // progress, throttled-rate failure, fragment retry.
    {
        CliOptions w;
        CHECK(parse_ok({"--retries", "2", "--retry-sleep", "0",
                        "--fragment-retries", "1", "u"},
                       &w));
        int calls = 0, frag_calls = 0;
        CliDeps deps;
        deps.download_file =
            [&calls](const std::string&,
                     const std::map<std::string, std::string>&,
                     const std::string&,
                     const std::function<void(std::int64_t,
                                              std::int64_t)>&) {
                ++calls;
                return calls < 3
                           ? std::optional<std::int64_t>()
                           : std::optional<std::int64_t>(10);
            };
        deps.get_bytes =
            [&frag_calls](const std::string&,
                          const std::map<std::string, std::string>&) {
                ++frag_calls;
                return frag_calls < 2
                           ? std::optional<std::string>()
                           : std::optional<std::string>("SEG");
            };
        wrap_download_wire_deps(w.download_wire, deps);
        auto r = deps.download_file("https://x/y", {}, "p", nullptr);
        CHECK(r && *r == 10);
        CHECK_EQ(calls, 3);
        auto seg = deps.get_bytes("https://x/s", {});
        CHECK(seg && *seg == "SEG");
        CHECK_EQ(frag_calls, 2);
    }
    {
        // 2000 bytes at 10000 B/s via progress must take >=0.15s.
        CliOptions w;
        CHECK(parse_ok({"--limit-rate", "10000", "u"}, &w));
        CliDeps deps;
        deps.download_file =
            [](const std::string&,
               const std::map<std::string, std::string>&,
               const std::string&,
               const std::function<void(std::int64_t, std::int64_t)>&
                   progress) {
                if (progress) progress(2000, 2000);
                return std::optional<std::int64_t>(2000);
            };
        wrap_download_wire_deps(w.download_wire, deps);
        auto t0 = std::chrono::steady_clock::now();
        auto r = deps.download_file("https://x/y", {}, "p", nullptr);
        double secs = std::chrono::duration<double>(
                          std::chrono::steady_clock::now() - t0)
                          .count();
        CHECK(r && *r == 2000);
        CHECK(secs >= 0.15);
    }
    {
        // Instant 10-byte download is below 1M B/s throttled rate
        // only if it takes measurable time; use a slow fixture.
        CliOptions w;
        CHECK(parse_ok({"--throttled-rate", "1M", "u"}, &w));
        CliDeps deps;
        deps.download_file =
            [](const std::string&,
               const std::map<std::string, std::string>&,
               const std::string&,
               const std::function<void(std::int64_t, std::int64_t)>&) {
                std::this_thread::sleep_for(
                    std::chrono::milliseconds(50));
                return std::optional<std::int64_t>(10);
            };
        wrap_download_wire_deps(w.download_wire, deps);
        CHECK(!deps.download_file("https://x/y", {}, "p", nullptr));
    }

    // max-downloads claim counter.
    {
        CliOptions w;
        CHECK(parse_ok({"--max-downloads", "2", "u"}, &w));
        CHECK(claim_download_slot(w.download_wire));
        CHECK(claim_download_slot(w.download_wire));
        CHECK(!claim_download_slot(w.download_wire));
    }

    // End-to-end: unsupported option is a usage error (rc 2),
    // min-filesize rejects a tiny download.
    namespace fs = std::filesystem;
    fs::path dir = fs::temp_directory_path() / "ytdlp_wire_dl_test";
    std::error_code ec;
    fs::remove_all(dir, ec);
    fs::create_directories(dir, ec);
    auto fixture = []() {
        CliDeps deps;
        deps.fetch = [](const FetchRequest& req)
            -> std::optional<FetchResult> {
            return FetchResult{"<html></html>", req.url};
        };
        deps.download_file =
            [](const std::string&,
               const std::map<std::string, std::string>&,
               const std::string& path,
               const std::function<void(std::int64_t, std::int64_t)>&) {
                std::ofstream fp(path, std::ios::binary);
                fp << "FAKEMP4DATA";
                fp.close();
                return std::optional<std::int64_t>(11);
            };
        deps.get_bytes = [](const std::string&,
                            const std::map<std::string, std::string>&)
            -> std::optional<std::string> { return std::nullopt; };
        return deps;
    };
    {
        std::ostringstream out, err;
        int rc = run_cli({"--keep-fragments",
                          "https://example.com/video.mp4"},
                         fixture(), out, err);
        CHECK_EQ(rc, 2);
        CHECK(err.str().find("keep-fragments") !=
              std::string::npos);
    }
    {
        std::ostringstream out, err;
        std::string tmpl = (dir / "%(id)s.%(ext)s").string();
        int rc = run_cli({"--min-filesize", "1M", "-o", tmpl,
                          "https://example.com/video.mp4"},
                         fixture(), out, err);
        CHECK(rc != 0);
        CHECK(err.str().find("min-filesize") != std::string::npos);
    }
    fs::remove_all(dir, ec);
    return test_finish("cli_wire_download");
}
