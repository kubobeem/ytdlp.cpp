// CLI wiring for the metadata-write options that were unknown to
// the real CLI at 4d26255 (subtitle/thumbnail flags themselves were
// already parsed and consumed by cli_sidecars; their extractor
// params were not forwarded, which apply_write_params fixes):
//
//   --write-description / --no-write-description
//   --write-info-json / --no-write-info-json        (tri-state)
//   --write-playlist-metafiles / --no-write-playlist-metafiles
//   --clean-info-json / --clean-infojson /
//   --no-clean-info-json / --no-clean-infojson
//   --write-comments / --get-comments /
//   --no-write-comments / --no-get-comments
//   --write-link / --write-url-link / --write-webloc-link /
//   --write-desktop-link
//   --write-annotations / --no-write-annotations    (deprecated)
//
// Dependent-option semantics mirror yt-dlp __init__.py:
//  - --write-comments implies --write-info-json unless it was
//    explicitly set (either way), --embed-info-json is set, or
//    the JSON is only dumped to stdout (-j without --print-json
//    / --dump-single-json).
//  - --all-subs implies --write-subs unless --embed-subs or
//    --write-auto-subs was given (previously --all-subs alone
//    reached no consumer at all in the real CLI).
//  - Deprecated options are accepted, recorded, and warned
//    about once; they write nothing (upstream behaviour).
#pragma once

#include <optional>
#include <ostream>
#include <string>
#include <vector>

#include "infodict.hpp"

namespace ytdlp {

struct CliOptions;  // cli.hpp (includes this header)

struct WriteOptions {
    bool write_description = false;                 // writedescription
    std::optional<bool> write_info_json;            // writeinfojson (None upstream)
    bool allow_playlist_files = true;               // allow_playlist_files
    bool clean_infojson = true;                     // clean_infojson
    bool get_comments = false;                      // getcomments
    bool write_link = false;                        // writelink (platform default)
    bool write_url_link = false;                    // writeurllink
    bool write_webloc_link = false;                 // writewebloclink
    bool write_desktop_link = false;                // writedesktoplink
    std::vector<std::string> deprecated;            // --write-annotations etc.
};

// Handle one long flag from the list above. Returns false when
// `name` is not ours. On a handled-but-invalid flag (e.g.
// --write-info-json=x) returns true and sets *error.
bool apply_write_flag(const std::string& name,
                      const std::string& inline_val, WriteOptions& w,
                      std::string* error);

// Upstream dependent options (see header comment). Called once
// at the end of parse_cli_args.
void finalize_write_options(CliOptions& opts);

// Forward subtitle/thumbnail/metadata-write options into the
// extractor params (writesubtitles, subtitleslangs, getcomments,
// ...). Several extractors only fetch subtitles/comments when
// these params are set, so without this the sidecar consumers
// saw info dicts with nothing to write.
void apply_write_params(const CliOptions& opts, Value& params);

// True when any metadata file (description/infojson/link) is
// requested for a video item.
bool metadata_files_requested(const CliOptions& opts);

// Write .description / .info.json / internet-shortcut files next
// to media_path (same stem). Info JSON goes through
// YoutubeDL::sanitize_info(clean_infojson) and additionally has
// credential-bearing keys stripped recursively. Existing files
// are overwritten (upstream `overwrites` default) but never
// through a symlink/FIFO/hardlink. Returns 0 or 1.
int write_metadata_files(const Value& info, const std::string& media_path,
                         const CliOptions& opts, std::ostream& out,
                         std::ostream& err);

// Playlist-level metafiles (--write-playlist-metafiles gate):
// playlist .description/.info.json next to where the output
// template puts the playlist itself. No-op when gated off or
// nothing requested. Returns 0 or 1.
int write_playlist_metafiles(const Value& info, const CliOptions& opts,
                             std::ostream& out, std::ostream& err);

}  // namespace ytdlp
