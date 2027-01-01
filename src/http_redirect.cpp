// Request preparation, redirect following and retries.
// Real HTTP fetching: libcurl via dlopen, `curl` CLI fallback.
// See http_fetcher.hpp for the contract.
#include "http_fetcher.hpp"
#include "process_runner.hpp"
#include "http_internal.hpp"
#include "utils_networking.hpp"

#include <algorithm>
#include <signal.h>
#include <atomic>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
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
namespace http_detail {

std::string lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}
std::string trim(const std::string& s) {
    size_t b = s.find_first_not_of(" \t\r\n");
    if (b == std::string::npos) return "";
    size_t e = s.find_last_not_of(" \t\r\n");
    return s.substr(b, e - b + 1);
}
// Leaked-on-purpose statics: detached hedge-loser threads can
// still be running while main() returns and static destructors
// run, so anything they may touch (this flag, the CA bundle
// cache, the dlopen'ed libcurl table and its share mutexes, the
// executable-dir cache) is heap-allocated and never destroyed.
// The function-local pointers themselves have trivial
// destructors. Each is first touched on the main download path
// (load_curl/ca_bundle_path) before any thread is detached.
bool http_debug() {
    static const bool* on =
        new bool(std::getenv("YTDLP_CPP_HTTP_DEBUG") != nullptr);
    return *on;
}
bool http2_disabled_env() {
    static const bool* off =
        new bool(std::getenv("YTDLP_CPP_NO_HTTP2") != nullptr);
    return *off;
}

// URL with credential-bearing parts masked for the debug log:
// userinfo password and query/fragment parameter values whose
// name looks like a signature/token/key/auth/cookie/secret
// (googlevideo URLs carry sig/lsig, extraction URLs carry
// tokens). Substring match on the lowercased name, so e.g.
// "monkey" is over-masked -- acceptable in a debug log, the
// reverse (leaking a live signature into a pasted log) is not.
std::string mask_url_for_log(const std::string& url) {
    std::string out = url;
    size_t scheme = out.find("://");
    if (scheme != std::string::npos) {
        size_t auth_begin = scheme + 3;
        size_t auth_end = out.find_first_of("/?#", auth_begin);
        if (auth_end == std::string::npos) auth_end = out.size();
        if (auth_end > auth_begin) {
            size_t at = out.rfind('@', auth_end - 1);
            if (at != std::string::npos && at >= auth_begin) {
                size_t colon = out.find(':', auth_begin);
                if (colon != std::string::npos && colon < at)
                    out.replace(colon + 1, at - colon - 1, "***");
            }
        }
    }
    size_t q = out.find_first_of("?#");
    if (q == std::string::npos) return out;
    static const char* const kSensitive[] = {
        "sig",     "token",  "key",    "auth",   "password",
        "passwd",  "cookie", "secret", "session", "credential",
        "private", "code",
    };
    std::string masked = out.substr(0, q + 1);
    size_t pos = q + 1;
    while (pos <= out.size()) {
        size_t delim = out.find_first_of("&;#", pos);
        std::string param = out.substr(pos, delim - pos);
        size_t eq = param.find('=');
        if (eq != std::string::npos) {
            std::string name = lower(param.substr(0, eq));
            bool sensitive = name == "pot";
            for (const char* s : kSensitive)
                sensitive |= name.find(s) != std::string::npos;
            if (sensitive) param = param.substr(0, eq + 1) + "***";
        }
        masked += param;
        if (delim == std::string::npos) break;
        masked += out[delim];
        pos = delim + 1;
    }
    return masked;
}

