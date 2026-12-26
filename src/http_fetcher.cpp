// Real HTTP fetching: libcurl via dlopen, `curl` CLI fallback.
// See http_fetcher.hpp for the contract.
#include "http_fetcher.hpp"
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
namespace {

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
// (force-overwrites semantics); a symlink fails with ELOOP.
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
    int flags = (read_write ? O_RDWR : (O_WRONLY | O_CREAT | O_TRUNC)) |
                O_NOFOLLOW | O_CLOEXEC;
    int fd = ::open(path.c_str(), flags, 0666);
    if (fd < 0) return nullptr;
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
inline int file_seek64(std::FILE* fp, std::int64_t off, int whence) {
    return _fseeki64(fp, off, whence);
}
inline std::int64_t file_tell64(std::FILE* fp) { return _ftelli64(fp); }
#else
inline int file_seek64(std::FILE* fp, std::int64_t off, int whence) {
    return fseeko(fp, static_cast<off_t>(off), whence);
}
inline std::int64_t file_tell64(std::FILE* fp) {
    return static_cast<std::int64_t>(ftello(fp));
}
#endif
bool starts_with_ci(const std::string& s, const std::string& prefix) {
    return s.size() >= prefix.size() &&
           lower(s.substr(0, prefix.size())) == lower(prefix);
}

// Origin (scheme, host, effective port) of an http(s) URL, from the
// authority parser shared with the cookie jar. Credentials
// (Authorization, Proxy-Authorization, a caller-supplied Cookie) may
// only survive a redirect within the same origin: an https->http
// downgrade on the same host would put them on the wire in
// cleartext, and a port change on the same host reaches a different
// service that never asked for them. Browsers and curl both strip
// them in those cases, not just cross-host. An explicit default port
// (https://h:443) equals the implicit one.
struct UrlOrigin {
    std::string scheme;
    std::string host;
    long port = -1;
    bool operator==(const UrlOrigin& o) const {
        return scheme == o.scheme && host == o.host && port == o.port;
    }
    bool operator!=(const UrlOrigin& o) const { return !(*this == o); }
};
UrlOrigin url_origin(const std::string& url) {
    UrlAuthority a = parse_url_authority(url);
    return UrlOrigin{a.scheme, a.host, a.port};
}

// ---- cookie jar (YoutubeDLCookieJar: domain/path/expiry/secure) ----
struct SessionJar {
    std::shared_ptr<YoutubeDLCookieJar> jar;
    std::mutex mu;
    explicit SessionJar(std::shared_ptr<YoutubeDLCookieJar> j)
        : jar(j ? std::move(j) : std::make_shared<YoutubeDLCookieJar>()) {}
    void store_from_header(const std::string& request_url,
                           const std::string& set_cookie) {
        std::lock_guard<std::mutex> lock(mu);
        add_set_cookie_header(*jar, request_url, set_cookie);
    }
    std::string header_for(const std::string& url) {
        std::lock_guard<std::mutex> lock(mu);
        auto h = jar->get_cookie_header(url);
        return h ? *h : "";
    }
};

struct PreparedRequest {
    std::string url;
    std::optional<std::string> data;
    std::map<std::string, std::string> headers;       // as sent (UA+Cookie incl.)
    std::map<std::string, std::string> base_headers;  // without Cookie (redirects)
    std::string explicit_cookie;  // caller-supplied Cookie header, if any
    // Origin the explicit cookie was supplied for; it is only sent
    // to that origin, never across a redirect to another one.
    UrlOrigin explicit_cookie_origin;
};

// Build the sent headers for one hop: base headers + UA/Accept-Language
// defaults + Cookie (explicit caller cookie wins per-name; jar cookies
// for this URL fill in the rest). nullopt when the URL is not a valid
// http/https URL or any header name/value is invalid (CR/LF/NUL in a
// value would smuggle a second header; extractor-supplied headers
// are untrusted input here).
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
    for (const auto& [k, v] : req.headers) {
        if (lower(k) == "cookie") explicit_cookie = v;
        else base[k] = v;
    }
    std::string url = build_url_with_query(req.url, req.query);
    return prepare_hop(url, req.data, std::move(base), explicit_cookie,
                       url_origin(url), opts, jar);
}

struct RawResponse {
    long status = 0;
    std::string body;
    std::string final_url;
    std::vector<std::string> set_cookies;
    std::string location;       // Location header (redirects)
    std::string content_range;  // "bytes start-end/total" when present
    bool body_overflow = false;  // body exceeded the caller's cap
                                 // and was dropped (hedge racers)
};

// ---------------- libcurl via dlopen ----------------
// Minimal stable-ABI declarations (option/info numbers are part of
// libcurl's public ABI and never change).
#ifdef YTDLP_POSIX
struct CurlApi {
    void* handle = nullptr;
    void* (*easy_init)() = nullptr;
    void (*easy_cleanup)(void*) = nullptr;
    void (*easy_reset)(void*) = nullptr;
    int (*easy_setopt)(void*, int, ...) = nullptr;
    int (*easy_perform)(void*) = nullptr;
    int (*easy_getinfo)(void*, int, ...) = nullptr;
    const char* (*easy_strerror)(int) = nullptr;
    void* (*slist_append)(void*, const char*) = nullptr;
    void (*slist_free_all)(void*) = nullptr;
    int (*global_init)(long) = nullptr;
    void* (*share_init)() = nullptr;
    int (*share_setopt)(void*, int, ...) = nullptr;
    int (*share_cleanup)(void*) = nullptr;
    // Shared DNS cache + TLS session cache across every easy handle
    // (extraction and all parallel chunk workers), so 16 workers
    // resolving/connecting to one googlevideo host do one DNS
    // lookup and can resume TLS sessions instead of 16 cold ones.
    void* share = nullptr;
    bool ok() const {
        return easy_init && easy_cleanup && easy_setopt && easy_perform &&
               easy_getinfo && slist_append && slist_free_all;
    }
};

// Mutexes for the libcurl share handle, leaked (see
// http_debug): a detached hedge thread can be inside
// easy_perform, taking these through libcurl, while static
// destructors run at exit.
std::mutex* curl_share_mutexes() {
    static std::mutex* mu = new std::mutex[8];
    return mu;
}

const CurlApi* load_curl() {
    // api/a are leaked, never destroyed: detached hedge-loser
    // threads call through this table (and the share handle in
    // it) potentially past main()'s return. The dlopen handle
    // is likewise never dlclosed.
    static const CurlApi* api = []() -> const CurlApi* {
        if (std::getenv("YTDLP_CPP_FORCE_CURL_CLI")) return nullptr;
        static CurlApi* a_ptr = new CurlApi();
        CurlApi& a = *a_ptr;
        static const char* const kNames[] = {
            "libcurl.so.4", "libcurl.so", "libcurl-gnutls.so.4",
            "libcurl.4.dylib", "libcurl.dylib", "msys-curl-4.dll",
            "libcurl-4.dll", "curl.dll"};
        // Bundled copy next to the exe first, by full path. The
        // Windows zip ships msys-curl-4.dll there, but the MSYS2
        // runtime's dlopen only searches LD_LIBRARY_PATH and
        // /usr/bin:/usr/lib -- not the exe directory, not PATH --
        // so outside MSYS2 a bare-name dlopen never finds it and
        // HTTPS silently degraded to the curl-CLI fallback (the
        // packaged-zip smoke test died with no output at all).
        // The exe directory is already trusted for the DLLs the
        // Windows loader pulls in and for ca-bundle.crt.
        std::string dir = executable_dir_impl();
        if (!dir.empty()) {
            for (const char* name : kNames) {
                std::string path = dir + "/" + name;
                if (!file_readable(path)) continue;
                a.handle = dlopen(path.c_str(), RTLD_NOW | RTLD_LOCAL);
                if (a.handle) break;
                if (http_debug()) {
                    const char* err = dlerror();
                    std::fprintf(stderr, "[http] dlopen %s failed: %s\n",
                                 path.c_str(),
                                 err ? err : "(no dlerror)");
                }
            }
        }
        if (!a.handle) {
            for (const char* name : kNames) {
                a.handle = dlopen(name, RTLD_NOW | RTLD_LOCAL);
                if (a.handle) break;
            }
        }
        if (http_debug())
            std::fprintf(stderr, "[http] libcurl dlopen: %s\n",
                         a.handle ? "ok" : "not found (curl CLI fallback)");
        if (!a.handle) return nullptr;
        auto sym = [&](const char* n) { return dlsym(a.handle, n); };
        a.easy_init = reinterpret_cast<decltype(a.easy_init)>(sym("curl_easy_init"));
        a.easy_cleanup = reinterpret_cast<decltype(a.easy_cleanup)>(sym("curl_easy_cleanup"));
        a.easy_reset = reinterpret_cast<decltype(a.easy_reset)>(sym("curl_easy_reset"));
        a.easy_setopt = reinterpret_cast<decltype(a.easy_setopt)>(sym("curl_easy_setopt"));
        a.easy_perform = reinterpret_cast<decltype(a.easy_perform)>(sym("curl_easy_perform"));
        a.easy_getinfo = reinterpret_cast<decltype(a.easy_getinfo)>(sym("curl_easy_getinfo"));
        a.easy_strerror = reinterpret_cast<decltype(a.easy_strerror)>(sym("curl_easy_strerror"));
        a.slist_append = reinterpret_cast<decltype(a.slist_append)>(sym("curl_slist_append"));
        a.slist_free_all = reinterpret_cast<decltype(a.slist_free_all)>(sym("curl_slist_free_all"));
        a.global_init = reinterpret_cast<decltype(a.global_init)>(sym("curl_global_init"));
        a.share_init = reinterpret_cast<decltype(a.share_init)>(sym("curl_share_init"));
        a.share_setopt = reinterpret_cast<decltype(a.share_setopt)>(sym("curl_share_setopt"));
        a.share_cleanup = reinterpret_cast<decltype(a.share_cleanup)>(sym("curl_share_cleanup"));
        if (!a.ok()) return nullptr;
        if (a.global_init) a.global_init(3 /* CURL_GLOBAL_ALL */);
        if (a.share_init && a.share_setopt) {
            // CURLSHOPT_* / CURL_LOCK_DATA_* (stable ABI).
            auto lock_fn = [](void*, int data, int, void*) {
                if (data >= 0 && data < 8)
                    curl_share_mutexes()[data].lock();
            };
            auto unlock_fn = [](void*, int data, void*) {
                if (data >= 0 && data < 8)
                    curl_share_mutexes()[data].unlock();
            };
            a.share = a.share_init();
            if (a.share) {
                a.share_setopt(a.share, 3 /* LOCKFUNC */,
                               reinterpret_cast<void*>(+lock_fn));
                a.share_setopt(a.share, 4 /* UNLOCKFUNC */,
                               reinterpret_cast<void*>(+unlock_fn));
                a.share_setopt(a.share, 1 /* SHARE */, 3 /* DNS */);
                a.share_setopt(a.share, 1 /* SHARE */, 4 /* SSL_SESSION */);
            }
        }
        return &a;
    }();
    return api;
}

