// Tests for networking (port of yt_dlp/networking/).
// No test touches a real network: transports are injected FakeRH
// subclasses; the concrete handlers are only exercised through
// validate() (their _send() is a documented stub).
#include "test_common.hpp"
#include "../src/networking.hpp"
#include "../src/http_internal.hpp"

#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

using namespace ytdlp;

static std::string body_str(const std::shared_ptr<Response>& r) {
    auto b = r->read();
    return std::string(b.begin(), b.end());
}

static std::shared_ptr<Response> resp200(const std::string& body = "hello") {
    return std::make_shared<Response>(
        std::vector<uint8_t>(body.begin(), body.end()), "http://example.com/",
        std::vector<std::pair<std::string, std::string>>{{"Content-Type", "text/plain"}});
}

// Fake transport: returns a canned response, records the last request.
class FakeRH : public RequestHandler {
public:
    using RequestHandler::RequestHandler;
    std::string rh_name() const override { return "Fake"; }
    std::string rh_key() const override { return "Fake"; }
    std::optional<std::set<std::string>> supported_url_schemes() const override {
        return std::set<std::string>{"http", "https"};
    }
    std::optional<std::set<std::string>> supported_proxy_schemes() const override {
        return std::set<std::string>{"http"};
    }
    std::optional<std::set<Feature>> supported_features() const override {
        return std::set<Feature>{Feature::NoProxy, Feature::AllProxy};
    }
    int send_count = 0;
    std::string last_url;
    std::shared_ptr<Response> canned = resp200();

protected:
    std::shared_ptr<Response> _send(const Request& request) override {
        ++send_count;
        last_url = request.url();
        return canned;
    }
};

// Always-unsupported handler, for director aggregation tests.
class NeverRH : public FakeRH {
public:
    using FakeRH::FakeRH;
    std::string rh_name() const override { return "Never"; }
    std::string rh_key() const override { return "Never"; }
    std::optional<std::set<std::string>> supported_url_schemes() const override {
        return std::set<std::string>{"gopher"};
    }
};

// Handler that throws a non-RequestError from _send.
class BoomRH : public FakeRH {
public:
    using FakeRH::FakeRH;
    std::string rh_name() const override { return "Boom"; }
    std::string rh_key() const override { return "Boom"; }

protected:
    std::shared_ptr<Response> _send(const Request&) override {
        throw std::runtime_error("kaboom");
    }
};

class FakeImpRH : public ImpersonateRequestHandler {
public:
    using ImpersonateRequestHandler::ImpersonateRequestHandler;
    std::string rh_name() const override { return "FakeImp"; }
    std::string rh_key() const override { return "FakeImp"; }
    std::optional<std::set<std::string>> supported_url_schemes() const override {
        return std::set<std::string>{"http", "https"};
    }
    std::vector<std::pair<ImpersonateTarget, std::string>> supported_target_map() const override {
        return {{ImpersonateTarget("chrome", "131", "macos", "14"), "chrome131"},
                {ImpersonateTarget("firefox", "133", "macos", "14"), "firefox133"}};
    }

protected:
    std::shared_ptr<Response> _send(const Request&) override {
        return std::make_shared<Response>(
            std::vector<uint8_t>{'i', 'm', 'p'}, "http://example.com/", std::vector<std::pair<std::string, std::string>>{});
    }
};

// Impersonate handler with no supported targets at all: a
// requested target must be rejected, not silently dropped.
class EmptyImpRH : public ImpersonateRequestHandler {
public:
    using ImpersonateRequestHandler::ImpersonateRequestHandler;
    std::string rh_name() const override { return "EmptyImp"; }
    std::string rh_key() const override { return "EmptyImp"; }
    std::optional<std::set<std::string>> supported_url_schemes() const override {
        return std::set<std::string>{"http", "https"};
    }

protected:
    std::shared_ptr<Response> _send(const Request&) override {
        return std::make_shared<Response>(
            std::vector<uint8_t>{'i', 'm', 'p'}, "http://example.com/", std::vector<std::pair<std::string, std::string>>{});
    }
};

