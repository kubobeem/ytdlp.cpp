// cli_wire_general.hpp -- wiring for the "General Options" and
// "Verbosity and Simulation Options" long options that the
// hand-written CLI parser (cli_parse.cpp) did not know.
//
// Base 4d26255: upstream has 361 long options, the hand-written
// parser knows 120, 247 are "unknown option".  Of those, 51 are in
// the two groups above (32 general + 19 verbosity/simulation).
// This file handles 47 of them: 40 wired to a real consumer
// (library params via CliOptions::general_params, existing
// CliOptions fields, or CliDeps), 7 explicit errors where no
// consumer exists.  The remaining 4 are deliberately untouched
// because other patches own them: --no-update (update patch),
// --print/--print-to-file/--no-simulate (printjson patch).
//
// Value validation reuses the existing OptionParser
// (src/options.cpp, oracle-verified against upstream) on a
// one-option argv fragment, so callback semantics (list/set/dict
// splitting, choice validation) match upstream instead of being
// re-implemented here.  Accumulation across repeated options
// (allowed_extractors, compat_opts, color, progress_template)
// is merged into CliOptions::general_params by hand, since a
// fragment parse only sees one occurrence.
#pragma once

#include <optional>
#include <string>
#include <vector>

#include "cli.hpp"

namespace ytdlp {

struct GeneralWireOutcome {
    bool handled = false;    // false: not ours, caller reports unknown
    std::string error;       // non-empty: handled, but rejected
    size_t consumed_next = 0;  // extra argv entries eaten (0, 1 or 2)
};

// Try to apply one long option (name includes "--").  inline_val is
// the "=value" part when present (empty string is a real value);
// next_args are the argv entries following this option, used only
// when the option takes a value and no inline value was given.
GeneralWireOutcome apply_general_option(
    CliOptions& opts, const std::string& name,
    const std::optional<std::string>& inline_val,
    const std::vector<std::string>& next_args);

// Short forms in scope: -i (ignore-errors), -q (quiet), -v
// (verbose), -t (preset-alias, explicit error).  Returns false
// when the character is not ours.
bool apply_general_short_option(CliOptions& opts, char c,
                                std::string* error);

// Merge CliOptions::general_params into the extractor/downloader
// params object built by cli_run.cpp.  Internal bookkeeping keys
// (leading '_') are not forwarded.
void apply_general_params(const CliOptions& opts, Value& params);

// Accessors used by cli_run.cpp for behaviour that lives in the
// CLI itself rather than in library params.
bool general_param_bool(const CliOptions& opts, const char* key,
                        bool dflt = false);
// True only for --ignore-errors (ignoreerrors == true); the
// "only_download" mode (--no-abort-on-error) still reports errors.
bool general_ignore_errors(const CliOptions& opts);
// Effective progress suppression: explicit --no-progress/--progress
// wins, otherwise --quiet implies it (upstream __init__ semantics).
bool general_no_progress(const CliOptions& opts);

}  // namespace ytdlp
