// Tests for src/cli.{hpp,cpp} + src/http_fetcher.hpp helpers.
// Fixture fetchers only; no real site is contacted.
#include "cli.hpp"
#include "cli_internal.hpp"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <mutex>
#include <random>
#include <sstream>
#include <thread>

#if defined(_WIN32)
#include <process.h>
#endif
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
#include "update.hpp"
#include "process_runner.hpp"
#include "utils_networking.hpp"
#include "utils_str.hpp"
#include "test_common.hpp"

using namespace ytdlp;

namespace {
// Best-effort recursive cleanup that never throws: libstdc++
// remove_all(p, ec) can still throw from its internal directory
// iterator (and is noexcept there, so it aborts); libc++ has the
// same hole. Walk with error_code overloads only, retry briefly
// (a just-exited child may still hold a handle on Windows/macOS),
// and swallow everything -- leftovers in a unique tmp dir are
// harmless, an abort is not.
void cleanup_tree(const std::filesystem::path& root) {
    namespace fs = std::filesystem;
    for (int attempt = 0; attempt < 5; ++attempt) {
        try {
            std::error_code ec;
            if (!fs::exists(root, ec)) return;
            // Collect deepest-first, then remove leaves up.
            std::vector<fs::path> paths;
            for (fs::recursive_directory_iterator it(root, ec), end;
                 !ec && it != end; it.increment(ec)) {
                paths.push_back(it->path());
            }
            std::sort(paths.begin(), paths.end(),
                      [](const fs::path& a, const fs::path& b) {
                          return a.string().size() > b.string().size();
                      });
            for (const auto& q : paths) {
                std::error_code rec;
                fs::remove(q, rec);
            }
            std::error_code rec;
            fs::remove(root, rec);
            if (!fs::exists(root, ec)) return;
        } catch (...) {
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
}
}  // namespace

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
        cleanup_tree(dir);
        { std::error_code ec2; fs::create_directories(dir, ec2); }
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
        cleanup_tree(dir);
    }
#endif
    // ---- argument parsing ----
    {
        auto r = parse_cli_args({"-F", "https://example.com/v"});
        CHECK(r.options && r.options->list_formats);
        CHECK_EQ(r.options->urls.size(), 1u);
    }
    {
        // --check-formats family + list-formats table toggles:
        // one shared dest each, last occurrence wins (upstream
        // store_const/store_true/store_false).
        auto mode = [](std::vector<std::string> a) {
            a.push_back("https://a.example/");
            auto r = parse_cli_args(a);
            return r.options ? r.options->check_formats
                             : CheckFormatsMode::Unset;
        };
        CHECK(mode({}) == CheckFormatsMode::Unset);
        CHECK(mode({"--check-formats"}) == CheckFormatsMode::Selected);
        CHECK(mode({"--check-all-formats"}) == CheckFormatsMode::All);
        CHECK(mode({"--no-check-formats"}) == CheckFormatsMode::None);
        CHECK(mode({"--check-all-formats", "--check-formats"}) ==
              CheckFormatsMode::Selected);
        CHECK(mode({"--check-formats", "--no-check-formats"}) ==
              CheckFormatsMode::None);
        CHECK(mode({"--no-check-formats", "--check-all-formats"}) ==
              CheckFormatsMode::All);
        auto tbl = [](std::vector<std::string> a) {
            a.push_back("https://a.example/");
            auto r = parse_cli_args(a);
            return r.options && r.options->listformats_table;
        };
        CHECK(tbl({}));
        CHECK(tbl({"--list-formats-as-table"}));
        CHECK(!tbl({"--list-formats-old"}));
        CHECK(!tbl({"--no-list-formats-as-table"}));
        CHECK(tbl({"--list-formats-old", "--list-formats-as-table"}));
        CHECK(!tbl({"--list-formats-as-table", "--list-formats-old"}));
        // Flags reject =value; unique prefixes resolve.
        CHECK(!parse_cli_args({"--check-formats=x", "u"}).options);
        CHECK(!parse_cli_args({"--list-formats-old=x", "u"}).options);
        CHECK(mode({"--check-f"}) == CheckFormatsMode::Selected);
        CHECK(mode({"--check-a"}) == CheckFormatsMode::All);
        CHECK(mode({"--no-check-f"}) == CheckFormatsMode::None);
        CHECK(!parse_cli_args({"--check-", "u"}).options);
        // --compat-options list-formats forces the old layout
        // even with --list-formats-as-table (upstream __init__).
        auto rc1 = parse_cli_args({"--compat-options", "list-formats",
                                   "--list-formats-as-table", "u"});
        CHECK(rc1.options && rc1.options->listformats_table &&
              !effective_listformats_table(*rc1.options));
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
        // --print/-O/--print-to-file/--no-simulate wiring.
        auto r = parse_cli_args({"--print", "id,title", "-O",
                                 "before_dl:%(title)s", "--print",
                                 "post_process:filepath",
                                 "--print-to-file", "video:id",
                                 "ids.txt", "--no-simulate",
                                 "https://a.example/"});
        CHECK(r.options);
        CHECK_EQ(r.options->print_templates.size(), 3u);
        CHECK_EQ(r.options->print_templates[0].first, "video");
        CHECK_EQ(r.options->print_templates[1].first, "before_dl");
        CHECK_EQ(r.options->print_to_file.size(), 1u);
        CHECK_EQ(r.options->print_to_file[0][2], "ids.txt");
        CHECK(r.options->no_simulate);
        auto bad = parse_cli_args({"--print", "bogus:id",
                                   "https://a.example/"});
        CHECK(!bad.options);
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

    {
        // -N/--concurrent-fragments: strictly positive in every
        // spelling; anything else is a parse error, never a
        // silent fallback to sequential. (Optparse int syntax
        // and the INT32_MAX cap are covered below.)
        auto r = parse_cli_args({"https://a.example/"});
        CHECK(r.options && r.options->concurrent_fragment_downloads == 1);
        CHECK_EQ(parse_cli_args({"-N", "4", "https://a.example/"})
                     .options->concurrent_fragment_downloads, 4);
        CHECK_EQ(parse_cli_args({"-N4", "https://a.example/"})
                     .options->concurrent_fragment_downloads, 4);
        CHECK_EQ(parse_cli_args({"-jN8", "https://a.example/"})
                     .options->concurrent_fragment_downloads, 8);
        CHECK_EQ(parse_cli_args({"--concurrent-fragments", "16",
                                 "https://a.example/"})
                     .options->concurrent_fragment_downloads, 16);
        CHECK_EQ(parse_cli_args({"--concurrent-fragments=32",
                                 "https://a.example/"})
                     .options->concurrent_fragment_downloads, 32);
        // Large but valid: accepted, capped at 32 by consumers.
        CHECK_EQ(parse_cli_args({"-N", "1000000", "https://a.example/"})
                     .options->concurrent_fragment_downloads, 1000000);
        for (const char* bad : {"0", "-1", "2.5", "4x", "",
                                "inf", "nan"}) {
            CHECK(!parse_cli_args({"--concurrent-fragments", bad,
                                   "https://a.example/"}).options);
            CHECK(!parse_cli_args({std::string("-N") + bad,
                                   "https://a.example/"}).options);
        }
        CHECK(!parse_cli_args({"-N"}).options);
        CHECK(!parse_cli_args({"--concurrent-fragments"}).options);
        // Last spelling wins, like other store options.
        CHECK_EQ(parse_cli_args({"-N", "2", "-N", "6",
                                 "https://a.example/"})
                     .options->concurrent_fragment_downloads, 6);
    }
        // Limits: --min-filesize shares parse_bytes with
        // --max-filesize; the int options follow optparse
        // type=int (0x/0b/0o/leading-0 octal/underscores/sign,
        // decimal whitespace ok, signed/space-prefixed base
        // prefixes invalid, out-of-int64 an explicit error).
        auto rl = parse_cli_args({"--min-filesize", "50k",
                                  "--min-views", "0x10",
                                  "--max-views", "010",
                                  "--age-limit", "0b10010",
                                  "--max-downloads", "1_000",
                                  "--break-per-input",
                                  "https://a.example/"});
        CHECK(rl.options && rl.options->min_filesize &&
              *rl.options->min_filesize == 50 * 1024);
        CHECK(rl.options && rl.options->min_views &&
              *rl.options->min_views == 16);
        CHECK(rl.options && rl.options->max_views &&
              *rl.options->max_views == 8);
        CHECK(rl.options && rl.options->age_limit &&
              *rl.options->age_limit == 18);
        CHECK(rl.options && rl.options->max_downloads &&
              *rl.options->max_downloads == 1000);
        CHECK(rl.options && rl.options->break_per_input);
        auto rl2 = parse_cli_args({"--min-views=-1", "--max-views",
                                   " 5", "--age-limit", "+7",
                                   "--max-downloads", "0",
                                   "--break-per-input",
                                   "--no-break-per-input",
                                   "https://a.example/"});
        CHECK(rl2.options && rl2.options->min_views &&
              *rl2.options->min_views == -1);
        CHECK(rl2.options && rl2.options->max_views &&
              *rl2.options->max_views == 5);
        CHECK(rl2.options && rl2.options->age_limit &&
              *rl2.options->age_limit == 7);
        CHECK(rl2.options && rl2.options->max_downloads &&
              *rl2.options->max_downloads == 0);
        CHECK(rl2.options && !rl2.options->break_per_input);
        for (const char* bad :
             {"1.5", "inf", "nan", "08", "-0x10", " 0x10", "1__0",
              "_10", "10_", "", "99999999999999999999"})
            CHECK(!parse_cli_args({"--min-views", bad,
                                   "https://a.example/"})
                       .options);
        CHECK(!parse_cli_args({"--min-filesize", "50KB",
                               "https://a.example/"})
                   .options);
        CHECK(!parse_cli_args({"--min-filesize", "-5",
                               "https://a.example/"})
                   .options);
        CHECK(!parse_cli_args({"--max-downloads"}).options);
        // View/age skip reason: boundaries pass, missing
        // fields never skip, upstream wording/order.
        {
            Value info = Value::object(
                {{"title", Value("T")},
                 {"view_count", Value(10)},
                 {"age_limit", Value(18)}});
            CliOptions o;
            CHECK(!limits_skip_reason(info, o));
            o.min_views = 10;
            o.max_views = 10;
            o.age_limit = 18;
            CHECK(!limits_skip_reason(info, o));
            o.min_views = 11;
            auto reason = limits_skip_reason(info, o);
            CHECK(reason && *reason ==
                                "Skipping T, because it has not "
                                "reached minimum view count (10/11)");
            o.min_views.reset();
            o.max_views = 9;
            reason = limits_skip_reason(info, o);
            CHECK(reason && *reason ==
                                "Skipping T, because it has "
                                "exceeded the maximum view count "
                                "(10/9)");
            o.max_views.reset();
            o.age_limit = 17;
            reason = limits_skip_reason(info, o);
            CHECK(reason && *reason ==
                                "Skipping \"T\" because it is age "
                                "restricted");
            Value bare = Value::object({{"id", Value("v1")}});
            o.min_views = 100;
            o.max_views = 1;
            CHECK(!limits_skip_reason(bare, o));
        }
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
        // --download-sections validation: malformed ranges,
        // non-finite/oversized timestamps and bad chapter
        // regexes fail at parse time, never silently download all.
        CHECK(!parse_cli_args({"--download-sections", "*10", "u"}).options);
        CHECK(!parse_cli_args({"--download-sections", "*-inf", "u"}).options);
        CHECK(!parse_cli_args({"--download-sections", "*inf-20", "u"}).options);
        CHECK(!parse_cli_args({"--download-sections", "*0-99999999999", "u"}).options);
        CHECK(!parse_cli_args({"--download-sections", "[unclosed", "u"}).options);
        CHECK(parse_cli_args({"--download-sections", "*-30--10",
                              "--download-sections", "*from-url",
                              "u"}).options.has_value());
        {
            // resolve_download_sections mirrors upstream
            // download_range_func: chapters, ranges, from-url.
            Value info = Value::object({});
            info.set("duration", Value(100.0));
            Value ch1 = Value::object({});
            ch1.set("title", Value("Intro"));
            ch1.set("start_time", Value(0.0));
            ch1.set("end_time", Value(10.0));
            Value ch2 = Value::object({});
            ch2.set("title", Value("Main part"));
            ch2.set("start_time", Value(10.0));
            ch2.set("end_time", Value(90.0));
            info.set("chapters", Value(Value::Array({ch1, ch2})));
            std::string sec_err;
            auto ranges = resolve_download_sections(
                {"intro|Main", "*10:15-inf", "*-30--10"}, info,
                &sec_err);
            // "intro" is case-sensitive upstream: only Main hits.
            CHECK(ranges && ranges->size() == 3);
            if (ranges && ranges->size() == 3) {
                CHECK((*ranges)[0].index == 1 &&
                      (*ranges)[0].start_time == 10 &&
                      (*ranges)[0].end_time == 90);
                CHECK((*ranges)[1].start_time == 615);
                CHECK((*ranges)[2].start_time == 70 &&
                      (*ranges)[2].end_time == 90);
            }
            auto none = resolve_download_sections(
                {"no-such-chapter"}, info, &sec_err);
            CHECK(none && none->empty());
            CHECK(!resolve_download_sections({"*20-10"}, info,
                                             &sec_err));
            Value url_info = Value::object({});
            url_info.set("start_time", Value(5.0));
            auto from_url = resolve_download_sections(
                {"*from-url"}, url_info, &sec_err);
            CHECK(from_url && from_url->size() == 1 &&
                  (*from_url)[0].start_time == 5);
            auto from_url_empty = resolve_download_sections(
                {"*from-url"}, Value::object({}), &sec_err);
            CHECK(from_url_empty && from_url_empty->size() == 1 &&
                  (*from_url_empty)[0].start_time == 0);
        // --downloader/--downloader-args: upstream dict-option
        // semantics (oracle-checked against yt-dlp options.py).
        {
            auto d1 = parse_cli_args({"--downloader", "aria2c",
                                      "--downloader",
                                      "dash,m3u8:native",
                                      "--external-downloader",
                                      "http:/opt/my-curl", "u"});
            CHECK(d1.options &&
                  d1.options->external_downloader.size() == 4 &&
                  d1.options->external_downloader["default"] ==
                      "aria2c" &&
                  d1.options->external_downloader["dash"] ==
                      "native" &&
                  d1.options->external_downloader["m3u8"] ==
                      "native" &&
                  d1.options->external_downloader["http"] ==
                      "/opt/my-curl");
            auto d2 = parse_cli_args(
                {"--downloader-args",
                 "aria2c:-x 16 --header \"X: a b\"",
                 "--external-downloader-args", "ffmpeg_i1:-ss 5",
                 "--downloader-args", "curl,wget:--foo", "u"});
            CHECK(d2.options &&
                  d2.options->external_downloader_args["aria2c"] ==
                      std::vector<std::string>(
                          {"-x", "16", "--header", "X: a b"}) &&
                  d2.options->external_downloader_args["ffmpeg_i1"] ==
                      std::vector<std::string>({"-ss", "5"}) &&
                  d2.options->external_downloader_args["curl"] ==
                      std::vector<std::string>({"--foo"}) &&
                  d2.options->external_downloader_args["wget"] ==
                      std::vector<std::string>({"--foo"}) &&
                  d2.options->external_downloader_args_warning
                      .empty());
            // Bare args remap onto the default downloader with
            // the upstream warning; without one they stay
            // "default" (all external downloaders).
            auto d3 = parse_cli_args({"--downloader-args", "-x 16",
                                      "--downloader", "aria2c",
                                      "u"});
            CHECK(d3.options &&
                  d3.options->external_downloader_args.count(
                      "default") == 0 &&
                  d3.options->external_downloader_args["aria2c"] ==
                      std::vector<std::string>({"-x", "16"}) &&
                  d3.options->external_downloader_args_warning
                          .find("given to aria2c") !=
                      std::string::npos);
            auto d4 = parse_cli_args(
                {"--downloader-args", "-x 16", "u"});
            CHECK(d4.options &&
                  d4.options->external_downloader_args["default"] ==
                      std::vector<std::string>({"-x", "16"}) &&
                  d4.options->external_downloader_args_warning
                          .find("all external downloaders") !=
                      std::string::npos);
            // Unknown downloader / bad shlex are parse errors,
            // never a silent native fallback.
            CHECK(!parse_cli_args({"--downloader", "bogus", "u"})
                       .options);
            CHECK(!parse_cli_args(
                       {"--downloader", "http:bogus", "u"})
                       .options);
            CHECK(!parse_cli_args({"--downloader=", "u"}).options);
            CHECK(!parse_cli_args({"--downloader-args",
                                   "aria2c:'unterminated", "u"})
                       .options);
            auto d5 = parse_cli_args({"--hls-prefer-ffmpeg", "u"});
            CHECK(d5.options && d5.options->hls_prefer_native &&
                  !*d5.options->hls_prefer_native);
            auto d6 = parse_cli_args({"--hls-prefer-ffmpeg",
                                      "--hls-prefer-native", "u"});
            CHECK(d6.options && d6.options->hls_prefer_native &&
                  *d6.options->hls_prefer_native);
        }
        }
        CHECK(!parse_cli_args({"--sleep-requests", "inf", "u"}).options);
        // optparse semantics (oracle: yt-dlp 2026.12.12 create_parser):
        // '--format=' is an empty value, not a missing one, so the
        // next arg stays a URL.
        auto ro7 = parse_cli_args({"--format=", "https://a.example/"});
        CHECK(ro7.options && ro7.options->format_spec.empty() &&
              ro7.options->urls.size() == 1);
        // A flag given '=value' is an error, never silently accepted.
        auto ro8 = parse_cli_args({"--help=x"});
        CHECK(!ro8.options &&
              ro8.error == "option --help does not take a value");
        CHECK(!parse_cli_args({"--simulate=true", "u"}).options);
        // Unique long-option prefixes resolve like optparse.
        // --list-forma is ambiguous upstream as well now that
        // --list-formats-as-table/--list-formats-old exist.
        auto ro9 = parse_cli_args({"--list-forma", "https://a.example/"});
        CHECK(!ro9.options &&
              ro9.error.rfind("ambiguous option: --list-forma (", 0) == 0);
        auto ro9b = parse_cli_args({"--list-formats", "https://a.example/"});
        CHECK(ro9b.options && ro9b.options->list_formats);
        auto ro10 = parse_cli_args({"--write-", "https://a.example/"});
        CHECK(!ro10.options &&
              ro10.error.rfind("ambiguous option: --write- (", 0) == 0);
        auto ro11 = parse_cli_args({"--user-age", "UA/1.0",
                                   "https://a.example/"});
        CHECK(ro11.options && ro11.options->user_agent == "UA/1.0");
        CHECK(!parse_cli_args({"--socket-timeout", "1e100", "u"}).options);
        // Batch-56 bounds kept, plus: empty/no-conversion values
        // must not parse as 0, hex floats are not seconds, and a
        // zero socket timeout must not become "no limit".
        for (const char* bad : {"", "+", ".", "nan", "-inf", "0",
                                "-1", "0x10", "86400.1", "1e999"}) {
            CHECK(!parse_cli_args({"--socket-timeout", bad, "u"}).options);
        }
        CHECK(!parse_cli_args({"--socket-timeout=", "u"}).options);
        CHECK(!parse_cli_args({"--sleep-requests", "", "u"}).options);
        CHECK(!parse_cli_args({"--sleep-requests", "nan", "u"}).options);
        auto r_timeout = parse_cli_args(
            {"--socket-timeout", "0.5", "https://a.example/"});
        CHECK(r_timeout.options &&
              r_timeout.options->socket_timeout == 0.5 &&
              r_timeout.options->urls.size() == 1);
        auto r_timeout_max = parse_cli_args(
            {"--socket-timeout=86400", "https://a.example/"});
        CHECK(r_timeout_max.options &&
              r_timeout_max.options->socket_timeout == 86400);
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
        // --add-metadata implies chapters/infojson (tri-state
        // None upstream) unless explicitly disabled.
        auto r7b = parse_cli_args({"--add-metadata",
                                   "https://a.example/"});
        CHECK(r7b.options && !r7b.options->add_chapters &&
              !r7b.options->embed_info_json);
        auto r7c = parse_cli_args({"--add-metadata",
                                   "--no-embed-chapters",
                                   "--no-embed-info-json",
                                   "https://a.example/"});
        CHECK(r7c.options && r7c.options->add_chapters &&
              !*r7c.options->add_chapters &&
              r7c.options->embed_info_json &&
              !*r7c.options->embed_info_json);
        auto r8 = parse_cli_args({"--sponsorblock-mark", "all",
                                  "--parse-metadata", "title:%(artist)s",
                                  "--break-match-filters", "!is_live",
                                  "--print-traffic",
                                  "https://a.example/"});
        CHECK(r8.options &&
              r8.options->sponsorblock_mark.size() == 11 &&
              r8.options->parse_metadata.size() == 1 &&
              r8.options->break_match_filters.size() == 1 &&
              r8.options->debug_printtraffic);
        auto r8b = parse_cli_args(
            {"--match-filters", "!is_live", "--match-filters",
             "like_count > 100", "--download-archive", "arch.txt",
             "--break-on-existing", "--break-on-reject",
             "--force-write-archive", "https://a.example/"});
        CHECK(r8b.options && r8b.options->match_filters.size() == 2 &&
              r8b.options->download_archive == "arch.txt" &&
              r8b.options->break_on_existing &&
              r8b.options->break_on_reject &&
              r8b.options->force_write_download_archive);
        auto r8c = parse_cli_args(
            {"--match-filters", "!is_live", "--no-match-filters",
             "--download-archive", "arch.txt", "--no-download-archive",
             "--break-on-existing", "--no-break-on-existing",
             "https://a.example/"});
        CHECK(r8c.options && r8c.options->match_filters.empty() &&
              r8c.options->download_archive.empty() &&
              !r8c.options->break_on_existing);
        auto r8d = parse_cli_args(
            {"--match-title", "cats", "--reject-title", "dogs",
             "--min-views", "100", "--max-views", "1000",
             "--age-limit", "18", "--break-per-input",
             "https://a.example/"});
        CHECK(r8d.options && r8d.options->match_title == "cats" &&
              r8d.options->reject_title == "dogs" &&
              r8d.options->min_views == 100 &&
              r8d.options->max_views == 1000 &&
              r8d.options->age_limit == 18 &&
              r8d.options->break_per_url);
        auto r8e = parse_cli_args(
            {"--min-views", "abc", "https://a.example/"});
        CHECK(!r8e.options);
        // SponsorBlock category expansion (orderedSet_from_options):
        // all/default aliases, -exclude, accumulation, validation.
        {
            auto m = parse_cli_args({"--sponsorblock-mark",
                                     "all,-preview",
                                     "--sponsorblock-remove", "default",
                                     "--sponsorblock-chapter-title",
                                     "SB %(name)s",
                                     "https://a.example/"});
            CHECK(m.options &&
                  m.options->sponsorblock_mark.size() == 10 &&
                  m.options->sponsorblock_remove.size() == 8 &&
                  m.options->sponsorblock_chapter_title ==
                      "SB %(name)s");
            auto acc = parse_cli_args({"--sponsorblock-mark", "sponsor",
                                       "--sponsorblock-mark",
                                       "intro,-sponsor",
                                       "https://a.example/"});
            CHECK(acc.options &&
                  acc.options->sponsorblock_mark.size() == 1 &&
                  acc.options->sponsorblock_mark[0] == "intro");
            CHECK(!parse_cli_args({"--sponsorblock-mark", "bogus",
                                   "https://a.example/"})
                       .options);
            // poi_highlight/chapter are not removable upstream.
            CHECK(!parse_cli_args({"--sponsorblock-remove", "chapter",
                                   "https://a.example/"})
                       .options);
        }
        // SponsorBlock fetch wiring (fixture deps, no network):
        // mark categories fetch once and set sponsorblock_chapters;
        // --no-sponsorblock and unsupported extractors never fetch;
        // a failed fetch is fail-closed.
        {
            using namespace cli_detail;
            int fetches = 0;
            std::string seen_url;
            CliDeps deps;
            deps.fetch = [&](const FetchRequest& req)
                -> std::optional<FetchResult> {
                ++fetches;
                seen_url = req.url;
                CHECK(req.max_bytes == (8 << 20));
                return FetchResult{
                    R"([{"videoID":"vid1","segments":[{"category":"sponsor","actionType":"skip","segment":[10,20],"videoDuration":120,"description":""}]}])",
                    req.url};
            };
            CliOptions o;
            o.sponsorblock_mark = {"sponsor"};
            Value info = Value::object({
                {"id", Value("vid1")},
                {"extractor_key", Value("Youtube")},
                {"duration", Value(120)},
            });
            std::ostringstream out, err;
            std::string error;
            CHECK(apply_sponsorblock_fetch(info, "Youtube", o, deps,
                                           out, err, &error));
            CHECK_EQ(fetches, 1);
            CHECK(seen_url.find("/api/skipSegments/") !=
                  std::string::npos);
            const Value* chs = info.find("sponsorblock_chapters");
            CHECK(chs && chs->as_array().size() == 1);
            CHECK_EQ(chs->as_array()[0].get_string("category"),
                     "sponsor");
            // --no-sponsorblock: no fetch.
            o.no_sponsorblock = true;
            Value info2 = info;
            CHECK(apply_sponsorblock_fetch(info2, "Youtube", o, deps,
                                           out, err, &error));
            CHECK_EQ(fetches, 1);
            o.no_sponsorblock = false;
            // Unsupported extractor: no fetch, no chapters key.
            Value info3 = Value::object({
                {"id", Value("x")},
                {"extractor_key", Value("Vimeo")},
                {"duration", Value(10)},
            });
            CHECK(apply_sponsorblock_fetch(info3, "Vimeo", o, deps,
                                           out, err, &error));
            CHECK_EQ(fetches, 1);
            CHECK(info3.find("sponsorblock_chapters") == nullptr);
            // Fetch failure: fail-closed after retries.
            CliDeps dead;
            int dead_fetches = 0;
            dead.fetch = [&](const FetchRequest&)
                -> std::optional<FetchResult> {
                ++dead_fetches;
                return std::nullopt;
            };
            Value info4 = Value::object({
                {"id", Value("vid1")},
                {"extractor_key", Value("Youtube")},
                {"duration", Value(120)},
            });
            CHECK(!apply_sponsorblock_fetch(info4, "Youtube", o, dead,
                                            out, err, &error));
            CHECK(!error.empty());
            CHECK_EQ(dead_fetches, 4);  // 1 + extractor_retries(3)
            // Invalid API base: rejected before any fetch.
            o.sponsorblock_api = "https://user:pass@example.com";
            CHECK(!apply_sponsorblock_fetch(info4, "Youtube", o, deps,
                                            out, err, &error));
            CHECK_EQ(fetches, 1);
        }
        auto r9 = parse_cli_args({"--ap-list-mso", "--rm-cache-dir",
                                  "--list-impersonate-targets",
                                  "--extractor-descriptions",
                                  "--no-check-certificates",
                                  "https://a.example/"});
        // --proxy: value, empty = direct, --proxy= must not eat URL.
        auto rp = parse_cli_args({"--proxy", "socks5://u:p@127.0.0.1:1080",
                                  "https://a.example/"});
        CHECK(rp.options && rp.options->proxy &&
              *rp.options->proxy == "socks5://u:p@127.0.0.1:1080" &&
              rp.options->urls.size() == 1);
        auto rp2 = parse_cli_args({"--proxy=", "https://a.example/"});
        CHECK(rp2.options && rp2.options->proxy &&
              rp2.options->proxy->empty() && rp2.options->urls.size() == 1);
        auto rp3 = parse_cli_args({"--proxy", "", "https://a.example/"});
        CHECK(rp3.options && rp3.options->proxy &&
              rp3.options->proxy->empty());
        CHECK(!parse_cli_args({"--proxy"}).options);
        CHECK(r9.options && r9.options->ap_list_mso &&
              r9.options->rm_cachedir &&
              r9.options->list_impersonate_targets &&
              r9.options->list_extractor_descriptions &&
              r9.options->no_check_certificate);
        // --impersonate can never take effect in this build
        // (no TLS-fingerprint transport linked): it must be an
        // explicit unsupported error, not "unknown option" and
        // never silently ignored. Covers the separate-value,
        // inline, empty ("any client") and missing-value forms.
        auto r_imp = parse_cli_args({"--impersonate", "chrome",
                                     "https://a.example/"});
        CHECK(!r_imp.options);
        CHECK(r_imp.error.find("--impersonate is not supported") !=
              std::string::npos);
        CHECK(r_imp.error.find("no impersonate targets are available") !=
              std::string::npos);
        CHECK(!parse_cli_args({"--impersonate=chrome", "https://a.example/"}).options);
        CHECK(!parse_cli_args({"--impersonate=", "https://a.example/"}).options);
        CHECK(!parse_cli_args({"--impersonate"}).options);
        // proxy_for_url: unset / direct / selected / no_proxy.
        HttpOptions unset;
        CHECK(!proxy_for_url(unset, "https://example.com/").has_value());
        HttpOptions direct;
        direct.proxies_set = true;
        direct.proxies = resolve_proxies(std::string(""), {});
        CHECK_EQ(proxy_for_url(direct, "https://example.com/").value_or("x"),
                 "");
        HttpOptions env;
        env.proxies_set = true;
        env.proxies = resolve_proxies(
            std::nullopt, {{"http_proxy", "proxy:8080"},
                           {"no_proxy", "example.com,.internal"}});
        CHECK_EQ(proxy_for_url(env, "http://other.com/").value_or(""),
                 "http://proxy:8080");
        // https falls back to http_proxy; no_proxy bypasses both.
        CHECK_EQ(proxy_for_url(env, "https://other.com/").value_or(""),
                 "http://proxy:8080");
        CHECK_EQ(proxy_for_url(env, "https://example.com/").value_or("x"),
                 "");
        CHECK_EQ(proxy_for_url(env, "https://a.internal/").value_or("x"),
                 "");
        HttpOptions socks;
        socks.proxies_set = true;
        socks.proxies = resolve_proxies(std::string("socks5://h:1080"), {});
        CHECK_EQ(proxy_for_url(socks, "https://example.com/").value_or(""),
                 "socks5h://h:1080");
    }
    {
        // Retry/rate options: upstream numeric validation
        // (oracle: pinned yt-dlp parse_options). Defaults are
        // upstream's; inf/infinite only for retry counts.
        auto d = parse_cli_args({"https://a.example/"});
        CHECK(d.options && d.options->retries == 10 &&
              d.options->fragment_retries == 10 &&
              d.options->file_access_retries == 3 &&
              d.options->extractor_retries == 3 &&
              !d.options->ratelimit &&
              !d.options->throttledratelimit &&
              d.options->concurrent_fragment_downloads == 1 &&
              d.options->retry_sleep.empty());
        auto r = parse_cli_args({"-R", "3", "--fragment-retries=0",
                                 "--file-access-retries", "infinite",
                                 "--extractor-retries", "+5",
                                 "-r", "50K", "--throttled-rate", "100K",
                                 "-N4", "https://a.example/"});
        CHECK(r.options && r.options->retries == 3 &&
              r.options->fragment_retries == 0 &&
              std::isinf(r.options->file_access_retries) &&
              r.options->extractor_retries == 5 &&
              r.options->ratelimit && *r.options->ratelimit == 51200 &&
              r.options->throttledratelimit &&
              *r.options->throttledratelimit == 102400 &&
              r.options->concurrent_fragment_downloads == 4);
        // Python int() syntax for retry counts.
        CHECK(parse_cli_args({"--retries", " 1_000 ", "u"})
                  .options->retries == 1000);
        CHECK(parse_cli_args({"--retries", "-0", "u"})
                  .options->retries == 0);
        CHECK(std::isinf(parse_cli_args({"--retries", "inf", "u"})
                             .options->retries));
        for (const char* bad : {"-1", "1.5", "1e3", "Inf", "INFINITE",
                                "infinity", "nan", "", "abc", "5x",
                                "0x10", "_5", "5_", "5__0"})
            CHECK(!parse_cli_args({"--retries", bad, "u"}).options);
        CHECK(!parse_cli_args({"--retries=", "u"}).options);
        CHECK(!parse_cli_args({"--retries"}).options);
        CHECK(!parse_cli_args({"-R"}).options);
        CHECK(!parse_cli_args({"-R=3", "u"}).options);
        // Huge retry counts are accepted (capped in params).
        CHECK(parse_cli_args(
                  {"--retries", "999999999999999999999999", "u"})
                  .options);
        // Rates: parse_bytes, round-half-even, limit > 0 after
        // rounding, throttled may be 0.
        CHECK(*parse_cli_args({"--limit-rate", "4.2M", "u"})
                   .options->ratelimit == 4404019);
        CHECK(*parse_cli_args({"--rate-limit", "50 K", "u"})
                   .options->ratelimit == 51200);
        CHECK(*parse_cli_args({"-r50k", "u"}).options->ratelimit ==
              51200);
        CHECK(*parse_cli_args({"--limit-rate", "1.5", "u"})
                   .options->ratelimit == 2);
        CHECK(*parse_cli_args({"--limit-rate", "2.5", "u"})
                   .options->ratelimit == 2);  // half-even
        CHECK(*parse_cli_args({"--throttled-rate", "0", "u"})
                   .options->throttledratelimit == 0);
        CHECK(*parse_cli_args({"--throttled-rate", "0.5", "u"})
                   .options->throttledratelimit == 0);
        for (const char* bad : {"0", "0K", "0.5", "0.0001K", "-5",
                                "inf", "nan", "1e3", "50KB", " 50K",
                                "50K ", ".5K", "5.", "+5K", ""})
            CHECK(!parse_cli_args({"--limit-rate", bad, "u"}).options);
        for (const char* bad : {"-5", "inf", "nan", "50KB", ""})
            CHECK(!parse_cli_args({"--throttled-rate", bad, "u"})
                       .options);
        // 1Y exceeds INT64_MAX upstream-accepted; capped here.
        CHECK(*parse_cli_args({"--limit-rate", "1Y", "u"})
                   .options->ratelimit == 9223372036854775807.0);
        // Concurrent fragments: optparse int, strictly positive.
        CHECK(parse_cli_args({"-N", "0x10", "u"})
                  .options->concurrent_fragment_downloads == 16);
        CHECK(parse_cli_args({"--concurrent-fragments", "010", "u"})
                  .options->concurrent_fragment_downloads == 8);
        CHECK(parse_cli_args({"-N", "0b101", "u"})
                  .options->concurrent_fragment_downloads == 5);
        CHECK(parse_cli_args({"-N", "999999999999999999999", "u"})
                  .options->concurrent_fragment_downloads ==
              2147483647LL);
        for (const char* bad : {"0", "-1", "1.5", "inf", "nan", "08",
                                "abc", ""})
            CHECK(!parse_cli_args({"-N", bad, "u"}).options);
        // Retry sleep: types, comma keys, empty erases, exprs.
        auto s = parse_cli_args(
            {"--retry-sleep", "5", "--retry-sleep",
             "fragment:linear=1::2", "--retry-sleep",
             "HTTP,file_access:exp=1:20:3", "u"});
        CHECK(s.options && s.options->retry_sleep.size() == 3);
        CHECK(s.options->retry_sleep.at("http").op == "exp" &&
              s.options->retry_sleep.at("http").start == 1 &&
              s.options->retry_sleep.at("http").limit == 20 &&
              s.options->retry_sleep.at("http").step == 3);
        CHECK(s.options->retry_sleep.at("fragment").op == "linear" &&
              !s.options->retry_sleep.at("fragment").limit &&
              s.options->retry_sleep.at("fragment").step == 2);
        auto s2 = parse_cli_args({"--retry-sleep", "5",
                                  "--retry-sleep", "fragment:2",
                                  "--retry-sleep", "", "u"});
        CHECK(s2.options && s2.options->retry_sleep.size() == 1 &&
              s2.options->retry_sleep.count("fragment"));
        CHECK(parse_cli_args({"--retry-sleep", "1:2", "u"})
                  .options->retry_sleep.at("http")
                  .limit == 2);
        for (const char* bad : {"-1", "inf", "nan", "abc", "bogus:5",
                                "linear=1:2:3:4", "linear=", ".5",
                                "5.", "+5", "1e3", "1::", "86401",
                                "linear=999999999999999999999"})
            CHECK(!parse_cli_args({"--retry-sleep", bad, "u"})
                       .options);
        // Params encoding: defaults, caps, constant vs spec.
        Value p = retry_rate_params(*d.options);
        CHECK(p.find("retries")->as_number() == 10 &&
              p.find("fragment_retries")->as_number() == 10 &&
              p.find("file_access_retries")->as_number() == 3 &&
              p.find("extractor_retries")->as_number() == 3 &&
              p.find("concurrent_fragment_downloads")->as_number() ==
                  1 &&
              !p.find("ratelimit") &&
              !p.find("retry_sleep_functions"));
        auto inf = parse_cli_args({"--retries", "infinite",
                                   "--fragment-retries", "inf",
                                   "--retry-sleep", "5",
                                   "--retry-sleep",
                                   "fragment:linear=1::2",
                                   "--retry-sleep", "extractor:0",
                                   "-r", "50K", "u"});
        Value p2 = retry_rate_params(*inf.options);
        CHECK(p2.find("retries")->as_number() == 2147483647.0 &&
              p2.find("fragment_retries")->as_number() ==
                  2147483647.0 &&
              p2.find("ratelimit")->as_number() == 51200);
        const Value* rsf = p2.find("retry_sleep_functions");
        CHECK(rsf && rsf->find("http")->as_number() == 5 &&
              rsf->find("extractor")->as_number() == 0 &&
              rsf->find("fragment")->is_object() &&
              rsf->find("fragment")->find("op")->as_string() ==
                  "linear");
    }
    {
        // paths/filenames options are wired, not unknown.
        auto r = parse_cli_args({"-P", "/dl", "-P", "temp:/tmp/t",
                                 "--restrict-filenames",
                                 "--windows-filenames",
                                 "--trim-filenames", "12", "-w",
                                 "https://a.example/"});
        CHECK(r.options && r.options->paths.at("home") == "/dl" &&
              r.options->paths.at("temp") == "/tmp/t" &&
              r.options->restrict_filenames &&
              r.options->windows_filenames &&
              *r.options->windows_filenames &&
              r.options->trim_filenames == 12 &&
              r.options->no_overwrites &&
              !r.options->force_overwrites);
        auto r2 = parse_cli_args({"--paths=home,temp:/both",
                                  "--no-restrict-filenames",
                                  "--no-windows-filenames",
                                  "--trim-file-names=0",
                                  "--yes-overwrites", "--continue",
                                  "https://a.example/"});
        CHECK(r2.options && r2.options->paths.at("home") == "/both" &&
              r2.options->paths.at("temp") == "/both" &&
              !r2.options->restrict_filenames &&
              r2.options->windows_filenames &&
              !*r2.options->windows_filenames &&
              r2.options->trim_filenames == 0 &&
              r2.options->force_overwrites &&
              !r2.options->continue_dl);
        auto r3 = parse_cli_args({"--force-overwrites",
                                  "--no-force-overwrites",
                                  "https://a.example/"});
        CHECK(r3.options && !r3.options->force_overwrites &&
              !r3.options->no_overwrites);
        // A colon in a plain path is not a type prefix.
        auto r4 = parse_cli_args({"-P", "/tmp/a:b", "https://a.example/"});
        CHECK(r4.options && r4.options->paths.at("home") == "/tmp/a:b");
        // Unsupported --paths types and bad trim fail explicitly.
        CHECK(!parse_cli_args({"-P", "subtitle:/s",
                               "https://a.example/"}).options);
        CHECK(!parse_cli_args({"--trim-filenames", "-1",
                               "https://a.example/"}).options);
        CHECK(!parse_cli_args({"--trim-filenames", "lots",
                               "https://a.example/"}).options);
        CHECK(!parse_cli_args({"-P"}).options);
        // --cache-dir / --no-cache-dir share one dest upstream:
        // the last one wins, in both orders.
        auto rc1 = parse_cli_args(
            {"--cache-dir", "/tmp/c1", "https://a.example/"});
        CHECK(rc1.options && rc1.options->cache_dir == "/tmp/c1" &&
              !rc1.options->no_cache_dir);
        auto rc2 = parse_cli_args(
            {"--cache-dir=/tmp/c2", "--no-cache-dir", "https://a.example/"});
        CHECK(rc2.options && rc2.options->no_cache_dir &&
              rc2.options->cache_dir.empty());
        auto rc3 = parse_cli_args(
            {"--no-cache-dir", "--cache-dir", "/tmp/c3",
             "https://a.example/"});
        CHECK(rc3.options && !rc3.options->no_cache_dir &&
              rc3.options->cache_dir == "/tmp/c3");
        // Empty/missing values and values on flag options are
        // explicit errors, never silently swallowed.
        CHECK(!parse_cli_args({"--cache-dir"}).options);
        CHECK(!parse_cli_args({"--cache-dir=", "https://a.example/"})
                   .options);
        CHECK(!parse_cli_args({"--no-cache-dir=x", "https://a.example/"})
                   .options);
        CHECK(!parse_cli_args({"--rm-cache-dir=x", "https://a.example/"})
                   .options);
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
    {
        // Network / geo options (upstream oracle: parseOpts).
        auto n1 = parse_cli_args({"--proxy", "http://127.0.0.1:8080",
                                  "--geo-verification-proxy",
                                  "socks5://127.0.0.1:1080",
                                  "--enable-file-urls",
                                  "https://a.example/"});
        CHECK(n1.options && n1.options->proxy &&
              *n1.options->proxy == "http://127.0.0.1:8080" &&
              n1.options->geo_verification_proxy &&
              *n1.options->geo_verification_proxy ==
                  "socks5://127.0.0.1:1080" &&
              n1.options->enable_file_urls);
        // --proxy= is explicit direct: empty value, next arg
        // stays a URL (never consumed as the proxy value).
        auto n2 = parse_cli_args({"--proxy=", "https://a.example/"});
        CHECK(n2.options && n2.options->proxy &&
              n2.options->proxy->empty() &&
              n2.options->urls.size() == 1);
        auto n3 = parse_cli_args({"--proxy", "", "https://a.example/"});
        CHECK(n3.options && n3.options->proxy &&
              n3.options->proxy->empty());
        CHECK(!parse_cli_args({"--proxy"}).options);
        CHECK(!parse_cli_args({"--proxy", "http://a b/",
                               "https://a.example/"}).options);
        // -4/-6/--source-address share one dest; last wins.
        auto n4 = parse_cli_args({"-4", "https://a.example/"});
        CHECK(n4.options && n4.options->source_address &&
              *n4.options->source_address == "0.0.0.0");
        auto n5 = parse_cli_args({"-4", "-6", "https://a.example/"});
        CHECK(n5.options && n5.options->source_address &&
              *n5.options->source_address == "::");
        auto n6 = parse_cli_args({"--force-ipv4", "--source-address",
                                  "::1", "https://a.example/"});
        CHECK(n6.options && n6.options->source_address &&
              *n6.options->source_address == "::1");
        CHECK(!parse_cli_args({"--source-address", "eth0",
                               "https://a.example/"}).options);
        // --xff family: default/never/country/CIDR + aliases.
        auto x1 = parse_cli_args({"--xff", "JP", "https://a.example/"});
        CHECK(x1.options && x1.options->geo_bypass == "JP");
        auto x2 = parse_cli_args(
            {"--geo-bypass-ip-block", "203.0.113.0/24",
             "https://a.example/"});
        CHECK(x2.options &&
              x2.options->geo_bypass == "203.0.113.0/24");
        auto x3 = parse_cli_args({"--no-geo-bypass",
                                  "https://a.example/"});
        CHECK(x3.options && x3.options->geo_bypass == "never");
        auto x4 = parse_cli_args({"--geo-bypass-country", "JP",
                                  "--geo-bypass",
                                  "https://a.example/"});
        CHECK(x4.options && x4.options->geo_bypass == "default");
        CHECK(!parse_cli_args({"--xff", "JPN",
                               "https://a.example/"}).options);
        CHECK(!parse_cli_args({"--xff", "999.0.0.0/24",
                               "https://a.example/"}).options);
        CHECK(!parse_cli_args({"--xff", "203.0.113.7",
                               "https://a.example/"}).options);
        // Unknown 2-letter code is accepted upstream.
        CHECK(parse_cli_args({"--xff", "XX", "https://a.example/"})
                  .options);
        // --impersonate: explicit error, never silent.
        auto im = parse_cli_args({"--impersonate", "chrome",
                                  "https://a.example/"});
        CHECK(!im.options &&
              im.error.find("impersonate") != std::string::npos);

    {
        // Verbosity/display options (worker06): tri-state quiet /
        // noprogress, templates, delta, color, pages.
        auto r = parse_cli_args({"-qv", "https://a.example/"});
        CHECK(r.options && r.options->quiet && *r.options->quiet &&
              r.options->verbose);
        auto r2 = parse_cli_args({"-q", "--no-quiet", "--no-progress",
                                  "--progress", "--no-warnings",
                                  "https://a.example/"});
        CHECK(r2.options && r2.options->quiet && !*r2.options->quiet &&
              r2.options->noprogress && !*r2.options->noprogress &&
              r2.options->no_warnings);
        auto r3 = parse_cli_args(
            {"--progress-template", "DL %(progress.eta)s",
             "--progress-template", "postprocess:PP %(info.id)s",
             "--progress-template", "download,download-title:T",
             "--progress-delta", "0.5", "--color", "stderr:always",
             "--color", "never", "--dump-pages", "--write-pages",
             "--load-pages", "https://a.example/"});
        CHECK(r3.options &&
              r3.options->progress_template.at("download") == "T" &&
              r3.options->progress_template.at("download-title") == "T" &&
              r3.options->progress_template.at("postprocess") ==
                  "PP %(info.id)s" &&
              r3.options->progress_delta == 0.5 &&
              r3.options->color.at("stdout") == "never" &&
              r3.options->color.at("stderr") == "never" &&
              r3.options->dump_intermediate_pages &&
              r3.options->write_pages && r3.options->load_pages);
        auto r4 = parse_cli_args({"--no-colors", "--color",
                                  "stdout:always", "https://a.example/"});
        CHECK(r4.options && r4.options->color.at("stdout") == "always" &&
              r4.options->color.at("stderr") == "no_color");
        CHECK(!parse_cli_args({"--color", "bogus", "u"}).options);
        CHECK(!parse_cli_args({"--color", "stderr:bogus", "u"}).options);
        CHECK(!parse_cli_args({"--progress-delta", "-1", "u"}).options);
        CHECK(!parse_cli_args({"--progress-delta", "nan", "u"}).options);
        CHECK(!parse_cli_args({"--progress-delta", "inf", "u"}).options);
        CHECK(!parse_cli_args({"--progress-delta", "soon", "u"}).options);
    }
    // ---- input/search options (oracle: 14 option cases) ----
    {
        auto r = parse_cli_args({"--no-playlist", "https://a.example/"});
        CHECK(r.options && r.options->noplaylist);
        r = parse_cli_args(
            {"--no-playlist", "--yes-playlist", "https://a.example/"});
        CHECK(r.options && !r.options->noplaylist);  // last wins
        r = parse_cli_args(
            {"--yes-playlist", "--no-playlist", "https://a.example/"});
        CHECK(r.options && r.options->noplaylist);
        r = parse_cli_args(
            {"--force-generic-extractor", "https://a.example/"});
        CHECK(r.options && r.options->force_generic_extractor);
        CHECK(!parse_cli_args({"--force-generic-extractor=true",
                               "https://a.example/"})
                   .options);
        CHECK(!parse_cli_args({"--no-playlist=true", "https://a.example/"})
                   .options);
        CHECK(!parse_cli_args({"--no-force-generic-extractor",
                               "https://a.example/"})
                   .options);
        r = parse_cli_args({"--default-search", "auto", "python"});
        CHECK(r.options && r.options->default_search &&
              *r.options->default_search == "auto");
        r = parse_cli_args({"--default-search=ytsearch5", "python"});
        CHECK(r.options && r.options->default_search &&
              *r.options->default_search == "ytsearch5");
        // Explicit empty value does not consume the URL.
        r = parse_cli_args({"--default-search=", "python"});
        CHECK(r.options && r.options->default_search &&
              r.options->default_search->empty());
        CHECK_EQ(r.options->urls.size(), size_t(1));
        // Missing value consumes the next arg, even "--".
        r = parse_cli_args({"--default-search", "--", "python"});
        CHECK(r.options && r.options->default_search &&
              *r.options->default_search == "--");
        r = parse_cli_args({"https://a.example/"});
        CHECK(r.options && !r.options->default_search &&
              !r.options->noplaylist &&
              !r.options->force_generic_extractor);
    }

    {
        // headers/impersonate (worker09): --user-agent/--referer/
        // --add-headers parse + merge, --impersonate explicit error.
        auto h1 = parse_cli_args({"--user-agent", "UA1", "--referer",
                                  "https://r.example/",
                                  "--add-headers", "X-Foo: bar:baz",
                                  "--add-headers", "x-foo:second",
                                  "https://a.example/"});
        CHECK(h1.options && h1.options->user_agent == "UA1" &&
              h1.options->referer == "https://r.example/" &&
              h1.options->headers.size() == 1 &&
              h1.options->headers.at("x-foo") == "second");
        // --opt= is an explicit empty value, URL not consumed.
        auto h2 = parse_cli_args({"--user-agent=", "https://a.example/"});
        CHECK(h2.options && h2.options->user_agent == "" &&
              h2.options->urls.size() == 1);
        auto h3 = parse_cli_args({"--add-headers", "X:", "u"});
        CHECK(h3.options && h3.options->headers.at("x") == "");
        // Value kept verbatim after the first colon.
        auto h4 = parse_cli_args({"--add-headers", "X_Y: v", "u"});
        CHECK(h4.options && h4.options->headers.at("x_y") == " v");
        // Malformed FIELD (upstream [\\w-]+) is an explicit error.
        CHECK(!parse_cli_args({"--add-headers", "BadHeader", "u"}).options);
        CHECK(!parse_cli_args({"--add-headers", ":v", "u"}).options);
        CHECK(!parse_cli_args({"--add-headers", "X : v", "u"}).options);
        CHECK(!parse_cli_args({"--add-headers", "X-A,X-B: v", "u"}).options);
        // CRLF/control smuggling rejected at parse time.
        CHECK(!parse_cli_args({"--add-headers", "X: v\r\nInjected: 1", "u"})
                   .options);
        CHECK(!parse_cli_args({"--user-agent", "a\r\nb", "u"}).options);
        CHECK(!parse_cli_args({"--referer", "a\nb", "u"}).options);
        // --user-agent/--referer beat same-name --add-headers,
        // regardless of order (pinned-oracle net effect).
        auto h5 = parse_cli_args({"--add-headers", "User-Agent:AH",
                                  "--user-agent", "UA1",
                                  "--referer", "https://r.example/",
                                  "--add-headers", "Referer:AH", "u"});
        auto hh5 = cli_http_headers(*h5.options);
        CHECK(hh5.at("User-Agent") == "UA1" &&
              hh5.at("Referer") == "https://r.example/" &&
              !hh5.count("user-agent") && !hh5.count("referer"));
        // Cookie header: excluded from sent headers, jar-scoped
        // to the input host (subdomains yes, other hosts no).
        auto h6 = parse_cli_args({"--add-headers", "Cookie: a=b; c=d",
                                  "https://www.example.com/watch"});
        CHECK(h6.options &&
              !cli_http_headers(*h6.options).count("cookie"));
        YoutubeDLCookieJar jar;
        apply_cli_header_cookies(*h6.options, jar);
        auto scoped = jar.get_cookie_header("https://www.example.com/");
        auto sub = jar.get_cookie_header("https://sub.www.example.com/");
        CHECK(scoped && scoped->find("a=b") != std::string::npos);
        CHECK(sub && sub->find("a=b") != std::string::npos);
        CHECK(!jar.get_cookie_header("https://other.example.net/"));
        CHECK(!jar.get_cookie_header("http://www.example.com/"));
        // Set-Cookie attributes in a Cookie header are rejected.
        CHECK(!parse_cli_args(
                   {"--add-headers", "Cookie: a=b; Domain=example.com",
                    "u"})
                   .options);
        // --impersonate: explicit error, never silent (incl. empty).
        auto im = parse_cli_args({"--impersonate", "chrome", "u"});
        CHECK(!im.options &&
              im.error.find("impersonate") != std::string::npos);
        CHECK(!parse_cli_args({"--impersonate=", "u"}).options);
    }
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
    // Unique per process: a fixed name collides with leftovers
    // from a crashed/parallel run, and deleting another run's
    // tree is what made cleanup fail on macOS/Windows CI.
    fs::path tmp;
    {
        long pid =
#if defined(_WIN32)
            static_cast<long>(_getpid());
#else
            static_cast<long>(::getpid());
#endif
        std::random_device rd;
        tmp = fs::temp_directory_path() /
              ("ytdlp-cpp-test-cli-" + std::to_string(pid) + "-" +
               std::to_string(rd()));
    }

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
            std::atomic<bool> release_head{false};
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
                    if (begin == 0) {
                        // Stall until the test has sampled the
                        // requested offsets and releases the head
                        // (30s cap only so a failed CHECK cannot
                        // wedge this detached thread forever).
                        for (int i = 0; i < 6000 &&
                             !srv->release_head.load(); ++i)
                            std::this_thread::sleep_for(
                                std::chrono::milliseconds(5));
                    }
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
        // Head chunk stalls until released. Sample once the
        // requested-offset set has been quiescent for 250ms
        // (workers had their chance to over-fetch; a fixed
        // sleep either wastes seconds or, under load, samples
        // before the workers even ran). At least the 4 workers'
        // initial chunks must be visible first, and exceeding
        // the bound breaks out at once so a regression fails
        // fast instead of after the full stall.
        std::int64_t distinct_requested = 0;
        {
            size_t last_size = 0;
            auto stable_since = std::chrono::steady_clock::now();
            auto deadline = stable_since + std::chrono::seconds(20);
            while (std::chrono::steady_clock::now() < deadline) {
                size_t size;
                {
                    std::lock_guard<std::mutex> lock(srv->mu);
                    size = srv->requests.size();
                }
                distinct_requested =
                    static_cast<std::int64_t>(size) * (512 << 10);
                if (distinct_requested > (6 << 20)) break;
                if (size != last_size) {
                    last_size = size;
                    stable_since = std::chrono::steady_clock::now();
                } else if (size >= 4 &&
                           std::chrono::steady_clock::now() -
                                   stable_since >=
                               std::chrono::milliseconds(250)) {
                    break;
                }
                std::this_thread::sleep_for(
                    std::chrono::milliseconds(10));
            }
        }
        srv->release_head = true;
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

    // ---- per-connection burst cut: sub-range / plain resume ----
#if defined(__unix__) || defined(__APPLE__)
    {
        // Every connection delivers a bounded burst, then
        // drops mid-body (Content-Length promises more): the
        // Termux/googlevideo ~800KiB boundary shape.  A chunk
        // larger than the burst can never complete if retries
        // restart it from its offset; resume must re-request
        // only the missing tail.  /chunk bursts 100KiB against
        // 512KiB chunks, /plain bursts 800KiB against a plain
        // GET (chunking disabled).
        struct BurstServer {
            std::atomic<bool> stop{false};
            int listen_fd = -1;
            int port = 0;
            std::mutex mu;
            std::vector<std::int64_t> begins;
        };
        auto srv = std::make_shared<BurstServer>();
        const std::int64_t total = 2 << 20;
        srv->listen_fd = ::socket(AF_INET, SOCK_STREAM, 0);
        CHECK(srv->listen_fd >= 0);
        sockaddr_in addr{};
        addr.sin_family = AF_INET;
        addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        addr.sin_port = 0;
        CHECK(::bind(srv->listen_fd,
                     reinterpret_cast<sockaddr*>(&addr),
                     sizeof(addr)) == 0);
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
                if (::select(srv->listen_fd + 1, &rf, nullptr,
                             nullptr, &tv) <= 0)
                    continue;
                int fd = ::accept(srv->listen_fd, nullptr, nullptr);
                if (fd < 0) continue;
                std::thread([srv, fd, total]() {
                    std::string req;
                    char buf[4096];
                    while (req.find("\r\n\r\n") ==
                           std::string::npos) {
                        ssize_t n =
                            ::recv(fd, buf, sizeof(buf), 0);
                        if (n <= 0) {
                            ::close(fd);
                            return;
                        }
                        req.append(buf, static_cast<size_t>(n));
                    }
                    std::int64_t begin = 0;
                    std::int64_t end = total - 1;
                    bool ranged = false;
                    size_t rp = req.find("bytes=");
                    if (rp != std::string::npos) {
                        ranged = true;
                        begin = std::atoll(req.c_str() + rp + 6);
                        size_t dash = req.find('-', rp);
                        if (dash != std::string::npos &&
                            dash + 1 < req.size() &&
                            std::isdigit(static_cast<unsigned char>(
                                req[dash + 1])))
                            end = std::atoll(req.c_str() + dash + 1);
                    }
                    {
                        std::lock_guard<std::mutex> lock(srv->mu);
                        srv->begins.push_back(begin);
                    }
                    if (end >= total) end = total - 1;
                    std::int64_t len = end - begin + 1;
                    std::int64_t burst =
                        req.find("/plain") != std::string::npos
                            ? 800 * 1024
                            : 100 * 1024;
                    std::int64_t send_len = std::min(len, burst);
                    std::string body(
                        static_cast<size_t>(send_len), '\0');
                    for (std::int64_t i = 0; i < send_len; ++i)
                        body[static_cast<size_t>(i)] =
                            static_cast<char>(
                                ((begin + i) * 31 + 7) & 0xff);
                    std::string head =
                        ranged
                            ? "HTTP/1.1 206 Partial Content\r\n"
                              "Content-Length: " +
                                  std::to_string(len) +
                                  "\r\nContent-Range: bytes " +
                                  std::to_string(begin) + "-" +
                                  std::to_string(end) + "/" +
                                  std::to_string(total) +
                                  "\r\nConnection: close\r\n\r\n"
                            : "HTTP/1.1 200 OK\r\n"
                              "Content-Length: " +
                                  std::to_string(len) +
                                  "\r\nConnection: close\r\n\r\n";
                    auto send_all = [&](const std::string& s) {
                        size_t sent = 0;
                        while (sent < s.size()) {
                            ssize_t n = ::send(
                                fd, s.data() + sent,
                                s.size() - sent, MSG_NOSIGNAL);
                            if (n <= 0) return;
                            sent += static_cast<size_t>(n);
                        }
                    };
                    send_all(head);
                    send_all(body);
                    ::close(fd);  // drop mid-body when burst < len
                }).detach();
            }
        });
        std::string base =
            "http://127.0.0.1:" + std::to_string(srv->port);
        std::string want(static_cast<size_t>(total), '\0');
        for (std::int64_t i = 0; i < total; ++i)
            want[static_cast<size_t>(i)] =
                static_cast<char>((i * 31 + 7) & 0xff);
        fs::create_directories(tmp);
        // Chunked: 512KiB chunks, 100KiB bursts.
        setenv("YTDLP_CPP_CHUNK_SIZE", "524288", 1);
        setenv("YTDLP_CPP_PARALLEL", "1", 1);
        setenv("YTDLP_CPP_HEDGE_MS", "0", 1);
        {
            std::string path = (tmp / "burst-chunk.bin").string();
            HttpSession session;
            auto result = session.download_file(
                base + "/chunk", {}, path, nullptr, total);
            CHECK(result && *result == total);
            CHECK(read_file(path) == want);
        }
        // Plain GET: 800KiB bursts, resume from the partial.
        setenv("YTDLP_CPP_CHUNK_SIZE", "0", 1);
        {
            std::string path = (tmp / "burst-plain.bin").string();
            HttpSession session;
            auto result = session.download_file(
                base + "/plain", {}, path, nullptr, total);
            CHECK(result && *result == total);
            CHECK(read_file(path) == want);
        }
        {
            std::lock_guard<std::mutex> lock(srv->mu);
            // Resume points prove tails were re-requested, not
            // whole chunks/files restarted.
            CHECK(std::find(srv->begins.begin(), srv->begins.end(),
                            100 * 1024) != srv->begins.end());
            CHECK(std::find(srv->begins.begin(), srv->begins.end(),
                            800 * 1024) != srv->begins.end());
        }
        unsetenv("YTDLP_CPP_CHUNK_SIZE");
        unsetenv("YTDLP_CPP_PARALLEL");
        unsetenv("YTDLP_CPP_HEDGE_MS");
        srv->stop = true;
        accept_thread.join();
        ::close(srv->listen_fd);
    }
