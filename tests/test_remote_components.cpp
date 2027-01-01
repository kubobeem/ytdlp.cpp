// Tests for src/remote_components.cpp (--remote-components
// consumer).  Fixture-only: the fetcher is injected, no test
// touches the network.  Expected strings/URLs/hashes are pinned
// from upstream yt-dlp 2026.12.12 (options.py,
// YoutubeDL._clean_remote_components, jsc/_builtin/ejs.py,
// jsc/_builtin/vendor/_info.py).
#include "test_common.hpp"

#include <filesystem>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

#include "cache.hpp"
#ifndef YTDLP_CPP_TEST_NO_CLI
#include "cli.hpp"
#endif
#include "infodict.hpp"
#include "remote_components.hpp"

using namespace ytdlp;

namespace {

std::string mk_tmpdir() {
    std::error_code ec;
    auto dir = std::filesystem::temp_directory_path(ec) /
               "ytdlp-cpp-test-remote-components";
    std::filesystem::remove_all(dir, ec);
    std::filesystem::create_directories(dir, ec);
    return dir.string();
}

// Fixture pins: hash of the fixture script, so the verification
// path runs for real without the genuine EJS release assets.
EjsPins fixture_pins(const std::string& lib, const std::string& core) {
    return EjsPins{"0.9.0", sha3_512_hex(lib), sha3_512_hex(core)};
}

}  // namespace

