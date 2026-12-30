// Port of yt_dlp/downloader/common.py (520 lines): FileDownloader.
//
// The YoutubeDL object is NOT ported, so every ydl-facing call goes
// through the injected YdlHooks (to_screen / report_error / ... /
// evaluate_outtmpl / parse_impersonate_targets). Tests inject fakes;
// the default hooks are no-ops (except evaluate_outtmpl, which does a
// minimal %(key)s substitution).
//
// Differences from Python (deliberate):
//  - params is an infodict Value (object) instead of a dict; getters
//    below read typed fields with defaults.
//  - download() only takes string filenames (Python also accepts a
//    file-like object with .write).
//  - real_download() is pure virtual (Python raises NotImplementedError
//    in the base); a test FakeFD implements it.
//  - _prepare_multiline_status / _finish_multiline_status are no-ops:
//    the multiline printers live in minicurses, but wiring them needs
//    YoutubeDL's _out_files / _allow_colors, which are not ported.
//    _report_progress_status therefore renders the default template
//    with minimal %(key)s substitution and sends it to to_screen,
//    instead of printing at a line with colours.
//  - report_progress() keeps the pure status enrichment + template
//    selection from Python; the ProgressStyles colour formatting
//    (ydl._format_text) is skipped.
//  - format_retries() returns a string ("inf" or the int); Python
//    returns 'inf' or an int.
//  - calc_eta() has two overloads for the two call shapes (rate /
//    remaining vs start / now / total / current); NO_DEFAULT is
//    std::nullopt.
//  - filesize_or_none() returns 0 for a missing file, like Python
//    (despite the name).
//  - sanitize_open() warns via write_debug when the file ends up
//    unlocked (LockingUnsupportedError.msg), like Python.
#pragma once

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <filesystem>
#include <functional>
#include <limits>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "infodict.hpp"
#include "networking.hpp"
#include "utils_misc.hpp"

namespace ytdlp {

// OSC console-title sequence with terminal controls stripped
// from the message (upstream to_console_title).
std::string console_title_sequence(const std::string& message);

// All YoutubeDL-facing calls, injected. Defaults are no-ops.
struct YdlHooks {
    std::function<void(const std::string&)> to_screen = [](const std::string&) {};
    std::function<void(const std::string&)> report_error = [](const std::string&) {};
    std::function<void(const std::string&)> report_warning = [](const std::string&) {};
    std::function<void(const std::string&, bool only_once)> write_debug =
        [](const std::string&, bool) {};
    std::function<void(const std::string&)> to_console_title = [](const std::string&) {};
    std::function<void(const std::string&)> to_stderr = [](const std::string&) {};
    std::function<void(const std::string&)> trouble = [](const std::string&) {};
    std::function<void(const std::string&)> deprecation_warning = [](const std::string&) {};
    std::function<void(const std::string&)> deprecated_feature = [](const std::string&) {};
    std::function<void(const std::string&)> report_file_already_downloaded =
        [](const std::string&) {};
    // ydl._parse_impersonate_targets: (available, requested).
    std::function<std::pair<std::optional<ImpersonateTarget>, std::vector<ImpersonateTarget>>(
        const Value&)>
        parse_impersonate_targets = [](const Value&) {
            return std::pair<std::optional<ImpersonateTarget>, std::vector<ImpersonateTarget>>{};
        };
    std::function<std::string(const std::vector<ImpersonateTarget>&)> unavailable_targets_message =
        [](const std::vector<ImpersonateTarget>&) { return std::string(); };
    // ydl.evaluate_outtmpl, minimal: %(key)s substitution over string /
    // number fields of the info dict; unknown keys stay verbatim.
    std::function<std::string(const std::string&, const Value&)> evaluate_outtmpl;
};

// One max_filesize budget shared by several downloads (the
// formats of one item, the requested_formats of a DASH merge,
// an external downloader delegated per format).  `committed`
// counts bytes already spent against the limit: resume bytes,
// downloaded fragment bytes (net of bytes stripped before
// append), generated header/metadata bytes, and finished
// external/http outputs.  Without a shared object each format
// got the full limit again -- N formats could each write
// max_filesize bytes -- and each FragCtx reset its counter in
// prepare, so parallel DASH formats raced with separate
// budgets.  Hand the same shared_ptr to every downloader /
// FragCtx of one item via set_download_budget(); the limit
// itself still comes from params["max_filesize"].
//
// Accounting is by reservation, not by after-the-fact charge:
// a download of unknown size reserves the whole remaining
// budget before it starts (reserve_remaining) and settles the
// reservation with the bytes it actually produced or
// transferred when it ends -- including on failure, so a
// discarded over-limit attempt does not refill the budget for
// the next retry.  While a reservation is held, other
// downloads sharing the budget wait instead of each being
// handed the full remaining limit (N parallel formats used to
// transfer up to N times the limit before any of them was
// charged).  Waiting, rather than refusing, keeps parallel
// formats that fit the limit in total working: they take
// turns holding the budget, fragment by fragment.
//
// A settle charges only the bytes that attempt newly
// received or produced (cumulative across its internal
// retries, including restarts that re-transfer bytes a
// Range-ignoring server made it fetch again), never the
// whole partial file again: resume bytes an earlier attempt
// already paid for are remembered per partial-file path
// (note_charged_resume) and taken back as credit by the
// retry, which may then keep them under a file-size cap of
// reservation + credit and settles only its new bytes.
// Without that, a 600-byte partial against a 1000-byte limit
// left a 400-byte reservation, the retry judged its 600
// resume bytes against 400, aborted, and was charged again
// -- resume could never succeed.  Bytes of a pre-existing
// partial that no attempt has paid for yet have no credit,
// so they are charged by the attempt that keeps them.
struct SharedDownloadBudget {
    std::atomic<long long> committed{0};

