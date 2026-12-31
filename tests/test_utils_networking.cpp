// Tests for utils_networking (port of yt_dlp/utils/networking.py).
// Expected values were captured by running the Python functions first
// (see /tmp/ytport/probe.py, probe2.py, probe5.py), then pinned here.
#include "test_common.hpp"
#include "../src/utils_networking.hpp"

#include <cstdlib>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

using namespace ytdlp;

static bool contains(const std::string& s, const std::string& sub) {
    return s.find(sub) != std::string::npos;
}

static std::string sensitive_str(const HTTPHeaderDict& h) {
    std::string out;
    for (const auto& kv : h.sensitive()) {
        if (!out.empty()) out += ",";
        out += kv.first + "=" + kv.second;
    }
    return out;
}


int main() {
    // ---- remove_dot_segments (RFC 3986 5.2.4, as probed) ----
    {
        const std::pair<const char*, const char*> cases[] = {
            {"/a/b/c/./../../g", "/a/g"},
            {"mid/content=5/../6", "mid/6"},
            {"/a/b/c/.", "/a/b/c/"},
            {"/a/b/c/..", "/a/b/"},
            {"/a/b/c/../", "/a/b/"},
            {"a/./b", "a/b"},
            {"./a", "a"},
            {"../a", "a"},
            {"/.", "/"},
            {"/..", "/"},
            {"", ""},
            {"/", "/"},
            {"a/b/../../c", "/c"},
            {"/a//b", "/a//b"},
            {"/a/b/./", "/a/b/"},
            {"/a/b/../..", "/"},
        };
        for (const auto& c : cases) CHECK_EQ(remove_dot_segments(c.first), std::string(c.second));
    }

    // ---- escape_rfc3986 ----
    {
        const std::pair<const char*, const char*> cases[] = {
            {"hello world", "hello%20world"},
            {"caf\xC3\xA9", "caf%C3%A9"},
            {"/a;b?c=d&e+f", "/a;b?c=d&e+f"},
            {"100% sure", "100%%20sure"},
            {"\xE6\x97\xA5\xE6\x9C\xAC\xE8\xAA\x9E", "%E6%97%A5%E6%9C%AC%E8%AA%9E"},
            {"a#b[c]d", "a#b[c]d"},
            {"it's~ok!", "it's~ok!"},
            {"a,b;c@d:e=f+g$h", "a,b;c@d:e=f+g$h"},
            {"x\ty", "x%09y"},
        };
        for (const auto& c : cases) CHECK_EQ(escape_rfc3986(c.first), std::string(c.second));
    }

    // ---- normalize_url (incl. punycode IDNA) ----
    {
        const std::pair<const char*, const char*> cases[] = {
            {"http://example.com/a/./b/../c", "http://example.com/a/c"},
            {"HTTP://EXAMPLE.COM/Path With Space", "http://EXAMPLE.COM/Path%20With%20Space"},
            {"https://m\xC3\xBCnchen.de/x", "https://xn--mnchen-3ya.de/x"},
            {"http://M\xC3\x9CNCHEN.DE/x", "http://xn--mnchen-3ya.DE/x"},
            {"http://example.com/a/b?x=1 2&y=\xC3\xA9#frag ment",
             "http://example.com/a/b?x=1%202&y=%C3%A9#frag%20ment"},
            {"file:///a/b/../c", "file:///a/c"},
            {"http://example.com:80/a", "http://example.com:80/a"},
            {"http://user:pass@example.com/a", "http://user:pass@example.com/a"},
            {"https://example.com/a;b?c", "https://example.com/a;b?c"},
            {"http://example.com//a///b", "http://example.com//a///b"},
            {"http://example.com/a/./", "http://example.com/a/"},
            {"http://example.com/%41", "http://example.com/%41"},
            {"http://example.com/a%2fb", "http://example.com/a%2fb"},
            {"http://example.com/\xE6\x97\xA5\xE6\x9C\xAC",
             "http://example.com/%E6%97%A5%E6%9C%AC"},
            {"http://\xC3\xBCser:pass@EXAMPLE.com/x",
             "http://xn--ser:pass@example-izb.com/x"},
            {"http://example.com./x", "http://example.com./x"},
            {"http://192.168.0.1/x", "http://192.168.0.1/x"},
            {"http://[::1]/x", "http://[::1]/x"},
            {"file://host/a/b", "file://host/a/b"},
            {"file:///a//b", "file:///a//b"},
            {"http://example.com/a?b=c#d e", "http://example.com/a?b=c#d%20e"},
            {"file:////a/../b", "file:////b"},
        };
        for (const auto& c : cases) CHECK_EQ(normalize_url(c.first), std::string(c.second));
        // Empty / over-long labels raise like Python's UnicodeError.
        CHECK_THROWS(normalize_url("http://a..b/x"));
        CHECK_THROWS(normalize_url("http://./x"));
    }

    // ---- random_user_agent ----
    {
        std::string ua = random_user_agent();
        CHECK(contains(ua, "Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 "
                           "(KHTML, like Gecko) Chrome/"));
        CHECK(contains(ua, ".0.0.0 Safari/537.36"));
        size_t pos = ua.find("Chrome/");
        int major = std::atoi(ua.c_str() + pos + 7);
        CHECK(major >= 152 && major <= 158);
    }

    // ---- HTTPHeaderDict ----
    {
        HTTPHeaderDict h(std::vector<std::pair<std::string, std::string>>{
            {"Content-Type", "text/html"}, {"X-Custom", " v "}});
        CHECK_EQ(h["content-type"], "text/html");
        CHECK_EQ(h["CONTENT-TYPE"], "text/html");
        CHECK_EQ(h.get("x-custom").value_or(""), "v");
        CHECK(h.contains("Content-Type"));
        CHECK(!h.contains("nope"));
        CHECK(!h.get("nope").has_value());
        CHECK_EQ(h.get("nope", "dflt"), "dflt");
        h.set("content-type", "application/json");
        CHECK_EQ(sensitive_str(h), "content-type=application/json,X-Custom=v");
        CHECK_EQ(h.items().at(0).first, "Content-Type");  // canonical key kept

        HTTPHeaderDict h2(std::vector<std::pair<std::string, std::string>>{{"a", "1"}});
        h2.update(std::vector<std::pair<std::string, std::string>>{{"B", "2"}});
        h2.update(std::map<std::string, std::string>{{"C", "3"}});
        CHECK_EQ(sensitive_str(h2), "a=1,B=2,C=3");

        HTTPHeaderDict h3 = h2 | std::map<std::string, std::string>{{"D", "4"}};
        CHECK_EQ(sensitive_str(h3), "a=1,B=2,C=3,D=4");
        CHECK_EQ(sensitive_str(h2), "a=1,B=2,C=3");  // | does not mutate
        HTTPHeaderDict h4 = std::map<std::string, std::string>{{"E", "5"}} | h2;
        CHECK_EQ(sensitive_str(h4), "E=5,a=1,B=2,C=3");

        HTTPHeaderDict h5(std::vector<std::pair<std::string, std::string>>{
            {"X", "1"}, {"Y", "2"}});
        h5 |= std::map<std::string, std::string>{{"x", "9"}};
        CHECK_EQ(sensitive_str(h5), "x=9,Y=2");
        CHECK_EQ(h5.pop("X").value_or(""), "9");
        CHECK_EQ(sensitive_str(h5), "Y=2");
        CHECK(!h5.pop("missing").has_value());
        CHECK_EQ(h5.pop("missing", "d"), "d");
        CHECK_EQ(h5.copy().size(), h5.size());
        CHECK_EQ(h5.setdefault("z", "d"), "d");
        CHECK_EQ(h5.setdefault("Y", "q"), "2");
        CHECK_EQ(sensitive_str(h5), "Y=2,Z=d");
        auto last = h5.popitem();
        CHECK_EQ(last.first, "Z");
        CHECK_EQ(last.second, "d");
        h5.erase("y");
        CHECK(h5.empty());
        CHECK_THROWS(h5["y"]);
        CHECK_THROWS(h5.popitem());
        CHECK_THROWS(h5.erase("y"));

        HTTPHeaderDict hb(std::vector<std::pair<std::string, std::string>>{{"A", "v"}});
        CHECK_EQ(sensitive_str(hb), "A=v");
        CHECK_EQ(HTTPHeaderDict::title_case("USER-AGENT"), "User-Agent");
        CHECK_EQ(HTTPHeaderDict::title_case("x-1a"), "X-1A");
        CHECK_EQ(HTTPHeaderDict::title_case("Ytdl-Request-Proxy"), "Ytdl-Request-Proxy");

        HTTPHeaderDict sh = std_headers();
        CHECK_EQ(sh.get("Accept").value_or(""),
                 "text/html,application/xhtml+xml,application/xml;q=0.9,*/*;q=0.8");
        CHECK_EQ(sh.get("Accept-Language").value_or(""), "en-us,en;q=0.5");
        CHECK_EQ(sh.get("Sec-Fetch-Mode").value_or(""), "navigate");
        CHECK(contains(sh.get("User-Agent").value_or(""), "Chrome/"));
    }

    // ---- clean_headers ----
    {
        HTTPHeaderDict ch(std::vector<std::pair<std::string, std::string>>{
            {"Youtubedl-No-Compression", "1"}, {"Ytdl-socks-proxy", "x"}, {"A", "b"}});
        clean_headers(ch);
        CHECK_EQ(sensitive_str(ch), "A=b,Accept-Encoding=identity");
        HTTPHeaderDict ch2(std::vector<std::pair<std::string, std::string>>{{"A", "b"}});
        clean_headers(ch2);
        CHECK_EQ(sensitive_str(ch2), "A=b");
    }

    // ---- parse_proxy_scheme ----
    {
        CHECK_EQ(parse_proxy_scheme("example.com:8080").value_or(""), "");
        CHECK(!parse_proxy_scheme("example.com:8080").has_value());
        CHECK_EQ(parse_proxy_scheme("socks5://h:1").value_or(""), "socks5");
        CHECK_EQ(parse_proxy_scheme("HTTP://H:1").value_or(""), "http");
        CHECK(!parse_proxy_scheme("//h:2").has_value());
        CHECK(!parse_proxy_scheme("://x").has_value());
        CHECK_EQ(parse_proxy_scheme("a b://c").value_or(""), "a b");
        CHECK_THROWS(parse_proxy_scheme("http:/x"));
        CHECK_EQ(parse_proxy_scheme("socks5h://h").value_or(""), "socks5h");
    }

    // ---- clean_proxies ----
    {
        auto run = [](Proxies p, HTTPHeaderDict h = HTTPHeaderDict()) {
            clean_proxies(p, h);
            return p;
        };
        CHECK_EQ(run({{"http", "example.com:8080"}}).at("http").value_or(""),
                 "http://example.com:8080");
        CHECK_EQ(run({{"http", "socks5://h:1"}}).at("http").value_or(""), "socks5h://h:1");
        CHECK_EQ(run({{"http", "socks://h:1"}}).at("http").value_or(""), "socks4://h:1");
        CHECK(!run({{"http", "__noproxy__"}}).at("http").has_value());
        CHECK_EQ(run({{"http", "http://h:1"}, {"no", "example.com"}}).at("http").value_or(""),
                 "http://h:1");
        CHECK_EQ(run({{"http", "not a url :::"}}).at("http").value_or(""),
                 "http://not a url :::");
        CHECK_EQ(run({{"https", "//h:2"}}).at("https").value_or(""), "http://h:2");
        CHECK_EQ(run({{"http", "http://[::1"}}).at("http").value_or(""), "http://[::1");
        CHECK_EQ(run({{"http", "http:/x"}}).at("http").value_or(""), "http:/x");  // skipped
        Proxies req = run({{"http", "http://old:1"}},
                          HTTPHeaderDict(std::vector<std::pair<std::string, std::string>>{
                              {"Ytdl-Request-Proxy", "http://req:9"}}));
        CHECK_EQ(req.size(), size_t(1));
        CHECK_EQ(req.at("all").value_or(""), "http://req:9");
        Proxies req_empty =
            run({{"http", "http://old:1"}},
                HTTPHeaderDict(std::vector<std::pair<std::string, std::string>>{
                    {"Ytdl-Request-Proxy", ""}}));
        CHECK_EQ(req_empty.at("http").value_or(""), "http://old:1");
        // 'no' entries are left alone; None entries are skipped.
        Proxies mixed = run({{"http", "http://h:1"}, {"no", "example.com"}, {"https", std::nullopt}});
        CHECK_EQ(mixed.at("no").value_or(""), "example.com");
        CHECK(!mixed.at("https").has_value());
    }

    // ---- proxy_bypass_environment ----
    {
        CHECK(proxy_bypass_environment("example.com:8080", "example.com"));
        CHECK(!proxy_bypass_environment("example.com:9090", "example.com:8080"));
        CHECK(proxy_bypass_environment("example.com:8080", "example.com:8080"));
        CHECK(!proxy_bypass_environment("sub.example.com", "*.example.com"));
        CHECK(proxy_bypass_environment("anything.com", "*"));
        CHECK(proxy_bypass_environment("example.com", "localhost, example.com"));
        CHECK(proxy_bypass_environment("sub.example.com", ".example.com"));
        CHECK(proxy_bypass_environment("example.com", ".example.com"));
        CHECK(!proxy_bypass_environment("example.com", "ample.com"));
        CHECK(!proxy_bypass_environment("sub.example.com", "example.com:8080"));  // port differs
        CHECK(proxy_bypass_environment("example.com", "EXAMPLE.COM"));
        CHECK(!proxy_bypass_environment("example.com", ""));
        CHECK(proxy_bypass_environment("example.com:80", "example.com:80"));
        CHECK(!proxy_bypass_environment("example.com:443", "example.com:80"));
    }

    // ---- select_proxy ----
    {
        CHECK_EQ(select_proxy("http://example.com/x",
                              {{"http", "http://p:1"}, {"all", "http://a:1"}})
                     .value_or(""),
                 "http://p:1");
        CHECK_EQ(select_proxy("https://example.com/x",
                              {{"http", "http://p:1"}, {"all", "http://a:1"}})
                     .value_or(""),
                 "http://a:1");
        CHECK(!select_proxy("http://example.com/x", {{"https", "http://p:1"}}).has_value());
        CHECK(!select_proxy("http://example.com/x", {}).has_value());
        CHECK(!select_proxy("http://example.com/x",
                            {{"no", "example.com"}, {"http", "http://p:1"}})
                   .has_value());
        CHECK_EQ(select_proxy("http://other.com/x",
                              {{"no", "example.com"}, {"http", "http://p:1"}})
                     .value_or(""),
                 "http://p:1");
        // 'no' present but None: Python raises AttributeError; here invalid_argument.
        CHECK_THROWS(select_proxy("http://example.com/x",
                                  {{"no", std::nullopt}, {"http", "http://p:1"}}));
        // Scheme-less URL defaults to http.
        CHECK_EQ(select_proxy("example.com/x", {{"http", "http://p:1"}}).value_or(""),
                 "http://p:1");
    }

    // ---- should_strip_sensitive_headers ----
    {
        CHECK(!should_strip_sensitive_headers("http://example.com/a", "http://example.com/b"));
        CHECK(should_strip_sensitive_headers("http://example.com/a", "http://other.com/b"));
        CHECK(!should_strip_sensitive_headers("http://example.com/a", "https://example.com/b"));
        CHECK(should_strip_sensitive_headers("https://example.com/a", "http://example.com/b"));
        CHECK(should_strip_sensitive_headers("http://example.com:80/a", "http://example.com:8080/b"));
        CHECK(!should_strip_sensitive_headers("http://example.com:80/a", "https://example.com/b"));
        CHECK(!should_strip_sensitive_headers("http://example.com/a", "https://example.com:443/b"));
        CHECK(!should_strip_sensitive_headers("https://example.com:443/a", "https://example.com/b"));
    }

    // ---- https downgrade / redirect+retry clamps ----
    {
        CHECK(is_https_downgrade("https://example.com/a", "http://example.com/b"));
        CHECK(is_https_downgrade("https://example.com/a", "http://other.com/b"));
        CHECK(!is_https_downgrade("http://example.com/a", "https://example.com/b"));
        CHECK(!is_https_downgrade("https://example.com/a", "https://example.com/b"));
        CHECK(!is_https_downgrade("https://example.com/a", "file:///etc/passwd"));
        CHECK_EQ(clamp_max_redirects(-5), 0L);
        CHECK_EQ(clamp_max_redirects(10), 10L);
        CHECK_EQ(clamp_max_redirects(100000), 30L);
        CHECK_EQ(clamp_http_retries(0), 1);
        CHECK_EQ(clamp_http_retries(3), 3);
        CHECK_EQ(clamp_http_retries(100000), 10);
    }


    // ---- parse_url_authority / is_http_or_https_url / headers ----
    {
        auto a = parse_url_authority("https://evil.example?@victim.example/x");
        CHECK(a.valid);
        CHECK_EQ(a.host, std::string("evil.example"));
        CHECK_EQ(a.path, std::string("/"));
        CHECK_EQ(a.port, 443L);
        a = parse_url_authority("http://user:pass@Example.COM:8080/a/b?x#y");
        CHECK(a.valid);
        CHECK_EQ(a.host, std::string("example.com"));
        CHECK_EQ(a.path, std::string("/a/b"));
        CHECK_EQ(a.port, 8080L);
        a = parse_url_authority("https://[::1]:8443/");
        CHECK(a.valid);
        CHECK_EQ(a.host, std::string("[::1]"));
        CHECK_EQ(a.port, 8443L);
        CHECK(!parse_url_authority("https://example.com:bad/").valid);
        CHECK(!parse_url_authority("https://example.com:99999/").valid);
        CHECK(!parse_url_authority("https://exa mple.com/").valid);
        CHECK(!parse_url_authority("https://example.com\\@evil.example/").valid);
        CHECK(!parse_url_authority("example.com/path").valid);
        CHECK(parse_url_authority("//example.com/path").valid);

        CHECK(is_http_or_https_url("https://example.com/x"));
        CHECK(is_http_or_https_url("HTTP://example.com/x"));
        CHECK(!is_http_or_https_url("file:///etc/passwd"));
        CHECK(!is_http_or_https_url("ftp://example.com/x"));
        CHECK(!is_http_or_https_url("dict://example.com/x"));
        CHECK(!is_http_or_https_url("https://example.com/\r\nInjected: 1"));
        CHECK(!is_http_or_https_url("//example.com/x"));

        CHECK(valid_http_header_name("X-Custom_1"));
        CHECK(!valid_http_header_name(""));
        CHECK(!valid_http_header_name("Bad Name"));
        CHECK(!valid_http_header_name("Bad:Name"));
        CHECK(valid_http_header_value("ok value"));
        CHECK(!valid_http_header_value("x\r\nCookie: y"));
        CHECK(!valid_http_header_value(std::string("x\0y", 3)));
        CHECK(valid_http_headers({{"Accept", "*/*"}}));
        CHECK(!valid_http_headers({{"Accept", "x\ny"}}));
    }

    // ---- getproxies_from_environment / resolve_proxies ----
    // Oracle: CPython urllib.request.getproxies_environment +
    // YoutubeDL.proxies, probed 2026-12-31 (fixture env only).
    {
        auto env = getproxies_from_environment(
            {{"http_proxy", "http://a:1"}, {"https_proxy", "http://b:2"},
             {"no_proxy", "example.com,.foo.com"},
             {"all_proxy", "socks5://c:3"}, {"ftp_proxy", "http://d:4"}});
        CHECK_EQ(env.size(), size_t(5));
        CHECK_EQ(env.at("no").value_or(""), "example.com,.foo.com");
        CHECK_EQ(env.at("all").value_or(""), "socks5://c:3");
        CHECK_EQ(env.at("ftp").value_or(""), "http://d:4");
        // Uppercase works; lowercase wins over uppercase.
        auto both = getproxies_from_environment(
            {{"HTTP_PROXY", "http://upper:2"}, {"http_proxy", "http://lower:1"},
             {"NO_PROXY", "EXAMPLE.com"}});
        CHECK_EQ(both.at("http").value_or(""), "http://lower:1");
        CHECK_EQ(both.at("no").value_or(""), "EXAMPLE.com");
        // Empty values are skipped; lowercase empty removes uppercase.
        CHECK(getproxies_from_environment(
                  {{"http_proxy", ""}, {"https_proxy", ""}, {"no_proxy", ""}})
                  .empty());
        CHECK(getproxies_from_environment(
                  {{"HTTP_PROXY", "http://upper:2"}, {"http_proxy", ""}})
                  .empty());
        // CGI: REQUEST_METHOD drops uppercase HTTP_PROXY only.
        auto cgi = getproxies_from_environment(
            {{"REQUEST_METHOD", "GET"}, {"HTTP_PROXY", "http://a:1"},
             {"https_proxy", "http://b:2"}});
        CHECK(!cgi.count("http"));
        CHECK_EQ(cgi.at("https").value_or(""), "http://b:2");
        auto cgi_lower = getproxies_from_environment(
            {{"REQUEST_METHOD", "GET"}, {"http_proxy", "http://a:1"}});
        CHECK_EQ(cgi_lower.at("http").value_or(""), "http://a:1");
        // resolve: explicit param wins over env; "" -> __noproxy__.
        auto expl = resolve_proxies(std::string("socks5://h:1080"),
                                    {{"http_proxy", "http://a:1"},
                                     {"no_proxy", "example.com"}});
        CHECK_EQ(expl.size(), size_t(1));
        CHECK_EQ(expl.at("all").value_or(""), "socks5://h:1080");
        CHECK_EQ(resolve_proxies(std::string(""), {}).at("all").value_or(""),
                 "__noproxy__");
        // resolve env: http -> https compat fallback, unless https
        // is set (incl. __noproxy__ opt-out) or http is empty.
        auto fb = resolve_proxies(std::nullopt, {{"http_proxy", "http://a:1"},
                                                 {"https_proxy", ""}});
        CHECK_EQ(fb.at("https").value_or(""), "http://a:1");
        auto optout = resolve_proxies(
            std::nullopt,
            {{"http_proxy", "http://a:1"}, {"HTTPS_PROXY", "__noproxy__"}});
        CHECK_EQ(optout.at("https").value_or(""), "__noproxy__");
        CHECK(resolve_proxies(std::nullopt, {{"http_proxy", ""}}).empty());
    }

    // ---- redact_proxy_url ----
    {
        CHECK_EQ(redact_proxy_url("http://user:secret@proxy:8080"),
                 "http://user:***@proxy:8080");
        CHECK_EQ(redact_proxy_url("socks5://user:p%40ss@127.0.0.1:1080/"),
                 "socks5://user:***@127.0.0.1:1080/");
        CHECK_EQ(redact_proxy_url("user:secret@proxy:3128"),
                 "user:***@proxy:3128");
        CHECK_EQ(redact_proxy_url("http://proxy:8080"), "http://proxy:8080");
        CHECK_EQ(redact_proxy_url("127.0.0.1:3128"), "127.0.0.1:3128");
        CHECK_EQ(redact_proxy_url("__noproxy__"), "__noproxy__");
        CHECK_EQ(redact_proxy_url("example.com"), "example.com");
        // '@' in path/query is not userinfo.
        CHECK_EQ(redact_proxy_url("http://proxy:8080/a:b@c"),
                 "http://proxy:8080/a:b@c");
    }

    return test_finish("test_utils_networking");
}
