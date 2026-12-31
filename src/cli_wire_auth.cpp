// See cli_wire_auth.hpp for the wiring table and rationale.
#include "cli_wire_auth.hpp"

namespace ytdlp {
namespace {

// Same wording the CLI has always used for refused login options;
// tests and users may match on it. Contains no credential values.
const char* kLoginError =
    "username/password, netrc and OAuth login are not supported; "
    "log in in your browser and pass its cookies with "
    "--cookies-from-browser BROWSER or --cookies FILE";

const char* kClientCertError =
    "client certificates (--client-certificate, "
    "--client-certificate-key, --client-certificate-password) are "
    "not supported in this port: the HTTP layer has no "
    "client-certificate TLS wiring";

struct WiredOpt {
    const char* name;
    std::optional<std::string> CliOptions::*field;
};

const WiredOpt kWired[] = {
    {"--video-password", &CliOptions::video_password},
    {"--ap-mso", &CliOptions::ap_mso},
    {"--ap-username", &CliOptions::ap_username},
    {"--ap-password", &CliOptions::ap_password},
};

// Value-taking login options with no params consumer.
const char* kLoginValueOpts[] = {
    "--username", "--password", "--twofactor", "--netrc-location",
    "--netrc-cmd",
};

const char* kClientCertOpts[] = {
    "--client-certificate", "--client-certificate-key",
    "--client-certificate-password",
};

bool in_list(const char* const* list, size_t n, const std::string& name) {
    for (size_t i = 0; i < n; ++i)
        if (name == list[i]) return true;
    return false;
}

// BROWSER[+KEYRING][:PROFILE][::CONTAINER] ->
// [browser, profile, keyring, container] with nulls for absent
// parts, mirroring upstream's cookiesfrombrowser tuple. The jar
// itself is built by load_cli_cookies(); this is only the params
// view extractors test for presence.
Value cookies_from_browser_param(const std::string& spec_str) {
    std::string rest = spec_str;
    std::optional<std::string> profile, keyring, container;
    if (size_t p = rest.find("::"); p != std::string::npos) {
        container = rest.substr(p + 2);
        rest = rest.substr(0, p);
    }
    std::string browser = rest;
    if (size_t p = rest.find(':'); p != std::string::npos) {
        browser = rest.substr(0, p);
        profile = rest.substr(p + 1);
    }
    if (size_t p = browser.find('+'); p != std::string::npos) {
        keyring = browser.substr(p + 1);
        browser = browser.substr(0, p);
    }
    auto or_null = [](const std::optional<std::string>& v) {
        return v ? Value(*v) : Value();
    };
    return Value::array(
        {Value(browser), or_null(profile), or_null(keyring),
         or_null(container)});
}

}  // namespace

CliWireAuthResult cli_wire_auth_long(
    CliOptions& o, const std::string& name,
    const std::optional<std::string>& inline_val,
    const std::function<std::optional<std::string>()>& take_next) {
    for (const WiredOpt& w : kWired) {
        if (name != w.name) continue;
        std::optional<std::string> v = inline_val;
        if (!v) v = take_next();
        if (!v)
            return {true, "option " + name + " requires a value"};
        o.*(w.field) = *v;
        return {true, ""};
    }
    if (name == "--netrc") {
        // Flag upstream (usenetrc store_true): '=value' is an error,
        // not a value to swallow.
        if (inline_val)
            return {true,
                    "option --netrc does not take a value"};
        return {true, kLoginError};
    }
    if (in_list(kLoginValueOpts,
                sizeof(kLoginValueOpts) / sizeof(*kLoginValueOpts),
                name))
        return {true, kLoginError};
    if (in_list(kClientCertOpts,
                sizeof(kClientCertOpts) / sizeof(*kClientCertOpts),
                name))
        return {true, kClientCertError};
    return {false, ""};
}

CliWireAuthResult cli_wire_auth_short(char c) {
    if (c == 'u' || c == 'p' || c == 'n' || c == '2')
        return {true, kLoginError};
    return {false, ""};
}

void cli_wire_auth_params(const CliOptions& o, Value& params) {
    if (o.video_password)
        params.set("videopassword", Value(*o.video_password));
    if (o.ap_mso) params.set("ap_mso", Value(*o.ap_mso));
    if (o.ap_username)
        params.set("ap_username", Value(*o.ap_username));
    if (o.ap_password)
        params.set("ap_password", Value(*o.ap_password));
    if (o.ap_list_mso) params.set("ap_list_mso", Value(true));
    if (!o.cookies_file.empty())
        params.set("cookiefile", Value(o.cookies_file));
    if (!o.cookies_from_browser.empty())
        params.set("cookiesfrombrowser",
                   cookies_from_browser_param(o.cookies_from_browser));
}

}  // namespace ytdlp
