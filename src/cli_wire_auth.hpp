// Authentication / cookie CLI wiring (yt-dlp "Authentication Options"
// plus the cookie dests). The real CLI parser (cli_parse.cpp) used to
// refuse or not know most of these even where a params consumer
// already exists in the extractors:
//
//   wired to params (consumer exists):
//     --video-password        -> params["videopassword"]
//     --ap-mso/--ap-username/--ap-password
//                             -> params["ap_mso"/"ap_username"/
//                                "ap_password"] (AdobePassIE)
//     --cookies/--cookies-from-browser (parsed in cli_parse.cpp)
//                             -> params["cookiefile"/
//                                "cookiesfrombrowser"] in addition to
//                                the cookie jar load_cli_cookies builds
//   explicit error (no consumer; never silently ignored):
//     --username/-u, --password/-p, --twofactor/-2, --netrc/-n,
//     --netrc-location, --netrc-cmd
//       Login machinery (_perform_login/netrc) is not ported for
//       almost every extractor, so accepting these would silently
//       do nothing on most sites. Cookie login is the supported
//       path, as the help text already states.
//     --client-certificate, --client-certificate-key,
//     --client-certificate-password
//       networking.hpp models a ClientCertConfig, but the real HTTP
//       path (http_curl_backend.cpp) has no client-certificate TLS
//       wiring, so these cannot take effect yet.
//
// Credential values are only stored in CliOptions and copied into
// the extractor params object. They are never put in error messages
// or logs by this module.
#pragma once

#include <functional>
#include <optional>
#include <string>

#include "cli.hpp"

namespace ytdlp {

struct CliWireAuthResult {
    bool handled = false;  // name/char belongs to this module
    std::string error;     // non-empty: parse error (no values inside)
};

// Handle one long option. inline_val is the part after '=' (nullopt
// when there was no '=', possibly empty otherwise). take_next is
// called only when a wired option needs a separate value; it must
// return nullopt when no argument remains.
CliWireAuthResult cli_wire_auth_long(
    CliOptions& o, const std::string& name,
    const std::optional<std::string>& inline_val,
    const std::function<std::optional<std::string>()>& take_next);

// Handle one short option character (-u/-p/-n/-2). All four are
// explicit errors; any attached/separate value is the caller's to
// ignore (parsing aborts) and must not be echoed.
CliWireAuthResult cli_wire_auth_short(char c);

// Copy the auth/cookie fields of CliOptions into extractor params.
// Only set fields are written, so absent options stay absent (the
// consumers test presence, e.g. cookiefile/cookiesfrombrowser).
void cli_wire_auth_params(const CliOptions& o, Value& params);

}  // namespace ytdlp
