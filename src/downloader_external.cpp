// External downloaders implementation (part 1: base + curl/axel/wget).
// Port of yt_dlp/downloader/external.py (593 lines).

#include "downloader_external.hpp"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <limits>
#include <random>
#include <sys/stat.h>
#ifndef _WIN32
#include <fcntl.h>
#include <unistd.h>
#else
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

#include "utils_misc.hpp"
#include "utils_networking.hpp"
#include "utils_str.hpp"
#include "utils_url.hpp"
#include "http_internal.hpp"

namespace ytdlp {
namespace fs = std::filesystem;

namespace {

std::vector<std::string>& operator+=(std::vector<std::string>& v,
                                     std::initializer_list<std::string> items) {
    v.insert(v.end(), items);
    return v;
}

// Header values are strings in practice; stringify anything else.
std::string header_value_str(const Value& v) {
    if (v.is_string()) return v.as_string();
    if (v.is_number()) {
        double d = v.as_number();
        if (d == (long long)d) return std::to_string((long long)d);
        return std::to_string(d);
    }
    return v.dump();
}

// CRLF injection guard: header names must be RFC 9110 tokens and
// values must not contain CR/LF/NUL (a value like "x\r\nCookie: y"
// would smuggle a second header into curl/wget/ffmpeg/... argv).
// The offending value is never echoed (it may be a credential).
// Shared with the in-process fetcher (utils_networking).
bool valid_header_name(const std::string& n) {
    return valid_http_header_name(n);
}
void check_header_value(const std::string& v) {
    if (!valid_http_header_value(v))
        throw DownloadError("Invalid http header value (CR/LF/NUL not allowed)");
}
// External downloaders only fetch http/https. Anything else
// (file:, ftp:, dict:, gopher:, a bare path, ...) is rejected at
// the entry point, before a command line is built; the URL itself
// is not echoed (it may carry credentials).
void require_http_url(const std::string& url) {
    if (!is_http_or_https_url(url))
        throw DownloadError("Unsupported URL scheme for external downloader "
                            "(only http/https)");
}
std::string header_arg(const std::string& name, const Value& value,
                       const std::string& sep = ": ") {
    if (!valid_header_name(name)) throw DownloadError("Invalid http header name");
    std::string v = header_value_str(value);
    check_header_value(v);
    return name + sep + v;
}
std::string header_arg_str(const std::string& name, const std::string& v,
                           const std::string& sep = ": ") {
    if (!valid_header_name(name)) throw DownloadError("Invalid http header name");
    check_header_value(v);
    return name + sep + v;
}
// External tools resend custom headers on every redirect and
// segment request, cross-origin included, with no scoping. A
// Referer therefore goes out in origin form only (its
// path/query may carry a token for the page origin); an
// unparseable Referer is dropped. nullopt = drop the header.
std::optional<std::string> header_arg_external(
    const std::string& name, const Value& value,
    const std::string& sep = ": ") {
    // Hop-by-hop/framing headers must not reach the tool either:
    // a foreign Host/Content-Length/Transfer-Encoding in
    // extractor-supplied http_headers would misroute or desync
    // the tool's own request framing.
    if (is_hop_by_hop_header_name(name)) return std::nullopt;
    // Internal proxy/control directives, never wire headers:
    // sending them would leak the proxy URL (credentials
    // included) to the origin server. clean_proxies() pops
    // Ytdl-Request-Proxy in the library layer, but nothing on
    // this path calls it (sec09; http_redirect drops the same
    // set in-process).
    {
        std::string lname = name;
        for (char& c : lname)
            c = static_cast<char>(
                std::tolower(static_cast<unsigned char>(c)));
        if (lname == "ytdl-request-proxy" ||
            lname == "ytdl-socks-proxy" ||
            lname == "youtubedl-no-compression")
            return std::nullopt;
    }
    if (is_referer_header_name(name)) {
        auto origin = referer_origin_only(header_value_str(value));
        if (!origin) return std::nullopt;
        return header_arg_str(name, *origin, sep);
    }
    return header_arg(name, value, sep);
}
// Build ffmpeg's CRLF-joined -cookies string (Set-Cookie syntax)
// without widening any cookie's scope.  ffmpeg matches the
// domain attribute by suffix, so on ffmpeg >= 9.1 (scoped):
//  - Secure cookies get "; secure" (otherwise ffmpeg would send
//    them over plain http on a redirect/segment request);
//  - host-only cookies omit the domain attribute entirely
//    (ffmpeg then binds them to the initial host; passing
//    domain=<host> would leak them to every subdomain, and for
//    a public-suffix host like github.io / co.uk to all
//    siblings);
//  - a domain cookie whose domain is itself a public suffix
//    (only reachable for the exact host, the jar filters the
//    rest) is likewise treated as host-only.
// Older ffmpeg ignores "secure" and treats a missing domain as
// unscoped (sent to every host), so the scoped form would widen
// host-only cookies from subdomains to all hosts and leak
// Secure cookies over http.  For those versions (and unknown
// ones) Secure cookies are withheld unless the input is
// restricted to https by protocol whitelist, and host-only
// cookies get their domain back -- widening only to that
// domain's subdomains, as before host-only support -- unless
// the domain is a public suffix or an IP literal, where
// domain= would reach all siblings (or x.127) and the cookie
// is withheld instead.  Suffix judgement is the jar's complete
// embedded PSL, shared via is_public_suffix_domain.
// Cookies whose name/value/path/domain contain ';', control
// characters or whitespace cannot be represented safely and
// are dropped instead of being mangled into extra attributes,
// as are expired cookies; a future expiry rides along as an
// Expires attribute so ffmpeg stops sending the cookie then.
bool cookie_name_ok(const std::string& n) {
    if (n.empty()) return false;
    for (unsigned char c : n) {
        if (std::isalnum(c)) continue;
        if (std::string("!#$%&'*+-.^_`|~").find((char)c) == std::string::npos)
            return false;
    }
    return true;
}
bool cookie_value_ok(const std::string& v) {
    for (unsigned char c : v) {
        if (c <= 0x20 || c == 0x7F || c == ';') return false;
    }
    return true;
}
bool cookie_path_ok(const std::string& p) {
    if (p.empty() || p[0] != '/') return false;
    for (unsigned char c : p) {
        if (c <= 0x20 || c == 0x7F || c == ';') return false;
    }
    return true;
}
bool cookie_domain_ok(const std::string& d) {
    if (d.empty() || d.front() == '.' || d.back() == '.') return false;
    bool label_start = true;
    for (unsigned char c : d) {
        if (c == '.') {
            if (label_start) return false;
            label_start = true;
        } else if (std::isalnum(c) || c == '_' ||
                   (c == '-' && !label_start)) {
            label_start = false;
        } else {
            return false;
        }
    }
    return !label_start;
}
// Epoch seconds -> RFC 1123 date ("Wed, 21 Oct 2015 07:28:00
// GMT") for the Expires attribute. Hand-rolled: strftime's
// weekday/month names are locale-dependent. nullopt for
// session cookies (no expiry, or the Netscape expires==0
// convention) and out-of-range years.
std::optional<std::string> format_cookie_expires(
    const std::optional<int64_t>& expires) {
    if (!expires || *expires <= 0) return std::nullopt;
    const int64_t days = *expires / 86400;
    const int64_t secs = *expires % 86400;
    // Civil from days (Howard Hinnant's algorithm).
    const int64_t z = days + 719468;
    const int64_t era = (z >= 0 ? z : z - 146096) / 146097;
    const int64_t doe = z - era * 146097;
    const int64_t yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    const int64_t doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    const int64_t mp = (5 * doy + 2) / 153;
    const int64_t day = doy - (153 * mp + 2) / 5 + 1;
    const int64_t month = mp + (mp < 10 ? 3 : -9);
    const int64_t year = yoe + era * 400 + (month <= 2 ? 1 : 0);
    if (year < 1970 || year > 9999) return std::nullopt;
    static const char* const kWeekdays[] = {"Sun", "Mon", "Tue", "Wed",
                                            "Thu", "Fri", "Sat"};
    static const char* const kMonths[] = {"Jan", "Feb", "Mar", "Apr",
                                          "May", "Jun", "Jul", "Aug",
                                          "Sep", "Oct", "Nov", "Dec"};
    // 1970-01-01 was a Thursday.
    const int weekday = (int)((days + 4) % 7);
    char buf[40];
    std::snprintf(buf, sizeof buf, "%s, %02d %s %04d %02d:%02d:%02d GMT",
                  kWeekdays[weekday], (int)day, kMonths[month - 1],
                  (int)year, (int)(secs / 3600), (int)(secs % 3600 / 60),
                  (int)(secs % 60));
    return std::string(buf);
}

FfmpegCookieString build_ffmpeg_cookies_impl(
    const std::vector<Cookie>& cookies, bool scoped,
    bool https_only_input) {
    FfmpegCookieString out;
    const int64_t now = (int64_t)std::time(nullptr);
    for (const Cookie& c : cookies) {
        std::string value = c.value.value_or("");
        std::string path = c.path.empty() ? "/" : c.path;
        std::string domain = c.domain;
        if (!domain.empty() && domain[0] == '.') domain.erase(0, 1);
        if (!domain.empty() && domain.back() == '.') domain.pop_back();
        for (auto& ch : domain) ch = (char)std::tolower((unsigned char)ch);
        if (!cookie_name_ok(c.name) || !cookie_value_ok(value) ||
            !cookie_path_ok(path) ||
            (!domain.empty() && !cookie_domain_ok(domain))) {
            ++out.dropped;
            ++out.dropped_unrepresentable;
            continue;
        }
        // Expired cookies are never handed over (expires==0 is
        // the session-cookie convention, not expiry at epoch).
        if (c.expires && *c.expires != 0 && *c.expires <= now) {
            ++out.dropped;
            ++out.dropped_expired;
            continue;
        }
        // Scope is host_only plus the bare domain (cookies.hpp):
        // domain_specified=false with host_only=false is a domain
        // cookie and must keep its domain, not narrow to
        // host-only. A public-suffix or IP domain is host-only
        // in effect whatever the producer claimed, judged by
        // the jar's complete PSL.
        const bool suffix_or_ip = domain.empty() ||
                                  is_public_suffix_domain(domain) ||
                                  is_ip_like_domain(domain);
        bool host_only = c.host_only || suffix_or_ip;
        if (!scoped) {
            // Old/unknown ffmpeg: "secure" is ignored and a
            // missing domain means every host (see above).
            if (c.secure && !https_only_input) {
                ++out.dropped;
                ++out.dropped_secure_unscoped;
                continue;
            }
            if (host_only && suffix_or_ip) {
                ++out.dropped;
                ++out.dropped_host_only_unscoped;
                continue;
            }
            if (c.secure) out.included_secure_unscoped = true;
        }
        out.str += c.name + "=" + value + "; path=" + path;
        if (!host_only || !scoped) out.str += "; domain=" + domain;
        if (auto expires = format_cookie_expires(c.expires))
            out.str += "; expires=" + *expires;
        if (scoped && c.secure) out.str += "; secure";
        out.str += ";\r\n";
    }
    return out;
}

// Allowlist方式の共通判定 (downloader_fragment.hpp): 安全と
// 分かるヘッダ以外は敏感扱い. X-Api-Key / X-Radiko-AuthToken 等の
// 資格情報ヘッダがリダイレクト・越境で漏れるのを防ぐ.
bool sensitive_header_name(const std::string& n) {
    return is_sensitive_http_header_name(n);
}

// With a size limit set, a caller-supplied Accept-Encoding must
// not re-enable compressed transfer behind the tool-specific
// "no gzip" flags below: the limit counts the file on disk,
// and a gzip body expands past it before any check runs.
// (httpie kept the caller's header and only added identity
// when none was set, which was exactly this bypass.)
bool strip_accept_encoding(const Value& params, const std::string& name) {
    if (!max_filesize_from_params(params)) return false;
    std::string n;
    for (unsigned char c : name) n += (char)std::tolower(c);
    return n == "accept-encoding";
}

std::uintmax_t file_size_or_zero(const std::string& path) {
    std::error_code ec;
    auto size = fs::file_size(path, ec);
    return ec ? 0 : size;
}

// Bytes the tool has put on disk for this download: the .part
// file plus every fragment file (aria2c/axel write fragments
// in parallel, so the sum is what fills the disk).
std::uintmax_t output_bytes_on_disk(const std::string& tmpfilename,
                                    const Value& info_dict) {
    std::uintmax_t total = file_size_or_zero(tmpfilename);
    if (const Value* frags = info_dict.find("fragments");
        frags && frags->is_array()) {
        for (size_t i = 0; i < frags->as_array().size(); ++i)
            total += file_size_or_zero(tmpfilename + "-Frag" +
                                       std::to_string(i));
    }
    return total;
}

// Output snapshot for cumulative accounting of one tool
// attempt: size plus a stamp (mtime, ctime, inode) of the
// .part file and each fragment file.  Growth alone cannot
// see a rewrite at the same size, and mtime alone cannot
// either -- a tool that restarts and resets the mtime to a
// fixed value rewrote 9999 bytes on every one of 11
// attempts while only the first was charged, then the
// fragments assembled as a "skipped" success.  Ctime moves
// on any write (and on the utime that resets mtime) and
// cannot be set from userland, and the inode catches
// replace-by-rename, so same-size rewrites are visible
// while a resume that makes no progress -- file untouched,
// stamp unchanged -- is not charged again.
struct OutputSnapshotEntry {
    std::uintmax_t size = 0;
    bool exists = false;
    std::string stamp;
    // File identity alone (dev:inode / volume:file-index):
    // a growth that also replaced the file is a rewrite of
    // the whole output, not a resume append.
    std::string identity;
    std::string path;
    // Hash of the whole file: a same-inode
    // truncate+rewrite that grows (600 -> 650, charged 50
    // while 1250 moved) changes bytes a resume append
    // would have kept. A prefix/tail sample left the
    // middle rewritable for a 1-byte growth charge.
    std::uint64_t prefix_hash = 0;
};
std::uint64_t hash_file_range(const std::string& path,
                              std::uintmax_t offset,
                              std::uintmax_t length) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return 0;
    in.seekg(static_cast<std::streamoff>(offset));
    std::uint64_t h = 1469598103934665603ull;
    char buf[65536];
    std::uintmax_t left = length;
    while (left > 0 && in) {
        std::streamsize want = static_cast<std::streamsize>(
            std::min<std::uintmax_t>(left, sizeof(buf)));
        in.read(buf, want);
        std::streamsize got = in.gcount();
        if (got <= 0) break;
        for (std::streamsize i = 0; i < got; ++i) {
            h ^= static_cast<unsigned char>(buf[i]);
            h *= 1099511628211ull;
        }
        left -= static_cast<std::uintmax_t>(got);
    }
    return left == 0 ? h : 0;
}
std::vector<OutputSnapshotEntry> output_snapshot(
    const std::string& tmpfilename, const Value& info_dict) {
    std::vector<std::string> paths = {tmpfilename};
    if (const Value* frags = info_dict.find("fragments");
        frags && frags->is_array()) {
        for (size_t i = 0; i < frags->as_array().size(); ++i)
            paths.push_back(tmpfilename + "-Frag" +
                            std::to_string(i));
    }
    std::vector<OutputSnapshotEntry> snap;
    for (const std::string& path : paths) {
        OutputSnapshotEntry entry;
        entry.size = file_size_or_zero(path);
        struct stat st {};
#ifdef _WIN32
        if (::stat(path.c_str(), &st) == 0) {
            entry.exists = true;
            entry.stamp = std::to_string((long long)st.st_mtime) +
                          "/" +
                          std::to_string((long long)st.st_ctime) +
                          "/" + std::to_string((long long)st.st_ino);
            // stat's ctime is the creation time here, not a
            // change time: use FILE_BASIC_INFO's ChangeTime
            // (moves on any write or timestamp reset, like
            // POSIX ctime) plus the file index.
            HANDLE h = CreateFileA(
                path.c_str(), FILE_READ_ATTRIBUTES,
                FILE_SHARE_READ | FILE_SHARE_WRITE |
                    FILE_SHARE_DELETE,
                nullptr, OPEN_EXISTING,
                FILE_FLAG_BACKUP_SEMANTICS, nullptr);
            if (h != INVALID_HANDLE_VALUE) {
                FILE_BASIC_INFO basic{};
                if (GetFileInformationByHandleEx(
                        h, FileBasicInfo, &basic, sizeof(basic)))
                    entry.stamp +=
                        "/" +
                        std::to_string(
                            (long long)basic.ChangeTime.QuadPart) +
                        "/" +
                        std::to_string(
                            (long long)basic.LastWriteTime.QuadPart);
                BY_HANDLE_FILE_INFORMATION info{};
                if (GetFileInformationByHandle(h, &info)) {
                    entry.identity =
                        std::to_string(
                            (unsigned long long)
                                info.dwVolumeSerialNumber) +
                        ":" +
                        std::to_string(
                            ((unsigned long long)info.nFileIndexHigh
                             << 32) |
                            info.nFileIndexLow);
                    entry.stamp += "/" + entry.identity;
                }
                CloseHandle(h);
            }
        }
#else
        if (::lstat(path.c_str(), &st) == 0) {
            entry.exists = true;
            entry.identity =
                std::to_string((unsigned long long)st.st_dev) + ":" +
                std::to_string((unsigned long long)st.st_ino);
#if defined(__APPLE__)
            const auto& mtim = st.st_mtimespec;
            const auto& ctim = st.st_ctimespec;
#else
            const auto& mtim = st.st_mtim;
            const auto& ctim = st.st_ctim;
#endif
            entry.stamp =
                std::to_string((long long)mtim.tv_sec) + "." +
                std::to_string((long long)mtim.tv_nsec) + "/" +
                std::to_string((long long)ctim.tv_sec) + "." +
                std::to_string((long long)ctim.tv_nsec) + "/" +
                entry.identity;
        }
#endif
        entry.path = path;
        if (entry.exists && entry.size > 0)
            entry.prefix_hash =
                hash_file_range(path, 0, entry.size);
        snap.push_back(std::move(entry));
    }
    return snap;
}
// New bytes one attempt must have produced, from
// its before/after snapshots: growth of files that only
// grew, plus the full after-size of files that shrank or
// were rewritten at the same size (alternating 9999/9998
// used to charge only the 1-byte regrowth).  A progressing
// resume (600 -> 650, stamp moved, size grew) charges
// only its 50 new bytes, so multi-failure resumes still
// complete inside the limit.
std::uintmax_t attempt_production(
    const std::vector<OutputSnapshotEntry>& before,
    const std::vector<OutputSnapshotEntry>& after) {
    std::uintmax_t target = 0;
    for (size_t i = 0; i < before.size() && i < after.size(); ++i) {
        const auto& b = before[i];
        const auto& a = after[i];
        if (!a.exists) continue;
        if (!b.exists) {
            target += a.size;
        } else if (a.size < b.size) {
            target += a.size;
        } else if (a.size == b.size) {
            if (a.size > 0 && a.stamp != b.stamp) target += a.size;
        } else if (!a.identity.empty() && !b.identity.empty() &&
                   a.identity != b.identity) {
            // Replaced by rename and grew: the tool rewrote
            // the whole file (600 -> 650 charged only the
            // 50-byte growth while 1250 bytes moved).
            target += a.size;
        } else if (b.size > 0 && a.stamp != b.stamp &&
                   hash_file_range(a.path, 0, b.size) !=
                       b.prefix_hash) {
            // Same inode, grew, but the bytes a resume
            // would have kept changed: a truncate+rewrite,
            // charged in full.
            target += a.size;
        } else {
            target += a.size - b.size;
        }
    }
    return target;
}

// lstat-style check for paths the external tool truncates
// directly (curl -o, ffmpeg -y, aria2 --out, ...): symlink /
// FIFO / device / socket / directory / hard link (nlink>1) are
// dangerous -- writing through them truncates a victim file or
// blocks on a FIFO.  True when the path exists and is dangerous.
bool path_is_dangerous(const std::string& path) {
    std::error_code ec;
    fs::file_status st = fs::symlink_status(path, ec);
    if (ec || st.type() == fs::file_type::not_found) return false;
    if (fs::is_symlink(st) || !fs::is_regular_file(st)) return true;
    std::error_code ec2;
    auto nlink = fs::hard_link_count(path, ec2);
    return !ec2 && nlink > 1;
}
// Remove a dangerous entry itself (unlink only; a symlink target
// / the other hard-link name is untouched).  Directories are
// never removed.  True when absent or a plain regular file.
bool remove_dangerous_entry(const std::string& path) {
    if (!path_is_dangerous(path)) return true;
    std::error_code ec;
    if (fs::is_directory(fs::symlink_status(path, ec))) return false;
    fs::remove(path, ec);
    return !ec && !path_is_dangerous(path);
}

bool has_sensitive_headers(const Value& info_dict) {
    const Value* headers = info_dict.find("http_headers");
    if (!headers || !headers->is_object()) return false;
    for (const auto& kv : headers->as_object())
        if (sensitive_header_name(kv.first)) return true;
    return false;
}

// http_headers split by credential class.  Plain (allowlisted)
// headers stay in argv; sensitive ones (Authorization, Cookie,
// X-Api-Key, anything unknown) go to a 0600 tool config file
// for curl/wget/aria2c, mirroring httpie's session file, so
// their values are not visible in ps / /proc/<pid>/cmdline.
struct PartitionedHeaders {
    std::vector<std::string> plain;      // "Name: value"
    std::vector<std::string> sensitive;  // "Name: value"
};
PartitionedHeaders partition_headers(const Value& params,
                                     const Value& info_dict) {
    PartitionedHeaders out;
    const Value* headers = info_dict.find("http_headers");
    if (!headers || !headers->is_object()) return out;
    for (const auto& kv : headers->as_object()) {
        if (strip_accept_encoding(params, kv.first)) continue;
        auto a = header_arg_external(kv.first, kv.second);
        if (!a) continue;
        if (sensitive_header_name(kv.first))
            out.sensitive.push_back(*a);
        else
            out.plain.push_back(*a);
    }
    return out;
}

// A proxy value carrying userinfo (user[:pass]@) is a
// credential and must not ride in argv either.
bool proxy_has_credentials(const std::string& proxy) {
    size_t scheme = proxy.find("://");
    size_t begin = scheme == std::string::npos ? 0 : scheme + 3;
    size_t end = proxy.find_first_of("/?#", begin);
    size_t at = proxy.rfind('@', end == std::string::npos
                                      ? proxy.size()
                                      : end);
    return at != std::string::npos && at > begin;
}

// One value destined for a line-based tool config file
// (wgetrc / aria2 conf: "key = value" / "key=value", value is
// the rest of the line).  CR/LF/NUL would inject a second
// config command (output_document, header, ...); leading or
// trailing whitespace would be trimmed by the parser and
// silently alter the credential.  Refuse instead of mangling
// or falling back to argv.  The value is never echoed.
void check_config_line_value(const std::string& v) {
    bool bad = v.empty() || v.front() == ' ' || v.front() == '\t' ||
               v.back() == ' ' || v.back() == '\t';
    for (unsigned char c : v)
        if (c == '\r' || c == '\n' || c == '\0') bad = true;
    if (bad)
        throw DownloadError(
            "credential value cannot be represented in an external "
            "downloader config file; use curl or the native "
            "downloader");
}
// curl -K quoting: double-quoted parameter, backslash escapes.
// Header values already had CR/LF/NUL rejected upstream.
std::string curl_config_quote(const std::string& v) {
    std::string out = "\"";
    for (char c : v) {
        if (c == '"' || c == '\\') out += '\\';
        out += c;
    }
    return out + "\"";
}
// scheme://user:pass@host -> scheme://user:***@host (also key=URL form).
std::string redact_url_password(std::string a) {
    size_t scheme = a.find("://");
    if (scheme == std::string::npos) return a;
    size_t auth_begin = scheme + 3;
    size_t auth_end = a.find_first_of("/?#", auth_begin);
    size_t at = a.rfind('@', auth_end == std::string::npos ? a.size() : auth_end);
    if (at == std::string::npos || at < auth_begin) return a;
    size_t colon = a.find(':', auth_begin);
    if (colon == std::string::npos || colon > at) return a;
    return a.substr(0, colon + 1) + "***" + a.substr(at);
}
// One argv element, redacted for debug logging.  prev is argv[i-1].
std::string redact_arg(const std::string& prev, const std::string& a) {
    if (prev == "-cookies" || prev == "-headers") return "***";
    // RTMP input options carry stream addressing that routinely
    // embeds tokens (playpath/tcUrl) or tickets (conn, refused
    // at build time but user configuration_args can still add
    // it): never log their values.
    if (prev == "-rtmp_conn" || prev == "-rtmp_tcurl" ||
        prev == "-rtmp_playpath" || prev == "-rtmp_swfverify" ||
        prev == "-rtmp_pageurl" || prev == "-rtmp_app")
        return "***";
    for (const char* opt : {"-rtmp_conn=", "-rtmp_tcurl=",
                            "-rtmp_playpath=", "-rtmp_swfverify=",
                            "-rtmp_pageurl=", "-rtmp_app="}) {
        std::string o = opt;
        if (a.rfind(o, 0) == 0) return o + "***";
    }
    if (prev == "--header" || prev == "-H") {
        size_t colon = a.find(':');
        if (colon != std::string::npos && sensitive_header_name(a.substr(0, colon)))
            return a.substr(0, colon + 1) + " ***";
        return a;
    }
    if (prev == "--proxy" || prev == "--all-proxy" || prev == "-U" || prev == "--user" ||
        prev == "--proxy-user" || prev == "--execute")
        return redact_url_password(a);
    // Joined / equals forms (user configuration_args can add
    // these even though make_cmd no longer generates them):
    // --header=Authorization: x, -HAuthorization: x,
    // --proxy=http://user:pass@host, --execute=http_proxy=...
    for (const char* opt : {"--header=", "-H"}) {
        std::string o = opt;
        if (a.rfind(o, 0) == 0 && a.size() > o.size()) {
            std::string rest = a.substr(o.size());
            size_t colon = rest.find(':');
            if (colon != std::string::npos &&
                sensitive_header_name(rest.substr(0, colon)))
                return o + rest.substr(0, colon + 1) + " ***";
            return a;
        }
    }
    for (const char* opt : {"--proxy=", "--all-proxy=", "--user=",
                            "--proxy-user=", "--execute="}) {
        std::string o = opt;
        if (a.rfind(o, 0) == 0)
            return o + redact_url_password(a.substr(o.size()));
    }
    // httpie item form: Cookie:value / Authorization:value
    size_t colon = a.find(':');
    if (colon != std::string::npos && colon > 0 &&
        sensitive_header_name(a.substr(0, colon)) && a.substr(colon, 3) != "://")
        return a.substr(0, colon + 1) + "***";
    return redact_url_password(a);
}

std::vector<std::string> split_char_local(const std::string& s, char c) {
    std::vector<std::string> out;
    size_t start = 0;
    while (true) {
        size_t pos = s.find(c, start);
        if (pos == std::string::npos) {
            out.push_back(s.substr(start));
            break;
        }
        out.push_back(s.substr(start, pos - start));
        start = pos + 1;
    }
    return out;
}

bool in_list(const std::string& s, const std::vector<std::string>& list) {
    return std::find(list.begin(), list.end(), s) != list.end();
}

std::string lower_str_local(std::string s) {
    for (auto& c : s) c = (char)std::tolower((unsigned char)c);
    return s;
}

std::string trim_local(const std::string& s) {
    size_t a = s.find_first_not_of(" \t\r\n");
    if (a == std::string::npos) return "";
    size_t b = s.find_last_not_of(" \t\r\n");
    return s.substr(a, b - a + 1);
}

// tempfile.NamedTemporaryFile(delete=False), but hardened:
// unpredictable name, O_EXCL (no symlink pre-planting) and mode
// 0600 regardless of umask -- the file holds session cookies.
std::string make_temp_private_file(const std::string& file_suffix) {
    fs::path dir = fs::temp_directory_path();
    std::random_device rd;
    for (int i = 0; i < 100; ++i) {
        char suffix[33];
        std::snprintf(suffix, sizeof suffix, "%016llx%016llx",
                      (unsigned long long)(((uint64_t)rd() << 32) | rd()),
                      (unsigned long long)(((uint64_t)rd() << 32) | rd()));
        fs::path p = dir / ("ytdlp_cookies_" + std::string(suffix) + file_suffix);
#ifndef _WIN32
        int fd = ::open(p.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
        if (fd >= 0) {
            // 0600 at open is still umask-masked (0777
            // leaves 0000, which neither the writer nor
            // ffmpeg can reopen): pin it on the inode.
            bool ok = ::fchmod(fd, 0600) == 0;
            if (::close(fd) != 0) ok = false;
            if (ok) return p.string();
            std::error_code rec;
            fs::remove(p, rec);
            break;
        }
        if (errno != EEXIST) break;
#else
        std::error_code ec;
        if (!fs::exists(p, ec)) {
            std::ofstream out(p, std::ios::binary | std::ios::trunc);
            if (out) {
                out.close();
                fs::permissions(p, fs::perms::owner_read | fs::perms::owner_write,
                                fs::perm_options::replace, ec);
                return p.string();
            }
        }
#endif
    }
    throw std::runtime_error("cannot create temporary cookies file");
}
std::string make_temp_cookies_file() { return make_temp_private_file(".cookies"); }

Fragment fragment_from_value(const Value& v, long long frag_index) {
    Fragment f;
    f.frag_index = frag_index;
    f.url = v.get_string("url");
    if (const Value* di = v.find("decrypt_info")) f.decrypt_info = *di;
    if (const Value* ms = v.find("media_sequence")) {
        f.media_sequence = (long long)ms->as_number();
    }
    if (const Value* idx = v.find("index")) f.index = (long long)idx->as_number();
    return f;
}

// Distro-revision suffix allowlist for the ffmpeg version gate.
// A denylist of pre-release spellings (rc/alpha/beta/...) is
// evaded by the next spelling (~exp1, ~snap20260101, ~svn123,
// +really9.0, -0ubuntu1~ppa1 all slipped past one), so only
// suffix shapes a distro actually puts on a release build are
// accepted; anything else is treated as a pre-release or
// snapshot and takes the unscoped cookie form. Accepted:
//   -1, -0ubuntu1, -1ubuntu2.3, -1.1, -2.fc42, -1.el9,
//   -1+deb13u1, -1~bpo13+1, -1+b1, -r1 (Alpine/Gentoo),
//   +deb13u1, ~deb12u1, ~bpo13+1, +dfsg-1, +orig-1, _p1,
//   _1 (Void revision), and the exact build-flavour tags of
//   the common static builds, -full_build /
//   -essentials_build (gyan.dev, optionally followed by
//   -www.gyan.dev) and -static (johnvansickle). Those tags
//   say how a release was built, not that it is a
//   pre-release, and rejecting them sent every Windows
//   full_build user down the unscoped path; they are exact
//   strings, so "9.1rc1-full_build" still fails on the rc1.
bool ffmpeg_distro_suffix_ok(const std::string& suffix) {
    std::string s;
    for (char c : suffix) s += (char)std::tolower((unsigned char)c);
    size_t i = 0;
    auto digits = [&] {
        size_t begin = i;
        while (i < s.size() && std::isdigit((unsigned char)s[i])) ++i;
        return i > begin;
    };
    auto word = [&](const char* w) {
        size_t n = std::char_traits<char>::length(w);
        if (s.compare(i, n, w) != 0) return false;
        i += n;
        return true;
    };
    auto chr = [&](char c) {
        if (i >= s.size() || s[i] != c) return false;
        ++i;
        return true;
    };
    // Standalone forms with no "-<revision>" part.
    if (s == "-full_build" || s == "-essentials_build" ||
        s == "-full_build-www.gyan.dev" ||
        s == "-essentials_build-www.gyan.dev" ||
        s == "-static")
        return true;
    if (s.rfind("_p", 0) == 0) {
        i = 2;
        return digits() && i == s.size();
    }
    if (chr('_'))  // Void package revision: "9.1_1"
        return digits() && i == s.size();
    if (s.rfind("-r", 0) == 0) {
        i = 2;
        return digits() && i == s.size();
    }
    if (chr('~') && word("bpo"))
        return digits() && chr('+') && digits() && i == s.size();
    i = 0;
    if ((chr('+') || chr('~')) && word("deb"))
        return digits() && chr('u') && digits() && i == s.size();
    i = 0;
    // Tarball repacks keep the release verdict, with an optional
    // "-<revision>" after them ("+dfsg-1").
    if (chr('+') && (word("dfsg") || word("orig"))) {
        (void)digits();
        if (i == s.size()) return true;
    } else {
        i = 0;
    }
    // "-<revision>": digits, then release-only tail pieces.
    if (!chr('-') || !digits()) return false;
    while (i < s.size()) {
        size_t before = i;
        if (chr('.')) {
            if (digits()) continue;
            if ((word("fc") || word("el") || word("rhel")) && digits())
                continue;
            return false;
        }
        if (word("ubuntu") || word("debian") || word("deb")) {
            if (!digits()) return false;
            if (chr('u') && !digits()) return false;
            continue;
        }
        if (chr('+') || chr('~')) {
            bool plus = s[before] == '+';
            if (word("deb")) {
                if (digits() && chr('u') && digits()) continue;
                return false;
            }
            if (!plus && word("bpo")) {
                if (digits() && chr('+') && digits()) continue;
                return false;
            }
            if (!plus && word("ubuntu")) {
                if (digits()) continue;
                return false;
            }
            if (plus && chr('b')) {  // binNMU: -1+b1
                if (digits()) continue;
                return false;
            }
            return false;
        }
        return false;
    }
    return true;
}

}  // namespace

bool ffmpeg_supports_scoped_cookies(
    const std::optional<std::string>& version,
    const std::optional<std::string>& lavf_runtime) {
    // Release versions only: "9.1", "9.1.1", "n9.1", "10.0",
    // "9.2-0ubuntu1", "7:9.1.1-1" (epoch) and the backported
    // point line "8.1.4"/"8.1.5" are scoped; "8.0"/"8.1.3"/
    // "9.0"/"9.0.3" (no verified backport), pre-releases
    // ("9.1rc1", "9.1-rc1", "9.1~rc1", "9.1+git..."), git
    // builds ("N-118000-g...") and anything unparseable are
    // not, so their cookies take the safe form.
    if (!version) return false;
    std::string v = *version;
    size_t i = 0;
    // Debian epoch prefix ("7:9.1.1-1").
    {
        size_t j = 0;
        while (j < v.size() && std::isdigit((unsigned char)v[j])) ++j;
        if (j > 0 && j < v.size() && v[j] == ':') i = j + 1;
    }
    if (i + 1 < v.size() && v[i] == 'n' &&
        std::isdigit((unsigned char)v[i + 1]))
        ++i;
    auto parse_number = [&](long long& out) {
        if (i >= v.size() || !std::isdigit((unsigned char)v[i]))
            return false;
        out = 0;
        while (i < v.size() && std::isdigit((unsigned char)v[i])) {
            if (out < 100000) out = out * 10 + (v[i] - '0');
            ++i;
        }
        return true;
    };
    long long major = 0, minor = 0, patch = 0;
    if (!parse_number(major)) return false;
    if (i >= v.size() || v[i] != '.') return false;
    ++i;
    if (!parse_number(minor)) return false;
    if (i < v.size() && v[i] == '.') {
        ++i;
        if (!parse_number(patch)) return false;
    }
    // Suffix: only a distro revision shape ("-0ubuntu1", "-1",
    // "+deb12u1", "~deb12u1") keeps the release verdict; every
    // other suffix -- pre-release spellings, snapshot stamps,
    // "+really<older>", a bare letter like "9.1rc1" -- does
    // not. Allowlist, not a denylist of known spellings.
    if (i < v.size() && !ffmpeg_distro_suffix_ok(v.substr(i)))
        return false;
    bool scoped = major > 9 || (major == 9 && minor >= 1) ||
                  (major == 8 && minor == 1 && patch >= 4);
    if (!scoped) return false;
    // Runtime check. The banner alone does not prove the
    // loaded libavformat carries the cookie fix -- a swapped
    // or downgraded library under a new banner must not
    // inherit the banner's verdict -- so the runtime version
    // is required, not optional: missing (no libavformat line
    // in the probe output, or the -bsfs probe failed and the
    // -version fallback had none either), empty and
    // unparseable runtimes all take the safe unscoped form.
    // The runtime must also be at least the banner's
    // generation (each ffmpeg major ships the next
    // libavformat major: 8.x -> 62, 9.x -> 63, 10.x -> 64)
    // and at least the release that first carried the fix
    // in its generation, compared as a full
    // (major, minor, micro) tuple: 62.12.104 for the 62
    // line, 63.16.100 for the 63 line. The micro is load-
    // bearing on the 62 line: 8.0 shipped 62.3.100 and the
    // whole 8.1.0-8.1.3 line shipped 62.12.100-62.12.103,
    // so a minor-only floor (62.3, or even 62.12) waved
    // every pre-fix 8.x runtime through; only 8.1.4's
    // 62.12.104 carries the backport. Likewise 9.0 shipped
    // 63.1.100 and 9.1 ships 63.16.100. The tuple floor is
    // what stops a same-generation downgrade -- 63.1.100
    // under a 9.1 banner, 62.12.103 under 8.1.4, or the
    // pre-fix 63.1.100 under an 8.1.4 banner -- which a
    // major-only check waved through. A generation newer
    // than 63 has no floor beyond its major: it branched
    // after the fix landed on both the 62 and 63 lines, so
    // it inherits the fix, and its minor numbering restarts
    // (10.0 will ship a low 64.x minor), so carrying the
    // 63.16 floor over would refuse the first release of
    // every future generation. That is the same trust the
    // banner check already extends to ffmpeg majors above
    // 9; the rt_major cap of 99 bounds it, and also bounds
    // the banner: a banner major of 46 or more would need
    // a runtime major over 99, so it can never pass,
    // whatever it claims.
    if (!lavf_runtime || lavf_runtime->empty()) return false;
    const std::string& rt = *lavf_runtime;
    size_t k = 0;
    auto rt_number = [&](long long& out) {
        if (k >= rt.size() ||
            !std::isdigit((unsigned char)rt[k]))
            return false;
        out = 0;
        while (k < rt.size() &&
               std::isdigit((unsigned char)rt[k])) {
            if (out < 100000) out = out * 10 + (rt[k] - '0');
            ++k;
        }
        return true;
    };
    long long rt_major = 0, rt_minor = 0, rt_micro = 0;
    if (!rt_number(rt_major)) return false;
    // Minor and micro are both part of the verdict, so
    // "63" and "63.16" (no micro to check against the
    // tuple floor -- 62.12 alone could be 8.1.0 or 8.1.4)
    // do not pass; they take the safe unscoped form.
    if (k >= rt.size() || rt[k] != '.') return false;
    ++k;
    if (!rt_number(rt_minor)) return false;
    if (k >= rt.size() || rt[k] != '.') return false;
    ++k;
    if (!rt_number(rt_micro)) return false;
    if (k != rt.size() || rt_major > 99 || rt_minor > 999 ||
        rt_micro > 999)
        return false;
    if (rt_major < major + 54) return false;
    // Tuple floor per generation (see above); generations
    // above 63 branched after the fix and have none.
    if (rt_major == 62 &&
        (rt_minor < 12 || (rt_minor == 12 && rt_micro < 104)))
        return false;
    if (rt_major == 63 &&
        (rt_minor < 16 || (rt_minor == 16 && rt_micro < 100)))
        return false;
    return true;
}

FfmpegCookieString build_ffmpeg_cookies(
    const std::vector<Cookie>& cookies, bool scoped,
    bool https_only_input) {
    return build_ffmpeg_cookies_impl(cookies, scoped, https_only_input);
}

ExternalFD::ExternalFD(YdlHooks hooks, Value params, UrlOpener urlopen, ProcessRunner runner,
                       std::shared_ptr<YoutubeDLCookieJar> cookiejar, std::string exe_name)
    : FragmentFD(std::move(hooks), std::move(params), std::move(urlopen)),
      runner_(runner ? std::move(runner) : default_process_runner()),
      cookiejar_(std::move(cookiejar)),
      exe_name_(std::move(exe_name)) {}

ExternalFD::~ExternalFD() {
    // RAII: never leave a session-cookie temp file behind, even when
    // make_cmd was called without real_download or an exception flew.
    for (const std::string& f : {cookies_tempfile_, session_tempfile_, config_tempfile_}) {
        if (!f.empty()) {
            std::error_code ec;
            fs::remove(f, ec);
        }
    }
}

std::string ExternalFD::get_basename() const { return "external"; }

std::vector<std::string> ExternalFD::supported_protocols() const {
    return {"http", "https"};
}

bool ExternalFD::available_for(const std::string& exe, const std::string& opt,
                               const ProcessRunner& runner) {
    if (!runner) return false;
    ProcessOptions opts;
    opts.max_output_bytes = 64 * 1024;
    opts.max_stderr_bytes = 64 * 1024;
    opts.timeout = std::chrono::seconds(30);  // availability probe
    ProcessResult r = runner({exe, opt}, opts);
    return r.returncode != -1;
}

bool ExternalFD::available() const {
    std::string path = check_executable(exe(), {available_opt()});
    if (path.empty()) return false;
    exe_path_ = path;
    return true;
}

bool ExternalFD::supports(const Value& info_dict) const {
    if (info_dict.get_bool("to_stdout") && !supported_features().to_stdout) return false;
    std::string protocol = info_dict.get_string("protocol");
    if (protocol.find('+') != std::string::npos && !supported_features().multiple_formats) {
        return false;
    }
    // traverse_obj(info_dict, ('hls_aes', ...), 'extra_param_to_segment_url',
    // 'extra_param_to_key_url'): any of these present.
    const Value* hls_aes = info_dict.find("hls_aes");
    if (hls_aes && hls_aes->truthy()) return false;
    const Value* eps = info_dict.find("extra_param_to_segment_url");
    if (eps && eps->truthy()) return false;
    const Value* epk = info_dict.find("extra_param_to_key_url");
    if (epk && epk->truthy()) return false;
    std::vector<std::string> protos = split_char_local(protocol, '+');
    std::vector<std::string> supported = supported_protocols();
    for (const auto& p : protos) {
        if (!in_list(p, supported)) return false;
    }
    return true;
}

bool ExternalFD::can_download(const Value& info_dict) const {
    return available() && supports(info_dict);
}

void ExternalFD::arm_size_watchdog(const std::string& tmpfilename,
                                   const Value& info_dict) {
    size_watchdog_ = nullptr;
    stdout_size_cap_ = false;
    watchdog_nopart_baseline_ = false;
    watchdog_initial_bytes_ = 0;
    auto limit = max_filesize_from_params(params_);
    if (!limit) {
        // No cap to arm, but the accounting state must not
        // carry a previous download's allowance/production
        // into this one (a charge-only budget seeded it in
        // begin_shared_budget; re-arming must not reset it).
        if (tmpfilename == "-") stdout_size_cap_ = true;
        if (!budget_applied_) {
            std::lock_guard<std::mutex> lock(budget_state_->mutex);
            reset_budget_state_locked();
            budget_state_->last_observed =
                tmpfilename == "-"
                    ? 0
                    : output_bytes_on_disk(tmpfilename, info_dict);
            budget_state_->peak = budget_state_->last_observed;
        }
        return;
    }
    if (budget_applied_) {
        // resolve_redirects shrank params["max_filesize"] by
        // the probe bytes it charged; shrink the cumulative
        // watchdog allowance to match (never widen it), or
        // retries could transfer the probe amount again
        // (up to 64 probes x 64 KiB = 4 MiB past the limit).
        long long cap =
            std::max(0LL, *limit - budget_resume_credit_);
        std::lock_guard<std::mutex> lock(budget_state_->mutex);
        if (budget_state_->allowance_set)
            budget_state_->allowance =
                std::min(budget_state_->allowance, cap);
    }
    if (tmpfilename == "-") {
        stdout_size_cap_ = true;  // cap captured stdout instead
        if (!budget_applied_) {
            std::lock_guard<std::mutex> lock(budget_state_->mutex);
            reset_budget_state_locked();
            budget_state_->allowance = *limit;
            budget_state_->allowance_set = true;
        }
        return;
    }
    // nopart writes the final name: remember a pre-existing
    // file's size so the watchdog does not kill the tool for
    // the old file it is about to truncate (and discard does
    // not delete that untouched file).  Growth past it, or any
    // other over-limit size, still kills.
    bool nopart = param_bool("nopart", false);
    std::uintmax_t initial = output_bytes_on_disk(tmpfilename, info_dict);
    watchdog_nopart_baseline_ = nopart;
    watchdog_initial_bytes_ = initial;
    if (!budget_applied_) {
        // No shared reservation: the plain limit is this
        // attempt's allowance for newly produced bytes, and
        // the existing output is its starting point (resume
        // bytes kept are charged through the peak at settle
        // when a budget is present; here they only must not
        // be re-counted as new production).  With a
        // reservation, begin_shared_budget already seeded
        // this state and re-arming must not reset it.
        std::lock_guard<std::mutex> lock(budget_state_->mutex);
        reset_budget_state_locked();
        budget_state_->last_observed = initial;
        budget_state_->peak = nopart ? 0 : initial;
        budget_state_->allowance = *limit;
        budget_state_->allowance_set = true;
    }
    // Capture by value: the watchdog may run on the runner's
    // own thread while this download is in flight.  Every
    // observed growth is added to the cumulative produced
    // count (a shrink -- the tool restarting -- re-arms it),
    // and the tool is killed past the file-size cap or past
    // the cumulative allowance, so internal retries that
    // rewrite just under the limit cannot transfer without
    // bound.  Output the tool later deletes (or that is
    // discarded for exceeding the limit) was still
    // transferred and still counts at settle.
    auto state = budget_state_;
    size_watchdog_ = [tmpfilename, info_dict, limit, nopart, initial,
                      state] {
        std::uintmax_t total = output_bytes_on_disk(tmpfilename, info_dict);
        if (!(nopart && total == initial)) {
            std::lock_guard<std::mutex> lock(state->mutex);
            if (total > state->last_observed)
                state->produced += total - state->last_observed;
            state->last_observed = total;
            if (total > state->peak) state->peak = total;
            if (state->allowance_set &&
                state->produced > (std::uintmax_t)state->allowance)
                return true;
        }
        if (total <= (std::uintmax_t)*limit) return false;
        return !(nopart && total == initial);
    };
}

void ExternalFD::apply_size_limits(ProcessOptions& opts) const {
    if (size_watchdog_) opts.watchdog = size_watchdog_;
    // Captured tool chatter is always capped: a tool (or a
    // grandchild holding the pipes) must not be able to grow
    // the capture buffers without bound in file mode either.
    const size_t kCaptureCap = 1u << 20;
    opts.max_output_bytes = kCaptureCap;
    opts.max_stderr_bytes = kCaptureCap;
    if (stdout_size_cap_) {
        if (auto limit = max_filesize_from_params(params_)) {
            // Stdout is the payload: cap it at the limit itself
            // and kill the tree the moment it is exceeded,
            // instead of draining/discarding to a truncated
            // "success".  Stderr keeps the chatter cap above.
            // At least 1 so a 0 limit still captures the
            // first payload byte for stdout_over_limit to
            // count; the runner's own 0 cap is literal zero,
            // not unlimited.
            opts.max_output_bytes =
                (std::uintmax_t)*limit >
                        std::numeric_limits<size_t>::max()
                    ? std::numeric_limits<size_t>::max()
                    : std::max<size_t>((size_t)*limit, 1);
            opts.kill_on_output_limit = true;
        }
    }
}

bool ExternalFD::stdout_over_limit(const ProcessResult& r) const {
    if (!stdout_size_cap_) return false;
    auto limit = max_filesize_from_params(params_);
    // The stdout payload counts against the shared budget
    // whether it fits or not, cumulative across attempts
    // (charge-only accounting included); a killed
    // over-limit payload counts at least limit+1, so
    // retrying it cannot refill the budget.
    {
        std::lock_guard<std::mutex> lock(budget_state_->mutex);
        std::uintmax_t payload = (std::uintmax_t)r.stdout_text.size();
        if (limit && r.output_limit_exceeded)
            payload = std::max(payload, (std::uintmax_t)*limit + 1);
        budget_state_->stdout_cumulative += payload;
    }
    if (!limit) return false;
    return r.output_limit_exceeded ||
           (std::uintmax_t)r.stdout_text.size() > (std::uintmax_t)*limit;
}

bool ExternalFD::output_over_limit(const std::string& tmpfilename,
                                   const Value& info_dict) const {
    auto limit = max_filesize_from_params(params_);
    if (!limit || tmpfilename == "-") return false;
    std::uintmax_t total = output_bytes_on_disk(tmpfilename, info_dict);
    if (total <= (std::uintmax_t)*limit) return false;
    // Untouched pre-existing final file under nopart (see
    // arm_size_watchdog): not the tool's output, do not
    // discard it.
    return !(watchdog_nopart_baseline_ &&
             total == watchdog_initial_bytes_);
}

bool ExternalFD::discard_over_limit(const std::string& tmpfilename,
                                    const Value& info_dict) {
    if (!output_over_limit(tmpfilename, info_dict)) return false;
    // Record the discarded size for the budget settle before
    // removing it: the transfer happened, so it is charged
    // even though nothing is left on disk.
    note_budget_output(output_bytes_on_disk(tmpfilename, info_dict));
    // Over-limit output is discarded whatever the exit code:
    // left behind, a .part resume file over the limit would be
    // renamed into place by a later run.
    try_remove(tmpfilename);
    if (download_budget_)
        download_budget_->clear_charged_resume(tmpfilename);
    if (const Value* frags = info_dict.find("fragments");
        frags && frags->is_array()) {
        for (size_t i = 0; i < frags->as_array().size(); ++i) {
            std::string frag_name =
                tmpfilename + "-Frag" + std::to_string(i);
            try_remove(frag_name);
            if (download_budget_)
                download_budget_->clear_charged_resume(frag_name);
        }
    }
    note_budget_output_removed();
    auto limit = max_filesize_from_params(params_);
    report_error("File is larger than max-filesize (" +
                 std::to_string(*limit) + " bytes). Aborting.");
    return true;
}

bool ExternalFD::begin_shared_budget(Value& saved_params, bool& active,
                                     const std::string& filename,
                                     const std::string& tmpfilename,
                                     const Value& info_dict) {
    active = false;
    if (budget_applied_ || !download_budget_) return true;
    auto limit = max_filesize_from_params(params_);
    // With a budget but no limit this runs charge-only:
    // credit is still taken and new bytes still charged at
    // end.  Returning early used to leave the credit
    // claimable after a no-limit download completed the
    // file (600 charged, 100 appended, committed still 600
    // and the 600 credit still on the .part path).
    std::optional<long long> reserved;
    if (limit) {
        // Reserve the remainder before the tool starts: a
        // parallel format sharing this budget waits for the
        // settle instead of also transferring up to the
        // full remainder.
        reserved = download_budget_->reserve_remaining(*limit);
        if (!reserved) {
            // Budget already spent: refuse before the tool
            // runs, leaving the partial output and its
            // resume credit untouched.
            report_error(
                "File is larger than max-filesize (" +
                std::to_string(download_budget_->total_bytes()) +
                " bytes >= " + std::to_string(*limit) +
                " bytes). Aborting.");
            return false;
        }
    }
    // Partial output an earlier attempt already charged is
    // credit: the tool may keep and complete it under a
    // file-size cap of reservation + credit, and only its
    // new production settles.  Judging the kept bytes
    // against the bare reservation aborted and discarded
    // every resume that had passed half the limit.
    std::uintmax_t existing =
        tmpfilename == "-" ? 0
                           : output_bytes_on_disk(tmpfilename, info_dict);
    long long credit = 0;
    if (existing > 0) {
        credit = download_budget_->take_charged_resume(
            tmpfilename, (long long)std::min<std::uintmax_t>(
                             existing, (std::uintmax_t)4e18));
        if (const Value* frags = info_dict.find("fragments");
            frags && frags->is_array()) {
            for (size_t i = 0; i < frags->as_array().size(); ++i) {
                std::string frag_name =
                    tmpfilename + "-Frag" + std::to_string(i);
                credit += download_budget_->take_charged_resume(
                    frag_name,
                    (long long)std::min<std::uintmax_t>(
                        file_size_or_zero(frag_name),
                        (std::uintmax_t)4e18));
            }
        }
        credit = std::min(
            {credit,
             (long long)std::min<std::uintmax_t>(existing,
                                                 (std::uintmax_t)4e18),
             download_budget_->committed_bytes()});
    }
    (void)filename;
    saved_params = params_;
    if (limit)
        params_.set("max_filesize",
                    Value((double)(*reserved + credit)));
    budget_reserved_ = reserved.value_or(0);
    budget_charge_only_ = !limit.has_value();
    budget_resume_credit_ = credit;
    {
        std::lock_guard<std::mutex> lock(budget_state_->mutex);
        reset_budget_state_locked();
        budget_state_->last_observed = existing;
        budget_state_->peak =
            param_bool("nopart", false) ? 0 : existing;
        if (limit) {
            budget_state_->allowance = *reserved;
            budget_state_->allowance_set = true;
        }
    }
    budget_applied_ = true;
    active = true;
    return true;
}

void ExternalFD::end_shared_budget(const Value& saved_params,
                                   const std::string& filename,
                                   const std::string& tmpfilename,
                                   const Value& info_dict, bool ok) {
    if (!budget_applied_) return;
    budget_applied_ = false;
    params_ = saved_params;
    if (!download_budget_) return;
    // Settle with this attempt's new bytes: cumulative
    // produced across internal retries, the output's growth
    // past the resume credit, or the cumulative stdout
    // payload, whichever is largest -- the finished file on
    // success, the .part/fragment bytes left behind on
    // failure, and discarded over-limit output included, so
    // a failed attempt must not refill the budget for the
    // next retry or format.  Resume bytes already charged
    // by an earlier attempt are not charged again.
    std::uintmax_t disk = 0;
    if (filename != "-") {
        disk = output_bytes_on_disk(tmpfilename, info_dict);
        if (ok) disk = std::max(disk, file_size_or_zero(filename));
    }
    std::uintmax_t produced, peak, stdout_cumulative;
    {
        std::lock_guard<std::mutex> lock(budget_state_->mutex);
        produced = budget_state_->produced;
        peak = budget_state_->peak;
        stdout_cumulative = budget_state_->stdout_cumulative;
    }
    peak = std::max(peak, disk);
    long long peak_new =
        peak > (std::uintmax_t)budget_resume_credit_
            ? (long long)std::min<std::uintmax_t>(
                  peak - (std::uintmax_t)budget_resume_credit_,
                  (std::uintmax_t)4e18)
            : 0;
    long long actual = std::max(
        {peak_new,
         (long long)std::min<std::uintmax_t>(produced,
                                             (std::uintmax_t)4e18),
         (long long)std::min<std::uintmax_t>(stdout_cumulative,
                                             (std::uintmax_t)4e18)});
    if (budget_charge_only_)
        download_budget_->charge(actual);
    else
        download_budget_->settle_reservation(budget_reserved_,
                                             actual);
    if (!ok && disk > 0 && filename != "-")
        download_budget_->note_charged_resume(
            tmpfilename,
            std::min((long long)std::min<std::uintmax_t>(
                         disk, (std::uintmax_t)4e18),
                     budget_resume_credit_ + actual));
    else
        download_budget_->clear_charged_resume(tmpfilename);
    // One claim for the leftover bytes, on the .part path
    // above: fragment files kept by keep_fragments (or left
    // by a failed assembly) must not carry a second claim
    // for bytes the assembled file already claims.
    if (const Value* frags = info_dict.find("fragments");
        frags && frags->is_array()) {
        for (size_t i = 0; i < frags->as_array().size(); ++i)
            download_budget_->clear_charged_resume(
                tmpfilename + "-Frag" + std::to_string(i));
    }
    budget_reserved_ = 0;
    budget_charge_only_ = false;
    budget_resume_credit_ = 0;
}

namespace {
// RAII for begin/end_shared_budget across the many return
// paths (and exceptions) of the download entry points.
struct ExternalBudgetGuard {
    ExternalFD* fd;
    std::string filename;
    std::string tmpfilename;
    Value info;
    Value saved;
    bool active = false;
    bool ok = false;
    bool exhausted = false;
    ExternalBudgetGuard(ExternalFD* fd_, std::string filename_,
                        std::string tmpfilename_, const Value& info_)
        : fd(fd_), filename(std::move(filename_)),
          tmpfilename(std::move(tmpfilename_)), info(info_) {
        exhausted =
            !fd->begin_shared_budget(saved, active, filename,
                                     tmpfilename, info);
    }
    ~ExternalBudgetGuard() {
        if (active)
            fd->end_shared_budget(saved, filename, tmpfilename, info,
                                  ok);
    }
};
}  // namespace


bool ExternalFD::resolve_redirects(Value& info_dict) {
    // Test seam: unit tests fake the tool runner and must
    // not probe example.com; production never sets this.
    if (const char* off =
            std::getenv("YTDLP_CPP_NO_REDIRECT_PROBE");
        off && *off && std::string(off) != "0")
        return true;
    auto limit = max_filesize_from_params(params_);
    if (!limit) return true;
    // Probe bytes come out of the reserved allowance,
    // not the resume credit already charged for the
    // .part on disk (hop 900 against credit 600 deleted
    // the part and committed 1500 against a 1000 limit).
    long long allowance = *limit - budget_resume_credit_;
    std::map<std::string, std::string> resolved_cache;
    int probes = 0;
    auto probe_deadline = std::chrono::steady_clock::now() +
                          std::chrono::seconds(30);
    auto lower = [](std::string v) {
        for (char& c : v) c = (char)std::tolower((unsigned char)c);
        return v;
    };
    std::function<bool(Value&)> resolve_one = [&](Value& fmt) {
        std::string url = fmt.get_string("url");
        std::string low = lower(url.substr(0, 8));
        if (low.rfind("http://", 0) != 0 &&
            low.rfind("https://", 0) != 0)
            return true;  // pipe/file/rtmp: not a redirect chain
        if (allowance <= 0) return false;
        auto cached = resolved_cache.find(url);
        if (cached != resolved_cache.end()) {
            fmt.set("url", Value(cached->second));
            return true;
        }
        ++probes;
        // No distinct-URL count cap: the 30s total deadline
        // (propagated into every hop) plus the byte allowance
        // bound the work; >64 fragments used to fail outright.
        if (std::chrono::steady_clock::now() > probe_deadline)
            return false;
        FetchRequest req;
        req.url = url;
        const Value* headers = fmt.find("http_headers");
        if (!headers) headers = info_dict.find("http_headers");
        if (headers && headers->is_object()) {
            for (const auto& kv : headers->as_object())
                if (kv.second.is_string())
                    req.headers[kv.first] = kv.second.as_string();
        }
        req.headers["Range"] = "bytes=0-0";
        HttpOptions opts;
        opts.retries = 0;
        opts.timeout_sec = 10;
        opts.connect_timeout_sec = 5;
        opts.deadline = probe_deadline;
        opts.cookie_jar = cookiejar_;
        // SessionJar so hop Set-Cookie is stored and jar
        // cookies are sent per hop (opts.cookie_jar alone
        // was never read by prepare/raw_fetch).
        http_detail::SessionJar jar(cookiejar_);
        auto prepared = http_detail::prepare(req, opts, &jar);
        if (!prepared) return false;
        // Retain at most 64 KiB in memory however large
        // the allowance: a Range-ignored 2 GiB body was
        // buffered whole. Overflow past the retain cap on
        // a 200/206 final is a resolved URL; the bytes
        // transferred are charged either way.
        auto resp = http_detail::raw_fetch(
            *prepared, opts, nullptr, "", nullptr, &jar,
            nullptr,
            /*body_cap=*/std::min<long long>(allowance, 65536),
            /*cumulative_cap=*/true);
        if (!resp) return false;
        std::int64_t charged = resp->downloaded_bytes > 0
                                   ? resp->downloaded_bytes
                                   : 0;
        if (download_budget_ && charged > 0)
            download_budget_->charge(
                static_cast<std::uintmax_t>(charged));
        allowance -= charged;
        // Fail-closed: only a 200/206 final response is a
        // resolved URL. A 403 after hops, an overflowed
        // Range-ignored body, or a network error must not
        // hand the tool an unresolved or error URL (the
        // hop bodies are charged above either way).
        if (resp->network_error ||
            (resp->status != 200 && resp->status != 206) ||
            resp->final_url.empty() || allowance < 0)
            return false;
        resolved_cache[url] = resp->final_url;
        if (resp->final_url != url) {
            // Credentials must not cross origins: the probe
            // strips them per hop, but the tool would
            // re-attach the original headers to the final
            // URL (Authorization/Cookie in argv to another
            // origin, https downgrade included).
            if (http_detail::url_origin(url) !=
                http_detail::url_origin(resp->final_url)) {
                for (Value* holder : {&fmt, &info_dict}) {
                    const Value* h = holder->find("http_headers");
                    if (!h || !h->is_object()) continue;
                    Value cleaned = Value::object({});
                    for (const auto& kv : h->as_object()) {
                        std::string name = lower(kv.first);
                        if (sensitive_header_name(kv.first))
                            continue;
                        if (name == "referer" ||
                            name == "referrer") {
                            auto origin =
                                http_detail::url_origin(
                                    resp->final_url);
                            cleaned.set(
                                kv.first,
                                Value(origin.scheme + "://" +
                                      origin.host + "/"));
                            continue;
                        }
                        cleaned.set(kv.first, kv.second);
                    }
                    holder->set("http_headers", cleaned);
                }
            }
            fmt.set("url", Value(resp->final_url));
        }
        return allowance > 0;
    };
    if (!resolve_one(info_dict)) return false;
    if (const Value* frags = info_dict.find("fragments");
        frags && frags->is_array()) {
        Value cleaned = Value::array({});
        for (const auto& frag : frags->as_array()) {
            Value f = frag;
            if (!resolve_one(f)) return false;
            cleaned.as_array().push_back(f);
        }
        info_dict.set("fragments", cleaned);
    }
    if (const Value* rf = info_dict.find("requested_formats");
        rf && rf->is_array()) {
        Value cleaned = Value::array({});
        for (const auto& fmt : rf->as_array()) {
            Value f = fmt;
            if (!resolve_one(f)) return false;
            cleaned.as_array().push_back(f);
        }
        info_dict.set("requested_formats", cleaned);
    }
    // The tool's allowance shrinks by what the probes
    // transferred, budget or no budget.
    params_.set("max_filesize",
                Value((double)(allowance +
                               budget_resume_credit_)));
    return allowance > 0;
}

bool ExternalFD::real_download(const std::string& filename, const Value& info_dict) {
    report_destination(filename);
    std::string tmpfilename = temp_name(filename);
    ExternalBudgetGuard budget_guard(this, filename, tmpfilename,
                                     info_dict);
    if (budget_guard.exhausted) return false;
    // The external tool writes tmpfilename directly (curl -o,
    // ffmpeg -y, ...): a pre-planted symlink/FIFO/device/hard
    // link at that predictable .part name would truncate its
    // target or block.  temp_name also returns the final name
    // itself when it exists and is not a regular file (or with
    // nopart), so this check covers the final name too.  Refuse
    // instead of deleting a possibly-legitimate .part resume file.
    if (tmpfilename != "-" && path_is_dangerous(tmpfilename)) {
        report_error("refusing to download through non-regular file: " +
                     tmpfilename);
        return false;
    }
    // Control/fragment names the tool creates next to tmpfilename:
    // remove dangerous pre-planted entries (aria2 control file,
    // fragment files, fragment URL list) before it writes them.
    if (tmpfilename != "-") {
        // .aria2 = aria2 control file, .st = axel state file.
        std::vector<std::string> side_names = {tmpfilename + ".aria2",
                                               tmpfilename + ".frag.urls",
                                               tmpfilename + ".st"};
        if (const Value* frags = info_dict.find("fragments");
            frags && frags->is_array()) {
            for (size_t i = 0; i < frags->as_array().size(); ++i) {
                std::string frag_name =
                    tmpfilename + "-Frag" + std::to_string(i);
                side_names.push_back(frag_name);
                side_names.push_back(frag_name + ".aria2");
                side_names.push_back(frag_name + ".st");
            }
        }
        for (const std::string& side : side_names) {
            if (!remove_dangerous_entry(side)) {
                report_error("refusing non-regular side file: " + side);
                return false;
            }
        }
    }
    for (std::string* f : {&cookies_tempfile_, &session_tempfile_, &config_tempfile_}) {
        if (!f->empty()) try_remove(*f);
        f->clear();
    }

    // A .part resume file already over the limit is discarded
    // up front instead of being resumed/renamed into place.
    if (tmpfilename != filename &&
        discard_over_limit(tmpfilename, info_dict))
        return false;
    arm_size_watchdog(tmpfilename, info_dict);
    auto start = std::chrono::steady_clock::now();
    int retval;
    try {
        retval = call_downloader(tmpfilename, info_dict);
    } catch (...) {
        for (std::string* f : {&cookies_tempfile_, &session_tempfile_, &config_tempfile_}) {
            if (!f->empty()) try_remove(*f);
            f->clear();
        }
        throw;
    }
    for (std::string* f : {&cookies_tempfile_, &session_tempfile_, &config_tempfile_}) {
        if (!f->empty()) try_remove(*f);
        f->clear();
    }

    if (retval == 0) {
        double elapsed =
            std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
        Value status = Value::object({
            {"filename", Value(filename)},
            {"status", Value("finished")},
            {"elapsed", Value(elapsed)},
        });
        if (filename != "-") {
            std::error_code ec;
            auto fsize = fs::file_size(tmpfilename, ec);
            if (ec) {
                report_error(get_basename() + " exited with code 0 but produced no file");
                return false;
            }
            // The tool may have replaced tmpfilename with a
            // symlink/FIFO/hard link, or produced more than
            // max_filesize (only curl had a native cap, and its
            // --max-filesize counted the compressed transfer):
            // verify the finished file before renaming it into
            // place, and discard it when over the limit.
            if (path_is_dangerous(tmpfilename)) {
                report_error("refusing non-regular downloaded file: " +
                             tmpfilename);
                return false;
            }
            if (auto max_filesize = max_filesize_from_params(params_);
                max_filesize &&
                fsize > (std::uintmax_t)*max_filesize) {
                note_budget_output(fsize);
                try_remove(tmpfilename);
                note_budget_output_removed();
                if (download_budget_)
                    download_budget_->clear_charged_resume(tmpfilename);
                report_error("File is larger than max-filesize (" +
                             std::to_string((unsigned long long)fsize) +
                             " bytes > " +
                             std::to_string(*max_filesize) +
                             " bytes). Aborting.");
                return false;
            }
            try_rename(tmpfilename, filename);
            // try_rename swallows failures (report only); verify.
            if (tmpfilename != filename && fs::exists(tmpfilename, ec)) {
                report_error("unable to rename downloaded file");
                return false;
            }
            status.set("downloaded_bytes", Value((double)fsize));
            status.set("total_bytes", Value((double)fsize));
        }
        hook_progress(status, info_dict);
        budget_guard.ok = true;
        return true;
    }
    hooks_.to_stderr("\n");
    // Non-zero exit does not exempt over-limit output: the
    // watchdog kill itself lands here, and a tool that filled
    // the disk then failed must not leave the .part behind.
    if (discard_over_limit(tmpfilename, info_dict)) return false;
    report_error(get_basename() + " exited with code " + std::to_string(retval));
    return false;
}

int ExternalFD::call_downloader(const std::string& tmpfilename, const Value& info_dict) {
    ExternalBudgetGuard budget_guard(this, tmpfilename, tmpfilename,
                                     info_dict);
    if (budget_guard.exhausted) return -1;
    require_http_url(info_dict.get_string("url"));
    if (const Value* frags = info_dict.find("fragments");
        frags && frags->is_array()) {
        for (const auto& frag : frags->as_array())
            require_http_url(frag.get_string("url"));
    }
    // Pre-planted symlink/FIFO/device/hard link at fragment or
    // control names must not be written through by the external
    // tool (it truncates whatever it opens): remove the entries
    // themselves first.  The tmp file itself is refused, not
    // removed, when dangerous (it may be a resume file).
    if (tmpfilename != "-" && path_is_dangerous(tmpfilename)) {
        report_error("refusing to download through non-regular file: " +
                     tmpfilename);
        return -1;
    }
    if (tmpfilename != "-") {
        // .aria2 = aria2 control file, .st = axel state file.
        std::vector<std::string> side_names = {tmpfilename + ".aria2",
                                               tmpfilename + ".frag.urls",
                                               tmpfilename + ".st"};
        if (const Value* frags = info_dict.find("fragments");
            frags && frags->is_array()) {
            for (size_t i = 0; i < frags->as_array().size(); ++i) {
                std::string frag_name =
                    tmpfilename + "-Frag" + std::to_string(i);
                side_names.push_back(frag_name);
                side_names.push_back(frag_name + ".aria2");
                side_names.push_back(frag_name + ".st");
            }
        }
        for (const std::string& side : side_names) {
            if (!remove_dangerous_entry(side)) {
                report_error("refusing non-regular side file: " + side);
                return -1;
            }
        }
    }
    Value resolved_info = info_dict;
    if (!resolve_redirects(resolved_info)) {
        report_error(
            "redirect resolution failed under max-filesize");
        return -1;
    }
    // Arm after resolution so the watchdog sees the
    // reduced allowance, not the pre-probe limit.
    arm_size_watchdog(tmpfilename, resolved_info);
    std::vector<std::string> cmd =
        make_cmd(tmpfilename, resolved_info);
    debug_cmd(cmd);

    const Value* fragments = info_dict.find("fragments");
    if (!fragments || !fragments->is_array()) {
        // Snapshot accounting, as in the fragment loop
        // below: a failed attempt that rewrote the same
        // 600 bytes (mtime reset, size unchanged) used to
        // settle 0 against its resume credit on every
        // retry, without bound.
        auto before = tmpfilename == "-"
                          ? std::vector<OutputSnapshotEntry>{}
                          : output_snapshot(tmpfilename, info_dict);
        std::uintmax_t produced_before = budget_produced();
        ProcessResult r = call_process(cmd, info_dict);
        if (r.returncode && !r.stderr_text.empty()) hooks_.to_stderr(r.stderr_text);
        if (tmpfilename != "-") {
            std::uintmax_t after_total =
                output_bytes_on_disk(tmpfilename, info_dict);
            // Success charges through the same snapshot
            // accounting as failure: a same-size rewrite
            // that ends in exit 0 used to settle only the
            // growth increment (zero), however often the
            // tool rewrote the file inside one attempt.
            note_budget_attempt(
                produced_before,
                attempt_production(
                    before,
                    output_snapshot(tmpfilename, info_dict)),
                after_total);
        }
        if (stdout_over_limit(r)) {
            auto limit = max_filesize_from_params(params_);
            report_error("File is larger than max-filesize (" +
                         std::to_string(limit ? *limit : 0) +
                         " bytes). Aborting.");
            return -1;
        }
        if (discard_over_limit(tmpfilename, info_dict)) return -1;
        if (budget_allowance_exceeded()) {
            report_error(
                "File is larger than max-filesize (cumulative "
                "output across retries). Aborting.");
            return -1;
        }
        if (!r.returncode && tmpfilename != "-") {
            if (path_is_dangerous(tmpfilename)) {
                report_error("refusing non-regular downloaded file: " +
                             tmpfilename);
                return -1;
            }
            std::error_code ec;
            auto fsize = fs::file_size(tmpfilename, ec);
            if (!ec) {
                if (auto max_filesize = max_filesize_from_params(params_);
                    max_filesize &&
                    fsize > (std::uintmax_t)*max_filesize) {
                    note_budget_output(fsize);
                    try_remove(tmpfilename);
                    note_budget_output_removed();
                    if (download_budget_)
                        download_budget_->clear_charged_resume(
                            tmpfilename);
                    report_error("File is larger than max-filesize (" +
                                 std::to_string((unsigned long long)fsize) +
                                 " bytes > " +
                                 std::to_string(*max_filesize) +
                                 " bytes). Aborting.");
                    return -1;
                }
            }
        }
        budget_guard.ok = r.returncode == 0;
        return r.returncode;
    }

    bool skip_unavailable = param_bool("skip_unavailable_fragments", true);
    int fragment_retries = sanitize_retry_count(
        param_number("fragment_retries", 10), 10000);
    RetryManager retry_manager(fragment_retries,
                               [&](const std::string& err, int attempt, int retries) {
                                   report_retry(err, attempt, retries, std::nullopt,
                                                !skip_unavailable);
                               });
    bool had_error = false;
    while (retry_manager.next()) {
        auto before = output_snapshot(tmpfilename, info_dict);
        std::uintmax_t produced_before = budget_produced();
        ProcessResult r = call_process(cmd, info_dict);
        std::uintmax_t after_total =
            output_bytes_on_disk(tmpfilename, info_dict);
        note_budget_attempt(
            produced_before,
            attempt_production(
                before, output_snapshot(tmpfilename, info_dict)),
            after_total);
        if (stdout_over_limit(r)) {
            auto limit = max_filesize_from_params(params_);
            report_error("File is larger than max-filesize (" +
                         std::to_string(limit ? *limit : 0) +
                         " bytes). Aborting.");
            return -1;
        }
        // Over the limit (watchdog kill included): discard and
        // stop.  Retrying would just refill the disk to the
        // limit again on every attempt.
        if (discard_over_limit(tmpfilename, info_dict)) return -1;
        // Cumulative production across retries past the
        // allowance: stop instead of letting each retry
        // re-transfer just under the limit (fragment_retries
        // can be large).  The partial output is kept; the
        // budget settle charges the cumulative bytes, so a
        // later retry under the same budget is refused up
        // front.
        if (budget_allowance_exceeded()) {
            report_error(
                "File is larger than max-filesize (cumulative "
                "output across retries). Aborting.");
            return -1;
        }
        if (!r.returncode) break;
        if (!r.stderr_text.empty()) hooks_.to_stderr(r.stderr_text);
        retry_manager.set_error("external downloader exited with code " +
                                std::to_string(r.returncode));
        had_error = true;
    }
    if (!skip_unavailable && had_error) {
        discard_over_limit(tmpfilename, info_dict);
        return -1;
    }
    // Fragment files together over the limit: discard before
    // assembly, whatever the tool's exit code was.
    if (discard_over_limit(tmpfilename, info_dict)) return -1;

    Decrypter decrypt_fragment = decrypter(info_dict);
    // The tool ran since the entry check: never truncate a
    // swapped-in symlink/FIFO/hard link as the assembly target.
    if (tmpfilename != "-" && path_is_dangerous(tmpfilename)) {
        report_error("refusing non-regular assembly file: " + tmpfilename);
        return -1;
    }
    OpenedFile dest_opened = sanitize_open(tmpfilename, "wb");
    if (!dest_opened.file) {
        report_error("Unable to open " + tmpfilename);
        return -1;
    }
    const auto& frag_list = fragments->as_array();
    auto max_filesize = max_filesize_from_params(params_);
    long long assembled_bytes = 0;
    auto discard_assembly = [&]() {
        note_budget_peak(std::max<std::uintmax_t>(
            output_bytes_on_disk(tmpfilename, info_dict),
            assembled_bytes > 0 ? (std::uintmax_t)assembled_bytes : 0));
        // Over-limit output is discarded, not left as a resume
        // file that a later run would rename into place.
        if (dest_opened.file) dest_opened.file->close();
        if (tmpfilename != "-") try_remove(tmpfilename);
        if (download_budget_)
            download_budget_->clear_charged_resume(tmpfilename);
        // keep_fragments does not preserve over-limit output:
        // leaving the fragments behind is exactly the disk
        // fill the limit exists to prevent.
        for (size_t i = 0; i < frag_list.size(); ++i) {
            std::string frag_name =
                tmpfilename + "-Frag" + std::to_string(i);
            try_remove(frag_name);
            if (download_budget_)
                download_budget_->clear_charged_resume(frag_name);
        }
        note_budget_output_removed();
    };
    for (size_t frag_index = 0; frag_index < frag_list.size(); ++frag_index) {
        std::string fragment_filename = tmpfilename + "-Frag" + std::to_string(frag_index);
        // A fragment that is (now) a symlink/FIFO/device/hard
        // link was swapped in after the download: never read
        // through it into the output.
        if (path_is_dangerous(fragment_filename)) {
            report_error("Refusing non-regular fragment file");
            return -1;
        }
        // Cumulative budget check before reading the fragment
        // into memory: fragments each under the limit must not
        // add up past it, and one huge fragment must not be
        // slurped whole before the limit is consulted.
        if (max_filesize) {
            std::error_code ec;
            auto frag_size = fs::file_size(fragment_filename, ec);
            if (!ec &&
                frag_size >
                    (std::uintmax_t)(*max_filesize - assembled_bytes)) {
                report_error("File is larger than max-filesize (" +
                             std::to_string(assembled_bytes) + "+" +
                             std::to_string((unsigned long long)frag_size) +
                             " bytes > " + std::to_string(*max_filesize) +
                             " bytes). Aborting.");
                discard_assembly();
                return -1;
            }
        }
        OpenedFile src_opened = sanitize_open(fragment_filename, "rb");
        if (!src_opened.file) {
            if (skip_unavailable && frag_index > 1) {
                report_skip_fragment((long long)frag_index, "fragment file missing");
                continue;
            }
            report_error("Unable to open fragment " + std::to_string(frag_index));
            return -1;
        }
        std::vector<uint8_t> data = src_opened.file->read_all();
        src_opened.file->close();
        Fragment frag = fragment_from_value(frag_list[frag_index], (long long)frag_index);
        std::optional<std::vector<uint8_t>> out =
            decrypt_fragment(frag, std::move(data));
        if (out) {
            // max_filesize applies to the assembled file, not to
            // each fragment on its own.
            assembled_bytes += (long long)out->size();
            if (max_filesize && assembled_bytes > *max_filesize) {
                report_error("File is larger than max-filesize (" +
                             std::to_string(assembled_bytes) + " bytes > " +
                             std::to_string(*max_filesize) +
                             " bytes). Aborting.");
                discard_assembly();
                return -1;
            }
            dest_opened.file->write(*out);
        }
        if (!param_bool("keep_fragments", false))
            try_remove(fragment_filename);
        // The claim moves to the assembled file even when
        // keep_fragments keeps the fragment file itself:
        // leaving one on each let the same paid bytes be
        // claimed twice.
        if (download_budget_)
            download_budget_->clear_charged_resume(
                fragment_filename);
    }
    dest_opened.file->close();
    try_remove(tmpfilename + ".frag.urls");
    budget_guard.ok = true;
    return 0;
}

ProcessResult ExternalFD::call_process(const std::vector<std::string>& cmd,
                                       const Value& info_dict) {
    (void)info_dict;
    ProcessOptions opts;
    opts.capture_stderr = capture_stderr_;
    apply_size_limits(opts);
    return runner_(cmd, opts);
}

std::string ExternalFD::write_cookies(const std::string& url) {
    if (!cookiejar_) return "";
    if (cookies_tempfile_.empty()) {
        cookies_tempfile_ = make_temp_cookies_file();
        to_screen("[download] Writing temporary cookies file to \"" + cookies_tempfile_ + "\"");
    }
    // Only the cookies that would be sent to this URL go into the
    // file: handing an external tool the whole jar would let a
    // redirect (or the tool itself) present other sites' cookies.
    // The user's own cookie file is never handed over either.
    // An empty URL scopes to nothing (get_cookies_for_url
    // returns no cookies for it), so the default is an empty
    // file rather than the whole jar.
    YoutubeDLCookieJar filtered;
    for (const auto& c : cookiejar_->get_cookies_for_url(url))
        filtered.set_cookie(c);
    std::optional<std::string> target = cookies_tempfile_;
    try {
        filtered.save(target, true, true);
    } catch (...) {
        if (!cookies_tempfile_.empty()) {
            std::error_code ec;
            fs::remove(cookies_tempfile_, ec);
            cookies_tempfile_.clear();
        }
        throw;
    }
    if (!cookies_tempfile_.empty()) {
        // save() truncates in place (mode preserved); re-assert 0600
        // in case anything widened it between create and write.
        std::error_code ec;
        fs::permissions(cookies_tempfile_,
                        fs::perms::owner_read | fs::perms::owner_write,
                        fs::perm_options::replace, ec);
    }
    return cookies_tempfile_;
}

std::vector<std::string> ExternalFD::option(const std::string& command_option,
                                            const std::string& param,
                                            const std::optional<std::string>& separator) const {
    return cli_option(params_, command_option, param, separator);
}

std::vector<std::string> ExternalFD::bool_option(
    const std::string& command_option, const std::string& param, const std::string& true_value,
    const std::string& false_value, const std::optional<std::string>& separator) const {
    return cli_bool_option(params_, command_option, param, true_value, false_value, separator);
}

std::vector<std::string> ExternalFD::valueless_option(const std::string& command_option,
                                                      const std::string& param,
                                                      const Value& expected_value) const {
    return cli_valueless_option(params_, command_option, param, expected_value);
}

std::vector<std::string> ExternalFD::configuration_args(
    const std::vector<std::string>& keys) const {
    // utils._configuration_args(basename, params['external_downloader_args'],
    // EXE_NAME, keys).
    std::string main_key = lower_str_local(get_basename());
    std::string exe = lower_str_local(exe_name());
    std::string root_key = main_key == exe ? exe : main_key + "+" + exe;
    std::vector<std::string> suffixes = keys.empty() ? std::vector<std::string>{""} : keys;
    std::vector<Value> ck;
    for (const auto& k : suffixes) ck.push_back(Value(root_key + k));
    bool use_compat = true;
    bool root_in = std::find(suffixes.begin(), suffixes.end(), "") != suffixes.end();
    if (root_in) {
        if (main_key != exe) {
            ck.push_back(Value::array({Value(main_key), Value(exe)}));
        }
        ck.push_back(Value("default"));
    } else {
        use_compat = false;
    }
    const Value* argdict = params_.find("external_downloader_args");
    Value ad = argdict ? *argdict : Value();
    return cli_configuration_args(ad, ck, {}, use_compat);
}

void ExternalFD::debug_cmd(const std::vector<std::string>& cmd) const {
    // Never log cookie / Authorization header values or proxy
    // passwords, even in --verbose debug output.
    std::vector<std::string> redacted;
    redacted.reserve(cmd.size());
    for (size_t i = 0; i < cmd.size(); ++i)
        redacted.push_back(redact_arg(i ? cmd[i - 1] : "", cmd[i]));
    write_debug("External downloader command line: " + args_to_str(redacted));
}

std::optional<std::string> ExternalFD::cookie_header(const std::string& url) const {
    if (!cookiejar_) return std::nullopt;
    return cookiejar_->get_cookie_header(url);
}

std::vector<Cookie> ExternalFD::cookies_for_url(const std::string& url) const {
    if (!cookiejar_) return {};
    return cookiejar_->get_cookies_for_url(url);
}

std::string ExternalFD::write_httpie_session(
    const std::vector<std::pair<std::string, std::string>>& headers) {
    if (session_tempfile_.empty())
        session_tempfile_ = make_temp_private_file(".session.json");
    Value::Object hdrs;
    for (const auto& [name, value] : headers) {
        check_header_value(value);
        hdrs.emplace_back(name, Value(value));
    }
    // Anonymous-session JSON: HTTPie loads "headers" from the file
    // given to --session-read-only=<path>. The Cookie header rides
    // as a plain header, exactly as it did in argv before.
    Value session = Value::object({
        {"headers", Value(std::move(hdrs))},
        {"cookies", Value::object({})},
    });
    std::ofstream out(session_tempfile_, std::ios::binary | std::ios::trunc);
    if (!out) throw DownloadError("cannot write temporary httpie session file");
    out << session.dump();
    out.close();
    if (!out) throw DownloadError("cannot write temporary httpie session file");
    std::error_code ec;
    fs::permissions(session_tempfile_,
                    fs::perms::owner_read | fs::perms::owner_write,
                    fs::perm_options::replace, ec);
    return session_tempfile_;
}

std::string ExternalFD::write_tool_config(const std::string& content) {
    if (config_tempfile_.empty())
        config_tempfile_ = make_temp_private_file(".config");
    std::ofstream out(config_tempfile_, std::ios::binary | std::ios::trunc);
    if (!out) throw DownloadError("cannot write temporary downloader config file");
    out << content;
    out.close();
    if (!out) throw DownloadError("cannot write temporary downloader config file");
    std::error_code ec;
    fs::permissions(config_tempfile_,
                    fs::perms::owner_read | fs::perms::owner_write,
                    fs::perm_options::replace, ec);
    return config_tempfile_;
}

void ExternalFD::warn_argv_credentials(const std::string& tool) const {
    if (argv_credential_warned_) return;
    argv_credential_warned_ = true;
    report_warning(tool +
                   " has no cookie/header file option, so cookies and "
                   "sensitive headers are passed in its command line, "
                   "visible to other local users; use curl/wget/aria2c "
                   "or the native downloader to avoid this");
}

// ---- CurlFD ----

const std::tuple<int, int> CurlFD::kMinVersionForStdinCookies = {7, 59};

CurlFD::CurlFD(YdlHooks hooks, Value params, UrlOpener urlopen, ProcessRunner runner,
               std::shared_ptr<YoutubeDLCookieJar> cookiejar)
    : ExternalFD(std::move(hooks), std::move(params), std::move(urlopen), std::move(runner),
                 std::move(cookiejar), "curl") {
    capture_stderr_ = false;  // curl writes the progress to stderr
}

bool CurlFD::available() const {
    std::string path = available_with_runner(runner_);
    if (path.empty()) return false;
    exe_path_ = path;
    return true;
}

std::string CurlFD::available_with_runner(const ProcessRunner& runner) const {
    std::string path = exe();
    ProcessOptions probe_opts;
    probe_opts.max_output_bytes = 64 * 1024;
    probe_opts.max_stderr_bytes = 64 * 1024;
    probe_opts.timeout = std::chrono::seconds(30);  // curl -V probe
    // -q first: a .curlrc must not add transfers/output to the probe.
    ProcessResult r = runner({path, "-q", "-V"}, probe_opts);
    if (r.returncode == -1) return "";
    // `curl 7.81.0 (x86_64-...) ...` -- version is the 2nd word.
    std::string out = r.stdout_text + r.stderr_text;
    std::vector<std::string> words;
    for (const auto& w : split_char_local(out, ' ')) {
        if (!w.empty()) words.push_back(w);
    }
    if (words.size() < 2) return "";
    auto vt = version_tuple(words[1], true);
    int major = vt.size() > 0 ? vt[0] : 0;
    int minor = vt.size() > 1 ? vt[1] : 0;
    curl_version_ = {major, minor};
    return path;
}

std::vector<std::string> CurlFD::make_cmd(const std::string& tmpfilename,
                                          const Value& info_dict) {
    require_http_url(info_dict.get_string("url"));
    // -q (must be the first argument) disables .curlrc, which
    // could otherwise add transfers or override -o; --globoff
    // stops a remote URL like /[1-9999] or /{a,b} from expanding
    // into many transfers resending headers/cookies and
    // overwriting the output (budget accounting sees one file).
    std::vector<std::string> cmd = {exe(), "-q", "--globoff", "--proto",
                                    "=http,https", "--proto-redir",
                                    "=http,https", "-o", tmpfilename};
    // With max_filesize set, do not request compressed transfer:
    // curl's --max-filesize bounds the compressed bytes, so a
    // gzip body could expand far past the limit on disk (the
    // post-download size check in real_download is the backstop).
    if (!max_filesize_from_params(params_)) cmd.push_back("--compressed");
    // curl resends custom headers (incl. Proxy-Authorization) on
    // redirect, even cross-origin. With sensitive headers present,
    // do not follow redirects at all; jar cookies are domain
    // scoped by curl itself, so they may still redirect.
    // Under a size limit, internal redirects are not
    // followed either: each hop body overwrites the output
    // at the same plateau, so snapshot/watchdog accounting
    // sees only the final file while 302x10 with 90k bodies
    // transferred ~900k against a 100k limit and succeeded.
    // Same tradeoff as sensitive headers above; a caller
    // under a limit must hand over the resolved URL.
    if (!has_sensitive_headers(info_dict) &&
        !max_filesize_from_params(params_))
        cmd.insert(cmd.begin() + 2, "--location");  // after -q

    if (curl_version_ >= kMinVersionForStdinCookies) {
        cmd += {"--cookie", "-"};
    } else if (fs::is_symlink("/dev/fd/0")) {
        cmd += {"--cookie", "/dev/fd/0"};
    } else {
        std::string cookies_file = write_cookies(info_dict.get_string("url"));
        if (cookies_file.find('=') != std::string::npos) {
            throw DownloadError(
                "curl version too old or temp directory contains `=`; please use another "
                "downloader or update curl");
        }
        cmd += {"--cookie", cookies_file};
    }

    // Sensitive headers and a credential-bearing proxy go in
    // a 0600 -K config file, never in argv.  Plain headers
    // stay as --header.
    PartitionedHeaders hdrs = partition_headers(params_, info_dict);
    for (const std::string& a : hdrs.plain) cmd += {"--header", a};
    std::vector<std::string> proxy = option("--proxy", "proxy");
    bool proxy_in_config =
        proxy.size() == 2 && proxy_has_credentials(proxy[1]);
    if (!hdrs.sensitive.empty() || proxy_in_config) {
        std::string content;
        for (const std::string& a : hdrs.sensitive)
            content += "header = " + curl_config_quote(a) + "\n";
        if (proxy_in_config) {
            check_header_value(proxy[1]);
            content += "proxy = " + curl_config_quote(proxy[1]) + "\n";
        }
        std::vector<std::string> cfg = {"--config",
                                        write_tool_config(content)};
        cmd.insert(cmd.begin() + 2, cfg.begin(), cfg.end());
    }

    auto cont = bool_option("--continue-at", "continuedl", "-", "0");
    cmd.insert(cmd.end(), cont.begin(), cont.end());
    auto silent = valueless_option("--silent", "noprogress");
    cmd.insert(cmd.end(), silent.begin(), silent.end());
    auto verbose = valueless_option("--verbose", "verbose");
    cmd.insert(cmd.end(), verbose.begin(), verbose.end());
    auto limit = option("--limit-rate", "ratelimit");
    cmd.insert(cmd.end(), limit.begin(), limit.end());
    std::vector<std::string> retry = option("--retry", "retries");
    if (retry.size() == 2) {
        if (retry[1] == "inf" || retry[1] == "infinite") retry[1] = "2147483647";
        // Numeric params: nan/-inf/negative/fractional/huge must
        // not reach curl as "nan"/"-5"/"2.9"/"1e+100".
        else if (const Value* rv = params_.find("retries");
                 rv && rv->is_number())
            retry[1] = std::to_string(sanitize_retry_count(
                rv->as_number(), std::numeric_limits<int>::max()));
        cmd.insert(cmd.end(), retry.begin(), retry.end());
    }
    if (auto max_filesize = max_filesize_from_params(params_))
        cmd += {"--max-filesize", std::to_string(*max_filesize)};
    auto iface = option("--interface", "source_address");
    cmd.insert(cmd.end(), iface.begin(), iface.end());
    if (!proxy_in_config)
        cmd.insert(cmd.end(), proxy.begin(), proxy.end());
    auto insecure = valueless_option("--insecure", "nocheckcertificate");
    cmd.insert(cmd.end(), insecure.begin(), insecure.end());
    auto conf = configuration_args();
    cmd.insert(cmd.end(), conf.begin(), conf.end());
    // An explicit empty proxy (--proxy "") forces direct:
    // --noproxy '*' so curl does not use http_proxy from the
    // env. No proxy key at all leaves curl's env lookup in
    // place, matching upstream / the internal fetcher.
    if (params_.find("proxy") &&
        params_.get_string("proxy").empty())
        cmd += {"--noproxy", "*"};
    if (max_filesize_from_params(params_)) {
        // Internal retries rewrite the output inside one
        // attempt, where snapshot accounting can charge at
        // most one full rewrite; under a size limit the
        // outer retry loop (charged per attempt) owns
        // retries instead. After configuration_args so a
        // configured --retry cannot re-enable it.
        cmd += {"--retry", "0"};
    }
    if (max_filesize_from_params(params_) ||
        !hdrs.sensitive.empty()) {
        // After configuration_args: a configured --location
        // must not re-enable redirect following while
        // sensitive headers would be resent cross-origin.
        cmd += {"--max-redirs", "0"};
    }
    cmd += {"--", info_dict.get_string("url")};
    return cmd;
}

ProcessResult CurlFD::call_process(const std::vector<std::string>& cmd, const Value& info_dict) {
    ProcessOptions opts;
    opts.capture_stderr = capture_stderr_;
    apply_size_limits(opts);
    if (curl_version_ >= kMinVersionForStdinCookies || fs::is_symlink("/dev/fd/0")) {
        if (cookiejar_) {
            YoutubeDLCookieJar filtered;
            for (const auto& c :
                 cookiejar_->get_cookies_for_url(info_dict.get_string("url")))
                filtered.set_cookie(c);
            opts.stdin_data = filtered.save_to_string(true, true);
        } else {
            opts.stdin_data = "";
        }
    }
    return runner_(cmd, opts);
}

// ---- AxelFD ----

std::vector<std::string> AxelFD::make_cmd(const std::string& tmpfilename,
                                          const Value& info_dict) {
    require_http_url(info_dict.get_string("url"));
    std::vector<std::string> cmd = {exe(), "-o", tmpfilename};
    bool argv_credentials = false;
    const Value* headers = info_dict.find("http_headers");
    if (headers && headers->is_object()) {
        for (const auto& kv : headers->as_object()) {
            if (strip_accept_encoding(params_, kv.first)) continue;
            argv_credentials |= sensitive_header_name(kv.first);
            if (auto a = header_arg_external(kv.first, kv.second))
                cmd += {"-H", *a};
        }
    }
    std::optional<std::string> ch = cookie_header(info_dict.get_string("url"));
    if (ch) {
        argv_credentials = true;
        cmd += {"-H", header_arg_str("Cookie", *ch)};
    }
    // axel resends -H headers on redirect; never follow one when
    // credentials ride along.
    if (ch || has_sensitive_headers(info_dict) ||
        max_filesize_from_params(params_))
        cmd += {"--max-redirect=0"};
    // axel only takes headers via -H argv (no file/stdin channel).
    if (argv_credentials) warn_argv_credentials("axel");
    auto conf = configuration_args();
    cmd.insert(cmd.end(), conf.begin(), conf.end());
    if (max_filesize_from_params(params_) || argv_credentials)
        cmd += {"--max-redirect=0"};  // see CurlFD
    cmd += {"--", info_dict.get_string("url")};
    return cmd;
}

// ---- WgetFD ----

std::vector<std::string> WgetFD::make_cmd(const std::string& tmpfilename,
                                          const Value& info_dict) {
    require_http_url(info_dict.get_string("url"));
    // No gzip decompression when a size limit is set (same
    // expansion-past-the-limit issue as curl --compressed).
    // --no-config: a .wgetrc must not add input files, output
    // targets or proxy/certificate settings (aria2c --no-conf).
    std::vector<std::string> cmd = {
        exe(), "--no-config", "-O", tmpfilename, "-nv",
        max_filesize_from_params(params_) ? "--compression=none"
                                          : "--compression=auto"};
    // wget resends --header on redirect and will follow http->ftp.
    // Restrict schemes, and do not follow redirects when sensitive
    // headers or jar cookies are present.
    if (has_sensitive_headers(info_dict) ||
        cookie_header(info_dict.get_string("url")) ||
        max_filesize_from_params(params_))
        cmd += {"--max-redirect=0"};
    cmd += {"--load-cookies", write_cookies(info_dict.get_string("url"))};
    // Sensitive headers and the proxy go in a 0600 wgetrc
    // (--config), never in argv: the old --execute
    // "http_proxy=<proxy>" form both exposed proxy
    // credentials in ps and let a proxy value containing a
    // newline inject further wgetrc commands.  Without a
    // config of our own, --no-config disables the ambient
    // ~/.wgetrc (same injection surface as ~/.curlrc).
    PartitionedHeaders hdrs = partition_headers(params_, info_dict);
    for (const std::string& a : hdrs.plain) cmd += {"--header", a};
    std::string proxy = params_.get_string("proxy");
    if (!hdrs.sensitive.empty() || !proxy.empty()) {
        std::string content;
        for (const std::string& a : hdrs.sensitive) {
            check_config_line_value(a);
            content += "header = " + a + "\n";
        }
        if (!proxy.empty()) {
            check_config_line_value(proxy);
            content += "http_proxy = " + proxy + "\n";
            content += "https_proxy = " + proxy + "\n";
        }
        cmd.insert(cmd.begin() + 1,
                   "--config=" + write_tool_config(content));
    } else {
        cmd.insert(cmd.begin() + 1, "--no-config");
    }
    auto limit = option("--limit-rate", "ratelimit");
    cmd.insert(cmd.end(), limit.begin(), limit.end());
    std::vector<std::string> retry = option("--tries", "retries");
    if (retry.size() == 2) {
        if (retry[1] == "inf" || retry[1] == "infinite") retry[1] = "0";
        else if (const Value* rv = params_.find("retries");
                 rv && rv->is_number())
            // wget --tries=0 means infinite, so a sanitized 0
            // (nan/negative/0 retries) must become 1 try.
            // (+inf, numeric or string, stringifies to "inf"
            // and keeps the infinite mapping above.)
            retry[1] = std::to_string(std::max(
                1, sanitize_retry_count(
                       rv->as_number(),
                       std::numeric_limits<int>::max())));
        cmd.insert(cmd.end(), retry.begin(), retry.end());
    }
    auto bind = option("--bind-address", "source_address");
    cmd.insert(cmd.end(), bind.begin(), bind.end());
    auto insecure = valueless_option("--no-check-certificate", "nocheckcertificate");
    cmd.insert(cmd.end(), insecure.begin(), insecure.end());
    auto conf = configuration_args();
    cmd.insert(cmd.end(), conf.begin(), conf.end());
    if (params_.get_string("proxy").empty())
        cmd += {"--no-proxy"};  // env proxy must not apply
    if (max_filesize_from_params(params_))
        cmd += {"--tries=1"};  // see CurlFD: outer loop retries
    if (max_filesize_from_params(params_) ||
        !hdrs.sensitive.empty() ||
        cookie_header(info_dict.get_string("url")))
        cmd += {"--max-redirect=0"};  // after conf: see CurlFD
    cmd += {"--", info_dict.get_string("url")};
    return cmd;
}

// ---- Aria2cFD ----

std::string Aria2cFD::aria2c_filename(const std::string& fn) {
    if (fs::path(fn).is_absolute()) return fn;
    return "." + std::string(1, fs::path::preferred_separator) + fn;
}

std::vector<std::string> Aria2cFD::make_cmd(const std::string& tmpfilename,
                                            const Value& info_dict) {
    require_http_url(info_dict.get_string("url"));
    std::vector<std::string> cmd = {exe(), "--no-conf", "--auto-save-interval=10",
                                    "--console-log-level=warn", "--summary-interval=0",
                                    "--download-result=hide",
                                    max_filesize_from_params(params_)
                                        ? "--http-accept-gzip=false"
                                        : "--http-accept-gzip=true",
                                    "--file-allocation=none", "-x16", "-j16", "-s16",
                                    "--min-split-size", "1M"};
    cmd += {"--load-cookies=" + write_cookies(info_dict.get_string("url"))};
    if (has_sensitive_headers(info_dict) ||
        cookie_header(info_dict.get_string("url")) ||
        max_filesize_from_params(params_))
        cmd += {"--max-redirect=0"};
    // Sensitive headers and a credential-bearing proxy go in
    // a 0600 --conf-path file (replacing --no-conf, so the
    // ambient aria2.conf stays disabled), never in argv.
    PartitionedHeaders hdrs = partition_headers(params_, info_dict);
    for (const std::string& a : hdrs.plain) cmd += {"--header", a};
    std::vector<std::string> proxy = option("--all-proxy", "proxy");
    bool proxy_in_config =
        proxy.size() == 2 && proxy_has_credentials(proxy[1]);
    if (!hdrs.sensitive.empty() || proxy_in_config) {
        std::string content;
        for (const std::string& a : hdrs.sensitive) {
            check_config_line_value(a);
            content += "header=" + a + "\n";
        }
        if (proxy_in_config) {
            check_config_line_value(proxy[1]);
            content += "all-proxy=" + proxy[1] + "\n";
        }
        // cmd[1] is --no-conf; our config replaces it.
        cmd[1] = "--conf-path=" + write_tool_config(content);
    }
    auto limit = option("--max-overall-download-limit", "ratelimit");
    cmd.insert(cmd.end(), limit.begin(), limit.end());
    auto iface = option("--interface", "source_address");
    cmd.insert(cmd.end(), iface.begin(), iface.end());
    if (!proxy_in_config)
        cmd.insert(cmd.end(), proxy.begin(), proxy.end());
    auto cert = bool_option("--check-certificate", "nocheckcertificate", "false", "true", "=");
    cmd.insert(cmd.end(), cert.begin(), cert.end());
    auto rtime = bool_option("--remote-time", "updatetime", "true", "false", "=");
    cmd.insert(cmd.end(), rtime.begin(), rtime.end());
    auto noprogress = bool_option("--show-console-readout", "noprogress", "false", "true", "=");
    cmd.insert(cmd.end(), noprogress.begin(), noprogress.end());
    auto cont = bool_option("--remove-control-file", "continuedl", "false", "true", "=");
    cmd.insert(cmd.end(), cont.begin(), cont.end());
    auto conf = configuration_args();
    cmd.insert(cmd.end(), conf.begin(), conf.end());
    if (max_filesize_from_params(params_))
        cmd += {"--max-tries=1"};  // see CurlFD
    if (max_filesize_from_params(params_) ||
        !hdrs.sensitive.empty() ||
        cookie_header(info_dict.get_string("url")))
        cmd += {"--max-redirect=0"};  // after conf: see CurlFD
    // Never follow torrent/metalink content (aria2 defaults to
    // following both, triggered by content-type alone): the
    // payload would write a torrent-named file set into the
    // download dir and seed, outside tmpfilename accounting.
    // After configuration_args so user conf cannot re-enable.
    cmd += {"--follow-torrent=false", "--follow-metalink=false"};
    if (params_.get_string("proxy").empty())
        cmd += {"--no-proxy=*"};  // env proxy must not apply
    cmd += {"--allow-overwrite=true"};
    cmd += {"--always-resume=false"};
    cmd += {"--auto-file-renaming=false"};
    cmd += {"--force-save=false"};

    std::string dn = fs::path(tmpfilename).parent_path().string();
    if (!dn.empty()) {
        cmd += {"--dir", aria2c_filename(dn) + fs::path::preferred_separator};
    }
    cmd += {"--out", aria2c_filename(fs::path(tmpfilename).filename().string()), "--",
            info_dict.get_string("url")};
    return cmd;
}

// ---- HttpieFD ----

std::vector<std::string> HttpieFD::make_cmd(const std::string& tmpfilename,
                                            const Value& info_dict) {
    require_http_url(info_dict.get_string("url"));
    // Sensitive headers (Cookie/Authorization/...) go in a 0600
    // session file (--session-read-only=<path>), never in argv.
    // Non-sensitive headers stay as request items.
    std::vector<std::pair<std::string, std::string>> sensitive;
    std::vector<std::string> items;
    const Value* headers = info_dict.find("http_headers");
    if (headers && headers->is_object()) {
        for (const auto& kv : headers->as_object()) {
            if (strip_accept_encoding(params_, kv.first)) continue;
            auto arg = header_arg_external(kv.first, kv.second, ":");
            if (!arg) continue;
            if (sensitive_header_name(kv.first)) {
                sensitive.emplace_back(kv.first, header_value_str(kv.second));
            } else {
                items.push_back(*arg);
            }
        }
    }
    std::optional<std::string> ch = cookie_header(info_dict.get_string("url"));
    if (ch) {
        (void)header_arg_str("Cookie", *ch, ":");  // CR/LF validation
        sensitive.emplace_back("Cookie", *ch);
    }
    // HTTPie decompresses gzip by default; with a size limit,
    // ask for identity encoding so the body cannot expand past
    // it.  A caller-supplied Accept-Encoding is stripped above
    // (strip_accept_encoding), never honoured under a limit.
    if (max_filesize_from_params(params_))
        items.push_back("Accept-Encoding:identity");
    std::vector<std::string> cmd = {exe(), "--download", "--output", tmpfilename};
    if (!sensitive.empty() || max_filesize_from_params(params_))
        cmd.push_back("--max-redirects=0");  // see CurlFD
    if (!sensitive.empty())
        cmd.push_back("--session-read-only=" + write_httpie_session(sensitive));
    // '--' so a URL starting with '-' is never parsed as an option;
    // header items after it stay positional for httpie.
    cmd += {"--", info_dict.get_string("url")};
    cmd.insert(cmd.end(), items.begin(), items.end());
    return cmd;
}

// ---- FFmpegFD ----

namespace {

// PpYdl view over an ExternalFD's hooks/params (for FFmpegPostProcessor).
PpYdl make_pp_ydl(const YdlHooks& hooks, const Value& params) {
    PpYdl ydl;
    ydl.to_screen = hooks.to_screen;
    ydl.report_warning = hooks.report_warning;
    ydl.write_debug = [hooks](const std::string& s) { hooks.write_debug(s, false); };
    ydl.params = params;
    return ydl;
}

std::string num_str(double d) {
    if (d == (long long)d) return std::to_string((long long)d);
    char buf[32];
    std::snprintf(buf, sizeof buf, "%g", d);
    return buf;
}

// traverse_obj(info, ('downloader_options', 'ffmpeg_args', ...)):
// the list of ffmpeg_args strings, or empty.
// downloader_options.ffmpeg_args is extractor-controlled. Only a
// small allowlist of input options may pass; anything that could
// add an input (-i), an output, widen protocols, or set headers /
// cookies is dropped. Values must be plain tokens.
// A filtergraph from extractor metadata may only chain plain
// transform filters with expression arguments. Anything that can
// open files (movie/amovie/subtitles/drawtext/lut/...), use
// stream labels, or quote its way out is refused whole.
bool safe_filtergraph(const std::string& v) {
    static const char* const kFilters[] = {
        "crop", "scale", "pad", "setsar", "setdar", "fps", "format",
        "transpose", "hflip", "vflip", "eq", "unsharp", "boxblur",
        "gblur", "hue", "curves", "negate", "rotate", "delogo",
        "volume", "aresample", "aformat", "channelmap", "pan",
        "loudnorm", "dynaudnorm", "atempo", "asetrate", "highpass",
        "lowpass", "equalizer", "acompressor", "alimiter",
    };
    if (v.empty() || v.size() > 1024) return false;
    for (unsigned char c : v) {
        if (!(std::isalnum(c) || c == '_' || c == '.' || c == ',' ||
              c == ':' || c == '=' || c == '(' || c == ')' ||
              c == '+' || c == '-' || c == '*' || c == '/' ||
              c == '%' || c == ' '))
            return false;
    }
    size_t pos = 0;
    while (pos <= v.size()) {
        size_t comma = v.find(',', pos);
        std::string part = v.substr(pos, comma - pos);
        size_t eq = part.find('=');
        std::string name = part.substr(0, eq);
        bool ok = false;
        for (const char* f : kFilters)
            if (name == f) ok = true;
        if (!ok) return false;
        if (comma == std::string::npos) break;
        pos = comma + 1;
        if (pos >= v.size()) return false;
    }
    return true;
}

// An image-sequence pattern ("%03d"; "%%" is a literal percent)
// in a remote input URL: ffmpeg's image2 demuxer expands it to
// the sibling sequence over http (probing frame000, frame001,
// ...), fetching URLs that were never the chosen format and
// resending -headers/-cookies to each. Local inputs already
// refuse patterns (real_run_ffmpeg); refuse them here too.
bool has_image2_pattern_url(const std::string& url) {
    for (size_t k = 0; k < url.size(); ++k) {
        if (url[k] != '%') continue;
        if (k + 1 < url.size() && url[k + 1] == '%') { ++k; continue; }
        size_t j = k + 1;
        while (j < url.size() && std::isdigit((unsigned char)url[j])) ++j;
        if (j < url.size() && url[j] == 'd') return true;
    }
    return false;
}

std::vector<std::string> sanitize_ffmpeg_args(
    const std::vector<std::string>& args, bool output) {
    // Arity table: every allowlisted option and how many values
    // it takes.  A dangling option (missing value, or the next
    // token is another option) is dropped whole -- emitting it
    // would make ffmpeg consume the following real argument
    // (e.g. -protocol_whitelist) as its value.
    struct OptArity {
        const char* name;
        int arity;
    };
    static const OptArity kInput[] = {
        {"-live_start_index", 1}, {"-seekable", 1}, {"-http_seekable", 1},
        {"-reconnect", 1}, {"-reconnect_streamed", 1},
        {"-reconnect_delay_max", 1}, {"-reconnect_at_eof", 1},
        {"-reconnect_on_network_error", 1},
        {"-reconnect_on_http_error", 1}, {"-rw_timeout", 1},
        {"-timeout", 1}, {"-listen_timeout", 1},
        {"-multiple_requests", 1}, {"-icy", 1}, {"-seek_timestamp", 1},
        {"-start_at_zero", 1}, {"-use_wallclock_as_timestamps", 1},
        // Input-side seek (francetv/radiko downloader_options):
        // dropping it silently changed the download's meaning.
        {"-ss", 1},
    };
    static const OptArity kOutput[] = {
        {"-f", 1}, {"-c", 1}, {"-c:v", 1}, {"-c:a", 1}, {"-c:s", 1},
        {"-codec", 1}, {"-vcodec", 1}, {"-acodec", 1}, {"-scodec", 1},
        {"-map", 1}, {"-movflags", 1}, {"-bsf:a", 1}, {"-bsf:v", 1},
        {"-avoid_negative_ts", 1}, {"-max_muxing_queue_size", 1},
        {"-shortest", 0}, {"-t", 1}, {"-ss", 1}, {"-to", 1},
        // Filters: validated by safe_filtergraph() below. Without
        // this, an extractor's "-vf crop=... -c:v libx264" lost
        // the crop but kept the re-encode.
        {"-vf", 1}, {"-af", 1}, {"-filter:v", 1}, {"-filter:a", 1},
    };
    auto lookup = [&](const std::string& a) -> int {
        const OptArity* table = output ? kOutput : kInput;
        size_t n = output ? sizeof(kOutput) / sizeof(kOutput[0])
                          : sizeof(kInput) / sizeof(kInput[0]);
        for (size_t t = 0; t < n; ++t)
            if (a == table[t].name) return table[t].arity;
        // -c:<stream> / -bsf:<stream> forms (one value).
        if (output && (a.rfind("-c:", 0) == 0 || a.rfind("-bsf:", 0) == 0) &&
            a.find_first_of(" \t\r\n") == std::string::npos)
            return 1;
        return -1;
    };
    auto value_ok = [&](const std::string& opt, const std::string& v) {
        if (v.empty()) return false;
        // No whitespace/control characters in any value, and no
        // URL-ish payload for input options (they take numbers).
        for (unsigned char c : v)
            if (c <= 0x20 || c == 0x7F) return false;
        if (!output && v.find("://") != std::string::npos) return false;
        if (opt == "-f") return ffmpeg_muxer_allowed(v);
        if (opt == "-vf" || opt == "-af" || opt == "-filter:v" ||
            opt == "-filter:a")
            return safe_filtergraph(v);
        return true;
    };
    auto looks_like_value = [](const std::string& v) {
        // A value token: not option-like, except negative numbers
        // / negative stream maps ("-0:v").
        if (v.empty() || v[0] != '-') return true;
        return v.size() > 1 && std::isdigit((unsigned char)v[1]);
    };
    std::vector<std::string> out;
    for (size_t i = 0; i < args.size();) {
        const std::string& a = args[i];
        int arity = lookup(a);
        if (arity < 0) {
            // Unknown option/positional: skip it and, if the next
            // token looks like its value, that too.
            ++i;
            if (i < args.size() && looks_like_value(args[i]) &&
                !args[i].empty() && args[i][0] != '-')
                ++i;
            continue;
        }
        if (arity == 0) {
            out.push_back(a);
            ++i;
            continue;
        }
        // arity == 1: the value must be present and be a value.
        if (i + 1 >= args.size() || !looks_like_value(args[i + 1])) {
            ++i;  // dangling option: drop it, keep the next token
            continue;
        }
        if (!value_ok(a, args[i + 1])) {
            i += 2;  // drop option and its bad value together
            continue;
        }
        out.push_back(a);
        out.push_back(args[i + 1]);
        i += 2;
    }
    return out;
}

// Raw downloader_options.ffmpeg_args[_out] strings, or empty.
// Type-checked strictly: a non-array value, or any non-string
// element, discards the whole list. Skipping just the bad
// element would silently re-pair options with the wrong values
// (e.g. ["-ss", 30, "-f", "mp4"] losing its seek value).
std::vector<std::string> raw_ffmpeg_args(const Value& info, bool output) {
    std::vector<std::string> raw;
    const Value* opts = info.find("downloader_options");
    if (!opts || !opts->is_object()) return raw;
    const Value* args = opts->find(output ? "ffmpeg_args_out" : "ffmpeg_args");
    if (!args) return raw;
    if (!args->is_array()) return {};
    for (const auto& a : args->as_array()) {
        if (!a.is_string()) return {};
        raw.push_back(a.as_string());
    }
    return raw;
}

std::vector<std::string> ffmpeg_args_from(const Value& info, bool output = false) {
    return sanitize_ffmpeg_args(raw_ffmpeg_args(info, output), output);
}

// The internal "-f <ext>" must go through the same muxer
// allowlist as extractor-supplied ffmpeg_args_out: ext/det come
// from extractor metadata and the output filename, so ext="hls"
// or a file named x.dash would otherwise select a muxer that
// spawns segment files at predictable names. Returns "" when
// the format is not a single-file muxer.
std::string safe_muxer_for_ext(const std::string& ext_in) {
    std::string ext = ext_in;
    for (auto& c : ext) c = (char)std::tolower((unsigned char)c);
    auto it = ext_to_out_formats().find(ext);
    std::string muxer = it == ext_to_out_formats().end() ? ext : it->second;
    if (ffmpeg_muxer_allowed(muxer)) return muxer;
    // Common extensions whose muxer name differs.
    if (ext == "m4v" || ext == "mp4v") return "mp4";
    if (ext == "oga" || ext == "spx") return "ogg";
    if (ext == "3gpp") return "3gp";
    if (ext == "m2ts" || ext == "mts") return "mpegts";
    return "";
}

}  // namespace

namespace {

// Format protocols that route to the RTMP input handling, and
// the URL schemes ffmpeg's RTMP protocol implements (rtmpdump
// --protocol 0..5 in the same order).
bool is_rtmp_format_protocol(const std::string& p) {
    return p == "rtmp" || p == "rtmpe" || p == "rtmp_ffmpeg";
}
bool is_rtmp_scheme(const std::string& s) {
    return s == "rtmp" || s == "rtmpe" || s == "rtmps" ||
           s == "rtmpt" || s == "rtmpte" || s == "rtmpts";
}
// scheme://user[:pass]@host -- a credential that would ride in
// ffmpeg argv (no file/stdin channel exists for input URLs or
// RTMP options), visible to other local users via ps /
// /proc/<pid>/cmdline.  Detected structurally, never echoed.
bool url_has_userinfo(const std::string& url) {
    size_t scheme = url.find("://");
    if (scheme == std::string::npos) return false;
    size_t begin = scheme + 3;
    size_t end = url.find_first_of("/?#", begin);
    size_t at = url.rfind('@', end == std::string::npos ? url.size() : end);
    return at != std::string::npos && at > begin;
}

}  // namespace

std::vector<std::string> FFmpegFD::supported_protocols() const {
    // "rtmpe" is not in upstream FFmpegFD.SUPPORTED_PROTOCOLS
    // (rtmpdump owns it there); here RtmpFD delegates to ffmpeg,
    // so the ffmpeg path must accept it too.
    return {"http", "https", "m3u8", "m3u8_native", "rtmp", "rtmpe",
            "rtmp_ffmpeg", "http_dash_segments"};
}

bool FFmpegFD::available() const {
    PpYdl ydl = make_pp_ydl(hooks_, params_);
    FFmpegPostProcessor ffpp(&ydl, runner_);
    return ffpp.available();
}

bool FFmpegFD::can_download(const Value& info_dict) const {
    return available() && supports(info_dict);
}

bool FFmpegFD::can_merge_formats(const Value& info_dict) const {
    const Value* rf = info_dict.find("requested_formats");
    if (!rf || !rf->is_array() || rf->as_array().empty()) return false;
    if (info_dict.get_string("protocol").empty()) return false;
    if (param_bool("allow_unplayable_formats", false)) return false;
    const Value* compat = params_.find("compat_opts");
    if (compat && compat->is_array()) {
        for (const auto& c : compat->as_array()) {
            if (c.is_string() && c.as_string() == "no-direct-merge") return false;
        }
    }
    return can_download(info_dict);
}

bool FFmpegFD::can_merge_formats(const Value& info_dict, const Value& params,
                                 const ProcessRunner& runner) {
    FFmpegFD fd(YdlHooks(), params, nullptr, runner);
    return fd.can_merge_formats(info_dict);
}

std::vector<std::string> FFmpegFD::make_cmd(const std::string&, const Value&) {
    throw DownloadError("FFmpegFD uses call_downloader directly (no _make_cmd)");
}

std::vector<std::string> FFmpegFD::ffmpeg_args(const std::string& tmpfilename,
                                               const Value& info_dict,
                                               FFmpegPostProcessor& ffpp) const {
    std::vector<std::string> args = {ffpp.executable(), "-y"};
    for (const char* level : {"quiet", "verbose"}) {
        if (param_bool(level, false)) {
            args += {"-loglevel", level};
            break;
        }
    }
    if (!param_bool("verbose", false)) args += {"-hide_banner"};

    std::string proxy = params_.get_string("proxy");
    std::map<std::string, std::string> env_extra;
    if (!proxy.empty()) {
        if (proxy.find("://") == std::string::npos) proxy = "http://" + proxy;
        if (proxy.rfind("socks", 0) == 0) {
            report_warning(
                "ffmpeg does not support SOCKS proxies. Downloading is likely to fail. "
                "Consider adding --hls-prefer-native to your command.");
        }
        env_extra["HTTP_PROXY"] = proxy;
        env_extra["http_proxy"] = proxy;
    }
    (void)env_extra;  // applied by call_downloader via ProcessOptions

    double start_time = info_dict.get_number("section_start", 0);
    const Value* end_v = info_dict.find("section_end");
    std::optional<double> end_time;
    if (end_v && end_v->is_number()) end_time = end_v->as_number();

    std::vector<std::string> fallback_input_args = ffmpeg_args_from(info_dict);

    std::vector<Value> selected_formats;
    const Value* rf = info_dict.find("requested_formats");
    if (rf && rf->is_array() && !rf->as_array().empty()) {
        selected_formats = rf->as_array();
    } else {
        selected_formats = {info_dict};
    }

    bool argv_credentials = false;
    bool saw_rtmp = false;
    for (size_t i = 0; i < selected_formats.size(); ++i) {
        const Value& fmt = selected_formats[i];
        std::string url = fmt.get_string("url");
        bool is_http = is_http_or_https_url(url);
        // ffmpeg inputs are allowlisted: http/https, RTMP (only as
        // an explicit rtmp format), file: only with the user's
        // --enable-file-urls opt-in, and stdin. Everything else
        // (concat:, subfile:, ftp:, data:, a bare local path, ...)
        // is rejected before a command line is built.
        std::string fmt_protocol = fmt.get_string("protocol");
        UrlAuthority authority = parse_url_authority(url);
        // A missing protocol field derives from the URL scheme
        // itself (determine_protocol does the same); an explicit
        // non-RTMP protocol with an RTMP URL stays rejected.
        bool is_rtmp = (is_rtmp_format_protocol(fmt_protocol) ||
                        fmt_protocol.empty()) &&
                       authority.valid && is_rtmp_scheme(authority.scheme);
        if (is_rtmp) saw_rtmp = true;
        // An explicit RTMP protocol with a non-RTMP URL would
        // otherwise be fetched as plain HTTP with the RTMP
        // fields silently dropped.
        if (is_rtmp_format_protocol(fmt_protocol) &&
            !(authority.valid && is_rtmp_scheme(authority.scheme)))
            throw DownloadError(
                "RTMP format protocol does not match the URL "
                "scheme; refusing to download");
        bool is_file = param_bool("enable_file_urls", false) &&
                       lower_str_local(url).rfind("file:", 0) == 0;
        bool is_pipe = url == "-" || url == "pipe:";
        if (!is_http && !is_rtmp && !is_file && !is_pipe)
            throw DownloadError(
                "Unsupported URL scheme for ffmpeg downloader");
        if ((is_http || is_file) && has_image2_pattern_url(url))
            throw DownloadError(
                "Refusing image-sequence pattern in ffmpeg input URL");
        bool https_only_input = false;
        if (is_http) {
            std::vector<Cookie> cookies = cookies_for_url(url);
            if (!cookies.empty()) {
                // Reuse the post-processor's cached version
                // probe (already run for executable() above):
                // verified releases (>= 9.1, 8.1.4+) with a
                // libavformat runtime at/above the fixed minor
                // honour the secure / host-only form; older,
                // unknown or runtime-less versions get the
                // safe form. On an https input
                // Secure cookies may still go to old ffmpeg
                // when this input's protocol whitelist drops
                // plain http, so no http request can carry them.
                bool scoped = ffmpeg_supports_scoped_cookies(
                    ffpp.version(), ffpp.features().lavf_runtime);
                bool https_url = authority.scheme == "https";
                FfmpegCookieString built = build_ffmpeg_cookies(
                    cookies, scoped, !scoped && https_url);
                https_only_input = built.included_secure_unscoped;
                if (built.dropped > 0) {
                    std::string why;
                    auto add_why = [&](int n, const std::string& reason) {
                        if (!n) return;
                        if (!why.empty()) why += ", ";
                        why += std::to_string(n) + " " + reason;
                    };
                    add_why(built.dropped_secure_unscoped,
                            "Secure (ffmpeg " +
                                ffpp.version().value_or("unknown") +
                                " does not honour the secure attribute "
                                "and the input is not https-only)");
                    add_why(built.dropped_host_only_unscoped,
                            "host-only on a public-suffix/IP domain "
                            "(old ffmpeg cannot scope them)");
                    add_why(built.dropped_unrepresentable,
                            "unrepresentable in -cookies");
                    add_why(built.dropped_expired, "expired");
                    report_warning(
                        "Dropping " + std::to_string(built.dropped) +
                        " cookie(s) for ffmpeg downloader: " + why);
                }
                if (!built.str.empty()) {
                    argv_credentials = true;
                    args += {"-cookies", built.str};
                }
            }
        }
        const Value* http_headers = fmt.find("http_headers");
        if (!http_headers) http_headers = info_dict.find("http_headers");
        if (http_headers && http_headers->is_object() && is_http) {
            std::string headers_str;
            for (const auto& kv : http_headers->as_object()) {
                if (strip_accept_encoding(params_, kv.first)) continue;
                // ffmpeg resends -headers on every redirect and
                // segment request, cross-origin included, with no
                // way to scope them. Sensitive headers are dropped
                // (jar cookies still go via -cookies, which ffmpeg
                // domain-scopes).
                if (sensitive_header_name(kv.first)) {
                    report_warning(
                        "Dropping sensitive header for ffmpeg "
                        "downloader (it would be resent cross-origin)");
                    continue;
                }
                if (auto a = header_arg_external(kv.first, kv.second))
                    headers_str += *a + "\r\n";
            }
            if (!headers_str.empty()) args += {"-headers", headers_str};
        }

        std::string protocol = fmt.get_string("protocol");
        if (is_rtmp) {
            // Fail closed on everything ffmpeg delegation cannot
            // honour without leaking or silently dropping it
            // (upstream rtmpdump accepts all of these):
            //  - a configured proxy: HTTP_PROXY env does not
            //    apply to RTMP, so proceeding would connect
            //    directly despite --proxy;
            //  - URL userinfo / rtmp_conn: credentials with no
            //    non-argv channel into ffmpeg;
            //  - rtmp_protocol disagreeing with the URL scheme:
            //    ffmpeg derives the variant from the scheme and
            //    cannot override it.
            if (!params_.get_string("proxy").empty())
                throw DownloadError(
                    "RTMP download through a proxy is not supported "
                    "(ffmpeg does not proxy RTMP); refusing to "
                    "connect directly despite the proxy setting");
            if (url_has_userinfo(url))
                throw DownloadError(
                    "RTMP URL contains userinfo credentials, which "
                    "would be exposed in the ffmpeg command line; "
                    "refusing to download");
            const Value* conn = fmt.find("rtmp_conn");
            bool has_conn =
                conn && ((conn->is_string() && !conn->as_string().empty()) ||
                         (conn->is_array() && !conn->as_array().empty()));
            if (has_conn)
                throw DownloadError(
                    "rtmp_conn is not supported by the ffmpeg RTMP "
                    "downloader (connect entries may carry auth "
                    "tickets and would be exposed in the ffmpeg "
                    "command line); refusing to download");
            if (const Value* rp = fmt.find("rtmp_protocol");
                rp && !rp->is_null()) {
                // rtmpdump --protocol numbers, in scheme order.
                static const char* kSchemes[] = {"rtmp",  "rtmpt", "rtmpe",
                                                 "rtmpte", "rtmps", "rtmpts"};
                std::optional<long long> num;
                if (rp->is_number() &&
                    rp->as_number() == (long long)rp->as_number())
                    num = (long long)rp->as_number();
                else if (rp->is_string() && rp->as_string().size() == 1 &&
                         rp->as_string()[0] >= '0' &&
                         rp->as_string()[0] <= '9')
                    num = rp->as_string()[0] - '0';
                if (!num || *num < 0 || *num > 5 ||
                    authority.scheme != kSchemes[*num])
                    throw DownloadError(
                        "rtmp_protocol does not match the RTMP URL "
                        "scheme and ffmpeg cannot override it; "
                        "refusing to download");
            }
            auto add_opt = [&](const std::string& flag, const std::string& key) {
                std::string v = fmt.get_string(key);
                if (v.empty()) return;
                if (url_has_userinfo(v))
                    throw DownloadError(
                        "RTMP option " + key +
                        " contains userinfo credentials, which would "
                        "be exposed in the ffmpeg command line; "
                        "refusing to download");
                args += {flag, v};
            };
            add_opt("-rtmp_swfverify", "player_url");
            add_opt("-rtmp_pageurl", "page_url");
            add_opt("-rtmp_app", "app");
            add_opt("-rtmp_playpath", "play_path");
            add_opt("-rtmp_tcurl", "tc_url");
            add_opt("-rtmp_flashver", "flash_version");
            if (fmt.get_bool("rtmp_live")) args += {"-rtmp_live", "live"};
            // rtmpdump --realtime (no BUFX hack, ~realtime
            // download): ffmpeg -re reads the input at native
            // frame rate.
            if (fmt.get_bool("rtmp_real_time")) args += {"-re"};
        } else if (protocol == "http_dash_segments" && info_dict.get_bool("is_live")) {
            args += {"-re"};
        }

        bool file_url = url.rfind("file:", 0) == 0;
        if (param_bool("enable_file_urls", false) && file_url) {
            // file:/// or file://localhost/ -> file:/ (POSIX).
            if (url.rfind("file:///", 0) == 0) {
                url = "file:/" + url.substr(8);
            } else if (url.rfind("file://localhost/", 0) == 0) {
                url = "file:/" + url.substr(17);
            }
        }

        std::vector<std::string> fmt_args = ffmpeg_args_from(fmt);
        if (fmt_args.empty()) fmt_args = fallback_input_args;
        args.insert(args.end(), fmt_args.begin(), fmt_args.end());
        // The user's section seek goes after extractor
        // ffmpeg_args: input -ss is last-one-wins, so an
        // extractor "-ss 0" must not override --download-sections.
        // (User configuration_args below may still override.)
        if (start_time) args += {"-ss", num_str(start_time)};
        if (end_time) args += {"-t", num_str(*end_time - start_time)};
        std::vector<std::string> conf =
            configuration_args({"_i" + std::to_string(i + 1), "_i"});
        args.insert(args.end(), conf.begin(), conf.end());
        // Protocol whitelist from the URL scheme (not the
        // metadata "protocol" field), placed after any
        // metadata-supplied ffmpeg_args so those cannot widen
        // it: an HLS/DASH manifest must not make ffmpeg open
        // file:/concat:/etc. references, and a file: URL is
        // refused unless enable_file_urls was set.
        std::string whitelist;
        if (url == "-" || url.rfind("pipe:", 0) == 0) {
            whitelist = "pipe";
        } else if (file_url && param_bool("enable_file_urls", false)) {
            whitelist = "file,crypto,data,http,https,tcp,tls";
        } else if (is_rtmp) {
            whitelist = "rtmp,rtmpe,rtmps,rtmpt,rtmpte,rtmpts,tcp,tls";
        } else if (https_only_input) {
            // Secure cookies ride in the unscoped form: plain
            // http is removed so a redirect/segment request
            // cannot carry them over http.
            whitelist = "https,tcp,tls,crypto";
        } else {
            // http/https (and anything else, which then fails
            // closed instead of reaching a local-file protocol).
            whitelist = "http,https,tcp,tls,crypto";
        }
        args += {"-protocol_whitelist", whitelist};
        if (max_filesize_from_params(params_) &&
            (url.rfind("http://", 0) == 0 ||
             url.rfind("https://", 0) == 0)) {
            // Internal redirects under a limit, like the
            // other external tools: hop bodies are invisible
            // to snapshot accounting (limit 100k transferred
            // 458078, committed 8078).
            args += {"-max_redirects", "0"};
            // Internal reconnects likewise: extractor
            // ffmpeg_args may allowlist -reconnect* (and user
            // configuration_args may add them), and a
            // reconnect re-transfers manifest/segment bytes
            // inside one attempt while snapshot accounting
            // sees only the final output -- a successful
            // attempt after N reconnects settles once.
            // Placed after fmt_args/configuration_args so
            // neither can re-enable them; the outer retry
            // loop (charged per attempt) owns retries.
            args += {"-reconnect", "0",
                     "-reconnect_streamed", "0",
                     "-reconnect_at_eof", "0",
                     "-reconnect_on_network_error", "0",
                     "-reconnect_on_http_error", "",
                     "-reconnect_max_retries", "0"};
        }
        args += {"-i", url};
    }

    if (!(start_time || end_time) || !param_bool("force_keyframes_at_cuts", false)) {
        args += {"-c", "copy"};
    }

    std::string protocol = info_dict.get_string("protocol");
    // Python: info_dict.get('requested_formats') -- null/empty is
    // falsy and must not pin the output to "-map 0:0" (which
    // would drop every other stream of a single multi-audio file).
    const Value* rf_map = info_dict.find("requested_formats");
    bool has_requested = rf_map && rf_map->is_array() && !rf_map->as_array().empty();
    if (!selected_formats.empty() &&
        (has_requested || protocol == "http_dash_segments")) {
        for (size_t i = 0; i < selected_formats.size(); ++i) {
            // manifest_stream_number is extractor metadata riding
            // into a -map spec: Python interpolates it verbatim
            // (a string like "a" or a negative number changes
            // which streams survive). Only a non-negative
            // integer is a stream index; anything else is refused
            // rather than silently remapped/truncated.
            const Value* msn = selected_formats[i].find("manifest_stream_number");
            long long stream_number = 0;
            if (msn && !msn->is_null()) {
                double d = msn->is_number() ? msn->as_number() : -1;
                if (!(d >= 0) || d > 1000000 || d != (double)(long long)d) {
                    throw DownloadError(
                        "Invalid manifest_stream_number in format metadata");
                }
                stream_number = (long long)d;
            }
            args += {"-map", std::to_string(i) + ":" + std::to_string(stream_number)};
        }
    }

    // ffmpeg only takes -cookies/-headers as argv options (no
    // file/stdin channel for them).
    if (argv_credentials) warn_argv_credentials("ffmpeg");
    {
        // -fs caps the output file size inside ffmpeg itself.
        // max_filesize+1 (not the limit exactly) so a truncated
        // file is distinguishable from a complete one by the
        // post-download size check in real_download.
        std::optional<long long> fs_limit;
        if (param_bool("test", false)) fs_limit = kTestFileSize;
        if (auto max_filesize = max_filesize_from_params(params_)) {
            long long cap = *max_filesize < (long long)4e18
                                ? *max_filesize + 1
                                : *max_filesize;
            if (!fs_limit || cap < *fs_limit) fs_limit = cap;
        }
        if (fs_limit) args += {"-fs", std::to_string(*fs_limit)};
    }

    std::string ext = info_dict.get_string("ext");
    if (protocol == "m3u8" || protocol == "m3u8_native") {
        std::optional<bool> use_mpegts;
        if (tmpfilename == "-") {
            use_mpegts = true;
        } else if (params_.find("hls_use_mpegts")) {
            use_mpegts = param_bool("hls_use_mpegts", false);
        }
        if (!use_mpegts) use_mpegts = info_dict.get_bool("is_live");
        if (*use_mpegts) {
            args += {"-f", "mpegts"};
        } else {
            args += {"-f", "mp4"};
            std::string acodec = info_dict.get_string("acodec");
            std::string acodec_base = acodec.substr(0, acodec.find('.'));
            if (ffpp.basename() == "ffmpeg" && ffpp.features().needs_adtstoasc &&
                (acodec.empty() || acodec_base == "aac" || acodec_base == "mp4a")) {
                args += {"-bsf:a", "aac_adtstoasc"};
            }
        }
    } else if (is_rtmp_format_protocol(protocol) ||
               (protocol.empty() && saw_rtmp &&
                selected_formats.size() == 1)) {
        args += {"-f", "flv"};
    } else if (ext == "mp4" && tmpfilename == "-") {
        args += {"-f", "mpegts"};
    } else if (ext == "unknown_video") {
        std::string det = determine_ext(remove_end(tmpfilename, ".part")).value_or("unknown_video");
        if (det == "unknown_video") {
            report_warning(
                "The video format is unknown and cannot be downloaded by ffmpeg. Explicitly set "
                "the extension in the filename to attempt download in that format");
        } else {
            report_warning("The video format is unknown. Trying to download as " + det +
                           " according to the filename");
            std::string muxer = safe_muxer_for_ext(det);
            if (muxer.empty())
                throw DownloadError(
                    "Refusing to download as '" + det +
                    "': not a single-file output format");
            args += {"-f", muxer};
        }
    } else {
        std::string muxer = safe_muxer_for_ext(ext);
        if (muxer.empty())
            throw DownloadError("Refusing to download as '" + ext +
                                "': not a single-file output format");
        args += {"-f", muxer};
    }

    std::vector<std::string> out_args = ffmpeg_args_from(info_dict, true);
    if (out_args.empty()) {
        // Fall back to ffmpeg_args as output args only through the
        // output allowlist as well.  -ss is excluded here: it was
        // already applied on the input side, and applying it
        // again as an output seek would double the offset.
        const Value* opts = info_dict.find("downloader_options");
        if (!(opts && opts->is_object() && opts->find("ffmpeg_args_out")))
            out_args = sanitize_ffmpeg_args(raw_ffmpeg_args(info_dict, false),
                                            true);
        std::vector<std::string> filtered;
        for (size_t i = 0; i < out_args.size();) {
            if (out_args[i] == "-ss" && i + 1 < out_args.size()) {
                i += 2;
                continue;
            }
            filtered.push_back(out_args[i++]);
        }
        out_args = std::move(filtered);
    }
    if (start_time || end_time) {
        // An output-side seek from extractor args would shift or
        // truncate the user's requested section.
        std::vector<std::string> filtered;
        for (size_t i = 0; i < out_args.size();) {
            if ((out_args[i] == "-ss" || out_args[i] == "-to") &&
                i + 1 < out_args.size()) {
                i += 2;
                continue;
            }
            filtered.push_back(out_args[i++]);
        }
        out_args = std::move(filtered);
    }
    args.insert(args.end(), out_args.begin(), out_args.end());

    std::vector<std::string> conf = configuration_args({"_o1", "_o", ""});
    args.insert(args.end(), conf.begin(), conf.end());
    args.push_back(FFmpegPostProcessor::ffmpeg_filename_argument(tmpfilename));
    return args;
}

int FFmpegFD::call_downloader(const std::string& tmpfilename, const Value& info_dict) {
    ExternalBudgetGuard budget_guard(this, tmpfilename, tmpfilename,
                                     info_dict);
    if (budget_guard.exhausted) return -1;
    PpYdl ydl = make_pp_ydl(hooks_, params_);
    FFmpegPostProcessor ffpp(&ydl, runner_);
    if (!ffpp.available()) {
        report_error(
            "ffmpeg downloader selected but ffmpeg could not be "
            "found (not on PATH and no --ffmpeg-location); install "
            "ffmpeg or use the native downloader "
            "(--hls-prefer-native for HLS)");
        return -1;
    }
    ffpp.check_version();

    Value resolved_info = info_dict;
    if (!resolve_redirects(resolved_info)) {
        report_error(
            "redirect resolution failed under max-filesize");
        return -1;
    }
    arm_size_watchdog(tmpfilename, resolved_info);
    std::vector<std::string> args =
        ffmpeg_args(tmpfilename, resolved_info, ffpp);
    debug_cmd(args);

    std::string proxy = params_.get_string("proxy");
    ProcessOptions opts;
    apply_size_limits(opts);
    if (!proxy.empty()) {
        if (proxy.find("://") == std::string::npos) proxy = "http://" + proxy;
        opts.env_extra["HTTP_PROXY"] = proxy;
        opts.env_extra["http_proxy"] = proxy;
    }
    bool piped = false;
    const Value* rf = info_dict.find("requested_formats");
    std::vector<Value> fmts;
    if (rf && rf->is_array()) fmts = rf->as_array();
    if (fmts.empty()) fmts = {info_dict};
    for (const auto& f : fmts) {
        std::string u = f.get_string("url");
        if (u == "-" || u == "pipe:") piped = true;
    }
    if (piped) {
        // ProcessRunner cannot stream stdin (on_process_started):
        // run with empty stdin.  Documented in README.
        opts.stdin_data = "";
    }
    auto before = tmpfilename == "-"
                      ? std::vector<OutputSnapshotEntry>{}
                      : output_snapshot(tmpfilename, info_dict);
    std::uintmax_t produced_before = budget_produced();
    ProcessResult r = runner_(args, opts);
    if (tmpfilename != "-") {
        std::uintmax_t after_total =
            output_bytes_on_disk(tmpfilename, info_dict);
        note_budget_attempt(
            produced_before,
            attempt_production(
                before, output_snapshot(tmpfilename, info_dict)),
            after_total);
    }
    if (stdout_over_limit(r)) {
        auto limit = max_filesize_from_params(params_);
        report_error("File is larger than max-filesize (" +
                     std::to_string(limit ? *limit : 0) +
                     " bytes). Aborting.");
        return -1;
    }
    if (discard_over_limit(tmpfilename, info_dict)) return -1;
    if (budget_allowance_exceeded()) {
        report_error(
            "File is larger than max-filesize (cumulative "
            "output across retries). Aborting.");
        return -1;
    }
    budget_guard.ok = r.returncode == 0;
    return r.returncode;
}

bool RtmpFD::real_download(const std::string& filename,
                           const Value& info_dict) {
    // ffmpeg cannot resume an RTMP stream (rtmpdump --resume
    // has no equivalent): restarting over a non-empty .part
    // would silently discard the partial download the user
    // asked to continue.  Refuse explicitly instead; live
    // streams and no_resume formats never resume upstream
    // either, and --no-continue (continuedl=false) is the
    // user's explicit restart.
    std::string tmpfilename = temp_name(filename);
    bool resume_expected = param_bool("continuedl", true) &&
                           !info_dict.get_bool("no_resume", false) &&
                           !info_dict.get_bool("rtmp_live", false) &&
                           !info_dict.get_bool("is_live", false);
    if (resume_expected && tmpfilename != filename &&
        tmpfilename != "-") {
        std::error_code ec;
        auto size = fs::file_size(tmpfilename, ec);
        if (!ec && size > 0) {
            report_error(
                "RTMP downloads cannot be resumed by the ffmpeg "
                "downloader and a partial file already exists: " +
                tmpfilename +
                " (delete it or use --no-continue to restart "
                "from scratch)");
            return false;
        }
    }
    return FFmpegFD::real_download(filename, info_dict);
}

// ---- free functions ----

std::vector<std::string> list_external_downloaders() {
    return {"aria2c", "axel", "curl", "ffmpeg", "httpie", "wget"};
}

std::optional<std::string> get_external_downloader_name(const std::string& external_downloader) {
    fs::path p(external_downloader);
    std::string bn = lower_str_local(p.stem().string());
    static const std::vector<std::pair<std::string, std::string>> kByName = {
        {"curl", "curl"}, {"axel", "axel"}, {"wget", "wget"},
        {"aria2c", "aria2c"}, {"httpie", "http"}, {"ffmpeg", "ffmpeg"},
    };
    for (const auto& kv : kByName) {
        if (kv.first == bn || kv.second == bn) return kv.first;
    }
    // Token-boundary match only ("my-curl-thing", "curl-7.0"): a bare
    // substring would mis-select e.g. "mycurlfoo" or "httpfoo" (http).
    // Longest candidate first so "httpie-x" is not claimed by "http".
    std::vector<std::pair<std::string, std::string>> candidates;
    for (const auto& kv : kByName) {
        candidates.emplace_back(kv.first, kv.first);
        if (kv.second != kv.first) candidates.emplace_back(kv.second, kv.first);
    }
    std::sort(candidates.begin(), candidates.end(),
              [](const auto& a, const auto& b) { return a.first.size() > b.first.size(); });
    auto is_alnum = [](char c) { return std::isalnum((unsigned char)c) != 0; };
    for (const auto& cand : candidates) {
        size_t pos = 0;
        while ((pos = bn.find(cand.first, pos)) != std::string::npos) {
            bool left_ok = pos == 0 || !is_alnum(bn[pos - 1]);
            size_t after = pos + cand.first.size();
            bool right_ok = after == bn.size() || !is_alnum(bn[after]);
            if (left_ok && right_ok) return cand.second;
            ++pos;
        }
    }
    return std::nullopt;
}
}  // namespace ytdlp
