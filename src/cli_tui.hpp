// Interactive terminal UI (--tui): type a URL, pick a format with
// the arrow keys, download. A thin layer over run_cli(): extraction
// goes through -j, the download through -f, so every extractor and
// downloader the CLI supports works here unchanged.
#pragma once

#include <string>
#include <vector>

#include "cli.hpp"
#include "infodict.hpp"

namespace ytdlp {

// One selectable row in the format menu.
struct TuiChoice {
    std::string label;         // menu row text
    std::string format_spec;   // -f spec ("" = CLI default best)
    bool extract_audio = false;
    std::string audio_format;  // --audio-format when extract_audio
};

// Presets first (best merge, best audio as mp3, best audio as-is),
// then every format best-first. Video-only formats get
// "+bestaudio" appended so picking one still yields sound.
std::vector<TuiChoice> build_tui_choices(const Value& info);

// Run the interactive loop. Uses stdin/stdout directly (raw mode
// when attached to a terminal, numbered prompts otherwise).
// Returns a process exit code.
int run_tui(const CliOptions& opts, const CliDeps& deps);

}  // namespace ytdlp
