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
// ---- --enable-file-urls: native file:// read ----
// Only reached when HttpOptions::enable_file_urls is set; every
// other path keeps rejecting file: in prepare()/normalize_url.
// The read is a plain local file copy: no headers are sent
// anywhere, but they are still validated so a CR/LF header
// value is refused here exactly as on the wire path.
bool is_file_url(const std::string& url) {
    if (url.size() < 5) return false;
    const char* scheme = "file:";
    for (int i = 0; i < 5; ++i)
        if (std::tolower(static_cast<unsigned char>(url[i])) != scheme[i])
            return false;
    return true;
}

std::optional<std::string> file_url_to_path(const std::string& url) {
    if (!is_file_url(url)) return std::nullopt;
    std::string rest = url.substr(5);
    // Fragment is never part of the path; a query has no file
    // meaning and is refused rather than silently dropped.
    if (size_t hash = rest.find('#'); hash != std::string::npos)
        rest = rest.substr(0, hash);
    if (rest.find('?') != std::string::npos) return std::nullopt;
    std::string raw_path;
    if (rest.rfind("//", 0) == 0) {
        // Authority form: only empty (file:///abs) or localhost
        // may name a local path.  file://host/abs is a remote
        // (SMB-style) reference and must not collapse into a
        // local path; userinfo/port are likewise refused.
        size_t slash = rest.find('/', 2);
        std::string authority =
            rest.substr(2, slash == std::string::npos
                               ? std::string::npos
                               : slash - 2);
        std::string low = authority;
        for (char& c : low)
            c = static_cast<char>(
                std::tolower(static_cast<unsigned char>(c)));
        if (!authority.empty() && low != "localhost")
            return std::nullopt;
        if (slash == std::string::npos) return std::nullopt;
        raw_path = rest.substr(slash);
    } else {
        // Opaque form file:/abs/path only; a relative path
        // (file:foo, file:../foo) would silently depend on the
        // cwd, so it crosses the boundary and is refused.
        raw_path = rest;
    }
    if (raw_path.empty() || raw_path[0] != '/') return std::nullopt;
    // Percent-decode, refusing anything that would change the
    // path's meaning after decoding: NUL/control bytes and
    // backslash (a separator on Windows) never reach open().
    std::string path;
    path.reserve(raw_path.size());
    for (size_t i = 0; i < raw_path.size(); ++i) {
        unsigned char c = static_cast<unsigned char>(raw_path[i]);
        if (c == '%') {
            if (i + 2 >= raw_path.size()) return std::nullopt;
            auto hex = [](char h) -> int {
                if (h >= '0' && h <= '9') return h - '0';
                if (h >= 'a' && h <= 'f') return h - 'a' + 10;
                if (h >= 'A' && h <= 'F') return h - 'A' + 10;
                return -1;
            };
            int hi = hex(raw_path[i + 1]), lo = hex(raw_path[i + 2]);
            if (hi < 0 || lo < 0) return std::nullopt;
            c = static_cast<unsigned char>(hi * 16 + lo);
            i += 2;
        }
        if (c < 0x20 || c == 0x7f || c == '\\') return std::nullopt;
        path += static_cast<char>(c);
    }
#if defined(_WIN32)
    // file:///C:/path -> C:/path; a bare /path has no drive and
    // is refused rather than resolved against the current one.
    if (path.size() >= 3 && path[0] == '/' &&
        std::isalpha(static_cast<unsigned char>(path[1])) &&
        path[2] == ':')
        path = path.substr(1);
    else
        return std::nullopt;
#endif
    return path;
}

