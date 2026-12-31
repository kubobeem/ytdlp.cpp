// Port of yt_dlp/downloader/http.py (376 lines).
#include "downloader_http.hpp"

#include <algorithm>
#include <chrono>
#include <climits>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <random>
#include <stdexcept>
#include <sys/stat.h>
#include <system_error>
#include <unistd.h>

#include "utils_errors.hpp"
#include "utils_misc.hpp"
#include "utils_parse.hpp"

namespace ytdlp {
namespace {

struct RetryDownload {
    std::string source_error;
};
struct NextFragment {};
struct SucceedDownload {};
// Abort with a screen message and a false return (the
// max-filesize shape download_inner uses), from inside
// establish_connection where no bool can be returned.
struct FailDownload {
    std::string message;
};

// min/max_filesize params, number or "50M" string: a string
// limit must not be silently ignored (that made the cap a
// no-op for CLI-style params).  Negative/NaN/inf = no limit.
std::optional<long long> filesize_limit_param(const Value& params,
                                              const char* key) {
    const Value* v = params.find(key);
    if (!v || v->is_null()) return std::nullopt;
    if (v->is_number()) {
        double d = v->as_number();
        if (!std::isfinite(d) || d < 0) return std::nullopt;
        if (d > 9.0e18) d = 9.0e18;
        return (long long)d;
    }
    if (v->is_string()) {
        auto parsed = FileDownloader::parse_bytes(v->as_string());
        if (parsed && *parsed >= 0) return parsed;
    }
    return std::nullopt;
}

// int_or_none on a header string (Python: int_or_none(str)).
std::optional<long long> parse_ll_opt(const std::string& s) {
    // Strict unsigned decimal (surrounding OWS tolerated): a negative,
    // signed, junk-suffixed or overflowing Content-Length is invalid,
    // not a stoll exception / negative size downstream.
    size_t a = s.find_first_not_of(" \t");
    if (a == std::string::npos) return std::nullopt;
    size_t b = s.find_last_not_of(" \t");
    long long v = 0;
    for (size_t i = a; i <= b; ++i) {
        if (s[i] < '0' || s[i] > '9') return std::nullopt;
        int digit = s[i] - '0';
        if (v > (LLONG_MAX - digit) / 10) return std::nullopt;
        v = v * 10 + digit;
    }
    return v;
}
std::optional<long long> parse_ll_opt(const std::optional<std::string>& s) {
    if (!s) return std::nullopt;
    return parse_ll_opt(*s);
}

double now_seconds() {
    return (double)std::time(nullptr);
}

}  // namespace

void OutputSink::write(const std::vector<uint8_t>& data) {
    if (data.empty()) return;
    if (is_stdout) {
        size_t off = 0;
        while (off < data.size()) {
            ssize_t n = ::write(STDOUT_FILENO, data.data() + off, data.size() - off);
            if (n < 0) {
                if (errno == EINTR) continue;
                throw std::system_error(errno, std::generic_category(), "write to stdout");
            }
            off += (size_t)n;
        }
        return;
    }
    if (file) file->write(data);
}

void OutputSink::write(const std::string& s) {
    write(std::vector<uint8_t>(s.begin(), s.end()));
}

void OutputSink::close() {
    if (file) file->close();
    file.reset();
    is_stdout = false;
}

HttpFD::HttpFD(YdlHooks hooks, Value params, UrlOpener urlopen)
    : FileDownloader(std::move(hooks), std::move(params)), urlopen_(std::move(urlopen)) {}

std::shared_ptr<Response> HttpFD::urlopen_request(const Request& req) const {
    if (!urlopen_) throw DownloadError("HttpFD: no UrlOpener injected (ydl.urlopen)");
    return urlopen_(req);
}

void HttpFD::close_stream(Ctx& ctx) {
    if (ctx.stream.open()) {
        if (ctx.tmpfilename != "-") ctx.stream.close();
        else ctx.stream = OutputSink{};
    }
}

void HttpFD::note_unread_body(const std::shared_ptr<Response>& resp) {
    if (!resp) return;
    // The buffered body is what actually arrived.  A larger
    // declared Content-Length counts too, but only up to
    // spending the allowance: a header alone must not be
    // able to charge an arbitrary amount for bytes that
    // never arrived, while a body that was sent in full is
    // charged in full however far past the limit it went.
    long long unread = (long long)resp->body().size();
    if (auto declared =
            parse_ll_opt(resp->get_header("Content-length"));
        declared && *declared > unread && budget_allowance_ &&
        *budget_allowance_ < LLONG_MAX / 2) {
        long long cap = *budget_allowance_ >= LLONG_MAX
                            ? LLONG_MAX
                            : *budget_allowance_ + 1;
        unread = std::min(*declared, std::max(unread, cap));
    }
    received_bytes_ =
        received_bytes_ > LLONG_MAX - unread
            ? LLONG_MAX
            : received_bytes_ + unread;
}

void HttpFD::establish_connection(Ctx& ctx, const std::string& url,
                                  const std::optional<std::vector<uint8_t>>& request_data,
                                  const HTTPHeaderDict& headers, RequestExtensions extensions,
                                  bool is_test, long long chunk_size_param,
                                  const Value& info_dict) {
    if (!is_test && chunk_size_param) {
        std::random_device rd;
        std::mt19937_64 gen(rd());
        std::uniform_int_distribution<long long> dist(
            (long long)(chunk_size_param * 0.95), chunk_size_param);
        ctx.chunk_size = dist(gen);
    } else {
        ctx.chunk_size = chunk_size_param;
    }

    auto req_range = parse_http_range(headers.get("Range").value_or(""));
    std::optional<long long> req_start = std::get<0>(req_range);
    std::optional<long long> req_end = std::get<1>(req_range);

    std::optional<long long> range_start;
    if (ctx.resume_len > 0) {
        long long add = req_start ? *req_start : 0;
        if (add < 0 || ctx.resume_len > LLONG_MAX - add) {
            ctx.resume_len = 0;
            ctx.open_mode = "wb";
            throw RetryDownload{"Conflicting range. (resume offset overflow)"};
        }
        range_start = ctx.resume_len + add;
        if (ctx.is_resume) report_resuming_byte(ctx.resume_len);
        ctx.open_mode = "ab";
    } else if (req_start) {
        range_start = req_start;
    } else if (ctx.chunk_size > 0) {
        range_start = 0;
    }
    ctx.is_resume = false;

    std::optional<long long> range_end;
    if (ctx.chunk_size) {
        // range_start is always set when chunk_size is set (see above).
        long long chunk_aware_end =
            *range_start > LLONG_MAX - (ctx.chunk_size - 1)
                ? LLONG_MAX
                : *range_start + ctx.chunk_size - 1;
        range_end = req_end ? std::min(chunk_aware_end, *req_end) : chunk_aware_end;
    } else if (req_end) {
        range_end = req_end;
    }

    // try_call(lambda: range_start > range_end): false when either is None.
    if (range_start && range_end && *range_start > *range_end) {
        ctx.resume_len = 0;
        ctx.open_mode = "wb";
        throw RetryDownload{"Conflicting range. (start=" + std::to_string(*range_start) +
                            " > end=" + std::to_string(*range_end) + ")"};
    }
    // try_call(lambda: range_end >= ctx.content_len): skipped on the
    // first call (content_len unknown), like Python's AttributeError.
    if (range_end && ctx.content_len && *ctx.content_len > 0 &&
        *range_end >= *ctx.content_len) {
        range_end = *ctx.content_len - 1;
    }

    Request request(url, request_data, headers, {}, {}, std::nullopt, extensions);
    bool has_range = range_start.has_value();
    if (has_range) {
        std::string end_str = (range_end && *range_end != 0) ? std::to_string(*range_end) : "";
        request.headers().set("Range", "bytes=" + std::to_string(*range_start) + "-" + end_str);
    }
    try {
        ctx.data = urlopen_request(request);
        if (has_range) {
            auto cr = parse_http_range(ctx.data->get_header("Content-Range").value_or(""));
            std::optional<long long> cr_start = std::get<0>(cr);
            std::optional<long long> cr_end = std::get<1>(cr);
            std::optional<long long> content_len = std::get<2>(cr);
            bool cr_sane = cr_start && cr_end && *cr_end >= *cr_start &&
                           (!content_len || *content_len > *cr_end);
            if (cr_sane && range_start == cr_start &&
                // Byte-range fragment: the slice must end
                // exactly where the (possibly chunked)
                // request ended; a shorter Content-Range is
                // a truncated fragment, not a complete one.
                (!expected_range_ || !range_end ||
                 cr_end == range_end) &&
                (!ctx.chunk_size || cr_end == range_end ||
                 // File ends inside the chunk: total == range_end is
                 // the boundary (cr_end == total-1 < range_end).
                 (content_len && range_end && *content_len <= *range_end))) {
                ctx.content_len = content_len;
                if ((content_len && *content_len != 0) || (req_end && *req_end != 0)) {
                    // Inclusive req_end: bytes are [req_start, end_excl).
                    long long end_excl;
                    if (content_len && req_end)
                        end_excl = std::min(*content_len, *req_end == LLONG_MAX
                                                               ? LLONG_MAX
                                                               : *req_end + 1);
                    else
                        end_excl = content_len
                                       ? *content_len
                                       : (*req_end == LLONG_MAX
                                              ? LLONG_MAX
                                              : *req_end + 1);
                    ctx.data_len = end_excl - (req_start ? *req_start : 0);
                    if (ctx.data_len && *ctx.data_len < 0) ctx.data_len = std::nullopt;
                }
                return;
            }
            if (expected_range_) {
                // No proof this body is the requested slice.
                // The one safe Range-ignored shape is a
                // from-zero request whose whole body is
                // exactly the fragment (or open-ended from
                // zero): that body is the slice.  Anything
                // else is discarded unread-but-charged and
                // retried with the .part resume state kept,
                // so retry exhaustion fails the fragment
                // instead of appending wrong bytes.
                auto cl = parse_ll_opt(
                    ctx.data->get_header("Content-length"));
                if (*range_start == 0 &&
                    (!expected_range_->second ||
                     (cl && *cl == *expected_range_->second -
                                        expected_range_->first))) {
                    ctx.content_len = cl;
                    ctx.data_len = cl;
                    return;
                }
                note_unread_body(ctx.data);
                throw RetryDownload{
                    "Content-Range mismatch for byte-range "
                    "fragment (requested bytes=" +
                    std::to_string(*range_start) + "-" +
                    (range_end ? std::to_string(*range_end)
                               : std::string()) +
                    ")"};
            }
            if (*range_start > 0) report_unable_to_resume();
            ctx.resume_len = 0;
            ctx.open_mode = "wb";
        }
        ctx.data_len = ctx.content_len =
            parse_ll_opt(ctx.data->get_header("Content-length"));
    } catch (const HTTPError& err) {
        // The error page was transferred even though nothing
        // reads it: a 500 with a 9999-byte body used to be
        // retried against a 1000-byte limit with committed
        // still 0.
        note_unread_body(err.response);
        if (err.status == 416) {
            if (expected_range_) {
                // The no-Range fallback body is the whole
                // resource, never this fragment's slice,
                // and the already-downloaded rename would
                // promote a short .part: neither may stand
                // in for the fragment.  Retry, then fail.
                throw RetryDownload{
                    "416 for byte-range fragment (requested "
                    "bytes=" +
                    std::to_string(range_start.value_or(0)) +
                    "-)"};
            }
            try {
                // Preserve proxies/extensions on the retry (only the
                // Range header is dropped, via the original headers).
                ctx.data = urlopen_request(Request(url, request_data, headers,
                                                   request.proxies(), {}, std::nullopt,
                                                   extensions));
                auto cl_opt = parse_ll_opt(ctx.data->get_header("Content-Length"));
                if (cl_opt && ctx.resume_len - 100 < *cl_opt &&
                    *cl_opt < ctx.resume_len + 100) {
                    // This response's body is never read (the
                    // file is already complete, or over the
                    // limit and refused below).
                    note_unread_body(ctx.data);
                    // Already-downloaded is still bounded by
                    // max_filesize: an over-limit .part must not
                    // be renamed into place as the final file.
                    if (auto limit = filesize_limit_param(
                            params_, "max_filesize");
                        limit && ctx.resume_len > *limit) {
                        throw FailDownload{
                            "\r[download] File is larger than "
                            "max-filesize (" +
                            std::to_string(ctx.resume_len) +
                            " bytes > " + std::to_string(*limit) +
                            " bytes). Aborting."};
                    }
                    hooks_.report_file_already_downloaded(ctx.filename);
                    try_rename(ctx.tmpfilename, ctx.filename);
                    // try_rename swallows failures (report only), so
                    // verify the postcondition before claiming success.
                    {
                        std::error_code ec;
                        if (ctx.tmpfilename != ctx.filename &&
                            std::filesystem::exists(ctx.tmpfilename, ec)) {
                            report_error("unable to rename downloaded file");
                            throw DownloadError("unable to rename downloaded file");
                        }
                    }
                    Value status = Value::object({
                        {"filename", Value(ctx.filename)},
                        {"status", Value("finished")},
                        {"downloaded_bytes", Value((double)ctx.resume_len)},
                        {"total_bytes", Value((double)ctx.resume_len)},
                    });
                    hook_progress(status, info_dict);
                    throw SucceedDownload{};
                }
                report_unable_to_resume();
                ctx.resume_len = 0;
                ctx.open_mode = "wb";
                return;
            } catch (const HTTPError& err2) {
                note_unread_body(err2.response);
                if (err2.status < 500 || err2.status >= 600) throw;
                // 5xx on the retry: fall through; download() will fail
                // on the stale/empty response, like Python.
                return;
            }
        } else if (err.status < 500 || err.status >= 600) {
            throw;
        }
        throw RetryDownload{err.what()};
    } catch (const CertificateVerifyError&) {
        throw;
    } catch (const TransportError& err) {
        throw RetryDownload{err.what()};
    }
}

bool HttpFD::download_inner(Ctx& ctx, const Value& info_dict, bool is_test) {
    if (!ctx.data) throw std::runtime_error("HttpFD: no response (connection failed)");
    std::optional<long long> data_len =
        parse_ll_opt(ctx.data->get_header("Content-length"));
    if (ctx.data->get_header("Content-encoding")) data_len = std::nullopt;

    if (is_test && (!data_len || *data_len > kTestFileSize)) data_len = kTestFileSize;

    if (data_len) {
        // Content-Length can be LLONG_MAX; adding the resume
        // length overflowed (UB) and wrapped negative, which
        // also defeated the max_filesize pre-check below.
        *data_len = *data_len > LLONG_MAX - ctx.resume_len
                        ? LLONG_MAX
                        : *data_len + ctx.resume_len;
    }

    auto max_filesize = filesize_limit_param(params_, "max_filesize");
    // Resuming an already over-limit .part can only produce an
    // over-limit final file (the 416 already-downloaded path
    // checks the same bound before renaming).
    if (max_filesize && ctx.open_mode == "ab" &&
        ctx.resume_len > *max_filesize) {
        note_unread_body(ctx.data);
        to_screen("\r[download] File is larger than max-filesize (" +
                  std::to_string(ctx.resume_len) + " bytes > " +
                  std::to_string(*max_filesize) + " bytes). Aborting.");
        return false;
    }
    if (data_len) {
        // data_len already includes resume_len (added above).
        long long total = *data_len;
        auto min_filesize = filesize_limit_param(params_, "min_filesize");
        if (min_filesize && total < *min_filesize) {
            note_unread_body(ctx.data);
            to_screen("\r[download] File is smaller than min-filesize (" +
                      std::to_string(total) + " bytes < " +
                      std::to_string(*min_filesize) + " bytes). Aborting.");
            return false;
        }
        if (max_filesize && total > *max_filesize) {
            note_unread_body(ctx.data);
            to_screen("\r[download] File is larger than max-filesize (" +
                      std::to_string(total) + " bytes > " +
                      std::to_string(*max_filesize) + " bytes). Aborting.");
            return false;
        }
    }

    long long byte_counter = ctx.resume_len;
    long long block_size = ctx.block_size;
    double start = now_seconds();
    std::optional<double> now;
    double before = start;

    auto retry = [&](const std::string& err) -> void {
        close_stream(ctx);
        if (ctx.tmpfilename == "-") {
            ctx.resume_len = byte_counter;
        } else {
            try {
                ctx.resume_len = filesize_or_none(ctx.tmpfilename);
            } catch (...) {
                ctx.resume_len = 0;
            }
        }
        throw RetryDownload{err};
    };

    while (true) {
        std::vector<uint8_t> data_block;
        try {
            long long amt = block_size;
            if (is_test && data_len) amt = std::min(block_size, *data_len - byte_counter);
            if (amt < 0) amt = 0;
            data_block = ctx.data->read((size_t)amt);
        } catch (const TransportError& err) {
            retry(err.what());
        }
        byte_counter += (long long)data_block.size();
        budget_peak_bytes_ = std::max(budget_peak_bytes_, byte_counter);
        // Cumulative across internal retries, restarts
        // included: judging each attempt by its peak file
        // size alone let a Range-ignoring server re-transfer
        // just under the limit on every retry (retries=inf
        // never settled at all).  The allowance is what this
        // attempt may newly receive; resume bytes already
        // charged by an earlier attempt are not received
        // again and do not consume it.
        received_bytes_ =
            received_bytes_ >
                    LLONG_MAX - (long long)data_block.size()
                ? LLONG_MAX
                : received_bytes_ + (long long)data_block.size();
        if (data_block.empty()) break;
        if (budget_allowance_ &&
            received_bytes_ > *budget_allowance_) {
            to_screen("\r[download] File is larger than max-filesize (" +
                      std::to_string(received_bytes_) +
                      " bytes received > " +
                      std::to_string(*budget_allowance_) +
                      " bytes). Aborting.");
            close_stream(ctx);
            return false;
        }
        // max_filesize is enforced on the bytes actually received,
        // not only on a Content-Length header: chunked responses
        // have none, and a Content-Encoding body expands past its
        // declared length. The excess block is not written.
        if (max_filesize && byte_counter > *max_filesize) {
            to_screen("\r[download] File is larger than max-filesize (" +
                      std::to_string(byte_counter) + " bytes > " +
                      std::to_string(*max_filesize) +
                      " bytes). Aborting.");
            close_stream(ctx);
            return false;
        }

        if (!ctx.stream.open()) {
            try {
                OpenedFile opened = sanitize_open(ctx.tmpfilename, ctx.open_mode);
                ctx.stream.file = std::move(opened.file);
                ctx.stream.is_stdout = opened.is_stdout;
                ctx.tmpfilename = opened.filename;
                ctx.filename = undo_temp_name(ctx.tmpfilename);
                report_destination(ctx.filename);
            } catch (const std::exception& err) {
                report_error(std::string("unable to open for writing: ") + err.what());
                return false;
            }
        }

        try {
            ctx.stream.write(data_block);
        } catch (const std::exception& err) {
            hooks_.to_stderr("\n");
            report_error(std::string("unable to write data: ") + err.what());
            return false;
        }

        slow_down(start, now, (double)(byte_counter - ctx.resume_len));

        now = now_seconds();
        double after = *now;
        if (!param_bool("noresizebuffer", false)) {
            block_size = best_block_size(after - before, (double)data_block.size());
        }
        before = after;

        std::optional<double> speed = calc_speed(start, *now, (double)(byte_counter - ctx.resume_len));
        std::optional<long long> eta;
        if (ctx.data_len) {
            std::optional<double> total = (double)(*ctx.data_len - ctx.resume_len);
            eta = calc_eta(start, now_seconds(), total,
                           (double)(byte_counter - ctx.resume_len));
        }
        Value status = Value::object({
            {"status", Value("downloading")},
            {"downloaded_bytes", Value((double)byte_counter)},
            {"total_bytes", ctx.data_len ? Value((double)*ctx.data_len) : Value()},
            {"tmpfilename", Value(ctx.tmpfilename)},
            {"filename", Value(ctx.filename)},
            {"eta", eta ? Value((double)*eta) : Value()},
            {"speed", speed ? Value(*speed) : Value()},
            {"elapsed", Value(*now - ctx.start_time)},
        });
        if (const Value* cid = info_dict.find("ctx_id")) status.set("ctx_id", *cid);
        hook_progress(status, info_dict);

        if (data_len && byte_counter == *data_len) break;

        double throttled = param_number("throttledratelimit", 0);
        if (speed && *speed < throttled) {
            if (!ctx.throttle_start) {
                ctx.throttle_start = *now;
            } else if (*now - *ctx.throttle_start > 3) {
                if (ctx.stream.open() && ctx.tmpfilename != "-") ctx.stream.close();
                throw ThrottledDownload{};
            }
        } else if (speed) {
            ctx.throttle_start = std::nullopt;
        }
    }

    if (!ctx.stream.open()) {
        hooks_.to_stderr("\n");
        report_error("Did not get any data blocks");
        return false;
    }

    if (!is_test && ctx.chunk_size && ctx.content_len && byte_counter < *ctx.content_len) {
        ctx.resume_len = byte_counter;
        throw NextFragment{};
    }

    if (ctx.tmpfilename != "-") ctx.stream.close();

    if (data_len && byte_counter != *data_len) {
        retry(ContentTooShortError(byte_counter, *data_len).what());
    }

    // Final bound check before the rename, same as the 416
    // path: never create an over-limit final file.
    if (max_filesize && byte_counter > *max_filesize) {
        to_screen("\r[download] File is larger than max-filesize (" +
                  std::to_string(byte_counter) + " bytes > " +
                  std::to_string(*max_filesize) + " bytes). Aborting.");
        return false;
    }
    try_rename(ctx.tmpfilename, ctx.filename);
    if (ctx.tmpfilename != "-" && ctx.tmpfilename != ctx.filename) {
        // try_rename swallows failures (report only): a leftover
        // .part means the rename did not happen -- do not report
        // "finished" for a file that is not at its destination.
        std::error_code ec;
        if (std::filesystem::exists(ctx.tmpfilename, ec)) {
            hooks_.to_stderr("\n");
            report_error("unable to rename downloaded file");
            return false;
        }
    }

    if (param_bool("updatetime", false)) {
        // try_utime returns the filetime; Python stores it in info_dict
        // (mutated here via a copy is not possible, so just apply it).
        last_filetime_ = try_utime(ctx.filename, ctx.data->get_header("last-modified"));
    }

    Value status = Value::object({
        {"downloaded_bytes", Value((double)byte_counter)},
        {"total_bytes", Value((double)byte_counter)},
        {"filename", Value(ctx.filename)},
        {"status", Value("finished")},
        {"elapsed", Value(now_seconds() - ctx.start_time)},
    });
    if (const Value* cid = info_dict.find("ctx_id")) status.set("ctx_id", *cid);
    hook_progress(status, info_dict);
    return true;
}

bool HttpFD::real_download(const std::string& filename, const Value& info_dict) {
    // Shared max_filesize budget: reserve everything earlier
    // formats of the item left before transferring, so a
    // parallel format waits instead of also being handed the
    // full remaining limit.  Resume bytes an earlier attempt
    // already charged are taken back as credit: the inner
    // file-size cap is reservation + credit (the partial
    // file may be kept and completed), while the settle
    // charges only this attempt's new bytes -- cumulative
    // received across internal retries, or the growth of
    // the file past the credit, whichever is larger.  The
    // guard settles on failure and for stdout too, so a
    // discarded attempt cannot be retried against a refilled
    // budget, and notes the credit for whatever partial
    // file it leaves behind.
    std::string tmpfilename = temp_name(filename);
    // Credit is taken against the partial file actually on
    // disk, whether or not this attempt will resume it:
    // with continuedl off the resume length is 0, so an
    // early failure (404 before anything is truncated) used
    // to leave the credited 600-byte .part in place, charge
    // it a second time at settle, and spend the budget so
    // the resume that would have completed the file was
    // refused.
    long long disk_len = 0;
    if (tmpfilename != "-") {
        struct stat st {};
        if (::stat(tmpfilename.c_str(), &st) == 0 &&
            S_ISREG(st.st_mode))
            disk_len = (long long)st.st_size;
    }
    received_bytes_ = 0;
    budget_peak_bytes_ = 0;
    struct BudgetGuard {
        HttpFD* fd;
        std::string filename;
        std::string tmpfilename;
        Value saved = Value();
        bool restore_params = false;
        bool active = false;       // settle/charge on exit
        bool reservation = false;  // active holds a reservation
        bool ok = false;
        long long reserved = 0;
        long long credit = 0;
        ~BudgetGuard() {
            if (restore_params) fd->params_ = saved;
            fd->budget_allowance_.reset();
            fd->budget_resume_credit_ = 0;
            if (!active || !fd->download_budget_) return;
            long long disk = 0;
            if (filename != "-") {
                std::string path = ok ? filename : tmpfilename;
                struct stat st {};
                if (::stat(path.c_str(), &st) == 0 &&
                    S_ISREG(st.st_mode))
                    disk = (long long)st.st_size;
            }
            long long peak =
                std::max(fd->budget_peak_bytes_, disk);
            long long actual =
                std::max({fd->received_bytes_, peak - credit, 0LL});
            if (reservation)
                fd->download_budget_->settle_reservation(reserved,
                                                         actual);
            else
                fd->download_budget_->charge(actual);
            if (!ok && disk > 0 && filename != "-")
                fd->download_budget_->note_charged_resume(
                    tmpfilename,
                    std::min(disk, credit + actual));
            else
                fd->download_budget_->clear_charged_resume(
                    tmpfilename);
        }
    } budget_guard{this, filename, tmpfilename};
    if (download_budget_) {
        if (auto limit = filesize_limit_param(params_, "max_filesize")) {
            auto reserved =
                download_budget_->reserve_remaining(*limit);
            if (!reserved) {
                // Budget already spent: refuse before any
                // transfer, leaving the partial file and its
                // resume credit untouched.
                report_error("File is larger than max-filesize (" +
                             std::to_string(
                                 download_budget_->total_bytes()) +
                             " bytes >= " + std::to_string(*limit) +
                             " bytes). Aborting.");
                return false;
            }
            long long credit = std::min(
                download_budget_->take_charged_resume(tmpfilename,
                                                      disk_len),
                download_budget_->committed_bytes());
            budget_guard.saved = params_;
            budget_guard.restore_params = true;
            params_.set("max_filesize",
                        Value((double)(*reserved + credit)));
            budget_guard.reserved = *reserved;
            budget_guard.credit = credit;
            budget_guard.active = true;
            budget_guard.reservation = true;
            budget_allowance_ = *reserved;
            budget_resume_credit_ = credit;
        } else {
            // No limit to reserve against, but keep the shared
            // accounting (and resume credit) accurate for
            // formats that do carry one.
            long long credit = std::min(
                download_budget_->take_charged_resume(tmpfilename,
                                                      disk_len),
                download_budget_->committed_bytes());
            budget_guard.credit = credit;
            budget_guard.active = true;
            budget_resume_credit_ = credit;
        }
    } else if (!budget_allowance_) {
        // Plain max_filesize: cumulative received bytes are
        // capped at the limit itself, so internal retries
        // cannot re-transfer just under it without bound.
        budget_allowance_ =
            filesize_limit_param(params_, "max_filesize");
        budget_resume_credit_ = 0;
    }
    std::string url = info_dict.get_string("url");
    std::optional<std::vector<uint8_t>> request_data;
    if (const Value* rd = info_dict.find("request_data")) {
        if (rd->is_string()) {
            const std::string& s = rd->as_string();
            request_data = std::vector<uint8_t>(s.begin(), s.end());
        }
    }
    RequestExtensions extensions;
    if (auto tgt = get_impersonate_target(info_dict)) extensions.impersonate = tgt;

    Ctx ctx;
    ctx.filename = filename;
    ctx.tmpfilename = temp_name(filename);
    HTTPHeaderDict headers(std::vector<std::pair<std::string, std::string>>{{"Accept-Encoding", "identity"}});
    if (const Value* hh = info_dict.find("http_headers")) {
        if (hh->is_object()) {
            for (const auto& kv : hh->as_object()) {
                if (kv.second.is_string()) headers.set(kv.first, kv.second.as_string());
            }
        }
    }

    bool is_test = param_bool("test", false);
    long long chunk_size = 0;
    if (!is_test) {
        double cs = param_number("http_chunk_size", 0);
        if (cs == 0) {
            if (const Value* dopts = info_dict.find("downloader_options")) {
                cs = dopts->get_number("http_chunk_size", 0);
            }
        }
        // downloader_options is extractor-controlled: a huge,
        // negative or non-finite chunk size must not reach the
        // cast / uniform_int_distribution in establish_connection.
        chunk_size = (!std::isfinite(cs) || cs <= 0)
                         ? 0
                         : (long long)std::min(cs, 9.0e18);
    } else {
        chunk_size = kTestFileSize;
    }

    ctx.open_mode = "wb";
    ctx.resume_len = 0;
    {
        double bs = param_number("buffersize", 1024);
        ctx.block_size = (!std::isfinite(bs) || bs < 1)
                             ? 1024
                             : (long long)std::min(bs, 268435456.0);
    }
    ctx.start_time = now_seconds();

    if (param_bool("continuedl", true)) {
        struct stat st {};
        if (::stat(ctx.tmpfilename.c_str(), &st) == 0 && S_ISREG(st.st_mode)) {
            ctx.resume_len = (long long)st.st_size;
        }
    }
    ctx.is_resume = ctx.resume_len > 0;

    // +inf/huge = INT_MAX ("infinite", as before); nan/-inf/
    // negative = 0; fractional truncates.  No UB cast.
    int retries = sanitize_retry_count(param_number("retries", 0),
                                       INT32_MAX);

    RetryManager rm(retries, [&](const std::string& err, int count, int retries_) {
        report_retry(err, count, retries_);
    });
    while (rm.next()) {
        try {
            establish_connection(ctx, url, request_data, headers, extensions, is_test, chunk_size,
                               info_dict);
            bool result = download_inner(ctx, info_dict, is_test);
            budget_guard.ok = result;
            return result;
        } catch (const RetryDownload& err) {
            // Cumulative received bytes (unread error bodies
            // included) past the allowance: another attempt
            // would only transfer more against a spent
            // budget, however many retries remain.
            if (budget_allowance_ &&
                *budget_allowance_ < LLONG_MAX / 2 &&
                received_bytes_ > *budget_allowance_) {
                close_stream(ctx);
                to_screen("\r[download] File is larger than "
                          "max-filesize (" +
                          std::to_string(received_bytes_) +
                          " bytes received > " +
                          std::to_string(*budget_allowance_) +
                          " bytes). Aborting.");
                return false;
            }
            rm.set_error(err.source_error);
            continue;
        } catch (const NextFragment&) {
            rm.clear_error();
            rm.decrement_attempt();
            continue;
        } catch (const SucceedDownload&) {
            budget_guard.ok = true;
            return true;
        } catch (const FailDownload& err) {
            close_stream(ctx);
            to_screen(err.message);
            return false;
        } catch (...) {
            close_stream(ctx);
            throw;
        }
    }
    return false;
}

}  // namespace ytdlp
