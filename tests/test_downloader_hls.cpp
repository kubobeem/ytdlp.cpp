// Tests for downloader_hls (HlsFD).  Network is a fake UrlOpener and
// ffmpeg is a fake ProcessRunner -- nothing real is executed.
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#include <unistd.h>

#include "aes.hpp"
#include "downloader_hls.hpp"
#include "networking.hpp"
#include "test_common.hpp"

using namespace ytdlp;

namespace {

std::string tmpdir(const std::string& name) {
    std::string dir = "/tmp/hls_" + name + "_" + std::to_string((long long)getpid());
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

bool file_exists(const std::string& path) {
    FILE* f = std::fopen(path.c_str(), "rb");
    if (f) std::fclose(f);
    return f != nullptr;
}

std::vector<uint8_t> to_bytes(const std::string& s) { return {s.begin(), s.end()}; }

// Fake UrlOpener: url -> body (and optional final url after redirect).
struct FakeOpener {
    std::map<std::string, std::vector<uint8_t>> bodies;
    std::map<std::string, std::string> redirects;
    std::map<std::string, std::string> content_types;
    std::vector<std::string> requested;

    UrlOpener as_opener() {
        return [this](const Request& req) {
            std::string url = req.url();
            requested.push_back(url);
            auto it = bodies.find(url);
            if (it == bodies.end()) throw DownloadError("unexpected url: " + url);
            std::string final_url = url;
            auto rit = redirects.find(url);
            if (rit != redirects.end()) final_url = rit->second;
            std::vector<std::pair<std::string, std::string>> hdrs;
            auto cit = content_types.find(url);
            if (cit != content_types.end())
                hdrs.emplace_back("Content-Type", cit->second);
            return std::make_shared<Response>(it->second, final_url,
                                              hdrs, 200);
        };
    }
};

// Fake runner: ffmpeg -bsfs -> banner; any ffmpeg call creates its
// output file (last arg, 'file:' stripped); anything else -> rc 0.
struct FakeRunner {
    ProcessRunner as_runner() {
        return [](const std::vector<std::string>& cmd, const ProcessOptions&) {
            ProcessResult r;
            r.returncode = 0;
            if (cmd.empty()) return r;
            if (cmd[0] == "ffmpeg" && cmd.size() > 1 && cmd[1] == "-bsfs") {
                r.stdout_text =
                    "ffmpeg version 6.0 Copyright (c) 2000-2023 the FFmpeg developers\n"
                    "  libavutil      58.  2.100 / 58.  2.100\n";
                return r;
            }
            if (cmd[0] == "ffmpeg" || cmd[0] == "ffprobe") {
                std::string out = cmd.back();
                if (out.rfind("file:", 0) == 0) out = out.substr(5);
                if (out != "-") {
                    FILE* f = std::fopen(out.c_str(), "wb");
                    if (f) {
                        std::fputs("FFMPEG-OUT", f);
                        std::fclose(f);
                    }
                }
                return r;
            }
            return r;
        };
    }
};

const char* kManifest3 =
    "#EXTM3U\n"
    "#EXT-X-VERSION:3\n"
    "#EXT-X-TARGETDURATION:10\n"
    "#EXT-X-MEDIA-SEQUENCE:0\n"
    "#EXTINF:10.0,\n"
    "seg1.ts\n"
    "#EXTINF:10.0,\n"
    "seg2.ts\n"
    "#EXTINF:10.0,\n"
    "seg3.ts\n";

Value base_info(const std::string& url) {
    return Value::object({{"url", Value(url)},
                          {"id", Value("test")},
                          {"ext", Value("mp4")},
                          {"title", Value("test")}});
}

}  // namespace

int main() {
    // ---- has_drm / can_download ----
    CHECK(HlsFD::has_drm("#EXT-X-KEY:METHOD=AES-128,URI=\"skd://foo\""));
    CHECK(HlsFD::has_drm("#EXT-X-KEY:METHOD=SAMPLE-AES,KEYFORMAT=\"com.microsoft.playready\""));
    CHECK(HlsFD::has_drm("#EXT-X-FAXS-CM:foo"));
    CHECK(!HlsFD::has_drm("#EXT-X-KEY:METHOD=AES-128,URI=\"https://x/key\""));
    CHECK(!HlsFD::has_drm("#EXTM3U\n#EXTINF:1,\nseg.ts\n"));

    Value plain = base_info("https://x/v.m3u8");
    CHECK(HlsFD::can_download(kManifest3, plain));
    {
        Value live = base_info("https://x/v.m3u8");
        live.set("is_live", Value(true));
        CHECK(!HlsFD::can_download(kManifest3, live));
    }
    CHECK(!HlsFD::can_download("#EXT-X-KEY:METHOD=SAMPLE-AES,URI=\"https://x/k\"\n#EXTINF:1,\ns.ts\n",
                               plain));
    CHECK(HlsFD::can_download("#EXT-X-KEY:METHOD=SAMPLE-AES,URI=\"https://x/k\"\n#EXTINF:1,\ns.ts\n",
                              plain, true));
    CHECK(HlsFD::can_download("#EXT-X-KEY:METHOD=AES-128,URI=\"https://x/k\"\n#EXTINF:1,\ns.ts\n",
                              plain));
    CHECK(HlsFD::can_download("#EXT-X-KEY:METHOD=NONE\n#EXTINF:1,\ns.ts\n", plain));
    CHECK(!HlsFD::can_download("#EXT-X-KEY:METHOD=AES-128,URI=\"skd://x\"\n#EXTINF:1,\ns.ts\n",
                               plain));
    CHECK(HlsFD::can_download("#EXT-X-KEY:METHOD=AES-128,URI=\"skd://x\"\n#EXTINF:1,\ns.ts\n",
                              plain, true));

    // ---- count_fragments ----
    {
        auto [media, ad] = HlsFD::count_fragments(
            "#EXTM3U\n"
            "#ANVATO-SEGMENT-INFO type=ad\n"
            "ad1.ts\n"
            "#ANVATO-SEGMENT-INFO type=master\n"
            "seg1.ts\n"
            "seg2.ts\n"
            "#UPLYNK-SEGMENT 1,ad\n"
            "ad2.ts\n"
            "#UPLYNK-SEGMENT 2,segment\n"
            "seg3.ts\n");
        CHECK_EQ(media, 3);
        CHECK_EQ(ad, 2);
    }

    // ---- build_fragments ----
    {
        HlsFD fd;
        std::vector<Fragment> frags;
        CHECK(fd.build_fragments(kManifest3, "https://x/dir/v.m3u8", plain, 0, frags));
        CHECK_EQ(frags.size(), (size_t)3);
        CHECK_EQ(frags[0].url, "https://x/dir/seg1.ts");
        CHECK_EQ(frags[2].url, "https://x/dir/seg3.ts");
        CHECK_EQ(frags[0].media_sequence, 0);
        CHECK_EQ(frags[2].media_sequence, 2);
        CHECK_EQ(frags[0].frag_index, 1);
        CHECK_EQ(frags[0].decrypt_info.get_string("METHOD"), "NONE");
    }
    {
        // MEDIA-SEQUENCE offset + resume skip.
        HlsFD fd;
        std::vector<Fragment> frags;
        std::string man =
            "#EXTM3U\n#EXT-X-MEDIA-SEQUENCE:5\n#EXTINF:1,\na.ts\n#EXTINF:1,\nb.ts\n#EXTINF:1,\nc.ts\n";
        CHECK(fd.build_fragments(man, "https://x/v.m3u8", plain, 1, frags));
        CHECK_EQ(frags.size(), (size_t)2);
        CHECK_EQ(frags[0].url, "https://x/b.ts");
        CHECK_EQ(frags[0].media_sequence, 5);
        CHECK_EQ(frags[0].frag_index, 2);
    }
    {
        // MAP init segment + BYTERANGE.
        HlsFD fd;
        std::vector<Fragment> frags;
        std::string man =
            "#EXTM3U\n"
            "#EXT-X-MAP:URI=\"init.mp4\",BYTERANGE=\"720@0\"\n"
            "#EXT-X-BYTERANGE:1000@720\n"
            "#EXTINF:1,\nseg1.m4s\n"
            "#EXTINF:1,\nseg2.m4s\n";
        CHECK(fd.build_fragments(man, "https://x/v.m3u8", plain, 0, frags));
        CHECK_EQ(frags.size(), (size_t)3);
        CHECK_EQ(frags[0].url, "https://x/init.mp4");
        CHECK(frags[0].byte_range.has_value());
        CHECK_EQ(frags[0].byte_range->first, 0);
        CHECK_EQ(frags[0].byte_range->second, 720);
        CHECK_EQ(frags[1].byte_range->first, 720);
        CHECK_EQ(frags[1].byte_range->second, 1720);
        CHECK(!frags[2].byte_range.has_value());
    }
    {
        // MAP after media fragments -> error.
        HlsFD fd;
        std::vector<Fragment> frags;
        std::string man = "#EXTM3U\n#EXTINF:1,\nseg1.ts\n#EXT-X-MAP:URI=\"init.mp4\"\n";
        CHECK(!fd.build_fragments(man, "https://x/v.m3u8", plain, 0, frags));
    }
    {
        // AES-128 KEY with IV + key URI; external hls_aes overrides.
        HlsFD fd;
        std::vector<Fragment> frags;
        std::string man =
            "#EXTM3U\n"
            "#EXT-X-KEY:METHOD=AES-128,URI=\"key.bin\",IV=0x00000000000000000000000000000001\n"
            "#EXTINF:1,\nseg1.ts\n";
        CHECK(fd.build_fragments(man, "https://x/dir/v.m3u8", plain, 0, frags));
        CHECK_EQ(frags.size(), (size_t)1);
        CHECK_EQ(frags[0].decrypt_info.get_string("METHOD"), "AES-128");
        CHECK_EQ(frags[0].decrypt_info.get_string("URI"), "https://x/dir/key.bin");
        std::string iv = frags[0].decrypt_info.get_string("IV");
        CHECK_EQ(iv.size(), (size_t)16);
        CHECK_EQ((unsigned char)iv[15], 1);
        CHECK(frags[0].decrypt_info.find("KEY") != nullptr);
        CHECK(frags[0].decrypt_info.find("KEY")->is_null());
    }
    {
        // External hls_aes key/iv win over the manifest.
        HlsFD fd;
        std::vector<Fragment> frags;
        Value info2 = base_info("https://x/v.m3u8");
        info2.set("hls_aes", Value::object({{"key", Value("0x00112233445566778899aabbccddeeff")},
                                            {"iv", Value("0x2")}}));
        std::string man =
            "#EXTM3U\n#EXT-X-KEY:METHOD=AES-128,URI=\"key.bin\"\n#EXTINF:1,\nseg1.ts\n";
        CHECK(fd.build_fragments(man, "https://x/v.m3u8", info2, 0, frags));
        std::string key = frags[0].decrypt_info.get_string("KEY");
        CHECK_EQ(key.size(), (size_t)16);
        CHECK_EQ((unsigned char)key[0], 0x00);
        CHECK_EQ((unsigned char)key[15], 0xff);
        std::string iv = frags[0].decrypt_info.get_string("IV");
        CHECK_EQ(iv.size(), (size_t)16);
        CHECK_EQ((unsigned char)iv[15], 2);
    }
    {
        // DISCONTINUITY + format_index selects one variant.
        HlsFD fd;
        std::vector<Fragment> frags;
        Value info2 = base_info("https://x/v.m3u8");
        info2.set("format_index", Value(1.0));
        std::string man =
            "#EXTM3U\n#EXTINF:1,\na0.ts\n#EXT-X-DISCONTINUITY\n#EXTINF:1,\na1.ts\n"
            "#EXT-X-DISCONTINUITY\n#EXTINF:1,\na2.ts\n";
        CHECK(fd.build_fragments(man, "https://x/v.m3u8", info2, 0, frags));
        CHECK_EQ(frags.size(), (size_t)1);
        CHECK_EQ(frags[0].url, "https://x/a1.ts");
    }
    {
        // extra_param_to_segment_url appends a query.
        HlsFD fd;
        std::vector<Fragment> frags;
        Value info2 = base_info("https://x/v.m3u8");
        info2.set("extra_param_to_segment_url", Value("token=abc&x=1"));
        std::string man = "#EXTM3U\n#EXTINF:1,\nseg1.ts\n";
        CHECK(fd.build_fragments(man, "https://x/v.m3u8", info2, 0, frags));
        CHECK(frags[0].url.find("token=abc") != std::string::npos);
        CHECK(frags[0].url.find("x=1") != std::string::npos);
    }
    {
        // Ad segments are skipped in the fragment list.
        HlsFD fd;
        std::vector<Fragment> frags;
        std::string man =
            "#EXTM3U\n#ANVATO-SEGMENT-INFO type=ad\nad.ts\n"
            "#ANVATO-SEGMENT-INFO type=master\nseg1.ts\nseg2.ts\n";
        CHECK(fd.build_fragments(man, "https://x/v.m3u8", plain, 0, frags));
        CHECK_EQ(frags.size(), (size_t)2);
        CHECK_EQ(frags[0].url, "https://x/seg1.ts");
    }

    // ---- real_download: native, 3 plain segments ----
    {
        std::string dir = tmpdir("native");
        FakeOpener opener;
        opener.bodies["https://x/dir/v.m3u8"] = to_bytes(kManifest3);
        opener.bodies["https://x/dir/seg1.ts"] = to_bytes("AAAA");
        opener.bodies["https://x/dir/seg2.ts"] = to_bytes("BBBB");
        opener.bodies["https://x/dir/seg3.ts"] = to_bytes("CCCC");
        FakeRunner runner;
        HlsFD fd(YdlHooks(), Value::object({}), opener.as_opener(), runner.as_runner());
        std::string out = dir + "/out.mp4";
        CHECK(fd.real_download(out, base_info("https://x/dir/v.m3u8")));
        CHECK_EQ(read_file(out), "AAAABBBBCCCC");
    }
    {
        // Manifest from extracted info (no manifest fetch).
        std::string dir = tmpdir("embedded");
        FakeOpener opener;
        opener.bodies["https://x/dir/seg1.ts"] = to_bytes("AAAA");
        opener.bodies["https://x/dir/seg2.ts"] = to_bytes("BBBB");
        opener.bodies["https://x/dir/seg3.ts"] = to_bytes("CCCC");
        FakeRunner runner;
        HlsFD fd(YdlHooks(), Value::object({}), opener.as_opener(), runner.as_runner());
        Value info2 = base_info("https://x/dir/v.m3u8");
        info2.set("hls_media_playlist_data", Value(std::string(kManifest3)));
        std::string out = dir + "/out.mp4";
        CHECK(fd.real_download(out, info2));
        CHECK_EQ(read_file(out), "AAAABBBBCCCC");
        CHECK(opener.requested.size() == 3);  // segments only
    }
    {
        // Test mode: only the first fragment.
        std::string dir = tmpdir("testmode");
        FakeOpener opener;
        opener.bodies["https://x/dir/v.m3u8"] = to_bytes(kManifest3);
        opener.bodies["https://x/dir/seg1.ts"] = to_bytes("AAAA");
        opener.bodies["https://x/dir/seg2.ts"] = to_bytes("BBBB");
        opener.bodies["https://x/dir/seg3.ts"] = to_bytes("CCCC");
        FakeRunner runner;
        HlsFD fd(YdlHooks(), Value::object({{"test", Value(true)}}), opener.as_opener(),
                 runner.as_runner());
        std::string out = dir + "/out.mp4";
        CHECK(fd.real_download(out, base_info("https://x/dir/v.m3u8")));
        CHECK_EQ(read_file(out), "AAAA");
    }
    {
        // AES-128 end to end: key fetched, segments decrypted.
        std::string dir = tmpdir("aes");
        std::vector<uint8_t> key = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15};
        std::vector<uint8_t> iv(16, 0);
        iv[15] = 1;
        // NOTE: aes_cbc_encrypt_bytes follows Python's quirk (no extra
        // PKCS#7 block at a 16-byte multiple), so the fixture plaintext
        // is 15 bytes: pad_block adds one 0x01 byte, unpad strips it.
        std::string plain_text = "SEGMENT-DATA-01";  // 15 bytes
        auto enc1 = aes_cbc_encrypt_bytes(to_bytes(plain_text), key, iv, "pkcs7");
        std::vector<uint8_t> iv2(16, 0);
        iv2[15] = 2;
        auto enc2 = aes_cbc_encrypt_bytes(to_bytes(plain_text), key, iv2, "pkcs7");
        std::string man =
            "#EXTM3U\n"
            "#EXT-X-KEY:METHOD=AES-128,URI=\"key.bin\",IV=0x00000000000000000000000000000001\n"
            "#EXTINF:1,\nseg1.ts\n"
            "#EXT-X-KEY:METHOD=AES-128,URI=\"key.bin\",IV=0x00000000000000000000000000000002\n"
            "#EXTINF:1,\nseg2.ts\n";
        FakeOpener opener;
        opener.bodies["https://x/dir/v.m3u8"] = to_bytes(man);
        opener.bodies["https://x/dir/key.bin"] = key;
        opener.bodies["https://x/dir/seg1.ts"] = enc1;
        opener.bodies["https://x/dir/seg2.ts"] = enc2;
        FakeRunner runner;
        HlsFD fd(YdlHooks(), Value::object({}), opener.as_opener(), runner.as_runner());
        std::string out = dir + "/out.mp4";
        CHECK(fd.real_download(out, base_info("https://x/dir/v.m3u8")));
        CHECK_EQ(read_file(out), plain_text + plain_text);
    }
    {
        // DRM manifest -> false, report_error called.
        std::string dir = tmpdir("drm");
        FakeOpener opener;
        opener.bodies["https://x/dir/v.m3u8"] =
            to_bytes("#EXTM3U\n#EXT-X-KEY:METHOD=AES-128,URI=\"skd://x\"\n#EXTINF:1,\nseg1.ts\n");
        FakeRunner runner;
        bool error_reported = false;
        YdlHooks hooks;
        hooks.report_error = [&](const std::string&) { error_reported = true; };
        HlsFD fd(hooks, Value::object({}), opener.as_opener(), runner.as_runner());
        CHECK(!fd.real_download(dir + "/out.mp4", base_info("https://x/dir/v.m3u8")));
        CHECK(error_reported);
    }
    {
        // Unsupported (SAMPLE-AES) -> delegated to ffmpeg (fake).
        std::string dir = tmpdir("deleg");
        FakeOpener opener;
        opener.bodies["https://x/dir/v.m3u8"] =
            to_bytes("#EXTM3U\n#EXT-X-KEY:METHOD=SAMPLE-AES,URI=\"https://x/k\"\n#EXTINF:1,\n"
                     "seg1.ts\n");
        FakeRunner runner;
        HlsFD fd(YdlHooks(), Value::object({}), opener.as_opener(), runner.as_runner());
        std::string out = dir + "/out.mp4";
        CHECK(fd.real_download(out, base_info("https://x/dir/v.m3u8")));
        CHECK_EQ(read_file(out), "FFMPEG-OUT");
    }
    {
        // WebVTT: two fragments, cues re-timed and deduped by pack_func.
        std::string dir = tmpdir("vtt");
        std::string frag1 = "WEBVTT\n\n00:00.000 --> 00:01.000\nhello\n";
        std::string frag2 = "WEBVTT\n\n00:01.000 --> 00:02.000\nworld\n";
        std::string man =
            "#EXTM3U\n#EXTINF:1,\nseg1.vtt\n#EXTINF:1,\nseg2.vtt\n";
        FakeOpener opener;
        opener.bodies["https://x/dir/v.m3u8"] = to_bytes(man);
        opener.bodies["https://x/dir/seg1.vtt"] = to_bytes(frag1);
        opener.bodies["https://x/dir/seg2.vtt"] = to_bytes(frag2);
        FakeRunner runner;
        HlsFD fd(YdlHooks(), Value::object({}), opener.as_opener(), runner.as_runner());
        Value info2 = base_info("https://x/dir/v.m3u8");
        info2.set("ext", Value("vtt"));
        std::string out = dir + "/out.vtt";
        CHECK(fd.real_download(out, info2));
        std::string content = read_file(out);
        CHECK(content.find("hello") != std::string::npos);
        CHECK(content.find("world") != std::string::npos);
        CHECK(content.find("WEBVTT") != std::string::npos);
    }

