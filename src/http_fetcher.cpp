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
    impl_->throttle = std::make_shared<RequestThrottle>(
        opts.sleep_interval_requests);
}

std::shared_ptr<YoutubeDLCookieJar> HttpSession::cookie_jar() {
    return impl_->jar->jar;
}

WebpageFetcher HttpSession::fetcher() {
    HttpOptions opts = impl_->opts;
    auto jar = impl_->jar;
    auto throttle = impl_->throttle;
    return [opts, jar, throttle](const FetchRequest& req)
               -> std::optional<FetchResult> {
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
                              jar.get(), nullptr, cap, true, throttle);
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
            out.content_type = resp->content_type;
            return out;
        }
        if (!resp || resp->body_overflow || resp->network_error)
            return std::nullopt;
        if (resp->status >= 400) return std::nullopt;
        // Report the cumulative chain cost even uncapped:
        // charging only content.size() made redirect/retry
        // intermediate bodies free to any caller that does
        // account by downloaded_bytes.
        FetchResult out;
        out.content = resp->body;
        out.final_url = resp->final_url;
        out.downloaded_bytes =
            resp->downloaded_bytes >= 0
                ? static_cast<long long>(resp->downloaded_bytes)
                : static_cast<long long>(resp->body.size());
        out.content_type = resp->content_type;
        return out;
    };
}

std::optional<std::string> HttpSession::get_bytes(
    const std::string& url,
    const std::map<std::string, std::string>& headers,
    std::int64_t max_bytes, std::int64_t* downloaded_bytes) {
    if (downloaded_bytes) *downloaded_bytes = 0;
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
                          impl_->jar.get(), nullptr, cap, true,
                          impl_->throttle);
    if (downloaded_bytes && resp)
        *downloaded_bytes = resp->downloaded_bytes >= 0
                                ? resp->downloaded_bytes
                                : static_cast<std::int64_t>(
                                      resp->body.size());
    if (!resp || resp->body_overflow || resp->network_error)
        return std::nullopt;
    if (resp->status >= 400) return std::nullopt;
    return resp->body;
}

std::optional<std::string> http_get_bytes(
    const std::string& url, const std::map<std::string, std::string>& headers,
    const HttpOptions& opts, std::int64_t max_bytes,
    std::int64_t* downloaded_bytes) {
    return HttpSession(opts).get_bytes(url, headers, max_bytes,
                                       downloaded_bytes);
}


std::optional<std::string> proxy_for_url(const HttpOptions& opts,
                                         const std::string& url) {
    if (!opts.proxies_set) return std::nullopt;
    auto proxies = opts.proxies;
    HTTPHeaderDict headers;
    clean_proxies(proxies, headers);
    try {
        auto selected = select_proxy(url, proxies);
        return selected.value_or("");
    } catch (const std::exception&) {
        // Unparseable target/no list: fail closed to direct only
        // when no proxy was configured at all; a configured proxy
        // must not silently leak the real IP, so hand curl an
        // unusable proxy and let the transfer fail.
        for (const auto& [k, v] : proxies)
            if (k != "no" && v && !v->empty()) return std::string("http://");
        return std::string("");
    }
}

double RequestThrottle::delay_for_next(double now_sec) {
    std::lock_guard<std::mutex> lock(mu_);
    if (interval_ <= 0) return 0;
    double delay = 0;
    if (last_start_ >= 0 && now_sec < last_start_ + interval_)
        delay = last_start_ + interval_ - now_sec;
    last_start_ = now_sec + delay;
    return delay;
}

bool RequestThrottle::wait(std::atomic<bool>* abort_flag) {
    if (interval_ <= 0)
        return !(abort_flag && abort_flag->load());
    using namespace std::chrono;
    double now = duration<double>(
                     steady_clock::now().time_since_epoch())
                     .count();
    double delay = delay_for_next(now);
    // Sleep in slices so a cancelled download / hedge loser does
    // not sit out a long interval (validated up to 86400s).
    while (delay > 0) {
        if (abort_flag && abort_flag->load()) return false;
        double slice = std::min(delay, 0.01);
        std::this_thread::sleep_for(duration<double>(slice));
        delay -= slice;
    }
    return !(abort_flag && abort_flag->load());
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