int main() {
    // ---- clean_remote_components (upstream _clean_*) ----
    {
        auto c = clean_remote_components({});
        CHECK(c.kept.empty() && c.warning.empty());
    }
    {
        auto c = clean_remote_components({"ejs:github", "ejs:npm"});
        CHECK(c.kept.size() == 2 && c.warning.empty());
    }
    {
        // De-duplicated, stripped, first-seen order.
        auto c = clean_remote_components(
            {" ejs:npm ", "ejs:github", "ejs:npm", ""});
        CHECK(c.kept.size() == 2 && c.kept[0] == "ejs:npm" &&
              c.kept[1] == "ejs:github" && c.warning.empty());
    }
    {
        // Unsupported: dropped with the upstream warning text.
        // Matching is case-sensitive (no lowercasing upstream).
        auto c = clean_remote_components(
            {"ejs:github", "bogus", "EJS:GITHUB", "bogus"});
        CHECK(c.kept.size() == 1 && c.kept[0] == "ejs:github");
        CHECK_EQ(c.warning,
                 std::string("Ignoring unsupported remote "
                             "component(s): bogus, EJS:GITHUB. "
                             "Supported remote components: "
                             "ejs:github, ejs:npm."));
    }
    // ---- explicit error for the unverifiable path ----
    CHECK(remote_components_unsupported_error({}).empty());
    CHECK(remote_components_unsupported_error({"ejs:github"}).empty());
    CHECK(remote_components_unsupported_error({"ejs:npm"})
              .find("ejs:npm is not supported") != std::string::npos);
    CHECK(remote_components_unsupported_error({"ejs:github", "ejs:npm"})
              .find("SHA3-512") != std::string::npos);

    // ---- pins / hash / URL ----
    {
        EjsPins pins = ejs_default_pins();
        CHECK_EQ(pins.version, std::string("0.9.0"));
        CHECK(pins.lib_min_sha3_512.size() == 128);
        CHECK(pins.core_min_sha3_512.size() == 128);
        CHECK(pins.lib_min_sha3_512 != pins.core_min_sha3_512);
        // hashlib.sha3_512(b"abc").hexdigest()
        CHECK_EQ(sha3_512_hex("abc"),
                 std::string("b751850b1a57168a5693cd924b6b096e08f621827"
                             "444f70d884f5d0240d2712e10e116e9192af3c91"
                             "a7ec57647e3934057340b4cf408d5a56592f827"
                             "4eec53f0"));
        CHECK_EQ(ejs_github_url(EjsScriptType::Lib, pins.version),
                 std::string("https://github.com/yt-dlp/ejs/releases/"
                             "download/0.9.0/yt.solver.lib.min.js"));
        CHECK_EQ(ejs_github_url(EjsScriptType::Core, pins.version),
                 std::string("https://github.com/yt-dlp/ejs/releases/"
                             "download/0.9.0/yt.solver.core.min.js"));
    }

    const std::string lib_code = "var lib = {};";
    const std::string core_code = "var jsc = {};";
    const EjsPins pins = fixture_pins(lib_code, core_code);
    const std::string dir = mk_tmpdir();
    CHECK(!dir.empty());

    // ---- not allowed: skipped, fetcher never called ----
    {
        int calls = 0;
        auto fetch = [&](const std::string&)
            -> std::optional<std::string> {
            ++calls;
            return lib_code;
        };
        Cache cache(CacheConfig{dir, true});
        auto r = load_ejs_script(EjsScriptType::Lib, {}, fetch, &cache,
                                 pins);
        CHECK(r.skipped && !r.code && calls == 0);
        CHECK(r.error.find("--remote-components ejs:github") !=
              std::string::npos);
        // ejs:npm alone does not unlock the github fetch either.
        r = load_ejs_script(EjsScriptType::Lib, {"ejs:npm"}, fetch,
                            &cache, pins);
        CHECK(r.skipped && calls == 0);
    }
    // ---- allowed: fetch, verify, cache; then cache hit ----
    {
        int calls = 0;
        std::string seen_url;
        auto fetch = [&](const std::string& url)
            -> std::optional<std::string> {
            ++calls;
            seen_url = url;
            return lib_code;
        };
        Cache cache(CacheConfig{dir, true});
        auto r = load_ejs_script(EjsScriptType::Lib, {"ejs:github"},
                                 fetch, &cache, pins);
        CHECK(r.code && *r.code == lib_code && r.source == "web" &&
              calls == 1);
        CHECK_EQ(seen_url, ejs_github_url(EjsScriptType::Lib, "0.9.0"));
        // Second load: verified cache copy, no fetch, and usable
        // even without the allowance (upstream cache-before-web).
        r = load_ejs_script(EjsScriptType::Lib, {}, fetch, &cache, pins);
        CHECK(r.code && *r.code == lib_code && r.source == "cache" &&
              calls == 1);
    }
    // ---- hash mismatch: explicit error, never cached ----
    {
        auto fetch = [](const std::string&)
            -> std::optional<std::string> { return "evil();"; };
        Cache cache(CacheConfig{dir, true});
        auto r = load_ejs_script(EjsScriptType::Core, {"ejs:github"},
                                 fetch, &cache, pins);
        CHECK(!r.code && !r.skipped);
        CHECK(r.error.find("hash mismatch") != std::string::npos);
        CHECK(!cache.load("challenge-solver", "core").has_value());
    }
    // ---- fetch failure / empty / oversized: explicit errors ----
    {
        Cache cache(CacheConfig{dir, true});
        auto fail = [](const std::string&)
            -> std::optional<std::string> { return std::nullopt; };
        auto r = load_ejs_script(EjsScriptType::Core, {"ejs:github"},
                                 fail, &cache, pins);
        CHECK(!r.code && r.error.find("failed to download") !=
                             std::string::npos);
        auto empty = [](const std::string&)
            -> std::optional<std::string> { return std::string(); };
        r = load_ejs_script(EjsScriptType::Core, {"ejs:github"}, empty,
                            &cache, pins);
        CHECK(!r.code && !r.error.empty());
        std::string huge(17u << 20, 'x');
        auto big = [&](const std::string&)
            -> std::optional<std::string> { return huge; };
        r = load_ejs_script(EjsScriptType::Core, {"ejs:github"}, big,
                            &cache, pins);
        CHECK(!r.code && r.error.find("too large") != std::string::npos);
    }
    // ---- poisoned / outdated cache: evicted, web source tried ----
    {
        Cache cache(CacheConfig{dir, true});
        Value entry = Value::object({});
        entry.set("version", Value("0.9.0"));
        entry.set("variant", Value("minified"));
        entry.set("code", Value("evil();"));
        cache.store("challenge-solver", "core", entry.dump());
        int calls = 0;
        auto fetch = [&](const std::string&)
            -> std::optional<std::string> {
            ++calls;
            return core_code;
        };
        auto r = load_ejs_script(EjsScriptType::Core, {"ejs:github"},
                                 fetch, &cache, pins);
        CHECK(r.code && *r.code == core_code && r.source == "web" &&
              calls == 1);
        // Outdated version (major.minor mismatch): same eviction.
        entry.set("version", Value("0.8.9"));
        entry.set("code", Value(core_code));
        cache.store("challenge-solver", "core", entry.dump());
        r = load_ejs_script(EjsScriptType::Core, {"ejs:github"}, fetch,
                            &cache, pins);
        CHECK(r.code && r.source == "web" && calls == 2);
        // Matching patch version is accepted from cache (upstream:
        // "matching patch version is expected to have same hash").
        entry.set("version", Value("0.9.7"));
        cache.store("challenge-solver", "core", entry.dump());
        r = load_ejs_script(EjsScriptType::Core, {}, fetch, &cache, pins);
        CHECK(r.code && r.source == "cache" && calls == 2);
    }
    // ---- no cache configured: web only ----
    {
        auto fetch = [&](const std::string&)
            -> std::optional<std::string> { return lib_code; };
        auto r = load_ejs_script(EjsScriptType::Lib, {"ejs:github"},
                                 fetch, nullptr, pins);
        CHECK(r.code && r.source == "web");
    }

    // ---- build_ejs_stdin / parse_ejs_stdout ----
    {
        std::string program = build_ejs_stdin(
            lib_code, core_code, "PLAYER", {"sigA"}, {"nA", "nB"});
        CHECK(program.find(lib_code) == 0);
        CHECK(program.find("function require(name)") !=
              std::string::npos);
        CHECK(program.find(core_code) != std::string::npos);
        CHECK(program.find("jsc.default(") != std::string::npos);
        CHECK(program.find("\"player\":\"PLAYER\"") !=
              std::string::npos);
        CHECK(program.find("\"type\":\"sig\"") != std::string::npos);
        CHECK(program.find("\"type\":\"n\"") != std::string::npos);

        auto out = parse_ejs_stdout(
            R"({"type":"result","responses":[)"
            R"({"type":"result","data":{"sigA":"solvedSig","x":"y"}},)"
            R"({"type":"result","data":{"nA":"solvedN","nB":""}}]})",
            {"sigA"}, {"nA", "nB"});
        CHECK(out.error.empty());
        CHECK(out.sig.size() == 1 && out.sig["sigA"] == "solvedSig");
        // Empty results and unrequested challenges are dropped.
        CHECK(out.n.size() == 1 && out.n["nA"] == "solvedN");

        // Per-response error drops only that request type.
        out = parse_ejs_stdout(
            R"({"type":"result","responses":[)"
            R"({"type":"error","error":"boom"},)"
            R"({"type":"result","data":{"nA":"solvedN"}}]})",
            {"sigA"}, {"nA"});
        CHECK(out.error.empty() && out.sig.empty() &&
              out.n["nA"] == "solvedN");

        // Whole-run error and garbage are explicit.
        out = parse_ejs_stdout(R"({"type":"error","error":"nope"})",
                               {"sigA"}, {});
        CHECK_EQ(out.error, std::string("nope"));
        out = parse_ejs_stdout("not json", {"sigA"}, {});
        CHECK(!out.error.empty());
        out = parse_ejs_stdout(R"({"type":"result"})", {"sigA"}, {});
        CHECK(!out.error.empty());
    }

    // ---- CLI wiring: explicit errors before any fetch ----
    // (YTDLP_CPP_TEST_NO_CLI is only for minimal local links that
    // cannot build the whole library; CI builds this in full.)
#ifndef YTDLP_CPP_TEST_NO_CLI
    {
        CliDeps deps;
        bool fetched = false;
        deps.fetch = [&](const FetchRequest&)
            -> std::optional<FetchResult> {
            fetched = true;
            return std::nullopt;
        };
        // ejs:npm: rejected like --legacy-server-connect (rc 2).
        std::ostringstream out, err;
        int rc = run_cli({"--remote-components", "ejs:npm",
                          "http://example.com/"},
                         deps, out, err);
        CHECK(rc == 2 && !fetched);
        CHECK(err.str().find("ejs:npm is not supported") !=
              std::string::npos);
        // --no-remote-components after it clears the allowance
        // (upstream store_const []), so the run proceeds past the
        // gate (and then fails on the fetch, not the option).
        std::ostringstream out2, err2;
        rc = run_cli({"--remote-components", "ejs:npm",
                      "--no-remote-components", "http://example.com/"},
                     deps, out2, err2);
        CHECK(rc != 2 || fetched);
        // Unsupported value: upstream warning, run proceeds.
        fetched = false;
        std::ostringstream out3, err3;
        rc = run_cli({"--remote-components", "bogus",
                      "http://example.com/"},
                     deps, out3, err3);
        CHECK(err3.str().find("WARNING: Ignoring unsupported remote "
                              "component(s): bogus. Supported remote "
                              "components: ejs:github, ejs:npm.") !=
              std::string::npos);
        // --no-warnings suppresses it (upstream report_warning).
        std::ostringstream out4, err4;
        rc = run_cli({"--no-warnings", "--remote-components", "bogus",
                      "http://example.com/"},
                     deps, out4, err4);
        CHECK(err4.str().find("Ignoring unsupported") ==
              std::string::npos);
        // --legacy-server-connect: explicit error, no fetch
        // (upstream would enable OP_LEGACY_SERVER_CONNECT; this
        // build refuses unsafe renegotiation -- documented
        // divergence, never silent).
        fetched = false;
        std::ostringstream out5, err5;
        rc = run_cli({"--legacy-server-connect", "http://example.com/"},
                     deps, out5, err5);
        CHECK(rc == 2 && !fetched);
        CHECK(err5.str().find("--legacy-server-connect is not "
                              "supported") != std::string::npos);
    }
#endif

    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
    return test_finish("remote_components");
}