// CURLOPT_* / CURLINFO_* numbers (stable ABI).
constexpr int kOptUrl = 10002;
constexpr int kOptWriteData = 10001;
constexpr int kOptWriteFunction = 20011;
constexpr int kOptFollowLocation = 52;
constexpr int kOptMaxRedirs = 68;
constexpr int kOptUserAgent = 10018;
constexpr int kOptHttpHeader = 10023;
constexpr int kOptPost = 47;
constexpr int kOptPostFields = 10015;
constexpr int kOptPostFieldSize = 60;
constexpr int kOptHeaderData = 10029;
constexpr int kOptHeaderFunction = 20079;
constexpr int kOptAcceptEncoding = 10102;
constexpr int kOptTimeout = 13;
constexpr int kOptLowSpeedLimit = 19;
constexpr int kOptLowSpeedTime = 20;
constexpr int kOptConnectTimeout = 78;
constexpr int kOptNoSignal = 172;
constexpr int kOptNoProgress = 43;
constexpr int kOptXferInfoFunction = 20219;
constexpr int kOptXferInfoData = 10057;
constexpr int kOptBufferSize = 98;
constexpr int kOptTcpNoDelay = 121;
constexpr int kOptHttpVersion = 84;
constexpr int kOptShare = 10100;
constexpr int kOptCaInfo = 10065;  // CURLOPT_CAINFO
constexpr int kOptTcpFastOpen = 244;
constexpr int kOptProtocols = 181;        // CURLOPT_PROTOCOLS (bitmask)
constexpr int kOptRedirProtocols = 182;   // CURLOPT_REDIR_PROTOCOLS
constexpr int kOptProtocolsStr = 10318;   // CURLOPT_PROTOCOLS_STR (7.85+)
constexpr int kOptRedirProtocolsStr = 10319;
constexpr long kProtoHttpHttps = (1L << 0) | (1L << 1);
constexpr long kHttpVersion2Tls = 4;  // CURL_HTTP_VERSION_2TLS
constexpr int kInfoResponseCode = 0x200002;   // CURLINFO_RESPONSE_CODE
constexpr int kInfoEffectiveUrl = 0x100001;   // CURLINFO_EFFECTIVE_URL

struct StringSink {
    std::string* out = nullptr;
    std::atomic<bool>* abort_flag = nullptr;  // hedging loser cancel
    std::int64_t cap = -1;  // max body bytes kept (-1 = unbounded);
                            // hedge racers pass the chunk size so a
                            // Range-ignoring server cannot make each
                            // racer buffer the whole file
    bool overflow = false;
};
// These callbacks run inside libcurl's C frames: an exception
// (bad_alloc from append, a throwing progress closure) must
// never unwind through them.
size_t write_to_string(char* ptr, size_t size, size_t nmemb, void* userdata) {
    auto* sink = static_cast<StringSink*>(userdata);
    size_t n = size * nmemb;
    try {
        if (sink->abort_flag && sink->abort_flag->load()) {
            // Loser/cancelled: free the partial body now instead
            // of holding it until the thread unwinds.
            sink->out->clear();
            sink->out->shrink_to_fit();
            return 0;
        }
        if (sink->cap >= 0 &&
            static_cast<std::int64_t>(sink->out->size() + n) > sink->cap) {
            sink->overflow = true;
            sink->out->clear();
            sink->out->shrink_to_fit();
            return 0;
        }
        sink->out->append(ptr, n);
    } catch (...) {
        return 0;
    }
    return n;
}
struct FileSink {
    std::FILE* fp = nullptr;
    bool failed = false;
    std::atomic<bool>* abort_flag = nullptr;
};
size_t write_to_file(char* ptr, size_t size, size_t nmemb, void* userdata) {
    auto* sink = static_cast<FileSink*>(userdata);
    if (sink->abort_flag && sink->abort_flag->load()) return 0;
    size_t n = size * nmemb;
    if (std::fwrite(ptr, 1, n, sink->fp) != n) { sink->failed = true; return 0; }
    return n;
}
size_t collect_headers(char* ptr, size_t size, size_t nmemb, void* userdata) {
    auto* resp = static_cast<RawResponse*>(userdata);
    try {
        std::string line(ptr, size * nmemb);
        if (starts_with_ci(line, "set-cookie:")) {
            resp->set_cookies.push_back(trim(line.substr(11)));
        }
        if (starts_with_ci(line, "content-range:")) {
            resp->content_range = trim(line.substr(14));
        }
        if (starts_with_ci(line, "location:")) {
            resp->location = trim(line.substr(9));
        }
    } catch (...) {
        return 0;
    }
    return size * nmemb;
}
struct ProgressCtx {
    DownloadProgress cb;
    std::atomic<bool>* abort_flag = nullptr;
};
int xfer_progress(void* userdata, std::int64_t dltotal, std::int64_t dlnow,
                  std::int64_t, std::int64_t) {
    auto* ctx = static_cast<ProgressCtx*>(userdata);
    // Returning nonzero aborts the transfer; libcurl calls this
    // about once a second even when no data is flowing, which is
    // what lets a hedged chunk's losing connection be dropped.
    if (ctx->abort_flag && ctx->abort_flag->load()) return 1;
    try {
        if (ctx->cb) ctx->cb(dlnow, dltotal > 0 ? dltotal : -1);
    } catch (...) {
        // A throwing progress closure must not unwind through
        // libcurl; progress is advisory, keep downloading.
    }
    return 0;
}

std::optional<RawResponse> curl_fetch(const CurlApi& api, const PreparedRequest& p,
                                      const HttpOptions& opts,
                                      std::FILE* file_out,
                                      const DownloadProgress& progress,
                                      std::atomic<bool>* abort_flag = nullptr,
                                      std::int64_t body_cap = -1) {
    // Reuse one easy handle per thread: keeps the connection (and
    // TLS session) alive across chunks/requests to the same host.
    // RAII so the handle (and its pooled connections) is cleaned
    // up when a download worker thread exits, not leaked.
    struct TlsCurl {
        void* handle = nullptr;
        const CurlApi* api = nullptr;
        ~TlsCurl() {
            if (handle && api && api->easy_cleanup)
                api->easy_cleanup(handle);
        }
    };
    thread_local TlsCurl tls_curl;
    if (!tls_curl.handle) {
        tls_curl.handle = api.easy_init();
        tls_curl.api = &api;
    }
    void* curl = tls_curl.handle;
    if (!curl) return std::nullopt;
    if (api.easy_reset) api.easy_reset(curl);
    struct Guard {
        const CurlApi& api; void* slist = nullptr;
        ~Guard() { if (slist) api.slist_free_all(slist); }
    } guard{api};

    RawResponse resp;
    FileSink sink{file_out, false, abort_flag};
    StringSink ssink{&resp.body, abort_flag, body_cap, false};
    ProgressCtx pctx{progress, abort_flag};

    api.easy_setopt(curl, kOptUrl, p.url.c_str());
    // Only http/https, ever (file/ftp/dict/gopher/... are not
    // download schemes here). The manual scheme check in
    // prepare_hop/raw_fetch_redirects is the primary gate; this is
    // defence in depth inside libcurl, including for any redirect
    // it might follow itself. The _STR forms need libcurl 7.85+;
    // on older versions the setopt fails and the bitmask applies.
    api.easy_setopt(curl, kOptProtocols, kProtoHttpHttps);
    api.easy_setopt(curl, kOptRedirProtocols, kProtoHttpHttps);
    api.easy_setopt(curl, kOptProtocolsStr, "http,https");
    api.easy_setopt(curl, kOptRedirProtocolsStr, "http,https");
    // Explicit CA bundle (env override or ca-bundle.crt next to
    // the exe): the MSYS2 libcurl in the Windows zip defaults to
    // /usr/ssl/certs/ca-bundle.crt, which is absent outside
    // MSYS2 and made every HTTPS request fail verification.
    // easy_reset above clears it, so set it on every request.
    if (!ca_bundle_path().empty())
        api.easy_setopt(curl, kOptCaInfo, ca_bundle_path().c_str());
    api.easy_setopt(curl, kOptFollowLocation, 0L);  // manual: per-hop cookies
    api.easy_setopt(curl, kOptMaxRedirs, opts.max_redirects);
    api.easy_setopt(curl, kOptNoSignal, 1L);
    api.easy_setopt(curl, kOptAcceptEncoding,
                    file_out ? "identity" : "");  // media: no gzip
    api.easy_setopt(curl, kOptBufferSize, 262144L);
    api.easy_setopt(curl, kOptTcpNoDelay, 1L);
    // HTTP/2 over TLS when libcurl was built with nghttp2 (the
    // setopt simply fails and HTTP/1.1 is used otherwise; the
    // result is checked only for the debug log). Header
    // compression + one less round-trip on the extraction POST.
    // YTDLP_CPP_NO_HTTP2=1 disables it.
    if (opts.allow_http2 && !http2_disabled_env()) {
        int rc2 = api.easy_setopt(curl, kOptHttpVersion, kHttpVersion2Tls);
        if (rc2 != 0 && http_debug())
            std::fprintf(stderr, "[http] HTTP/2 setopt failed rc=%d\n", rc2);
    }
    api.easy_setopt(curl, kOptTcpFastOpen, 1L);
    if (api.share) api.easy_setopt(curl, kOptShare, api.share);
    if (opts.timeout_sec > 0) api.easy_setopt(curl, kOptTimeout, opts.timeout_sec);
    else {  // long download: abort when stalled, not on a fixed cap
        api.easy_setopt(curl, kOptLowSpeedLimit, 1024L);
        api.easy_setopt(curl, kOptLowSpeedTime, 30L);
    }
    if (opts.connect_timeout_sec > 0)
        api.easy_setopt(curl, kOptConnectTimeout, opts.connect_timeout_sec);
    if (file_out) {
        api.easy_setopt(curl, kOptWriteFunction,
                        reinterpret_cast<void*>(&write_to_file));
        api.easy_setopt(curl, kOptWriteData, static_cast<void*>(&sink));
    } else {
        api.easy_setopt(curl, kOptWriteFunction,
                        reinterpret_cast<void*>(&write_to_string));
        api.easy_setopt(curl, kOptWriteData, static_cast<void*>(&ssink));
    }
    api.easy_setopt(curl, kOptHeaderFunction,
                    reinterpret_cast<void*>(&collect_headers));
    api.easy_setopt(curl, kOptHeaderData, static_cast<void*>(&resp));
    if (progress || abort_flag) {
        api.easy_setopt(curl, kOptNoProgress, 0L);
        api.easy_setopt(curl, kOptXferInfoFunction,
                        reinterpret_cast<void*>(&xfer_progress));
        api.easy_setopt(curl, kOptXferInfoData, static_cast<void*>(&pctx));
    }
    for (const auto& [k, v] : p.headers) {
        if (lower(k) == "user-agent") {
            api.easy_setopt(curl, kOptUserAgent, v.c_str());
            continue;
        }
        std::string line = k + ": " + v;
        guard.slist = api.slist_append(guard.slist, line.c_str());
    }
    if (guard.slist) api.easy_setopt(curl, kOptHttpHeader, guard.slist);
    if (p.data) {
        api.easy_setopt(curl, kOptPost, 1L);
        api.easy_setopt(curl, kOptPostFields, p.data->c_str());
        api.easy_setopt(curl, kOptPostFieldSize,
                        static_cast<long>(p.data->size()));
    }
    int rc = api.easy_perform(curl);
    long status = 0;
    api.easy_getinfo(curl, kInfoResponseCode, &status);
    char* eff = nullptr;
    api.easy_getinfo(curl, kInfoEffectiveUrl, &eff);
    resp.status = status;
    resp.final_url = eff ? eff : p.url;
    resp.body_overflow = ssink.overflow;
    // Overflow is a deliberate abort by the sink, not a network
    // failure: hand the response (status/headers, body dropped)
    // back so redirect/retry/range-ignored handling can decide.
    if ((rc != 0 && !ssink.overflow) || sink.failed)
        return std::nullopt;
    return resp;
}
#endif  // YTDLP_POSIX