    // ---- has_drm / can_download: exact tags/attrs, no regex ----
    {
        // Tag-like text outside a KEY tag line is not DRM.
        CHECK(!HlsFD::has_drm("#EXTM3U\n#EXTINF:1,\nseg.ts?x=#EXT-X-KEY:METHOD=AES-128,"
                              "URI=\"skd://foo\"\n"));
        CHECK(!HlsFD::has_drm("# a comment mentioning #EXT-X-FAXS-CM: here\nseg.ts\n"));
        CHECK(!HlsFD::has_drm("#EXT-X-KEY:METHOD=AES-128,URI=\"https://x/skd://y\"\n"));
        // KEYFORMAT must match exactly, not as a prefix.
        CHECK(!HlsFD::has_drm(
            "#EXT-X-KEY:METHOD=SAMPLE-AES,KEYFORMAT=\"com.microsoft.playready2\"\n"));
        CHECK(HlsFD::has_drm("#EXT-X-SESSION-KEY:METHOD=AES-128,URI=\"skd://foo\""));
        CHECK(HlsFD::has_drm(
            "#EXT-X-SESSION-KEY:METHOD=SAMPLE-AES,"
            "KEYFORMAT=\"com.apple.streamingkeydelivery\",URI=\"https://x/k\""));
        // A long line full of KEY prefixes: linear scan, no DRM.
        std::string long_line = "#EXT-X-KEY:";
        for (int i = 0; i < 2000; ++i)
            long_line += "METHOD=AES-128,URI=\"https://x/k\",";
        CHECK(!HlsFD::has_drm(long_line + "\nseg.ts\n"));
        // METHOD is exact and may appear in any attribute position.
        CHECK(!HlsFD::can_download(
            "#EXT-X-KEY:URI=\"https://x/k\",METHOD=SAMPLE-AES\nseg.ts\n", plain));
        CHECK(!HlsFD::can_download("#EXT-X-KEY:METHOD=AES-1280,URI=\"https://x/k\"\nseg.ts\n",
                                   plain));
        CHECK(!HlsFD::can_download("#EXT-X-KEY:METHOD=NONEXYZ\nseg.ts\n", plain));
        CHECK(!HlsFD::can_download("#EXT-X-KEY:URI=\"https://x/k\"\nseg.ts\n", plain));
        CHECK(HlsFD::can_download("#EXT-X-KEY:URI=\"https://x/k\",METHOD=AES-128\nseg.ts\n",
                                  plain));
    }

