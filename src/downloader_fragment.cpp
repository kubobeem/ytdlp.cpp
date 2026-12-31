// Port of yt_dlp/downloader/fragment.py (526 lines).
#include "downloader_fragment.hpp"

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cmath>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <limits>
#include <mutex>
#include <stdexcept>
#include <thread>
#include <unordered_set>
#include <utime.h>

#include "aes.hpp"
#include "progress.hpp"
#include "utils_errors.hpp"
#include "utils_misc.hpp"
#include "utils_networking.hpp"

namespace ytdlp {
namespace {

double now_seconds() { return (double)std::time(nullptr); }

Value headers_to_value(const HTTPHeaderDict& headers) {
    Value::Object obj;
    for (const auto& kv : headers.items()) obj.push_back({kv.first, Value(kv.second)});
    return Value(std::move(obj));
}

HTTPHeaderDict value_to_headers(const Value& v) {
    HTTPHeaderDict h;
    if (v.is_object()) {
        for (const auto& kv : v.as_object()) {
            if (kv.second.is_string()) h.set(kv.first, kv.second.as_string());
        }
    }
    return h;
}


// Manifest/fragment URLs are attacker-controlled: sensitive
// headers scoped to the manifest origin must not ride to a
// different origin's segment/key URLs.  Delegates to the
// shared helper the CLI sub-request paths use too.
HTTPHeaderDict strip_sensitive_cross_origin(HTTPHeaderDict headers,
                                            const std::string& manifest_url,
                                            const std::string& target_url) {
    std::map<std::string, std::string> in;
    for (const auto& kv : headers.items()) in[kv.first] = kv.second;
    HTTPHeaderDict out;
    for (const auto& kv : strip_sensitive_headers_cross_origin(
             in, manifest_url, target_url))
        out.set(kv.first, kv.second);
    return out;
}
Value strip_sensitive_value(const Value& hh, const std::string& manifest_url,
                            const std::string& target_url) {
    return headers_to_value(strip_sensitive_cross_origin(
        value_to_headers(hh), manifest_url, target_url));
}

std::vector<uint8_t> be64_iv(long long media_sequence) {
    std::vector<uint8_t> iv(16, 0);
    uint64_t v = (uint64_t)media_sequence;
    for (int i = 0; i < 8; ++i) iv[8 + i] = (uint8_t)(v >> (56 - 8 * i));
    return iv;
}

// Security caps (manifest/params are attacker-controlled in the
// extractor case): a key URI is a URL, not a document; an AES key is
// 16/24/32 bytes; worker threads are bounded regardless of params.
constexpr size_t kMaxKeyUriSize = 16384;
constexpr size_t kMaxKeySize = 32;
constexpr long long kMaxWorkers = 32;
// Cap on the stripped-bytes credit (see FragCtx): box headers
// are a few bytes, so 64 KiB is generous headroom.  Without a
// cap the credit accumulated fragment over fragment -- each
// stripped fragment raised the next fragment's download cap,
// which raised the next credit, without bound.
constexpr long long kMaxStrippedCredit = 64 * 1024;
long long capped_stripped_credit(long long credit, long long limit) {
    if (limit < 0) return 0;
    return std::clamp(credit, 0LL,
                      std::min(limit, kMaxStrippedCredit));
}

// Lock ctx's shared dest_stream (append/close).  A ctx whose
// io_mutex was nulled by hand falls back to a process-wide mutex
// rather than racing.  Fragment downloads do NOT take this lock:
// each one runs on a fresh HttpFD clone (clone_fragment_dl), so
// concurrent workers actually transfer in parallel instead of
// serializing on the shared ctx.dl.
std::unique_lock<std::mutex> lock_ctx_io(FragCtx& ctx) {
    if (ctx.io_mutex) return std::unique_lock<std::mutex>(*ctx.io_mutex);
    static std::mutex fallback;
    return std::unique_lock<std::mutex>(fallback);
}

// Fresh inner HttpFD for one fragment download.  ctx.dl is only a
// template (prepare_frag_download built it with quiet hooks and
// fragment params; start_frag_download registered the progress
// hook on it): HttpFD keeps mutable per-download state
// (last_filetime, received_bytes, budget allowance, progress
// hooks, progress-delta clock), so sharing it across workers
// raced, and the old fix -- holding io_mutex across the whole
// transfer -- made concurrent_fragment_downloads fully serial
// (measured max in-flight opener calls = 1 at any worker count).
// Cloning per fragment isolates that state; the only shared
// pieces left are read-only (template params/hooks/urlopen) or
// internally synchronized (SharedDownloadBudget, the progress
// hook's own mutex).  Params are shared shallowly (Value copy is
// a shared_ptr) unless the clone carries a download budget:
// HttpFD then mutates params_["max_filesize"] in place, which
// must not write through to the template other workers read, so
// that path deep-copies.  The frag progress hook is re-registered
// on the clone (it serializes itself on its hook_mutex); any
// other hook added directly to ctx.dl is not carried over, same
// as the pre-existing max_filesize fresh-HttpFD path.
std::shared_ptr<HttpFD> clone_fragment_dl(const FragCtx& ctx, YdlHooks hooks,
                                          Value params, UrlOpener urlopen,
                                          bool copy_budget) {
    auto dl = std::make_shared<HttpFD>(std::move(hooks), std::move(params),
                                       std::move(urlopen));
    if (copy_budget && ctx.dl->download_budget())
        dl->set_download_budget(ctx.dl->download_budget());
    if (ctx.frag_progress_hook) dl->add_progress_hook(*ctx.frag_progress_hook);
    return dl;
}
// Clone from the template as-is (no max_filesize reservation).
std::shared_ptr<HttpFD> clone_template_dl(const FragCtx& ctx) {
    const auto& tmpl = ctx.dl;
    Value params = tmpl->download_budget() ? tmpl->params().deep_copy()
                                           : tmpl->params();
    return clone_fragment_dl(ctx, tmpl->hooks(), std::move(params),
                             tmpl->urlopen(), true);
}

// RAII cleanup for downloaded-but-not-yet-appended fragment files:
// on failure/exception the guard deletes whatever is still
// registered; a fragment is dismissed once appended (append_fragment
// already removed it, unless keep_fragments).  The .part resume
// state of an in-flight fragment is deliberately NOT registered.
struct TempFragmentGuard {
    std::function<void(const std::string&)> remove_fn;
    // unordered_set, not vector: the concurrent path registers
    // every fragment file up front and dismisses them one by one
    // during the ordered append, so vector add (linear dedup
    // scan) + dismiss (linear scan + erase memmove) was O(N^2)
    // in fragment count.  Removal order does not matter.
    std::unordered_set<std::string> paths;
    bool keep = false;
    ~TempFragmentGuard() {
        if (keep) return;
        for (const auto& p : paths) {
            if (!p.empty()) {
                try {
                    remove_fn(p);
                } catch (...) {
                }
            }
        }
    }
    void reserve(size_t n) { paths.reserve(n); }
    void add(const std::string& p) {
        if (!p.empty()) paths.insert(p);
    }
    void dismiss(const std::string& p) { paths.erase(p); }
};

// lstat-style check for a path an external/native writer is about
// to truncate or a reader is about to slurp: symlink / FIFO /
// device / socket / directory / hard link (nlink>1) are dangerous
// (writing through them truncates a victim file or blocks on a
// FIFO; reading a hard link leaks its content into the output).
// Returns true when the path exists and is dangerous.
bool path_is_dangerous(const std::string& path) {
    namespace fs = std::filesystem;
    std::error_code ec;
    fs::file_status st = fs::symlink_status(path, ec);
    if (ec || st.type() == fs::file_type::not_found) return false;
    if (fs::is_symlink(st) || !fs::is_regular_file(st)) return true;
    std::error_code ec2;
    auto nlink = fs::hard_link_count(path, ec2);
    return !ec2 && nlink > 1;
}
// Remove a dangerous entry itself (unlink only; the target of a
// symlink / the other hard-link name is untouched).  Directories
// are never removed.  True when the path is now absent or was a
// plain regular file to begin with.
bool remove_dangerous_entry(const std::string& path) {
    namespace fs = std::filesystem;
    if (!path_is_dangerous(path)) return true;
    std::error_code ec;
    if (fs::is_directory(fs::symlink_status(path, ec))) return false;
    fs::remove(path, ec);
    return !ec && !path_is_dangerous(path);
}

// double param -> long long without UB on NaN/inf/huge values.
long long clamp_param_ll(double v, long long lo, long long hi, long long fallback) {
    if (!std::isfinite(v)) return fallback;
    if (v <= (double)lo) return lo;
    if (v >= (double)hi) return hi;
    return (long long)v;
}

}  // namespace

FragmentFD::FragmentFD(YdlHooks hooks, Value params, UrlOpener urlopen)
    : FileDownloader(std::move(hooks), std::move(params)), urlopen_(std::move(urlopen)) {
    // Concurrent workers / parallel ctxs report through these
    // hooks from several threads; caller hooks (e.g. writing to a
    // shared stream or vector) are not required to be thread-safe,
    // so serialize the output hooks.  Copies share hook_mutex_.
    auto mu = hook_mutex_;
    auto wrap = [mu](std::function<void(const std::string&)> fn) {
        return [mu, fn](const std::string& s) {
            std::lock_guard<std::mutex> lock(*mu);
            if (fn) fn(s);
        };
    };
    hooks_.to_screen = wrap(hooks_.to_screen);
    hooks_.report_error = wrap(hooks_.report_error);
    hooks_.report_warning = wrap(hooks_.report_warning);
    hooks_.to_stderr = wrap(hooks_.to_stderr);
    hooks_.to_console_title = wrap(hooks_.to_console_title);
}

std::shared_ptr<Response> FragmentFD::urlopen_request(const Request& req) const {
    if (!urlopen_) throw DownloadError("FragmentFD: no UrlOpener injected (ydl.urlopen)");
    return urlopen_(req);
}

void FragmentFD::report_retry_fragment(const std::string& err, long long frag_index, int count,
                                       int retries) {
    hooks_.deprecation_warning("yt_dlp.downloader.FragmentFD.report_retry_fragment is deprecated. "
                               "Use yt_dlp.downloader.FileDownloader.report_retry instead");
    report_retry(err, count, retries, frag_index);
}

void FragmentFD::report_skip_fragment(long long frag_index, const std::string& err) {
    std::string e = err.empty() ? "" : " " + err + ";";
    to_screen("[download]" + e + " Skipping fragment " + std::to_string(frag_index) + " ...");
}

Request FragmentFD::prepare_url(const Value& info_dict, const std::string& url) {
    HTTPHeaderDict headers;
    if (const Value* hh = info_dict.find("http_headers"))
        headers = strip_sensitive_cross_origin(value_to_headers(*hh),
                                               info_dict.get_string("url"), url);
    return Request(url, std::nullopt, headers);
}

bool FragmentFD::do_ytdl_file(const FragCtx& ctx) const {
    return ctx.do_ytdl_file() && ctx.tmpfilename != "-" && !param_bool("_no_ytdl_file", false);
}

void FragmentFD::read_ytdl_file(FragCtx& ctx) {
    try {
        OpenedFile opened = sanitize_open(ytdl_filename(ctx.filename), "r");
        if (!opened.file) throw std::runtime_error("cannot open .ytdl file");
        std::vector<uint8_t> data = opened.file->read_all();
        opened.file->close();
        Value ytdl_data = parse_json(std::string(data.begin(), data.end()));
        const Value* downloader = ytdl_data.find("downloader");
        if (!downloader) throw std::runtime_error("no downloader key");
        const Value* cur = downloader->find("current_fragment");
        if (!cur) throw std::runtime_error("no current_fragment key");
        ctx.fragment_index = (long long)cur->get_number("index", 0);
        if (const Value* es = downloader->find("extra_state")) ctx.extra_state = *es;
    } catch (...) {
        ctx.ytdl_corrupt = true;
    }
}

void FragmentFD::write_ytdl_file(FragCtx& ctx) {
    OpenedFile opened = sanitize_open(ytdl_filename(ctx.filename), "w");
    Value::Object downloader;
    downloader.push_back({"current_fragment",
                          Value::object({{"index", Value((double)ctx.fragment_index)}})});
    if (!ctx.extra_state.is_null() &&
        !(ctx.extra_state.is_object() && ctx.extra_state.as_object().empty())) {
        downloader.push_back({"extra_state", ctx.extra_state});
    }
    if (ctx.fragment_count) {
        downloader.push_back({"fragment_count", Value((double)*ctx.fragment_count)});
    }
    Value doc = Value::object({{"downloader", Value(std::move(downloader))}});
    std::string text = doc.dump();
    if (opened.file) {
        opened.file->write(text);
        opened.file->close();
    }
}

void FragmentFD::prepare_and_start_frag_download(FragCtx& ctx, const Value& info_dict) {
    prepare_frag_download(ctx);
    start_frag_download(ctx, info_dict);
}

void FragmentFD::prepare_frag_download(FragCtx& ctx) {
    std::string total_frags_str;
    if (!ctx.is_live()) {
        total_frags_str = std::to_string(ctx.total_frags);
        if (ctx.ad_frags) {
            total_frags_str += " (not including " + std::to_string(ctx.ad_frags) + " ad)";
        }
    } else {
        total_frags_str = "unknown (live)";
    }
    to_screen("[" + fd_name() + "] Total fragments: " + total_frags_str);
    report_destination(ctx.filename);

    YdlHooks quiet_hooks = hooks_;
    quiet_hooks.to_screen = [](const std::string&) {};
    quiet_hooks.to_console_title = [](const std::string&) {};
    Value frag_params = params_.deep_copy();
    // Normalize max_filesize to a number: a string value ("50M")
    // would be ignored by HttpFD's numeric param reader and the
    // limit would silently not apply to fragments at all.
    if (auto max_filesize = max_filesize_from_params(params_))
        frag_params.set("max_filesize", Value((double)*max_filesize));
    frag_params.set("noprogress", Value(true));
    frag_params.set("test", Value(false));
    frag_params.set("sleep_interval", Value(0.0));
    frag_params.set("max_sleep_interval", Value(0.0));
    frag_params.set("sleep_interval_subtitles", Value(0.0));
    auto dl = std::make_shared<HttpFD>(quiet_hooks, frag_params, urlopen_);

    std::string tmpfilename = temp_name(ctx.filename);
    // A pre-planted symlink/FIFO/device/hard link at the .part
    // name (or at the final name when temp_name returns it) must
    // not be truncated/appended through.
    if (tmpfilename != "-" && path_is_dangerous(tmpfilename))
        throw DownloadError(
            "refusing to download through non-regular file: " + tmpfilename);
    std::string open_mode = "wb";
    long long resume_len = filesize_or_none(tmpfilename);
    if (resume_len > 0) open_mode = "ab";

    ctx.tmpfilename = tmpfilename;
    ctx.fragment_index = 0;

    if (do_ytdl_file(ctx)) {
        bool ytdl_file_exists =
            std::filesystem::is_regular_file(ytdl_filename(ctx.filename));
        bool continuedl = param_bool("continuedl", true);
        if (continuedl && ytdl_file_exists) {
            read_ytdl_file(ctx);
            bool is_corrupt = ctx.ytdl_corrupt;
            bool is_inconsistent = ctx.fragment_index > 0 && resume_len == 0;
            if (is_corrupt || is_inconsistent) {
                std::string message = is_corrupt ? ".ytdl file is corrupt"
                                                 : "Inconsistent state of incomplete fragment download";
                report_warning(message + ". Restarting from the beginning ...");
                ctx.fragment_index = 0;
                resume_len = 0;
                ctx.ytdl_corrupt = false;
                write_ytdl_file(ctx);
            }
        } else {
            if (!continuedl) {
                if (ytdl_file_exists) read_ytdl_file(ctx);
                ctx.fragment_index = 0;
                resume_len = 0;
            }
            write_ytdl_file(ctx);
        }
    }

    // Restarting from the beginning (continuedl off, corrupt
    // or inconsistent .ytdl state) must truncate the stale
    // .part file, not append to it: the open mode was chosen
    // from the pre-restart size, so a 900-byte leftover used
    // to ride into the output uncharged under a 1000-byte
    // limit while only the new 100-byte fragment was counted.
    open_mode = resume_len > 0 ? "ab" : "wb";
    OpenedFile opened = sanitize_open(tmpfilename, open_mode);
    // Charge what is actually on disk after the open, not
    // the size seen before it: truncation, a sanitized
    // filename, or a file that changed in between must not
    // leave the ledger describing a different file.
    if (!opened.is_stdout)
        resume_len = filesize_or_none(opened.filename);
    auto sink = std::make_shared<OutputSink>();
    sink->file = std::move(opened.file);
    sink->is_stdout = opened.is_stdout;
    ctx.dl = dl;
    ctx.dest_stream = sink;
    ctx.tmpfilename = opened.filename;
    ctx.complete_frags_downloaded_bytes = resume_len;
    ctx.appended_bytes = resume_len;
    ctx.budget_inflight_bytes = 0;
    ctx.budget_stripped_credit = 0;
    // Adopt the caller's shared budget (ctx first, then the
    // downloader's), or create a per-download one.  The resume
    // length is charged into it; a shared budget is never reset
    // to this ctx's resume length, or parallel formats would
    // each get the full limit again.
    if (!ctx.download_budget) ctx.download_budget = download_budget_;
    if (!ctx.download_budget)
        ctx.download_budget = std::make_shared<SharedDownloadBudget>();
    // Charge only the resume bytes no earlier attempt has
    // paid for: re-preparing a partial assembled file (a
    // retry of the whole download) used to charge its whole
    // length again on top of the fragments already counted,
    // so the retry saw a spent budget and could never
    // complete within the limit.  The uncredited part must
    // fit the limit alongside everything else committed,
    // waiting out a parallel format's reservation instead
    // of slipping past it.
    long long credit =
        ctx.download_budget->take_charged_resume(ctx.tmpfilename,
                                                 resume_len);
    long long uncredited = resume_len - credit;
    if (uncredited > 0) {
        if (auto limit = max_filesize_from_params(params_);
            limit &&
            !ctx.download_budget->charge_within(*limit, uncredited)) {
            ctx.download_budget->note_charged_resume(ctx.tmpfilename,
                                                     credit);
            if (ctx.dest_stream) ctx.dest_stream->close();
            throw DownloadError(
                "File is larger than max-filesize (" +
                std::to_string(ctx.download_budget->total_bytes()) +
                " bytes >= " + std::to_string(*limit) +
                " bytes). Aborting.");
        }
        if (!max_filesize_from_params(params_))
            ctx.download_budget->charge(uncredited);
    }
    ctx.download_budget->note_charged_resume(ctx.tmpfilename,
                                             resume_len);
}

double FragmentFD::start_frag_download(FragCtx& ctx, const Value& info_dict) {
    if (!ctx.dl) throw DownloadError("FragmentFD: start_frag_download before prepare");
    long long resume_len = ctx.complete_frags_downloaded_bytes;
    long long total_frags = ctx.total_frags;
    std::optional<std::string> ctx_id = ctx.ctx_id;

    auto state = std::make_shared<Value>(Value::object({
        {"status", Value("downloading")},
        {"downloaded_bytes", Value((double)resume_len)},
        {"fragment_index", Value((double)ctx.fragment_index)},
        {"fragment_count", Value((double)total_frags)},
        {"filename", Value(ctx.filename)},
        {"tmpfilename", Value(ctx.tmpfilename)},
    }));
    auto progress = std::make_shared<ProgressCalculator>(resume_len);
    auto hook_mutex = std::make_shared<std::mutex>();

    ctx.started = now_seconds();
    // NB: info_dict is captured BY VALUE: callers often pass a
    // temporary (like Python's closure keeping the dict alive).
    auto progress_hook =
        [this, &ctx, info_dict, state, progress, hook_mutex, total_frags, ctx_id](Value& s) {
            std::lock_guard<std::mutex> lock(*hook_mutex);
            std::string status = s.get_string("status");
            if (status != "downloading" && status != "finished") return;
            if (total_frags == 0 && ctx.fragment_count) {
                state->set("fragment_count", Value((double)*ctx.fragment_count));
            }
            if (ctx_id) {
                const Value* s_ctx = s.find("ctx_id");
                if (!s_ctx || !s_ctx->is_string() || s_ctx->as_string() != *ctx_id) return;
            }
            state->set("max_progress",
                       ctx.max_progress ? Value((double)*ctx.max_progress) : Value());
            state->set("progress_idx",
                       ctx.progress_idx ? Value((double)*ctx.progress_idx) : Value());
            state->set("elapsed", Value(progress->elapsed()));
            long long frag_total_bytes = 0;
            if (const Value* tb = s.find("total_bytes")) {
                if (tb->is_number()) frag_total_bytes = (long long)tb->as_number();
            }
            Value info_d = Value::object({});
            if (const Value* id = s.find("info_dict")) info_d = *id;
            s.erase("info_dict");
            s.set("fragment_info_dict", info_d);

            std::optional<long long> downloaded_bytes;
            if (const Value* db = s.find("downloaded_bytes")) {
                if (db->is_number()) downloaded_bytes = (long long)db->as_number();
            }
            if (!ctx.is_live()) {
                // fragment_index is state, not a trusted divisor: it
                // can be -1 (or NaN via a corrupt resume), which made
                // this a division by zero / UB cast.
                double denom = state->get_number("fragment_index") + 1;
                double estimated = 0;
                if (std::isfinite(denom) && denom > 0 && total_frags > 0) {
                    estimated = ((double)ctx.complete_frags_downloaded_bytes + frag_total_bytes) /
                                denom * (double)total_frags;
                }
                if (!std::isfinite(estimated) || estimated < 0) estimated = 0;
                if (estimated > 9.0e18) estimated = 9.0e18;
                progress->set_total((long long)estimated);
                progress->update(downloaded_bytes);
                auto tot = progress->total();
                state->set("total_bytes_estimate", tot ? Value((double)*tot) : Value());
            } else {
                progress->update(downloaded_bytes);
            }
            if (status == "finished") {
                state->set("fragment_index",
                           Value(state->get_number("fragment_index") + 1));
                ctx.fragment_index = (long long)state->get_number("fragment_index");
                progress->thread_reset();
            }
            long long downloaded = progress->downloaded();
            state->set("downloaded_bytes", Value((double)downloaded));
            ctx.complete_frags_downloaded_bytes = downloaded;
            auto speed = progress->speed().smooth();
            state->set("speed", speed ? Value(*speed) : Value());
            ctx.speed = speed ? *speed : 0;
            auto eta = progress->eta().smooth();
            state->set("eta", eta ? Value(*eta) : Value());
            hook_progress(*state, info_dict);
        };
    ctx.frag_progress_hook =
        std::make_shared<FileDownloader::ProgressHook>(progress_hook);
    ctx.dl->add_progress_hook(progress_hook);
    return ctx.started;
}

bool FragmentFD::finish_frag_download(FragCtx& ctx, const Value& info_dict) {
    {
        auto lock = lock_ctx_io(ctx);
        if (ctx.dest_stream) ctx.dest_stream->close();
    }
    if (do_ytdl_file(ctx)) try_remove(ytdl_filename(ctx.filename));
    double elapsed = now_seconds() - ctx.started;

    bool to_file = ctx.tmpfilename != "-";
    if (to_file && path_is_dangerous(ctx.tmpfilename)) {
        report_error("refusing non-regular downloaded file: " + ctx.tmpfilename);
        return false;
    }
    long long downloaded_bytes = to_file ? filesize_or_none(ctx.tmpfilename)
                                         : ctx.complete_frags_downloaded_bytes;
    if (auto max_filesize = max_filesize_from_params(params_);
        max_filesize && downloaded_bytes > *max_filesize) {
        if (to_file) try_remove(ctx.tmpfilename);
        if (ctx.download_budget)
            ctx.download_budget->clear_charged_resume(ctx.tmpfilename);
        report_error("File is larger than max-filesize (" +
                     std::to_string(downloaded_bytes) + " bytes > " +
                     std::to_string(*max_filesize) + " bytes). Aborting.");
        return false;
    }
    if (!downloaded_bytes) {
        if (to_file) try_remove(ctx.tmpfilename);
        if (ctx.download_budget)
            ctx.download_budget->clear_charged_resume(ctx.tmpfilename);
        report_error("The downloaded file is empty");
        return false;
    }
    if (ctx.download_budget)
        ctx.download_budget->clear_charged_resume(ctx.tmpfilename);
    if (to_file) {
        try_rename(ctx.tmpfilename, ctx.filename);
        if (param_bool("updatetime", false) && ctx.fragment_filetime) {
            try {
                struct utimbuf times {};
                times.actime = (time_t)now_seconds();
                times.modtime = (time_t)*ctx.fragment_filetime;
                ::utime(ctx.filename.c_str(), &times);
            } catch (...) {
            }
        }
    }
    Value status = Value::object({
        {"downloaded_bytes", Value((double)downloaded_bytes)},
        {"total_bytes", Value((double)downloaded_bytes)},
        {"filename", Value(ctx.filename)},
        {"status", Value("finished")},
        {"elapsed", Value(elapsed)},
    });
    if (ctx.ctx_id) status.set("ctx_id", Value(*ctx.ctx_id));
    status.set("max_progress", ctx.max_progress ? Value((double)*ctx.max_progress) : Value());
    status.set("progress_idx", ctx.progress_idx ? Value((double)*ctx.progress_idx) : Value());
    hook_progress(status, info_dict);
    return true;
}

void FragmentFD::prepare_external_frag_download(FragCtx& ctx) {
    std::string total_frags_str;
    if (!ctx.is_live()) {
        total_frags_str = std::to_string(ctx.total_frags);
        if (ctx.ad_frags) {
            total_frags_str += " (not including " + std::to_string(ctx.ad_frags) + " ad)";
        }
    } else {
        total_frags_str = "unknown (live)";
    }
    to_screen("[" + fd_name() + "] Total fragments: " + total_frags_str);
    ctx.tmpfilename = temp_name(ctx.filename);
    ctx.fragment_index = 0;
    if (!ctx.download_budget) ctx.download_budget = download_budget_;
    if (!ctx.download_budget)
        ctx.download_budget = std::make_shared<SharedDownloadBudget>();
}

bool FragmentFD::download_fragment(FragCtx& ctx, const std::string& frag_url,
                                   const Value& info_dict,
                                   const std::optional<HTTPHeaderDict>& headers,
                                   const std::optional<std::string>& request_data,
                                   const std::optional<std::pair<
                                       long long, std::optional<long long>>>&
                                       byte_range) {
    std::string fragment_filename =
        ctx.tmpfilename + "-Frag" + std::to_string(ctx.fragment_index);
    std::optional<long long> expected_bytes;
    if (byte_range) {
        if (byte_range->first < 0 ||
            (byte_range->second &&
             *byte_range->second <= byte_range->first)) {
            ctx.last_error = "invalid byte_range";
            return false;
        }
        if (byte_range->second)
            expected_bytes =
                *byte_range->second - byte_range->first;
    }
    Value fragment_info_dict = Value::object({{"url", Value(frag_url)}});
    if (headers) {
        fragment_info_dict.set(
            "http_headers",
            headers_to_value(strip_sensitive_cross_origin(
                *headers, info_dict.get_string("url"), frag_url)));
    } else if (const Value* hh = info_dict.find("http_headers")) {
        fragment_info_dict.set(
            "http_headers",
            strip_sensitive_value(*hh, info_dict.get_string("url"), frag_url));
    }
    if (request_data) fragment_info_dict.set("request_data", Value(*request_data));
    if (ctx.ctx_id) fragment_info_dict.set("ctx_id", Value(*ctx.ctx_id));

    if (!ctx.dl) throw DownloadError("FragmentFD: download_fragment before prepare");
    // Pre-planted symlink/FIFO/device/hard link at the fragment
    // name or its .part name: remove the entry itself before the
    // inner downloader truncates/appends through it (a FIFO
    // would also block the open).  A plain regular resume file
    // is kept.
    for (const std::string& candidate :
         {fragment_filename, fragment_filename + ".part"}) {
        if (!remove_dangerous_entry(candidate))
            throw DownloadError(
                "refusing to download fragment through non-regular file: " +
                candidate);
    }
    std::string fragment_part = ctx.dl->temp_name(fragment_filename);
    if (expected_bytes && ctx.dl->param_bool("continuedl", true)) {
        // Resume state is judged against the known fragment
        // length before any request: a completed fragment
        // file of the wrong size is stale/corrupt and must
        // not ride the already-downloaded shortcut into the
        // output; an overlong .part can never become this
        // fragment (resuming it requests start>end, burns
        // the internal retries on a conflicting range, and
        // then re-downloads anyway); an exactly-complete
        // .part is promoted so the normal path accounts it
        // against the budget with zero transfers instead of
        // requesting bytes=end-(end-1).  Discarded bytes
        // keep their earlier budget charge (no refund), so
        // discarding cannot refill the budget.
        long long whole = filesize_or_none(fragment_filename);
        bool whole_exists =
            std::filesystem::is_regular_file(fragment_filename);
        if (whole_exists && whole != *expected_bytes) {
            try_remove(fragment_filename);
            whole_exists = false;
        }
        if (fragment_part != fragment_filename) {
            long long part = filesize_or_none(fragment_part);
            bool part_exists =
                std::filesystem::is_regular_file(fragment_part);
            if (part_exists && part > *expected_bytes) {
                try_remove(fragment_part);
            } else if (part_exists && !whole_exists &&
                       part == *expected_bytes) {
                try_rename(fragment_part, fragment_filename);
                if (!std::filesystem::is_regular_file(
                        fragment_filename) ||
                    std::filesystem::is_regular_file(
                        fragment_part))
                    throw DownloadError(
                        "unable to promote complete fragment "
                        "resume file: " +
                        fragment_part);
            }
        }
    }
    long long frag_resume_len = 0;
    if (ctx.dl->param_bool("continuedl", true)) {
        frag_resume_len = filesize_or_none(fragment_part);
    }
    fragment_info_dict.set("frag_resume_len", Value((double)frag_resume_len));
    ctx.frag_resume_len = frag_resume_len;

    // No io_mutex here: the transfer runs on a per-fragment
    // HttpFD clone (below), ctx is this worker's own copy, and
    // dest_stream is only touched by the ordered append phase.
    // Holding the lock across dl->download() used to serialize
    // every concurrent worker on the network wait itself.
    // max_filesize budget reservation: this fragment reserves
    // everything left of the limit (resume bytes + every
    // fragment downloaded so far count against it) before
    // transferring, so parallel formats/workers wait for the
    // settle instead of each being handed the full remainder
    // and only being charged afterwards.  A fresh inner
    // HttpFD carries reservation + resume credit as its
    // file-size cap and the reservation alone as its
    // cumulative-received allowance; its "larger than
    // max-filesize" screen message is captured so the abort
    // is not mistaken for a skippable fragment.  The guard
    // settles on every exit path with this attempt's new
    // bytes -- cumulative received across the inner retries,
    // or the fragment's growth past the resume credit,
    // whichever is larger -- so a failed or discarded
    // fragment stays charged and retrying it cannot refill
    // the budget, while resume bytes an earlier attempt
    // already paid for are neither charged again nor judged
    // against the bare reservation (that made a 600-byte
    // partial under a 1000-byte limit abort against the
    // 400-byte remainder and lose its .part file).
    std::shared_ptr<HttpFD> dl;
    std::shared_ptr<std::string> max_exceeded_msg;
    std::optional<long long> max_filesize = max_filesize_from_params(params_);
    long long stripped_credit = 0;
    long long resume_credit = 0;
    struct ReservationGuard {
        SharedDownloadBudgetPtr budget;
        long long reserved = 0;
        long long settle_bytes = 0;
        bool active = false;      // holds a reservation
        bool charge_only = false; // no reservation, charge settle
        bool done = false;
        void flush() {
            if (done || !budget) return;
            done = true;
            if (active)
                budget->settle_reservation(reserved, settle_bytes);
            else if (charge_only)
                budget->charge(settle_bytes);
        }
        ~ReservationGuard() { flush(); }
    } reservation;
    // Credit is taken against what is actually on disk --
    // the .part file and a completed fragment file alike --
    // not against frag_resume_len: with continuedl off the
    // resume length is 0, so an early failure (404 before
    // anything is truncated) used to leave the credited
    // 600-byte .part in place, charge it a second time at
    // settle, and spend the budget so the resume that would
    // have completed the file was refused.  The total is
    // capped at the bytes on disk and at what the budget
    // has actually committed, so duplicate claims for the
    // same bytes cannot inflate the inner cap.
    auto take_disk_credit = [&] {
        long long part = filesize_or_none(fragment_part);
        long long whole = filesize_or_none(fragment_filename);
        long long credit = ctx.download_budget->take_charged_resume(
            fragment_part, part);
        long long disk = part;
        if (fragment_part != fragment_filename) {
            credit += ctx.download_budget->take_charged_resume(
                fragment_filename, whole);
            disk += whole;
        }
        return std::min({credit, disk,
                         ctx.download_budget->committed_bytes()});
    };
    if (max_filesize) {
        if (!ctx.download_budget) {
            ctx.download_budget =
                std::make_shared<SharedDownloadBudget>();
            ctx.download_budget->charge(ctx.appended_bytes);
            if (ctx.tmpfilename != "-")
                ctx.download_budget->note_charged_resume(
                    ctx.tmpfilename, ctx.appended_bytes);
        }
        // The stripped-bytes credit (downloaded bytes that did
        // not reach the output, e.g. F4M box headers) is added
        // back to the cap, capped: generated header bytes are
        // charged to the budget when written, and without the
        // credit a fragment whose stripped form fits the limit
        // exactly would be rejected at download time for its
        // box header.
        stripped_credit = capped_stripped_credit(
            ctx.budget_stripped_credit, *max_filesize);
        auto reserved = ctx.download_budget->reserve_remaining(
            *max_filesize, stripped_credit);
        if (!reserved)
            // Nothing transferred, nothing discarded: the
            // partial fragment and its resume credit stay
            // for a retry under a budget that can fit it.
            throw std::runtime_error(
                "File is larger than max-filesize (" +
                std::to_string(ctx.download_budget->total_bytes()) +
                " bytes >= " + std::to_string(*max_filesize) +
                " bytes). Aborting.");
        reservation.budget = ctx.download_budget;
        reservation.reserved = *reserved;
        reservation.active = true;
        resume_credit = take_disk_credit();
        // Recreate the inner dl with reservation+credit as its
        // file-size cap (params are immutable after construction).
        max_exceeded_msg = std::make_shared<std::string>();
        YdlHooks quiet_hooks = hooks_;
        quiet_hooks.to_screen = [max_exceeded_msg](const std::string& m) {
            if (m.find("larger than max-filesize") != std::string::npos)
                *max_exceeded_msg = m;
        };
        quiet_hooks.to_console_title = [](const std::string&) {};
        Value frag_params = params_.deep_copy();
        frag_params.set(
            "max_filesize",
            Value((double)(*reserved + resume_credit)));
        frag_params.set("noprogress", Value(true));
        frag_params.set("test", Value(false));
        frag_params.set("sleep_interval", Value(0.0));
        frag_params.set("max_sleep_interval", Value(0.0));
        frag_params.set("sleep_interval_subtitles", Value(0.0));
        dl = clone_fragment_dl(ctx, std::move(quiet_hooks),
                               std::move(frag_params), urlopen_, false);
        dl->set_budget_allowance(*reserved, resume_credit);
    } else if (ctx.download_budget) {
        dl = clone_template_dl(ctx);
        // No limit to reserve against, but keep the shared
        // accounting (and resume credit) accurate.
        reservation.budget = ctx.download_budget;
        reservation.charge_only = true;
        resume_credit = take_disk_credit();
        dl->set_budget_allowance(
            std::numeric_limits<long long>::max(), resume_credit);
    } else {
        // No limit and no budget: a fresh clone already has no
        // allowance / received count from a previous fragment;
        // set the allowance explicitly to keep that invariant
        // obvious at the call site.
        dl = clone_template_dl(ctx);
        dl->set_budget_allowance(
            std::numeric_limits<long long>::max(), 0);
    }
    auto disk_bytes = [&] {
        long long bytes = filesize_or_none(fragment_filename);
        if (fragment_part != fragment_filename)
            bytes += filesize_or_none(fragment_part);
        return bytes;
    };
    auto settle_amount = [&] {
        return std::max({dl->received_bytes(),
                         disk_bytes() - resume_credit, 0LL});
    };
    auto note_leftover_credit = [&] {
        if (!ctx.download_budget) return;
        long long part = fragment_part == fragment_filename
                             ? 0
                             : filesize_or_none(fragment_part);
        long long whole = filesize_or_none(fragment_filename);
        long long charged = resume_credit + reservation.settle_bytes;
        // One claim for the leftover bytes, on the file that
        // holds them: noting both the .part and the completed
        // fragment let the same paid bytes be claimed twice.
        if (part > 0) {
            ctx.download_budget->note_charged_resume(
                fragment_part, std::min(part, charged));
            ctx.download_budget->clear_charged_resume(
                fragment_filename);
        } else if (whole > 0) {
            ctx.download_budget->note_charged_resume(
                fragment_filename, std::min(whole, charged));
            ctx.download_budget->clear_charged_resume(fragment_part);
        } else {
            ctx.download_budget->clear_charged_resume(fragment_part);
            ctx.download_budget->clear_charged_resume(fragment_filename);
        }
    };
    // The inner downloader enforces the slice proof for
    // this attempt only; the guard clears it on every exit
    // so a shared ctx.dl never leaks the expectation into
    // a later non-range fragment.
    struct ExpectedRangeGuard {
        HttpFD* dl;
        ~ExpectedRangeGuard() { dl->set_expected_range(std::nullopt); }
    } expected_guard{dl.get()};
    dl->set_expected_range(byte_range);
    std::pair<bool, bool> result;
    try {
        result = dl->download(fragment_filename, fragment_info_dict);
    } catch (...) {
        reservation.settle_bytes = settle_amount();
        note_leftover_credit();
        throw;
    }
    if (!result.first) {
        if (max_filesize && !max_exceeded_msg->empty()) {
            // Truly over the allowance (file size past
            // reservation + credit, or cumulative received
            // past the reservation): discard the partial
            // fragment; the assembled file would exceed the
            // limit, so this is fatal, not a skippable
            // unavailable fragment.  At least the whole
            // reservation stays charged, so a retry is
            // refused up front instead of transferring up to
            // the limit again.
            reservation.settle_bytes =
                std::max(settle_amount(), reservation.reserved);
            try_remove(fragment_filename);
            try_remove(fragment_part);
            if (ctx.download_budget) {
                ctx.download_budget->clear_charged_resume(
                    fragment_filename);
                ctx.download_budget->clear_charged_resume(fragment_part);
            }
            throw std::runtime_error(*max_exceeded_msg);
        }
        reservation.settle_bytes = settle_amount();
        note_leftover_credit();
        return false;
    }
    {
        long long frag_bytes = filesize_or_none(fragment_filename);
        ctx.budget_inflight_bytes = frag_bytes;
        reservation.settle_bytes = settle_amount();
        reservation.flush();
        note_leftover_credit();
        if (max_filesize && ctx.download_budget) {
            long long committed =
                ctx.download_budget->committed_bytes() - stripped_credit;
            if (committed > *max_filesize) {
                // Discard the fragment file, but keep its
                // charge: refunding it would let the same
                // bytes be transferred again on every retry.
                try_remove(fragment_filename);
                ctx.download_budget->clear_charged_resume(
                    fragment_filename);
                ctx.budget_inflight_bytes = 0;
                throw std::runtime_error(
                    "File is larger than max-filesize (" +
                    std::to_string(committed) + " bytes > " +
                    std::to_string(*max_filesize) + " bytes). Aborting.");
            }
        }
        if (expected_bytes && frag_bytes != *expected_bytes) {
            // Backstop for a body that passed the header
            // checks but is not the fragment (short read
            // under a correct Content-Range, overlong
            // body): discard the file, keep the budget
            // charge for the bytes transferred, and fail
            // the fragment so skip/fatal policy applies
            // instead of appending a truncated slice.
            try_remove(fragment_filename);
            if (ctx.download_budget) {
                ctx.download_budget->clear_charged_resume(
                    fragment_filename);
                ctx.download_budget->clear_charged_resume(
                    fragment_part);
            }
            ctx.budget_inflight_bytes = 0;
            ctx.last_error =
                "fragment size mismatch: got " +
                std::to_string(frag_bytes) + " bytes, expected " +
                std::to_string(*expected_bytes) + " bytes";
            return false;
        }
    }
    if (auto ft = dl->last_filetime()) ctx.fragment_filetime = ft;
    ctx.fragment_filename_sanitized = fragment_filename;
    return true;
}

std::optional<std::vector<uint8_t>> FragmentFD::read_fragment(FragCtx& ctx) {
    if (ctx.fragment_filename_sanitized.empty()) return std::nullopt;
    // Swapped-in symlink/FIFO/device/hard link: never read through
    // it (FIFO blocks, hard link leaks the victim into the output).
    if (path_is_dangerous(ctx.fragment_filename_sanitized))
        throw DownloadError("refusing non-regular fragment file: " +
                            ctx.fragment_filename_sanitized);
    try {
        OpenedFile opened = sanitize_open(ctx.fragment_filename_sanitized, "rb");
        ctx.fragment_filename_sanitized = opened.filename;
        if (!opened.file) return std::vector<uint8_t>{};
        std::vector<uint8_t> data = opened.file->read_all();
        opened.file->close();
        return data;
    } catch (const std::system_error& err) {
        if (err.code().value() == ENOENT) {
            if (ctx.is_live()) return std::nullopt;
            throw;
        }
        throw;
    }
}

void FragmentFD::append_fragment(FragCtx& ctx, const std::vector<uint8_t>& frag_content) {
    if (!ctx.dest_stream) throw DownloadError("FragmentFD: append_fragment before prepare");
    auto lock = lock_ctx_io(ctx);
    // max_filesize applies to the assembled file: fragments that
    // are each under the limit must not add up past it.  The
    // shared budget is consulted too, so other formats' bytes
    // count even when this ctx's own appended total fits.
    if (auto max_filesize = max_filesize_from_params(params_);
        max_filesize &&
        (ctx.appended_bytes + (long long)frag_content.size() >
             *max_filesize ||
         // Only when this ctx's fragment is the in-flight one:
         // in the concurrent path every fragment is already
         // charged to the budget before appends begin, and
         // adding the appended size again would double-count.
         (ctx.download_budget && ctx.budget_inflight_bytes > 0 &&
          ctx.download_budget->committed_bytes() -
                  ctx.budget_inflight_bytes +
                  (long long)frag_content.size() >
              *max_filesize))) {
        long long total = ctx.appended_bytes +
                          (long long)frag_content.size();
        // Clean up the temp fragment before throwing, but keep
        // its budget charge: the bytes were transferred, and
        // refunding them would let a retry transfer them again
        // against a refilled budget.  The concurrent-path
        // marker (inflight < 0) is left alone.
        if (do_ytdl_file(ctx)) write_ytdl_file(ctx);
        if (!param_bool("keep_fragments", false)) {
            try_remove(ctx.fragment_filename_sanitized);
            if (ctx.download_budget)
                ctx.download_budget->clear_charged_resume(
                    ctx.fragment_filename_sanitized);
        }
        if (ctx.budget_inflight_bytes > 0)
            ctx.budget_inflight_bytes = 0;
        ctx.fragment_filename_sanitized.clear();
        throw DownloadError("File is larger than max-filesize (" +
                            std::to_string(total) + " bytes > " +
                            std::to_string(*max_filesize) +
                            " bytes). Aborting.");
    }
    try {
        ctx.dest_stream->write(frag_content);
        ctx.appended_bytes += (long long)frag_content.size();
        // Settle the budget: the downloaded bytes were charged
        // in full; refund (or charge) the difference between
        // downloaded and appended, and remember it as credit
        // for the next fragment's download cap.
        // budget_inflight_bytes < 0 marks the concurrent path,
        // where worker copies already charged every download to
        // the shared budget before appends begin: settling here
        // would charge the appended bytes a second time.
        if (ctx.budget_inflight_bytes >= 0) {
            long long delta = ctx.budget_inflight_bytes -
                              (long long)frag_content.size();
            if (ctx.download_budget) {
                if (delta > 0)
                    ctx.download_budget->refund(delta);
                else if (delta < 0)
                    ctx.download_budget->charge(-delta);
            }
            // Replace, never accumulate, and cap: an ever-
            // growing credit raised every next fragment's
            // download cap without bound.
            auto limit = max_filesize_from_params(params_);
            ctx.budget_stripped_credit = capped_stripped_credit(
                delta, limit.value_or(kMaxStrippedCredit));
            ctx.budget_inflight_bytes = 0;
        }
        // The assembled partial now holds appended_bytes
        // already charged (net of stripped bytes): remember
        // that, so re-preparing it on a retry does not charge
        // the whole file again.
        if (ctx.download_budget && ctx.tmpfilename != "-")
            ctx.download_budget->note_charged_resume(
                ctx.tmpfilename, ctx.appended_bytes);
    } catch (...) {
        // The finally block below still runs (Python try/finally).
        if (do_ytdl_file(ctx)) write_ytdl_file(ctx);
        if (!param_bool("keep_fragments", false)) {
            try_remove(ctx.fragment_filename_sanitized);
            if (ctx.download_budget)
                ctx.download_budget->clear_charged_resume(
                    ctx.fragment_filename_sanitized);
        }
        ctx.fragment_filename_sanitized.clear();
        throw;
    }
    if (do_ytdl_file(ctx)) write_ytdl_file(ctx);
    if (!param_bool("keep_fragments", false))
        try_remove(ctx.fragment_filename_sanitized);
    // The claim moves to the assembled file (noted above)
    // even when keep_fragments keeps the fragment file
    // itself: the same paid bytes sat in both files, and
    // leaving a claim on each let them be taken twice --
    // 700 bytes committed, 1400 bytes of credit claimable
    // across the .part and the kept fragment.
    if (ctx.download_budget)
        ctx.download_budget->clear_charged_resume(
            ctx.fragment_filename_sanitized);
    ctx.fragment_filename_sanitized.clear();
}

void FragmentFD::append_direct(FragCtx& ctx, const std::vector<uint8_t>& data) {
    if (!ctx.dest_stream) throw DownloadError("FragmentFD: append_direct before prepare");
    if (data.empty()) return;
    // Same assembled-file accounting as append_fragment,
    // including bytes other formats charged to the shared
    // budget.  The budget charge is taken before writing and
    // waits out any reservation a parallel format holds, so
    // header bytes cannot slip past the limit while another
    // download has the remainder reserved.
    auto max_filesize = max_filesize_from_params(params_);
    long long size = (long long)data.size();
    bool over = max_filesize &&
                ctx.appended_bytes + size > *max_filesize;
    if (!over && ctx.download_budget) {
        if (max_filesize)
            over = !ctx.download_budget->charge_within(*max_filesize,
                                                       size);
        else
            ctx.download_budget->charge(size);
    }
    if (over) {
        throw DownloadError("File is larger than max-filesize (" +
                            std::to_string(ctx.appended_bytes + size) +
                            " bytes > " +
                            std::to_string(*max_filesize) +
                            " bytes). Aborting.");
    }
    auto lock = lock_ctx_io(ctx);
    ctx.dest_stream->write(data);
    ctx.appended_bytes += size;
    if (ctx.download_budget && ctx.tmpfilename != "-")
        ctx.download_budget->note_charged_resume(ctx.tmpfilename,
                                                 ctx.appended_bytes);
    // Already charged to the shared budget above: the next
    // fragment's download cap must account for these header
    // bytes, or the assembled file only discovers the overage
    // at the final check after downloading past it.  Exact-fit
    // F4M downloads still work because append_fragment
    // refunds the stripped box-header bytes as credit.
}

FragmentFD::Decrypter FragmentFD::decrypter(const Value& info_dict) {
    auto key_cache = std::make_shared<std::map<std::string, std::vector<uint8_t>>>();
    auto mutex = std::make_shared<std::mutex>();
    bool is_test = param_bool("test", false);
    return [this, info_dict, key_cache, mutex, is_test](
               Fragment& fragment,
               std::optional<std::vector<uint8_t>> frag_content)
               -> std::optional<std::vector<uint8_t>> {
        // The mutex guards key_cache and the shared decrypt_info
        // Value (fragments may share one object; the fetched KEY
        // is written back into it).  It is released before the
        // AES decrypt itself, which only reads the local key/iv
        // copies, so concurrent decrypts no longer serialize on
        // the cipher.  Non-AES content is moved through, not
        // copied: the append chain used to copy every fragment
        // here and again in append_one_fragment.
        std::unique_lock<std::mutex> lock(*mutex);
        if (!frag_content) return std::nullopt;
        if (!fragment.decrypt_info.is_object()) return frag_content;
        const Value& di = fragment.decrypt_info;
        if (di.get_string("METHOD") != "AES-128") return frag_content;
        std::vector<uint8_t> iv;
        const Value* ivv = di.find("IV");
        if (ivv && ivv->is_string() && !ivv->as_string().empty()) {
            const std::string& s = ivv->as_string();
            if (s.size() != 16) throw DownloadError("FragmentFD: invalid AES IV size");
            iv.assign(s.begin(), s.end());
        } else {
            iv = be64_iv(fragment.media_sequence);
        }
        std::vector<uint8_t> key;
        const Value* keyv = di.find("KEY");
        if (keyv && keyv->is_string() && !keyv->as_string().empty()) {
            const std::string& s = keyv->as_string();
            if (s.size() != 16 && s.size() != 24 && s.size() != 32)
                throw DownloadError("FragmentFD: invalid AES key size");
            key.assign(s.begin(), s.end());
        } else {
            std::string uri;
            const Value* hls_aes = info_dict.find("hls_aes");
            if (hls_aes) {
                if (const Value* u = hls_aes->find("uri")) {
                    if (u->is_string()) uri = u->as_string();
                }
            }
            if (uri.empty()) uri = di.get_string("URI");
            if (uri.empty()) throw DownloadError("FragmentFD: AES-128 fragment without key URI");
            if (uri.size() > kMaxKeyUriSize)
                throw DownloadError("FragmentFD: AES key URI too long");
            auto it = key_cache->find(uri);
            if (it == key_cache->end()) {
                auto resp = urlopen_request(prepare_url(info_dict, uri));
                // Bounded read: a key endpoint must not be able to
                // stream an unbounded body into memory.  One byte
                // past the cap distinguishes "exactly 32" from more.
                std::vector<uint8_t> bytes;
                while (bytes.size() <= kMaxKeySize) {
                    std::vector<uint8_t> chunk = resp->read(kMaxKeySize + 1 - bytes.size());
                    if (chunk.empty()) break;
                    bytes.insert(bytes.end(), chunk.begin(), chunk.end());
                }
                if (bytes.size() != 16 && bytes.size() != 24 && bytes.size() != 32)
                    throw DownloadError("FragmentFD: invalid AES key size from key URI");
                (*key_cache)[uri] = bytes;
                key = bytes;
            } else {
                key = it->second;
            }
            fragment.decrypt_info.set("KEY", Value(std::string(key.begin(), key.end())));
        }
        lock.unlock();
        if (is_test) return frag_content;
        return unpad_pkcs7(aes_cbc_decrypt_bytes(*frag_content, key, iv));
    };
}

void FragmentFD::download_single_fragment(FragCtx& ctx, const Fragment& fragment,
                                          const Value& info_dict,
                                          const std::function<bool(long long)>& is_fatal_fn) {
    long long frag_index = ctx.fragment_index = fragment.frag_index;
    ctx.last_error = std::nullopt;
    // Never let read_fragment pick up a previous fragment's file
    // when this download fails.
    ctx.fragment_filename_sanitized.clear();
    HTTPHeaderDict headers = [&] {
        HTTPHeaderDict h;
        if (const Value* hh = info_dict.find("http_headers")) {
            if (hh->is_object()) {
                for (const auto& kv : hh->as_object()) {
                    if (kv.second.is_string()) h.set(kv.first, kv.second.as_string());
                }
            }
        }
        return h;
    }();
    if (fragment.byte_range) {
        long long start = fragment.byte_range->first;
        long long end = fragment.byte_range->second;  // exclusive
        if (start < 0 || (end >= 0 && end <= start)) {
            // Invalid/empty range: the old code emitted e.g.
            // "bytes=4--1" (end==0) or "bytes=-1-...".  Treat the
            // fragment as unavailable so skip/fatal policy applies
            // instead of appending wrong bytes.
            ctx.fragment_filename_sanitized.clear();
            ctx.last_error = "invalid byte_range";
            return;
        }
        if (end < 0) {
            // Negative end is the open-ended sentinel: bytes=start-
            headers.set("Range", "bytes=" + std::to_string(start) + "-");
        } else {
            headers.set("Range", "bytes=" + std::to_string(start) + "-" +
                                     std::to_string(end - 1));
        }
    }
    long long idx = (fragment.index && *fragment.index != 0) ? *fragment.index
                                                             : (frag_index - 1);
    bool fatal = is_fatal_fn(idx);

    std::optional<std::string> request_data;
    if (const Value* rd = info_dict.find("request_data")) {
        if (rd->is_string()) request_data = rd->as_string();
    }
    // Same 10000 cap as before; +inf now reaches the cap instead
    // of collapsing to 0, nan/-inf/negative stay 0.
    int frag_retries =
        sanitize_retry_count(param_number("fragment_retries", 0), 10000);
    RetryManager rm(frag_retries, [&](const std::string& err, int count, int retries) {
        if (fatal && count > retries) {
            auto lock = lock_ctx_io(ctx);
            if (ctx.dest_stream) ctx.dest_stream->close();
        }
        report_retry(err, count, retries, frag_index, fatal);
        ctx.last_error = err;
    });
    while (rm.next()) {
        try {
            ctx.fragment_count = fragment.fragment_count;
            std::optional<std::pair<long long, std::optional<long long>>>
                range_arg;
            if (fragment.byte_range) {
                range_arg = std::make_pair(
                    fragment.byte_range->first,
                    fragment.byte_range->second < 0
                        ? std::nullopt
                        : std::optional<long long>(
                              fragment.byte_range->second));
            }
            if (!download_fragment(ctx, fragment.url, info_dict, headers,
                                   request_data, range_arg)) {
                return;
            }
            break;
        } catch (const HTTPError& err) {
            rm.set_error(err.what());
            continue;
        } catch (const IncompleteRead& err) {
            rm.set_error(err.what());
            continue;
        } catch (const DownloadError&) {
            if (fatal) throw;
            break;  // swallowed, like Python's bare except
        }
    }
}

// append_fragment closure: true to continue, false to stop.
bool FragmentFD::append_one_fragment(FragCtx& ctx,
                                     const std::optional<std::vector<uint8_t>>& frag_content,
                                     long long frag_index,
                                     const std::function<bool(long long)>& is_fatal_fn,
                                     const FragDownloadOptions& opts) {
    if (frag_content && !frag_content->empty()) {
        if (opts.pack_func) {
            std::vector<uint8_t> packed = opts.pack_func(*frag_content, frag_index);
            append_fragment(ctx, packed);
        } else {
            // No transform: append in place instead of copying
            // the whole fragment just to hand it to a const&.
            append_fragment(ctx, *frag_content);
        }
    } else if (!is_fatal_fn(frag_index - 1)) {
        // Skipped after download (empty/decrypted-to-nothing):
        // its budget charge stays -- the bytes were
        // transferred, and refunding every skipped fragment
        // would let a stream of them transfer without bound.
        // The temp file itself is removed by the caller's
        // guard.  The concurrent-path marker (inflight < 0)
        // is left alone.
        if (ctx.budget_inflight_bytes > 0)
            ctx.budget_inflight_bytes = 0;
        if (ctx.download_budget)
            ctx.download_budget->clear_charged_resume(
                ctx.fragment_filename_sanitized);
        report_skip_fragment(frag_index, "fragment not found");
    } else {
        auto lock = lock_ctx_io(ctx);
        if (ctx.dest_stream) ctx.dest_stream->close();
        report_error("fragment " + std::to_string(frag_index) + " not found, unable to continue");
        return false;
    }
    return true;
}

bool FragmentFD::download_and_append_fragments(FragCtx& ctx, std::vector<Fragment> fragments,
                                               const Value& info_dict,
                                               const FragDownloadOptions& opts) {
    std::function<bool(long long)> is_fatal_fn = opts.is_fatal;
    if (!param_bool("skip_unavailable_fragments", true)) {
        is_fatal_fn = [](long long) { return true; };
    }
    auto interrupt_trigger = opts.interrupt_trigger;
    if (!interrupt_trigger) {
        interrupt_trigger = std::make_shared<std::atomic<bool>>(true);
    }
    Decrypter decrypt_fragment = decrypter(info_dict);

    // Unappended temp fragments are deleted on every exit path
    // (failure return, exception, interrupt) unless keep_fragments.
    TempFragmentGuard guard;
    guard.keep = param_bool("keep_fragments", false);
    auto guard_budget = ctx.download_budget;
    guard.remove_fn = [this, guard_budget](const std::string& p) {
        try_remove(p);
        if (guard_budget) guard_budget->clear_charged_resume(p);
    };

    // max_progress<=0 was a division by zero; NaN/inf/huge
    // concurrent_fragment_downloads was UB in the cast and could
    // spawn unbounded threads.  Clamp both, cap workers, and never
    // spawn more workers than fragments.
    long long max_progress = ctx.max_progress.value_or(1);
    if (max_progress < 1) max_progress = 1;
    double concurrent = param_number("concurrent_fragment_downloads", 1);
    long long max_workers = 1;
    if (std::isfinite(concurrent) && concurrent > 1) {
        double want = std::ceil(concurrent / (double)max_progress);
        max_workers = clamp_param_ll(want, 1, kMaxWorkers, 1);
    }
    if (max_workers > (long long)fragments.size())
        max_workers = (long long)fragments.size();
    // Duplicate frag_index => duplicate temp filename: concurrent
    // workers would overwrite/delete each other's fragment file.
    // Fall back to sequential for that (degenerate) input.
    if (max_workers > 1) {
        std::vector<long long> indices;
        indices.reserve(fragments.size());
        for (const auto& f : fragments) indices.push_back(f.frag_index);
        std::sort(indices.begin(), indices.end());
        if (std::adjacent_find(indices.begin(), indices.end()) != indices.end())
            max_workers = 1;
    }
    bool interrupted = false;
    if (max_workers > 1) {
        std::atomic<size_t> next_idx{0};
        std::atomic<size_t> started{0};
        std::vector<std::optional<std::string>> filenames(fragments.size());
        std::vector<std::exception_ptr> errors(fragments.size());
        std::vector<std::thread> pool;
        // Workers copy from a snapshot taken before the pool starts,
        // not from ctx itself: the progress hook (re-registered on
        // each per-fragment HttpFD, capturing ctx by reference) writes
        // ctx.fragment_index / complete_frags_downloaded_bytes /
        // speed from whichever worker is downloading, so copying ctx
        // in another worker raced with those writes (TSan). The
        // snapshot is read-only for the pool's lifetime; per-fragment
        // state lives in each worker's own copy.
        const FragCtx snapshot = ctx;
        for (long long w = 0; w < max_workers; ++w) {
            pool.emplace_back([&, this] {
                // One FragCtx copy per worker, reused for every
                // fragment it takes: copying per fragment paid
                // string allocations plus atomic refcount traffic
                // on the five shared_ptrs every copy shares with
                // the snapshot (dl/dest_stream/io_mutex/budget/
                // progress hook) -- contended cache lines at
                // exactly the scheduling point.  Per-fragment
                // fields are reset to the snapshot values below,
                // which is what a fresh copy would have seen;
                // download_single_fragment itself resets
                // fragment_index/last_error/sanitized name.
                FragCtx copy = snapshot;
                while (true) {
                    if (!interrupt_trigger->load()) return;
                    size_t i = next_idx.fetch_add(1);
                    if (i >= fragments.size()) return;
                    started.fetch_add(1);
                    try {
                        copy.fragment_count = snapshot.fragment_count;
                        copy.fragment_filetime = snapshot.fragment_filetime;
                        copy.frag_resume_len = snapshot.frag_resume_len;
                        copy.budget_inflight_bytes =
                            snapshot.budget_inflight_bytes;
                        copy.budget_stripped_credit =
                            snapshot.budget_stripped_credit;
                        copy.appended_bytes = snapshot.appended_bytes;
                        copy.complete_frags_downloaded_bytes =
                            snapshot.complete_frags_downloaded_bytes;
                        if (copy.download_budget != snapshot.download_budget)
                            copy.download_budget = snapshot.download_budget;
                        download_single_fragment(copy, fragments[i], info_dict, is_fatal_fn);
                        filenames[i] = copy.fragment_filename_sanitized;
                    } catch (...) {
                        errors[i] = std::current_exception();
                    }
                }
            });
        }
        for (auto& t : pool) t.join();
        guard.reserve(filenames.size());
        for (const auto& fn : filenames) {
            if (fn) guard.add(*fn);
        }
        // Fail closed on interrupt: fragments that never started
        // must not be appended as "skipped" and finished as a
        // successful (truncated) file.  Live downloads mirror
        // download_and_append_fragments_multiple's exemption.
        interrupted = started.load() < fragments.size() &&
                      !interrupt_trigger->load();
        if (interrupted && !ctx.is_live())
            throw DownloadCancelled("Interrupted by user");
        ctx.budget_inflight_bytes = -1;  // downloads pre-charged
        for (size_t i = 0; i < fragments.size(); ++i) {
            if (errors[i]) std::rethrow_exception(errors[i]);  // guard cleans up
            ctx.fragment_filename_sanitized = filenames[i].value_or("");
            ctx.fragment_index = fragments[i].frag_index;
            auto content = read_fragment(ctx);
            auto decrypted = decrypt_fragment(fragments[i], std::move(content));
            bool had_content = decrypted && !decrypted->empty();
            if (!append_one_fragment(ctx, decrypted, fragments[i].frag_index,
                                     is_fatal_fn, opts)) {
                return false;  // guard cleans up the rest
            }
            if (had_content) guard.dismiss(filenames[i].value_or(""));
        }
    } else {
        for (auto& fragment : fragments) {
            if (!interrupt_trigger->load()) {
                interrupted = true;
                break;
            }
            download_single_fragment(ctx, fragment, info_dict, is_fatal_fn);
            guard.add(ctx.fragment_filename_sanitized);
            auto content = read_fragment(ctx);
            auto decrypted = decrypt_fragment(fragment, std::move(content));
            bool had_content = decrypted && !decrypted->empty();
            std::string frag_file = ctx.fragment_filename_sanitized;
            if (!append_one_fragment(ctx, decrypted, fragment.frag_index,
                                     is_fatal_fn, opts)) {
                return false;  // guard cleans up
            }
            if (had_content) guard.dismiss(frag_file);
        }
    }

    if (interrupted && !ctx.is_live())
        throw DownloadCancelled("Interrupted by user");
    if (opts.finish_func) {
        std::vector<uint8_t> tail = opts.finish_func();
        if (!tail.empty()) append_direct(ctx, tail);
    }
    return finish_frag_download(ctx, info_dict);
}

bool FragmentFD::download_and_append_fragments_multiple(
    std::vector<std::tuple<FragCtx*, std::vector<Fragment>, Value>> args,
    const FragDownloadOptions& opts) {
    auto interrupt_trigger = std::make_shared<std::atomic<bool>>(true);
    size_t max_progress = args.size();
    if (max_progress == 0) return false;
    {
        // The same FragCtx in two threads races on every field, not
        // just dl/dest_stream; a null ctx is a caller bug.  Fail
        // before spawning anything.
        std::vector<FragCtx*> seen;
        for (const auto& [ctx, fragments, info_dict] : args) {
            (void)fragments;
            (void)info_dict;
            if (!ctx) throw DownloadError("FragmentFD: null FragCtx in multiple download");
            if (std::find(seen.begin(), seen.end(), ctx) != seen.end())
                throw DownloadError("FragmentFD: same FragCtx twice in multiple download");
            seen.push_back(ctx);
        }
    }
    {
        // One budget for every ctx in the batch: ctxs prepared
        // separately each carry their own counter (resume bytes
        // already charged), and running them in parallel with
        // separate counters lets each spend the full limit.
        // Merge distinct counters into one shared budget.
        std::vector<SharedDownloadBudgetPtr> distinct;
        for (const auto& [ctx, fragments, info_dict] : args) {
            (void)fragments;
            (void)info_dict;
            if (ctx->download_budget &&
                std::find(distinct.begin(), distinct.end(),
                          ctx->download_budget) == distinct.end())
                distinct.push_back(ctx->download_budget);
        }
        SharedDownloadBudgetPtr unified = download_budget_;
        if (!unified && distinct.size() == 1) unified = distinct[0];
        if (!unified)
            unified = std::make_shared<SharedDownloadBudget>();
        for (const auto& b : distinct) {
            if (b != unified) unified->absorb(*b);
        }
        for (auto& [ctx, fragments, info_dict] : args) {
            (void)fragments;
            (void)info_dict;
            ctx->download_budget = unified;
        }
        if (!download_budget_) download_budget_ = unified;
    }
    if (max_progress == 1) {
        auto& [ctx, fragments, info_dict] = args[0];
        FragDownloadOptions o = opts;
        o.interrupt_trigger = interrupt_trigger;
        return download_and_append_fragments(*ctx, fragments, info_dict, o);
    }
    bool is_live = false;
    for (const auto& [ctx, fragments, info_dict] : args) {
        (void)ctx;
        (void)fragments;
        if (info_dict.get_bool("is_live", false)) is_live = true;
    }
    // vector<char>, not vector<bool>: bit-packed writes from
    // worker threads race on the shared word (TSan).
    std::vector<char> results(max_progress, 0);
    std::vector<std::exception_ptr> errors(max_progress);
    // Bounded thread count: run ctxs in batches of kMaxWorkers
    // instead of one thread per arg, however many args there are.
    for (size_t base = 0; base < args.size(); base += (size_t)kMaxWorkers) {
        std::vector<std::thread> threads;
        size_t batch_end = std::min(args.size(), base + (size_t)kMaxWorkers);
        for (size_t idx = base; idx < batch_end; ++idx) {
            threads.emplace_back([&, idx] {
                try {
                    auto& [ctx, fragments, info_dict] = args[idx];
                    ctx->max_progress = (long long)max_progress;
                    ctx->progress_idx = (long long)idx;
                    FragDownloadOptions o = opts;
                    o.interrupt_trigger = interrupt_trigger;
                    results[idx] =
                        download_and_append_fragments(*ctx, fragments, info_dict, o);
                } catch (...) {
                    errors[idx] = std::current_exception();
                }
            });
        }
        for (auto& t : threads) t.join();
    }
    for (auto& e : errors) {
        if (e) std::rethrow_exception(e);
    }
    bool result = true;
    for (char r : results) result = result && r;
    if (!interrupt_trigger->load() && !is_live) {
        throw DownloadCancelled("Interrupted by user");
    }
    return result;
}

}  // namespace ytdlp