// ---------------- curl CLI fallback ----------------
#ifdef YTDLP_POSIX
// Run curl with argv (no shell); POST body is fed on stdin.
// The body always lands in a temp file first and is only
// committed to body_path/file_out once curl succeeded with a
// response the caller will keep: pointing curl -o straight at
// the target truncated the existing file on every redirect
// hop, every 429/5xx retry and every network failure, even
// when a later hop/retry (or the caller's fallback) would
// have left the original contents alone. Redirect and
// retryable (429/5xx) bodies are dropped with the temp file,
// mirroring the libcurl path's discard-on-redirect/reset-on-
// retry, except the target is never touched at all.
std::optional<RawResponse> curl_cli_fetch(const PreparedRequest& p,
                                          const HttpOptions& opts,
                                          const std::string& body_path,
                                          bool show_progress,
                                          std::FILE* file_out = nullptr,
                                          bool chunk_download = false,
                                          std::int64_t body_cap = -1) {
    std::int64_t file_start = file_out ? file_tell64(file_out) : -1;
    std::string meta_path = make_temp_file("body");
    if (meta_path.empty()) return std::nullopt;
    auto cleanup_temps = [&] { std::remove(meta_path.c_str()); };
    int out_pipe[2];
    int in_pipe[2] = {-1, -1};
    if (pipe(out_pipe) != 0) { cleanup_temps(); return std::nullopt; }
    if (p.data && pipe(in_pipe) != 0) {
        close(out_pipe[0]); close(out_pipe[1]);
        cleanup_temps();
        return std::nullopt;
    }
    std::vector<std::string> args = {
        "curl", "-sS",  // no -L: redirects are followed manually (cookies)
        // http/https only, for the request and any redirect curl
        // itself might follow (defence in depth; hops are checked
        // manually too).
        "--proto", "=http,https",
        "--proto-redir", "=http,https",
        "--compressed",
        // With a body cap, stream the (decompressed) body through
        // stdout and count it in the parent: --max-filesize only
        // bounds the compressed transfer, so a gzip bomb could
        // expand far past the cap on disk before being measured.
        // Uncapped downloads keep -o + -w as before.
        "-o", meta_path,
        "-w", "%{http_code}\n%{url_effective}\n",
        "-D", "-",  // headers to stdout before the -w trailer? No:
    };
    // -D - would mix headers into stdout; use a header temp file.
    std::string hdr_path = make_temp_file("hdr");
    if (hdr_path.empty()) {
        close(out_pipe[0]); close(out_pipe[1]);
        if (in_pipe[0] >= 0) { close(in_pipe[0]); close(in_pipe[1]); }
        cleanup_temps();
        return std::nullopt;
    }
    args.back() = hdr_path;
    const bool capped_stream = body_cap >= 0;
    if (capped_stream) {
        std::vector<std::string> filtered;
        for (size_t i = 0; i < args.size();) {
            if (args[i] == "-o" || args[i] == "-w") { i += 2; continue; }
            filtered.push_back(args[i++]);
        }
        args = std::move(filtered);
    }
    // Same explicit CA bundle as the libcurl path: a curl found
    // next to the exe (or an MSYS2 curl) may default to a bundle
    // path that does not exist outside its install tree.
    if (!ca_bundle_path().empty()) {
        args.push_back("--cacert");
        args.push_back(ca_bundle_path());
    }
    if (show_progress) args.push_back("--progress-bar");
    if (opts.timeout_sec > 0) {
        args.push_back("--max-time");
        args.push_back(std::to_string(opts.timeout_sec));
    }
    if (opts.connect_timeout_sec > 0) {
        args.push_back("--connect-timeout");
        args.push_back(std::to_string(opts.connect_timeout_sec));
    }
    for (const auto& [k, v] : p.headers) {
        args.push_back("-H");
        args.push_back(k + ": " + v);
    }
    if (p.data) {
        args.push_back("--data-binary");
        args.push_back("@-");
    }
    args.push_back("--");
    args.push_back(p.url);

    pid_t pid = fork();
    if (pid < 0) {
        close(out_pipe[0]); close(out_pipe[1]);
        if (in_pipe[0] >= 0) { close(in_pipe[0]); close(in_pipe[1]); }
        std::remove(hdr_path.c_str());
        cleanup_temps();
        return std::nullopt;
    }
    if (pid == 0) {
        dup2(out_pipe[1], STDOUT_FILENO);
        close(out_pipe[0]); close(out_pipe[1]);
        if (p.data) {
            dup2(in_pipe[0], STDIN_FILENO);
            close(in_pipe[0]); close(in_pipe[1]);
        }
        std::vector<char*> argv;
        for (auto& a : args) argv.push_back(a.data());
        argv.push_back(nullptr);
        execvp("curl", argv.data());
        _exit(127);
    }
    close(out_pipe[1]);
    if (p.data) {
        close(in_pipe[0]);
        const char* d = p.data->data();
        size_t left = p.data->size();
        while (left > 0) {
            ssize_t w = write(in_pipe[1], d, left);
            if (w <= 0) break;
            d += w; left -= static_cast<size_t>(w);
        }
        close(in_pipe[1]);
    }
    std::string meta;
    bool capped_overflow = false;
    if (capped_stream) {
        std::FILE* out = std::fopen(meta_path.c_str(), "wb");
        std::int64_t total = 0;
        char buf[16384];
        ssize_t n;
        while ((n = read(out_pipe[0], buf, sizeof(buf))) > 0) {
            total += n;
            if (total > body_cap) {
                capped_overflow = true;
                ::kill(pid, SIGKILL);
                break;
            }
            if (out) std::fwrite(buf, 1, static_cast<size_t>(n), out);
        }
        if (out) std::fclose(out);
    } else {
        char buf[4096];
        ssize_t n;
        while ((n = read(out_pipe[0], buf, sizeof(buf))) > 0)
            meta.append(buf, static_cast<size_t>(n));
    }
    close(out_pipe[0]);
    int wstatus = 0;
    waitpid(pid, &wstatus, 0);

    auto read_file = [](const std::string& path) {
        std::string out;
        if (std::FILE* fp = std::fopen(path.c_str(), "rb")) {
            char b[8192]; size_t r;
            while ((r = std::fread(b, 1, sizeof(b), fp)) > 0) out.append(b, r);
            std::fclose(fp);
        }
        return out;
    };
    RawResponse resp;
    std::string headers = read_file(hdr_path);
    std::remove(hdr_path.c_str());
    size_t pos = 0;
    while (pos < headers.size()) {
        size_t eol = headers.find('\n', pos);
        std::string line = trim(headers.substr(pos, eol - pos));
        if (starts_with_ci(line, "set-cookie:"))
            resp.set_cookies.push_back(trim(line.substr(11)));
        if (starts_with_ci(line, "content-range:"))
            resp.content_range = trim(line.substr(14));
        if (starts_with_ci(line, "location:"))
            resp.location = trim(line.substr(9));
        if (eol == std::string::npos) break;
        pos = eol + 1;
    }
    // meta = "<code>\n<effective url>\n"
    size_t nl = meta.find('\n');
    if (nl != std::string::npos) {
        resp.status = std::atol(meta.substr(0, nl).c_str());
        resp.final_url = trim(meta.substr(nl + 1));
    }
    if (resp.final_url.empty()) resp.final_url = p.url;
    if (capped_stream && resp.status == 0) {
        // No -w trailer in streaming mode: status from the
        // header dump's first line ("HTTP/1.1 200 ...").
        size_t sp = headers.find(' ');
        if (sp != std::string::npos)
            resp.status = std::atol(headers.c_str() + sp + 1);
    }
    if (capped_overflow) {
        resp.body_overflow = true;
        cleanup_temps();
        return resp;
    }
    if (!WIFEXITED(wstatus) || WEXITSTATUS(wstatus) != 0) {
        cleanup_temps();  // partial body discarded, target intact
        // Exit 63 is --max-filesize: report it as body overflow
        // (like the libcurl sink) so a redirect hop can still be
        // followed and a capped webpage fails as overflow, not as
        // a network error worth retrying.
        if (body_cap >= 0 && WIFEXITED(wstatus) &&
            WEXITSTATUS(wstatus) == 63 && resp.status != 0) {
            resp.body_overflow = true;
            return resp;
        }
        return std::nullopt;
    }
    if (body_cap >= 0) {
        std::int64_t body_size = -1;
        if (std::FILE* fp = std::fopen(meta_path.c_str(), "rb")) {
            file_seek64(fp, 0, SEEK_END);
            body_size = file_tell64(fp);
            std::fclose(fp);
        }
        if (body_size > body_cap) {
            resp.body_overflow = true;
            cleanup_temps();
            return resp;
        }
    }
    if (body_path.empty() && !file_out) {
        resp.body = read_file(meta_path);
        cleanup_temps();
        return resp;
    }
    bool redirect = (resp.status == 301 || resp.status == 302 ||
                     resp.status == 303 || resp.status == 307 ||
                     resp.status == 308) &&
                    !resp.location.empty();
    bool retryable = resp.status == 429 || resp.status >= 500;
    if (redirect || retryable) {
        cleanup_temps();  // next hop/retry re-fetches; target intact
        return resp;
    }
    // Commit: the only point the target is truncated/written.
    bool committed = false;
    if (std::FILE* in = std::fopen(meta_path.c_str(), "rb")) {
        std::FILE* out = file_out;
        bool close_out = false;
        if (!out && !body_path.empty()) {
            out = open_output_file(body_path, false);
            close_out = out != nullptr;
        }
        if (out) {
            if (file_out && file_start >= 0) {
                std::fflush(out);
                file_seek64(out, file_start, SEEK_SET);
            }
            char block[65536];
            size_t r;
            committed = true;
            while ((r = std::fread(block, 1, sizeof(block), in)) > 0) {
                if (std::fwrite(block, 1, r, out) != r) {
                    committed = false;
                    break;
                }
            }
            if (std::ferror(in)) committed = false;
            std::fflush(out);
            // Whole-file target: drop a longer previous file's
            // tail. Chunk downloads write at an offset into a
            // pre-sized file shared with siblings: never truncate.
            if (committed && file_out && file_start == 0 &&
                !chunk_download) {
                std::int64_t end = file_tell64(out);
                if (end >= 0 &&
                    ftruncate(fileno(out), static_cast<off_t>(end)) != 0)
                    committed = false;
            }
            if (close_out) std::fclose(out);
        }
        std::fclose(in);
    }
    cleanup_temps();
    if (!committed) return std::nullopt;
    return resp;
}
#endif  // YTDLP_POSIX