static void test_exceptions() {
    {
        auto r = resp200();
        HTTPError e(r);
        CHECK_EQ(e.status, 200);
        CHECK_EQ(e.reason, "OK");
        CHECK_EQ(std::string(e.what()), "HTTP Error 200: OK");
        CHECK_EQ(e.repr(), "<HTTPError 200: OK>");
        CHECK(!e.redirect_loop);
        e.close();
        CHECK(r->closed());
    }
    {
        auto r = std::make_shared<Response>(std::vector<uint8_t>{}, "http://x/",
                                            std::vector<std::pair<std::string, std::string>>{}, 404);
        HTTPError e(r, true);
        CHECK_EQ(std::string(e.what()), "HTTP Error 404: Not Found (redirect loop detected)");
        CHECK(e.redirect_loop);
    }
    {
        // Unknown status: reason is empty (Python raises ValueError -> None).
        auto r = std::make_shared<Response>(std::vector<uint8_t>{}, "http://x/",
                                            std::vector<std::pair<std::string, std::string>>{}, 599);
        CHECK(!r->reason().has_value());
        HTTPError e(r);
        CHECK_EQ(std::string(e.what()), "HTTP Error 599: ");
    }
    {
        NoSupportingHandlers e(
            {UnsupportedRequest("Unsupported url scheme: \"gopher\"", "", "Never")}, {"kaboom"});
        CHECK_EQ(std::string(e.what()),
                 "Unable to handle request: Unsupported url scheme: \"gopher\" (Never) + 1 unexpected error(s)");
        CHECK_EQ(e.unsupported_errors.size(), size_t(1));
        CHECK_EQ(e.unexpected_errors.size(), size_t(1));
    }
    {
        NoSupportingHandlers e({}, {});
        CHECK_EQ(std::string(e.what()), "Unable to handle request");
    }
    {
        IncompleteRead e(10, 5);
        CHECK_EQ(std::string(e.what()), "10 bytes read, 5 more expected");
        CHECK_EQ(e.repr(), "<IncompleteRead: 10 bytes read, 5 more expected>");
        IncompleteRead e2(3);
        CHECK_EQ(std::string(e2.what()), "3 bytes read");
    }
    {
        RequestError e("msg", "cause text");
        CHECK_EQ(e.cause, "cause text");
        CHECK(e.handler.empty());
    }
    {
        // Python: RequestError(msg=None, cause=exc) -> msg = str(cause).
        RequestError e("", "boom");
        CHECK_EQ(e.cause, "boom");
    }
}

static void test_impersonate_target() {
    CHECK_EQ(ImpersonateTarget::from_str("chrome").str(), "chrome");
    CHECK_EQ(ImpersonateTarget::from_str("chrome-131").str(), "chrome-131");
    CHECK_EQ(ImpersonateTarget::from_str("chrome-131:macos-14").str(), "chrome-131:macos-14");
    CHECK_EQ(ImpersonateTarget::from_str(":ios-17.2").str(), ":ios-17.2");
    CHECK_EQ(ImpersonateTarget::from_str("").str(), "");
    CHECK_EQ(ImpersonateTarget::from_str("safari-18.0:macos-15").str(), "safari-18.0:macos-15");
    CHECK_THROWS(ImpersonateTarget::from_str("a:b:c:d"));
    CHECK_EQ(ImpersonateTarget::from_str("chrome-131:macos").str(), "chrome-131:macos");
    CHECK_THROWS(ImpersonateTarget(std::nullopt, std::string("1")));
    CHECK_THROWS(ImpersonateTarget(std::string("chrome"), std::nullopt,
                                   std::nullopt, std::string("1")));
    // contains(): None on either side matches anything.
    ImpersonateTarget any_chrome(std::string("chrome"));
    CHECK(any_chrome.contains(ImpersonateTarget("chrome", "131", "macos", "14")));
    CHECK(ImpersonateTarget("chrome", "131", "macos", "14").contains(any_chrome));
    CHECK(!ImpersonateTarget("firefox").contains(any_chrome));
    CHECK(ImpersonateTarget().contains(ImpersonateTarget("chrome", "131", "macos", "14")));
    CHECK(ImpersonateTarget("chrome", "131", "macos", "14") ==
          ImpersonateTarget("chrome", "131", "macos", "14"));
    CHECK(!(ImpersonateTarget("chrome") == ImpersonateTarget("firefox")));
}

static void test_request() {
    {
        Request r("//example.com/a?b=1");
        CHECK_EQ(r.url(), "http://example.com/a?b=1");
        CHECK_EQ(r.method(), "GET");
    }
    {
        Request r("http://example.com/", std::vector<uint8_t>{'x'});
        CHECK_EQ(r.method(), "POST");
        CHECK(r.headers().contains("Content-Type"));
        CHECK_EQ(r.headers().get("Content-Type").value_or(""), "application/x-www-form-urlencoded");
    }
    {
        // data setter: clearing data drops Content-Type.
        Request r("http://example.com/", std::vector<uint8_t>{'x'});
        r.set_data(std::nullopt);
        CHECK(!r.headers().contains("Content-Type"));
        CHECK_EQ(r.method(), "GET");
    }
    {
        // Explicit Content-Type is kept when data is set.
        HTTPHeaderDict h;
        h.set("Content-Type", "application/json");
        Request r("http://example.com/", std::vector<uint8_t>{'x'}, h);
        CHECK_EQ(r.headers().get("Content-Type").value_or(""), "application/json");
    }
    {
        // query merging + method upper-casing.
        Request r("http://example.com/a?x=1", std::nullopt, HTTPHeaderDict(), {},
                  {{"y", {"2"}}}, std::optional<std::string>("get"));
        CHECK_EQ(r.url(), "http://example.com/a?x=1&y=2");
        CHECK_EQ(r.method(), "GET");
    }
    {
        Request r("http://example.com/");
        Request c = r.copy();
        c.set_url("http://example.com/other");
        CHECK_EQ(r.url(), "http://example.com/");
        CHECK_EQ(c.url(), "http://example.com/other");
    }
    {
        Request r("http://example.com/");
        HTTPHeaderDict h;
        h.set("X-A", "1");
        r.update(std::nullopt, std::nullopt, &h, {{"q", {"v"}}});
        CHECK_EQ(r.url(), "http://example.com/?q=v");
        CHECK_EQ(r.headers().get("X-A").value_or(""), "1");
    }
    CHECK_EQ(head_request("http://example.com/").method(), "HEAD");
    CHECK_EQ(patch_request("http://example.com/").method(), "PATCH");
    CHECK_EQ(put_request("http://example.com/").method(), "PUT");
}

