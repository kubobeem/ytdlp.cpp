// HttpSession: webpage fetching over the http_* internals.
// Real HTTP fetching: libcurl via dlopen, `curl` CLI fallback.
// See http_fetcher.hpp for the contract.
#include "http_fetcher.hpp"
#include "http_internal.hpp"
#include "utils_networking.hpp"

#include <algorithm>
#include <signal.h>
#include <atomic>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <filesystem>
#include <utility>
#include <vector>

#if defined(__unix__) || defined(__APPLE__)
#include <dlfcn.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#define YTDLP_POSIX 1
#endif
#if defined(_WIN32) || defined(__CYGWIN__)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif
#if defined(__APPLE__)
#include <mach-o/dyld.h>
#endif


namespace ytdlp {
using namespace http_detail;
HttpSession::HttpSession(const HttpOptions& opts)
    : impl_(std::make_shared<Impl>()) {
    impl_->opts = opts;
    impl_->jar = std::make_shared<SessionJar>(opts.cookie_jar);
}

std::shared_ptr<YoutubeDLCookieJar> HttpSession::cookie_jar() {
    return impl_->jar->jar;
}

WebpageFetcher HttpSession::fetcher() {
    HttpOptions opts = impl_->opts;
    auto jar = impl_->jar;
    return [opts, jar](const FetchRequest& req) -> std::optional<FetchResult> {
        auto p = prepare(req, opts, jar.get());
        if (!p) return std::nullopt;
        std::int64_t cap =
            opts.max_webpage_bytes > 0 ? opts.max_webpage_bytes : -1;
        // A budgeted manifest fetch caps this one body at the
        // byte pool left; the tighter cap wins, so the
        // transfer aborts at the pool instead of buffering a
        // whole document to charge afterwards.
        if (req.max_bytes >= 0 && (cap < 0 || req.max_bytes < cap))
            cap = req.max_bytes;
        auto resp = raw_fetch(*p, opts, nullptr, "", nullptr,
                              jar.get(), nullptr, cap, true);
        if (req.max_bytes >= 0) {
            // Report what was downloaded even on failure, so
            // the caller's byte pool is charged for an error
            // or over-cap body instead of it being free to
            // repeat. downloaded_bytes is cumulative across
            // redirect hops, retries and a partial body cut
            // by a disconnect, and the cap bound the whole
            // chain, so intermediate bodies are not free.
            FetchResult out;
            out.final_url = resp ? resp->final_url : req.url;
            if (!resp) {
                out.failed = true;
                out.downloaded_bytes = 0;
                return out;
            }
            out.downloaded_bytes =
                resp->downloaded_bytes >= 0
                    ? static_cast<long long>(
                          resp->downloaded_bytes)
                    : static_cast<long long>(resp->body.size());
            if (resp->body_overflow || resp->network_error ||
                resp->status >= 400) {
                out.failed = true;
                return out;
            }
            out.content = resp->body;
            return out;
        }
        if (!resp || resp->body_overflow || resp->network_error)
            return std::nullopt;
        if (resp->status >= 400) return std::nullopt;
        return FetchResult{resp->body, resp->final_url};
    };
}

std::optional<std::string> HttpSession::get_bytes(
    const std::string& url,
    const std::map<std::string, std::string>& headers,
    std::int64_t max_bytes) {
    FetchRequest req;
    req.url = url;
    req.headers = headers;
    auto p = prepare(req, impl_->opts, impl_->jar.get());
    if (!p) return std::nullopt;
    HttpOptions o = impl_->opts;
    if (o.timeout_sec == 30) o.timeout_sec = 60;
    std::int64_t cap = o.max_get_bytes > 0 ? o.max_get_bytes : -1;
    if (max_bytes >= 0 && (cap < 0 || max_bytes < cap)) cap = max_bytes;
    auto resp = raw_fetch(*p, o, nullptr, "", nullptr,
                          impl_->jar.get(), nullptr, cap, true);
    if (!resp || resp->body_overflow || resp->network_error)
        return std::nullopt;
    if (resp->status >= 400) return std::nullopt;
    return resp->body;
}

std::optional<std::string> http_get_bytes(
    const std::string& url, const std::map<std::string, std::string>& headers,
    const HttpOptions& opts, std::int64_t max_bytes) {
    return HttpSession(opts).get_bytes(url, headers, max_bytes);
}


double RequestThrottle::delay_for_next(double now_sec) {
    if (interval_ <= 0) return 0;
    double delay = 0;
    if (last_start_ >= 0 && now_sec < last_start_ + interval_)
        delay = last_start_ + interval_ - now_sec;
    last_start_ = now_sec + delay;
    return delay;
}

WebpageFetcher make_http_fetcher(const HttpOptions& opts) {
    return HttpSession(opts).fetcher();
}

std::optional<std::int64_t> http_download_file(
    const std::string& url, const std::map<std::string, std::string>& headers,
    const std::string& path, const HttpOptions& opts,
    const DownloadProgress& progress, std::int64_t expected_size,
    std::int64_t max_bytes, bool* max_bytes_exceeded) {
    return HttpSession(opts).download_file(url, headers, path, progress,
                                           expected_size, max_bytes,
                                           max_bytes_exceeded);
}


}  // namespace ytdlp