namespace {
// One opened regular file plus the byte window a Range header
// selected (whole file when absent).  Directories, devices and
// FIFOs are refused: only a regular file has a size/cap
// contract matching the HTTP paths.
struct FileWindow {
    std::FILE* fp = nullptr;
    std::int64_t start = 0;
    std::int64_t length = 0;  // bytes in the window
    FileWindow() = default;
    FileWindow(const FileWindow&) = delete;
    FileWindow& operator=(const FileWindow&) = delete;
    FileWindow(FileWindow&& o) noexcept
        : fp(o.fp), start(o.start), length(o.length) {
        o.fp = nullptr;
    }
    ~FileWindow() {
        if (fp) std::fclose(fp);
    }
};

bool parse_range_header(
    const std::map<std::string, std::string>& headers,
    std::int64_t size, std::int64_t& start, std::int64_t& length) {
    start = 0;
    length = size;
    std::string range;
    for (const auto& [k, v] : headers) {
        std::string lk = k;
        for (char& c : lk)
            c = static_cast<char>(
                std::tolower(static_cast<unsigned char>(c)));
        if (lk == "range") range = v;
    }
    if (range.empty()) return true;
    // Single range only: bytes=A-B | bytes=A- | bytes=-N.
    if (range.rfind("bytes=", 0) != 0 ||
        range.find(',') != std::string::npos)
        return false;
    std::string spec = range.substr(6);
    size_t dash = spec.find('-');
    if (dash == std::string::npos) return false;
    auto number = [](const std::string& t, std::int64_t& out) {
        if (t.empty()) return false;
        std::int64_t v = 0;
        for (char c : t) {
            if (!std::isdigit(static_cast<unsigned char>(c)))
                return false;
            if (v > (INT64_MAX - 9) / 10) return false;
            v = v * 10 + (c - '0');
        }
        out = v;
        return true;
    };
    std::string a = spec.substr(0, dash), b = spec.substr(dash + 1);
    if (a.empty()) {  // suffix range: last N bytes
        std::int64_t n;
        if (!number(b, n) || n <= 0) return false;
        start = size > n ? size - n : 0;
        length = size - start;
        return true;
    }
    if (!number(a, start) || start > size) return false;
    if (b.empty()) {
        length = size - start;
        return true;
    }
    std::int64_t end;
    if (!number(b, end) || end < start) return false;
    if (end >= size) end = size - 1;
    length = size == 0 ? 0 : end - start + 1;
    return true;
}

std::optional<FileWindow> open_file_window(
    const std::string& url,
    const std::map<std::string, std::string>& headers) {
    if (!valid_http_headers(headers)) return std::nullopt;
    auto path = file_url_to_path(url);
    if (!path) return std::nullopt;
    std::error_code ec;
    if (!std::filesystem::is_regular_file(*path, ec))
        return std::nullopt;
    auto size = std::filesystem::file_size(*path, ec);
    if (ec) return std::nullopt;
    FileWindow w;
    if (!parse_range_header(headers, static_cast<std::int64_t>(size),
                            w.start, w.length))
        return std::nullopt;
    w.fp = std::fopen(path->c_str(), "rb");
    if (!w.fp) return std::nullopt;
    if (w.start > 0 &&
        file_seek64(w.fp, w.start, SEEK_SET) != 0)
        return std::nullopt;
    std::optional<FileWindow> out;
    out.emplace();
    out->fp = w.fp;
    w.fp = nullptr;
    out->start = w.start;
    out->length = w.length;
    return out;
}

// Read the whole window into memory under a cap (-1 = none).
// *downloaded always receives the window size so budgeted
// callers charge an over-cap body instead of getting it free.
std::optional<std::string> file_url_read(
    const std::string& url,
    const std::map<std::string, std::string>& headers,
    std::int64_t cap, std::int64_t* downloaded) {
    auto w = open_file_window(url, headers);
    if (!w) return std::nullopt;
    if (downloaded) *downloaded = w->length;
    if (cap >= 0 && w->length > cap) return std::nullopt;
    std::string body;
    body.resize(static_cast<size_t>(w->length));
    size_t got = w->length == 0
                     ? 0
                     : std::fread(body.data(), 1, body.size(), w->fp);
    if (got != body.size()) return std::nullopt;
    return body;
}
}  // namespace