#endif

    cleanup_tree(tmp);
    { std::error_code ec; fs::create_directories(tmp, ec); }
    {
        std::ostringstream out, err;
        int rc = run_cli({"--help"}, fixture_deps(), out, err);
        CHECK_EQ(rc, 0);
        CHECK(out.str().find("Usage:") != std::string::npos);
    }
    {
        // --list-impersonate-targets: upstream-compatible first
        // line, plus why the list is empty in this build.
        std::ostringstream out, err;
        int rc = run_cli({"--list-impersonate-targets"},
                         fixture_deps(), out, err);
        CHECK_EQ(rc, 0);
        CHECK(out.str().rfind("No impersonate targets available\n", 0) == 0);
        CHECK(out.str().find("not supported in this build") !=
              std::string::npos);
        CHECK(out.str().find("curl_cffi/curl-impersonate is not linked") !=
              std::string::npos);
        // --impersonate: usage error (2), explicit reason, and
        // no download attempt.
        std::ostringstream out2, err2;
        CHECK_EQ(run_cli({"--impersonate", "chrome",
                          "https://example.com/video.mp4"},
                         fixture_deps(), out2, err2),
                 2);
        CHECK(err2.str().find("--impersonate is not supported") !=
              std::string::npos);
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
    // ---- input/search end to end ----
    {
        // gvsearch fixture: --default-search and the "all"
        // suffix both reach GoogleSearch (previously the CLI
        // rejected gvsearchall: and bare search terms).
        CliDeps deps = fixture_deps();
        auto inner = deps.fetch;
        deps.fetch = [inner](const FetchRequest& req)
            -> std::optional<FetchResult> {
            if (req.url == "http://www.google.com/search")
                return FetchResult{
                    "<html><body><div class=\"dXiKIc\">"
                    "<a href=\"https://www.youtube.com/watch?v=aaa111\">"
                    "one</a></div></body></html>",
                    req.url};
            return inner(req);
        };
        std::ostringstream out, err;
        CHECK_EQ(run_cli({"-j", "--default-search", "gvsearch",
                          "test query"},
                         deps, out, err),
                 0);
        CHECK(out.str().find("aaa111") != std::string::npos);
        out.str(""); err.str("");
        CHECK_EQ(run_cli({"-j", "gvsearchall:test query"}, deps, out, err),
                 0);
        CHECK(out.str().find("aaa111") != std::string::npos);
        // Search keys whose name does not end in "search", and
        // "all" suffixes, pass normalize (fetch then fails in
        // the fixture, but not as an unsupported scheme).
        for (const char* u :
             {"ytsearchall:cats", "nicosearchdate:cats",
              "prxstories5:cats", "rkfnsearchall:cats"}) {
            out.str(""); err.str("");
            run_cli({u}, fixture_deps(), out, err);
            CHECK(err.str().find("unsupported URL scheme") ==
                  std::string::npos);
        }
        // Invalid search suffixes stay explicit errors.
        out.str(""); err.str("");
        CHECK_EQ(run_cli({"ytsearch0:cats"}, fixture_deps(), out, err), 1);
        CHECK(err.str().find("unsupported URL scheme") !=
              std::string::npos);
        // Bare host without slash: fixup_error upstream, not
        // an https rewrite. Host/path is repaired by Generic.
        out.str(""); err.str("");
        CHECK_EQ(run_cli({"example.com"}, fixture_deps(), out, err), 1);
        CHECK(err.str().find("is not a valid URL") != std::string::npos);
        out.str(""); err.str("");
        CHECK_EQ(run_cli({"-F", "example.com/video.mp4"}, fixture_deps(),
                         out, err),
                 0);
        out.str(""); err.str("");
        CHECK_EQ(run_cli({"-F", "//example.com/video.mp4"},
                         fixture_deps(), out, err),
                 0);
        // --default-search error / auto_warning reach Generic.
        out.str(""); err.str("");
        CHECK_EQ(run_cli({"--default-search", "error",
                          "example.com/video.mp4"},
                         fixture_deps(), out, err),
                 1);
        out.str(""); err.str("");
        CHECK_EQ(run_cli({"--default-search", "auto_warning", "url"},
                         fixture_deps(), out, err),
                 1);
        // CommonMistakesIE (integrated extractor) claims the
        // bare "url" input before Generic's default_search
        // handling, with upstream's dedicated message.
        CHECK(err.str().find("doesn't make any sense") !=
              std::string::npos);
        // --force-generic-extractor: top level forced (a search
        // input is fetched as a URL and fails), but Generic's
        // url_result hop is not forced, so default-search
        // still reaches the search extractor.
        out.str(""); err.str("");
        CHECK_EQ(run_cli({"--force-generic-extractor", "ytsearch:cats"},
                         fixture_deps(), out, err),
                 1);
        out.str(""); err.str("");
        CHECK_EQ(run_cli({"-j", "--force-generic-extractor",
                          "--default-search", "gvsearch", "test query"},
                         deps, out, err),
                 0);
        CHECK(out.str().find("aaa111") != std::string::npos);
    }
    {
        // --rm-cache-dir actually deletes, needs no URL, and a
        // refusal aborts with an explicit error (upstream
        // pre_process semantics).
        namespace fs = std::filesystem;
        fs::path cdir = tmp / "rm-cache";
        fs::create_directories(cdir / "sec");
        { std::ofstream fp(cdir / "sec" / "k.json"); fp << "{}"; }
        std::ostringstream out, err;
        CHECK_EQ(run_cli({"--cache-dir", cdir.string(), "--rm-cache-dir"},
                         fixture_deps(), out, err),
                 0);
        CHECK(!fs::exists(cdir));
        CHECK(out.str().find("Removing cache dir " + cdir.string() +
                             " ...") != std::string::npos);
        // Missing dir: still 0, two dots.
        std::ostringstream out2, err2;
        CHECK_EQ(run_cli({"--cache-dir", cdir.string(), "--rm-cache-dir"},
                         fixture_deps(), out2, err2),
                 0);
        CHECK(out2.str().find("Removing cache dir " + cdir.string() +
                              " ..\n") != std::string::npos);
        // --no-cache-dir + --rm-cache-dir: message, no deletion.
        fs::create_directories(cdir);
        { std::ofstream fp(cdir / "keep"); fp << "x"; }
        std::ostringstream out3, err3;
        CHECK_EQ(run_cli({"--cache-dir", cdir.string(), "--no-cache-dir",
                          "--rm-cache-dir"},
                         fixture_deps(), out3, err3),
                 0);
        CHECK(fs::exists(cdir / "keep"));
        CHECK(out3.str().find("Cache is disabled") != std::string::npos);
        // A dir that does not look like a cache dir is refused
        // and left untouched.
        fs::path plain = tmp / "plain_xyz";
        fs::create_directories(plain);
        { std::ofstream fp(plain / "keep"); fp << "x"; }
        std::ostringstream out4, err4;
        CHECK_EQ(run_cli({"--cache-dir", plain.string(), "--rm-cache-dir"},
                         fixture_deps(), out4, err4),
                 1);
        CHECK(fs::exists(plain / "keep"));
        CHECK(err4.str().find("does not look like a cache dir") !=
              std::string::npos);
#if defined(__unix__) || defined(__APPLE__)
        // A symlinked cache root is refused; target survives.
        fs::path link = tmp / "link-cache";
        std::error_code ec;
        fs::create_directory_symlink(cdir, link, ec);
        if (!ec) {
            std::ostringstream out5, err5;
            CHECK_EQ(run_cli({"--cache-dir", link.string(),
                              "--rm-cache-dir"},
                             fixture_deps(), out5, err5),
                     1);
            CHECK(fs::exists(cdir / "keep"));
        }
#endif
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
        // Verbosity/display behaviour on the fixture download.
        std::string tmpl = (tmp / "verb-%(id)s.%(ext)s").string();
        {
            std::ostringstream out, err;
            int rc = run_cli({"-q", "-o", tmpl,
                              "https://example.com/video.mp4"},
                             fixture_deps(), out, err);
            CHECK_EQ(rc, 0);
            CHECK(out.str().empty());
            CHECK(err.str().find("[download]") == std::string::npos);
        }
        {
            // --progress overrides quiet for the bar only.
            std::ostringstream out, err;
            int rc = run_cli({"-q", "--progress", "--force-overwrites",
                              "-o", tmpl, "https://example.com/video.mp4"},
                             fixture_deps(), out, err);
            CHECK_EQ(rc, 0);
            CHECK(out.str().empty());
            CHECK(err.str().find("[download]") != std::string::npos);
            CHECK(err.str().find("Destination") == std::string::npos);
        }
        {
            std::ostringstream out, err;
            int rc = run_cli({"--no-progress", "--force-overwrites", "-o",
                              tmpl, "https://example.com/video.mp4"},
                             fixture_deps(), out, err);
            CHECK_EQ(rc, 0);
            CHECK(err.str().find("Destination") != std::string::npos);
            CHECK(err.str().find("11B") == std::string::npos);
            CHECK(out.str().find("100%") != std::string::npos);
        }
        {
            // quiet+verbose: screen log moves to stderr.
            std::ostringstream out, err;
            int rc = run_cli({"-q", "-v", "-s",
                              "https://example.com/video.mp4"},
                             fixture_deps(), out, err);
            CHECK_EQ(rc, 0);
            CHECK(out.str().empty());
            CHECK(err.str().find("[debug]") != std::string::npos);
            CHECK(err.str().find("Selected format") != std::string::npos);
        }
        {
            std::ostringstream out, err;
            int rc = run_cli({"-v", "-s", "https://example.com/video.mp4"},
                             fixture_deps(), out, err);
            CHECK_EQ(rc, 0);
            CHECK(err.str().find("[debug] quiet=false") !=
                  std::string::npos);
            CHECK(out.str().find("Selected format") != std::string::npos);
        }
        {
            // Progress template + delta throttling.
            CliDeps deps = fixture_deps();
            deps.download_file =
                [](const std::string&,
                   const std::map<std::string, std::string>&,
                   const std::string& path,
                   const std::function<void(std::int64_t, std::int64_t)>&
                       progress) {
                    std::ofstream fp(path, std::ios::binary);
                    fp << "FAKEMP4DATA";
                    fp.close();
                    for (int i = 1; i <= 10; ++i)
                        progress(i * (1 << 20), 10 * (1 << 20));
                    return std::optional<std::int64_t>(11);
                };
            std::ostringstream out, err;
            int rc = run_cli(
                {"--progress-delta", "60", "--progress-template",
                 "DL %(progress.downloaded_bytes)s "
                 "%(progress._percent_str)s",
                 "--force-overwrites", "-o", tmpl,
                 "https://example.com/video.mp4"},
                deps, out, err);
            CHECK_EQ(rc, 0);
            // First + finished only.
            size_t first = err.str().find("DL ");
            CHECK(first != std::string::npos);
            CHECK(err.str().find("DL ", first + 1) != std::string::npos);
            CHECK(err.str().find("DL ", err.str().find("DL ", first + 1) + 1) ==
                  std::string::npos);
            CHECK(err.str().find("100.0%") != std::string::npos);
        }
        {
            // Color: always colors ERROR, no-colors never does.
            std::ostringstream out, err;
            CHECK_EQ(run_cli({"--color", "stderr:always",
                              "https://example.com/missing-page"},
                             fixture_deps(), out, err),
                     1);
            CHECK(err.str().find("\x1b[31mERROR:\x1b[0m") !=
                  std::string::npos);
            std::ostringstream out2, err2;
            CHECK_EQ(run_cli({"--no-colors",
                              "https://example.com/missing-page"},
                             fixture_deps(), out2, err2),
                     1);
            CHECK(err2.str().find('\x1b') == std::string::npos);
        }
        {
            // --no-warnings drops the outdated warning; with -v it
            // is demoted to a [debug] line.
            fs::path cache = tmp / "verb-version-check";
            setenv("YTDLP_CPP_VERSION_CHECK_CACHE", cache.string().c_str(),
                   1);
            unsetenv("YTDLP_CPP_NO_UPDATE_CHECK");
            CliDeps deps = fixture_deps();
            deps.fetch_latest_release =
                []() -> std::optional<std::string> {
                return std::string(
                    "{\"tag_name\":\"v9.9.9\",\"html_url\":"
                    "\"https://example.com/releases/v9.9.9\"}");
            };
            std::ostringstream out, err;
            CHECK_EQ(run_cli({"--no-warnings", "-F",
                              "https://example.com/video.mp4"},
                             deps, out, err),
                     0);
            CHECK(err.str().find("outdated") == std::string::npos);
            std::ostringstream out2, err2;
            CHECK_EQ(run_cli({"--no-warnings", "-v", "-F",
                              "https://example.com/video.mp4"},
                             deps, out2, err2),
                     0);
            CHECK(err2.str().find("[debug] WARNING:") !=
                  std::string::npos);
            unsetenv("YTDLP_CPP_VERSION_CHECK_CACHE");
        }
        {
            // Control characters in extractor data never reach the
            // summary/table (data output is exempt, not tested here).
            Value info = Value::object(
                {{"id", Value(std::string("a\x1b[31mred"))},
                 {"title", Value(std::string("t\x07itle"))}});
            std::string summary = format_info_summary(info, "Generic");
            CHECK(summary.find('\x1b') == std::string::npos);
            CHECK(summary.find('\x07') == std::string::npos);
            CHECK(summary.find("a?[31mred") != std::string::npos);
        }

        {
            // Pages/traffic wrap the extraction fetcher.
            fs::path pages = tmp / "pages";
            fs::create_directories(pages);
            fs::path old_cwd = fs::current_path();
            fs::current_path(pages);
            std::ostringstream out, err;
            int rc = run_cli({"--write-pages", "--print-traffic",
                              "--dump-pages", "-F",
                              "https://example.com/stream.m3u8"},
                             fixture_deps(), out, err);
            CHECK_EQ(rc, 0);
            CHECK(err.str().find("[traffic] GET "
                                 "https://example.com/stream.m3u8") !=
                  std::string::npos);
            CHECK(out.str().find("Dumping request to") !=
                  std::string::npos);
            bool have_dump = false;
            for (const auto& e : fs::directory_iterator(pages))
                if (e.path().extension() == ".dump") have_dump = true;
            CHECK(have_dump);
            // Load: fetcher now always fails, page comes from disk.
            CliDeps dead = fixture_deps();
            dead.fetch = [](const FetchRequest&)
                -> std::optional<FetchResult> { return std::nullopt; };
            std::ostringstream out2, err2;
            int rc2 = run_cli({"--load-pages", "-F",
                               "https://example.com/stream.m3u8"},
                              dead, out2, err2);
            CHECK_EQ(rc2, 0);
            CHECK(out2.str().find("Loading request from") !=
                  std::string::npos);
            fs::current_path(old_cwd);
        }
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
        // --no-continue restarts instead of skipping the
        // existing file (upstream continuedl=false).
        std::ostringstream out3, err3;
        CHECK_EQ(run_cli({"--no-continue", "-o", tmpl,
                          "https://example.com/video.mp4"},
                         fixture_deps(), out3, err3),
                 0);
        CHECK(out3.str().find("already been downloaded") ==
              std::string::npos);
        CHECK(err3.str().find("[download]") != std::string::npos);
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
        // -N on CLI HLS: segments fetched in parallel (measured
        // in-flight), written strictly in playlist order.
        fs::path dir = tmp / "hls-concurrent";
        { std::error_code ec2; fs::create_directories(dir, ec2); }
        CliDeps deps = fixture_deps();
        std::atomic<int> cur{0}, peak{0};
        deps.get_bytes = [&cur, &peak](
                             const std::string& url,
                             const std::map<std::string, std::string>&)
            -> std::optional<std::string> {
            if (url == "https://example.com/stream.m3u8") {
                std::string pl = "#EXTM3U\n#EXT-X-TARGETDURATION:4\n";
                for (int i = 1; i <= 6; ++i)
                    pl += "#EXTINF:4.0,\nseg" + std::to_string(i) + ".ts\n";
                return pl + "#EXT-X-ENDLIST\n";
            }
            int c = ++cur;
            int prev = peak.load();
            while (c > prev && !peak.compare_exchange_weak(prev, c)) {
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(30));
            --cur;
            for (int i = 1; i <= 6; ++i)
                if (url == "https://example.com/seg" +
                               std::to_string(i) + ".ts")
                    return "SEG" + std::to_string(i);
            return std::nullopt;
        };
        std::ostringstream out, err;
        int rc = run_cli({"-N", "3", "-o",
                          (dir / "hls.%(ext)s").string(),
                          "https://example.com/stream.m3u8"},
                         deps, out, err);
        CHECK_EQ(rc, 0);
        CHECK_EQ(read_file((dir / "hls.ts").string()),
                 "SEG1SEG2SEG3SEG4SEG5SEG6");
        CHECK(peak.load() >= 2);
        CHECK(peak.load() <= 3);
        // Under --max-filesize the HLS loop stays sequential so
        // the per-transfer budget cap stays exact.
        cur = 0; peak = 0;
        fs::path dir2 = tmp / "hls-concurrent-maxfs";
        fs::create_directories(dir2);
        std::ostringstream out2, err2;
        // get_bytes_capped absent in fixture: capped fetch falls
        // back to get_bytes plus the size check.
        rc = run_cli({"-N", "3", "--max-filesize", "24", "-o",
                      (dir2 / "hls.%(ext)s").string(),
                      "https://example.com/stream.m3u8"},
                     deps, out2, err2);
        CHECK_EQ(rc, 0);
        CHECK_EQ(read_file((dir2 / "hls.ts").string()),
                 "SEG1SEG2SEG3SEG4SEG5SEG6");
        CHECK_EQ(peak.load(), 1);
    }
    {
        // --max-filesize enforcement: the fixture download is 11
        // bytes; a 10-byte limit fails and leaves no output file,
        // an 11-byte limit succeeds.
        fs::path dir = tmp / "maxfs";
        { std::error_code ec2; fs::create_directories(dir, ec2); }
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
        // --min-filesize: the fixture download is 11 bytes; a
        // 12-byte minimum fails and leaves no output file, an
        // 11-byte minimum succeeds (equal passes).
        fs::path dir = tmp / "minfs";
        { std::error_code ec2; fs::create_directories(dir, ec2); }
        std::string tmpl = (dir / "%(id)s.%(ext)s").string();
        std::ostringstream out, err;
        int rc = run_cli({"--min-filesize", "12", "-o", tmpl,
                          "https://example.com/video.mp4"},
                         fixture_deps(), out, err);
        CHECK_EQ(rc, 1);
        CHECK(err.str().find("smaller than min-filesize (11 bytes "
                             "< 12 bytes)") != std::string::npos);
        CHECK(fs::is_empty(dir));
        std::ostringstream out2, err2;
        rc = run_cli({"--min-filesize", "11", "-o", tmpl,
                      "https://example.com/video.mp4"},
                     fixture_deps(), out2, err2);
        CHECK_EQ(rc, 0);
        CHECK(!fs::is_empty(dir));
    }
    {
        // --age-limit: an RTA-rated page (age_limit 18) is
        // skipped for a 17-year-old viewer (rc 0, no file,
        // upstream wording), passes at exactly 18, and the
        // skip suppresses -g output.
        CliDeps deps = fixture_deps();
        deps.fetch = [](const FetchRequest& req)
            -> std::optional<FetchResult> {
            if (req.url == "https://example.com/rated.html")
                return FetchResult{
                    "<html><head><title>Rated</title>"
                    "<meta name=\"rating\" "
                    "content=\"RTA-5042-1996-1400-1577-RTA\">"
                    "<meta property=\"og:video\" "
                    "content=\"https://cdn.example.com/a.mp4\">"
                    "</head><body></body></html>",
                    req.url};
            return std::nullopt;
        };
        fs::path dir = tmp / "agelimit";
        { std::error_code ec2; fs::create_directories(dir, ec2); }
        std::string tmpl = (dir / "%(id)s.%(ext)s").string();
        std::ostringstream out, err;
        int rc = run_cli({"--age-limit", "17", "-o", tmpl,
                          "https://example.com/rated.html"},
                         deps, out, err);
        CHECK_EQ(rc, 0);
        CHECK(out.str().find("because it is age restricted") !=
              std::string::npos);
        CHECK(fs::is_empty(dir));
        std::ostringstream outg, errg;
        rc = run_cli({"--age-limit", "17", "-g",
                      "https://example.com/rated.html"},
                     deps, outg, errg);
        CHECK_EQ(rc, 0);
        CHECK(outg.str().find("cdn.example.com") ==
              std::string::npos);
        std::ostringstream out2, err2;
        rc = run_cli({"--age-limit", "18", "-o", tmpl,
                      "https://example.com/rated.html"},
                     deps, out2, err2);
        CHECK_EQ(rc, 0);
        CHECK(!fs::is_empty(dir));
    }
    {
        // --max-downloads: counted items stop the queue with
        // rc 101 (upstream), 0 is unlimited, negative stops
        // after the first, simulate counts, list-only does
        // not, and --break-per-input resets per input URL.
        std::string tmpl = (tmp / "maxdl-%(id)s.%(ext)s").string();
        auto count_occurrences = [](const std::string& hay,
                                    const std::string& needle) {
            size_t n = 0, pos = 0;
            while ((pos = hay.find(needle, pos)) !=
                   std::string::npos) {
                ++n;
                pos += needle.size();
            }
            return n;
        };
        {
            std::ostringstream out, err;
            int rc = run_cli(
                {"-s", "--max-downloads", "1", "-o", tmpl,
                 "https://example.com/video.mp4",
                 "https://example.com/video.mp4"},
                fixture_deps(), out, err);
            CHECK_EQ(rc, 101);
            CHECK_EQ(count_occurrences(out.str(),
                                       "Selected format:"),
                     1u);
            CHECK(out.str().find("Maximum number of downloads "
                                 "reached") != std::string::npos);
            CHECK(out.str().find("Aborting remaining downloads") !=
                  std::string::npos);
        }
        {
            std::ostringstream out, err;
            int rc = run_cli(
                {"-s", "--max-downloads", "0", "-o", tmpl,
                 "https://example.com/video.mp4",
                 "https://example.com/video.mp4"},
                fixture_deps(), out, err);
            CHECK_EQ(rc, 0);
            CHECK_EQ(count_occurrences(out.str(),
                                       "Selected format:"),
                     2u);
        }
        {
            std::ostringstream out, err;
            int rc = run_cli(
                {"-s", "--max-downloads", "-1", "-o", tmpl,
                 "https://example.com/video.mp4",
                 "https://example.com/video.mp4"},
                fixture_deps(), out, err);
            CHECK_EQ(rc, 101);
            CHECK_EQ(count_occurrences(out.str(),
                                       "Selected format:"),
                     1u);
        }
        {
            // List-only (-F) items do not count.
            std::ostringstream out, err;
            int rc = run_cli(
                {"-F", "--max-downloads", "1",
                 "https://example.com/video.mp4",
                 "https://example.com/video.mp4"},
                fixture_deps(), out, err);
            CHECK_EQ(rc, 0);
        }
        {
            std::ostringstream out, err;
            int rc = run_cli(
                {"-s", "--max-downloads", "1",
                 "--break-per-input", "-o", tmpl,
                 "https://example.com/video.mp4",
                 "https://example.com/video.mp4"},
                fixture_deps(), out, err);
            CHECK_EQ(rc, 0);
            CHECK_EQ(count_occurrences(out.str(),
                                       "Selected format:"),
                     2u);
            CHECK(out.str().find("Aborting remaining") ==
                  std::string::npos);
        }
        {
            // Playlist (RSS feed of two direct files): the
            // limit stops the remaining entries of the input.
            CliDeps deps = fixture_deps();
            deps.fetch = [](const FetchRequest& req)
                -> std::optional<FetchResult> {
                if (req.url == "https://example.com/feed.xml")
                    return FetchResult{
                        "<rss><channel><title>Feed</title>"
                        "<item><title>One</title><link>"
                        "https://example.com/video.mp4</link></item>"
                        "<item><title>Two</title><link>"
                        "https://example.com/video.mp4</link></item>"
                        "</channel></rss>",
                        req.url};
                if (req.url == "https://example.com/video.mp4")
                    return FetchResult{"<html></html>", req.url};
                return std::nullopt;
            };
            std::ostringstream out, err;
            int rc = run_cli({"-s", "--max-downloads", "1", "-o",
                              tmpl, "https://example.com/feed.xml"},
                             deps, out, err);
            CHECK_EQ(rc, 101);
            CHECK_EQ(count_occurrences(out.str(),
                                       "Selected format:"),
                     1u);
            // With --break-per-input the same feed as two
            // inputs processes one entry from each.
            std::ostringstream out2, err2;
            rc = run_cli({"-s", "--max-downloads", "1",
                          "--break-per-input", "-o", tmpl,
                          "https://example.com/feed.xml",
                          "https://example.com/feed.xml"},
                         deps, out2, err2);
            CHECK_EQ(rc, 0);
            CHECK_EQ(count_occurrences(out2.str(),
                                       "Selected format:"),
                     2u);
        }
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
            { std::error_code ec2; fs::create_directories(dir, ec2); }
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
        { std::error_code ec2; fs::create_directories(dir, ec2); }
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
        // --downloader http:<path> runs that executable (not
        // PATH curl, not the native path) and
        // --downloader-args reach it as separate argv entries.
#if defined(__unix__) || defined(__APPLE__)
        fs::path dir = tmp / "ext-dl";
        { std::error_code ec2; fs::create_directories(dir, ec2); }
        fs::path fake = dir / "my-curl";
        {
            std::ofstream fp(fake);
            fp << "#!/bin/sh\n"
               << "if [ \"$1\" = \"-V\" ]; then echo 'curl 8.0.0 "
                  "test'; exit 0; fi\n"
               << "printf '%s\\n' \"$@\" > \""
               << (dir / "argv.txt").string() << "\"\n"
               << "out=''\n"
               << "while [ $# -gt 0 ]; do if [ \"$1\" = \"-o\" ]; "
                  "then shift; out=\"$1\"; fi; shift; done\n"
               << "printf 'EXTERNALDATA' > \"$out\"\n";
        }
        fs::permissions(fake, fs::perms::owner_all);
        std::string tmpl = (dir / "vid.%(ext)s").string();
        std::ostringstream out, err;
        int rc = run_cli({"--downloader",
                          "http:" + fake.string(),
                          "--downloader-args",
                          "curl:--max-time 5",
                          "-o", tmpl,
                          "https://example.com/video.mp4"},
                         fixture_deps(), out, err);
        CHECK_EQ(rc, 0);
        CHECK_EQ(read_file((dir / "vid.mp4").string()),
                 "EXTERNALDATA");
        std::string argv = read_file((dir / "argv.txt").string());
        CHECK(argv.find("--max-time\n5\n") != std::string::npos);
        CHECK(argv.find("https://example.com/video.mp4") !=
              std::string::npos);
        // A protocol-specific downloader that cannot handle the
        // protocol is an explicit error, not a native download.
        std::ostringstream out2, err2;
        rc = run_cli({"--downloader", "m3u8:aria2c", "-o",
                      (dir / "hls.%(ext)s").string(),
                      "https://example.com/stream.m3u8"},
                     fixture_deps(), out2, err2);
        CHECK_EQ(rc, 1);
        CHECK(err2.str().find("does not support protocol") !=
              std::string::npos);
        CHECK(!fs::exists(dir / "hls.ts"));
        // A default downloader that cannot handle HLS falls
        // through to native (upstream idiom).
        std::ostringstream out3, err3;
        rc = run_cli({"--downloader", "aria2c", "-o",
                      (dir / "hls2.%(ext)s").string(),
                      "https://example.com/stream.m3u8"},
                     fixture_deps(), out3, err3);
        CHECK_EQ(rc, 0);
        CHECK_EQ(read_file((dir / "hls2.ts").string()),
                 "SEG1SEG2");
#endif
    }
    {
        // --max-filesize on DASH fragments: each fragment
        // fetch is capped at the remaining budget during the
        // transfer (cap+1 probe), not buffered at the generic
        // in-memory cap and judged afterwards.
        fs::path dir = tmp / "maxfs-frag";
        { std::error_code ec2; fs::create_directories(dir, ec2); }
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
            { std::error_code ec2; fs::create_directories(dir, ec2); }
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
        { std::error_code ec; fs::remove(cache, ec); }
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


    // ---- --update (own release asset, fixture only) ----
    {
        auto parsed = parse_cli_args({"-U"});
        CHECK(parsed.options && parsed.options->update_self);
        auto parsed2 = parse_cli_args({"--update", "--no-update"});
        CHECK(parsed2.options && !parsed2.options->update_self);

        // No own release asset is published for macOS (yet), so
        // native_name is nullopt there and --update must refuse
        // with the no-asset error instead of downloading; the
        // download/verify flow below only runs where an asset
        // name exists. The fixture JSON still carries a
        // stand-in asset so the parse and up-to-date paths run
        // on every platform.
        auto native_name = native_own_release_asset_name("v9.9.9");
        std::string asset_name = native_name.value_or(
            "ytdlp-cpp-v9.9.9-macos-arm64.tar.gz");
        std::string archive = "FAKE-RELEASE-ARCHIVE";
        std::string hash = sha256_hex(
            std::vector<std::uint8_t>(archive.begin(), archive.end()));
        auto release_json = [&](const std::string& tag) {
            auto asset = [](const std::string& name, const std::string& t) {
                return "{\"name\":\"" + name +
                       "\",\"browser_download_url\":\"https://github.com/"
                       "kubobeem/ytdlp.cpp/releases/download/" +
                       t + "/" + name + "\"}";
            };
            std::string name =
                native_own_release_asset_name(tag).value_or(
                    "ytdlp-cpp-" + tag + "-macos-arm64.tar.gz");
            return "{\"tag_name\":\"" + tag + "\",\"assets\":[" +
                   asset(name, tag) + "," + asset("SHA256SUMS", tag) + "]}";
        };
        fs::path old_cwd = fs::current_path();
        fs::current_path(tmp);
        CliDeps deps = fixture_deps();
        deps.fetch_latest_release = [&]() -> std::optional<std::string> {
            return release_json("v9.9.9");
        };
        deps.get_bytes_capped =
            [&](const std::string& url,
                const std::map<std::string, std::string>&,
                std::int64_t) -> std::optional<std::string> {
            if (url.find("SHA256SUMS") != std::string::npos)
                return hash + "  " + asset_name + "\n";
            return archive;
        };
        if (native_name) {
            std::ostringstream out, err;
            CHECK_EQ(run_cli({"--update"}, deps, out, err), 0);
            CHECK(out.str().find("Downloaded and verified") !=
                  std::string::npos);
            CHECK(fs::exists(tmp / asset_name));
            // Second run refuses to overwrite the saved archive.
            std::ostringstream out2, err2;
            CHECK_EQ(run_cli({"-U"}, deps, out2, err2), 1);
            CHECK(err2.str().find("already exists") != std::string::npos);
            { std::error_code ec; fs::remove(tmp / asset_name, ec); }
            // Tampered archive: hash mismatch, nothing saved.
            deps.get_bytes_capped =
                [&](const std::string& url,
                    const std::map<std::string, std::string>&,
                    std::int64_t) -> std::optional<std::string> {
                if (url.find("SHA256SUMS") != std::string::npos)
                    return hash + "  " + asset_name + "\n";
                return std::string("TAMPERED");
            };
            std::ostringstream out3, err3;
            CHECK_EQ(run_cli({"--update"}, deps, out3, err3), 1);
            CHECK(err3.str().find("SHA-256 mismatch") != std::string::npos);
            CHECK(!fs::exists(tmp / asset_name));
        } else {
            std::ostringstream out, err;
            CHECK_EQ(run_cli({"--update"}, deps, out, err), 1);
            CHECK(err.str().find("release asset for this platform") !=
                  std::string::npos);
            CHECK(!fs::exists(tmp / asset_name));
        }
        // Already current: no download attempted.
        deps.fetch_latest_release = [&]() -> std::optional<std::string> {
            return release_json("v" + cli_version());
        };
        deps.get_bytes_capped =
            [](const std::string&,
               const std::map<std::string, std::string>&,
               std::int64_t) -> std::optional<std::string> {
            return std::nullopt;
        };
        std::ostringstream out4, err4;
        CHECK_EQ(run_cli({"--update"}, deps, out4, err4), 0);
        CHECK(out4.str().find("up to date") != std::string::npos);
        fs::current_path(old_cwd);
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
            std::atomic<int> flaky_big_hits{0};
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
                    } else if (req.find(" /loop ") != std::string::npos) {
                        respond("302 Found", "Location: /loop\r\n",
                                std::string(100, 'r'));
                    } else if (req.find(" /redir-big900 ") !=
                               std::string::npos) {
                        respond("302 Found", "Location: /final900\r\n",
                                std::string(900, 'r'));
                    } else if (req.find(" /final900 ") !=
                               std::string::npos) {
                        respond("200 OK", "", std::string(900, 'f'));
                    } else if (req.find(" /flaky-big900 ") !=
                               std::string::npos) {
                        if (srv->flaky_big_hits.fetch_add(1) == 0)
                            respond("500 Internal Server Error", "",
                                    std::string(900, 'e'));
                        else
                            respond("200 OK", "", std::string(900, 'f'));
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
            {"X-Api-Key", "key-123"},
            {"Referer", base + "/watch?token=sekrit"},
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
            CHECK(last_request().find("key-123") != std::string::npos);
            req.url = base + "/redir-cross";
            r = fetch(req);
            CHECK(r && r->content == "echo");
            // Cross origin: explicit Cookie and both Authorization
            // headers are stripped.
            CHECK(last_request().find("explicit=1") == std::string::npos);
            CHECK(last_request().find("Bearer token") ==
                  std::string::npos);
            CHECK(last_request().find("Basic abc") == std::string::npos);
            CHECK(last_request().find("key-123") == std::string::npos);
            // Referer survives only in origin form: no token.
            CHECK(last_request().find("sekrit") == std::string::npos);
            CHECK(last_request().find(base + "/") != std::string::npos);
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
            // Media download_file under max_bytes: the cap
            // binds redirect hop bodies too, not just the
            // final file (900-byte hop + 4-byte final used to
            // succeed against a 500-byte cap).
            setenv("YTDLP_CPP_CHUNK_SIZE", "0", 1);  // plain GET
            std::string out = (tmp / "redir-capped.bin").string();
            bool exceeded = false;
            auto bytes = session.download_file(
                base + "/redir-body", {}, out, nullptr, -1, 500,
                &exceeded);
            CHECK(!bytes);
            CHECK(exceeded);
            CHECK(!fs::exists(out));
            exceeded = false;
            bytes = session.download_file(base + "/redir-body", {},
                                          out, nullptr, -1, 1000,
                                          &exceeded);
            unsetenv("YTDLP_CPP_CHUNK_SIZE");
            CHECK(bytes && *bytes == 4);
            CHECK(!exceeded);
        }
        {
            // Redirect loop: hop limit is a failure with the
            // whole chain charged, never the last 302 body as
            // success, and never retried (11 requests, not
            // 11 x retries). A huge max_redirects is clamped
            // to 30 (31 requests).
            HttpSession session;
            FetchRequest req;
            req.max_bytes = 100000;
            req.url = base + "/loop";  // 302 + 100-byte body
            size_t before = request_count();
            auto r = session.fetcher()(req);
            CHECK(r && r->failed);
            CHECK_EQ(r->downloaded_bytes, 1100LL);
            CHECK_EQ(request_count() - before, 11u);
            std::int64_t downloaded = -1;
            before = request_count();
            CHECK(!session.get_bytes(base + "/loop", {}, -1,
                                     &downloaded));
            CHECK_EQ(downloaded, 1100LL);
            CHECK_EQ(request_count() - before, 11u);
            HttpOptions huge;
            huge.max_redirects = 100000;
            before = request_count();
            r = HttpSession(huge).fetcher()(req);
            CHECK(r && r->failed);
            CHECK_EQ(r->downloaded_bytes, 3100LL);
            CHECK_EQ(request_count() - before, 31u);
            // Uncapped success still reports the chain cost:
            // 900 intermediate + 900 final, content is 900.
            req.max_bytes = -1;
            req.url = base + "/redir-big900";
            r = session.fetcher()(req);
            CHECK(r && !r->failed && r->content.size() == 900u);
            CHECK_EQ(r->downloaded_bytes, 1800LL);
        }
        {
            // download_file max_bytes charges intermediate
            // redirect/retry bodies, not just the final file:
            // 900 + 900 does not fit a 1000 budget either way.
            setenv("YTDLP_CPP_CHUNK_SIZE", "0", 1);  // plain GET
            HttpSession session;
            bool exceeded = false;
            std::string out = (tmp / "redir-big.bin").string();
            size_t before = request_count();
            auto bytes = session.download_file(
                base + "/redir-big900", {}, out, nullptr, -1, 1000,
                &exceeded);
            CHECK(!bytes);
            CHECK(exceeded);
            CHECK(!fs::exists(out));
            CHECK_EQ(request_count() - before, 2u);
            exceeded = false;
            out = (tmp / "flaky-big.bin").string();
            before = request_count();
            bytes = session.download_file(base + "/flaky-big900", {},
                                          out, nullptr, -1, 1000,
                                          &exceeded);
            CHECK(!bytes);
            CHECK(exceeded);
            CHECK(!fs::exists(out));
            CHECK_EQ(request_count() - before, 2u);
            // Loop under a cap: 11 requests, failure, no file.
            exceeded = false;
            out = (tmp / "loop.bin").string();
            before = request_count();
            bytes = session.download_file(base + "/loop", {}, out,
                                          nullptr, -1, 100000,
                                          &exceeded);
            CHECK(!bytes);
            CHECK(!fs::exists(out));
            CHECK_EQ(request_count() - before, 11u);
            unsetenv("YTDLP_CPP_CHUNK_SIZE");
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
            srv->delay_ms = 400;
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
            CHECK(secs >= 0.35);  // waited out the 400ms stall
        }
        unsetenv("YTDLP_CPP_CHUNK_SIZE");
        unsetenv("YTDLP_CPP_PARALLEL");
        unsetenv("YTDLP_CPP_HEDGE_MS");
        srv->stop = true;
        accept_thread.join();
        ::close(srv->listen_fd);
    }
#endif

    cleanup_tree(tmp);
    {
        RequestThrottle throttle(2.0);
        CHECK_NEAR(throttle.delay_for_next(100.0), 0.0, 1e-9);
        CHECK_NEAR(throttle.delay_for_next(100.5), 1.5, 1e-9);
        CHECK_NEAR(throttle.delay_for_next(103.0), 1.0, 1e-9);
        CHECK_NEAR(throttle.delay_for_next(110.0), 0.0, 1e-9);
        RequestThrottle off(0);
        CHECK_NEAR(off.delay_for_next(0), 0.0, 1e-9);
        CHECK_NEAR(off.delay_for_next(0), 0.0, 1e-9);
        CHECK(off.wait());
        // Concurrent callers reserve distinct staggered slots:
        // 8 threads at interval 1 from t=100 get delays 0..7.
        RequestThrottle shared(1.0);
        std::vector<double> delays(8, -1);
        std::vector<std::thread> threads;
        for (int i = 0; i < 8; ++i)
            threads.emplace_back(
                [&, i] { delays[i] = shared.delay_for_next(100.0); });
        for (auto& t : threads) t.join();
        std::sort(delays.begin(), delays.end());
        for (int i = 0; i < 8; ++i)
            CHECK_NEAR(delays[i], static_cast<double>(i), 1e-9);
        // wait() is abort-aware: a pre-set flag returns at once
        // instead of sitting out the interval.
        RequestThrottle slow(60.0);
        CHECK(slow.wait());
        std::atomic<bool> abort_flag{true};
        auto t0 = std::chrono::steady_clock::now();
        CHECK(!slow.wait(&abort_flag));
        double waited = std::chrono::duration<double>(
                            std::chrono::steady_clock::now() - t0)
                            .count();
        CHECK(waited < 5.0);
    }
    {
        // --proxy / --no-js-runtimes wiring (secaudit mid).
        auto p1 = parse_cli_args({"--proxy", "http://127.0.0.1:8080", "x"});
        CHECK(p1.options && p1.options->proxy &&
              *p1.options->proxy == "http://127.0.0.1:8080");
        auto p2 = parse_cli_args({"--proxy=", "x"});
        CHECK(p2.options && p2.options->proxy &&
              p2.options->proxy->empty());
        CHECK(p2.options && p2.options->urls.size() == 1);
        auto p3 = parse_cli_args({"x"});
        CHECK(p3.options && !p3.options->proxy);
        CHECK(p3.options && p3.options->js_runtimes.size() == 1 &&
              p3.options->js_runtimes[0] == "deno");
        auto p4 = parse_cli_args({"--no-js-runtimes", "x"});
        CHECK(p4.options && p4.options->js_runtimes.empty());
        auto p5 = parse_cli_args(
            {"--no-js-runtimes", "--js-runtimes", "node", "x"});
        CHECK(p5.options && p5.options->js_runtimes.size() == 1 &&
              p5.options->js_runtimes[0] == "node");
        // Hop-by-hop header classification.
        CHECK(is_hop_by_hop_header_name("Host"));
        CHECK(is_hop_by_hop_header_name("content-length"));
        CHECK(is_hop_by_hop_header_name("Transfer-Encoding"));
        CHECK(is_hop_by_hop_header_name("Proxy-Authorization"));
        CHECK(!is_hop_by_hop_header_name("Authorization"));
        CHECK(!is_hop_by_hop_header_name("X-Api-Key"));
    }
    {
        CliDeps deps;
        CHECK(!deps.progress_with_newline);
        auto parsed = parse_cli_args({"--newline", "x"});
        CHECK(parsed.options &&
              parsed.options->progress_with_newline);
    }

    {
        // ---- simulate / skip-download / write-* / load-info-json ----
        auto r = parse_cli_args({"-s", "--no-simulate", "u"});
        CHECK(r.options && !r.options->simulate &&
              r.options->no_simulate);
        r = parse_cli_args({"--no-simulate", "-s", "u"});
        CHECK(r.options && r.options->simulate &&
              !r.options->no_simulate);
        r = parse_cli_args({"--no-download", "--write-info-json",
                            "--no-write-info-json",
                            "--clean-infojson", "--get-comments",
                            "--write-link", "u"});
        CHECK(r.options && r.options->skip_download &&
              r.options->write_info_json &&
              !*r.options->write_info_json &&
              r.options->clean_infojson &&
              *r.options->clean_infojson &&
              r.options->write_comments && r.options->write_link);

        fs::path dir = tmp / "metafiles";
        { std::error_code ec2; fs::create_directories(dir, ec2); }
        std::string infofn = (dir / "in.info.json").string();
        {
            std::ofstream fp(infofn);
            fp << R"({"id":"abc123","title":"Oracle Title",)"
                  R"("extractor":"generic",)"
                  R"("webpage_url":"https://example.com/watch?v=abc123",)"
                  R"("description":"hello desc","ext":"mp4",)"
                  R"("format_id":"18","url":"https://cdn.example.com/18.mp4",)"
                  R"("formats":[{"format_id":"18","ext":"mp4",)"
                  R"("url":"https://cdn.example.com/18.mp4",)"
                  R"("vcodec":"avc1","acodec":"mp4a"}],)"
                  R"("_type":"video","__private":"secret",)"
                  R"("filepath":"/tmp/x.mp4",)"
                  R"("comments":[{"id":"c1","text":"hi"}]})";
        }
        int downloads = 0;
        auto counting_deps = [&]() {
            CliDeps deps = fixture_deps();
            auto inner = deps.download_file;
            deps.download_file =
                [&downloads, inner](
                    const std::string& u,
                    const std::map<std::string, std::string>& h,
                    const std::string& path,
                    const std::function<void(std::int64_t,
                                             std::int64_t)>& pr) {
                    ++downloads;
                    return inner(u, h, path, pr);
                };
            return deps;
        };
        auto count_files = [&](const fs::path& d) {
            size_t n = 0;
            for (const auto& e : fs::directory_iterator(d)) {
                (void)e;
                ++n;
            }
            return n;
        };
        std::string tmpl =
            (dir / "out" / "%(title)s [%(id)s].%(ext)s").string();
        // simulate: no download, nothing written, even with
        // --write-* and --skip-download.
        {
            std::ostringstream out, err;
            int rc = run_cli({"--load-info-json", infofn, "--simulate",
                              "--skip-download", "--write-info-json",
                              "--write-description", "--write-link",
                              "-o", tmpl},
                             counting_deps(), out, err);
            CHECK_EQ(rc, 0);
            CHECK_EQ(downloads, 0);
            CHECK(!fs::exists(dir / "out"));
        }
        // skip-download: metafiles written, media not downloaded.
        {
            std::ostringstream out, err;
            int rc = run_cli(
                {"--load-info-json", infofn, "--skip-download",
                 "--write-info-json", "--write-description",
                 "--write-url-link", "--write-webloc-link",
                 "--write-desktop-link", "-o", tmpl},
                counting_deps(), out, err);
            CHECK_EQ(rc, 0);
            CHECK_EQ(downloads, 0);
            fs::path base = dir / "out" / "Oracle Title [abc123]";
            CHECK_EQ(read_file(base.string() + ".description"),
                     "hello desc");
            Value written =
                parse_json(read_file(base.string() + ".info.json"));
            CHECK(written.is_object());
            CHECK(!written.contains("__private"));  // clean default
            CHECK(!written.contains("filepath"));
            CHECK(written.contains("_version"));
            CHECK(read_file(base.string() + ".url")
                      .find("URL=https://example.com/watch?v=abc123") !=
                  std::string::npos);
            CHECK(read_file(base.string() + ".webloc")
                      .find("<string>https://example.com/watch?v=abc123"
                            "</string>") != std::string::npos);
            CHECK(read_file(base.string() + ".desktop")
                      .find("Type=Link") != std::string::npos);
            CHECK(!fs::exists(base.string() + ".mp4"));
            CHECK_EQ(count_files(dir / "out"), size_t(5));
        }
        // --no-clean-info-json keeps private fields; existing
        // link file is kept, description is overwritten.
        {
            fs::path base = dir / "out" / "Oracle Title [abc123]";
            std::ostringstream out, err;
            int rc = run_cli({"--load-info-json", infofn,
                              "--skip-download", "--write-info-json",
                              "--no-clean-info-json",
                              "--write-url-link", "-o", tmpl},
                             counting_deps(), out, err);
            CHECK_EQ(rc, 0);
            Value written =
                parse_json(read_file(base.string() + ".info.json"));
            CHECK(written.contains("__private"));
            CHECK(out.str().find("already present") !=
                  std::string::npos);
        }
        // --write-comments implies --write-info-json.
        {
            cleanup_tree(dir / "out");
            std::ostringstream out, err;
            int rc = run_cli({"--load-info-json", infofn,
                              "--skip-download", "--write-comments",
                              "-o", tmpl},
                             counting_deps(), out, err);
            CHECK_EQ(rc, 0);
            CHECK(fs::exists(dir / "out" /
                             "Oracle Title [abc123].info.json"));
            CHECK_EQ(downloads, 0);
        }
        // URLs are ignored with --load-info-json; missing/bad
        // files are explicit errors.
        {
            std::ostringstream out, err;
            int rc = run_cli({"--load-info-json", infofn, "--simulate",
                              "https://example.com/video.mp4", "-o",
                              tmpl},
                             counting_deps(), out, err);
            CHECK_EQ(rc, 0);
            CHECK(err.str().find("URLs are ignored") !=
                  std::string::npos);
            std::ostringstream out2, err2;
            CHECK_EQ(run_cli({"--load-info-json",
                              (dir / "missing.json").string()},
                             counting_deps(), out2, err2),
                     1);
            std::string badfn = (dir / "bad.json").string();
            { std::ofstream fp(badfn); fp << "not json"; }
            std::ostringstream out3, err3;
            CHECK_EQ(run_cli({"--load-info-json", badfn},
                             counting_deps(), out3, err3),
                     1);
            CHECK_EQ(downloads, 0);
        }
        // -F implies simulate; -F --no-simulate downloads.
        {
            fs::path d2 = dir / "nosim";
            fs::create_directories(d2);
            std::string t2 = (d2 / "%(id)s.%(ext)s").string();
            std::ostringstream out, err;
            CHECK_EQ(run_cli({"-F", "-o", t2,
                              "https://example.com/video.mp4"},
                             counting_deps(), out, err),
                     0);
            CHECK_EQ(downloads, 0);
            CHECK(fs::is_empty(d2));
            std::ostringstream out2, err2;
            CHECK_EQ(run_cli({"-F", "--no-simulate", "-o", t2,
                              "https://example.com/video.mp4"},
                             counting_deps(), out2, err2),
                     0);
            CHECK_EQ(downloads, 1);
            CHECK(!fs::is_empty(d2));
        }
        // Playlist metafiles, and --no-write-playlist-metafiles.
        {
            std::string plfn = (dir / "pl.json").string();
            {
                std::ofstream fp(plfn);
                fp << R"({"_type":"playlist","id":"pl1",)"
                      R"("title":"My Playlist","extractor":"generic",)"
                      R"("extractor_key":"Generic",)"
                      R"("webpage_url":"https://example.com/pl",)"
                      R"("description":"pl desc","entries":[)"
                      R"({"id":"abc123","title":"Oracle Title",)"
                      R"("extractor":"generic","_type":"video",)"
                      R"("webpage_url":"https://example.com/watch",)"
                      R"("description":"hello desc","ext":"mp4",)"
                      R"("formats":[{"format_id":"18","ext":"mp4",)"
                      R"("url":"https://cdn.example.com/18.mp4",)"
                      R"("vcodec":"avc1","acodec":"mp4a"}]}]})";
            }
            cleanup_tree(dir / "out");
            std::ostringstream out, err;
            int rc = run_cli({"--load-info-json", plfn,
                              "--no-clean-info-json",
                              "--skip-download", "--write-info-json",
                              "--write-description", "-o", tmpl},
                             counting_deps(), out, err);
            CHECK_EQ(rc, 0);
            CHECK(fs::exists(dir / "out" /
                             "My Playlist [pl1].info.json"));
            CHECK(fs::exists(dir / "out" /
                             "My Playlist [pl1].description"));
            CHECK(fs::exists(dir / "out" /
                             "Oracle Title [abc123].info.json"));
            cleanup_tree(dir / "out");
            std::ostringstream out2, err2;
            rc = run_cli({"--load-info-json", plfn,
                          "--no-clean-info-json", "--skip-download",
                          "--write-info-json", "--write-description",
                          "--no-write-playlist-metafiles", "-o", tmpl},
                         counting_deps(), out2, err2);
            CHECK_EQ(rc, 0);
            CHECK(!fs::exists(dir / "out" /
                              "My Playlist [pl1].info.json"));
            CHECK(fs::exists(dir / "out" /
                             "Oracle Title [abc123].info.json"));
        }
    }
    // ---- --exec / --exec-before-download ----
    {
        auto r = parse_cli_args(
            {"--exec", "echo a:b", "--exec", "BEFORE_DL:echo b",
             "--exec", "echo c", "--exec-before-download", "echo d",
             "https://example.com/video.mp4"});
        CHECK(r.options);
        CHECK_EQ(r.options->exec_cmd["after_move"].size(), size_t(2));
        CHECK_EQ(r.options->exec_cmd["after_move"][0],
                 std::string("echo a:b"));  // colon in cmd, no WHEN
        CHECK_EQ(r.options->exec_cmd["before_dl"][0],
                 std::string("echo b"));  // WHEN is case-insensitive
        CHECK_EQ(r.options->exec_before_dl_cmd.size(), size_t(1));
        auto r2 = parse_cli_args(
            {"--exec", "echo x", "--no-exec", "--exec", "echo y",
             "--exec-before-download", "echo d",
             "--no-exec-before-download", "u"});
        CHECK(r2.options);
        CHECK_EQ(r2.options->exec_cmd.size(), size_t(1));
        CHECK_EQ(r2.options->exec_cmd["after_move"][0],
                 std::string("echo y"));
        CHECK(r2.options->exec_before_dl_cmd.empty());
    }
    {
        // Stage order with a recording runner (no real shell).
        fs::path dir = tmp / "exec-order";
        { std::error_code ec2; fs::create_directories(dir, ec2); }
        std::vector<std::string> ran;
        CliDeps deps = fixture_deps();
        deps.exec_runner = [&](const std::string& c) {
            ran.push_back(c);
            return 0;
        };
        std::ostringstream out, err;
        int rc = run_cli(
            {"--exec", "pre_process:echo pre", "--exec",
             "after_filter:echo filter", "--exec", "video:echo video",
             "--exec-before-download", "echo before", "--exec",
             "post_process:echo post", "--exec", "echo move",
             "--exec", "after_video:echo after", "-o",
             (dir / "%(id)s.%(ext)s").string(),
             "https://example.com/video.mp4"},
            deps, out, err);
        CHECK_EQ(rc, 0);
        CHECK_EQ(ran.size(), size_t(7));
        if (ran.size() == 7) {
            CHECK_EQ(ran[0], std::string("echo pre"));
            CHECK_EQ(ran[1], std::string("echo filter"));
            CHECK_EQ(ran[2], std::string("echo video"));
            // before_dl: {} appended, _filename shell-quoted.
            CHECK(ran[3].rfind("echo before ", 0) == 0);
            CHECK(ran[4].rfind("echo post ", 0) == 0);
            CHECK(ran[5].rfind("echo move ", 0) == 0);
            CHECK(ran[6].rfind("echo after ", 0) == 0);
            CHECK(ran[5].find(".mp4") != std::string::npos);
        }
        CHECK(out.str().find("[Exec] Executing command: echo move") !=
              std::string::npos);
    }
    {
        // Unsafe expansion is rejected before any extraction/run.
        std::vector<std::string> ran;
        CliDeps deps = fixture_deps();
        deps.exec_runner = [&](const std::string& c) {
            ran.push_back(c);
            return 0;
        };
        std::ostringstream out, err;
        int rc = run_cli({"--exec", "echo %(title)s",
                          "https://example.com/video.mp4"},
                         deps, out, err);
        CHECK_EQ(rc, 1);
        CHECK(ran.empty());
        CHECK(err.str().find("Unsafe") != std::string::npos);
        // Safe q/d/f conversions pass validation and expand.
        std::ostringstream out2, err2;
        rc = run_cli({"--skip-download", "--exec",
                      "before_dl:echo %(id)q %(duration|0)d",
                      "https://example.com/video.mp4"},
                     deps, out2, err2);
        CHECK_EQ(rc, 0);
        CHECK_EQ(ran.size(), size_t(1));
        if (!ran.empty())
            CHECK(ran[0].rfind("echo ", 0) == 0);
    }
    {
        // Conflict: --exec before_dl: wins, the other is ignored
        // with upstream's warning. --no-exec runs nothing.
        std::vector<std::string> ran;
        CliDeps deps = fixture_deps();
        deps.exec_runner = [&](const std::string& c) {
            ran.push_back(c);
            return 0;
        };
        std::ostringstream out, err;
        int rc = run_cli({"--skip-download", "--exec",
                          "before_dl:echo kept",
                          "--exec-before-download", "echo dropped",
                          "https://example.com/video.mp4"},
                         deps, out, err);
        CHECK_EQ(rc, 0);
        CHECK_EQ(ran.size(), size_t(1));
        if (!ran.empty()) CHECK(ran[0].rfind("echo kept", 0) == 0);
        CHECK(err.str().find("--exec-before-download is ignored") !=
              std::string::npos);
        ran.clear();
        std::ostringstream out2, err2;
        rc = run_cli({"--skip-download", "--exec", "echo x",
                      "--no-exec", "https://example.com/video.mp4"},
                     deps, out2, err2);
        CHECK_EQ(rc, 0);
        CHECK(ran.empty());
    }
    {
        // Failure: non-zero exit -> rc 1, after_video still runs.
        std::vector<std::string> ran;
        CliDeps deps = fixture_deps();
        deps.exec_runner = [&](const std::string& c) {
            ran.push_back(c);
            return c.rfind("echo move", 0) == 0 ? 3 : 0;
        };
        fs::path dir = tmp / "exec-fail";
        { std::error_code ec2; fs::create_directories(dir, ec2); }
        std::ostringstream out, err;
        int rc = run_cli({"--exec", "echo move", "--exec",
                          "after_video:echo after", "-o",
                          (dir / "%(id)s.%(ext)s").string(),
                          "https://example.com/video.mp4"},
                         deps, out, err);
        CHECK_EQ(rc, 1);
        CHECK(err.str().find("Command returned error code 3") !=
              std::string::npos);
        CHECK_EQ(ran.size(), size_t(2));
    }
    {
        // --simulate: pre_process/after_filter/video only.
        // --skip-download: + before_dl/after_video, no
        // post_process/after_move.
        for (const char* mode : {"--simulate", "--skip-download"}) {
            std::vector<std::string> ran;
            CliDeps deps = fixture_deps();
            deps.exec_runner = [&](const std::string& c) {
                ran.push_back(c);
                return 0;
            };
            std::ostringstream out, err;
            int rc = run_cli(
                {mode, "--exec", "pre_process:echo pre", "--exec",
                 "video:echo video", "--exec", "before_dl:echo before",
                 "--exec", "post_process:echo post", "--exec",
                 "echo move", "--exec", "after_video:echo after",
                 "https://example.com/video.mp4"},
                deps, out, err);
            CHECK_EQ(rc, 0);
            bool sim = std::string(mode) == "--simulate";
            CHECK_EQ(ran.size(), sim ? size_t(2) : size_t(4));
            for (const auto& c : ran) {
                CHECK(c.rfind("echo post", 0) != 0);
                CHECK(c.rfind("echo move", 0) != 0);
            }
        }
    }
    {
        // Real shell, harmless command only: default after_move
        // appends the quoted filepath, `true '<path>'` exits 0.
        fs::path dir = tmp / "exec-real";
        { std::error_code ec2; fs::create_directories(dir, ec2); }
        std::ostringstream out, err;
        int rc = run_cli({"--exec", "true", "-o",
                          (dir / "%(id)s.%(ext)s").string(),
                          "https://example.com/video.mp4"},
                         fixture_deps(), out, err);
        CHECK_EQ(rc, 0);
        CHECK(out.str().find("[Exec] Executing command: true ") !=
              std::string::npos);
    }
    // ---- -S/--format-sort family ----
    {
        // Parse: comma-split/strip/drop-empty, later -S prepends
        // (upstream append=-1), reset clears, force toggles.
        auto r = parse_cli_args({"-S", "res:720, fps", "--format-sort",
                                 "+size", "https://a.example/"});
        CHECK(r.options);
        CHECK_EQ(r.options->format_sort.size(), 3u);
        CHECK_EQ(r.options->format_sort[0], "+size");
        CHECK_EQ(r.options->format_sort[1], "res:720");
        CHECK_EQ(r.options->format_sort[2], "fps");
        CHECK(!r.options->format_sort_force);
        auto r2 = parse_cli_args({"-Sres", "--format-sort-reset", "-S",
                                  "abr", "--S-force",
                                  "--no-format-sort-force",
                                  "--format-sort-force",
                                  "https://a.example/"});
        CHECK(r2.options);
        CHECK_EQ(r2.options->format_sort.size(), 1u);
        CHECK_EQ(r2.options->format_sort[0], "abr");
        CHECK(r2.options->format_sort_force);
        auto r3 = parse_cli_args({"--format-sort=", "--format-sort",
                                  " , ", "https://a.example/"});
        CHECK(r3.options && r3.options->format_sort.empty());
        // Abbreviation + flag=value rejection (optparse).
        auto r4 = parse_cli_args({"--format-sort-r", "https://a.example/"});
        CHECK(r4.options && r4.options->format_sort.empty());
        CHECK(!parse_cli_args({"--format-sort-force=yes",
                               "https://a.example/"}).options);
        CHECK(!parse_cli_args({"--S-force=yes",
                               "https://a.example/"}).options);
        CHECK(!parse_cli_args({"-S"}).options);
        // Invalid items: upstream validate_options regex.
        for (const char* bad : {"foo bar", "+", "-res", "+ res",
                                "res!", "9lives!"}) {
            auto rb = parse_cli_args({"-S", bad, "https://a.example/"});
            CHECK(!rb.options);
            CHECK(rb.error.find("invalid format sorting") !=
                  std::string::npos);
        }
        for (const char* good : {"res:", "res~", "codec:vp9:opus",
                                 "_x9", "RES:720"}) {
            CHECK(parse_cli_args({"-S", good, "https://a.example/"})
                      .options);
        }
    }
    {
        // Consumption: sort_info_formats orders worst->best and
        // presorted selection follows it (upstream pools).
        auto info_with = []() {
            Value info = Value::object({});
            info.set("id", Value("x"));
            std::vector<Value> fs = sample_formats();
            info.set("formats", Value(Value::Array(fs)));
            return info;
        };
        auto ids_of = [](const Value& info) {
            std::string ids;
            for (const Value& f : info.find("formats")->as_array()) {
                if (!ids.empty()) ids += ",";
                ids += f.get_string("format_id");
            }
            return ids;
        };
        // Inactive: no reorder.
        {
            Value info = info_with();
            CliOptions o;
            CHECK_EQ(sort_info_formats(info, o), "");
            CHECK_EQ(ids_of(info), "18,22,137,140,248");
            CHECK(!format_sort_active(o));
        }
        // -S +res: smallest resolution is "best" (last); best is
        // muxed-only upstream, so 18 (360p muxed) wins over 22.
        {
            Value info = info_with();
            CliOptions o;
            std::string err;
            CHECK(apply_format_sort_value(o, "+res", &err));
            CHECK(format_sort_active(o));
            CHECK_EQ(sort_info_formats(info, o), "");
            auto formats = info_formats(info);
            auto best = select_format(formats, "best", &err, true);
            CHECK(best && best->get_string("format_id") == "18");
            // 137/248 tie on reversed res; the tie-break depends
            // on FormatSorter's shared-settings history in this
            // process (upstream class-attribute leak), so either
            // 1080p video-only format may be last.
            auto bv = select_format(formats, "bestvideo", &err, true);
            CHECK(bv && (bv->get_string("format_id") == "248" ||
                         bv->get_string("format_id") == "137"));
            auto ba = select_format(formats, "bestaudio", &err, true);
            CHECK(ba && ba->get_string("format_id") == "140");
            // Table lists in sorted order (last row = best last).
            std::string table =
                format_format_table(info, true, &formats, true);
            CHECK(table.rfind("\n140 ") != std::string::npos ||
                  table.find("140 ") != std::string::npos);
        }
        // -S vcodec:avc prefers avc over vp9 at equal res for bv.
        {
            Value info = info_with();
            CliOptions o;
            std::string err;
            CHECK(apply_format_sort_value(o, "vcodec:avc", &err));
            CHECK_EQ(sort_info_formats(info, o), "");
            auto formats = info_formats(info);
            auto bv = select_format(formats, "bestvideo", &err, true);
            CHECK(bv && bv->get_string("format_id") == "137");
        }
        // Force alone activates sorting (priority fields dropped).
        {
            Value info = info_with();
            CliOptions o;
            o.format_sort_force = true;
            CHECK(format_sort_active(o));
            CHECK_EQ(sort_info_formats(info, o), "");
        }
        // Invalid extractor sort field: explicit error, not a
        // silently kept order (only when sorting is active).
        {
            Value info = info_with();
            info.set("_format_sort_fields",
                     Value(Value::Array{Value("bad field!")}));
            CliOptions o;
            std::string err;
            CHECK(apply_format_sort_value(o, "res", &err));
            CHECK(sort_info_formats(info, o).find(
                      "Invalid format sort string") !=
                  std::string::npos);
        }
        // Compat format-sort appends ytdl_default.
        {
            CliOptions o;
            o.general_params.set(
                "compat_opts",
                Value(Value::Array{Value("format-sort")}));
            auto eff = effective_format_sort(o);
            CHECK_EQ(eff.size(), 16u);
            CHECK_EQ(eff[0], "hasaud");
            CHECK(format_sort_active(o));
        }
    }
    {
        // End-to-end via --load-info-json: -F order and -g
        // selection follow -S; invalid -S is a usage error.
        namespace fs = std::filesystem;
        fs::path dir = fs::temp_directory_path() / "ytdlp_fsort_test";
        std::error_code ec;
        fs::remove_all(dir, ec);
        fs::create_directories(dir);
        Value info = Value::object({});
        info.set("id", Value("x"));
        info.set("title", Value("t"));
        std::vector<Value> fs_ = sample_formats();
        info.set("formats", Value(Value::Array(fs_)));
        fs::path jf = dir / "info.json";
        { std::ofstream fp(jf); fp << info.dump(); }
        std::ostringstream out, err;
        int rc = run_cli({"--ignore-config", "--load-info-json",
                          jf.string(), "-g", "-f", "best", "-S",
                          "+res"},
                         fixture_deps(), out, err);
        CHECK_EQ(rc, 0);
        CHECK_EQ(out.str(),
                 "https://cdn.example.com/18.mp4\n");
        std::ostringstream out2, err2;
        rc = run_cli({"--ignore-config", "--load-info-json",
                      jf.string(), "-S", "foo bar"},
                     fixture_deps(), out2, err2);
        CHECK(rc != 0);
        fs::remove_all(dir, ec);
    }
    // ---- multistreams / all-formats / prefer-free-formats ----
    {
        auto r = parse_cli_args({"--video-multistreams",
                                 "--audio-multistreams",
                                 "--prefer-free-formats", "u"});
        CHECK(r.options && r.options->allow_multiple_video_streams &&
              *r.options->allow_multiple_video_streams);
        CHECK(r.options && r.options->allow_multiple_audio_streams &&
              *r.options->allow_multiple_audio_streams);
        CHECK(r.options && r.options->prefer_free_formats);
        // Last one wins, per dest (upstream store_true/false).
        r = parse_cli_args({"--video-multistreams",
                            "--no-video-multistreams",
                            "--prefer-free-formats",
                            "--no-prefer-free-formats", "u"});
        CHECK(r.options && r.options->allow_multiple_video_streams &&
              !*r.options->allow_multiple_video_streams);
        CHECK(r.options && !r.options->prefer_free_formats);
        CHECK(r.options &&
              !effective_allow_multiple_video_streams(*r.options));
        // --all-formats is store_const dest=format: order vs -f.
        r = parse_cli_args({"--all-formats", "u"});
        CHECK(r.options && r.options->format_spec == "all");
        r = parse_cli_args({"--all-formats", "-f", "best", "u"});
        CHECK(r.options && r.options->format_spec == "best");
        r = parse_cli_args({"-f", "best", "--all-formats", "u"});
        CHECK(r.options && r.options->format_spec == "all");
        // Flags take no value.
        CHECK(!parse_cli_args({"--video-multistreams=yes", "u"})
                   .options);
        CHECK(!parse_cli_args({"--all-formats=all", "u"}).options);
        CHECK(!parse_cli_args({"--prefer-free-formats=1", "u"})
                   .options);
        // --compat-options multistreams enables both unless an
        // explicit --no-*multistreams was given.
        r = parse_cli_args({"--compat-options", "multistreams", "u"});
        CHECK(r.options &&
              effective_allow_multiple_video_streams(*r.options));
        CHECK(r.options &&
              effective_allow_multiple_audio_streams(*r.options));
        r = parse_cli_args({"--compat-options", "multistreams",
                            "--no-audio-multistreams", "u"});
        CHECK(r.options &&
              effective_allow_multiple_video_streams(*r.options));
        CHECK(r.options &&
              !effective_allow_multiple_audio_streams(*r.options));
    }
    {
        // Oracle: upstream _merge pruning (yt-dlp 2026.12.12).
        auto ids = [](const std::vector<Value>& v) {
            std::vector<std::string> out;
            for (const auto& f : v)
                out.push_back(f.get_string("format_id"));
            return out;
        };
        auto fmts = sample_formats();  // 18,22,137,140,248
        auto by_id = [&](const char* id) {
            for (const auto& f : fmts)
                if (f.get_string("format_id") == id) return f;
            return fmts[0];
        };
        Value a251 = fmt("251", "webm", 0, "none", "opus", 128);
        CHECK(ids(prune_merge_formats(
                  {by_id("137"), by_id("248"), by_id("140")},
                  false, false)) ==
              std::vector<std::string>({"137", "140"}));
        CHECK(ids(prune_merge_formats(
                  {by_id("137"), by_id("248"), by_id("140")},
                  true, false)) ==
              std::vector<std::string>({"137", "248", "140"}));
        CHECK(ids(prune_merge_formats(
                  {by_id("137"), by_id("140"), a251}, false, false)) ==
              std::vector<std::string>({"137", "140"}));
        CHECK(ids(prune_merge_formats(
                  {by_id("137"), by_id("140"), a251}, false, true)) ==
              std::vector<std::string>({"137", "140", "251"}));
        // Missing codecs (generic/html5 formats): a missing
        // acodec must not prune the real audio part, and the
        // merged container stays mp4, not mkv.
        {
            Value gv = fmt("gv", "mp4", 720, "", "", 1000);
            Value ga = fmt("ga", "m4a", 0, "none", "", 128);
            CHECK(ids(prune_merge_formats({gv, ga}, false, false)) ==
                  std::vector<std::string>({"gv", "ga"}));
            CHECK_EQ(merged_output_ext({gv, ga}, false), "mp4");
        }
        // Merged output ext (upstream get_compatible_ext).
        CHECK_EQ(merged_output_ext({by_id("248"), a251}, true),
                 "webm");
        CHECK_EQ(merged_output_ext({by_id("248"), a251}, false),
                 "webm");
        CHECK_EQ(merged_output_ext({by_id("137"), by_id("140")},
                                   false),
                 "mp4");
        CHECK_EQ(merged_output_ext({by_id("137"), by_id("140")},
                                   true),
                 "mkv");
        CHECK_EQ(merged_output_ext(
                     {by_id("137"), by_id("140"), a251}, false),
                 "mkv");
        // nth-best and starred selectors.
        CHECK_EQ(select_format(fmts, "bv.2")->get_string("format_id"),
                 "248");
        CHECK_EQ(select_format(fmts, "ba.1")->get_string("format_id"),
                 "140");
        CHECK(!select_format(fmts, "bv.3"));
        // all / mergeall.
        std::string err;
        auto all = select_all_formats(fmts, "all", &err);
        CHECK_EQ(all.size(), fmts.size());
        auto all_mp4 = select_all_formats(fmts, "all[ext=mp4]", &err);
        CHECK(ids(all_mp4) ==
              std::vector<std::string>({"137", "22", "18"}));
        auto mall = select_mergeall_formats(fmts, "mergeall", false,
                                            false, &err);
        CHECK_EQ(mall.size(), size_t(2));
        auto mall_v = select_mergeall_formats(fmts, "mergeall", true,
                                              false, &err);
        CHECK(mall_v.size() >= 3u);
    }
    {
        // prefer-free tie-break at identical quality (oracle:
        // FormatSorter order vs order_free).
        Value mp4v = fmt("mp4v", "mp4", 720, "avc1", "none", 1000);
        Value webmv = fmt("webmv", "webm", 720, "avc1", "none", 1000);
        CHECK_EQ(select_format({webmv, mp4v}, "bv", nullptr, false, false)
                     ->get_string("format_id"),
                 "mp4v");
        CHECK_EQ(select_format({mp4v, webmv}, "bv", nullptr, false, true)
                     ->get_string("format_id"),
                 "webmv");
        Value m4aa = fmt("m4aa", "m4a", 0, "none", "mp4a", 128);
        Value opusa = fmt("opusa", "opus", 0, "none", "mp4a", 128);
        CHECK_EQ(select_format({opusa, m4aa}, "ba", nullptr, false, false)
                     ->get_string("format_id"),
                 "m4aa");
        CHECK_EQ(select_format({m4aa, opusa}, "ba", nullptr, false, true)
                     ->get_string("format_id"),
                 "opusa");
    }
    {
        // End-to-end via --load-info-json: all-formats downloads
        // every format; multistreams keeps duplicate streams in
        // the simulated selection; prefer-free changes the
        // merged container.
        fs::path dir = tmp / "multistreams";
        fs::create_directories(dir);
        std::string infofn = (dir / "in.info.json").string();
        {
            std::ofstream fp(infofn);
            fp << R"({"id":"ms1","title":"MS","extractor":"generic",)"
                  R"("webpage_url":"https://example.com/watch?v=ms1",)"
                  R"("formats":[)"
                  R"({"format_id":"18","ext":"mp4","height":360,)"
                  R"("vcodec":"avc1","acodec":"mp4a","tbr":500,)"
                  R"("url":"https://cdn.example.com/18.mp4"},)"
                  R"({"format_id":"137","ext":"mp4","height":1080,)"
                  R"("vcodec":"avc1","acodec":"none","tbr":4000,)"
                  R"("url":"https://cdn.example.com/137.mp4"},)"
                  R"({"format_id":"248","ext":"webm","height":1080,)"
                  R"("vcodec":"vp9","acodec":"none","tbr":2500,)"
                  R"("url":"https://cdn.example.com/248.webm"},)"
                  R"({"format_id":"140","ext":"m4a","vcodec":"none",)"
                  R"("acodec":"mp4a","tbr":128,)"
                  R"("url":"https://cdn.example.com/140.m4a"},)"
                  R"({"format_id":"251","ext":"webm","vcodec":"none",)"
                  R"("acodec":"opus","tbr":128,)"
                  R"("url":"https://cdn.example.com/251.webm"}]})";
        }
        {
            std::ostringstream out, err;
            int rc = run_cli({"--load-info-json", infofn,
                              "--all-formats", "-g"},
                             fixture_deps(), out, err);
            CHECK_EQ(rc, 0);
            size_t lines = 0;
            for (char c : out.str()) lines += c == '\n';
            CHECK_EQ(lines, size_t(5));
        }
        {
            std::string tmpl =
                (dir / "all" / "%(format_id)s.%(ext)s").string();
            std::ostringstream out, err;
            int rc = run_cli({"--load-info-json", infofn,
                              "--all-formats", "-o", tmpl},
                             fixture_deps(), out, err);
            CHECK_EQ(rc, 0);
            size_t n = 0;
            for (const auto& e :
                 fs::directory_iterator(dir / "all")) {
                (void)e;
                ++n;
            }
            CHECK_EQ(n, size_t(5));
            CHECK(fs::exists(dir / "all" / "137.mp4"));
            CHECK(fs::exists(dir / "all" / "251.webm"));
        }
        auto simulate_sel = [&](std::vector<std::string> args) {
            std::vector<std::string> full{"--load-info-json", infofn,
                                          "--simulate"};
            full.insert(full.end(), args.begin(), args.end());
            std::ostringstream out, err;
            int rc = run_cli(full, fixture_deps(), out, err);
            CHECK_EQ(rc, 0);
            return out.str();
        };
        std::string plain = simulate_sel({"-f", "137+248+140"});
        CHECK(plain.find("137") != std::string::npos);
        CHECK(plain.find("248") == std::string::npos);
        std::string multi = simulate_sel(
            {"-f", "137+248+140", "--video-multistreams"});
        CHECK(multi.find("248") != std::string::npos);
        std::string amulti = simulate_sel(
            {"-f", "137+140+251", "--audio-multistreams"});
        CHECK(amulti.find("251") != std::string::npos);
        std::string ano = simulate_sel({"-f", "137+140+251"});
        CHECK(ano.find("251") == std::string::npos);
        {
            std::ostringstream out, err;
            int rc = run_cli({"--load-info-json", infofn, "-f",
                              "137+140", "--get-filename", "-o",
                              "%(id)s.%(ext)s"},
                             fixture_deps(), out, err);
            CHECK_EQ(rc, 0);
            CHECK(out.str().find("ms1.mp4") != std::string::npos);
            std::ostringstream out2, err2;
            rc = run_cli({"--load-info-json", infofn, "-f", "137+140",
                          "--prefer-free-formats", "--get-filename",
                          "-o", "%(id)s.%(ext)s"},
                         fixture_deps(), out2, err2);
            CHECK_EQ(rc, 0);
            CHECK(out2.str().find("ms1.mkv") != std::string::npos);
        }
    }
    {
        // ---- --check-formats family + -F table layouts ----
        // Fixture info via --load-info-json; probe_url is the
        // reachability oracle (no network): cdn .../bad* fails.
        fs::path dir = tmp / "check-formats";
        fs::create_directories(dir);
        std::string infofn = (dir / "in.info.json").string();
        {
            std::ofstream fp(infofn);
            fp << R"({"id":"vid1","title":"Check Title",)"
                  R"("extractor":"generic","_type":"video",)"
                  R"("webpage_url":"https://example.com/watch?v=vid1",)"
                  R"("thumbnails":[)"
                  R"({"id":"t0","url":"https://cdn.example.com/bad.jpg",)"
                  R"("width":120,"height":90},)"
                  R"({"id":"t1","url":"https://cdn.example.com/ok.jpg",)"
                  R"("width":640,"height":360}],)"
                  R"("formats":[)"
                  R"({"format_id":"18","ext":"mp4","height":360,)"
                  R"("width":640,"vcodec":"avc1.42001E","acodec":"mp4a.40.2",)"
                  R"("tbr":500,"filesize":1048576,)"
                  R"("url":"https://cdn.example.com/18.mp4"},)"
                  R"({"format_id":"22","ext":"mp4","height":720,)"
                  R"("width":1280,"vcodec":"avc1.64001F","acodec":"mp4a.40.2",)"
                  R"("tbr":1500,"format_note":"hd",)"
                  R"("url":"https://cdn.example.com/bad22.mp4"},)"
                  R"({"format_id":"137","ext":"mp4","height":1080,)"
                  R"("width":1920,"vcodec":"avc1.640028","acodec":"none",)"
                  R"("tbr":4000,"has_drm":true,)"
                  R"("url":"https://cdn.example.com/bad137.mp4"},)"
                  R"({"format_id":"140","ext":"m4a","vcodec":"none",)"
                  R"("acodec":"mp4a.40.2","abr":128,"asr":44100,)"
                  R"("url":"https://cdn.example.com/140.m4a"}]})";
        }
        std::vector<std::string> probed;
        auto deps_with_probe = [&]() {
            CliDeps deps = fixture_deps();
            deps.probe_url =
                [&probed](const std::string& url,
                          const std::map<std::string, std::string>& h) {
                    probed.push_back(url);
                    auto range = h.find("Range");
                    CHECK(range != h.end() &&
                          range->second == "bytes=0-10240");
                    return url.find("bad") == std::string::npos;
                };
            return deps;
        };
        auto run = [&](std::vector<std::string> args) {
            probed.clear();
            std::ostringstream out, err;
            args.insert(args.begin(),
                        {"--load-info-json", infofn});
            int rc = run_cli(args, deps_with_probe(), out, err);
            return std::tuple<int, std::string, std::string>(
                rc, out.str(), err.str());
        };
        // Table layout (default): upstream columns + delim line;
        // the DRM format is removed before listing (upstream
        // process_info_dict) and only reappears, DRM-flagged,
        // under --allow-unplayable-formats. Old layout: 4 cols.
        {
            auto [rc, out, err] = run({"-F"});
            CHECK_EQ(rc, 0);
            CHECK(out.find("[info] Available formats for vid1:") !=
                  std::string::npos);
            CHECK(out.find("RESOLUTION") != std::string::npos);
            CHECK(out.find("MORE INFO") != std::string::npos);
            CHECK(out.find("\n137 ") == std::string::npos);
            CHECK(probed.empty());  // -F alone never probes
            auto [rcu, outu, erru] =
                run({"-F", "--allow-unplayable-formats"});
            CHECK_EQ(rcu, 0);
            CHECK(outu.find("DRM") != std::string::npos);
            CHECK(outu.find("\n137 ") != std::string::npos);
            auto [rc2, out2, err2] = run({"-F", "--list-formats-old"});
            CHECK_EQ(rc2, 0);
            CHECK(out2.find("format code") != std::string::npos);
            CHECK(out2.find("extension") != std::string::npos);
            CHECK(out2.find("MORE INFO") == std::string::npos);
            CHECK(out2.find("audio only") != std::string::npos);
            auto [rc3, out3, err3] =
                run({"-F", "--compat-options", "list-formats"});
            CHECK_EQ(rc3, 0);
            CHECK(out3.find("format code") != std::string::npos);
        }
        // --check-all-formats: bad formats + bad thumbnail are
        // dropped before listing; every format probed once.
        {
            auto [rc, out, err] = run({"-F", "--check-all-formats"});
            CHECK_EQ(rc, 0);
            // DRM format removed before checking: not probed.
            CHECK(out.find("Testing format 137") == std::string::npos);
            CHECK(out.find("Unable to download format 22") !=
                  std::string::npos);
            // Table rows: 18 and 140 survive, 22/137 gone. (The
            // Testing lines mention the ids, so check row shape.)
            CHECK(out.find("\n18 ") != std::string::npos);
            CHECK(out.find("\n22 ") == std::string::npos);
            CHECK(out.find("\n137 ") == std::string::npos);
            CHECK_EQ(probed.size(), size_t(5));  // 3 formats + 2 thumbs
            auto [rc2, out2, err2] =
                run({"--check-all-formats", "--list-thumbnails"});
            CHECK_EQ(rc2, 0);
            CHECK(out2.find("ok.jpg") != std::string::npos);
            CHECK(out2.find("bad.jpg") == std::string::npos);
            // -j dumps only the checked formats.
            auto [rc3, out3, err3] = run({"-j", "--check-all-formats"});
            CHECK_EQ(rc3, 0);
            Value info = parse_json(out3);
            CHECK(info.is_object());
            const Value* fmts = info.find("formats");
            CHECK(fmts && fmts->is_array() &&
                  fmts->as_array().size() == 2);
        }
        // --check-formats (selected): best (137 DRM/bad, then 22
        // bad) falls through to a working format; -g prints it.
        {
            auto [rc, out, err] =
                run({"--check-formats", "-f", "best", "-g"});
            CHECK_EQ(rc, 0);
            CHECK(out.find("https://cdn.example.com/18.mp4") !=
                  std::string::npos);
            CHECK(err.find("WARNING: Unable to download format") !=
                  std::string::npos);
            // Explicit id that fails: explicit error, no download.
            auto [rc2, out2, err2] =
                run({"--check-formats", "-f", "22", "-g"});
            CHECK_EQ(rc2, 1);
            // Fallback chain re-selects after a failed probe.
            auto [rc3, out3, err3] =
                run({"--check-formats", "-f", "22/18", "-g"});
            CHECK_EQ(rc3, 0);
            CHECK(out3.find("18.mp4") != std::string::npos);
        }
        // Default (unset): the DRM format is removed before
        // selection (upstream), so bestvideo falls back to the
        // best muxed format and nothing is probed. Under
        // --allow-unplayable-formats the DRM format is probed
        // (has_drm), fails, and selection falls through.
        {
            auto [rc, out, err] = run({"-f", "bestvideo", "-g"});
            CHECK_EQ(rc, 0);
            CHECK(probed.empty());
            CHECK(out.find("bad137") == std::string::npos);
            auto [rc2, out2, err2] = run(
                {"--allow-unplayable-formats", "-f", "bestvideo",
                 "-g"});
            CHECK_EQ(rc2, 0);
            CHECK_EQ(probed.size(), size_t(1));
            CHECK(probed[0].find("bad137") != std::string::npos);
            CHECK(out2.find("bad137") == std::string::npos);
        }
        // --no-check-formats: nothing is probed; the DRM format
        // still needs --allow-unplayable-formats to be picked.
        {
            auto [rc, out, err] = run({"--no-check-formats",
                                       "--allow-unplayable-formats",
                                       "-f", "bestvideo", "-g"});
            CHECK_EQ(rc, 0);
            CHECK(probed.empty());
            CHECK(out.find("bad137") != std::string::npos);
        }
        // Table renderer directly: preference < -1000 hidden,
        // empty info, old-layout note fields.
        {
            Value info = parse_json(
                R"({"id":"x","formats":[)"
                R"({"format_id":"sb","ext":"mhtml","preference":-2000,)"
                R"("url":"https://cdn.example.com/sb"},)"
                R"({"format_id":"18","ext":"mp4","height":360,)"
                R"("vcodec":"avc1","acodec":"mp4a","tbr":500,)"
                R"("url":"https://cdn.example.com/18.mp4"}]})");
            std::string table = format_format_table(info, true);
            CHECK(table.find("sb") == std::string::npos);
            CHECK(table.find("18") != std::string::npos);
            std::string old = format_format_table(info, false);
            CHECK(old.find("500k") != std::string::npos);
            Value empty = parse_json(R"({"id":"y"})");
            CHECK(format_format_table(empty, true)
                      .find("y has no formats") != std::string::npos);
        }
    }
    {
        // ---- merge-output-format / allow-unplayable / dynamic-mpd
        // (wave2/04; oracle: yt-dlp 2026.12.12 parseOpts +
        // validate_options + get_compatible_ext + _parse_mpd) ----
        auto r = parse_cli_args({"https://example.com/v"});
        CHECK(r.options && !r.options->merge_output_format &&
              !r.options->allow_unplayable_formats &&
              r.options->dynamic_mpd);
        r = parse_cli_args({"--merge-output-format", "mp4/mkv",
                            "--allow-unplayable-formats",
                            "--ignore-dynamic-mpd",
                            "https://example.com/v"});
        CHECK(r.options && r.options->merge_output_format &&
              *r.options->merge_output_format == "mp4/mkv" &&
              r.options->allow_unplayable_formats &&
              !r.options->dynamic_mpd);
        // Aliases + last-one-wins on every dest.
        r = parse_cli_args({"--merge-output-format", "mkv",
                            "--merge-output-format=webm",
                            "--allow-unplayable-formats",
                            "--no-allow-unplayable-formats",
                            "--ignore-dynamic-mpd",
                            "--no-ignore-dynamic-mpd",
                            "https://example.com/v"});
        CHECK(r.options && *r.options->merge_output_format == "webm" &&
              !r.options->allow_unplayable_formats &&
              r.options->dynamic_mpd);
        r = parse_cli_args({"--allow-dynamic-mpd",
                            "--no-allow-dynamic-mpd",
                            "--no-allow-unplayable-formats",
                            "--allow-unplayable-formats",
                            "https://example.com/v"});
        CHECK(r.options && !r.options->dynamic_mpd &&
              r.options->allow_unplayable_formats);
        // Unique-prefix abbreviations resolve like optparse.
        r = parse_cli_args({"--merge-out", "mp4", "--allow-unplayable",
                            "--ignore-dynamic",
                            "https://example.com/v"});
        CHECK(r.options && *r.options->merge_output_format == "mp4" &&
              r.options->allow_unplayable_formats &&
              !r.options->dynamic_mpd);
        // Flag=value and missing value are parse errors.
        CHECK(!parse_cli_args({"--allow-unplayable-formats=x", "u"})
                   .options);
        CHECK(!parse_cli_args({"--ignore-dynamic-mpd=x", "u"}).options);
        CHECK(!parse_cli_args({"--merge-output-format"}).options);
        // validate_options oracle: supported containers and
        // "/"-lists pass; upstream re.match prefix semantics let
        // "mp4junk"/"mp4/"/"mp4//mkv" through too, while
        // "MP4"/""/"/mp4" are invalid.
        for (const char* v : {"avi", "flv", "mkv", "mov", "mp4",
                              "webm", "mp4/mkv", "mkv/mp4", "mp4junk",
                              "mp4/", "mp4//mkv"})
            CHECK(valid_merge_output_format(v));
        for (const char* v : {"MP4", "", "/mp4", "ts", "m4a"})
            CHECK(!valid_merge_output_format(v));
        CHECK(!parse_cli_args({"--merge-output-format", "MP4", "u"})
                   .options);
        CHECK(!parse_cli_args({"--merge-output-format=", "u"}).options);
        // Conflicts: upstream report_conflict disables + warns.
        r = parse_cli_args({"--allow-unplayable-formats",
                            "--embed-metadata", "--embed-chapters",
                            "--embed-info-json", "--embed-subs",
                            "--embed-thumbnail", "-x",
                            "--remux-video", "mp4",
                            "--sponsorblock-remove", "all",
                            "--fixup", "force", "--xattrs",
                            "https://example.com/v"});
        CHECK(r.options && !r.options->add_metadata &&
              r.options->add_chapters && !*r.options->add_chapters &&
              r.options->embed_info_json &&
              !*r.options->embed_info_json &&
              !r.options->embed_subs &&
              !r.options->embed_thumbnail &&
              !r.options->extract_audio &&
              r.options->remux_video.empty() &&
              r.options->sponsorblock_remove.empty() &&
              r.options->post_wire.fixup == "never" &&
              r.options->post_wire.xattrs &&
              !*r.options->post_wire.xattrs);
        CHECK_EQ(r.options->unplayable_conflict_warnings.size(),
                 size_t(10));
        if (!r.options->unplayable_conflict_warnings.empty())
            CHECK(r.options->unplayable_conflict_warnings[0].find(
                      "--embed-metadata is ignored since "
                      "--allow-unplayable-formats was given") !=
                  std::string::npos);
        // No conflict resolution without the flag.
        r = parse_cli_args({"--embed-metadata", "-x",
                            "--remux-video", "mp4", "u"});
        CHECK(r.options && r.options->add_metadata &&
              r.options->extract_audio &&
              r.options->remux_video == "mp4" &&
              r.options->unplayable_conflict_warnings.empty());

        // cli_merge_output_ext oracle (get_compatible_ext).
        auto merge_ext = [](const std::optional<std::string>& pref,
                            const Value& v, const Value& a,
                            bool embed_thumb = false,
                            bool with_thumbs = false) {
            CliOptions o;
            o.merge_output_format = pref;
            o.embed_thumbnail = embed_thumb;
            Value info = Value::object({});
            if (with_thumbs)
                info.set("thumbnails",
                         Value(Value::Array({Value::object({})})));
            return cli_merge_output_ext(o, info, {v, a});
        };
        Value v_mp4 = fmt("137", "mp4", 1080, "avc1", "none");
        Value a_m4a = fmt("140", "m4a", 0, "none", "mp4a");
        Value v_webm = fmt("248", "webm", 1080, "vp9", "none");
        Value a_webm = fmt("251", "webm", 0, "none", "opus");
        CHECK_EQ(merge_ext(std::nullopt, v_mp4, a_m4a), "mp4");
        // No codec info (Generic direct media): role inferred
        // from ext, mp4+m4a still merges to mp4.
        CHECK_EQ(merge_ext(std::nullopt,
                           fmt("v", "mp4", 720, "", ""),
                           fmt("a", "m4a", 0, "", "")),
                 "mp4");
        CHECK_EQ(merge_ext(std::nullopt, v_webm, a_webm), "webm");
        CHECK_EQ(merge_ext(std::nullopt, v_mp4, a_webm), "mkv");
        CHECK_EQ(merge_ext(std::string("mkv"), v_mp4, a_m4a), "mkv");
        CHECK_EQ(merge_ext(std::string("mp4/mkv"), v_mp4, a_m4a),
                 "mp4");
        CHECK_EQ(merge_ext(std::string("webm/mkv"), v_mp4, a_m4a),
                 "mkv");
        CHECK_EQ(merge_ext(std::string("webm/mkv"), v_webm, a_webm),
                 "webm");
        CHECK_EQ(merge_ext(std::string("mp4"), v_webm, a_webm), "mp4");
        CHECK_EQ(merge_ext(std::string("avi"), v_mp4, a_m4a), "avi");
        CHECK_EQ(merge_ext(std::string("mov"), v_webm, a_webm), "mov");
        // Junk preference entries are dropped, never an ext.
        CHECK_EQ(merge_ext(std::string("mp4junk"), v_mp4, a_m4a),
                 "mp4");
        CHECK_EQ(merge_ext(std::string("mp4/.."), v_webm, a_webm),
                 "mp4");
        // webm + embed-thumbnail + thumbnails -> mkv, only when
        // merge_output_format is unset.
        CHECK_EQ(merge_ext(std::nullopt, v_webm, a_webm, true, true),
                 "mkv");
        CHECK_EQ(merge_ext(std::nullopt, v_webm, a_webm, true, false),
                 "webm");
        CHECK_EQ(merge_ext(std::string("webm"), v_webm, a_webm, true,
                           true),
                 "webm");

        // End-to-end via --load-info-json: filename ext, DRM
        // filtering/listing, unmerged parts.
        fs::path dir = tmp / "merge-mpd";
        fs::create_directories(dir);
        std::string infofn = (dir / "in.info.json").string();
        {
            std::ofstream fp(infofn);
            fp << R"({"id":"mm1","title":"Merge Title","ext":"mp4",)"
                  R"("formats":[)"
                  R"({"format_id":"137","ext":"mp4","height":1080,)"
                  R"("vcodec":"avc1","acodec":"none",)"
                  R"("url":"https://cdn.example.com/137.mp4"},)"
                  R"({"format_id":"140","ext":"m4a","vcodec":"none",)"
                  R"("acodec":"mp4a",)"
                  R"("url":"https://cdn.example.com/140.m4a"},)"
                  R"({"format_id":"248","ext":"webm","height":1080,)"
                  R"("vcodec":"vp9","acodec":"none",)"
                  R"("url":"https://cdn.example.com/248.webm"},)"
                  R"({"format_id":"251","ext":"webm","vcodec":"none",)"
                  R"("acodec":"opus",)"
                  R"("url":"https://cdn.example.com/251.webm"},)"
                  R"({"format_id":"999","ext":"mp4","height":2160,)"
                  R"("vcodec":"avc1","acodec":"mp4a","has_drm":true,)"
                  R"("url":"https://cdn.example.com/999.mp4"}]})";
        }
        std::string tmpl = (dir / "out.%(ext)s").string();
        auto run = [&](std::vector<std::string> args,
                       std::ostringstream& out,
                       std::ostringstream& err) {
            args.push_back("--load-info-json");
            args.push_back(infofn);
            args.push_back("-o");
            args.push_back(tmpl);
            return run_cli(args, fixture_deps(), out, err);
        };
        {
            std::ostringstream out, err;
            CHECK_EQ(run({"-f", "137+140", "--merge-output-format",
                          "mkv", "--get-filename"},
                         out, err),
                     0);
            CHECK(out.str().find("out.mkv") != std::string::npos);
        }
        {
            std::ostringstream out, err;
            CHECK_EQ(run({"-f", "248+251", "--get-filename"}, out,
                         err),
                     0);
            CHECK(out.str().find("out.webm") != std::string::npos);
        }
        {
            std::ostringstream out, err;
            CHECK_EQ(run({"-f", "248+251", "--merge-output-format",
                          "mp4", "--get-filename"},
                         out, err),
                     0);
            CHECK(out.str().find("out.mp4") != std::string::npos);
        }
        {
            // DRM format hidden from -F and unselectable by
            // default; visible/selectable with the flag.
            std::ostringstream out, err;
            CHECK_EQ(run({"-F"}, out, err), 0);
            CHECK(out.str().find("999") == std::string::npos);
            std::ostringstream out2, err2;
            CHECK_EQ(run({"-F", "--allow-unplayable-formats"}, out2,
                         err2),
                     0);
            CHECK(out2.str().find("999") != std::string::npos);
            CHECK(err2.str().find("UNPLAYABLE") !=
                  std::string::npos);
            std::ostringstream out3, err3;
            CHECK_EQ(run({"-f", "999", "--get-url"}, out3, err3), 1);
            // With --allow-unplayable-formats the DRM format is
            // selectable, but the default check mode still
            // probes has_drm candidates (wave2-03) and this
            // fixture has no working probe for it; opting out
            // of checking selects it.
            std::ostringstream out4, err4;
            CHECK(run({"-f", "999", "--get-url",
                       "--allow-unplayable-formats"},
                      out4, err4) != 0);
            std::ostringstream out5, err5;
            CHECK_EQ(run({"-f", "999", "--get-url",
                          "--allow-unplayable-formats",
                          "--no-check-formats"},
                         out5, err5),
                     0);
            CHECK(out5.str().find("999.mp4") != std::string::npos);
        }
        {
            // Unplayable merge: parts kept separate, no mux.
            std::ostringstream out, err;
            CHECK_EQ(run({"-f", "137+140",
                          "--allow-unplayable-formats"},
                         out, err),
                     0);
            CHECK(fs::exists(dir / "out.f137.mp4"));
            CHECK(fs::exists(dir / "out.f140.m4a"));
            CHECK(!fs::exists(dir / "out.mp4"));
            CHECK(err.str().find("won't be merged") !=
                  std::string::npos);
        }
        {
            // Conflict warnings reach stderr.
            std::ostringstream out, err;
            CHECK_EQ(run({"--allow-unplayable-formats",
                          "--embed-metadata", "--remux-video", "mp4",
                          "--simulate"},
                         out, err),
                     0);
            CHECK(err.str().find(
                      "--embed-metadata is ignored since "
                      "--allow-unplayable-formats") !=
                  std::string::npos);
            CHECK(err.str().find("--remux-video is ignored") !=
                  std::string::npos);
        }
        // Dynamic MPD through the extractor params: listed by
        // default, no formats with --ignore-dynamic-mpd, back
        // with --allow-dynamic-mpd (last wins).
        {
            CliDeps deps = fixture_deps();
            deps.fetch = [](const FetchRequest& req)
                -> std::optional<FetchResult> {
                if (req.url == "https://example.com/dyn.mpd")
                    return FetchResult{
                        "<?xml version=\"1.0\"?>\n"
                        "<MPD xmlns=\"urn:mpeg:dash:schema:mpd:2011\" "
                        "type=\"dynamic\"><Period>"
                        "<AdaptationSet mimeType=\"video/mp4\">"
                        "<Representation id=\"v1\" "
                        "bandwidth=\"1000000\" width=\"640\" "
                        "height=\"360\" codecs=\"avc1.4d401e\">"
                        "<BaseURL>https://cdn.example.com/live.mp4"
                        "</BaseURL></Representation>"
                        "</AdaptationSet></Period></MPD>",
                        req.url};
                return std::nullopt;
            };
            std::ostringstream out, err;
            CHECK_EQ(run_cli({"-F", "https://example.com/dyn.mpd"},
                             deps, out, err),
                     0);
            CHECK(out.str().find("v1") != std::string::npos);
            std::ostringstream out2, err2;
            CHECK_EQ(run_cli({"-F", "--ignore-dynamic-mpd",
                              "https://example.com/dyn.mpd"},
                             deps, out2, err2),
                     1);
            std::ostringstream out3, err3;
            CHECK_EQ(run_cli({"-F", "--ignore-dynamic-mpd",
                              "--allow-dynamic-mpd",
                              "https://example.com/dyn.mpd"},
                             deps, out3, err3),
                     0);
        }
    }
    {
        // --test / --encoding / --bidi-workaround (wave2-05):
        // parse shapes mirror upstream optparse.
        auto p1 = parse_cli_args({"--test", "--encoding", "ascii",
                                  "--bidi-workaround",
                                  "https://example.com/v"});
        CHECK(p1.options.has_value());
        CHECK(p1.options->test);
        CHECK(p1.options->encoding.value_or("") == "ascii");
        CHECK(p1.options->bidi_workaround);
        auto p2 = parse_cli_args({"--encoding=", "--encoding",
                                  "utf-8", "https://example.com/v"});
        CHECK(p2.options.has_value());
        CHECK(p2.options->encoding.value_or("") == "utf-8");
        auto p3 = parse_cli_args({"--encoding=",
                                  "https://example.com/v"});
        CHECK(p3.options.has_value());
        CHECK(p3.options->encoding.has_value() &&
              p3.options->encoding->empty());
        CHECK(!parse_cli_args({"--test=x"}).options.has_value());
        CHECK(!parse_cli_args({"--bidi-workaround=x"})
                   .options.has_value());
        CHECK(!parse_cli_args({"--encoding"}).options.has_value());
        // Unique-prefix abbreviation, like optparse.
        auto p4 = parse_cli_args({"--te", "--enc", "ascii",
                                  "--bidi", "https://example.com/v"});
        CHECK(p4.options.has_value() && p4.options->test &&
              p4.options->bidi_workaround);
    }
    {
        // --encoding converts stdout messages, dropping
        // unrepresentable chars (upstream write_string
        // encode(enc, 'ignore')); --get-title is a message.
        CliDeps deps = fixture_deps();
        std::ostringstream out, err;
        int rc = run_cli({"--encoding", "ascii", "--get-title",
                          "https://example.com/video.mp4"},
                         deps, out, err);
        CHECK_EQ(rc, 0);
        CHECK(out.str().find_first_of("\xC3\xE7") ==
              std::string::npos);
        // Unknown encoding: explicit error, not a silent no-op.
        std::ostringstream out2, err2;
        rc = run_cli({"--encoding", "bogus-enc-xyz",
                      "https://example.com/video.mp4"},
                     deps, out2, err2);
        CHECK_EQ(rc, 1);
        CHECK(err2.str().find("unknown encoding: bogus-enc-xyz") !=
              std::string::npos);
        // ...but --version stays parser-layer, like upstream.
        std::ostringstream out3, err3;
        rc = run_cli({"--encoding", "bogus-enc-xyz", "--version"},
                     deps, out3, err3);
        CHECK_EQ(rc, 0);
        CHECK(!out3.str().empty());
    }
    {
        // --bidi-workaround without bidiv/fribidi: upstream
        // warning once, run still succeeds.  (When a tool is
        // installed the warning is absent; either way rc==0.)
        CliDeps deps = fixture_deps();
        std::ostringstream out, err;
        int rc = run_cli({"--bidi-workaround", "--simulate",
                          "https://example.com/video.mp4"},
                         deps, out, err);
        CHECK_EQ(rc, 0);
        if (!bidi_workaround_available())
            CHECK(err.str().find(
                      "Could not find fribidi executable, "
                      "ignoring --bidi-workaround") !=
                  std::string::npos);
    }
    {
        // --test HTTP: Range bytes=0-10240 is requested and a
        // Range-ignoring body is truncated to 10241 bytes,
        // succeeding (not simulate: a file is written).
        namespace fs = std::filesystem;
        fs::path dir = tmp / "test-mode";
        fs::create_directories(dir);
        CliDeps deps = fixture_deps();
        std::map<std::string, std::string> seen_headers;
        deps.download_file = [&](const std::string&,
                                 const std::map<std::string,
                                                std::string>& h,
                                 const std::string& path,
                                 const std::function<void(
                                     std::int64_t, std::int64_t)>&) {
            seen_headers = h;
            std::ofstream fp(path, std::ios::binary);
            fp << std::string(20000, 'x');
            fp.close();
            return std::optional<std::int64_t>(20000);
        };
        std::ostringstream out, err;
        int rc = run_cli({"--test", "-o",
                          (dir / "%(id)s.%(ext)s").string(),
                          "https://example.com/video.mp4"},
                         deps, out, err);
        CHECK_EQ(rc, 0);
        CHECK_EQ(seen_headers["Range"], std::string("bytes=0-10240"));
        bool found = false;
        for (auto& e : fs::directory_iterator(dir)) {
            found = true;
            CHECK_EQ(fs::file_size(e.path()),
                     std::uintmax_t(10241));
        }
        CHECK(found);
    }
    {
        // --test HLS: only the first segment is fetched/written.
        namespace fs = std::filesystem;
        fs::path dir = tmp / "test-hls";
        fs::create_directories(dir);
        CliDeps deps = fixture_deps();
        std::vector<std::string> fetched;
        auto orig = deps.get_bytes;
        deps.get_bytes = [&](const std::string& url,
                             const std::map<std::string,
                                            std::string>& h) {
            fetched.push_back(url);
            return orig(url, h);
        };
        std::ostringstream out, err;
        int rc = run_cli({"--test", "-o",
                          (dir / "%(id)s.%(ext)s").string(),
                          "https://example.com/stream.m3u8"},
                         deps, out, err);
        CHECK_EQ(rc, 0);
        CHECK(std::find(fetched.begin(), fetched.end(),
                        "https://example.com/seg1.ts") !=
              fetched.end());
        CHECK(std::find(fetched.begin(), fetched.end(),
                        "https://example.com/seg2.ts") ==
              fetched.end());
        for (auto& e : fs::directory_iterator(dir))
            CHECK_EQ(read_file(e.path().string()),
                     std::string("SEG1"));
    }
    return test_finish("cli");
}
