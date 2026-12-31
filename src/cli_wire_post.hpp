// CLI wiring for the postprocessor / exec / SponsorBlock-title /
// update / extractor-args / deprecated-tail option groups
// (worker 8/8, base 4d26255).
//
// These long options exist in the OptionParser table
// (src/options_table.hpp) but the hand-written real-CLI parser
// (src/cli_parse.cpp) rejected them as "unknown option".  This
// module owns their parse + validation + params encoding so the
// connection points stay minimal: one dispatch branch in
// cli_parse.cpp, one params call in cli_run.cpp, one field in
// CliOptions, and the CMake source/test registration.
//
// Already wired elsewhere and therefore NOT duplicated here:
//   --remux-video/--recode-video/--add-metadata/--add-chapters/
//   --embed-info-json/--split-chapters/--concat-playlist/
//   --audio-quality            (postproc patch, cli_run consumer)
//   --sponsorblock-mark/-remove/-api, --no-sponsorblock and
//   --sponsorblock-chapter-title (sponsorblock patch; the title
//   branch there runs before this module's fallback)
//   --update/-U, --no-update   (update patch; same fallback note)
//   --exec-before-download     (already parsed; params only)
//   extractor-args semantics in the OptionParser layer
//                              (config patch; this module only
//                              connects the real CLI to params)
//
// Security boundaries:
//   * --exec commands are user-written shell strings (upstream
//     shell=True).  Data expanded into them is the injection
//     surface: {} and %(field)q are shell-quoted, only q/i/d/f
//     conversions are allowed, and credential-bearing fields
//     (cookie/password/token/authorization/headers/*url*) are
//     refused outright instead of being expanded.
//   * --postprocessor-args values are shlex-split into an argv
//     list in params; they are never joined back into a shell
//     string here, and no credential is added to them.
//   * --ffmpeg-location is recorded as a path string only; this
//     module never executes it.
#pragma once

#include <functional>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "infodict.hpp"

namespace ytdlp {

struct CliWirePostOptions {
    // --postprocessor-args/--ppa NAME:ARGS (key lowercased,
    // repeated NAME appends, upstream dict-from-options style).
    std::map<std::string, std::vector<std::string>> postprocessor_args;
    std::optional<bool> keepvideo;           // -k/--keep-video
    std::optional<bool> nopostoverwrites;    // --no-post-overwrites
    std::string metafromtitle;               // --metadata-from-title
    // --replace-in-metadata: when -> [fields, regex, replace] rows.
    std::map<std::string, std::vector<std::vector<std::string>>>
        replace_in_metadata;
    std::optional<bool> xattrs;              // --xattrs/--xattr
    std::string fixup;                       // --fixup POLICY
    std::string ffmpeg_location;             // --ffmpeg-location
    // --exec [WHEN:]CMD (default when = after_move).
    std::map<std::string, std::vector<std::string>> exec_cmd;
    std::vector<std::string> remove_chapters;  // --remove-chapters
    bool remove_chapters_set = false;
    std::optional<bool> force_keyframes_at_cuts;
    // --use-postprocessor NAME[:k=v;...] as {key, ...} objects.
    std::vector<Value> add_postprocessors;
    std::string sponsorblock_chapter_title;  // fallback only, see top
    bool no_update = false;                  // fallback only, see top
    // --extractor-args IE:ARGS as {ie: {key: [values]}}.
    Value extractor_args = Value::object({});
    // Deprecated tail options: accepted and recorded, no effect
    // (upstream _deprecated_option_callback behaviour).
    std::vector<std::string> deprecated_options;
};

// Number of values the option takes (0, 1 or 3), or -1 when the
// option is not owned by this module.
int cli_wire_post_arity(const std::string& name);

// Parse one owned option.  values.size() must equal the arity.
// Returns false and sets *error on a validation failure or an
// explicitly unsupported option (--update-to).
bool cli_wire_post_parse(CliWirePostOptions& opts, const std::string& name,
                         const std::vector<std::string>& values,
                         std::string* error);

// Encode everything set above into extractor/downloader/PP
// params (upstream ydl_opts key names).  Existing keys are only
// overwritten by options the user actually gave, except
// parse_metadata, which is merged (see .cpp).
void cli_wire_post_apply_params(const CliWirePostOptions& opts,
                                Value& params);

// Shell-quote one data value for POSIX sh (single quotes).
std::string cli_wire_shell_quote(const std::string& s);

// Expand an --exec command against info/filepath with the
// boundaries described at the top of this header.  Returns
// nullopt and sets *error on an unsafe/unsupported expansion.
std::optional<std::string> cli_wire_expand_exec(
    const std::string& cmd, const Value& info,
    const std::string& filepath, std::string* error);

// Run the --exec commands registered for `when` through the
// injected runner (argv-free shell string, already expanded).
// Returns false and sets *error on expansion failure or a
// non-zero exit code.  The runner is injected so tests never
// spawn a shell; production wiring passes ExecPP's runner.
bool cli_wire_run_exec(const CliWirePostOptions& opts,
                       const std::string& when, const Value& info,
                       const std::string& filepath,
                       const std::function<int(const std::string&)>& runner,
                       std::string* error);

}  // namespace ytdlp