    // ---- build_fragments: malformed numbers/tags never throw ----
    {
        HlsFD fd;
        std::vector<Fragment> frags;
        auto build = [&](const std::string& man) {
            frags.clear();
            return fd.build_fragments(man, "https://x/v.m3u8", plain, 0, frags);
        };
        CHECK(!build("#EXTM3U\n#EXT-X-MEDIA-SEQUENCE:abc\nseg.ts\n"));
        CHECK(!build("#EXTM3U\n#EXT-X-MEDIA-SEQUENCE:-1\nseg.ts\n"));
        CHECK(!build("#EXTM3U\n#EXT-X-MEDIA-SEQUENCE:99999999999999999999999\nseg.ts\n"));
        CHECK(!build("#EXTM3U\n#EXT-X-MEDIA-SEQUENCE\nseg.ts\n"));
        CHECK(!build("#EXTM3U\n#EXT-X-MEDIA-SEQUENCE:12abc\nseg.ts\n"));
        CHECK(build("#EXTM3U\n#EXT-X-MEDIA-SEQUENCE:42\nseg.ts\n"));
        CHECK_EQ(frags[0].media_sequence, 42);
        CHECK(!build("#EXTM3U\n#EXT-X-BYTERANGE:abc@0\nseg.ts\n"));
        CHECK(!build("#EXTM3U\n#EXT-X-BYTERANGE:0@0\nseg.ts\n"));
        CHECK(!build("#EXTM3U\n#EXT-X-BYTERANGE:100@-5\nseg.ts\n"));
        CHECK(!build("#EXTM3U\n#EXT-X-BYTERANGE:5000000000000000000@5000000000000000000\nseg.ts\n"));
        CHECK(!build("#EXTM3U\n#EXT-X-BYTERANGE\nseg.ts\n"));
        CHECK(!build("#EXTM3U\n#EXT-X-BYTERANGE:10@20@30\nseg.ts\n"));
        CHECK(!build("#EXTM3U\n#EXT-X-MAP\nseg.ts\n"));
        CHECK(!build("#EXTM3U\n#EXT-X-MAP:URI=\"init.mp4\",BYTERANGE=\"xyz\"\nseg.ts\n"));
        CHECK(!build("#EXTM3U\n#EXT-X-MAP:BYTERANGE=\"720@0\"\nseg.ts\n"));  // no URI
        // Bare KEY tag: no crash (can_download rejects it upstream).
        CHECK(build("#EXTM3U\n#EXT-X-KEY\nseg.ts\n"));
        CHECK_EQ(frags.size(), (size_t)1);
        // IV: non-hex / over-long rejected; missing 0x prefix is
        // parsed as hex, not silently truncated by two chars.
        CHECK(!build("#EXTM3U\n#EXT-X-KEY:METHOD=AES-128,URI=\"key.bin\",IV=0xzzzz\nseg.ts\n"));
        CHECK(!build("#EXTM3U\n#EXT-X-KEY:METHOD=AES-128,URI=\"key.bin\","
                     "IV=0x0000000000000000000000000000000001\nseg.ts\n"));
        CHECK(build("#EXTM3U\n#EXT-X-KEY:METHOD=AES-128,URI=\"key.bin\","
                    "IV=00000000000000000000000000000001\nseg.ts\n"));
        CHECK_EQ((unsigned char)frags[0].decrypt_info.get_string("IV")[15], 1);
        CHECK(!build("#EXTM3U\n#EXT-X-KEY:METHOD=AES-128\nseg.ts\n"));  // no key URI
        // DISCONTINUITY-SEQUENCE is not DISCONTINUITY.
        Value info2 = base_info("https://x/v.m3u8");
        info2.set("format_index", Value(0.0));
        frags.clear();
        CHECK(fd.build_fragments(
            "#EXTM3U\n#EXT-X-DISCONTINUITY-SEQUENCE:3\n#EXTINF:1,\nseg.ts\n",
            "https://x/v.m3u8", info2, 0, frags));
        CHECK_EQ(frags.size(), (size_t)1);
    }