// Set while fetching a Range chunk into a pre-sized file: redirect
// handling must not truncate the file (sibling chunks live there).
thread_local bool tls_chunk_download = false;
struct ChunkDownloadGuard {
    bool prev;
    explicit ChunkDownloadGuard(bool on) : prev(tls_chunk_download) {
        tls_chunk_download = on;
    }
    ~ChunkDownloadGuard() { tls_chunk_download = prev; }
};

std::optional<RawResponse> raw_fetch_once(const PreparedRequest& p,
                                          const HttpOptions& opts,
                                          std::FILE* file_out,
                                          const std::string& file_path,
                                          const DownloadProgress& progress,
                                          std::atomic<bool>* abort_flag = nullptr,
                                          std::int64_t body_cap = -1) {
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
// per hop, Authorization/Proxy-Authorization are dropped whenever
// the origin changes (host, scheme downgrade, or port; see
// url_origin), redirects to non-http/https URLs fail, and
// 301/302/303 turn POST into GET like browsers/curl -L do.
std::optional<RawResponse> raw_fetch_redirects(
    const PreparedRequest& p, const HttpOptions& opts, std::FILE* file_out,
    const std::string& file_path, const DownloadProgress& progress,
    SessionJar* jar, std::atomic<bool>* abort_flag = nullptr,
    std::int64_t body_cap = -1) {
    PreparedRequest cur = p;
    std::int64_t file_start = -1;
    if (file_out) file_start = file_tell64(file_out);
    for (long hop = 0;; ++hop) {
        // Every hop, including headers added after prepare()
        // (Range), must stay a valid http/https request.
        if (!is_http_or_https_url(cur.url) ||
            !valid_http_headers(cur.headers))
            return std::nullopt;
        auto resp = raw_fetch_once(cur, opts, file_out, file_path, progress,
                                   abort_flag, body_cap);
        if (!resp) return resp;
        resp->final_url = cur.url;
        if (jar)
            for (const auto& sc : resp->set_cookies)
                jar->store_from_header(cur.url, sc);
        bool redirect = resp->status == 301 || resp->status == 302 ||
                        resp->status == 303 || resp->status == 307 ||
                        resp->status == 308;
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
        if (hop >= opts.max_redirects) return std::nullopt;
        std::string next_url = resolve_url(cur.url, resp->location);
        // A redirect must not bounce the client to file:/ftp:/...
        if (!is_http_or_https_url(next_url)) return std::nullopt;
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
                    return std::nullopt;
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
                std::string lk = lower(it->first);
                if (lk == "authorization" || lk == "proxy-authorization")
                    it = base.erase(it);
                else
                    ++it;
            }
        }
        auto next = prepare_hop(next_url, data, std::move(base),
                                cur.explicit_cookie,
                                cur.explicit_cookie_origin, opts, jar);
        if (!next) return std::nullopt;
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
                                     SessionJar* jar = nullptr,
                                     std::atomic<bool>* abort_flag = nullptr,
                                     std::int64_t body_cap = -1) {
    int attempts = opts.retries;
    if (attempts < 1) attempts = 1;
    std::int64_t file_start = file_out ? file_tell64(file_out) : -1;
    auto aborted = [&] {
        return abort_flag && abort_flag->load();
    };
    std::optional<RawResponse> resp;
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
        resp = raw_fetch_redirects(p, opts, file_out, file_path, progress,
                                   jar, abort_flag, body_cap);
        if (http_debug()) {
            std::fprintf(stderr, "[http] %s %s -> %s%ld (%zu bytes)\n",
                         p.data ? "POST" : "GET",
                         mask_url_for_log(p.url).c_str(),
                         resp ? "" : "network-error ",
                         resp ? resp->status : 0L,
                         resp ? resp->body.size() : size_t(0));
        }
        if (aborted()) break;
        if (resp && resp->status != 429 && resp->status < 500) break;
    }
    return resp;
}

}  // namespace

std::string executable_dir() { return executable_dir_impl(); }

ParallelDownloadPlan parallel_download_plan(std::int64_t total,
                                            std::int64_t chunk_override,
                                            int parallel_override) {
    // Measured 2026-12-25 (dQw4w9WgXcQ, googlevideo, download-only
    // sweeps, median of 5 interleaved runs): the 3.3 MiB audio
    // format was fastest and tightest at 512 KiB x 8 (2.27s vs
    // 2.37s at 1 MiB x 8, 2.56s at 256 KiB x 16, 3.49s at
    // 128 KiB x 32); the 8 MiB video format preferred 1 MiB x 8
    // (2.63s vs 5.02s at 512 KiB x 8). Smaller chunks lose to
    // per-request overhead, more workers to aggregate throttling.
    // So only small files shrink the chunk (more chunks than
    // workers = load balancing against a throttled straggler).
    ParallelDownloadPlan plan{1 << 20, 8};
    if (total > 0 && total <= 4 * (1 << 20)) plan = {512 << 10, 8};
    if (chunk_override > 0) plan.chunk_size = chunk_override;
    if (parallel_override > 0) plan.parallel = parallel_override;
    if (plan.chunk_size < 16 << 10) plan.chunk_size = 16 << 10;
    if (plan.parallel < 1) plan.parallel = 1;
    if (plan.parallel > 32) plan.parallel = 32;
    // Never spawn more workers than there are chunks.
    if (total > 0) {
        std::int64_t chunks = (total + plan.chunk_size - 1) / plan.chunk_size;
        if (plan.parallel > chunks) plan.parallel = static_cast<int>(chunks);
        if (plan.parallel < 1) plan.parallel = 1;
    }
    return plan;
}

OrderedChunkAssembler::OrderedChunkAssembler(std::int64_t /*chunk_size*/,
                                             std::int64_t total)
    : total_(total) {}

void OrderedChunkAssembler::set_total(std::int64_t total) {
    if (total > 0) total_ = total;
}

std::vector<std::string> OrderedChunkAssembler::push(std::int64_t offset,
                                                     std::string data) {
    std::vector<std::string> ready;
    if (data.empty() || offset < next_) return ready;
    auto inserted = pending_.emplace(offset, std::move(data));
    if (inserted.second)
        pending_bytes_ +=
            static_cast<std::int64_t>(inserted.first->second.size());
    for (;;) {
        auto it = pending_.find(next_);
        if (it == pending_.end()) break;
        next_ += static_cast<std::int64_t>(it->second.size());
        pending_bytes_ -= static_cast<std::int64_t>(it->second.size());
        ready.push_back(std::move(it->second));
        pending_.erase(it);
    }
    return ready;
}

bool OrderedChunkAssembler::complete() const {
    return total_ > 0 && next_ >= total_;
}

std::string default_user_agent() {
    // Same shape yt-dlp sends by default (desktop Chrome).
    return "Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 "
           "(KHTML, like Gecko) Chrome/131.0.0.0 Safari/537.36";
}

std::string http_backend_name() {
#ifdef YTDLP_POSIX
    if (load_curl()) return "libcurl (dlopen)";
    return "curl command";
#else
    return "none";
#endif
}

std::string url_encode_component(const std::string& s) {
    static const char* hex = "0123456789ABCDEF";
    std::string out;
    for (unsigned char c : s) {
        if (std::isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') {
            out += static_cast<char>(c);
        } else {
            out += '%';
            out += hex[c >> 4];
            out += hex[c & 15];
        }
    }
    return out;
}

std::string build_url_with_query(
    const std::string& url, const std::map<std::string, std::string>& query) {
    if (query.empty()) return url;
    std::string base = url, fragment;
    size_t hash = url.find('#');
    if (hash != std::string::npos) {
        base = url.substr(0, hash);
        fragment = url.substr(hash);
    }
    std::string out = base;
    out += (base.find('?') == std::string::npos) ? '?' : '&';
    bool first = true;
    for (const auto& [k, v] : query) {
        if (!first) out += '&';
        first = false;
        out += url_encode_component(k) + "=" + url_encode_component(v);
    }
    return out + fragment;
}

std::string resolve_url(const std::string& base, const std::string& ref) {
    if (ref.empty()) return base;
    if (ref.find("://") != std::string::npos) return ref;
    size_t scheme_end = base.find("://");
    if (scheme_end == std::string::npos) return ref;
    std::string scheme = base.substr(0, scheme_end);
    if (ref.rfind("//", 0) == 0) return scheme + ":" + ref;
    std::string rest = base.substr(scheme_end + 3);
    size_t path_pos = rest.find('/');
    std::string authority = rest.substr(0, path_pos);
    std::string base_path =
        path_pos == std::string::npos ? "/" : rest.substr(path_pos);
    // Strip query/fragment from base path.
    size_t q = base_path.find_first_of("?#");
    if (q != std::string::npos) base_path = base_path.substr(0, q);
    if (ref[0] == '/') return scheme + "://" + authority + ref;
    if (ref[0] == '?' || ref[0] == '#')
        return scheme + "://" + authority + base_path + ref;
    size_t slash = base_path.rfind('/');
    std::string merged = base_path.substr(0, slash + 1) + ref;
    // Dot-segment removal on the path part (keep query intact).
    std::string query;
    size_t mq = merged.find_first_of("?#");
    if (mq != std::string::npos) {
        query = merged.substr(mq);
        merged = merged.substr(0, mq);
    }
    std::vector<std::string> segs;
    size_t pos = 0;
    while (pos <= merged.size()) {
        size_t next = merged.find('/', pos);
        std::string seg = merged.substr(pos, next - pos);
        if (seg == "..") {
            if (!segs.empty()) segs.pop_back();
        } else if (seg != ".") {
            segs.push_back(seg);
        }
        if (next == std::string::npos) break;
        pos = next + 1;
    }
    std::string path;
    for (size_t i = 0; i < segs.size(); ++i) {
        if (i) path += '/';
        path += segs[i];
    }
    if (path.empty() || path[0] != '/') path = "/" + path;
    return scheme + "://" + authority + path + query;
}