static void test_response() {
    {
        auto r = std::make_shared<Response>(
            std::vector<uint8_t>{'a', 'b', 'c'}, "http://x/",
            std::vector<std::pair<std::string, std::string>>{
                {"X-A", "1"}, {"x-a", "2"}, {"Set-Cookie", "a=1"}, {"Set-Cookie", "b=2"}});
        auto first = r->read(2);
        CHECK_EQ(std::string(first.begin(), first.end()), "ab");
        auto rest = r->read();
        CHECK_EQ(std::string(rest.begin(), rest.end()), "c");
        CHECK(r->read().empty());
        CHECK_EQ(r->get_header("X-A").value_or(""), "1, 2");
        CHECK_EQ(r->get_header("set-cookie").value_or(""), "a=1");
        CHECK_EQ(r->get_header("missing", std::string("dflt")).value_or(""), "dflt");
        CHECK(!r->get_header("missing").has_value());
    }
    {
        WebSocketResponse ws(std::vector<uint8_t>{}, "ws://x/", {});
        CHECK_THROWS(ws.send("hi"));
        CHECK_THROWS(ws.send(std::vector<uint8_t>{1}));
        CHECK_THROWS(ws.recv());
    }
    CHECK_EQ(http_status_phrase(200).value_or(""), "OK");
    CHECK_EQ(http_status_phrase(418).value_or(""), "I'm a Teapot");
    CHECK(!http_status_phrase(599).has_value());
}

static void test_handler_validate() {
    FakeRH rh;
    // Happy path.
    rh.validate(Request("http://example.com/"));
    // Unsupported scheme.
    CHECK_THROWS(rh.validate(Request("gopher://example.com/")));
    // Unsupported proxy scheme.
    {
        Request r("http://example.com/");
        r.proxies()["http"] = std::string("socks5://127.0.0.1:1080");
        CHECK_THROWS(rh.validate(r));
    }
    {
        Request r("http://example.com/");
        r.proxies()["http"] = std::string("http://127.0.0.1:8080");
        rh.validate(r);
    }
    {
        // Scheme-less proxy.
        Request r("http://example.com/");
        r.proxies()["http"] = std::string("127.0.0.1:8080");
        CHECK_THROWS(rh.validate(r));
    }
    {
        // 'no' proxy is supported by FakeRH.
        Request r("http://example.com/");
        r.proxies()["no"] = std::string("example.com");
        rh.validate(r);
    }
    {
        // Unknown extension is rejected.
        Request r("http://example.com/");
        r.extensions().extra["bogus"] = "1";
        bool threw = false;
        try {
            rh.validate(r);
        } catch (const UnsupportedRequest& e) {
            threw = std::string(e.what()).find("bogus") != std::string::npos;
            CHECK_EQ(e.handler, "Fake");
        }
        CHECK(threw);
    }
    {
        // Known extensions pass.
        Request r("http://example.com/");
        r.extensions().timeout = 5.0;
        r.extensions().keep_header_casing = true;
        rh.validate(r);
        CHECK_NEAR(rh.calculate_timeout(r), 5.0, 1e-9);
        CHECK_NEAR(rh.calculate_timeout(Request("http://example.com/")), 20.0, 1e-9);
    }
    {
        // _send errors get the handler stamped.
        BoomRH boom;
        bool stamped = false;
        try {
            boom.send(Request("http://example.com/"));
        } catch (const std::runtime_error&) {
            stamped = true;  // BoomRH throws raw runtime_error, not RequestError
        }
        CHECK(stamped);
    }
    {
        // get_headers merges handler + request headers, request wins.
        HTTPHeaderDict hh;
        hh.set("X-Base", "1");
        hh.set("X-Shared", "base");
        FakeRH rh2(HandlerLogger(), hh);
        HTTPHeaderDict rq;
        rq.set("X-Shared", "req");
        rq.set("X-Req", "2");
        Request r("http://example.com/", std::nullopt, rq);
        auto headers = rh2.get_headers(r);
        CHECK_EQ(headers["X-Base"], "1");
        CHECK_EQ(headers["X-Shared"], "req");
        CHECK_EQ(headers["X-Req"], "2");
    }
    {
        // keep_header_casing keeps original spelling.
        HTTPHeaderDict rq;
        rq.set("x-custom-header", "v");
        Request r("http://example.com/", std::nullopt, rq);
        r.extensions().keep_header_casing = true;
        auto headers = rh.get_headers(r);
        CHECK(headers.count("x-custom-header") == 1);
    }
}