    long long committed_bytes() const {
        return std::max<long long>(0, committed.load());
    }
    long long reserved_bytes() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return reserved_;
    }
    // Committed plus reserved: what the budget is spoken for.
    long long total_bytes() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return saturating_add(committed_bytes(), reserved_);
    }

    // Reserve everything left of `limit` (plus `credit`, the
    // caller's allowance for bytes expected to be stripped
    // before append; credit is capped at the limit itself so
    // a reservation can never exceed twice the limit).  Waits
    // for any reservation already held by another download.
    // Returns the reserved byte count -- the cap the download
    // must enforce on itself -- or nullopt when nothing is
    // left (or the limit is negative, which is treated as
    // already spent, never as unlimited).  Every successful
    // reservation must be settled exactly once.
    std::optional<long long> reserve_remaining(long long limit,
                                               long long credit = 0) {
        if (limit < 0) return std::nullopt;
        credit = std::clamp(credit, 0LL, limit);
        std::unique_lock<std::mutex> lock(mutex_);
        // A nested download on the holding thread (a progress
        // hook starting another format, say) would wait on
        // itself forever; refuse it instead of deadlocking.
        if (reserved_ > 0 && has_owner_ &&
            owner_ == std::this_thread::get_id())
            return std::nullopt;
        cv_.wait(lock, [this] { return reserved_ == 0; });
        long long base = limit - committed_bytes();
        long long remaining =
            base > 0 && credit >
                            std::numeric_limits<long long>::max() - base
                ? std::numeric_limits<long long>::max()
                : base + credit;
        if (remaining <= 0) return std::nullopt;
        reserved_ = remaining;
        owner_ = std::this_thread::get_id();
        has_owner_ = true;
        return remaining;
    }

    // Settle a reservation: release it and charge `actual`
    // bytes (produced or transferred, success or failure) to
    // committed.  Actual may exceed the reservation by the
    // block that crossed the cap; it is charged in full so
    // the next download sees the budget as spent.
    void settle_reservation(long long reserved, long long actual) {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            reserved_ = std::max(0LL, reserved_ - std::max(0LL, reserved));
            if (reserved_ == 0) has_owner_ = false;
            charge_locked(actual);
        }
        cv_.notify_all();
    }

    // Charge bytes that are already spent (resume length,
    // generated headers, a merged per-ctx counter).
    void charge(long long bytes) {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            charge_locked(bytes);
        }
        cv_.notify_all();
    }

    // Give bytes back (fragment bytes stripped before append,
    // so they never reached the output).  Never below zero:
    // a negative committed would hand the next download more
    // than the limit.
    void refund(long long bytes) {
        if (bytes <= 0) return;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            committed.store(
                std::max(0LL, committed_bytes() - bytes));
        }
        cv_.notify_all();
    }

    // Charge `bytes` only if they fit `limit` alongside what
    // is already committed, waiting for any reservation in
    // flight first (generated header bytes written while a
    // parallel format holds the budget must not slip past
    // the limit uncounted).  False when they do not fit, or
    // the limit is negative.
    bool charge_within(long long limit, long long bytes) {
        if (limit < 0 || bytes < 0) return false;
        std::unique_lock<std::mutex> lock(mutex_);
        if (reserved_ > 0 && has_owner_ &&
            owner_ == std::this_thread::get_id())
            return false;
        cv_.wait(lock, [this] { return reserved_ == 0; });
        if (bytes > limit - committed_bytes()) return false;
        charge_locked(bytes);
        lock.unlock();
        cv_.notify_all();
        return true;
    }

    // Remember that `bytes` of the partial file at `path`
    // are already counted in committed, so a retry resuming
    // that file is not charged for them a second time.
    // Callers note the bytes left on disk when an attempt
    // settles (capped at what was actually charged for them)
    // and clear the entry when the file is consumed,
    // renamed into place, or discarded, so a later unrelated
    // file at the same path cannot claim the credit.
    void note_charged_resume(const std::string& path, long long bytes) {
        if (path.empty() || path == "-") return;
        std::lock_guard<std::mutex> lock(mutex_);
        if (bytes <= 0)
            charged_resume_.erase(resume_key(path));
        else
            charged_resume_[resume_key(path)] = bytes;
    }
    void clear_charged_resume(const std::string& path) {
        note_charged_resume(path, 0);
    }
    // Take the credit for resuming `path` with `resume_len`
    // bytes on disk: the part of those bytes already in
    // committed.  Taking consumes the entry; the attempt
    // re-notes whatever it leaves on disk when it settles,
    // so the same credit cannot be claimed twice.
    long long take_charged_resume(const std::string& path,
                                  long long resume_len) {
        if (path.empty() || path == "-" || resume_len <= 0) return 0;
        std::lock_guard<std::mutex> lock(mutex_);
        auto it = charged_resume_.find(resume_key(path));
        if (it == charged_resume_.end()) return 0;
        long long credit = std::min(it->second, resume_len);
        charged_resume_.erase(it);
        return credit;
    }
    // Fold another budget's committed bytes and resume
    // credits into this one (merging per-ctx budgets into a
    // shared one); the other budget must not be used after.
    void absorb(SharedDownloadBudget& other) {
        std::map<std::string, long long> credits;
        {
            std::lock_guard<std::mutex> lock(other.mutex_);
            credits = other.charged_resume_;
            other.charged_resume_.clear();
        }
        {
            std::lock_guard<std::mutex> lock(mutex_);
            charge_locked(other.committed_bytes());
            for (const auto& kv : credits) {
                long long& slot = charged_resume_[kv.first];
                slot = std::max(slot, kv.second);
            }
        }
        cv_.notify_all();
    }


