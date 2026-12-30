// Tests for src/cli.{hpp,cpp} + src/http_fetcher.hpp helpers.
// Fixture fetchers only; no real site is contacted.
#include "cli.hpp"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <mutex>
#include <sstream>
#include <thread>

#if defined(__unix__) || defined(__APPLE__)
#include <arpa/inet.h>
#include <csignal>
#include <netinet/in.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

#include "http_fetcher.hpp"
#include "process_runner.hpp"
#include "utils_networking.hpp"
#include "test_common.hpp"

using namespace ytdlp;

namespace {

Value fmt(const std::string& id, const std::string& ext, double height,
          const std::string& vcodec, const std::string& acodec,
          double tbr = 0) {
    Value f = Value::object({});
    f.set("format_id", Value(id));
    f.set("ext", Value(ext));
    f.set("url", Value("https://cdn.example.com/" + id + "." + ext));
    if (height > 0) {
        f.set("height", Value(height));
        f.set("width", Value(height * 16 / 9));
    }
    if (!vcodec.empty()) f.set("vcodec", Value(vcodec));
    if (!acodec.empty()) f.set("acodec", Value(acodec));
    if (tbr > 0) f.set("tbr", Value(tbr));
    return f;
}

std::vector<Value> sample_formats() {
    return {
        fmt("18", "mp4", 360, "avc1", "mp4a", 500),
        fmt("22", "mp4", 720, "avc1", "mp4a", 1500),
        fmt("137", "mp4", 1080, "avc1", "none", 4000),
        fmt("140", "m4a", 0, "none", "mp4a", 128),
        fmt("248", "webm", 1080, "vp9", "none", 2500),
    };
}

CliDeps fixture_deps() {
    CliDeps deps;
    deps.fetch = [](const FetchRequest& req) -> std::optional<FetchResult> {
        if (req.url == "https://example.com/video.mp4")
            return FetchResult{"<html></html>", req.url};
        if (req.url == "https://example.com/stream.m3u8")
            return FetchResult{
                "#EXTM3U\n#EXT-X-VERSION:3\n#EXT-X-TARGETDURATION:4\n"
                "#EXTINF:4.0,\nseg1.ts\n#EXTINF:4.0,\nseg2.ts\n"
                "#EXT-X-ENDLIST\n",
                req.url};
        return std::nullopt;
    };
    deps.download_file = [](const std::string&,
                            const std::map<std::string, std::string>&,
                            const std::string& path,
                            const std::function<void(std::int64_t,
                                                     std::int64_t)>& progress) {
        std::ofstream fp(path, std::ios::binary);
        fp << "FAKEMP4DATA";
        fp.close();
        if (progress) progress(11, 11);
        return std::optional<std::int64_t>(11);
    };
    deps.get_bytes = [](const std::string& url,
                        const std::map<std::string, std::string>&)
        -> std::optional<std::string> {
        if (url == "https://example.com/stream.m3u8")
            return std::string(
                "#EXTM3U\n#EXT-X-TARGETDURATION:4\n#EXTINF:4.0,\nseg1.ts\n"
                "#EXTINF:4.0,\nseg2.ts\n#EXT-X-ENDLIST\n");
        if (url == "https://example.com/seg1.ts") return std::string("SEG1");
        if (url == "https://example.com/seg2.ts") return std::string("SEG2");
        return std::nullopt;
    };
    return deps;
}

std::string read_file(const std::string& path) {
    std::ifstream fp(path, std::ios::binary);
    std::ostringstream ss;
    ss << fp.rdbuf();
    return ss.str();
}

}  // namespace

