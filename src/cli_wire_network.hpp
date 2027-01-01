// CLI wiring for the network option group (worker 2/8):
// --proxy / --source-address / --force-ipv4|-4 / --force-ipv6|-6 /
// --add-headers / --referer / --xff + geo-bypass family /
// --prefer-insecure / --impersonate / --geo-verification-proxy /
// --legacy-server-connect / --no-check-certificates /
// --list-impersonate-targets.  (--socket-timeout and --user-agent
// were already wired into the HTTP session; see REPORT.)
//
// Everything for this group lives here so the integration points in
// existing files stay one-liners:
//   cli.hpp        CliOptions::network field + deps parameter
//   cli_parse.cpp  one delegation branch (long) + -4/-6 (short)
//   cli_main.cpp   pass opts.network to make_default_cli_deps
//   cli_run.cpp    apply_network_to_http_options() when building
//                  the session, apply_network_params() per URL
//   http_fetcher.hpp / http_redirect.cpp / http_curl_backend.cpp
//                  session fields + their curl consumers
//
// Policy: an option with no consumer is an explicit error, never a
// silent no-op, and certificate verification is never disabled.
#pragma once

#include <map>
#include <optional>
#include <string>

#include "http_fetcher.hpp"
#include "infodict.hpp"

namespace ytdlp {

struct NetworkCliOptions {
    // --proxy URL; nullopt = not given (environment proxies apply,
    // as upstream), "" = direct connection (env proxies disabled).
    std::optional<std::string> proxy;
    // --source-address IP / --force-ipv4 (0.0.0.0) / --force-ipv6
    // (::).  Same dest upstream, so the last one given wins.
    std::string source_address;
    int ip_resolve = 0;  // 0 = either, 4, 6
    // --add-headers FIELD:VALUE (repeatable; last value per field,
    // case-insensitive, wins).
    std::map<std::string, std::string> headers;
    std::string referer;  // --referer URL
    // --xff / --geo-bypass family, upstream dest value:
    // "default" | "never" | IPv4 CIDR | two-letter country code
    // (resolved through the ported GeoUtils country-block table
    // in cli_wire_network.cpp; unknown codes yield no XFF and a
    // CLI warning, like upstream's random_ipv4 returning None).
    std::string geo_bypass;
    bool enable_file_urls = false;  // --enable-file-urls
    bool prefer_insecure = false;        // --prefer-insecure/-unsecure
    bool legacy_server_connect = false;  // --legacy-server-connect
    bool no_check_certificate = false;   // --no-check-certificates
    bool list_impersonate_targets = false;
};

// True when `name` is a long option owned by this module.
bool is_network_long_option(const std::string& name);
// True when the option takes a value (vs. a bare flag).
bool network_long_option_takes_value(const std::string& name);

// Apply one occurrence.  `value` is nullopt for bare flags.
// Returns "" on success or a user-facing error message.  Error
// messages never echo the value (a proxy URL / header may carry
// credentials).
std::string apply_network_long_option(NetworkCliOptions& opts,
                                      const std::string& name,
                                      const std::optional<std::string>& value);
// -4 / -6.  Returns "" or an error message.
std::string apply_network_short_option(NetworkCliOptions& opts, char c);

// Options that parse (for upstream compatibility / existing
// callers) but have no consumer in this build: returns a
// user-facing error when one is set, "" otherwise.  Checked by
// run_cli before any extraction so they fail explicitly instead
// of being recorded in params and silently ignored.
std::string network_unsupported_error(const NetworkCliOptions& opts);

// Session consumer: proxy / source address / IP family / default
// headers (add-headers + Referer + X-Forwarded-For for a CIDR
// geo-bypass) onto the HttpOptions the shared HttpSession is
// built from, so extraction, downloads and get_bytes all see them.
void apply_network_to_http_options(const NetworkCliOptions& opts,
                                   HttpOptions& http);

// Params consumer: upstream dest names for the extractor /
// downloader layers (downloader_external reads proxy and
// source_address; youtubedl_extract reads prefer_insecure).
void apply_network_params(const NetworkCliOptions& opts, Value& params);

// X-Forwarded-For value for a geo_bypass CIDR or country code
// ("" for default/never/unset/unknown country).  Deterministic:
// network address + 1 (the network address itself for a /32).
// Upstream picks a random address in the block; any address in
// it is equivalent for geo purposes.  The value is always a
// plain dotted quad, so it can never carry CR/LF into a header.
std::string geo_bypass_xff(const std::string& geo_bypass);

// True when `code` is a two-letter country code present in the
// GeoUtils country-block table (case-insensitive).
bool geo_bypass_country_known(const std::string& code);

}  // namespace ytdlp
