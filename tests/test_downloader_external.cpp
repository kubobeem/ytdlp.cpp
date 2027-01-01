// Tests for downloader/external.py.
// Python oracle: test/test_downloader_external.py (command builders)
// + the module's own behaviour.  All external processes go through a
// fake ProcessRunner; no real downloader binary is invoked
// (one watchdog check runs `sh` through the real runner).
#include "test_common.hpp"
#include <algorithm>
#include <cstdlib>
#include <chrono>
#include <thread>

#include <filesystem>
#include <fstream>
#if defined(__unix__) || defined(__APPLE__)
#include <sys/stat.h>
#endif

#include "downloader_external.hpp"
#include "process_runner.hpp"

namespace fs = std::filesystem;
using namespace ytdlp;

namespace {

std::string tmpdir(const std::string& name) {
    fs::path d = fs::temp_directory_path() / ("ytdlp_external_test_" + name);
    std::error_code ec;
    fs::remove_all(d, ec);
    fs::create_directories(d);
    return d.string();
}

void write_file(const std::string& path, const std::string& content) {
    std::ofstream out(path, std::ios::binary);
    out << content;
}

std::string read_file(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

bool has_arg(const std::vector<std::string>& argv, const std::string& want) {
    return std::find(argv.begin(), argv.end(), want) != argv.end();
}

bool has_pair(const std::vector<std::string>& argv, const std::string& a, const std::string& b) {
    for (size_t i = 0; i + 1 < argv.size(); ++i) {
        if (argv[i] == a && argv[i + 1] == b) return true;
    }
    return false;
}

std::string strip_file_prefix(std::string s) {
    if (s.rfind("file:", 0) == 0) return s.substr(5);
    return s;
}

struct FakeRunner {
    std::vector<std::vector<std::string>> calls;
    std::string curl_version_out = "curl 8.5.0 (x86_64-pc-linux-gnu) libcurl/8.5.0\n";
    std::string ffmpeg_bsfs =
        "ffmpeg version 6.1.1\n  libavformat    60. 16.100 / 60. 16.100\n"
        "Bitstream filters:\n aac_adtstoasc\n setts\n";
    bool make_fragments = false;
    int returncode = 0;

    ProcessResult operator()(const std::vector<std::string>& argv, const ProcessOptions& opts) {
        calls.push_back(argv);
        ProcessResult r;
        if (argv.empty()) {
            r.returncode = -1;
            return r;
        }
        const std::string& exe = argv[0];
        if (exe == "curl" && has_arg(argv, "-V")) {
            r.stdout_text = curl_version_out;
            return r;
        }
        if (exe == "ffmpeg" && has_arg(argv, "-bsfs")) {
            r.stdout_text = ffmpeg_bsfs;
            return r;
        }
        if (exe == "ffprobe" && has_arg(argv, "-bsfs")) {
            r.stdout_text = "ffprobe version 6.1.1\n";
            return r;
        }
        if (exe == "missing-ffmpeg" || exe == "missing-ffprobe") {
            r.returncode = -1;
            return r;
        }
        // Conversion run: create the output file.
        r.returncode = returncode;
        std::string out_file;
        for (size_t i = 0; i + 1 < argv.size(); ++i) {
            if (argv[i] == "-o" || argv[i] == "-O" || argv[i] == "--output") {
                out_file = argv[i + 1];
            }
        }
        if (out_file.empty()) {
            // aria2c: --dir + --out
            std::string dir, out;
            for (size_t i = 0; i + 1 < argv.size(); ++i) {
                if (argv[i] == "--dir") dir = argv[i + 1];
                if (argv[i] == "--out") out = argv[i + 1];
            }
            if (!out.empty()) out_file = dir + out;
        }
        if (out_file.empty() && !argv.empty()) {
            // ffmpeg: last arg is the output (file: prefixed).
            out_file = strip_file_prefix(argv.back());
            if (!out_file.empty() && out_file[0] == '-') out_file.clear();
        }
        if (!out_file.empty() && returncode == 0) {
            write_file(out_file, "fake-output");
        }
        if (make_fragments && !out_file.empty()) {
            write_file(out_file + "-Frag0", "frag0;");
            write_file(out_file + "-Frag1", "frag1;");
        }
        (void)opts;
        return r;
    }

    ProcessRunner as_runner() {
        return [this](const std::vector<std::string>& a, const ProcessOptions& o) {
            return (*this)(a, o);
        };
    }
};

Value base_info(const std::string& url, const std::string& protocol = "http") {
    return Value::object({
        {"url", Value(url)},
        {"protocol", Value(protocol)},
        {"ext", Value("mp4")},
    });
}

std::shared_ptr<YoutubeDLCookieJar> jar_with_cookie() {
    auto jar = std::make_shared<YoutubeDLCookieJar>();
    Cookie c;
    c.name = "session";
    c.value = "abc";
    c.domain = "example.com";
    c.domain_specified = true;
    c.path = "/";
    jar->set_cookie(c);
    return jar;
}

}  // namespace

int main() {
    // Fake-runner tests must not probe example.com.
    setenv("YTDLP_CPP_NO_REDIRECT_PROBE", "1", 1);
    {
        // Registry helpers.
        auto names = list_external_downloaders();
        CHECK_EQ(names.size(), 6u);
        CHECK_EQ(names[0], "aria2c");
        CHECK_EQ(names[4], "httpie");
        CHECK_EQ(names[5], "wget");
        CHECK_EQ(get_external_downloader_name("curl").value_or(""), "curl");
        CHECK_EQ(get_external_downloader_name("/usr/bin/wget").value_or(""), "wget");
        CHECK_EQ(get_external_downloader_name("http").value_or(""), "httpie");
        CHECK_EQ(get_external_downloader_name("aria2c").value_or(""), "aria2c");
        CHECK_EQ(get_external_downloader_name("ffmpeg").value_or(""), "ffmpeg");
        CHECK_EQ(get_external_downloader_name("my-curl-thing").value_or(""), "curl");
        CHECK(!get_external_downloader_name("unknown-tool"));
        // No bare-substring mis-selection.
        CHECK(!get_external_downloader_name("mycurlfoo"));
        CHECK(!get_external_downloader_name("curlfoo"));
        CHECK(!get_external_downloader_name("httpfoo"));
        CHECK(!get_external_downloader_name("aria2"));
        CHECK_EQ(get_external_downloader_name("httpie-x").value_or(""), "httpie");
        CHECK_EQ(get_external_downloader_name("CURL").value_or(""), "curl");
        CHECK_EQ(get_external_downloader_name("/usr/bin/http").value_or(""), "httpie");
    }
    {
        // CurlFD version probe.
        FakeRunner fake;
        CurlFD fd(YdlHooks(), Value::object({}), nullptr, fake.as_runner());
        std::string path = fd.available_with_runner(fake.as_runner());
        CHECK_EQ(path, "curl");
        CHECK(fd.curl_version() == std::make_tuple(8, 5));
        fake.curl_version_out = "curl 7.58.0 (x86_64-pc-linux-gnu) libcurl/7.58.0\n";
        CurlFD fd2(YdlHooks(), Value::object({}), nullptr, fake.as_runner());
        fd2.available_with_runner(fake.as_runner());
        CHECK(fd2.curl_version() == std::make_tuple(7, 58));
    }
    {
        // CurlFD make_cmd (new curl: stdin cookies).
        FakeRunner fake;
        CurlFD fd(YdlHooks(), Value::object({}), nullptr, fake.as_runner());
        fd.available_with_runner(fake.as_runner());
        Value params = Value::object({
            {"retries", Value(3.0)},
            {"continuedl", Value(true)},
            {"ratelimit", Value(1000.0)},
        });
        CurlFD fd2(YdlHooks(), params, nullptr, fake.as_runner());
        fd2.available_with_runner(fake.as_runner());
        Value info = base_info("https://example.com/v.mp4");
        info.set("http_headers",
                 Value::object({{"User-Agent", Value("test-agent")}}));
        auto cmd = fd2.make_cmd("/tmp/out.mp4", info);
        CHECK_EQ(cmd[0], "curl");
        // -q must be first (disables .curlrc); --globoff stops
        // URL sequence expansion into extra transfers.
        CHECK_EQ(cmd[1], "-q");
        CHECK(has_arg(cmd, "--globoff"));
        // No proxy key: curl's *_proxy env lookup stays in
        // place (upstream); only explicit "" forces direct.
        CHECK(!has_pair(cmd, "--noproxy", "*"));
        {
            Value direct_params = params;
            direct_params.set("proxy", Value(""));
            CurlFD fd_direct(YdlHooks(), direct_params, nullptr,
                             fake.as_runner());
            fd_direct.available_with_runner(fake.as_runner());
            auto direct_cmd =
                fd_direct.make_cmd("/tmp/out.mp4", info);
            CHECK(has_pair(direct_cmd, "--noproxy", "*"));
        }
        CHECK(has_arg(cmd, "--location"));
        CHECK(has_pair(cmd, "-o", "/tmp/out.mp4"));
        CHECK(has_arg(cmd, "--compressed"));
        CHECK(has_pair(cmd, "--cookie", "-"));
        CHECK(has_pair(cmd, "--header", "User-Agent: test-agent"));
        CHECK(has_pair(cmd, "--continue-at", "-"));
        CHECK(has_pair(cmd, "--retry", "3"));
        CHECK(has_pair(cmd, "--limit-rate", "1000"));
        CHECK_EQ(cmd.back(), "https://example.com/v.mp4");
    }
    {
        // CurlFD make_cmd (old curl: cookies file).
        std::string dir = tmpdir("curl_old");
        FakeRunner fake;
        fake.curl_version_out = "curl 7.58.0 (x86_64-pc-linux-gnu) libcurl/7.58.0\n";
        auto jar = jar_with_cookie();
        CurlFD fd(YdlHooks(), Value::object({}), nullptr, fake.as_runner(), jar);
        fd.available_with_runner(fake.as_runner());
        auto cmd = fd.make_cmd(dir + "/out.mp4", base_info("https://example.com/v.mp4"));
        CHECK(has_arg(cmd, "--cookie"));
        CHECK(!has_pair(cmd, "--cookie", "-"));
        // The cookies file was written to a temp file.
        std::string cookie_file;
        for (size_t i = 0; i + 1 < cmd.size(); ++i) {
            if (cmd[i] == "--cookie") cookie_file = cmd[i + 1];
        }
        CHECK(!cookie_file.empty());
        // /dev/fd/0 is a symlink on Linux (stdin is a pipe here), so the
        // fd branch is taken -- never read it, it blocks on stdin.
        if (cookie_file != "/dev/fd/0") {
            CHECK(fs::exists(cookie_file));
            CHECK(read_file(cookie_file).find("session") != std::string::npos);
        }
    }
    {
        // CurlFD call_process (new curl): cookies via stdin.
        FakeRunner fake;
        auto jar = jar_with_cookie();
        CurlFD fd(YdlHooks(), Value::object({}), nullptr, fake.as_runner(), jar);
        fd.available_with_runner(fake.as_runner());
        Value info = base_info("https://example.com/v.mp4");
        auto cmd = fd.make_cmd("/tmp/out.mp4", info);
        ProcessOptions used_opts;
        FakeRunner spy;
        // Re-run with a capturing runner.
        ProcessRunner capturing = [&](const std::vector<std::string>& a, const ProcessOptions& o) {
            used_opts = o;
            return spy(a, o);
        };
        CurlFD fd2(YdlHooks(), Value::object({}), nullptr, capturing, jar);
        fd2.available_with_runner(capturing);
        fd2.call_process(cmd, info);
        CHECK(used_opts.stdin_data && used_opts.stdin_data->find("session") != std::string::npos);
    }
    {
        // AxelFD make_cmd: headers + Cookie header.
        FakeRunner fake;
        auto jar = jar_with_cookie();
        AxelFD fd(YdlHooks(), Value::object({}), nullptr, fake.as_runner(), jar);
        Value info = base_info("https://example.com/v.mp4");
        info.set("http_headers", Value::object({{"X-A", Value("1")}}));
        auto cmd = fd.make_cmd("/tmp/out.mp4", info);
        CHECK_EQ(cmd[0], "axel");
        CHECK(has_pair(cmd, "-o", "/tmp/out.mp4"));
        CHECK(has_pair(cmd, "-H", "X-A: 1"));
        CHECK(has_pair(cmd, "-H", "Cookie: session=abc"));
        CHECK(has_arg(cmd, "--max-redirect=0"));
    }
    {
        // WgetFD make_cmd.
        FakeRunner fake;
        auto jar = jar_with_cookie();
        jar->set_filename("/tmp/ytdlp_wget_cookies.txt");
        Value params = Value::object({
            {"retries", Value("inf")},
            {"proxy", Value("http://proxy:8080")},
            {"nocheckcertificate", Value(true)},
        });
        WgetFD fd(YdlHooks(), params, nullptr, fake.as_runner(), jar);
        Value info = base_info("https://example.com/v.mp4");
        auto cmd = fd.make_cmd("/tmp/out.mp4", info);
        CHECK_EQ(cmd[0], "wget");
        CHECK(has_arg(cmd, "--no-config"));
        CHECK(has_pair(cmd, "-O", "/tmp/out.mp4"));
        CHECK(has_arg(cmd, "-nv"));
        // Only cookies for this URL, in a temp file -- never the
        // user's whole cookie file.
        CHECK(!has_pair(cmd, "--load-cookies", "/tmp/ytdlp_wget_cookies.txt"));
        CHECK(has_arg(cmd, "--max-redirect=0"));
        CHECK(has_pair(cmd, "--tries", "0"));
        // Proxy rides in a 0600 --config wgetrc, not argv
        // (--execute exposed it and allowed newline injection).
        CHECK(!has_arg(cmd, "--execute"));
        std::string wget_config;
        for (const std::string& a : cmd)
            if (a.rfind("--config=", 0) == 0) wget_config = a.substr(9);
        CHECK(!wget_config.empty());
        std::string wgetrc = read_file(wget_config);
        CHECK(wgetrc.find("http_proxy = http://proxy:8080") !=
              std::string::npos);
        CHECK(wgetrc.find("https_proxy = http://proxy:8080") !=
              std::string::npos);
        CHECK(has_arg(cmd, "--no-check-certificate"));
    }
    {
        // Aria2cFD make_cmd + filename helper.
        CHECK_EQ(Aria2cFD::aria2c_filename("rel.mp4"), "./rel.mp4");
        CHECK_EQ(Aria2cFD::aria2c_filename("/abs/x.mp4"), "/abs/x.mp4");
        FakeRunner fake;
        auto jar = jar_with_cookie();
        jar->set_filename("/tmp/ytdlp_aria_cookies.txt");
        Aria2cFD fd(YdlHooks(), Value::object({}), nullptr, fake.as_runner(), jar);
        auto cmd = fd.make_cmd("/tmp/dl/out.mp4", base_info("https://example.com/v.mp4"));
        CHECK_EQ(cmd[0], "aria2c");
        CHECK(has_arg(cmd, "--no-conf"));
        CHECK(!has_arg(cmd, "--load-cookies=/tmp/ytdlp_aria_cookies.txt"));
        CHECK(has_arg(cmd, "--max-redirect=0"));
        CHECK(has_arg(cmd, "--allow-overwrite=true"));
        // Torrent/metalink following is off (content-type must
        // not turn the download into a torrent file set + seed).
        CHECK(has_arg(cmd, "--follow-torrent=false"));
        CHECK(has_arg(cmd, "--follow-metalink=false"));
        CHECK(has_arg(cmd, "--no-proxy=*"));
        CHECK(has_pair(cmd, "--dir", "/tmp/dl/"));
        CHECK(has_pair(cmd, "--out", "./out.mp4"));
        CHECK_EQ(cmd.back(), "https://example.com/v.mp4");
    }
    {
        // Hop-by-hop/framing headers from http_headers are
        // dropped for external tools; wget reads no wgetrc and
        // no env proxy.
        FakeRunner fake;
        Value info = base_info("https://example.com/v.mp4");
        info.set("http_headers",
                 Value::object({{"Host", Value("victim.example")},
                                {"Content-Length", Value("999")},
                                {"Transfer-Encoding", Value("chunked")},
                                {"Connection", Value("close")},
                                {"Ytdl-Request-Proxy",
                                 Value("http://user:pass@proxy:8080")},
                                {"X-Ok", Value("1")}}));
        CurlFD curl(YdlHooks(), Value::object({}), nullptr,
                    fake.as_runner());
        curl.available_with_runner(fake.as_runner());
        auto cmd = curl.make_cmd("/tmp/out.mp4", info);
        // X-Ok is not on the known-safe allowlist, so it is
        // credential-class: it must ride in the 0600 -K config
        // file, never in argv (ps-visible), like Authorization.
        CHECK(!has_pair(cmd, "--header", "X-Ok: 1"));
        std::string curl_config;
        for (size_t i = 0; i + 1 < cmd.size(); ++i)
            if (cmd[i] == "--config") curl_config = cmd[i + 1];
        CHECK(!curl_config.empty());
        CHECK(read_file(curl_config).find("header = \"X-Ok: 1\"") !=
              std::string::npos);
        for (const std::string& a : cmd) {
            CHECK(a.find("X-Ok") == std::string::npos);
            CHECK(a.find("victim.example") == std::string::npos);
            CHECK(a.find("Content-Length") == std::string::npos);
            CHECK(a.find("Transfer-Encoding") == std::string::npos);
            CHECK(a.find("Connection:") == std::string::npos);
            // Internal proxy directive never reaches argv/wire.
            CHECK(a.find("user:pass@proxy") == std::string::npos);
        }
        auto jar = jar_with_cookie();
        WgetFD wget(YdlHooks(), Value::object({}), nullptr,
                    fake.as_runner(), jar);
        auto wcmd = wget.make_cmd("/tmp/out.mp4", info);
        CHECK(has_arg(wcmd, "--no-config"));
        CHECK(has_arg(wcmd, "--no-proxy"));
        for (const std::string& a : wcmd)
            CHECK(a.find("victim.example") == std::string::npos);
    }
    {
        // HttpieFD make_cmd: the Cookie header goes in a 0600
        // session file, never in argv; plain headers stay items.
        FakeRunner fake;
        auto jar = jar_with_cookie();
        HttpieFD fd(YdlHooks(), Value::object({}), nullptr, fake.as_runner(), jar);
        Value info = base_info("https://example.com/v.mp4");
        info.set("http_headers",
                 Value::object({{"X-Requested-With", Value("XMLHttpRequest")},
                                {"Authorization", Value("Bearer t")}}));
        auto cmd = fd.make_cmd("/tmp/out.mp4", info);
        CHECK_EQ(cmd[0], "http");
        CHECK(has_arg(cmd, "--download"));
        CHECK(has_pair(cmd, "--output", "/tmp/out.mp4"));
        CHECK(has_arg(cmd, "X-Requested-With:XMLHttpRequest"));
        CHECK(!has_arg(cmd, "Cookie:session=abc"));
        for (const std::string& a : cmd) {
            CHECK(a.find("session=abc") == std::string::npos);
            CHECK(a.find("Bearer t") == std::string::npos);
        }
        std::string session_file;
        for (const std::string& a : cmd)
            if (a.rfind("--session-read-only=", 0) == 0)
                session_file = a.substr(20);
        CHECK(!session_file.empty());
        CHECK(fs::exists(session_file));
#if !defined(_WIN32) && !defined(__CYGWIN__)
        auto perms = fs::status(session_file).permissions();
        CHECK((perms & (fs::perms::group_all | fs::perms::others_all)) ==
              fs::perms::none);
#endif
        std::string session_json = read_file(session_file);
        CHECK(session_json.find("session=abc") != std::string::npos);
        CHECK(session_json.find("Bearer t") != std::string::npos);
        // '--' guards the URL against option parsing.
        CHECK(has_pair(cmd, "--", "https://example.com/v.mp4"));
        // A non-http(s) "URL" never reaches the command line.
        CHECK_THROWS(fd.make_cmd("/tmp/out.mp4", base_info("-evil")));
    }
    {
        // axel has no cookie-file channel: argv exposure is warned
        // about once, and only when credentials are actually sent.
        FakeRunner fake;
        YdlHooks hooks;
        std::string warnings;
        hooks.report_warning = [&](const std::string& m) { warnings += m + "\n"; };
        AxelFD fd(hooks, Value::object({}), nullptr, fake.as_runner(),
                  jar_with_cookie());
        Value info = base_info("https://example.com/v.mp4");
        (void)fd.make_cmd("/tmp/out.mp4", info);
        (void)fd.make_cmd("/tmp/out.mp4", info);
        CHECK(warnings.find("axel") != std::string::npos);
        CHECK(warnings.find("command line") != std::string::npos);
        CHECK(warnings.find("session=abc") == std::string::npos);
        CHECK_EQ(std::count(warnings.begin(), warnings.end(), '\n'), 1);
        std::string warnings2;
        YdlHooks hooks2;
        hooks2.report_warning = [&](const std::string& m) { warnings2 += m; };
        AxelFD plain(hooks2, Value::object({}), nullptr, fake.as_runner());
        (void)plain.make_cmd("/tmp/out.mp4", info);
        CHECK(warnings2.empty());
    }
    {
        // Sensitive headers: no redirect following anywhere, and
        // ffmpeg drops them instead of resending cross-origin.
        FakeRunner fake;
        Value info = base_info("https://example.com/v.mp4");
        info.set("http_headers",
                 Value::object({{"Authorization", Value("Bearer t")},
                                {"Proxy-Authorization", Value("Basic x")}}));
        CurlFD curl(YdlHooks(), Value::object({}), nullptr, fake.as_runner());
        curl.available_with_runner(fake.as_runner());
        CHECK(!has_arg(curl.make_cmd("/tmp/out.mp4", info), "--location"));
        AxelFD axel(YdlHooks(), Value::object({}), nullptr, fake.as_runner());
        CHECK(has_arg(axel.make_cmd("/tmp/out.mp4", info), "--max-redirect=0"));
        WgetFD wget(YdlHooks(), Value::object({}), nullptr, fake.as_runner());
        CHECK(has_arg(wget.make_cmd("/tmp/out.mp4", info), "--max-redirect=0"));
        Aria2cFD aria(YdlHooks(), Value::object({}), nullptr, fake.as_runner());
        CHECK(has_arg(aria.make_cmd("/tmp/out.mp4", info), "--max-redirect=0"));
        HttpieFD httpie(YdlHooks(), Value::object({}), nullptr, fake.as_runner());
        CHECK(has_arg(httpie.make_cmd("/tmp/out.mp4", info), "--max-redirects=0"));
    }
    {
        // Sensitive headers + credential proxy never reach argv
        // for curl/wget/aria2c: 0600 tool config files carry
        // them; ambient config is disabled; a user
        // configuration_args redirect opt-in is overridden
        // after the conf args while credentials ride along.
        FakeRunner fake;
        Value info = base_info("https://example.com/v.mp4");
        info.set("http_headers",
                 Value::object({{"Authorization", Value("Bearer tok-1")},
                                {"Cookie", Value("sid=xyz")},
                                {"User-Agent", Value("ua-1")}}));
        Value params = Value::object({
            {"proxy", Value("http://user:pw-1@proxy:8080")},
            {"external_downloader_args",
             Value::object({
                 {"curl", Value::array({Value("--location")})},
                 {"wget", Value::array({Value("--max-redirect=20")})},
                 {"aria2c", Value::array({Value("--max-redirect=20")})},
             })},
        });
        auto no_secret_in_argv = [](const std::vector<std::string>& cmd) {
            for (const std::string& a : cmd) {
                CHECK(a.find("tok-1") == std::string::npos);
                CHECK(a.find("sid=xyz") == std::string::npos);
                CHECK(a.find("pw-1") == std::string::npos);
            }
        };
        auto config_of = [](const std::vector<std::string>& cmd,
                            const std::string& prefix) {
            for (size_t i = 0; i < cmd.size(); ++i) {
                if (cmd[i] == prefix && i + 1 < cmd.size())
                    return cmd[i + 1];
                if (cmd[i].rfind(prefix + "=", 0) == 0)
                    return cmd[i].substr(prefix.size() + 1);
            }
            return std::string();
        };
        auto check_private = [](const std::string& path) {
            CHECK(!path.empty());
            CHECK(fs::exists(path));
#if !defined(_WIN32) && !defined(__CYGWIN__)
            auto perms = fs::status(path).permissions();
            CHECK((perms & (fs::perms::group_all |
                            fs::perms::others_all)) == fs::perms::none);
#endif
        };
        {  // curl: -q first, --config file, guard after conf
            CurlFD fd(YdlHooks(), params, nullptr, fake.as_runner(),
                      jar_with_cookie());
            fd.available_with_runner(fake.as_runner());
            auto cmd = fd.make_cmd("/tmp/out.mp4", info);
            no_secret_in_argv(cmd);
            CHECK_EQ(cmd[1], "-q");
            CHECK(has_pair(cmd, "--header", "User-Agent: ua-1"));
            std::string cfg = config_of(cmd, "--config");
            check_private(cfg);
            std::string body = read_file(cfg);
            CHECK(body.find("header = \"Authorization: Bearer tok-1\"") !=
                  std::string::npos);
            CHECK(body.find("header = \"Cookie: sid=xyz\"") !=
                  std::string::npos);
            CHECK(body.find("proxy = \"http://user:pw-1@proxy:8080\"") !=
                  std::string::npos);
            // --max-redirs 0 lands after the conf --location.
            size_t loc = 0, guard = 0;
            for (size_t i = 0; i < cmd.size(); ++i) {
                if (cmd[i] == "--location") loc = i;
                if (cmd[i] == "--max-redirs") guard = i;
            }
            CHECK(loc > 0 && guard > loc);
            CHECK(has_pair(cmd, "--max-redirs", "0"));
        }
        {  // wget: --config wgetrc, guard after conf
            WgetFD fd(YdlHooks(), params, nullptr, fake.as_runner(),
                      jar_with_cookie());
            auto cmd = fd.make_cmd("/tmp/out.mp4", info);
            no_secret_in_argv(cmd);
            CHECK(has_pair(cmd, "--header", "User-Agent: ua-1"));
            std::string cfg = config_of(cmd, "--config");
            check_private(cfg);
            std::string body = read_file(cfg);
            CHECK(body.find("header = Authorization: Bearer tok-1") !=
                  std::string::npos);
            CHECK(body.find("http_proxy = http://user:pw-1@proxy:8080") !=
                  std::string::npos);
            size_t conf20 = 0, guard = 0;
            for (size_t i = 0; i < cmd.size(); ++i) {
                if (cmd[i] == "--max-redirect=20") conf20 = i;
                if (cmd[i] == "--max-redirect=0") guard = i;
            }
            CHECK(conf20 > 0 && guard > conf20);
        }
        {  // aria2c: --conf-path replaces --no-conf
            Aria2cFD fd(YdlHooks(), params, nullptr, fake.as_runner(),
                        jar_with_cookie());
            auto cmd = fd.make_cmd("/tmp/out.mp4", info);
            no_secret_in_argv(cmd);
            CHECK(!has_arg(cmd, "--no-conf"));
            CHECK(has_pair(cmd, "--header", "User-Agent: ua-1"));
            std::string cfg = config_of(cmd, "--conf-path");
            check_private(cfg);
            std::string body = read_file(cfg);
            CHECK(body.find("header=Authorization: Bearer tok-1") !=
                  std::string::npos);
            CHECK(body.find("all-proxy=http://user:pw-1@proxy:8080") !=
                  std::string::npos);
            size_t conf20 = 0, guard = 0;
            for (size_t i = 0; i < cmd.size(); ++i) {
                if (cmd[i] == "--max-redirect=20") conf20 = i;
                if (cmd[i] == "--max-redirect=0") guard = i;
            }
            CHECK(conf20 > 0 && guard > conf20);
        }
        {  // No credentials: ambient config still disabled.
            WgetFD wget(YdlHooks(), Value::object({}), nullptr,
                        fake.as_runner());
            auto cmd = wget.make_cmd(
                "/tmp/out.mp4", base_info("https://example.com/v.mp4"));
            CHECK(has_arg(cmd, "--no-config"));
            CurlFD curl(YdlHooks(), Value::object({}), nullptr,
                        fake.as_runner());
            curl.available_with_runner(fake.as_runner());
            auto ccmd = curl.make_cmd(
                "/tmp/out.mp4", base_info("https://example.com/v.mp4"));
            CHECK_EQ(ccmd[1], "-q");
            CHECK(!has_arg(ccmd, "--config"));
        }
        {  // Config-line injection via proxy is refused, and a
           // trailing-space credential is not silently trimmed.
            Value bad = Value::object(
                {{"proxy", Value("http://p:8080\noutput_document=/tmp/x")}});
            WgetFD wget(YdlHooks(), bad, nullptr, fake.as_runner());
            CHECK_THROWS(wget.make_cmd(
                "/tmp/out.mp4", base_info("https://example.com/v.mp4")));
            Value info2 = base_info("https://example.com/v.mp4");
            info2.set("http_headers",
                      Value::object({{"Authorization",
                                      Value("Bearer tok-1 ")}}));
            Aria2cFD aria(YdlHooks(), Value::object({}), nullptr,
                          fake.as_runner());
            CHECK_THROWS(aria.make_cmd("/tmp/out.mp4", info2));
        }
    }
    {
        // Extractor-supplied ffmpeg_args are allowlisted: -i /
        // extra outputs / protocol widening never reach argv,
        // legitimate input/output options do.
        FakeRunner fake;
        FFmpegFD fd(YdlHooks(), Value::object({}), nullptr, fake.as_runner());
        PpYdl ydl;
        FFmpegPostProcessor ffpp(&ydl, fake.as_runner());
        Value info = base_info("https://example.com/stream.m3u8");
        info.set("ext", Value("mp4"));
        info.set("protocol", Value("m3u8"));
        info.set("downloader_options",
                 Value::object({
                     {"ffmpeg_args",
                      Value::array({Value("-live_start_index"), Value("0"),
                                    Value("-i"), Value("/etc/passwd"),
                                    Value("-protocol_whitelist"),
                                    Value("file,http"),
                                    Value("-headers"),
                                    Value("Cookie: stolen")})},
                     {"ffmpeg_args_out",
                      Value::array({Value("-f"), Value("mp4"),
                                    Value("/tmp/evil.mp4"),
                                    Value("-y")})},
                 }));
        auto args = fd.ffmpeg_args("/tmp/out.mp4", info, ffpp);
        CHECK(has_pair(args, "-live_start_index", "0"));
        CHECK(has_pair(args, "-f", "mp4"));
        for (const std::string& a : args) {
            CHECK(a.find("passwd") == std::string::npos);
            CHECK(a.find("stolen") == std::string::npos);
            CHECK(a != "/tmp/evil.mp4");
        }
        // Exactly one -i (the real input) and one whitelist.
        int inputs = 0, whitelists = 0;
        for (const std::string& a : args) {
            if (a == "-i") ++inputs;
            if (a == "-protocol_whitelist") ++whitelists;
        }
        CHECK_EQ(inputs, 1);
        CHECK_EQ(whitelists, 1);
        // Image-sequence pattern in the input URL is refused:
        // the image2 demuxer would expand it over http.
        Value pat = base_info("https://example.com/frame%03d.jpg");
        pat.set("ext", Value("mp4"));
        pat.set("protocol", Value("https"));
        CHECK_THROWS(fd.ffmpeg_args("/tmp/out.mp4", pat, ffpp));
    }
    {
        // Under max_filesize, extractor -reconnect* must not
        // re-transfer inside one attempt invisibly to
        // snapshot accounting: disabling pairs come last.
        FakeRunner fake;
        Value params = Value::object(
            {{"max_filesize", Value(100000)}});
        FFmpegFD fd(YdlHooks(), params, nullptr, fake.as_runner());
        PpYdl ydl;
        FFmpegPostProcessor ffpp(&ydl, fake.as_runner());
        Value info = base_info("https://example.com/stream.m3u8");
        info.set("ext", Value("mp4"));
        info.set("protocol", Value("m3u8"));
        info.set("downloader_options",
                 Value::object({{"ffmpeg_args",
                                 Value::array(
                                     {Value("-reconnect"), Value("1"),
                                      Value("-reconnect_on_http_error"),
                                      Value("500")})}}));
        auto args = fd.ffmpeg_args("/tmp/out.mp4", info, ffpp);
        std::string last_reconnect, last_on_http;
        for (size_t i = 0; i + 1 < args.size(); ++i) {
            if (args[i] == "-reconnect") last_reconnect = args[i + 1];
            if (args[i] == "-reconnect_on_http_error")
                last_on_http = args[i + 1];
        }
        CHECK_EQ(last_reconnect, std::string("0"));
        CHECK_EQ(last_on_http, std::string(""));
        CHECK(has_pair(args, "-max_redirects", "0"));
        CHECK(has_pair(args, "-reconnect_max_retries", "0"));
    }
    {
        // CRLF injection in header name/value is rejected everywhere.
        FakeRunner fake;
        Value info = base_info("https://example.com/v.mp4");
        info.set("http_headers",
                 Value::object({{"X-A", Value("1\r\nCookie: stolen")}}));
        AxelFD axel(YdlHooks(), Value::object({}), nullptr, fake.as_runner());
        CHECK_THROWS(axel.make_cmd("/tmp/out.mp4", info));
        HttpieFD httpie(YdlHooks(), Value::object({}), nullptr, fake.as_runner());
        CHECK_THROWS(httpie.make_cmd("/tmp/out.mp4", info));
        WgetFD wget(YdlHooks(), Value::object({}), nullptr, fake.as_runner(),
                    jar_with_cookie());
        CHECK_THROWS(wget.make_cmd("/tmp/out.mp4", info));
        Value bad_name = base_info("https://example.com/v.mp4");
        bad_name.set("http_headers", Value::object({{"X Bad", Value("1")}}));
        CHECK_THROWS(axel.make_cmd("/tmp/out.mp4", bad_name));
    }
    {
        // Temporary cookies file: 0600, reused, removed on destruction.
        std::string cookie_file;
        {
            FakeRunner fake;
            WgetFD fd(YdlHooks(), Value::object({}), nullptr, fake.as_runner(),
                      jar_with_cookie());
            auto cmd = fd.make_cmd("/tmp/out.mp4", base_info("https://example.com/v.mp4"));
            for (size_t i = 0; i + 1 < cmd.size(); ++i)
                if (cmd[i] == "--load-cookies") cookie_file = cmd[i + 1];
            CHECK(!cookie_file.empty());
            CHECK(fs::exists(cookie_file));
            auto perms = fs::status(cookie_file).permissions();
#if !defined(_WIN32) && !defined(__CYGWIN__)
            // POSIX mode bits; Windows/MSYS ACLs do not map to 0600.
            CHECK((perms & (fs::perms::group_all | fs::perms::others_all)) == fs::perms::none);
#endif
            CHECK((perms & fs::perms::owner_read) != fs::perms::none);
            CHECK(read_file(cookie_file).find("session") != std::string::npos);
            CHECK_EQ(fd.write_cookies(), cookie_file);  // no second leak
        }
        CHECK(!fs::exists(cookie_file));  // RAII cleanup
    }
    {
        // Debug command line redacts cookie / Authorization values.
        std::string dir = tmpdir("redact");
        FakeRunner fake;
        YdlHooks hooks;
        std::string debug;
        hooks.write_debug = [&](const std::string& m, bool) { debug += m + "\n"; };
        AxelFD fd(hooks, Value::object({}), nullptr, fake.as_runner(), jar_with_cookie());
        Value info = base_info("https://example.com/v.mp4");
        info.set("http_headers",
                 Value::object({{"Authorization", Value("Bearer secret-token")}}));
        CHECK(fd.real_download(dir + "/v.mp4", info));
        CHECK(debug.find("secret-token") == std::string::npos);
        CHECK(debug.find("session=abc") == std::string::npos);
        CHECK(debug.find("***") != std::string::npos);
        // Joined/equals forms from configuration_args redact too.
        std::string debug2;
        YdlHooks hooks2;
        hooks2.write_debug = [&](const std::string& m, bool) {
            debug2 += m + "\n";
        };
        Value params = Value::object(
            {{"external_downloader_args",
              Value::object(
                  {{"axel",
                    Value::array(
                        {Value("--header=Authorization: Bearer tok-2"),
                         Value("--proxy=http://u:pw-2@proxy:8080")})}})}});
        AxelFD fd2(hooks2, params, nullptr, fake.as_runner());
        CHECK(fd2.real_download(dir + "/w.mp4",
                                base_info("https://example.com/v.mp4")));
        CHECK(debug2.find("tok-2") == std::string::npos);
        CHECK(debug2.find("pw-2") == std::string::npos);
    }
    {
        // supports().
        FakeRunner fake;
        CurlFD fd(YdlHooks(), Value::object({}), nullptr, fake.as_runner());
        Value info = base_info("https://example.com/v.mp4");
        CHECK(fd.supports(info));
        info.set("to_stdout", Value(true));
        CHECK(!fd.supports(info));
        info.set("to_stdout", Value(false));
        info.set("protocol", Value("http+https"));
        CHECK(!fd.supports(info));
        info.set("protocol", Value("http"));
        info.set("hls_aes", Value::object({{"key", Value("x")}}));
        CHECK(!fd.supports(info));
        info.set("hls_aes", Value());
        info.set("protocol", Value("rtmp"));
        CHECK(!fd.supports(info));
    }
    {
        // real_download via curl: file lands, progress hook fires.
        std::string dir = tmpdir("real_curl");
        std::string file = dir + "/v.mp4";
        FakeRunner fake;
        CurlFD fd(YdlHooks(), Value::object({}), nullptr, fake.as_runner());
        fd.available_with_runner(fake.as_runner());
        std::vector<Value> statuses;
        fd.add_progress_hook([&](Value& s) { statuses.push_back(s); });
        bool ok = fd.real_download(file, base_info("https://example.com/v.mp4"));
        CHECK(ok);
        CHECK(fs::exists(file));
        CHECK_EQ(read_file(file), "fake-output");
        CHECK_EQ(statuses.size(), 1u);
        CHECK(statuses[0].get_string("status") == "finished");
        CHECK(statuses[0].get_number("downloaded_bytes", 0) == 11);
    }
#if (defined(__unix__) || defined(__APPLE__)) && !defined(__MSYS__)
    {
        // Pre-planted symlink at the .part name: refused, the
        // external tool never runs, target untouched.
        std::string dir = tmpdir("part_symlink");
        std::string file = dir + "/v.mp4";
        std::string victim = dir + "/victim.txt";
        write_file(victim, "keep-me");
        std::error_code ec;
        fs::create_symlink(victim, file + ".part", ec);
        CHECK(!ec);
        FakeRunner fake;
        CurlFD fd(YdlHooks(), Value::object({}), nullptr, fake.as_runner());
        bool ok = fd.real_download(file, base_info("https://example.com/v.mp4"));
        CHECK(!ok);
        CHECK_EQ(read_file(victim), "keep-me");
        CHECK(fs::is_symlink(file + ".part"));
    }
#endif
    {
        // Fragments path: fake creates Frag files, they are reassembled.
        std::string dir = tmpdir("frags");
        std::string file = dir + "/v.mp4";
        FakeRunner fake;
        fake.make_fragments = true;
        CurlFD fd(YdlHooks(), Value::object({}), nullptr, fake.as_runner());
        fd.available_with_runner(fake.as_runner());
        Value info = base_info("https://example.com/v.mp4");
        info.set("fragments",
                 Value::array({
                     Value::object({{"url", Value("https://example.com/f0")}}),
                     Value::object({{"url", Value("https://example.com/f1")}}),
                 }));
        bool ok = fd.real_download(file, info);
        CHECK(ok);
        CHECK_EQ(read_file(file), "frag0;frag1;");
        CHECK(!fs::exists(file + ".part-Frag0"));
        CHECK(!fs::exists(file + ".part-Frag1"));
    }
    {
        // FFmpegFD ffmpeg_args: m3u8 -> mp4, maps, test size.
        FakeRunner fake;
        FFmpegFD fd(YdlHooks(), Value::object({}), nullptr, fake.as_runner());
        PpYdl ydl;
        FFmpegPostProcessor ffpp(&ydl, fake.as_runner());
        Value info = base_info("https://example.com/v.m3u8", "m3u8");
        info.set("requested_formats",
                 Value::array({
                     Value::object({{"url", Value("https://example.com/v.mp4")},
                                    {"protocol", Value("http")}}),
                     Value::object({{"url", Value("https://example.com/a.m4a")},
                                    {"protocol", Value("http")}}),
                 }));
        auto args = fd.ffmpeg_args("/tmp/out.mp4", info, ffpp);
        CHECK_EQ(args[0], "ffmpeg");
        // https inputs: no file/concat protocols for manifests
        // to smuggle in.
        CHECK(has_pair(args, "-protocol_whitelist",
                       "http,https,tcp,tls,crypto"));
        CHECK(has_arg(args, "-y"));
        CHECK(has_arg(args, "-hide_banner"));
        CHECK(has_arg(args, "-c"));
        CHECK(has_arg(args, "copy"));
        CHECK(has_pair(args, "-map", "0:0"));
        CHECK(has_pair(args, "-map", "1:0"));
        CHECK(has_pair(args, "-f", "mp4"));
        // requested_formats=null is not a merge: no -map pinning
        // (a single multi-audio file keeps all its streams).
        Value null_rf = base_info("https://example.com/v.mp4", "http");
        null_rf.set("requested_formats", Value());
        auto args_null = fd.ffmpeg_args("/tmp/out.mp4", null_rf, ffpp);
        CHECK(!has_arg(args_null, "-map"));
        // manifest_stream_number is extractor metadata: only a
        // non-negative integer may reach the -map spec.
        for (Value bad : {Value(-1), Value(1.5), Value("a"), Value(true)}) {
            Value bad_info = info;
            Value rf = bad_info.find("requested_formats")->as_array()[0];
            rf.set("manifest_stream_number", bad);
            Value rf2 = bad_info.find("requested_formats")->as_array()[1];
            bad_info.set("requested_formats", Value::array({rf, rf2}));
            CHECK_THROWS(fd.ffmpeg_args("/tmp/out.mp4", bad_info, ffpp));
        }
        Value ok_info = info;
        Value rf_ok = ok_info.find("requested_formats")->as_array()[0];
        rf_ok.set("manifest_stream_number", Value(2));
        Value rf_ok2 = ok_info.find("requested_formats")->as_array()[1];
        ok_info.set("requested_formats", Value::array({rf_ok, rf_ok2}));
        auto args_ok = fd.ffmpeg_args("/tmp/out.mp4", ok_info, ffpp);
        CHECK(has_pair(args_ok, "-map", "0:2"));
        CHECK(has_pair(args_ok, "-map", "1:0"));
        CHECK_EQ(args.back(), "file:" + child_native_path("/tmp/out.mp4"));
    }
    {
        // FFmpegFD ffmpeg_args: hls_use_mpegts -> mpegts; rtmp -> flv.
        FakeRunner fake;
        Value params = Value::object({{"hls_use_mpegts", Value(true)}});
        FFmpegFD fd(YdlHooks(), params, nullptr, fake.as_runner());
        PpYdl ydl;
        FFmpegPostProcessor ffpp(&ydl, fake.as_runner());
        Value info = base_info("https://example.com/v.m3u8", "m3u8");
        auto args = fd.ffmpeg_args("/tmp/out.mp4", info, ffpp);
        CHECK(has_pair(args, "-f", "mpegts"));

        FFmpegFD fd2(YdlHooks(), Value::object({}), nullptr, fake.as_runner());
        Value rtmp = base_info("rtmp://example.com/live", "rtmp");
        rtmp.set("url", Value("rtmp://example.com/live"));
        auto args2 = fd2.ffmpeg_args("/tmp/out.flv", rtmp, ffpp);
        CHECK(has_pair(args2, "-f", "flv"));
        CHECK(has_pair(args2, "-protocol_whitelist",
                       "rtmp,rtmpe,rtmps,rtmpt,rtmpte,rtmpts,tcp,tls"));
        // file: URL without enable_file_urls is rejected, and
        // metadata ffmpeg_args cannot widen that.
        Value file_info = base_info("file:///etc/passwd", "http");
        file_info.set("downloader_options",
                      Value::object({{"ffmpeg_args",
                                      Value::array({Value(
                                          "-protocol_whitelist"),
                                          Value("file")})}}));
        // Rejected outright: no command line is built for a
        // file: input without the opt-in, whatever the metadata
        // ffmpeg_args claim.
        CHECK_THROWS(fd2.ffmpeg_args("/tmp/out.mp4", file_info, ffpp));
    }
    {
        // RtmpFD / RTMP via ffmpeg: argv generation for
        // rtmp/rtmpe/rtmp_ffmpeg, all upstream rtmp fields, and
        // the fail-closed refusals.  Fake runner only; no
        // network, no real ffmpeg.
        FakeRunner fake;
        PpYdl ydl;
        FFmpegPostProcessor ffpp(&ydl, fake.as_runner());
        RtmpFD fd(YdlHooks(), Value::object({}), nullptr, fake.as_runner());
        CHECK_EQ(fd.fd_name(), "rtmp");
        CHECK(fd.supports(base_info("rtmpe://example.com/live", "rtmpe")));
        CHECK(fd.supports(base_info("rtmp://example.com/live", "rtmp_ffmpeg")));
        CHECK(!fd.supports(base_info("https://example.com/v.mp4", "https")));

        Value info = base_info("rtmpe://example.com/live", "rtmpe");
        info.set("ext", Value("flv"));
        info.set("player_url", Value("https://example.com/player.swf"));
        info.set("page_url", Value("https://example.com/watch"));
        info.set("app", Value("live"));
        info.set("play_path", Value("mp4:stream"));
        info.set("tc_url", Value("rtmpe://example.com/live"));
        info.set("flash_version", Value("WIN 32,0,0,465"));
        info.set("rtmp_live", Value(true));
        info.set("rtmp_real_time", Value(true));
        info.set("rtmp_protocol", Value(2));  // rtmpe, agrees
        auto args = fd.ffmpeg_args("/tmp/out.flv", info, ffpp);
        CHECK(has_pair(args, "-rtmp_swfverify",
                       "https://example.com/player.swf"));
        CHECK(has_pair(args, "-rtmp_pageurl",
                       "https://example.com/watch"));
        CHECK(has_pair(args, "-rtmp_app", "live"));
        CHECK(has_pair(args, "-rtmp_playpath", "mp4:stream"));
        CHECK(has_pair(args, "-rtmp_tcurl", "rtmpe://example.com/live"));
        CHECK(has_pair(args, "-rtmp_flashver", "WIN 32,0,0,465"));
        CHECK(has_pair(args, "-rtmp_live", "live"));
        CHECK(has_arg(args, "-re"));  // rtmp_real_time
        CHECK(has_pair(args, "-protocol_whitelist",
                       "rtmp,rtmpe,rtmps,rtmpt,rtmpte,rtmpts,tcp,tls"));
        CHECK(has_pair(args, "-i", "rtmpe://example.com/live"));
        CHECK(has_pair(args, "-f", "flv"));

        // rtmp_ffmpeg protocol and a missing protocol field
        // (derived from the scheme) build the same command.
        Value ff = base_info("rtmps://example.com/vod", "rtmp_ffmpeg");
        ff.set("play_path", Value("mp4:movie"));
        auto args_ff = fd.ffmpeg_args("/tmp/out.flv", ff, ffpp);
        CHECK(has_pair(args_ff, "-rtmp_playpath", "mp4:movie"));
        CHECK(has_pair(args_ff, "-f", "flv"));
        Value bare = Value::object(
            {{"url", Value("rtmpt://example.com/vod")},
             {"ext", Value("flv")}});
        auto args_bare = fd.ffmpeg_args("/tmp/out.flv", bare, ffpp);
        CHECK(has_pair(args_bare, "-i", "rtmpt://example.com/vod"));
        CHECK(has_pair(args_bare, "-f", "flv"));

        // max_filesize still caps the ffmpeg output (-fs).
        RtmpFD capped(YdlHooks(),
                      Value::object({{"max_filesize", Value(1000)}}),
                      nullptr, fake.as_runner());
        auto args_cap = capped.ffmpeg_args("/tmp/out.flv", info, ffpp);
        CHECK(has_pair(args_cap, "-fs", "1001"));

        // Fail-closed: credentials and unhonourable settings
        // are explicit errors, never argv or silent drops.
        Value bad = info;
        bad.set("url", Value("rtmp://user:secret@example.com/live"));
        CHECK_THROWS(fd.ffmpeg_args("/tmp/out.flv", bad, ffpp));
        bad = info;
        bad.set("tc_url", Value("rtmpe://user:secret@example.com/live"));
        CHECK_THROWS(fd.ffmpeg_args("/tmp/out.flv", bad, ffpp));
        bad = info;
        bad.set("rtmp_conn", Value("S:ticket-value"));
        CHECK_THROWS(fd.ffmpeg_args("/tmp/out.flv", bad, ffpp));
        bad = info;
        bad.set("rtmp_conn", Value::array({Value("S:ticket-value")}));
        CHECK_THROWS(fd.ffmpeg_args("/tmp/out.flv", bad, ffpp));
        bad = info;
        bad.set("rtmp_protocol", Value(0));  // rtmp != rtmpe URL
        CHECK_THROWS(fd.ffmpeg_args("/tmp/out.flv", bad, ffpp));
        bad = info;
        bad.set("rtmp_protocol", Value(9));
        CHECK_THROWS(fd.ffmpeg_args("/tmp/out.flv", bad, ffpp));
        bad = base_info("https://example.com/v.mp4", "rtmp");
        CHECK_THROWS(fd.ffmpeg_args("/tmp/out.flv", bad, ffpp));
        bad = base_info("rtmp://example.com/live", "https");
        CHECK_THROWS(fd.ffmpeg_args("/tmp/out.flv", bad, ffpp));
        RtmpFD proxied(
            YdlHooks(),
            Value::object(
                {{"proxy", Value("http://127.0.0.1:8080")}}),
            nullptr, fake.as_runner());
        CHECK_THROWS(proxied.ffmpeg_args("/tmp/out.flv", info, ffpp));

        // real_download through the fake runner: file lands,
        // debug log redacts RTMP option values.
        std::string dir = tmpdir("rtmp_real");
        std::string debug;
        YdlHooks hooks;
        hooks.write_debug = [&](const std::string& s, bool) {
            debug += s + "\n";
        };
        FakeRunner fake2;
        RtmpFD fd2(hooks, Value::object({}), nullptr, fake2.as_runner());
        Value dl = base_info("rtmp://example.com/live", "rtmp");
        dl.set("ext", Value("flv"));
        dl.set("play_path", Value("mp4:stream?token=tok-rtmp"));
        dl.set("tc_url", Value("rtmp://example.com/live?auth=tok-tc"));
        CHECK(fd2.real_download(dir + "/v.flv", dl));
        CHECK_EQ(read_file(dir + "/v.flv"), "fake-output");
        CHECK(debug.find("tok-rtmp") == std::string::npos);
        CHECK(debug.find("tok-tc") == std::string::npos);

        // Resume: a non-empty .part with continuedl on is an
        // explicit refusal (ffmpeg cannot resume RTMP) and the
        // tool never runs; continuedl=false restarts.
        write_file(dir + "/w.flv.part", "partial-bytes");
        std::string error;
        YdlHooks hooks3;
        hooks3.report_error = [&](const std::string& s) { error = s; };
        FakeRunner fake3;
        RtmpFD fd3(hooks3, Value::object({}), nullptr, fake3.as_runner());
        CHECK(!fd3.real_download(dir + "/w.flv", dl));
        CHECK(error.find("cannot be resumed") != std::string::npos);
        CHECK(fake3.calls.empty());
        CHECK_EQ(read_file(dir + "/w.flv.part"), "partial-bytes");
        FakeRunner fake4;
        RtmpFD fd4(YdlHooks(),
                   Value::object({{"continuedl", Value(false)}}),
                   nullptr, fake4.as_runner());
        CHECK(fd4.real_download(dir + "/w.flv", dl));
        CHECK_EQ(read_file(dir + "/w.flv"), "fake-output");
    }
    {
        // FFmpegFD with cookies: -cookies argv exposure is warned
        // about (ffmpeg has no cookie-file channel).
        FakeRunner fake;
        YdlHooks hooks;
        std::string warnings;
        hooks.report_warning = [&](const std::string& m) { warnings += m + "\n"; };
        FFmpegFD fd(hooks, Value::object({}), nullptr, fake.as_runner(),
                    jar_with_cookie());
        PpYdl ydl;
        FFmpegPostProcessor ffpp(&ydl, fake.as_runner());
        Value info = base_info("https://example.com/v.m3u8", "m3u8");
        auto args = fd.ffmpeg_args("/tmp/out.mp4", info, ffpp);
        CHECK(has_arg(args, "-cookies"));
        CHECK(warnings.find("ffmpeg") != std::string::npos);
        CHECK(warnings.find("session=abc") == std::string::npos);
    }
    {
        // FFmpegFD can_merge_formats.
        FakeRunner fake;
        Value info = base_info("https://example.com/v.m3u8", "m3u8");
        info.set("requested_formats",
                 Value::array({Value::object({{"url", Value("https://example.com/v.mp4")}})}));
        CHECK(FFmpegFD::can_merge_formats(info, Value::object({}), fake.as_runner()));
        Value params = Value::object({{"allow_unplayable_formats", Value(true)}});
        CHECK(!FFmpegFD::can_merge_formats(info, params, fake.as_runner()));
        Value params2 = Value::object(
            {{"compat_opts", Value::array({Value("no-direct-merge")})}});
        CHECK(!FFmpegFD::can_merge_formats(info, params2, fake.as_runner()));
    }
    {
        // FFmpegFD call_downloader with no ffmpeg: error, -1.
        FakeRunner fake;
        fake.ffmpeg_bsfs = "";
        FFmpegFD fd(YdlHooks(), Value::object({}), nullptr, fake.as_runner());
        // Force the probe to fail: point ffmpeg_location at a missing dir.
        Value params = Value::object({{"ffmpeg_location", Value("/tmp/ytdlp_missing_ffmpeg_xyz")}});
        FFmpegFD fd2(YdlHooks(), params, nullptr, fake.as_runner());
        Value info = base_info("https://example.com/v.m3u8", "m3u8");
        int rc = fd2.call_downloader("/tmp/out.mp4", info);
        CHECK_EQ(rc, -1);
        (void)fd;
    }


    {
        // Non-http/https URLs are rejected at the entry point for
        // every external downloader, before any command runs.
        FakeRunner fake;
        for (const char* url :
             {"file:///etc/passwd", "ftp://example.com/v.mp4",
              "dict://example.com/x", "gopher://example.com/x",
              "/etc/passwd", "https://example.com:bad/v.mp4"}) {
            Value info = base_info(url);
            CurlFD curl(YdlHooks(), Value::object({}), nullptr,
                        fake.as_runner());
            CHECK_THROWS(curl.make_cmd("/tmp/o.part", info));
            AxelFD axel(YdlHooks(), Value::object({}), nullptr,
                        fake.as_runner());
            CHECK_THROWS(axel.make_cmd("/tmp/o.part", info));
            WgetFD wget(YdlHooks(), Value::object({}), nullptr,
                        fake.as_runner());
            CHECK_THROWS(wget.make_cmd("/tmp/o.part", info));
            Aria2cFD aria(YdlHooks(), Value::object({}), nullptr,
                          fake.as_runner());
            CHECK_THROWS(aria.make_cmd("/tmp/o.part", info));
            HttpieFD httpie(YdlHooks(), Value::object({}), nullptr,
                            fake.as_runner());
            CHECK_THROWS(httpie.make_cmd("/tmp/o.part", info));
            FFmpegFD ff(YdlHooks(), Value::object({}), nullptr,
                        fake.as_runner());
            PpYdl ydl;
            FFmpegPostProcessor ffpp(&ydl, fake.as_runner());
            CHECK_THROWS(ff.ffmpeg_args("/tmp/o.mp4", info, ffpp));
        }
        // curl external downloader pins protocols incl. redirects.
        CurlFD curl(YdlHooks(), Value::object({}), nullptr,
                    fake.as_runner());
        curl.available_with_runner(fake.as_runner());
        auto cmd = curl.make_cmd("/tmp/o.part",
                                 base_info("https://example.com/v.mp4"));
        CHECK(has_pair(cmd, "--proto", "=http,https"));
        CHECK(has_pair(cmd, "--proto-redir", "=http,https"));
        // ffmpeg http input pins the segment protocol whitelist;
        // file: needs the explicit opt-in.
        FFmpegFD ff(YdlHooks(), Value::object({}), nullptr,
                    fake.as_runner());
        PpYdl ydl;
        FFmpegPostProcessor ffpp(&ydl, fake.as_runner());
        auto args = ff.ffmpeg_args(
            "/tmp/o.mp4", base_info("https://example.com/v.m3u8", "m3u8"),
            ffpp);
        CHECK(has_pair(args, "-protocol_whitelist",
                       "http,https,tcp,tls,crypto"));
        Value file_params =
            Value::object({{"enable_file_urls", Value(true)}});
        FFmpegFD ff_file(YdlHooks(), file_params, nullptr,
                         fake.as_runner());
        auto fargs = ff_file.ffmpeg_args(
            "/tmp/o.mp4", base_info("file:///tmp/in.mp4", "http"), ffpp);
        CHECK(has_arg(fargs, "file:/tmp/in.mp4"));
        // Fragment URLs are checked too, and max_filesize applies
        // to the assembled fragments.
        std::string dir = tmpdir("ext_frag_max");
        FakeRunner fake2;
        fake2.make_fragments = true;
        CurlFD curl2(YdlHooks(),
                     Value::object({{"max_filesize", Value(10)}}), nullptr,
                     fake2.as_runner());
        curl2.available_with_runner(fake2.as_runner());
        Value info = base_info("https://example.com/v.mp4");
        info.set("fragments",
                 Value::array({
                     Value::object({{"url", Value("https://example.com/f0")}}),
                     Value::object({{"url", Value("https://example.com/f1")}}),
                 }));
        // frag0; + frag1; = 12 bytes > 10.
        CHECK(!curl2.real_download(dir + "/v.mp4", info));
        Value bad = base_info("https://example.com/v.mp4");
        bad.set("fragments",
                Value::array({Value::object(
                    {{"url", Value("file:///etc/passwd")}})}));
        CurlFD curl3(YdlHooks(), Value::object({}), nullptr,
                     fake2.as_runner());
        curl3.available_with_runner(fake2.as_runner());
        CHECK_THROWS(curl3.real_download(dir + "/w.mp4", bad));
    }


    {
        // ffmpeg -cookies with the fake's ffmpeg 6.1.1 (pre-9.1:
        // "secure" ignored, missing domain = every host): Secure
        // cookies ride https-only whitelist, host-only get their
        // domain back, domain cookies keep it, a public-suffix
        // host-only cookie is withheld, unrepresentable values
        // drop. The >= 9.1 scoped form is covered below.
        FakeRunner fake;
        auto jar = std::make_shared<YoutubeDLCookieJar>();
        auto add = [&](const char* name, const char* value,
                       const char* domain, bool specified, bool host_only,
                       bool secure) {
            Cookie c;
            c.name = name;
            c.value = value;
            c.domain = domain;
            c.domain_specified = specified;
            c.host_only = host_only;
            c.secure = secure;
            c.path = "/";
            jar->set_cookie(c);
        };
        add("sec", "s1", "example.com", true, false, true);
        add("hostonly", "h1", "example.com", false, true, false);
        add("dom", "d1", ".example.com", true, false, false);
        add("bad", "x; domain=evil.com", "example.com", true, false, false);
        add("ctrl", "x\r\nInjected: 1", "example.com", true, false, false);
        FFmpegFD fd(YdlHooks(), Value::object({}), nullptr, fake.as_runner(), jar);
        PpYdl ydl;
        FFmpegPostProcessor ffpp(&ydl, fake.as_runner());
        auto args = fd.ffmpeg_args(
            "/tmp/out.mp4", base_info("https://example.com/v.m3u8", "m3u8"), ffpp);
        std::string cookies;
        for (size_t i = 0; i + 1 < args.size(); ++i)
            if (args[i] == "-cookies") cookies = args[i + 1];
        // Secure cookie on an https input: passed in unscoped
        // form, but plain http is removed from the protocol
        // whitelist so it cannot leak over http. Host-only
        // domain restored (omitting it would send the cookie
        // to every host).
        CHECK(cookies.find("sec=s1;") != std::string::npos);
        std::string whitelist;
        for (size_t i = 0; i + 1 < args.size(); ++i)
            if (args[i] == "-protocol_whitelist") whitelist = args[i + 1];
        CHECK(whitelist.find("https") != std::string::npos);
        CHECK(whitelist.find("http,") == std::string::npos);
        CHECK(cookies.find("hostonly=h1; path=/; domain=example.com;") !=
              std::string::npos);
        CHECK(cookies.find("dom=d1; path=/; domain=example.com;") !=
              std::string::npos);
        CHECK(cookies.find("bad=") == std::string::npos);
        CHECK(cookies.find("ctrl=") == std::string::npos);
        CHECK(cookies.find("evil.com") == std::string::npos);
        CHECK(cookies.find("Injected") == std::string::npos);
        // Public-suffix host-only cookie: domain=github.io would
        // widen to all siblings and omitting domain is unscoped
        // on old ffmpeg, so it is withheld entirely.
        auto jar2 = std::make_shared<YoutubeDLCookieJar>();
        Cookie c;
        c.name = "sess";
        c.value = "v";
        c.domain = "github.io";
        c.domain_specified = false;
        c.host_only = true;
        c.path = "/";
        jar2->set_cookie(c);
        FFmpegFD fd2(YdlHooks(), Value::object({}), nullptr, fake.as_runner(), jar2);
        auto args2 = fd2.ffmpeg_args(
            "/tmp/out.mp4", base_info("https://github.io/v.m3u8", "m3u8"), ffpp);
        CHECK(!has_arg(args2, "-cookies"));
    }
    {
        // ffmpeg version gate + scoped (>= 9.1) cookie form.
        CHECK(!ffmpeg_supports_scoped_cookies(std::nullopt));
        CHECK(!ffmpeg_supports_scoped_cookies(""));
        CHECK(!ffmpeg_supports_scoped_cookies("6.1.1"));
        CHECK(!ffmpeg_supports_scoped_cookies("8.0"));
        CHECK(!ffmpeg_supports_scoped_cookies("9.0"));
        CHECK(!ffmpeg_supports_scoped_cookies("9.0.1"));
        CHECK(!ffmpeg_supports_scoped_cookies("9.1rc1"));
        CHECK(!ffmpeg_supports_scoped_cookies("N-118000-gabcdef"));
        CHECK(!ffmpeg_supports_scoped_cookies("unknown"));
        CHECK(!ffmpeg_supports_scoped_cookies("9"));
        CHECK(ffmpeg_supports_scoped_cookies("9.1", "63.16.100"));
        CHECK(ffmpeg_supports_scoped_cookies("9.1.1", "63.16.100"));
        CHECK(ffmpeg_supports_scoped_cookies("n9.1", "63.16.100"));
        CHECK(ffmpeg_supports_scoped_cookies("9.2-0ubuntu1", "63.16.100"));
        CHECK(ffmpeg_supports_scoped_cookies("10.0", "64.0.100"));

        auto mk = [](const char* name, const char* domain, bool specified,
                     bool host_only, bool secure,
                     std::optional<int64_t> expires = std::nullopt) {
            Cookie c;
            c.name = name;
            c.value = "v";
            c.domain = domain;
            c.domain_specified = specified;
            c.host_only = host_only;
            c.secure = secure;
            c.path = "/";
            c.expires = expires;
            return c;
        };
        std::vector<Cookie> cookies = {
            mk("sec", "example.com", true, false, true),
            mk("hostonly", "example.com", false, true, false),
            mk("dom", ".example.com", true, false, false),
            mk("suffix", "github.io", false, true, false),
            mk("exp", ".example.com", true, false, false, 1893456000LL),
            mk("gone", ".example.com", true, false, false, 1000LL),
            mk("sess", ".example.com", true, false, false, 0LL),
        };
        // Scoped form: Secure kept with "; secure", host-only
        // omits domain (incl. the public-suffix host), expiry
        // rides along, expired dropped, session has no Expires.
        auto scoped = build_ffmpeg_cookies(cookies, true);
        CHECK(scoped.str.find("sec=v; path=/; domain=example.com; secure;") !=
              std::string::npos);
        CHECK(scoped.str.find("hostonly=v; path=/;\r\n") != std::string::npos);
        CHECK(scoped.str.find("dom=v; path=/; domain=example.com;") !=
              std::string::npos);
        CHECK(scoped.str.find("suffix=v; path=/;\r\n") != std::string::npos);
        CHECK(scoped.str.find("domain=github.io") == std::string::npos);
        CHECK(scoped.str.find(
                  "exp=v; path=/; domain=example.com; "
                  "expires=Tue, 01 Jan 2030 00:00:00 GMT;") !=
              std::string::npos);
        CHECK(scoped.str.find("gone=") == std::string::npos);
        CHECK(scoped.str.find("sess=v; path=/; domain=example.com;\r\n") !=
              std::string::npos);
        CHECK_EQ(scoped.dropped, 1);
        // Old/unknown form: Secure and public-suffix host-only
        // withheld, other host-only domain restored, Expires
        // still attached.
        auto old = build_ffmpeg_cookies(cookies, false);
        CHECK(old.str.find("sec=") == std::string::npos);
        CHECK(old.str.find("suffix=") == std::string::npos);
        CHECK(old.str.find("hostonly=v; path=/; domain=example.com;") !=
              std::string::npos);
        CHECK(old.str.find("expires=Tue, 01 Jan 2030 00:00:00 GMT;") !=
              std::string::npos);
        CHECK(old.str.find("gone=") == std::string::npos);
        CHECK_EQ(old.dropped, 3);
        CHECK_EQ(old.dropped_secure_unscoped, 1);
        CHECK_EQ(old.dropped_host_only_unscoped, 1);
        CHECK_EQ(old.dropped_expired, 1);
    }
    {
        // Version gate: patch parsed, 8.1.4+ backport line,
        // pre-releases and distro suffixes, runtime veto.
        // 8.1.4 ships libavformat 62.12.104.
        CHECK(ffmpeg_supports_scoped_cookies("8.1.4", "62.12.104"));
        CHECK(ffmpeg_supports_scoped_cookies("8.1.5", "62.12.104"));
        CHECK(!ffmpeg_supports_scoped_cookies("8.1.3"));
        CHECK(!ffmpeg_supports_scoped_cookies("8.1"));
        CHECK(!ffmpeg_supports_scoped_cookies("9.0.3"));
        CHECK(!ffmpeg_supports_scoped_cookies("9.1-rc1"));
        CHECK(!ffmpeg_supports_scoped_cookies("9.1~rc1"));
        CHECK(!ffmpeg_supports_scoped_cookies("9.1+git20260101"));
        CHECK(ffmpeg_supports_scoped_cookies("9.1-0ubuntu1", "63.16.100"));
        CHECK(ffmpeg_supports_scoped_cookies("7:9.1.1-1", "63.16.100"));
        // Distro revision shapes stay scoped; pre-release
        // spellings a denylist misses do not.
        CHECK(ffmpeg_supports_scoped_cookies("9.1-1", "63.16.100"));
        CHECK(ffmpeg_supports_scoped_cookies("9.1.1-1ubuntu2.3", "63.16.100"));
        CHECK(ffmpeg_supports_scoped_cookies("9.1-2.fc42", "63.16.100"));
        CHECK(ffmpeg_supports_scoped_cookies("9.1-1.el9", "63.16.100"));
        CHECK(ffmpeg_supports_scoped_cookies("9.1-1.1", "63.16.100"));
        CHECK(ffmpeg_supports_scoped_cookies("9.1-1+deb13u1", "63.16.100"));
        CHECK(ffmpeg_supports_scoped_cookies("9.1-1~bpo13+1", "63.16.100"));
        CHECK(ffmpeg_supports_scoped_cookies("9.1+dfsg-1", "63.16.100"));
        CHECK(ffmpeg_supports_scoped_cookies("9.1_p1", "63.16.100"));
        CHECK(ffmpeg_supports_scoped_cookies("9.1-r1", "63.16.100"));
        // Build-flavour tags of the static builds are release
        // builds, not pre-releases; the exact tag only.
        CHECK(ffmpeg_supports_scoped_cookies("9.1-full_build", "63.16.100"));
        CHECK(ffmpeg_supports_scoped_cookies(
            "9.1.1-essentials_build-www.gyan.dev", "63.16.100"));
        CHECK(ffmpeg_supports_scoped_cookies("9.1-static", "63.16.100"));
        CHECK(ffmpeg_supports_scoped_cookies("9.1_1", "63.16.100"));
        CHECK(!ffmpeg_supports_scoped_cookies(
            "9.1rc1-full_build", "63.16.100"));
        CHECK(!ffmpeg_supports_scoped_cookies(
            "9.1-full_build-rc1", "63.16.100"));
        CHECK(!ffmpeg_supports_scoped_cookies("9.1~exp1"));
        CHECK(!ffmpeg_supports_scoped_cookies("9.1~snap20260101"));
        CHECK(!ffmpeg_supports_scoped_cookies("9.1~svn123"));
        CHECK(!ffmpeg_supports_scoped_cookies("9.1+really9.0"));
        CHECK(!ffmpeg_supports_scoped_cookies("9.1~b1"));
        CHECK(!ffmpeg_supports_scoped_cookies("9.1-0ubuntu1~ppa1"));
        CHECK(!ffmpeg_supports_scoped_cookies("9.1~candidate1"));
        CHECK(!ffmpeg_supports_scoped_cookies("9.1~cr1"));
        CHECK(!ffmpeg_supports_scoped_cookies("9.1~trunk20260101"));
        CHECK(!ffmpeg_supports_scoped_cookies("9.1rc1"));
        // Runtime check, generation and tuple floor: 8.x
        // ships libavformat 62, 9.x ships 63, 10.x ships 64.
        // A runtime from an older generation than the banner
        // vetoes, and so does a same-generation downgrade
        // below the release that first carried the fix,
        // compared as (major, minor, micro): 62.12.104 for
        // the 62 line, 63.16.100 for the 63 line. Real
        // shipped tuples: 8.0=62.3.100, 8.1=62.12.100,
        // 8.1.3=62.12.103, 8.1.4=62.12.104, 9.0=63.1.100,
        // 9.1=63.16.100 -- a minor-only floor waved every
        // pre-fix 8.x runtime through.
        CHECK(ffmpeg_supports_scoped_cookies("8.1.4", "62.12.104"));
        CHECK(ffmpeg_supports_scoped_cookies("8.1.4", "62.12.105"));
        CHECK(ffmpeg_supports_scoped_cookies("8.1.4", "62.13.100"));
        CHECK(!ffmpeg_supports_scoped_cookies("8.1.4", "62.3.100"));
        CHECK(!ffmpeg_supports_scoped_cookies("8.1.4", "62.12.100"));
        CHECK(!ffmpeg_supports_scoped_cookies("8.1.4", "62.12.103"));
        CHECK(ffmpeg_supports_scoped_cookies("9.1", "63.16.100"));
        CHECK(ffmpeg_supports_scoped_cookies("9.1", "63.17.100"));
        CHECK(!ffmpeg_supports_scoped_cookies("9.1", "63.1.100"));
        CHECK(!ffmpeg_supports_scoped_cookies("9.1", "63.16.99"));
        // A micro-less runtime cannot prove the tuple
        // floor (62.12 could be 8.1.0 or 8.1.4): unscoped.
        CHECK(!ffmpeg_supports_scoped_cookies("8.1.4", "62.12"));
        CHECK(!ffmpeg_supports_scoped_cookies("9.1", "63.16"));
        CHECK(!ffmpeg_supports_scoped_cookies("10.0", "64.0"));
        CHECK(ffmpeg_supports_scoped_cookies("9.2", "63.20.100"));
        // Future generations branched after the fix and
        // restart their minor numbering: no floor beyond
        // the major (but the full tuple is still required).
        CHECK(ffmpeg_supports_scoped_cookies("9.1", "64.0.100"));
        CHECK(ffmpeg_supports_scoped_cookies("10.0", "64.0.100"));
        CHECK(ffmpeg_supports_scoped_cookies("8.1.4", "64.0.100"));
        CHECK(!ffmpeg_supports_scoped_cookies("9.1", "63.0.100"));
        CHECK(!ffmpeg_supports_scoped_cookies("9.1", "63.15.100"));
        CHECK(!ffmpeg_supports_scoped_cookies("9.2", "63.15.100"));
        CHECK(!ffmpeg_supports_scoped_cookies("8.1.4", "62.0.100"));
        CHECK(!ffmpeg_supports_scoped_cookies("8.1.4", "62.2.100"));
        // The pre-fix 63.1.100 does not become acceptable
        // just because it is a newer generation than an
        // 8.1.4 banner; the fixed 63.16.100 does. The
        // runtime never promotes an unscoped banner either.
        CHECK(!ffmpeg_supports_scoped_cookies("8.1.4", "63.0.100"));
        CHECK(!ffmpeg_supports_scoped_cookies("8.1.4", "63.1.100"));
        CHECK(ffmpeg_supports_scoped_cookies("8.1.4", "63.16.100"));
        CHECK(!ffmpeg_supports_scoped_cookies("8.1.3", "62.12.104"));
        CHECK(!ffmpeg_supports_scoped_cookies("9.0", "63.16.100"));
        CHECK(!ffmpeg_supports_scoped_cookies("9.1", "62.3.100"));
        CHECK(!ffmpeg_supports_scoped_cookies("9.1", "62.12.104"));
        CHECK(!ffmpeg_supports_scoped_cookies("9.2", "62.99.100"));
        CHECK(!ffmpeg_supports_scoped_cookies("10.0", "63.16.100"));
        CHECK(!ffmpeg_supports_scoped_cookies("9.1", "60.16.100"));
        CHECK(!ffmpeg_supports_scoped_cookies("8.1.4", "61.7.100"));
        // Missing runtime is unscoped, not a pass: no
        // libavformat line in the probe, a failed -bsfs
        // probe, empty, unparseable, or an incomplete
        // tuple with no minor/micro to check.
        CHECK(!ffmpeg_supports_scoped_cookies("9.1"));
        CHECK(!ffmpeg_supports_scoped_cookies("9.1", std::nullopt));
        CHECK(!ffmpeg_supports_scoped_cookies("9.1", ""));
        CHECK(!ffmpeg_supports_scoped_cookies("8.1.4"));
        CHECK(!ffmpeg_supports_scoped_cookies("9.1", "abc"));
        CHECK(!ffmpeg_supports_scoped_cookies("9.1", "63"));
        CHECK(!ffmpeg_supports_scoped_cookies("9.1", "63.x.100"));
        CHECK(!ffmpeg_supports_scoped_cookies("9.1", "63.16.x"));
        CHECK(!ffmpeg_supports_scoped_cookies("9.1", "630.1.100"));
        CHECK(!ffmpeg_supports_scoped_cookies("9.1", "63.9999.100"));
        // A banner major of 46+ would need a runtime major
        // over the 99 cap, so it can never pass.
        CHECK(!ffmpeg_supports_scoped_cookies("46.0", "99.99.100"));
        CHECK(!ffmpeg_supports_scoped_cookies("46.0", "100.0.100"));

        auto mk = [](const char* name, const char* domain, bool specified,
                     bool host_only, bool secure) {
            Cookie c;
            c.name = name; c.value = "v"; c.domain = domain;
            c.domain_specified = specified; c.host_only = host_only;
            c.secure = secure; c.path = "/";
            return c;
        };
        // Complete PSL, not the old 71-entry partial list:
        // host-only on com.kp / foo.sch.uk / ac.ch is withheld
        // on old ffmpeg instead of domain= reaching siblings.
        for (const char* d : {"com.kp", "foo.sch.uk", "ac.ch"}) {
            auto built = build_ffmpeg_cookies(
                {mk("h", d, false, true, false)}, false);
            CHECK(built.str.empty());
            CHECK_EQ(built.dropped_host_only_unscoped, 1);
            auto scoped_built = build_ffmpeg_cookies(
                {mk("h", d, false, true, false)}, true);
            CHECK(scoped_built.str.find("domain=") == std::string::npos);
        }
        // IP domain: host-only in effect; old ffmpeg withholds
        // it (domain=127 would reach x.127), scoped omits domain.
        {
            auto built = build_ffmpeg_cookies(
                {mk("i", "127", false, false, false)}, false);
            CHECK(built.str.empty());
            auto scoped_built = build_ffmpeg_cookies(
                {mk("i", "127.0.0.1", true, false, false)}, true);
            CHECK(scoped_built.str.find("domain=") == std::string::npos);
        }
        // domain_specified=false + host_only=false is a domain
        // cookie: it keeps its domain in both forms.
        {
            auto built = build_ffmpeg_cookies(
                {mk("d", "example.com", false, false, false)}, true);
            CHECK(built.str.find("domain=example.com") !=
                  std::string::npos);
        }
        // Secure on old ffmpeg under an https-only input.
        {
            auto built = build_ffmpeg_cookies(
                {mk("s", "example.com", true, false, true)}, false, true);
            CHECK(built.str.find("s=v") != std::string::npos);
            CHECK(built.included_secure_unscoped);
            CHECK_EQ(built.dropped, 0);
        }
    }
    {
        // write_cookies("") writes an empty jar, never the whole
        // jar, even though every internal caller passes a URL.
        FakeRunner fake;
        WgetFD fd(YdlHooks(), Value::object({}), nullptr, fake.as_runner(),
                  jar_with_cookie());
        std::string file = fd.write_cookies("");
        CHECK(!file.empty());
        CHECK(read_file(file).find("session") == std::string::npos);
        std::string scoped_file = fd.write_cookies("https://example.com/v.mp4");
        CHECK(read_file(scoped_file).find("session") != std::string::npos);
    }
    {
        // Sensitive-header allowlist: api-key / auth-token / unknown
        // custom headers never follow redirects, never ride in
        // httpie argv, and are dropped for ffmpeg; UA/Referer/
        // Accept pass through, Origin is sensitive.
        FakeRunner fake;
        Value info = base_info("https://example.com/v.mp4");
        info.set("http_headers",
                 Value::object({{"X-Api-Key", Value("key-1")},
                                {"X-Radiko-AuthToken", Value("tok-1")},
                                {"X-Custom-Thing", Value("custom-1")},
                                {"User-Agent", Value("ua")},
                                {"Referer", Value("https://example.com/")},
                                {"Accept", Value("*/*")},
                                {"Origin", Value("https://example.com")}}));
        CurlFD curl(YdlHooks(), Value::object({}), nullptr, fake.as_runner());
        curl.available_with_runner(fake.as_runner());
        CHECK(!has_arg(curl.make_cmd("/tmp/out.mp4", info), "--location"));
        AxelFD axel(YdlHooks(), Value::object({}), nullptr, fake.as_runner());
        CHECK(has_arg(axel.make_cmd("/tmp/out.mp4", info), "--max-redirect=0"));
        WgetFD wget(YdlHooks(), Value::object({}), nullptr, fake.as_runner());
        CHECK(has_arg(wget.make_cmd("/tmp/out.mp4", info), "--max-redirect=0"));
        Aria2cFD aria(YdlHooks(), Value::object({}), nullptr, fake.as_runner());
        CHECK(has_arg(aria.make_cmd("/tmp/out.mp4", info), "--max-redirect=0"));
        HttpieFD httpie(YdlHooks(), Value::object({}), nullptr, fake.as_runner());
        auto hcmd = httpie.make_cmd("/tmp/out.mp4", info);
        CHECK(has_arg(hcmd, "--max-redirects=0"));
        for (const std::string& a : hcmd) {
            CHECK(a.find("key-1") == std::string::npos);
            CHECK(a.find("tok-1") == std::string::npos);
            CHECK(a.find("custom-1") == std::string::npos);
        }
        CHECK(has_arg(hcmd, "User-Agent:ua"));
        std::string session_file;
        for (const std::string& a : hcmd)
            if (a.rfind("--session-read-only=", 0) == 0) session_file = a.substr(20);
        CHECK(!session_file.empty());
        std::string session_json = read_file(session_file);
        CHECK(session_json.find("key-1") != std::string::npos);
        CHECK(session_json.find("tok-1") != std::string::npos);
        FFmpegFD ff(YdlHooks(), Value::object({}), nullptr, fake.as_runner());
        PpYdl ydl;
        FFmpegPostProcessor ffpp(&ydl, fake.as_runner());
        auto fargs = ff.ffmpeg_args("/tmp/out.mp4", info, ffpp);
        std::string headers;
        for (size_t i = 0; i + 1 < fargs.size(); ++i)
            if (fargs[i] == "-headers") headers = fargs[i + 1];
        CHECK(headers.find("User-Agent: ua") != std::string::npos);
        CHECK(headers.find("Referer: https://example.com/") != std::string::npos);
        CHECK(headers.find("Accept: */*") != std::string::npos);
        // Origin is sensitive now (it names the sender and
        // ffmpeg would resend it cross-origin): dropped.
        CHECK(headers.find("Origin:") == std::string::npos);
        CHECK(headers.find("key-1") == std::string::npos);
        CHECK(headers.find("tok-1") == std::string::npos);
        CHECK(headers.find("custom-1") == std::string::npos);
        // Safe headers alone still follow redirects.
        Value safe = base_info("https://example.com/v.mp4");
        safe.set("http_headers",
                 Value::object({{"User-Agent", Value("ua")},
                                {"Referer", Value("https://example.com/")},
                                {"Accept", Value("*/*")}}));
        CHECK(has_arg(curl.make_cmd("/tmp/out.mp4", safe), "--location"));
        // Referer with a token query: external tools resend it
        // cross-origin, so only the origin form goes out.
        Value tok = base_info("https://cdn.example.net/v.mp4");
        tok.set("http_headers",
                Value::object({{"Referer",
                                Value("https://example.com/watch?token=sekret")}}));
        auto cc = curl.make_cmd("/tmp/out.mp4", tok);
        CHECK(has_arg(cc, "Referer: https://example.com/"));
        for (const std::string& a : cc)
            CHECK(a.find("sekret") == std::string::npos);
        auto fa = ff.ffmpeg_args("/tmp/out.mp4", tok, ffpp);
        for (const std::string& a : fa)
            CHECK(a.find("sekret") == std::string::npos);
    }
    {
        // Secure cookie + old ffmpeg + https input: cookie is
        // passed and plain http leaves the protocol whitelist.
        FakeRunner fake;
        auto jar = std::make_shared<YoutubeDLCookieJar>();
        Cookie c;
        c.name = "sec"; c.value = "s1"; c.domain = "example.com";
        c.domain_specified = true; c.host_only = false;
        c.secure = true; c.path = "/";
        jar->set_cookie(c);
        FFmpegFD fd(YdlHooks(), Value::object({}), nullptr,
                    fake.as_runner(), jar);
        PpYdl ydl;
        FFmpegPostProcessor ffpp(&ydl, fake.as_runner());
        auto args = fd.ffmpeg_args(
            "/tmp/out.mp4", base_info("https://example.com/v.m3u8", "m3u8"),
            ffpp);
        bool has_cookie = false;
        for (const std::string& a : args)
            if (a.find("sec=s1") != std::string::npos) has_cookie = true;
        CHECK(has_cookie);
        CHECK(has_pair(args, "-protocol_whitelist", "https,tcp,tls,crypto"));
    }
    {
        // ffmpeg_args arity: dangling options are dropped whole and
        // never eat the following whitelist; -shortest is valueless;
        // muxer allowlist refuses tee/hls/segment/dash/image2;
        // input-side -ss passes exactly once.
        FakeRunner fake;
        FFmpegFD fd(YdlHooks(), Value::object({}), nullptr, fake.as_runner());
        PpYdl ydl;
        FFmpegPostProcessor ffpp(&ydl, fake.as_runner());
        auto with_args = [&](Value::Array in, Value::Array out) {
            Value info = base_info("https://example.com/v.m3u8", "m3u8");
            info.set("downloader_options",
                     Value::object({{"ffmpeg_args", Value(std::move(in))},
                                    {"ffmpeg_args_out", Value(std::move(out))}}));
            return fd.ffmpeg_args("/tmp/out.mp4", info, ffpp);
        };
        // Dangling at end: whitelist pair stays intact.
        auto a1 = with_args({Value("-live_start_index")}, {});
        CHECK(!has_arg(a1, "-live_start_index"));
        CHECK(has_pair(a1, "-protocol_whitelist", "http,https,tcp,tls,crypto"));
        // Dangling before another option: only the dangling one drops.
        auto a2 = with_args(
            {Value("-live_start_index"), Value("-seekable"), Value("1")}, {});
        CHECK(!has_arg(a2, "-live_start_index"));
        CHECK(has_pair(a2, "-seekable", "1"));
        // Normal input option + input -ss (exactly once, not doubled
        // into the output side by the fallback).
        Value info3 = base_info("https://example.com/v.m3u8", "m3u8");
        info3.set("downloader_options",
                  Value::object({{"ffmpeg_args",
                                  Value::array({Value("-ss"), Value("30"),
                                                Value("-live_start_index"),
                                                Value("0")})}}));
        auto a3 = fd.ffmpeg_args("/tmp/out.mp4", info3, ffpp);
        CHECK(has_pair(a3, "-ss", "30"));
        CHECK(has_pair(a3, "-live_start_index", "0"));
        int ss_count = 0;
        for (const std::string& a : a3)
            if (a == "-ss") ++ss_count;
        CHECK_EQ(ss_count, 1);
        // Output dangling + valueless -shortest + muxer allowlist.
        auto a4 = with_args({}, {Value("-shortest"), Value("-t"), Value("5")});
        CHECK(has_arg(a4, "-shortest"));
        CHECK(has_pair(a4, "-t", "5"));
        auto a5 = with_args({}, {Value("-t")});
        CHECK(!has_arg(a5, "-t"));
        for (const char* muxer : {"tee", "hls", "segment", "dash", "image2",
                                  "image2pipe", "mpjpeg"}) {
            auto am = with_args({}, {Value("-f"), Value(muxer)});
            CHECK(!has_pair(am, "-f", muxer));
        }
        auto a6 = with_args({}, {Value("-f"), Value("matroska")});
        CHECK(has_pair(a6, "-f", "matroska"));
        // Output-side -ss via ffmpeg_args_out still works.
        auto a7 = with_args({}, {Value("-ss"), Value("10")});
        CHECK(has_pair(a7, "-ss", "10"));
    }
    {
        // Internal "-f <ext>" goes through the muxer allowlist:
        // ext/det naming hls/dash must not select a segment-
        // spawning muxer, whatever the metadata says.
        FakeRunner fake;
        FFmpegFD fd(YdlHooks(), Value::object({}), nullptr, fake.as_runner());
        PpYdl ydl;
        FFmpegPostProcessor ffpp(&ydl, fake.as_runner());
        for (const char* ext : {"hls", "dash", "m3u8", "mpd", "segment"}) {
            Value info = base_info("https://example.com/v.mp4");
            info.set("ext", Value(ext));
            CHECK_THROWS(fd.ffmpeg_args("/tmp/out.mp4", info, ffpp));
        }
        {
            Value info = base_info("https://example.com/v.mp4");
            info.set("ext", Value("unknown_video"));
            CHECK_THROWS(fd.ffmpeg_args("/tmp/out.dash", info, ffpp));
            auto args = fd.ffmpeg_args("/tmp/out.m4v", info, ffpp);
            CHECK(has_pair(args, "-f", "mp4"));
        }
        // ffmpeg_args type validation: a non-string element or a
        // non-array value discards the whole list instead of
        // re-pairing options with wrong values.
        {
            Value info = base_info("https://example.com/v.m3u8", "m3u8");
            info.set("downloader_options",
                     Value::object({{"ffmpeg_args",
                                     Value::array({Value("-ss"), Value(30),
                                                   Value("-live_start_index"),
                                                   Value("0")})}}));
            auto args = fd.ffmpeg_args("/tmp/out.mp4", info, ffpp);
            CHECK(!has_arg(args, "-ss"));
            CHECK(!has_arg(args, "-live_start_index"));
            info.set("downloader_options",
                     Value::object({{"ffmpeg_args", Value("-ss 30")}}));
            args = fd.ffmpeg_args("/tmp/out.mp4", info, ffpp);
            CHECK(!has_arg(args, "-ss"));
        }
        // User section seek wins over extractor -ss (input -ss is
        // last-one-wins), and extractor output -ss is dropped
        // when a section is set.
        {
            Value info = base_info("https://example.com/v.m3u8", "m3u8");
            info.set("section_start", Value(60));
            info.set("section_end", Value(90));
            info.set("downloader_options",
                     Value::object(
                         {{"ffmpeg_args",
                           Value::array({Value("-ss"), Value("0")})},
                          {"ffmpeg_args_out",
                           Value::array({Value("-ss"), Value("5")})}}));
            auto args = fd.ffmpeg_args("/tmp/out.mp4", info, ffpp);
            int ss_count = 0;
            size_t ss_pos = 0, zero_pos = 0;
            for (size_t i = 0; i < args.size(); ++i) {
                if (args[i] == "-ss") { ++ss_count; ss_pos = i; }
                if (args[i] == "0") zero_pos = i;
            }
            CHECK_EQ(ss_count, 2);  // extractor 0, then section 60
            CHECK(ss_pos > zero_pos);
            CHECK(has_pair(args, "-ss", "60"));
            CHECK(!has_pair(args, "-ss", "5"));
            CHECK(has_pair(args, "-t", "30"));
        }
        // -vf crop survives (with its -c:v), file-opening filters
        // do not.
        {
            Value info = base_info("https://example.com/v.m3u8", "m3u8");
            info.set("downloader_options",
                     Value::object({{"ffmpeg_args_out",
                                     Value::array(
                                         {Value("-vf"),
                                          Value("crop=trunc(iw/2)*2:ih:0:0"),
                                          Value("-c:v"),
                                          Value("libx264")})}}));
            auto args = fd.ffmpeg_args("/tmp/out.mp4", info, ffpp);
            CHECK(has_pair(args, "-vf", "crop=trunc(iw/2)*2:ih:0:0"));
            CHECK(has_pair(args, "-c:v", "libx264"));
            info.set("downloader_options",
                     Value::object({{"ffmpeg_args_out",
                                     Value::array(
                                         {Value("-vf"),
                                          Value("movie=/etc/passwd")})}}));
            args = fd.ffmpeg_args("/tmp/out.mp4", info, ffpp);
            CHECK(!has_arg(args, "-vf"));
        }
    }
    {
        // max_filesize: post-download verification for every
        // external tool (fake writes 11 bytes; limit is 10), and
        // compression is disabled under a limit so a gzip body
        // cannot expand past it.  String limits are honoured too.
        std::string dir = tmpdir("ext_max_all");
        Value params = Value::object({{"max_filesize", Value(10)}});
        Value info = base_info("https://example.com/v.mp4");
        {
            FakeRunner fake;
            CurlFD fd(YdlHooks(), params, nullptr, fake.as_runner());
            fd.available_with_runner(fake.as_runner());
            auto cmd = fd.make_cmd(dir + "/c.mp4.part", info);
            CHECK(!has_arg(cmd, "--compressed"));
            CHECK(has_pair(cmd, "--max-filesize", "10"));
            CHECK(!fd.real_download(dir + "/c.mp4", info));
            CHECK(!fs::exists(dir + "/c.mp4"));
            CHECK(!fs::exists(dir + "/c.mp4.part"));
        }
        {
            FakeRunner fake;
            AxelFD fd(YdlHooks(), params, nullptr, fake.as_runner());
            CHECK(!fd.real_download(dir + "/a.mp4", info));
            CHECK(!fs::exists(dir + "/a.mp4"));
            CHECK(!fs::exists(dir + "/a.mp4.part"));
        }
        {
            FakeRunner fake;
            WgetFD fd(YdlHooks(), params, nullptr, fake.as_runner());
            CHECK(has_arg(fd.make_cmd(dir + "/w.mp4.part", info),
                          "--compression=none"));
            CHECK(!fd.real_download(dir + "/w.mp4", info));
            CHECK(!fs::exists(dir + "/w.mp4"));
        }
        {
            FakeRunner fake;
            Aria2cFD fd(YdlHooks(), params, nullptr, fake.as_runner());
            CHECK(has_arg(fd.make_cmd(dir + "/r.mp4.part", info),
                          "--http-accept-gzip=false"));
            CHECK(!fd.real_download(dir + "/r.mp4", info));
            CHECK(!fs::exists(dir + "/r.mp4"));
        }
        {
            FakeRunner fake;
            HttpieFD fd(YdlHooks(), params, nullptr, fake.as_runner());
            CHECK(has_arg(fd.make_cmd(dir + "/h.mp4.part", info),
                          "Accept-Encoding:identity"));
            CHECK(!fd.real_download(dir + "/h.mp4", info));
            CHECK(!fs::exists(dir + "/h.mp4"));
        }
        {
            FakeRunner fake;
            FFmpegFD fd(YdlHooks(), params, nullptr, fake.as_runner());
            PpYdl ydl;
            FFmpegPostProcessor ffpp(&ydl, fake.as_runner());
            auto args = fd.ffmpeg_args(dir + "/f.mp4.part",
                                       base_info("https://example.com/v.m3u8",
                                                 "m3u8"),
                                       ffpp);
            CHECK(has_pair(args, "-fs", "11"));  // limit + 1
            CHECK(!fd.real_download(
                dir + "/f.mp4",
                base_info("https://example.com/v.m3u8", "m3u8")));
            CHECK(!fs::exists(dir + "/f.mp4"));
            CHECK(!fs::exists(dir + "/f.mp4.part"));
        }
        {
            // Limit as a CLI-style string is not silently ignored.
            FakeRunner fake;
            Value str_params =
                Value::object({{"max_filesize", Value("10")}});
            WgetFD fd(YdlHooks(), str_params, nullptr, fake.as_runner());
            CHECK(!fd.real_download(dir + "/s.mp4", info));
            CHECK(!fs::exists(dir + "/s.mp4"));
            // A limit covering the output succeeds as before.
            FakeRunner fake2;
            Value ok_params = Value::object({{"max_filesize", Value(11)}});
            WgetFD fd2(YdlHooks(), ok_params, nullptr, fake2.as_runner());
            CHECK(fd2.real_download(dir + "/ok.mp4", info));
            CHECK_EQ(read_file(dir + "/ok.mp4"), "fake-output");
        }
    }
#if defined(__unix__) || defined(__APPLE__)
    {
        // Watchdog: the runner kills a child that keeps
        // running past the predicate (this is what stops an
        // external downloader mid-write at --max-filesize).
        ProcessOptions opts;
        opts.max_output_bytes = 1024;
        int polls = 0;
        opts.watchdog = [&] { return ++polls > 3; };
        auto t0 = std::chrono::steady_clock::now();
        ProcessResult r = run_process(
            {"sh", "-c", "while :; do echo x; done"}, opts);
        double secs = std::chrono::duration<double>(
                          std::chrono::steady_clock::now() - t0)
                          .count();
        CHECK_EQ(r.term_signal, 9);
        CHECK(secs < 5.0);
    }
#endif
    {
        // Over-limit output is discarded whatever the exit
        // code, a pre-existing over-limit .part is not resumed,
        // the watchdog is armed for the runner, and a caller
        // Accept-Encoding cannot re-enable gzip under a limit.
        std::string dir = tmpdir("ext_max_nonzero");
        Value params = Value::object({{"max_filesize", Value(10)}});
        Value info = base_info("https://example.com/v.mp4");
        info.set("http_headers",
                 Value::object({{"Accept-Encoding", Value("gzip")}}));
        // make_cmd: no tool keeps the caller's Accept-Encoding.
        {
            FakeRunner fake;
            CurlFD fd(YdlHooks(), params, nullptr, fake.as_runner());
            fd.available_with_runner(fake.as_runner());
            for (const std::string& a : fd.make_cmd(dir + "/c.part", info))
                CHECK(a.find("Accept-Encoding") == std::string::npos);
            AxelFD axel(YdlHooks(), params, nullptr, fake.as_runner());
            for (const std::string& a : axel.make_cmd(dir + "/a.part", info))
                CHECK(a.find("Accept-Encoding") == std::string::npos);
            WgetFD wget(YdlHooks(), params, nullptr, fake.as_runner());
            for (const std::string& a : wget.make_cmd(dir + "/w.part", info))
                CHECK(a.find("Accept-Encoding") == std::string::npos);
            Aria2cFD aria(YdlHooks(), params, nullptr, fake.as_runner());
            for (const std::string& a : aria.make_cmd(dir + "/r.part", info))
                CHECK(a.find("Accept-Encoding") == std::string::npos);
            HttpieFD httpie(YdlHooks(), params, nullptr, fake.as_runner());
            auto hcmd = httpie.make_cmd(dir + "/h.part", info);
            CHECK(has_arg(hcmd, "Accept-Encoding:identity"));
            for (const std::string& a : hcmd)
                CHECK(a.find("gzip") == std::string::npos);
            FFmpegFD ff(YdlHooks(), params, nullptr, fake.as_runner());
            PpYdl ydl;
            FFmpegPostProcessor ffpp(&ydl, fake.as_runner());
            for (const std::string& a : ff.ffmpeg_args(dir + "/f.part", info, ffpp))
                CHECK(a.find("Accept-Encoding") == std::string::npos);
        }
        // Tool writes 11 bytes then exits non-zero: .part gone.
        {
            bool watchdog_seen = false;
            ProcessRunner runner =
                [&](const std::vector<std::string>& argv,
                    const ProcessOptions& opts) {
                    ProcessResult r;
                    if (has_arg(argv, "-V")) {
                        r.stdout_text = "curl 8.5.0\n";
                        return r;
                    }
                    watchdog_seen = static_cast<bool>(opts.watchdog);
                    write_file(dir + "/n.mp4.part", "fake-output");
                    r.returncode = 3;
                    return r;
                };
            CurlFD fd(YdlHooks(), params, nullptr, runner);
            fd.available_with_runner(runner);
            CHECK(!fd.real_download(dir + "/n.mp4", info));
            CHECK(watchdog_seen);
            CHECK(!fs::exists(dir + "/n.mp4"));
            CHECK(!fs::exists(dir + "/n.mp4.part"));
        }
        // Pre-existing .part over the limit: discarded, tool
        // never runs.
        {
            write_file(dir + "/p.mp4.part", "fake-output");
            FakeRunner fake;
            WgetFD fd(YdlHooks(), params, nullptr, fake.as_runner());
            CHECK(!fd.real_download(dir + "/p.mp4", info));
            CHECK(fake.calls.empty());
            CHECK(!fs::exists(dir + "/p.mp4.part"));
        }
    }
#if (defined(__unix__) || defined(__APPLE__)) && !defined(__MSYS__)
    {
        // FIFO / hard link at the .part name: refused, victim
        // untouched, tool never runs.  FIFO at the final name
        // (temp_name returns it) likewise.  Dangerous .aria2 /
        // FragN entries are removed and the download proceeds.
        std::string dir = tmpdir("part_dangerous");
        std::string victim = dir + "/victim.txt";
        write_file(victim, "keep-me");
        {
            std::string file = dir + "/fifo.mp4";
            CHECK(::mkfifo((file + ".part").c_str(), 0600) == 0);
            FakeRunner fake;
            CurlFD fd(YdlHooks(), Value::object({}), nullptr, fake.as_runner());
            CHECK(!fd.real_download(file, base_info("https://example.com/v.mp4")));
            CHECK_EQ(read_file(victim), "keep-me");
            CHECK(fs::is_fifo(file + ".part"));
            CHECK(fake.calls.empty());
        }
        {
            std::string file = dir + "/hard.mp4";
            std::error_code ec;
            fs::create_hard_link(victim, file + ".part", ec);
            CHECK(!ec);
            FakeRunner fake;
            CurlFD fd(YdlHooks(), Value::object({}), nullptr, fake.as_runner());
            CHECK(!fd.real_download(file, base_info("https://example.com/v.mp4")));
            CHECK_EQ(read_file(victim), "keep-me");
            CHECK(fake.calls.empty());
        }
        {
            std::string file = dir + "/finalfifo.mp4";
            CHECK(::mkfifo(file.c_str(), 0600) == 0);
            FakeRunner fake;
            CurlFD fd(YdlHooks(), Value::object({}), nullptr, fake.as_runner());
            CHECK(!fd.real_download(file, base_info("https://example.com/v.mp4")));
            CHECK(fake.calls.empty());
        }
        {
            std::string file = dir + "/side.mp4";
            CHECK(::mkfifo((file + ".part.aria2").c_str(), 0600) == 0);
            std::error_code ec;
            fs::create_hard_link(victim, file + ".part-Frag0", ec);
            CHECK(!ec);
            FakeRunner fake;
            fake.make_fragments = true;
            CurlFD fd(YdlHooks(), Value::object({}), nullptr, fake.as_runner());
            fd.available_with_runner(fake.as_runner());
            Value info = base_info("https://example.com/v.mp4");
            info.set("fragments",
                     Value::array({
                         Value::object({{"url", Value("https://example.com/f0")}}),
                         Value::object({{"url", Value("https://example.com/f1")}}),
                     }));
            CHECK(fd.real_download(file, info));
            CHECK_EQ(read_file(file), "frag0;frag1;");
            CHECK_EQ(read_file(victim), "keep-me");
            CHECK(!fs::exists(file + ".part.aria2"));
        }
    }
#endif


#if defined(__unix__) || defined(__APPLE__)
    {
        // Watchdog kills the whole tree: a grandchild appending
        // to the output file must not survive the direct child,
        // keep writing, or hold the capture pipes open.
        std::string dir = tmpdir("watchdog_tree");
        std::string file = dir + "/out.bin";
        ProcessOptions opts;
        opts.watchdog = [&] {
            std::error_code ec;
            auto size = fs::file_size(file, ec);
            return !ec && size > 1000;
        };
        auto t0 = std::chrono::steady_clock::now();
        ProcessResult r = run_process(
            {"sh", "-c",
             "while :; do echo xxxxxxxxxxxxxxxxxxxx >> \"$0\"; done & wait",
             file},
            opts);
        double secs = std::chrono::duration<double>(
                          std::chrono::steady_clock::now() - t0)
                          .count();
        CHECK(r.watchdog_killed);
        CHECK_EQ(r.term_signal, 9);
        CHECK(secs < 5.0);
        std::error_code ec;
        auto size1 = fs::file_size(file, ec);
        CHECK(!ec);
        std::this_thread::sleep_for(std::chrono::milliseconds(300));
        auto size2 = fs::file_size(file, ec);
        CHECK(!ec);
        CHECK_EQ(size2, size1);  // grandchild is dead, not writing
    }
    {
        // Child exits leaving a grandchild holding the capture
        // pipe: the runner returns after the drain grace, it
        // does not wait for the grandchild to close the pipe.
        auto t0 = std::chrono::steady_clock::now();
        ProcessResult r = run_process(
            {"sh", "-c", "(sleep 3; echo late) & echo early"},
            ProcessOptions{});
        double secs = std::chrono::duration<double>(
                          std::chrono::steady_clock::now() - t0)
                          .count();
        CHECK_EQ(r.returncode, 0);
        CHECK(r.stdout_text.find("early") != std::string::npos);
        CHECK(secs < 2.5);
    }
    {
        // Output limit: exceeding captured stdout kills the
        // tree and is reported; stderr has its own larger cap
        // and is not truncated to the stdout limit.
        ProcessOptions opts;
        opts.max_output_bytes = 16;
        opts.max_stderr_bytes = 4096;
        opts.kill_on_output_limit = true;
        auto t0 = std::chrono::steady_clock::now();
        ProcessResult r = run_process(
            {"sh", "-c",
             "i=0; while [ $i -lt 50 ]; do echo eeeeeeeeee >&2; "
             "i=$((i+1)); done; while :; do echo x; done"},
            opts);
        double secs = std::chrono::duration<double>(
                          std::chrono::steady_clock::now() - t0)
                          .count();
        CHECK(r.output_limit_exceeded);
        CHECK_EQ(r.term_signal, 9);
        CHECK(r.stdout_text.size() <= 16u);
        CHECK(r.stderr_text.size() > 16u);
        CHECK(secs < 5.0);
    }
#endif
    {
        // Stdout payload over max_filesize is a failure, never
        // a truncated success -- even when the tool exits 0
        // after writing far past the limit.  The runner is
        // armed to kill at the limit; file mode caps captured
        // chatter instead.
        Value info = base_info("https://example.com/v.mp4");
        Value params = Value::object({{"max_filesize", Value(10)}});
        bool kill_seen = false;
        size_t cap_seen = 0;
        size_t stderr_cap_seen = 0;
        ProcessRunner runner =
            [&](const std::vector<std::string>&,
                const ProcessOptions& opts) {
                kill_seen = opts.kill_on_output_limit;
                cap_seen = opts.max_output_bytes;
                stderr_cap_seen = opts.max_stderr_bytes;
                ProcessResult r;
                r.stdout_text = std::string(1u << 20, 'x');
                r.returncode = 0;
                return r;
            };
        WgetFD fd(YdlHooks(), params, nullptr, runner);
        CHECK(!fd.real_download("-", info));
        CHECK(kill_seen);
        CHECK_EQ(cap_seen, 10u);
        CHECK_EQ(stderr_cap_seen, 1u << 20);
        // File mode: capture capped at 1 MiB, no stdout kill.
        std::string dir = tmpdir("ext_capture_cap");
        ProcessRunner file_runner =
            [&](const std::vector<std::string>& argv,
                const ProcessOptions& opts) {
                kill_seen = opts.kill_on_output_limit;
                cap_seen = opts.max_output_bytes;
                stderr_cap_seen = opts.max_stderr_bytes;
                for (size_t i = 0; i + 1 < argv.size(); ++i)
                    if (argv[i] == "-O") write_file(argv[i + 1], "ok");
                return ProcessResult{};
            };
        WgetFD fd2(YdlHooks(), Value::object({}), nullptr, file_runner);
        CHECK(fd2.real_download(dir + "/w.mp4", info));
        CHECK(!kill_seen);
        CHECK_EQ(cap_seen, 1u << 20);
        CHECK_EQ(stderr_cap_seen, 1u << 20);
    }
    {
        // Fragment retry must not refill past the limit: the
        // first over-limit run discards and stops, however
        // many retries remain.  keep_fragments does not
        // preserve over-limit fragments either.
        std::string dir = tmpdir("ext_frag_retry_cap");
        Value info = base_info("https://example.com/v.mp4");
        info.set("fragments",
                 Value::array({
                     Value::object({{"url", Value("https://example.com/f0")}}),
                     Value::object({{"url", Value("https://example.com/f1")}}),
                 }));
        int calls = 0;
        ProcessRunner runner =
            [&](const std::vector<std::string>&,
                const ProcessOptions&) {
                ++calls;
                write_file(dir + "/v.mp4.part-Frag0",
                           std::string(11, 'x'));
                ProcessResult r;
                r.returncode = 1;
                return r;
            };
        Value params = Value::object({
            {"max_filesize", Value(10)},
            {"fragment_retries", Value(10)},
            {"keep_fragments", Value(true)},
        });
        WgetFD fd(YdlHooks(), params, nullptr, runner);
        CHECK(!fd.real_download(dir + "/v.mp4", info));
        CHECK_EQ(calls, 1);
        CHECK(!fs::exists(dir + "/v.mp4"));
        CHECK(!fs::exists(dir + "/v.mp4.part-Frag0"));
    }
    {
        // nopart: a pre-existing final file over the limit is
        // not the tool's output -- the watchdog must not kill
        // the tool before it truncates the old file.
        std::string dir = tmpdir("ext_nopart_baseline");
        std::string file = dir + "/v.mp4";
        write_file(file, "fake-output");  // 11 bytes, limit 10
        bool watchdog_fired = true;
        ProcessRunner runner =
            [&](const std::vector<std::string>& argv,
                const ProcessOptions& opts) {
                if (opts.watchdog) watchdog_fired = opts.watchdog();
                for (size_t i = 0; i + 1 < argv.size(); ++i)
                    if (argv[i] == "-O") write_file(argv[i + 1], "small");
                return ProcessResult{};
            };
        Value params = Value::object({
            {"max_filesize", Value(10)},
            {"nopart", Value(true)},
        });
        WgetFD fd(YdlHooks(), params, nullptr, runner);
        CHECK(fd.real_download(
            file, base_info("https://example.com/v.mp4")));
        CHECK(!watchdog_fired);
        CHECK_EQ(read_file(file), "small");
    }


    {
        // Shared budget across formats: the fake tool writes 11
        // bytes per download.  With one budget object and a
        // 22-byte limit, two formats fit exactly and a third is
        // refused before the tool runs; with a 16-byte limit the
        // second format sees only the 5 remaining bytes.
        std::string dir = tmpdir("ext_shared_budget");
        Value info = base_info("https://example.com/v.mp4");
        auto budget = std::make_shared<SharedDownloadBudget>();
        Value params = Value::object({{"max_filesize", Value(22)}});
        for (int i = 0; i < 2; ++i) {
            FakeRunner fake;
            CurlFD fd(YdlHooks(), params, nullptr, fake.as_runner());
            fd.set_download_budget(budget);
            CHECK(fd.real_download(
                dir + "/f" + std::to_string(i) + ".mp4", info));
        }
        CHECK_EQ(budget->committed.load(), 22);
        {
            FakeRunner fake;
            CurlFD fd(YdlHooks(), params, nullptr, fake.as_runner());
            fd.set_download_budget(budget);
            CHECK(!fd.real_download(dir + "/f2.mp4", info));
            CHECK(!fs::exists(dir + "/f2.mp4"));
        }
        auto budget2 = std::make_shared<SharedDownloadBudget>();
        Value params16 = Value::object({{"max_filesize", Value(16)}});
        {
            FakeRunner fake;
            CurlFD fd(YdlHooks(), params16, nullptr, fake.as_runner());
            fd.set_download_budget(budget2);
            CHECK(fd.real_download(dir + "/g0.mp4", info));
        }
        CHECK_EQ(budget2->committed.load(), 11);
        {
            FakeRunner fake;
            CurlFD fd(YdlHooks(), params16, nullptr, fake.as_runner());
            fd.set_download_budget(budget2);
            CHECK(!fd.real_download(dir + "/g1.mp4", info));
            CHECK(!fs::exists(dir + "/g1.mp4"));
            CHECK(!fs::exists(dir + "/g1.mp4.part"));
        }
    }

    {
        // A failed over-limit download stays charged even
        // though its output was discarded: the tool wrote 11
        // bytes against a 10-byte limit, so the budget is
        // spent and a retry is refused before the tool runs
        // again (no refill-and-retransfer loop).
        std::string dir = tmpdir("ext_shared_budget_failure");
        Value info = base_info("https://example.com/v.mp4");
        auto budget = std::make_shared<SharedDownloadBudget>();
        Value params = Value::object({{"max_filesize", Value(10)}});
        FakeRunner fake;
        {
            CurlFD fd(YdlHooks(), params, nullptr, fake.as_runner());
            fd.set_download_budget(budget);
            CHECK(!fd.real_download(dir + "/f0.mp4", info));
        }
        CHECK(!fs::exists(dir + "/f0.mp4"));
        CHECK(!fs::exists(dir + "/f0.mp4.part"));
        CHECK(budget->committed.load() >= 10);
        size_t calls = fake.calls.size();
        {
            CurlFD fd(YdlHooks(), params, nullptr, fake.as_runner());
            fd.set_download_budget(budget);
            CHECK(!fd.real_download(dir + "/f1.mp4", info));
        }
        CHECK_EQ(fake.calls.size(), calls);
    }

    {
        // Resume retry under a shared budget: limit 1000,
        // the tool is cut at 600 of 700 bytes, the retry
        // resumes and appends the remaining 100.  The 600
        // already charged must not be judged against the
        // 400-byte remainder, charged again, or discarded:
        // the retry succeeds and committed ends at 700.
        std::string dir = tmpdir("ext_shared_budget_resume");
        Value info = base_info("https://example.com/v.mp4");
        auto budget = std::make_shared<SharedDownloadBudget>();
        Value params = Value::object({{"max_filesize", Value(1000)}});
        int calls = 0;
        ProcessRunner runner =
            [&](const std::vector<std::string>& argv,
                const ProcessOptions&) {
                ++calls;
                std::string out;
                for (size_t i = 0; i + 1 < argv.size(); ++i)
                    if (argv[i] == "-o") out = argv[i + 1];
                ProcessResult r;
                if (calls == 1) {
                    write_file(out, std::string(600, 'x'));
                    r.returncode = 1;
                } else {
                    std::ofstream f(out, std::ios::binary | std::ios::app);
                    f << std::string(100, 'x');
                    r.returncode = 0;
                }
                return r;
            };
        for (int attempt = 0; attempt < 2; ++attempt) {
            CurlFD fd(YdlHooks(), params, nullptr, runner);
            fd.set_download_budget(budget);
            bool ok = fd.real_download(dir + "/v.mp4", info);
            CHECK(ok == (attempt == 1));
            if (attempt == 0) {
                CHECK_EQ(budget->committed.load(), 600);
                CHECK_EQ(read_file(dir + "/v.mp4.part").size(), 600u);
            }
        }
        CHECK_EQ(calls, 2);
        CHECK_EQ(budget->committed.load(), 700);
        CHECK_EQ(read_file(dir + "/v.mp4").size(), 700u);
    }
    {
        // Internal fragment retries charge cumulative
        // production: limit 10000, fragment_retries=10, the
        // tool rewrites the same 9999-byte fragment and
        // fails on every attempt.  Peak-only accounting
        // settled 9999 however many attempts ran; cumulative
        // accounting stops after the second attempt and
        // charges both rewrites.
        std::string dir = tmpdir("ext_shared_budget_cumulative");
        Value info = base_info("https://example.com/v.mp4");
        info.set("fragments",
                 Value::array({Value::object(
                     {{"url", Value("https://example.com/f0")}})}));
        auto budget = std::make_shared<SharedDownloadBudget>();
        Value params = Value::object({
            {"max_filesize", Value(10000)},
            {"fragment_retries", Value(10)},
        });
        int calls = 0;
        ProcessRunner runner =
            [&](const std::vector<std::string>&,
                const ProcessOptions&) {
                ++calls;
                std::string frag = dir + "/v.mp4.part-Frag0";
                write_file(frag, std::string(9999, 'y'));
                // A rewrite at the same size moves the mtime;
                // make that explicit so the test does not
                // depend on timestamp granularity.  The offset
                // grows per call: a fixed +1s lands on the
                // same value again when both writes fall in
                // one Windows clock tick (~15ms, and this fake
                // runner is instant), so the rewrite looked
                // like no progress and a third attempt ran.
                std::error_code ec;
                auto t = fs::last_write_time(frag, ec);
                if (!ec)
                    fs::last_write_time(
                        frag,
                        t + std::chrono::seconds(2 * calls), ec);
                ProcessResult r;
                r.returncode = 1;
                return r;
            };
        WgetFD fd(YdlHooks(), params, nullptr, runner);
        fd.set_download_budget(budget);
        CHECK(!fd.real_download(dir + "/v.mp4", info));
        CHECK_EQ(calls, 2);
        CHECK_EQ(budget->committed.load(), 19998);
        // Partial output is kept; a retry under the spent
        // budget is refused before the tool runs again.
        CHECK_EQ(read_file(dir + "/v.mp4.part-Frag0").size(), 9999u);
        WgetFD fd2(YdlHooks(), params, nullptr, runner);
        fd2.set_download_budget(budget);
        CHECK(!fd2.real_download(dir + "/v.mp4", info));
        CHECK_EQ(calls, 2);
        CHECK_EQ(read_file(dir + "/v.mp4.part-Frag0").size(), 9999u);
    }

    {
        // Same-size rewrite with the mtime reset to a fixed
        // value: size and mtime both look unchanged, so
        // only the ctime/inode stamp sees the rewrite.
        // 11 attempts used to charge 9999 once and then
        // assemble as a skipped success; now the second
        // attempt spends the allowance and stops.
        std::string dir = tmpdir("ext_shared_budget_fixed_mtime");
        Value info = base_info("https://example.com/v.mp4");
        info.set("fragments",
                 Value::array({Value::object(
                     {{"url", Value("https://example.com/f0")}})}));
        auto budget = std::make_shared<SharedDownloadBudget>();
        Value params = Value::object({
            {"max_filesize", Value(10000)},
            {"fragment_retries", Value(10)},
        });
        int calls = 0;
        std::optional<fs::file_time_type> fixed_mtime;
        ProcessRunner runner =
            [&](const std::vector<std::string>&,
                const ProcessOptions&) {
                ++calls;
                // Let the ctime tick move (coarse
                // timestamp granularity on Windows).
                if (calls > 1)
                    std::this_thread::sleep_for(
                        std::chrono::milliseconds(25));
                std::string frag = dir + "/v.mp4.part-Frag0";
                write_file(frag, std::string(9999, 'y'));
                std::error_code ec;
                if (!fixed_mtime)
                    fixed_mtime = fs::last_write_time(frag, ec);
                if (fixed_mtime)
                    fs::last_write_time(frag, *fixed_mtime, ec);
                ProcessResult r;
                r.returncode = 1;
                return r;
            };
        WgetFD fd(YdlHooks(), params, nullptr, runner);
        fd.set_download_budget(budget);
        CHECK(!fd.real_download(dir + "/v.mp4", info));
        CHECK_EQ(calls, 2);
        CHECK_EQ(budget->committed.load(), 19998);
        CHECK(!fs::exists(dir + "/v.mp4"));
    }
    {
        // Alternating shrink/regrow (9999, 9998, ...): the
        // shrink is a rewrite of the whole output, not a
        // 1-byte regrowth.  The second attempt charges its
        // 9998 bytes and stops.
        std::string dir = tmpdir("ext_shared_budget_alternating");
        Value info = base_info("https://example.com/v.mp4");
        info.set("fragments",
                 Value::array({Value::object(
                     {{"url", Value("https://example.com/f0")}})}));
        auto budget = std::make_shared<SharedDownloadBudget>();
        Value params = Value::object({
            {"max_filesize", Value(10000)},
            {"fragment_retries", Value(10)},
        });
        int calls = 0;
        ProcessRunner runner =
            [&](const std::vector<std::string>&,
                const ProcessOptions&) {
                ++calls;
                write_file(dir + "/v.mp4.part-Frag0",
                           std::string(calls % 2 ? 9999 : 9998, 'y'));
                ProcessResult r;
                r.returncode = 1;
                return r;
            };
        WgetFD fd(YdlHooks(), params, nullptr, runner);
        fd.set_download_budget(budget);
        CHECK(!fd.real_download(dir + "/v.mp4", info));
        CHECK_EQ(calls, 2);
        CHECK_EQ(budget->committed.load(), 19997);
        CHECK(!fs::exists(dir + "/v.mp4"));
    }
    {
        // Non-fragment failed rewrite: 600 bytes rewritten
        // at the same size with a fixed mtime on every
        // retry used to settle 0 against its resume credit
        // without bound.  The second attempt charges its
        // 600 bytes; a third is refused before the tool
        // runs.  An untouched early failure in between
        // would charge nothing (see the resume block).
        std::string dir = tmpdir("ext_shared_budget_nonfrag_rewrite");
        Value info = base_info("https://example.com/v.mp4");
        auto budget = std::make_shared<SharedDownloadBudget>();
        Value params = Value::object({{"max_filesize", Value(1000)}});
        int calls = 0;
        std::optional<fs::file_time_type> fixed_mtime;
        ProcessRunner runner =
            [&](const std::vector<std::string>&,
                const ProcessOptions&) {
                ++calls;
                // Let the ctime tick move (coarse
                // timestamp granularity on Windows).
                if (calls > 1)
                    std::this_thread::sleep_for(
                        std::chrono::milliseconds(25));
                std::string part = dir + "/v.mp4.part";
                write_file(part, std::string(600, 'x'));
                std::error_code ec;
                if (!fixed_mtime)
                    fixed_mtime = fs::last_write_time(part, ec);
                if (fixed_mtime)
                    fs::last_write_time(part, *fixed_mtime, ec);
                ProcessResult r;
                r.returncode = 1;
                return r;
            };
        for (int attempt = 0; attempt < 3; ++attempt) {
            WgetFD fd(YdlHooks(), params, nullptr, runner);
            fd.set_download_budget(budget);
            CHECK(!fd.real_download(dir + "/v.mp4", info));
            if (attempt == 0)
                CHECK_EQ(budget->committed.load(), 600);
            if (attempt == 1)
                CHECK_EQ(budget->committed.load(), 1200);
        }
        CHECK_EQ(calls, 2);
        CHECK_EQ(budget->committed.load(), 1200);
    }
    {
        // Success same-size rewrite: exit 0 used to settle
        // only the growth increment (zero), so a tool could
        // rewrite its output inside a successful attempt
        // for free. Snapshot accounting now applies to
        // success too, and internal tool retries are off
        // under the limit (outer loop owns retries).
        std::string dir = tmpdir("ext_shared_budget_success_rewrite");
        Value info = base_info("https://example.com/v.mp4");
        auto budget = std::make_shared<SharedDownloadBudget>();
        Value params = Value::object({{"max_filesize", Value(1000)}});
        int calls = 0;
        std::optional<fs::file_time_type> fixed_mtime;
        std::vector<std::string> last_cmd;
        ProcessRunner runner =
            [&](const std::vector<std::string>& cmd,
                const ProcessOptions&) {
                ++calls;
                last_cmd = cmd;
                if (calls > 1)
                    std::this_thread::sleep_for(
                        std::chrono::milliseconds(25));
                std::string part = dir + "/v.mp4.part";
                write_file(part, std::string(600, 'x'));
                std::error_code ec;
                if (!fixed_mtime)
                    fixed_mtime = fs::last_write_time(part, ec);
                if (fixed_mtime)
                    fs::last_write_time(part, *fixed_mtime, ec);
                ProcessResult r;
                r.returncode = calls == 1 ? 1 : 0;
                return r;
            };
        for (int attempt = 0; attempt < 2; ++attempt) {
            WgetFD fd(YdlHooks(), params, nullptr, runner);
            fd.set_download_budget(budget);
            CHECK(!fd.real_download(dir + "/v.mp4", info));
        }
        CHECK_EQ(calls, 2);
        CHECK_EQ(budget->committed.load(), 1200);
        CHECK(std::find(last_cmd.begin(), last_cmd.end(),
                        "--tries=1") != last_cmd.end());
        // Internal redirects are off under the limit too:
        // hop bodies overwrite at one plateau, invisible to
        // snapshot accounting (302x10 x 90k vs a 100k limit
        // transferred ~900k and succeeded).
        CHECK(std::find(last_cmd.begin(), last_cmd.end(),
                        "--max-redirect=0") != last_cmd.end());
    }
    {
        // Growth by replacement: 600 charged, then the tool
        // replaces the .part by rename with 650. Charging
        // only the 50-byte growth let 1250 bytes move
        // against a 1000 limit; an identity change charges
        // the full after-size.
        std::string dir = tmpdir("ext_shared_budget_replace_grow");
        Value info = base_info("https://example.com/v.mp4");
        auto budget = std::make_shared<SharedDownloadBudget>();
        Value params = Value::object({{"max_filesize", Value(1000)}});
        int calls = 0;
        ProcessRunner runner =
            [&](const std::vector<std::string>&,
                const ProcessOptions&) {
                ++calls;
                std::string part = dir + "/v.mp4.part";
                ProcessResult r;
                if (calls == 1) {
                    write_file(part, std::string(600, 'x'));
                    r.returncode = 1;
                } else {
                    write_file(dir + "/repl", std::string(650, 'y'));
                    std::error_code ec;
                    fs::rename(dir + "/repl", part, ec);
                    r.returncode = 0;
                }
                return r;
            };
        for (int attempt = 0; attempt < 2; ++attempt) {
            WgetFD fd(YdlHooks(), params, nullptr, runner);
            fd.set_download_budget(budget);
            CHECK(!fd.real_download(dir + "/v.mp4", info));
        }
        CHECK_EQ(calls, 2);
        CHECK_EQ(budget->committed.load(), 1250);
    }
    {
        // Same-inode truncate+rewrite that grows: 600 of
        // 'x', then 650 of 'y' in place. Identity is
        // unchanged, so only the prefix/tail hash sees the
        // rewrite; charging the 50-byte growth let 1250
        // bytes move against a 1000 limit.
        std::string dir = tmpdir("ext_shared_budget_truncate_grow");
        Value info = base_info("https://example.com/v.mp4");
        auto budget = std::make_shared<SharedDownloadBudget>();
        Value params = Value::object({{"max_filesize", Value(1000)}});
        int calls = 0;
        ProcessRunner runner =
            [&](const std::vector<std::string>&,
                const ProcessOptions&) {
                ++calls;
                std::string part = dir + "/v.mp4.part";
                ProcessResult r;
                if (calls == 1) {
                    write_file(part, std::string(600, 'x'));
                    r.returncode = 1;
                } else {
                    write_file(part, std::string(650, 'y'));
                    r.returncode = 0;
                }
                return r;
            };
        for (int attempt = 0; attempt < 2; ++attempt) {
            WgetFD fd(YdlHooks(), params, nullptr, runner);
            fd.set_download_budget(budget);
            CHECK(!fd.real_download(dir + "/v.mp4", info));
        }
        CHECK_EQ(calls, 2);
        CHECK_EQ(budget->committed.load(), 1250);
    }
    {
        // Untouched early failure charges nothing, and the
        // resume still completes: 600 cut, a failure that
        // does not touch the .part, then append 100.
        std::string dir = tmpdir("ext_shared_budget_untouched");
        Value info = base_info("https://example.com/v.mp4");
        auto budget = std::make_shared<SharedDownloadBudget>();
        Value params = Value::object({{"max_filesize", Value(1000)}});
        int calls = 0;
        ProcessRunner runner =
            [&](const std::vector<std::string>&,
                const ProcessOptions&) {
                ++calls;
                std::string part = dir + "/v.mp4.part";
                ProcessResult r;
                if (calls == 1) {
                    write_file(part, std::string(600, 'x'));
                    r.returncode = 1;
                } else if (calls == 2) {
                    r.returncode = 1;  // .part untouched
                } else {
                    std::ofstream f(part,
                                    std::ios::binary | std::ios::app);
                    f << std::string(100, 'x');
                    r.returncode = 0;
                }
                return r;
            };
        for (int attempt = 0; attempt < 3; ++attempt) {
            WgetFD fd(YdlHooks(), params, nullptr, runner);
            fd.set_download_budget(budget);
            bool ok = fd.real_download(dir + "/v.mp4", info);
            CHECK(ok == (attempt == 2));
            if (attempt < 2)
                CHECK_EQ(budget->committed.load(), 600);
        }
        CHECK_EQ(calls, 3);
        CHECK_EQ(budget->committed.load(), 700);
        CHECK_EQ(read_file(dir + "/v.mp4").size(), 700u);
    }
    {
        // No-limit download under a shared budget runs
        // charge-only: 600 charged under a 1000 limit, the
        // no-limit retry appends 100 and completes the
        // 700-byte file, committed ends at 700, and no
        // credit is left claimable on the .part path.
        std::string dir = tmpdir("ext_shared_budget_no_limit");
        Value info = base_info("https://example.com/v.mp4");
        auto budget = std::make_shared<SharedDownloadBudget>();
        int calls = 0;
        ProcessRunner runner =
            [&](const std::vector<std::string>& argv,
                const ProcessOptions&) {
                ++calls;
                std::string out;
                for (size_t i = 0; i + 1 < argv.size(); ++i)
                    if (argv[i] == "-o") out = argv[i + 1];
                ProcessResult r;
                if (calls == 1) {
                    write_file(out, std::string(600, 'x'));
                    r.returncode = 1;
                } else {
                    std::ofstream f(out,
                                    std::ios::binary | std::ios::app);
                    f << std::string(100, 'x');
                    r.returncode = 0;
                }
                return r;
            };
        {
            CurlFD fd(YdlHooks(),
                      Value::object({{"max_filesize", Value(1000)}}),
                      nullptr, runner);
            fd.set_download_budget(budget);
            CHECK(!fd.real_download(dir + "/v.mp4", info));
            CHECK_EQ(budget->committed.load(), 600);
        }
        {
            CurlFD fd(YdlHooks(), Value::object({}), nullptr,
                      runner);
            fd.set_download_budget(budget);
            CHECK(fd.real_download(dir + "/v.mp4", info));
        }
        CHECK_EQ(calls, 2);
        CHECK_EQ(budget->committed.load(), 700);
        CHECK_EQ(read_file(dir + "/v.mp4").size(), 700u);
        CHECK_EQ(budget->take_charged_resume(dir + "/v.mp4.part",
                                             600),
                 0);
    }
    {
        // keep_fragments assembly moves the claim to the
        // assembled file: the kept 700-byte fragment carries
        // no second claim after a successful download.
        std::string dir = tmpdir("ext_keep_fragments_claim");
        Value info = base_info("https://example.com/v.mp4");
        info.set("fragments",
                 Value::array({Value::object(
                     {{"url", Value("https://example.com/f0")}})}));
        auto budget = std::make_shared<SharedDownloadBudget>();
        Value params = Value::object({
            {"max_filesize", Value(1000)},
            {"keep_fragments", Value(true)},
        });
        ProcessRunner runner =
            [&](const std::vector<std::string>&,
                const ProcessOptions&) {
                write_file(dir + "/v.mp4.part-Frag0",
                           std::string(700, 'k'));
                return ProcessResult{};
            };
        WgetFD fd(YdlHooks(), params, nullptr, runner);
        fd.set_download_budget(budget);
        CHECK(fd.real_download(dir + "/v.mp4", info));
        CHECK_EQ(budget->committed.load(), 700);
        CHECK_EQ(read_file(dir + "/v.mp4").size(), 700u);
        CHECK_EQ(read_file(dir + "/v.mp4.part-Frag0").size(), 700u);
        CHECK_EQ(budget->take_charged_resume(
                     dir + "/v.mp4.part-Frag0", 700),
                 0);
        CHECK_EQ(budget->take_charged_resume(dir + "/v.mp4.part",
                                             700),
                 0);
    }

    return test_finish("downloader_external");
}
