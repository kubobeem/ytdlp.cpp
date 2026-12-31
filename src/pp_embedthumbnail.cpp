// EmbedThumbnailPP implementation.  Port of
// yt_dlp/postprocessor/embedthumbnail.py (232 lines).

#include "pp_embedthumbnail.hpp"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <regex>

#include "postprocessor.hpp"
#include "pp_movefiles.hpp"
#include "utils_misc.hpp"
#include "utils_str.hpp"

namespace ytdlp {
namespace fs = std::filesystem;

namespace {

std::string lower_str(std::string s) {
    for (auto& c : s) c = (char)std::tolower((unsigned char)c);
    return s;
}

bool file_exists(const std::string& path) {
    std::error_code ec;
    return fs::is_regular_file(path, ec);
}

std::string trim(const std::string& s) {
    size_t a = s.find_first_not_of(" \t\r\n");
    if (a == std::string::npos) return "";
    size_t b = s.find_last_not_of(" \t\r\n");
    return s.substr(a, b - a + 1);
}

std::string file_ext(const std::string& filename) {
    size_t dot = filename.find_last_of('.');
    size_t slash = filename.find_last_of("/\\");
    if (dot == std::string::npos || (slash != std::string::npos && dot < slash)) return "";
    return filename.substr(dot + 1);
}

void replace_file(const std::string& from, const std::string& to) {
    // move_file stages cross-device copies next to the destination
    // and only then renames over it; a plain copy_file with
    // overwrite_existing would truncate `to` before failing.
    move_file(from, to);
}

void remove_quietly(const std::string& path) {
    std::error_code ec;
    fs::remove(path, ec);
}

}  // namespace

EmbedThumbnailPP::EmbedThumbnailPP(PpYdl* ydl, bool already_have_thumbnail, ProcessRunner runner,
                                   std::optional<std::string> atomicparsley_path)
    : FFmpegPostProcessor(ydl, "EmbedThumbnail", std::move(runner)),
      already_have_thumbnail_(already_have_thumbnail),
      atomicparsley_path_(std::move(atomicparsley_path)) {}

namespace {
// AtomicParsley has no '--' separator in the upstream argv shape,
// so a relative path starting with '-' would be parsed as an
// option (argv injection via a crafted filename). Prefixing
// './' keeps it a plain path argument without changing which
// file is opened. Absolute paths never start with '-'.
std::string ap_path_arg(const std::string& path) {
    if (!path.empty() && path.front() == '-') return "./" + path;
    return path;
}
}  // namespace

bool EmbedThumbnailPP::run_atomicparsley(const std::string& atomicparsley,
                                         const std::string& thumbnail_filename,
                                         const std::string& filepath,
                                         const std::string& temp_filename) {
    std::vector<std::string> cmd = {atomicparsley, ap_path_arg(filepath), "--artwork",
                                    ap_path_arg(thumbnail_filename), "-o",
                                    ap_path_arg(temp_filename)};
    std::vector<std::string> extra = configuration_args("AtomicParsley");
    cmd.insert(cmd.end(), extra.begin(), extra.end());
    write_debug("AtomicParsley command line: " + shell_quote(cmd));
    ProcessOptions opts;
    opts.max_output_bytes = 1u << 20;  // chatter only
    opts.max_stderr_bytes = 1u << 20;
    opts.timeout = std::chrono::hours(1);  // rewrites the media file
    ProcessResult res = runner_(cmd, opts);
    if (res.returncode != 0) {
        report_warning("Unable to embed thumbnails using AtomicParsley; " + trim(res.stderr_text));
        return false;
    }
    if (res.stdout_text.find("No changes") != std::string::npos) {
        report_warning("The file format doesn't support embedding a thumbnail");
        return false;
    }
    return true;
}

std::pair<std::vector<std::string>, Value> EmbedThumbnailPP::run_impl(Value info) {
    if (!restrict_to(ydl_, info, true, true, false, true)) return {{}, info};
    std::string filename = info.get_string("filepath");
    if (filename.empty()) {
        report_warning("Skipping embedding the thumbnail because there is no filepath.");
        return {{}, info};
    }
    // Claimed random temp: the predictable ".temp." name could
    // be pre-planted (symlink/FIFO/hardlink) for ffmpeg or
    // AtomicParsley to write through, or be a user's own file
    // that would be overwritten and deleted. Checking the
    // predictable name first and writing later would still race.
    ClaimedTempFile temp_tmp = claim_temp_file(filename, "temp");
    if (temp_tmp.path.empty()) {
        report_warning("Skipping embedding the thumbnail because a "
                       "temporary file could not be created.");
        return {{}, info};
    }
    std::string temp_filename = temp_tmp.path;
    // A failed embed must not leave the temp file behind (it
    // looks like a finished download to later stages / the user).
    struct TempCleanup {
        std::string path;
        bool keep = false;
        ~TempCleanup() {
            if (!keep && !path.empty()) remove_quietly(path);
        }
    } temp_cleanup{temp_filename};
    // A planted symlink/hardlink/non-regular media or thumbnail
    // file must not be read into the output. (The thumbnail is
    // checked again below once its final path is known.)
    if (unsafe_existing_file(filename) ||
        looks_like_ffmpeg_playlist(filename)) {
        std::error_code ec;
        fs::remove(temp_filename, ec);
        report_warning("Skipping embedding the thumbnail because the "
                       "media file is not a plain file.");
        return {{}, info};
    }

    const Value* thumbs = info.find("thumbnails");
    if (!thumbs || !thumbs->is_array() || thumbs->as_array().empty()) {
        to_screen("There aren't any thumbnails to embed");
        return {{}, info};
    }
    // idx = next((-i for i, t in enumerate(reversed, 1) if t.get('filepath')))
    int idx = 0;
    {
        const auto& arr = thumbs->as_array();
        for (int i = 1; i <= (int)arr.size(); ++i) {
            const Value& t = arr[arr.size() - i];
            if (!t.get_string("filepath").empty()) {
                idx = -i;
                break;
            }
        }
        if (idx == 0) {
            to_screen("There are no thumbnails on disk");
            return {{}, info};
        }
    }
    // idx is negative (from the end); keep the index arithmetic in
    // size_t and bounds-check it instead of relying on wraparound.
    size_t thumb_pos = thumbs->as_array().size() - static_cast<size_t>(-idx);
    std::string thumbnail_filename = thumbs->as_array()[thumb_pos].get_string("filepath");
    if (!file_exists(thumbnail_filename)) {
        report_warning("Skipping embedding the thumbnail because the file is missing.");
        return {{}, info};
    }

    // Correct extension for WebP file with wrong extension.
    FFmpegThumbnailsConvertorPP convertor(ydl_, "png", runner_);
    convertor.fixup_webp(info, idx);
    const Value* thumbs2 = info.find("thumbnails");
    if (!thumbs2 || !thumbs2->is_array() ||
        static_cast<size_t>(-idx) > thumbs2->as_array().size()) {
        report_warning("Skipping embedding the thumbnail because the file is missing.");
        return {{}, info};
    }
    thumbnail_filename =
        thumbs2->as_array()[thumbs2->as_array().size() - static_cast<size_t>(-idx)]
            .get_string("filepath");
    if (thumbnail_filename.empty() || !file_exists(thumbnail_filename)) {
        report_warning("Skipping embedding the thumbnail because the file is missing.");
        return {{}, info};
    }
    std::string original_thumbnail = thumbnail_filename;
    if (unsafe_existing_file(thumbnail_filename) ||
        looks_like_ffmpeg_playlist(thumbnail_filename)) {
        std::error_code ec;
        fs::remove(temp_filename, ec);
        report_warning("Skipping embedding the thumbnail because the "
                       "thumbnail file is not a plain file.");
        return {{}, info};
    }

    // Convert unsupported thumbnail formats (PNG preferred; JPEG is lossy).
    std::string thumbnail_ext = lower_str(file_ext(thumbnail_filename));
    std::string ext = lower_str(info.get_string("ext"));
    if (!ext.empty() && ext.front() == '.') ext.erase(ext.begin());
    if (ext.empty()) ext = lower_str(file_ext(filename));
    // Claimed copy of the thumbnail, used only when the plain
    // conversion target already exists (see below); removed on
    // every exit path.
    struct SrcCleanup {
        std::string path;
        ~SrcCleanup() {
            if (!path.empty()) remove_quietly(path);
        }
    } src_cleanup;
    if (ext != "mkv" && ext != "mka" && thumbnail_ext != "jpg" && thumbnail_ext != "jpeg" &&
        thumbnail_ext != "png") {
        // Already-exists avoidance: convert_thumbnail writes to
        // replace_extension(thumb, "png"), which may be a user's
        // own cover.png; upstream overwrites it and then deletes
        // it after embedding. Convert a claimed copy instead so
        // the existing file is neither overwritten nor deleted.
        std::string conv_target = replace_extension(thumbnail_filename, "png");
        std::error_code ec;
        if (conv_target != thumbnail_filename && fs::exists(conv_target, ec)) {
            ClaimedTempFile src_tmp = claim_temp_file(thumbnail_filename, "embed-thumb-src");
            if (src_tmp.path.empty() || !copy_into_claimed_temp(thumbnail_filename, src_tmp)) {
                if (!src_tmp.path.empty()) remove_quietly(src_tmp.path);
                report_warning("Skipping embedding the thumbnail because a "
                               "temporary file could not be created.");
                return {{}, info};
            }
            src_cleanup.path = src_tmp.path;
            thumbnail_filename = convertor.convert_thumbnail(src_tmp.path, "png");
        } else {
            thumbnail_filename = convertor.convert_thumbnail(thumbnail_filename, "png");
        }
        thumbnail_ext = "png";
    }

    std::optional<double> mtime = file_mtime_unix(filename);
    bool success = true;

    if (ext == "mp3") {
        std::vector<std::string> options = {"-c", "copy", "-map", "0:0", "-map", "1:0",
                                            "-write_id3v1", "1", "-id3v2_version", "3",
                                            "-metadata:s:v", "title=Album cover",
                                            "-metadata:s:v", "comment=Cover (front)"};
        to_screen("ffmpeg: Adding thumbnail to \"" + filename + "\"");
        // -pattern_type none: a thumbnail named img%03d.jpg must
        // not make the image2 demuxer read the whole sequence.
        real_run_ffmpeg({{filename, {}},
                         {thumbnail_filename,
                          (thumbnail_ext == "gif" || thumbnail_ext == "avif")
                              ? std::vector<std::string>{}
                              : std::vector<std::string>{"-f", "image2",
                                                         "-pattern_type", "none"}}},
                        {{temp_filename, options}});
    } else if (ext == "mkv" || ext == "mka") {
        std::vector<std::string> options = stream_copy_opts();
        std::string mimetype = "image/" + (thumbnail_ext == "jpg" ? "jpeg" : thumbnail_ext);
        auto [old_stream, new_stream] =
            get_stream_number(filename, {"tags", "mimetype"}, Value(mimetype));
        if (old_stream) {
            options.push_back("-map");
            options.push_back("-0:" + std::to_string(*old_stream));
            --new_stream;
        }
        options.push_back("-attach");
        options.push_back(ffmpeg_filename_argument(thumbnail_filename));
        options.push_back("-metadata:s:" + std::to_string(new_stream));
        options.push_back("mimetype=" + mimetype);
        options.push_back("-metadata:s:" + std::to_string(new_stream));
        options.push_back("filename=cover." + thumbnail_ext);
        to_screen("ffmpeg: Adding thumbnail to \"" + filename + "\"");
        run_ffmpeg(filename, temp_filename, options);
    } else if (ext == "m4a" || ext == "mp4" || ext == "m4v" || ext == "mov") {
        bool prefer_atomicparsley = ydl_ && ydl_->has_compat_opt("embed-thumbnail-atomicparsley");
        // Method 1: mutagen — unavailable in C++; skip straight to
        // AtomicParsley (success stays false, as if mutagen were absent).
        success = false;
        // Method 2: AtomicParsley.
        if (!success) {
            success = true;
            std::optional<std::string> atomicparsley = atomicparsley_path_;
            if (!atomicparsley) {
                for (const std::string& cand :
                     {"AtomicParsley", "atomicparsley", "libatomicparsley.so"}) {
                    if (!check_executable(cand, {"-v"}).empty()) {
                        atomicparsley = cand;
                        break;
                    }
                }
            }
            if (!atomicparsley) {
                to_screen("Neither mutagen nor AtomicParsley was found. Falling back to ffmpeg");
                success = false;
            } else {
                if (!prefer_atomicparsley) {
                    to_screen("mutagen was not found. Falling back to AtomicParsley");
                }
                to_screen("atomicparsley: Adding thumbnail to \"" + filename + "\"");
                if (!run_atomicparsley(*atomicparsley, thumbnail_filename, filename,
                                       temp_filename) ||
                    // AtomicParsley writes directly to the claimed
                    // temp: it must still be our inode, with
                    // content, not a swapped-in planted file.
                    !claimed_temp_intact(temp_tmp, true)) {
                    success = false;
                }
            }
        }
        // Method 3: ffmpeg + ffprobe.
        if (!success) {
            success = true;
            try {
                std::vector<std::string> options = stream_copy_opts();
                options.push_back("-map");
                options.push_back("1");
                auto [old_stream, new_stream] =
                    get_stream_number(filename, {"disposition", "attached_pic"}, Value(1.0));
                if (old_stream) {
                    options.push_back("-map");
                    options.push_back("-0:" + std::to_string(*old_stream));
                    --new_stream;
                }
                options.push_back("-disposition:" + std::to_string(new_stream));
                options.push_back("attached_pic");
                to_screen("ffmpeg: Adding thumbnail to \"" + filename + "\"");
                real_run_ffmpeg({{filename, {}},
                                 {thumbnail_filename,
                                  (thumbnail_ext == "gif" || thumbnail_ext == "avif")
                                      ? std::vector<std::string>{}
                                      : std::vector<std::string>{"-f", "image2",
                                                         "-pattern_type", "none"}}},
                                {{temp_filename, options}});
            } catch (const PostProcessingError& err) {
                success = false;
                throw EmbedThumbnailPPError(std::string("Unable to embed using ffprobe & ffmpeg; ") +
                                           err.what());
            }
        }
    } else if (ext == "ogg" || ext == "opus" || ext == "flac") {
        // mutagen is the only mechanism Python has for these.
        throw EmbedThumbnailPPError(
            "module mutagen was not found. Please install using `python3 -m pip install mutagen`");
    } else {
        throw EmbedThumbnailPPError(
            "Supported filetypes for thumbnail embedding are: mp3, mkv/mka, ogg/opus/flac, "
            "m4a/mp4/m4v/mov");
    }

    if (success && temp_filename != filename) {
        std::error_code ec;
        auto size = fs::file_size(temp_filename, ec);
        if (ec || size == 0 || unsafe_existing_file(temp_filename)) {
            throw EmbedThumbnailPPError(
                "Embedding the thumbnail produced no output");
        }
        replace_file(temp_filename, filename);
        temp_cleanup.keep = true;  // renamed away; nothing to clean
    }
    if (mtime) try_utime(filename, *mtime, *mtime);
    bool converted = original_thumbnail != thumbnail_filename;
    std::vector<std::string> to_delete;
    if (converted || !already_have_thumbnail_) to_delete.push_back(thumbnail_filename);
    if (converted && !already_have_thumbnail_) to_delete.push_back(original_thumbnail);
    delete_downloaded_files(to_delete);
    return {{}, info};
}

}  // namespace ytdlp