int main() {
#if defined(__unix__) || defined(__APPLE__)
    // ---- curl CLI fallback runs through the shared runner ----
    // A fake curl first in PATH records its stdin: a GET must
    // see /dev/null (immediate EOF, never the terminal), a
    // POST must see exactly the body.
    {
        namespace fs = std::filesystem;
        fs::path dir = fs::temp_directory_path() / "ytdlp_fake_curl_test";
        std::error_code ec;
        fs::remove_all(dir, ec);
        fs::create_directories(dir);
        {
            std::ofstream script(dir / "curl");
            script << "#!/bin/sh\n"
                      "hdr= out= trailer=\n"
                      "while [ $# -gt 0 ]; do\n"
                      "  case \"$1\" in\n"
                      "    -D) hdr=$2; shift 2;;\n"
                      "    -o) out=$2; shift 2;;\n"
                      "    -w) trailer=1; shift 2;;\n"
                      "    --data-binary) shift 2;;\n"
                      "    -H|--proto|--proto-redir|--cacert|--max-time|"
                      "--connect-timeout|--speed-limit|--speed-time)"
                      " shift 2;;\n"
                      "    --) shift; break;;\n"
                      "    *) shift;;\n"
                      "  esac\n"
                      "done\n"
                      "cat > \"$FAKE_CURL_STDIN\"\n"
                      "printf 'HTTP/1.1 200 OK\\r\\n\\r\\n' > \"$hdr\"\n"
                      "if [ -n \"$out\" ]; then printf 'body' > \"$out\";"
                      " else printf 'body'; fi\n"
                      "if [ -n \"$trailer\" ]; then"
                      " printf '200\\nhttps://example.com/\\n'; fi\n";
        }
        fs::permissions(dir / "curl", fs::perms::owner_all,
                        fs::perm_options::replace, ec);
        std::string record = (dir / "stdin.bin").string();
        const char* old_path = std::getenv("PATH");
        std::string saved_path = old_path ? old_path : "";
        setenv("FAKE_CURL_STDIN", record.c_str(), 1);
        setenv("PATH", (dir.string() + ":" + saved_path).c_str(), 1);
        setenv("YTDLP_CPP_FORCE_CURL_CLI", "1", 1);
        // In a forked child: the libcurl-vs-CLI choice is
        // cached process-wide, and forcing CLI here must not
        // change the backend for the rest of this test binary
        // (the hedging tests need libcurl).
        auto run_fetch = [&](bool post) {
            pid_t pid = ::fork();
            if (pid == 0) {
                auto fetcher = make_http_fetcher();
                FetchRequest req;
                req.url = "https://example.com/";
                if (post) req.data = "payload";
                auto got = fetcher(req);
                ::_exit(got && got->content == "body" ? 0 : 1);
            }
            int status = 0;
            while (::waitpid(pid, &status, 0) < 0 && errno == EINTR) {
            }
            return WIFEXITED(status) && WEXITSTATUS(status) == 0;
        };
        auto t0 = std::chrono::steady_clock::now();
        CHECK(run_fetch(false));
        double secs = std::chrono::duration<double>(
                          std::chrono::steady_clock::now() - t0)
                          .count();
        CHECK(secs < 5.0);
        CHECK_EQ(read_file(record), "");
        CHECK(run_fetch(true));
        CHECK_EQ(read_file(record), "payload");
        unsetenv("YTDLP_CPP_FORCE_CURL_CLI");
        unsetenv("FAKE_CURL_STDIN");
        setenv("PATH", saved_path.c_str(), 1);
        fs::remove_all(dir, ec);
    }
#endif
    // ---- argument parsing ----
    {
        auto r = parse_cli_args({"-F", "https://example.com/v"});
        CHECK(r.options && r.options->list_formats);
        CHECK_EQ(r.options->urls.size(), 1u);
    }
    {
        auto r = parse_cli_args({"-jF", "--format=best[height<=720]",
                                 "-o", "%(title)s.%(ext)s",
                                 "https://a.example/1", "https://b.example/2"});
        CHECK(r.options && r.options->dump_json && r.options->list_formats);
        CHECK_EQ(r.options->format_spec, "best[height<=720]");
        CHECK_EQ(r.options->output_template, "%(title)s.%(ext)s");
        CHECK_EQ(r.options->urls.size(), 2u);
    }
    {
        auto r = parse_cli_args({"-f137", "-oout.mp4", "https://a.example/"});
        CHECK(r.options);
        CHECK_EQ(r.options->format_spec, "137");
        CHECK_EQ(r.options->output_template, "out.mp4");
    }
    {
        auto r = parse_cli_args({"-x", "--audio-format", "mp3",
                                 "https://a.example/"});
        CHECK(r.options && r.options->extract_audio &&
              r.options->audio_format == "mp3");
        auto r2 = parse_cli_args({"--audio-format=wav",
                                  "https://a.example/"});
        CHECK(r2.options && r2.options->extract_audio &&
              r2.options->audio_format == "wav");
    }
    {
        // --max-filesize: yt-dlp parse_bytes semantics (1024-based
        // suffixes), wired into CliOptions; garbage is an error,
        // never a silently ignored limit.
        auto r = parse_cli_args({"--max-filesize", "50k",
                                 "https://a.example/"});
        CHECK(r.options && r.options->max_filesize &&
              *r.options->max_filesize == 50 * 1024);
        auto r2 = parse_cli_args({"--max-filesize=44.6M",
                                  "https://a.example/"});
        CHECK(r2.options && r2.options->max_filesize &&
              *r2.options->max_filesize == 46766490);
        auto r3 = parse_cli_args({"--max-filesize", "12345",
                                  "https://a.example/"});
        CHECK(r3.options && r3.options->max_filesize &&
              *r3.options->max_filesize == 12345);
        CHECK(!parse_cli_args({"--max-filesize", "lots",
                               "https://a.example/"}).options);
        CHECK(!parse_cli_args({"--max-filesize", "-5",
                               "https://a.example/"}).options);
        CHECK(!parse_cli_args({"--max-filesize"}).options);
        auto r4 = parse_cli_args({"https://a.example/"});
        CHECK(r4.options && !r4.options->max_filesize);
        // --download-sections values are regex/time-ranges, not
        // numbers; they must not fall into the sleep parser.
        auto r5 = parse_cli_args({"--download-sections", "*10:15-inf",
                                  "--download-sections", "intro",
                                  "https://a.example/"});
        CHECK(r5.options &&
              r5.options->download_sections.size() == 2 &&
              r5.options->download_sections[0] == "*10:15-inf");
        auto r6 = parse_cli_args({"--sleep-requests", "0.75",
                                  "--console-title",
                                  "--progress-with-newline",
                                  "--no-continue",
                                  "https://a.example/"});
        CHECK(r6.options &&
              r6.options->sleep_interval_requests == 0.75 &&
              r6.options->consoletitle &&
              r6.options->progress_with_newline &&
              !r6.options->continue_dl);
        CHECK(!parse_cli_args({"--sleep-requests", "inf", "u"}).options);
        CHECK(!parse_cli_args({"--socket-timeout", "1e100", "u"}).options);
        CHECK(!parse_cli_args({"--sleep-requests", "soon",
                               "https://a.example/"}).options);
        auto r7 = parse_cli_args({"--add-metadata", "--add-chapters",
                                  "--embed-info-json",
                                  "--split-chapters",
                                  "--audio-quality", "0",
                                  "--remux-video", "mp4",
                                  "--concat-playlist", "always",
                                  "https://a.example/"});
        CHECK(r7.options && r7.options->add_metadata &&
              r7.options->add_chapters &&
              r7.options->embed_info_json &&
              r7.options->split_chapters &&
              r7.options->audio_quality == "0" &&
              r7.options->remux_video == "mp4" &&
              r7.options->concat_playlist == "always");
        auto r8 = parse_cli_args({"--sponsorblock-mark", "all",
                                  "--parse-metadata", "title:%(artist)s",
                                  "--break-match-filters", "!is_live",
                                  "--print-traffic",
                                  "https://a.example/"});
        CHECK(r8.options &&
              r8.options->sponsorblock_mark.size() == 1 &&
              r8.options->parse_metadata.size() == 1 &&
              r8.options->break_match_filters.size() == 1 &&
              r8.options->debug_printtraffic);
        auto r9 = parse_cli_args({"--ap-list-mso", "--rm-cache-dir",
                                  "--list-impersonate-targets",
                                  "--extractor-descriptions",
                                  "--no-check-certificates",
                                  "https://a.example/"});
        CHECK(r9.options && r9.options->ap_list_mso &&
              r9.options->rm_cachedir &&
              r9.options->list_impersonate_targets &&
              r9.options->list_extractor_descriptions &&
              r9.options->no_check_certificate);
    }
    {
        // parse_url_authority fail-closed on over-long labels:
        // an IDN label whose punycode form exceeds 63 bytes used
        // to throw out of idna_encode into cookie/origin checks.
        bool threw = false;
        UrlAuthority a;
        try {
            a = parse_url_authority(
                "https://" + std::string(100, 'a') +
                "\xE3\x81\x82.example/");  // 100 a's + one IDN char
        } catch (...) {
            threw = true;
        }
        CHECK(!threw);
        CHECK(!a.valid);
        // ASCII label over 63 bytes, and host over 253 bytes.
        CHECK(!parse_url_authority("https://" + std::string(64, 'a') +
                                   ".example/")
                   .valid);
        CHECK(parse_url_authority("https://" + std::string(63, 'a') +
                                  ".example/")
                  .valid);
        // A normal IDN host still normalizes to punycode.
        UrlAuthority idn = parse_url_authority(
            "https://\xE4\xBE\x8B\xE3\x81\x88.example/");
        CHECK(idn.valid);
        CHECK(idn.host.rfind("xn--", 0) == 0);
    }
    CHECK(!parse_cli_args({"--nope", "https://a.example/"}).options);
    CHECK(!parse_cli_args({"-Z", "https://a.example/"}).options);
    CHECK(!parse_cli_args({"-f"}).options);
    CHECK(!parse_cli_args({"--format"}).options);
    {
        auto r = parse_cli_args({"--", "-not-an-option"});
        CHECK(r.options && r.options->urls.size() == 1);
        CHECK_EQ(r.options->urls[0], "-not-an-option");
    }

    // ---- output template ----
    {
        Value info = Value::object({{"title", Value("Hello: World?")},
                                    {"id", Value("abc123")},
                                    {"uploader", Value("someone")}});
        Value format = fmt("22", "mp4", 720, "avc1", "mp4a");
        CHECK_EQ(expand_output_template("%(title)s [%(id)s].%(ext)s", info, format),
                 "Hello: World? [abc123].mp4");
        CHECK_EQ(expand_output_template("%(uploader)s/%(height)04d", info, format),
                 "someone/0720");
        CHECK_EQ(expand_output_template("%(missing)s", info, format), "NA");
        CHECK_EQ(expand_output_template("100%% %(id)s", info, format), "100% abc123");
        CHECK_EQ(expand_output_template("%(title).5s", info, format), "Hello");
        CHECK_EQ(sanitize_filename_component("a/b:c*d?e\"f<g>h|i"), "a_b_c_d_e_f_g_h_i");
        CHECK_EQ(sanitize_filename_component("name...  "), "name");
        CHECK_EQ(sanitize_filename_component(".."), "_");
        CHECK_EQ(sanitize_filename_component("CON"), "_CON");
        CHECK_EQ(sanitize_filename_component("con.txt"), "_con.txt");
        CHECK_EQ(sanitize_filename_component("CONIN$"), "_CONIN$");
        CHECK_EQ(sanitize_filename_component("conout$.txt"), "_conout$.txt");
        CHECK_EQ(sanitize_filename_component("CON .txt"), "_CON .txt");
        // NTFS alternate data stream + control bytes.
        CHECK_EQ(sanitize_filename_component("file.txt:evil"),
                 "file.txt_evil");
        CHECK_EQ(sanitize_filename_component(std::string("a\x01\x1f\x7f" "b")),
                 "a___b");
        // Metadata separators are neutralized at expansion time:
        // a hostile title cannot create directory structure.
        Value evil = Value::object(
            {{"title", Value("../../etc/passwd")}, {"id", Value("x")}});
        CHECK_EQ(expand_output_template("%(title)s.%(ext)s", evil, format),
                 ".._.._etc_passwd.mp4");
        evil.set("title", Value("..\\..\\evil"));
        CHECK_EQ(expand_output_template("%(title)s.%(ext)s", evil, format),
                 ".._.._evil.mp4");
        evil.set("title", Value(".."));
        CHECK_EQ(expand_output_template("%(title)s/%(id)s", evil, format),
                 "_/x");
        evil.set("title", Value("/abs/path"));
        CHECK_EQ(expand_output_template("%(title)s", evil, format),
                 "_abs_path");
        // Template width/precision DoS: capped, no overflow.
        CHECK_EQ(expand_output_template("%(id)99999999s", info, format).size(),
                 1024u);
        CHECK_EQ(expand_output_template("%(id)99999999999999999999999d",
                                        info, format)
                     .size(),
                 1024u);
        CHECK_EQ(expand_output_template("%(title).999999999s", info, format),
                 "Hello: World?");
        // Protocol inference is case-insensitive.
        Value upper = Value::object(
            {{"url", Value("HTTP://example.com/v.mp4")}});
        CHECK_EQ(format_protocol(upper), "http");
        upper.set("url", Value("HtTpS://example.com/v.M3U8"));
        CHECK_EQ(format_protocol(upper), "m3u8_native");
    }

    // ---- format selection ----
    {
        auto formats = sample_formats();
        std::string err;
        // best = best muxed (720p), not video-only 1080p.
        CHECK_EQ(select_format(formats, "", &err)->get_string("format_id"), "22");
        CHECK_EQ(select_format(formats, "best")->get_string("format_id"), "22");
        CHECK_EQ(select_format(formats, "worst")->get_string("format_id"), "18");
        CHECK_EQ(select_format(formats, "bestvideo")->get_string("format_id"), "137");
        CHECK_EQ(select_format(formats, "bestaudio")->get_string("format_id"), "140");
        CHECK_EQ(select_format(formats, "137")->get_string("format_id"), "137");
        CHECK_EQ(select_format(formats, "webm")->get_string("format_id"), "248");
        CHECK_EQ(select_format(formats, "best[height<=360]")->get_string("format_id"), "18");
        CHECK_EQ(select_format(formats, "best[ext=webm]")->get_string("format_id"), "248");
        CHECK_EQ(select_format(formats, "999/best")->get_string("format_id"), "22");
        CHECK(!select_format(formats, "999", &err));
        CHECK(!err.empty());
        CHECK(!select_format(formats, "137+140", &err));  // merge unsupported
        CHECK(!select_format({}, "best", &err));
    }
    {
        // bestaudio: YouTube 251 (opus 48 kHz, ~128k average)
        // beats 140 (mp4a 44.1 kHz, ~129k average) like upstream,
        // even though plain tbr is 1k higher for 140.
        Value a140 = fmt("140", "m4a", 0, "none", "mp4a.40.2", 129);
        a140.set("asr", Value(44100));
        a140.set("quality", Value(3));
        Value a251 = fmt("251", "webm", 0, "none", "opus", 128);
        a251.set("asr", Value(48000));
        a251.set("quality", Value(3));
        CHECK_EQ(select_format({a140, a251}, "bestaudio")
                     ->get_string("format_id"),
                 "251");
        // ...but a much higher-bitrate AAC still beats low opus,
        // and a higher quality tier beats codec preference.
        Value opus_low = fmt("250", "webm", 0, "none", "opus", 64);
        Value aac_high = fmt("141", "m4a", 0, "none", "mp4a.40.2", 256);
        CHECK_EQ(select_format({opus_low, aac_high}, "bestaudio")
                     ->get_string("format_id"),
                 "141");
        Value opus_med = fmt("251", "webm", 0, "none", "opus", 128);
        opus_med.set("quality", Value(3));
        Value aac_hq = fmt("141", "m4a", 0, "none", "mp4a.40.2", 256);
        aac_hq.set("quality", Value(4));
        CHECK_EQ(select_format({opus_med, aac_hq}, "bestaudio")
                     ->get_string("format_id"),
                 "141");
    }
    {
        // info without formats but with url -> synthesized format.
        Value info = Value::object(
            {{"id", Value("x")}, {"url", Value("https://cdn.example.com/a.webm")}});
        auto formats = info_formats(info);
        CHECK_EQ(formats.size(), 1u);
        CHECK_EQ(formats[0].get_string("ext"), "webm");
        CHECK_EQ(format_protocol(formats[0]), "https");
        Value hls = fmt("h", "mp4", 720, "avc1", "mp4a");
        hls.set("url", Value("https://cdn.example.com/x.m3u8?token=1"));
        CHECK_EQ(format_protocol(hls), "m3u8_native");
    }

    // ---- HTTP helpers ----
    CHECK_EQ(url_encode_component("a b&c=d"), "a%20b%26c%3Dd");
    CHECK_EQ(build_url_with_query("https://e.com/p?x=1", {{"q", "a b"}}),
             "https://e.com/p?x=1&q=a%20b");
    CHECK_EQ(build_url_with_query("https://e.com/p", {}), "https://e.com/p");
    CHECK_EQ(resolve_url("https://e.com/a/b/list.m3u8", "seg1.ts"),
             "https://e.com/a/b/seg1.ts");
    CHECK_EQ(resolve_url("https://e.com/a/b/list.m3u8", "../seg1.ts"),
             "https://e.com/a/seg1.ts");
    CHECK_EQ(resolve_url("https://e.com/a/b/list.m3u8", "/x/seg1.ts"),
             "https://e.com/x/seg1.ts");
    CHECK_EQ(resolve_url("https://e.com/a/list.m3u8", "//cdn.e.com/s.ts"),
             "https://cdn.e.com/s.ts");
    CHECK_EQ(resolve_url("https://e.com/a/list.m3u8", "https://o.com/s.ts"),
             "https://o.com/s.ts");

    // ---- HLS playlist parsing ----
    {
        auto pl = parse_hls_playlist(
            "#EXTM3U\n#EXT-X-STREAM-INF:BANDWIDTH=800000,RESOLUTION=640x360\n"
            "low.m3u8\n#EXT-X-STREAM-INF:BANDWIDTH=2000000,RESOLUTION=1280x720\n"
            "hi.m3u8\n",
            "https://e.com/master.m3u8");
        CHECK(pl.is_master);
        CHECK_EQ(pl.variants.size(), 2u);
        CHECK_EQ(pl.variants[1].height, 720);
        CHECK_EQ(pl.variants[1].url, "https://e.com/hi.m3u8");
    }
    {
        auto pl = parse_hls_playlist(
            "#EXTM3U\n#EXT-X-MEDIA-SEQUENCE:42\n"
            "#EXT-X-KEY:METHOD=AES-128,URI=\"key.bin\",IV=0x1234\n"
            "#EXTINF:4,\na.ts\n#EXTINF:4,\nb.ts\n#EXT-X-ENDLIST\n",
            "https://e.com/v/list.m3u8");
        CHECK(!pl.is_master && pl.ended);
        CHECK_EQ(pl.segments.size(), 2u);
        CHECK_EQ(pl.segments[0].url, "https://e.com/v/a.ts");
        CHECK_EQ(pl.key_method, "AES-128");
        CHECK(pl.key_url && *pl.key_url == "https://e.com/v/key.bin");
        CHECK_EQ(pl.media_sequence, 42);
    }

    // ---- run_cli end to end (fixtures) ----
    namespace fs = std::filesystem;
    fs::path tmp = fs::temp_directory_path() / "ytdlp-cpp-test-cli";

    // ---- stream backpressure: slow head chunk ----
#if defined(__unix__) || defined(__APPLE__)
    {
        // Range server where offset 0 stalls; every later chunk is
        // instant. With a 2 MiB stream buffer limit the workers
        // must stop claiming/fetching far-ahead chunks while the
        // head is missing (pending_ counts toward the limit), so
        // distinct bytes requested stay bounded well below the
        // 16 MiB total. Without pending_ in the limit the whole
        // file piles into the assembler.
        struct SlowHeadServer {
            std::atomic<bool> stop{false};
            std::mutex mu;
            std::map<std::int64_t, int> requests;
            int listen_fd = -1;
            int port = 0;
        };
        auto srv = std::make_shared<SlowHeadServer>();
        const std::int64_t total = 16 << 20;
        srv->listen_fd = ::socket(AF_INET, SOCK_STREAM, 0);
        CHECK(srv->listen_fd >= 0);
        sockaddr_in addr{};
        addr.sin_family = AF_INET;
        addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        addr.sin_port = 0;
        CHECK(::bind(srv->listen_fd,
                     reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == 0);
        CHECK(::listen(srv->listen_fd, 32) == 0);
        socklen_t alen = sizeof(addr);
        ::getsockname(srv->listen_fd,
                      reinterpret_cast<sockaddr*>(&addr), &alen);
        srv->port = ntohs(addr.sin_port);
        std::signal(SIGPIPE, SIG_IGN);
        std::thread accept_thread([srv, total]() {
            while (!srv->stop.load()) {
                fd_set rf;
                FD_ZERO(&rf);
                FD_SET(srv->listen_fd, &rf);
                timeval tv{0, 100000};
                if (::select(srv->listen_fd + 1, &rf, nullptr, nullptr,
                             &tv) <= 0)
                    continue;
                int fd = ::accept(srv->listen_fd, nullptr, nullptr);
                if (fd < 0) continue;
                std::thread([srv, fd, total]() {
                    std::string req;
                    char buf[4096];
                    while (req.find("\r\n\r\n") == std::string::npos) {
                        ssize_t n = ::recv(fd, buf, sizeof(buf), 0);
                        if (n <= 0) { ::close(fd); return; }
                        req.append(buf, static_cast<size_t>(n));
                    }
                    std::int64_t begin = 0;
                    std::int64_t end = total - 1;
                    size_t rp = req.find("bytes=");
                    if (rp != std::string::npos) {
                        begin = std::atoll(req.c_str() + rp + 6);
                        size_t dash = req.find('-', rp);
                        if (dash != std::string::npos)
                            end = std::atoll(req.c_str() + dash + 1);
                    }
                    {
                        std::lock_guard<std::mutex> lock(srv->mu);
                        srv->requests[begin]++;
                    }
                    if (begin == 0)
                        std::this_thread::sleep_for(
                            std::chrono::milliseconds(2500));
                    if (end >= total) end = total - 1;
                    std::string body(
                        static_cast<size_t>(end - begin + 1), '\0');
                    for (std::int64_t i = 0; i < end - begin + 1; ++i)
                        body[static_cast<size_t>(i)] =
                            static_cast<char>(((begin + i) * 31 + 7) & 0xff);
                    std::string head =
                        "HTTP/1.1 206 Partial Content\r\n"
                        "Content-Length: " +
                        std::to_string(body.size()) +
                        "\r\nContent-Range: bytes " +
                        std::to_string(begin) + "-" +
                        std::to_string(end) + "/" +
                        std::to_string(total) +
                        "\r\nConnection: close\r\n\r\n";
                    auto send_all = [&](const std::string& s) {
                        size_t sent = 0;
                        while (sent < s.size()) {
                            ssize_t n = ::send(fd, s.data() + sent,
                                               s.size() - sent,
                                               MSG_NOSIGNAL);
                            if (n <= 0) return;
                            sent += static_cast<size_t>(n);
                        }
                    };
                    send_all(head);
                    send_all(body);
                    ::close(fd);
                }).detach();
            }
        });
        std::string url = "http://127.0.0.1:" +
                          std::to_string(srv->port) + "/file.bin";
        setenv("YTDLP_CPP_CHUNK_SIZE", "524288", 1);
        setenv("YTDLP_CPP_PARALLEL", "4", 1);
        setenv("YTDLP_CPP_HEDGE_MS", "0", 1);
        setenv("YTDLP_CPP_STREAM_BUFFER_BYTES", "2097152", 1);
        std::int64_t got_bytes = 0;
        std::uint64_t got_sum = 0;
        std::optional<std::int64_t> result;
        std::thread dl_thread([&]() {
            HttpSession session;
            result = session.download_stream(
                url, {},
                [&](const char* d, size_t n) {
                    for (size_t i = 0; i < n; ++i)
                        got_sum += static_cast<unsigned char>(d[i]);
                    got_bytes += static_cast<std::int64_t>(n);
                    return true;
                },
                nullptr, total);
        });
        // Head chunk stalls 2.5s; sample requested offsets midway.
        std::this_thread::sleep_for(std::chrono::milliseconds(1200));
        std::int64_t distinct_requested = 0;
        {
            std::lock_guard<std::mutex> lock(srv->mu);
            distinct_requested =
                static_cast<std::int64_t>(srv->requests.size()) *
                (512 << 10);
        }
        // Limit 2 MiB + in-flight chunks (4 workers x 512 KiB)
        // + slack; far below the 16 MiB total.
        CHECK(distinct_requested <= (6 << 20));
        CHECK(distinct_requested < total);
        dl_thread.join();
        CHECK(result && *result == total);
        CHECK_EQ(got_bytes, total);
        std::uint64_t want_sum = 0;
        for (std::int64_t i = 0; i < total; ++i)
            want_sum += static_cast<unsigned char>((i * 31 + 7) & 0xff);
        CHECK_EQ(got_sum, want_sum);
        unsetenv("YTDLP_CPP_CHUNK_SIZE");
        unsetenv("YTDLP_CPP_PARALLEL");
        unsetenv("YTDLP_CPP_HEDGE_MS");
        unsetenv("YTDLP_CPP_STREAM_BUFFER_BYTES");
        srv->stop = true;
        accept_thread.join();
        ::close(srv->listen_fd);
    }
#endif


    // ---- cancellation latency + failure cleanup ----
#if defined(__unix__) || defined(__APPLE__)
    {
        // Chunks at >=2 MiB stall 4s. The sink cancels after
        // 1 MiB; download_stream must return promptly (in-flight
        // HTTP aborted, not waited out), and a later download on
        // the same session machinery must still work. A 500 in
        // file mode must leave no partial file behind.
        struct CancelServer {
            std::atomic<bool> stop{false};
            int listen_fd = -1;
            int port = 0;
        };
        auto srv = std::make_shared<CancelServer>();
        const std::int64_t total = 8 << 20;
        srv->listen_fd = ::socket(AF_INET, SOCK_STREAM, 0);
        CHECK(srv->listen_fd >= 0);
        sockaddr_in addr{};
        addr.sin_family = AF_INET;
        addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        addr.sin_port = 0;
        CHECK(::bind(srv->listen_fd,
                     reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == 0);
        CHECK(::listen(srv->listen_fd, 32) == 0);
        socklen_t alen = sizeof(addr);
        ::getsockname(srv->listen_fd,
                      reinterpret_cast<sockaddr*>(&addr), &alen);
        srv->port = ntohs(addr.sin_port);
        std::signal(SIGPIPE, SIG_IGN);
        std::thread accept_thread([srv, total]() {
            while (!srv->stop.load()) {
                fd_set rf;
                FD_ZERO(&rf);
                FD_SET(srv->listen_fd, &rf);
                timeval tv{0, 100000};
                if (::select(srv->listen_fd + 1, &rf, nullptr, nullptr,
                             &tv) <= 0)
                    continue;
                int fd = ::accept(srv->listen_fd, nullptr, nullptr);
                if (fd < 0) continue;
                std::thread([srv, fd, total]() {
                    std::string req;
                    char buf[4096];
                    while (req.find("\r\n\r\n") == std::string::npos) {
                        ssize_t n = ::recv(fd, buf, sizeof(buf), 0);
                        if (n <= 0) { ::close(fd); return; }
                        req.append(buf, static_cast<size_t>(n));
                    }
                    auto send_all = [&](const std::string& s) {
                        size_t sent = 0;
                        while (sent < s.size()) {
                            ssize_t n = ::send(fd, s.data() + sent,
                                               s.size() - sent,
                                               MSG_NOSIGNAL);
                            if (n <= 0) return;
                            sent += static_cast<size_t>(n);
                        }
                    };
                    if (req.find("/fail") != std::string::npos) {
                        send_all("HTTP/1.1 500 Internal Server Error\r\n"
                                 "Content-Length: 0\r\n"
                                 "Connection: close\r\n\r\n");
                        ::close(fd);
                        return;
                    }
                    // /small is a 1 MiB file: the cleanup download
                    // below passes expected_size=1MiB, and the
                    // server's Content-Range total must agree or
                    // it (correctly) wins over the hint.
                    const std::int64_t req_total =
                        req.find("/small") != std::string::npos
                            ? (1 << 20)
                            : total;
                    std::int64_t begin = 0;
                    std::int64_t end = req_total - 1;
                    size_t rp = req.find("bytes=");
                    if (rp != std::string::npos) {
                        begin = std::atoll(req.c_str() + rp + 6);
                        size_t dash = req.find('-', rp);
                        if (dash != std::string::npos)
                            end = std::atoll(req.c_str() + dash + 1);
                    }
                    if (end >= req_total) end = req_total - 1;
                    std::string body(
                        static_cast<size_t>(end - begin + 1), 'x');
                    std::string head =
                        "HTTP/1.1 206 Partial Content\r\n"
                        "Content-Length: " +
                        std::to_string(body.size()) +
                        "\r\nContent-Range: bytes " +
                        std::to_string(begin) + "-" +
                        std::to_string(end) + "/" +
                        std::to_string(req_total) +
                        "\r\nConnection: close\r\n\r\n";
                    send_all(head);
                    if (begin >= (2 << 20))
                        std::this_thread::sleep_for(
                            std::chrono::milliseconds(4000));
                    send_all(body);
                    ::close(fd);
                }).detach();
            }
        });
        std::string base = "http://127.0.0.1:" +
                           std::to_string(srv->port);
        setenv("YTDLP_CPP_CHUNK_SIZE", "524288", 1);
        setenv("YTDLP_CPP_PARALLEL", "4", 1);
        setenv("YTDLP_CPP_HEDGE_MS", "0", 1);
        {
            std::int64_t received = 0;
            auto cancel_at = std::chrono::steady_clock::now();
            bool cancelled = false;
            HttpSession session;
            auto result = session.download_stream(
                base + "/file.bin", {},
                [&](const char*, size_t n) {
                    received += static_cast<std::int64_t>(n);
                    if (received >= (1 << 20) && !cancelled) {
                        cancelled = true;
                        cancel_at = std::chrono::steady_clock::now();
                        return false;
                    }
                    return true;
                },
                nullptr, total);
            double after_cancel = std::chrono::duration<double>(
                                      std::chrono::steady_clock::now() -
                                      cancel_at)
                                      .count();
            CHECK(cancelled);
            CHECK(!result);
            // Stalled chunks sleep 4s server-side; abort must land
            // well before that.
            CHECK(after_cancel < 2.0);
        }
        {
            // Cleanup: a fresh small download still works.
            // (/small: server total is 1 MiB, matching the hint.)
            std::string got;
            HttpSession session;
            auto result = session.download_stream(
                base + "/small", {},
                [&](const char* d, size_t n) {
                    got.append(d, n);
                    return true;
                },
                nullptr, 1 << 20);
            CHECK(result && *result == (1 << 20));
            CHECK_EQ(got.size(), static_cast<size_t>(1 << 20));
        }
        {
            // Failure cleanup: no partial file left behind.
            std::string path = (tmp / "fail.bin").string();
            HttpSession session;
            auto result =
                session.download_file(base + "/fail", {}, path, nullptr,
                                      1 << 20);
            CHECK(!result);
            CHECK(!fs::exists(path));
        }
#if 1
        {
            // Pre-planted symlink at the output path is refused
            // (O_NOFOLLOW), not followed/truncated, and the link
            // itself is left in place.
            fs::create_directories(tmp);
            std::string victim = (tmp / "victim.bin").string();
            { std::ofstream fp(victim); fp << "original"; }
            std::string path = (tmp / "link.bin").string();
            std::error_code ec;
            fs::remove(path, ec);
            ec.clear();
            fs::create_symlink(victim, path, ec);
            CHECK(!ec);
            HttpSession session;
            auto result =
                session.download_file(base + "/small", {}, path, nullptr,
                                      1 << 20);
            CHECK(!result);
            CHECK_EQ(read_file(victim), "original");
            CHECK(fs::is_symlink(path));
        }
#endif
        unsetenv("YTDLP_CPP_CHUNK_SIZE");
        unsetenv("YTDLP_CPP_PARALLEL");
        unsetenv("YTDLP_CPP_HEDGE_MS");
        srv->stop = true;
        accept_thread.join();
        ::close(srv->listen_fd);
    }
#endif

    fs::remove_all(tmp);
    fs::create_directories(tmp);
    {
        std::ostringstream out, err;
        int rc = run_cli({"--help"}, fixture_deps(), out, err);
        CHECK_EQ(rc, 0);
        CHECK(out.str().find("Usage:") != std::string::npos);
    }
    {
        std::ostringstream out, err;
        CHECK_EQ(run_cli({}, fixture_deps(), out, err), 2);
        CHECK_EQ(run_cli({"--bogus"}, fixture_deps(), out, err), 2);
        CHECK_EQ(run_cli({"not a url"}, fixture_deps(), out, err), 1);
        CHECK_EQ(run_cli({"ftp://example.com/x"}, fixture_deps(), out, err), 1);
        // file: URLs are rejected, never rewritten to https or
        // handed to extractors (any case, with or without //).
        CHECK_EQ(run_cli({"file:///etc/passwd"}, fixture_deps(), out, err), 1);
        CHECK_EQ(run_cli({"FILE:///etc/passwd"}, fixture_deps(), out, err), 1);
        CHECK_EQ(run_cli({"file:video.mp4"}, fixture_deps(), out, err), 1);
        CHECK_EQ(run_cli({"https:\\\\evil.example/x"}, fixture_deps(), out, err), 1);
        // --audio-format is a whitelist, not a path fragment.
        CHECK_EQ(run_cli({"-x", "--audio-format", "../../evil",
                          "https://example.com/video.mp4"},
                         fixture_deps(), out, err),
                 1);
        CHECK_EQ(run_cli({"https://example.com/missing-page"}, fixture_deps(),
                         out, err),
                 1);  // fetcher fails -> explicit error, no crash
    }
    {
        std::ostringstream out, err;
        int rc = run_cli({"-F", "https://example.com/video.mp4"},
                         fixture_deps(), out, err);
        CHECK_EQ(rc, 0);
        CHECK(out.str().find("Available formats") != std::string::npos);
        CHECK(out.str().find("mp4") != std::string::npos);
    }
    {
        std::ostringstream out, err;
        int rc = run_cli({"-j", "https://example.com/video.mp4"},
                         fixture_deps(), out, err);
        CHECK_EQ(rc, 0);
        Value info = parse_json(out.str());
        CHECK(info.is_object());
        CHECK(info.contains("formats"));
    }
    {
        std::ostringstream out, err;
        int rc = run_cli({"-g", "https://example.com/video.mp4"},
                         fixture_deps(), out, err);
        CHECK_EQ(rc, 0);
        CHECK(out.str().find("https://example.com/video.mp4") !=
              std::string::npos);
    }
    {
        std::string tmpl = (tmp / "%(id)s.%(ext)s").string();
        std::ostringstream out, err;
        int rc = run_cli({"-o", tmpl, "https://example.com/video.mp4"},
                         fixture_deps(), out, err);
        CHECK_EQ(rc, 0);
        bool found = false;
        for (const auto& e : fs::directory_iterator(tmp))
            if (e.path().extension() == ".mp4") {
                found = true;
                CHECK_EQ(read_file(e.path().string()), "FAKEMP4DATA");
            }
        CHECK(found);
        // Second run: already downloaded, still success.
        std::ostringstream out2, err2;
        CHECK_EQ(run_cli({"-o", tmpl, "https://example.com/video.mp4"},
                         fixture_deps(), out2, err2),
                 0);
        CHECK(out2.str().find("already been downloaded") != std::string::npos);
    }
    {
        // HLS VOD: segments concatenated to a .ts file.
        std::string tmpl = (tmp / "hls-%(id)s.%(ext)s").string();
        std::ostringstream out, err;
        int rc = run_cli({"-o", tmpl, "https://example.com/stream.m3u8"},
                         fixture_deps(), out, err);
        CHECK_EQ(rc, 0);
        bool found = false;
        for (const auto& e : fs::directory_iterator(tmp))
            if (e.path().filename().string().rfind("hls-", 0) == 0) {
                found = true;
                CHECK_EQ(read_file(e.path().string()), "SEG1SEG2");
            }
        CHECK(found);
    }
    {
        // --max-filesize enforcement: the fixture download is 11
        // bytes; a 10-byte limit fails and leaves no output file,
        // an 11-byte limit succeeds.
        fs::path dir = tmp / "maxfs";
        fs::create_directories(dir);
        std::string tmpl = (dir / "%(id)s.%(ext)s").string();
        std::ostringstream out, err;
        int rc = run_cli({"--max-filesize", "10", "-o", tmpl,
                          "https://example.com/video.mp4"},
                         fixture_deps(), out, err);
        CHECK_EQ(rc, 1);
        CHECK(err.str().find("max-filesize") != std::string::npos);
        CHECK(fs::is_empty(dir));
        std::ostringstream out2, err2;
        rc = run_cli({"--max-filesize", "11", "-o", tmpl,
                      "https://example.com/video.mp4"},
                     fixture_deps(), out2, err2);
        CHECK_EQ(rc, 0);
        CHECK(!fs::is_empty(dir));
    }
    {
        // Negative media budget: a pre-existing thumbnail
        // sidecar larger than --max-filesize spends the whole
        // budget, so converting the already-downloaded media
        // must fail instead of running ffmpeg uncapped (the
        // negative budget used to invert the size checks).
        bool have_ffmpeg =
            run_process({"ffmpeg", "-version"}).returncode == 0;
        if (have_ffmpeg) {
            fs::path dir = tmp / "maxfs-negative-budget";
            fs::create_directories(dir);
            std::string media = (dir / "song.m4a").string();
            CHECK_EQ(run_process({"ffmpeg", "-y", "-loglevel", "error",
                                  "-f", "lavfi", "-i",
                                  "sine=frequency=440:duration=1",
                                  "-c:a", "aac", media})
                         .returncode,
                     0);
            { std::ofstream fp(dir / "song.jpg");
              fp << std::string(100, 'x'); }
            CliDeps deps = fixture_deps();
            deps.fetch = [](const FetchRequest& req)
                -> std::optional<FetchResult> {
                if (req.url == "https://example.com/neg.html")
                    return FetchResult{
                        "<html><head><meta property=\"og:image\" "
                        "content=\"https://cdn.example.com/t.jpg\">"
                        "</head><body><video>"
                        "<source src=\"https://cdn.example.com/a.m4a\" "
                        "type=\"audio/mp4\">"
                        "</video></body></html>",
                        req.url};
                return std::nullopt;
            };
            std::ostringstream out, err;
            int rc = run_cli({"--write-thumbnail", "--max-filesize",
                              "10", "-x", "--audio-format", "mp3",
                              "-o", (dir / "song.%(ext)s").string(),
                              "https://example.com/neg.html"},
                             deps, out, err);
            CHECK(out.str().find("thumbnail is already present") !=
                  std::string::npos);
            CHECK_EQ(rc, 1);
            CHECK(!fs::exists(dir / "song.mp3"));
        }
    }
    {
        // --max-filesize on HLS: cumulative segment bytes (4 + 4);
        // a 7-byte limit aborts, 8 succeeds.
        fs::path dir = tmp / "maxfs-hls";
        fs::create_directories(dir);
        std::string tmpl = (dir / "hls.%(ext)s").string();
        std::ostringstream out, err;
        int rc = run_cli({"--max-filesize", "7", "-o", tmpl,
                          "https://example.com/stream.m3u8"},
                         fixture_deps(), out, err);
        CHECK_EQ(rc, 1);
        CHECK(err.str().find("max-filesize") != std::string::npos);
        CHECK(fs::is_empty(dir));
        std::ostringstream out2, err2;
        rc = run_cli({"--max-filesize", "8", "-o", tmpl,
                      "https://example.com/stream.m3u8"},
                     fixture_deps(), out2, err2);
        CHECK_EQ(rc, 0);
        CHECK_EQ(read_file((dir / "hls.ts").string()), "SEG1SEG2");
    }
    {
        // --max-filesize on DASH fragments: each fragment
        // fetch is capped at the remaining budget during the
        // transfer (cap+1 probe), not buffered at the generic
        // in-memory cap and judged afterwards.
        fs::path dir = tmp / "maxfs-frag";
        fs::create_directories(dir);
        CliDeps deps = fixture_deps();
        deps.fetch = [](const FetchRequest& req)
            -> std::optional<FetchResult> {
            if (req.url == "https://example.com/manifest.mpd")
                return FetchResult{
                    "<?xml version=\"1.0\"?>\n"
                    "<MPD xmlns=\"urn:mpeg:dash:schema:mpd:2011\" "
                    "mediaPresentationDuration=\"PT12S\" type=\"static\">"
                    "<Period duration=\"PT12S\">"
                    "<AdaptationSet mimeType=\"video/mp4\" "
                    "contentType=\"video\">"
                    "<SegmentTemplate timescale=\"1\" duration=\"6\" "
                    "media=\"seg-$Number$.m4s\" "
                    "initialization=\"init-$Bandwidth$.m4s\"/>"
                    "<Representation id=\"v720\" bandwidth=\"2500000\" "
                    "width=\"1280\" height=\"720\" "
                    "codecs=\"avc1.64001f\"/>"
                    "</AdaptationSet></Period></MPD>",
                    req.url};
            return std::nullopt;
        };
        std::vector<std::int64_t> caps;
        deps.get_bytes_capped =
            [&caps](const std::string&,
                    const std::map<std::string, std::string>&,
                    std::int64_t cap) -> std::optional<std::string> {
            caps.push_back(cap);
            if (cap < 4) return std::nullopt;  // body is 4 bytes
            return std::string("FRAG");
        };
        std::string tmpl = (dir / "frag.%(ext)s").string();
        std::ostringstream out, err;
        int rc = run_cli({"--max-filesize", "5", "-f", "best", "-o",
                          tmpl, "https://example.com/manifest.mpd"},
                         deps, out, err);
        CHECK_EQ(rc, 1);
        // Remaining budget 5, then 1 (after the 4-byte init
        // fragment), each probed at cap+1.
        CHECK(caps.size() >= 2u);
        if (caps.size() >= 2u) {
            CHECK_EQ(caps[0], 6);
            CHECK_EQ(caps[1], 2);
        }
        CHECK(fs::is_empty(dir));
    }
    {
#if !defined(_WIN32) && !defined(__CYGWIN__)
        // Pre-planted symlink at the HLS output path (inside the
        // output directory): the download goes to a temp sibling
        // and is renamed over the link, so the target is untouched
        // and the link itself is replaced, never written through.
        std::string victim = (tmp / "hls-victim.ts").string();
        { std::ofstream fp(victim); fp << "original"; }
        std::string link = (tmp / "hls-link.ts").string();
        std::error_code ec;
        fs::remove(link, ec);
        ec.clear();
        fs::create_symlink(victim, link, ec);
        CHECK(!ec);
        std::ostringstream out, err;
        int rc = run_cli({"--force-overwrites", "-o", link,
                          "https://example.com/stream.m3u8"},
                         fixture_deps(), out, err);
        CHECK_EQ(rc, 0);
        CHECK_EQ(read_file(victim), "original");
        CHECK(!fs::is_symlink(link));
        CHECK_EQ(read_file(link), "SEG1SEG2");
#endif
    }
    {
        // Final-path containment: a template whose expanded path
        // escapes its literal base directory is refused before
        // any download/write.
        std::string tmpl = (tmp / "%(id)s/../../evil.%(ext)s").string();
        std::ostringstream out, err;
        int rc = run_cli({"-o", tmpl, "https://example.com/video.mp4"},
                         fixture_deps(), out, err);
        CHECK_EQ(rc, 1);
        CHECK(err.str().find("escapes") != std::string::npos);
        CHECK(!fs::exists(tmp.parent_path() / "evil.mp4"));
    }
#if defined(__unix__) || defined(__APPLE__)
    {
        // Pre-planted symlinks must never be written through:
        // final path, dangling final/dir links (containment),
        // merge part names and -x conversion target (temp+rename).
        fs::path dl = tmp / "symlink-dl";
        fs::path outside = tmp / "symlink-outside";
        fs::create_directories(dl);
        fs::create_directories(outside);
        auto write = [](const fs::path& p, const std::string& s) {
            std::ofstream fp(p, std::ios::binary);
            fp << s;
        };
        std::error_code ec;
        // Final symlink to a file inside the download dir:
        // skipped without --force-overwrites, replaced (not
        // followed) with it.
        write(dl / "victim.txt", "keep-me");
        fs::create_symlink(dl / "victim.txt", dl / "out.mp4", ec);
        CHECK(!ec);
        {
            std::ostringstream out, err;
            int rc = run_cli({"-o", (dl / "out.%(ext)s").string(),
                              "https://example.com/video.mp4"},
                             fixture_deps(), out, err);
            CHECK_EQ(rc, 0);
            CHECK_EQ(read_file((dl / "victim.txt").string()), "keep-me");
            CHECK(fs::is_symlink(dl / "out.mp4"));
        }
        {
            std::ostringstream out, err;
            int rc = run_cli({"--force-overwrites", "-o",
                              (dl / "out.%(ext)s").string(),
                              "https://example.com/video.mp4"},
                             fixture_deps(), out, err);
            CHECK_EQ(rc, 0);
            CHECK_EQ(read_file((dl / "victim.txt").string()), "keep-me");
            CHECK(!fs::is_symlink(dl / "out.mp4"));
            CHECK_EQ(read_file((dl / "out.mp4").string()), "FAKEMP4DATA");
        }
        // Final symlink escaping the template directory, and a
        // dangling one: refused, target never created/truncated.
        write(outside / "victim.txt", "keep-me");
        fs::create_symlink(outside / "victim.txt", dl / "esc.mp4", ec);
        CHECK(!ec);
        // MSYS2 winsymlinks:nativestrict cannot create a dangling
        // native link (it stats the target to pick file/dir);
        // only exercise the dangling case where creation works.
        ec.clear();
        fs::create_symlink(outside / "newfile.txt", dl / "dangle.mp4", ec);
        const bool have_dangle = !ec;
        ec.clear();
        for (const char* name : {"esc", "dangle"}) {
            if (std::string(name) == "dangle" && !have_dangle) continue;
            std::ostringstream out, err;
            int rc = run_cli({"--force-overwrites", "-o",
                              (dl / (std::string(name) + ".%(ext)s")).string(),
                              "https://example.com/video.mp4"},
                             fixture_deps(), out, err);
            CHECK_EQ(rc, 1);
        }
        CHECK_EQ(read_file((outside / "victim.txt").string()), "keep-me");
        CHECK(!fs::exists(outside / "newfile.txt"));
        // Dangling directory symlink: no outside directory created.
        ec.clear();
        fs::create_directory_symlink(outside / "newdir", dl / "sub", ec);
        const bool have_sub = !ec;
        ec.clear();
        if (have_sub) {
            std::ostringstream out, err;
            int rc = run_cli({"-o", (dl / "sub" / "x.%(ext)s").string(),
                              "https://example.com/video.mp4"},
                             fixture_deps(), out, err);
            CHECK_EQ(rc, 1);
            CHECK(!fs::exists(outside / "newdir"));
        }
        // Failed --force-overwrites keeps the previous file.
        write(dl / "keep.mp4", "old-content");
        {
            CliDeps deps = fixture_deps();
            deps.download_file = [](const std::string&,
                                    const std::map<std::string,
                                                   std::string>&,
                                    const std::string&,
                                    const std::function<void(
                                        std::int64_t, std::int64_t)>&) {
                return std::optional<std::int64_t>(std::nullopt);
            };
            std::ostringstream out, err;
            int rc = run_cli({"--force-overwrites", "-o",
                              (dl / "keep.%(ext)s").string(),
                              "https://example.com/video.mp4"},
                             deps, out, err);
            CHECK_EQ(rc, 1);
            CHECK_EQ(read_file((dl / "keep.mp4").string()), "old-content");
        }
        // Merge part names + final path pre-planted as symlinks
        // to outside files: downloads go to random temp names,
        // mux/fallback renames over the final link.
        {
            CliDeps deps = fixture_deps();
            auto base_fetch = deps.fetch;
            deps.fetch = [base_fetch](const FetchRequest& req)
                -> std::optional<FetchResult> {
                if (req.url == "https://example.com/merge.html")
                    return FetchResult{
                        "<html><body><video>"
                        "<source src=\"https://cdn.example.com/v.mp4\" "
                        "type=\"video/mp4\">"
                        "<source src=\"https://cdn.example.com/a.m4a\" "
                        "type=\"audio/mp4\">"
                        "</video></body></html>",
                        req.url};
                return base_fetch(req);
            };
            write(outside / "part-victim.txt", "keep-me");
            write(outside / "final-victim.txt", "keep-me");
            fs::create_symlink(outside / "part-victim.txt",
                               dl / "merged.mp4.part-video.mp4", ec);
            CHECK(!ec);
            fs::create_symlink(outside / "part-victim.txt",
                               dl / "merged.mp4.part-audio.m4a", ec);
            CHECK(!ec);
            fs::create_symlink(dl / "victim.txt", dl / "merged.mp4", ec);
            CHECK(!ec);
            std::ostringstream out, err;
            int rc = run_cli({"--force-overwrites", "-f",
                              "bestvideo+bestaudio", "-o",
                              (dl / "merged.%(ext)s").string(),
                              "https://example.com/merge.html"},
                             deps, out, err);
            CHECK_EQ(rc, 0);
            CHECK_EQ(read_file((outside / "part-victim.txt").string()),
                     "keep-me");
            CHECK_EQ(read_file((outside / "final-victim.txt").string()),
                     "keep-me");
            CHECK_EQ(read_file((dl / "victim.txt").string()), "keep-me");
            CHECK(fs::is_symlink(dl / "merged.mp4.part-video.mp4"));
            CHECK(!fs::is_symlink(dl / "merged.mp4"));
            CHECK(fs::file_size(dl / "merged.mp4") > 0);
        }
        // -x conversion target pre-planted as a symlink to an
        // outside file: replaced, not truncated through.
        bool have_ffmpeg =
            std::system("ffmpeg -version >/dev/null 2>&1") == 0;
        if (have_ffmpeg) {
            CliDeps deps = fixture_deps();
            deps.download_stream = nullptr;
            deps.download_file = [](const std::string&,
                                    const std::map<std::string,
                                                   std::string>&,
                                    const std::string& path,
                                    const std::function<void(
                                        std::int64_t, std::int64_t)>&) {
                // 0.25s of 44.1kHz stereo s16 silence as WAV.
                std::string wav;
                auto put32 = [&](std::uint32_t v) {
                    for (int i = 0; i < 4; ++i)
                        wav += static_cast<char>((v >> (8 * i)) & 0xff);
                };
                auto put16 = [&](std::uint16_t v) {
                    wav += static_cast<char>(v & 0xff);
                    wav += static_cast<char>((v >> 8) & 0xff);
                };
                std::uint32_t data = 44100 / 4 * 4;
                wav += "RIFF"; put32(36 + data); wav += "WAVEfmt ";
                put32(16); put16(1); put16(2); put32(44100);
                put32(44100 * 4); put16(4); put16(16);
                wav += "data"; put32(data);
                wav.append(data, '\0');
                std::ofstream fp(path, std::ios::binary);
                fp << wav;
                return std::optional<std::int64_t>(
                    static_cast<std::int64_t>(wav.size()));
            };
            write(outside / "audio-victim.txt", "keep-me");
            fs::create_symlink(outside / "audio-victim.txt",
                               dl / "song.mp3", ec);
            CHECK(!ec);
            std::ostringstream out, err;
            int rc = run_cli({"-x", "--audio-format", "mp3", "-o",
                              (dl / "song.%(ext)s").string(),
                              "https://example.com/video.mp4"},
                             deps, out, err);
            CHECK_EQ(rc, 0);
            CHECK_EQ(read_file((outside / "audio-victim.txt").string()),
                     "keep-me");
            CHECK(!fs::is_symlink(dl / "song.mp3"));
            CHECK(fs::file_size(dl / "song.mp3") > 0);
        }
        // Library writer: download_file refuses a symlink path
        // outright (no network needed to prove it).
        {
            HttpSession session;
            auto result = session.download_file(
                "https://example.com/video.mp4", {},
                (dl / "esc.mp4").string(), nullptr, -1);
            CHECK(!result);
            CHECK_EQ(read_file((outside / "victim.txt").string()),
                     "keep-me");
            CHECK(fs::is_symlink(dl / "esc.mp4"));
        }
    }
#endif
    {
        // Real ffmpeg paths (merge + -x streaming convert) with
        // lavfi-generated media. Runs wherever ffmpeg is on PATH
        // -- including the Windows CI job, where ffmpeg is the
        // native mingw build and this exe reaches it through the
        // MSYS2 fork/exec path (or CreateProcessW natively).
        // Skipped, not failed, when ffmpeg is absent.
        bool have_ffmpeg =
            run_process({"ffmpeg", "-version"}).returncode == 0;
        if (have_ffmpeg) {
            fs::path dir = tmp / "ffmpeg-real";
            fs::create_directories(dir);
            std::string vpart = (dir / "v.mp4").string();
            std::string apart = (dir / "a.m4a").string();
            CHECK_EQ(run_process({"ffmpeg", "-y", "-loglevel", "error",
                                  "-f", "lavfi", "-i",
                                  "testsrc=duration=1:size=128x96:rate=10",
                                  "-c:v", "mpeg4", vpart})
                         .returncode,
                     0);
            CHECK_EQ(run_process({"ffmpeg", "-y", "-loglevel", "error",
                                  "-f", "lavfi", "-i",
                                  "sine=frequency=440:duration=1",
                                  "-c:a", "aac", apart})
                         .returncode,
                     0);
            auto copy_file = [](const std::string& from,
                                const std::string& to) {
                std::ifstream in(from, std::ios::binary);
                std::ofstream out(to, std::ios::binary);
                out << in.rdbuf();
                out.close();
                std::error_code ec;
                return std::optional<std::int64_t>(
                    static_cast<std::int64_t>(fs::file_size(to, ec)));
            };
            CliDeps deps = fixture_deps();
            auto base_fetch = deps.fetch;
            deps.fetch = [base_fetch](const FetchRequest& req)
                -> std::optional<FetchResult> {
                if (req.url == "https://example.com/merge.html")
                    return FetchResult{
                        "<html><body><video>"
                        "<source src=\"https://cdn.example.com/v.mp4\" "
                        "type=\"video/mp4\">"
                        "<source src=\"https://cdn.example.com/a.m4a\" "
                        "type=\"audio/mp4\">"
                        "</video></body></html>",
                        req.url};
                return base_fetch(req);
            };
            deps.download_file = [copy_file, vpart, apart](
                                     const std::string& url,
                                     const std::map<std::string,
                                                    std::string>&,
                                     const std::string& path,
                                     const std::function<void(
                                         std::int64_t, std::int64_t)>&) {
                return copy_file(url.find("a.m4a") != std::string::npos
                                     ? apart
                                     : vpart,
                                 path);
            };
            // Merge: bestvideo+bestaudio muxed by ffmpeg. The
            // output name contains a space and brackets, the
            // classic argv-quoting trap on Windows.
            {
                std::ostringstream out, err;
                int rc = run_cli({"-f", "bestvideo+bestaudio", "-o",
                                  (dir / "merged [x].%(ext)s").string(),
                                  "https://example.com/merge.html"},
                                 deps, out, err);
                CHECK_EQ(rc, 0);
                fs::path merged = dir / "merged [x].mp4";
                CHECK(fs::exists(merged));
                CHECK(fs::file_size(merged) > 0);
                ProcessResult probe = run_process(
                    {"ffmpeg", "-i", child_native_path(merged.string())});
                CHECK(probe.stderr_text.find("Video:") !=
                      std::string::npos);
                CHECK(probe.stderr_text.find("Audio:") !=
                      std::string::npos);
            }
            // -x mp3: streamed into ffmpeg's stdin while
            // "downloading" (download_stream feeds the m4a bytes).
            {
                CliDeps sdeps = deps;
                std::string audio = read_file(apart);
                sdeps.download_stream =
                    [audio](const std::string&,
                            const std::map<std::string, std::string>&,
                            const std::function<bool(const char*, size_t)>&
                                sink,
                            const std::function<void(std::int64_t,
                                                     std::int64_t)>&,
                            std::int64_t) -> std::optional<std::int64_t> {
                    size_t off = 0;
                    while (off < audio.size()) {
                        size_t chunk =
                            std::min<size_t>(4096, audio.size() - off);
                        if (!sink(audio.data() + off, chunk))
                            return std::nullopt;
                        off += chunk;
                    }
                    return static_cast<std::int64_t>(audio.size());
                };
                std::ostringstream out, err;
                int rc = run_cli({"-x", "--audio-format", "mp3", "-o",
                                  (dir / "song.%(ext)s").string(),
                                  "https://example.com/video.mp4"},
                                 sdeps, out, err);
                CHECK_EQ(rc, 0);
                CHECK(fs::exists(dir / "song.mp3"));
                CHECK(fs::file_size(dir / "song.mp3") > 0);
                ProcessResult probe = run_process(
                    {"ffmpeg", "-i",
                     child_native_path((dir / "song.mp3").string())});
                CHECK(probe.stderr_text.find("Audio: mp3") !=
                      std::string::npos);
            }
        }
    }
    {
        std::ostringstream out, err;
        int rc = run_cli({"-f", "no-such-format",
                          "https://example.com/video.mp4"},
                         fixture_deps(), out, err);
        CHECK_EQ(rc, 1);
        CHECK(err.str().find("ERROR") != std::string::npos);
    }
    // ---- parallel download plan / ordered assembly (speed) ----
    {
        // Small file: 512 KiB chunks (measured plan); workers
        // clamp to the 7 chunks this file splits into.
        auto small = parallel_download_plan(3449447);
        CHECK_EQ(small.chunk_size, 512 << 10);
        CHECK_EQ(small.parallel, 7);
        // Larger / unknown: 1 MiB chunks, 8 workers.
        auto big = parallel_download_plan(8390921);
        CHECK_EQ(big.chunk_size, 1 << 20);
        CHECK_EQ(big.parallel, 8);
        auto unknown = parallel_download_plan(-1);
        CHECK_EQ(unknown.chunk_size, 1 << 20);
        CHECK_EQ(unknown.parallel, 8);
        // Overrides win; workers never exceed the chunk count.
        auto ov = parallel_download_plan(100000, 65536, 32);
        CHECK_EQ(ov.chunk_size, 65536);
        CHECK_EQ(ov.parallel, 2);
        auto clamped = parallel_download_plan(1000, 1, 99);
        CHECK(clamped.chunk_size >= (16 << 10));
        CHECK(clamped.parallel <= 32);
    }
    {
        // Out-of-order chunks are delivered strictly in order.
        OrderedChunkAssembler a(4, 10);
        CHECK(a.push(4, "EFGH").empty());
        CHECK_EQ(a.pending_bytes(), 4);
        CHECK(a.push(4, "EFGH").empty());  // duplicate: not counted
        CHECK_EQ(a.pending_bytes(), 4);
        auto ready = a.push(0, "ABCD");
        CHECK_EQ(a.pending_bytes(), 0);
        CHECK_EQ(ready.size(), 2u);
        CHECK_EQ(ready[0], "ABCD");
        CHECK_EQ(ready[1], "EFGH");
        CHECK(!a.complete());
        ready = a.push(8, "IJ");
        CHECK_EQ(ready.size(), 1u);
        CHECK(a.complete());
        CHECK_EQ(a.delivered(), 10);
        // Late total (learned from Content-Range).
        OrderedChunkAssembler b(4, -1);
        b.push(0, "ABCD");
        CHECK(!b.complete());
        b.set_total(4);
        CHECK(b.complete());
        // Duplicate/old chunks are dropped.
        CHECK(b.push(0, "ABCD").empty());
    }
    {
        // -x streams into ffmpeg while downloading: the fake
        // stream feeds a real WAV, download_file must not run.
        bool have_ffmpeg =
            std::system("ffmpeg -version >/dev/null 2>&1") == 0;
        if (have_ffmpeg) {
            CliDeps deps = fixture_deps();
            bool file_called = false;
            bool stream_called = false;
            deps.download_file = [&](const std::string&,
                                     const std::map<std::string,
                                                    std::string>&,
                                     const std::string&,
                                     const std::function<void(
                                         std::int64_t, std::int64_t)>&) {
                file_called = true;
                return std::optional<std::int64_t>(0);
            };
            deps.download_stream = [&](
                const std::string&,
                const std::map<std::string, std::string>&,
                const std::function<bool(const char*, size_t)>& sink,
                const std::function<void(std::int64_t, std::int64_t)>&,
                std::int64_t) -> std::optional<std::int64_t> {
                stream_called = true;
                // 0.25s of 44.1kHz stereo s16 silence as WAV.
                std::string wav;
                auto put32 = [&](std::uint32_t v) {
                    for (int i = 0; i < 4; ++i)
                        wav += static_cast<char>((v >> (8 * i)) & 0xff);
                };
                auto put16 = [&](std::uint16_t v) {
                    wav += static_cast<char>(v & 0xff);
                    wav += static_cast<char>((v >> 8) & 0xff);
                };
                std::uint32_t data = 44100 / 4 * 4;
                wav += "RIFF"; put32(36 + data); wav += "WAVEfmt ";
                put32(16); put16(1); put16(2); put32(44100);
                put32(44100 * 4); put16(4); put16(16);
                wav += "data"; put32(data);
                wav.append(data, '\0');
                // Feed in two pieces to exercise the sink.
                if (!sink(wav.data(), wav.size() / 2)) return std::nullopt;
                if (!sink(wav.data() + wav.size() / 2,
                          wav.size() - wav.size() / 2))
                    return std::nullopt;
                return static_cast<std::int64_t>(wav.size());
            };
            std::string tmpl = (tmp / "stream-%(id)s.%(ext)s").string();
            std::ostringstream out, err;
            int rc = run_cli({"-x", "--audio-format", "mp3", "-o", tmpl,
                              "https://example.com/video.mp4"},
                             deps, out, err);
            CHECK_EQ(rc, 0);
            CHECK(stream_called);
            CHECK(!file_called);
            bool found_mp3 = false;
            for (const auto& e : fs::directory_iterator(tmp))
                if (e.path().extension() == ".mp3" &&
                    e.path().filename().string().rfind("stream-", 0) == 0)
                    found_mp3 = fs::file_size(e.path()) > 0;
            CHECK(found_mp3);
        }
    }

    // ---- update check ----
    {
        CHECK_EQ(cli_version(), "0.1.4");
        CHECK(compare_versions("0.1.1", "0.1.1") == 0);
        CHECK(compare_versions("v0.1.1", "0.1.1") == 0);
        CHECK(compare_versions("0.1.2", "0.1.1") > 0);
        CHECK(compare_versions("0.2", "0.1.9") > 0);
        CHECK(compare_versions("1.0", "0.9.9") > 0);
        CHECK(compare_versions("0.1.0", "0.1.1") < 0);
        CHECK(compare_versions("0.1.1-rc1", "0.1.1") == 0);
        auto rel = parse_latest_release(
            "{\"tag_name\":\"v0.2.0\",\"html_url\":"
            "\"https://github.com/kubobeem/ytdlp.cpp/releases/tag/v0.2.0\"}");
        CHECK(rel && rel->version == "0.2.0");
        CHECK(rel && rel->url.find("v0.2.0") != std::string::npos);
        CHECK(!parse_latest_release("{}"));
        CHECK(!parse_latest_release("not json"));
        auto r = parse_cli_args({"--no-update-check", "https://a.example/"});
        CHECK(r.options && r.options->no_update_check);
    }
    {
        // Warns once, then serves from the 24h cache; the flag and
        // the env var both suppress the check entirely.
        fs::path cache = tmp / "version-check";
        setenv("YTDLP_CPP_VERSION_CHECK_CACHE", cache.string().c_str(), 1);
        unsetenv("YTDLP_CPP_NO_UPDATE_CHECK");
        int fetches = 0;
        CliDeps deps = fixture_deps();
        deps.fetch_latest_release = [&]() -> std::optional<std::string> {
            ++fetches;
            return std::string(
                "{\"tag_name\":\"v9.9.9\",\"html_url\":"
                "\"https://example.com/releases/v9.9.9\"}");
        };
        std::ostringstream out, err;
        CHECK_EQ(run_cli({"-F", "https://example.com/video.mp4"}, deps,
                         out, err),
                 0);
        CHECK_EQ(fetches, 1);
        CHECK(err.str().find("outdated") != std::string::npos);
        CHECK(err.str().find("9.9.9") != std::string::npos);
        std::ostringstream out2, err2;
        CHECK_EQ(run_cli({"-F", "https://example.com/video.mp4"}, deps,
                         out2, err2),
                 0);
        CHECK_EQ(fetches, 1);  // cache hit, no second fetch
        CHECK(err2.str().find("outdated") != std::string::npos);
        fs::remove(cache);
        std::ostringstream out3, err3;
        CHECK_EQ(run_cli({"--no-update-check", "-F",
                          "https://example.com/video.mp4"},
                         deps, out3, err3),
                 0);
        CHECK_EQ(fetches, 1);
        CHECK(err3.str().find("outdated") == std::string::npos);
        setenv("YTDLP_CPP_NO_UPDATE_CHECK", "1", 1);
        std::ostringstream out4, err4;
        CHECK_EQ(run_cli({"-F", "https://example.com/video.mp4"}, deps,
                         out4, err4),
                 0);
        CHECK_EQ(fetches, 1);
        CHECK(err4.str().find("outdated") == std::string::npos);
        unsetenv("YTDLP_CPP_NO_UPDATE_CHECK");
        unsetenv("YTDLP_CPP_VERSION_CHECK_CACHE");
    }

    // ---- cookies ----
    {
        auto r = parse_cli_args({"--cookies", "c.txt",
                                 "--cookies-from-browser", "chrome:Default",
                                 "https://example.com/v"});
        CHECK(r.options);
        CHECK_EQ(r.options->cookies_file, "c.txt");
        CHECK_EQ(r.options->cookies_from_browser, "chrome:Default");
        auto r2 = parse_cli_args({"--cookies=c2.txt", "https://example.com/v"});
        CHECK(r2.options && r2.options->cookies_file == "c2.txt");
        CHECK(!parse_cli_args({"--cookies"}).options);
        CHECK(!parse_cli_args({"--cookies-from-browser"}).options);
        CHECK(cli_help_text().find("--cookies-from-browser") !=
              std::string::npos);
    }
    {
        // Netscape file load: domain/path/secure/expiry matching.
        fs::path cfile = tmp / "cookies.txt";
        {
            std::ofstream fp(cfile);
            fp << "# Netscape HTTP Cookie File\n"
               << ".youtube.com\tTRUE\t/\tTRUE\t4102444800\tSID\tdummy-sid\n"
               << ".youtube.com\tTRUE\t/watch\tFALSE\t4102444800\tPREF\tdummy-pref\n"
               << ".youtube.com\tTRUE\t/\tTRUE\t1000000000\tOLD\texpired\n"
               << "example.com\tFALSE\t/\tFALSE\t4102444800\tEX\tdummy-ex\n";
        }
        CliOptions o;
        o.cookies_file = cfile.string();
        auto jar = load_cli_cookies(o);
        CHECK(jar.has_value());
        auto h = (*jar)->get_cookie_header("https://www.youtube.com/watch?v=x");
        CHECK(h && h->find("SID=dummy-sid") != std::string::npos);
        CHECK(h && h->find("PREF=dummy-pref") != std::string::npos);
        CHECK(h && h->find("OLD=") == std::string::npos);   // expired excluded
        CHECK(h && h->find("EX=") == std::string::npos);    // other domain
        auto h_http = (*jar)->get_cookie_header("http://www.youtube.com/watch");
        CHECK(h_http && h_http->find("SID=") == std::string::npos);  // secure
        CHECK(h_http && h_http->find("PREF=dummy-pref") != std::string::npos);
        auto h_root = (*jar)->get_cookie_header("https://www.youtube.com/");
        CHECK(h_root && h_root->find("PREF=") == std::string::npos);  // path
        // Set-Cookie update + save back roundtrip.
        CHECK(add_set_cookie_header(**jar, "https://www.youtube.com/watch",
                                    "NEWCO=abc; Domain=.youtube.com; Path=/; "
                                    "Max-Age=3600; Secure; HttpOnly"));
        save_cli_cookies(o, *jar);
        auto jar2 = load_cli_cookies(o);
        auto h2 = (*jar2)->get_cookie_header("https://www.youtube.com/");
        CHECK(h2 && h2->find("NEWCO=abc") != std::string::npos);
        CHECK(h2 && h2->find("SID=dummy-sid") != std::string::npos);
    }
    {
        // Missing --cookies file: empty jar, created on save.
        CliOptions o;
        o.cookies_file = (tmp / "fresh-cookies.txt").string();
        auto jar = load_cli_cookies(o);
        CHECK(jar.has_value() && (*jar)->empty());
        save_cli_cookies(o, *jar);
        CHECK(fs::exists(o.cookies_file));
#if (defined(__unix__) || defined(__APPLE__)) && !defined(__MSYS__)
        // New cookie file is 0600; an existing loose file is
        // tightened on save; a symlink is never written through.
        auto mode_of = [](const std::string& p) {
            return fs::status(p).permissions() & fs::perms::mask;
        };
        CHECK(mode_of(o.cookies_file) ==
              (fs::perms::owner_read | fs::perms::owner_write));
        fs::permissions(o.cookies_file,
                        fs::perms::owner_all | fs::perms::group_read |
                            fs::perms::others_read,
                        fs::perm_options::replace);
        save_cli_cookies(o, *jar);
        CHECK(mode_of(o.cookies_file) ==
              (fs::perms::owner_read | fs::perms::owner_write));
        fs::path victim = tmp / "cookie-victim.txt";
        { std::ofstream fp(victim); fp << "keep-me"; }
        fs::path link = tmp / "cookie-link.txt";
        std::error_code ec;
        fs::create_symlink(victim, link, ec);
        CHECK(!ec);
        CliOptions o2;
        o2.cookies_file = link.string();
        bool threw_link = false;
        try { save_cli_cookies(o2, *jar); } catch (const std::exception&) {
            threw_link = true;
        }
        CHECK(threw_link);
        CHECK_EQ(read_file(victim.string()), "keep-me");
#endif
        // Neither option: no jar.
        CHECK(!load_cli_cookies(CliOptions{}).has_value());
        // Bad browser / bad file: explicit errors.
        CliOptions bad_browser;
        bad_browser.cookies_from_browser = "netscape";
        bool threw = false;
        try { load_cli_cookies(bad_browser); } catch (const std::exception&) {
            threw = true;
        }
        CHECK(threw);
        fs::path json_file = tmp / "bad-cookies.txt";
        { std::ofstream fp(json_file); fp << "[{\"name\": \"x\"}]\n"; }
        CliOptions bad_file;
        bad_file.cookies_file = json_file.string();
        threw = false;
        try { load_cli_cookies(bad_file); } catch (const std::exception&) {
            threw = true;
        }
        CHECK(threw);
    }
    {
        // Set-Cookie semantics.
        YoutubeDLCookieJar jar;
        // Domain attribute for another site is rejected.
        CHECK(!add_set_cookie_header(jar, "https://example.com/",
                                     "A=1; Domain=.other.com; Path=/"));
        CHECK(jar.empty());
        // Host-only cookie + default path from request directory.
        CHECK(add_set_cookie_header(jar, "https://example.com/a/b/page",
                                    "B=2"));
        auto h = jar.get_cookie_header("https://example.com/a/b/other");
        CHECK(h && h->find("B=2") != std::string::npos);
        CHECK(!jar.get_cookie_header("https://example.com/a/other"));
        CHECK(!jar.get_cookie_header("https://sub.example.com/a/b/other"));
        // Expires date parsing + Max-Age deletion.
        CHECK(add_set_cookie_header(
            jar, "https://example.com/",
            "C=3; Path=/; Expires=Wed, 01 Jan 2100 00:00:00 GMT"));
        h = jar.get_cookie_header("https://example.com/");
        CHECK(h && h->find("C=3") != std::string::npos);
        CHECK(add_set_cookie_header(jar, "https://example.com/",
                                    "C=; Path=/; Max-Age=0"));
        h = jar.get_cookie_header("https://example.com/");
        CHECK(!h || h->find("C=") == std::string::npos);
        // Secure cookie is not sent over http.
        CHECK(add_set_cookie_header(jar, "https://example.com/",
                                    "D=4; Path=/; Secure"));
        h = jar.get_cookie_header("http://example.com/");
        CHECK(!h || h->find("D=") == std::string::npos);
    }

    // ---- HTTP fetcher: scheme/header validation, credential
    // stripping on cross-origin redirect, in-memory body caps ----
#if defined(__unix__) || defined(__APPLE__)
    {
        struct SecServer {
            std::atomic<bool> stop{false};
            std::atomic<std::int64_t> endless_sent{0};
            std::atomic<int> flaky_hits{0};
            std::mutex mu;
            std::vector<std::string> requests;  // raw request heads
            int listen_fd = -1;
            int listen_fd2 = -1;  // second port = second origin
            int port = 0;
            int port2 = 0;
        };
        auto srv = std::make_shared<SecServer>();
        srv->listen_fd = ::socket(AF_INET, SOCK_STREAM, 0);
        CHECK(srv->listen_fd >= 0);
        sockaddr_in addr{};
        addr.sin_family = AF_INET;
        addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        addr.sin_port = 0;
        CHECK(::bind(srv->listen_fd,
                     reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == 0);
        CHECK(::listen(srv->listen_fd, 32) == 0);
        socklen_t alen = sizeof(addr);
        ::getsockname(srv->listen_fd,
                      reinterpret_cast<sockaddr*>(&addr), &alen);
        srv->port = ntohs(addr.sin_port);
        srv->listen_fd2 = ::socket(AF_INET, SOCK_STREAM, 0);
        CHECK(srv->listen_fd2 >= 0);
        addr.sin_port = 0;
        CHECK(::bind(srv->listen_fd2,
                     reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == 0);
        CHECK(::listen(srv->listen_fd2, 32) == 0);
        alen = sizeof(addr);
        ::getsockname(srv->listen_fd2,
                      reinterpret_cast<sockaddr*>(&addr), &alen);
        srv->port2 = ntohs(addr.sin_port);
        std::signal(SIGPIPE, SIG_IGN);
        std::thread accept_thread([srv]() {
            const std::string big(4096, 'x');
            const char gz_bytes[] = "\x1f\x8b\x08\x00\x00\x00\x00\x00\x02\x03\xed\xc1\x01\x0d\x00\x00\x00\xc2\xa0\xda\x8f\x6f\x0f\x07\x14\x00\x00\x00\xf0\x6e\xc1\x77\x10\x3e\x00\x10\x00\x00";
            const std::string gz(gz_bytes, sizeof(gz_bytes) - 1);
            while (!srv->stop.load()) {
                fd_set rf;
                FD_ZERO(&rf);
                FD_SET(srv->listen_fd, &rf);
                FD_SET(srv->listen_fd2, &rf);
                timeval tv{0, 100000};
                int maxfd = srv->listen_fd > srv->listen_fd2
                                ? srv->listen_fd
                                : srv->listen_fd2;
                if (::select(maxfd + 1, &rf, nullptr, nullptr, &tv) <= 0)
                    continue;
                int ready = FD_ISSET(srv->listen_fd, &rf)
                                ? srv->listen_fd
                                : srv->listen_fd2;
                int fd = ::accept(ready, nullptr, nullptr);
                if (fd < 0) continue;
                std::thread([srv, fd, big, gz]() {
                    std::string req;
                    char buf[4096];
                    while (req.find("\r\n\r\n") == std::string::npos) {
                        ssize_t n = ::recv(fd, buf, sizeof(buf), 0);
                        if (n <= 0) { ::close(fd); return; }
                        req.append(buf, static_cast<size_t>(n));
                    }
                    {
                        std::lock_guard<std::mutex> lock(srv->mu);
                        srv->requests.push_back(req);
                    }
                    auto send_all = [&](const std::string& s) {
                        size_t sent = 0;
                        while (sent < s.size()) {
                            ssize_t n = ::send(fd, s.data() + sent,
                                               s.size() - sent,
                                               MSG_NOSIGNAL);
                            if (n <= 0) return;
                            sent += static_cast<size_t>(n);
                        }
                    };
                    auto respond = [&](const std::string& status,
                                       const std::string& extra,
                                       const std::string& body) {
                        send_all("HTTP/1.1 " + status + "\r\n" + extra +
                                 "Content-Length: " +
                                 std::to_string(body.size()) +
                                 "\r\nConnection: close\r\n\r\n" + body);
                    };
                    if (req.find(" /echo ") != std::string::npos) {
                        respond("200 OK", "", "echo");
                    } else if (req.find(" /redir-same ") !=
                               std::string::npos) {
                        respond("302 Found", "Location: /echo\r\n", "");
                    } else if (req.find(" /redir-cross ") !=
                               std::string::npos) {
                        respond("302 Found",
                                "Location: http://127.0.0.1:" +
                                    std::to_string(srv->port2) + "/echo\r\n",
                                "");
                    } else if (req.find(" /redir-file ") !=
                               std::string::npos) {
                        respond("302 Found",
                                "Location: file:///etc/passwd\r\n", "");
                    } else if (req.find(" /redir-body ") !=
                               std::string::npos) {
                        respond("302 Found", "Location: /echo\r\n",
                                std::string(900, 'r'));
                    } else if (req.find(" /redir-body-file ") !=
                               std::string::npos) {
                        respond("302 Found",
                                "Location: file:///etc/passwd\r\n",
                                std::string(900, 'r'));
                    } else if (req.find(" /flaky500 ") !=
                               std::string::npos) {
                        if (srv->flaky_hits.fetch_add(1) == 0)
                            respond("500 Internal Server Error", "",
                                    std::string(900, 'e'));
                        else
                            respond("200 OK", "", "echo");
                    } else if (req.find(" /cut ") !=
                               std::string::npos) {
                        // Declares 1000, sends 100, disconnects.
                        send_all("HTTP/1.1 200 OK\r\n"
                                 "Content-Length: 1000\r\n"
                                 "Connection: close\r\n\r\n" +
                                 std::string(100, 'c'));
                    } else if (req.find(" /big ") != std::string::npos) {
                        respond("200 OK", "", big);
                    } else if (req.find(" /gzipbig ") !=
                               std::string::npos) {
                        respond("200 OK", "Content-Encoding: gzip\r\n", gz);
                    } else if (req.find(" /endless ") !=
                               std::string::npos) {
                        // Endless chunked body (4 MiB offered in
                        // 1 KiB chunks): a capped download must
                        // abort early, not receive it all.
                        send_all("HTTP/1.1 200 OK\r\n"
                                 "Transfer-Encoding: chunked\r\n"
                                 "Connection: close\r\n\r\n");
                        std::string chunk = "400\r\n" +
                                            std::string(1024, 'y') +
                                            "\r\n";
                        for (int i = 0; i < 4096; ++i) {
                            ssize_t n = ::send(fd, chunk.data(),
                                               chunk.size(),
                                               MSG_NOSIGNAL);
                            if (n <= 0) break;
                            srv->endless_sent += 1024;
                            std::this_thread::sleep_for(
                                std::chrono::milliseconds(1));
                        }
                        send_all("0\r\n\r\n");
                    } else {
                        respond("404 Not Found", "", "");
                    }
                    ::close(fd);
                }).detach();
            }
        });
        const std::string base =
            "http://127.0.0.1:" + std::to_string(srv->port);
        auto request_count = [&]() {
            std::lock_guard<std::mutex> lock(srv->mu);
            return srv->requests.size();
        };
        auto last_request = [&]() {
            std::lock_guard<std::mutex> lock(srv->mu);
            return srv->requests.empty() ? std::string()
                                         : srv->requests.back();
        };
        const std::map<std::string, std::string> creds = {
            {"Cookie", "explicit=1"},
            {"Authorization", "Bearer token"},
            {"Proxy-Authorization", "Basic abc"},
        };
        {
            HttpSession session;
            auto fetch = session.fetcher();
            FetchRequest req;
            req.headers = creds;
            req.url = base + "/redir-same";
            auto r = fetch(req);
            CHECK(r && r->content == "echo");
            // Same origin: credentials survive the redirect.
            CHECK(last_request().find("explicit=1") != std::string::npos);
            CHECK(last_request().find("Bearer token") !=
                  std::string::npos);
            req.url = base + "/redir-cross";
            r = fetch(req);
            CHECK(r && r->content == "echo");
            // Cross origin: explicit Cookie and both Authorization
            // headers are stripped.
            CHECK(last_request().find("explicit=1") == std::string::npos);
            CHECK(last_request().find("Bearer token") ==
                  std::string::npos);
            CHECK(last_request().find("Basic abc") == std::string::npos);
            // Redirect to file: fails, no local file content.
            req.url = base + "/redir-file";
            CHECK(!fetch(req));
        }
        {
            // Non-http/https schemes are rejected at every entry
            // point (get_bytes is also the HLS segment path), and a
            // rejected download does not touch the target file.
            HttpSession session;
            std::string sentinel = (tmp / "sentinel.bin").string();
            { std::ofstream fp(sentinel); fp << "keep"; }
            for (const char* url :
                 {"file:///etc/passwd", "ftp://127.0.0.1/x",
                  "dict://127.0.0.1/x", "gopher://127.0.0.1/x"}) {
                CHECK(!session.get_bytes(url, {}));
                CHECK(!session.download_file(url, {}, sentinel));
                CHECK(!session.download_stream(
                    url, {}, [](const char*, size_t) { return true; }));
                FetchRequest req;
                req.url = url;
                CHECK(!session.fetcher()(req));
            }
            CHECK_EQ(read_file(sentinel), "keep");
            // Invalid headers are rejected before any request.
            size_t before = request_count();
            FetchRequest req;
            req.url = base + "/echo";
            req.headers = {{"X-Test", "ok\r\nCookie: smuggled"}};
            CHECK(!session.fetcher()(req));
            req.headers = {{"Bad Name", "ok"}};
            CHECK(!session.fetcher()(req));
            CHECK(!session.get_bytes(base + "/echo",
                                     {{"X-Test", "a\nb"}}));
            CHECK(!session.download_file(base + "/echo",
                                         {{"X-Test", "a\rb"}}, sentinel));
            CHECK_EQ(request_count(), before);
            CHECK_EQ(read_file(sentinel), "keep");
        }
        {
            // In-memory caps: webpage and get_bytes, at the
            // decompressed size; media download_file is not capped.
            HttpOptions opts;
            opts.max_webpage_bytes = 1024;
            opts.max_get_bytes = 1024;
            HttpSession session(opts);
            FetchRequest req;
            req.url = base + "/big";
            CHECK(!session.fetcher()(req));
            CHECK(!session.get_bytes(base + "/big", {}));
            req.url = base + "/gzipbig";  // ~50 bytes -> 4096 expanded
            CHECK(!session.fetcher()(req));
            std::string out = (tmp / "big.bin").string();
            auto bytes = session.download_file(base + "/big", {}, out);
            CHECK(bytes && *bytes == 4096);
            CHECK_EQ(read_file(out).size(), 4096u);
            HttpOptions roomy;
            roomy.max_webpage_bytes = 8192;
            HttpSession session2(roomy);
            auto r = session2.fetcher()(req);
            CHECK(r && r->content.size() == 4096u);
        }
        {
            // --max-filesize cap on download_file: enforced
            // during the transfer, partial file removed, and
            // reported as the limit (not a network failure).
            HttpSession session;
            std::string out = (tmp / "capped.bin").string();
            bool exceeded = false;
            auto bytes = session.download_file(base + "/big", {}, out,
                                               nullptr, -1, 1024,
                                               &exceeded);
            CHECK(!bytes);
            CHECK(exceeded);
            CHECK(!fs::exists(out));
            // Exactly at the limit succeeds.
            exceeded = false;
            bytes = session.download_file(base + "/big", {}, out, nullptr,
                                          -1, 4096, &exceeded);
            CHECK(bytes && *bytes == 4096);
            CHECK(!exceeded);
            // get_bytes per-call cap (HLS segment budget), at
            // the decompressed size for gzip.
            CHECK(!session.get_bytes(base + "/big", {}, 1024));
            auto body = session.get_bytes(base + "/big", {}, 4096);
            CHECK(body && body->size() == 4096u);
            CHECK(!session.get_bytes(base + "/gzipbig", {}, 1024));
            // Streaming cap: sink never receives past the limit.
            std::int64_t received = 0;
            exceeded = false;
            auto streamed = session.download_stream(
                base + "/big", {},
                [&](const char*, size_t n) {
                    received += static_cast<std::int64_t>(n);
                    return true;
                },
                nullptr, -1, 1024, &exceeded);
            CHECK(!streamed);
            CHECK(exceeded);
            CHECK(received <= 1024);
        }
        {
            // Endless chunked body vs a small cap: the client
            // aborts mid-transfer (server offered 4 MiB) and no
            // partial file is left behind.
            setenv("YTDLP_CPP_CHUNK_SIZE", "0", 1);  // plain GET
            HttpSession session;
            std::string out = (tmp / "endless.bin").string();
            bool exceeded = false;
            auto bytes = session.download_file(base + "/endless", {}, out,
                                               nullptr, -1, 8192,
                                               &exceeded);
            unsetenv("YTDLP_CPP_CHUNK_SIZE");
            CHECK(!bytes);
            CHECK(exceeded);
            CHECK(!fs::exists(out));
            // Server may have a few chunks in flight, but far
            // less than the 4 MiB it offered.
            CHECK(srv->endless_sent.load() < (1 << 20));
        }
        {
            // Cumulative charging: redirect/retry intermediate
            // bodies and a partial body cut by disconnect are
            // downloaded bytes, not free. The cap binds the
            // whole chain.
            HttpSession session;
            auto fetch = session.fetcher();
            FetchRequest req;
            req.max_bytes = 100000;
            req.url = base + "/redir-body";  // 900 + "echo"
            auto r = fetch(req);
            CHECK(r && !r->failed && r->content == "echo");
            CHECK_EQ(r->downloaded_bytes, 904LL);
            req.max_bytes = 500;  // chain spent before /echo
            r = fetch(req);
            CHECK(r && r->failed);
            CHECK(r->downloaded_bytes >= 500);
            req.max_bytes = 100000;
            req.url = base + "/flaky500";  // 900 (500) + "echo"
            r = fetch(req);
            CHECK(r && !r->failed && r->content == "echo");
            CHECK_EQ(r->downloaded_bytes, 904LL);
            // A chain ending in a refused redirect target
            // still reports the intermediate body: nullopt
            // there charged 900 downloaded bytes as 0.
            req.url = base + "/redir-body-file";
            HttpOptions one_try;
            one_try.retries = 1;
            r = HttpSession(one_try).fetcher()(req);
            CHECK(r && r->failed);
            CHECK_EQ(r->downloaded_bytes, 900LL);
            req.url = base + "/cut";  // 100 of 1000, per attempt
            r = HttpSession(one_try).fetcher()(req);
            CHECK(r && r->failed);
            CHECK(r->downloaded_bytes >= 100);
        }
        srv->stop = true;
        accept_thread.join();
        ::close(srv->listen_fd);
        ::close(srv->listen_fd2);
    }
#endif

    // ---- hedging: slow chunk re-requested on a new connection ----
#if defined(__unix__) || defined(__APPLE__)
    {
        // Local Range server: the first request for one chunk
        // stalls mid-body (throttled-connection simulation); a
        // duplicate request for the same Range is fast. With
        // hedging the download must finish well before the stall
        // ends, byte-identical, with the Range asked twice.
        struct HedgeServer {
            std::string data;
            std::atomic<bool> stop{false};
            std::atomic<bool> delayed_once{false};
            std::atomic<int> delay_ms{3000};
            std::mutex mu;
            std::map<std::int64_t, int> requests;  // range start -> count
            int listen_fd = -1;
            int port = 0;
        };
        auto srv = std::make_shared<HedgeServer>();
        const std::int64_t total = 1 << 20;
        const std::int64_t slow_offset = 512 << 10;
        srv->data.resize(static_cast<size_t>(total));
        for (std::int64_t i = 0; i < total; ++i)
            srv->data[static_cast<size_t>(i)] =
                static_cast<char>((i * 31 + 7) & 0xff);
        srv->listen_fd = ::socket(AF_INET, SOCK_STREAM, 0);
        CHECK(srv->listen_fd >= 0);
        sockaddr_in addr{};
        addr.sin_family = AF_INET;
        addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        addr.sin_port = 0;
        CHECK(::bind(srv->listen_fd,
                     reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == 0);
        CHECK(::listen(srv->listen_fd, 32) == 0);
        socklen_t alen = sizeof(addr);
        ::getsockname(srv->listen_fd,
                      reinterpret_cast<sockaddr*>(&addr), &alen);
        srv->port = ntohs(addr.sin_port);
        std::signal(SIGPIPE, SIG_IGN);
        std::thread accept_thread([srv, slow_offset]() {
            while (!srv->stop.load()) {
                fd_set rf;
                FD_ZERO(&rf);
                FD_SET(srv->listen_fd, &rf);
                timeval tv{0, 100000};
                if (::select(srv->listen_fd + 1, &rf, nullptr, nullptr,
                             &tv) <= 0)
                    continue;
                int fd = ::accept(srv->listen_fd, nullptr, nullptr);
                if (fd < 0) continue;
                std::thread([srv, fd, slow_offset]() {
                    std::string req;
                    char buf[4096];
                    while (req.find("\r\n\r\n") == std::string::npos) {
                        ssize_t n = ::recv(fd, buf, sizeof(buf), 0);
                        if (n <= 0) { ::close(fd); return; }
                        req.append(buf, static_cast<size_t>(n));
                    }
                    std::int64_t begin = 0;
                    std::int64_t end =
                        static_cast<std::int64_t>(srv->data.size()) - 1;
                    bool has_range = false;
                    size_t rp = req.find("bytes=");
                    if (rp != std::string::npos) {
                        has_range = true;
                        begin = std::atoll(req.c_str() + rp + 6);
                        size_t dash = req.find('-', rp);
                        if (dash != std::string::npos)
                            end = std::atoll(req.c_str() + dash + 1);
                    }
                    {
                        std::lock_guard<std::mutex> lock(srv->mu);
                        srv->requests[begin]++;
                    }
                    if (end >= static_cast<std::int64_t>(srv->data.size()))
                        end = static_cast<std::int64_t>(srv->data.size()) - 1;
                    std::string body = srv->data.substr(
                        static_cast<size_t>(begin),
                        static_cast<size_t>(end - begin + 1));
                    std::string head =
                        std::string(has_range
                                        ? "HTTP/1.1 206 Partial Content\r\n"
                                        : "HTTP/1.1 200 OK\r\n") +
                        "Content-Length: " + std::to_string(body.size()) +
                        "\r\n";
                    if (has_range)
                        head += "Content-Range: bytes " +
                                std::to_string(begin) + "-" +
                                std::to_string(end) + "/" +
                                std::to_string(srv->data.size()) + "\r\n";
                    head += "Connection: close\r\n\r\n";
                    auto send_all = [&](const std::string& s) {
                        size_t sent = 0;
                        while (sent < s.size()) {
                            ssize_t n = ::send(fd, s.data() + sent,
                                               s.size() - sent,
                                               MSG_NOSIGNAL);
                            if (n <= 0) return false;
                            sent += static_cast<size_t>(n);
                        }
                        return true;
                    };
                    bool stall = begin == slow_offset &&
                                 !srv->delayed_once.exchange(true);
                    if (stall) {
                        // Headers + a trickle, then stall: the
                        // throttled-connection shape.
                        send_all(head + body.substr(0, 1024));
                        std::this_thread::sleep_for(
                            std::chrono::milliseconds(
                                srv->delay_ms.load()));
                        send_all(body.substr(1024));
                    } else {
                        send_all(head + body);
                    }
                    ::close(fd);
                }).detach();
            }
        });
        std::string url = "http://127.0.0.1:" +
                          std::to_string(srv->port) + "/file.bin";
        setenv("YTDLP_CPP_CHUNK_SIZE", "262144", 1);
        setenv("YTDLP_CPP_PARALLEL", "4", 1);
        setenv("YTDLP_CPP_HEDGE_MS", "300", 1);
        auto count_slow = [&]() {
            std::lock_guard<std::mutex> lock(srv->mu);
            auto it = srv->requests.find(slow_offset);
            return it == srv->requests.end() ? 0 : it->second;
        };
        auto reset_server = [&]() {
            std::lock_guard<std::mutex> lock(srv->mu);
            srv->requests.clear();
            srv->delayed_once = false;
        };
        // File mode.
        {
            reset_server();
            std::int64_t last_progress = -1;
            bool progress_ok = true;
            auto t0 = std::chrono::steady_clock::now();
            HttpSession session;
            auto bytes = session.download_file(
                url, {}, (tmp / "hedge.bin").string(),
                [&](std::int64_t done, std::int64_t tot) {
                    if (done < last_progress || done > total ||
                        tot != total)
                        progress_ok = false;
                    last_progress = done;
                },
                total);
            double secs = std::chrono::duration<double>(
                              std::chrono::steady_clock::now() - t0)
                              .count();
            CHECK(bytes && *bytes == total);
            CHECK_EQ(read_file((tmp / "hedge.bin").string()), srv->data);
            CHECK(count_slow() >= 2);   // duplicate Range was asked
            CHECK(secs < 2.5);          // did not wait out the 3s stall
            CHECK(progress_ok);         // no double counting
            CHECK_EQ(last_progress, total);
        }
        // Stream mode (OrderedChunkAssembler path).
        {
            reset_server();
            std::string got;
            auto t0 = std::chrono::steady_clock::now();
            HttpSession session;
            auto bytes = session.download_stream(
                url, {},
                [&](const char* d, size_t n) {
                    got.append(d, n);
                    return true;
                },
                nullptr, total);
            double secs = std::chrono::duration<double>(
                              std::chrono::steady_clock::now() - t0)
                              .count();
            CHECK(bytes && *bytes == total);
            CHECK_EQ(got, srv->data);
            CHECK(count_slow() >= 2);
            CHECK(secs < 2.5);
        }
        // Hedging off: no duplicate, waits out the (short) stall.
        {
            reset_server();
            srv->delay_ms = 1000;
            setenv("YTDLP_CPP_HEDGE_MS", "0", 1);
            auto t0 = std::chrono::steady_clock::now();
            HttpSession session;
            auto bytes = session.download_file(
                url, {}, (tmp / "hedge-off.bin").string(), nullptr, total);
            double secs = std::chrono::duration<double>(
                              std::chrono::steady_clock::now() - t0)
                              .count();
            CHECK(bytes && *bytes == total);
            CHECK_EQ(read_file((tmp / "hedge-off.bin").string()),
                     srv->data);
            CHECK_EQ(count_slow(), 1);
            CHECK(secs >= 0.9);
        }
        unsetenv("YTDLP_CPP_CHUNK_SIZE");
        unsetenv("YTDLP_CPP_PARALLEL");
        unsetenv("YTDLP_CPP_HEDGE_MS");
        srv->stop = true;
        accept_thread.join();
        ::close(srv->listen_fd);
    }
#endif

    fs::remove_all(tmp);
    {
        RequestThrottle throttle(2.0);
        CHECK_NEAR(throttle.delay_for_next(100.0), 0.0, 1e-9);
        CHECK_NEAR(throttle.delay_for_next(100.5), 1.5, 1e-9);
        CHECK_NEAR(throttle.delay_for_next(103.0), 1.0, 1e-9);
        CHECK_NEAR(throttle.delay_for_next(110.0), 0.0, 1e-9);
        RequestThrottle off(0);
        CHECK_NEAR(off.delay_for_next(0), 0.0, 1e-9);
        CHECK_NEAR(off.delay_for_next(0), 0.0, 1e-9);
    }
    {
        CliDeps deps;
        CHECK(!deps.progress_with_newline);
        auto parsed = parse_cli_args({"--newline", "x"});
        CHECK(parsed.options &&
              parsed.options->progress_with_newline);
    }
    return test_finish("cli");
}