private:
    static long long saturating_add(long long a, long long b) {
        if (a > std::numeric_limits<long long>::max() - b)
            return std::numeric_limits<long long>::max();
        return a + b;
    }
    void charge_locked(long long bytes) {
        if (bytes <= 0) return;
        committed.store(saturating_add(committed_bytes(), bytes));
    }

    static std::string resume_key(const std::string& path) {
        std::error_code ec;
        std::filesystem::path abs =
            std::filesystem::absolute(path, ec);
        if (ec) return path;
        std::filesystem::path key =
            std::filesystem::weakly_canonical(abs, ec);
        return ec ? abs.string() : key.string();
    }

    mutable std::mutex mutex_;
    std::condition_variable cv_;
    std::map<std::string, long long> charged_resume_;
    long long reserved_ = 0;
    std::thread::id owner_{};
    bool has_owner_ = false;
};
using SharedDownloadBudgetPtr = std::shared_ptr<SharedDownloadBudget>;

class FileDownloader {
public:
    static constexpr long long kTestFileSize = 10241;

    FileDownloader(YdlHooks hooks = YdlHooks(), Value params = Value::object({}));
    virtual ~FileDownloader() = default;

    // FD_NAME: class name minus trailing "FD", snake_cased.
    virtual std::string fd_name() const { return fd_name_from_class_name("FileDownloader"); }
    static std::string fd_name_from_class_name(const std::string& class_name);

    const Value& params() const { return params_; }
    const YdlHooks& hooks() const { return hooks_; }

    // Share one max_filesize budget with other downloaders /
    // formats of the same item (see SharedDownloadBudget).
    // Null (the default) keeps the per-download budget.
    void set_download_budget(SharedDownloadBudgetPtr budget) {
        download_budget_ = std::move(budget);
    }
    const SharedDownloadBudgetPtr& download_budget() const {
        return download_budget_;
    }

