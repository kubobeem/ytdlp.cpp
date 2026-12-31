// ytdlp-cpp executable entry point. All logic lives in cli.cpp so
// tests can drive run_cli() with fixture fetchers.
#include <iostream>
#include <memory>
#include <string>
#include <vector>

#include "cli.hpp"
#include "cli_tui.hpp"

int main(int argc, char** argv) {
    std::vector<std::string> args(argv + 1, argv + argc);
    // --user-agent / --cookies must reach the HTTP layer before
    // extraction starts; parse once here to build deps, run_cli
    // parses again for real.
    ytdlp::CliOptions opts;
    if (auto parsed = ytdlp::parse_cli_args(args); parsed.options)
        opts = *parsed.options;
    std::shared_ptr<ytdlp::YoutubeDLCookieJar> jar;
    if (!opts.help && !opts.version) {
        try {
            if (auto loaded = ytdlp::load_cli_cookies(opts)) jar = *loaded;
        } catch (const std::exception& ex) {
            std::cerr << "ERROR: " << ex.what() << "\n";
            return 1;
        }
    }
    ytdlp::CliDeps deps = ytdlp::make_default_cli_deps(opts.user_agent, jar, opts.socket_timeout, opts.sleep_interval_requests, opts.progress_with_newline);
    int rc = opts.tui ? ytdlp::run_tui(opts, deps)
                      : ytdlp::run_cli(args, deps, std::cout, std::cerr);
    // yt-dlp --cookies: dump the (possibly updated) jar back to file.
    if (jar && !opts.cookies_file.empty()) {
        try {
            ytdlp::save_cli_cookies(opts, deps.cookie_jar);
        } catch (const std::exception& ex) {
            std::cerr << "ERROR: " << ex.what() << "\n";
            if (rc == 0) rc = 1;
        }
    }
    return rc;
}