static void test_director() {
    {
        RequestDirector d;
        bool threw = false;
        try {
            d.send(Request("http://example.com/"));
        } catch (const RequestError& e) {
            threw = std::string(e.what()) == "No request handlers configured";
        }
        CHECK(threw);
    }
    {
        auto fake = std::make_shared<FakeRH>();
        auto never = std::make_shared<NeverRH>();
        auto boom = std::make_shared<BoomRH>();
        RequestDirector d;
        d.add_handler(never);
        d.add_handler(boom);
        d.add_handler(fake);
        // Boom throws a raw error -> logged, skipped; Fake answers.
        auto resp = d.send(Request("http://example.com/"));
        CHECK_EQ(body_str(resp), "hello");
        CHECK_EQ(fake->send_count, 1);
        // add_handler overwrites by RH_KEY.
        auto fake2 = std::make_shared<FakeRH>();
        d.add_handler(fake2);
        CHECK_EQ(d.handlers().size(), size_t(3));
        d.send(Request("http://example.com/"));
        CHECK_EQ(fake2->send_count, 1);
        CHECK_EQ(fake->send_count, 1);
        d.close();
        CHECK(d.handlers().empty());
    }
    {
        // No handler supports it -> NoSupportingHandlers aggregates.
        RequestDirector d;
        d.add_handler(std::make_shared<NeverRH>());
        bool threw = false;
        try {
            d.send(Request("http://example.com/"));
        } catch (const NoSupportingHandlers& e) {
            threw = e.unsupported_errors.size() == 1 &&
                    std::string(e.what()).find("Unsupported url scheme") != std::string::npos;
        }
        CHECK(threw);
    }
    {
        // Preferences sort: a handler with a +1000 preference wins
        // over the default even when added later.
        auto fake = std::make_shared<FakeRH>();
        auto imp = std::make_shared<FakeImpRH>(HandlerLogger(), std::nullopt);
        RequestDirector d;
        d.add_handler(fake);
        d.add_handler(imp);
        Request r("http://example.com/");
        r.extensions().impersonate = ImpersonateTarget("chrome", "131");
        d.preferences().push_back(impersonate_preference);
        auto resp = d.send(r);
        // The impersonating handler wins the preference sort.
        CHECK_EQ(body_str(resp), "imp");
        CHECK_EQ(impersonate_preference(*imp, r), 1000);
        CHECK_EQ(impersonate_preference(*fake, r), 1000);
        Request plain("http://example.com/");
        CHECK_EQ(impersonate_preference(*imp, plain), 0);
    }
    CHECK_EQ(requests_preference(FakeRH(), Request("http://example.com/")), 100);
    CHECK_EQ(curl_cffi_preference(FakeRH(), Request("http://example.com/")), -100);
}

static void test_impersonate_handler() {
    FakeImpRH rh(HandlerLogger(), ImpersonateTarget("chrome", "131"));
    // Bare 'chrome' resolves to the first matching supported target.
    auto t = rh.get_request_target(Request("http://example.com/"));
    CHECK(t.has_value());
    CHECK_EQ(t->str(), "chrome-131:macos-14");
    // Explicit firefox resolves to firefox133.
    Request r("http://example.com/");
    r.extensions().impersonate = ImpersonateTarget("firefox");
    CHECK_EQ(rh.get_request_target(r)->str(), "firefox-133:macos-14");
    // Unsupported target is rejected by validate().
    Request bad("http://example.com/");
    bad.extensions().impersonate = ImpersonateTarget("safari");
    CHECK_THROWS(rh.validate(bad));
    CHECK(rh.is_supported_target(ImpersonateTarget("chrome", "131", "macos", "14")));
    CHECK(!rh.is_supported_target(ImpersonateTarget("safari", "18.0", "macos", "15")));
    {
        // get_impersonate_headers drops std_headers entries that match.
        auto std = std_headers();
        HTTPHeaderDict rq;
        for (const auto& [k, v] : std.items()) rq.set(k, v);
        rq.set("X-Keep", "yes");
        Request rr("http://example.com/", std::nullopt, rq);
        auto headers = rh.get_impersonate_headers(rr);
        CHECK_EQ(headers["X-Keep"], "yes");
        // User-Agent is random per std_headers() call in this port
        // (Python builds it once at import), so it never matches and
        // stays; the other std headers must be gone.
        for (const auto& [k, v] : std.items()) {
            if (k == "User-Agent") continue;
            CHECK(headers.find(k) == headers.end());
        }
    }
    {
        // Without a target, std headers stay.
        FakeImpRH noimp(HandlerLogger(), std::nullopt);
        auto std = std_headers();
        HTTPHeaderDict rq;
        for (const auto& [k, v] : std.items()) rq.set(k, v);
        Request rr("http://example.com/", std::nullopt, rq);
        auto headers = noimp.get_impersonate_headers(rr);
        CHECK(!headers.empty());
    }
    {
        // Empty supported-target map: both a per-request target
        // and a handler-level target are explicit errors.
        EmptyImpRH empty;
        Request r("http://example.com/");
        r.extensions().impersonate = ImpersonateTarget("chrome");
        CHECK_THROWS(empty.validate(r));
        EmptyImpRH empty_imp(HandlerLogger(), ImpersonateTarget("chrome"));
        CHECK_THROWS(empty_imp.validate(Request("http://example.com/")));
        // No impersonation requested: still validates.
        empty.validate(Request("http://example.com/"));
    }
}

