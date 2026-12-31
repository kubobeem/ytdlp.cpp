// Port of yt_dlp/downloader/http.py (376 lines): HttpFD.
//
// The YoutubeDL object is NOT ported: ydl.urlopen is the injected
// UrlOpener (tests use a fake in-memory transport; no test touches a
// real network). Everything else (report_*, hooks, sanitize_open,
// RetryManager) comes from FileDownloader.
//
// Differences from Python (deliberate):
//  - The DownloadContext dict is a plain struct (HttpCtx).
//  - request_data is a string in the info dict (bytes in Python);
//    it is sent as the Request body.
//  - The outer retry loop uses the ported RetryManager plus
//    clear_error()/decrement_attempt() for NextFragment (Python:
//    retry.error = None; retry.attempt -= 1).
//  - Random chunk sizes use std::mt19937_64 (Python: random.randint).
//  - The 416 fallback re-opens without a Range header; a missing
//    Content-Length there raises std::runtime_error (Python: KeyError).
//  - Writing to stdout ('-') goes through OutputSink (::write on fd 1).
#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "downloader_common.hpp"
#include "networking.hpp"
#include "utils_misc.hpp"

namespace ytdlp {

// ydl.urlopen: injected transport. Throws HTTPError / TransportError
// like Python's urlopen.
using UrlOpener = std::function<std::shared_ptr<Response>(const Request&)>;

// Writable sink: a locked file, or stdout when the filename is '-'.
struct OutputSink {
    std::optional<LockedFile> file;
    bool is_stdout = false;
    bool open() const { return file.has_value() || is_stdout; }
    void write(const std::vector<uint8_t>& data);
    void write(const std::string& s);
    void close();
};

class HttpFD : public FileDownloader {
public:
    HttpFD(YdlHooks hooks = YdlHooks(), Value params = Value::object({}),
           UrlOpener urlopen = nullptr);
    std::string fd_name() const override { return "http"; }

    bool real_download(const std::string& filename, const Value& info_dict) override;

    const UrlOpener& urlopen() const { return urlopen_; }
    void set_urlopen(UrlOpener u) { urlopen_ = std::move(u); }
    // Filetime of the last finished download (updatetime path), for
    // FragmentFD::_download_fragment (Python mutates info_dict).
    std::optional<long long> last_filetime() const { return last_filetime_; }
    // Bytes received by the last real_download, cumulative
    // across its internal retries: a Range-ignoring server
    // that restarts the body on every retry transfers the
    // same bytes again each time, and every transfer counts
    // against the budget, not just the peak file size.
    long long received_bytes() const { return received_bytes_; }
    // Budget allowance for one download driven by a caller
    // that holds the reservation itself (FragmentFD): the
    // download may newly receive `allowance` bytes on top of
    // `resume_credit` partial-file bytes an earlier attempt
    // already charged to the shared budget, so its file-size
    // cap (params max_filesize) is allowance + resume_credit
    // while cumulative received bytes are capped at the
    // allowance alone.
    void set_budget_allowance(long long allowance,
                              long long resume_credit) {
        budget_allowance_ = allowance;
        budget_resume_credit_ = resume_credit;
        // A fresh attempt starts from zero even when the
        // already-downloaded path returns without entering
        // real_download (which is what normally resets
        // these): stale received bytes from the previous
        // fragment were settled a second time.
        received_bytes_ = 0;
        budget_peak_bytes_ = 0;
    }
    // Byte-range fragment expectation (start, end-exclusive;
    // nullopt end is open-ended), set by FragmentFD for one
    // download.  A response that does not prove it carries
    // exactly the requested slice (matching Content-Range)
    // is retried/discarded instead of being appended as if
    // it were the fragment: a Range-ignoring server used to
    // make every byte-range fragment append the whole
    // resource, and a wrong-offset Content-Range appended
    // the wrong slice at the right length.  Nullopt (plain
    // downloads, non-range fragments) keeps upstream
    // restart-from-scratch semantics.
    void set_expected_range(
        std::optional<std::pair<long long, std::optional<long long>>> range) {
        expected_range_ = std::move(range);
    }

protected:
    // Throws DownloadError when no opener is injected.
    std::shared_ptr<Response> urlopen_request(const Request& req) const;

    // Mutable download state (Python's DownloadContext dict).
    struct Ctx {
        std::string filename;
        std::string tmpfilename;
        std::shared_ptr<Response> data;
        OutputSink stream;
        std::string open_mode = "wb";
        long long resume_len = 0;
        bool is_resume = false;
        long long chunk_size = 0;
        long long block_size = 1024;
        double start_time = 0;
        std::optional<long long> content_len;
        std::optional<long long> data_len;
        std::optional<double> throttle_start;
    };
    void establish_connection(Ctx& ctx, const std::string& url,
                              const std::optional<std::vector<uint8_t>>& request_data,
                              const HTTPHeaderDict& headers, RequestExtensions extensions,
                              bool is_test, long long chunk_size_param,
                              const Value& info_dict);
    bool download_inner(Ctx& ctx, const Value& info_dict, bool is_test);
    void close_stream(Ctx& ctx);
    // Count a response body this download never read (an
    // over-limit Content-Length abort, an HTTP error page)
    // as received: the bytes were transferred whether or
    // not they were consumed, and leaving them uncharged
    // let a 9999-byte body be re-sent against a 1000-byte
    // limit on every retry with committed still 0.
    void note_unread_body(const std::shared_ptr<Response>& resp);

    UrlOpener urlopen_;
    std::optional<long long> last_filetime_;
    // Peak byte_counter of the current download (resume bytes
    // plus everything received, including the block that
    // crossed max_filesize and was not written), and the
    // cumulative bytes received across every internal retry.
    // The budget settle charges the larger of cumulative
    // received and peak minus resume credit: new transfers
    // count in full however often they repeat, while resume
    // bytes already charged by an earlier attempt are not
    // charged again for being kept.
    long long budget_peak_bytes_ = 0;
    long long received_bytes_ = 0;
    std::optional<long long> budget_allowance_;
    long long budget_resume_credit_ = 0;
    std::optional<std::pair<long long, std::optional<long long>>>
        expected_range_;
};

}  // namespace ytdlp
