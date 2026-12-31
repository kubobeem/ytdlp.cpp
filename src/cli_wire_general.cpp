// cli_wire_general.cpp -- see cli_wire_general.hpp.
#include "cli_wire_general.hpp"

#include <cmath>
#include <cstdlib>
#include <map>
#include <set>

#include "options.hpp"

namespace ytdlp {
namespace {

Value& params_obj(CliOptions& opts) {
    if (!opts.general_params.is_object())
        opts.general_params = Value::object({});
    return opts.general_params;
}

void set_param(CliOptions& opts, const char* key, Value v) {
    params_obj(opts).set(key, std::move(v));
}

// Convert an OptValue from the OptionParser into the infodict
// Value used for library params.  Sets become sorted arrays
// (param_str_list consumers accept arrays).
Value to_value(const OptValue& v) {
    if (v.is_none()) return Value();
    if (v.is_bool()) return Value(v.as_bool());
    if (v.is_int()) return Value(static_cast<long long>(v.as_int()));
    if (v.is_real()) return Value(v.as_real());
    if (v.is_string()) return Value(v.as_string());
    if (v.is_list()) {
        Value::Array arr;
        for (const auto& e : v.as_list()) arr.push_back(to_value(e));
        return Value(std::move(arr));
    }
    if (v.is_set()) {
        Value::Array arr;
        for (const auto& e : v.as_set()) arr.push_back(Value(e));
        return Value(std::move(arr));
    }
    if (v.is_dict()) {
        Value obj = Value::object({});
        for (const auto& [k, e] : v.as_dict_plain())
            obj.set(k, to_value(e));
        return obj;
    }
    return Value();
}

// Run the upstream-faithful OptionParser on a one-option fragment
// and return the parsed dest value.  On error, *error gets the
// parser's message with the usage banner stripped.
std::optional<OptValue> parse_fragment(const std::string& name,
                                       const std::string& dest,
                                       const std::vector<std::string>& frag,
                                       std::string* error) {
    try {
        OptionParser parser;
        auto [values, rest] = parser.parse_args(frag);
        (void)rest;
        if (!values.has(dest)) {
            *error = "option " + name + " is not supported";
            return std::nullopt;
        }
        return values.get(dest).deep_copy();
    } catch (const OptParseError& e) {
        std::string msg = e.what();
        // Strip "Usage: ...\n\nprog: error: " prefix if present.
        size_t pos = msg.rfind(": error: ");
        if (pos != std::string::npos) msg = msg.substr(pos + 9);
        *error = msg;
        return std::nullopt;
    } catch (const std::exception& e) {
        *error = e.what();
        return std::nullopt;
    }
}

struct Spec {
    const char* dest;       // params key / OptionParser dest
    int nargs;              // 0 = flag, 1 = one value, 2 = two values
    enum Kind {
        kParam,        // store fragment result in general_params[dest]
        kParamAppend,  // append list elements to general_params[dest]
        kParamUnion,   // union set elements into general_params[dest]
        kParamMerge,   // merge dict into general_params[dest]
        kExplicitError,
        kSpecial,      // handled by name below
    } kind;
    const char* error;  // for kExplicitError
};

const std::map<std::string, Spec>& specs() {
    static const std::map<std::string, Spec> kSpecs = {
        // ---- General Options (32 unknown at base) ----
        // --no-update / --update-to: update patch owns --no-update;
        // --update-to has no consumer (self-update replaces nothing).
        {"--update-to", {"update_self", 1, Spec::kExplicitError,
                         "--update-to is not supported: this build does "
                         "not replace itself in place; use --update to "
                         "fetch a verified release archive"}},
        {"--ignore-errors", {"ignoreerrors", 0, Spec::kParam, ""}},
        {"--no-abort-on-error", {"ignoreerrors", 0, Spec::kParam, ""}},
        {"--abort-on-error", {"ignoreerrors", 0, Spec::kParam, ""}},
        {"--no-ignore-errors", {"ignoreerrors", 0, Spec::kParam, ""}},
        {"--use-extractors", {"allowed_extractors", 1, Spec::kParamAppend, ""}},
        {"--ies", {"allowed_extractors", 1, Spec::kParamAppend, ""}},
        {"--force-generic-extractor",
         {"force_generic_extractor", 0, Spec::kParam, ""}},
        {"--default-search", {"default_search", 1, Spec::kParam, ""}},
        // The CLI reads no config files at all, so ignoring config
        // is already the behaviour; recording the params keeps the
        // state visible if config loading ever lands.
        {"--ignore-config", {"ignoreconfig", 0, Spec::kParam, ""}},
        {"--no-config", {"ignoreconfig", 0, Spec::kParam, ""}},
        {"--no-config-locations", {"config_locations", 0, Spec::kParam, ""}},
        {"--config-locations", {"config_locations", 1, Spec::kExplicitError,
                                "--config-locations is not supported: "
                                "this CLI does not read config files"}},
        // Plugins are never loaded by this CLI, so --no-plugin-dirs
        // already holds; asking for plugin dirs cannot be honoured.
        {"--plugin-dirs", {"plugin_dirs", 1, Spec::kExplicitError,
                           "--plugin-dirs is not supported: this CLI "
                           "does not load plugins"}},
        {"--no-plugin-dirs", {"plugin_dirs", 0, Spec::kParam, ""}},
        {"--no-js-runtimes", {"js_runtimes", 0, Spec::kSpecial, ""}},
        {"--no-remote-components",
         {"remote_components", 0, Spec::kSpecial, ""}},
        {"--flat-playlist", {"extract_flat", 0, Spec::kParam, ""}},
        {"--no-flat-playlist", {"extract_flat", 0, Spec::kParam, ""}},
        {"--live-from-start", {"live_from_start", 0, Spec::kParam, ""}},
        {"--no-live-from-start", {"live_from_start", 0, Spec::kParam, ""}},
        {"--wait-for-video", {"wait_for_video", 1, Spec::kSpecial, ""}},
        {"--no-wait-for-video", {"wait_for_video", 0, Spec::kParam, ""}},
        {"--mark-watched", {"mark_watched", 0, Spec::kParam, ""}},
        {"--no-mark-watched", {"mark_watched", 0, Spec::kParam, ""}},
        {"--no-colors", {"color", 0, Spec::kParam, ""}},
        {"--no-colours", {"color", 0, Spec::kParam, ""}},
        {"--color", {"color", 1, Spec::kSpecial, ""}},
        {"--compat-options", {"compat_opts", 1, Spec::kParamUnion, ""}},
        // Aliases expand to arbitrary other options; honouring them
        // needs a full-argv reparse, which the hand-written parser
        // cannot do.  Explicit error instead of silent acceptance.
        {"--alias", {"_", 2, Spec::kExplicitError,
                     "--alias is not supported by this CLI"}},
        {"--preset-alias", {"_", 1, Spec::kExplicitError,
                            "--preset-alias is not supported by this CLI"}},
        // ---- Verbosity and Simulation Options (19 unknown) ----
        {"--quiet", {"quiet", 0, Spec::kSpecial, ""}},
        {"--no-quiet", {"quiet", 0, Spec::kSpecial, ""}},
        {"--no-warnings", {"no_warnings", 0, Spec::kParam, ""}},
        // --no-simulate / --print / --print-to-file: printjson patch.
        {"--ignore-no-formats-error",
         {"ignore_no_formats_error", 0, Spec::kParam, ""}},
        {"--no-ignore-no-formats-error",
         {"ignore_no_formats_error", 0, Spec::kParam, ""}},
        {"--no-download", {"skip_download", 0, Spec::kSpecial, ""}},
        {"--force-write-archive",
         {"force_write_download_archive", 0, Spec::kParam, ""}},
        {"--force-write-download-archive",
         {"force_write_download_archive", 0, Spec::kParam, ""}},
        {"--force-download-archive",
         {"force_write_download_archive", 0, Spec::kParam, ""}},
        {"--no-progress", {"noprogress", 0, Spec::kSpecial, ""}},
        {"--progress", {"noprogress", 0, Spec::kSpecial, ""}},
        {"--progress-template",
         {"progress_template", 1, Spec::kParamMerge, ""}},
        {"--progress-delta", {"progress_delta", 1, Spec::kSpecial, ""}},
        {"--verbose", {"verbose", 0, Spec::kParam, ""}},
        // No consumer dumps/writes intermediate pages anywhere in
        // the tree (the pre-existing --dump-intermediate-pages is
        // params-only; see REPORT known divergence).
        {"--dump-pages", {"dump_intermediate_pages", 0,
                          Spec::kExplicitError,
                          "--dump-pages is not supported: intermediate "
                          "pages are not dumped by this CLI"}},
        {"--write-pages", {"write_pages", 0, Spec::kExplicitError,
                           "--write-pages is not supported: intermediate "
                           "pages are not written by this CLI"}},
    };
    return kSpecs;
}

bool valid_wait_range(const std::string& s) {
    // Upstream: MIN[-MAX] seconds, parsed in YoutubeDL.__init__.
    auto num = [](const std::string& t, double* out) {
        if (t.empty()) return false;
        char* end = nullptr;
        double v = std::strtod(t.c_str(), &end);
        if (!end || *end != '\0' || !std::isfinite(v) || v < 0 ||
            v > 86400)
            return false;
        *out = v;
        return true;
    };
    size_t dash = s.find('-', 1);
    double lo = 0, hi = 0;
    if (dash == std::string::npos) return num(s, &lo);
    return num(s.substr(0, dash), &lo) &&
           num(s.substr(dash + 1), &hi) && hi >= lo;
}

}  // namespace

GeneralWireOutcome apply_general_option(
    CliOptions& opts, const std::string& name,
    const std::optional<std::string>& inline_val,
    const std::vector<std::string>& next_args) {
    GeneralWireOutcome out;
    auto it = specs().find(name);
    if (it == specs().end()) return out;  // not ours
    out.handled = true;
    const Spec& spec = it->second;

    if (spec.nargs == 0 && inline_val) {
        out.error = name + " option does not take a value";
        return out;
    }
    // Collect values: inline first, then following argv entries.
    std::vector<std::string> values;
    if (inline_val) values.push_back(*inline_val);
    while (static_cast<int>(values.size()) < spec.nargs) {
        size_t idx = values.size() - (inline_val ? 1 : 0);
        if (idx >= next_args.size()) {
            out.error = "option " + name + " requires a value";
            return out;
        }
        values.push_back(next_args[idx]);
        out.consumed_next = idx + 1;
    }

    if (spec.kind == Spec::kExplicitError) {
        out.error = spec.error;
        return out;
    }

    // Validate/convert through the OptionParser fragment.  For
    // flags the fragment is just the option itself.
    std::vector<std::string> frag = {name};
    frag.insert(frag.end(), values.begin(), values.end());
    std::string error;
    auto parsed = parse_fragment(name, spec.dest, frag, &error);
    if (!parsed) {
        out.error = error;
        return out;
    }
    Value value = to_value(*parsed);

    switch (spec.kind) {
        case Spec::kParam:
            set_param(opts, spec.dest, std::move(value));
            return out;
        case Spec::kParamAppend: {
            Value& obj = params_obj(opts);
            Value::Array arr;
            if (const Value* cur = obj.find(spec.dest);
                cur && cur->is_array())
                arr = cur->as_array();
            if (value.is_array())
                for (auto& e : value.as_array()) arr.push_back(e);
            obj.set(spec.dest, Value(std::move(arr)));
            return out;
        }
        case Spec::kParamUnion: {
            std::set<std::string> merged;
            Value& obj = params_obj(opts);
            if (const Value* cur = obj.find(spec.dest);
                cur && cur->is_array())
                for (const auto& e : cur->as_array())
                    if (e.is_string()) merged.insert(e.as_string());
            if (value.is_array())
                for (const auto& e : value.as_array())
                    if (e.is_string()) merged.insert(e.as_string());
            Value::Array arr;
            for (const auto& e : merged) arr.push_back(Value(e));
            obj.set(spec.dest, Value(std::move(arr)));
            return out;
        }
        case Spec::kParamMerge: {
            Value& obj = params_obj(opts);
            Value merged = Value::object({});
            if (const Value* cur = obj.find(spec.dest);
                cur && cur->is_object())
                merged = *cur;
            if (value.is_object())
                for (const auto& [k, v] : value.as_object())
                    merged.set(k, v);
            obj.set(spec.dest, std::move(merged));
            return out;
        }
        case Spec::kSpecial:
            break;
        case Spec::kExplicitError:
            return out;  // unreachable
    }

    // Special cases.
    if (name == "--no-js-runtimes") {
        opts.js_runtimes.clear();
    } else if (name == "--no-remote-components") {
        opts.remote_components.clear();
    } else if (name == "--wait-for-video") {
        if (!valid_wait_range(values[0])) {
            out.error = "invalid --wait-for-video value: " + values[0] +
                        " (expected MIN[-MAX] seconds)";
            return out;
        }
        set_param(opts, "wait_for_video", Value(values[0]));
    } else if (name == "--color") {
        // This CLI never emits ANSI colours, so never/no_color/
        // auto are already satisfied; "always" cannot be honoured.
        if (value.is_object()) {
            for (const auto& [stream, policy] : value.as_object()) {
                if (!policy.is_string())
                    continue;
                const std::string& pol = policy.as_string();
                if (pol == "always") {
                    out.error = "--color always is not supported: this "
                                "CLI does not emit coloured output";
                    return out;
                }
                // The OptionParser callback does not validate the
                // policy (upstream checks it in __init__); do it
                // here so a typo is not silently stored.
                if (pol != "auto" && pol != "never" &&
                    pol != "no_color" && pol != "auto-tty" &&
                    pol != "no_color-tty") {
                    out.error = "invalid --color policy: " + pol;
                    return out;
                }
                (void)stream;
            }
        }
        // Merge like kParamMerge.
        Value& obj = params_obj(opts);
        Value merged = Value::object({});
        if (const Value* cur = obj.find("color");
            cur && cur->is_object())
            merged = *cur;
        if (value.is_object())
            for (const auto& [k, v] : value.as_object()) merged.set(k, v);
        obj.set("color", std::move(merged));
    } else if (name == "--quiet" || name == "--no-quiet") {
        set_param(opts, "quiet", std::move(value));
    } else if (name == "--no-download") {
        opts.skip_download = true;
        set_param(opts, "skip_download", Value(true));
    } else if (name == "--no-progress" || name == "--progress") {
        set_param(opts, "noprogress", std::move(value));
        set_param(opts, "_noprogress_explicit", Value(true));
    } else if (name == "--progress-delta") {
        double delta = value.is_number() ? value.as_number() : -1;
        if (!std::isfinite(delta) || delta < 0 || delta > 86400) {
            out.error = "invalid --progress-delta value: " + values[0];
            return out;
        }
        set_param(opts, "progress_delta", Value(delta));
    }
    return out;
}

bool apply_general_short_option(CliOptions& opts, char c,
                                std::string* error) {
    const char* name = nullptr;
    switch (c) {
        case 'i': name = "--ignore-errors"; break;
        case 'q': name = "--quiet"; break;
        case 'v': name = "--verbose"; break;
        case 't':
            *error = "--preset-alias is not supported by this CLI";
            return true;
        default: return false;
    }
    auto out = apply_general_option(opts, name, std::nullopt, {});
    if (!out.error.empty()) *error = out.error;
    return true;
}

void apply_general_params(const CliOptions& opts, Value& params) {
    if (!opts.general_params.is_object()) return;
    for (const auto& [k, v] : opts.general_params.as_object()) {
        if (!k.empty() && k[0] == '_') continue;  // internal only
        params.set(k, v);
    }
}

bool general_param_bool(const CliOptions& opts, const char* key,
                        bool dflt) {
    if (!opts.general_params.is_object()) return dflt;
    return opts.general_params.get_bool(key, dflt);
}

bool general_ignore_errors(const CliOptions& opts) {
    return general_param_bool(opts, "ignoreerrors", false);
}

bool general_no_progress(const CliOptions& opts) {
    if (general_param_bool(opts, "_noprogress_explicit", false))
        return general_param_bool(opts, "noprogress", false);
    return general_param_bool(opts, "quiet", false);
}

}  // namespace ytdlp