    // ---- build_fragments: http(s)-only segment/key/map URLs ----
    {
        HlsFD fd;
        std::vector<Fragment> frags;
        auto build = [&](const std::string& man) {
            frags.clear();
            return fd.build_fragments(man, "https://x/dir/v.m3u8", plain, 0, frags);
        };
        CHECK(!build("#EXTM3U\n#EXTINF:1,\nfile:///etc/passwd\n"));
        CHECK(!build("#EXTM3U\n#EXTINF:1,\nftp://x/seg.ts\n"));
        CHECK(!build("#EXTM3U\n#EXTINF:1,\ndata:video/mp2t;base64,AAAA\n"));
        CHECK(!build("#EXTM3U\n#EXTINF:1,\njavascript:alert(1)\n"));
        CHECK(!build("#EXTM3U\n#EXTINF:1,\nhttps://x/a b.ts\n"));
        CHECK(!build("#EXTM3U\n#EXTINF:1,\nhttp:///seg.ts\n"));
        CHECK(build("#EXTM3U\n#EXTINF:1,\n//cdn.example/seg.ts\n"));
        CHECK_EQ(frags[0].url, "https://cdn.example/seg.ts");
        CHECK(build("#EXTM3U\n#EXTINF:1,\nhttp://x/seg.ts\n"));
        CHECK(!build("#EXTM3U\n#EXT-X-KEY:METHOD=AES-128,URI=\"file:///etc/key\"\nseg.ts\n"));
        CHECK(!build("#EXTM3U\n#EXT-X-KEY:METHOD=AES-128,URI=\"data:,AAAA\"\nseg.ts\n"));
        CHECK(!build("#EXTM3U\n#EXT-X-MAP:URI=\"file:///etc/init.mp4\"\nseg.ts\n"));
        CHECK(!build("#EXTM3U\n#EXT-X-MAP:URI=\"ftp://x/init.mp4\"\nseg.ts\n"));
        // A file:// manifest base makes relative segments file://.
        frags.clear();
        CHECK(!fd.build_fragments("#EXTM3U\n#EXTINF:1,\nseg.ts\n", "file:///tmp/v.m3u8",
                                  plain, 0, frags));
    }

