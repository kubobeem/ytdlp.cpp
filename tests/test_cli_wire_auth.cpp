// Tests for src/cli_wire_auth.{hpp,cpp}: authentication/cookie CLI
// options wired to extractor params, and explicit errors (with no
// credential values in the message) for the unsupported ones.
#include "cli_wire_auth.hpp"

#include <string>
#include <vector>

#include "test_common.hpp"

using namespace ytdlp;

namespace {

std::string param_str(const Value& params, const char* key) {
    const Value* v = params.find(key);
    return v && v->is_string() ? v->as_string() : std::string("\x01");
}

bool no_secret(const CliParseResult& r, const char* secret) {
    return !r.options &&
           r.error.find(secret) == std::string::npos &&
           r.error.find("not supported") != std::string::npos;
}

}  // namespace

int main() {
    // Wired value options: separate and inline forms.
    {
        auto r = parse_cli_args({"--video-password", "vp1",
                                 "--ap-mso", "Comcast_SSO",
                                 "--ap-username=apuser",
                                 "--ap-password", "appw",
                                 "https://a.example/"});
        CHECK(r.options);
        CHECK(r.options->video_password &&
              *r.options->video_password == "vp1");
        CHECK(r.options->ap_mso && *r.options->ap_mso == "Comcast_SSO");
        CHECK(r.options->ap_username &&
              *r.options->ap_username == "apuser");
        CHECK(r.options->ap_password &&
              *r.options->ap_password == "appw");
        CHECK_EQ(r.options->urls.size(), 1u);
        Value params = Value::object({});
        cli_wire_auth_params(*r.options, params);
        CHECK_EQ(param_str(params, "videopassword"), "vp1");
        CHECK_EQ(param_str(params, "ap_mso"), "Comcast_SSO");
        CHECK_EQ(param_str(params, "ap_username"), "apuser");
        CHECK_EQ(param_str(params, "ap_password"), "appw");
    }
    // Empty inline value is a value (upstream optparse), and does
    // not swallow the URL.
    {
        auto r = parse_cli_args({"--video-password=",
                                 "https://a.example/"});
        CHECK(r.options && r.options->video_password &&
              r.options->video_password->empty());
        CHECK_EQ(r.options->urls.size(), 1u);
    }
    // Missing value is an error, not a silent no-op.
    for (const char* name :
         {"--video-password", "--ap-mso", "--ap-username",
          "--ap-password"}) {
        auto r = parse_cli_args({name});
        CHECK(!r.options);
        CHECK(r.error.find("requires a value") != std::string::npos);
    }
    // Last occurrence wins, like upstream store.
    {
        auto r = parse_cli_args({"--ap-mso", "DTV", "--ap-mso", "ATT",
                                 "https://a.example/"});
        CHECK(r.options && r.options->ap_mso &&
              *r.options->ap_mso == "ATT");
    }
    // Cookie dests reach params too (jar loading is unchanged).
    {
        auto r = parse_cli_args(
            {"--cookies", "c.txt", "--cookies-from-browser",
             "firefox+kwallet:prof1::work", "https://a.example/"});
        CHECK(r.options);
        Value params = Value::object({});
        cli_wire_auth_params(*r.options, params);
        CHECK_EQ(param_str(params, "cookiefile"), "c.txt");
        const Value* cfb = params.find("cookiesfrombrowser");
        CHECK(cfb && cfb->is_array() && cfb->as_array().size() == 4);
        CHECK_EQ(cfb->as_array()[0].as_string(), "firefox");
        CHECK_EQ(cfb->as_array()[1].as_string(), "prof1");
        CHECK_EQ(cfb->as_array()[2].as_string(), "kwallet");
        CHECK_EQ(cfb->as_array()[3].as_string(), "work");
    }
    {
        auto r = parse_cli_args({"--cookies-from-browser", "chrome",
                                 "--no-cookies-from-browser",
                                 "--cookies", "c.txt", "--no-cookies",
                                 "https://a.example/"});
        CHECK(r.options);
        Value params = Value::object({});
        cli_wire_auth_params(*r.options, params);
        CHECK(!params.find("cookiefile"));
        CHECK(!params.find("cookiesfrombrowser"));
        CHECK(!params.find("videopassword"));
        CHECK(!params.find("ap_mso"));
    }
    // Unsupported login options: explicit error, value never echoed.
    CHECK(no_secret(parse_cli_args({"--username", "bob", "https://a/"}),
                    "bob"));
    CHECK(no_secret(
        parse_cli_args({"--password", "s3cret", "https://a/"}),
        "s3cret"));
    CHECK(no_secret(
        parse_cli_args({"--password=s3cret", "https://a/"}), "s3cret"));
    CHECK(no_secret(
        parse_cli_args({"--twofactor", "123456", "https://a/"}),
        "123456"));
    CHECK(no_secret(parse_cli_args({"--netrc", "https://a/"}), "netrc-"));
    CHECK(no_secret(
        parse_cli_args({"--netrc-location", "/home/x/.netrc",
                        "https://a/"}),
        "/home/x"));
    CHECK(no_secret(parse_cli_args({"--netrc-cmd",
                                    "pass show netrc", "https://a/"}),
                    "pass show"));
    // --netrc is a flag: '=value' is rejected as such.
    {
        auto r = parse_cli_args({"--netrc=x", "https://a/"});
        CHECK(!r.options);
        CHECK(r.error.find("does not take a value") !=
              std::string::npos);
    }
    // Short forms, incl. attached values and clusters.
    CHECK(no_secret(parse_cli_args({"-u", "bob", "https://a/"}), "bob"));
    CHECK(no_secret(parse_cli_args({"-ps3cret", "https://a/"}),
                    "s3cret"));
    CHECK(no_secret(parse_cli_args({"-n", "https://a/"}), "netrc-"));
    CHECK(no_secret(parse_cli_args({"-2", "123456", "https://a/"}),
                    "123456"));
    CHECK(no_secret(parse_cli_args({"-2123456", "https://a/"}),
                    "123456"));
    CHECK(no_secret(parse_cli_args({"-Fn", "https://a/"}), "netrc-"));
    // Client certificates: explicit error, password never echoed.
    CHECK(no_secret(parse_cli_args({"--client-certificate", "cert.pem",
                                    "https://a/"}),
                    "cert.pem"));
    CHECK(no_secret(parse_cli_args({"--client-certificate-key",
                                    "key.pem", "https://a/"}),
                    "key.pem"));
    CHECK(no_secret(parse_cli_args({"--client-certificate-password",
                                    "keypw", "https://a/"}),
                    "keypw"));
    // Non-auth options are not claimed by this module.
    {
        CliOptions o;
        auto r = cli_wire_auth_long(o, "--format", std::nullopt,
                                    [] { return std::nullopt; });
        CHECK(!r.handled);
        CHECK(!cli_wire_auth_short('f').handled);
        CHECK(!cli_wire_auth_short('F').handled);
    }
    return test_finish("cli_wire_auth");
}
