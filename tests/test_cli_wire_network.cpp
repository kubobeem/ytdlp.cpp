// Tests for the network CLI group (cli_wire_network): parsing,
// validation, session/params consumers, explicit no-consumer
// errors.  Fixture deps only; no real site is contacted.
#include "cli.hpp"
#include "cli_wire_network.hpp"
#include "http_fetcher.hpp"
#include "test_common.hpp"

#include <filesystem>
#include <fstream>
#include <sstream>

using namespace ytdlp;

namespace {
bool parses(const std::vector<std::string>& args) {
    return parse_cli_args(args).options.has_value();
}
std::string parse_error(const std::vector<std::string>& args) {
    return parse_cli_args(args).error;
}
}  // namespace

int main() {
    const std::string url = "https://example.com/v";

    // --proxy: value, empty (direct), inline empty, invalid.
    {
        auto r = parse_cli_args({"--proxy", "socks5://u:p@127.0.0.1:1080", url});
        CHECK(r.options && r.options->network.proxy &&
              *r.options->network.proxy == "socks5://u:p@127.0.0.1:1080");
        r = parse_cli_args({"--proxy", "", url});
        CHECK(r.options && r.options->network.proxy &&
              r.options->network.proxy->empty());
        r = parse_cli_args({"--proxy=", url});
        CHECK(r.options && r.options->network.proxy &&
              r.options->network.proxy->empty() &&
              r.options->urls.size() == 1);
        CHECK(!parses({"--proxy", "ftp://127.0.0.1:21", url}));
        CHECK(!parses({"--proxy", "127.0.0.1:1080", url}));
        CHECK(!parses({"--proxy", "http://127.0.0.1:99999", url}));
        CHECK(!parses({"--proxy", "http://", url}));
        CHECK(!parses({"--proxy"}));
        // Credentials never echo into the error.
        CHECK(parse_error({"--proxy", "gopher://u:secret@h", url})
                  .find("secret") == std::string::npos);
    }
    // --source-address / --force-ipv4/-6 / -4 / -6, last wins.
    {
        auto r = parse_cli_args({"--source-address", "192.0.2.5", url});
        CHECK(r.options && r.options->network.source_address == "192.0.2.5" &&
              r.options->network.ip_resolve == 4);
        r = parse_cli_args({"-6", url});
        CHECK(r.options && r.options->network.source_address == "::" &&
              r.options->network.ip_resolve == 6);
        r = parse_cli_args({"--force-ipv4", "--source-address", "2001:db8::1", url});
        CHECK(r.options && r.options->network.ip_resolve == 6);
        r = parse_cli_args({"-46", url});
        CHECK(r.options && r.options->network.ip_resolve == 6);
        CHECK(!parses({"--source-address", "example.com", url}));
        CHECK(!parses({"--source-address", "999.1.1.1", url}));
        CHECK(!parses({"--source-address", "010.1.1.1", url}));
        CHECK(!parses({"--force-ipv4=x", url}));
    }
    // --add-headers / --referer.
    {
        auto r = parse_cli_args({"--add-headers", "X-Test:  a:b",
                                 "--add-headers", "x-test: second",
                                 "--referer", "https://ref.example/", url});
        CHECK(r.options && r.options->network.headers.size() == 1 &&
              r.options->network.headers.begin()->second == "second" &&
              r.options->network.referer == "https://ref.example/");
        CHECK(!parses({"--add-headers", "NoColon", url}));
        CHECK(!parses({"--add-headers", "Bad Field: v", url}));
        CHECK(!parses({"--add-headers", "X-A: v\r\nInjected: 1", url}));
        // Cookie via --add-headers is jar-scoped to the input
        // hosts by the CLI (never sent unscoped), so it parses;
        // it is not mirrored into network.headers.
        CHECK(parses({"--add-headers", "Cookie: a=b", url}));
        CHECK(!parses({"--add-headers", "Host: evil.example", url}));
        CHECK(!parses({"--add-headers", "Content-Length: 5", url}));
        CHECK(parses({"--add-headers", "Authorization: Bearer x", url}));
    }
    // Geo family.
    {
        auto r = parse_cli_args({"--xff", "203.0.113.7/24", url});
        CHECK(r.options && r.options->network.geo_bypass == "203.0.113.0/24");
        CHECK_EQ(geo_bypass_xff("203.0.113.0/24"), std::string("203.0.113.1"));
        CHECK_EQ(geo_bypass_xff("203.0.113.7/32"), std::string("203.0.113.7"));
        CHECK_EQ(geo_bypass_xff("default"), std::string(""));
        r = parse_cli_args({"--geo-bypass", url});
        CHECK(r.options && r.options->network.geo_bypass == "default");
        r = parse_cli_args({"--no-geo-bypass", url});
        CHECK(r.options && r.options->network.geo_bypass == "never");
        r = parse_cli_args({"--geo-bypass-ip-block", "198.51.100.0/25", url});
        CHECK(r.options && r.options->network.geo_bypass == "198.51.100.0/25");
        // Country codes parse: geo_bypass_country is a params
        // consumer in cli_run (upstream dest transform).
        CHECK(parses({"--xff", "JP", url}));
        CHECK(parses({"--geo-bypass-country", "JP", url}));
        CHECK(!parses({"--xff", "203.0.113.0/33", url}));
        CHECK(!parses({"--xff", "sometimes", url}));
    }
    // No-consumer options: explicit errors.
    {
        CHECK(!parses({"--impersonate", "chrome", url}));
        CHECK(!parses({"--impersonate=", url}));
        // geo_verification_proxy reaches extractor params.
        CHECK(parses({"--geo-verification-proxy", "http://127.0.0.1:8080", url}));
        CHECK(!parses({"--cn-verification-proxy", "http://127.0.0.1:8080", url}));
        // legacy/no-check still parse (existing callers) but
        // run_cli refuses them explicitly, before extraction.
        CHECK(parses({"--no-check-certificates", url}));
        CHECK(parses({"--legacy-server-connect", url}));
        CliDeps deps;
        bool fetched = false;
        deps.fetch = [&](const FetchRequest&) -> std::optional<FetchResult> {
            fetched = true;
            return std::nullopt;
        };
        std::ostringstream out, err;
        int rc = run_cli({"--no-check-certificates", url}, deps, out, err);
        CHECK(rc == 2 && !fetched &&
              err.str().find("certificate verification is always on") !=
                  std::string::npos);
        std::ostringstream out2, err2;
        rc = run_cli({"--legacy-server-connect", url}, deps, out2, err2);
        CHECK(rc == 2 && !fetched);
        // --list-impersonate-targets still works and mirrors.
        std::ostringstream out3, err3;
        rc = run_cli({"--list-impersonate-targets"}, deps, out3, err3);
        CHECK(rc == 0 && out3.str().find("No impersonate targets") == 0);
    }
    // --prefer-insecure (+ alias) reaches params.
    {
        auto r = parse_cli_args({"--prefer-unsecure", url});
        CHECK(r.options && r.options->network.prefer_insecure);
    }
    // Session + params consumers.
    {
        auto r = parse_cli_args(
            {"--proxy", "http://127.0.0.1:8080", "-4",
             "--add-headers", "Referer: https://header.example/",
             "--add-headers", "X-Forwarded-For: 192.0.2.1",
             "--referer", "https://referer.example/",
             "--xff", "203.0.113.0/24", "--prefer-insecure", url});
        CHECK(r.options.has_value());
        HttpOptions http;
        apply_network_to_http_options(r.options->network, http);
        CHECK(http.proxy && *http.proxy == "http://127.0.0.1:8080");
        CHECK(http.source_address == "0.0.0.0" && http.ip_resolve == 4);
        // --referer wins over --add-headers; geo XFF is
        // setdefault (upstream), so the explicit --add-headers
        // X-Forwarded-For wins over --xff.
        CHECK_EQ(http.default_headers["Referer"],
                 std::string("https://referer.example/"));
        CHECK_EQ(http.default_headers["X-Forwarded-For"],
                 std::string("192.0.2.1"));
        Value params = Value::object({});
        apply_network_params(r.options->network, params);
        CHECK(params.get_string("proxy") == "http://127.0.0.1:8080");
        CHECK(params.get_string("source_address") == "0.0.0.0");
        CHECK(params.get_string("geo_bypass") == "203.0.113.0/24");
        CHECK(params.get_string("referer") == "https://referer.example/");
        const Value* pi = params.find("prefer_insecure");
        CHECK(pi && pi->is_bool() && pi->as_bool());
        const Value* hdrs = params.find("headers");
        CHECK(hdrs && hdrs->find("Referer"));
    }

    // Geo XFF consumer: country table, precedence, last-wins,
    // unknown code, CRLF refusal.
    {
        CHECK_EQ(geo_bypass_xff("JP"), std::string("133.0.0.1"));
        CHECK_EQ(geo_bypass_xff("jp"), std::string("133.0.0.1"));
        CHECK_EQ(geo_bypass_xff("US"), std::string("6.0.0.1"));
        CHECK_EQ(geo_bypass_xff("XX"), std::string(""));
        CHECK_EQ(geo_bypass_xff("never"), std::string(""));
        CHECK_EQ(geo_bypass_xff("203.0.113.0/24\r\nInjected: 1"),
                 std::string(""));
        CHECK(geo_bypass_country_known("JP"));
        CHECK(!geo_bypass_country_known("XX"));
        // --xff reaches session defaults + cli_http_headers
        // (params http_headers / external downloaders).
        auto r = parse_cli_args({"--xff", "203.0.113.0/24", url});
        CHECK(r.options.has_value());
        HttpOptions http;
        apply_network_to_http_options(r.options->network, http);
        CHECK_EQ(http.default_headers["X-Forwarded-For"],
                 std::string("203.0.113.1"));
        CHECK_EQ(cli_http_headers(*r.options)["X-Forwarded-For"],
                 std::string("203.0.113.1"));
        // Country code via the deprecated alias, same consumer.
        r = parse_cli_args({"--geo-bypass-country", "JP", url});
        CHECK(r.options && r.options->network.geo_bypass == "JP");
        http = HttpOptions{};
        apply_network_to_http_options(r.options->network, http);
        CHECK_EQ(http.default_headers["X-Forwarded-For"],
                 std::string("133.0.0.1"));
        // --no-geo-bypass after --xff suppresses; --geo-bypass
        // alone fakes nothing (no extractor geo context).
        r = parse_cli_args(
            {"--xff", "203.0.113.0/24", "--no-geo-bypass", url});
        http = HttpOptions{};
        apply_network_to_http_options(r.options->network, http);
        CHECK(!http.default_headers.count("X-Forwarded-For"));
        CHECK(!cli_http_headers(*r.options).count("X-Forwarded-For"));
        r = parse_cli_args({"--geo-bypass", url});
        CHECK(!cli_http_headers(*r.options).count("X-Forwarded-For"));
        // Explicit --add-headers XFF wins (upstream setdefault).
        r = parse_cli_args({"--add-headers",
                            "X-Forwarded-For: 192.0.2.9", "--xff",
                            "203.0.113.0/24", url});
        CHECK_EQ(cli_http_headers(*r.options)["x-forwarded-for"],
                 std::string(" 192.0.2.9"));
        CHECK(!cli_http_headers(*r.options).count("X-Forwarded-For"));
        // Header injection is refused at parse time.
        CHECK(!parses({"--add-headers",
                       "X-Forwarded-For: 1.2.3.4\r\nCookie: x", url}));
        CHECK(!parses({"--xff", "203.0.113.0/24\r\nCookie: x", url}));
        CHECK(!parses({"--referer", "https://e.example/\r\nX: y", url}));
        // Unknown country: parses (upstream) but run_cli warns
        // instead of silently faking nothing.
        CliDeps deps;
        deps.fetch = [](const FetchRequest&)
            -> std::optional<FetchResult> { return std::nullopt; };
        std::ostringstream out, err;
        run_cli({"--xff", "XX", url}, deps, out, err);
        CHECK(err.str().find("unknown --xff country code") !=
              std::string::npos);
    }
    // --enable-file-urls native fetch/download.
    {
        namespace fs = std::filesystem;
        fs::path dir = fs::temp_directory_path() / "ytdlp_geo_fileurl_test";
        fs::create_directories(dir);
        fs::path file = dir / "page.html";
        {
            std::ofstream o(file, std::ios::binary);
            o << "hello file world";
        }
        std::string file_url = "file://" + file.string();
        // Path boundary rules.
        CHECK_EQ(file_url_to_path("file:///tmp/a%20b").value_or(""),
                 std::string("/tmp/a b"));
        CHECK_EQ(file_url_to_path("file://localhost/tmp/a").value_or(""),
                 std::string("/tmp/a"));
        CHECK_EQ(file_url_to_path("FILE:///tmp/a#frag").value_or(""),
                 std::string("/tmp/a"));
        CHECK(!file_url_to_path("file://evil.example/tmp/a"));
        CHECK(!file_url_to_path("file://user@localhost/tmp/a"));
        CHECK(!file_url_to_path("file://localhost:80/tmp/a"));
        CHECK(!file_url_to_path("file:relative/path"));
        CHECK(!file_url_to_path("file:../etc/passwd"));
        CHECK(!file_url_to_path("file:///tmp/a?x=1"));
        CHECK(!file_url_to_path("file:///tmp/%00"));
        CHECK(!file_url_to_path("file:///tmp/%5c..%5cpasswd"));
        CHECK(!file_url_to_path("file:///tmp/%zz"));
        CHECK(!file_url_to_path("https://example.com/a"));
        // Disabled by default: session refuses.
        {
            HttpSession session(HttpOptions{});
            CHECK(!session.get_bytes(file_url, {}));
            CHECK(!session.download_file(
                file_url, {}, (dir / "out1").string()));
        }
        // Enabled: fetcher, get_bytes (+Range/cap), download.
        HttpOptions opts;
        opts.enable_file_urls = true;
        HttpSession session(opts);
        auto body = session.get_bytes(file_url, {});
        CHECK(body && *body == "hello file world");
        auto ranged = session.get_bytes(
            file_url, {{"Range", "bytes=6-9"}});
        CHECK(ranged && *ranged == "file");
        auto suffix = session.get_bytes(
            file_url, {{"Range", "bytes=-5"}});
        CHECK(suffix && *suffix == "world");
        CHECK(!session.get_bytes(file_url,
                                 {{"Range", "bytes=99-100"}}));
        std::int64_t downloaded = -1;
        CHECK(!session.get_bytes(file_url, {}, 4, &downloaded));
        CHECK_EQ(downloaded, std::int64_t(16));
        // CRLF header refused even though nothing is sent.
        CHECK(!session.get_bytes(
            file_url, {{"X-Test", "a\r\nInjected: 1"}}));
        auto fetch = session.fetcher();
        FetchRequest req;
        req.url = file_url;
        auto res = fetch(req);
        CHECK(res && res->content == "hello file world" &&
              res->final_url == file_url);
        req.data = "post";
        CHECK(!fetch(req));
        fs::path out_path = dir / "out2";
        auto size = session.download_file(file_url, {},
                                          out_path.string());
        CHECK(size && *size == 16);
        {
            std::ifstream in(out_path, std::ios::binary);
            std::ostringstream ss;
            ss << in.rdbuf();
            CHECK_EQ(ss.str(), std::string("hello file world"));
        }
        bool exceeded = false;
        CHECK(!session.download_file(file_url, {},
                                     (dir / "out3").string(), nullptr,
                                     -1, 4, &exceeded));
        CHECK(exceeded);
        CHECK(!fs::exists(dir / "out3"));
        std::string streamed;
        auto ssize = session.download_stream(
            file_url, {},
            [&streamed](const char* d, size_t n) {
                streamed.append(d, n);
                return true;
            });
        CHECK(ssize && *ssize == 16 && streamed == "hello file world");
        // Directory / missing file refuse.
        CHECK(!session.get_bytes("file://" + dir.string(), {}));
        CHECK(!session.get_bytes(file_url + ".missing", {}));
        // CLI wiring: parse mirrors into network, session opts
        // pick it up, input URL gate honours the flag.
        auto r = parse_cli_args({"--enable-file-urls", file_url});
        CHECK(r.options && r.options->enable_file_urls &&
              r.options->network.enable_file_urls);
        HttpOptions http;
        apply_network_to_http_options(r.options->network, http);
        CHECK(http.enable_file_urls);
        CliDeps deps;
        bool fetched = false;
        deps.fetch = [&](const FetchRequest& q)
            -> std::optional<FetchResult> {
            fetched = true;
            CHECK_EQ(q.url, file_url);
            return std::nullopt;
        };
        std::ostringstream out, err;
        run_cli({"--enable-file-urls", file_url}, deps, out, err);
        CHECK(fetched);
        fetched = false;
        std::ostringstream out2, err2;
        int rc = run_cli({file_url}, deps, out2, err2);
        CHECK(rc == 1 && !fetched &&
              err2.str().find("--enable-file-urls") !=
                  std::string::npos);
        fs::remove_all(dir);
    }
    return test_finish("cli_wire_network");
}
