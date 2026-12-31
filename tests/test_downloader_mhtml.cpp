// Tests for downloader_mhtml (MhtmlFD).  Network is a fake
// UrlOpener -- nothing real is fetched.  Pure-part expectations
// (escape_mime, gen_stub) were taken from the pinned upstream
// yt-dlp 2026.12.12 as an oracle.
#include <cstdio>
#include <cstdlib>
#include <map>
#include <string>
#include <vector>

#include <unistd.h>

#include "downloader_mhtml.hpp"
#include "downloader_registry.hpp"
#include "networking.hpp"
#include "test_common.hpp"

using namespace ytdlp;

namespace {

std::string tmpdir(const std::string& name) {
    std::string dir = "/tmp/mhtml_" + name + "_" + std::to_string((long long)getpid());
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

struct FakeOpener {
    std::map<std::string, std::vector<uint8_t>> bodies;
    std::vector<std::string> requested;

    UrlOpener as_opener() {
        return [this](const Request& req) {
            std::string url = req.url();
            requested.push_back(url);
            auto it = bodies.find(url);
            if (it == bodies.end()) throw DownloadError("unexpected url: " + url);
            return std::make_shared<Response>(
                it->second, url,
                std::vector<std::pair<std::string, std::string>>{}, 200);
        };
    }
};

Value frag(const std::string& url, double duration) {
    return Value::object({{"url", Value(url)}, {"duration", Value(duration)}});
}

Value mhtml_info(std::vector<Value> fragments) {
    return Value::object({
        {"id", Value("vid1")},
        {"title", Value("My Storyboard")},
        {"format_id", Value("sb0")},
        {"ext", Value("mhtml")},
        {"protocol", Value("mhtml")},
        {"url", Value("https://x/storyboard")},
        {"webpage_url", Value("https://x/watch?v=vid1")},
        {"fragments", Value(Value::Array(fragments.begin(), fragments.end()))},
    });
}

const std::string kPng = "\x89PNG\r\n\x1a\nPNGDATA";
const std::string kJpeg("\xff\xd8\xff\xe0\x00\x10JFIF\x00JPEGDATA", 19);

}  // namespace

int main() {
    // ---- escape_mime (oracle: pinned upstream) ----
    CHECK_EQ(MhtmlFD::escape_mime("Hello World"), "=?utf-8?Q?Hello_World?=");
    CHECK_EQ(MhtmlFD::escape_mime("a\r\nInjected: x"),
             "=?utf-8?Q?a=0D=0AInjected:_x?=");
    CHECK_EQ(MhtmlFD::escape_mime("a_b=c"), "=?utf-8?Q?a=5Fb=3Dc?=");
    CHECK_EQ(MhtmlFD::gen_cid(2, "BOUND"), "2.BOUND@yt-dlp.github.io.invalid");

    // ---- gen_stub (oracle: pinned upstream, same fixture) ----
    {
        Value::Array fragments = {
            Value::object({{"duration", Value(1.5)}}),
            Value::object({{"duration", Value(2.0)}}),
            Value::object({}),
        };
        std::string stub = MhtmlFD::gen_stub(fragments, "BOUND", "T<&>");
        CHECK(stub.find("<title>T&lt;&amp;&gt;</title>") != std::string::npos);
        CHECK(stub.find("Slide #1: 00:00:00,000") != std::string::npos);
        CHECK(stub.find("00:00:01,500 (duration: 1.500)") != std::string::npos);
        CHECK(stub.find("Slide #2: 00:00:01,500") != std::string::npos);
        CHECK(stub.find("00:00:03,500 (duration: 2.000)") != std::string::npos);
        CHECK(stub.find("<figcaption>Slide #3</figcaption>") != std::string::npos);
        CHECK(stub.find("cid:2.BOUND@yt-dlp.github.io.invalid") != std::string::npos);
        CHECK(stub.find("content=\"yt-dlp 2026.12.12\"") != std::string::npos);
    }

    // ---- image_type (imghdr.what) ----
    CHECK_EQ(MhtmlFD::image_type(to_bytes(kPng)).value_or(""), "png");
    CHECK_EQ(MhtmlFD::image_type(to_bytes(kJpeg)).value_or(""), "jpeg");
    CHECK_EQ(MhtmlFD::image_type(to_bytes("GIF89a....")).value_or(""), "gif");
    CHECK_EQ(MhtmlFD::image_type(to_bytes(std::string("RIFF\0\0\0\0WEBP", 12)))
                 .value_or(""),
             "webp");
    CHECK(!MhtmlFD::image_type(to_bytes("hello")).has_value());
    CHECK(!MhtmlFD::image_type({}).has_value());

    // ---- registry wiring ----
    {
        auto fd = make_downloader("mhtml", YdlHooks(), Value::object({}), nullptr);
        CHECK(fd != nullptr);
        CHECK_EQ(fd->fd_name(), "mhtml");
        CHECK_EQ(protocol_map().at("mhtml"), "mhtml");
    }

    // ---- real_download: two fragments, png + jpeg ----
    {
        std::string dir = tmpdir("basic");
        FakeOpener opener;
        opener.bodies["https://x/sb1.png"] = to_bytes(kPng);
        opener.bodies["https://x/sb2.jpg"] = to_bytes(kJpeg);
        MhtmlFD fd(YdlHooks(), Value::object({}), opener.as_opener());
        Value info = mhtml_info({frag("https://x/sb1.png", 1.5),
                                 frag("https://x/sb2.jpg", 2.0)});
        std::string out = dir + "/out.mhtml";
        CHECK(fd.real_download(out, info));
        std::string content = read_file(out);
        CHECK(content.rfind("MIME-Version: 1.0\r\n", 0) == 0);
        CHECK(content.find("Subject: =?utf-8?Q?My_Storyboard?=\r\n") !=
              std::string::npos);
        CHECK(content.find("X.yt-dlp.Origin: https://x/watch?v=vid1\r\n") !=
              std::string::npos);
        CHECK(content.find("Content-type: multipart/related; boundary=\"") !=
              std::string::npos);
        CHECK(content.find("Slide #1") != std::string::npos);
        CHECK(content.find("Content-type: image/png\r\n") != std::string::npos);
        CHECK(content.find("Content-type: image/jpeg\r\n") != std::string::npos);
        CHECK(content.find("Content-location: https://x/sb1.png\r\n") !=
              std::string::npos);
        CHECK(content.find("X.yt-dlp.Duration: 1.500000\r\n") != std::string::npos);
        CHECK(content.find("X.yt-dlp.Duration: 2.000000\r\n") != std::string::npos);
        CHECK(content.find("PNGDATA") != std::string::npos);
        CHECK(content.find("JPEGDATA") != std::string::npos);
        // Closing boundary at the very end.
        CHECK(content.size() > 6 &&
              content.compare(content.size() - 4, 4, "--\r\n") != 0);
        CHECK(content.find("--\r\n\r\n") != std::string::npos);
        CHECK_EQ(opener.requested.size(), (size_t)2);
    }

    // ---- fragment_base_url + path joining ----
    {
        std::string dir = tmpdir("baseurl");
        FakeOpener opener;
        opener.bodies["https://x/sb/1.png"] = to_bytes(kPng);
        MhtmlFD fd(YdlHooks(), Value::object({}), opener.as_opener());
        Value info = mhtml_info({Value::object({{"path", Value("1.png")},
                                                {"duration", Value(1.0)}})});
        info.set("fragment_base_url", Value("https://x/sb/"));
        CHECK(fd.real_download(dir + "/out.mhtml", info));
        CHECK_EQ(opener.requested.size(), (size_t)1);
        CHECK_EQ(opener.requested[0], "https://x/sb/1.png");
    }

    // ---- test mode: first fragment only ----
    {
        std::string dir = tmpdir("testmode");
        FakeOpener opener;
        opener.bodies["https://x/sb1.png"] = to_bytes(kPng);
        opener.bodies["https://x/sb2.jpg"] = to_bytes(kJpeg);
        MhtmlFD fd(YdlHooks(), Value::object({{"test", Value(true)}}),
                   opener.as_opener());
        Value info = mhtml_info({frag("https://x/sb1.png", 1.5),
                                 frag("https://x/sb2.jpg", 2.0)});
        CHECK(fd.real_download(dir + "/out.mhtml", info));
        std::string content = read_file(dir + "/out.mhtml");
        CHECK(content.find("PNGDATA") != std::string::npos);
        CHECK(content.find("JPEGDATA") == std::string::npos);
        CHECK_EQ(opener.requested.size(), (size_t)1);
    }

    // ---- header injection via webpage_url is stripped ----
    {
        std::string dir = tmpdir("inject");
        FakeOpener opener;
        opener.bodies["https://x/sb1.png"] = to_bytes(kPng);
        MhtmlFD fd(YdlHooks(), Value::object({}), opener.as_opener());
        Value info = mhtml_info({frag("https://x/sb1.png", 1.0)});
        info.set("webpage_url", Value("https://x/\r\nInjected: evil"));
        CHECK(fd.real_download(dir + "/out.mhtml", info));
        std::string content = read_file(dir + "/out.mhtml");
        CHECK(content.find("\r\nInjected:") == std::string::npos);
    }

    // ---- invalid fragments fail closed, before any fetch ----
    {
        std::string dir = tmpdir("baddur");
        FakeOpener opener;
        MhtmlFD fd(YdlHooks(), Value::object({}), opener.as_opener());
        Value no_dur = mhtml_info(
            {Value::object({{"url", Value("https://x/sb1.png")}})} );
        CHECK_THROWS(fd.real_download(dir + "/out.mhtml", no_dur));
        Value neg_dur = mhtml_info({frag("https://x/sb1.png", -1.0)});
        CHECK_THROWS(fd.real_download(dir + "/out2.mhtml", neg_dur));
        Value no_frags = mhtml_info({});
        no_frags.set("fragments", Value("not-an-array"));
        CHECK_THROWS(fd.real_download(dir + "/out3.mhtml", no_frags));
        CHECK(opener.requested.empty());
    }

    // ---- max_filesize covers the generated header/stub too ----
    {
        std::string dir = tmpdir("maxsize");
        FakeOpener opener;
        opener.bodies["https://x/sb1.png"] = to_bytes(kPng);
        MhtmlFD fd(YdlHooks(),
                   Value::object({{"max_filesize", Value(100.0)}}),
                   opener.as_opener());
        Value info = mhtml_info({frag("https://x/sb1.png", 1.0)});
        CHECK_THROWS(fd.real_download(dir + "/out.mhtml", info));
    }

    return test_finish("downloader_mhtml");
}
