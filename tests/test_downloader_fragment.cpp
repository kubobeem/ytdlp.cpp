// Tests for FragmentFD (downloader/fragment.py) with a fake transport.
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cmath>
#include <limits>
#include <thread>
#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

#include "aes.hpp"
#include "downloader_fragment.hpp"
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
                 ("ytdlp_frag_test_" + std::to_string((long long)::getpid()) + "_" +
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

struct FakeTransport {
    std::map<std::string, std::string> bodies;
    std::map<std::string, int> fail_404;  // url -> times to 404
    std::atomic<int> calls{0};
    std::atomic<int> key_calls{0};
    std::vector<std::string> ranges_seen;
    std::mutex mu;

    std::shared_ptr<Response> operator()(const Request& req) {
        ++calls;
        std::string url = req.url();
        if (url.find("/key") != std::string::npos) ++key_calls;
        {
            std::lock_guard<std::mutex> lock(mu);
            auto range = req.headers().get("Range");
            if (range) ranges_seen.push_back(*range);
        }
        auto it404 = fail_404.find(url);
        if (it404 != fail_404.end() && it404->second > 0) {
            --it404->second;
            auto r = std::make_shared<Response>(
                std::vector<uint8_t>{}, url,
                std::vector<std::pair<std::string, std::string>>{}, 404, std::string("Not Found"));
            throw HTTPError(r);
        }
        auto it = bodies.find(url);
        if (it == bodies.end()) {
            auto r = std::make_shared<Response>(
                std::vector<uint8_t>{}, url,
                std::vector<std::pair<std::string, std::string>>{}, 404, std::string("Not Found"));
            throw HTTPError(r);
        }
        // Honour Range for byte-range fragments.
        std::string body = it->second;
        auto range = parse_http_range(req.headers().get("Range").value_or(""));
        long long start = std::get<0>(range).value_or(0);
        long long end = std::get<1>(range).value_or((long long)body.size() - 1);
        if (end >= (long long)body.size()) end = (long long)body.size() - 1;
        std::string slice = body.substr((size_t)start, (size_t)(end - start + 1));
        std::vector<std::pair<std::string, std::string>> hdrs;
        hdrs.push_back({"Content-length", std::to_string(slice.size())});
        if (std::get<0>(range))
            hdrs.push_back({"Content-Range", "bytes " + std::to_string(start) + "-" +
                                                 std::to_string(end) + "/" +
                                                 std::to_string(body.size())});
        return std::make_shared<Response>(bytes_of(slice), url, hdrs, 200, std::string("OK"));
    }
};

static Fragment frag(long long idx, const std::string& url, Value decrypt_info = Value()) {
    Fragment f;
    f.frag_index = idx;
    f.url = url;
    f.decrypt_info = std::move(decrypt_info);
    f.media_sequence = idx - 1;
    return f;
}

static std::shared_ptr<FakeTransport> transport_with_frags(int n, const std::string& prefix = "frag") {
    auto ft = std::make_shared<FakeTransport>();
    for (int i = 1; i <= n; ++i) {
        ft->bodies["http://example.com/" + prefix + std::to_string(i)] =
            "F" + std::to_string(i) + "-data;";
    }
    return ft;
}

int main() {
    // 1. Sequential download of 3 fragments, .ytdl file cleaned up.
    {
        std::string dir = tmpdir();
        std::string fn = dir + "/out.bin";
        auto ft = transport_with_frags(3);
        FragmentFD fd(YdlHooks{}, Value::object({}),
                      [ft](const Request& r) { return (*ft)(r); });
        FragCtx ctx;
        ctx.filename = fn;
        ctx.total_frags = 3;
        fd.prepare_and_start_frag_download(ctx, Value::object({}));
        std::vector<Fragment> frags = {frag(1, "http://example.com/frag1"),
                                       frag(2, "http://example.com/frag2"),
                                       frag(3, "http://example.com/frag3")};
        bool ok = fd.download_and_append_fragments(ctx, frags, Value::object({}));
        CHECK(ok);
        CHECK_EQ(read_file(fn), "F1-data;F2-data;F3-data;");
        CHECK(!fs::exists(fn + ".ytdl"));
        CHECK_EQ(ctx.fragment_index, 3);
    }
    // 2. Resume via .ytdl file: fragment 1 skipped, 2+3 appended.
    {
        std::string dir = tmpdir();
        std::string fn = dir + "/out.bin";
        write_file(fn + ".part", "F1-data;");
        write_file(fn + ".ytdl",
                   "{\"downloader\": {\"current_fragment\": {\"index\": 1}}}");
        auto ft = transport_with_frags(3);
        FragmentFD fd(YdlHooks{}, Value::object({}),
                      [ft](const Request& r) { return (*ft)(r); });
        FragCtx ctx;
        ctx.filename = fn;
        ctx.total_frags = 3;
        fd.prepare_and_start_frag_download(ctx, Value::object({}));
        CHECK_EQ(ctx.fragment_index, 1);
        std::vector<Fragment> frags = {frag(2, "http://example.com/frag2"),
                                       frag(3, "http://example.com/frag3")};
        bool ok = fd.download_and_append_fragments(ctx, frags, Value::object({}));
        CHECK(ok);
        CHECK_EQ(read_file(fn), "F1-data;F2-data;F3-data;");
        CHECK_EQ(ft->calls.load(), 2);
    }
    // 3. Corrupt .ytdl file: restart from the beginning.
    {
        std::string dir = tmpdir();
        std::string fn = dir + "/out.bin";
        write_file(fn + ".part", "STALE;");
        write_file(fn + ".ytdl", "this is not json");
        std::vector<std::string> warns;
        YdlHooks hooks;
        hooks.report_warning = [&](const std::string& s) { warns.push_back(s); };
        auto ft = transport_with_frags(2);
        FragmentFD fd(hooks, Value::object({}), [ft](const Request& r) { return (*ft)(r); });
        FragCtx ctx;
        ctx.filename = fn;
        ctx.total_frags = 2;
        fd.prepare_and_start_frag_download(ctx, Value::object({}));
        CHECK_EQ(ctx.fragment_index, 0);
        CHECK(!warns.empty());
        std::vector<Fragment> frags = {frag(1, "http://example.com/frag1"),
                                       frag(2, "http://example.com/frag2")};
        bool ok = fd.download_and_append_fragments(ctx, frags, Value::object({}));
        CHECK(ok);
        // Restarting truncates the stale .part file instead
        // of appending after its uncharged bytes.
        CHECK_EQ(read_file(fn), "F1-data;F2-data;");
    }
    // 4. Unavailable fragment skipped (default skip_unavailable_fragments).
    {
        std::string dir = tmpdir();
        std::string fn = dir + "/out.bin";
        auto ft = transport_with_frags(3);
        ft->fail_404["http://example.com/frag2"] = 100;  // always 404
        std::vector<std::string> screens;
        YdlHooks hooks;
        hooks.to_screen = [&](const std::string& s) { screens.push_back(s); };
        FragmentFD fd(hooks, Value::object({}),
                      [ft](const Request& r) { return (*ft)(r); });
        FragCtx ctx;
        ctx.filename = fn;
        ctx.total_frags = 3;
        fd.prepare_and_start_frag_download(ctx, Value::object({}));
        std::vector<Fragment> frags = {frag(1, "http://example.com/frag1"),
                                       frag(2, "http://example.com/frag2"),
                                       frag(3, "http://example.com/frag3")};
        bool ok = fd.download_and_append_fragments(ctx, frags, Value::object({}));
        CHECK(ok);
        CHECK_EQ(read_file(fn), "F1-data;F3-data;");
        bool saw_skip = false;
        for (const auto& s : screens) if (s.find("Skipping fragment 2") != std::string::npos) saw_skip = true;
        CHECK(saw_skip);
    }
    // 5. skip_unavailable_fragments=false: unavailable fragment fails.
    {
        std::string dir = tmpdir();
        std::string fn = dir + "/out.bin";
        auto ft = transport_with_frags(3);
        ft->fail_404["http://example.com/frag2"] = 100;
        FragmentFD fd(YdlHooks{}, Value::object({{"skip_unavailable_fragments", Value(false)}}),
                      [ft](const Request& r) { return (*ft)(r); });
        FragCtx ctx;
        ctx.filename = fn;
        ctx.total_frags = 3;
        fd.prepare_and_start_frag_download(ctx, Value::object({}));
        std::vector<Fragment> frags = {frag(1, "http://example.com/frag1"),
                                       frag(2, "http://example.com/frag2"),
                                       frag(3, "http://example.com/frag3")};
        bool ok = fd.download_and_append_fragments(ctx, frags, Value::object({}));
        CHECK(!ok);
    }
    // 6. AES-128 decryption, key fetched once for two fragments.
    {
        std::string dir = tmpdir();
        std::string fn = dir + "/out.bin";
        std::vector<uint8_t> key = bytes_of("0123456789abcdef");
        std::vector<uint8_t> iv = bytes_of("fedcba9876543210");
        std::string plain = "Hello, AES World! Hello, AES World! ";
        std::vector<uint8_t> padded = bytes_of(plain);
        size_t pad = 16 - (padded.size() % 16);
        for (size_t i = 0; i < pad; ++i) padded.push_back((uint8_t)pad);
        auto ft = std::make_shared<FakeTransport>();
        ft->bodies["http://example.com/key"] = std::string(key.begin(), key.end());
        auto enc = aes_cbc_encrypt_bytes(padded, key, iv);
        ft->bodies["http://example.com/frag1"] = std::string(enc.begin(), enc.end());
        ft->bodies["http://example.com/frag2"] = std::string(enc.begin(), enc.end());
        Value decrypt_info = Value::object({
            {"METHOD", Value("AES-128")},
            {"URI", Value("http://example.com/key")},
            {"IV", Value(std::string(iv.begin(), iv.end()))},
        });
        FragmentFD fd(YdlHooks{}, Value::object({}),
                      [ft](const Request& r) { return (*ft)(r); });
        FragCtx ctx;
        ctx.filename = fn;
        ctx.total_frags = 2;
        fd.prepare_and_start_frag_download(ctx, Value::object({}));
        std::vector<Fragment> frags = {frag(1, "http://example.com/frag1", decrypt_info),
                                       frag(2, "http://example.com/frag2", decrypt_info)};
        bool ok = fd.download_and_append_fragments(ctx, frags, Value::object({}));
        CHECK(ok);
        CHECK_EQ(read_file(fn), plain + plain);
        CHECK_EQ(ft->key_calls.load(), 1);
    }
    // 7. Concurrent fragment downloads keep order.
    {
        std::string dir = tmpdir();
        std::string fn = dir + "/out.bin";
        auto ft = transport_with_frags(4);
        FragmentFD fd(YdlHooks{},
                      Value::object({{"concurrent_fragment_downloads", Value(2)}}),
                      [ft](const Request& r) { return (*ft)(r); });
        FragCtx ctx;
        ctx.filename = fn;
        ctx.total_frags = 4;
        fd.prepare_and_start_frag_download(ctx, Value::object({}));
        std::vector<Fragment> frags;
        for (int i = 1; i <= 4; ++i) frags.push_back(frag(i, "http://example.com/frag" + std::to_string(i)));
        bool ok = fd.download_and_append_fragments(ctx, frags, Value::object({}));
        CHECK(ok);
        CHECK_EQ(read_file(fn), "F1-data;F2-data;F3-data;F4-data;");
    }
    // 7b. Concurrent workers really transfer in parallel: the
    // opener blocks until two calls are in flight at once (with
    // a timeout so a serialized regression fails instead of
    // hanging).  Holding io_mutex across the transfer used to
    // cap this at 1 regardless of concurrent_fragment_downloads.
    {
        std::string dir = tmpdir();
        std::string fn = dir + "/out.bin";
        auto ft = transport_with_frags(4);
        std::mutex mu;
        std::condition_variable cv;
        int inflight = 0;
        int max_inflight = 0;
        FragmentFD fd(YdlHooks{},
                      Value::object({{"concurrent_fragment_downloads", Value(2)}}),
                      [&](const Request& r) {
                          {
                              std::unique_lock<std::mutex> lock(mu);
                              max_inflight = std::max(max_inflight, ++inflight);
                              cv.notify_all();
                              cv.wait_for(lock, std::chrono::seconds(5),
                                          [&] { return inflight >= 2; });
                          }
                          auto resp = (*ft)(r);
                          {
                              std::lock_guard<std::mutex> lock(mu);
                              --inflight;
                          }
                          cv.notify_all();
                          return resp;
                      });
        FragCtx ctx;
        ctx.filename = fn;
        ctx.total_frags = 4;
        fd.prepare_and_start_frag_download(ctx, Value::object({}));
        std::vector<Fragment> frags;
        for (int i = 1; i <= 4; ++i) frags.push_back(frag(i, "http://example.com/frag" + std::to_string(i)));
        bool ok = fd.download_and_append_fragments(ctx, frags, Value::object({}));
        CHECK(ok);
        CHECK_EQ(read_file(fn), "F1-data;F2-data;F3-data;F4-data;");
        CHECK(max_inflight >= 2);
    }
    // 8. Multiple ctxs in parallel.
    {
        std::string dir = tmpdir();
        auto ft = transport_with_frags(2);
        ft->bodies["http://example.com/other1"] = "O1;";
        ft->bodies["http://example.com/other2"] = "O2;";
        FragmentFD fd(YdlHooks{}, Value::object({}),
                      [ft](const Request& r) { return (*ft)(r); });
        FragCtx ctx1, ctx2;
        ctx1.filename = dir + "/a.bin";
        ctx1.total_frags = 2;
        ctx2.filename = dir + "/b.bin";
        ctx2.total_frags = 2;
        fd.prepare_and_start_frag_download(ctx1, Value::object({}));
        fd.prepare_and_start_frag_download(ctx2, Value::object({}));
        std::vector<Fragment> f1 = {frag(1, "http://example.com/frag1"),
                                    frag(2, "http://example.com/frag2")};
        std::vector<Fragment> f2 = {frag(1, "http://example.com/other1"),
                                    frag(2, "http://example.com/other2")};
        bool ok = fd.download_and_append_fragments_multiple(
            {{&ctx1, f1, Value::object({})}, {&ctx2, f2, Value::object({})}});
        CHECK(ok);
        CHECK_EQ(read_file(dir + "/a.bin"), "F1-data;F2-data;");
        CHECK_EQ(read_file(dir + "/b.bin"), "O1;O2;");
    }
    // 9. pack_func transforms fragments; finish_func appends a tail.
    {
        std::string dir = tmpdir();
        std::string fn = dir + "/out.bin";
        auto ft = transport_with_frags(2);
        FragmentFD fd(YdlHooks{}, Value::object({}),
                      [ft](const Request& r) { return (*ft)(r); });
        FragCtx ctx;
        ctx.filename = fn;
        ctx.total_frags = 2;
        fd.prepare_and_start_frag_download(ctx, Value::object({}));
        std::vector<Fragment> frags = {frag(1, "http://example.com/frag1"),
                                       frag(2, "http://example.com/frag2")};
        FragDownloadOptions opts;
        opts.pack_func = [](const std::vector<uint8_t>& c, long long) {
            return std::vector<uint8_t>(c.rbegin(), c.rend());
        };
        opts.finish_func = [] { return bytes_of("TAIL"); };
        bool ok = fd.download_and_append_fragments(ctx, frags, Value::object({}), opts);
        CHECK(ok);
        CHECK_EQ(read_file(fn), ";atad-1F;atad-2FTAIL");
    }
    // 10. Byte-range fragment sends a Range header.
    {
        std::string dir = tmpdir();
        std::string fn = dir + "/out.bin";
        auto ft = std::make_shared<FakeTransport>();
        ft->bodies["http://example.com/big"] = "0123456789ABCDEF";
        FragmentFD fd(YdlHooks{}, Value::object({}),
                      [ft](const Request& r) { return (*ft)(r); });
        FragCtx ctx;
        ctx.filename = fn;
        ctx.total_frags = 1;
        fd.prepare_and_start_frag_download(ctx, Value::object({}));
        Fragment f = frag(1, "http://example.com/big");
        f.byte_range = std::make_pair(4LL, 8LL);
        bool ok = fd.download_and_append_fragments(ctx, {f}, Value::object({}));
        CHECK(ok);
        CHECK_EQ(read_file(fn), "4567");
        CHECK_EQ(ft->ranges_seen.size(), 1u);
        CHECK_EQ(ft->ranges_seen[0], "bytes=4-7");
    }
    // 11. ytdl file round-trip.
    {
        std::string dir = tmpdir();
        FragmentFD fd(YdlHooks{}, Value::object({}), nullptr);
        FragCtx ctx;
        ctx.filename = dir + "/out.bin";
        ctx.tmpfilename = dir + "/out.bin.part";
        ctx.fragment_index = 5;
        ctx.fragment_count = 9;
        fd.write_ytdl_file(ctx);
        FragCtx ctx2;
        ctx2.filename = dir + "/out.bin";
        ctx2.tmpfilename = dir + "/out.bin.part";
        fd.read_ytdl_file(ctx2);
        CHECK_EQ(ctx2.fragment_index, 5);
        CHECK(!ctx2.ytdl_corrupt);
    }
    // 12. report_retry_fragment / report_skip_fragment smoke test.
    {
        std::vector<std::string> warns;
        YdlHooks hooks;
        hooks.deprecation_warning = [&](const std::string& s) { warns.push_back(s); };
        FragmentFD fd(hooks, Value::object({}), nullptr);
        fd.report_retry_fragment("boom", 3, 1, 2);
        CHECK(!warns.empty());
        fd.report_skip_fragment(7, "gone");
    }
    // 13. Open-ended byte_range (end < 0 sentinel): bytes=start-
    {
        std::string dir = tmpdir();
        std::string fn = dir + "/out.bin";
        auto ft = std::make_shared<FakeTransport>();
        ft->bodies["http://example.com/big"] = "0123456789ABCDEF";
        FragmentFD fd(YdlHooks{}, Value::object({}),
                      [ft](const Request& r) { return (*ft)(r); });
        FragCtx ctx;
        ctx.filename = fn;
        ctx.total_frags = 1;
        fd.prepare_and_start_frag_download(ctx, Value::object({}));
        Fragment f = frag(1, "http://example.com/big");
        f.byte_range = std::make_pair(4LL, -1LL);
        bool ok = fd.download_and_append_fragments(ctx, {f}, Value::object({}));
        CHECK(ok);
        CHECK_EQ(read_file(fn), "456789ABCDEF");
        CHECK_EQ(ft->ranges_seen.size(), 1u);
        CHECK_EQ(ft->ranges_seen[0], "bytes=4-");
    }
    // 14. Invalid byte_ranges never emit "bytes=4--1" / negative
    // starts; the fragment is treated as unavailable.
    for (auto range : {std::make_pair(4LL, 4LL), std::make_pair(0LL, 0LL),
                       std::make_pair(-1LL, 5LL), std::make_pair(8LL, 4LL)}) {
        std::string dir = tmpdir();
        std::string fn = dir + "/out.bin";
        auto ft = std::make_shared<FakeTransport>();
        ft->bodies["http://example.com/big"] = "0123456789ABCDEF";
        FragmentFD fd(YdlHooks{}, Value::object({}),
                      [ft](const Request& r) { return (*ft)(r); });
        FragCtx ctx;
        ctx.filename = fn;
        ctx.total_frags = 1;
        fd.prepare_and_start_frag_download(ctx, Value::object({}));
        Fragment f = frag(1, "http://example.com/big");
        f.byte_range = range;
        bool ok = fd.download_and_append_fragments(ctx, {f}, Value::object({}));
        CHECK(!ok);
        CHECK(ft->ranges_seen.empty());
        CHECK_EQ(ft->calls.load(), 0);
    }
    // 15. Decrypter key/URI/IV size caps.
    {
        auto ft = std::make_shared<FakeTransport>();
        ft->bodies["http://example.com/key"] = std::string(100, 'k');  // too large
        FragmentFD fd(YdlHooks{}, Value::object({}),
                      [ft](const Request& r) { return (*ft)(r); });
        auto dec = fd.decrypter(Value::object({}));
        std::optional<std::vector<uint8_t>> content = bytes_of("0123456789abcdef");
        std::string iv16 = "fedcba9876543210";
        {
            Fragment f = frag(1, "http://example.com/frag1",
                              Value::object({{"METHOD", Value("AES-128")},
                                             {"URI", Value("http://example.com/key")},
                                             {"IV", Value(iv16)}}));
            CHECK_THROWS(dec(f, content));
        }
        {
            // Over-long key URI is rejected before any fetch.
            int before = ft->key_calls.load();
            std::string long_uri = "http://example.com/key" + std::string(20000, 'a');
            Fragment f = frag(1, "http://example.com/frag1",
                              Value::object({{"METHOD", Value("AES-128")},
                                             {"URI", Value(long_uri)},
                                             {"IV", Value(iv16)}}));
            CHECK_THROWS(dec(f, content));
            CHECK_EQ(ft->key_calls.load(), before);
        }
        {
            Fragment f = frag(1, "http://example.com/frag1",
                              Value::object({{"METHOD", Value("AES-128")},
                                             {"IV", Value(iv16)}}));
            CHECK_THROWS(dec(f, content));  // no URI, no KEY
        }
        {
            Fragment f = frag(1, "http://example.com/frag1",
                              Value::object({{"METHOD", Value("AES-128")},
                                             {"KEY", Value("0123456789abcdef")},
                                             {"IV", Value("short")}}));
            CHECK_THROWS(dec(f, content));  // bad IV size
        }
        {
            Fragment f = frag(1, "http://example.com/frag1",
                              Value::object({{"METHOD", Value("AES-128")},
                                             {"KEY", Value("short")},
                                             {"IV", Value(iv16)}}));
            CHECK_THROWS(dec(f, content));  // bad KEY size
        }
    }
    // 16. Temp fragment files do not leak on exception (sequential
    // and concurrent), unless keep_fragments.
    auto count_frag_files = [](const std::string& dir) {
        int n = 0;
        for (const auto& e : fs::directory_iterator(dir)) {
            if (e.path().filename().string().find("-Frag") != std::string::npos) ++n;
        }
        return n;
    };
    for (int concurrent : {1, 4}) {
        std::string dir = tmpdir();
        std::string fn = dir + "/out.bin";
        auto ft = transport_with_frags(4);
        FragmentFD fd(YdlHooks{},
                      Value::object({{"concurrent_fragment_downloads", Value(concurrent)}}),
                      [ft](const Request& r) { return (*ft)(r); });
        FragCtx ctx;
        ctx.filename = fn;
        ctx.total_frags = 4;
        fd.prepare_and_start_frag_download(ctx, Value::object({}));
        std::vector<Fragment> frags;
        for (int i = 1; i <= 4; ++i)
            frags.push_back(frag(i, "http://example.com/frag" + std::to_string(i)));
        FragDownloadOptions opts;
        opts.pack_func = [](const std::vector<uint8_t>& c, long long idx) {
            if (idx == 2) throw std::runtime_error("pack boom");
            return c;
        };
        CHECK_THROWS(fd.download_and_append_fragments(ctx, frags, Value::object({}), opts));
        CHECK_EQ(count_frag_files(dir), 0);
    }
    {
        std::string dir = tmpdir();
        std::string fn = dir + "/out.bin";
        auto ft = transport_with_frags(2);
        FragmentFD fd(YdlHooks{}, Value::object({{"keep_fragments", Value(true)}}),
                      [ft](const Request& r) { return (*ft)(r); });
        FragCtx ctx;
        ctx.filename = fn;
        ctx.total_frags = 2;
        fd.prepare_and_start_frag_download(ctx, Value::object({}));
        std::vector<Fragment> frags = {frag(1, "http://example.com/frag1"),
                                       frag(2, "http://example.com/frag2")};
        FragDownloadOptions opts;
        opts.pack_func = [](const std::vector<uint8_t>& c, long long idx) {
            if (idx == 2) throw std::runtime_error("pack boom");
            return c;
        };
        CHECK_THROWS(fd.download_and_append_fragments(ctx, frags, Value::object({}), opts));
        CHECK(count_frag_files(dir) >= 1);  // kept on request
    }
    // 17. Huge concurrent param is capped; max_progress=0 is not a
    // division by zero.
    {
        std::string dir = tmpdir();
        std::string fn = dir + "/out.bin";
        auto ft = transport_with_frags(3);
        FragmentFD fd(YdlHooks{},
                      Value::object({{"concurrent_fragment_downloads", Value(1e9)}}),
                      [ft](const Request& r) { return (*ft)(r); });
        FragCtx ctx;
        ctx.filename = fn;
        ctx.total_frags = 3;
        ctx.max_progress = 0;
        fd.prepare_and_start_frag_download(ctx, Value::object({}));
        std::vector<Fragment> frags = {frag(1, "http://example.com/frag1"),
                                       frag(2, "http://example.com/frag2"),
                                       frag(3, "http://example.com/frag3")};
        bool ok = fd.download_and_append_fragments(ctx, frags, Value::object({}));
        CHECK(ok);
        CHECK_EQ(read_file(fn), "F1-data;F2-data;F3-data;");
    }
    // 18. Duplicate frag_index under concurrency falls back to
    // sequential instead of racing on one temp filename.
    {
        std::string dir = tmpdir();
        std::string fn = dir + "/out.bin";
        auto ft = transport_with_frags(2);
        FragmentFD fd(YdlHooks{},
                      Value::object({{"concurrent_fragment_downloads", Value(2)}}),
                      [ft](const Request& r) { return (*ft)(r); });
        FragCtx ctx;
        ctx.filename = fn;
        ctx.total_frags = 2;
        fd.prepare_and_start_frag_download(ctx, Value::object({}));
        std::vector<Fragment> frags = {frag(1, "http://example.com/frag1"),
                                       frag(1, "http://example.com/frag2")};
        bool ok = fd.download_and_append_fragments(ctx, frags, Value::object({}));
        CHECK(ok);
        CHECK_EQ(read_file(fn), "F1-data;F2-data;");
    }
    // 19. Multiple-download argument validation.
    {
        FragmentFD fd(YdlHooks{}, Value::object({}), nullptr);
        FragCtx ctx;
        std::vector<Fragment> frags = {frag(1, "http://example.com/frag1")};
        CHECK(!fd.download_and_append_fragments_multiple({}));
        CHECK_THROWS(fd.download_and_append_fragments_multiple(
            {{&ctx, frags, Value::object({})}, {&ctx, frags, Value::object({})}}));
        CHECK_THROWS(fd.download_and_append_fragments_multiple(
            {{nullptr, frags, Value::object({})}, {&ctx, frags, Value::object({})}}));
    }

    // 20. max_filesize applies to the assembled file: fragments
    // each under the limit (8 bytes) must not add up past it.
    {
        std::string dir = tmpdir();
        std::string fn = dir + "/out.bin";
        auto ft = transport_with_frags(3);  // 8 bytes each, 24 total
        FragmentFD fd(YdlHooks{},
                      Value::object({{"max_filesize", Value(20)}}),
                      [ft](const Request& r) { return (*ft)(r); });
        FragCtx ctx;
        ctx.filename = fn;
        ctx.total_frags = 3;
        fd.prepare_and_start_frag_download(ctx, Value::object({}));
        std::vector<Fragment> frags = {frag(1, "http://example.com/frag1"),
                                       frag(2, "http://example.com/frag2"),
                                       frag(3, "http://example.com/frag3")};
        CHECK_THROWS(fd.download_and_append_fragments(ctx, frags,
                                                      Value::object({})));
        CHECK(!fs::exists(fn));
        // A limit covering the total succeeds.
        std::string fn2 = dir + "/out2.bin";
        FragmentFD fd2(YdlHooks{},
                       Value::object({{"max_filesize", Value(24)}}),
                       [ft](const Request& r) { return (*ft)(r); });
        FragCtx ctx2;
        ctx2.filename = fn2;
        ctx2.total_frags = 3;
        fd2.prepare_and_start_frag_download(ctx2, Value::object({}));
        CHECK(fd2.download_and_append_fragments(ctx2, frags,
                                                Value::object({})));
        CHECK_EQ(read_file(fn2), "F1-data;F2-data;F3-data;");
    }

    // 21. Empty manifest URL must not bypass sensitive-header
    // stripping; same-origin keeps them, cross-origin strips
    // api-key/auth-token/unknown headers but keeps UA/Referer.
    {
        FragmentFD fd(YdlHooks{}, Value::object({}), nullptr);
        auto headers_of = [](const Request& r) {
            std::string out;
            for (const auto& kv : r.headers().items())
                out += kv.first + "=" + kv.second + ";";
            return out;
        };
        Value info = Value::object({});
        info.set("http_headers",
                 Value::object({{"Authorization", Value("Bearer t")},
                                {"X-Api-Key", Value("k")},
                                {"X-Radiko-AuthToken", Value("tok")},
                                {"X-Custom-Thing", Value("c")},
                                {"User-Agent", Value("ua")},
                                {"Referer", Value("https://example.com/")}}));
        // No manifest URL at all: strip.
        std::string h = headers_of(fd.prepare_url(info, "https://cdn.other/x"));
        CHECK(h.find("Bearer t") == std::string::npos);
        CHECK(h.find("X-Api-Key") == std::string::npos);
        CHECK(h.find("X-Radiko-AuthToken") == std::string::npos);
        CHECK(h.find("X-Custom-Thing") == std::string::npos);
        CHECK(h.find("User-Agent=ua") != std::string::npos);
        CHECK(h.find("Referer=https://example.com/") != std::string::npos);
        // Same origin: keep.
        info.set("url", Value("https://example.com/manifest.m3u8"));
        h = headers_of(fd.prepare_url(info, "https://example.com/seg1"));
        CHECK(h.find("Bearer t") != std::string::npos);
        CHECK(h.find("X-Api-Key=k") != std::string::npos);
        // Cross origin: strip.
        h = headers_of(fd.prepare_url(info, "https://cdn.other/seg1"));
        CHECK(h.find("Bearer t") == std::string::npos);
        CHECK(h.find("X-Radiko-AuthToken") == std::string::npos);
        CHECK(h.find("User-Agent=ua") != std::string::npos);
        // Scheme downgrade is cross-origin too.
        h = headers_of(fd.prepare_url(info, "http://example.com/seg1"));
        CHECK(h.find("Bearer t") == std::string::npos);
    }
    // 22. max_filesize budget is shared: concurrent workers and
    // sequential fragments allocate from the remaining budget,
    // an over-budget fragment is fatal (not skippable), and a
    // string limit is honoured.
    for (int concurrent : {1, 3}) {
        std::string dir = tmpdir();
        std::string fn = dir + "/out.bin";
        auto ft = transport_with_frags(3);  // 8 bytes each
        FragmentFD fd(YdlHooks{},
                      Value::object(
                          {{"max_filesize", Value(20)},
                           {"concurrent_fragment_downloads", Value(concurrent)},
                           {"skip_unavailable_fragments", Value(true)}}),
                      [ft](const Request& r) { return (*ft)(r); });
        FragCtx ctx;
        ctx.filename = fn;
        ctx.total_frags = 3;
        fd.prepare_and_start_frag_download(ctx, Value::object({}));
        std::vector<Fragment> frags = {frag(1, "http://example.com/frag1"),
                                       frag(2, "http://example.com/frag2"),
                                       frag(3, "http://example.com/frag3")};
        CHECK_THROWS(fd.download_and_append_fragments(ctx, frags,
                                                      Value::object({})));
        CHECK(!fs::exists(fn));
    }
    {
        std::string dir = tmpdir();
        std::string fn = dir + "/out.bin";
        auto ft = transport_with_frags(3);
        FragmentFD fd(YdlHooks{},
                      Value::object({{"max_filesize", Value("20")}}),
                      [ft](const Request& r) { return (*ft)(r); });
        FragCtx ctx;
        ctx.filename = fn;
        ctx.total_frags = 3;
        fd.prepare_and_start_frag_download(ctx, Value::object({}));
        std::vector<Fragment> frags = {frag(1, "http://example.com/frag1"),
                                       frag(2, "http://example.com/frag2"),
                                       frag(3, "http://example.com/frag3")};
        CHECK_THROWS(fd.download_and_append_fragments(ctx, frags,
                                                      Value::object({})));
        CHECK(!fs::exists(fn));
        // Exactly-at-limit still succeeds.
        std::string fn2 = dir + "/out2.bin";
        FragmentFD fd2(YdlHooks{},
                       Value::object({{"max_filesize", Value("24")}}),
                       [ft](const Request& r) { return (*ft)(r); });
        FragCtx ctx2;
        ctx2.filename = fn2;
        ctx2.total_frags = 3;
        fd2.prepare_and_start_frag_download(ctx2, Value::object({}));
        CHECK(fd2.download_and_append_fragments(ctx2, frags, Value::object({})));
        CHECK_EQ(read_file(fn2), "F1-data;F2-data;F3-data;");
    }
    // 23. FIFO/hard link at the .part name is refused at prepare;
    // dangerous fragment entries are removed, victim untouched.
    {
        std::string dir = tmpdir();
        std::string fn = dir + "/out.bin";
        CHECK(::mkfifo((fn + ".part").c_str(), 0600) == 0);
        auto ft = transport_with_frags(1);
        FragmentFD fd(YdlHooks{}, Value::object({}),
                      [ft](const Request& r) { return (*ft)(r); });
        FragCtx ctx;
        ctx.filename = fn;
        ctx.total_frags = 1;
        CHECK_THROWS(fd.prepare_and_start_frag_download(ctx, Value::object({})));
        CHECK_EQ(ft->calls.load(), 0);
    }
    {
        std::string dir = tmpdir();
        std::string fn = dir + "/out.bin";
        std::string victim = dir + "/victim.txt";
        write_file(victim, "keep-me");
        std::error_code ec;
        fs::create_hard_link(victim, fn + ".part", ec);
        CHECK(!ec);
        auto ft = transport_with_frags(1);
        FragmentFD fd(YdlHooks{}, Value::object({}),
                      [ft](const Request& r) { return (*ft)(r); });
        FragCtx ctx;
        ctx.filename = fn;
        ctx.total_frags = 1;
        CHECK_THROWS(fd.prepare_and_start_frag_download(ctx, Value::object({})));
        CHECK_EQ(read_file(victim), "keep-me");
    }
    {
        std::string dir = tmpdir();
        std::string fn = dir + "/out.bin";
        std::string victim = dir + "/victim.txt";
        write_file(victim, "keep-me");
        auto ft = transport_with_frags(2);
        FragmentFD fd(YdlHooks{}, Value::object({}),
                      [ft](const Request& r) { return (*ft)(r); });
        FragCtx ctx;
        ctx.filename = fn;
        ctx.total_frags = 2;
        fd.prepare_and_start_frag_download(ctx, Value::object({}));
        // Pre-planted hard link at Frag1 name and FIFO at its
        // .part name (fragment_index starts at 0 in ctx, the
        // first download uses frag_index 1 -> "-Frag1").
        std::error_code ec;
        fs::create_hard_link(victim, fn + ".part-Frag1", ec);
        CHECK(!ec);
        CHECK(::mkfifo((fn + ".part-Frag1.part").c_str(), 0600) == 0);
        std::vector<Fragment> frags = {frag(1, "http://example.com/frag1"),
                                       frag(2, "http://example.com/frag2")};
        CHECK(fd.download_and_append_fragments(ctx, frags, Value::object({})));
        CHECK_EQ(read_file(fn), "F1-data;F2-data;");
        CHECK_EQ(read_file(victim), "keep-me");
    }
    {
        // read_fragment refuses a swapped-in hard link.
        std::string dir = tmpdir();
        std::string victim = dir + "/victim.txt";
        write_file(victim, "secret");
        std::error_code ec;
        fs::create_hard_link(victim, dir + "/frag", ec);
        CHECK(!ec);
        FragmentFD fd(YdlHooks{}, Value::object({}), nullptr);
        FragCtx ctx;
        ctx.fragment_filename_sanitized = dir + "/frag";
        CHECK_THROWS(fd.read_fragment(ctx));
    }

    // 24. Shared download budget across formats: one budget
    // object handed to the downloader caps the sum of two
    // formats, not each format separately.
    {
        std::string dir = tmpdir();
        auto ft = transport_with_frags(3);  // 8 bytes each
        FragmentFD fd(YdlHooks{},
                      Value::object({{"max_filesize", Value(24)}}),
                      [ft](const Request& r) { return (*ft)(r); });
        auto budget = std::make_shared<SharedDownloadBudget>();
        fd.set_download_budget(budget);
        std::vector<Fragment> frags = {frag(1, "http://example.com/frag1"),
                                       frag(2, "http://example.com/frag2")};
        FragCtx ctx_a;
        ctx_a.filename = dir + "/a.bin";
        ctx_a.total_frags = 2;
        fd.prepare_and_start_frag_download(ctx_a, Value::object({}));
        CHECK(fd.download_and_append_fragments(ctx_a, frags,
                                               Value::object({})));
        CHECK_EQ(budget->committed.load(), 16);
        // Second format gets only the remaining 8 bytes: its
        // second fragment must fail instead of spending a fresh
        // full limit.
        FragCtx ctx_b;
        ctx_b.filename = dir + "/b.bin";
        ctx_b.total_frags = 2;
        fd.prepare_and_start_frag_download(ctx_b, Value::object({}));
        CHECK_THROWS(fd.download_and_append_fragments(
            ctx_b, frags, Value::object({})));
        CHECK(!fs::exists(dir + "/b.bin"));
    }
    // 25. download_and_append_fragments_multiple unifies the
    // per-ctx budgets: two ctxs prepared separately still share
    // one max_filesize allowance.
    for (long long limit : {24, 32}) {
        std::string dir = tmpdir();
        auto ft = transport_with_frags(3);
        FragmentFD fd(YdlHooks{},
                      Value::object({{"max_filesize", Value((double)limit)}}),
                      [ft](const Request& r) { return (*ft)(r); });
        std::vector<Fragment> frags = {frag(1, "http://example.com/frag1"),
                                       frag(2, "http://example.com/frag2")};
        FragCtx ctx_a, ctx_b;
        ctx_a.filename = dir + "/a.bin";
        ctx_a.total_frags = 2;
        ctx_b.filename = dir + "/b.bin";
        ctx_b.total_frags = 2;
        fd.prepare_and_start_frag_download(ctx_a, Value::object({}));
        fd.prepare_and_start_frag_download(ctx_b, Value::object({}));
        auto run = [&] {
            return fd.download_and_append_fragments_multiple(
                {{&ctx_a, frags, Value::object({})},
                 {&ctx_b, frags, Value::object({})}});
        };
        if (limit == 24) {
            CHECK_THROWS(run());
        } else {
            CHECK(run());
            CHECK_EQ(read_file(dir + "/a.bin"), "F1-data;F2-data;");
            CHECK_EQ(read_file(dir + "/b.bin"), "F1-data;F2-data;");
        }
    }
    // 26. append_direct charges the shared budget: a generated
    // header reduces the next fragments' allowance, and an
    // exact-fit header + fragment still succeeds.
    {
        std::string dir = tmpdir();
        auto ft = transport_with_frags(3);
        FragmentFD fd(YdlHooks{},
                      Value::object({{"max_filesize", Value(16)}}),
                      [ft](const Request& r) { return (*ft)(r); });
        auto budget = std::make_shared<SharedDownloadBudget>();
        fd.set_download_budget(budget);
        FragCtx ctx;
        ctx.filename = dir + "/out.bin";
        ctx.total_frags = 2;
        fd.prepare_and_start_frag_download(ctx, Value::object({}));
        fd.append_direct(ctx, bytes_of("HEADER12"));  // 8 bytes
        CHECK_EQ(budget->committed.load(), 8);
        std::vector<Fragment> frags = {frag(1, "http://example.com/frag1"),
                                       frag(2, "http://example.com/frag2")};
        CHECK_THROWS(fd.download_and_append_fragments(
            ctx, frags, Value::object({})));
        // Exact fit: header 8 + one fragment 8 == limit.
        FragmentFD fd2(YdlHooks{},
                       Value::object({{"max_filesize", Value(16)}}),
                       [ft](const Request& r) { return (*ft)(r); });
        FragCtx ctx2;
        ctx2.filename = dir + "/out2.bin";
        ctx2.total_frags = 1;
        fd2.prepare_and_start_frag_download(ctx2, Value::object({}));
        fd2.append_direct(ctx2, bytes_of("HEADER12"));
        CHECK(fd2.download_and_append_fragments(
            ctx2, {frag(1, "http://example.com/frag1")},
            Value::object({})));
        CHECK_EQ(read_file(dir + "/out2.bin"), "HEADER12F1-data;");
    }
    // 27. Append rejection removes the temporary fragment file
    // but keeps its budget charge: the bytes were transferred,
    // and refunding them would let a retry transfer them again
    // against a refilled budget.
    {
        std::string dir = tmpdir();
        auto ft = transport_with_frags(1);
        FragmentFD fd(YdlHooks{},
                      Value::object({{"max_filesize", Value(8)}}),
                      [ft](const Request& r) { return (*ft)(r); });
        auto budget = std::make_shared<SharedDownloadBudget>();
        fd.set_download_budget(budget);
        FragCtx ctx;
        ctx.filename = dir + "/out.bin";
        ctx.total_frags = 1;
        fd.prepare_and_start_frag_download(ctx, Value::object({}));
        std::string frag_file = dir + "/out.bin.part-Frag1";
        write_file(frag_file, "0123456789abcdef");
        ctx.fragment_filename_sanitized = frag_file;
        ctx.budget_inflight_bytes = 16;
        budget->committed.store(16);
        CHECK_THROWS(fd.append_fragment(
            ctx, bytes_of("0123456789abcdef")));
        CHECK(!fs::exists(frag_file));
        CHECK_EQ(budget->committed.load(), 16);
    }
    // 28. Concurrent fragments at exactly the limit succeed
    // (downloads are pre-charged; appends must not re-charge).
    {
        std::string dir = tmpdir();
        auto ft = transport_with_frags(3);
        FragmentFD fd(YdlHooks{},
                      Value::object(
                          {{"max_filesize", Value(24)},
                           {"concurrent_fragment_downloads", Value(3)}}),
                      [ft](const Request& r) { return (*ft)(r); });
        auto budget = std::make_shared<SharedDownloadBudget>();
        fd.set_download_budget(budget);
        FragCtx ctx;
        ctx.filename = dir + "/out.bin";
        ctx.total_frags = 3;
        fd.prepare_and_start_frag_download(ctx, Value::object({}));
        std::vector<Fragment> frags = {frag(1, "http://example.com/frag1"),
                                       frag(2, "http://example.com/frag2"),
                                       frag(3, "http://example.com/frag3")};
        CHECK(fd.download_and_append_fragments(ctx, frags,
                                               Value::object({})));
        CHECK_EQ(read_file(dir + "/out.bin"), "F1-data;F2-data;F3-data;");
        CHECK_EQ(budget->committed.load(), 24);
    }

    // 29. Stripped-bytes credit is capped and replaced, never
    // accumulated, and a failed over-limit fragment stays
    // charged.  Limit 16: fragment 1 downloads 16 and appends
    // 1 (credit 15), fragment 2 may download 30 and appends 1
    // (credit would be 29, capped at the 16-byte limit), so
    // fragment 3's cap is still 30 -- a 31-byte fragment is
    // refused, its reservation stays charged, and a retry is
    // refused before any transfer.
    {
        std::string dir = tmpdir();
        auto ft = std::make_shared<FakeTransport>();
        ft->bodies["http://example.com/f1"] = std::string(16, 'a');
        ft->bodies["http://example.com/f2"] = std::string(30, 'b');
        ft->bodies["http://example.com/f3"] = std::string(31, 'c');
        FragmentFD fd(YdlHooks{},
                      Value::object({{"max_filesize", Value(16)}}),
                      [ft](const Request& r) { return (*ft)(r); });
        auto budget = std::make_shared<SharedDownloadBudget>();
        fd.set_download_budget(budget);
        FragCtx ctx;
        ctx.filename = dir + "/out.bin";
        ctx.total_frags = 3;
        fd.prepare_and_start_frag_download(ctx, Value::object({}));
        auto one = [&](long long idx, const char* url) {
            ctx.fragment_index = idx;
            CHECK(fd.download_fragment(ctx, url, Value::object({})));
            auto content = fd.read_fragment(ctx);
            CHECK(content && !content->empty());
            fd.append_fragment(ctx, bytes_of("x"));
        };
        one(1, "http://example.com/f1");
        CHECK_EQ(budget->committed.load(), 1);
        CHECK_EQ(ctx.budget_stripped_credit, 15);
        one(2, "http://example.com/f2");
        CHECK_EQ(budget->committed.load(), 2);
        CHECK_EQ(ctx.budget_stripped_credit, 16);  // capped
        ctx.fragment_index = 3;
        CHECK_THROWS(fd.download_fragment(
            ctx, "http://example.com/f3", Value::object({})));
        // Failed attempt charged the 31-byte body it
        // transferred (unread past the 30-byte cap).
        CHECK_EQ(budget->committed.load(), 33);
        int calls = ft->calls.load();
        ctx.fragment_index = 3;
        CHECK_THROWS(fd.download_fragment(
            ctx, "http://example.com/f3", Value::object({})));
        CHECK_EQ(ft->calls.load(), calls);  // no refill, no transfer
    }

    // 30. Fragment resume retry under a shared budget: limit
    // 1000, the fragment is cut at 600 of 700 bytes, the
    // retry of the whole download resumes the remaining
    // 100.  The 600 already charged must not be judged
    // against the 400-byte remainder, charged again, or
    // deleted: the retry succeeds and committed is 700.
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
        FragmentFD fd(YdlHooks{},
                      Value::object({{"max_filesize", Value(1000)},
                                     {"retries", Value(0)}}),
                      transport);
        fd.set_download_budget(budget);
        std::vector<Fragment> frags = {frag(1, "http://example.com/f1")};
        FragCtx ctx;
        ctx.filename = fn;
        ctx.total_frags = 1;
        fd.prepare_and_start_frag_download(ctx, Value::object({}));
        CHECK(!fd.download_and_append_fragments(ctx, frags,
                                                Value::object({})));
        CHECK_EQ(budget->committed.load(), 600);
        CHECK_EQ(read_file(fn + ".part-Frag1.part").size(), 600u);
        FragCtx ctx2;
        ctx2.filename = fn;
        ctx2.total_frags = 1;
        fd.prepare_and_start_frag_download(ctx2, Value::object({}));
        CHECK(fd.download_and_append_fragments(ctx2, frags,
                                               Value::object({})));
        CHECK_EQ(calls, 2);
        CHECK_EQ(budget->committed.load(), 700);
        CHECK_EQ(read_file(fn), body);
    }

    // 31. Fragment retries charge cumulative received bytes:
    // limit 10000, each attempt transfers 9999 bytes of a
    // promised 10000 and the server ignores Range on the
    // retry, re-sending the same 9999.  The second attempt
    // crosses the cumulative allowance and both transfers
    // stay charged (19998), instead of the peak 9999.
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
        FragmentFD fd(YdlHooks{},
                      Value::object({{"max_filesize", Value(10000)},
                                     {"retries", Value(0)},
                                     {"buffersize", Value(9999)},
                                     {"noresizebuffer", Value(true)}}),
                      transport);
        fd.set_download_budget(budget);
        FragCtx ctx;
        ctx.filename = fn;
        ctx.total_frags = 1;
        fd.prepare_and_start_frag_download(ctx, Value::object({}));
        ctx.fragment_index = 1;
        CHECK(!fd.download_fragment(ctx, "http://example.com/f1",
                                    Value::object({})));
        CHECK_EQ(budget->committed.load(), 9999);
        CHECK_EQ(read_file(fn + ".part-Frag1.part").size(), 9999u);
        ctx.fragment_index = 1;
        CHECK_THROWS(fd.download_fragment(ctx, "http://example.com/f1",
                                          Value::object({})));
        CHECK_EQ(calls, 2);
        CHECK_EQ(budget->committed.load(), 19998);
    }

    // 32. Re-preparing a partial assembled file does not
    // charge its resume length again: 600 bytes appended
    // and charged, a fresh prepare of the same file under
    // the same budget leaves committed at 600, and the
    // remaining fragment completes the 700-byte file under
    // the 1000-byte limit.
    {
        std::string dir = tmpdir();
        std::string fn = dir + "/out.bin";
        auto ft = std::make_shared<FakeTransport>();
        ft->bodies["http://example.com/f1"] = std::string(100, 'z');
        auto budget = std::make_shared<SharedDownloadBudget>();
        FragmentFD fd(YdlHooks{},
                      Value::object({{"max_filesize", Value(1000)}}),
                      [ft](const Request& r) { return (*ft)(r); });
        fd.set_download_budget(budget);
        FragCtx ctx;
        ctx.filename = fn;
        ctx.total_frags = 1;
        fd.prepare_and_start_frag_download(ctx, Value::object({}));
        fd.append_direct(ctx, bytes_of(std::string(600, 'a')));
        CHECK_EQ(budget->committed.load(), 600);
        if (ctx.dest_stream) ctx.dest_stream->close();
        FragCtx ctx2;
        ctx2.filename = fn;
        ctx2.total_frags = 1;
        fd.prepare_and_start_frag_download(ctx2, Value::object({}));
        CHECK_EQ(budget->committed.load(), 600);
        CHECK(fd.download_and_append_fragments(
            ctx2, {frag(1, "http://example.com/f1")},
            Value::object({})));
        CHECK_EQ(budget->committed.load(), 700);
        CHECK_EQ(read_file(fn).size(), 700u);
    }

    // 33. Restart truncates the stale .part file: a
    // 900-byte leftover under a 1000-byte limit, with
    // continuedl off or a corrupt .ytdl file, must not
    // ride into the output uncharged.  The 100-byte
    // fragment is the whole file and the whole charge.
    for (bool corrupt : {false, true}) {
        std::string dir = tmpdir();
        std::string fn = dir + "/out.bin";
        write_file(fn + ".part", std::string(900, 's'));
        if (corrupt) write_file(fn + ".ytdl", "not json");
        auto ft = std::make_shared<FakeTransport>();
        ft->bodies["http://example.com/f1"] = std::string(100, 'z');
        auto budget = std::make_shared<SharedDownloadBudget>();
        Value params = Value::object(
            {{"max_filesize", Value(1000)},
             {"continuedl", Value(corrupt)}});
        FragmentFD fd(YdlHooks{}, params,
                      [ft](const Request& r) { return (*ft)(r); });
        fd.set_download_budget(budget);
        FragCtx ctx;
        ctx.filename = fn;
        ctx.total_frags = 1;
        fd.prepare_and_start_frag_download(ctx, Value::object({}));
        CHECK_EQ(read_file(fn + ".part").size(), 0u);
        CHECK_EQ(budget->committed.load(), 0);
        CHECK(fd.download_and_append_fragments(
            ctx, {frag(1, "http://example.com/f1")},
            Value::object({})));
        CHECK_EQ(read_file(fn), std::string(100, 'z'));
        CHECK_EQ(budget->committed.load(), 100);
    }

    // 34. continuedl off, early 404: the credited 600-byte
    // fragment .part is left in place by the failure and
    // must not be charged a second time (committed 1200
    // made the completing resume impossible).  The resume
    // then finishes the 700-byte file at committed 700.
    {
        std::string dir = tmpdir();
        std::string fn = dir + "/out.bin";
        std::string body(700, 'x');
        write_file(fn + ".part-Frag1.part", body.substr(0, 600));
        auto budget = std::make_shared<SharedDownloadBudget>();
        budget->charge(600);
        budget->note_charged_resume(fn + ".part-Frag1.part", 600);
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
        {
            FragmentFD fd(YdlHooks{},
                          Value::object(
                              {{"max_filesize", Value(1000)},
                               {"continuedl", Value(false)},
                               {"retries", Value(0)}}),
                          transport);
            fd.set_download_budget(budget);
            FragCtx ctx;
            ctx.filename = fn;
            ctx.total_frags = 1;
            fd.prepare_and_start_frag_download(ctx,
                                               Value::object({}));
            ctx.fragment_index = 1;
            CHECK_THROWS(fd.download_fragment(
                ctx, "http://example.com/f1", Value::object({})));
            CHECK_EQ(budget->committed.load(), 600);
            CHECK_EQ(read_file(fn + ".part-Frag1.part").size(),
                     600u);
            if (ctx.dest_stream) ctx.dest_stream->close();
        }
        {
            FragmentFD fd(YdlHooks{},
                          Value::object(
                              {{"max_filesize", Value(1000)},
                               {"retries", Value(0)}}),
                          transport);
            fd.set_download_budget(budget);
            FragCtx ctx;
            ctx.filename = fn;
            ctx.total_frags = 1;
            fd.prepare_and_start_frag_download(ctx,
                                               Value::object({}));
            CHECK(fd.download_and_append_fragments(
                ctx, {frag(1, "http://example.com/f1")},
                Value::object({})));
            CHECK_EQ(budget->committed.load(), 700);
            CHECK_EQ(read_file(fn), body);
        }
    }

    // 35. keep_fragments moves the claim to the assembled
    // file: after appending a 700-byte fragment the kept
    // fragment file carries no second claim, so the paid
    // bytes cannot be taken twice (1400 of credit against
    // 700 committed).
    {
        std::string dir = tmpdir();
        std::string fn = dir + "/out.bin";
        auto ft = std::make_shared<FakeTransport>();
        ft->bodies["http://example.com/f1"] = std::string(700, 'k');
        auto budget = std::make_shared<SharedDownloadBudget>();
        FragmentFD fd(YdlHooks{},
                      Value::object(
                          {{"max_filesize", Value(1000)},
                           {"keep_fragments", Value(true)}}),
                      [ft](const Request& r) { return (*ft)(r); });
        fd.set_download_budget(budget);
        FragCtx ctx;
        ctx.filename = fn;
        ctx.total_frags = 1;
        fd.prepare_and_start_frag_download(ctx, Value::object({}));
        ctx.fragment_index = 1;
        CHECK(fd.download_fragment(ctx, "http://example.com/f1",
                                   Value::object({})));
        auto content = fd.read_fragment(ctx);
        CHECK(content && content->size() == 700u);
        fd.append_fragment(ctx, *content);
        CHECK_EQ(budget->committed.load(), 700);
        CHECK_EQ(read_file(fn + ".part-Frag1").size(), 700u);
        CHECK_EQ(budget->take_charged_resume(fn + ".part-Frag1",
                                             700),
                 0);
        CHECK_EQ(budget->take_charged_resume(fn + ".part", 700),
                 700);
        if (ctx.dest_stream) ctx.dest_stream->close();
    }

    // 36. Byte-range fragment, server ignores Range (200,
    // whole 16-byte resource, no Content-Range): the whole
    // resource must not be appended as the 4-byte fragment.
    // Internal retries re-request the same slice (2 calls
    // at retries=1), both unread bodies stay charged, and
    // the fragment fails.  The from-zero exact-length
    // shape is the one safe Range-ignored response.
    {
        std::string dir = tmpdir();
        std::string fn = dir + "/out.bin";
        int calls = 0;
        std::vector<std::string> ranges;
        auto transport = [&](const Request& req) {
            ++calls;
            ranges.push_back(req.headers().get("Range").value_or(""));
            return std::make_shared<Response>(
                bytes_of("0123456789ABCDEF"), req.url(),
                std::vector<std::pair<std::string, std::string>>{
                    {"Content-length", "16"}},
                200, std::string("OK"));
        };
        auto budget = std::make_shared<SharedDownloadBudget>();
        FragmentFD fd(YdlHooks{},
                      Value::object({{"retries", Value(1)}}),
                      transport);
        fd.set_download_budget(budget);
        FragCtx ctx;
        ctx.filename = fn;
        ctx.total_frags = 1;
        fd.prepare_and_start_frag_download(ctx, Value::object({}));
        Fragment f = frag(1, "http://example.com/big");
        f.byte_range = std::make_pair(4LL, 8LL);
        CHECK(!fd.download_and_append_fragments(
            ctx, {f}, Value::object({})));
        CHECK_EQ(calls, 2);
        CHECK_EQ(ranges.size(), 2u);
        CHECK_EQ(ranges[0], "bytes=4-7");
        CHECK_EQ(ranges[1], "bytes=4-7");
        CHECK(!fs::exists(fn));
        CHECK_EQ(budget->committed.load(), 32);
        // From-zero, exact length: accepted with no retry.
        std::string fn2 = dir + "/out2.bin";
        FragmentFD fd2(YdlHooks{},
                       Value::object({{"retries", Value(0)}}),
                       transport);
        FragCtx ctx2;
        ctx2.filename = fn2;
        ctx2.total_frags = 1;
        fd2.prepare_and_start_frag_download(ctx2,
                                            Value::object({}));
        Fragment f2 = frag(1, "http://example.com/big");
        f2.byte_range = std::make_pair(0LL, 16LL);
        CHECK(fd2.download_and_append_fragments(
            ctx2, {f2}, Value::object({})));
        CHECK_EQ(read_file(fn2), "0123456789ABCDEF");
        CHECK_EQ(calls, 3);
    }
    // 37. Wrong-offset Content-Range at the right length
    // ("0123" for bytes=4-7) and a short body under a
    // correct Content-Range both fail the fragment instead
    // of appending wrong/truncated bytes.
    for (int shape = 0; shape < 2; ++shape) {
        std::string dir = tmpdir();
        std::string fn = dir + "/out.bin";
        int calls = 0;
        auto transport = [&](const Request& req) {
            ++calls;
            if (shape == 0) {
                return std::make_shared<Response>(
                    bytes_of("0123"), req.url(),
                    std::vector<std::pair<std::string, std::string>>{
                        {"Content-length", "4"},
                        {"Content-Range", "bytes 0-3/16"}},
                    206, std::string("OK"));
            }
            return std::make_shared<Response>(
                bytes_of("45"), req.url(),
                std::vector<std::pair<std::string, std::string>>{
                    {"Content-length", "2"},
                    {"Content-Range", "bytes 4-7/16"}},
                206, std::string("OK"));
        };
        FragmentFD fd(YdlHooks{},
                      Value::object({{"retries", Value(0)}}),
                      transport);
        FragCtx ctx;
        ctx.filename = fn;
        ctx.total_frags = 1;
        fd.prepare_and_start_frag_download(ctx, Value::object({}));
        Fragment f = frag(1, "http://example.com/big");
        f.byte_range = std::make_pair(4LL, 8LL);
        CHECK(!fd.download_and_append_fragments(
            ctx, {f}, Value::object({})));
        CHECK_EQ(calls, 1);
        CHECK(!fs::exists(fn));
        CHECK(!fs::exists(fn + ".part-Frag1"));
    }
    // 38. Byte-range resume states: partial .part resumes
    // at start+len, exactly-complete .part is promoted
    // with zero transfers (and charged once), overlong
    // .part and wrong-size completed fragment files are
    // discarded and re-downloaded as the exact slice.
    {
        auto run_case = [&](const std::string& part,
                            const std::string& whole,
                            int want_calls) {
            std::string dir = tmpdir();
            std::string fn = dir + "/out.bin";
            if (!part.empty())
                write_file(fn + ".part-Frag1.part", part);
            if (!whole.empty())
                write_file(fn + ".part-Frag1", whole);
            auto ft = std::make_shared<FakeTransport>();
            ft->bodies["http://example.com/big"] =
                "0123456789ABCDEF";
            auto budget = std::make_shared<SharedDownloadBudget>();
            FragmentFD fd(
                YdlHooks{},
                Value::object({{"max_filesize", Value(4)},
                               {"retries", Value(0)}}),
                [ft](const Request& r) { return (*ft)(r); });
            fd.set_download_budget(budget);
            FragCtx ctx;
            ctx.filename = fn;
            ctx.total_frags = 1;
            fd.prepare_and_start_frag_download(ctx,
                                                Value::object({}));
            Fragment f = frag(1, "http://example.com/big");
            f.byte_range = std::make_pair(4LL, 8LL);
            CHECK(fd.download_and_append_fragments(
                ctx, {f}, Value::object({})));
            CHECK_EQ(read_file(fn), "4567");
            CHECK_EQ(ft->calls.load(), want_calls);
            CHECK_EQ(budget->committed.load(), 4);
            return ft->ranges_seen;
        };
        auto ranges = run_case("45", "", 1);
        CHECK_EQ(ranges.size(), 1u);
        CHECK_EQ(ranges[0], "bytes=6-7");
        run_case("4567", "", 0);    // exact .part
        run_case("456789", "", 1);  // overlong .part
        run_case("", "456789", 1);  // wrong-size complete
        run_case("", "4567", 0);    // exact complete
    }

    // 39. -N really overlaps transfers (per-fragment HttpFD, no
    // io_mutex around the download) and appends in order.
    // In-flight count is measured in the fixture transport.
    auto run_concurrent = [](Value concurrent, int nfrags, int* max_inflight) {
        std::string dir = tmpdir();
        std::string fn = dir + "/out.bin";
        auto ft = transport_with_frags(nfrags);
        std::atomic<int> cur{0}, peak{0};
        FragmentFD fd(YdlHooks{},
                      Value::object({{"concurrent_fragment_downloads",
                                      concurrent}}),
                      [&, ft](const Request& r) {
                          int c = ++cur;
                          int prev = peak.load();
                          while (c > prev &&
                                 !peak.compare_exchange_weak(prev, c)) {
                          }
                          std::this_thread::sleep_for(
                              std::chrono::milliseconds(30));
                          auto resp = (*ft)(r);
                          --cur;
                          return resp;
                      });
        FragCtx ctx;
        ctx.filename = fn;
        ctx.total_frags = nfrags;
        fd.prepare_and_start_frag_download(ctx, Value::object({}));
        std::vector<Fragment> frags;
        for (int i = 1; i <= nfrags; ++i)
            frags.push_back(
                frag(i, "http://example.com/frag" + std::to_string(i)));
        bool ok = fd.download_and_append_fragments(ctx, frags,
                                                   Value::object({}));
        *max_inflight = peak.load();
        return ok ? read_file(fn) : std::string("<failed>");
    };
    {
        int peak = 0;
        std::string body = run_concurrent(Value(4), 8, &peak);
        CHECK_EQ(body, "F1-data;F2-data;F3-data;F4-data;F5-data;"
                       "F6-data;F7-data;F8-data;");
        CHECK(peak >= 2);   // actually parallel
        CHECK(peak <= 4);   // never past N
    }
    // 40. Sequential semantics: N=1 and every degenerate library
    // param (0/negative/NaN/inf/non-number) run one at a time and
    // still succeed; the CLI parser rejects those spellings.
    for (Value v : {Value(1), Value(0), Value(-3),
                    Value(std::numeric_limits<double>::quiet_NaN()),
                    Value(std::numeric_limits<double>::infinity()),
                    Value("4")}) {
        int peak = 0;
        CHECK_EQ(run_concurrent(v, 3, &peak), "F1-data;F2-data;F3-data;");
        CHECK_EQ(peak, 1);
    }
    // 41. Huge N is capped by the fragment count (and by 32).
    {
        int peak = 0;
        CHECK_EQ(run_concurrent(Value(1000000), 3, &peak),
                 "F1-data;F2-data;F3-data;");
        CHECK(peak >= 2 && peak <= 3);
    }
    // 42. Interrupt before start fails closed (concurrent and
    // sequential): DownloadCancelled, zero transfers, no output.
    for (int concurrent : {1, 4}) {
        std::string dir = tmpdir();
        std::string fn = dir + "/out.bin";
        auto ft = transport_with_frags(3);
        FragmentFD fd(YdlHooks{},
                      Value::object({{"concurrent_fragment_downloads",
                                      Value(concurrent)}}),
                      [ft](const Request& r) { return (*ft)(r); });
        FragCtx ctx;
        ctx.filename = fn;
        ctx.total_frags = 3;
        fd.prepare_and_start_frag_download(ctx, Value::object({}));
        std::vector<Fragment> frags;
        for (int i = 1; i <= 3; ++i)
            frags.push_back(
                frag(i, "http://example.com/frag" + std::to_string(i)));
        FragDownloadOptions opts;
        opts.interrupt_trigger =
            std::make_shared<std::atomic<bool>>(false);
        CHECK_THROWS(fd.download_and_append_fragments(
            ctx, frags, Value::object({}), opts));
        CHECK_EQ(ft->calls.load(), 0);
        CHECK(!fs::exists(fn));
    }
    // 43. Concurrent error surfaces at its fragment position:
    // the successful prefix is already appended, temp fragments
    // of the rest are cleaned up.
    {
        std::string dir = tmpdir();
        std::string fn = dir + "/out.bin";
        auto ft = transport_with_frags(4);
        FragmentFD fd(YdlHooks{},
                      Value::object({{"concurrent_fragment_downloads",
                                      Value(4)}}),
                      [ft](const Request& r) { return (*ft)(r); });
        FragCtx ctx;
        ctx.filename = fn;
        ctx.total_frags = 4;
        fd.prepare_and_start_frag_download(ctx, Value::object({}));
        std::vector<Fragment> frags;
        for (int i = 1; i <= 4; ++i)
            frags.push_back(
                frag(i, "http://example.com/frag" + std::to_string(i)));
        FragDownloadOptions opts;
        opts.pack_func = [](const std::vector<uint8_t>& c, long long idx) {
            if (idx == 3) throw std::runtime_error("pack boom");
            return c;
        };
        CHECK_THROWS(fd.download_and_append_fragments(
            ctx, frags, Value::object({}), opts));
        CHECK_EQ(read_file(fn + ".part"), "F1-data;F2-data;");
        CHECK_EQ(count_frag_files(dir), 0);
    }

    return test_finish("downloader_fragment");
}
