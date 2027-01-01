// remote_components.hpp -- consumer side of --remote-components /
// --no-remote-components (upstream yt-dlp 2026.12.12).
//
// Upstream semantics (options.py, YoutubeDL._clean_remote_components,
// extractor/youtube/jsc/_builtin/{ejs,deno,bun}.py):
//  - The option is an allow-list, default empty: nothing is fetched
//    unless the user explicitly allows a component, and then only
//    when the challenge solver actually requires it.
//  - Supported values are registered in yt_dlp/__init__.py, in this
//    order: "ejs:github", "ejs:npm".  Anything else is dropped at
//    YoutubeDL construction with a warning ("Ignoring unsupported
//    remote component(s): ... . Supported remote components: ...").
//    Values are stripped but NOT lowercased (the option callback is
//    _list_from_options_callback with delim=None), so matching is
//    case-sensitive.
//  - "ejs:github" gates downloading the minified EJS challenge
//    solver scripts (yt.solver.lib.min.js / yt.solver.core.min.js)
//    from https://github.com/yt-dlp/ejs/releases/download/<VERSION>/
//    when no package/builtin/cached copy is usable.  Downloaded and
//    cached scripts are only executed after two checks in
//    EJSBaseJCP._get_script: the script version's major.minor must
//    match the pinned vendor VERSION, and the SHA3-512 of the code
//    must equal the pinned vendor hash for that variant.  A cached
//    script failing either check is evicted; a web script failing
//    either check is rejected (never executed).
//  - "ejs:npm" gates letting deno/bun resolve npm: imports from the
//    vendored lib script at solver runtime.  This build runs the
//    solver sandboxed (deno --no-remote --no-npm --cached-only;
//    bun is not used at all because it has no sandbox options) and
//    has no pinned integrity hashes for the transitive npm
//    packages, so that path cannot be honoured without weakening
//    the sandbox.  It is rejected with an explicit error instead
//    of being silently ignored (same policy as
//    --legacy-server-connect / --no-check-certificates).
//
// The fetch itself is injected (RemoteComponentFetcher) so tests
// use fixtures and never touch the network; production wiring
// passes the extractor context's webpage fetcher.
#pragma once

#include <functional>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace ytdlp {

class Cache;

// Registered supported components, upstream registration order.
const std::vector<std::string>& supported_remote_components();

struct CleanedRemoteComponents {
    // Supported components, de-duplicated, first-seen order
    // (upstream stores a set; order is not observable there).
    std::vector<std::string> kept;
    // Upstream-format warning text (without the "WARNING: "
    // prefix), empty when every requested component is supported.
    // Unsupported names are listed in first-seen order; upstream
    // joins a set, so its order is unspecified.
    std::string warning;
};

// YoutubeDL._clean_remote_components: strip each value (the option
// callback already stripped CLI values; params may not be), drop
// empties and unsupported values, warn about the latter.
CleanedRemoteComponents clean_remote_components(
    const std::vector<std::string>& requested);

// Explicit error for allowed components this build cannot honour
// (currently "ejs:npm"); empty string when all kept components
// have a real consumer.  Input is the cleaned kept list.
std::string remote_components_unsupported_error(
    const std::vector<std::string>& kept);

// ---- EJS solver scripts (ejs:github) ----------------------------

enum class EjsScriptType { Lib, Core };

// Pinned vendor version + SHA3-512 hashes of the minified scripts,
// from upstream jsc/_builtin/vendor/_info.py at the 2026.12.12 pin
// (VERSION 0.9.0).  These are the trust anchor for any fetched
// code: a script whose hash differs is never cached or executed.
// The struct is a parameter (not a global) so fixture tests can
// pin the hash of their fixture script; production callers use
// ejs_default_pins().  There is no runtime flag to relax this.
struct EjsPins {
    std::string version;
    std::string lib_min_sha3_512;
    std::string core_min_sha3_512;
};
EjsPins ejs_default_pins();

// hashlib.sha3_512(data.encode()).hexdigest()
std::string sha3_512_hex(const std::string& data);

// https://github.com/yt-dlp/ejs/releases/download/<version>/
// yt.solver.{lib,core}.min.js  (upstream _web_release_source;
// the repository is fixed here -- upstream's undocumented
// youtube-ejs:repo dev override is not ported).
std::string ejs_github_url(EjsScriptType type,
                           const std::string& version);

// Returns the response body, or nullopt on any fetch failure.
using RemoteComponentFetcher =
    std::function<std::optional<std::string>(const std::string& url)>;

struct EjsScriptResult {
    std::optional<std::string> code;  // verified script, if usable
    std::string source;               // "cache" / "web" / ""
    // True when fetching was not allowed (ejs:github not in the
    // allow-list): no fetch was attempted.  Upstream raises
    // JsChallengeProviderRejectedRequest carrying the skipped
    // component in this case.
    bool skipped = false;
    // Explicit failure reason when code is empty and not skipped.
    std::string error;
};

// Load one EJS script following upstream source order for the
// sources this build has: cache (section "challenge-solver", key
// "lib"/"core", upstream on-disk shape) then web (only when
// "ejs:github" is allowed).  Every candidate is verified against
// the pins (version major.minor + SHA3-512) before it is returned;
// a failing cache entry is evicted and the web source is tried, a
// failing web download is rejected and not cached.  `cache` may be
// nullptr (--no-cache-dir / no cache configured).
EjsScriptResult load_ejs_script(EjsScriptType type,
                                const std::vector<std::string>& allowed,
                                const RemoteComponentFetcher& fetch,
                                Cache* cache,
                                const EjsPins& pins = ejs_default_pins());

// ---- Solver program (upstream _construct_stdin / response) -----

// Build the stdin program: lib script, require() shim, core
// script, then jsc.default({type:"player", player, requests,
// output_preprocessed:true}) printed as JSON.  One request per
// non-empty challenge list, sig first then n.
std::string build_ejs_stdin(const std::string& lib_code,
                            const std::string& core_code,
                            const std::string& player_js,
                            const std::vector<std::string>& sig_challenges,
                            const std::vector<std::string>& n_challenges);

struct EjsSolveOutput {
    std::map<std::string, std::string> sig;  // challenge -> solved
    std::map<std::string, std::string> n;
    std::string error;  // non-empty: whole run failed
};

// Parse the solver's stdout JSON ({type:"result", responses:[...]}
// or {type:"error", error:...}).  Only requested challenges with
// string results are kept; per-response errors drop that request
// type only (upstream yields an error response for it and keeps
// the others).  Result validity (n/sig challenge checks) is the
// caller's job, as in the existing solver paths.
EjsSolveOutput parse_ejs_stdout(
    const std::string& stdout_text,
    const std::vector<std::string>& sig_challenges,
    const std::vector<std::string>& n_challenges);

}  // namespace ytdlp