struct HttpSession::Impl {
    HttpOptions opts;
    std::shared_ptr<SessionJar> jar;
};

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
        auto resp =
            raw_fetch(*p, opts, nullptr, "", nullptr, jar.get(), nullptr, cap);
        if (!resp || resp->body_overflow) return std::nullopt;
        if (resp->status >= 400) return std::nullopt;
        return FetchResult{resp->body, resp->final_url};
    };
}

std::optional<std::string> HttpSession::get_bytes(
    const std::string& url,
    const std::map<std::string, std::string>& headers) {
    FetchRequest req;
    req.url = url;
    req.headers = headers;
    auto p = prepare(req, impl_->opts, impl_->jar.get());
    if (!p) return std::nullopt;
    HttpOptions o = impl_->opts;
    if (o.timeout_sec == 30) o.timeout_sec = 60;
    std::int64_t cap = o.max_get_bytes > 0 ? o.max_get_bytes : -1;
    auto resp =
        raw_fetch(*p, o, nullptr, "", nullptr, impl_->jar.get(), nullptr, cap);
    if (!resp || resp->body_overflow) return std::nullopt;
    if (resp->status >= 400) return std::nullopt;
    return resp->body;
}

std::optional<std::string> http_get_bytes(
    const std::string& url, const std::map<std::string, std::string>& headers,
    const HttpOptions& opts) {
    return HttpSession(opts).get_bytes(url, headers);
}

namespace {

struct ChunkResult {
    bool ok = false;
    long status = 0;
    std::int64_t written = 0;
    std::int64_t total = -1;
    bool beyond_eof = false;
    bool range_ignored = false;
    bool aborted = false;  // hedge loser, result discarded
    bool hedged = false;   // a duplicate request was launched
};

// One hedged chunk race. shared_ptr: detached racer threads
// and the waiting worker all hold it, and a loser may still
// be finishing after the worker has moved on.
struct HedgeRaceState {
    std::mutex mu;
    std::condition_variable cv;
    bool decided = false;  // winner chosen (under progress_mu)
    bool have_result = false;
    int launched = 0;
    int finished = 0;
    ChunkResult result;
    std::string mem;           // winner's chunk bytes (moved)
    std::int64_t counted = 0;  // progress bytes counted (progress_mu)
    std::vector<std::shared_ptr<std::atomic<bool>>> aborts;
};

// Registry of live races so events outside a race can wake its
// waiter instead of the waiter polling: cancellation
// (request_cancel), a hedge slot freeing in another race
// (HedgeInflightGuard), and the tail phase starting (a worker
// claiming/completing a chunk). shared_ptr because detached
// racers notify through it after ChunkedDownload is gone.
struct HedgeCoord {
    std::mutex mu;
    std::vector<std::weak_ptr<HedgeRaceState>> races;
    void add(const std::shared_ptr<HedgeRaceState>& st) {
        std::lock_guard<std::mutex> lock(mu);
        races.erase(std::remove_if(races.begin(), races.end(),
                                   [](const auto& w) {
                                       return w.expired();
                                   }),
                    races.end());
        races.push_back(st);
    }
    void notify_all() noexcept {
        try {
            std::vector<std::shared_ptr<HedgeRaceState>> live;
            {
                std::lock_guard<std::mutex> lock(mu);
                for (auto& w : races)
                    if (auto st = w.lock()) live.push_back(st);
            }
            for (auto& st : live) {
                // Acquire the race mutex before notifying: the
                // conditions being signalled (cancel flag, hedge
                // slot count, tail phase) live outside it, and
                // without this a notify between the waiter's
                // check and its wait would be lost.
                std::lock_guard<std::mutex> lock(st->mu);
                st->cv.notify_all();
            }
        } catch (...) {
        }
    }
};

// RAII hedge_inflight accounting: the counter is decremented
// (and slot waiters woken) on every exit path -- normal
// finish, exception in the racer thread, and thread-creation
// failure in launch() -- never by a manual fetch_sub that an
// early return or throw could skip and wedge hedging at the
// cap for the rest of the download.
struct HedgeInflightGuard {
    std::shared_ptr<std::atomic<int>> counter;
    std::shared_ptr<HedgeCoord> coord;
    bool active = false;
    HedgeInflightGuard(std::shared_ptr<std::atomic<int>> c,
                       std::shared_ptr<HedgeCoord> h, bool is_hedge)
        : counter(std::move(c)), coord(std::move(h)), active(is_hedge) {
        if (active) counter->fetch_add(1);
    }
    HedgeInflightGuard(HedgeInflightGuard&& o) noexcept
        : counter(std::move(o.counter)),
          coord(std::move(o.coord)),
          active(o.active) {
        o.active = false;
    }
    HedgeInflightGuard(const HedgeInflightGuard&) = delete;
    HedgeInflightGuard& operator=(const HedgeInflightGuard&) = delete;
    ~HedgeInflightGuard() {
        if (!active) return;
        counter->fetch_sub(1);
        if (coord) coord->notify_all();
    }
};

// Parallel Range download core shared by download_file (chunks
// written at offsets into a pre-sized file) and download_stream
// (chunks reassembled in order and handed to a sink, e.g. an
// ffmpeg pipe, while later chunks are still in flight).
//
// No probe round-trip: with an expected_size hint the chunk plan
// and file size are known up front; without one the first
// `parallel` chunks start speculatively and the total is learned
// from Content-Range. A wrong hint is reconciled after the join
// (missing tail fetched, extra bytes truncated). Servers that
// ignore Range (200 instead of 206) fall back to a plain GET.
struct ChunkedDownload {
    PreparedRequest p;
    HttpOptions opts;
    std::shared_ptr<SessionJar> jar;
    std::string path;      // file mode when non-empty
    DownloadSink sink;     // stream mode when set
    DownloadProgress progress;
    std::int64_t expected_size = -1;

    // Shared with detached hedge-loser threads, which may outlive
    // this struct (they are aborted but not joined; see the race
    // in fetch_chunk). Anything a loser can touch must be behind
    // a shared_ptr captured by value, never a member reference.
    std::shared_ptr<std::atomic<std::int64_t>> verified_total =
        std::make_shared<std::atomic<std::int64_t>>(-1);
    std::shared_ptr<std::atomic<std::int64_t>> downloaded =
        std::make_shared<std::atomic<std::int64_t>>(0);
    std::shared_ptr<std::mutex> progress_mu = std::make_shared<std::mutex>();
    std::shared_ptr<std::atomic<int>> hedge_inflight =
        std::make_shared<std::atomic<int>>(0);
    std::shared_ptr<HedgeCoord> hedge_coord =
        std::make_shared<HedgeCoord>();
    // Cancellation (sink failure / chunk failure / range ignored):
    // in-flight fetches poll this via the curl progress/write
    // callbacks, so a cancel stops HTTP work within ~1s instead
    // of waiting out a stalled chunk. shared_ptr because detached
    // hedge racers may still be polling it after we return.
    std::shared_ptr<std::atomic<bool>> cancel_flag =
        std::make_shared<std::atomic<bool>>(false);
    void request_cancel() {
        cancel_flag->store(true);
        {
            std::lock_guard<std::mutex> lock(mu);
            cv.notify_all();
        }
        // Wake hedge race waiters too: they wait on their race
        // cv, not this one, and must observe the cancel (and
        // abort their racers) without polling.
        hedge_coord->notify_all();
    }

    std::atomic<bool> failed{false};
    std::atomic<bool> range_ignored{false};
    std::atomic<bool> sink_failed{false};
    std::atomic<std::int64_t> whole_file_bytes{-1};  // 200 at offset 0
    std::atomic<bool> wrote_beyond_zero{false};      // 200 at offset > 0
    std::atomic<std::int64_t> min_beyond_offset{-1}; // first 416 offset
    std::atomic<std::int64_t> covered_end{0};

    std::mutex mu;
    std::condition_variable cv;
    std::optional<OrderedChunkAssembler> assembler;  // stream mode
    // Stream delivery runs on its own thread: a slow sink (mp3
    // encoding) must not block chunk workers, or connections sit
    // idle and googlevideo throttling gets worse. The queue is
    // bounded (backpressure past stream_buffer_limit, default
    // 32 MiB, counting BOTH the deliver queue and the assembler's
    // out-of-order pending chunks) so a huge file cannot buffer
    // entirely in memory when the head chunk is slow. Workers
    // blocked in deliver() additionally hold at most one chunk
    // each, so total stream buffering stays within the limit
    // plus (parallel + hedge racers) chunks in flight.
    // YTDLP_CPP_STREAM_BUFFER_BYTES overrides the limit.
    std::deque<std::string> deliver_queue;
    std::int64_t queued_bytes = 0;
    std::int64_t stream_buffer_limit = 32 << 20;
    bool deliver_done = false;
    std::thread deliver_thread;
    std::int64_t chunk = 1 << 20;
    int parallel = 8;

    // Hedging (speculative re-request of a slow chunk on a fresh
    // connection; first finisher wins). googlevideo throttles
    // individual connections at random, so one chunk can take
    // ~8s while its siblings took ~0.4s; re-asking the same
    // Range on a new connection usually lands on an unthrottled
    // connection and cuts that tail. hedge_ms: -1 = adaptive
    // (2x the median unhedged chunk time, clamped 0.7-1.5s,
    // 0.7s before any sample), 0 = off, >0 = fixed delay.
    // Defaults measured 2026-12-25 (m4a, interleaved sweeps):
    // 700ms delay / 8 concurrent hedges / 5 racers per chunk
    // gave median 2.65s vs 7.47s hedging-off; capping hedges
    // at 2 was far worse (median ~7s), 256 KiB chunks worse.
    // Env: YTDLP_CPP_HEDGE_MS, YTDLP_CPP_HEDGE_MAX (concurrent
    // hedge connections), YTDLP_CPP_HEDGE_RACERS.
    long hedge_ms = -1;
    int hedge_max = 8;
    int hedge_racers = 5;  // max attempts per chunk incl. primary
    std::mutex stats_mu;
    std::vector<double> chunk_secs;  // unhedged chunk durations