    // ---- pure static helpers ----
    static std::string format_seconds(std::optional<double> seconds);
    static std::string format_eta(std::optional<double> seconds);
    static std::optional<double> calc_percent(double byte_counter,
                                              std::optional<double> data_len);
    static std::string format_percent(std::optional<double> percent);
    // calc_eta(rate, remaining): total is NO_DEFAULT.
    static std::optional<long long> calc_eta(double rate, double remaining);
    // calc_eta(start, now, total, current); now nullopt == time.time().
    static std::optional<long long> calc_eta(double start, std::optional<double> now,
                                             std::optional<double> total, double current);
    static std::optional<double> calc_speed(double start, double now, double bytes);
    static std::string format_speed(std::optional<double> speed);
    static std::string format_retries(double retries);
    static long long filesize_or_none(const std::string& filename);
    static int best_block_size(double elapsed_time, double bytes);
    // Deprecated in Python (emits a deprecation warning there); here it
    // just forwards to utils::parse_bytes.
    static std::optional<long long> parse_bytes(const std::string& bytestr);

    // ---- instance helpers ----
    // Sleep seconds slow_down() would sleep (0 when no limit); the
    // sleeping itself is in slow_down().
    static double slow_down_seconds(std::optional<double> rate_limit, double start_time,
                                    std::optional<double> now, double byte_counter);
    void slow_down(double start_time, std::optional<double> now, double byte_counter);

    std::string temp_name(const std::string& filename) const;
    std::string undo_temp_name(const std::string& filename) const;
    static std::string ytdl_filename(const std::string& filename);

    // File access with EACCES/EINVAL retries (file_access_retries=3).
    // Returns the opened file; warns when it ends up unlocked.
    OpenedFile sanitize_open(const std::string& filename, const std::string& open_mode);
    void try_remove(const std::string& filename);
    void try_rename(const std::string& old_filename, const std::string& new_filename);
    // Returns the parsed filetime, or nullopt when skipped / unparseable.
    std::optional<long long> try_utime(const std::string& filename,
                                       std::optional<std::string> last_modified_hdr);

    void report_destination(const std::string& filename);
    void report_resuming_byte(long long resume_len);
    void report_unable_to_resume();
    // frag_index nullopt == NO_DEFAULT (not a fragment download).
    void report_retry(const std::string& err, int count, int retries,
                      std::optional<long long> frag_index = std::nullopt, bool fatal = true);
    // Renders the default template and sends it to to_screen.
    virtual void report_progress_status(const Value& status, const std::string& default_template);
    // Enriches the status dict (like Python) then calls
    // report_progress_status with the selected template.
    void report_progress(Value status);
    virtual bool supports_manifest(const Value& manifest);

    // Returns {ret, downloaded}. real_download() is pure virtual.
    virtual std::pair<bool, bool> download(const std::string& filename, const Value& info_dict,
                                           bool subtitle = false);
    virtual bool real_download(const std::string& filename, const Value& info_dict) = 0;

    using ProgressHook = std::function<void(Value&)>;
    void add_progress_hook(ProgressHook ph);
    void hook_progress(Value& status, const Value& info_dict);

    void debug_cmd(const std::vector<std::string>& args,
                   std::optional<std::string> exe = std::nullopt);
    std::optional<ImpersonateTarget> get_impersonate_target(const Value& info_dict) const;

    // Typed param readers (params is an infodict Value).
    bool param_bool(const std::string& key, bool def = false) const;
    double param_number(const std::string& key, double def = 0) const;
    std::optional<double> param_opt_number(const std::string& key) const;
    std::optional<std::string> param_opt_string(const std::string& key) const;

protected:
    void to_screen(const std::string& msg) const { hooks_.to_screen(msg); }
    void report_error(const std::string& msg) const { hooks_.report_error(msg); }
    void report_warning(const std::string& msg) const { hooks_.report_warning(msg); }
    void write_debug(const std::string& msg, bool only_once = false) const {
        hooks_.write_debug(msg, only_once);
    }
    // One file-access attempt with retries; throws std::system_error
    // when the operation ultimately fails (fatal) or reports it (not fatal).
    template <typename F>
    void with_file_access_retry(const std::string& action, bool fatal, F&& func);

    YdlHooks hooks_;
    Value params_;
    std::vector<ProgressHook> progress_hooks_;
    SharedDownloadBudgetPtr download_budget_;

private:
    void finish_multiline_status() {}  // no-op: needs YoutubeDL printers
    std::mutex progress_delta_mutex_;
    std::chrono::steady_clock::time_point progress_delta_time_ =
        std::chrono::steady_clock::now();
};

// Minimal %(key)s substitution used by the default evaluate_outtmpl.
std::string substitute_outtmpl(const std::string& tmpl, const Value& info);

}  // namespace ytdlp
