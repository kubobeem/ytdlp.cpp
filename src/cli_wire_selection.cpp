// See cli_wire_selection.hpp.
#include "cli_wire_selection.hpp"

#include <algorithm>
#include <cerrno>
#include <cstdlib>
#include <regex>
#include <set>

#include "utils_parse.hpp"  // parse_bytes

namespace ytdlp {
namespace {

constexpr long long kSaturate = 1LL << 60;

// Saturating integer parse for playlist spec numbers: upstream
// uses Python big ints, so a huge literal is simply out of range
// (empty selection), never an exception or a wrap to "from start".
long long saturating_ll(const std::string& s) {
    errno = 0;
    char* end = nullptr;
    long long v = std::strtoll(s.c_str(), &end, 10);
    if (errno == ERANGE)
        return (!s.empty() && s[0] == '-') ? -kSaturate : kSaturate;
    if (v > kSaturate) return kSaturate;
    if (v < -kSaturate) return -kSaturate;
    return v;
}

// Strict CLI integer (optparse int semantics incl. 0x/0o/0b via
// base 0). Returns nullopt on junk/overflow.
std::optional<long long> parse_cli_int(const std::string& s) {
    if (s.empty()) return std::nullopt;
    // Python int(x, 0) rejects leading-zero decimals ("010");
    // strtoll base 0 would read them as octal. Reject to match.
    size_t i = (s[0] == '+' || s[0] == '-') ? 1 : 0;
    if (s.size() > i + 1 && s[i] == '0' &&
        s[i + 1] >= '0' && s[i + 1] <= '9')
        return std::nullopt;
    errno = 0;
    char* end = nullptr;
    long long v = std::strtoll(s.c_str(), &end, 0);
    if (errno == ERANGE || !end || *end != '\0' || end == s.c_str())
        return std::nullopt;
    return v;
}

struct SpecSegment {
    bool is_slice = false;
    long long single = 0;
    std::optional<long long> start, stop, step;
    bool stop_inf = false;  // literal "inf" (+inf), not "infinite"
};

// Parse one spec; on error returns the upstream-style message in
// *error and an empty vector.
std::vector<SpecSegment> parse_spec(const std::string& spec,
                                    std::string* error) {
    static const std::regex kRe(
        R"(^([+-]?\d+)?([:-]([+-]?\d+|inf(?:inite)?)?(?::([+-]?\d+))?)?$)");
    std::vector<SpecSegment> out;
    size_t pos = 0;
    while (true) {
        size_t comma = spec.find(',', pos);
        std::string segment = spec.substr(
            pos, comma == std::string::npos ? std::string::npos
                                            : comma - pos);
        if (segment.empty()) {
            *error = "There is two or more consecutive commas";
            return {};
        }
        std::smatch m;
        if (!std::regex_match(segment, m, kRe)) {
            *error = "'" + segment + "' is not a valid specification";
            return {};
        }
        SpecSegment item;
        std::string start_s = m[1].str(), range_s = m[2].str(),
                    end_s = m[3].str(), step_s = m[4].str();
        if (!range_s.empty()) {
            item.is_slice = true;
            if (!start_s.empty()) item.start = saturating_ll(start_s);
            if (end_s == "inf") {
                item.stop_inf = true;
            } else if (!end_s.empty() && end_s != "infinite") {
                item.stop = saturating_ll(end_s);
            }
            // "infinite": float() fails upstream, so it is an
            // open end (None), unlike "inf" which is +inf.
            if (!step_s.empty()) item.step = saturating_ll(step_s);
            if (item.step && *item.step == 0) {
                *error = "Step in '" + segment + "' cannot be zero";
                return {};
            }
        } else {
            item.single = saturating_ll(start_s);
        }
        out.push_back(item);
        if (comma == std::string::npos) break;
        pos = comma + 1;
    }
    return out;
}

void append_slice_indices(const SpecSegment& seg, long long total,
                          std::vector<long long>& out,
                          std::set<long long>& seen) {
    auto push = [&](long long idx) {
        if (idx >= 0 && idx < total && seen.insert(idx).second)
            out.push_back(idx);
    };
    long long step = seg.step.value_or(1);
    if (step > 0) {
        long long start0 = seg.start
                               ? (*seg.start >= 0 ? *seg.start - 1
                                                  : total + *seg.start)
                               : 0;
        long long stop_excl = seg.stop_inf ? total
                              : seg.stop   ? (*seg.stop >= 0
                                                  ? *seg.stop
                                                  : total + *seg.stop + 1)
                                           : total;
        stop_excl = std::min(stop_excl, total);
        long long i = start0;
        if (i < 0)  // arithmetic skip, preserving step phase
            i += ((-i + step - 1) / step) * step;
        for (; i < stop_excl; i += step) push(i);
    } else {
        long long start0 = seg.start
                               ? (*seg.start >= 0 ? *seg.start - 1
                                                  : total + *seg.start)
                               : total - 1;
        if (seg.stop_inf) return;  // down to +inf: empty
        long long bound = seg.stop ? (*seg.stop >= 0 ? *seg.stop - 2
                                                     : total + *seg.stop - 1)
                                   : -1;
        long long i = start0;
        long long astep = -step;
        if (i > total - 1)  // arithmetic skip, preserving phase
            i -= ((i - (total - 1) + astep - 1) / astep) * astep;
        for (; i > bound && i >= 0; i += step) push(i);
    }
}

}  // namespace

bool selection_option_needs_value(const std::string& name) {
    return name == "--playlist-items" || name == "--playlist-start" ||
           name == "--playlist-end" || name == "--max-downloads" ||
           name == "--skip-playlist-after-errors" ||
           name == "--min-filesize";
}

bool apply_selection_flag(CliSelectionOptions& sel,
                          const std::string& name) {
    if (name == "--no-playlist") sel.noplaylist = true;
    else if (name == "--yes-playlist") sel.noplaylist = false;
    else if (name == "--flat-playlist") sel.flat_playlist = true;
    else if (name == "--no-flat-playlist") sel.flat_playlist = false;
    else if (name == "--lazy-playlist") sel.lazy_playlist = true;
    else if (name == "--no-lazy-playlist") sel.lazy_playlist = false;
    else if (name == "--write-playlist-metafiles")
        sel.write_playlist_metafiles = true;
    else if (name == "--no-write-playlist-metafiles")
        sel.write_playlist_metafiles = false;
    else
        return false;
    return true;
}

std::string validate_playlist_items_spec(const std::string& spec) {
    std::string error;
    parse_spec(spec, &error);
    return error;
}

std::string apply_selection_value(CliSelectionOptions& sel,
                                  const std::string& name,
                                  const std::string& value) {
    if (name == "--playlist-items") {
        if (value.empty()) {  // upstream: empty string = unset
            sel.playlist_items.reset();
            return "";
        }
        std::string error = validate_playlist_items_spec(value);
        if (!error.empty())
            return "invalid --playlist-items value: " + error;
        sel.playlist_items = value;
        return "";
    }
    if (name == "--min-filesize") {
        auto parsed = parse_bytes(value);
        if (!parsed || *parsed < 0)
            return "invalid --min-filesize value: " + value +
                   " (expected e.g. 50k or 44.6M)";
        sel.min_filesize = static_cast<std::int64_t>(*parsed);
        return "";
    }
    auto n = parse_cli_int(value);
    if (!n) return "invalid " + name + " value: " + value;
    if (name == "--playlist-start") {
        sel.playlist_start = *n;
        sel.playlist_start_set = true;
    } else if (name == "--playlist-end") {
        sel.playlist_end = *n;
    } else if (name == "--max-downloads") {
        if (*n < 1)
            return "invalid --max-downloads value: " + value +
                   " (expected a positive integer)";
        sel.max_downloads = *n;
    } else if (name == "--skip-playlist-after-errors") {
        sel.skip_playlist_after_errors = *n;
    } else {
        return "unknown option: " + name;
    }
    return "";
}

std::string selection_unsupported_error(const CliSelectionOptions& sel) {
    // --write-playlist-metafiles was an explicit error in
    // cli-wire/04; cli-wire/07 wired the consumer
    // (write_playlist_metafiles), so nothing is unsupported here.
    (void)sel;
    return "";
}

void selection_params(const CliSelectionOptions& sel, Value& params) {
    if (sel.playlist_items)
        params.set("playlist_items", Value(*sel.playlist_items));
    if (sel.playlist_start_set)
        params.set("playliststart",
                   Value(sel.playlist_start));
    if (sel.playlist_end)
        params.set("playlistend",
                   Value(*sel.playlist_end));
    if (sel.noplaylist)
        params.set("noplaylist", Value(*sel.noplaylist));
    if (sel.flat_playlist)
        params.set("extract_flat",
                   *sel.flat_playlist ? Value("in_playlist")
                                      : Value(false));
    if (sel.lazy_playlist)
        params.set("lazy_playlist", Value(*sel.lazy_playlist));
    if (sel.max_downloads)
        params.set("max_downloads",
                   Value(*sel.max_downloads));
    if (sel.skip_playlist_after_errors)
        params.set("skip_playlist_after_errors",
                   Value(*sel.skip_playlist_after_errors));
    if (sel.min_filesize)
        params.set("min_filesize",
                   Value(static_cast<long long>(*sel.min_filesize)));
    if (sel.write_playlist_metafiles)
        params.set("allow_playlist_files",
                   Value(*sel.write_playlist_metafiles));
}

std::vector<long long> select_playlist_indices(
    const CliSelectionOptions& sel, long long total,
    std::string* warning) {
    if (warning) *warning = "";
    std::string spec;
    if (sel.playlist_items) {
        spec = *sel.playlist_items;
        bool start_end_given =
            sel.playlist_start != 1 ||
            (sel.playlist_end && *sel.playlist_end != -1);
        if (warning && start_end_given)
            *warning =
                "Ignoring playliststart and playlistend because "
                "playlistitems was given";
    } else if (sel.playlist_start_set || sel.playlist_end) {
        std::string end_s;
        if (sel.playlist_end && *sel.playlist_end != -1)
            end_s = std::to_string(*sel.playlist_end);
        spec = std::to_string(sel.playlist_start) + ":" + end_s;
    } else {
        std::vector<long long> all;
        for (long long i = 0; i < total; ++i) all.push_back(i);
        return all;
    }
    std::string error;
    auto segments = parse_spec(spec, &error);
    std::vector<long long> out;
    std::set<long long> seen;
    for (const auto& seg : segments) {
        if (!seg.is_slice) {
            long long idx = seg.single < 0 ? total + seg.single
                                           : seg.single - 1;
            if (idx >= 0 && idx < total && seen.insert(idx).second)
                out.push_back(idx);
        } else {
            append_slice_indices(seg, total, out, seen);
        }
    }
    return out;
}

bool selection_min_filesize_reject(const CliSelectionOptions& sel,
                                   const Value& info,
                                   std::string* reason) {
    if (!sel.min_filesize) return false;
    std::optional<double> known;
    for (const char* key : {"filesize", "filesize_approx"}) {
        if (const Value* v = info.find(key); v && v->is_number()) {
            known = v->as_number();
            break;
        }
    }
    if (!known) {
        // Reject only when every format's size is known and even
        // the largest is below the limit; otherwise the chosen
        // format might be big enough.
        if (const Value* fmts = info.find("formats");
            fmts && fmts->is_array() && !fmts->as_array().empty()) {
            double largest = 0;
            bool all_known = true;
            for (const auto& f : fmts->as_array()) {
                const Value* fs = f.find("filesize");
                if (!fs || !fs->is_number()) {
                    all_known = false;
                    break;
                }
                largest = std::max(largest, fs->as_number());
            }
            if (all_known) known = largest;
        }
    }
    if (known && *known < static_cast<double>(*sel.min_filesize)) {
        if (reason)
            *reason = "File is smaller than min-filesize (" +
                      std::to_string(static_cast<long long>(*known)) +
                      " < " + std::to_string(*sel.min_filesize) +
                      " bytes)";
        return true;
    }
    return false;
}

bool selection_note_download(const CliSelectionOptions& sel,
                             CliSelectionState& state) {
    ++state.downloads_done;
    if (sel.max_downloads &&
        state.downloads_done >= *sel.max_downloads)
        state.max_reached = true;
    return state.max_reached;
}

}  // namespace ytdlp