    std::int64_t report_total() const {
        std::int64_t t = verified_total->load();
        return t > 0 ? t : expected_size;
    }
    void report() {
        if (!progress) return;
        std::lock_guard<std::mutex> lock(*progress_mu);
        progress(downloaded->load(), report_total());
    }
    void learn_total(std::int64_t total) {
        if (total <= 0) return;
        std::int64_t prev = verified_total->exchange(total);
        if (prev != total) {
            std::lock_guard<std::mutex> lock(mu);
            if (assembler) assembler->set_total(total);
            cv.notify_all();
        }
    }
    std::chrono::milliseconds hedge_delay() {
        if (hedge_ms > 0) return std::chrono::milliseconds(hedge_ms);
        std::lock_guard<std::mutex> lock(stats_mu);
        if (chunk_secs.empty()) return std::chrono::milliseconds(700);
        std::vector<double> sorted = chunk_secs;
        std::sort(sorted.begin(), sorted.end());
        double median = sorted[sorted.size() / 2];
        long ms = static_cast<long>(2.0 * median * 1000.0);
        if (ms < 700) ms = 700;
        if (ms > 1500) ms = 1500;
        return std::chrono::milliseconds(ms);
    }
    void record_chunk_time(double secs, bool hedged) {
        if (hedged || secs <= 0) return;
        std::lock_guard<std::mutex> lock(stats_mu);
        if (chunk_secs.size() < 256) chunk_secs.push_back(secs);
    }

    // Side effects of a finished chunk, applied by the worker
    // that owns the chunk (never by a hedge racer thread, whose
    // result may be discarded).
    void apply_result(const ChunkResult& r, std::int64_t offset) {
        if (r.beyond_eof) {
            std::int64_t cur = min_beyond_offset.load();
            while (cur < 0 || offset < cur) {
                if (min_beyond_offset.compare_exchange_weak(cur, offset))
                    break;
            }
        }
        if (r.range_ignored) {
            if (offset == 0) whole_file_bytes = r.written;
            else wrote_beyond_zero = true;
        }
    }

    struct ChunkFetchCtx {
        PreparedRequest p;
        HttpOptions opts;
        std::shared_ptr<SessionJar> jar;
        std::string path;
    };

    // Fetch one chunk with retries; file mode writes into cfp at
    // offset, otherwise the bytes land in *mem. on_bytes(upto)
    // reports progress within the chunk. Static + by-value ctx
    // so a hedge racer thread can run it detached.
    static ChunkResult fetch_chunk_attempts(
        const ChunkFetchCtx& ctx, std::int64_t offset, std::int64_t size,
        std::FILE* cfp, std::string* mem, std::atomic<bool>* abort_flag,
        const std::function<void(std::int64_t)>& on_bytes,
        std::int64_t body_cap = -1) {
        ChunkResult r;
        long last_status = 0;
        for (int attempt = 0; attempt < 3; ++attempt) {
            if (abort_flag && abort_flag->load()) {
                r.aborted = true;
                return r;
            }
            if (attempt > 0) {
                // Interruptible backoff: a hedge loser must not
                // sit out the sleep before noticing the abort.
                // 429/5xx backs off longer (1s/2s, as raw_fetch
                // does; chunk retries are the only retry layer
                // here, ctx.opts.retries is forced to 1).
                int slices =
                    (last_status == 429 || last_status >= 500 ? 100
                                                              : 30) *
                    attempt;
                for (int i = 0; i < slices; ++i) {
                    if (abort_flag && abort_flag->load()) {
                        r.aborted = true;
                        return r;
                    }
                    std::this_thread::sleep_for(
                        std::chrono::milliseconds(10));
                }
            }
            if (cfp) {
                std::fflush(cfp);
                file_seek64(cfp, offset, SEEK_SET);
            }
            PreparedRequest pc = ctx.p;
            pc.headers["Range"] = "bytes=" + std::to_string(offset) + "-" +
                                  std::to_string(offset + size - 1);
            pc.base_headers["Range"] = pc.headers["Range"];
            DownloadProgress wrapped;
            if (on_bytes) {
                wrapped = [&](std::int64_t now, std::int64_t) {
                    on_bytes(std::min(now, size));
                };
            }
            std::optional<RawResponse> resp;
            {
                ChunkDownloadGuard guard(cfp != nullptr);
                resp = cfp ? raw_fetch(pc, ctx.opts, cfp, ctx.path, wrapped,
                                       ctx.jar.get(), abort_flag, body_cap)
                           : raw_fetch(pc, ctx.opts, nullptr, "", wrapped,
                                       ctx.jar.get(), abort_flag, body_cap);
            }
            if (abort_flag && abort_flag->load()) {
                r.aborted = true;
                return r;
            }
            if (resp) last_status = resp->status;
            if (resp && resp->body_overflow) {
                // Body exceeded the racer cap and was dropped:
                // a 200 means Range was ignored and the whole
                // file was on its way into this racer's memory.
                // Report range_ignored (with no bytes) and let
                // the caller reconcile via plain GET instead of
                // buffering racers x file size.
                r.status = resp->status;
                if (resp->status == 200) {
                    r.ok = true;
                    r.range_ignored = true;
                    r.written = 0;
                    if (mem) {
                        mem->clear();
                        mem->shrink_to_fit();
                    }
                    return r;
                }
                if (resp->status >= 400) continue;  // retry w/ backoff
                return r;  // oversize 206/3xx: retrying repeats it
            }
            std::int64_t written = 0;
            if (cfp) {
                std::fflush(cfp);
                written = file_tell64(cfp) - offset;
            } else if (resp) {
                written = static_cast<std::int64_t>(resp->body.size());
            }
            if (on_bytes && written > 0)
                on_bytes(std::min(written, size));
            if (!resp || resp->status >= 400 || written < 0) {
                if (resp && resp->status == 416 && offset > 0) {
                    r.ok = true;
                    r.status = 416;
                    r.beyond_eof = true;
                    return r;
                }
                continue;
            }
            r.status = resp->status;
            r.written = written;
            if (resp->status == 200) {
                // Range ignored: the whole file arrived (or is
                // arriving on sibling chunks). Caller reconciles.
                r.ok = true;
                r.range_ignored = true;
                if (offset == 0) {
                    r.total = written;
                    if (mem) *mem = std::move(resp->body);
                }
                return r;
            }
            if (resp->status == 206) {
                size_t slash = resp->content_range.rfind('/');
                if (slash != std::string::npos) {
                    std::string t = resp->content_range.substr(slash + 1);
                    if (t != "*") r.total = std::atoll(t.c_str());
                }
                if (written == size ||
                    (r.total > 0 && offset + written >= r.total) ||
                    (r.total < 0 && written < size)) {
                    r.ok = true;
                    if (mem) *mem = std::move(resp->body);
                    return r;
                }
            }
        }
        return r;
    }

