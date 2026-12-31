// Tests for cli_wire_post (worker 8/8): postprocessor / exec /
// sponsorblock-title / update / extractor-args / deprecated tail.
#include "test_common.hpp"

#include "cli.hpp"
#include "cli_wire_post.hpp"

using namespace ytdlp;

namespace {
bool parse1(CliWirePostOptions& o, const std::string& name,
            const std::string& v = "") {
    std::string err;
    std::vector<std::string> vals;
    if (cli_wire_post_arity(name) == 1) vals.push_back(v);
    return cli_wire_post_parse(o, name, vals, &err);
}
}  // namespace

int main() {
    // Arity / ownership: 56 long forms owned, others not.
    CHECK_EQ(cli_wire_post_arity("--exec"), 1);
    CHECK_EQ(cli_wire_post_arity("--keep-video"), 0);
    CHECK_EQ(cli_wire_post_arity("--replace-in-metadata"), 3);
    CHECK_EQ(cli_wire_post_arity("--sponskrub"), 0);
    CHECK_EQ(cli_wire_post_arity("--proxy"), -1);
    CHECK_EQ(cli_wire_post_arity("--remux-video"), -1);  // postproc patch

    CliWirePostOptions o;
    std::string err;
    // --ppa: shlex argv list, key lowercased, appends.
    CHECK(parse1(o, "--ppa", "Merger+ffmpeg_i1:-v quiet"));
    CHECK(parse1(o, "--postprocessor-args", "ffmpeg:-ss 1 'a b'"));
    CHECK_EQ(o.postprocessor_args["merger+ffmpeg_i1"].size(), size_t(2));
    CHECK_EQ(o.postprocessor_args["ffmpeg"][2], std::string("a b"));
    CHECK(!parse1(o, "--ppa", "no-colon"));
    CHECK(!parse1(o, "--ppa", "bad name:-v"));
    CHECK(!parse1(o, "--ppa", "ffmpeg:'unterminated"));

    // Flags and choices.
    CHECK(parse1(o, "--keep-video"));
    CHECK(parse1(o, "--no-keep-video"));
    CHECK(o.keepvideo && !*o.keepvideo);
    CHECK(parse1(o, "--no-post-overwrites"));
    CHECK(o.nopostoverwrites && *o.nopostoverwrites);
    CHECK(parse1(o, "--xattr"));
    CHECK(parse1(o, "--force-keyframes-at-cuts"));
    CHECK(parse1(o, "--fixup", "detect_or_warn"));
    CHECK(!parse1(o, "--fixup", "sometimes"));
    CHECK(parse1(o, "--ffmpeg-location", "/opt/ff bin/ffmpeg"));
    CHECK(!parse1(o, "--ffmpeg-location", "/opt/ff\nrm -rf /"));
    CHECK(parse1(o, "--metadata-from-title", "%(artist)s - %(title)s"));

    // --exec: when parsing, --no-exec clears.
    CHECK(parse1(o, "--exec", "echo {}"));
    CHECK(parse1(o, "--exec", "before_dl:echo pre"));
    CHECK_EQ(o.exec_cmd["after_move"].size(), size_t(1));
    CHECK_EQ(o.exec_cmd["before_dl"].size(), size_t(1));
    CHECK(parse1(o, "--no-exec"));
    CHECK(o.exec_cmd.empty());
    CHECK(parse1(o, "--exec", "echo {}"));

    // --remove-chapters regex validation + reset.
    CHECK(parse1(o, "--remove-chapters", "^Intro$"));
    CHECK(!parse1(o, "--remove-chapters", "(["));
    CHECK(parse1(o, "--no-remove-chapters"));
    CHECK(o.remove_chapters.empty() && o.remove_chapters_set);

    // --use-postprocessor.
    CHECK(parse1(o, "--use-postprocessor", "MyPP:when=playlist;opt=1"));
    CHECK_EQ(o.add_postprocessors.size(), size_t(1));
    CHECK_EQ(o.add_postprocessors[0].get_string("key"),
             std::string("My"));
    CHECK(!parse1(o, "--use-postprocessor", "X:when=whenever"));
    CHECK(!parse1(o, "--use-postprocessor", "X:noequals"));

    // --replace-in-metadata (3 values, when prefix).
    CHECK(cli_wire_post_parse(
        o, "--replace-in-metadata",
        {"post_process:title", "^a", "b"}, &err));
    CHECK_EQ(o.replace_in_metadata["post_process"][0][0],
             std::string("title"));
    CHECK(!cli_wire_post_parse(o, "--replace-in-metadata",
                               {"title", "([", "b"}, &err));

    // --extractor-args: config-verified semantics.
    CHECK(parse1(o, "--extractor-args",
                 "youtube:player-client=web\\,tv;skip=dash"));
    const Value* yt = o.extractor_args.find("youtube");
    CHECK(yt && yt->is_object());
    const Value* pc = yt ? yt->find("player_client") : nullptr;
    CHECK(pc && pc->as_array().size() == 1);
    CHECK_EQ(pc->as_array()[0].as_string(), std::string("web,tv"));
    CHECK(!parse1(o, "--extractor-args", ":a=1"));

    // Deprecated tail: accepted, recorded, no effect.
    CHECK(parse1(o, "--sponskrub"));
    CHECK(parse1(o, "--cn-verification-proxy"));
    CHECK_EQ(o.deprecated_options.size(), size_t(2));

    // --update-to: explicit error, not silently ignored.
    CHECK(!parse1(o, "--update-to", "nightly@2026.01.01"));

    // Params encoding.
    Value params = Value::object({});
    params.set("parse_metadata",
               Value(Value::Array({Value("%(title)s:%(x)s")})));
    cli_wire_post_apply_params(o, params);
    CHECK(params.find("postprocessor_args") != nullptr);
    CHECK(params.find("keepvideo") != nullptr);
    CHECK(params.find("exec_cmd") != nullptr);
    CHECK(params.find("extractor_args") != nullptr);
    CHECK(params.find("deprecated_options") != nullptr);
    const Value* pm = params.find("parse_metadata");
    CHECK(pm && pm->is_object() && pm->find("pre_process") &&
          pm->find("post_process"));

    // Exec expansion: quoting, conversions, credential refusal.
    Value info = Value::object({
        {"title", Value("a'; rm -rf / #")},
        {"duration", Value(42)},
        {"webpage_url", Value("https://example.invalid/?token=x")},
    });
    auto ex = cli_wire_expand_exec("echo {} %(title)q %(duration)d",
                                   info, "/tmp/a b.mp4", &err);
    CHECK(ex.has_value());
    CHECK_EQ(*ex, std::string("echo '/tmp/a b.mp4' "
                              "'a'\\''; rm -rf / #' 42"));
    auto appended = cli_wire_expand_exec("echo done", info,
                                         "/tmp/x.mp4", &err);
    CHECK_EQ(*appended, std::string("echo done '/tmp/x.mp4'"));
    CHECK(!cli_wire_expand_exec("echo %(title)s", info, "/tmp/x", &err));
    CHECK(!cli_wire_expand_exec("echo %(webpage_url)q", info,
                                "/tmp/x", &err));
    CHECK(!cli_wire_expand_exec("echo %(missing)q", info, "/tmp/x",
                                &err));

    // Exec runner injection (no shell spawned in tests).
    std::vector<std::string> ran;
    CHECK(cli_wire_run_exec(
        o, "after_move", info, "/tmp/x.mp4",
        [&ran](const std::string& c) { ran.push_back(c); return 0; },
        &err));
    CHECK_EQ(ran.size(), size_t(1));
    CHECK(!cli_wire_run_exec(
        o, "after_move", info, "/tmp/x.mp4",
        [](const std::string&) { return 3; }, &err));

    // Real-CLI dispatch through parse_cli_args.
    auto parsed = parse_cli_args({"--ppa", "ffmpeg:-v quiet", "-k",
                                  "--exec", "echo {}",
                                  "--extractor-args", "youtube:a=1",
                                  "--split-tracks",
                                  "https://example.invalid/v"});
    CHECK(parsed.options.has_value());
    CHECK(parsed.options && parsed.options->split_chapters);
    CHECK(parsed.options && parsed.options->post_wire.keepvideo &&
          *parsed.options->post_wire.keepvideo);
    auto bad = parse_cli_args({"--update-to", "nightly",
                               "https://example.invalid/v"});
    CHECK(!bad.options.has_value());
    auto flagval = parse_cli_args({"--keep-video=yes",
                                   "https://example.invalid/v"});
    CHECK(!flagval.options.has_value());

    return test_finish("cli_wire_post");
}
