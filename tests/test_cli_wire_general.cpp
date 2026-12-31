// Tests for src/cli_wire_general.cpp: general/verbosity long
// options wired into the hand-written CLI parser.  Parse-level
// only (plus params merge); no network, no fixtures.
#include "cli.hpp"
#include "cli_wire_general.hpp"

#include <string>
#include <vector>

#include "test_common.hpp"

using namespace ytdlp;

namespace {

CliParseResult parse(std::vector<std::string> args) {
    return parse_cli_args(args);
}

const Value* param(const CliOptions& o, const char* key) {
    return o.general_params.find(key);
}

bool param_is_bool(const CliOptions& o, const char* key, bool v) {
    const Value* p = param(o, key);
    return p && p->is_bool() && p->as_bool() == v;
}

bool param_is_string(const CliOptions& o, const char* key,
                     const std::string& v) {
    const Value* p = param(o, key);
    return p && p->is_string() && p->as_string() == v;
}

}  // namespace

int main() {
    // --- ignoreerrors family (4) ---
    {
        auto r = parse({"--ignore-errors", "http://x/"});
        CHECK(r.options.has_value());
        CHECK(param_is_bool(*r.options, "ignoreerrors", true));
        CHECK(general_ignore_errors(*r.options));
        CHECK_EQ(r.options->urls.size(), size_t(1));
    }
    {
        auto r = parse({"-i", "http://x/"});
        CHECK(r.options.has_value());
        CHECK(general_ignore_errors(*r.options));
    }
    {
        auto r = parse({"--no-abort-on-error", "http://x/"});
        CHECK(r.options.has_value());
        CHECK(param_is_string(*r.options, "ignoreerrors",
                              "only_download"));
        CHECK(!general_ignore_errors(*r.options));
    }
    for (const char* flag : {"--abort-on-error", "--no-ignore-errors"}) {
        auto r = parse({"--ignore-errors", flag, "http://x/"});
        CHECK(r.options.has_value());
        CHECK(param_is_bool(*r.options, "ignoreerrors", false));
    }

    // --- allowed extractors: callback list, accumulates ---
    {
        auto r = parse({"--ies", "youtube,generic", "--use-extractors",
                        "vimeo", "http://x/"});
        CHECK(r.options.has_value());
        const Value* p = param(*r.options, "allowed_extractors");
        CHECK(p && p->is_array() && p->as_array().size() == 3);
        CHECK(p && p->as_array()[0].as_string() == "youtube");
        CHECK(p && p->as_array()[2].as_string() == "vimeo");
    }
    {
        // Inline value form.
        auto r = parse({"--ies=youtube", "http://x/"});
        CHECK(r.options.has_value());
        const Value* p = param(*r.options, "allowed_extractors");
        CHECK(p && p->is_array() && p->as_array().size() == 1);
    }

    // --- simple params ---
    {
        auto r = parse({"--force-generic-extractor", "--flat-playlist",
                        "--live-from-start", "--mark-watched",
                        "--default-search", "ytsearch", "http://x/"});
        CHECK(r.options.has_value());
        CHECK(param_is_bool(*r.options, "force_generic_extractor", true));
        CHECK(param_is_string(*r.options, "extract_flat", "in_playlist"));
        CHECK(param_is_bool(*r.options, "live_from_start", true));
        CHECK(param_is_bool(*r.options, "mark_watched", true));
        CHECK(param_is_string(*r.options, "default_search", "ytsearch"));
    }
    {
        auto r = parse({"--flat-playlist", "--no-flat-playlist",
                        "--live-from-start", "--no-live-from-start",
                        "--mark-watched", "--no-mark-watched",
                        "http://x/"});
        CHECK(r.options.has_value());
        CHECK(param_is_bool(*r.options, "extract_flat", false));
        CHECK(param_is_bool(*r.options, "live_from_start", false));
        CHECK(param_is_bool(*r.options, "mark_watched", false));
    }

    // --- config / plugin no-ops and explicit errors ---
    for (const char* flag : {"--ignore-config", "--no-config"}) {
        auto r = parse({flag, "http://x/"});
        CHECK(r.options.has_value());
        CHECK(param_is_bool(*r.options, "ignoreconfig", true));
    }
    {
        auto r = parse({"--no-config-locations", "--no-plugin-dirs",
                        "http://x/"});
        CHECK(r.options.has_value());
        const Value* loc = param(*r.options, "config_locations");
        CHECK(loc && loc->is_null());
        const Value* pd = param(*r.options, "plugin_dirs");
        CHECK(pd && pd->is_array() && pd->as_array().empty());
    }
    for (auto args : {std::vector<std::string>{"--config-locations",
                                               "foo.conf", "http://x/"},
                      std::vector<std::string>{"--plugin-dirs", "/tmp/p",
                                               "http://x/"},
                      std::vector<std::string>{"--update-to",
                                               "stable@v1", "http://x/"},
                      std::vector<std::string>{"--alias", "foo",
                                               "-x", "http://x/"},
                      std::vector<std::string>{"--preset-alias", "mp3",
                                               "http://x/"}}) {
        auto r = parse(args);
        CHECK(!r.options.has_value());
        CHECK(r.error.find("not supported") != std::string::npos);
    }

    // --- reset options clear earlier values ---
    {
        auto r = parse({"--js-runtimes", "node", "--no-js-runtimes",
                        "--remote-components", "ejs:github",
                        "--no-remote-components", "http://x/"});
        CHECK(r.options.has_value());
        CHECK(r.options->js_runtimes.empty());
        CHECK(r.options->remote_components.empty());
    }

    // --- wait-for-video validation ---
    {
        auto r = parse({"--wait-for-video", "60-300", "http://x/"});
        CHECK(r.options.has_value());
        CHECK(param_is_string(*r.options, "wait_for_video", "60-300"));
    }
    for (const char* bad : {"abc", "-5", "300-60", "1e9", ""}) {
        auto r = parse({"--wait-for-video", bad, "http://x/"});
        CHECK(!r.options.has_value());
    }
    {
        auto r = parse({"--wait-for-video", "60", "--no-wait-for-video",
                        "http://x/"});
        CHECK(r.options.has_value());
        const Value* p = param(*r.options, "wait_for_video");
        CHECK(p && p->is_null());
    }

    // --dump-pages/--write-pages have a consumer in cli_run
    // (intermediate-page dump/write), so they parse.
    for (const char* flag : {"--dump-pages", "--write-pages"}) {
        auto r = parse({flag, "http://x/"});
        CHECK(r.options.has_value());
    }

    // --- color ---
    {
        auto r = parse({"--no-colors", "http://x/"});
        CHECK(r.options.has_value());
        const Value* p = param(*r.options, "color");
        CHECK(p && p->is_object());
        CHECK(p && p->get_string("stdout") == "no_color");
    }
    {
        auto r = parse({"--color", "stderr:never", "http://x/"});
        CHECK(r.options.has_value());
        const Value* p = param(*r.options, "color");
        CHECK(p && p->get_string("stderr") == "never");
    }
    {
        // The CLI colour filter honours "always" (ANSI on
        // WARNING/ERROR lines), so it parses and mirrors.
        auto r = parse({"--color", "always", "http://x/"});
        CHECK(r.options.has_value());
        const Value* p = param(*r.options, "color");
        CHECK(p && p->get_string("stdout") == "always");
    }
    {
        auto r = parse({"--color", "bogus-policy", "http://x/"});
        CHECK(!r.options.has_value());  // OptionParser choice check
    }

    // --- compat options: set union across repeats ---
    {
        auto r = parse({"--compat-options", "no-live-chat",
                        "--compat-options", "no-live-chat,filename-sanitization",
                        "http://x/"});
        CHECK(r.options.has_value());
        const Value* p = param(*r.options, "compat_opts");
        CHECK(p && p->is_array() && p->as_array().size() == 2);
    }

    // --- verbosity / simulation ---
    {
        auto r = parse({"-q", "http://x/"});
        CHECK(r.options.has_value());
        CHECK(param_is_bool(*r.options, "quiet", true));
        CHECK(general_no_progress(*r.options));  // quiet implies it
    }
    {
        auto r = parse({"--quiet", "--progress", "http://x/"});
        CHECK(r.options.has_value());
        CHECK(!general_no_progress(*r.options));  // explicit wins
    }
    {
        auto r = parse({"--no-progress", "--no-quiet", "http://x/"});
        CHECK(r.options.has_value());
        CHECK(general_no_progress(*r.options));
        CHECK(param_is_bool(*r.options, "quiet", false));
    }
    {
        auto r = parse({"-v", "--no-warnings", "http://x/"});
        CHECK(r.options.has_value());
        CHECK(param_is_bool(*r.options, "verbose", true));
        CHECK(param_is_bool(*r.options, "no_warnings", true));
    }
    {
        auto r = parse({"--ignore-no-formats-error", "http://x/"});
        CHECK(r.options.has_value());
        CHECK(param_is_bool(*r.options, "ignore_no_formats_error", true));
        auto r2 = parse({"--ignore-no-formats-error",
                         "--no-ignore-no-formats-error", "http://x/"});
        CHECK(param_is_bool(*r2.options, "ignore_no_formats_error",
                            false));
    }
    {
        auto r = parse({"--no-download", "http://x/"});
        CHECK(r.options.has_value());
        CHECK(r.options->skip_download);
    }
    for (const char* flag : {"--force-write-archive",
                             "--force-write-download-archive",
                             "--force-download-archive"}) {
        auto r = parse({flag, "http://x/"});
        CHECK(r.options.has_value());
        CHECK(param_is_bool(*r.options,
                            "force_write_download_archive", true));
    }
    {
        auto r = parse({"--progress-template", "download:%(progress)s",
                        "--progress-delta", "0.5", "http://x/"});
        CHECK(r.options.has_value());
        const Value* pt = param(*r.options, "progress_template");
        CHECK(pt && pt->is_object() &&
              pt->get_string("download") == "%(progress)s");
        const Value* pd = param(*r.options, "progress_delta");
        CHECK(pd && pd->is_number() && pd->as_number() == 0.5);
    }
    for (const char* bad : {"-1", "abc", "1e9"}) {
        auto r = parse({"--progress-delta", bad, "http://x/"});
        CHECK(!r.options.has_value());
    }

    // --- flag=value and missing value are errors, not silent ---
    {
        auto r = parse({"--quiet=yes", "http://x/"});
        CHECK(!r.options.has_value());
        CHECK(r.error.find("does not take a value") !=
              std::string::npos);
    }
    {
        auto r = parse({"--default-search"});
        CHECK(!r.options.has_value());
        CHECK(r.error.find("requires a value") != std::string::npos);
    }
    {
        auto r = parse({"-t", "mp3", "http://x/"});
        CHECK(!r.options.has_value());
    }

    // --- neighbours owned elsewhere parse; unknown stays error ---
    for (const char* flag : {"--no-update", "--no-simulate"}) {
        auto r = parse({flag, "http://x/"});
        CHECK(r.options.has_value());
    }
    {
        // --print takes the next arg as its template.
        auto r = parse({"--print", "%(id)s", "http://x/"});
        CHECK(r.options.has_value());
        CHECK_EQ(r.options->urls.size(), size_t(1));
    }
    {
        auto r = parse({"--definitely-not-an-option", "http://x/"});
        CHECK(!r.options.has_value());
    }

    // --- params merge strips internal keys ---
    {
        auto r = parse({"--quiet", "--no-progress", "http://x/"});
        CHECK(r.options.has_value());
        Value params = Value::object({});
        apply_general_params(*r.options, params);
        CHECK(params.get_bool("quiet"));
        CHECK(params.get_bool("noprogress"));
        CHECK(!params.contains("_noprogress_explicit"));
    }

    return test_finish("test_cli_wire_general");
}
