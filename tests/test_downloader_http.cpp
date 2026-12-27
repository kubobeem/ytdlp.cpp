// Tests for HttpFD (downloader/http.py) with a fake in-memory transport.
#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <limits>
#include <string>
#include <thread>
#include <unistd.h>
#include <vector>

#include "downloader_http.hpp"
#include "test_common.hpp"

using namespace ytdlp;
namespace fs = std::filesystem;

static std::vector<uint8_t> bytes_of(const std::string& s) {
    return std::vector<uint8_t>(s.begin(), s.end());
}
static std::string str_of(const std::vector<uint8_t>& v) {
    return std::string(v.begin(), v.end());
}

static std::string tmpdir() {
    static int n = 0;
    fs::path d = fs::temp_directory_path() /
                 ("ytdlp_http_test_" + std::to_string((long long)::getpid()) + "_" +
                  std::to_string(++n));
    fs::create_directories(d);
    return d.string();
}
static std::string read_file(const std::string& p) {
    std::ifstream f(p, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
}
static void write_file(const std::string& p, const std::string& s) {
    std::ofstream f(p, std::ios::binary);
    f << s;
}

// Fake transport: serves `body` honouring Range, with scripted failures.
struct FakeTransport {
    std::string body = "hello world";
    int fail_500 = 0;        // fail this many times with HTTP 500
    int fail_transport = 0;  // fail this many times with TransportError
    bool omit_content_range = false;
    bool omit_content_length = false;
    int calls = 0;
    std::vector<std::string> ranges_seen;

    std::shared_ptr<Response> operator()(const Request& req) {
        ++calls;
        if (fail_transport > 0) {
            --fail_transport;
            throw TransportError("fake transport down");
        }
        if (fail_500 > 0) {
            --fail_500;
            auto r = std::make_shared<Response>(
                std::vector<uint8_t>{}, req.url(),
                std::vector<std::pair<std::string, std::string>>{}, 500,
                std::string("Internal Server Error"));
            throw HTTPError(r);
        }
        auto range = parse_http_range(req.headers().get("Range").value_or(""));
        long long start = std::get<0>(range).value_or(0);
        long long end = std::get<1>(range).value_or((long long)body.size() - 1);
        if (std::get<0>(range)) ranges_seen.push_back(req.headers().get("Range").value_or(""));
        if (omit_content_range) {
            // Server ignores Range: serves the whole file, no Content-Range.
            start = 0;
            end = (long long)body.size() - 1;
        }
        if (start >= (long long)body.size()) {
            auto r = std::make_shared<Response>(
                std::vector<uint8_t>{}, req.url(),
                std::vector<std::pair<std::string, std::string>>{}, 416,
                std::string("Range Not Satisfiable"));
            throw HTTPError(r);
        }
        if (end >= (long long)body.size()) end = (long long)body.size() - 1;
        std::string slice = body.substr((size_t)start, (size_t)(end - start + 1));
        std::vector<std::pair<std::string, std::string>> hdrs;
        if (!omit_content_length)
            hdrs.push_back({"Content-length", std::to_string(slice.size())});
        if (std::get<0>(range) && !omit_content_range)
            hdrs.push_back({"Content-Range", "bytes " + std::to_string(start) + "-" +
                                                 std::to_string(end) + "/" +
                                                 std::to_string(body.size())});
        return std::make_shared<Response>(bytes_of(slice), req.url(), hdrs, 200,
                                          std::string("OK"));
    }
};

struct HookCapture {
    YdlHooks hooks;
    std::vector<std::string> screens;
    std::vector<std::string> errors;
    std::vector<Value> progress;
    HookCapture() {
        hooks.to_screen = [&](const std::string& s) { screens.push_back(s); };
        hooks.report_error = [&](const std::string& s) { errors.push_back(s); };
    }
};

int main() {
    // 1. Plain download.
    {
        std::string dir = tmpdir();
        std::string fn = dir + "/out.bin";
        auto ft = std::make_shared<FakeTransport>();
        HookCapture hc;
        HttpFD fd(hc.hooks, Value::object({}), [ft](const Request& r) { return (*ft)(r); });
        fd.add_progress_hook([&](Value& s) { hc.progress.push_back(s); });
        auto ret = fd.download(fn, Value::object({{"url", Value("http://example.com/f.bin")}}));
        CHECK(ret.first);
        CHECK_EQ(read_file(fn), "hello world");
        CHECK(!hc.progress.empty());
        CHECK_EQ(hc.progress.back().get_string("status"), "finished");
        CHECK_EQ((long long)hc.progress.back().get_number("downloaded_bytes"), 11);
        CHECK_EQ(ft->calls, 1);
    }
    // 2. Resume: existing .part with 5 bytes, server honours Range.
    {
        std::string dir = tmpdir();
        std::string fn = dir + "/out.bin";
        write_file(fn + ".part", "hello");
        auto ft = std::make_shared<FakeTransport>();
        HookCapture hc;
        HttpFD fd(hc.hooks, Value::object({}), [ft](const Request& r) { return (*ft)(r); });
        auto ret = fd.download(fn, Value::object({{"url", Value("http://example.com/f.bin")}}));
        CHECK(ret.first);
        CHECK_EQ(read_file(fn), "hello world");
        CHECK_EQ(ft->ranges_seen.size(), 1u);
        CHECK_EQ(ft->ranges_seen[0], "bytes=5-");
    }
    // 3. Resume refused (no Content-Range): whole file rewritten.
    {
        std::string dir = tmpdir();
        std::string fn = dir + "/out.bin";
        write_file(fn + ".part", "hello");
        auto ft = std::make_shared<FakeTransport>();
        ft->omit_content_range = true;
        HookCapture hc;
        HttpFD fd(hc.hooks, Value::object({}), [ft](const Request& r) { return (*ft)(r); });
        auto ret = fd.download(fn, Value::object({{"url", Value("http://example.com/f.bin")}}));
        CHECK(ret.first);
        CHECK_EQ(read_file(fn), "hello world");
    }
    // 4. 416 with matching length: already downloaded.
    {
        std::string dir = tmpdir();
        std::string fn = dir + "/out.bin";
        write_file(fn + ".part", "hello world!");  // 12 bytes, server has 11
        auto ft = std::make_shared<FakeTransport>();
        HookCapture hc;
        HttpFD fd(hc.hooks, Value::object({}), [ft](const Request& r) { return (*ft)(r); });
        // Range 12-10 is conflicting... force resume_len=12 via .part;
        // establish_connection requests bytes=12- ; fake throws 416.
        // Second open (no Range) returns full body; Content-Length 11
        // is within 100 of 12 -> already downloaded.
        auto ret = fd.download(fn, Value::object({{"url", Value("http://example.com/f.bin")}}));
        CHECK(ret.first);
        CHECK_EQ(read_file(fn), "hello world!");
    }
    // 5. HTTP 500 retries then success (retries=2).
    {
        std::string dir = tmpdir();
        std::string fn = dir + "/out.bin";
        auto ft = std::make_shared<FakeTransport>();
        ft->fail_500 = 2;
        HookCapture hc;
        HttpFD fd(hc.hooks, Value::object({{"retries", Value(2)}}),
                  [ft](const Request& r) { return (*ft)(r); });
        auto ret = fd.download(fn, Value::object({{"url", Value("http://example.com/f.bin")}}));
        CHECK(ret.first);
        CHECK_EQ(read_file(fn), "hello world");
        CHECK_EQ(ft->calls, 3);
    }
    // 6. HTTP 500 with retries=0: fails.
    {
        std::string dir = tmpdir();
        std::string fn = dir + "/out.bin";
        auto ft = std::make_shared<FakeTransport>();
        ft->fail_500 = 1;
        HookCapture hc;
        HttpFD fd(hc.hooks, Value::object({{"retries", Value(0)}}),
                  [ft](const Request& r) { return (*ft)(r); });
        auto ret = fd.download(fn, Value::object({{"url", Value("http://example.com/f.bin")}}));
        CHECK(!ret.first);
    }
    // 7. TransportError retries then success.
    {
        std::string dir = tmpdir();
        std::string fn = dir + "/out.bin";
        auto ft = std::make_shared<FakeTransport>();
        ft->fail_transport = 1;
        HookCapture hc;
        HttpFD fd(hc.hooks, Value::object({{"retries", Value(3)}}),
                  [ft](const Request& r) { return (*ft)(r); });
        auto ret = fd.download(fn, Value::object({{"url", Value("http://example.com/f.bin")}}));
        CHECK(ret.first);
        CHECK_EQ(read_file(fn), "hello world");
    }
    // 8. Chunked download (http_chunk_size=4).
    {
        std::string dir = tmpdir();
        std::string fn = dir + "/out.bin";
        auto ft = std::make_shared<FakeTransport>();
        HookCapture hc;
        HttpFD fd(hc.hooks, Value::object({{"http_chunk_size", Value(4)}, {"retries", Value(3)}}),
                  [ft](const Request& r) { return (*ft)(r); });
        auto ret = fd.download(fn, Value::object({{"url", Value("http://example.com/f.bin")}}));
        CHECK(ret.first);
        CHECK_EQ(read_file(fn), "hello world");
        // Chunk size is randomised in [0.95*chunk_size, chunk_size] like
        // Python, so only check the shape, not the exact ranges.
        CHECK(ft->calls >= 3);
        CHECK(!ft->ranges_seen.empty());
        CHECK(ft->ranges_seen[0].rfind("bytes=0-", 0) == 0);
        for (const auto& r : ft->ranges_seen) CHECK(r.rfind("bytes=", 0) == 0);
    }
    // 9. Test mode downloads only _TEST_FILE_SIZE bytes.
    {
        std::string dir = tmpdir();
        std::string fn = dir + "/out.bin";
        auto ft = std::make_shared<FakeTransport>();
        ft->body = std::string(20000, 'x');
        HookCapture hc;
        HttpFD fd(hc.hooks, Value::object({{"test", Value(true)}}),
                  [ft](const Request& r) { return (*ft)(r); });
        auto ret = fd.download(fn, Value::object({{"url", Value("http://example.com/f.bin")}}));
        CHECK(ret.first);
        CHECK_EQ((long long)read_file(fn).size(), 10241);
    }
    // 10. min/max filesize aborts.
    {
        std::string dir = tmpdir();
        auto ft = std::make_shared<FakeTransport>();
        HookCapture hc;
        HttpFD fd(hc.hooks, Value::object({{"min_filesize", Value(100)}}),
                  [ft](const Request& r) { return (*ft)(r); });
        auto ret = fd.download(dir + "/a.bin",
                               Value::object({{"url", Value("http://example.com/f.bin")}}));
        CHECK(!ret.first);
        HttpFD fd2(hc.hooks, Value::object({{"max_filesize", Value(5)}}),
                   [ft](const Request& r) { return (*ft)(r); });
        auto ret2 = fd2.download(dir + "/b.bin",
                                 Value::object({{"url", Value("http://example.com/f.bin")}}));
        CHECK(!ret2.first);
    }
    // 11. No opener injected: DownloadError.
    {
        HookCapture hc;
        HttpFD fd(hc.hooks, Value::object({}));
        CHECK_THROWS(fd.download("/tmp/nope.bin",
                                 Value::object({{"url", Value("http://example.com/f.bin")}})));
    }
    // 12. Range request header from info_dict is honoured.
    {
        std::string dir = tmpdir();
        std::string fn = dir + "/out.bin";
        auto ft = std::make_shared<FakeTransport>();
        HookCapture hc;
        HttpFD fd(hc.hooks, Value::object({}),
                  [ft](const Request& r) { return (*ft)(r); });
        Value info = Value::object({
            {"url", Value("http://example.com/f.bin")},
            {"http_headers", Value::object({{"Range", Value("bytes=6-10")}})},
        });
        auto ret = fd.download(fn, info);
        CHECK(ret.first);
        CHECK_EQ(read_file(fn), "world");
        CHECK_EQ(ft->ranges_seen[0], "bytes=6-10");
    }
    // 13. Missing Content-Length is tolerated (unknown total).
    {
        std::string dir = tmpdir();
        std::string fn = dir + "/out.bin";
        auto ft = std::make_shared<FakeTransport>();
        ft->omit_content_length = true;
        HookCapture hc;
        HttpFD fd(hc.hooks, Value::object({}), [ft](const Request& r) { return (*ft)(r); });
        auto ret = fd.download(fn, Value::object({{"url", Value("http://example.com/f.bin")}}));
        CHECK(ret.first);
        CHECK_EQ(read_file(fn), "hello world");
    }
    // 14. Resume + max_filesize: resume_len counted once (11 total).
    {
        std::string dir = tmpdir();
        std::string fn = dir + "/out.bin";
        write_file(fn + ".part", "hello");  // 5 of 11
        auto ft = std::make_shared<FakeTransport>();
        HookCapture hc;
        HttpFD fd(hc.hooks, Value::object({{"max_filesize", Value(11)}}),
                  [ft](const Request& r) { return (*ft)(r); });
        auto ret = fd.download(fn, Value::object({{"url", Value("http://example.com/f.bin")}}));
        CHECK(ret.first);
        CHECK_EQ(read_file(fn), "hello world");
        // One byte under the true total still aborts.
        std::string fn2 = dir + "/out2.bin";
        write_file(fn2 + ".part", "hello");
        HttpFD fd2(hc.hooks, Value::object({{"max_filesize", Value(10)}}),
                   [ft](const Request& r) { return (*ft)(r); });
        auto ret2 = fd2.download(fn2, Value::object({{"url", Value("http://example.com/f.bin")}}));
        CHECK(!ret2.first);
    }
    // 15. 416 fallback with junk / missing / overflowing Content-Length:
    // no stoll exception; the full body is downloaded instead.
    for (const char* cl : {"junk", "-5", "99999999999999999999999", "11x"}) {
        std::string dir = tmpdir();
        std::string fn = dir + "/out.bin";
        write_file(fn + ".part", "hello world!");  // 12 > 11 -> 416
        HookCapture hc;
        std::string clv = cl;
        HttpFD fd(hc.hooks, Value::object({}), [clv](const Request& r) {
            if (r.headers().get("Range")) {
                auto resp = std::make_shared<Response>(
                    std::vector<uint8_t>{}, r.url(),
                    std::vector<std::pair<std::string, std::string>>{}, 416,
                    std::string("Range Not Satisfiable"));
                throw HTTPError(resp);
            }
            return std::make_shared<Response>(
                bytes_of("hello world"), r.url(),
                std::vector<std::pair<std::string, std::string>>{{"Content-Length", clv}},
                200, std::string("OK"));
        });
        auto ret = fd.download(fn, Value::object({{"url", Value("http://example.com/f.bin")}}));
        CHECK(ret.first);
        CHECK_EQ(read_file(fn), "hello world");
    }
    // 16. Range total_bytes is inclusive-end aware (bytes=6-10 == 5).
    {
        std::string dir = tmpdir();
        std::string fn = dir + "/out.bin";
        auto ft = std::make_shared<FakeTransport>();
        HookCapture hc;
        HttpFD fd(hc.hooks, Value::object({}), [ft](const Request& r) { return (*ft)(r); });
        fd.add_progress_hook([&](Value& st) { hc.progress.push_back(st); });
        Value info = Value::object({
            {"url", Value("http://example.com/f.bin")},
            {"http_headers", Value::object({{"Range", Value("bytes=6-10")}})},
        });
        auto ret = fd.download(fn, info);
        CHECK(ret.first);
        bool saw_total = false;
        for (auto& st : hc.progress) {
            if (st.get_string("status") == "downloading") {
                CHECK_EQ((long long)st.get_number("total_bytes"), 5);
                saw_total = true;
            }
        }
        CHECK(saw_total);
    }
    // 17. Rename failure: reported as failure, .part kept, no success.
    {
        std::string dir = tmpdir();
        std::string fn = dir + "/out.bin";
        auto ft = std::make_shared<FakeTransport>();
        HookCapture hc;
        HttpFD fd(hc.hooks, Value::object({}), [ft](const Request& r) { return (*ft)(r); });
        // Create a non-empty directory at the destination mid-download
        // so the final .part -> destination rename fails.
        fd.add_progress_hook([&](Value& st) {
            if (st.get_string("status") == "downloading") {
                fs::create_directories(fn);
                write_file(fn + "/keep", "x");
            }
        });
        auto ret = fd.download(fn, Value::object({{"url", Value("http://example.com/f.bin")}}));
        CHECK(!ret.first);
        CHECK(fs::exists(fn + ".part"));
        CHECK(!hc.errors.empty());
    }
    // 18. Negative Content-Length is ignored (unknown total), not fatal.
    {
        std::string dir = tmpdir();
        std::string fn = dir + "/out.bin";
        HookCapture hc;
        HttpFD fd(hc.hooks, Value::object({}), [](const Request& r) {
            return std::make_shared<Response>(
                bytes_of("hello world"), r.url(),
                std::vector<std::pair<std::string, std::string>>{{"Content-Length", "-5"}},
                200, std::string("OK"));
        });
        auto ret = fd.download(fn, Value::object({{"url", Value("http://example.com/f.bin")}}));
        CHECK(ret.first);
        CHECK_EQ(read_file(fn), "hello world");
    }

    // 19. max_filesize is enforced on received bytes even without
    // Content-Length (chunked) or with Content-Encoding (expanded
    // body), not only from the header.
    {
        std::string dir = tmpdir();
        HookCapture hc;
        auto ft = std::make_shared<FakeTransport>();
        ft->omit_content_length = true;  // chunked shape
        HttpFD fd(hc.hooks, Value::object({{"max_filesize", Value(5)}}),
                  [ft](const Request& r) { return (*ft)(r); });
        auto ret = fd.download(dir + "/a.bin",
                               Value::object({{"url", Value("http://example.com/f.bin")}}));
        CHECK(!ret.first);
        CHECK(!fs::exists(dir + "/a.bin"));
        // Exactly at the limit still succeeds.
        HttpFD fd2(hc.hooks, Value::object({{"max_filesize", Value(11)}}),
                   [ft](const Request& r) { return (*ft)(r); });
        auto ret2 = fd2.download(dir + "/b.bin",
                                 Value::object({{"url", Value("http://example.com/f.bin")}}));
        CHECK(ret2.first);
        CHECK_EQ(read_file(dir + "/b.bin"), "hello world");
        // Content-Encoding present: declared length is not trusted.
        HttpFD fd3(hc.hooks, Value::object({{"max_filesize", Value(5)}}),
                   [](const Request& r) {
                       return std::make_shared<Response>(
                           bytes_of("hello world"), r.url(),
                           std::vector<std::pair<std::string, std::string>>{
                               {"Content-Length", "5"},
                               {"Content-Encoding", "gzip"}},
                           200, std::string("OK"));
                   });
        auto ret3 = fd3.download(dir + "/c.bin",
                                 Value::object({{"url", Value("http://example.com/f.bin")}}));
        CHECK(!ret3.first);
        CHECK(!fs::exists(dir + "/c.bin"));
    }

    // 20. 416 already-downloaded is bounded by max_filesize
    // (number and string forms): an over-limit .part is not
    // renamed into place as the final file.
    for (Value limit : {Value(100), Value("100")}) {
        std::string dir = tmpdir();
        std::string fn = dir + "/out.bin";
        write_file(fn + ".part", std::string(10000, 'x'));
        auto ft = std::make_shared<FakeTransport>();
        ft->body = std::string(10000, 'x');
        HookCapture hc;
        HttpFD fd(hc.hooks,
                  Value::object({{"max_filesize", limit}}),
                  [ft](const Request& r) { return (*ft)(r); });
        auto ret = fd.download(
            fn, Value::object({{"url", Value("http://example.com/f.bin")}}));
        CHECK(!ret.first);
        CHECK(!fs::exists(fn));
        CHECK_EQ(read_file(fn + ".part").size(), 10000u);
    }
    // 21. String min/max limits are honoured, not ignored.
    {
        std::string dir = tmpdir();
        auto ft = std::make_shared<FakeTransport>();
        HookCapture hc;
        HttpFD fd(hc.hooks,
                  Value::object({{"max_filesize", Value("5")}}),
                  [ft](const Request& r) { return (*ft)(r); });
        CHECK(!fd.download(dir + "/a.bin",
                           Value::object({{"url", Value("http://example.com/f.bin")}}))
                   .first);
        CHECK(!fs::exists(dir + "/a.bin"));
        HttpFD fd2(hc.hooks,
                   Value::object({{"min_filesize", Value("100")}}),
                   [ft](const Request& r) { return (*ft)(r); });
        CHECK(!fd2.download(dir + "/b.bin",
                            Value::object({{"url", Value("http://example.com/f.bin")}}))
                   .first);
        HttpFD fd3(hc.hooks,
                   Value::object({{"max_filesize", Value("11")}}),
                   [ft](const Request& r) { return (*ft)(r); });
        CHECK(fd3.download(dir + "/c.bin",
                           Value::object({{"url", Value("http://example.com/f.bin")}}))
                  .first);
        CHECK_EQ(read_file(dir + "/c.bin"), "hello world");
    }

    // Shared budget across formats: body is 11 bytes, limit 22,
    // so two downloads fit exactly and a third is refused.
    {
        std::string dir = tmpdir();
        auto ft = std::make_shared<FakeTransport>();
        HookCapture hc;
        auto budget = std::make_shared<SharedDownloadBudget>();
        for (int i = 0; i < 3; ++i) {
            HttpFD fd(hc.hooks,
                      Value::object({{"max_filesize", Value(22)}}),
                      [ft](const Request& r) { return (*ft)(r); });
            fd.set_download_budget(budget);
            auto ret = fd.download(
                dir + "/f" + std::to_string(i) + ".bin",
                Value::object(
                    {{"url", Value("http://example.com/f.bin")}}));
            CHECK(ret.first == (i < 2));
        }
        CHECK_EQ(budget->committed.load(), 22);
    }

    // Parallel formats sharing one budget reserve it in turn:
    // the second download waits for the first to settle
    // instead of both transferring against the full remaining
    // limit at once.  Both fit (11 + 11 == 22) and succeed.
    {
        std::string dir = tmpdir();
        std::atomic<int> in_flight{0};
        std::atomic<int> max_in_flight{0};
        auto transport = [&](const Request& req) {
            int now = ++in_flight;
            int seen = max_in_flight.load();
            while (now > seen &&
                   !max_in_flight.compare_exchange_weak(seen, now)) {
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
            --in_flight;
            return std::make_shared<Response>(
                bytes_of("hello world"), req.url(),
                std::vector<std::pair<std::string, std::string>>{
                    {"Content-length", "11"}},
                200, std::string("OK"));
        };
        auto budget = std::make_shared<SharedDownloadBudget>();
        std::atomic<int> successes{0};
        auto run = [&](int i) {
            HookCapture hc;
            HttpFD fd(hc.hooks,
                      Value::object({{"max_filesize", Value(22)}}),
                      transport);
            fd.set_download_budget(budget);
            auto ret = fd.download(
                dir + "/p" + std::to_string(i) + ".bin",
                Value::object(
                    {{"url", Value("http://example.com/f.bin")}}));
            if (ret.first) ++successes;
        };
        std::thread t0(run, 0), t1(run, 1);
        t0.join();
        t1.join();
        CHECK_EQ(successes.load(), 2);
        CHECK_EQ(max_in_flight.load(), 1);
        CHECK_EQ(budget->committed.load(), 22);
        CHECK_EQ(budget->reserved_bytes(), 0);
    }

    // A failed over-limit download stays charged: the excess
    // block was transferred even though it was not written,
    // so a retry is refused before transferring again.
    {
        std::string dir = tmpdir();
        auto ft = std::make_shared<FakeTransport>();
        ft->omit_content_length = true;  // judged on received bytes
        HookCapture hc;
        auto budget = std::make_shared<SharedDownloadBudget>();
        for (int i = 0; i < 2; ++i) {
            HttpFD fd(hc.hooks,
                      Value::object({{"max_filesize", Value(10)}}),
                      [ft](const Request& r) { return (*ft)(r); });
            fd.set_download_budget(budget);
            CHECK(!fd.download(
                       dir + "/f" + std::to_string(i) + ".bin",
                       Value::object({{"url", Value(
                                           "http://example.com/f.bin")}}))
                       .first);
        }
        CHECK_EQ(ft->calls, 1);
        CHECK(budget->committed.load() >= 10);
    }

    // Negative budget values are spent, never unlimited, and
    // refunds cannot push committed below zero (which would
    // hand the next download more than the limit).
    {
        SharedDownloadBudget budget;
        CHECK(!budget.reserve_remaining(-5));
        CHECK(!budget.charge_within(-5, 1));
        budget.charge(5);
        budget.refund(99);
        CHECK_EQ(budget.committed.load(), 0);
        auto reserved = budget.reserve_remaining(10, 1000);
        CHECK(reserved && *reserved <= 20);  // credit capped
        budget.settle_reservation(*reserved, 0);
        CHECK_EQ(budget.reserved_bytes(), 0);
    }

    // Resume retry under a shared budget: limit 1000, first
    // attempt is cut at 600 of 700 bytes, the retry resumes
    // the remaining 100.  The 600 already charged must not
    // be judged against the 400-byte remainder or charged
    // again: the retry succeeds, keeps the partial file's
    // bytes, and committed ends at exactly 700.
    {
        std::string dir = tmpdir();
        std::string fn = dir + "/out.bin";
        std::string body(700, 'x');
        int calls = 0;
        auto transport = [&](const Request& req) {
            ++calls;
            auto range = parse_http_range(
                req.headers().get("Range").value_or(""));
            long long start = std::get<0>(range).value_or(0);
            if (start == 0) {
                // Cut at 600: Content-Length promises 700.
                return std::make_shared<Response>(
                    bytes_of(body.substr(0, 600)), req.url(),
                    std::vector<std::pair<std::string, std::string>>{
                        {"Content-length", "700"}},
                    200, std::string("OK"));
            }
            return std::make_shared<Response>(
                bytes_of(body.substr((size_t)start)), req.url(),
                std::vector<std::pair<std::string, std::string>>{
                    {"Content-length",
                     std::to_string(body.size() - (size_t)start)},
                    {"Content-Range",
                     "bytes " + std::to_string(start) + "-699/700"}},
                200, std::string("OK"));
        };
        auto budget = std::make_shared<SharedDownloadBudget>();
        for (int attempt = 0; attempt < 2; ++attempt) {
            HookCapture hc;
            HttpFD fd(hc.hooks,
                      Value::object({{"max_filesize", Value(1000)},
                                     {"retries", Value(0)}}),
                      transport);
            fd.set_download_budget(budget);
            auto ret = fd.download(
                fn, Value::object(
                        {{"url", Value("http://example.com/f.bin")}}));
            CHECK(ret.first == (attempt == 1));
            if (attempt == 0) {
                CHECK_EQ(budget->committed.load(), 600);
                CHECK_EQ(read_file(fn + ".part").size(), 600u);
            }
        }
        CHECK_EQ(calls, 2);
        CHECK_EQ(budget->committed.load(), 700);
        CHECK_EQ(read_file(fn), body);
    }

    // Internal retries charge cumulative received bytes:
    // limit 10000, retries=inf, the server ignores Range and
    // re-sends 9999 bytes (of a promised 10000) on every
    // attempt.  Peak-only accounting settled 9999 however
    // many attempts ran; cumulative accounting aborts on
    // the second attempt and charges both transfers.
    {
        std::string dir = tmpdir();
        std::string fn = dir + "/out.bin";
        int calls = 0;
        auto transport = [&](const Request& req) {
            ++calls;
            return std::make_shared<Response>(
                bytes_of(std::string(9999, 'y')), req.url(),
                std::vector<std::pair<std::string, std::string>>{
                    {"Content-length", "10000"}},
                200, std::string("OK"));
        };
        auto budget = std::make_shared<SharedDownloadBudget>();
        HookCapture hc;
        HttpFD fd(hc.hooks,
                  Value::object(
                      {{"max_filesize", Value(10000)},
                       {"retries",
                        Value(std::numeric_limits<double>::infinity())},
                       {"buffersize", Value(9999)},
                       {"noresizebuffer", Value(true)}}),
                  transport);
        fd.set_download_budget(budget);
        CHECK(!fd.download(fn, Value::object({{"url", Value(
                                                  "http://example.com/f.bin")}}))
                   .first);
        CHECK_EQ(calls, 2);
        CHECK_EQ(fd.received_bytes(), 19998);
        CHECK_EQ(budget->committed.load(), 19998);
        // The partial file is kept (its bytes are charged);
        // a retry under the spent budget is refused before
        // any further transfer and still keeps it.
        CHECK_EQ(read_file(fn + ".part").size(), 9999u);
        HookCapture hc2;
        HttpFD fd2(hc2.hooks,
                   Value::object({{"max_filesize", Value(10000)},
                                  {"retries", Value(0)}}),
                   transport);
        fd2.set_download_budget(budget);
        CHECK(!fd2.download(fn, Value::object({{"url", Value(
                                                   "http://example.com/f.bin")}}))
                   .first);
        CHECK_EQ(calls, 2);
        CHECK_EQ(read_file(fn + ".part").size(), 9999u);
    }

    // Unread body, over-limit Content-Length: the 9999
    // bytes were transferred even though the abort never
    // read them, so they are charged and a retry under
    // the same budget is refused before transferring.
    {
        std::string dir = tmpdir();
        std::string fn = dir + "/out.bin";
        int calls = 0;
        auto transport = [&](const Request& req) {
            ++calls;
            return std::make_shared<Response>(
                bytes_of(std::string(9999, 'y')), req.url(),
                std::vector<std::pair<std::string, std::string>>{
                    {"Content-length", "9999"}},
                200, std::string("OK"));
        };
        auto budget = std::make_shared<SharedDownloadBudget>();
        for (int attempt = 0; attempt < 3; ++attempt) {
            HttpFD fd(YdlHooks{},
                      Value::object({{"max_filesize", Value(1000)},
                                     {"retries", Value(0)}}),
                      transport);
            fd.set_download_budget(budget);
            CHECK(!fd.real_download(
                fn, Value::object(
                        {{"url", Value("http://example.com/f.bin")}})));
        }
        CHECK_EQ(calls, 1);
        CHECK_EQ(budget->committed.load(), 9999);
    }

    // Unread body, HTTP 500: the error page counts too,
    // and internal retries stop once the allowance is
    // spent instead of re-sending it.
    {
        std::string dir = tmpdir();
        std::string fn = dir + "/out.bin";
        int calls = 0;
        auto transport = [&](const Request& req)
            -> std::shared_ptr<Response> {
            ++calls;
            auto r = std::make_shared<Response>(
                bytes_of(std::string(9999, 'e')), req.url(),
                std::vector<std::pair<std::string, std::string>>{
                    {"Content-length", "9999"}},
                500, std::string("Internal Server Error"));
            throw HTTPError(r);
        };
        auto budget = std::make_shared<SharedDownloadBudget>();
        HttpFD fd(YdlHooks{},
                  Value::object({{"max_filesize", Value(1000)},
                                 {"retries", Value(2)}}),
                  transport);
        fd.set_download_budget(budget);
        CHECK(!fd.real_download(
            fn, Value::object(
                    {{"url", Value("http://example.com/f.bin")}})));
        CHECK_EQ(calls, 1);
        CHECK_EQ(budget->committed.load(), 9999);
    }

    // continuedl off, early 404: the credited 600-byte
    // .part left in place must not be charged again
    // (committed 1200 made completion impossible); the
    // resume then finishes at exactly 700.
    {
        std::string dir = tmpdir();
        std::string fn = dir + "/out.bin";
        std::string body(700, 'x');
        write_file(fn + ".part", body.substr(0, 600));
        auto budget = std::make_shared<SharedDownloadBudget>();
        budget->charge(600);
        budget->note_charged_resume(fn + ".part", 600);
        int calls = 0;
        auto transport = [&](const Request& req) {
            ++calls;
            if (calls == 1) {
                auto r = std::make_shared<Response>(
                    std::vector<uint8_t>{}, req.url(),
                    std::vector<std::pair<std::string, std::string>>{},
                    404, std::string("Not Found"));
                throw HTTPError(r);
            }
            auto range = parse_http_range(
                req.headers().get("Range").value_or(""));
            long long start = std::get<0>(range).value_or(0);
            return std::make_shared<Response>(
                bytes_of(body.substr((size_t)start)), req.url(),
                std::vector<std::pair<std::string, std::string>>{
                    {"Content-length",
                     std::to_string(body.size() - (size_t)start)},
                    {"Content-Range",
                     "bytes " + std::to_string(start) + "-699/700"}},
                200, std::string("OK"));
        };
        bool threw = false;
        try {
            HttpFD fd(YdlHooks{},
                      Value::object({{"max_filesize", Value(1000)},
                                     {"continuedl", Value(false)},
                                     {"retries", Value(0)}}),
                      transport);
            fd.set_download_budget(budget);
            fd.real_download(
                fn, Value::object(
                        {{"url", Value("http://example.com/f.bin")}}));
        } catch (const HTTPError&) {
            threw = true;
        }
        CHECK(threw);
        CHECK_EQ(budget->committed.load(), 600);
        CHECK_EQ(read_file(fn + ".part").size(), 600u);
        HttpFD fd(YdlHooks{},
                  Value::object({{"max_filesize", Value(1000)},
                                 {"retries", Value(0)}}),
                  transport);
        fd.set_download_budget(budget);
        CHECK(fd.real_download(
            fn, Value::object(
                    {{"url", Value("http://example.com/f.bin")}})));
        CHECK_EQ(budget->committed.load(), 700);
        CHECK_EQ(read_file(fn), body);
    }

    return test_finish("downloader_http");
}