    // Fetch one chunk, hedging if it runs long. tail_phase()
    // reports whether every chunk has been claimed (a straggler
    // only blocks completion then; before that, hedging would
    // just add connections competing for the aggregate quota,
    // so it waits for the tail or 4x the delay, whichever first).
    ChunkResult fetch_chunk(std::int64_t offset, std::int64_t size,
                            std::FILE* cfp, std::string* mem,
                            const std::function<bool()>& tail_phase) {
        auto t0 = std::chrono::steady_clock::now();
        ChunkFetchCtx ctx{p, opts, jar, path};
        // Chunk layer owns retries (3 attempts in
        // fetch_chunk_attempts); raw_fetch must not multiply
        // them with its own 429/5xx retry loop.
        ctx.opts.retries = 1;
        // Hedging racers fetch into memory and only the winner's
        // bytes are written/delivered, so there is never a write
        // race on the file or a duplicate push into the assembler.
        // That needs the total known up front, a chunk big
        // enough to be worth duplicating, and a bounded size.
        // Memory bound: each racer's body is capped at the chunk
        // size (body_cap below; a Range-ignoring 200 aborts at
        // the cap instead of buffering the whole file per
        // racer), so one race holds at most
        // hedge_racers x chunk_size (default 5 x 1 MiB = 5 MiB),
        // and concurrent in-flight bodies are bounded by
        // (parallel primaries + hedge_max) x chunk_size
        // (default (8+8) x 1 MiB = 16 MiB). The 4 MiB eligibility
        // cap (was 8 MiB) halves the env-tuned worst case;
        // losers additionally free their partial body at the
        // first write after abort (write_to_string).
        bool eligible = hedge_ms != 0 && hedge_max > 0 &&
                        size >= (64 << 10) && size <= (4 << 20) &&
                        (expected_size > 0 || verified_total->load() > 0) &&
                        !failed.load() && !range_ignored.load();
        if (!eligible) {
            // Progress bytes are counted once per chunk across
            // retries: a re-fetched range must not double-count.
            std::int64_t counted = 0;
            auto on_bytes = [&](std::int64_t upto) {
                if (upto > counted) {
                    downloaded->fetch_add(upto - counted);
                    counted = upto;
                    report();
                }
            };
            ChunkResult r = fetch_chunk_attempts(
                ctx, offset, size, cfp, mem, cancel_flag.get(),
                progress ? std::function<void(std::int64_t)>(on_bytes)
                         : nullptr);
            apply_result(r, offset);
            if (r.ok)
                record_chunk_time(
                    std::chrono::duration<double>(
                        std::chrono::steady_clock::now() - t0)
                        .count(),
                    false);
            return r;
        }

        auto st = std::make_shared<HedgeRaceState>();
        hedge_coord->add(st);
        auto downloaded_sh = downloaded;
        auto verified_sh = verified_total;
        auto progress_mu_sh = progress_mu;
        auto hedge_inflight_sh = hedge_inflight;
        auto hedge_coord_sh = hedge_coord;
        DownloadProgress outer = progress;
        std::int64_t expected = expected_size;
        auto delay = hedge_delay();

        auto launch = [&](bool is_hedge) {
            // RAII from the moment of counting: if setup or
            // thread creation throws, the guard (still in this
            // scope, or moved into the thread lambda and
            // destroyed with it) decrements hedge_inflight.
            HedgeInflightGuard guard(hedge_inflight_sh,
                                     hedge_coord_sh, is_hedge);
            auto abort_flag =
                std::make_shared<std::atomic<bool>>(false);
            try {
                {
                    std::lock_guard<std::mutex> lock(st->mu);
                    st->aborts.push_back(abort_flag);
                    st->launched++;
                }
                if (http_debug())
                    std::fprintf(stderr,
                                 "[http] hedge %s offset=%lld size=%lld\n",
                                 is_hedge ? "launch" : "primary",
                                 static_cast<long long>(offset),
                                 static_cast<long long>(size));
                // Detached: the loser is aborted, not joined, so
                // a stalled connection cannot add its abort
                // latency (~1s progress-callback cadence) to the
                // tail. Captures are explicit by value: a [=]
                // capture here would re-capture launch's [&]
                // captures by reference and dangle into this
                // stack frame after fetch_chunk returns.
                std::thread(
                    [st, downloaded_sh, verified_sh, progress_mu_sh,
                     outer, expected, ctx, offset, size, abort_flag,
                     guard = std::move(guard)]() mutable {
                        // Nothing may escape a detached thread:
                        // an uncaught exception is terminate().
                        // Record a plain failure instead so the
                        // waiter can launch another racer / give
                        // up. The guard destructs after this
                        // try/catch on every path, decrementing
                        // hedge_inflight and waking slot waiters.
                        try {
                            std::string local_mem;
                            auto on_bytes =
                                [st, downloaded_sh, verified_sh,
                                 progress_mu_sh, outer,
                                 expected](std::int64_t upto) {
                                    if (!outer) return;
                                    std::lock_guard<std::mutex> pg(
                                        *progress_mu_sh);
                                    {
                                        std::lock_guard<std::mutex>
                                            lock(st->mu);
                                        if (st->decided ||
                                            upto <= st->counted)
                                            return;
                                        downloaded_sh->fetch_add(
                                            upto - st->counted);
                                        st->counted = upto;
                                    }
                                    std::int64_t vt =
                                        verified_sh->load();
                                    outer(downloaded_sh->load(),
                                          vt > 0 ? vt : expected);
                                };
                            ChunkResult r = fetch_chunk_attempts(
                                ctx, offset, size, nullptr,
                                &local_mem, abort_flag.get(),
                                outer ? std::function<void(
                                            std::int64_t)>(on_bytes)
                                      : nullptr,
                                size /* body_cap */);
                            // Lock order progress_mu -> st->mu
                            // (as on_bytes): setting decided
                            // under progress_mu guarantees no
                            // progress call after the winner is
                            // chosen, so a detached loser can
                            // never touch the caller's progress
                            // closure after download returns.
                            std::lock_guard<std::mutex> pg(
                                *progress_mu_sh);
                            std::lock_guard<std::mutex> lock(st->mu);
                            st->finished++;
                            if (r.ok && !st->have_result) {
                                st->have_result = true;
                                st->decided = true;
                                st->result = r;
                                st->mem = std::move(local_mem);
                                for (auto& a : st->aborts)
                                    if (a != abort_flag)
                                        a->store(true);
                            } else {
                                // Loser/failure bytes are dead
                                // weight; free them now rather
                                // than at thread exit.
                                local_mem.clear();
                                local_mem.shrink_to_fit();
                                if (!r.ok && !r.aborted &&
                                    !st->have_result)
                                    st->result = r;  // last failure
                            }
                            st->cv.notify_all();
                        } catch (...) {
                            try {
                                std::lock_guard<std::mutex> pg(
                                    *progress_mu_sh);
                                std::lock_guard<std::mutex> lock(
                                    st->mu);
                                st->finished++;
                                if (!st->have_result)
                                    st->result = ChunkResult{};
                                st->cv.notify_all();
                            } catch (...) {
                            }
                        }
                    })
                    .detach();
            } catch (...) {
                // Setup/thread creation failed: count this racer
                // as finished-failed so the waiter does not wait
                // for a thread that never started. (If launched
                // was not yet incremented, finished>launched is
                // still read as all-failed by the waiter.)
                try {
                    std::lock_guard<std::mutex> lock(st->mu);
                    st->finished++;
                    if (!st->have_result) st->result = ChunkResult{};
                    st->cv.notify_all();
                } catch (...) {
                }
            }
        };

        launch(false);
        auto next_hedge_at = t0 + delay;
        ChunkResult result;
        std::string winner_mem;
        int launched = 1;
        // Notify-driven wait, no polling: racers notify on
        // finish, request_cancel wakes every race through
        // hedge_coord, a hedge slot freeing in another race
        // wakes through HedgeInflightGuard, and workers wake
        // races when the tail phase may have started. The only
        // timed wake is the next hedge deadline itself.
        for (;;) {
            std::unique_lock<std::mutex> lock(st->mu);
            if (st->have_result) {
                result = st->result;
                winner_mem = std::move(st->mem);
                launched = st->launched;
                break;
            }
            if (cancel_flag->load()) {
                for (auto& a : st->aborts) a->store(true);
                if (st->finished >= st->launched) {
                    result = st->result;
                    result.aborted = true;
                    launched = st->launched;
                    break;
                }
                st->cv.wait(lock);  // racer finish notifies
                continue;
            }
            bool all_failed = st->finished >= st->launched;
            if (all_failed && st->launched >= hedge_racers) {
                result = st->result;
                launched = st->launched;
                break;
            }
            auto now = std::chrono::steady_clock::now();
            bool want_hedge =
                st->launched < hedge_racers && !failed.load() &&
                !range_ignored.load() &&
                (all_failed ||
                 (now >= next_hedge_at &&
                  (tail_phase() || now >= t0 + delay * 4)));
            if (want_hedge &&
                hedge_inflight_sh->load() < hedge_max) {
                lock.unlock();
                launch(true);
                next_hedge_at = now + delay;
                continue;
            }
            if (want_hedge || st->launched >= hedge_racers ||
                failed.load() || range_ignored.load()) {
                // Blocked on a hedge slot, out of racers, or
                // hedging no longer wanted: only a racer
                // finish / cancel / slot-free notify can change
                // anything, and all of those notify.
                st->cv.wait(lock);
            } else {
                // Waiting for the hedge deadline: next_hedge_at,
                // or t0+4*delay when past it but not yet in the
                // tail phase (a tail-phase notify wakes earlier).
                auto deadline = now < next_hedge_at
                                    ? next_hedge_at
                                    : t0 + delay * 4;
                st->cv.wait_until(lock, deadline);
            }
        }
        result.hedged = launched > 1;
        if (result.ok) {
            if (cfp) {
                // Winner-only write at the chunk offset.
                std::fflush(cfp);
                file_seek64(cfp, offset, SEEK_SET);
                if (!winner_mem.empty() &&
                    std::fwrite(winner_mem.data(), 1, winner_mem.size(),
                                cfp) != winner_mem.size()) {
                    result.ok = false;
                }
                std::fflush(cfp);
            } else if (mem) {
                *mem = std::move(winner_mem);
            }
            apply_result(result, offset);
            record_chunk_time(
                std::chrono::duration<double>(
                    std::chrono::steady_clock::now() - t0)
                    .count(),
                result.hedged);
        }
        return result;
    }

    // Queue one finished chunk for in-order delivery to the sink.
    void deliver(std::int64_t offset, std::string data) {
        std::unique_lock<std::mutex> lock(mu);
        // Backpressure on total buffered bytes: deliver queue +
        // assembler pending. Counting only the queue let a slow
        // head chunk accumulate the rest of the file in pending_.
        // The missing head chunk itself always passes: it drains
        // pending into the queue (a move, not growth, beyond its
        // own bytes), and blocking it when pending alone fills
        // the limit would deadlock (the sink has nothing to drain).
        cv.wait(lock, [&] {
            return sink_failed.load() || failed.load() ||
                   offset == assembler->delivered() ||
                   queued_bytes + assembler->pending_bytes() <
                       stream_buffer_limit;
        });
        if (sink_failed || failed) return;
        for (auto& piece : assembler->push(offset, std::move(data))) {
            queued_bytes += static_cast<std::int64_t>(piece.size());
            deliver_queue.push_back(std::move(piece));
        }
        cv.notify_all();
    }

    void start_deliver_thread() {
        if (!sink) return;
        deliver_thread = std::thread([this] {
            for (;;) {
                std::string piece;
                {
                    std::unique_lock<std::mutex> lock(mu);
                    cv.wait(lock, [&] {
                        return deliver_done || !deliver_queue.empty();
                    });
                    if (deliver_queue.empty()) return;
                    piece = std::move(deliver_queue.front());
                    deliver_queue.pop_front();
                    queued_bytes -=
                        static_cast<std::int64_t>(piece.size());
                    cv.notify_all();
                }
                bool sink_ok = false;
                try {
                    sink_ok = sink(piece.data(), piece.size());
                } catch (...) {
                    sink_ok = false;  // throwing sink = failed sink
                }
                if (!sink_ok) {
                    sink_failed = true;
                    request_cancel();
                    return;
                }
            }
        });
    }

    void finish_deliver_thread() {
        if (!deliver_thread.joinable()) return;
        {
            std::lock_guard<std::mutex> lock(mu);
            deliver_done = true;
            cv.notify_all();
        }
        deliver_thread.join();
    }

    // Fetch chunks covering [begin, end); end < 0 = unknown total,
    // speculative first wave then learn from Content-Range.
    void run_workers(std::int64_t begin, std::int64_t end) {
        std::atomic<std::int64_t> next_index{0};
        std::atomic<int> inflight{0};
        auto worker_impl = [&]() {
            std::FILE* cfp = nullptr;
            if (!path.empty()) {
                cfp = open_output_file(path, true);
                if (!cfp) {
                    failed = true;
                    request_cancel();  // wakes cv + hedge races
                    return;
                }
            }
            for (;;) {
                if (failed || sink_failed || range_ignored) break;
                std::int64_t i = next_index.fetch_add(1);
                // Claiming a chunk may start the tail phase;
                // wake hedge waiters to re-check tail_phase()
                // instead of sleeping to their 4x deadline.
                hedge_coord->notify_all();
                std::int64_t offset = begin + i * chunk;
                std::int64_t stop = end;
                if (stop < 0) {
                    // Unknown total: only the first `parallel`
                    // chunks are speculative; the rest wait until
                    // a Content-Range (or a short/416 chunk) tells
                    // us the size, or the wave drains.
                    std::unique_lock<std::mutex> lock(mu);
                    cv.wait(lock, [&] {
                        return failed.load() || sink_failed.load() ||
                               range_ignored.load() ||
                               verified_total->load() > 0 ||
                               i < parallel || inflight.load() == 0;
                    });
                    stop = verified_total->load();
                }
                if (failed || sink_failed || range_ignored) break;
                std::int64_t verified = verified_total->load();
                if (verified > 0 && (stop < 0 || verified < stop))
                    stop = verified;
                if (stop > 0 && offset >= stop) break;
                std::int64_t beyond = min_beyond_offset.load();
                if (beyond > 0 && offset >= beyond) break;
                std::int64_t size = chunk;
                if (stop > 0) size = std::min(chunk, stop - offset);
                inflight.fetch_add(1);
                std::string mem;
                auto tail_phase = [&]() {
                    std::int64_t stop_at = end;
                    std::int64_t vt = verified_total->load();
                    if (vt > 0 && (stop_at < 0 || vt < stop_at))
                        stop_at = vt;
                    return stop_at > 0 &&
                           begin + next_index.load() * chunk >= stop_at;
                };
                ChunkResult r = fetch_chunk(offset, size, cfp,
                                            sink ? &mem : nullptr,
                                            tail_phase);
                inflight.fetch_sub(1);
                if (r.total > 0) learn_total(r.total);
                if (r.range_ignored) {
                    range_ignored = true;
                    request_cancel();
                    if (sink && offset == 0 && !mem.empty())
                        deliver(0, std::move(mem));
                    std::lock_guard<std::mutex> lock(mu);
                    cv.notify_all();
                    break;
                }
                if (!r.ok) {
                    failed = true;
                    request_cancel();
                    std::lock_guard<std::mutex> lock(mu);
                    cv.notify_all();
                    break;
                }
                if (!r.beyond_eof) {
                    std::int64_t end_covered = offset + r.written;
                    std::int64_t cur = covered_end.load();
                    while (end_covered > cur &&
                           !covered_end.compare_exchange_weak(cur, end_covered)) {
                    }
                    if (r.written < size && verified_total->load() < 0 &&
                        r.status == 206)
                        learn_total(offset + r.written);
                    if (sink && !mem.empty()) deliver(offset, std::move(mem));
                }
                // Exact-multiple file with no Content-Range total:
                // a 416 at the first uncovered offset pins the size.
                beyond = min_beyond_offset.load();
                if (beyond > 0 && covered_end.load() >= beyond)
                    learn_total(beyond);
                {
                    std::lock_guard<std::mutex> lock(mu);
                    cv.notify_all();
                }
                // learn_total above may have started the tail
                // phase for a waiting race.
                hedge_coord->notify_all();
            }
            if (cfp) std::fclose(cfp);
        };
        // An exception escaping a worker thread is terminate();
        // turn it into a plain download failure + cancel.
        auto worker = [&]() {
            try {
                worker_impl();
            } catch (...) {
                failed = true;
                request_cancel();
            }
        };
        if (parallel <= 1) {
            worker();
        } else {
            std::vector<std::thread> threads;
            for (int i = 0; i < parallel; ++i) threads.emplace_back(worker);
            for (auto& t : threads) t.join();
        }
    }

