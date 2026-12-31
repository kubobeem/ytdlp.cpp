// ytdlp-cpp executable entry point. All logic lives in cli.cpp so
// tests can drive run_cli() with fixture fetchers.
#include <iostream>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "cli.hpp"
#include "cli_tui.hpp"

int main(int argc, char** argv) {
    std::vector<std::string> args(argv + 1, argv + argc);
    // --user-agent / --cookies must reach the HTTP layer before
    // extraction starts; parse once here to build deps and hand
    // the result to run_cli (no second parse).
    ytdlp::CliParseResult parsed = ytdlp::parse_cli_args(args);
    // Usage error / --help / --version need no cookies, no HTTP
    // session and no worker thread: answer straight away.
    if (!parsed.options || parsed.options->help ||
        parsed.options->version)
        return ytdlp::run_cli(args, std::move(parsed), ytdlp::CliDeps{},
                              std::cout, std::cerr);
    ytdlp::CliOptions opts = *parsed.options;
    std::shared_ptr<ytdlp::YoutubeDLCookieJar> jar;
    if (!opts.help && !opts.version) {
        try {
            if (auto loaded = ytdlp::load_cli_cookies(opts)) jar = *loaded;
        } catch (const std::exception& ex) {
            std::cerr << "ERROR: " << ex.what() << "\n";
            return 1;
        }
    }
    if (!opts.help && !opts.version &&
        opts.headers.count("cookie")) {
        // Upstream deprecates header cookies: scope them to the
        // input URL hosts in the jar, never send them unscoped.
        if (!jar) jar = std::make_shared<ytdlp::YoutubeDLCookieJar>();
        ytdlp::apply_cli_header_cookies(opts, *jar);
        std::cerr << "WARNING: Passing cookies as a header is a "
                     "potential security risk; they will be scoped "
                     "to the domain of the downloaded urls. Please "
                     "consider loading cookies from a file or "
                     "browser instead.\n";
    }
    ytdlp::CliDeps deps = ytdlp::make_default_cli_deps(
        opts.user_agent.value_or(""), jar, opts.socket_timeout,
        opts.sleep_interval_requests, opts.progress_with_newline,
        opts.proxy, opts.source_address,
        ytdlp::cli_http_headers(opts), opts.network,
        opts.download_wire);
    int rc = opts.tui ? ytdlp::run_tui(opts, deps)
                      : ytdlp::run_cli(args, std::move(parsed), deps,
                                       std::cout, std::cerr);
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
