// Tests for src/cli.{hpp,cpp} + src/http_fetcher.hpp helpers.
// Fixture fetchers only; no real site is contacted.
#include "cli.hpp"

#include <filesystem>
#include <fstream>
#include <sstream>

#include "http_fetcher.hpp"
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
        std::ostringstream out, err;
        int rc = run_cli({"-f", "no-such-format",
                          "https://example.com/video.mp4"},
                         fixture_deps(), out, err);
        CHECK_EQ(rc, 1);
        CHECK(err.str().find("ERROR") != std::string::npos);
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
    fs::remove_all(tmp);
    return test_finish("cli");
}