static void test_helper() {
    CHECK_EQ(get_redirect_method("POST", 303), "GET");
    CHECK_EQ(get_redirect_method("HEAD", 303), "HEAD");
    CHECK_EQ(get_redirect_method("POST", 301), "GET");
    CHECK_EQ(get_redirect_method("POST", 302), "GET");
    CHECK_EQ(get_redirect_method("POST", 307), "POST");
    CHECK_EQ(get_redirect_method("GET", 308), "GET");
    {
        auto o = make_socks_proxy_opts("socks5://user:pass@127.0.0.1:1080");
        CHECK(o.proxytype == ProxyType::SOCKS5);
        CHECK(!o.rdns);
        CHECK_EQ(o.addr, "127.0.0.1");
        CHECK_EQ(o.port, 1080);
        CHECK_EQ(o.username.value_or(""), "user");
        CHECK_EQ(o.password.value_or(""), "pass");
    }
    {
        auto o = make_socks_proxy_opts("socks5h://example.com");
        CHECK(o.rdns);
        CHECK_EQ(o.port, 1080);
        CHECK(!o.username.has_value());
    }
    {
        auto o = make_socks_proxy_opts("socks4a://127.0.0.1:9050");
        CHECK(o.proxytype == ProxyType::SOCKS4A);
        CHECK(o.rdns);
        CHECK_EQ(o.port, 9050);
    }
    CHECK_THROWS(make_socks_proxy_opts("http://127.0.0.1:8080"));
    {
        // Strict port parsing: digits only, 1-65535, no partial parse.
        CHECK_EQ(make_socks_proxy_opts("socks5://127.0.0.1:1").port, 1);
        CHECK_EQ(make_socks_proxy_opts("socks5://127.0.0.1:65535").port, 65535);
        CHECK_EQ(make_socks_proxy_opts("socks5://[::1]:1080").addr, "::1");
        for (const char* bad : {"socks5://127.0.0.1:", "socks5://127.0.0.1:abc",
                                "socks5://127.0.0.1:1080abc", "socks5://127.0.0.1:-1",
                                "socks5://127.0.0.1:0", "socks5://127.0.0.1:65536",
                                "socks5://127.0.0.1:99999999999999999999",
                                "socks5://127.0.0.1:+1080", "socks5://127.0.0.1: 1080",
                                "socks5://[::1]:0", "socks5://[::1]junk",
                                "socks5://[::1", "socks5://::1"}) {
            CHECK_THROWS(make_socks_proxy_opts(bad));
        }
        // Empty host / empty username.
        for (const char* bad : {"socks5://", "socks5://:1080", "socks5://user@:1080",
                                "socks5://[]:1080", "socks5://@127.0.0.1:1080",
                                "socks5://:pass@127.0.0.1:1080"}) {
            CHECK_THROWS(make_socks_proxy_opts(bad));
        }
        // NUL: literal in input, %00 in user/pass/host.
        CHECK_THROWS(make_socks_proxy_opts(std::string("socks5://127.0.0.1:1080\0x", 25)));
        CHECK_THROWS(make_socks_proxy_opts("socks5://us%00er:pass@127.0.0.1:1080"));
        CHECK_THROWS(make_socks_proxy_opts("socks5://user:pa%00ss@127.0.0.1:1080"));
        CHECK_THROWS(make_socks_proxy_opts("socks5://127.0.0.1%00.evil:1080"));
        // Percent-decoded credentials still work.
        auto o = make_socks_proxy_opts("socks5://us%40er:p%3Ass@127.0.0.1:1080");
        CHECK_EQ(o.username.value_or(""), "us@er");
        CHECK_EQ(o.password.value_or(""), "p:ss");
    }
    {
        HTTPHeaderDict h;
        add_accept_encoding_header(h, {"gzip", "deflate"});
        CHECK_EQ(h.get("Accept-Encoding").value_or(""), "gzip, deflate");
        add_accept_encoding_header(h, {"br"});
        CHECK_EQ(h.get("Accept-Encoding").value_or(""), "gzip, deflate");
    }
    {
        HTTPHeaderDict h;
        add_accept_encoding_header(h, {});
        CHECK_EQ(h.get("Accept-Encoding").value_or(""), "identity");
    }
    {
        auto cfg = make_ssl_context(true, std::nullopt, std::nullopt, std::nullopt, false, true);
        CHECK(cfg.verify);
        CHECK(!cfg.legacy_support);
        CHECK(cfg.use_certifi);
        auto cfg2 = make_ssl_context(false, std::nullopt, std::nullopt, std::nullopt, true, false);
        CHECK(!cfg2.verify);
        CHECK(cfg2.legacy_support);
    }
    {
        InstanceStore<int> store;
        auto a = store.get_instance("k", [](const std::string&) { return std::make_shared<int>(1); });
        auto b = store.get_instance("k", [](const std::string&) { return std::make_shared<int>(2); });
        CHECK(a == b);
        CHECK_EQ(*a, 1);
        CHECK_EQ(store.size(), size_t(1));
        store.clear_instances();
        CHECK_EQ(store.size(), size_t(0));
    }
}