    // Plain single GET (Range ignored / chunking disabled).
    std::optional<std::int64_t> plain_get() {
        if (!path.empty()) {
            std::FILE* fp = open_output_file(path, false);
            if (!fp) return std::nullopt;
            auto resp = raw_fetch(p, opts, fp, path, progress, jar.get());
            std::fclose(fp);
            if (!resp || resp->status >= 400) return std::nullopt;
            std::int64_t size = -1;
            if (std::FILE* in = std::fopen(path.c_str(), "rb")) {
                file_seek64(in, 0, SEEK_END);
                size = file_tell64(in);
                std::fclose(in);
            }
            return size >= 0 ? std::optional<std::int64_t>(size)
                             : std::nullopt;
        }
#ifdef YTDLP_POSIX
        // Stream: go through a temp file so redirects/retries keep
        // the file semantics, then feed the sink.
        std::string tmp = make_temp_file("stream");
        if (tmp.empty()) return std::nullopt;
        std::string saved_path = path;
        path = tmp;
        auto size = plain_get();
        path = saved_path;
        if (!size) {
            std::remove(tmp.c_str());
            return std::nullopt;
        }
        std::FILE* in = std::fopen(tmp.c_str(), "rb");
        if (!in) {
            std::remove(tmp.c_str());
            return std::nullopt;
        }
        char block[262144];
        size_t n;
        bool ok = true;
        while ((n = std::fread(block, 1, sizeof(block), in)) > 0) {
            if (!sink(block, n)) {
                ok = false;
                break;
            }
        }
        std::fclose(in);
        std::remove(tmp.c_str());
        return ok ? size : std::nullopt;
#else
        return std::nullopt;
#endif
    }

    std::optional<std::int64_t> run() {
#ifdef YTDLP_POSIX
        std::int64_t chunk_override = 0;
        bool chunking_off = false;
        if (const char* env = std::getenv("YTDLP_CPP_CHUNK_SIZE")) {
            chunk_override = std::atoll(env);
            chunking_off = chunk_override == 0;
        }
        int parallel_override = 0;
        if (const char* env = std::getenv("YTDLP_CPP_PARALLEL"))
            parallel_override = std::atoi(env);
        if (const char* env =
                std::getenv("YTDLP_CPP_STREAM_BUFFER_BYTES")) {
            stream_buffer_limit = std::atoll(env);
            if (stream_buffer_limit < (64 << 10))
                stream_buffer_limit = 64 << 10;
        }
        if (const char* env = std::getenv("YTDLP_CPP_HEDGE_MS"))
            hedge_ms = std::atol(env);
        if (const char* env = std::getenv("YTDLP_CPP_HEDGE_MAX")) {
            hedge_max = std::atoi(env);
            if (hedge_max < 0) hedge_max = 0;
            if (hedge_max > 16) hedge_max = 16;
        }
        if (const char* env = std::getenv("YTDLP_CPP_HEDGE_RACERS")) {
            hedge_racers = std::atoi(env);
            if (hedge_racers < 1) hedge_racers = 1;
            if (hedge_racers > 8) hedge_racers = 8;
        }
        bool has_range = false;
        for (const auto& [k, v] : p.headers) {
            (void)v;
            has_range |= lower(k) == "range";
        }
        if (chunking_off || has_range || !load_curl()) return plain_get();

        ParallelDownloadPlan plan = parallel_download_plan(
            expected_size, chunk_override, parallel_override);
        chunk = plan.chunk_size;
        parallel = plan.parallel;
        if (sink) assembler.emplace(chunk, expected_size);
        if (!path.empty()) {
            std::FILE* fp = open_output_file(path, false);
            if (!fp) return std::nullopt;
            if (expected_size > 0 &&
                ftruncate(fileno(fp), static_cast<off_t>(expected_size)) != 0) {
                std::fclose(fp);
                return std::nullopt;
            }
            std::fclose(fp);
        }
        start_deliver_thread();
        run_workers(0, expected_size);
        // A wrong-hint tail is fetched below; keep the delivery
        // thread alive across it, finish after the last pass.
        if (sink_failed) {
            finish_deliver_thread();
            return std::nullopt;
        }
        if (range_ignored) {
            if (sink) {
                finish_deliver_thread();
                std::lock_guard<std::mutex> lock(mu);
                if (!sink_failed && assembler->complete())
                    return assembler->delivered();
                // Partial bytes may already have reached the sink;
                // a plain-GET retry would duplicate them. Fail and
                // let the caller fall back to a fresh download.
                return std::nullopt;
            } else if (whole_file_bytes.load() > 0 &&
                       !wrote_beyond_zero.load()) {
                // Whole file landed at offset 0 untouched by
                // sibling chunks; just drop the pre-sized tail.
                if (std::FILE* fp = open_output_file(path, true)) {
                    int rc = ftruncate(
                        fileno(fp),
                        static_cast<off_t>(whole_file_bytes.load()));
                    std::fclose(fp);
                    if (rc == 0) return whole_file_bytes.load();
                }
            }
            downloaded->store(0);
            return plain_get();
        }
        if (failed) {
            finish_deliver_thread();
            return std::nullopt;
        }
        std::int64_t total = verified_total->load();
        if (total < 0 && min_beyond_offset.load() > 0)
            total = min_beyond_offset.load();
        // No Content-Range total ever arrived, but every chunk up
        // to the hint landed: the hint was the size.
        if (total < 0 && expected_size > 0 &&
            covered_end.load() >= expected_size)
            total = expected_size;
        if (total < 0) {
            finish_deliver_thread();
            return std::nullopt;
        }
        // Hint was smaller than the real file: fetch the tail the
        // first pass never claimed.
        if (covered_end.load() < total) {
            run_workers(covered_end.load(), total);
            if (failed || sink_failed) {
                finish_deliver_thread();
                return std::nullopt;
            }
            if (range_ignored) {
                finish_deliver_thread();
                return std::nullopt;  // see partial-sink note above
            }
        }
        if (sink) {
            finish_deliver_thread();
            std::lock_guard<std::mutex> lock(mu);
            if (sink_failed || !assembler->complete())
                return std::nullopt;
            if (progress) {
                std::lock_guard<std::mutex> lock(*progress_mu);
                progress(total, total);
            }
            return total;
        }
        if (std::FILE* fp = open_output_file(path, true)) {
            int rc = ftruncate(fileno(fp), static_cast<off_t>(total));
            std::fclose(fp);
            if (rc != 0) return std::nullopt;
        } else {
            return std::nullopt;
        }
        if (progress) {
            std::lock_guard<std::mutex> lock(*progress_mu);
            progress(total, total);
        }
        return total;
#else
        return plain_get();
#endif
    }
};

}  // namespace

std::optional<std::int64_t> HttpSession::download_file(
    const std::string& url,
    const std::map<std::string, std::string>& headers,
    const std::string& path, const DownloadProgress& progress,
    std::int64_t expected_size) {
    // Never write through a symlink at the destination: the
    // fopen("wb")/chunk-reopen paths below would truncate the
    // link target, which may be outside the download directory.
    // Callers that want overwrite semantics write a temp file
    // and rename it over the link instead (see cli.cpp).
    {
        std::error_code ec;
        if (std::filesystem::is_symlink(
                std::filesystem::symlink_status(path, ec)))
            return std::nullopt;
    }
    FetchRequest req;
    req.url = url;
    req.headers = headers;
    auto prepared = prepare(req, impl_->opts, impl_->jar.get());
    if (!prepared) return std::nullopt;  // bad scheme/headers: no file touched
    ChunkedDownload dl;
    dl.p = std::move(*prepared);
    dl.opts = impl_->opts;
    dl.opts.timeout_sec = 0;  // downloads may be long; connect timeout stays
    dl.opts.allow_http2 = false;  // media: HTTP/1.1 chunks (see HttpOptions)
    dl.jar = impl_->jar;
    dl.path = path;
    dl.progress = progress;
    dl.expected_size = expected_size;
    auto size = dl.run();
    if (!size) remove_partial_output(path);
    return size;
}

std::optional<std::int64_t> HttpSession::download_stream(
    const std::string& url,
    const std::map<std::string, std::string>& headers,
    const DownloadSink& sink, const DownloadProgress& progress,
    std::int64_t expected_size) {
    FetchRequest req;
    req.url = url;
    req.headers = headers;
    auto prepared = prepare(req, impl_->opts, impl_->jar.get());
    if (!prepared) return std::nullopt;
    ChunkedDownload dl;
    dl.p = std::move(*prepared);
    dl.opts = impl_->opts;
    dl.opts.timeout_sec = 0;
    dl.opts.allow_http2 = false;
    dl.jar = impl_->jar;
    dl.sink = sink;
    dl.progress = progress;
    dl.expected_size = expected_size;
    return dl.run();
}


WebpageFetcher make_http_fetcher(const HttpOptions& opts) {
    return HttpSession(opts).fetcher();
}

std::optional<std::int64_t> http_download_file(
    const std::string& url, const std::map<std::string, std::string>& headers,
    const std::string& path, const HttpOptions& opts,
    const DownloadProgress& progress, std::int64_t expected_size) {
    return HttpSession(opts).download_file(url, headers, path, progress,
                                           expected_size);
}

}  // namespace ytdlp
