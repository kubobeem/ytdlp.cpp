// Pure subtitle format conversion (no ffmpeg subprocess).
//
// Upstream yt-dlp converts subtitles through FFmpegSubtitlesConvertorPP
// (ffmpeg), except dfxp/TTML which goes through dfxp2srt first. This
// module covers the text formats that need no codec work -- WebVTT,
// SRT and ASS output -- so --convert-subs works (and is fast) even
// without ffmpeg installed, and TTML inputs reach SRT/VTT/ASS through
// the existing dfxp2srt port instead of being refused by the CLI.
//
// Deliberate differences from ffmpeg's converters:
//  - Only <b>/<i>/<u> markup is kept (SRT/VTT) or translated to ASS
//    override tags; voice/class/ruby/font tags are dropped, keeping
//    their text. Cue settings, ids, NOTE/STYLE/REGION blocks are
//    dropped, like ffmpeg's SRT writer.
//  - &nbsp; becomes a plain space (ffmpeg emits a literal "\h").
//  - ASS output uses a fixed default style; the header names
//    ytdlp.cpp instead of a Lavc version.
// Anything unsupported returns nullopt and the caller falls back to
// ffmpeg, so this never makes a conversion worse than before.
#pragma once

#include <optional>
#include <string>

namespace ytdlp {

// Convert subtitle `data` from `from_ext` to `to_ext` (lowercase,
// no dot). Supported inputs: vtt, srt, dfxp, ttml, tt.
// Supported outputs: srt, vtt, ass. Returns nullopt when the pair is
// unsupported or the input has no parseable cues.
std::optional<std::string> convert_subtitles_pure(const std::string& data,
                                                  const std::string& from_ext,
                                                  const std::string& to_ext);

}  // namespace ytdlp