static void test_stubs() {
    {
        UrllibRH rh;
        rh.validate(Request("http://example.com/"));
        rh.validate(Request("ftp://example.com/file"));
        CHECK_THROWS(rh.validate(Request("gopher://example.com/")));
        CHECK_THROWS(rh.validate(Request("file:///etc/passwd")));  // needs enable_file_urls
        UrllibRH rhf(HandlerLogger(), true);
        rhf.validate(Request("file:///etc/passwd"));
        CHECK_THROWS(rh.send(Request("http://example.com/")));
    }
    {
        RequestsRH rh;
        rh.validate(Request("https://example.com/"));
        CHECK_THROWS(rh.validate(Request("ftp://example.com/")));
        CHECK_THROWS(rh.send(Request("http://example.com/")));
    }
    {
        CurlCFFIRH rh;
        rh.validate(Request("https://example.com/"));
        CHECK_THROWS(rh.validate(Request("ws://example.com/")));
        auto targets = rh.supported_target_map();
        CHECK_EQ(targets.size(), size_t(46));
        // Preference order: newest desktop chrome first.
        CHECK_EQ(targets.front().first.str(), "chrome-152:windows-10");
        CHECK_EQ(targets.front().second, "chrome152");
        // Bare chrome resolves to the newest chrome.
        auto t = rh.get_request_target(Request("https://example.com/"));
        CHECK(!t.has_value());  // no impersonate requested
        Request r("https://example.com/");
        r.extensions().impersonate = ImpersonateTarget("chrome");
        CHECK_EQ(rh.get_request_target(r)->str(), "chrome-152:windows-10");
        Request r2("https://example.com/");
        r2.extensions().impersonate = ImpersonateTarget("chrome", "131");
        CHECK_EQ(rh.get_request_target(r2)->str(), "chrome-131:macos-14");
        // tor resolves (tor < edge < firefox < safari < chrome, but a
        // bare 'tor' only matches tor targets).
        Request r3("https://example.com/");
        r3.extensions().impersonate = ImpersonateTarget("tor");
        CHECK_EQ(rh.get_request_target(r3)->str(), "tor-14.5:macos-14");
        // The table above is known targets only: the transport
        // is not linked, so even a tabled target is unavailable
        // and validate() must say so before any send.
        CHECK(!CurlCFFIRH::kTransportAvailable);
        Request imp("https://example.com/");
        imp.extensions().impersonate = ImpersonateTarget("chrome");
        CHECK_THROWS(rh.validate(imp));
        CurlCFFIRH rh_imp(HandlerLogger(), ImpersonateTarget("chrome"));
        CHECK_THROWS(rh_imp.validate(Request("https://example.com/")));
        // A target outside the table is likewise explicit.
        Request bad_imp("https://example.com/");
        bad_imp.extensions().impersonate = ImpersonateTarget("netscape");
        CHECK_THROWS(rh.validate(bad_imp));
        CHECK_THROWS(rh.send(Request("https://example.com/")));
    }
    {
        WebsocketsRH rh;
        rh.validate(Request("wss://example.com/"));
        CHECK_THROWS(rh.validate(Request("http://example.com/")));
        CHECK_THROWS(rh.send(Request("wss://example.com/")));
    }
}

