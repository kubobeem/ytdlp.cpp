// Interactive terminal UI (--tui). See cli_tui.hpp.
#include "cli_tui.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <iostream>
#include <sstream>

#if defined(_WIN32)
#include <conio.h>
#include <io.h>
#else
#include <sys/ioctl.h>
#include <termios.h>
#include <unistd.h>
#endif

namespace ytdlp {
namespace {

std::string fstr(const Value& v, const char* key) {
    const Value* f = v.find(key);
    if (!f) return "";
    if (f->is_string()) return f->as_string();
    if (f->is_number()) {
        double d = f->as_number();
        if (d == std::floor(d))
            return std::to_string(static_cast<long long>(d));
        std::ostringstream ss;
        ss << d;
        return ss.str();
    }
    return "";
}

double fnum(const Value& v, const char* key) {
    const Value* f = v.find(key);
    return (f && f->is_number()) ? f->as_number() : 0;
}

bool has_codec(const Value& v, const char* key) {
    std::string c = fstr(v, key);
    return !c.empty() && c != "none";
}

std::string human_size(double bytes) {
    if (bytes <= 0) return "";
    const char* units[] = {"B", "KiB", "MiB", "GiB"};
    int u = 0;
    while (bytes >= 1024 && u < 3) {
        bytes /= 1024;
        ++u;
    }
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%.1f%s", bytes, units[u]);
    return buf;
}

std::string pad(const std::string& s, size_t w) {
    if (s.size() >= w) return s.substr(0, w);
    return s + std::string(w - s.size(), ' ');
}

std::string format_row(const Value& f) {
    std::string res;
    double w = fnum(f, "width"), h = fnum(f, "height");
    if (w > 0 && h > 0)
        res = std::to_string(static_cast<long long>(w)) + "x" +
              std::to_string(static_cast<long long>(h));
    else if (h > 0)
        res = std::to_string(static_cast<long long>(h)) + "p";
    else if (!has_codec(f, "vcodec"))
        res = "audio";
    double fps = fnum(f, "fps");
    if (fps > 0)
        res += std::to_string(static_cast<long long>(fps)) + "fps";
    std::string size = human_size(fnum(f, "filesize"));
    if (size.empty()) size = human_size(fnum(f, "filesize_approx"));
    std::string note = fstr(f, "format_note");
    std::string row = pad(fstr(f, "format_id"), 8) + pad(fstr(f, "ext"), 6) +
                      pad(res, 14) + pad(fstr(f, "vcodec"), 14) +
                      pad(fstr(f, "acodec"), 14) + pad(size, 10) + note;
    while (!row.empty() && row.back() == ' ') row.pop_back();
    return row;
}

// ---- terminal handling ----

bool stdin_is_tty() {
#if defined(_WIN32)
    return _isatty(_fileno(stdin)) != 0;
#else
    return isatty(STDIN_FILENO) != 0;
#endif
}

struct RawMode {
    bool active = false;
#if !defined(_WIN32)
    termios saved{};
#endif
    RawMode() {
#if !defined(_WIN32)
        if (tcgetattr(STDIN_FILENO, &saved) == 0) {
            termios raw = saved;
            raw.c_lflag &= ~(ICANON | ECHO);
            raw.c_cc[VMIN] = 1;
            raw.c_cc[VTIME] = 0;
            active = tcsetattr(STDIN_FILENO, TCSANOW, &raw) == 0;
        }
#endif
    }
    ~RawMode() {
#if !defined(_WIN32)
        if (active) tcsetattr(STDIN_FILENO, TCSANOW, &saved);
#endif
    }
};

enum class Key { Up, Down, PageUp, PageDown, Home, End, Enter, Quit, Other };

Key read_key() {
#if defined(_WIN32)
    int c = _getch();
    if (c == 0 || c == 0xE0) {
        switch (_getch()) {
            case 72: return Key::Up;
            case 80: return Key::Down;
            case 73: return Key::PageUp;
            case 81: return Key::PageDown;
            case 71: return Key::Home;
            case 79: return Key::End;
            default: return Key::Other;
        }
    }
#else
    int c = std::getchar();
#endif
    switch (c) {
        case '\r':
        case '\n': return Key::Enter;
        case 'q':
        case 27: {
#if !defined(_WIN32)
            // Arrow keys arrive as ESC [ A/B/...; a bare ESC quits.
            if (c == 27) {
                int c2 = std::getchar();
                if (c2 == '[') {
                    switch (std::getchar()) {
                        case 'A': return Key::Up;
                        case 'B': return Key::Down;
                        case 'H': return Key::Home;
                        case 'F': return Key::End;
                        case '5': std::getchar(); return Key::PageUp;
                        case '6': std::getchar(); return Key::PageDown;
                        default: return Key::Other;
                    }
                }
            }
#endif
            return Key::Quit;
        }
        case 'k': return Key::Up;
        case 'j': return Key::Down;
        case 'g': return Key::Home;
        case 'G': return Key::End;
        default: return Key::Other;
    }
}

void term_size(int& rows, int& cols) {
    rows = 24;
    cols = 80;
#if !defined(_WIN32)
    winsize ws{};
    if (ioctl(STDOUT_FILENO, TIOCGWINSZ, &ws) == 0 && ws.ws_row > 0) {
        rows = ws.ws_row;
        cols = ws.ws_col > 0 ? ws.ws_col : 80;
        return;
    }
    const char* lines = std::getenv("LINES");
    int n = lines ? std::atoi(lines) : 0;
    if (n > 8) rows = n;
#endif
}

// Arrow-key menu; returns the chosen index or -1 on quit.
// Falls back to a numbered prompt when stdin is not a terminal.
int pick(const std::string& title, const std::vector<TuiChoice>& choices) {
    if (choices.empty()) return -1;
    if (!stdin_is_tty()) {
        std::cout << title << "\n";
        for (size_t i = 0; i < choices.size(); ++i)
            std::cout << "  " << (i + 1) << ") " << choices[i].label << "\n";
        std::cout << "Number (0 = back): " << std::flush;
        std::string line;
        if (!std::getline(std::cin, line)) return -1;
        int n = std::atoi(line.c_str());
        return (n >= 1 && n <= static_cast<int>(choices.size())) ? n - 1 : -1;
    }
    RawMode raw;
    // Alternate screen + hidden cursor: redraws replace the menu
    // instead of scrolling it into the scrollback (Termux showed
    // menus stacking up when the list was taller than the screen).
    std::cout << "\033[?1049h\033[?25l" << std::flush;
    struct ScreenGuard {
        ~ScreenGuard() { std::cout << "\033[?25h\033[?1049l" << std::flush; }
    } guard;
    size_t sel = 0;
    while (true) {
        int rows, cols;
        term_size(rows, cols);
        const size_t page =
            static_cast<size_t>(std::max(5, rows - 6));
        size_t start = sel >= page ? sel - page + 1 : 0;
        size_t end = std::min(choices.size(), start + page);
        auto clip = [&](const std::string& line) {
            return line.size() > static_cast<size_t>(cols - 3)
                       ? line.substr(0, static_cast<size_t>(cols - 3))
                       : line;
        };
        std::cout << "\033[H" << clip(title) << "\033[K\n"
                  << "  (up/down or j/k, Enter = download, q = back)"
                     "\033[K\n\033[K\n";
        for (size_t i = start; i < end; ++i) {
            if (i == sel)
                std::cout << "\033[7m> " << clip(choices[i].label)
                          << "\033[0m\033[K\n";
            else
                std::cout << "  " << clip(choices[i].label) << "\033[K\n";
        }
        std::cout << "\033[K\n  " << (sel + 1) << "/" << choices.size()
                  << "\033[K\033[J" << std::flush;
        switch (read_key()) {
            case Key::Up: sel = sel ? sel - 1 : choices.size() - 1; break;
            case Key::Down: sel = (sel + 1) % choices.size(); break;
            case Key::PageUp: sel = sel >= page ? sel - page : 0; break;
            case Key::PageDown:
                sel = std::min(choices.size() - 1, sel + page);
                break;
            case Key::Home: sel = 0; break;
            case Key::End: sel = choices.size() - 1; break;
            case Key::Enter: return static_cast<int>(sel);
            case Key::Quit: return -1;
            default: break;
        }
    }
}

// Options the user gave alongside --tui, forwarded to both the
// extraction and the download run_cli() calls.
std::vector<std::string> forwarded_args(const CliOptions& opts) {
    std::vector<std::string> args = {"--no-update-check"};
    if (!opts.cookies_file.empty())
        args.insert(args.end(), {"--cookies", opts.cookies_file});
    if (!opts.cookies_from_browser.empty())
        args.insert(args.end(),
                    {"--cookies-from-browser", opts.cookies_from_browser});
    if (opts.user_agent && !opts.user_agent->empty())
        args.insert(args.end(), {"--user-agent", *opts.user_agent});
    if (opts.output_template != "%(title)s [%(id)s].%(ext)s")
        args.insert(args.end(), {"-o", opts.output_template});
    if (opts.force_overwrites) args.push_back("--force-overwrites");
    return args;
}

}  // namespace

std::vector<TuiChoice> build_tui_choices(const Value& info) {
    std::vector<TuiChoice> choices = {
        {"Best (video+audio merge)", "", false, ""},
        {"Best audio -> mp3", "bestaudio", true, "mp3"},
        {"Best audio (as-is)", "bestaudio", false, ""},
    };
    auto formats = info_formats(info);
    // yt-dlp lists formats worst-first; the menu reads best-first.
    for (auto it = formats.rbegin(); it != formats.rend(); ++it) {
        std::string id = fstr(*it, "format_id");
        if (id.empty()) continue;
        std::string spec = id;
        bool video_only = has_codec(*it, "vcodec") &&
                          !has_codec(*it, "acodec");
        if (video_only) spec += "+bestaudio";
        choices.push_back({format_row(*it), spec, false, ""});
    }
    return choices;
}

int run_tui(const CliOptions& opts, const CliDeps& deps) {
    std::vector<std::string> pending = opts.urls;
    while (true) {
        std::string url;
        if (!pending.empty()) {
            url = pending.front();
            pending.erase(pending.begin());
        } else {
            std::cout << "URL (empty = quit): " << std::flush;
            if (!std::getline(std::cin, url)) return 0;
            size_t b = url.find_first_not_of(" \t\r\n");
            size_t e = url.find_last_not_of(" \t\r\n");
            url = b == std::string::npos ? "" : url.substr(b, e - b + 1);
            if (url.empty()) return 0;
        }
        std::cout << "Extracting " << url << " ...\n" << std::flush;
        std::vector<std::string> args = {"-j"};
        auto fwd = forwarded_args(opts);
        args.insert(args.end(), fwd.begin(), fwd.end());
        args.push_back(url);
        std::ostringstream captured;
        int rc = run_cli(args, deps, captured, std::cerr);
        if (rc != 0) continue;
        Value info;
        try {
            info = parse_json(captured.str());
        } catch (...) {
            std::cerr << "ERROR: could not parse extractor output\n";
            continue;
        }
        if (const Value* entries = info.find("entries");
            entries && entries->is_array() && !entries->as_array().empty()) {
            std::cout << "Playlist with " << entries->as_array().size()
                      << " entries; showing the first one.\n";
            info = entries->as_array().front();
        }
        std::string title = fstr(info, "title");
        auto choices = build_tui_choices(info);
        int sel = pick(title.empty() ? url : title, choices);
        if (sel < 0) continue;
        const TuiChoice& choice = choices[static_cast<size_t>(sel)];
        std::vector<std::string> dl = fwd;
        if (!choice.format_spec.empty())
            dl.insert(dl.end(), {"-f", choice.format_spec});
        if (choice.extract_audio) {
            dl.push_back("-x");
            if (!choice.audio_format.empty())
                dl.insert(dl.end(),
                          {"--audio-format", choice.audio_format});
        }
        dl.push_back(url);
        run_cli(dl, deps, std::cout, std::cerr);
        std::cout << "\n";
    }
}

}  // namespace ytdlp