    // ---- external hls_aes: bad hex / over-long IV are errors ----
    {
        HlsFD fd;
        std::vector<Fragment> frags;
        std::string man =
            "#EXTM3U\n#EXT-X-KEY:METHOD=AES-128,URI=\"key.bin\"\n#EXTINF:1,\nseg1.ts\n";
        Value bad_key = base_info("https://x/v.m3u8");
        bad_key.set("hls_aes", Value::object({{"key", Value("0xzzzz")}}));
        CHECK_THROWS(fd.build_fragments(man, "https://x/v.m3u8", bad_key, 0, frags));
        Value long_iv = base_info("https://x/v.m3u8");
        long_iv.set("hls_aes",
                    Value::object({{"iv", Value("0x0000000000000000000000000000000001")}}));
        CHECK_THROWS(fd.build_fragments(man, "https://x/v.m3u8", long_iv, 0, frags));
    }

    // ---- manifest Content-Type gate + size cap ----
    {
        std::string dir = tmpdir("ctgate");
        FakeOpener opener;
        opener.bodies["https://x/dir/v.m3u8"] = to_bytes(kManifest3);
        opener.content_types["https://x/dir/v.m3u8"] = "text/html";
        FakeRunner runner;
        HlsFD fd(YdlHooks(), Value::object({}), opener.as_opener(),
                 runner.as_runner());
        // Valid playlist body, HTML Content-Type: refused
        // before any segment fetch.
        CHECK(!fd.real_download(dir + "/out.mp4",
                                base_info("https://x/dir/v.m3u8")));
        CHECK_EQ(opener.requested.size(), 1u);
    }
    {
        std::string dir = tmpdir("oversize");
        FakeOpener opener;
        FakeRunner runner;
        HlsFD fd(YdlHooks(), Value::object({}), opener.as_opener(),
                 runner.as_runner());
        Value info2 = base_info("https://x/dir/v.m3u8");
        info2.set("hls_media_playlist_data",
                  Value(std::string((32u << 20) + 1, 'x')));
        CHECK(!fd.real_download(dir + "/out.mp4", info2));
        CHECK(opener.requested.empty());
    }
    // ---- duplicate key attributes / KEYFORMAT judgment ----
    {
        // A benign second URI/KEYFORMAT must not hide a DRM
        // first occurrence (upstream regex sees the first).
        CHECK(HlsFD::has_drm(
            "#EXT-X-KEY:METHOD=AES-128,URI=\"skd://x\","
            "URI=\"https://x/k\"\nseg.ts\n"));
        CHECK(HlsFD::has_drm(
            "#EXT-X-SESSION-KEY:METHOD=AES-128,URI=\"skd://x\","
            "URI=\"https://x/k\"\nseg.ts\n"));
        CHECK(HlsFD::has_drm(
            "#EXT-X-KEY:METHOD=SAMPLE-AES,"
            "KEYFORMAT=\"com.apple.streamingkeydelivery\","
            "KEYFORMAT=\"identity\",URI=\"https://x/k\"\nseg.ts\n"));
        // A bad METHOD in either duplicate position fails
        // closed (upstream only catches the first position).
        CHECK(!HlsFD::can_download(
            "#EXT-X-KEY:METHOD=SAMPLE-AES,METHOD=AES-128,"
            "URI=\"https://x/k\"\nseg.ts\n", plain));
        CHECK(!HlsFD::can_download(
            "#EXT-X-KEY:METHOD=AES-128,METHOD=SAMPLE-AES,"
            "URI=\"https://x/k\"\nseg.ts\n", plain));
        CHECK(HlsFD::can_download(
            "#EXT-X-KEY:METHOD=AES-128,METHOD=AES-128,"
            "URI=\"https://x/k\"\nseg.ts\n", plain));
        // Non-identity KEYFORMAT: the key is not a raw AES-128
        // key, so delegate; identity is fine.  Unknown
        // keyformat is not by itself has_drm (upstream parity).
        CHECK(!HlsFD::has_drm(
            "#EXT-X-KEY:METHOD=AES-128,"
            "KEYFORMAT=\"com.example.drm\",URI=\"https://x/k\"\n"
            "seg.ts\n"));
        CHECK(!HlsFD::can_download(
            "#EXT-X-KEY:METHOD=AES-128,"
            "KEYFORMAT=\"com.example.drm\",URI=\"https://x/k\"\n"
            "seg.ts\n", plain));
        CHECK(HlsFD::can_download(
            "#EXT-X-KEY:METHOD=AES-128,KEYFORMAT=\"identity\","
            "URI=\"https://x/k\"\nseg.ts\n", plain));
        // SESSION-KEY in a media playlist is judged, not ignored.
        CHECK(!HlsFD::can_download(
            "#EXT-X-SESSION-KEY:METHOD=SAMPLE-AES,"
            "URI=\"https://x/k\"\nseg.ts\n", plain));
        CHECK(HlsFD::can_download(
            "#EXT-X-SESSION-KEY:METHOD=AES-128,"
            "URI=\"https://x/k\"\nseg.ts\n", plain));
    }