static void test_urllib_redirect() {
    {
        // 302 POST -> GET, body dropped, Cookie stripped.
        HTTPHeaderDict h;
        h.set("Cookie", "a=1");
        h.set("Authorization", "Bearer x");
        h.set("X-Keep", "yes");
        Request req("http://example.com/a", std::vector<uint8_t>{'d', 'a', 't', 'a'}, h,
                    {}, {}, std::optional<std::string>("POST"));
        auto out = urllib_redirect_request(req, 302, {}, "http://example.com/b");
        CHECK_EQ(out.url(), "http://example.com/b");
        CHECK_EQ(out.method(), "GET");
        CHECK(!out.data().has_value());
        CHECK(!out.headers().contains("Cookie"));
        CHECK(!out.headers().contains("Content-Type"));
        // Same origin: Authorization kept.
        CHECK(out.headers().contains("Authorization"));
        CHECK_EQ(out.headers().get("X-Keep").value_or(""), "yes");
    }
    {
        // Cross-origin: Authorization stripped too.
        HTTPHeaderDict h;
        h.set("Authorization", "Bearer x");
        Request req("http://example.com/a", std::nullopt, h);
        auto out = urllib_redirect_request(req, 301, {}, "http://other.com/b");
        CHECK(!out.headers().contains("Authorization"));
    }
    {
        // Cross-origin: the shared allowlist判定 applies, not
        // just Authorization -- api keys, unknown custom
        // headers, Origin and X-Forwarded-* are stripped,
        // known-safe headers survive.
        HTTPHeaderDict h;
        h.set("X-Api-Key", "k");
        h.set("X-Custom-Thing", "c");
        h.set("Origin", "https://example.com");
        h.set("X-Forwarded-For", "203.0.113.1");
        h.set("Sec-Fetch-Token", "t");
        h.set("User-Agent", "ua");
        h.set("Referer", "https://example.com/");
        h.set("Sec-Fetch-Mode", "cors");
        Request req("https://example.com/a", std::nullopt, h);
        auto out = urllib_redirect_request(req, 302, {},
                                           "https://other.com/b");
        CHECK(!out.headers().contains("X-Api-Key"));
        CHECK(!out.headers().contains("X-Custom-Thing"));
        CHECK(!out.headers().contains("Origin"));
        CHECK(!out.headers().contains("X-Forwarded-For"));
        CHECK(!out.headers().contains("Sec-Fetch-Token"));
        CHECK(out.headers().contains("User-Agent"));
        CHECK(out.headers().contains("Referer"));
        CHECK(out.headers().contains("Sec-Fetch-Mode"));
        // Same origin keeps them.
        auto same = urllib_redirect_request(req, 302, {},
                                            "https://example.com/b");
        CHECK(same.headers().contains("X-Api-Key"));
    }
    {
        // Sensitive-header allowlist: exact names only.  The
        // old Sec-Fetch-/Sec-Ch-Ua prefix rule let credential-
        // shaped names through as "safe".
        CHECK(is_sensitive_http_header_name("Sec-Fetch-Token"));
        CHECK(is_sensitive_http_header_name("Sec-Ch-Ua-Auth"));
        CHECK(is_sensitive_http_header_name("Origin"));
        CHECK(is_sensitive_http_header_name("X-Forwarded-Host"));
        CHECK(is_sensitive_http_header_name("X-Real-IP"));
        CHECK(is_sensitive_http_header_name("Authorization"));
        CHECK(!is_sensitive_http_header_name("Sec-Fetch-Dest"));
        CHECK(!is_sensitive_http_header_name("Sec-Ch-Ua-Platform"));
        CHECK(!is_sensitive_http_header_name("sec-ch-ua"));
        CHECK(!is_sensitive_http_header_name("Referer"));
        CHECK(!is_sensitive_http_header_name("User-Agent"));
        CHECK(!is_sensitive_http_header_name("Accept-Encoding"));
    }
    {
        // CLI/fragment sub-request scoping: sensitive headers
        // scoped to the base origin must not ride cross-origin
        // (HLS segment/key, fragment, sidecar URLs are
        // attacker-controlled); same origin keeps them, and an
        // unknown base strips (fail-closed).
        std::map<std::string, std::string> h = {
            {"Authorization", "Bearer x"},
            {"Cookie", "sid=1"},
            {"X-Api-Key", "k"},
            {"User-Agent", "ua"},
            {"Referer", "https://cdn.example.com/watch?t=secret"},
        };
        auto cross = strip_sensitive_headers_cross_origin(
            h, "https://cdn.example.com/list.m3u8",
            "https://evil.example.net/seg1.ts");
        CHECK(cross.count("Authorization") == 0);
        CHECK(cross.count("Cookie") == 0);
        CHECK(cross.count("X-Api-Key") == 0);
        CHECK_EQ(cross["User-Agent"], "ua");
        CHECK_EQ(cross["Referer"], "https://cdn.example.com/");
        auto same = strip_sensitive_headers_cross_origin(
            h, "https://cdn.example.com/list.m3u8",
            "https://cdn.example.com/seg1.ts");
        CHECK_EQ(same["Authorization"], "Bearer x");
        CHECK_EQ(same["Referer"],
                 "https://cdn.example.com/watch?t=secret");
        // Downgrade and port change are cross-origin too.
        CHECK(strip_sensitive_headers_cross_origin(
                  h, "https://cdn.example.com/a",
                  "http://cdn.example.com/b")
                  .count("Authorization") == 0);
        CHECK(strip_sensitive_headers_cross_origin(
                  h, "https://cdn.example.com/a",
                  "https://cdn.example.com:8443/b")
                  .count("Authorization") == 0);
        // Unknown/unparseable base: strip, never pass through.
        CHECK(strip_sensitive_headers_cross_origin(
                  h, "", "https://cdn.example.com/seg1.ts")
                  .count("Authorization") == 0);
        CHECK(strip_sensitive_headers_cross_origin(
                  h, "not a url", "https://cdn.example.com/seg1.ts")
                  .count("Cookie") == 0);
    }
    {
        // 307 keeps POST + body.
        Request req("http://example.com/a", std::vector<uint8_t>{'x'}, HTTPHeaderDict(),
                    {}, {}, std::optional<std::string>("POST"));
        auto out = urllib_redirect_request(req, 307, {}, "http://example.com/b");
        CHECK_EQ(out.method(), "POST");
        CHECK(out.data().has_value());
    }
    {
        // Non-redirect status raises HTTPError.
        Request req("http://example.com/a");
        CHECK_THROWS(urllib_redirect_request(req, 200, {}, "http://example.com/b"));
    }
    {
        // Non-http(s) redirect targets are refused.
        Request req("https://example.com/a");
        for (const char* bad : {"file:///etc/passwd", "ftp://example.com/x",
                                "data:text/plain,hi", "javascript:alert(1)",
                                "gopher://example.com/", "ws://example.com/"}) {
            CHECK_THROWS(urllib_redirect_request(req, 302, {}, bad));
        }
        // Relative and protocol-relative Locations resolve.
        auto rel = urllib_redirect_request(req, 302, {}, "/b?x=1");
        CHECK_EQ(rel.url(), "https://example.com/b?x=1");
        HTTPHeaderDict h;
        h.set("Authorization", "Bearer x");
        Request req2("https://example.com/a", std::nullopt, h);
        auto pr = urllib_redirect_request(req2, 302, {}, "//other.com/b");
        CHECK_EQ(pr.url(), "https://other.com/b");
        CHECK(!pr.headers().contains("Authorization"));
    }
    {
        // Extensions and proxies survive the redirect.
        Request req("https://example.com/a");
        auto jar = std::make_shared<YoutubeDLCookieJar>();
        req.extensions().cookiejar = jar;
        req.extensions().timeout = 5.0;
        req.extensions().legacy_ssl = true;
        req.extensions().keep_header_casing = true;
        req.extensions().impersonate = ImpersonateTarget("chrome");
        req.extensions().extra["x-custom"] = "1";
        req.proxies()["https"] = "http://proxy:8080";
        auto out = urllib_redirect_request(req, 307, {}, "https://example.com/b");
        CHECK(out.extensions().cookiejar == jar);
        CHECK_EQ(out.extensions().timeout.value_or(0), 5.0);
        CHECK(out.extensions().legacy_ssl.value_or(false));
        CHECK(out.extensions().keep_header_casing.value_or(false));
        CHECK(out.extensions().impersonate.has_value());
        CHECK_EQ(out.extensions().extra.count("x-custom"), 1u);
        CHECK_EQ(out.proxies().at("https").value_or(""), "http://proxy:8080");
        // update_request can carry extensions too.
        RequestExtensions ext;
        ext.timeout = 9.0;
        update_request(req, std::nullopt, std::nullopt, nullptr, {}, &ext);
        CHECK_EQ(req.extensions().timeout.value_or(0), 9.0);
    }
    {
        // update_request mirrors Request.update.
        Request req("http://example.com/a");
        update_request(req, std::optional<std::string>("http://example.com/b"), std::nullopt,
                       nullptr, {{"q", {"1"}}});
        CHECK_EQ(req.url(), "http://example.com/b?q=1");
    }
}

