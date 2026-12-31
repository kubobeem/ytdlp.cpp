// Subtitle / thumbnail sidecar handling for the CLI: the
// --write-subs / --write-auto-subs / --sub-langs / --sub-format /
// --convert-subs / --embed-subs and --write-thumbnail /
// --write-all-thumbnails / --convert-thumbnails /
// --embed-thumbnail options, plus --list-subs / --list-thumbnails.
//
// Selection semantics mirror yt-dlp (and YoutubeDL::process_subtitles
// in youtubedl_extract.cpp): manual subtitles win over automatic
// captions for the same language, --sub-langs entries are
// case-insensitive full-match regexes with "all" and "-lang"
// exclusion support, and the default language is the first English
// track, else the first available one. Embedding and conversion go
// through ffmpeg; when ffmpeg is missing the sidecar files are kept
// and the failure is reported instead of silently dropping them.
#pragma once

#include <cstdint>
#include <ostream>
#include <string>
#include <vector>

#include "cli.hpp"

namespace ytdlp {

// One downloaded subtitle file, ready for embedding.
struct SubtitleFile {
    std::string lang;
    std::string ext;   // lower-case, e.g. "vtt"
    std::string path;
    // Extractor-provided track name (requested_subtitles[lang]
    // ['name']); EmbedSubtitle copies it to handler_name/title.
    // Empty when the extractor gave none, or after a subtitle
    // conversion (yt-dlp's SubtitlesConvertor drops it).
    std::string name;
};

struct SidecarFiles {
    std::vector<SubtitleFile> subtitles;
    // Best (largest) thumbnail, for --embed-thumbnail; empty when
    // none was written. `thumbnails` holds every written file.
    std::string thumbnail;
    std::vector<std::string> thumbnails;
};

// True when any subtitle/thumbnail option needs sidecar files
// written (embed implies write, like yt-dlp).
bool sidecars_requested(const CliOptions& opts);

// Human-readable tables for --list-subs / --list-thumbnails.
// Empty string when the info dict carries none.
std::string format_subtitles_table(const Value& info);
std::string format_thumbnails_table(const Value& info);

// Download the requested subtitles/thumbnails next to `media_path`
// (same stem, ".<lang>.<ext>" / ".<ext>" suffixes). Existing files
// are kept unless opts.force_overwrites. Conversion options are
// applied here. Returns 0 on success (warnings for missing
// languages/thumbnails), 1 when a requested download failed.
// opts.max_filesize, when set, caps the sidecars cumulatively
// during their transfers (they are not exempt from the limit);
// *bytes_written, when given, receives their total size so the
// caller can charge it against the media download's budget.
int write_sidecars(const Value& info, const std::string& media_path,
                   const CliOptions& opts, const CliDeps& deps,
                   std::ostream& out, std::ostream& err,
                   SidecarFiles* files,
                   std::int64_t* bytes_written = nullptr);

// Embed subtitles and/or the thumbnail into `media_path` with
// ffmpeg (one pass), replacing it in place. No-op (0) when neither
// embed option is set or there is nothing to embed. Returns 1 and
// leaves the original file untouched on failure.
int embed_sidecars(const std::string& media_path, const SidecarFiles& files,
                   const CliOptions& opts, std::ostream& out,
                   std::ostream& err);

}  // namespace ytdlp