namespace http_detail {
std::optional<std::int64_t> file_url_download(
    const std::string& url,
    const std::map<std::string, std::string>& headers,
    const std::string& path, const DownloadSink& sink,
    const DownloadProgress& progress, std::int64_t max_bytes,
    bool* max_bytes_exceeded) {
    if (max_bytes_exceeded) *max_bytes_exceeded = false;
    auto w = open_file_window(url, headers);
    if (!w) return std::nullopt;
    if (max_bytes >= 0 && w->length > max_bytes) {
        if (max_bytes_exceeded) *max_bytes_exceeded = true;
        return std::nullopt;
    }
    std::FILE* out = nullptr;
    if (!path.empty()) {
        out = std::fopen(path.c_str(), "wb");
        if (!out) return std::nullopt;
    }
    std::int64_t done = 0;
    bool ok = true;
    std::vector<char> buf(256 << 10);
    while (done < w->length) {
        size_t want = static_cast<size_t>(
            std::min<std::int64_t>(w->length - done,
                                   static_cast<std::int64_t>(buf.size())));
        size_t got = std::fread(buf.data(), 1, want, w->fp);
        if (got == 0) { ok = false; break; }
        if (out) {
            if (std::fwrite(buf.data(), 1, got, out) != got) {
                ok = false;
                break;
            }
        } else if (sink && !sink(buf.data(), got)) {
            ok = false;
            break;
        }
        done += static_cast<std::int64_t>(got);
        if (progress) progress(done, w->length);
    }
    if (out && std::fclose(out) != 0) ok = false;
    if (!ok) {
        if (!path.empty()) remove_partial_output(path);
        return std::nullopt;
    }
    return done;
}
}  // namespace http_detail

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
        if (is_file_url(req.url)) {
            // Native file read (--enable-file-urls only).  A
            // POST body / query params have no file meaning:
            // refuse instead of silently dropping them.
            if (!opts.enable_file_urls || req.data ||
                !req.query.empty())
                return std::nullopt;
            std::int64_t cap =
                opts.max_webpage_bytes > 0 ? opts.max_webpage_bytes : -1;
            if (req.max_bytes >= 0 && (cap < 0 || req.max_bytes < cap))
                cap = req.max_bytes;
            std::int64_t downloaded = 0;
            auto body = file_url_read(req.url, req.headers, cap,
                                      &downloaded);
            if (req.max_bytes >= 0) {
                FetchResult out;
                out.final_url = req.url;
                out.downloaded_bytes = downloaded;
                if (!body) {
                    out.failed = true;
                    return out;
                }
                out.content = *body;
                return out;
            }
            if (!body) return std::nullopt;
            FetchResult out;
            out.content = *body;
            out.final_url = req.url;
            out.downloaded_bytes = downloaded;
            return out;
        }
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
    if (is_file_url(url)) {
        if (!impl_->opts.enable_file_urls) return std::nullopt;
        std::int64_t cap =
            impl_->opts.max_get_bytes > 0 ? impl_->opts.max_get_bytes : -1;
        if (max_bytes >= 0 && (cap < 0 || max_bytes < cap))
            cap = max_bytes;
        return file_url_read(url, headers, cap, downloaded_bytes);
    }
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

bool HttpSession::probe(const std::string& url,
                        const std::map<std::string, std::string>& headers,
                        std::int64_t max_bytes) {
    FetchRequest req;
    req.url = url;
    req.headers = headers;
    auto p = prepare(req, impl_->opts, impl_->jar.get());
    if (!p) return false;
    HttpOptions o = impl_->opts;
    if (o.timeout_sec == 30) o.timeout_sec = 60;
    std::int64_t cap = max_bytes > 0 ? max_bytes : 10241;
    auto resp = raw_fetch(*p, o, nullptr, "", nullptr, impl_->jar.get(),
                          nullptr, cap, true, impl_->throttle);
    if (!resp || resp->network_error) return false;
    // body_overflow means the cap aborted a live transfer: the
    // format answered, which is all the probe asks.
    return resp->status < 400 || resp->status == 416;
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