    // ---- build_fragments: relative-URL fast join equivalence ----
    // Plain relative segments take a prefix-concatenation fast
    // path; everything else must keep the general urljoin result.
    {
        HlsFD fd;
        std::vector<Fragment> frags;
        auto build1 = [&](const std::string& seg,
                          const std::string& man_url =
                              "https://cdn.example.com/vod/movie/index.m3u8",
                          const Value* info = nullptr) {
            frags.clear();
            bool ok = fd.build_fragments(
                "#EXTM3U\n#EXTINF:6,\n" + seg + "\n", man_url,
                info ? *info : plain, 0,
                frags);
            return ok && frags.size() == 1 ? frags[0].url
                                           : std::string("<fail>");
        };
        const std::string dir = "https://cdn.example.com/vod/movie/";
        CHECK_EQ(build1("seg000001.ts"), dir + "seg000001.ts");
        CHECK_EQ(build1("sub/seg.ts"), dir + "sub/seg.ts");
        CHECK_EQ(build1("seg.ts?token=abc&exp=123"),
                 dir + "seg.ts?token=abc&exp=123");
        CHECK_EQ(build1("seg.ts?"), dir + "seg.ts");  // empty query dropped
        CHECK_EQ(build1("seg.ts?a=/b:c"), dir + "seg.ts?a=/b:c");
        // General-path shapes keep urljoin semantics.
        CHECK_EQ(build1("../seg.ts"), "https://cdn.example.com/vod/seg.ts");
        CHECK_EQ(build1("./seg.ts"), dir + "seg.ts");
        CHECK_EQ(build1("a//b.ts"), dir + "a/b.ts");
        CHECK_EQ(build1("a/./b.ts"), dir + "a/b.ts");
        CHECK_EQ(build1("/abs/seg.ts"), "https://cdn.example.com/abs/seg.ts");
        CHECK_EQ(build1("//other.example/seg.ts"),
                 "https://other.example/seg.ts");
        CHECK_EQ(build1("https://other.example/a/seg.ts?x=1"),
                 "https://other.example/a/seg.ts?x=1");
        CHECK_EQ(build1("HTTP://other.example/seg.ts"),
                 "HTTP://other.example/seg.ts");
        CHECK_EQ(build1("https://other.example/seg.ts", "file:///tmp/v.m3u8"),
                 "https://other.example/seg.ts");
        CHECK_EQ(build1("seg.ts;params"), dir + "seg.ts;params");
        CHECK_EQ(build1("seg.ts#frag"), dir + "seg.ts#frag");
        // ':' before any '/' is a scheme to urlparse: not joined.
        CHECK_EQ(build1("seg.ts?a=b:c"), "<fail>");
        CHECK_EQ(build1("a:b.ts"), "<fail>");
        // Tab is stripped by urlparse, so this joins as seg1.ts.
        CHECK_EQ(build1("seg\t1.ts"), dir + "seg1.ts");
        // Base without a directory / with a query of its own.
        CHECK_EQ(build1("seg.ts", "https://cdn.example.com/index.m3u8"),
                 "https://cdn.example.com/seg.ts");
        CHECK_EQ(build1("seg.ts",
                        "https://cdn.example.com/vod/index.m3u8?token=x"),
                 "https://cdn.example.com/vod/seg.ts");
        // Extra segment query: appended fast when the segment has
        // no query, merged by the general path when it has one.
        Value extra = base_info("https://cdn.example.com/vod/index.m3u8");
        extra.set("extra_param_to_segment_url", Value("token=abc&exp=9"));
        CHECK_EQ(build1("seg.ts", "https://cdn.example.com/vod/index.m3u8",
                        &extra),
                 "https://cdn.example.com/vod/seg.ts?exp=9&token=abc");
        CHECK_EQ(build1("seg.ts?token=old",
                        "https://cdn.example.com/vod/index.m3u8", &extra),
                 "https://cdn.example.com/vod/seg.ts?token=abc&exp=9");
        // Many fragments: indices, sequences and URLs stay exact.
        std::string man = "#EXTM3U\n#EXT-X-TARGETDURATION:6\n"
                          "#EXT-X-MEDIA-SEQUENCE:100\n";
        for (int i = 0; i < 20000; ++i)
            man += "#EXTINF:6,\nseg" + std::to_string(i) + ".ts\n";
        frags.clear();
        CHECK(fd.build_fragments(
            man, "https://cdn.example.com/vod/index.m3u8", plain, 0, frags));
        CHECK_EQ(frags.size(), (size_t)20000);
        CHECK_EQ(frags.front().url, "https://cdn.example.com/vod/seg0.ts");
        CHECK_EQ(frags.back().url,
                 "https://cdn.example.com/vod/seg19999.ts");
        CHECK_EQ(frags.back().frag_index, 20000);
        CHECK_EQ(frags.back().media_sequence, 100 + 19999);
        auto counts = HlsFD::count_fragments(man);
        CHECK_EQ(counts.first, 20000);
        CHECK_EQ(counts.second, 0);
        CHECK(HlsFD::can_download(man, plain));
        CHECK(!HlsFD::has_drm(man));
    }

    return test_finish("downloader_hls");
}