#if defined(_WIN32) || defined(__CYGWIN__)
// Paths inside this file are UTF-8. The ANSI Win32 APIs
// (GetModuleFileNameA, fopen, and CURLOPT_CAINFO as consumed by
// a native-ANSI libcurl build) mangle non-ASCII characters
// through the system code page, so an exe installed under e.g.
// a Japanese user name produced a CA-bundle path that did not
// exist and every HTTPS request failed verification.
std::wstring utf8_to_wide(const std::string& s) {
    if (s.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(),
                                static_cast<int>(s.size()), nullptr, 0);
    if (n <= 0) return {};
    std::wstring w(static_cast<size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(),
                        static_cast<int>(s.size()), w.data(), n);
    return w;
}
std::string wide_to_utf8(const std::wstring& w) {
    if (w.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, w.data(),
                                static_cast<int>(w.size()), nullptr, 0,
                                nullptr, nullptr);
    if (n <= 0) return {};
    std::string s(static_cast<size_t>(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(),
                        static_cast<int>(w.size()), s.data(), n,
                        nullptr, nullptr);
    return s;
}
bool is_ascii(const std::string& s) {
    for (unsigned char c : s)
        if (c >= 0x80) return false;
    return true;
}
// 8.3 short form of a path when it exists and is pure ASCII:
// safe to hand to any CURLOPT_CAINFO consumer regardless of
// the encoding it assumes. "" when unavailable (8.3 names
// disabled, path missing); callers keep the UTF-8 path, which
// the MSYS2 libcurl in the Windows zip handles correctly and
// which fails verification loudly rather than silently on a
// native-ANSI build.
std::string windows_short_ascii_path(const std::string& utf8) {
    if (is_ascii(utf8)) return utf8;
    std::wstring w = utf8_to_wide(utf8);
    if (w.empty()) return "";
    DWORD n = GetShortPathNameW(w.c_str(), nullptr, 0);
    if (n == 0) return "";
    std::wstring buf(n, L'\0');
    DWORD got = GetShortPathNameW(w.c_str(), buf.data(), n);
    if (got == 0 || got >= n) return "";
    buf.resize(got);
    std::string out = wide_to_utf8(buf);
    return is_ascii(out) ? out : "";
}
#endif  // _WIN32 || __CYGWIN__

bool file_readable(const std::string& path) {
    if (path.empty()) return false;
#if defined(_WIN32)
    std::FILE* fp = _wfopen(utf8_to_wide(path).c_str(), L"rb");
#else
    std::FILE* fp = std::fopen(path.c_str(), "rb");
#endif
    if (!fp) return false;
    std::fclose(fp);
    return true;
}

// Open a download output file without following a symlink at the
// final component: the output path was containment-checked by the
// caller, and O_NOFOLLOW closes the check-to-open TOCTOU window
// where a pre-planted/swapped symlink would redirect the download
// (truncating the target). An existing regular file is truncated
// (force-overwrites semantics); a symlink fails with ELOOP. The
// open is non-blocking and without O_TRUNC until fstat proves a
// single-link regular file, so a planted FIFO cannot block it
// and a planted hardlink cannot truncate its victim.
// read_write=true is the "r+b" form (no create/truncate) used to
// patch chunks into the already-created file. Windows fallback:
// _wfopen follows reparse points, so that window remains there.
std::FILE* open_output_file(const std::string& path, bool read_write) {
#if defined(_WIN32)
    return _wfopen(utf8_to_wide(path).c_str(), read_write ? L"r+b" : L"wb");
#elif defined(YTDLP_POSIX)
#ifndef O_NOFOLLOW
#define O_NOFOLLOW 0
#endif
    int flags = (read_write ? O_RDWR : (O_WRONLY | O_CREAT)) |
                O_NONBLOCK | O_NOFOLLOW | O_CLOEXEC;
    int fd = ::open(path.c_str(), flags, 0666);
    if (fd < 0) return nullptr;
    struct stat st {};
    bool ok = ::fstat(fd, &st) == 0 && S_ISREG(st.st_mode) &&
              st.st_nlink == 1 &&
              (read_write || ::ftruncate(fd, 0) == 0);
    if (ok) {
        int fl = ::fcntl(fd, F_GETFL);
        ok = fl >= 0 && ::fcntl(fd, F_SETFL, fl & ~O_NONBLOCK) == 0;
    }
    if (!ok) {
        ::close(fd);
        return nullptr;
    }
    std::FILE* fp = ::fdopen(fd, read_write ? "r+b" : "wb");
    if (!fp) ::close(fd);
    return fp;
#else
    return std::fopen(path.c_str(), read_write ? "r+b" : "wb");
#endif
}

// Remove a failed download's partial file, but never a symlink:
// if the output path was a pre-planted symlink the download was
// refused before writing, and deleting the link itself would
// still be an attacker-visible side effect on a path we do not own.
void remove_partial_output(const std::string& path) {
#if defined(YTDLP_POSIX) && !defined(_WIN32)
    struct stat st {};
    if (::lstat(path.c_str(), &st) == 0 && S_ISLNK(st.st_mode)) return;
#endif
    std::remove(path.c_str());
}

// Directory containing the running executable ("" when unknown).
// The Windows zip ships ca-bundle.crt next to the exe and the
// MSYS2 libcurl in it only knows its build-time default
// (/usr/ssl/certs/ca-bundle.crt, which does not exist outside
// MSYS2), so HTTPS verification needs the bundle found relative
// to the exe, not relative to the cwd or PATH.
std::string executable_dir_compute() {
#if defined(_WIN32) || defined(__CYGWIN__)
    // Wide API + UTF-8 conversion: the ANSI form mangles a
    // non-ASCII install path through the system code page.
    std::vector<wchar_t> buf(1024);
    for (;;) {
        DWORD n = GetModuleFileNameW(nullptr, buf.data(),
                                     static_cast<DWORD>(buf.size()));
        if (n == 0) return "";
        if (n < buf.size()) {
            std::string path =
                wide_to_utf8(std::wstring(buf.data(), n));
            for (char& c : path)
                if (c == '\\') c = '/';
            size_t slash = path.rfind('/');
            return slash == std::string::npos ? "" : path.substr(0, slash);
        }
        buf.resize(buf.size() * 2);  // truncated; retry bigger
    }
#elif defined(__APPLE__)
    std::vector<char> buf(1024);
    uint32_t size = static_cast<uint32_t>(buf.size());
    if (_NSGetExecutablePath(buf.data(), &size) != 0) {
        buf.resize(size);
        if (_NSGetExecutablePath(buf.data(), &size) != 0) return "";
    }
    std::string path(buf.data());
    size_t slash = path.rfind('/');
    return slash == std::string::npos ? "" : path.substr(0, slash);
#elif defined(YTDLP_POSIX)
    std::vector<char> buf(1024);
    for (;;) {
        ssize_t n = readlink("/proc/self/exe", buf.data(), buf.size());
        if (n < 0) return "";
        if (static_cast<size_t>(n) < buf.size()) {
            std::string path(buf.data(), static_cast<size_t>(n));
#ifdef __ANDROID__
            // Termux system-linker-exec: /proc/self/exe is
            // /system/bin/linker64, so the exe directory (searched
            // for a bundled libcurl / ca-bundle.crt) would be
            // /system/bin. termux-exec exports the real path; only
            // trust it when the linker really is what /proc says.
            std::string base = path.substr(path.rfind('/') + 1);
            if (base == "linker" || base == "linker64") {
                if (const char* real =
                        std::getenv("TERMUX_EXEC__PROC_SELF_EXE");
                    real && real[0] == '/')
                    path = real;
            }
#endif
            size_t slash = path.rfind('/');
            return slash == std::string::npos ? "" : path.substr(0, slash);
        }
        buf.resize(buf.size() * 2);
    }
#else
    return "";
#endif
}

// Cached once (magic-static initialization) and leaked: the
// exe directory cannot change during the process, and detached
// hedge threads must not race a static destructor (see
// http_debug). Returns by value; callers are setup paths.
std::string executable_dir_impl() {
    static const std::string* dir =
        new std::string(executable_dir_compute());
    return *dir;
}

// CA bundle to hand libcurl / curl CLI explicitly, or "" to keep
// the backend's built-in default. libcurl itself ignores the
// CURL_CA_BUNDLE / SSL_CERT_FILE environment variables (only the
// curl tool honors the former), so honor them here, in order:
// YTDLP_CPP_CA_BUNDLE, CURL_CA_BUNDLE, SSL_CERT_FILE, then the
// ca-bundle.crt shipped next to the executable (Windows zip).
// A candidate that does not exist is skipped rather than passed
// on, since CAINFO pointing at a missing file fails every
// HTTPS request instead of falling back.
// Searched once and cached for the process (magic-static
// initialization, leaked like http_debug's flag): every request
// on every worker thread used to be a candidate for re-probing
// the filesystem, and detached hedge threads read this after
// the download that spawned them has returned.
const std::string& ca_bundle_path() {
    static const std::string* path = new std::string([] {
        std::string found;
        for (const char* var :
             {"YTDLP_CPP_CA_BUNDLE", "CURL_CA_BUNDLE", "SSL_CERT_FILE"}) {
            if (const char* v = std::getenv(var); v && *v && file_readable(v)) {
                found = v;
                break;
            }
        }
        if (found.empty()) {
            std::string dir = executable_dir_impl();
            if (!dir.empty() && file_readable(dir + "/ca-bundle.crt"))
                found = dir + "/ca-bundle.crt";
        }
#if defined(_WIN32) || defined(__CYGWIN__)
        // CURLOPT_CAINFO takes a char* whose encoding libcurl
        // interprets per build (MSYS2: UTF-8, native: ANSI code
        // page). A non-ASCII bundle path therefore breaks on
        // some builds; the 8.3 short form is pure ASCII and
        // unambiguous everywhere. Keep the UTF-8 form when no
        // short name exists (see windows_short_ascii_path).
        if (!found.empty() && !is_ascii(found)) {
            std::string short_path = windows_short_ascii_path(found);
            if (!short_path.empty()) found = short_path;
        }
#endif
        if (http_debug())
            std::fprintf(stderr, "[http] CA bundle: %s\n",
                         found.empty() ? "(backend default)"
                                       : found.c_str());
        return found;
    }());
    return *path;
}

#ifdef YTDLP_POSIX
// Create a temp file "ytdlp-cpp-<name>-XXXXXX" and return its
// path (empty on failure). /tmp does not exist when the Windows
// zip runs outside MSYS2 (the MSYS runtime maps it under a root
// that is not there) and TMP/TEMP may be unset, so try, in
// order: TMPDIR, TMP, TEMP, /tmp, next to the exe, then the cwd.
// mkstemp is O_EXCL, so even the cwd fallback cannot be
// pre-planted as a symlink.
std::string make_temp_file(const char* name) {
    MsysUmaskGuard umask_guard;
    std::vector<std::string> dirs;
    for (const char* var : {"TMPDIR", "TMP", "TEMP"}) {
        if (const char* v = std::getenv(var); v && *v) dirs.emplace_back(v);
    }
    dirs.emplace_back("/tmp");
    std::string exe_dir = executable_dir_impl();
    if (!exe_dir.empty()) dirs.push_back(exe_dir);
    dirs.emplace_back(".");
    for (std::string dir : dirs) {
        for (char& c : dir)
            if (c == '\\') c = '/';
        while (dir.size() > 1 && dir.back() == '/') dir.pop_back();
        std::string tmpl = dir + "/ytdlp-cpp-" + name + "-XXXXXX";
        std::vector<char> buf(tmpl.begin(), tmpl.end());
        buf.push_back('\0');
        int fd = mkstemp(buf.data());
        if (fd >= 0) {
            close(fd);
            return std::string(buf.data());
        }
    }
    return "";
}
#endif  // YTDLP_POSIX

// 64-bit file positioning: long is 32-bit on Windows, so plain
// fseek/ftell break past 2 GiB there.
#if defined(_WIN32)
int file_seek64(std::FILE* fp, std::int64_t off, int whence) {
    return _fseeki64(fp, off, whence);
}
std::int64_t file_tell64(std::FILE* fp) { return _ftelli64(fp); }
#else
int file_seek64(std::FILE* fp, std::int64_t off, int whence) {
    return fseeko(fp, static_cast<off_t>(off), whence);
}
std::int64_t file_tell64(std::FILE* fp) {
    return static_cast<std::int64_t>(ftello(fp));
}
#endif
bool starts_with_ci(const std::string& s, const std::string& prefix) {
    return s.size() >= prefix.size() &&
           lower(s.substr(0, prefix.size())) == lower(prefix);
}


UrlOrigin url_origin(const std::string& url) {
    UrlAuthority a = parse_url_authority(url);
    return UrlOrigin{a.scheme, a.host, a.port};
}


std::optional<PreparedRequest> prepare_hop(
    const std::string& url, const std::optional<std::string>& data,
    std::map<std::string, std::string> base,
    const std::string& explicit_cookie, const UrlOrigin& explicit_origin,
    const HttpOptions& opts, SessionJar* jar) {
    if (!is_http_or_https_url(url)) return std::nullopt;
    if (!valid_http_headers(base) ||
        !valid_http_header_value(explicit_cookie))
        return std::nullopt;
    PreparedRequest p;
    p.url = url;
    p.data = data;
    p.base_headers = base;
    p.explicit_cookie = explicit_cookie;
    p.explicit_cookie_origin = explicit_origin;
    p.headers = std::move(base);
    bool has_ua = false, has_accept_lang = false;
    for (const auto& [k, v] : p.headers) {
        std::string lk = lower(k);
        has_ua |= lk == "user-agent";
        has_accept_lang |= lk == "accept-language";
        (void)v;
    }
    if (!has_ua)
        p.headers["User-Agent"] =
            opts.user_agent.empty() ? default_user_agent() : opts.user_agent;
    if (!has_accept_lang) p.headers["Accept-Language"] = "en-us,en;q=0.5";
    // The explicit cookie belongs to the origin it was supplied
    // for; a redirect elsewhere gets only jar cookies for that URL.
    std::string cookie =
        url_origin(url) == explicit_origin ? explicit_cookie : "";
    if (jar) {
        std::string jar_cookie = jar->header_for(url);
        if (!jar_cookie.empty()) {
            if (cookie.empty()) {
                cookie = jar_cookie;
            } else {
                // Append jar cookies whose name the caller did not set.
                std::set<std::string> have;
                size_t pos = 0;
                while (pos <= cookie.size()) {
                    size_t semi = cookie.find(';', pos);
                    std::string pair = trim(cookie.substr(pos, semi - pos));
                    size_t eq = pair.find('=');
                    if (eq != std::string::npos)
                        have.insert(lower(trim(pair.substr(0, eq))));
                    if (semi == std::string::npos) break;
                    pos = semi + 1;
                }
                pos = 0;
                while (pos <= jar_cookie.size()) {
                    size_t semi = jar_cookie.find(';', pos);
                    std::string pair = trim(jar_cookie.substr(pos, semi - pos));
                    size_t eq = pair.find('=');
                    std::string name =
                        eq == std::string::npos ? pair : trim(pair.substr(0, eq));
                    if (!pair.empty() && !have.count(lower(name)))
                        cookie += "; " + pair;
                    if (semi == std::string::npos) break;
                    pos = semi + 1;
                }
            }
        }
    }
    if (!cookie.empty()) p.headers["Cookie"] = cookie;
    // Final check covers the defaults added above (a configured
    // User-Agent with CR/LF) and jar cookie values.
    if (!valid_http_headers(p.headers)) return std::nullopt;
    return p;
}

std::optional<PreparedRequest> prepare(const FetchRequest& req,
                                       const HttpOptions& opts,
                                       SessionJar* jar) {
    std::map<std::string, std::string> base;
    std::string explicit_cookie;
    std::set<std::string> seen;
    // Session default headers (--add-headers/--referer/
    // --user-agent) sit under the request's own headers: a
    // same-name request header wins (case-insensitive), like
    // upstream params http_headers under info/request headers.
    // A default Cookie is dropped, never sent unscoped; the
    // CLI scopes header cookies into the jar instead.  The
    // same wire-safety filters as request headers apply:
    // internal control and hop-by-hop/framing headers are
    // never forwarded, case-variant duplicates keep the first.
    {
        std::set<std::string> seen_default;
        for (const auto& [k, v] : opts.default_headers) {
            std::string lk = lower(k);
            if (lk == "cookie" || lk == "ytdl-request-proxy" ||
                lk == "ytdl-socks-proxy" ||
                lk == "youtubedl-no-compression" ||
                is_hop_by_hop_header_name(k))
                continue;
            if (!seen_default.insert(lk).second) continue;
            base[k] = v;
        }
    }
    for (const auto& [k, v] : req.headers) {
        std::string lk = lower(k);
        // Internal control headers (upstream clean_proxies/clean_headers
        // pop these before sending). They must never reach the wire:
        // Ytdl-request-proxy can carry proxy credentials.
        if (lk == "ytdl-request-proxy" || lk == "ytdl-socks-proxy" ||
            lk == "youtubedl-no-compression")
            continue;
        // Hop-by-hop/framing headers are never forwarded (see
        // is_hop_by_hop_header_name): the transport sets its own
        // Host/Content-Length for this hop.
        if (is_hop_by_hop_header_name(k)) continue;
        // Case-variant duplicates ("X-A" + "x-a") would both be
        // sent from a case-sensitive map; keep the first only.
        if (!seen.insert(lk).second) continue;
        if (lk == "cookie") {
            explicit_cookie = v;
            continue;
        }
        // Request header wins over a same-name default header
        // (case-insensitive), without leaving both spellings.
        for (auto it = base.begin(); it != base.end();) {
            if (lower(it->first) == lk)
                it = base.erase(it);
            else
                ++it;
        }
        base[k] = v;
    }
    // Session default headers (--add-headers/--referer/XFF) sit
    // under per-request headers; being in base, they persist
    // across redirect hops and sensitive ones are stripped on
    // origin change exactly like extractor-supplied headers.
    for (const auto& [k, v] : opts.default_headers) {
        // Same wire-safety filters as the first pass: without
        // them this loop re-added the Cookie / hop-by-hop /
        // internal-control defaults dropped above.
        std::string lk = lower(k);
        if (lk == "cookie" || lk == "ytdl-request-proxy" ||
            lk == "ytdl-socks-proxy" ||
            lk == "youtubedl-no-compression" ||
            is_hop_by_hop_header_name(k))
            continue;
        bool present = false;
        for (const auto& [bk, bv] : base) {
            (void)bv;
            if (lower(bk) == lk) { present = true; break; }
        }
        if (!present) base[k] = v;
    }
    std::string url = build_url_with_query(req.url, req.query);
    return prepare_hop(url, req.data, std::move(base), explicit_cookie,
                       url_origin(url), opts, jar);
}



// Set while fetching a Range chunk into a pre-sized file: redirect
// handling must not truncate the file (sibling chunks live there).
thread_local bool tls_chunk_download = false;
std::optional<RawResponse> raw_fetch_once(const PreparedRequest& p,
                                          const HttpOptions& opts,
                                          std::FILE* file_out,
                                          const std::string& file_path,
                                          const DownloadProgress& progress,
                                          std::atomic<bool>* abort_flag,
                                          std::int64_t body_cap) {
#ifdef YTDLP_POSIX
    if (const CurlApi* api = load_curl())
        return curl_fetch(*api, p, opts, file_out, progress, abort_flag,
                          body_cap);
    return curl_cli_fetch(p, opts, file_path, progress != nullptr,
                          file_out, tls_chunk_download, body_cap);
#else
    (void)p; (void)opts; (void)file_out; (void)file_path; (void)progress;
    (void)abort_flag; (void)body_cap;
    return std::nullopt;
#endif
}

// One request with manual redirect following: Cookie is recomputed
// for every hop (no leaking to other domains; a caller-supplied
// Cookie is bound to its original origin), Set-Cookie is stored
// per hop, sensitive headers (allowlist判定 in
// utils_networking: everything
// not known-safe, incl. Authorization and X-Api-Key) are dropped
// whenever the origin changes (host, scheme downgrade, or port; see
// url_origin), redirects to non-http/https URLs fail, and
// 301/302/303 turn POST into GET like browsers/curl -L do.
std::optional<RawResponse> raw_fetch_redirects(
    const PreparedRequest& p, const HttpOptions& opts, std::FILE* file_out,
    const std::string& file_path, const DownloadProgress& progress,
    SessionJar* jar, std::atomic<bool>* abort_flag,
    std::int64_t body_cap, bool cumulative_cap,
    const std::shared_ptr<RequestThrottle>& throttle) {
    PreparedRequest cur = p;
    std::int64_t file_start = -1;
    if (file_out) file_start = file_tell64(file_out);
    // Cumulative cap (budgeted webpage fetches): the cap
    // binds the whole redirect chain, not each hop. Every
    // hop used to get the full cap and only the final body
    // was charged, so 302x10 with 90k bodies transferred
    // 900100 bytes against a charge of 100.
    std::int64_t spent = 0;
    // A failure after intermediate bodies were downloaded
    // must still report them: returning nullopt here (bad
    // redirect target, prepare failure, ...) erased the
    // spent bytes, so a 302x10 chain ending in file://
    // transferred 90000 bytes charged as 0, repeatable
    // against the byte pool. Report a network-error
    // response carrying the cumulative count instead.
    auto fail_spent = [&](bool no_retry = false)
        -> std::optional<RawResponse> {
        if (spent <= 0 && !no_retry) return std::nullopt;
        RawResponse out;
        out.network_error = true;
        out.no_retry = no_retry;
        out.downloaded_bytes = spent;
        out.final_url = cur.url;
        if (cumulative_cap && body_cap >= 0 && spent >= body_cap)
            out.body_overflow = true;
        return out;
    };
    const long max_redirects = clamp_max_redirects(opts.max_redirects);
    for (long hop = 0;; ++hop) {
        if (deadline_remaining_ms(opts) == 0) return fail_spent();
        // Every hop, including headers added after prepare()
        // (Range), must stay a valid http/https request.
        if (!is_http_or_https_url(cur.url) ||
            !valid_http_headers(cur.headers))
            return fail_spent(true);
        std::int64_t hop_cap = body_cap;
        if (cumulative_cap && body_cap >= 0)
            hop_cap = body_cap > spent ? body_cap - spent : 0;
        // --sleep-requests pacing per hop: the initial request
        // and every internal redirect hop reserve a start slot.
        if (throttle && !throttle->wait(abort_flag))
            return fail_spent();
        auto resp = raw_fetch_once(cur, opts, file_out, file_path, progress,
                                   abort_flag, hop_cap);
        if (!resp) return fail_spent();
        std::int64_t hop_bytes =
            resp->downloaded_bytes >= 0
                ? resp->downloaded_bytes
                : static_cast<std::int64_t>(resp->body.size());
        spent = hop_bytes > 0 &&
                        spent > std::numeric_limits<std::int64_t>::max() -
                                    hop_bytes
                    ? std::numeric_limits<std::int64_t>::max()
                    : spent + hop_bytes;
        resp->downloaded_bytes = spent;
        if (cumulative_cap && body_cap >= 0 && spent > body_cap)
            resp->body_overflow = true;
        resp->final_url = cur.url;
        // A detached hedge loser must not write the jar
        // after the download returned (save/probe race).
        if (jar && !(abort_flag && abort_flag->load()))
            for (const auto& sc : resp->set_cookies)
                jar->store_from_header(cur.url, sc);
        bool redirect = !resp->network_error &&
                        (resp->status == 301 || resp->status == 302 ||
                         resp->status == 303 || resp->status == 307 ||
                         resp->status == 308);
        if (!redirect || resp->location.empty()) {
            // Whole-file target actually written by this hop:
            // drop a longer previous file's tail. The tell>start
            // guard keeps the curl-CLI path (which commits only
            // kept responses and otherwise leaves the file
            // untouched) from truncating preserved contents.
            if (file_out && file_start == 0 && !tls_chunk_download) {
                std::fflush(file_out);
                std::int64_t end = file_tell64(file_out);
                if (end > file_start)
                    ftruncate(fileno(file_out),
                              static_cast<off_t>(end));
            }
            return resp;
        }
        if (hop >= max_redirects) {
            // Hop limit: a failure, never the last redirect
            // body as a successful response. The cumulative
            // path used to return the 302 resp untouched, so
            // the budgeted fetcher / get_bytes handed the
            // caller a redirect-loop body as content (charged,
            // but successful). downloaded_bytes already
            // carries the whole chain for billing; no_retry
            // because re-asking repeats the same loop.
            resp->network_error = true;
            resp->no_retry = true;
            resp->body.clear();
            return resp;
        }
        if (cumulative_cap && body_cap >= 0 && spent >= body_cap) {
            // Chain already spent the cap on intermediate
            // bodies; following would transfer more for free.
            resp->body_overflow = true;
            resp->body.clear();
            return resp;
        }
        std::string next_url = resolve_url(cur.url, resp->location);
        // A redirect must not bounce the client to file:/ftp:/...
        if (!is_http_or_https_url(next_url)) return fail_spent(true);
        // 307/308 resend the POST body; on an https->http
        // downgrade that body (often a token/login payload)
        // would cross in cleartext even though Authorization
        // and the explicit Cookie are stripped by origin.
        // Refuse instead of silently dropping the body into
        // a GET the caller never asked for. 301/302/303
        // already drop the body below, any origin.
        if (cur.data && !cur.data->empty() &&
            is_https_downgrade(cur.url, next_url))
            return fail_spent(true);
        // Discard the redirect body if this hop actually wrote
        // one to the file (libcurl path). The curl-CLI path
        // commits only kept responses, so its file position is
        // unchanged here and the target must not be truncated;
        // likewise a file_path-only target is never touched on
        // a redirect hop anymore (the old unconditional
        // fopen("wb") erased existing contents even when the
        // next hop then failed).
        if (file_out && file_start >= 0) {
            std::fflush(file_out);
            if (file_tell64(file_out) > file_start) {
                // Only truncate at offset 0: parallel chunk
                // downloads write at nonzero offsets into a
                // pre-sized file, and truncating there would
                // destroy sibling chunks. The next hop
                // overwrites the redirect body in place.
                if (file_start == 0 && !tls_chunk_download &&
                    ftruncate(fileno(file_out), 0) != 0)
                    return fail_spent();
                file_seek64(file_out, file_start, SEEK_SET);
            }
        }
        auto base = cur.base_headers;
        // Headers added after prepare() (e.g. Range for chunked
        // downloads) live only in cur.headers; carry them across the
        // redirect or googlevideo answers 200 with the whole file
        // and throttles it. Cookie/UA are recomputed per hop.
        for (const auto& [k, v] : cur.headers) {
            std::string lk = lower(k);
            if (lk != "cookie" && lk != "user-agent" &&
                lk != "accept-language")
                base[k] = v;
        }
        std::optional<std::string> data = cur.data;
        if (resp->status == 303 ||
            ((resp->status == 301 || resp->status == 302) && data)) {
            data.reset();
            for (auto it = base.begin(); it != base.end();) {
                std::string lk = lower(it->first);
                if (lk == "content-type" || lk == "content-length")
                    it = base.erase(it);
                else
                    ++it;
            }
        }
        if (url_origin(next_url) != url_origin(cur.url)) {
            for (auto it = base.begin(); it != base.end();) {
                if (is_sensitive_http_header_name(it->first)) {
                    it = base.erase(it);
                } else if (is_referer_header_name(it->first)) {
                    // Referer path/query may carry a token for
                    // the old origin: origin form only.
                    auto r = referer_for_target(it->second, next_url);
                    if (r) {
                        it->second = *r;
                        ++it;
                    } else {
                        it = base.erase(it);
                    }
                } else {
                    ++it;
                }
            }
        }
        auto next = prepare_hop(next_url, data, std::move(base),
                                cur.explicit_cookie,
                                cur.explicit_cookie_origin, opts, jar);
        if (!next) return fail_spent(true);
        cur = std::move(*next);
    }
}

// Retry transient failures (network error, 429, 5xx) like
// yt-dlp's default retries, including file downloads: before
// each retry the file position is reset to where the failed
// attempt started (truncating a whole-file target) so partial
// bytes from a 429/5xx/network-error attempt never prefix or
// tail the retried body. Chunk downloads set retries=1 here
// and retry at the chunk layer instead (no double retry).
// The backoff sleep is abort-aware: a cancelled download or
// hedge loser must not sit out the full sleep.
std::optional<RawResponse> raw_fetch(const PreparedRequest& p,
                                     const HttpOptions& opts,
                                     std::FILE* file_out,
                                     const std::string& file_path,
                                     const DownloadProgress& progress,
                                     SessionJar* jar,
                                     std::atomic<bool>* abort_flag,
                                     std::int64_t body_cap,
                                     bool cumulative_cap,
                                     std::shared_ptr<RequestThrottle>
                                         throttle) {
    int attempts = clamp_http_retries(opts.retries);
    std::int64_t file_start = file_out ? file_tell64(file_out) : -1;
    auto aborted = [&] {
        return abort_flag && abort_flag->load();
    };
    std::optional<RawResponse> resp;
    std::int64_t spent = 0;  // cumulative_cap: across retries
    for (int attempt = 0; attempt < attempts; ++attempt) {
        if (aborted()) break;
        if (attempt > 0) {
            // Interruptible backoff (10ms slices; abort_flag is
            // a bare atomic, there is no cv to wait on here).
            for (int i = 0; i < 100 * attempt && !aborted(); ++i)
                std::this_thread::sleep_for(
                    std::chrono::milliseconds(10));
            if (aborted()) break;
            if (file_out && file_start >= 0) {
                std::fflush(file_out);
                // Only reset when the failed attempt actually
                // wrote (libcurl partial/error body). The
                // curl-CLI path leaves the target untouched on
                // retryable responses, and truncating here
                // would erase the contents it preserved.
                if (file_tell64(file_out) > file_start) {
                    if (file_start == 0 && !tls_chunk_download &&
                        ftruncate(fileno(file_out), 0) != 0)
                        break;
                    file_seek64(file_out, file_start, SEEK_SET);
                }
            }
        }
        std::int64_t attempt_cap = body_cap;
        if (cumulative_cap && body_cap >= 0)
            attempt_cap = body_cap > spent ? body_cap - spent : 0;
        resp = raw_fetch_redirects(p, opts, file_out, file_path, progress,
                                   jar, abort_flag, attempt_cap,
                                   cumulative_cap, throttle);
        if (resp && resp->downloaded_bytes >= 0) {
            spent =
                resp->downloaded_bytes > 0 &&
                        spent > std::numeric_limits<std::int64_t>::max() -
                                    resp->downloaded_bytes
                    ? std::numeric_limits<std::int64_t>::max()
                    : spent + resp->downloaded_bytes;
            resp->downloaded_bytes = spent;
            if (cumulative_cap && body_cap >= 0 &&
                spent > body_cap)
                resp->body_overflow = true;
        }
        if (http_debug()) {
            std::fprintf(stderr, "[http] %s %s -> %s%ld (%zu bytes)\n",
                         p.data ? "POST" : "GET",
                         mask_url_for_log(p.url).c_str(),
                         resp ? "" : "network-error ",
                         resp ? resp->status : 0L,
                         resp ? resp->body.size() : size_t(0));
        }
        if (aborted()) break;
        if (resp && resp->no_retry) break;
        if (resp && !resp->network_error &&
            resp->status != 429 && resp->status < 500)
            break;
        if (cumulative_cap && body_cap >= 0 && spent >= body_cap)
            break;  // retrying would transfer past the cap
    }
    if (!resp && spent > 0) {
        // Earlier attempts downloaded bytes a later nullopt
        // would erase from the caller's accounting.
        RawResponse out;
        out.network_error = true;
        out.downloaded_bytes = spent;
        out.final_url = p.url;
        return out;
    }
    return resp;
}


}  // namespace http_detail

}  // namespace ytdlp
