// CLI wiring for playlist / video-selection options that the
// hand-written CLI parser (cli_parse.cpp) previously rejected as
// "unknown option" even though the library (options parser +
// YoutubeDL params) already understands them:
//
//   --playlist-items/-I, --playlist-start, --playlist-end,
//   --no-playlist, --yes-playlist,
//   --flat-playlist, --no-flat-playlist,
//   --lazy-playlist, --no-lazy-playlist,
//   --max-downloads, --skip-playlist-after-errors,
//   --min-filesize,
//   --write-playlist-metafiles, --no-write-playlist-metafiles
//
// Match/break filters, download archive, date range, title/views/
// age-limit filters are wired by the filters workstream and are
// deliberately NOT handled here (no duplicate handling).
//
// The module owns: option storage (CliSelectionOptions, embedded
// in CliOptions), value validation, params emission for the
// library/extractor layer, and the CLI-side consumers that the
// library path cannot provide because the CLI iterates playlist
// entries itself (index selection, flat listing, max-downloads
// accounting, min-filesize pre-check).
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "infodict.hpp"

namespace ytdlp {

struct CliSelectionOptions {
    std::optional<std::string> playlist_items;  // --playlist-items/-I
    long long playlist_start = 1;               // --playlist-start
    bool playlist_start_set = false;
    std::optional<long long> playlist_end;      // --playlist-end
    std::optional<bool> noplaylist;             // --no/--yes-playlist
    std::optional<bool> flat_playlist;          // --(no-)flat-playlist
    std::optional<bool> lazy_playlist;          // --(no-)lazy-playlist
    std::optional<long long> max_downloads;     // --max-downloads
    std::optional<long long> skip_playlist_after_errors;
    std::optional<std::int64_t> min_filesize;   // --min-filesize
    std::optional<bool> write_playlist_metafiles;
};

// Cross-URL / cross-playlist accounting for --max-downloads.
struct CliSelectionState {
    long long downloads_done = 0;
    bool max_reached = false;
};

// True when `name` is a selection option that takes a value.
bool selection_option_needs_value(const std::string& name);
// True when `name` is a selection flag (no value). On a match the
// flag is applied to `sel`.
bool apply_selection_flag(CliSelectionOptions& sel,
                          const std::string& name);
// Apply a value option. Returns "" on success, else an error
// message. Caller must have checked selection_option_needs_value.
std::string apply_selection_value(CliSelectionOptions& sel,
                                  const std::string& name,
                                  const std::string& value);
// Validate a playlist-items spec (upstream parse_playlist_items
// syntax). Returns "" when valid, else the upstream-style error.
std::string validate_playlist_items_spec(const std::string& spec);

// Non-empty when the selected combination has no CLI consumer and
// must fail explicitly instead of being silently ignored
// (currently: --write-playlist-metafiles).
std::string selection_unsupported_error(const CliSelectionOptions& sel);

// Emit library/extractor params (playlist_items, playliststart,
// playlistend, noplaylist, extract_flat, lazy_playlist,
// max_downloads, skip_playlist_after_errors, min_filesize,
// allow_playlist_files) for the options that were given.
void selection_params(const CliSelectionOptions& sel, Value& params);

// 0-based entry indices selected by playlist-items/start/end for
// a playlist of `total` entries, de-duplicated in first-seen
// order (upstream orderedSet). Sets *warning (when given) to the
// "Ignoring playliststart and playlistend..." text when both
// forms were supplied. Spec was validated at parse time, so this
// never fails on syntax.
std::vector<long long> select_playlist_indices(
    const CliSelectionOptions& sel, long long total,
    std::string* warning = nullptr);

// --min-filesize pre-check: true (with *reason) when the info
// dict's known filesize is below the limit. Unknown sizes pass,
// matching upstream (the downloader re-checks during transfer
// via params["min_filesize"]).
bool selection_min_filesize_reject(const CliSelectionOptions& sel,
                                   const Value& info,
                                   std::string* reason = nullptr);

// Record one processed video for --max-downloads. Returns true
// when the limit has now been reached and no further videos
// (playlist entries or input URLs) should be processed.
bool selection_note_download(const CliSelectionOptions& sel,
                             CliSelectionState& state);

}  // namespace ytdlp
