// Port of yt_dlp/postprocessor/movefilesafterdownload.py. See the header.
#include "pp_movefiles.hpp"

#include <atomic>
#include <cstdio>
#include <random>
#include <filesystem>
#include <system_error>
#include <utility>
#include <vector>

namespace ytdlp {
namespace fs = std::filesystem;

namespace {

// Unique non-existing sibling path for staging/backup files. The
// counter is process-wide so concurrent moves cannot collide; the
// exists() re-check covers leftovers from earlier crashed runs.
fs::path staging_path(const fs::path& to, const char* tag) {
    static std::atomic<unsigned long long> counter{0};
    fs::path parent = to.parent_path();
    std::string base = to.filename().string();
    std::random_device rd;
    for (int i = 0; i < 1000; ++i) {
        char suffix[24];
        std::snprintf(suffix, sizeof(suffix), "%016llx",
                      static_cast<unsigned long long>(
                          (static_cast<unsigned long long>(rd()) << 32) ^ rd() ^
                          counter.fetch_add(1)));
        std::string name = base + ".ytdlp-cpp-" + tag + "-" + suffix + ".tmp";
        fs::path cand = parent.empty() ? fs::path(name) : parent / name;
        std::error_code ec;
        // symlink_status, not exists(): a dangling symlink planted
        // at a predictable staging name must not be handed out
        // (copy_file would follow it). On error (e.g. parent is
        // not a directory) still return the candidate: the
        // copy/rename then fails with the real error instead of a
        // misleading "no staging name".
        auto st = fs::symlink_status(cand, ec);
        if (ec || st.type() == fs::file_type::not_found) return cand;
    }
    throw PostProcessingError("Unable to move file: no free staging name next to " +
                              to.string());
}

// Rename `from` onto `to`, replacing an existing `to` without ever
// deleting it first: on platforms where rename() refuses to replace
// (Windows), the old destination is parked in a backup name and only
// removed once the new file is in place; on failure it is restored.
// Returns false (with ec set) when the rename itself is impossible
// (e.g. cross-device), leaving both paths untouched.
bool rename_replacing(const fs::path& from, const fs::path& to, std::error_code& ec) {
    fs::rename(from, to, ec);
    if (!ec) return true;
    if (ec == std::errc::cross_device_link) return false;  // copy path handles it
    std::error_code ec_exists;
    if (!fs::exists(to, ec_exists) || ec_exists) return false;
    // Destination exists and rename would not replace it. Park it,
    // retry, and restore on failure so a failed move loses nothing.
    fs::path backup = staging_path(to, "backup");
    std::error_code ec2;
    fs::rename(to, backup, ec2);
    if (ec2) return false;
    fs::rename(from, to, ec2);
    if (ec2) {
        std::error_code ec3;
        fs::rename(backup, to, ec3);  // best-effort restore
        ec = ec2;
        return false;
    }
    std::error_code ec_rm;
    fs::remove(backup, ec_rm);  // replaced file; failure only leaves litter
    ec.clear();
    return true;
}

}  // namespace

void move_file(const std::string& from, const std::string& to) {
    fs::path src(from), dst(to);
    std::error_code ec;
    if (fs::equivalent(src, dst, ec) && !ec) return;
    ec.clear();
    if (fs::is_directory(dst, ec)) {
        throw PostProcessingError("Unable to move file: destination is a directory: " + to);
    }
    ec.clear();
    if (rename_replacing(src, dst, ec)) return;

    // Cross-device (or otherwise unrenameable): copy to a staging
    // file in the destination directory, then rename it into place.
    // The old destination is replaced only by that final rename, so
    // a failed copy leaves both the source and the old destination
    // intact (previously overwrites deleted the destination first).
    fs::path staging = staging_path(dst, "move");
    fs::copy_file(src, staging, fs::copy_options::none, ec);
    if (ec) {
        std::error_code ec_rm;
        fs::remove(staging, ec_rm);
        throw PostProcessingError("Unable to move file: " + ec.message());
    }
    // shutil.copy2 preserves timestamps; copy_file does not.
    std::error_code ec_time;
    auto mtime = fs::last_write_time(src, ec_time);
    if (!ec_time) fs::last_write_time(staging, mtime, ec_time);
    if (!rename_replacing(staging, dst, ec)) {
        std::error_code ec_rm;
        fs::remove(staging, ec_rm);
        throw PostProcessingError("Unable to move file: " + ec.message());
    }
    fs::remove(src, ec);
    if (ec) {
        throw PostProcessingError("Moved file to \"" + to +
                                  "\" but unable to remove the original \"" + from +
                                  "\": " + ec.message());
    }
}

MoveFilesAfterDownloadPP::MoveFilesAfterDownloadPP(PpYdl* ydl, bool downloaded)
    : PostProcessor(ydl, "MoveFiles"), downloaded_(downloaded) {}

std::pair<std::vector<std::string>, Value> MoveFilesAfterDownloadPP::run_impl(Value info) {
    const Value* filepath_v = info.find("filepath");
    if (!filepath_v || !filepath_v->is_string()) {
        throw PostProcessingError("Missing 'filepath' in info dict");
    }
    std::string filepath = filepath_v->as_string();
    fs::path dl_path(filepath);
    std::string dl_dir = dl_path.parent_path().string();
    std::string dl_name = dl_path.filename().string();

    std::string finaldir = dl_dir;
    if (const Value* fd = info.find("__finaldir"); fd && fd->is_string()) {
        finaldir = fd->as_string();
    }
    std::string finalpath =
        finaldir.empty() ? dl_name : (fs::path(finaldir) / dl_name).string();

    Value* files_to_move = info.find("__files_to_move");
    if (downloaded_) {
        if (!files_to_move || !files_to_move->is_object()) {
            info.set("__files_to_move", Value::object({}));
            files_to_move = info.find("__files_to_move");
        }
        files_to_move->set(filepath, Value(finalpath));
    }

    bool overwrites = true;
    Value ow = get_param("overwrites", Value(true));
    if (ow.is_bool()) overwrites = ow.as_bool();

    if (files_to_move && files_to_move->is_object()) {
        // Snapshot just the (old, new) name pairs: copying the whole
        // object would deep-copy every Value in it for no reason.
        std::vector<std::pair<std::string, std::string>> entries;
        entries.reserve(files_to_move->as_object().size());
        for (const auto& kv : files_to_move->as_object()) {
            entries.emplace_back(
                kv.first, kv.second.is_string() ? kv.second.as_string() : std::string());
        }
        for (const auto& [oldfile, newfile_in] : entries) {
            std::string newfile = newfile_in;
            if (newfile.empty()) {
                std::string name = fs::path(oldfile).filename().string();
                newfile = finaldir.empty() ? name : (fs::path(finaldir) / name).string();
            }
            std::error_code ec;
            if (fs::equivalent(oldfile, newfile, ec) && !ec) continue;
            ec.clear();
            bool old_exists = fs::exists(oldfile, ec);
            if (ec) {
                report_warning("File \"" + oldfile + "\" cannot be accessed: " + ec.message());
                continue;
            }
            if (!old_exists) {
                report_warning("File \"" + oldfile + "\" cannot be found");
                continue;
            }
            ec.clear();
            bool new_exists = fs::exists(newfile, ec);
            if (ec) {
                report_warning("File \"" + newfile + "\" cannot be accessed: " + ec.message());
                continue;
            }
            if (new_exists) {
                if (overwrites) {
                    // Do not delete the destination here: move_file
                    // replaces it only once the new file is ready,
                    // so a failed move keeps the old file.
                    report_warning("Replacing existing file \"" + newfile + "\"");
                } else {
                    report_warning("Cannot move file \"" + oldfile +
                                   "\" out of temporary directory since \"" + newfile +
                                   "\" already exists. ");
                    continue;
                }
            }
            fs::path parent = fs::path(newfile).parent_path();
            if (!parent.empty()) {
                fs::create_directories(parent, ec);
                if (ec) {
                    throw PostProcessingError("Unable to create directory: " + ec.message());
                }
            }
            to_screen("Moving file \"" + oldfile + "\" to \"" + newfile + "\"");
            move_file(oldfile, newfile);
        }
    }

    info.set("filepath", Value(finalpath));
    return {{}, std::move(info)};
}

}  // namespace ytdlp
