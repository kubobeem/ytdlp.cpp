// Download, ffmpeg/process handling and the CLI runner.
// ytdlp-cpp CLI implementation. See cli.hpp.
#include "cli.hpp"
#include "cli_internal.hpp"
#include "pp_ffmpeg.hpp"  // looks_like_ffmpeg_playlist

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <cerrno>
#include <chrono>
#include <ctime>
#include <csignal>
#include <deque>
#include <iostream>
#include <memory>
#include <mutex>
#include <random>
#include <sstream>
#include <thread>
#include <utility>

#include <openssl/evp.h>
#if defined(__unix__) || defined(__APPLE__)
#include <fcntl.h>
#include <pthread.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#endif
#if defined(__linux__)
#include <sys/syscall.h>
#endif
#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <fcntl.h>
#include <io.h>
#include <sys/stat.h>
#endif
#ifndef O_NOFOLLOW
#define O_NOFOLLOW 0
#endif
#ifndef O_CLOEXEC
#define O_CLOEXEC 0
#endif

#include "cli_sidecars.hpp"
#include "extractor_base.hpp"
#include "process_runner.hpp"
#include "http_fetcher.hpp"
#include "utils_errors.hpp"


namespace ytdlp {
using namespace cli_detail;
namespace cli_detail {

// AES-128-CBC decrypt one HLS segment (PKCS#7 padding via EVP).
std::optional<std::string> aes128_cbc_decrypt(const std::string& data,
                                              const std::string& key,
                                              const unsigned char iv[16]) {
    if (key.size() != 16) return std::nullopt;
    EVP_CIPHER_CTX* ctx = EVP_CIPHER_CTX_new();
    if (!ctx) return std::nullopt;
    std::string out(data.size() + 16, '\0');
    int out_len = 0, final_len = 0;
    bool ok = EVP_DecryptInit_ex(ctx, EVP_aes_128_cbc(), nullptr,
                                 reinterpret_cast<const unsigned char*>(key.data()),
                                 iv) == 1 &&
              EVP_DecryptUpdate(ctx,
                                reinterpret_cast<unsigned char*>(&out[0]),
                                &out_len,
                                reinterpret_cast<const unsigned char*>(data.data()),
                                static_cast<int>(data.size())) == 1 &&
              EVP_DecryptFinal_ex(
                  ctx,
                  reinterpret_cast<unsigned char*>(&out[0]) + out_len,
                  &final_len) == 1;
    EVP_CIPHER_CTX_free(ctx);
    if (!ok) return std::nullopt;
    out.resize(static_cast<size_t>(out_len + final_len));
    return out;
}

std::optional<std::array<unsigned char, 16>> parse_iv_hex(std::string hex) {
    if (starts_with(lower(hex), "0x")) hex = hex.substr(2);
    if (hex.size() % 2) hex = "0" + hex;
    if (hex.size() > 32) return std::nullopt;
    hex = std::string(32 - hex.size(), '0') + hex;
    std::array<unsigned char, 16> iv{};
    for (int i = 0; i < 16; ++i) {
        try {
            iv[static_cast<size_t>(i)] = static_cast<unsigned char>(
                std::stoi(hex.substr(static_cast<size_t>(i) * 2, 2), nullptr, 16));
        } catch (...) { return std::nullopt; }
    }
    return iv;
}

std::string max_filesize_error(std::int64_t limit) {
    return "File is larger than max-filesize (" +
           std::to_string(limit) + " bytes). Aborting.";
}

// Fetch one in-memory body with a hard cap enforced during the
// transfer (HLS segment / fragment against the remaining
// max-filesize budget).  Fixture deps without the capped call
// fall back to get_bytes plus a size check, flagged via *over
// so the caller can still report the limit instead of a
// generic fetch failure.
std::optional<std::string> fetch_bytes_capped(
    const CliDeps& deps, const std::string& url,
    const std::map<std::string, std::string>& headers,
    std::int64_t cap, bool* over = nullptr) {
    if (over) *over = false;
    if (cap < 0) {  // budget already spent (e.g. by sidecars)
        if (over) *over = true;
        return std::nullopt;
    }
    if (deps.get_bytes_capped) {
        // Probe one byte past the cap so a body that exceeds
        // it by a little is reported as over-limit rather
        // than a generic fetch failure; the transfer is still
        // bounded at cap+1, never the generic in-memory cap.
        auto data = deps.get_bytes_capped(
            url, headers,
            cap < (std::int64_t)4e18 ? cap + 1 : cap);
        if (data && static_cast<std::int64_t>(data->size()) > cap) {
            if (over) *over = true;
            return std::nullopt;
        }
        return data;
    }
    auto data = deps.get_bytes(url, headers);
    if (data && static_cast<std::int64_t>(data->size()) > cap) {
        if (over) *over = true;
        return std::nullopt;
    }
    return data;
}

// Download an HLS VOD playlist (following one master level) to path.
// max_filesize, when set, is enforced on the cumulative bytes
// written (init segment + segments, after decryption), and each
// segment fetch is capped at the remaining budget during the
// transfer instead of being buffered whole first.
std::optional<std::int64_t> download_hls(
    const std::string& url,
    const std::map<std::string, std::string>& headers,
    const std::string& path, const CliDeps& deps, std::ostream& err,
    std::string* error,
    const std::optional<std::int64_t>& max_filesize = std::nullopt) {
    auto fail = [&](const std::string& msg) -> std::optional<std::int64_t> {
        if (error) *error = msg;
        return std::nullopt;
    };
    // A negative budget is spent, not a cap that segment
    // arithmetic (+16 for AES padding) can climb back above 0.
    if (max_filesize && *max_filesize < 0)
        return fail(max_filesize_error(*max_filesize));
    // Playlists are text: cap them like webpages, not like media.
    auto text = fetch_bytes_capped(deps, url, headers, 64 << 20);
    if (!text) return fail("failed to fetch HLS playlist: " + url);
    HlsPlaylist pl = parse_hls_playlist(*text, url);
    std::string media_url = url;
    if (pl.is_master) {
        if (pl.variants.empty()) return fail("HLS master playlist has no variants");
        auto best = std::max_element(
            pl.variants.begin(), pl.variants.end(),
            [](const HlsPlaylist::Variant& a, const HlsPlaylist::Variant& b) {
                if (a.height != b.height) return a.height < b.height;
                return a.bandwidth < b.bandwidth;
            });
        media_url = best->url;
        text = fetch_bytes_capped(deps, media_url, headers, 64 << 20);
        if (!text) return fail("failed to fetch HLS media playlist: " + media_url);
        pl = parse_hls_playlist(*text, media_url);
    }
    if (pl.segments.empty()) return fail("HLS playlist has no segments");
    if (!pl.ended)
        return fail("live HLS streams are not supported yet");
    if (!pl.key_method.empty() && pl.key_method != "NONE" &&
        pl.key_method != "AES-128")
        return fail("unsupported HLS encryption: " + pl.key_method);
    std::optional<std::string> key;
    if (pl.key_method == "AES-128") {
        if (!pl.key_url) return fail("HLS AES-128 key URI missing");
        key = fetch_bytes_capped(deps, *pl.key_url, headers, 1024);
        if (!key || key->size() != 16)
            return fail("failed to fetch HLS AES-128 key");
    }
    std::unique_ptr<std::FILE, decltype(&std::fclose)> fp(
        open_output_nofollow(path), &std::fclose);
    if (!fp) return fail("cannot open output file: " + path);
    std::int64_t total = 0;
    auto write = [&](const std::string& data) {
        bool ok = data.empty() ||
                  std::fwrite(data.data(), 1, data.size(), fp.get()) ==
                      data.size();
        total += static_cast<std::int64_t>(data.size());
        return ok;
    };
    if (pl.init_url) {
        bool over = false;
        auto init = max_filesize
                        ? fetch_bytes_capped(deps, *pl.init_url, headers,
                                             *max_filesize - total, &over)
                        : deps.get_bytes(*pl.init_url, headers);
        if (over) return fail(max_filesize_error(*max_filesize));
        if (!init) return fail("failed to download HLS init segment");
        if (max_filesize &&
            total + static_cast<std::int64_t>(init->size()) > *max_filesize)
            return fail(max_filesize_error(*max_filesize));
        if (!write(*init))
            return fail("failed to download HLS init segment");
    }
    for (size_t i = 0; i < pl.segments.size(); ++i) {
        bool over = false;
        // Encrypted segments carry up to one AES block of
        // padding over the plaintext budget.
        auto seg = max_filesize
                       ? fetch_bytes_capped(
                             deps, pl.segments[i].url, headers,
                             *max_filesize - total + (key ? 16 : 0), &over)
                       : deps.get_bytes(pl.segments[i].url, headers);
        if (over) return fail(max_filesize_error(*max_filesize));
        if (!seg)
            return fail("failed to download HLS segment " +
                        std::to_string(i + 1) + "/" +
                        std::to_string(pl.segments.size()));
        if (key) {
            std::array<unsigned char, 16> iv{};
            if (pl.key_iv_hex) {
                auto parsed = parse_iv_hex(*pl.key_iv_hex);
                if (!parsed) return fail("invalid HLS IV: " + *pl.key_iv_hex);
                iv = *parsed;
            } else {
                long long seq = pl.media_sequence + static_cast<long long>(i);
                for (int b = 15; b >= 8; --b) {
                    iv[static_cast<size_t>(b)] =
                        static_cast<unsigned char>(seq & 0xff);
                    seq >>= 8;
                }
            }
            auto plain = aes128_cbc_decrypt(*seg, *key, iv.data());
            if (!plain) return fail("HLS segment decryption failed");
            seg = plain;
        }
        if (max_filesize &&
            total + static_cast<std::int64_t>(seg->size()) > *max_filesize)
            return fail(max_filesize_error(*max_filesize));
        if (!write(*seg)) return fail("failed writing to " + path);
        err << (deps.progress_with_newline ? "" : "\r")
            << "[download] HLS segment " << (i + 1) << "/"
            << pl.segments.size() << " (" << human_bytes(static_cast<double>(total))
            << ")   " << (deps.progress_with_newline ? "\n" : "")
            << std::flush;
    }
    err << "\n";
    if (std::fclose(fp.release()) != 0)
        return fail("failed writing to " + path);
    return total;
}

std::map<std::string, std::string> merge_headers(const Value& info,
                                                 const Value& format) {
    std::map<std::string, std::string> out;
    for (const Value* src : {&info, &format}) {
        const Value* h = src->find("http_headers");
        if (h && h->is_object())
            for (const auto& [k, v] : h->as_object())
                if (v.is_string()) out[k] = v.as_string();
    }
    return out;
}

// Resolve url_result chains; returns final info + extractor key used.
struct Resolved {
    Value info;
    std::string extractor;
};
Resolved resolve_info(Value info, ExtractContext& ctx,
                      const std::string& fallback_extractor, int depth = 0) {
    std::string extractor = fallback_extractor;
    for (int hop = 0; hop < 8; ++hop) {
        std::string type = fstr(info, "_type");
        std::string url = fstr(info, "url");
        if ((type != "url" && type != "url_transparent") || url.empty())
            break;
        std::string ie_key = fstr(info, "ie_key");
        InfoExtractor* ie = nullptr;
        if (!ie_key.empty()) {
            for (const auto& e : all_extractors())
                if (lower(e->ie_key()) == lower(ie_key)) { ie = e.get(); break; }
        }
        if (ie) {
            extractor = ie->ie_key();
            // Same ambient manifest budget extract_url installs:
            // every manifest parsed while resolving this item
            // shares the context's one pool.
            ScopedManifestBudget ambient(ctx.shared_manifest_budget());
            info = ie->real_extract(url, ctx);
        } else {
            if (InfoExtractor* found = find_extractor(url))
                extractor = found->ie_key();
            info = extract_url(url, ctx);
        }
        (void)depth;
    }
    if (fstr(info, "extractor").empty() && !extractor.empty())
        info.set("extractor", Value(extractor));
    if (fstr(info, "extractor_key").empty() && !extractor.empty())
        info.set("extractor_key", Value(extractor));
    return {info, extractor};
}

bool is_playlist(const Value& info) {
    std::string type = fstr(info, "_type");
    if (type == "playlist" || type == "multi_video") return true;
    const Value* entries = info.find("entries");
    return entries && entries->is_array() && !fhas(info, "formats") &&
           !fhas(info, "url");
}

// Validate/normalize a user URL. Returns nullopt + error when hopeless.
std::optional<std::string> normalize_url(const std::string& in,
                                         std::string* error) {
    std::string url = trim(in);
    if (url.empty()) {
        *error = "empty URL";
        return std::nullopt;
    }
    // Spaces, controls and backslashes are never valid here and
    // only serve parser-confusion (e.g. "https:\\evil.example").
    for (unsigned char c : url) {
        if (c <= 0x20 || c == 0x7f || c == '\\') {
            *error = "invalid URL (contains spaces or controls): " + in;
            return std::nullopt;
        }
    }
    size_t scheme_end = url.find("://");
    if (scheme_end == std::string::npos) {
        size_t colon = url.find(':');
        size_t slash = url.find('/');
        if (colon != std::string::npos &&
            (slash == std::string::npos || colon < slash)) {
            std::string prefix = lower(url.substr(0, colon));
            // Search prefixes (ytsearch:, ytsearch5:, scsearch:...)
            // go to the extractors as-is. Anything else with a
            // scheme-like prefix -- file:, FILE:, data:, C: -- is
            // rejected explicitly instead of being handed to the
            // extractors or mangled into an https URL. A numeric
            // port (host:8080/path) is a bare host, handled below.
            bool search_prefix =
                prefix.size() > 6 &&
                (prefix.compare(prefix.size() - 6, 6, "search") == 0 ||
                 (std::isdigit(static_cast<unsigned char>(prefix.back())) &&
                  prefix.find("search") != std::string::npos));
            bool port_like = colon + 1 < url.size() &&
                             std::isdigit(
                                 static_cast<unsigned char>(url[colon + 1]));
            if (search_prefix) return url;
            if (!port_like) {
                *error = "unsupported URL scheme '" + prefix + "': " + in;
                return std::nullopt;
            }
        }
        if (url.find('.') == std::string::npos &&
            lower(url).rfind("localhost", 0) != 0) {
            *error = "invalid URL: " + in;
            return std::nullopt;
        }
        url = "https://" + url;  // bare host/path, like yt-dlp
        scheme_end = 5;
    }
    std::string scheme = lower(url.substr(0, scheme_end));
    if (scheme != "http" && scheme != "https") {
        // Includes file:/// -- rejected, never rewritten.
        *error = "unsupported URL scheme '" + scheme + "': " + in;
        return std::nullopt;
    }
    std::string rest = url.substr(scheme_end + 3);
    std::string hostport = rest.substr(0, rest.find_first_of("/?#"));
    std::string host = hostport.substr(hostport.rfind('@') == std::string::npos
                                           ? 0
                                           : hostport.rfind('@') + 1);
    if (host.empty() ||
        host.find_first_of("!#$%^&*(){}|<>\"'`") != std::string::npos) {
        *error = "invalid URL: " + in;
        return std::nullopt;
    }
    // Canonicalize scheme case (HTTP:// -> http://) so downstream
    // case-sensitive prefix checks cannot be bypassed/confused;
    // host/path case is preserved.
    return scheme + "://" + rest;
}

// Download one format to an exact path. Returns bytes or nullopt+error.
// max_filesize (--max-filesize) enforcement on the CLI paths:
// an exact filesize over the limit is refused up front; every
// transfer path (plain HTTP, HLS, fragments, streaming -x) is
// capped at the limit -- or the remaining budget of it --
// during the transfer, so an endless chunked/gzip body is
// aborted at the cap and its partial file discarded instead of
// filling the disk and being measured afterwards.  The library
// downloader params carry the same limit (wired in
// run_cli_inner), where HttpFD enforces it during the transfer.
std::optional<std::int64_t> download_format_to(
    const Value& info, const Value& fmt, const std::string& path,
    const CliDeps& deps, std::ostream& err, std::string* error,
    const std::optional<std::int64_t>& max_filesize = std::nullopt) {
    std::string protocol = format_protocol(fmt);
    bool is_hls = protocol == "m3u8" || protocol == "m3u8_native";
    auto headers = merge_headers(info, fmt);
    std::string url = fstr(fmt, "url");
    std::string dl_error;
    std::optional<std::int64_t> bytes;
    const Value* fragments = fmt.find("fragments");
    double exact_size = fnum(fmt, "filesize");
    if (max_filesize && *max_filesize < 0) {
        if (error) *error = max_filesize_error(*max_filesize);
        return std::nullopt;
    }
    if (max_filesize && exact_size > static_cast<double>(*max_filesize)) {
        if (error) *error = max_filesize_error(*max_filesize);
        return std::nullopt;
    }
    if (is_hls) {
        bytes = download_hls(url, headers, path, deps, err, &dl_error,
                             max_filesize);
    } else if (fragments && fragments->is_array() &&
               !fragments->as_array().empty()) {
        std::unique_ptr<std::FILE, decltype(&std::fclose)> fp(
            open_output_nofollow(path), &std::fclose);
        if (!fp) dl_error = "cannot open output file: " + path;
        std::int64_t total = 0;
        size_t n = fragments->as_array().size();
        for (size_t i = 0; fp && i < n; ++i) {
            const Value& frag = fragments->as_array()[i];
            std::string furl = fstr(frag, "url");
            if (furl.empty()) furl = resolve_url(url, fstr(frag, "path"));
            // Cap the transfer itself at the remaining
            // max-filesize budget (not the generic in-memory
            // cap, which would happily buffer 256 MiB against
            // a 1 KiB limit and only then be judged).
            bool over = false;
            auto data = fetch_bytes_capped(
                deps, furl, headers,
                max_filesize ? *max_filesize - total
                             : (std::int64_t)(256LL << 20),
                &over);
            if (over && max_filesize) {
                dl_error = max_filesize_error(*max_filesize);
                break;
            }
            if (!data) {
                dl_error = "failed to download fragment " +
                           std::to_string(i + 1) + "/" + std::to_string(n);
                break;
            }
            if (max_filesize &&
                total + static_cast<std::int64_t>(data->size()) >
                    *max_filesize) {
                dl_error = max_filesize_error(*max_filesize);
                break;
            }
            if (!data->empty() &&
                std::fwrite(data->data(), 1, data->size(), fp.get()) !=
                    data->size()) {
                dl_error = "failed writing to " + path;
                break;
            }
            total += static_cast<std::int64_t>(data->size());
            err << (deps.progress_with_newline ? "" : "\r")
                << "[download] fragment " << (i + 1) << "/" << n << "   "
                << (deps.progress_with_newline ? "\n" : "")
                << std::flush;
        }
        if (fp && dl_error.empty()) {
            err << "\n";
            if (std::fclose(fp.release()) == 0) bytes = total;
            else dl_error = "failed writing to " + path;
        }
    } else if (protocol == "https" || protocol == "http" ||
               protocol.empty()) {
        std::int64_t last_shown = -1;
        auto progress = [&](std::int64_t done, std::int64_t total) {
            if (done != total && last_shown >= 0 &&
                done - last_shown < 256 * 1024)
                return;
            last_shown = done;
            err << (deps.progress_with_newline ? "" : "\r")
                << "[download] "
                << (done == 0 ? std::string("0B")
                              : human_bytes(static_cast<double>(done)));
            if (total > 0) {
                char pct[32];
                std::snprintf(pct, sizeof(pct), "%.1f",
                              100.0 * static_cast<double>(done) /
                                  static_cast<double>(total));
                err << " / " << human_bytes(static_cast<double>(total))
                    << " (" << pct << "%)";
            }
            err << "   " << (deps.progress_with_newline ? "\n" : "") << std::flush;
        };
        std::int64_t expected =
            static_cast<std::int64_t>(fnum(fmt, "filesize"));
        bool exceeded = false;
        if (max_filesize && deps.download_file_capped) {
            bytes = deps.download_file_capped(
                url, headers, path, progress,
                expected > 0 ? expected : -1, *max_filesize, &exceeded);
        } else {
            bytes = deps.download_file_sized
                        ? deps.download_file_sized(
                              url, headers, path, progress,
                              expected > 0 ? expected : -1)
                        : deps.download_file(url, headers, path, progress);
        }
        err << "\n";
        if (!bytes && exceeded && max_filesize)
            dl_error = max_filesize_error(*max_filesize);
        else if (!bytes) dl_error = "download failed: " + url;
        else if (max_filesize && *bytes > *max_filesize) {
            dl_error = max_filesize_error(*max_filesize);
            bytes = std::nullopt;
        }
    } else {
        dl_error = "protocol '" + protocol +
                   "' is not supported for download yet (format " +
                   fstr(fmt, "format_id") + "); try another format with -F";
    }
    if (!bytes && error) *error = dl_error;
    return bytes;
}

// --- ffmpeg subprocess helpers -------------------------------------
// ffmpeg is spawned through process_runner (fork/exec on
// POSIX/MSYS2, CreateProcessW on native Windows; a bare
// "ffmpeg" is also found next to this exe on Windows), so merge,
// -x conversion and the streaming convert below behave the same
// on every platform. No shell is involved anywhere.
//
// A local path handed to ffmpeg must not be reinterpreted as a
// protocol ("file:...", "pipe:...", "concat:...") or an option
// ("-y"). Prefixing "./" forces plain-file interpretation for
// relative paths whose first component contains ':' or that
// start with '-'. Absolute paths, Windows drive/UNC paths
// (C:\dir\x.mp4, C:/x.mp4, \\server\share\x.mp4, drive-relative
// C:x.mp4) and paths with a directory component ('/' or '\')
// are already unambiguous -- prefixing those would corrupt them
// ("./C:\..." names a different file).
std::string ffmpeg_local_path(const std::string& path_in) {
    // MSYS2: POSIX absolute paths become Windows form first
    // (see child_native_path); the drive/backslash checks below
    // then leave them untouched.
    std::string path = child_native_path(path_in);
    if (path.empty()) return path;
    bool drive = path.size() >= 2 &&
                 std::isalpha(static_cast<unsigned char>(path[0])) &&
                 path[1] == ':';
    if (drive) return path;
    if (path.find_first_of("/\\") != std::string::npos) return path;
    if (path[0] == '-' || path.find(':') != std::string::npos)
        return "./" + path;
    return path;
}
// Run ffmpeg with inherited stdout/stderr (its -loglevel error
// diagnostics stay visible) and stdin closed, so it can never
// consume terminal input. Exit code, or -1 when not started.
int run_ffmpeg(const std::vector<std::string>& args) {
    ProcessOptions opts;
    opts.stdin_data = "";
    opts.capture_stdout = false;
    opts.capture_stderr = false;
    return run_process(args, opts).returncode;
}
bool valid_audio_format(const std::string& format) {
    return format == "mp3" || format == "wav" || format == "m4a" ||
           format == "opus" || format == "flac" || format == "best";
}
bool ffmpeg_output_ok(const std::string& out_path) {
    std::error_code ec;
    auto size = std::filesystem::file_size(out_path, ec);
    return !ec && size > 0;
}
// -fs cap for ffmpeg outputs under --max-filesize: conversion
// can expand the capped input (opus -> wav is ~10x), so the
// output is bounded inside ffmpeg at limit+1 (the +1 keeps an
// exactly-at-limit output distinguishable), and callers verify
// the finished size against the limit itself.
void add_ffmpeg_size_cap(std::vector<std::string>& args,
                         const std::optional<std::int64_t>& limit) {
    // A negative budget (sidecars already spent more than the
    // limit) is spent, not unlimited: clamp it to 0 so ffmpeg
    // is still capped at 1 byte instead of running uncapped.
    if (limit) {
        std::int64_t clamped = std::max<std::int64_t>(*limit, 0);
        std::int64_t cap =
            clamped < (std::int64_t)4e18 ? clamped + 1 : clamped;
        args.insert(args.end() - 1, {"-fs", std::to_string(cap)});
    }
}
bool ffmpeg_output_within(const std::string& out_path,
                          const std::optional<std::int64_t>& limit) {
    if (!limit) return true;
    // Negative limit: nothing is within it.  Casting it to
    // uintmax_t made every output pass.
    if (*limit < 0) return false;
    std::error_code ec;
    auto size = std::filesystem::file_size(out_path, ec);
    return !ec && size <= (std::uintmax_t)*limit;
}

// An image-sequence pattern in an input name ("frame%03d.jpg")
// makes ffmpeg's image2 demuxer read the sibling sequence.
bool has_image_sequence_pattern(const std::string& path) {
    // Any component, not just the basename: the image2
    // demuxer expands a pattern in a directory component
    // ("frame%03d/in.mp4") too.  "%%" is a literal percent.
    for (size_t k = 0; k < path.size(); ++k) {
        if (path[k] != '%') continue;
        if (k + 1 < path.size() && path[k + 1] == '%') {
            ++k;
            continue;
        }
        size_t j = k + 1;
        while (j < path.size() &&
               std::isdigit(static_cast<unsigned char>(path[j])))
            ++j;
        if (j < path.size() && path[j] == 'd') return true;
    }
    return false;
}

// Mux video+audio files with ffmpeg (-c copy, re-encode audio as a
// fallback). False when ffmpeg is missing or muxing fails.
bool mux_with_ffmpeg(const std::string& video_path,
                     const std::string& audio_path,
                     const std::string& out_path,
                     const std::optional<std::int64_t>& limit = std::nullopt) {
    // ffmpeg -y truncates whatever out_path names, following a
    // pre-planted symlink; write to a temp sibling and rename.
    // Inputs are local files only: -protocol_whitelist file stops
    // a crafted container/playlist from making ffmpeg fetch
    // http:/concat:/etc. references embedded in metadata.
    if (looks_like_ffmpeg_playlist(video_path) ||
        looks_like_ffmpeg_playlist(audio_path) ||
        unsafe_existing_file(video_path) ||
        unsafe_existing_file(audio_path) ||
        has_image_sequence_pattern(video_path) ||
        has_image_sequence_pattern(audio_path))
        return false;
    // The output extension selects the muxer: .m3u8/.mpd would
    // spawn segment files at predictable names.
    {
        std::string ext = lower(std::filesystem::path(out_path)
                                    .extension()
                                    .string());
        if (ext == ".m3u8" || ext == ".mpd" || ext == ".hls" ||
            ext == ".dash")
            return false;
    }
    ClaimedTemp tmp = claim_temp_sibling(out_path);
    std::string tmp_path = tmp.path;
    if (tmp_path.empty()) return false;
    for (int attempt = 0; attempt < 2; ++attempt) {
        std::vector<std::string> args = {
            "ffmpeg", "-y", "-loglevel", "error",
            "-protocol_whitelist", "file",
            "-i", ffmpeg_local_path(video_path),
            "-protocol_whitelist", "file",
            "-i", ffmpeg_local_path(audio_path),
            "-map", "0:v:0", "-map", "1:a:0",
            "-c:v", "copy",
            "-c:a", attempt == 0 ? "copy" : "aac",
            ffmpeg_local_path(tmp_path)};
        add_ffmpeg_size_cap(args, limit);
        int rc = run_ffmpeg(args);
        if (rc < 0) break;  // ffmpeg not started: retrying cannot help
        if (rc == 0 && claimed_temp_intact(tmp) &&
            ffmpeg_output_ok(tmp_path) &&
            ffmpeg_output_within(tmp_path, limit) &&
            rename_replace(tmp_path, out_path))
            return true;
    }
    std::error_code ec;
    std::filesystem::remove(tmp_path, ec);
    return false;
}


// ffmpeg audio encoder arguments per target format. mp3 keeps
// yt-dlp's default -q:a 5 (libmp3lame VBR); there is no faster
// preset at the same quality, so speed comes from overlapping
// the encode with the download (below), not from settings.
std::vector<std::string> audio_codec_args(const std::string& format) {
    if (format == "mp3") return {"-codec:a", "libmp3lame", "-q:a", "5"};
    if (format == "wav") return {"-codec:a", "pcm_s16le"};
    if (format == "m4a") return {"-codec:a", "aac", "-b:a", "192k"};
    if (format == "opus") return {"-codec:a", "libopus", "-b:a", "160k"};
    if (format == "flac") return {"-codec:a", "flac"};
    return {};
}

std::string audio_out_path(const std::string& in_path,
                           const std::string& format) {
    // format is whitelist-validated by callers; sanitize anyway so
    // it can never inject separators into the output path.
    std::string out_path = in_path;
    size_t dot = out_path.rfind('.');
    size_t slash = out_path.find_last_of("/\\");
    if (dot != std::string::npos &&
        (slash == std::string::npos || dot > slash))
        out_path = out_path.substr(0, dot);
    return out_path + "." + sanitize_ext(format);
}

// Convert a downloaded file to an audio format with ffmpeg.
// Returns the output path, or empty on failure.
std::string convert_audio_with_ffmpeg(
    const std::string& in_path, const std::string& format,
    const std::optional<std::int64_t>& limit = std::nullopt) {
    if (!valid_audio_format(format) || format == "best") return "";
    if (looks_like_ffmpeg_playlist(in_path) ||
        unsafe_existing_file(in_path) ||
        has_image_sequence_pattern(in_path))
        return "";
    std::string out_path = audio_out_path(in_path, format);
    if (out_path == in_path) return out_path;
    // Temp sibling + rename: a symlink pre-planted at the derived
    // conversion path is replaced, never truncated through.
    ClaimedTemp tmp = claim_temp_sibling(out_path);
    std::string tmp_path = tmp.path;
    if (tmp_path.empty()) return "";
    std::vector<std::string> args = {"ffmpeg", "-y", "-loglevel", "error",
                                     "-protocol_whitelist", "file",
                                     "-i", ffmpeg_local_path(in_path),
                                     "-vn"};
    auto codec = audio_codec_args(format);
    args.insert(args.end(), codec.begin(), codec.end());
    args.push_back(ffmpeg_local_path(tmp_path));
    add_ffmpeg_size_cap(args, limit);
    int rc = run_ffmpeg(args);
    if (rc == 0 && claimed_temp_intact(tmp) &&
        ffmpeg_output_ok(tmp_path) &&
        ffmpeg_output_within(tmp_path, limit) &&
        rename_replace(tmp_path, out_path))
        return out_path;
    std::error_code ec;
    std::filesystem::remove(tmp_path, ec);
    return "";
}

// Download one format straight into ffmpeg's stdin, converting
// while later chunks are still in flight (-x). mp3 encoding of a
// 3:33 track takes ~2.3s here, most of which used to run after
// the download finished. Returns the output path, or empty on
// any failure (caller falls back to download-then-convert; that
// also covers containers ffmpeg cannot probe from a pipe, e.g.
// mp4 with the moov atom at the end).
std::string download_and_convert_audio(
    const Value& info, const Value& fmt, const std::string& path,
    const std::string& format, const CliDeps& deps, std::ostream& err,
    const std::optional<std::int64_t>& max_filesize = std::nullopt,
    bool* max_filesize_exceeded = nullptr) {
    std::string protocol = format_protocol(fmt);
    const Value* fragments = fmt.find("fragments");
    if ((!deps.download_stream && !deps.download_stream_capped) ||
        !valid_audio_format(format) ||
        format == "best" ||
        (protocol != "https" && protocol != "http" && !protocol.empty()) ||
        (fragments && fragments->is_array() &&
         !fragments->as_array().empty()))
        return "";
    if (max_filesize && *max_filesize < 0) {
        if (max_filesize_exceeded) *max_filesize_exceeded = true;
        return "";
    }
    std::string out_path = audio_out_path(path, format);
    if (out_path == path) return "";
    ClaimedTemp tmp = claim_temp_sibling(out_path);
    std::string tmp_path = tmp.path;
    if (tmp_path.empty()) return "";
    // Whitelist pipe only: the streamed container must not make
    // ffmpeg open file/http references from its metadata.
    std::vector<std::string> args = {"ffmpeg", "-y", "-loglevel", "error",
                                     "-protocol_whitelist", "pipe",
                                     "-i", "pipe:0", "-vn"};
    auto codec = audio_codec_args(format);
    args.insert(args.end(), codec.begin(), codec.end());
    args.push_back(ffmpeg_local_path(tmp_path));
    add_ffmpeg_size_cap(args, max_filesize);
    // Spawn failure (no ffmpeg) returns before any download, so
    // the caller falls back to download-then-convert at once.
    auto child = spawn_streaming_child(args);
    if (!child) {
        std::error_code ec;
        std::filesystem::remove(tmp_path, ec);
        return "";
    }
    std::int64_t streamed = 0;
    auto sink = [&](const char* data, size_t size) {
        streamed += static_cast<std::int64_t>(size);
        if (max_filesize && streamed > *max_filesize) {
            // Abort the transfer mid-stream; the caller must not
            // fall back to download-then-convert and fetch the
            // whole file anyway.
            if (max_filesize_exceeded) *max_filesize_exceeded = true;
            return false;
        }
        return child->write_stdin(data, size);
    };
    std::int64_t last_shown = -1;
    auto progress = [&](std::int64_t done, std::int64_t total) {
        if (done != total && last_shown >= 0 &&
            done - last_shown < 256 * 1024)
            return;
        last_shown = done;
        err << (deps.progress_with_newline ? "" : "\r")
            << "[download] "
            << (done == 0 ? std::string("0B")
                          : human_bytes(static_cast<double>(done)));
        if (total > 0) {
            char pct[32];
            std::snprintf(pct, sizeof(pct), "%.1f",
                          100.0 * static_cast<double>(done) /
                              static_cast<double>(total));
            err << " / " << human_bytes(static_cast<double>(total))
                << " (" << pct << "%)";
        }
        err << "   " << (deps.progress_with_newline ? "\n" : "") << std::flush;
    };
    std::int64_t expected = static_cast<std::int64_t>(fnum(fmt, "filesize"));
    std::optional<std::int64_t> bytes;
    try {
        bool exceeded = false;
        if (max_filesize && deps.download_stream_capped) {
            bytes = deps.download_stream_capped(
                fstr(fmt, "url"), merge_headers(info, fmt), sink, progress,
                expected > 0 ? expected : -1, *max_filesize, &exceeded);
            if (exceeded && max_filesize_exceeded)
                *max_filesize_exceeded = true;
        } else {
            bytes = deps.download_stream(fstr(fmt, "url"),
                                         merge_headers(info, fmt), sink,
                                         progress,
                                         expected > 0 ? expected : -1);
        }
    } catch (...) {
        // Never leave a zombie / a ffmpeg blocked on stdin,
        // whatever the downloader throws (the child's destructor
        // would also close stdin and reap).
        child->close_stdin();
        (void)child->wait();
        std::error_code ec;
        std::filesystem::remove(tmp_path, ec);
        throw;
    }
    err << "\n";
    child->close_stdin();
    int rc = child->wait();
    if (bytes && rc == 0 && claimed_temp_intact(tmp) &&
        ffmpeg_output_ok(tmp_path) &&
        !ffmpeg_output_within(tmp_path, max_filesize) &&
        max_filesize_exceeded)
        *max_filesize_exceeded = true;
    if (bytes && rc == 0 && claimed_temp_intact(tmp) &&
        ffmpeg_output_ok(tmp_path) &&
        ffmpeg_output_within(tmp_path, max_filesize) &&
        rename_replace(tmp_path, out_path))
        return out_path;
    std::error_code ec;
    std::filesystem::remove(tmp_path, ec);
    return "";
}

int process_video(const Value& info_in, const std::string& extractor,
                  const CliOptions& opts, const CliDeps& deps,
                  std::ostream& out, std::ostream& err) {
    const Value& info = info_in;
    {
        std::string cs = lower(opts.convert_subs);
        if (!cs.empty() && cs != "none" && cs != "ass" && cs != "lrc" &&
            cs != "srt" && cs != "vtt") {
            err << "ERROR: unsupported --convert-subs '" << opts.convert_subs
                << "' (ass, lrc, srt, vtt)\n";
            return 1;
        }
        std::string ct = lower(opts.convert_thumbnails);
        if (!ct.empty() && ct != "none" && ct != "jpg" && ct != "png" &&
            ct != "webp") {
            err << "ERROR: unsupported --convert-thumbnails '"
                << opts.convert_thumbnails << "' (jpg, png, webp)\n";
            return 1;
        }
    }
    if (opts.extract_audio && !opts.audio_format.empty() &&
        !valid_audio_format(lower(opts.audio_format))) {
        err << "ERROR: unsupported --audio-format '" << opts.audio_format
            << "' (mp3, wav, m4a, opus, flac, best)\n";
        return 1;
    }
    if (opts.dump_json || opts.print_json ||
        opts.dump_single_json) {
        out << info.dump() << "\n";
        if (opts.dump_json || opts.dump_single_json) return 0;
    }
    if (opts.list_subs || opts.list_thumbnails) {
        if (opts.list_subs) out << format_subtitles_table(info);
        if (opts.list_thumbnails) out << format_thumbnails_table(info);
        return 0;
    }
    if (opts.get_title || opts.get_id || opts.get_thumbnail ||
        opts.get_description || opts.get_duration) {
        if (opts.get_title) out << fstr(info, "title") << "\n";
        if (opts.get_id) out << fstr(info, "id") << "\n";
        if (opts.get_thumbnail)
            out << fstr(info, "thumbnail") << "\n";
        if (opts.get_description)
            out << fstr(info, "description") << "\n";
        if (opts.get_duration) {
            const Value* d = info.find("duration");
            out << (d && d->is_number()
                        ? std::to_string(
                              static_cast<long long>(d->as_number()))
                        : std::string())
                << "\n";
        }
        if (!opts.get_filename && !opts.get_format &&
            !opts.get_url)
            return 0;
    }
    if (!opts.get_url && !opts.get_filename && !opts.get_format)
        out << format_info_summary(info, extractor);
    auto formats = info_formats(info);
    if (opts.list_formats) {
        out << format_format_table(info);
        if (formats.empty()) {
            err << "ERROR: no downloadable formats found\n";
            return 1;
        }
        return 0;
    }
    // Format selection, including "video+audio" merge specs.
    std::vector<Value> selected;
    std::string spec = trim(opts.format_spec);
    size_t plus = spec.find('+');
    std::string sel_error;
    if (plus != std::string::npos) {
        auto v = select_format(formats, spec.substr(0, plus), &sel_error);
        auto a = v ? select_format(formats, spec.substr(plus + 1), &sel_error)
                   : std::nullopt;
        if (!v || !a) {
            err << "ERROR: " << sel_error << "\n";
            return 1;
        }
        selected = {*v, *a};
    } else {
        auto format = select_format(formats, spec, &sel_error);
        if (!format) {
            err << "ERROR: " << sel_error << "\n";
            return 1;
        }
        selected = {*format};
        std::string b = lower(spec);
        if (b.empty() && opts.extract_audio) {
            // -x with no -f: yt-dlp's default format becomes
            // bestaudio/best, so take the audio-only format
            // directly (251 opus on YouTube) instead of going
            // through the bestvideo+bestaudio merge path below
            // and discarding the video part.
            std::string audio_err;
            if (auto audio = select_format(formats, "bestaudio", &audio_err);
                audio && has_audio(*audio))
                selected = {*audio};
        } else if (b.empty()) {
            // No -f given: yt-dlp's default is bestvideo+bestaudio.
            // When a video-only format beats the best muxed one
            // (YouTube: 2160p video-only vs 360p muxed), merge it
            // with best audio instead of settling for low-res muxed.
            // Explicit "-f best" keeps the single-file muxed choice.
            std::string verr, aerr;
            auto video = select_format(formats, "bestvideo", &verr);
            auto audio = select_format(formats, "bestaudio", &aerr);
            if (video && audio && !has_audio(*video) &&
                !has_video(*audio) &&
                fnum(*video, "height") > fnum(*format, "height"))
                selected = {*video, *audio};
        }
        // Plain "best" landing on a video-only format (no muxed
        // format exists, e.g. niconico): pair it with best audio and
        // merge, like yt-dlp's bestvideo+bestaudio default.
        if (selected.size() == 1 && !opts.extract_audio &&
            (b.empty() || b == "best" || b == "b") &&
            has_video(*format) && !has_audio(*format)) {
            std::string audio_err;
            if (auto audio = select_format(formats, "bestaudio", &audio_err);
                audio && !has_video(*audio))
                selected.push_back(*audio);
        }
    }
    if (opts.get_url || opts.get_filename || opts.get_format) {
        if (opts.get_url)
            for (const auto& f : selected)
                out << fstr(f, "url") << "\n";
        if (opts.get_format)
            for (const auto& f : selected)
                out << fstr(f, "format") << "\n";
        if (opts.get_filename) {
            Value fmt = selected[0];
            if (selected.size() > 1) {
                std::string vext = lower(fstr(fmt, "ext"));
                fmt.set("ext",
                        Value(vext == "webm" ? "mkv" : "mp4"));
            }
            out << output_path_for(opts.output_template, info, fmt)
                << "\n";
        }
        return 0;
    }
    if (opts.simulate) {
        out << "  Selected format:";
        for (size_t i = 0; i < selected.size(); ++i)
            out << (i ? " + " : " ") << fstr(selected[i], "format_id") << " "
                << fstr(selected[i], "ext") << " ("
                << format_protocol(selected[i]) << ")";
        out << "\n";
        if (sidecars_requested(opts))
            out << "  Sidecars: subtitles/thumbnail would be written "
                   "next to the media file\n";
        return 0;
    }
    if (opts.extract_audio && selected.size() > 1)
        selected = {selected[1]};  // audio part only
    // Output path (ext adjusted for HLS concatenation / merging).
    Value fmt = selected[0];
    bool merging = selected.size() > 1;
    std::string protocol = format_protocol(fmt);
    bool is_hls = protocol == "m3u8" || protocol == "m3u8_native";
    if (merging) {
        std::string vext = lower(fstr(fmt, "ext"));
        fmt.set("ext", Value(vext == "webm" ? "mkv" : "mp4"));
    } else if (is_hls) {
        // Concatenated TS unless the playlist carries an fMP4 init;
        // we cannot know before fetching, so name it .ts (playable
        // everywhere; remux with ffmpeg if mp4 is needed).
        if (lower(fstr(fmt, "ext")) != "ts") fmt.set("ext", Value("ts"));
    }
    std::string path = output_path_for(opts.output_template, info, fmt);
    if (!output_path_contained(opts.output_template, path)) {
        err << "ERROR: output path escapes the template directory: "
            << path << "\n";
        return 1;
    }
    std::error_code ec;
    std::filesystem::path fpath(path);
    if (fpath.has_parent_path())
        std::filesystem::create_directories(fpath.parent_path(), ec);
    SidecarFiles sidecars;
    int sidecar_rc = 0;
    std::int64_t sidecar_bytes = 0;
    if (sidecars_requested(opts))
        sidecar_rc = write_sidecars(info, path, opts, deps, out, err,
                                    &sidecars, &sidecar_bytes);
    // --max-filesize is one budget for the whole item: sidecars
    // already written and both merge parts draw from it, so the
    // parts cannot each spend the full limit (2x on disk).
    std::optional<std::int64_t> media_budget;
    if (opts.max_filesize)
        // Clamp at 0: sidecars can already exceed the limit
        // (a pre-existing sidecar is charged at its full
        // size), and a negative budget must read as "spent"
        // on every path below -- download, conversion and
        // mux alike -- never as an inverted/unlimited cap.
        media_budget = std::max<std::int64_t>(
            0, *opts.max_filesize - sidecar_bytes);
    auto finish = [&](const std::string& media_path) {
        int rc = sidecar_rc;
        if (!opts.skip_download)
            rc |= embed_sidecars(media_path, sidecars, opts, out, err);
        return rc;
    };
    if (opts.skip_download) return sidecar_rc;
    // symlink_status, not exists(): a dangling symlink at the
    // destination counts as present (exists() said no, and the
    // download then created the link's outside target).
    if (path_lexists(path) && !opts.force_overwrites) {
        out << "[download] " << path
            << " has already been downloaded (use --force-overwrites)\n";
        if (opts.extract_audio && !path_is_symlink(path)) {
            std::string want = lower(opts.audio_format);
            if (!want.empty() && want != "best" &&
                want != lower(fstr(fmt, "ext"))) {
                std::string converted =
                    convert_audio_with_ffmpeg(path, want, media_budget);
                if (converted.empty()) {
                    err << "ERROR: audio conversion failed (is ffmpeg "
                           "installed?)\n";
                    return 1;
                }
                out << "[ExtractAudio] " << converted << "\n";
                return finish(converted);
            }
        }
        return finish(path);
    }
    err << "[download] Destination: " << path << "\n";
    if (!merging) {
        if (opts.extract_audio) {
            std::string want = lower(opts.audio_format);
            if (!want.empty() && want != "best" &&
                want != lower(fstr(fmt, "ext"))) {
                // Convert while downloading; fall through to the
                // plain path on any failure (except max-filesize,
                // where falling through would download the whole
                // oversized file).
                bool max_exceeded = false;
                std::string converted = download_and_convert_audio(
                    info, selected[0], path, want, deps, err,
                    media_budget, &max_exceeded);
                if (max_exceeded) {
                    err << "ERROR: "
                        << max_filesize_error(*opts.max_filesize) << "\n";
                    return 1;
                }
                if (!converted.empty()) {
                    out << "[ExtractAudio] " << converted << "\n";
                    return finish(converted);
                }
            }
        }
        // Download to a temp sibling, rename over the destination:
        // a pre-planted symlink at path is replaced, not followed,
        // and a failed --force-overwrites keeps the old file.
        std::string tmp_path = make_temp_sibling(path);
        if (tmp_path.empty()) {
            err << "ERROR: cannot create temporary file next to " << path
                << "\n";
            return 1;
        }
        std::string dl_error;
        auto bytes = download_format_to(info, selected[0], tmp_path, deps,
                                        err, &dl_error, media_budget);
        if (!bytes) {
            std::filesystem::remove(tmp_path, ec);
            err << "ERROR: " << dl_error << "\n";
            return 1;
        }
        if (!rename_replace(tmp_path, path)) {
            std::filesystem::remove(tmp_path, ec);
            err << "ERROR: could not move download into place: " << path
                << "\n";
            return 1;
        }
        out << "[download] 100% of " << human_bytes(static_cast<double>(*bytes))
            << " in " << path << "\n";
        if (opts.extract_audio) {
            std::string want = lower(opts.audio_format);
            if (!want.empty() && want != "best" &&
                want != lower(fstr(fmt, "ext"))) {
                err << "[ExtractAudio] Destination: " << want << "\n";
                std::string converted =
                    convert_audio_with_ffmpeg(path, want, media_budget);
                if (converted.empty()) {
                    err << "ERROR: audio conversion failed (is ffmpeg "
                           "installed?)\n";
                    return 1;
                }
                remove_partial_output(fpath.string());
                out << "[ExtractAudio] " << converted << "\n";
                return finish(converted);
            }
        }
        return finish(path);
    }
    // Merge: download both parts, mux with ffmpeg.
    auto part_ext = [](const Value& f) {
        std::string p = format_protocol(f);
        if (p == "m3u8" || p == "m3u8_native") return std::string("ts");
        std::string e = sanitize_ext(fstr(f, "ext"));
        return e.empty() ? std::string("bin") : e;
    };
    // Unpredictable temp names (created O_EXCL): the old fixed
    // "<path>.part-video.<ext>" could be pre-planted as a symlink
    // and the download truncated its target.
    std::string video_part = make_temp_sibling(
        path + ".part-video." + part_ext(selected[0]));
    std::string audio_part = make_temp_sibling(
        path + ".part-audio." + part_ext(selected[1]));
    if (video_part.empty() || audio_part.empty()) {
        if (!video_part.empty()) std::filesystem::remove(video_part, ec);
        if (!audio_part.empty()) std::filesystem::remove(audio_part, ec);
        err << "ERROR: cannot create temporary file next to " << path
            << "\n";
        return 1;
    }
    std::string dl_error, dl_error2;
    std::optional<std::int64_t> vbytes, abytes;
    if (media_budget) {
        // Under a size limit the parts download one after the
        // other against the remaining budget: in parallel each
        // could spend the whole limit before either finished.
        vbytes = download_format_to(info, selected[0], video_part, deps,
                                    err, &dl_error, media_budget);
        if (vbytes) {
            std::optional<std::int64_t> rest = std::max<std::int64_t>(
                0, *media_budget - *vbytes);
            abytes = download_format_to(info, selected[1], audio_part,
                                        deps, err, &dl_error2, rest);
            if (dl_error.empty()) dl_error = dl_error2;
        }
    } else {
        std::ostringstream err_v, err_a;
        std::thread tv([&] {
            vbytes = download_format_to(info, selected[0], video_part, deps,
                                        err_v, &dl_error, media_budget);
        });
        std::thread ta([&] {
            abytes = download_format_to(info, selected[1], audio_part, deps,
                                        err_a, &dl_error2, media_budget);
        });
        tv.join();
        ta.join();
        err << err_v.str() << err_a.str();
        if (dl_error.empty()) dl_error = dl_error2;
    }
    if (!vbytes || !abytes) {
        remove_partial_output(video_part);
        remove_partial_output(audio_part);
        err << "ERROR: " << dl_error << "\n";
        return 1;
    }
    err << "[Merger] Merging formats into \"" << path << "\"\n";
    if (mux_with_ffmpeg(video_part, audio_part, path, media_budget)) {
        remove_partial_output(video_part);
        remove_partial_output(audio_part);
        auto size = std::filesystem::file_size(fpath, ec);
        out << "[download] 100% of "
            << human_bytes(static_cast<double>(size)) << " in " << path
            << "\n";
        return finish(path);
    }
    // No ffmpeg / mux failed: keep the video part rather than lose it.
    err << "WARNING: ffmpeg muxing failed (is ffmpeg installed?); "
           "keeping video-only file\n";
    std::filesystem::remove(audio_part, ec);
    if (!rename_replace(video_part, path)) {
        err << "ERROR: could not move " << video_part << " to " << path
            << "\n";
        return 1;
    }
    out << "[download] 100% (video only) in " << path << "\n";
    return finish(path);
}

int process_info(Value info, const std::string& extractor,
                 const std::string& webpage_url, const CliOptions& opts,
                 const CliDeps& deps, ExtractContext& ctx, std::ostream& out,
                 std::ostream& err, int depth) {
    Resolved r = resolve_info(std::move(info), ctx, extractor);
    if (fstr(r.info, "webpage_url").empty() && !webpage_url.empty())
        r.info.set("webpage_url", Value(webpage_url));
    if (is_playlist(r.info) && !opts.dump_json) {
        const Value* entries = r.info.find("entries");
        std::string title = fstr(r.info, "title");
        out << "[" << r.extractor << "] playlist"
            << (title.empty() ? "" : ": " + title) << " ("
            << (entries ? entries->as_array().size() : 0) << " entries)\n";
        if (!entries || entries->as_array().empty()) {
            err << "ERROR: playlist has no entries\n";
            return 1;
        }
        if (depth > 3) {
            err << "ERROR: playlist nesting too deep\n";
            return 1;
        }
        int rc = 0;
        size_t idx = 0;
        std::vector<Value> ordered = entries->as_array();
        if (opts.playlist_reverse)
            std::reverse(ordered.begin(), ordered.end());
        if (opts.playlist_random) {
            std::mt19937 rng(std::random_device{}());
            std::shuffle(ordered.begin(), ordered.end(), rng);
        }
        for (const auto& entry : ordered) {
            ++idx;
            out << "[download] Processing item " << idx << " of "
                << ordered.size() << "\n";
            // Each entry is a separate item and the previous
            // entry's formats have been discarded, so it gets a
            // fresh manifest budget; within the entry, all of
            // its manifests share the one pool.  (A --dump-json
            // playlist retains every entry at once and does not
            // take this path, so it stays under one budget.)
            ctx.reset_manifest_budget();
            try {
                Value e = entry;
                // Flat entries carry only a URL: extract it.
                if (!fhas(e, "formats") && fstr(e, "_type").empty() &&
                    (!fstr(e, "url").empty() ||
                     !fstr(e, "webpage_url").empty())) {
                    std::string eurl = fstr(e, "url").empty()
                                           ? fstr(e, "webpage_url")
                                           : fstr(e, "url");
                    std::string ie_key = fstr(e, "ie_key");
                    Value url_result = Value::object(
                        {{"_type", Value("url")}, {"url", Value(eurl)}});
                    if (!ie_key.empty())
                        url_result.set("ie_key", Value(ie_key));
                    e = url_result;
                }
                rc |= process_info(e, r.extractor, "", opts, deps, ctx, out,
                                   err, depth + 1);
            } catch (const std::exception& ex) {
                err << "ERROR: " << ex.what() << "\n";
                rc = 1;
            }
        }
        return rc;
    }
    return process_video(r.info, r.extractor, opts, deps, out, err);
}

}  // namespace cli_detail

std::optional<std::shared_ptr<YoutubeDLCookieJar>> load_cli_cookies(
    const CliOptions& opts) {
    if (opts.cookies_file.empty() && opts.cookies_from_browser.empty())
        return std::nullopt;
    auto jar = std::make_shared<YoutubeDLCookieJar>();
    if (!opts.cookies_from_browser.empty()) {
        // SPEC: BROWSER[+KEYRING][:PROFILE][::CONTAINER] (yt-dlp syntax).
        std::string spec_str = opts.cookies_from_browser;
        std::optional<std::string> profile, keyring, container;
        if (size_t p = spec_str.find("::"); p != std::string::npos) {
            container = spec_str.substr(p + 2);
            spec_str = spec_str.substr(0, p);
        }
        std::string browser = spec_str;
        if (size_t p = spec_str.find(':'); p != std::string::npos) {
            browser = spec_str.substr(0, p);
            profile = spec_str.substr(p + 1);
        }
        if (size_t p = browser.find('+'); p != std::string::npos) {
            keyring = browser.substr(p + 1);
            browser = browser.substr(0, p);
        }
        BrowserSpec spec = parse_browser_specification(
            lower(browser), profile, keyring, container);
        // Counts only (incl. undecryptable cookies); never values.
        Logger logger;
        logger.info_fn = [](const std::string& m) {
            std::cerr << "[cookies] " << m << "\n";
        };
        logger.warning_fn = [](const std::string& m) {
            std::cerr << "WARNING: " << m << "\n";
        };
        YoutubeDLCookieJar browser_jar = extract_cookies_from_browser(
            lower(spec.browser_name), spec.profile, logger, spec.keyring,
            spec.container);
        for (const auto& cookie : browser_jar.cookies())
            jar->set_cookie(cookie);
    }
    if (!opts.cookies_file.empty()) {
        jar->set_filename(opts.cookies_file);
        std::error_code ec;
        if (std::filesystem::exists(opts.cookies_file, ec)) {
            try {
                jar->load(opts.cookies_file);
            } catch (const std::exception& ex) {
                throw std::runtime_error("could not load cookies from '" +
                                         opts.cookies_file + "': " + ex.what());
            }
        }
        // Missing file: start empty, save_cli_cookies creates it
        // (yt-dlp --cookies behaviour).
    }
    return jar;
}

void save_cli_cookies(const CliOptions& opts,
                      const std::shared_ptr<YoutubeDLCookieJar>& jar) {
    if (opts.cookies_file.empty() || !jar) return;
    try {
        jar->save(opts.cookies_file);
    } catch (const std::exception& ex) {
        throw std::runtime_error("could not save cookies to '" +
                                 opts.cookies_file + "': " + ex.what());
    }
}

CliDeps make_default_cli_deps(
    const std::string& user_agent,
    std::shared_ptr<YoutubeDLCookieJar> cookie_jar,
    std::optional<double> socket_timeout,
    double sleep_interval_requests, bool progress_with_newline) {
    HttpOptions http_opts;
    http_opts.sleep_interval_requests = sleep_interval_requests;
    http_opts.user_agent = user_agent;
    if (socket_timeout) {
        long secs = static_cast<long>(*socket_timeout);
        http_opts.timeout_sec = secs;
        http_opts.connect_timeout_sec = secs;
    }
    http_opts.cookie_jar = cookie_jar;
    // One session so cookies set during extraction reach downloads.
    auto session = std::make_shared<HttpSession>(http_opts);
    CliDeps deps;
    deps.progress_with_newline = progress_with_newline;
    deps.cookie_jar = session->cookie_jar();
    deps.fetch = session->fetcher();
    if (sleep_interval_requests > 0) {
        auto inner = deps.fetch;
        auto throttle = std::make_shared<RequestThrottle>(
            sleep_interval_requests);
        deps.fetch = [inner, throttle](const FetchRequest& req) {
            using namespace std::chrono;
            double now = duration<double>(
                             steady_clock::now().time_since_epoch())
                             .count();
            double delay = throttle->delay_for_next(now);
            if (delay > 0)
                std::this_thread::sleep_for(
                    duration<double>(delay));
            return inner(req);
        };
    }
    deps.download_file = [session](
                             const std::string& url,
                             const std::map<std::string, std::string>& headers,
                             const std::string& path,
                             const std::function<void(std::int64_t,
                                                      std::int64_t)>& progress) {
        return session->download_file(url, headers, path, progress);
    };
    deps.download_file_sized = [session](
                                   const std::string& url,
                                   const std::map<std::string, std::string>&
                                       headers,
                                   const std::string& path,
                                   const std::function<void(std::int64_t,
                                                            std::int64_t)>&
                                       progress,
                                   std::int64_t expected_size) {
        return session->download_file(url, headers, path, progress,
                                      expected_size);
    };
    deps.download_stream = [session](
                               const std::string& url,
                               const std::map<std::string, std::string>&
                                   headers,
                               const std::function<bool(const char*, size_t)>&
                                   sink,
                               const std::function<void(std::int64_t,
                                                        std::int64_t)>&
                                   progress,
                               std::int64_t expected_size) {
        return session->download_stream(url, headers, sink, progress,
                                        expected_size);
    };
    deps.fetch_latest_release = []() -> std::optional<std::string> {
        HttpOptions o;
        o.timeout_sec = 2;
        o.connect_timeout_sec = 2;
        o.retries = 1;
        HttpSession check_session(o);
        return check_session.get_bytes(
            "https://api.github.com/repos/kubobeem/ytdlp.cpp/"
            "releases/latest",
            {{"Accept", "application/vnd.github+json"},
             {"User-Agent", "ytdlp-cpp/" + cli_version()}});
    };
    deps.get_bytes = [session](
                         const std::string& url,
                         const std::map<std::string, std::string>& headers) {
        return session->get_bytes(url, headers);
    };
    deps.download_file_capped =
        [session](const std::string& url,
                  const std::map<std::string, std::string>& headers,
                  const std::string& path,
                  const std::function<void(std::int64_t, std::int64_t)>&
                      progress,
                  std::int64_t expected_size, std::int64_t max_bytes,
                  bool* max_bytes_exceeded) {
            return session->download_file(url, headers, path, progress,
                                          expected_size, max_bytes,
                                          max_bytes_exceeded);
        };
    deps.download_stream_capped =
        [session](const std::string& url,
                  const std::map<std::string, std::string>& headers,
                  const std::function<bool(const char*, size_t)>& sink,
                  const std::function<void(std::int64_t, std::int64_t)>&
                      progress,
                  std::int64_t expected_size, std::int64_t max_bytes,
                  bool* max_bytes_exceeded) {
            return session->download_stream(url, headers, sink, progress,
                                            expected_size, max_bytes,
                                            max_bytes_exceeded);
        };
    deps.get_bytes_capped =
        [session](const std::string& url,
                  const std::map<std::string, std::string>& headers,
                  std::int64_t max_bytes) {
            return session->get_bytes(url, headers, max_bytes);
        };
    return deps;
}

namespace cli_detail {
int run_cli_inner(const std::vector<std::string>& args, const CliDeps& deps,
                  std::ostream& out, std::ostream& err);
#if defined(_WIN32)
struct CliJob {
    const std::vector<std::string>* args;
    const CliDeps* deps;
    std::ostream* out;
    std::ostream* err;
    int rc = 1;
};
inline thread_local bool cli_in_worker = false;
DWORD WINAPI cli_thread_entry(void* p) {
    cli_in_worker = true;
    auto* job = static_cast<CliJob*>(p);
    try {
        job->rc = run_cli_inner(*job->args, *job->deps, *job->out, *job->err);
    } catch (...) {
        job->rc = 1;
    }
    return 0;
}
#endif
}  // namespace cli_detail

int run_cli(const std::vector<std::string>& args, const CliDeps& deps,
            std::ostream& out, std::ostream& err) {
#if defined(__unix__) || defined(__APPLE__)
    // libstdc++ std::regex matching is recursive (roughly one stack
    // frame per character a greedy quantifier consumes) and
    // stack-overflows (segfault) on large pages -- observed on a
    // 439 KiB TikTok page. Measured 2026-12-25: a greedy pattern
    // over 439 KiB of text needs between 128 and 256 MiB of stack
    // (~0.5 KiB per character), so the default 8 MiB main-thread
    // stack dies on ~16 KiB of greedy run. Since 2026-12-26 the
    // central extractor regex path (PyRegex: _search_regex,
    // findall, valid-URL dispatch) runs on a linear-time Pike VM
    // (linear_regex.hpp), backreference patterns on a
    // step-budgeted backtracking VM, and the worst webpage-wide
    // shapes (data-html, ld+json, iframe src, WebVTT lines) are
    // hand scans, so those no longer recurse at all. What remains
    // on std::regex is the direct sregex_iterator / regex_search
    // sites in individual extractors and core helpers, many over
    // webpage-sized input. Until those are converted too, the
    // whole CLI runs on a thread with a 512 MiB stack, covering a
    // ~1 MiB greedy run. That reservation is virtual address
    // space only: pages are committed on first touch, so RSS
    // grows only by the depth actually reached (a few KiB for
    // ordinary runs). YTDLP_CPP_NO_BIG_STACK (any value) opts out
    // of this thread and of run_with_regex_stack's sized threads
    // (e.g. for address-space-constrained environments), at the
    // risk of the segfault above. If no worker thread can be
    // created at all, fail loudly instead of silently running on
    // the small default stack.
    static thread_local bool in_worker = false;
    if (!in_worker && !std::getenv("YTDLP_CPP_NO_BIG_STACK")) {
        struct Job {
            const std::vector<std::string>* args;
            const CliDeps* deps;
            std::ostream* out;
            std::ostream* err;
            int rc = 1;
        } job{&args, &deps, &out, &err, 1};
        auto entry = [](void* p) -> void* {
            in_worker = true;
            auto* job = static_cast<Job*>(p);
            try {
                job->rc = run_cli_inner(*job->args, *job->deps, *job->out,
                                        *job->err);
            } catch (...) {
                job->rc = 1;
            }
            return nullptr;
        };
        // One attempt at the full 512 MiB. No halved-stack retry:
        // a worker that starts on 128/32 MiB still segfaults on
        // the page sizes the 512 MiB stack exists for, just later
        // and less predictably -- failing loudly here (with the
        // YTDLP_CPP_NO_BIG_STACK opt-out named) beats running an
        // execution whose stack does not meet the requirement.
        // pthread_attr_setstacksize's return is checked for the
        // same reason: an ignored refusal would silently create
        // the thread on the default stack.
        {
            pthread_attr_t attr;
            if (pthread_attr_init(&attr) == 0) {
                bool sized = pthread_attr_setstacksize(
                                 &attr, size_t(512) << 20) == 0;
                pthread_t thread;
                bool created =
                    sized &&
                    pthread_create(&thread, &attr, entry, &job) == 0;
                pthread_attr_destroy(&attr);
                if (created) {
                    pthread_join(thread, nullptr);
                    return job.rc;
                }
            }
        }
        err << "ERROR: cannot create a worker thread with a large "
               "enough stack; set YTDLP_CPP_NO_BIG_STACK=1 to run "
               "on the default stack at the risk of crashing on "
               "large pages\n";
        return 1;
    }
#elif defined(_WIN32)
    // Same 512 MiB stack as the POSIX branch above (Windows'
    // default thread stack is ~1 MiB, even easier to overflow
    // with recursive std::regex). dwStackSize is a reservation;
    // pages commit on touch. YTDLP_CPP_NO_BIG_STACK opts out.
    if (!cli_in_worker && !std::getenv("YTDLP_CPP_NO_BIG_STACK")) {
        CliJob job{&args, &deps, &out, &err, 1};
        // One attempt at the full 512 MiB, no halved-stack retry
        // (see the POSIX branch above).
        {
            HANDLE thread = CreateThread(nullptr, size_t(512) << 20,
                                         cli_thread_entry, &job,
                                         STACK_SIZE_PARAM_IS_A_RESERVATION,
                                         nullptr);
            if (thread) {
                WaitForSingleObject(thread, INFINITE);
                CloseHandle(thread);
                return job.rc;
            }
        }
        err << "ERROR: cannot create a worker thread with a large "
               "enough stack; set YTDLP_CPP_NO_BIG_STACK=1 to run "
               "on the default stack at the risk of crashing on "
               "large pages\n";
        return 1;
    }
#endif
    return run_cli_inner(args, deps, out, err);
}

namespace cli_detail {
int run_cli_inner(const std::vector<std::string>& args, const CliDeps& deps,
                  std::ostream& out, std::ostream& err) {
    CliParseResult parsed = parse_cli_args(args);
    if (!parsed.options) {
        err << "ERROR: " << parsed.error << "\n\n" << cli_help_text();
        return 2;
    }
    CliOptions opts = *parsed.options;
    if (!opts.batch_file.empty()) {
        std::vector<std::string> lines;
        if (opts.batch_file == "-") {
            std::string line;
            while (std::getline(std::cin, line)) lines.push_back(line);
        } else {
            std::ifstream in(opts.batch_file);
            if (!in) {
                err << "ERROR: could not open batch file: "
                    << opts.batch_file << "\n";
                return 2;
            }
            std::string line;
            while (std::getline(in, line)) lines.push_back(line);
        }
        for (auto& line : lines) {
            std::string t = trim(line);
            if (t.empty() || t[0] == '#' || t[0] == ';' ||
                t[0] == ']')
                continue;
            opts.urls.push_back(t);
        }
    }
    if (opts.help) {
        out << cli_help_text();
        return 0;
    }
    if (opts.version) {
        out << cli_version_text() << "\n";
        return 0;
    }
    if (opts.list_extractors || opts.list_extractor_descriptions) {
        // No per-extractor description text is ported yet;
        // --extractor-descriptions prints the same keys
        // (divergence, see batch report).
        for (const auto& ie : all_extractors())
            out << ie->ie_key() << "\n";
        return 0;
    }
    if (opts.list_impersonate_targets) {
        out << "No impersonate targets available\n";
        return 0;
    }
    if (opts.urls.empty()) {
        err << "ERROR: no URL given\n\n" << cli_help_text();
        return 2;
    }
    maybe_warn_outdated(opts, deps, err);
    int rc = 0;
    bool first_url = true;
    for (const std::string& raw_url : opts.urls) {
        if (!first_url && opts.sleep_interval > 0) {
            double secs = opts.sleep_interval;
            if (opts.max_sleep_interval > secs) {
                std::mt19937 rng(std::random_device{}());
                std::uniform_real_distribution<double> dist(
                    secs, opts.max_sleep_interval);
                secs = dist(rng);
            }
            std::this_thread::sleep_for(
                std::chrono::duration<double>(secs));
        }
        first_url = false;
        std::string url_error;
        auto url = normalize_url(raw_url, &url_error);
        if (!url) {
            err << "ERROR: " << url_error << "\n";
            rc = 1;
            continue;
        }
        try {
            // Downloader/extractor params: --max-filesize reaches
            // the library downloaders as params["max_filesize"]
            // (bytes); the CLI's own download paths enforce the
            // same limit in download_format_to.
            Value params = Value::object({});
            {
                // --date/--dateafter/--datebefore -> daterange
                // "YYYYMMDD-YYYYMMDD" (open ends use the
                // upstream epoch/today bounds via empty side
                // handling in DateRange: use 00010101/99991231).
                auto norm_date = [](std::string d) {
                    d.erase(std::remove(d.begin(), d.end(), '-'),
                            d.end());
                    return d;
                };
                if (!opts.date.empty())
                    params.set("daterange",
                               Value(norm_date(opts.date)));
                else if (!opts.dateafter.empty() ||
                         !opts.datebefore.empty()) {
                    std::string lo = opts.dateafter.empty()
                                         ? "00010101"
                                         : norm_date(opts.dateafter);
                    std::string hi = opts.datebefore.empty()
                                         ? "99991231"
                                         : norm_date(opts.datebefore);
                    params.set("daterange", Value(lo + "-" + hi));
                }
            }
            if (!opts.download_sections.empty()) {
                std::vector<Value> secs;
                for (const auto& sec : opts.download_sections)
                    secs.push_back(Value(sec));
                params.set("download_ranges", Value(Value::Array(secs)));
            }
            if (opts.sleep_interval_requests > 0)
                params.set("sleep_interval_requests",
                           Value(opts.sleep_interval_requests));
            if (opts.consoletitle)
                params.set("consoletitle", Value(true));
            if (opts.progress_with_newline)
                params.set("progress_with_newline", Value(true));
            params.set("continue_dl", Value(opts.continue_dl));
            if (opts.add_metadata)
                params.set("addmetadata", Value(true));
            if (opts.add_chapters)
                params.set("addchapters", Value(true));
            if (opts.embed_info_json)
                params.set("embed_infojson", Value(true));
            if (opts.split_chapters)
                params.set("split_chapters", Value(true));
            if (!opts.audio_quality.empty())
                params.set("audioquality", Value(opts.audio_quality));
            if (!opts.remux_video.empty())
                params.set("remuxvideo", Value(opts.remux_video));
            if (!opts.recode_video.empty())
                params.set("recodevideo", Value(opts.recode_video));
            if (!opts.concat_playlist.empty())
                params.set("concat_playlist",
                           Value(opts.concat_playlist));
            {
                auto set_list = [&params](
                                    const char* key,
                                    const std::vector<std::string>& xs) {
                    if (xs.empty()) return;
                    std::vector<Value> vs;
                    for (const auto& x : xs) vs.push_back(Value(x));
                    params.set(key, Value(Value::Array(vs)));
                };
                set_list("sponsorblock_mark", opts.sponsorblock_mark);
                set_list("sponsorblock_remove",
                         opts.sponsorblock_remove);
                set_list("parse_metadata", opts.parse_metadata);
                set_list("breaking_match_filter",
                         opts.break_match_filters);
                set_list("exec_before_dl_cmd", opts.exec_before_dl_cmd);
                set_list("js_runtimes", opts.js_runtimes);
                set_list("remote_components", opts.remote_components);
            }
            if (!opts.sponsorblock_api.empty())
                params.set("sponsorblock_api",
                           Value(opts.sponsorblock_api));
            if (opts.no_sponsorblock)
                params.set("no_sponsorblock", Value(true));
            if (!opts.load_info_filename.empty())
                params.set("load_info_filename",
                           Value(opts.load_info_filename));
            if (opts.debug_printtraffic)
                params.set("debug_printtraffic", Value(true));
            if (opts.legacy_server_connect)
                params.set("legacy_server_connect", Value(true));
            if (opts.ap_list_mso)
                params.set("ap_list_mso", Value(true));
            if (opts.dump_intermediate_pages)
                params.set("dump_intermediate_pages", Value(true));
            if (opts.load_pages)
                params.set("load_pages", Value(true));
            if (opts.rm_cachedir)
                params.set("rm_cachedir", Value(true));
            if (opts.update_self)
                params.set("update_self", Value(true));
            // NOTE: recorded for parity only. Certificate
            // verification is NOT disabled (security boundary);
            // see divergence note in the batch report.
            if (opts.no_check_certificate)
                params.set("no_check_certificate", Value(true));
            if (opts.useid) params.set("useid", Value(true));
            if (opts.max_filesize)
                params.set("max_filesize",
                           Value(static_cast<long long>(*opts.max_filesize)));
            ExtractContext ctx = make_context(
                deps.fetch, params,
                [&err](const std::string& msg) {
                    err << "WARNING: " << msg << "\n";
                },
                [&err](const std::string& msg) { err << msg << "\n"; });
            std::string extractor;
            if (InfoExtractor* ie = find_extractor(*url))
                extractor = ie->ie_key();
            Value info = extract_url(*url, ctx);
            rc |= process_info(info, extractor, *url, opts, deps, ctx, out,
                               err, 0);
        } catch (const UnsupportedError& ex) {
            err << "ERROR: " << ex.what() << "\n";
            rc = 1;
        } catch (const std::exception& ex) {
            std::string msg = ex.what();
            err << "ERROR: " << (msg.empty() ? "extraction failed" : msg)
                << "\n";
            // Login/age/bot restrictions: point at the cookie options
            // (or at stale cookies when they were already supplied).
            std::string low = lower(msg);
            bool restricted =
                low.find("sign in") != std::string::npos ||
                low.find("age") != std::string::npos ||
                low.find("private video") != std::string::npos ||
                low.find("members-only") != std::string::npos ||
                low.find("members only") != std::string::npos ||
                low.find("not a bot") != std::string::npos ||
                low.find("login") != std::string::npos;
            if (restricted) {
                if (opts.cookies_file.empty() &&
                    opts.cookies_from_browser.empty())
                    err << "Hint: this content may require a logged-in "
                           "session. Pass cookies from your browser with "
                           "--cookies-from-browser chrome (or firefox), "
                           "or a Netscape cookies.txt with --cookies "
                           "FILE.\n";
                else
                    err << "Hint: cookies were supplied but the site "
                           "still refused; they may be expired or from "
                           "an account without access. Re-export fresh "
                           "cookies and retry.\n";
            }
            rc = 1;
        } catch (...) {
            err << "ERROR: unknown extraction failure for " << raw_url << "\n";
            rc = 1;
        }
    }
    return rc;
}

}  // namespace cli_detail


}  // namespace ytdlp
