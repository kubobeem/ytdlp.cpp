// Tests for src/cli_tui.cpp menu construction (pure part only;
// the interactive loop needs a terminal).
#include "cli_tui.hpp"

#include "test_common.hpp"

using namespace ytdlp;

int main() {
    Value info = parse_json(
        R"({"title":"t","formats":[
          {"format_id":"140","ext":"m4a","vcodec":"none","acodec":"mp4a",
           "filesize":1000000,"url":"https://x/140"},
          {"format_id":"137","ext":"mp4","width":1920,"height":1080,
           "fps":30,"vcodec":"avc1","acodec":"none","filesize":50000000,"url":"https://x/137"},
          {"format_id":"18","ext":"mp4","width":640,"height":360,
           "vcodec":"avc1","acodec":"mp4a","url":"https://x/18"}
        ]})");
    auto choices = build_tui_choices(info);
    // 3 presets + 3 formats, formats best-first (reverse list order).
    CHECK_EQ(choices.size(), size_t{6});
    CHECK_EQ(choices[0].format_spec, "");
    CHECK_EQ(choices[1].format_spec, "bestaudio");
    CHECK(choices[1].extract_audio);
    CHECK_EQ(choices[1].audio_format, "mp3");
    CHECK_EQ(choices[2].format_spec, "bestaudio");
    CHECK(!choices[2].extract_audio);
    CHECK_EQ(choices[3].format_spec, "18");
    // Video-only picks merge with best audio so they have sound.
    CHECK_EQ(choices[4].format_spec, "137+bestaudio");
    CHECK(choices[4].label.find("1920x1080") != std::string::npos);
    CHECK_EQ(choices[5].format_spec, "140");
    CHECK(choices[5].label.find("audio") != std::string::npos);

    // No formats: presets only, no crash.
    auto bare = build_tui_choices(parse_json(R"({"title":"x"})"));
    CHECK_EQ(bare.size(), size_t{3});

    // --tui parses as a flag and does not eat the URL.
    auto parsed = parse_cli_args({"--tui", "https://example.com/v"});
    CHECK(parsed.options.has_value());
    CHECK(parsed.options->tui);
    CHECK_EQ(parsed.options->urls.size(), size_t{1});
    return test_finish("test_cli_tui");
}
