// YoutubeIE (video) registration + player-response parsing.
// See extractors_youtube.cpp for the deviation list.
#pragma once

#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "extractor_base.hpp"
#include "remote_components.hpp"

namespace ytdlp {

// Registers YoutubeIE ("Youtube"). Must be called after the youtube
// redirect/search extractors (youtu.be+list, search URLs keep their
// dispatch) and before Generic.
void register_youtube_extractors(
    std::vector<std::shared_ptr<InfoExtractor>>& out);

// Parse one Innertube player response into an info dict (id/title/
// formats/metadata). Throws ExtractorError on non-OK playability
// (age gate, login required, private, unavailable, ...) and when the
// response carries no usable format. Exposed for fixture tests; the
// HLS-manifest fallback needs a fetcher and lives in real_extract.
Value youtube_info_from_player_response(const Value& player_response,
                                        const std::string& video_id,
                                        const std::string& client_name,
                                        const std::string& user_agent);

// ---- player JS signature / n-parameter solver ----
// Solves signatureCipher `s` values and `n` challenges using the
// player JS. The built-in JS interpreter is tried first (classic
// standalone decipher functions); when the player does not carry
// those (current players), a filtered copy of the player plus a
// harness is run in deno with no permissions granted. See
// extractors_youtube.cpp for the extraction details.
struct YoutubeSolveResult {
    std::map<std::string, std::string> sig;  // challenge -> solved
    std::map<std::string, std::string> n;    // challenge -> solved
    // "jsinterp", a JS runtime name ("deno"/"node"/"quickjs"),
    // or "" when unsolved.
    std::string engine;
};

// Upstream jsc/_director.py validate_*_challenge_output, pure part:
// an n result ending with the input challenge means the JS
// function returned through its exception path and is invalid.
// (Upstream also accepts empty results; we stay stricter and
// reject them, since an empty sig/n is never usable downstream.)
bool youtube_valid_n_result(const std::string& challenge,
                            const std::string& result);
bool youtube_valid_sig_result(const std::string& challenge,
                              const std::string& result);

// Upstream _extract_signature_timestamp regex on player code:
// (?:signatureTimestamp|sts)\s*:\s*([0-9]{5,8}), leftmost match.
std::optional<long long> youtube_player_sts(const std::string& js);

// --js-runtimes specs ("deno", "node:/path/to/node", ...), parsed
// like upstream __init__.py: split on the first ':', name
// lowercased, a later spec for the same runtime wins.
struct YoutubeJsRuntimeSpec {
    std::string name;
    std::optional<std::string> path;
};
std::vector<YoutubeJsRuntimeSpec> youtube_parse_js_runtime_specs(
    const std::vector<std::string>& specs);

struct YoutubeJsRuntimeChoice {
    std::string name;  // "deno" / "node" / "quickjs"
    std::string path;
    std::vector<long long> version_tuple;
};
// Highest-priority enabled+available runtime (upstream preference
// deno > node > quickjs > bun). Bun is not selected: it has no
// sandbox options and this solver runs untrusted player code, so
// it stays an explicit divergence instead of an unsandboxed run.
// YTDLP_CPP_DENO overrides the deno path when the spec has none.
std::optional<YoutubeJsRuntimeChoice> youtube_select_js_runtime(
    const std::vector<std::string>& specs);

class YoutubePlayerSolver {
public:
    // Prepare from raw player JS. nullopt when neither a
    // signatureTimestamp nor a classic decipher function is found.
    static std::optional<YoutubePlayerSolver> from_player_js(
        std::string player_js);
    // Prepare from a previously generated deno harness script
    // (see deno_script()) plus its signatureTimestamp.
    static std::optional<YoutubePlayerSolver> from_cached_script(
        std::string script, long long sts);

    // Enabled external JS runtimes from --js-runtimes (default
    // {"deno"}, as upstream; empty disables the external engine,
    // the built-in interpreter still applies to classic players).
    void set_js_runtime_specs(std::vector<std::string> specs) {
        js_runtime_specs_ = std::move(specs);
    }

    // --remote-components consumer (upstream EJS JCP): when the
    // built-in interpreter and the generated harness leave
    // challenges unsolved, the verified EJS solver scripts are
    // the last resort.  `allowed` is the cleaned allow-list;
    // fetching happens only when it contains "ejs:github" (a
    // previously cached, hash-verified script may be used
    // without it, as upstream).  `fetch` retrieves the release
    // asset, `cache_dir`/`cache_enabled` mirror params["cachedir"]
    // (nullopt dir = default root, enabled=false = --no-cache-dir),
    // and `warn` receives explicit failure reasons (hash
    // mismatch, download failure) instead of silent fallback.
    struct RemoteComponents {
        std::vector<std::string> allowed;
        RemoteComponentFetcher fetch;
        std::optional<std::string> cache_dir;
        bool cache_enabled = true;
        std::function<void(const std::string&)> warn;
    };
    void set_remote_components(RemoteComponents rc) {
        remote_components_ = std::move(rc);
    }

    std::optional<long long> sts() const { return sts_; }
    bool jsinterp_available() const { return !classic_code_.empty(); }
    // The generated deno harness body (setup + filtered player +
    // _solve), built lazily; empty when it cannot be built.
    const std::string& deno_script();

    // Batch-solve challenges. Unsolved challenges are simply
    // absent from the result maps.
    YoutubeSolveResult solve(const std::vector<std::string>& sig_challenges,
                             const std::vector<std::string>& n_challenges);

private:
    std::optional<long long> sts_;
    std::string player_js_;
    std::string classic_code_;
    std::string classic_sig_name_;
    std::string classic_n_name_;
    std::string deno_script_;
    bool deno_script_tried_ = false;
    std::vector<std::string> js_runtime_specs_{"deno"};
    std::optional<RemoteComponents> remote_components_;
};

// True when a supported deno (>= 2.3, as in jsruntime) is
// available; YTDLP_CPP_DENO overrides the executable path.
bool youtube_deno_available(std::string* path_out = nullptr);
}  // namespace ytdlp