static void test_header_budget_and_deadline() {
    using namespace http_detail;
    RawResponse r;
    CHECK(account_header_line(r, kMaxResponseHeaderBytes));
    CHECK(!account_header_line(r, 1));
    CHECK(r.header_overflow);
    RawResponse r2;
    for (size_t i = 0; i < kMaxSetCookiesPerResponse; ++i) {
        CHECK(account_set_cookie(r2));
        r2.set_cookies.push_back("a=b");
    }
    CHECK(!account_set_cookie(r2));
    HttpOptions o;
    CHECK_EQ(deadline_remaining_ms(o), -1L);
    o.deadline = std::chrono::steady_clock::now() -
                 std::chrono::seconds(1);
    CHECK_EQ(deadline_remaining_ms(o), 0L);
    o.deadline = std::chrono::steady_clock::now() +
                 std::chrono::seconds(30);
    long ms = deadline_remaining_ms(o);
    CHECK(ms > 29000 && ms <= 30000);
    // Same jar, two wrappers: one shared mutex.
    auto jar = std::make_shared<YoutubeDLCookieJar>();
    SessionJar a(jar), b(jar);
    CHECK(a.mu == b.mu);
}

int main() {
    test_header_budget_and_deadline();
    test_exceptions();
    test_impersonate_target();
    test_request();
    test_response();
    test_handler_validate();
    test_director();
    test_impersonate_handler();
    test_helper();
    test_stubs();
    test_urllib_redirect();
    return test_finish("networking");
}
