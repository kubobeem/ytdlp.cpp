// Download, ffmpeg/process handling and the CLI runner.
// ytdlp-cpp CLI implementation. See cli.hpp.
#include "cli.hpp"
#include "cli_internal.hpp"
#include "cache.hpp"
#include "remote_components.hpp"
#include "pp_exec.hpp"    // --exec validation/expansion/shell runner
#include "cli_wire_auth.hpp"
#include "cli_wire_download.hpp"
#include "pp_ffmpeg.hpp"  // looks_like_ffmpeg_playlist
#include "utils_networking.hpp"  // resolve_proxies
#include "pp_modify_chapters.hpp"
#include "pp_sponsorblock.hpp"
#include "downloader_soop.hpp"  // soopvod cookie refresh

#include <algorithm>
#include <array>
#include <atomic>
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
#include <limits>
#include <memory>
#include <mutex>
#include <random>
#include <set>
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
#include "downloader_external.hpp"
#include "downloader_registry.hpp"
#include "cli_wire_general.hpp"
#include "cli_wire_write.hpp"
#include "extractor_base.hpp"
#include "update.hpp"
#include "process_runner.hpp"
#include "http_fetcher.hpp"
#include "utils_date.hpp"
#include "utils_errors.hpp"
#include "utils_networking.hpp"  // strip_sensitive_headers_cross_origin
#include "utils_str.hpp"  // --encoding / --bidi-workaround helpers
#include "utils_misc.hpp"   // replace_extension, expand_path
#include "utils_url.hpp"    // iri_to_uri (link files)
#include <regex>


namespace ytdlp {
// YoutubeDL::sanitize_info is declared here instead of including
// youtubedl.hpp, whose InfoExtractor definition conflicts with
// extractor_base.hpp's (both included by this TU).
class YoutubeDL {
  public:
    static Value sanitize_info(const Value& info_dict,
                               bool remove_private_keys = false);
};
using namespace cli_detail;
namespace cli_detail {

// Format filesize is remote metadata (a double; JSON can carry
// 1e308, a string field "inf"/"nan" via fnum).  Casting that
// straight to int64 is UB, and a merely huge hint must not reach
// ftruncate/chunk arithmetic at face value.  Clamp to the same
// 9e18 ceiling the downloader params use; <=0/non-finite = unknown.
std::int64_t expected_filesize(const Value& fmt) {
    double d = fnum(fmt, "filesize");
    if (!std::isfinite(d) || d <= 0) return -1;
    if (d > 9.0e18) d = 9.0e18;
    return static_cast<std::int64_t>(d);
}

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

std::string min_filesize_error(std::int64_t size, std::int64_t limit) {
    return "File is smaller than min-filesize (" +
           std::to_string(size) + " bytes < " +
           std::to_string(limit) + " bytes). Aborting.";
}

// --max-downloads counting state, shared across playlist
// entries and input URLs of one run (reset per input URL
// under --break-per-input by run_cli_inner).
struct LimitsState {
    std::int64_t num_downloads = 0;
    bool max_reached = false;
};
// True when counting one more item reaches --max-downloads
// (0 = unlimited, upstream `params.get('max_downloads') or
// 'inf'`; negative reaches on the first counted item).
bool max_downloads_reached_after(const CliOptions& opts,
                                 const LimitsState& state) {
    return opts.max_downloads && *opts.max_downloads != 0 &&
           state.num_downloads + 1 >= *opts.max_downloads;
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

// Effective -N worker count: at least 1, at most 32, never more
// than the item count (mirrors FragmentFD's kMaxWorkers cap).
int concurrent_workers(int requested, size_t items) {
    long long w = requested < 1 ? 1 : requested;
    if (w > 32) w = 32;
    if (w > static_cast<long long>(items)) w = static_cast<long long>(items);
    return static_cast<int>(w < 1 ? 1 : w);
}

// Fetch urls[begin, end) with up to `workers` threads into ordered
// slots.  Exceptions from deps become empty slots (fail-closed:
// the caller reports the first failure in index order after
// writing the successful prefix).  Callers use this only without
// --max-filesize: under a byte budget each fetch is capped at the
// remaining budget, and parallel windows would multiply the
// in-flight transfer past that cap, so those paths stay
// sequential.  deps.get_bytes must be thread-safe when workers>1
// (the real HttpSession deps are: cookie jar is mutex-guarded and
// each request owns its transfer state).
std::vector<std::optional<std::string>> fetch_window_parallel(
    const CliDeps& deps, const std::vector<std::string>& urls,
    const std::map<std::string, std::string>& headers,
    const std::string& base_url, size_t begin, size_t end,
    int workers) {
    std::vector<std::optional<std::string>> slots(end - begin);
    if (begin >= end) return slots;
    int w = concurrent_workers(workers, end - begin);
    if (w <= 1) {
        for (size_t i = begin; i < end; ++i) {
            try {
                slots[i - begin] = deps.get_bytes(
                    urls[i], strip_sensitive_headers_cross_origin(
                                 headers, base_url, urls[i]));
            } catch (...) {
                slots[i - begin] = std::nullopt;
            }
        }
        return slots;
    }
    std::atomic<size_t> next{begin};
    std::vector<std::thread> pool;
    pool.reserve(static_cast<size_t>(w));
    for (int t = 0; t < w; ++t) {
        pool.emplace_back([&] {
            while (true) {
                size_t i = next.fetch_add(1);
                if (i >= end) return;
                try {
                    slots[i - begin] = deps.get_bytes(
                    urls[i], strip_sensitive_headers_cross_origin(
                                 headers, base_url, urls[i]));
                } catch (...) {
                    slots[i - begin] = std::nullopt;
                }
            }
        });
    }
    for (auto& t : pool) t.join();
    return slots;
}

// Effective -N as int for the CLI loops: the parsed value is
// already positive and capped at INT32_MAX; clamp defensively
// for programmatic CliOptions.
int effective_concurrent(long long v) {
    if (v < 1) return 1;
    if (v > 2147483647LL) return 2147483647;
    return static_cast<int>(v);
}

// One progress reporter for all CLI download paths (HTTP, HLS,
// fragments, streaming -x): --no-progress suppression,
// --progress-delta throttling (finished always shows) and the
// 'download' --progress-template, over the existing
// CR/newline behaviour (deps.progress_with_newline).
struct ProgressReporter {
    const CliDeps& deps;
    std::ostream& err;
    Value info;
    std::string filename;
    std::chrono::steady_clock::time_point next{};
    bool started = false;

    void emit(const std::string& default_text, std::int64_t done,
              std::int64_t total, std::int64_t frag_index = -1,
              std::int64_t frag_count = -1, bool finished = false) {
        if (deps.noprogress) return;
        if (!finished && deps.progress_delta > 0) {
            auto now = std::chrono::steady_clock::now();
            if (started && now < next) return;
            started = true;
            next = now + std::chrono::duration_cast<
                             std::chrono::steady_clock::duration>(
                             std::chrono::duration<double>(
                                 deps.progress_delta));
        }
        std::string text = default_text;
        auto tmpl = deps.progress_template.find("download");
        bool has_tmpl = tmpl != deps.progress_template.end() &&
                        !tmpl->second.empty();
        if (has_tmpl) {
            // Flat dotted keys: %(info.title)s / %(progress.eta)s
            // resolve through expand_output_template's exact-field
            // lookup; %s values are metadata-sanitized there and
            // the whole line is log-sanitized below.
            Value flat = Value::object({});
            for (const char* k :
                 {"title", "id", "ext", "uploader", "webpage_url"})
                flat.set(std::string("info.") + k, Value(fstr(info, k)));
            std::string inner = default_text;
            if (starts_with(inner, "[download] "))
                inner = inner.substr(11);
            flat.set("progress._default_template", Value(inner));
            flat.set("progress.downloaded_bytes",
                     Value(static_cast<long long>(done)));
            flat.set("progress.total_bytes",
                     Value(static_cast<long long>(total)));
            flat.set("progress.total_bytes_estimate",
                     Value(static_cast<long long>(total)));
            flat.set("progress.filename", Value(filename));
            flat.set("progress.status",
                     Value(finished ? "finished" : "downloading"));
            flat.set("progress._downloaded_bytes_str",
                     Value(human_bytes(static_cast<double>(done))));
            flat.set("progress._total_bytes_str",
                     Value(human_bytes(static_cast<double>(total))));
            char pct[32];
            if (total > 0)
                std::snprintf(pct, sizeof(pct), "%.1f%%",
                              100.0 * static_cast<double>(done) /
                                  static_cast<double>(total));
            else
                std::snprintf(pct, sizeof(pct), "NA%%");
            flat.set("progress._percent_str", Value(std::string(pct)));
            if (frag_index >= 0) {
                flat.set("progress.fragment_index",
                         Value(static_cast<long long>(frag_index)));
                flat.set("progress.fragment_count",
                         Value(static_cast<long long>(frag_count)));
            }
            text = expand_output_template(tmpl->second, flat,
                                          Value::object({}));
        }
        err << (deps.progress_with_newline ? "" : "\r")
            << sanitize_log_text(text) << (has_tmpl ? "" : "   ")
            << (deps.progress_with_newline ? "\n" : "") << std::flush;
    }
    // The blank line that ends a CR progress run (existing shape).
    void finish_line() {
        if (!deps.noprogress) err << "\n";
    }
};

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
    const std::optional<std::int64_t>& max_filesize = std::nullopt,
    int concurrent_fragments = 1,
    const Value& info = Value::object({}),
    bool allow_unplayable_formats = false, bool test = false) {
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
    // Headers as scoped to media_url. Key/init/segment targets
    // must chain from this, not the original headers: with a
    // cross-origin variant, stripping original headers against
    // media_url alone would hand the master origin's sensitive
    // headers to a same-origin-as-variant segment (sec01).
    std::map<std::string, std::string> media_headers = headers;
    if (pl.is_master) {
        if (pl.variants.empty()) return fail("HLS master playlist has no variants");
        auto best = std::max_element(
            pl.variants.begin(), pl.variants.end(),
            [](const HlsPlaylist::Variant& a, const HlsPlaylist::Variant& b) {
                if (a.height != b.height) return a.height < b.height;
                return a.bandwidth < b.bandwidth;
            });
        media_url = best->url;
        media_headers =
            strip_sensitive_headers_cross_origin(headers, url, media_url);
        text = fetch_bytes_capped(deps, media_url, media_headers,
                                  64 << 20);
        if (!text) return fail("failed to fetch HLS media playlist: " + media_url);
        pl = parse_hls_playlist(*text, media_url);
    }
    if (pl.segments.empty()) return fail("HLS playlist has no segments");
    // --test: only the first fragment (upstream HlsFD
    // fragments[:1]); the init segment is still fetched.
    if (test) pl.segments.resize(1);
    if (!pl.ended)
        return fail("live HLS streams are not supported yet");
    if (!pl.key_method.empty() && pl.key_method != "NONE" &&
        pl.key_method != "AES-128" && !allow_unplayable_formats)
        return fail("unsupported HLS encryption: " + pl.key_method);
    // --allow-unplayable-formats: upstream HlsFD.can_download
    // returns true and the encrypted segments are downloaded
    // raw (only AES-128 is ever decrypted); same here. The key
    // URI of an unsupported method is never fetched.
    std::optional<std::string> key;
    if (pl.key_method == "AES-128") {
        if (!pl.key_url) return fail("HLS AES-128 key URI missing");
        key = fetch_bytes_capped(
            deps, *pl.key_url,
            strip_sensitive_headers_cross_origin(media_headers, media_url,
                                                 *pl.key_url),
            1024);
        if (!key || key->size() != 16)
            return fail("failed to fetch HLS AES-128 key");
    }
    std::unique_ptr<std::FILE, decltype(&std::fclose)> fp(
        open_output_nofollow(path), &std::fclose);
    if (!fp) return fail("cannot open output file: " + path);
    ProgressReporter reporter{deps, err, info, path};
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
        auto init_headers = strip_sensitive_headers_cross_origin(
            media_headers, media_url, *pl.init_url);
        auto init = max_filesize
                        ? fetch_bytes_capped(deps, *pl.init_url,
                                             init_headers,
                                             *max_filesize - total, &over)
                        : deps.get_bytes(*pl.init_url, init_headers);
        if (over) return fail(max_filesize_error(*max_filesize));
        if (!init) return fail("failed to download HLS init segment");
        if (max_filesize &&
            total + static_cast<std::int64_t>(init->size()) > *max_filesize)
            return fail(max_filesize_error(*max_filesize));
        if (!write(*init))
            return fail("failed to download HLS init segment");
    }
    // -N: fetch a window of segments in parallel, decrypt/write
    // strictly in playlist order.  Under --max-filesize the
    // window is 1 so each transfer stays capped at the exact
    // remaining budget (see fetch_window_parallel).
    std::vector<std::string> seg_urls;
    seg_urls.reserve(pl.segments.size());
    for (const auto& s : pl.segments) seg_urls.push_back(s.url);
    int workers = max_filesize
                      ? 1
                      : concurrent_workers(concurrent_fragments,
                                           pl.segments.size());
    for (size_t begin = 0; begin < pl.segments.size();
         begin += static_cast<size_t>(workers)) {
        size_t end = std::min(pl.segments.size(),
                              begin + static_cast<size_t>(workers));
        std::vector<std::optional<std::string>> window;
        if (!max_filesize)
            window = fetch_window_parallel(deps, seg_urls, headers,
                                           media_url, begin, end,
                                           workers);
        for (size_t i = begin; i < end; ++i) {
        bool over = false;
        // Encrypted segments carry up to one AES block of
        // padding over the plaintext budget.
        auto seg_headers = strip_sensitive_headers_cross_origin(
            media_headers, media_url, pl.segments[i].url);
        auto seg = max_filesize
                       ? fetch_bytes_capped(
                             deps, pl.segments[i].url, seg_headers,
                             *max_filesize - total + (key ? 16 : 0), &over)
                       : window[i - begin];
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
        reporter.emit("[download] HLS segment " +
                          std::to_string(i + 1) + "/" +
                          std::to_string(pl.segments.size()) + " (" +
                          human_bytes(static_cast<double>(total)) + ")",
                      total, 0, static_cast<std::int64_t>(i + 1),
                      static_cast<std::int64_t>(pl.segments.size()),
                      i + 1 == pl.segments.size());
    }
    reporter.finish_line();
        }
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

// ---- --check-formats / --check-all-formats / --no-check-formats ----
// Upstream YoutubeDL._check_formats test-downloads each format
// (dl(test=True), first _TEST_FILE_SIZE=10241 bytes, discarded).
// The CLI probe is the same shape through CliDeps::probe_url:
// one bounded request with exactly the headers/cookies a
// download of that format would send (merge_headers + session
// jar), so checking never widens the credential boundary, and
// the discarded prefix is not charged to --max-filesize (the
// upstream test params likewise drop max_filesize). Only
// http(s) URLs are probed: a format this CLI cannot download
// anyway (rtmp, ftp, file without --enable-file-urls, no URL)
// counts as not working, data: counts as working without any
// request, and file: is never read by the probe.
bool format_needs_testing(const Value& f) {
    const Value* drm = f.find("has_drm");
    if (drm && drm->truthy()) return true;
    const Value* nt = f.find("__needs_testing");
    return nt && nt->truthy();
}

std::string format_probe_url(const Value& fmt) {
    const Value* fragments = fmt.find("fragments");
    if (fragments && fragments->is_array() &&
        !fragments->as_array().empty()) {
        const Value& frag = fragments->as_array()[0];
        std::string furl = fstr(frag, "url");
        if (!furl.empty()) return furl;
        std::string path = fstr(frag, "path");
        if (!path.empty()) return resolve_url(fstr(fmt, "url"), path);
    }
    std::string protocol = format_protocol(fmt);
    if ((protocol == "http_dash_segments" ||
         protocol == "http_dash_segments_generator" ||
         protocol == "f4m" || protocol == "ism") &&
        !fstr(fmt, "manifest_url").empty())
        return fstr(fmt, "manifest_url");
    return fstr(fmt, "url");
}

bool probe_format(const Value& info, const Value& fmt,
                  const CliOptions& opts, const CliDeps& deps) {
    if (const Value* working = fmt.find("__working");
        working && !working->is_null())
        return working->truthy();  // upstream cache, no request
    std::string url = format_probe_url(fmt);
    std::string low = lower(url);
    if (starts_with(low, "data:")) return true;
    if (starts_with(low, "file:"))
        return opts.enable_file_urls;  // never read by the probe
    if (!starts_with(low, "http://") && !starts_with(low, "https://"))
        return false;
    auto headers = merge_headers(info, fmt);
    bool has_range = false;
    for (const auto& [k, v] : headers) {
        (void)v;
        if (lower(k) == "range") has_range = true;
    }
    if (!has_range) headers["Range"] = "bytes=0-10240";
    try {
        if (deps.probe_url) return deps.probe_url(url, headers);
        if (deps.get_bytes_capped)
            return deps.get_bytes_capped(url, headers, 10241)
                .has_value();
        if (deps.get_bytes) return deps.get_bytes(url, headers).has_value();
    } catch (...) {
        return false;  // a throwing probe is a failed format
    }
    return false;
}

// Probe one format with upstream's screen messages. warning=true
// reports failures as WARNING (selection path), false as [info]
// (--check-all-formats in process_video_result). Results are
// cached in *cache by format_id+url (upstream __working), so a
// format picked by several selector passes is probed once.
bool check_one_format(const Value& info, const Value& fmt,
                      const CliOptions& opts, const CliDeps& deps,
                      std::ostream& screen, std::ostream& err,
                      bool warning,
                      std::map<std::string, bool>* cache) {
    std::string key = fstr(fmt, "format_id") + "\n" + fstr(fmt, "url");
    if (cache) {
        if (auto it = cache->find(key); it != cache->end())
            return it->second;
    }
    bool preset = false;
    if (const Value* w = fmt.find("__working"); w && !w->is_null())
        preset = true;
    if (!preset)
        screen << "[info] Testing format "
               << sanitize_log_text(fstr(fmt, "format_id")) << "\n";
    bool ok = probe_format(info, fmt, opts, deps);
    if (cache) (*cache)[key] = ok;
    if (!ok && !preset) {
        std::string msg = "Unable to download format " +
                          sanitize_log_text(fstr(fmt, "format_id")) +
                          ". Skipping...";
        if (warning) err << "WARNING: " << msg << "\n";
        else screen << "[info] " << msg << "\n";
    }
    return ok;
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

// Validate/normalize a user input. Returns nullopt + error when
// hopeless. Scheme-less inputs and search prefixes are NOT
// rewritten here: upstream hands them to extractor dispatch,
// where Generic applies --default-search (fixup_error by
// default) and the SearchInfoExtractor IEs match
// "<key>(|[1-9][0-9]*|all):<query>". Rewriting a bare word or
// "example.com" (no slash) to https here would pre-empt that:
// upstream errors on both under fixup_error and searches under
// "auto". Only inputs that must never reach an extractor /
// fetcher are rejected: non-http(s) "://" schemes, opaque
// non-search schemes (file:, data:, C: -- a deliberate security
// boundary; upstream would hand some to site IEs, e.g. wistia:),
// and spaces/backslashes/controls inside an http(s) URL.
std::optional<std::string> normalize_url(const std::string& in,
                                         std::string* error,
                                         bool enable_file_urls = false) {
    std::string url = trim(in);
    if (url.empty()) {
        *error = "empty URL";
        return std::nullopt;
    }
    for (unsigned char c : url) {
        if (c < 0x20 || c == 0x7f) {
            *error = "invalid URL (contains controls): " + in;
            return std::nullopt;
        }
    }
    auto has_space_or_backslash = [&url] {
        return url.find_first_of(" \\") != std::string::npos;
    };
    // Protocol-relative: Generic returns https: + url upstream.
    if (url.rfind("//", 0) == 0) {
        if (has_space_or_backslash()) {
            *error = "invalid URL (contains spaces or controls): " + in;
            return std::nullopt;
        }
        url = "https:" + url;
    }
    size_t scheme_end = url.find("://");
    if (scheme_end == std::string::npos) {
        size_t colon = url.find(':');
        size_t slash = url.find('/');
        bool scheme_like =
            colon != std::string::npos && colon > 0 &&
            (slash == std::string::npos || colon < slash) &&
            std::isalpha(static_cast<unsigned char>(url[0]));
        if (scheme_like) {
            for (size_t k = 1; k < colon; ++k) {
                unsigned char c = static_cast<unsigned char>(url[k]);
                if (!std::isalnum(c) && c != '+' && c != '-' && c != '.')
                    scheme_like = false;
            }
        }
        if (!scheme_like) return url;  // Generic / default_search
        std::string prefix = url.substr(0, colon);
        // Search prefixes go to the extractors as-is, query
        // spaces included. The key list is every ported
        // SearchInfoExtractor _SEARCH_KEY; the suffix grammar
        // is upstream's (|[1-9][0-9]*|all), so ytsearch0: /
        // ytsearch01: / YTSEARCH: do not match (upstream: no
        // suitable search IE; here: explicit scheme error).
        static const char* kSearchKeys[] = {
            "ytsearch", "gvsearch", "scsearch", "yvsearch",
            "nicosearch", "nicosearchdate", "bilisearch",
            "prxstories", "prxseries", "rkfnsearch"};
        for (const char* key : kSearchKeys) {
            size_t klen = std::strlen(key);
            if (prefix.compare(0, klen, key) != 0) continue;
            std::string suffix = prefix.substr(klen);
            bool suffix_ok =
                suffix.empty() || suffix == "all" ||
                (suffix[0] >= '1' && suffix[0] <= '9' &&
                 suffix.find_first_not_of("0123456789") ==
                     std::string::npos);
            if (suffix_ok && colon + 1 < url.size()) return url;
            // Not a break: "nicosearchdate" must still get to
            // match its own key after "nicosearch" + "date"
            // fails the suffix grammar.
        }
        // A numeric port (host:8080/path) is a bare host: keep
        // the long-standing https rewrite for it (upstream
        // urlparse would call "example.com" the scheme and
        // fail the fetch; this is a deliberate, friendlier
        // divergence, unchanged from before).
        bool port_like =
            colon + 1 < url.size() &&
            std::isdigit(static_cast<unsigned char>(url[colon + 1])) &&
            (prefix.find('.') != std::string::npos ||
             lower(prefix) == "localhost");
        if (!port_like) {
            *error = "unsupported URL scheme '" + lower(prefix) +
                     "': " + in;
            return std::nullopt;
        }
        if (has_space_or_backslash()) {
            *error = "invalid URL (contains spaces or controls): " + in;
            return std::nullopt;
        }
        url = "https://" + url;
        scheme_end = 5;
    }
    if (has_space_or_backslash()) {
        *error = "invalid URL (contains spaces or controls): " + in;
        return std::nullopt;
    }
    std::string scheme = lower(url.substr(0, scheme_end));
    if (scheme == "file") {
        // --enable-file-urls only, and only the local forms
        // file_url_to_path accepts (file:///abs,
        // file://localhost/abs); never rewritten to http.
        if (!enable_file_urls) {
            *error = "file:// URLs are disabled by default for "
                     "security reasons. Use --enable-file-urls "
                     "to enable at your own risk: " + in;
            return std::nullopt;
        }
        std::string canon = "file://" + url.substr(scheme_end + 3);
        if (!file_url_to_path(canon)) {
            *error = "invalid file URL (expected "
                     "file:///absolute/path): " + in;
            return std::nullopt;
        }
        return canon;
    }
    if (scheme != "http" && scheme != "https") {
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

// ---- external downloader (--downloader/--downloader-args) ----
// Selection mirrors upstream _get_suitable_downloader: a
// protocol-specific entry wins over "default", "native" forces
// the native path, and --hls-prefer-ffmpeg routes HLS to
// ffmpeg unless native was named for m3u8.  Two deliberate
// divergences from upstream's silent fallback: a downloader
// named for this protocol that cannot handle it, and a named
// downloader that is not installed, are explicit errors here
// instead of quietly downloading natively.  A *default*
// downloader that cannot handle the protocol (aria2c for
// m3u8/dash) still falls through to the native path, which is
// the upstream idiom (--downloader aria2c alone must not break
// HLS/DASH formats).
struct ExternalSelection {
    std::optional<std::string> spec;  // name/path as given
    bool specific = false;            // protocol key, not default
    std::string key;                  // shortened protocol key
};

ExternalSelection external_selection(const CliOptions& opts,
                                     const std::string& protocol) {
    ExternalSelection sel;
    if (protocol.empty() || protocol == "http" ||
        protocol == "https")
        sel.key = "http";
    else if (protocol == "ftp" || protocol == "ftps")
        sel.key = "ftp";
    else if (protocol == "m3u8" || protocol == "m3u8_native" ||
             protocol == "m3u8_frag_urls")
        sel.key = "m3u8";
    else if (protocol == "http_dash_segments" ||
             protocol == "http_dash_segments_generator" ||
             protocol == "dash_frag_urls")
        sel.key = "dash";
    else if (protocol == "rtmp" || protocol == "rtmpe" ||
             protocol == "rtmp_ffmpeg")
        sel.key = "rtmp";
    else
        sel.key = protocol;
    auto it = opts.external_downloader.find(sel.key);
    if (it != opts.external_downloader.end()) {
        sel.spec = it->second;
        sel.specific = true;
        return sel;
    }
    it = opts.external_downloader.find("default");
    if (it != opts.external_downloader.end()) sel.spec = it->second;
    return sel;
}

bool external_applies(const CliOptions& opts,
                      const std::string& protocol) {
    ExternalSelection sel = external_selection(opts, protocol);
    if (sel.spec && lower(*sel.spec) != "native") return true;
    bool is_hls = protocol == "m3u8" || protocol == "m3u8_native";
    return is_hls && opts.hls_prefer_native &&
           !*opts.hls_prefer_native &&
           !(sel.spec && lower(*sel.spec) == "native");
}

// Run one format through an external downloader.  Returns bytes
// written, or nullopt with *error set; *fallthrough is set when
// a default (non-specific) downloader cannot handle this
// protocol and the caller should use the native path instead.
std::optional<std::int64_t> download_external_format(
    const Value& info, const Value& fmt, const std::string& path,
    const CliDeps& deps, const CliOptions& opts,
    const ExternalSelection& sel, std::ostream& err,
    std::string* error, bool* fallthrough,
    const std::optional<std::int64_t>& max_filesize) {
    *fallthrough = false;
    std::string protocol = format_protocol(fmt);
    std::string spec = sel.spec.value_or("ffmpeg");
    auto basename = get_external_downloader_name(spec);
    if (!basename) {  // parse_cli_args already rejects these
        *error = "No such external downloader \"" + spec + "\"";
        return std::nullopt;
    }
    // Info dict for the downloader: format fields over info,
    // merged headers, explicit protocol.
    Value dl_info = info;
    if (fmt.is_object())
        for (const auto& [k, v] : fmt.as_object()) dl_info.set(k, v);
    dl_info.set("protocol", Value(protocol));
    dl_info.set("to_stdout", Value(false));
    // One format at a time here (merge parts are downloaded
    // separately by the caller); a stale requested_formats on
    // the info dict would make ffmpeg fetch every format into
    // this one part file.
    dl_info.erase("requested_formats");
    {
        Value hdrs = Value::object({});
        for (const auto& [k, v] : merge_headers(info, fmt))
            hdrs.set(k, Value(v));
        dl_info.set("http_headers", hdrs);
    }
    // Explicit retry/rate/sleep values must reach the external
    // tool (curl --retry/--limit-rate, aria2c limit, fragment
    // retries, ...); building a fresh params object here used
    // to drop them silently on this path.
    Value params = external_retry_rate_params(
        opts.download_wire, opts.sleep_interval_requests);
    {
        Value ext = Value::object({});
        for (const auto& [k, v] : opts.external_downloader)
            ext.set(k, Value(v));
        params.set("external_downloader", ext);
        Value eargs = Value::object({});
        for (const auto& [k, vs] : opts.external_downloader_args) {
            std::vector<Value> arr;
            for (const auto& a : vs) arr.push_back(Value(a));
            eargs.set(k, Value(Value::Array(std::move(arr))));
        }
        params.set("external_downloader_args", eargs);
    }
    if (max_filesize)
        params.set("max_filesize",
                   Value(static_cast<long long>(*max_filesize)));
    if (opts.hls_prefer_native)
        params.set("hls_prefer_native", Value(*opts.hls_prefer_native));
    // ExternalFD/HlsFD/F4mFD can_download gate (upstream
    // params['allow_unplayable_formats']).
    params.set("allow_unplayable_formats",
               Value(opts.allow_unplayable_formats));
    if (opts.socket_timeout)
        params.set("socket_timeout", Value(*opts.socket_timeout));
    params.set("continuedl", Value(opts.continue_dl));
    params.set("overwrites", Value(true));
    if (opts.test) params.set("test", Value(true));
    if (deps.progress_with_newline)
        params.set("progress_with_newline", Value(true));
    if (*basename == "ffmpeg" &&
        spec.find_first_of("/\\") != std::string::npos)
        params.set("ffmpeg_location", Value(spec));
    else if (*basename == "ffmpeg" &&
             !opts.post_wire.ffmpeg_location.empty())
        params.set("ffmpeg_location",
                   Value(opts.post_wire.ffmpeg_location));
    // --proxy must reach the external downloader params:
    // ffmpeg takes it via HTTP_PROXY env (never argv), and
    // the RTMP path refuses a proxy explicitly instead of
    // connecting directly.  Unspecified stays unset (direct).
    if (opts.proxy && !opts.proxy->empty())
        params.set("proxy", Value(*opts.proxy));
    if (opts.verbose) params.set("verbose", Value(true));

    std::string captured_error;
    YdlHooks hooks;
    hooks.to_screen = [&err](const std::string& s) { err << s << "\n"; };
    hooks.to_stderr = hooks.to_screen;
    hooks.report_warning = [&err](const std::string& s) {
        err << "WARNING: " << s << "\n";
    };
    hooks.report_error = [&captured_error](const std::string& s) {
        if (captured_error.empty()) captured_error = s;
    };
    hooks.trouble = hooks.report_error;
    hooks.deprecation_warning = hooks.report_warning;

    UrlOpener urlopen;
    if (deps.get_bytes) {
        urlopen = [&deps](const Request& req)
            -> std::shared_ptr<Response> {
            std::map<std::string, std::string> hdrs;
            for (const auto& [k, v] : req.headers().items())
                hdrs[k] = v;
            auto body = deps.get_bytes(req.url(), hdrs);
            if (!body)
                throw DownloadError("failed to fetch " + req.url());
            return std::make_shared<Response>(
                std::vector<uint8_t>(body->begin(), body->end()),
                req.url(),
                std::vector<std::pair<std::string, std::string>>{},
                200);
        };
    }
    auto fd = make_downloader(
        *basename, hooks, params, urlopen,
        default_process_runner(),
        deps.cookie_jar ? deps.cookie_jar
                        : std::make_shared<YoutubeDLCookieJar>(),
        spec);
    auto* external = dynamic_cast<ExternalFD*>(fd.get());
    if (!external) {
        *error = "external downloader \"" + spec +
                 "\" is not available for protocol '" + protocol + "'";
        return std::nullopt;
    }
    if (!external->supports(dl_info)) {
        if (!sel.specific && sel.spec) {
            *fallthrough = true;
            return std::nullopt;
        }
        *error = "external downloader \"" + spec +
                 "\" does not support protocol '" + protocol +
                 "' (use --downloader " + sel.key +
                 ":native or another downloader for it)";
        return std::nullopt;
    }
    if (!external->available()) {
        *error = "external downloader \"" + spec +
                 "\" is not available (is " + *basename +
                 " installed and on PATH?)";
        return std::nullopt;
    }
    err << "[download] Using external downloader: " << spec << "\n";
    // The destination is our claimed empty temp sibling; remove
    // it so FileDownloader::download does not mistake it for an
    // already-downloaded file.  The tool writes "<path>.part"
    // and the downloader renames it over path (a rename replaces
    // a planted symlink itself, never its target).
    {
        std::error_code ec;
        std::filesystem::remove(path, ec);
    }
    // --sleep-requests: space successive external launches by
    // the interval (the tool's own internal requests cannot be
    // throttled from here; see README).  First launch: no wait.
    if (opts.sleep_interval_requests > 0 &&
        opts.download_wire.external_pacer) {
        double now = std::chrono::duration<double>(
                         std::chrono::steady_clock::now()
                             .time_since_epoch())
                         .count();
        double delay = opts.download_wire.external_pacer->reserve(
            opts.sleep_interval_requests, now);
        if (delay > 0)
            std::this_thread::sleep_for(
                std::chrono::duration<double>(delay));
    }
    bool ok = false;
    try {
        ok = fd->download(path, dl_info).first;
    } catch (const std::exception& ex) {
        captured_error = ex.what();
    }
    std::error_code ec;
    if (!ok) {
        std::filesystem::remove(path + ".part", ec);
        *error = captured_error.empty()
                     ? "external downloader \"" + spec + "\" failed"
                     : captured_error;
        return std::nullopt;
    }
    auto size = std::filesystem::file_size(path, ec);
    if (ec) {
        *error = "external downloader \"" + spec +
                 "\" produced no output file";
        return std::nullopt;
    }
    if (max_filesize &&
        static_cast<std::int64_t>(size) > *max_filesize) {
        std::filesystem::remove(path, ec);
        *error = max_filesize_error(*max_filesize);
        return std::nullopt;
    }
    return static_cast<std::int64_t>(size);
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
    const std::optional<std::int64_t>& max_filesize = std::nullopt,
    const CliOptions& opts = CliOptions{},
    int concurrent_override = -1) {
    // -N for the CLI loops: opts value, unless the caller
    // halved it for parallel video+audio (concurrent_override).
    const int concurrent_fragments =
        concurrent_override >= 0
            ? concurrent_override
            : effective_concurrent(
                  opts.concurrent_fragment_downloads);
    std::string protocol = format_protocol(fmt);
    bool is_hls = protocol == "m3u8" || protocol == "m3u8_native";
    bool is_soop = protocol == "soopvod";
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
    const auto& min_filesize = opts.min_filesize;
    // --min-filesize, per format like upstream HttpFD: an
    // exact filesize below the limit is refused up front
    // (equal passes); the transferred count is checked at
    // the end below, which also covers HLS/fragments and
    // unknown-length bodies upstream would let through.
    const Value* exact_field = fmt.find("filesize");
    if (min_filesize && exact_field && exact_field->is_number() &&
        exact_size < static_cast<double>(*min_filesize)) {
        if (error)
            *error = min_filesize_error(
                static_cast<std::int64_t>(exact_size), *min_filesize);
        return std::nullopt;
    }
    // RTMP has no native CLI path: the library RtmpFD delegates
    // to ffmpeg, so route rtmp/rtmpe/rtmp_ffmpeg there by
    // default (and for an explicit rtmp:native, which names
    // that same downloader).  A downloader named specifically
    // for rtmp is honoured (and errors explicitly when it
    // cannot handle RTMP); a *default* downloader that cannot
    // handle RTMP falls through to the ffmpeg delegation, as
    // upstream falls through to its native RtmpFD.
    bool is_rtmp = protocol == "rtmp" || protocol == "rtmpe" ||
                   protocol == "rtmp_ffmpeg";
    if (external_applies(opts, protocol) || is_rtmp) {
        bool fallthrough = false;
        std::string ext_error;
        ExternalSelection sel = external_selection(opts, protocol);
        if (is_rtmp && (!sel.spec || lower(*sel.spec) == "native")) {
            sel.spec = "ffmpeg";
            sel.specific = true;
        }
        auto ext_bytes = download_external_format(
            info, fmt, path, deps, opts, sel, err, &ext_error,
            &fallthrough, max_filesize);
        if (fallthrough && is_rtmp) {
            fallthrough = false;
            sel.spec = "ffmpeg";
            sel.specific = true;
            ext_bytes = download_external_format(
                info, fmt, path, deps, opts, sel, err, &ext_error,
                &fallthrough, max_filesize);
        }
        if (!fallthrough) {
            if (ext_bytes && min_filesize &&
                *ext_bytes < *min_filesize) {
                if (error)
                    *error = min_filesize_error(*ext_bytes,
                                                *min_filesize);
                std::error_code ec;
                std::filesystem::remove(path, ec);
                return std::nullopt;
            }
            if (!ext_bytes && error) *error = ext_error;
            return ext_bytes;
        }
        // Default downloader cannot handle this protocol:
        // native path below (upstream semantics).
    }
    if (is_hls || is_soop) {
        // soopvod is HLS plus the CloudFront cookie-refresh side
        // thread (downloader/soop.py). The refresh POST goes
        // through deps.fetch so its Set-Cookie lands in the same
        // session jar the segment fetches read; without the
        // extractor-supplied refresh params, a fetcher, or the
        // jar, fail explicitly instead of downloading a playlist
        // whose cookies expire mid-download.
        std::unique_ptr<SoopCookieRefresher> refresher;
        if (is_soop) {
            Value merged = info;
            if (fmt.is_object())
                for (const auto& [k, v] : fmt.as_object()) merged.set(k, v);
            std::string perr;
            auto rp = soop_refresh_params(merged, &perr);
            std::string referer = fstr(merged, "webpage_url");
            if (!rp) {
                dl_error = perr;
            } else if (referer.rfind("http://", 0) != 0 &&
                       referer.rfind("https://", 0) != 0) {
                dl_error = "soopvod format is missing a valid "
                           "'webpage_url' (needed as the cookie-refresh "
                           "Referer); refusing to download without "
                           "CloudFront cookie refresh";
            } else if (!deps.fetch || !deps.cookie_jar) {
                dl_error = "soopvod download needs the HTTP session "
                           "(fetcher + cookie jar) for CloudFront cookie "
                           "refresh, which is not wired here";
            } else {
                err << "[soop_vod] Downloading Soop subscription VOD HLS\n";
                auto jar = deps.cookie_jar;
                auto fetch = deps.fetch;
                auto err_mu = std::make_shared<std::mutex>();
                refresher = std::make_unique<SoopCookieRefresher>(
                    *rp,
                    [jar, m3u8_url = rp->m3u8_url] {
                        return soop_cloudfront_expiration(jar, m3u8_url);
                    },
                    [fetch, params = *rp, referer] {
                        Request req =
                            soop_cloudfront_auth_request(params, referer);
                        FetchRequest fr;
                        fr.url = req.url();
                        if (req.data())
                            fr.data = std::string(req.data()->begin(),
                                                  req.data()->end());
                        for (const auto& [k, v] : req.headers().items())
                            fr.headers[k] = v;
                        auto res = fetch(fr);
                        if (!res || res->failed)
                            throw std::runtime_error(
                                "private_auth.php request failed");
                    },
                    [&err, err_mu](const std::string& msg) {
                        std::lock_guard<std::mutex> lock(*err_mu);
                        err << sanitize_log_text(msg) << "\n" << std::flush;
                    });
                refresher->start();
            }
        }
        if (dl_error.empty())
            bytes = download_hls(url, headers, path, deps, err, &dl_error,
                                 max_filesize, concurrent_fragments,
                                 info, opts.allow_unplayable_formats,
                                 opts.test);
        if (refresher) refresher->stop();
    } else if (fragments && fragments->is_array() &&
               !fragments->as_array().empty()) {
        std::unique_ptr<std::FILE, decltype(&std::fclose)> fp(
            open_output_nofollow(path), &std::fclose);
        if (!fp) dl_error = "cannot open output file: " + path;
        std::int64_t total = 0;
        ProgressReporter reporter{deps, err, info, path};
        size_t n = fragments->as_array().size();
        // --test: first fragment only (upstream dash/f4m/ism/
        // mhtml fragment truncation).
        if (opts.test && n > 1) n = 1;
        // -N window fetch, in-order write (sequential under
        // --max-filesize, as in download_hls).
        std::vector<std::string> frag_urls;
        frag_urls.reserve(n);
        for (const auto& frag : fragments->as_array()) {
            std::string furl = fstr(frag, "url");
            if (furl.empty()) furl = resolve_url(url, fstr(frag, "path"));
            frag_urls.push_back(furl);
        }
        int workers = max_filesize
                          ? 1
                          : concurrent_workers(concurrent_fragments, n);
        for (size_t begin = 0; fp && dl_error.empty() && begin < n;
             begin += static_cast<size_t>(workers)) {
            size_t end = std::min(n, begin + static_cast<size_t>(workers));
            std::vector<std::optional<std::string>> window;
            if (!max_filesize)
                window = fetch_window_parallel(deps, frag_urls, headers,
                                               url, begin, end, workers);
            for (size_t i = begin; fp && i < end; ++i) {
            const std::string& furl = frag_urls[i];
            // Cap the transfer itself at the remaining
            // max-filesize budget (not the generic in-memory
            // cap, which would happily buffer 256 MiB against
            // a 1 KiB limit and only then be judged).  The
            // parallel path keeps the same 256 MiB per-fragment
            // ceiling as a post-fetch check.
            bool over = false;
            auto data = max_filesize
                            ? fetch_bytes_capped(
                                  deps, furl,
                                  strip_sensitive_headers_cross_origin(
                                      headers, url, furl),
                                  *max_filesize - total, &over)
                            : window[i - begin];
            if (!max_filesize && data &&
                data->size() > static_cast<size_t>(256LL << 20))
                data = std::nullopt;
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
            reporter.emit("[download] fragment " +
                              std::to_string(i + 1) + "/" +
                              std::to_string(n),
                          total, 0,
                          static_cast<std::int64_t>(i + 1),
                          static_cast<std::int64_t>(n),
                          i + 1 == n);
            }
        }
        if (fp && dl_error.empty()) {
            reporter.finish_line();
            if (std::fclose(fp.release()) == 0) bytes = total;
            else dl_error = "failed writing to " + path;
        }
    } else if (protocol == "https" || protocol == "http" ||
               protocol.empty()) {
        std::int64_t last_shown = -1;
        ProgressReporter reporter{deps, err, info, path};
        auto progress = [&](std::int64_t done, std::int64_t total) {
            if (done != total && last_shown >= 0 &&
                done - last_shown < 256 * 1024)
                return;
            last_shown = done;
            std::string text =
                "[download] " +
                (done == 0 ? std::string("0B")
                           : human_bytes(static_cast<double>(done)));
            if (total > 0) {
                char pct[32];
                std::snprintf(pct, sizeof(pct), "%.1f",
                              100.0 * static_cast<double>(done) /
                                  static_cast<double>(total));
                text += " / " + human_bytes(static_cast<double>(total)) +
                        " (" + pct + "%)";
            }
            reporter.emit(text, done, total, -1, -1,
                          total > 0 && done >= total);
        };
        std::int64_t expected = expected_filesize(fmt);
        bool exceeded = false;
        // --test (upstream HttpFD): stop at _TEST_FILE_SIZE
        // (10241) bytes and succeed with the truncated file.
        // A Range request bounds the transfer on compliant
        // servers (upstream chunk_size=_TEST_FILE_SIZE does
        // the same); the post-truncate below covers servers
        // that ignore Range.  An explicit Range header from
        // the format is left alone.
        constexpr std::int64_t kTestFileSize = 10241;
        if (opts.test) {
            bool has_range = false;
            for (const auto& [k, v] : headers)
                if (lower(k) == "range") has_range = true;
            if (!has_range)
                headers["Range"] =
                    "bytes=0-" + std::to_string(kTestFileSize - 1);
            expected = -1;
        }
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
        if (bytes && opts.test && *bytes > kTestFileSize) {
            std::error_code tec;
            std::filesystem::resize_file(
                path, static_cast<std::uintmax_t>(kTestFileSize),
                tec);
            if (tec) {
                dl_error = "failed writing to " + path;
                bytes = std::nullopt;
            } else {
                bytes = kTestFileSize;
            }
        }
        reporter.finish_line();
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
    if (bytes && min_filesize && *bytes < *min_filesize) {
        if (error) *error = min_filesize_error(*bytes, *min_filesize);
        return std::nullopt;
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

// See merge_stream_present in cli_output.cpp: explicit codec
// wins, a missing codec is inferred from the container so a
// generic video part is not mapped as if it had audio.
bool mux_stream_present(const Value& f, bool audio) {
    std::string codec = lower(fstr(f, audio ? "acodec" : "vcodec"));
    if (codec == "none") return false;
    if (!codec.empty()) return true;
    return audio ? !has_video(f) : has_video(f);
}

// Mux merge parts with ffmpeg (-c copy, re-encode audio as a
// fallback). Each part contributes its video stream (when it
// has one) and its audio stream (when it has one), so
// --video/--audio-multistreams merges keep every selected
// stream. False when ffmpeg is missing or muxing fails.
bool mux_with_ffmpeg(
    const std::vector<std::pair<std::string, Value>>& parts,
    const std::string& out_path,
    const std::optional<std::int64_t>& limit = std::nullopt) {
    if (parts.empty() || parts.size() > 64) return false;
    // ffmpeg -y truncates whatever out_path names, following a
    // pre-planted symlink; write to a temp sibling and rename.
    // Inputs are local files only: -protocol_whitelist file stops
    // a crafted container/playlist from making ffmpeg fetch
    // http:/concat:/etc. references embedded in metadata.
    for (const auto& [part_path, fmt] : parts) {
        if (looks_like_ffmpeg_playlist(part_path) ||
            unsafe_existing_file(part_path) ||
            has_image_sequence_pattern(part_path))
            return false;
        if (!mux_stream_present(fmt, false) &&
            !mux_stream_present(fmt, true))
            return false;
    }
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
        std::vector<std::string> args = {"ffmpeg", "-y", "-loglevel",
                                         "error"};
        for (const auto& [part_path, fmt] : parts) {
            (void)fmt;
            args.push_back("-protocol_whitelist");
            args.push_back("file");
            args.push_back("-i");
            args.push_back(ffmpeg_local_path(part_path));
        }
        for (size_t i = 0; i < parts.size(); ++i) {
            if (mux_stream_present(parts[i].second, false)) {
                args.push_back("-map");
                args.push_back(std::to_string(i) + ":v:0");
            }
            if (mux_stream_present(parts[i].second, true)) {
                args.push_back("-map");
                args.push_back(std::to_string(i) + ":a:0");
            }
        }
        args.push_back("-c:v");
        args.push_back("copy");
        args.push_back("-c:a");
        args.push_back(attempt == 0 ? "copy" : "aac");
        args.push_back(ffmpeg_local_path(tmp_path));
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
// --audio-quality: 0-10 is a VBR scale (0 best), >10 is a
// bitrate in kbps (upstream strips a trailing k/K). Returns
// nullopt for a non-numeric / non-positive / non-finite value.
std::optional<double> parse_audio_quality(const std::string& raw) {
    std::string v = trim(raw);
    while (!v.empty() && (v.back() == 'k' || v.back() == 'K'))
        v.pop_back();
    if (v.empty()) return std::nullopt;
    char* end = nullptr;
    double q = std::strtod(v.c_str(), &end);
    if (end != v.c_str() + v.size() || !std::isfinite(q) || q <= 0)
        return std::nullopt;
    return q;
}

std::vector<std::string> audio_codec_args(
    const std::string& format,
    const std::optional<double>& quality = std::nullopt) {
    auto fmtq = [](double v) {
        char buf[32];
        std::snprintf(buf, sizeof(buf), "%g", v);
        return std::string(buf);
    };
    // Bitrate form applies to every encoder (upstream
    // quality_args returns -b:a before the codec table).
    if (quality && *quality > 10) {
        std::string codec = format == "mp3"    ? "libmp3lame"
                            : format == "m4a"  ? "aac"
                            : format == "opus" ? "libopus"
                            : format == "flac" ? "flac"
                            : format == "wav"  ? "pcm_s16le"
                                               : "";
        if (codec.empty()) return {};
        return {"-codec:a", codec, "-b:a", fmtq(*quality) + "k"};
    }
    if (format == "mp3")
        return {"-codec:a", "libmp3lame", "-q:a",
                fmtq(quality.value_or(5))};
    if (format == "wav") return {"-codec:a", "pcm_s16le"};
    if (format == "m4a") {
        if (quality) {
            // aac VBR limits 0.1..4 mapped from the 0-10 scale.
            double v = 4 + (0.1 - 4) * (*quality / 10);
            return {"-codec:a", "aac", "-q:a", fmtq(v)};
        }
        return {"-codec:a", "aac", "-b:a", "192k"};
    }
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
    const std::optional<std::int64_t>& limit = std::nullopt,
    const std::optional<double>& quality = std::nullopt) {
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
    auto codec = audio_codec_args(format, quality);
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
    bool* max_filesize_exceeded = nullptr,
    const std::optional<std::int64_t>& min_filesize = std::nullopt,
    std::int64_t* min_filesize_actual = nullptr,
    const std::optional<double>& quality = std::nullopt) {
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
    auto codec = audio_codec_args(format, quality);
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
    ProgressReporter reporter{deps, err, info, out_path};
    auto progress = [&](std::int64_t done, std::int64_t total) {
        if (done != total && last_shown >= 0 &&
            done - last_shown < 256 * 1024)
            return;
        last_shown = done;
        std::string text =
            "[download] " +
            (done == 0 ? std::string("0B")
                       : human_bytes(static_cast<double>(done)));
        if (total > 0) {
            char pct[32];
            std::snprintf(pct, sizeof(pct), "%.1f",
                          100.0 * static_cast<double>(done) /
                              static_cast<double>(total));
            text += " / " + human_bytes(static_cast<double>(total)) +
                    " (" + pct + "%)";
        }
        reporter.emit(text, done, total, -1, -1,
                      total > 0 && done >= total);
    };
    std::int64_t expected = expected_filesize(fmt);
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
    reporter.finish_line();
    child->close_stdin();
    int rc = child->wait();
    // --min-filesize applies to the source format, whose
    // streamed byte count is known here even when the exact
    // filesize was not; flag it so the caller does not fall
    // back to download-then-convert and keep the small file.
    if (bytes && min_filesize && streamed < *min_filesize &&
        min_filesize_actual)
        *min_filesize_actual = streamed;
    if (bytes && rc == 0 && claimed_temp_intact(tmp) &&
        ffmpeg_output_ok(tmp_path) &&
        !ffmpeg_output_within(tmp_path, max_filesize) &&
        max_filesize_exceeded)
        *max_filesize_exceeded = true;
    if (bytes && rc == 0 && claimed_temp_intact(tmp) &&
        ffmpeg_output_ok(tmp_path) &&
        ffmpeg_output_within(tmp_path, max_filesize) &&
        !(min_filesize && streamed < *min_filesize) &&
        rename_replace(tmp_path, out_path))
        return out_path;
    std::error_code ec;
    std::filesystem::remove(tmp_path, ec);
    return "";
}

// --download-sections consumer: cut each resolved range out of
// the downloaded file with ffmpeg (stream copy; cuts snap to
// keyframes, and the full file is downloaded first -- upstream
// fetches only the section via its ffmpeg external downloader,
// so this spends more bandwidth; see README divergence note).
// One range replaces the file in place; several ranges become
// "<name> [section N].<ext>" siblings and the full file is
// removed once every cut succeeded. False + *error on failure,
// with the full file kept.
bool cut_download_sections(const std::string& media_path,
                           const std::vector<DownloadSectionRange>& ranges,
                           std::ostream& out, std::string* error) {
    if (looks_like_ffmpeg_playlist(media_path) ||
        unsafe_existing_file(media_path) ||
        has_image_sequence_pattern(media_path)) {
        *error = "refusing to cut sections from " + media_path;
        return false;
    }
    auto fmt_time = [](double t) {
        char buf[64];
        std::snprintf(buf, sizeof(buf), "%.3f", t);
        return std::string(buf);
    };
    for (size_t i = 0; i < ranges.size(); ++i) {
        const auto& r = ranges[i];
        std::string dest = media_path;
        if (ranges.size() > 1) {
            size_t dot = media_path.rfind('.');
            size_t slash = media_path.find_last_of("/\\");
            std::string stem =
                (dot != std::string::npos &&
                 (slash == std::string::npos || dot > slash))
                    ? media_path.substr(0, dot)
                    : media_path;
            std::string ext =
                stem.size() < media_path.size()
                    ? media_path.substr(stem.size())
                    : "";
            dest = stem + " [section " + std::to_string(i + 1) +
                   "]" + ext;
        }
        ClaimedTemp tmp = claim_temp_sibling(dest);
        if (tmp.path.empty()) {
            *error = "cannot create temporary file next to " + dest;
            return false;
        }
        std::vector<std::string> args = {
            "ffmpeg", "-y", "-loglevel", "error",
            "-protocol_whitelist", "file",
            "-ss", fmt_time(r.start_time),
            "-i", ffmpeg_local_path(media_path)};
        if (std::isfinite(r.end_time))
            args.insert(args.end(),
                        {"-to", fmt_time(r.end_time - r.start_time)});
        args.insert(args.end(),
                    {"-c", "copy", "-avoid_negative_ts", "make_zero",
                     ffmpeg_local_path(tmp.path)});
        int rc = run_ffmpeg(args);
        std::error_code ec;
        if (rc != 0 || !claimed_temp_intact(tmp) ||
            !ffmpeg_output_ok(tmp.path) ||
            !rename_replace(tmp.path, dest)) {
            std::filesystem::remove(tmp.path, ec);
            *error = "ffmpeg section cut failed for range " +
                     fmt_time(r.start_time) + "-" +
                     (std::isfinite(r.end_time)
                          ? fmt_time(r.end_time)
                          : std::string("inf")) +
                     " (is ffmpeg installed?)";
            return false;
        }
        out << "[download] Section " << (i + 1) << "/"
            << ranges.size() << ": " << dest << "\n";
    }
    if (ranges.size() > 1) {
        std::error_code ec;
        std::filesystem::remove(media_path, ec);
    }
    return true;
}

// ---- simulate / metafiles (--write-info-json etc.) ----
// Effective simulate: explicit -s wins; a printing/listing option
// implies simulate unless --no-simulate was given (yt-dlp
// __init__.py: simulate = (print_only or any_getting) if unset,
// plus YoutubeDL list_only for -F/--list-subs/--list-thumbnails).
bool implied_simulate(const CliOptions& opts) {
    return opts.dump_json || opts.dump_single_json ||
           opts.list_formats || opts.list_subs ||
           opts.list_thumbnails || opts.get_url || opts.get_title ||
           opts.get_id || opts.get_thumbnail ||
           opts.get_description || opts.get_duration ||
           opts.get_filename || opts.get_format;
}
bool effective_simulate(const CliOptions& opts) {
    if (opts.simulate) return true;
    return !opts.no_simulate && implied_simulate(opts);
}
// --write-comments implies --write-info-json when the latter was
// never set and the JSON is not already going to stdout
// (yt-dlp __init__.py getcomments block).
bool want_write_info_json(const CliOptions& opts) {
    if (opts.write_info_json) return *opts.write_info_json;
    if (!opts.write_comments || opts.embed_info_json) return false;
    return !opts.dump_json || opts.print_json ||
           opts.dump_single_json;
}
bool metafiles_requested(const CliOptions& opts) {
    return opts.write_description || want_write_info_json(opts) ||
           opts.write_link || opts.write_url_link ||
           opts.write_webloc_link || opts.write_desktop_link;
}
// Write content to path via a claimed temp sibling + rename, so a
// pre-planted symlink at the destination is replaced, never
// followed (same rule as media downloads).
bool write_text_file_atomic(const std::string& path,
                            const std::string& content) {
    std::error_code ec;
    std::filesystem::path fpath(path);
    if (fpath.has_parent_path())
        std::filesystem::create_directories(fpath.parent_path(), ec);
    ClaimedTemp tmp = claim_temp_sibling(path);
    if (tmp.path.empty()) return false;
    bool ok = false;
    if (std::FILE* fp = open_output_nofollow(tmp.path)) {
        ok = content.empty() ||
             std::fwrite(content.data(), 1, content.size(), fp) ==
                 content.size();
        ok = (std::fclose(fp) == 0) && ok;
    }
    // claimed_temp_intact requires size > 0; an empty description
    // is a legitimate file, so only check identity when non-empty
    // content was written.
    if (ok && !content.empty() && !claimed_temp_intact(tmp))
        ok = false;
    if (ok) ok = rename_replace(tmp.path, path);
    if (!ok) std::filesystem::remove(tmp.path, ec);
    return ok;
}
std::string metafile_path(const std::string& media_path,
                          const std::string& ext,
                          const std::string& media_ext) {
    // Link extensions (url/webloc/desktop) are not in
    // replace_extension's allowed list; upstream passes them as
    // _allowed_exts. They are fixed strings here, so strip the
    // media extension by hand.
    if (ext == "url" || ext == "webloc" || ext == "desktop") {
        std::string base = media_path;
        if (!media_ext.empty()) {
            std::string suffix = "." + media_ext;
            if (base.size() > suffix.size() &&
                base.compare(base.size() - suffix.size(),
                             suffix.size(), suffix) == 0)
                base.resize(base.size() - suffix.size());
        }
        return base + "." + ext;
    }
    std::optional<std::string> expected;
    if (!media_ext.empty()) expected = media_ext;
    return replace_extension(media_path, ext, expected);
}
// Returns 0 ok/skip, 1 on write error. label: "video"/"playlist".
int write_description_file(const Value& info,
                           const std::string& media_path,
                           const std::string& media_ext,
                           const CliOptions& opts, const char* label,
                           std::ostream& out, std::ostream& err) {
    if (!opts.write_description) return 0;
    const Value* desc = info.find("description");
    if (!desc || desc->is_null() || !desc->is_string()) {
        out << "[info] There's no " << label
            << " description to write\n";
        return 0;
    }
    std::string path =
        metafile_path(media_path, "description", media_ext);
    out << "[info] Writing " << label << " description to: " << path
        << "\n";
    if (!write_text_file_atomic(path, desc->as_string())) {
        err << "ERROR: Cannot write " << label
            << " description file " << path << "\n";
        return 1;
    }
    return 0;
}
int write_info_json_file(const Value& info,
                         const std::string& media_path,
                         const std::string& media_ext,
                         const CliOptions& opts, const char* label,
                         std::ostream& out, std::ostream& err) {
    if (!want_write_info_json(opts)) return 0;
    std::string path =
        metafile_path(media_path, "info.json", media_ext);
    out << "[info] Writing " << label
        << " metadata as JSON to: " << path << "\n";
    bool clean = opts.clean_infojson.value_or(true);
    std::string content =
        YoutubeDL::sanitize_info(info, clean).dump() + "\n";
    if (!write_text_file_atomic(path, content)) {
        err << "ERROR: Cannot write " << label
            << " metadata to JSON file " << path << "\n";
        return 1;
    }
    return 0;
}
std::string xml_escape(const std::string& s) {
    std::string out;
    for (char c : s) {
        if (c == '&') out += "&amp;";
        else if (c == '<') out += "&lt;";
        else if (c == '>') out += "&gt;";
        else out += c;
    }
    return out;
}
// _desktop_entry_localestring: escape per Desktop Entry spec.
std::string desktop_escape(const std::string& s) {
    std::string out;
    for (char c : s) {
        if (c == ' ') out += "\\s";
        else if (c == '\n') out += "\\n";
        else if (c == '\t') out += "\\t";
        else if (c == '\r') out += "\\r";
        else if (c == '\\') out += "\\\\";
        else out += c;
    }
    return out;
}
int write_link_files(const Value& info, const std::string& media_path,
                     const std::string& media_ext,
                     const CliOptions& opts, std::ostream& out,
                     std::ostream& err) {
    // Upstream order: url, webloc, desktop.
    std::vector<std::pair<std::string, bool>> links = {
        {"url", opts.write_url_link},
        {"webloc", opts.write_webloc_link},
        {"desktop", opts.write_desktop_link},
    };
    if (opts.write_link) {
#if defined(__APPLE__)
        links[1].second = true;
#elif defined(__linux__)
        links[2].second = true;
#else
        links[0].second = true;
#endif
    }
    int rc = 0;
    for (const auto& [type, should] : links) {
        if (!should) continue;
        std::string url;
        try {
            url = iri_to_uri(fstr(info, "webpage_url"));
        } catch (...) {
            url.clear();
        }
        if (url.empty()) {
            err << "WARNING: Cannot write internet shortcut file "
                   "because the actual URL of \""
                << fstr(info, "webpage_url")
                << "\" is unknown or disallowed\n";
            continue;
        }
        std::string path = metafile_path(media_path, type, media_ext);
        // Upstream: an existing shortcut is kept (overwrites
        // default), unlike description/infojson.
        if (path_lexists(path)) {
            out << "[info] Internet shortcut (." << type
                << ") is already present\n";
            continue;
        }
        std::string content;
        if (type == "url") {
            content = "[InternetShortcut]\r\nURL=" + url + "\r\n";
        } else if (type == "webloc") {
            content =
                "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                "<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\" "
                "\"http://www.apple.com/DTDs/PropertyList-1.0.dtd\">\n"
                "<plist version=\"1.0\">\n<dict>\n\t<key>URL</key>\n"
                "\t<string>" +
                xml_escape(url) + "</string>\n</dict>\n</plist>\n";
        } else {
            std::string base =
                path.substr(0, path.size() - (type.size() + 1));
            content = "[Desktop Entry]\nEncoding=UTF-8\nName=" +
                      desktop_escape(base) +
                      "\nType=Link\nURL=" + url +
                      "\nIcon=text-html\n";
        }
        out << "[info] Writing internet shortcut (." << type
            << ") to: " << path << "\n";
        if (!write_text_file_atomic(path, content)) {
            err << "ERROR: Cannot write internet shortcut " << path
                << "\n";
            rc = 1;
        }
    }
    return rc;
}


// ---- --exec / --exec-before-download ----
// Upstream: opts.exec_cmd is {when: [cmd, ...]} (default when
// after_move); --exec-before-download folds into before_dl unless
// --exec before_dl: was also given, in which case the former is
// ignored with a warning. Each stage runs its commands through a
// shell (Popen shell=True) after outtmpl expansion restricted to
// q/d/i/f conversions; with no replacements, {} (appended when
// absent) is replaced by the shell-quoted filepath/_filename.
// A non-zero exit raises PostProcessingError("Command returned
// error code N"). Validation (prepare_outtmpl _exec=True) happens
// when the ExecPP is constructed, i.e. before any extraction, so
// an unsafe template never reaches a shell. There is no CLI
// --compat-options here, so allow-unsafe-exec-expansion is
// unreachable and validation always applies (upstream default).
std::map<std::string, std::vector<std::string>> effective_exec_cmd(
    const CliOptions& opts) {
    auto m = opts.exec_cmd;
    if (!opts.exec_before_dl_cmd.empty() && !m.count("before_dl"))
        m["before_dl"] = opts.exec_before_dl_cmd;
    return m;
}

bool validate_exec_cmds(const CliOptions& opts, std::ostream& err) {
    auto m = effective_exec_cmd(opts);
    if (m.empty()) return true;
    if (!opts.exec_before_dl_cmd.empty() && opts.exec_cmd.count("before_dl"))
        err << "WARNING: --exec-before-download is ignored since "
               "\"--exec before_dl:\" was given\n";
    for (const auto& [when, cmds] : m)
        for (const auto& cmd : cmds)
            if (auto e = validate_exec_template(cmd)) {
                err << "ERROR: " << *e << "\n";
                return false;
            }
    return true;
}

// Run one stage; false (with ERROR already printed) on failure.
// Unlike upstream's pending-error model for the pre-download
// stages (download continues, error raised afterwards), a failed
// stage aborts this item: the command the user asked to gate the
// download on did not succeed.
bool run_exec_stage(const CliOptions& opts, const CliDeps& deps,
                    const char* when, const Value& info,
                    std::ostream& out, std::ostream& err) {
    auto m = effective_exec_cmd(opts);
    auto it = m.find(when);
    if (it == m.end()) return true;
    for (const auto& tmpl : it->second) {
        std::string cmd;
        try {
            cmd = expand_exec_template(tmpl, info);
        } catch (const std::exception& ex) {
            err << "ERROR: " << ex.what() << "\n";
            return false;
        }
        out << "[Exec] Executing command: " << cmd << "\n";
        out.flush();
        int rc = deps.exec_runner ? deps.exec_runner(cmd)
                                  : run_shell_command(cmd);
        if (rc != 0) {
            err << "ERROR: Command returned error code " << rc << "\n";
            return false;
        }
    }
    return true;
}

// info merged with the selected format (format fields win, as in
// upstream process_info), plus filepath/_filename when known.
Value exec_info(const Value& info, const Value* fmt,
                const std::string& filepath = "",
                const std::string& filename = "") {
    Value v = info.shallow_copy();
    if (fmt && fmt->is_object())
        for (const auto& [k, val] : fmt->as_object()) v.set(k, val);
    if (!filename.empty()) v.set("_filename", Value(filename));
    if (!filepath.empty()) v.set("filepath", Value(filepath));
    return v;
}

// Upstream _match_entry view/age checks, in upstream order
// and wording.  Missing/non-numeric view_count or age_limit
// never skips; equal values pass.
std::optional<std::string> limits_skip_reason_impl(
    const Value& info, const CliOptions& opts) {
    std::string title = fstr(info, "title");
    if (title.empty()) title = fstr(info, "id");
    if (title.empty()) title = "entry";
    const Value* vc = info.find("view_count");
    if (vc && vc->is_number()) {
        double views = vc->as_number();
        if (opts.min_views &&
            views < static_cast<double>(*opts.min_views))
            return "Skipping " + title +
                   ", because it has not reached minimum view count (" +
                   std::to_string(static_cast<long long>(views)) + "/" +
                   std::to_string(*opts.min_views) + ")";
        if (opts.max_views &&
            views > static_cast<double>(*opts.max_views))
            return "Skipping " + title +
                   ", because it has exceeded the maximum view count (" +
                   std::to_string(static_cast<long long>(views)) + "/" +
                   std::to_string(*opts.max_views) + ")";
    }
    const Value* content_age = info.find("age_limit");
    if (opts.age_limit && content_age && content_age->is_number() &&
        static_cast<double>(*opts.age_limit) < content_age->as_number())
        return "Skipping \"" + title + "\" because it is age restricted";
    return std::nullopt;
}

// counted (out): this item counts toward --max-downloads.
// Set once the item passes the views/age filter and reaches
// the upstream process_info stage (format selection done, or
// an early forced-printing return); list-only modes and
// filtered items never set it.  The caller increments and
// checks the limit after the item finishes, matching
// upstream check_max_downloads at the end of process_info
// (simulate/get/dump modes included).
// ---- --print / --print-to-file (yt-dlp forceprint) ----
// Field lookup with dotted/indexed paths ("a.b", "a.0.b").
const Value* print_lookup(const Value& info, const std::string& field) {
    const Value* cur = &info;
    size_t pos = 0;
    while (pos <= field.size()) {
        size_t dot = field.find('.', pos);
        std::string part = field.substr(pos, dot - pos);
        if (part.empty()) return nullptr;
        if (cur->is_object()) {
            cur = cur->find(part);
            if (!cur) return nullptr;
        } else if (cur->is_array()) {
            char* end = nullptr;
            long idx = std::strtol(part.c_str(), &end, 10);
            if (!end || *end || idx < 0 ||
                static_cast<size_t>(idx) >= cur->as_array().size())
                return nullptr;
            cur = &cur->as_array()[static_cast<size_t>(idx)];
        } else {
            return nullptr;
        }
        if (dot == std::string::npos) break;
        pos = dot + 1;
    }
    return cur;
}

std::string print_value_str(const Value* v) {
    if (!v || v->is_null()) return "NA";
    if (v->is_string()) return v->as_string();
    if (v->is_bool()) return v->as_bool() ? "True" : "False";
    return v->dump();
}

// Expand %(field)s/%(field)d/%(field)j without filename
// sanitization (yt-dlp evaluate_outtmpl prints raw values);
// output is capped so a hostile field cannot flood the terminal.
std::string expand_print_template(const std::string& tmpl,
                                  const Value& info) {
    std::string out;
    for (size_t i = 0; i < tmpl.size() && out.size() < 65536;) {
        if (tmpl[i] != '%') { out += tmpl[i++]; continue; }
        if (i + 1 < tmpl.size() && tmpl[i + 1] == '%') {
            out += '%';
            i += 2;
            continue;
        }
        if (i + 1 >= tmpl.size() || tmpl[i + 1] != '(') {
            out += tmpl[i++];
            continue;
        }
        size_t close = tmpl.find(')', i + 2);
        if (close == std::string::npos) { out += tmpl.substr(i); break; }
        std::string field = tmpl.substr(i + 2, close - (i + 2));
        size_t j = close + 1;
        bool zero_pad = false, alt = false;
        long width = 0;
        if (j < tmpl.size() && tmpl[j] == '#') { alt = true; ++j; }
        if (j < tmpl.size() && tmpl[j] == '0') { zero_pad = true; ++j; }
        while (j < tmpl.size() &&
               std::isdigit(static_cast<unsigned char>(tmpl[j]))) {
            if (width <= 1024) width = width * 10 + (tmpl[j] - '0');
            ++j;
        }
        if (width > 1024) width = 1024;
        char conv = j < tmpl.size() ? tmpl[j] : 's';
        if (conv == 's' || conv == 'd' || conv == 'f' || conv == 'j' ||
            conv == 'l')
            ++j;
        else
            conv = 's';
        const Value* v = print_lookup(info, field);
        std::string val;
        if (conv == 'j') {
            val = v ? v->dump() : "null";
            (void)alt;
        } else if (conv == 'l' && v && v->is_array()) {
            // %(categories)l: ", "-joined list (SponsorBlock
            // chapter titles); non-string entries are skipped.
            bool first = true;
            for (const auto& e : v->as_array()) {
                if (!e.is_string()) continue;
                if (!first) val += ", ";
                first = false;
                val += e.as_string();
            }
        } else if ((conv == 'd' || conv == 'f') && v && v->is_number()) {
            char buf[64];
            if (conv == 'd')
                std::snprintf(buf, sizeof(buf), "%lld",
                              static_cast<long long>(v->as_number()));
            else
                std::snprintf(buf, sizeof(buf), "%g", v->as_number());
            val = buf;
        } else {
            val = print_value_str(v);
        }
        if (static_cast<long>(val.size()) < width) {
            char pad = (zero_pad && conv != 's' && conv != 'j') ? '0' : ' ';
            val = std::string(static_cast<size_t>(width) - val.size(), pad) +
                  val;
        }
        out += val;
        i = j;
    }
    return out;
}

// yt-dlp shorthand: "id,title" -> "%(id)s\n%(title)s",
// "{id,title}" -> JSON object, "id=" -> "id = <json>".
std::string expand_print_shorthand(const std::string& tmpl,
                                   const Value& info) {
    auto word_like = [](const std::string& s) {
        if (s.empty()) return false;
        for (char c : s) {
            unsigned char u = static_cast<unsigned char>(c);
            if (!std::isalnum(u) && c != '_' && c != '.' && c != ':' &&
                c != ',' && c != '-')
                return false;
        }
        return true;
    };
    std::string t = tmpl;
    bool eq = !t.empty() && t.back() == '=' && word_like(t.substr(0, t.size() - 1));
    if (eq) t.pop_back();
    if (t.size() >= 2 && t.front() == '{' && t.back() == '}' &&
        word_like(t.substr(1, t.size() - 2))) {
        Value obj = Value::object({});
        std::string inner = t.substr(1, t.size() - 2);
        size_t pos = 0;
        while (pos <= inner.size()) {
            size_t comma = inner.find(',', pos);
            std::string f = inner.substr(pos, comma - pos);
            const Value* v = print_lookup(info, f);
            obj.set(f, v ? v->deep_copy() : Value());
            if (comma == std::string::npos) break;
            pos = comma + 1;
        }
        return obj.dump();
    }
    if (word_like(t) && t.find('%') == std::string::npos) {
        std::string out;
        size_t pos = 0;
        while (pos <= t.size()) {
            size_t comma = t.find(',', pos);
            std::string f = t.substr(pos, comma - pos);
            if (!out.empty()) out += "\n";
            if (eq) {
                const Value* v = print_lookup(info, f);
                out += f + " = " + (v ? v->dump() : std::string("null"));
            } else {
                out += expand_print_template("%(" + f + ")s", info);
            }
            if (comma == std::string::npos) break;
            pos = comma + 1;
        }
        return out;
    }
    return expand_print_template(tmpl, info);
}

bool print_when_is_early(const std::string& when) {
    return when == "pre_process" || when == "after_filter" ||
           when == "video";
}

// Emit --print/--print-to-file entries whose WHEN is in `whens`.
// Returns 0, or 1 when a print-to-file target is unsafe/unwritable.
int emit_print_templates(const CliOptions& opts, const Value& info,
                         const std::vector<std::string>& whens,
                         std::ostream& out, std::ostream& err) {
    auto wanted = [&](const std::string& w) {
        return std::find(whens.begin(), whens.end(), w) != whens.end();
    };
    for (const auto& [when, tmpl] : opts.print_templates) {
        if (wanted(when))
            out << expand_print_shorthand(tmpl, info) << "\n";
    }
    for (const auto& entry : opts.print_to_file) {
        if (!wanted(entry[0])) continue;
        std::string path =
            output_path_for(entry[2], info, Value::object({}));
        if (!output_path_contained(entry[2], path)) {
            err << "ERROR: --print-to-file path escapes the template "
                   "directory: "
                << path << "\n";
            return 1;
        }
        std::error_code ec;
        std::filesystem::path fp(path);
        if (fp.has_parent_path())
            std::filesystem::create_directories(fp.parent_path(), ec);
        std::ofstream f(path, std::ios::app);
        if (!f) {
            err << "ERROR: could not open --print-to-file target: "
                << path << "\n";
            return 1;
        }
        f << expand_print_shorthand(entry[1], info) << "\n";
    }
    return 0;
}

bool print_implies_simulate(const CliOptions& opts) {
    if (opts.no_simulate) return false;
    if (opts.print_templates.empty() && opts.print_to_file.empty())
        return false;
    for (const auto& [when, tmpl] : opts.print_templates)
        if (!print_when_is_early(when)) return false;
    for (const auto& entry : opts.print_to_file)
        if (!print_when_is_early(entry[0])) return false;
    return true;
}

// ---- postprocessor consumer wiring ----------------------------------
// The FFmpeg*PP classes (pp_ffmpeg.cpp) implement the actual work;
// this layer feeds them the downloaded file and deletes the files
// they return, in upstream get_postprocessors() order: remux,
// recode, metadata/chapters/infojson, split-chapters. (ExtractAudio
// stays in the download path above; EmbedSubtitle/Thumbnail stay
// in embed_sidecars; Concat runs at playlist level below.)

bool valid_remux_mapping(const std::string& mapping) {
    // Target whitelist from upstream --remux-video help; an
    // arbitrary extension would select an arbitrary ffmpeg muxer
    // (segment-spawning ones included).
    static const std::set<std::string> kTargets = {
        "avi", "flv", "gif", "mkv", "mov", "mp4", "webm", "aac",
        "aiff", "alac", "flac", "m4a", "mka", "mp3", "ogg",
        "opus", "vorbis", "wav"};
    for (size_t start = 0;;) {
        size_t slash = mapping.find('/', start);
        std::string pair = lower(trim(mapping.substr(
            start, slash == std::string::npos ? slash : slash - start)));
        size_t gt = pair.rfind('>');
        std::string target =
            trim(gt == std::string::npos ? pair : pair.substr(gt + 1));
        if (!kTargets.count(target)) return false;
        if (slash == std::string::npos) return true;
        start = slash + 1;
    }
}

std::string path_ext_lower(const std::string& path) {
    size_t dot = path.rfind('.');
    size_t slash = path.find_last_of("/\\");
    if (dot == std::string::npos ||
        (slash != std::string::npos && dot < slash))
        return "";
    return lower(path.substr(dot + 1));
}

std::string path_stem(const std::string& path) {
    size_t dot = path.rfind('.');
    size_t slash = path.find_last_of("/\\");
    if (dot == std::string::npos ||
        (slash != std::string::npos && dot < slash))
        return path;
    return path.substr(0, dot);
}

// Embedded infojson must never carry credentials: strip keys
// that look like cookies/auth/tokens at any depth (extractor
// info can hold http_headers with Cookie/Authorization).
Value sanitize_info_for_embed(const Value& v) {
    if (v.is_array()) {
        std::vector<Value> out;
        for (const auto& e : v.as_array())
            out.push_back(sanitize_info_for_embed(e));
        return Value(out);
    }
    if (!v.is_object()) return v;
    Value out = Value::object({});
    for (const auto& [k, val] : v.as_object()) {
        std::string lk = lower(k);
        if (lk.find("cookie") != std::string::npos ||
            lk.find("authorization") != std::string::npos ||
            lk.find("password") != std::string::npos ||
            lk.find("token") != std::string::npos ||
            lk == "http_headers" || lk == "__files_to_merge")
            continue;
        out.set(k, sanitize_info_for_embed(val));
    }
    return out;
}

PpYdl make_pp_ydl(const CliOptions& opts, std::ostream& out,
                  std::ostream& err) {
    PpYdl ydl;
    ydl.to_screen = [&out](const std::string& m) { out << m << "\n"; };
    ydl.report_warning = [&err](const std::string& m) {
        err << "WARNING: " << m << "\n";
    };
    ydl.write_debug = [](const std::string&) {};
    ydl.sanitize_info = [](const Value& info, bool) {
        return sanitize_info_for_embed(info);
    };
    ydl.prepare_filename = [&opts](const Value& info,
                                   const std::string& dir_type) {
        std::string filepath = fstr(info, "filepath");
        std::string ext = sanitize_ext(fstr(info, "ext"));
        if (dir_type == "chapter") {
            std::string title = fstr(info, "section_title");
            if (title.empty())
                title = std::to_string(
                    static_cast<long long>(fnum(info, "section_number")));
            return path_stem(filepath) + " - " +
                   sanitize_filename_component(title) +
                   (ext.empty() ? "" : "." + ext);
        }
        if (dir_type == "infojson")
            return path_stem(filepath) + ".info.json";
        // pl_video / default: output template over playlist info.
        Value fmt = Value::object({{"ext", Value(ext)}});
        return output_path_for(opts.output_template, info, fmt);
    };
    ydl.ensure_dir_exists = [](const std::string& path) {
        std::error_code ec;
        std::filesystem::path p(path);
        if (p.has_parent_path())
            std::filesystem::create_directories(p.parent_path(), ec);
        return !ec;
    };
    return ydl;
}

// Run the wired PPs over one downloaded file. Returns
// (rc, final_path); final_path is media_path when nothing ran.
std::pair<int, std::string> run_postprocessors(
    const Value& info, const std::string& media_path,
    const CliOptions& opts, std::ostream& out, std::ostream& err) {
    bool want_metadata = opts.add_metadata ||
                         opts.add_chapters.value_or(false) ||
                         opts.embed_info_json.value_or(false);
    if (opts.remux_video.empty() && opts.recode_video.empty() &&
        !want_metadata && !opts.split_chapters)
        return {0, media_path};
    if (!std::filesystem::exists(media_path) ||
        unsafe_existing_file(media_path) ||
        looks_like_ffmpeg_playlist(media_path) ||
        has_image_sequence_pattern(media_path)) {
        err << "ERROR: refusing to post-process a non-regular or "
               "playlist-disguised file: "
            << media_path << "\n";
        return {1, media_path};
    }
    PpYdl ydl = make_pp_ydl(opts, out, err);
    Value pp_info = info;
    pp_info.set("filepath", Value(media_path));
    pp_info.set("ext", Value(path_ext_lower(media_path)));
    int rc = 0;
    auto run_one = [&](PostProcessor& pp) {
        try {
            auto [to_delete, updated] = pp.run_impl(pp_info);
            pp_info = updated;
            for (const auto& f : to_delete)
                if (!f.empty() && f != fstr(pp_info, "filepath"))
                    remove_partial_output(f);
        } catch (const std::exception& ex) {
            err << "ERROR: post-processing failed: " << ex.what()
                << " (is ffmpeg installed?)\n";
            rc = 1;
        }
    };
    if (!opts.remux_video.empty() && rc == 0) {
        FFmpegVideoRemuxerPP pp(&ydl, opts.remux_video);
        run_one(pp);
    }
    if (!opts.recode_video.empty() && rc == 0) {
        FFmpegVideoConvertorPP pp(&ydl, opts.recode_video);
        run_one(pp);
    }
    if (want_metadata && rc == 0) {
        // Implied by --add-metadata: chapters on, infojson only
        // when one already exists ('if_exists'); explicit
        // --embed-info-json generates and attaches it.
        Value infojson = opts.embed_info_json.has_value()
                             ? Value(*opts.embed_info_json)
                             : Value("if_exists");
        FFmpegMetadataPP pp(
            &ydl, opts.add_metadata,
            opts.add_chapters.value_or(opts.add_metadata), infojson);
        run_one(pp);
    }
    if (opts.split_chapters && rc == 0) {
        FFmpegSplitChaptersPP pp(
            &ydl,
            opts.post_wire.force_keyframes_at_cuts.value_or(false));
        run_one(pp);
    }
    return {rc, fstr(pp_info, "filepath")};
}

// --concat-playlist at playlist level (upstream 'playlist' PP).
int run_concat_playlist(const Value& playlist_info,
                        const std::vector<std::string>& files,
                        const CliOptions& opts, std::ostream& out,
                        std::ostream& err) {
    std::string policy = lower(opts.concat_playlist);
    if (policy == "never" || files.empty()) return 0;
    bool only_multi = policy != "always";
    if (only_multi && fstr(playlist_info, "_type") != "multi_video")
        return 0;
    PpYdl ydl = make_pp_ydl(opts, out, err);
    Value info = playlist_info;
    std::vector<Value> entries;
    for (const auto& f : files) {
        Value dl = Value::object(
            {{"filepath", Value(f)},
             {"ext", Value(path_ext_lower(f))}});
        entries.push_back(Value::object(
            {{"requested_downloads", Value::array({dl})}}));
    }
    info.set("entries", Value(entries));
    FFmpegConcatPP pp(&ydl, only_multi);
    try {
        auto [to_delete, updated] = pp.run_impl(info);
        for (const auto& f : to_delete) remove_partial_output(f);
        const Value* rd = updated.find("requested_downloads");
        if (rd && rd->is_array() && !rd->as_array().empty())
            out << "[Concat] " << fstr(rd->as_array()[0], "filepath")
                << "\n";
        return 0;
    } catch (const std::exception& ex) {
        err << "ERROR: concatenation failed: " << ex.what() << "\n";
        return 1;
    }
}

// ---- SponsorBlock wiring (yt_dlp/__init__.py get_postprocessors) ----
// SponsorBlockPP runs at after_filter with categories =
// mark | remove; ModifyChaptersPP runs at post_process with
// remove_sponsor_segments = remove (remove wins over mark inside
// ModifyChaptersPP). --no-sponsorblock clears both sets.
std::vector<std::string> sponsorblock_query_categories(
    const CliOptions& opts) {
    std::vector<std::string> query;
    if (opts.no_sponsorblock) return query;
    for (const auto& c : opts.sponsorblock_mark)
        if (std::find(query.begin(), query.end(), c) == query.end())
            query.push_back(c);
    for (const auto& c : opts.sponsorblock_remove)
        if (std::find(query.begin(), query.end(), c) == query.end())
            query.push_back(c);
    return query;
}

PpYdl make_cli_pp_ydl(std::ostream& err) {
    PpYdl ydl;
    ydl.to_screen = [&err](const std::string& msg) {
        err << msg << "\n";
    };
    ydl.report_warning = [&err](const std::string& msg) {
        err << "WARNING: " << msg << "\n";
    };
    return ydl;
}

// Chapter-title template: same %(field)s/%(field)d/%(field)f/
// %(field)l expansion as --print (expand_print_template above),
// with the tighter 16 KiB cap chapter titles had.
std::string evaluate_chapter_title(const std::string& tmpl,
                                   const Value& chapter) {
    std::string out = expand_print_template(tmpl, chapter);
    if (out.size() > 16384) out.resize(16384);
    return out;
}

bool apply_sponsorblock_fetch(Value& info, const std::string& extractor,
                              const CliOptions& opts, const CliDeps& deps,
                              std::ostream& /*out*/, std::ostream& err,
                              std::string* error) {
    std::vector<std::string> query = sponsorblock_query_categories(opts);
    if (query.empty()) return true;
    std::string api = opts.sponsorblock_api.empty()
                          ? "https://sponsor.ajay.app"
                          : opts.sponsorblock_api;
    // Fail-closed API base: no whitespace/control (header/URL
    // injection), no userinfo (credentials in URL), no query or
    // fragment (the PP appends its own path + query).
    bool api_ok = api.size() <= 2048 &&
                  api.find_first_of(" \t\r\n?#") == std::string::npos;
    if (api_ok) {
        std::string rest = api;
        size_t scheme = rest.find("://");
        if (scheme != std::string::npos) rest = rest.substr(scheme + 3);
        std::string authority = rest.substr(0, rest.find('/'));
        api_ok = !authority.empty() &&
                 authority.find('@') == std::string::npos;
    }
    if (!api_ok) {
        if (error) *error = "invalid --sponsorblock-api value: " + api;
        return false;
    }
    if (fstr(info, "extractor_key").empty() && !extractor.empty())
        info.set("extractor_key", Value(extractor));
    PpYdl ydl = make_cli_pp_ydl(err);
    // Bounded fetch: the hash-prefix bucket reply is capped
    // during the transfer (8 MiB); over-cap is a hard error,
    // never a silent "no segments". deps.fetch is the throttled
    // CLI fetch path, so --sleep-requests applies here too.
    constexpr std::int64_t kSponsorBlockCap = 8 << 20;
    ydl.urlopen = [&deps](const std::string& url,
                          const std::map<std::string, std::string>&)
        -> std::vector<uint8_t> {
        if (deps.fetch) {
            FetchRequest req;
            req.url = url;
            req.max_bytes = kSponsorBlockCap;
            auto got = deps.fetch(req);
            if (got && !got->failed &&
                static_cast<std::int64_t>(got->content.size()) <=
                    kSponsorBlockCap)
                return std::vector<uint8_t>(got->content.begin(),
                                            got->content.end());
            if (got && static_cast<std::int64_t>(got->content.size()) >
                           kSponsorBlockCap)
                throw PostProcessingError(
                    "SponsorBlock API reply exceeds the 8 MiB cap");
            throw NetworkError("SponsorBlock API fetch failed");
        }
        bool over = false;
        auto body = fetch_bytes_capped(deps, url, {},
                                       kSponsorBlockCap, &over);
        if (over)
            throw PostProcessingError(
                "SponsorBlock API reply exceeds the 8 MiB cap");
        if (!body) throw NetworkError("SponsorBlock API fetch failed");
        return std::vector<uint8_t>(body->begin(), body->end());
    };
    try {
        SponsorBlockPP pp(&ydl, query, api);
        auto [files, updated] = pp.run_wrapped(std::move(info));
        info = std::move(updated);
        return true;
    } catch (const std::exception& ex) {
        if (error) *error = ex.what();
        return false;
    }
}

int apply_sponsorblock_modify_chapters(const Value& info_in,
                                       const std::string& media_path,
                                       const CliOptions& opts,
                                       std::ostream& /*out*/,
                                       std::ostream& err) {
    if (sponsorblock_query_categories(opts).empty()) return 0;
    Value info = info_in;
    info.set("filepath", Value(media_path));
    info.set("__real_download", Value(true));
    PpYdl ydl = make_cli_pp_ydl(err);
    ydl.evaluate_outtmpl = [](const std::string& tmpl,
                              const Value& chapter) {
        return evaluate_chapter_title(tmpl, chapter);
    };
    FFmpegPostProcessor ffpp(&ydl);
    FfmpegRunner runner;
    runner.real_duration = [&ffpp](const std::string& path) {
        return ffpp.get_real_video_duration(path, false);
    };
    runner.force_keyframes = [&ffpp](
                                 const std::string& filename,
                                 const std::vector<double>& timestamps) {
        return ffpp.force_keyframes(filename, timestamps);
    };
    runner.concat_files = [&ffpp](
                              const std::vector<std::string>& in_files,
                              const std::string& out_file,
                              const std::vector<ConcatOpts>& concat_opts) {
        ffpp.concat_files(in_files, out_file, concat_opts);
    };
    try {
        ModifyChaptersPP pp(
            &ydl, {}, opts.sponsorblock_remove, {},
            opts.sponsorblock_chapter_title,
            opts.post_wire.force_keyframes_at_cuts.value_or(false),
            runner);
        auto [files_to_delete, updated] =
            pp.run_wrapped(std::move(info));
        for (const auto& f : files_to_delete)
            if (!f.empty() && f != media_path)
                remove_partial_output(f);
        return 0;
    } catch (const std::exception& ex) {
        err << "ERROR: " << ex.what() << "\n";
        return 1;
    }
}

}  // namespace cli_detail

std::string cli_merge_output_ext(const CliOptions& opts,
                                 const Value& info,
                                 const std::vector<Value>& selected) {
    // Upstream _merge: video/audio format lists by codec !=
    // 'none' (a missing codec counts, like f.get('vcodec')).
    std::vector<std::optional<std::string>> vcodecs, acodecs;
    std::vector<std::string> vexts, aexts;
    auto codec = [](const Value& f, const char* key)
        -> std::optional<std::string> {
        const Value* v = f.find(key);
        if (!v || v->is_null()) return std::nullopt;
        return v->is_string() ? std::optional<std::string>(v->as_string())
                              : std::optional<std::string>(v->dump());
    };
    for (const auto& f : selected) {
        auto vc = codec(f, "vcodec"), ac = codec(f, "acodec");
        bool is_video = vc != std::optional<std::string>("none");
        bool is_audio = ac != std::optional<std::string>("none");
        if (!vc && !ac) {
            // No codec info at all (Generic direct-media
            // formats): upstream counts the format as both
            // streams and lands on mkv, but the CLI selected
            // this pair as video+audio parts, so infer the
            // role from the extension instead -- an mp4+m4a
            // pair merges to mp4, as it did before this option
            // existed. Explicit codec fields keep upstream
            // semantics above.
            std::string ext = lower(fstr(f, "ext"));
            is_audio = ext == "m4a" || ext == "mp3" ||
                       ext == "opus" || ext == "ogg" ||
                       ext == "wav" || ext == "flac" ||
                       ext == "aac" || ext == "weba";
            is_video = !is_audio;
        }
        if (is_video) {
            vcodecs.push_back(vc);
            vexts.push_back(lower(fstr(f, "ext")));
        }
        if (is_audio) {
            acodecs.push_back(ac);
            aexts.push_back(lower(fstr(f, "ext")));
        }
    }
    std::vector<std::string> preferences;
    if (!opts.merge_output_format && opts.prefer_free_formats)
        // --prefer-free-formats (upstream _merge): prefer webm,
        // then mkv, when no explicit merge-output-format given.
        preferences = {"webm", "mkv"};
    if (opts.merge_output_format) {
        size_t pos = 0;
        while (pos <= opts.merge_output_format->size()) {
            size_t slash = opts.merge_output_format->find('/', pos);
            std::string entry = opts.merge_output_format->substr(
                pos, slash == std::string::npos ? std::string::npos
                                                : slash - pos);
            // Only supported containers may become the output
            // extension / ffmpeg muxer. Upstream's prefix
            // validation lets junk through ("mp4junk" -> ext
            // "mp4junk", "mp4/" -> ext ""); dropping those
            // entries is a deliberate safety divergence, every
            // valid value behaves identically.
            if (entry == "avi" || entry == "flv" || entry == "mkv" ||
                entry == "mov" || entry == "mp4" || entry == "webm")
                preferences.push_back(entry);
            if (slash == std::string::npos) break;
            pos = slash + 1;
        }
    }
    std::string ext =
        get_compatible_ext(vcodecs, acodecs, vexts, aexts, preferences);
    if (ext.empty()) ext = "mkv";
    // Upstream process_info: with merge_output_format unset, a
    // webm merge that must embed a thumbnail becomes mkv.
    if (!opts.merge_output_format && ext == "webm" &&
        opts.embed_thumbnail) {
        const Value* thumbs = info.find("thumbnails");
        if (thumbs && thumbs->truthy()) ext = "mkv";
    }
    return ext;
}

namespace cli_detail {
int process_video(const Value& info_in, const std::string& extractor,
                  const CliOptions& opts, const CliDeps& deps,
                  std::ostream& out, std::ostream& err,
                  const LimitsState& state, bool* counted,
                  std::vector<std::string>* downloaded = nullptr) {
    *counted = false;
    // Mutable copy: SponsorBlock fetch (after_filter) attaches
    // sponsorblock_chapters to info before download/PP stages.
    Value info = info_in;
    // -S/--format-sort(-force): order formats with FormatSorter
    // before any listing/printing/selection, like upstream
    // process_ie_result. Inactive (no user sort, no force) the
    // extractor order and CLI score ranking are unchanged.
    const bool format_presorted = format_sort_active(opts);
    if (format_presorted) {
        std::string sort_error = sort_info_formats(info, opts, &err);
        if (!sort_error.empty()) {
            err << "ERROR: " << sanitize_log_text(sort_error) << "\n";
            return 1;
        }
    }
    // Screen (info) output: suppressed under --quiet, redirected
    // to stderr under --quiet --verbose (upstream screen stream).
    // Data output (JSON/get-*/tables) always stays on `out`.
    const bool screen_suppressed = cli_screen_suppressed(opts);
    std::ostream& screen = cli_quiet(opts) ? err : out;
    std::ostringstream suppressed_sink;
    {
        const std::string& cs = opts.convert_subs;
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
    if (!opts.remux_video.empty() &&
        !valid_remux_mapping(opts.remux_video)) {
        err << "ERROR: unsupported --remux-video '" << opts.remux_video
            << "'\n";
        return 1;
    }
    if (!opts.recode_video.empty() &&
        !valid_remux_mapping(opts.recode_video)) {
        err << "ERROR: unsupported --recode-video '"
            << opts.recode_video << "'\n";
        return 1;
    }
    std::optional<double> audio_quality;
    if (!opts.audio_quality.empty()) {
        audio_quality = parse_audio_quality(opts.audio_quality);
        if (!audio_quality) {
            err << "ERROR: invalid --audio-quality '"
                << opts.audio_quality
                << "' (0-10 VBR scale or bitrate like 128K)\n";
            return 1;
        }
    }
    if (opts.extract_audio && !opts.audio_format.empty() &&
        !valid_audio_format(lower(opts.audio_format))) {
        err << "ERROR: unsupported --audio-format '" << opts.audio_format
            << "' (mp3, wav, m4a, opus, flac, best)\n";
        return 1;
    }
    // Views/age filter first, like upstream _match_entry in
    // process_video_result: it suppresses listings, forced
    // printings (-g/--get-*/--print-json/-j), the exec
    // pre_process/after_filter stages and the download, and
    // the item does not count toward --max-downloads.
    // --dump-single-json is the exception: upstream dumps the
    // (filtered) result from the download wrapper afterwards.
    if (auto reason = limits_skip_reason_impl(info, opts)) {
        if (opts.dump_single_json && !opts.dump_json &&
            !opts.print_json && !opts.no_simulate) {
            out << info.dump() << "\n";
            return 0;
        }
        // Upstream is quiet in the json/get modes, so the skip
        // message would only pollute the printed field there.
        bool quiet = opts.dump_json || opts.print_json ||
                     opts.get_title || opts.get_id ||
                     opts.get_thumbnail || opts.get_description ||
                     opts.get_duration || opts.get_filename ||
                     opts.get_format || opts.get_url;
        if (!quiet) out << "[download] " << *reason << "\n";
        return 0;  // filtered out: never downloads, even
                   // under --no-simulate
    }
    // SponsorBlockPP (after_filter): fetch mark/remove segments
    // once the entry passed the match filter; fail-closed.
    {
        std::string sb_error;
        if (!apply_sponsorblock_fetch(info, extractor, opts, deps, out,
                                      err, &sb_error)) {
            err << "ERROR: " << sb_error << "\n";
            return 1;
        }
    }
    // --check-all-formats (check_formats is True upstream):
    // probe every format and thumbnail up front and drop the
    // undownloadable ones, so listings, -j dumps and selection
    // below only ever see working formats. Probing runs
    // best-first like upstream's reversed LazyList. The other
    // modes probe lazily during selection (see select_checked).
    std::map<std::string, bool> check_cache;
    std::optional<std::vector<Value>> checked_all;
    if (opts.check_formats == CheckFormatsMode::All) {
        std::ostream& cscreen =
            screen_suppressed ? suppressed_sink : screen;
        if (const Value* thumbs = info.find("thumbnails");
            thumbs && thumbs->is_array() &&
            !thumbs->as_array().empty()) {
            std::vector<Value> kept;
            for (auto it = thumbs->as_array().rbegin();
                 it != thumbs->as_array().rend(); ++it) {
                Value thumb = *it;
                std::string tid = fstr(thumb, "id");
                cscreen << "[info] Testing thumbnail "
                        << sanitize_log_text(tid) << "\n";
                Value probe_fmt = Value::object({});
                probe_fmt.set("format_id", Value(tid));
                probe_fmt.set("url", Value(fstr(thumb, "url")));
                if (probe_format(info, probe_fmt, opts, deps))
                    kept.push_back(thumb);
                else
                    cscreen << "[info] Unable to connect to thumbnail "
                            << sanitize_log_text(tid) << ". Skipping...\n";
            }
            std::reverse(kept.begin(), kept.end());
            info.set("thumbnails", Value(Value::Array(std::move(kept))));
        }
        std::vector<Value> all = info_formats(info);
        std::vector<Value> kept;
        for (auto it = all.rbegin(); it != all.rend(); ++it) {
            Value f = *it;
            // DRM formats are removed before checking upstream
            // (unless --allow-unplayable-formats): never probe
            // a format selection cannot pick anyway.
            if (!opts.allow_unplayable_formats) {
                const Value* hd = f.find("has_drm");
                if (hd && hd->truthy() &&
                    !(hd->is_string() && hd->as_string() == "maybe"))
                    continue;
            }
            bool ok = check_one_format(info, f, opts, deps, cscreen,
                                       err, false, &check_cache);
            f.set("__working", Value(ok));
            if (ok) {
                f.erase("__needs_testing");
                kept.push_back(f);
            }
        }
        std::reverse(kept.begin(), kept.end());
        checked_all = kept;
        // Reflect the survivors in the info dict itself so -j /
        // --print-json / metafiles dump the checked list, like
        // upstream's LazyList formats. Only when the extractor
        // actually gave a formats list (a synthesized single
        // format must not turn into a circular formats entry).
        if (const Value* orig = info.find("formats");
            orig && orig->is_array()) {
            std::vector<Value> dumped;
            for (const auto& f : kept) {
                Value d = f;
                d.erase("__working");
                dumped.push_back(d);
            }
            info.set("formats", Value(Value::Array(std::move(dumped))));
        }
    }
    if (opts.dump_single_json && !opts.dump_json && !opts.print_json &&
        !opts.no_simulate) {
        *counted = true;
        // Upstream raises MaxDownloadsReached before the
        // wrapper dumps the json, so a reaching item prints
        // no json at all.
        if (max_downloads_reached_after(opts, state)) return 0;
        out << info.dump() << "\n";
        return 0;
    }
    if (!run_exec_stage(opts, deps, "pre_process", info, out, err) ||
        !run_exec_stage(opts, deps, "after_filter", info, out, err))
        return 1;
    if (opts.dump_json || opts.print_json ||
        opts.dump_single_json) {
        out << YoutubeDL::sanitize_info(info).dump() << "\n";
        // -j/-J imply simulate unless --no-simulate: then the
        // JSON is printed and the download still happens (and
        // counting happens at the video stage below).
        if ((opts.dump_json || opts.dump_single_json) &&
            !opts.no_simulate) {
            *counted = true;
            return 0;
        }
    }
    if (opts.list_subs || opts.list_thumbnails) {
        if (opts.list_subs) out << format_subtitles_table(info);
        if (opts.list_thumbnails) out << format_thumbnails_table(info);
        if (!opts.no_simulate) return 0;  // list_only simulate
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
            out << (d && d->is_number() && std::isfinite(d->as_number())
                        ? std::to_string(static_cast<long long>(
                              std::clamp(d->as_number(), -9.0e18, 9.0e18)))
                        : std::string())
                << "\n";
        }
        if (!opts.get_filename && !opts.get_format &&
            !opts.get_url && !opts.no_simulate) {
            *counted = true;
            return 0;
        }
    }
    // --check-all-formats survivors when probed (their order
    // preserves the presorted order when -S is active).
    auto formats = checked_all ? *checked_all : info_formats(info);
    // Upstream process_info_dict: DRM formats (has_drm truthy
    // and not 'maybe') are removed before listing/selection
    // unless --allow-unplayable-formats was given. The summary
    // ("best: ..."), the -F table and selection all see the
    // same filtered list; --check-formats probing therefore
    // only sees DRM formats under --allow-unplayable-formats
    // (or has_drm='maybe').
    bool drm_removed_all = false;
    if (!opts.allow_unplayable_formats) {
        std::vector<Value> kept;
        for (const auto& f : formats) {
            const Value* hd = f.find("has_drm");
            bool drm = hd && hd->truthy() &&
                       !(hd->is_string() && hd->as_string() == "maybe");
            if (!drm) kept.push_back(f);
        }
        drm_removed_all = !formats.empty() && kept.empty();
        formats = kept;
    }
    if (!opts.get_url && !opts.get_filename && !opts.get_format &&
        !screen_suppressed) {
        // Summary sees the same checked/DRM-filtered list as
        // selection (score-ranked unless presorted).
        Value summary_info = info.deep_copy();
        summary_info.set("formats", Value(Value::Array(formats)));
        screen << format_info_summary(
            summary_info, extractor,
            format_presorted ? &formats : nullptr);
    }
    if (opts.list_formats) {
        out << format_format_table(
            info, effective_listformats_table(opts), &formats,
            format_presorted);
        if (formats.empty()) {
            err << "ERROR: "
                << (drm_removed_all
                        ? "This video is DRM protected"
                        : "no downloadable formats found")
                << "\n";
            return 1;
        }
        if (!opts.no_simulate) return 0;  // list_only simulate
    }
    // Format selection, including "video+audio" merge specs,
    // comma-separated multiple downloads, "all" (--all-formats)
    // and "mergeall". Each group is one output file: a merge
    // group has >1 parts, pruned by the multistreams flags.
    const bool allow_multi_video =
        effective_allow_multiple_video_streams(opts);
    const bool allow_multi_audio =
        effective_allow_multiple_audio_streams(opts);
    const bool prefer_free = opts.prefer_free_formats;
    std::vector<std::vector<Value>> selected_groups;
    // Selection with format checking. --check-formats
    // ('selected') probes each candidate the selector picks and
    // falls through to the next one on failure, like upstream's
    // lazy _check_formats inside build_format_selector; the
    // default (Unset) does the same only for has_drm /
    // __needs_testing formats; --no-check-formats and
    // --check-all-formats (already probed above) never probe
    // here. A format that fails is removed from the pool, so
    // fallback chains (a/b) and merge parts re-select cleanly.
    auto select_checked =
        [&](const std::string& sel_spec,
            std::string* sel_err) -> std::optional<Value> {
        std::vector<Value> pool = formats;
        while (true) {
            auto picked = select_format(pool, sel_spec, sel_err,
                                        format_presorted, prefer_free);
            if (!picked) return std::nullopt;
            bool must_check =
                opts.check_formats == CheckFormatsMode::Selected ||
                (opts.check_formats == CheckFormatsMode::Unset &&
                 format_needs_testing(*picked));
            if (!must_check) return picked;
            std::ostream& cscreen =
                screen_suppressed ? suppressed_sink : screen;
            if (check_one_format(info, *picked, opts, deps, cscreen,
                                 err, true, &check_cache)) {
                picked->set("__working", Value(true));
                picked->erase("__needs_testing");
                return picked;
            }
            std::string pid = fstr(*picked, "format_id");
            std::string purl = fstr(*picked, "url");
            std::vector<Value> rest;
            for (const auto& f : pool)
                if (!(fstr(f, "format_id") == pid &&
                      fstr(f, "url") == purl))
                    rest.push_back(f);
            if (rest.size() == pool.size()) return std::nullopt;
            pool = std::move(rest);
            if (pool.empty()) {
                if (sel_err)
                    *sel_err = "format '" + sel_spec +
                               "' is not available (see -F)";
                return std::nullopt;
            }
        }
    };
    // all/mergeall yield a whole list at once: probe-filter it
    // with the same must-check rule (selected: every format,
    // unset: only has_drm/__needs_testing; check-all already
    // probed, no-check never probes).
    auto filter_checked = [&](std::vector<Value> list) {
        std::vector<Value> kept;
        for (auto& f : list) {
            bool must_check =
                opts.check_formats == CheckFormatsMode::Selected ||
                (opts.check_formats == CheckFormatsMode::Unset &&
                 format_needs_testing(f));
            if (!must_check) {
                kept.push_back(f);
                continue;
            }
            std::ostream& cscreen =
                screen_suppressed ? suppressed_sink : screen;
            if (check_one_format(info, f, opts, deps, cscreen, err,
                                 true, &check_cache)) {
                f.set("__working", Value(true));
                f.erase("__needs_testing");
                kept.push_back(f);
            }
        }
        return kept;
    };
    std::string spec = trim(opts.format_spec);
    std::string sel_error;
    auto split_top = [](const std::string& text, char delim) {
        std::vector<std::string> parts;
        int depth = 0;
        size_t begin = 0;
        for (size_t i = 0; i < text.size(); ++i) {
            if (text[i] == '[') ++depth;
            else if (text[i] == ']') depth = std::max(0, depth - 1);
            else if (text[i] == delim && depth == 0) {
                parts.push_back(trim(text.substr(begin, i - begin)));
                begin = i + 1;
            }
        }
        parts.push_back(trim(text.substr(begin)));
        return parts;
    };
    auto base_name = [](const std::string& part) {
        return lower(trim(part.substr(0, part.find('['))));
    };
    if (spec.empty()) {
        auto format = select_checked(spec, &sel_error);
        if (!format) {
            err << "ERROR: "
                << (drm_removed_all ? std::string(
                                          "This video is DRM protected")
                                    : sel_error)
                << "\n";
            return 1;
        }
        std::vector<Value> selected{*format};
        if (opts.extract_audio) {
            // -x with no -f: yt-dlp's default format becomes
            // bestaudio/best, so take the audio-only format
            // directly (251 opus on YouTube) instead of going
            // through the bestvideo+bestaudio merge path below
            // and discarding the video part.
            std::string audio_err;
            if (auto audio = select_checked("bestaudio", &audio_err);
                audio && has_audio(*audio))
                selected = {*audio};
        } else {
            // No -f given: yt-dlp's default is
            // bestvideo*+bestaudio/best, or
            // bestvideo+bestaudio/best when
            // --audio-multistreams is on. When a video-only
            // format beats the best muxed one (YouTube: 2160p
            // video-only vs 360p muxed), merge it with best
            // audio instead of settling for low-res muxed.
            std::string verr, aerr;
            auto video = select_checked("bestvideo", &verr);
            auto audio = select_checked("bestaudio", &aerr);
            if (video && audio && !has_audio(*video) &&
                !has_video(*audio) &&
                (allow_multi_audio ||
                 fnum(*video, "height") > fnum(*format, "height")))
                selected = {*video, *audio};
        }
        // Plain "best" landing on a video-only format (no muxed
        // format exists, e.g. niconico): pair it with best audio
        // and merge, like yt-dlp's bestvideo+bestaudio default.
        if (selected.size() == 1 && !opts.extract_audio &&
            has_video(*format) && !has_audio(*format)) {
            std::string audio_err;
            if (auto audio = select_checked("bestaudio", &audio_err);
                audio && !has_video(*audio))
                selected.push_back(*audio);
        }
        selected_groups.push_back(std::move(selected));
    } else {
        for (const std::string& part : split_top(spec, ',')) {
            if (part.empty()) {
                err << "ERROR: invalid format specification: "
                    << spec << "\n";
                return 1;
            }
            if (base_name(part) == "all") {
                auto all = filter_checked(select_all_formats(
                    formats, part, &sel_error, prefer_free,
                    format_presorted));
                if (all.empty()) {
                    err << "ERROR: "
                        << (sel_error.empty()
                                ? "no working format matches '" + part +
                                      "' (see -F)"
                                : sel_error)
                        << "\n";
                    return 1;
                }
                for (auto& f : all)
                    selected_groups.push_back({std::move(f)});
                continue;
            }
            if (base_name(part) == "mergeall") {
                auto merged = filter_checked(select_mergeall_formats(
                    formats, part, allow_multi_video, allow_multi_audio,
                    &sel_error, prefer_free, format_presorted));
                if (merged.empty()) {
                    err << "ERROR: "
                        << (sel_error.empty()
                                ? "no working format matches '" + part +
                                      "' (see -F)"
                                : sel_error)
                        << "\n";
                    return 1;
                }
                selected_groups.push_back(std::move(merged));
                continue;
            }
            auto merge_parts = split_top(part, '+');
            if (merge_parts.size() > 64) {
                err << "ERROR: too many formats to merge (max 64): "
                    << part << "\n";
                return 1;
            }
            std::vector<Value> group;
            for (const std::string& sub : merge_parts) {
                if (sub.empty() || base_name(sub) == "all" ||
                    base_name(sub) == "mergeall") {
                    err << "ERROR: invalid format specification: "
                        << spec << "\n";
                    return 1;
                }
                auto got = select_checked(sub, &sel_error);
                if (!got) {
                    err << "ERROR: " << sel_error << "\n";
                    return 1;
                }
                // Iterative pairwise _merge pruning, like
                // upstream ((a+b)+c): duplicate streams are
                // dropped unless the matching multistreams
                // flag allows them.
                group.push_back(*got);
                if (group.size() > 1)
                    group = prune_merge_formats(
                        group, allow_multi_video, allow_multi_audio);
            }
            if (group.empty()) {
                err << "ERROR: no format matches '" << part
                    << "' (see -F)\n";
                return 1;
            }
            // Plain "best" landing on a video-only format: pair
            // with best audio (existing CLI behaviour).
            std::string b = lower(part);
            if (group.size() == 1 && !opts.extract_audio &&
                (b == "best" || b == "b") && has_video(group[0]) &&
                !has_audio(group[0])) {
                std::string audio_err;
                if (auto audio = select_checked("bestaudio", &audio_err);
                    audio && !has_video(*audio))
                    group.push_back(*audio);
            }
            selected_groups.push_back(std::move(group));
        }
    }
    if (selected_groups.empty()) {
        err << "ERROR: no downloadable formats found\n";
        return 1;
    }
    // Flat view for get-url/get-format/exec: every selected part.
    std::vector<Value> selected;
    for (const auto& g : selected_groups)
        selected.insert(selected.end(), g.begin(), g.end());
    *counted = true;
    if (int prc = emit_print_templates(
            opts, info,
            {"pre_process", "after_filter", "video", "before_dl"}, out,
            err))
        return prc;
    if (!run_exec_stage(opts, deps, "video",
                        exec_info(info, &selected[0]), out, err))
        return 1;
    if (opts.get_url || opts.get_filename || opts.get_format) {
        if (opts.get_url)
            for (const auto& f : selected)
                out << fstr(f, "url") << "\n";
        if (opts.get_format)
            for (const auto& f : selected)
                out << fstr(f, "format") << "\n";
        if (opts.get_filename) {
            for (const auto& group : selected_groups) {
                // deep_copy: Value copies share the object, and
                // setting the merged ext must not pollute the
                // selected part itself.
                Value fmt = group[0].deep_copy();
                if (group.size() > 1)
                    fmt.set("ext", Value(cli_merge_output_ext(
                                       opts, info, group)));
                out << ((opts.files.autonumber_start ||
                         opts.files.autonumber_size ||
                         opts.files.outtmpl_na_placeholder)
                            ? cli_files_output_path(
                                  opts.files,
                                  cli_files_effective_template(
                                      opts.files, opts.output_template),
                                  info, fmt)
                            : output_path_for(opts.output_template,
                                              info, fmt, &opts))
                    << "\n";
            }
        }
        if (!opts.no_simulate) return 0;
    }
    if (opts.simulate || print_implies_simulate(opts)) {
        if (!screen_suppressed) {
            screen << "  Selected format:";
            for (size_t gi = 0; gi < selected_groups.size(); ++gi) {
                const auto& group = selected_groups[gi];
                for (size_t i = 0; i < group.size(); ++i)
                    screen << (gi == 0 && i == 0 ? " "
                               : i ? " + "
                                   : ", ")
                           << sanitize_log_text(
                                  fstr(group[i], "format_id"))
                           << " "
                           << sanitize_log_text(fstr(group[i], "ext"))
                           << " ("
                           << sanitize_log_text(
                                  format_protocol(group[i]))
                           << ")";
            }
            screen << "\n";
            if (sidecars_requested(opts) || metafiles_requested(opts))
                screen << "  Sidecars: subtitles/thumbnail/metafiles "
                          "would be written next to the media file\n";
        }
        return 0;
    }
    // One output file per selected group; --all-formats /
    // comma specs therefore download each format in turn,
    // like upstream process_info per selected format.
    auto download_group = [&](std::vector<Value> selected) -> int {
    // --max-downloads is enforced by the limits state (rc 101,
    // --break-per-input reset, 0 = unlimited); the download_wire
    // counter mirrors the same cap for params/library use and
    // must not double-enforce it here.
    if (opts.extract_audio && selected.size() > 1) {
        // Keep every audio-bearing part (multiple under
        // --audio-multistreams); video-only parts are dropped
        // instead of merged-then-discarded.
        std::vector<Value> audio_parts;
        for (const auto& f : selected)
            if (mux_stream_present(f, true)) audio_parts.push_back(f);
        if (!audio_parts.empty()) selected = std::move(audio_parts);
    }
    // Output path (ext adjusted for HLS concatenation / merging).
    // deep_copy: the merged ext/format_id set below must not
    // pollute selected[0] (Value copies share the object; the
    // unplayable-parts naming reads each part's own format_id).
    Value fmt = selected[0].deep_copy();
    bool merging = selected.size() > 1;
    std::string protocol = format_protocol(fmt);
    bool is_hls = protocol == "m3u8" || protocol == "m3u8_native" ||
                  protocol == "soopvod";
    if (merging) {
        std::string merge_ext =
            cli_merge_output_ext(opts, info, selected);
        if (!opts.merge_output_format && merge_ext == "mkv" &&
            opts.embed_thumbnail) {
            CliOptions no_embed = opts;
            no_embed.embed_thumbnail = false;
            if (cli_merge_output_ext(no_embed, info, selected) ==
                "webm")
                err << "WARNING: webm doesn't support embedding a "
                       "thumbnail, mkv will be used\n";
        }
        fmt.set("ext", Value(merge_ext));
        // Upstream merged dict: format_id is the parts joined
        // with '+', so %(format_id)s reflects the merge.
        std::string joined_id, joined_format;
        for (const auto& f : selected) {
            if (!joined_id.empty()) joined_id += "+";
            joined_id += fstr(f, "format_id");
            if (!joined_format.empty()) joined_format += "+";
            joined_format += fstr(f, "format");
        }
        if (!joined_id.empty())
            fmt.set("format_id", Value(joined_id));
        if (!joined_format.empty())
            fmt.set("format", Value(joined_format));
    } else if (is_hls) {
        // Concatenated TS unless the playlist carries an fMP4 init;
        // we cannot know before fetching, so name it .ts (playable
        // everywhere; remux with ffmpeg if mp4 is needed).
        if (lower(fstr(fmt, "ext")) != "ts") fmt.set("ext", Value("ts"));
    }
    std::string path =
        (opts.files.autonumber_start || opts.files.autonumber_size ||
         opts.files.outtmpl_na_placeholder)
            ? cli_files_output_path(
                  opts.files,
                  cli_files_effective_template(opts.files,
                                               opts.output_template),
                  info, fmt)
            : output_path_for(opts.output_template, info, fmt, &opts);
    if (!output_path_contained(effective_output_template(opts), path)) {
        err << "ERROR: output path escapes the template directory: "
            << path << "\n";
        return 1;
    }
    if (opts.files.overwrites == CliOverwrites::No &&
        !opts.skip_download && path_lexists(path)) {
        out << "[download] " << path
            << " has already been downloaded (--no-overwrites)\n";
        return 0;
    }
    // --download-sections: resolve against this info dict now
    // (chapter regexes / negative timestamps need chapters and
    // duration). No match = download nothing, as upstream.
    std::vector<DownloadSectionRange> section_ranges;
    if (!opts.download_sections.empty() && !opts.skip_download) {
        std::string sec_error;
        auto resolved = resolve_download_sections(
            opts.download_sections, info, &sec_error);
        if (!resolved) {
            err << "ERROR: " << sec_error << "\n";
            return 1;
        }
        if (resolved->empty()) {
            out << "[info] " << fstr(info, "id")
                << ": no chapters matching --download-sections; "
                   "nothing to download\n";
            return 0;
        }
        section_ranges = *resolved;
    }
    std::error_code ec;
    std::filesystem::path fpath(path);
    if (fpath.has_parent_path())
        std::filesystem::create_directories(fpath.parent_path(), ec);
    // TOCTOU re-check: a component swapped for a symlink
    // during create_directories must not redirect the
    // sidecar/media writes outside the template directory.
    // Must use the effective template (with --paths home
    // prepended) like the first check above: the raw template
    // rejects every --paths destination outside the cwd.
    if (!output_path_contained(effective_output_template(opts), path)) {
        err << "ERROR: output path escapes the template directory: "
            << path << "\n";
        return 1;
    }
    SidecarFiles sidecars;
    int sidecar_rc = 0;
    std::int64_t sidecar_bytes = 0;
    // Metafiles are written even with --skip-download (that is
    // its point) but never under --simulate (returned above).
    // Order mirrors upstream: description, subs/thumbs,
    // infojson, link files, then the skip_download check.
    {
        std::string media_ext = fstr(fmt, "ext");
        sidecar_rc |= write_description_file(
            info, path, media_ext, opts, "video", out, err);
    }
    if (sidecars_requested(opts))
        sidecar_rc = write_sidecars(
            info, path, opts, deps,
            screen_suppressed ? suppressed_sink : screen, err, &sidecars,
            &sidecar_bytes);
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
    {
        // Infojson carries the selected format's fields merged
        // in, like upstream's process_info_dict info_dict.
        Value merged = info;
        if (selected.size() == 1 && selected[0].is_object())
            for (const auto& [k, v] : selected[0].as_object())
                merged.set(k, v);
        merged.set("ext", Value(fstr(fmt, "ext")));
        if (selected.size() > 1) {
            merged.set("format_id", Value(fstr(fmt, "format_id")));
            merged.set("requested_formats",
                       Value(Value::Array(selected)));
        }
        std::string media_ext = fstr(fmt, "ext");
        sidecar_rc |= write_info_json_file(
            merged, path, media_ext, opts, "video", out, err);
        sidecar_rc |= write_link_files(info, path, media_ext, opts,
                                       out, err);
    }
    auto finish = [&](const std::string& media_path) {
        int rc = sidecar_rc;
        std::string final_path = media_path;
        if (!opts.skip_download) {
            auto [pp_rc, pp_path] =
                run_postprocessors(info, media_path, opts, out, err);
            rc |= pp_rc;
            final_path = pp_path;
            if (pp_rc != 0) return rc;
        }
        if (!section_ranges.empty()) {
            std::string cut_error;
            if (!cut_download_sections(final_path, section_ranges,
                                       out, &cut_error)) {
                err << "ERROR: " << cut_error << "\n";
                return 1;
            }
            // Section files are the deliverable; embedding
            // sidecars / SponsorBlock removal into the (possibly
            // removed) full file would be wrong, so skip both
            // for section downloads.
            return rc;
        }
        if (!opts.skip_download) {
            rc |= embed_sidecars(final_path, sidecars, opts,
                                 screen_suppressed ? suppressed_sink
                                                   : screen,
                                 err);
            // ModifyChaptersPP (post_process): mark chapters are
            // arranged into info, remove segments are cut from
            // the file. Runs after subtitle embedding, matching
            // upstream's PP order.
            rc |= apply_sponsorblock_modify_chapters(
                info, final_path, opts, out, err);
        }
        Value einfo = exec_info(info, &fmt, final_path, path);
        // Exec is the last PP of each category upstream; a failed
        // post_process skips after_move but after_video still runs.
        if (run_exec_stage(opts, deps, "post_process", einfo, out, err)) {
            if (!run_exec_stage(opts, deps, "after_move", einfo, out, err))
                rc |= 1;
        } else {
            rc |= 1;
        }
        if (!run_exec_stage(opts, deps, "after_video", einfo, out, err))
            rc |= 1;
        rc |= emit_print_templates(
            opts, info, {"post_process", "after_move", "after_video"},
            out, err);
        if (downloaded && rc == 0) downloaded->push_back(final_path);
        return rc;
    };
    // before_dl: _filename known, filepath not yet (upstream);
    // runs for --skip-download too, but not for --simulate (which
    // returned above).
    if (!run_exec_stage(opts, deps, "before_dl",
                        exec_info(info, &fmt, "", path), out, err))
        return 1;
    if (opts.skip_download) {
        int rc = sidecar_rc;
        if (!run_exec_stage(opts, deps, "after_video",
                            exec_info(info, &fmt, path, path), out, err))
            rc |= 1;
        rc |= emit_print_templates(
            opts, info, {"post_process", "after_move", "after_video"},
            out, err);
        return rc;
    }
    // symlink_status, not exists(): a dangling symlink at the
    // destination counts as present (exists() said no, and the
    // download then created the link's outside target).
    if (path_lexists(path) && !opts.force_overwrites &&
        opts.continue_dl) {
        if (!screen_suppressed)
            screen << "[download] " << sanitize_log_text(path)
                   << " has already been downloaded (use "
                      "--force-overwrites)\n";
        if (opts.extract_audio && !path_is_symlink(path)) {
            std::string want = lower(opts.audio_format);
            if (!want.empty() && want != "best" &&
                want != lower(fstr(fmt, "ext"))) {
                std::string converted =
                    convert_audio_with_ffmpeg(path, want, media_budget,
                                              audio_quality);
                if (converted.empty()) {
                    err << "ERROR: audio conversion failed (is ffmpeg "
                           "installed?)\n";
                    return 1;
                }
                if (!screen_suppressed)
                    screen << "[ExtractAudio] "
                           << sanitize_log_text(converted) << "\n";
                return finish(converted);
            }
        }
        return finish(path);
    }
    // Existing "<dest>.part": the CLI direct path downloads to
    // a claimed temp sibling and has no append/Range resume, so
    // it cannot honour continuedl for that file.  Say so
    // explicitly (pure decision in cli_wire_download) instead
    // of silently re-downloading; the .part is left untouched.
    // Library/external continuedl resume is unaffected.
    if (opts.continue_dl) {
        std::error_code pec;
        auto pst = std::filesystem::symlink_status(path + ".part", pec);
        bool regular = !pec && std::filesystem::is_regular_file(pst);
        std::int64_t part_size = 0;
        if (regular) {
            auto sz = std::filesystem::file_size(path + ".part", pec);
            if (!pec) part_size = static_cast<std::int64_t>(sz);
        }
        double exact = fnum(fmt, "filesize");
        std::optional<std::int64_t> expected;
        if (exact > 0 && exact < 9.0e18)
            expected = static_cast<std::int64_t>(exact);
        if (part_resume_decision(true, regular, part_size, expected) !=
            PartResumeDecision::kNoPart)
            err << "WARNING: " << sanitize_log_text(path + ".part")
                << " exists but the CLI download path cannot resume"
                   " .part files; re-downloading from scratch"
                   " (.part left untouched)\n";
    }
    // --paths temp: intermediary files are downloaded there
    // and renamed over the destination (same filesystem; a
    // cross-device rename fails explicitly below instead of
    // copying through a planted symlink).
    auto temp_base = [&opts](const std::string& p) {
        auto it = opts.paths.find("temp");
        if (it == opts.paths.end() || trim(it->second).empty())
            return p;
        std::string dir = expand_path(trim(it->second));
        std::error_code ec2;
        std::filesystem::create_directories(dir, ec2);
        size_t slash = p.find_last_of('/');
        std::string base =
            slash == std::string::npos ? p : p.substr(slash + 1);
        return dir + "/" + base;
    };
    if (!screen_suppressed)
        err << "[download] Destination: " << sanitize_log_text(path)
            << "\n";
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
                // The streaming path downloads natively; with an
                // external downloader selected it would silently
                // bypass it, so fall through to
                // download-then-convert instead.
                std::int64_t min_actual = -1;
                std::string converted =
                    external_applies(opts,
                                     format_protocol(selected[0])) ||
                            opts.test
                        ? std::string()
                        : download_and_convert_audio(
                              info, selected[0], path, want, deps, err,
                              media_budget, &max_exceeded,
                              opts.min_filesize, &min_actual,
                              audio_quality);
                if (max_exceeded) {
                    err << "ERROR: "
                        << max_filesize_error(*opts.max_filesize) << "\n";
                    return 1;
                }
                if (min_actual >= 0) {
                    err << "ERROR: "
                        << min_filesize_error(min_actual,
                                              *opts.min_filesize)
                        << "\n";
                    return 1;
                }
                if (!converted.empty()) {
                    if (!screen_suppressed)
                    screen << "[ExtractAudio] "
                           << sanitize_log_text(converted) << "\n";
                    return finish(converted);
                }
            }
        }
        // Download to a temp sibling, rename over the destination:
        // a pre-planted symlink at path is replaced, not followed,
        // and a failed --force-overwrites keeps the old file.
        std::string tmp_path = make_temp_sibling(temp_base(path));
        if (tmp_path.empty()) {
            err << "ERROR: cannot create temporary file next to " << path
                << "\n";
            return 1;
        }
        std::string dl_error;
        auto bytes = download_format_to(info, selected[0], tmp_path, deps,
                                        err, &dl_error, media_budget, opts);
        if (!bytes) {
            std::filesystem::remove(tmp_path, ec);
            err << "ERROR: " << dl_error << "\n";
            return 1;
        }
        if (!output_path_contained(effective_output_template(opts), path)) {
            std::filesystem::remove(tmp_path, ec);
            err << "ERROR: output path escapes the template directory: "
                << path << "\n";
            return 1;
        }
        if (!rename_replace(tmp_path, path)) {
            std::filesystem::remove(tmp_path, ec);
            err << "ERROR: could not move download into place: " << path
                << "\n";
            return 1;
        }
        if (!screen_suppressed)
            screen << "[download] 100% of "
                   << human_bytes(static_cast<double>(*bytes)) << " in "
                   << sanitize_log_text(path) << "\n";
        if (opts.extract_audio) {
            std::string want = lower(opts.audio_format);
            if (!want.empty() && want != "best" &&
                want != lower(fstr(fmt, "ext"))) {
                if (!screen_suppressed)
                    err << "[ExtractAudio] Destination: "
                        << sanitize_log_text(want) << "\n";
                std::string converted =
                    convert_audio_with_ffmpeg(path, want, media_budget,
                                              audio_quality);
                if (converted.empty()) {
                    err << "ERROR: audio conversion failed (is ffmpeg "
                           "installed?)\n";
                    return 1;
                }
                remove_partial_output(fpath.string());
                if (!screen_suppressed)
                    screen << "[ExtractAudio] "
                           << sanitize_log_text(converted) << "\n";
                return finish(converted);
            }
        }
        return finish(path);
    }
    // Merge: download every part, mux with ffmpeg. Under
    // --allow-unplayable-formats upstream refuses to merge
    // (data corruption) and keeps both parts as separate
    // f<format_id> files; warn before downloading, like it does.
    if (opts.allow_unplayable_formats)
        err << "WARNING: You have requested merging of multiple "
               "formats while also allowing unplayable formats to "
               "be downloaded. The formats won't be merged to "
               "prevent data corruption.\n";
    auto part_ext = [](const Value& f) {
        std::string p = format_protocol(f);
        if (p == "m3u8" || p == "m3u8_native" || p == "soopvod")
            return std::string("ts");
        std::string e = sanitize_ext(fstr(f, "ext"));
        return e.empty() ? std::string("bin") : e;
    };
    // Unpredictable temp names (created O_EXCL): the old fixed
    // "<path>.part-video.<ext>" could be pre-planted as a symlink
    // and the download truncated its target.
    std::vector<std::string> part_paths;
    for (size_t i = 0; i < selected.size(); ++i) {
        std::string kind = has_video(selected[i]) && !has_audio(selected[i])
                               ? "video"
                           : has_audio(selected[i]) &&
                                     !has_video(selected[i])
                               ? "audio"
                               : "part";
        part_paths.push_back(make_temp_sibling(temp_base(
            path + ".part-" + kind + std::to_string(i) + "." +
            part_ext(selected[i]))));
    }
    auto remove_parts = [&]() {
        for (const auto& pp : part_paths)
            if (!pp.empty()) remove_partial_output(pp);
    };
    for (const auto& pp : part_paths) {
        if (pp.empty()) {
            remove_parts();
            err << "ERROR: cannot create temporary file next to "
                << path << "\n";
            return 1;
        }
    }
    std::vector<std::optional<std::int64_t>> part_bytes(
        selected.size());
    std::vector<std::string> part_errors(selected.size());
    if (media_budget) {
        // Under a size limit the parts download one after the
        // other against the remaining budget: in parallel each
        // could spend the whole limit before the others finished.
        std::int64_t spent = 0;
        for (size_t i = 0; i < selected.size(); ++i) {
            std::optional<std::int64_t> rest =
                std::max<std::int64_t>(0, *media_budget - spent);
            part_bytes[i] = download_format_to(
                info, selected[i], part_paths[i], deps, err,
                &part_errors[i], rest, opts);
            if (!part_bytes[i]) break;
            spent += *part_bytes[i];
        }
    } else {
        // Parallel part downloads, capped worker count; each
        // thread writes only its own slot/error stream.
        size_t workers = std::min<size_t>(selected.size(), 4);
        std::vector<std::ostringstream> part_errs(selected.size());
        std::atomic<size_t> next{0};
        auto work = [&]() {
            for (size_t i = next.fetch_add(1); i < selected.size();
                 i = next.fetch_add(1)) {
                part_bytes[i] = download_format_to(
                    info, selected[i], part_paths[i], deps,
                    part_errs[i], &part_errors[i], media_budget, opts,
                    effective_concurrent(
                        (opts.concurrent_fragment_downloads +
                         static_cast<long long>(workers) - 1) /
                        static_cast<long long>(workers)));
            }
        };
        std::vector<std::thread> threads;
        for (size_t w = 0; w < workers; ++w) threads.emplace_back(work);
        for (auto& t : threads) t.join();
        for (auto& pe : part_errs) err << pe.str();
    }
    for (size_t i = 0; i < selected.size(); ++i) {
        if (!part_bytes[i]) {
            remove_parts();
            err << "ERROR: " << part_errors[i] << "\n";
            return 1;
        }
    }
    if (!output_path_contained(effective_output_template(opts), path)) {
        remove_parts();
        err << "ERROR: output path escapes the template directory: "
            << path << "\n";
        return 1;
    }
    if (opts.allow_unplayable_formats) {
        // Keep both parts, upstream naming: correct_ext to the
        // part's own ext, then prepend f<format_id> before it
        // ("title.f137.mp4" / "title.f140.m4a"). format_id is
        // extractor-controlled, so it is token-sanitized before
        // it can reach a path component.
        auto part_final = [&](const Value& f) {
            std::string pext = part_ext(f);
            std::string stem = path;
            std::string cur = lower(std::filesystem::path(path)
                                        .extension()
                                        .string());
            if (!cur.empty() && cur[0] == '.') cur = cur.substr(1);
            if (cur == lower(fstr(fmt, "ext")) || cur == pext)
                stem = path.substr(0, path.size() - cur.size() - 1);
            std::string fid;
            for (unsigned char c : fstr(f, "format_id"))
                fid += (std::isalnum(c) || c == '-' || c == '_' ||
                        c == '.')
                           ? static_cast<char>(c)
                           : '_';
            if (fid.empty()) fid = "format";
            return stem + ".f" + fid + "." + pext;
        };
        std::vector<std::string> finals;
        bool moved = true;
        for (size_t i = 0; i < selected.size() && moved; ++i) {
            std::string fin = part_final(selected[i]);
            // Duplicate format_ids (multistreams) must not
            // overwrite an earlier part.
            if (std::find(finals.begin(), finals.end(), fin) !=
                finals.end()) {
                std::string pext = part_ext(selected[i]);
                fin = fin.substr(0, fin.size() - pext.size() - 1) +
                      "." + std::to_string(i) + "." + pext;
            }
            moved = output_path_contained(
                        effective_output_template(opts), fin) &&
                    rename_replace(part_paths[i], fin);
            if (moved) {
                part_paths[i].clear();
                finals.push_back(fin);
            }
        }
        if (!moved) {
            remove_parts();
            err << "ERROR: could not move unmerged format parts "
                   "into place\n";
            return 1;
        }
        if (!screen_suppressed) {
            screen << "[download] 100% in ";
            for (size_t i = 0; i < finals.size(); ++i)
                screen << (i ? " and " : "")
                       << sanitize_log_text(finals[i]);
            screen << "\n";
        }
        return finish(finals[0]);
    }
    if (!screen_suppressed)
        err << "[Merger] Merging formats into \""
            << sanitize_log_text(path) << "\"\n";
    std::vector<std::pair<std::string, Value>> mux_parts;
    for (size_t i = 0; i < selected.size(); ++i)
        mux_parts.push_back({part_paths[i], selected[i]});
    if (mux_with_ffmpeg(mux_parts, path, media_budget)) {
        remove_parts();
        auto size = std::filesystem::file_size(fpath, ec);
        if (!screen_suppressed)
            screen << "[download] 100% of "
                   << human_bytes(static_cast<double>(size)) << " in "
                   << sanitize_log_text(path) << "\n";
        if (opts.extract_audio) {
            std::string want = lower(opts.audio_format);
            if (!want.empty() && want != "best" &&
                want != lower(fstr(fmt, "ext"))) {
                std::string converted = convert_audio_with_ffmpeg(
                    path, want, media_budget, audio_quality);
                if (converted.empty()) {
                    err << "ERROR: audio conversion failed (is ffmpeg "
                           "installed?)\n";
                    return 1;
                }
                remove_partial_output(fpath.string());
                if (!screen_suppressed)
                    screen << "[ExtractAudio] "
                           << sanitize_log_text(converted) << "\n";
                return finish(converted);
            }
        }
        return finish(path);
    }
    // No ffmpeg / mux failed: keep the first video-bearing part
    // (else the first part) rather than lose everything. The
    // dropped streams are named in the warning, never silent.
    size_t keep = 0;
    for (size_t i = 0; i < selected.size(); ++i)
        if (has_video(selected[i])) { keep = i; break; }
    err << "WARNING: ffmpeg muxing failed (is ffmpeg installed?); "
           "keeping only format "
        << sanitize_log_text(fstr(selected[keep], "format_id"))
        << " and dropping";
    for (size_t i = 0; i < selected.size(); ++i)
        if (i != keep)
            err << " "
                << sanitize_log_text(fstr(selected[i], "format_id"));
    err << "\n";
    std::string keep_path = part_paths[keep];
    part_paths[keep].clear();
    remove_parts();
    if (!rename_replace(keep_path, path)) {
        remove_partial_output(keep_path);
        err << "ERROR: could not move " << keep_path << " to " << path
            << "\n";
        return 1;
    }
    if (!screen_suppressed)
        screen << "[download] 100% (unmerged) in "
               << sanitize_log_text(path) << "\n";
    return finish(path);

    };
    for (const auto& group : selected_groups) {
        int rc = download_group(group);
        if (rc != 0) return rc;
    }
    return 0;
}

// Resolve a --date/--dateafter/--datebefore value to YYYYMMDD.
// Upstream strict form: YYYYMMDD or (now|today|yesterday)(-Nunit)?;
// anything else is an error, not a silently-empty range.
std::optional<std::string> resolve_cli_date(const std::string& expr) {
    try {
        return DateRange::day(expr).start();
    } catch (...) {
        return std::nullopt;
    }
}

std::string cli_archive_id(const Value& info, const std::string& extractor) {
    std::string id = fstr(info, "id");
    if (id.empty()) return "";
    std::string ie = fstr(info, "extractor_key");
    if (ie.empty()) ie = fstr(info, "ie_key");
    if (ie.empty()) ie = extractor;
    if (ie.empty()) ie = fstr(info, "extractor");
    if (ie.empty()) return "";
    return lower(ie) + " " + id;
}

// Archive contents, cached per path (record appends update it).
std::set<std::string>& cli_archive_set(const std::string& path) {
    static std::map<std::string, std::set<std::string>> cache;
    auto it = cache.find(path);
    if (it != cache.end()) return it->second;
    std::set<std::string> ids;
    std::ifstream in(path);
    std::string line;
    while (std::getline(in, line)) {
        size_t a = line.find_first_not_of(" \t\r\n");
        size_t b = line.find_last_not_of(" \t\r\n");
        ids.insert(a == std::string::npos ? std::string()
                                          : line.substr(a, b - a + 1));
    }
    return cache.emplace(path, std::move(ids)).first->second;
}

// _match_entry equivalent for the CLI path: download archive,
// daterange and match/break filters. Returns true to proceed;
// prints the skip reason and returns false to skip. Break
// options throw Existing/RejectedVideoReached like upstream.
bool cli_match_entry(const Value& info, const std::string& extractor,
                     const CliOptions& opts, std::ostream& out) {
    std::string title = fstr(info, "title");
    if (title.empty()) title = fstr(info, "id");
    if (title.empty()) title = "entry";
    if (!opts.download_archive.empty()) {
        const auto& ids = cli_archive_set(opts.download_archive);
        std::vector<std::string> cand{cli_archive_id(info, extractor)};
        if (const Value* old = info.find("_old_archive_ids");
            old && old->is_array())
            for (const auto& e : old->as_array())
                if (e.is_string()) cand.push_back(e.as_string());
        for (const auto& c : cand) {
            if (!c.empty() && ids.count(c)) {
                std::string id = fstr(info, "id");
                out << "[download] " << (id.empty() ? "" : id + ": ")
                    << (fstr(info, "title").empty()
                            ? ""
                            : fstr(info, "title") + " ")
                    << "has already been recorded in the archive\n";
                if (opts.break_on_existing) throw ExistingVideoReached();
                return false;
            }
        }
    }
    std::optional<std::string> reason;
    // Upstream check_filter order: title, date, views, age, filters.
    if (!fstr(info, "title").empty() &&
        (!opts.match_title.empty() || !opts.reject_title.empty())) {
        std::string t = fstr(info, "title");
        auto search_icase = [](const std::string& pat,
                               const std::string& s) {
            try {
                return std::regex_search(
                    s, std::regex(pat, std::regex::icase));
            } catch (const std::regex_error&) {
                return false;  // invalid regex: treat as no match
            }
        };
        if (!opts.match_title.empty() &&
            !search_icase(opts.match_title, t))
            reason = "\"" + t + "\" title did not match pattern \"" +
                     opts.match_title + "\"";
        else if (!opts.reject_title.empty() &&
                 search_icase(opts.reject_title, t))
            reason = "\"" + t + "\" title matched reject pattern \"" +
                     opts.reject_title + "\"";
    }
    std::string upload_date = fstr(info, "upload_date");
    if (!reason && !upload_date.empty() &&
        (!opts.date.empty() || !opts.dateafter.empty() ||
         !opts.datebefore.empty())) {
        auto lo = opts.date.empty() ? (opts.dateafter.empty()
                                           ? std::optional<std::string>("00010101")
                                           : resolve_cli_date(opts.dateafter))
                                    : resolve_cli_date(opts.date);
        auto hi = opts.date.empty() ? (opts.datebefore.empty()
                                           ? std::optional<std::string>("99991231")
                                           : resolve_cli_date(opts.datebefore))
                                    : resolve_cli_date(opts.date);
        if (lo && hi) {
            DateRange range(*lo, *hi);
            if (!range.contains(upload_date)) {
                std::string iso = upload_date.size() == 8
                                      ? upload_date.substr(0, 4) + "-" +
                                            upload_date.substr(4, 2) + "-" +
                                            upload_date.substr(6, 2)
                                      : upload_date;
                reason = iso + " upload date is not in range " + range.str();
            }
        }
    }
    if (!reason && fhas(info, "view_count") &&
        (opts.min_views || opts.max_views)) {
        long long views = static_cast<long long>(fnum(info, "view_count"));
        if (opts.min_views && views < *opts.min_views)
            reason = "Skipping " + title +
                     ", because it has not reached minimum view count (" +
                     std::to_string(views) + "/" +
                     std::to_string(*opts.min_views) + ")";
        else if (opts.max_views && views > *opts.max_views)
            reason = "Skipping " + title +
                     ", because it has exceeded the maximum view count (" +
                     std::to_string(views) + "/" +
                     std::to_string(*opts.max_views) + ")";
    }
    if (!reason && opts.age_limit) {
        std::optional<int> content;
        if (fhas(info, "age_limit"))
            content = static_cast<int>(fnum(info, "age_limit"));
        if (age_restricted(content, static_cast<int>(*opts.age_limit)))
            reason = "Skipping \"" + title +
                     "\" because it is age restricted";
    }
    if (!reason && (!opts.match_filters.empty() ||
                    !opts.break_match_filters.empty())) {
        auto func = match_filter_func(
            opts.match_filters,
            opts.break_match_filters.empty()
                ? std::nullopt
                : std::optional<std::vector<std::string>>(
                      opts.break_match_filters));
        if (func) {
            MatchFilterResult res;
            try {
                res = (*func)(info, false);  // breaking throws
            } catch (const DownloadCancelled& e) {
                // Upstream _match_entry prints the reason before
                // re-raising the breaking-filter cancellation.
                if (e.what() && *e.what())
                    out << "[download] " << e.what() << "\n";
                throw;
            }
            if (res.outcome == MatchFilterOutcome::Reject)
                reason = res.reason;
            else if (res.outcome == MatchFilterOutcome::Prompt) {
                while (true) {
                    out << "Download \"" << title << "\"? (Y/n): "
                        << std::flush;
                    std::string reply;
                    if (!std::getline(std::cin, reply)) return false;
                    reply = lower(trim(reply));
                    if (reply == "y" || reply.empty()) break;
                    if (reply == "n") {
                        reason = "Skipping " + title;
                        break;
                    }
                }
            }
        }
    }
    if (reason) {
        out << "[download] " << *reason << "\n";
        if (opts.break_on_reject) throw RejectedVideoReached();
        return false;
    }
    return true;
}

void cli_record_archive(const Value& info, const std::string& extractor,
                        const CliOptions& opts) {
    if (opts.download_archive.empty()) return;
    std::string vid = cli_archive_id(info, extractor);
    if (vid.empty()) return;
    LockedFile f(opts.download_archive, "a");
    f.write(vid + "\n");
    cli_archive_set(opts.download_archive).insert(vid);
}

int process_info(Value info, const std::string& extractor,
                 const std::string& webpage_url, const CliOptions& opts,
                 const CliDeps& deps, ExtractContext& ctx, std::ostream& out,
                 std::ostream& err, int depth, LimitsState& state,
                 CliSelectionState& sel_state,
                 std::vector<std::string>* downloaded = nullptr) {
    Resolved r = resolve_info(std::move(info), ctx, extractor);
    if (fstr(r.info, "webpage_url").empty() && !webpage_url.empty())
        r.info.set("webpage_url", Value(webpage_url));
    if (is_playlist(r.info) && !opts.dump_json &&
        !opts.dump_single_json) {
        const Value* entries = r.info.find("entries");
        if (int prc = emit_print_templates(opts, r.info, {"playlist"},
                                           out, err))
            return prc;
        std::string title = fstr(r.info, "title");
        if (!cli_screen_suppressed(opts)) {
            std::ostream& screen = cli_quiet(opts) ? err : out;
            screen << "[" << sanitize_log_text(r.extractor)
                   << "] playlist"
                   << (title.empty()
                           ? ""
                           : ": " + sanitize_log_text(title))
                   << " (" << (entries ? entries->as_array().size() : 0)
                   << " entries)\n";
        }
        if (!entries || entries->as_array().empty()) {
            err << "ERROR: playlist has no entries\n";
            return 1;
        }
        if (depth > 3) {
            err << "ERROR: playlist nesting too deep\n";
            return 1;
        }
        int metafile_rc = 0;
        std::vector<std::string> entry_files;  // --concat-playlist
        // Playlist metafiles (--write-info-json/--write-description
        // on the playlist itself), unless
        // --no-write-playlist-metafiles or simulate (explicit or
        // implied by a listing/printing option). --skip-download
        // still writes them, like upstream.
        if (opts.allow_playlist_files.value_or(true) &&
            !effective_simulate(opts) &&
            (opts.write_description || want_write_info_json(opts))) {
            Value empty_fmt = Value::object({});
            std::string pl_path = output_path_for(
                opts.output_template, r.info, empty_fmt);
            if (!output_path_contained(opts.output_template,
                                       pl_path)) {
                err << "ERROR: output path escapes the template "
                       "directory: "
                    << pl_path << "\n";
                return 1;
            }
            std::string pl_ext = fstr(r.info, "ext");
            // %(ext)s on a playlist expands to NA (no ext); the
            // metafile replaces that placeholder extension.
            if (pl_ext.empty() &&
                pl_path.size() > 3 &&
                pl_path.compare(pl_path.size() - 3, 3, ".NA") == 0)
                pl_ext = "NA";
            metafile_rc |= write_info_json_file(r.info, pl_path, pl_ext, opts,
                                       "playlist", out, err);
            metafile_rc |= write_description_file(r.info, pl_path, pl_ext,
                                         opts, "playlist", out, err);
        }
        // --playlist-items/-start/-end selection, then
        // --playlist-reverse/--playlist-random ordering
        // (upstream order). --no-playlist/--write-playlist-metafiles
        // stay ours (params + metafile block above).
        std::string sel_warning;
        auto indices = select_playlist_indices(
            opts.selection,
            static_cast<long long>(entries->as_array().size()),
            &sel_warning);
        if (!sel_warning.empty())
            err << "WARNING: " << sel_warning << "\n";
        if (opts.selection.lazy_playlist &&
            *opts.selection.lazy_playlist &&
            (opts.playlist_reverse || opts.playlist_random))
            err << "WARNING: playlistreverse and playlistrandom are "
                   "not supported with lazy_playlist\n";
        std::vector<Value> ordered;
        for (long long i : indices)
            ordered.push_back(entries->as_array()[static_cast<size_t>(i)]);
        if (opts.playlist_reverse)
            std::reverse(ordered.begin(), ordered.end());
        if (opts.playlist_random) {
            std::mt19937 rng(std::random_device{}());
            std::shuffle(ordered.begin(), ordered.end(), rng);
        }
        // --flat-playlist: list selected entries, do not extract
        // or download them.
        if (opts.selection.flat_playlist &&
            *opts.selection.flat_playlist) {
            for (const auto& entry : ordered) {
                std::string id = fstr(entry, "id");
                std::string etitle = fstr(entry, "title");
                std::string eurl = fstr(entry, "url");
                if (eurl.empty()) eurl = fstr(entry, "webpage_url");
                out << (id.empty() ? "-" : id) << "\t"
                    << (etitle.empty() ? "-" : etitle) << "\t"
                    << eurl << "\n";
            }
            return metafile_rc;
        }
        int rc = metafile_rc;
        size_t idx = 0;
        long long failures = 0;
        for (const auto& entry : ordered) {
            if (sel_state.max_reached) break;
            ++idx;
            if (!cli_screen_suppressed(opts))
                (cli_quiet(opts) ? err : out)
                    << "[download] Processing item " << idx << " of "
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
                int entry_rc = process_info(e, r.extractor, "", opts, deps,
                                            ctx, out, err, depth + 1,
                                            state, sel_state,
                                            &entry_files);
                if (entry_rc != 0) ++failures;
                rc |= entry_rc;
            } catch (const DownloadCancelled&) {
                throw;  // break-on-existing/reject stops the playlist
            } catch (const std::exception& ex) {
                err << "ERROR: " << ex.what() << "\n";
                rc = 1;
                ++failures;
            }
            // --skip-playlist-after-errors N
            if (opts.selection.skip_playlist_after_errors &&
                failures >= *opts.selection.skip_playlist_after_errors) {
                err << "ERROR: Skipping the remaining entries in "
                       "playlist"
                    << (title.empty() ? "" : " \"" + title + "\"")
                    << " since " << failures
                    << " items failed extraction\n";
                break;
            }
            // --max-downloads reached: stop the rest of this
            // input (run_cli_inner decides whether the queue
            // continues under --break-per-input).
            if (state.max_reached) break;
        }
        if (rc == 0 && depth == 0)
            rc |= run_concat_playlist(r.info, entry_files, opts, out,
                                      err);
        if (!run_exec_stage(opts, deps, "playlist", r.info, out, err))
            rc |= 1;
        return rc;
    }
    if (!cli_match_entry(r.info, r.extractor, opts, out)) return 0;
    bool counted = false;
    int rc = process_video(r.info, r.extractor, opts, deps, out, err,
                           state, &counted, downloaded);
    if (counted) {
        if (max_downloads_reached_after(opts, state))
            state.max_reached = true;
        ++state.num_downloads;
    }
    bool simulation = opts.simulate || opts.list_formats || opts.dump_json ||
                      opts.dump_single_json || opts.print_json || opts.get_url ||
                      opts.get_title || opts.get_id || opts.get_thumbnail ||
                      opts.get_description || opts.get_duration ||
                      opts.get_filename || opts.get_format || opts.skip_download;
    if (rc == 0 && (!simulation || opts.force_write_download_archive))
        cli_record_archive(r.info, r.extractor, opts);
    return rc;
}

}  // namespace cli_detail

std::optional<std::string> limits_skip_reason(const Value& info,
                                              const CliOptions& opts) {
    return cli_detail::limits_skip_reason_impl(info, opts);
}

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
        const bool suppressed = cli_screen_suppressed(opts);
        const bool no_warn = opts.no_warnings;
        const bool verbose = opts.verbose;
        const bool color_err = cli_color_enabled(opts, "stderr");
        logger.info_fn = [suppressed](const std::string& m) {
            if (!suppressed)
                std::cerr << "[cookies] " << sanitize_log_text(m) << "\n";
        };
        logger.warning_fn = [no_warn, verbose, color_err](
                                const std::string& m) {
            if (no_warn && !verbose) return;
            std::cerr << (no_warn ? "[debug] WARNING: "
                                  : color_err
                                        ? "\x1b[33mWARNING:\x1b[0m "
                                        : "WARNING: ")
                      << sanitize_log_text(m) << "\n";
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

Value retry_rate_params(const CliOptions& opts) {
    // Caps keep every consumer cast in range: HttpFD maps inf
    // retries to INT32_MAX itself, but fragment/file-access/
    // extractor/external consumers cast params to int (UB on
    // inf/huge), and FragmentFD's clamp would turn inf
    // fragment_retries into its 0 fallback. INT32_MAX is
    // indistinguishable from infinite in practice.
    auto retry_param = [](double v) {
        if (!(v >= 0)) v = 0;  // NaN/negative cannot come from the CLI
        if (v > 2147483647.0) v = 2147483647.0;
        return Value(v);
    };
    Value params = Value::object({});
    params.set("retries", retry_param(opts.retries));
    params.set("fragment_retries", retry_param(opts.fragment_retries));
    params.set("file_access_retries",
               retry_param(opts.file_access_retries));
    params.set("extractor_retries", retry_param(opts.extractor_retries));
    if (opts.ratelimit) params.set("ratelimit", Value(*opts.ratelimit));
    if (opts.throttledratelimit)
        params.set("throttledratelimit", Value(*opts.throttledratelimit));
    params.set("concurrent_fragment_downloads",
               Value(static_cast<long long>(
                   opts.concurrent_fragment_downloads)));
    if (!opts.retry_sleep.empty()) {
        Value sleeps = Value::object({});
        for (const auto& [type, spec] : opts.retry_sleep) {
            // Constant sleeps encode as seconds (the shape
            // downloader_common evaluates); varying linear/exp
            // entries encode as a spec object, not yet
            // evaluated by any consumer (README divergence).
            std::optional<double> constant;
            double limit = spec.limit.value_or(
                std::numeric_limits<double>::infinity());
            if (limit == 0 || spec.start == 0) {
                constant = 0;
            } else if (spec.op == "exp") {
                double base = spec.step.value_or(2);
                if (base == 1) constant = std::min(spec.start, limit);
            } else {
                double step = spec.step.value_or(
                    (!spec.op.empty() || spec.limit) ? spec.start : 0);
                if (step == 0) constant = std::min(spec.start, limit);
            }
            if (constant) {
                sleeps.set(type, Value(*constant));
            } else {
                Value obj = Value::object({});
                obj.set("op", Value(spec.op.empty() ? "linear" : spec.op));
                obj.set("start", Value(spec.start));
                obj.set("limit",
                        spec.limit ? Value(*spec.limit) : Value());
                obj.set("step",
                        spec.step ? Value(*spec.step) : Value());
                obj.set("expr", Value(spec.expr));
                sleeps.set(type, obj);
            }
        }
        params.set("retry_sleep_functions", sleeps);
    }
    return params;
}

CliDeps make_default_cli_deps(
    const std::string& user_agent,
    std::shared_ptr<YoutubeDLCookieJar> cookie_jar,
    std::optional<double> socket_timeout,
    double sleep_interval_requests, bool progress_with_newline,
    std::optional<std::string> proxy,
    std::optional<std::string> source_address,
    const std::map<std::string, std::string>& default_headers,
    const NetworkCliOptions& network,
    const DownloadWireOptions& download_wire) {
    HttpOptions http_opts;
    // Upstream proxy resolution: an explicit --proxy wins (""
    // forces direct); unspecified falls back to the *_proxy /
    // no_proxy environment, like yt-dlp (and curl/requests).
    // Resolved once here into the per-scheme map; the backend
    // pins the selected value per request and never consults
    // libcurl's own env lookup. Ignoring the environment made
    // every request fail in proxied networks (measured
    // 2027-01-01: YouTube player response unreachable direct,
    // fine via the env proxy). (network.proxy is not
    // consulted: --proxy stays ours.)
    (void)network;
    http_opts.proxies =
        resolve_proxies(proxy, current_environment());
    http_opts.proxies_set = true;
    http_opts.source_address = source_address;
    if (download_wire.buffer_size)
        http_opts.buffer_size =
            static_cast<long>(*download_wire.buffer_size);
    if (download_wire.http_chunk_size)
        http_opts.http_chunk_size = *download_wire.http_chunk_size;
    http_opts.sleep_interval_requests = sleep_interval_requests;
    http_opts.user_agent = user_agent;
    http_opts.default_headers = default_headers;
    // Geo-bypass XFF injection + --enable-file-urls reach the
    // shared session here, so extraction, get_bytes and native
    // downloads all consume them (previously `network` was
    // dropped and --xff/--enable-file-urls were params-only).
    apply_network_to_http_options(network, http_opts);
    if (socket_timeout && std::isfinite(*socket_timeout) &&
        *socket_timeout > 0) {
        // Whole-second backend: round up, never down to 0
        // (HttpOptions 0 = no limit, so --socket-timeout 0.5
        // used to disable the timeout entirely).  Cap matches
        // the CLI validation bound for programmatic callers.
        long secs = static_cast<long>(
            std::min(86400.0, std::ceil(*socket_timeout)));
        http_opts.timeout_sec = secs;
        http_opts.connect_timeout_sec = secs;
    }
    // nan/inf/<=0 from a programmatic caller: keep the defaults
    // instead of casting garbage into the timeout fields.
    http_opts.cookie_jar = cookie_jar;
    // One session so cookies set during extraction reach downloads.
    auto session = std::make_shared<HttpSession>(http_opts);
    CliDeps deps;
    deps.progress_with_newline = progress_with_newline;
    deps.cookie_jar = session->cookie_jar();
    // --sleep-requests pacing lives in the session (http_opts
    // above), so fetch/get_bytes/download paths and internal
    // redirect hops all share one RequestThrottle.
    deps.fetch = session->fetcher();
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
    deps.fetch_latest_release = [http_opts]() -> std::optional<std::string> {
        HttpOptions o;
        o.proxies = http_opts.proxies;
        o.proxies_set = http_opts.proxies_set;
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
    deps.probe_url =
        [session](const std::string& url,
                  const std::map<std::string, std::string>& headers) {
            return session->probe(url, headers);
        };
    return deps;
}

namespace cli_detail {
int run_cli_inner(CliOptions opts, const CliDeps& deps,
                  std::ostream& out, std::ostream& err);

// --encoding / --bidi-workaround display filter for the CLI's
// stdout/stderr: each line (or CR progress segment, or flushed
// partial) is bidi-transformed first, then encoded, mirroring
// upstream to_stdout/to_screen/to_stderr order
// (_bidi_workaround(message) then write_string(encoding=...)).
// Media bytes never pass through here (downloads write files),
// matching upstream where only messages are encoded.
class CliDisplayBuf : public std::streambuf {
  public:
    CliDisplayBuf(std::ostream& sink, std::string encoding,
                  bool bidi)
        : sink_(sink), encoding_(std::move(encoding)),
          bidi_(bidi) {}
    ~CliDisplayBuf() override { flush_partial(); }
    void flush_partial() {
        if (!line_.empty()) emit(0);
        sink_.flush();
    }
  protected:
    int overflow(int c) override {
        if (c == EOF) return EOF;
        char ch = static_cast<char>(c);
        if (ch == '\n' || ch == '\r') emit(ch);
        else line_ += ch;
        return c;
    }
    std::streamsize xsputn(const char* s,
                           std::streamsize n) override {
        for (std::streamsize i = 0; i < n; ++i) {
            char ch = s[i];
            if (ch == '\n' || ch == '\r') emit(ch);
            else line_ += ch;
        }
        return n;
    }
    int sync() override {
        flush_partial();
        return 0;
    }
  private:
    void emit(char delim) {
        std::string seg = std::move(line_);
        line_.clear();
        if (bidi_) {
            if (auto t = bidi_workaround_transform(seg))
                seg = *t;
        }
        if (delim) seg += delim;
        std::string bytes = encoding_.empty()
                                ? seg
                                : encode_output_text(seg, encoding_);
        // utf-16/utf-32 encode adds a BOM per call; a stream
        // gets exactly one, at the very start.
        if (emitted_ && bytes.size() >= 3 &&
            static_cast<unsigned char>(bytes[0]) == 0xEF &&
            static_cast<unsigned char>(bytes[1]) == 0xBB &&
            static_cast<unsigned char>(bytes[2]) == 0xBF)
            bytes.erase(0, 3);  // utf-8-sig BOM, once per stream
        else if (emitted_ && bytes.size() >= 2 &&
            static_cast<unsigned char>(bytes[0]) == 0xFF &&
            static_cast<unsigned char>(bytes[1]) == 0xFE) {
            size_t bom = bytes.size() >= 4 &&
                                 bytes[2] == '\0' && bytes[3] == '\0'
                             ? 4 : 2;
            bytes.erase(0, bom);
        }
        emitted_ = true;
        sink_.write(bytes.data(),
                    static_cast<std::streamsize>(bytes.size()));
    }
    std::ostream& sink_;
    std::string encoding_;
    bool bidi_;
    bool emitted_ = false;
    std::string line_;
};
#if defined(_WIN32)
struct CliJob {
    CliOptions* opts;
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
        job->rc = run_cli_inner(std::move(*job->opts), *job->deps, *job->out, *job->err);
    } catch (...) {
        job->rc = 1;
    }
    return 0;
}
#endif
}  // namespace cli_detail

int run_cli(const std::vector<std::string>& args, const CliDeps& deps,
            std::ostream& out, std::ostream& err) {
    return run_cli(args, parse_cli_args(args), deps, out, err);
}

int run_cli(const std::vector<std::string>& args, CliParseResult parsed,
            const CliDeps& deps, std::ostream& out, std::ostream& err) {
    (void)args;  // already reflected in parsed
    if (!parsed.options) {
        err << "ERROR: " << parsed.error << "\n\n" << cli_help_text();
        return 2;
    }
    CliOptions opts = std::move(*parsed.options);
    // --help/--version touch no regex and no network: skip the
    // 512 MiB-stack worker thread (~0.9 ms spawn+join measured).
    // --batch-file is read before help/version in run_cli_inner,
    // so its presence keeps the old path and error ordering.
    if ((opts.help || opts.version) && opts.batch_file.empty()) {
        // run_cli_inner checks this before help/version too; the
        // early answer must not swallow the error.
        if (std::string unsupported =
                selection_unsupported_error(opts.selection);
            !unsupported.empty()) {
            err << "ERROR: " << unsupported << "\n";
            return 2;
        }
        if (opts.help) out << cli_help_text();
        else out << cli_version_text() << "\n";
        return 0;
    }
    // --encoding / --bidi-workaround display layer.  Upstream
    // applies both inside YoutubeDL's message output, so
    // --help/--version (answered by the parser layer) stay
    // unconverted and unwarned; everything below goes through
    // the filter.  An unknown encoding is an explicit error
    // here instead of upstream's LookupError traceback on the
    // first message (and, unlike upstream, also fires on a
    // no-URL run: fail-closed over silently ignoring it).
    std::ostream* outp = &out;
    std::ostream* errp = &err;
    std::unique_ptr<CliDisplayBuf> out_buf, err_buf;
    std::unique_ptr<std::ostream> out_wrap, err_wrap;
    if (!opts.help && !opts.version) {
        if (opts.encoding && !opts.encoding->empty() &&
            !output_encoding_known(*opts.encoding)) {
            err << "ERROR: unknown encoding: " << *opts.encoding
                << "\n";
            return 1;
        }
        bool bidi = false;
        if (opts.bidi_workaround) {
            bidi = bidi_workaround_available();
            if (!bidi && !opts.no_warnings) {
                // Upstream YoutubeDL.__init__ warning text.
                std::string warn =
                    "WARNING: Could not find fribidi executable, "
                    "ignoring --bidi-workaround. Make sure that  "
                    "fribidi  is an executable file in one of the "
                    "directories in your $PATH.\n";
                err << (opts.encoding && !opts.encoding->empty()
                            ? encode_output_text(warn,
                                                 *opts.encoding)
                            : warn);
            }
        }
        std::string enc = opts.encoding.value_or("");
        if (!enc.empty() || bidi) {
            out_buf = std::make_unique<CliDisplayBuf>(out, enc,
                                                      bidi);
            err_buf = std::make_unique<CliDisplayBuf>(err, enc,
                                                      bidi);
            out_wrap = std::make_unique<std::ostream>(
                out_buf.get());
            err_wrap = std::make_unique<std::ostream>(
                err_buf.get());
            outp = out_wrap.get();
            errp = err_wrap.get();
        }
    }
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
            CliOptions* opts;
            const CliDeps* deps;
            std::ostream* out;
            std::ostream* err;
            int rc = 1;
        } job{&opts, &deps, outp, errp, 1};
        auto entry = [](void* p) -> void* {
            in_worker = true;
            auto* job = static_cast<Job*>(p);
            try {
                job->rc = run_cli_inner(std::move(*job->opts), *job->deps,
                                        *job->out, *job->err);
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
        *errp << "ERROR: cannot create a worker thread with a large "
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
        CliJob job{&opts, &deps, outp, errp, 1};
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
        *errp << "ERROR: cannot create a worker thread with a large "
               "enough stack; set YTDLP_CPP_NO_BIG_STACK=1 to run "
               "on the default stack at the risk of crashing on "
               "large pages\n";
        return 1;
    }
#endif
    return run_cli_inner(std::move(opts), deps, *outp, *errp);
}

namespace cli_detail {

// --update / -U: check kubobeem/ytdlp.cpp's latest release, select
// the archive for this platform/architecture (linux-x86_64,
// linux-arm64, windows-x86_64), download it plus SHA256SUMS, and
// verify the SHA-256 before saving the archive in the current
// directory. Verification is fail-closed: no SHA256SUMS asset, no
// entry for the archive, or a hash mismatch aborts without
// writing anything. In-place replacement of the running binary
// is not done (the archive also carries README/LICENSE and, on
// Windows, DLLs); the verified archive is left for the user to
// extract over the install. See README "Known divergences".
int run_self_update(const CliDeps& deps, std::ostream& out,
                    std::ostream& err) {
    if (!deps.fetch_latest_release ||
        (!deps.get_bytes_capped && !deps.get_bytes)) {
        err << "ERROR: --update is not available in this build\n";
        return 1;
    }
    auto fetch_capped = [&deps](const std::string& url,
                                std::int64_t cap)
        -> std::optional<std::string> {
        std::map<std::string, std::string> headers{
            {"User-Agent", "ytdlp-cpp/" + cli_version()}};
        try {
            if (deps.get_bytes_capped)
                return deps.get_bytes_capped(url, headers, cap);
            auto body = deps.get_bytes(url, headers);
            if (body && static_cast<std::int64_t>(body->size()) > cap)
                return std::nullopt;
            return body;
        } catch (...) {
            return std::nullopt;
        }
    };
    std::optional<std::string> body;
    try {
        body = deps.fetch_latest_release();
    } catch (...) {
    }
    if (!body) {
        err << "ERROR: could not fetch the latest release info\n";
        return 1;
    }
    auto release = parse_own_release(*body);
    if (!release) {
        err << "ERROR: could not parse the latest release info\n";
        return 1;
    }
    if (compare_versions(release->version, cli_version()) <= 0) {
        out << "ytdlp-cpp is up to date (" << cli_version() << ")\n";
        return 0;
    }
    auto asset_name = native_own_release_asset_name(release->tag);
    if (!asset_name) {
        err << "ERROR: no ytdlp-cpp " << release->tag
            << " release asset for this platform; see "
            << (release->html_url.empty()
                    ? "https://github.com/kubobeem/ytdlp.cpp/releases"
                    : release->html_url)
            << "\n";
        return 1;
    }
    auto asset = select_release_asset(*release, *asset_name);
    auto sums_asset = select_release_asset(*release, "SHA256SUMS");
    if (!asset || !sums_asset) {
        err << "ERROR: release " << release->tag << " has no "
            << (!asset ? *asset_name : std::string("SHA256SUMS"))
            << " asset; refusing to update without checksum "
               "verification\n";
        return 1;
    }
    if (path_lexists(asset->name)) {
        err << "ERROR: " << asset->name
            << " already exists; refusing to overwrite it\n";
        return 1;
    }
    auto sums = fetch_capped(sums_asset->url, 64 * 1024);
    if (!sums || !sha256sums_entry(*sums, asset->name)) {
        err << "ERROR: no SHA256SUMS entry for " << asset->name
            << "; refusing to update without checksum verification\n";
        return 1;
    }
    // Published archives are ~15-26 MB; cap well above that so a
    // hostile or broken response cannot fill memory/disk.
    auto archive = fetch_capped(asset->url, 256LL * 1024 * 1024);
    if (!archive) {
        err << "ERROR: could not download " << asset->name << "\n";
        return 1;
    }
    std::vector<std::uint8_t> bytes(archive->begin(), archive->end());
    if (!verify_sha256sums_entry(bytes, *sums, asset->name)) {
        err << "ERROR: SHA-256 mismatch for " << asset->name
            << "; refusing to save it\n";
        return 1;
    }
    std::FILE* fp = open_output_nofollow(asset->name);
    if (!fp) {
        err << "ERROR: could not create " << asset->name << "\n";
        return 1;
    }
    bool wrote =
        archive->empty() ||
        std::fwrite(archive->data(), 1, archive->size(), fp) ==
            archive->size();
    if (std::fclose(fp) != 0) wrote = false;
    if (!wrote) {
        remove_partial_output(asset->name);
        err << "ERROR: could not write " << asset->name << "\n";
        return 1;
    }
    out << "Downloaded and verified " << asset->name << " (ytdlp-cpp "
        << cli_version() << " -> " << release->version
        << ", sha256 " << *sha256sums_entry(*sums, asset->name)
        << ")\n"
        << "Extract it over your install to finish updating; "
           "automatic in-place replacement is not done.\n";
    return 0;
}

int run_cli_inner(CliOptions opts, const CliDeps& deps,
                  std::ostream& out, std::ostream& err) {
    cli_files_reset_autonumber();
    if (std::string unsupported =
            selection_unsupported_error(opts.selection);
        !unsupported.empty()) {
        err << "ERROR: " << unsupported << "\n";
        return 2;
    }
    CliSelectionState sel_state;
    // General/verbosity wiring: --quiet/--no-progress reach the
    // progress printers through deps; --verbose announces itself.
    CliDeps deps_storage = deps;
    deps_storage.noprogress =
        deps.noprogress || general_no_progress(opts);
    if (general_param_bool(opts, "verbose"))
        err << "[debug] ytdlp-cpp " << cli_version() << ", "
            << opts.urls.size() << " URL(s)\n";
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
    if (!opts.write.deprecated.empty()) {
        err << "WARNING: The following options have been deprecated: ";
        for (size_t i = 0; i < opts.write.deprecated.size(); ++i)
            err << (i ? ", " : "") << opts.write.deprecated[i];
        err << "\nPlease remove them from your command/configuration "
               "to avoid future errors.\n";
    }
    if (std::string wire_err =
            download_wire_cli_error(opts.download_wire);
        !wire_err.empty()) {
        err << "ERROR: " << wire_err << "\n";
        return 2;
    }
    // deps_storage is the copy used below (01 quiet);
    // wrapping `deps` would lose retries/rate pacing.
    wrap_download_wire_deps(opts.download_wire, deps_storage);
    if (opts.list_extractors || opts.list_extractor_descriptions) {
        // No per-extractor description text is ported yet;
        // --extractor-descriptions prints the same keys
        // (divergence, see batch report).
        for (const auto& ie : all_extractors())
            out << ie->ie_key() << "\n";
        return 0;
    }
    if (opts.rm_cachedir) {
        // Upstream _real_main: cache.remove() runs before any
        // download (and before the no-URL error, so a bare
        // --rm-cache-dir succeeds and exits 0); a refusal
        // aborts the whole run. to_screen(skip_eol=True) makes
        // the three Cache messages one line: "Removing cache
        // dir <dir> ..." (two dots when it did not exist).
        CacheCallbacks cb;
        cb.to_screen = [&out](const std::string& msg) { out << msg; };
        Cache cache(CacheConfig{opts.cache_dir.empty()
                                    ? std::nullopt
                                    : std::optional<std::string>(
                                          opts.cache_dir),
                                !opts.no_cache_dir},
                    cb);
        try {
            cache.remove();
        } catch (const std::exception& ex) {
            out << "\n";
            err << "ERROR: " << ex.what() << "\n";
            return 1;
        }
        out << "\n";
    }
    if (opts.list_impersonate_targets) {
        // First line matches upstream's empty-list output; the
        // rest states why the list is empty in this build, so
        // "none available" is not mistaken for a missing
        // optional dependency the user could install.
        out << "No impersonate targets available\n";
        out << "TLS fingerprint impersonation is not supported in "
               "this build: curl_cffi/curl-impersonate is not "
               "linked, so --impersonate cannot take effect and "
               "is rejected instead of being ignored.\n";
        return 0;
    }
    if (std::string net_err = network_unsupported_error(opts.network);
        !net_err.empty()) {
        err << "ERROR: " << net_err << "\n";
        return 2;
    }
    // --remote-components: clean like upstream
    // YoutubeDL._clean_remote_components (unsupported values warn
    // and drop; params below then carry the cleaned allow-list).
    // ejs:github has a real consumer (the YouTube challenge
    // solver fallback, hash-verified); ejs:npm cannot be honoured
    // without weakening the solver sandbox, so it is an explicit
    // error before any fetch, like --legacy-server-connect above.
    {
        CleanedRemoteComponents cleaned =
            clean_remote_components(opts.remote_components);
        if (!cleaned.warning.empty() && !opts.no_warnings)
            err << "WARNING: " << cleaned.warning << "\n";
        opts.remote_components = cleaned.kept;
        if (std::string rc_err =
                remote_components_unsupported_error(opts.remote_components);
            !rc_err.empty()) {
            err << "ERROR: " << rc_err << "\n";
            return 2;
        }
    }
    if (opts.update_self) return run_self_update(deps, out, err);
    if (opts.urls.empty() && opts.load_info_filename.empty()) {
        // --rm-cache-dir alone is a complete run upstream
        // (pre_process with no actual_use returns the retcode).
        if (opts.rm_cachedir) return 0;
        err << "ERROR: no URL given\n\n" << cli_help_text();
        return 2;
    }
    // Resolved display settings reach the download paths through
    // a deps copy (progress suppression/throttle/template), and
    // every downstream stderr line passes the warning/color/
    // control-char filter. `err` itself is only the sink.
    CliDeps deps2 = deps_storage;
    deps2.progress_with_newline =
        deps.progress_with_newline || opts.progress_with_newline;
    deps2.noprogress = cli_noprogress(opts) || deps_storage.noprogress;
    deps2.progress_delta = opts.progress_delta;
    deps2.progress_template = opts.progress_template;
    CliErrFilterBuf err_buf(err, opts);
    std::ostream ferr(&err_buf);
    if (opts.verbose) {
        // Safe fields only: no URL query, headers or cookie data.
        ferr << "[debug] ytdlp-cpp " << cli_version() << "\n"
             << "[debug] quiet=" << (cli_quiet(opts) ? "true" : "false")
             << " noprogress="
             << (cli_noprogress(opts) ? "true" : "false")
             << " no_warnings=" << (opts.no_warnings ? "true" : "false")
             << " verbose=true\n";
    }
    if (opts.geo_bypass.size() == 2 &&
        !geo_bypass_country_known(opts.geo_bypass))
        ferr << "WARNING: unknown --xff country code \""
            << opts.geo_bypass
            << "\": no X-Forwarded-For will be faked\n";
    if (!opts.external_downloader_args_warning.empty())
        ferr << "WARNING: " << opts.external_downloader_args_warning
             << "\n";
    for (const auto& w : opts.unplayable_conflict_warnings)
        ferr << "WARNING: " << w << "\n";
    if (opts.allow_unplayable_formats)
        // Upstream YoutubeDL.__init__ banner (plain-text form).
        ferr << "WARNING: You have asked for UNPLAYABLE formats "
                "to be listed/downloaded. This is a developer "
                "option intended for debugging. If you experience "
                "any issues while using this option, DO NOT open "
                "a bug report\n";
    maybe_warn_outdated(opts, deps2, ferr);
    if (opts.write_annotations)
        ferr << "WARNING: --write-annotations is deprecated and "
               "has no effect\n";
    if (!validate_exec_cmds(opts, ferr)) return 1;
    LimitsState limits_state;
    // Validate --date/--dateafter/--datebefore up front (upstream
    // builds the DateRange while parsing options, before any URL).
    if (!opts.date.empty() &&
        (!opts.dateafter.empty() || !opts.datebefore.empty()))
        ferr << "WARNING: --dateafter/--datebefore conflicts with "
               "--date; --date takes precedence\n";
    for (const std::string* d :
         {&opts.date, &opts.dateafter, &opts.datebefore}) {
        if (!d->empty() && !resolve_cli_date(*d)) {
            ferr << "ERROR: Invalid date format \"" << *d << "\"\n";
            return 2;
        }
    }
    if (opts.date.empty() && !opts.dateafter.empty() &&
        !opts.datebefore.empty()) {
        try {
            (void)DateRange(*resolve_cli_date(opts.dateafter),
                            *resolve_cli_date(opts.datebefore));
        } catch (const std::exception& e) {
            ferr << "ERROR: " << e.what() << "\n";
            return 2;
        }
    }
    auto build_params = [&opts]() {
            Value params = Value::object({});
            {
                // --date/--dateafter/--datebefore -> daterange
                // "YYYYMMDD-YYYYMMDD". Values are YYYYMMDD or a
                // relative expression (today-2weeks etc.), resolved
                // and validated like upstream; invalid input is an
                // error instead of a silently broken range.
                auto norm_date = [](const std::string& d) {
                    auto r = resolve_cli_date(d);
                    if (!r)
                        throw std::invalid_argument(
                            "Invalid date format \"" + d + "\"");
                    return *r;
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
                    (void)DateRange(lo, hi);  // start <= end check
                    params.set("daterange", Value(lo + "-" + hi));
                }
                if (!opts.download_archive.empty())
                    params.set("download_archive",
                               Value(opts.download_archive));
                if (opts.break_on_existing)
                    params.set("break_on_existing", Value(true));
                if (opts.break_on_reject)
                    params.set("break_on_reject", Value(true));
                if (opts.force_write_download_archive)
                    params.set("force_write_download_archive",
                               Value(true));
                if (opts.break_per_url)
                    params.set("break_per_url", Value(true));
                if (!opts.match_title.empty())
                    params.set("matchtitle", Value(opts.match_title));
                if (!opts.reject_title.empty())
                    params.set("rejecttitle", Value(opts.reject_title));
                if (opts.min_views)
                    params.set("min_views", Value(static_cast<long long>(*opts.min_views)));
                if (opts.max_views)
                    params.set("max_views", Value(static_cast<long long>(*opts.max_views)));
                if (opts.age_limit)
                    params.set("age_limit", Value(static_cast<long long>(*opts.age_limit)));
            }
            if (!opts.download_sections.empty()) {
                std::vector<Value> secs;
                for (const auto& sec : opts.download_sections)
                    secs.push_back(Value(sec));
                params.set("download_ranges", Value(Value::Array(secs)));
            }
            // Only an explicit --proxy reaches params ("" =
            // direct); unspecified leaves the key absent so
            // YoutubeDL::proxies() and external downloaders
            // fall back to the *_proxy environment, upstream
            // style.
            if (opts.proxy)
                params.set("proxy", Value(*opts.proxy));
            if (opts.sleep_interval_requests > 0)
                params.set("sleep_interval_requests",
                           Value(opts.sleep_interval_requests));
            if (opts.consoletitle)
                params.set("consoletitle", Value(true));
            if (opts.progress_with_newline)
                params.set("progress_with_newline", Value(true));
            params.set("continuedl", Value(opts.continue_dl));
            // paths/filenames options reach the library layer
            // under their upstream param names as well.
            if (!opts.paths.empty()) {
                Value p = Value::object({});
                for (const auto& [k, v] : opts.paths)
                    p.set(k, Value(v));
                params.set("paths", p);
            }
            if (opts.restrict_filenames)
                params.set("restrictfilenames", Value(true));
            if (opts.windows_filenames)
                params.set("windowsfilenames",
                           Value(*opts.windows_filenames));
            if (opts.trim_filenames > 0)
                params.set("trim_file_name",
                           Value(static_cast<long long>(
                               opts.trim_filenames)));
            if (opts.force_overwrites)
                params.set("overwrites", Value(true));
            else if (opts.no_overwrites)
                params.set("overwrites", Value(false));
            params.set("quiet", Value(cli_quiet(opts)));
            params.set("noprogress", Value(cli_noprogress(opts)));
            if (opts.no_warnings)
                params.set("no_warnings", Value(true));
            if (opts.verbose) params.set("verbose", Value(true));
            if (opts.progress_delta > 0)
                params.set("progress_delta", Value(opts.progress_delta));
            if (!opts.progress_template.empty()) {
                Value pt = Value::object({});
                for (const auto& [k, v] : opts.progress_template)
                    pt.set(k, Value(v));
                params.set("progress_template", pt);
            }
            if (!opts.color.empty()) {
                Value col = Value::object({});
                for (const auto& [k, v] : opts.color) col.set(k, Value(v));
                params.set("color", col);
            }
            if (opts.add_metadata)
                params.set("addmetadata", Value(true));
            if (opts.add_chapters.value_or(opts.add_metadata))
                params.set("addchapters", Value(true));
            if (opts.embed_info_json.value_or(opts.add_metadata))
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
                // --no-sponsorblock clears both sets (upstream
                // opts handling), so params never carry a query
                // the consumer would not run.
                if (!opts.no_sponsorblock) {
                    set_list("sponsorblock_mark",
                             opts.sponsorblock_mark);
                    set_list("sponsorblock_remove",
                             opts.sponsorblock_remove);
                }
                set_list("parse_metadata", opts.parse_metadata);
                set_list("match_filter", opts.match_filters);
                set_list("breaking_match_filter",
                         opts.break_match_filters);
                set_list("exec_before_dl_cmd", opts.exec_before_dl_cmd);
                {
                    auto m = effective_exec_cmd(opts);
                    if (!m.empty()) {
                        Value obj = Value::object({});
                        for (const auto& [when, cmds] : m) {
                            std::vector<Value> vs;
                            for (const auto& c : cmds) vs.push_back(Value(c));
                            obj.set(when, Value(Value::Array(vs)));
                        }
                        params.set("exec_cmd", obj);
                    }
                }
                // Always set, even when empty: --no-js-runtimes
                // must be distinguishable from the {"deno"}
                // default at the consumer.
                {
                    std::vector<Value> vs;
                    for (const auto& x : opts.js_runtimes)
                        vs.push_back(Value(x));
                    params.set("js_runtimes", Value(Value::Array(vs)));
                }
                set_list("remote_components", opts.remote_components);
                set_list("subtitleslangs", opts.sub_langs);
            }
            // Subtitle selection reaches extractors through params
            // (yt-dlp __init__.py ydl_opts): extractors gate subtitle
            // extraction on writesubtitles/listsubtitles, and the
            // library process_subtitles reads the rest. Without
            // these, --write-subs/--list-subs silently yielded no
            // subtitles from gated extractors.
            if (effective_write_subs(opts))
                params.set("writesubtitles", Value(true));
            if (opts.write_auto_subs)
                params.set("writeautomaticsub", Value(true));
            if (opts.all_subs)
                params.set("allsubtitles", Value(true));
            if (opts.embed_subs)
                params.set("embedsubtitles", Value(true));
            if (opts.list_subs)
                params.set("listsubtitles", Value(true));
            params.set("subtitlesformat", Value(opts.sub_format));
            if (opts.sleep_interval_subtitles > 0)
                params.set("sleep_interval_subtitles",
                           Value(opts.sleep_interval_subtitles));
            if (!opts.sponsorblock_api.empty())
                params.set("sponsorblock_api",
                           Value(opts.sponsorblock_api));
            params.set("sponsorblock_chapter_title",
                       Value(opts.sponsorblock_chapter_title));
            if (opts.no_sponsorblock)
                params.set("no_sponsorblock", Value(true));
            if (!opts.load_info_filename.empty())
                params.set("load_info_filename",
                           Value(opts.load_info_filename));
            if (opts.debug_printtraffic)
                params.set("debug_printtraffic", Value(true));
            if (opts.ap_list_mso)
                params.set("ap_list_mso", Value(true));
            // Auth/cookie dests -> params (videopassword, ap_*,
            // cookiefile, cookiesfrombrowser; cli_wire_auth.cpp).
            // legacy_server_connect params omitted: cli-wire/02
            // makes it an explicit error before params are built.
            cli_wire_auth_params(opts, params);
            if (opts.dump_intermediate_pages)
                params.set("dump_intermediate_pages", Value(true));
            if (opts.write_pages)
                params.set("write_pages", Value(true));
            if (opts.load_pages)
                params.set("load_pages", Value(true));
            if (opts.rm_cachedir)
                params.set("rm_cachedir", Value(true));
            // cachedir param (upstream: DIR / False / None):
            // absent = default root, false = --no-cache-dir.
            if (opts.no_cache_dir)
                params.set("cachedir", Value(false));
            else if (!opts.cache_dir.empty())
                params.set("cachedir", Value(opts.cache_dir));
            if (opts.update_self)
                params.set("update_self", Value(true));
            // Network group dests (proxy/source_address/geo_bypass/
            // headers/referer/prefer_insecure) for the extractor
            // and external-downloader consumers; the session side
            // is wired in make_default_cli_deps.  legacy/no-check
            // never reach here: network_unsupported_error above.
            apply_network_params(opts.network, params);
            cli_wire_post_apply_params(opts.post_wire, params);
            if (opts.useid) params.set("useid", Value(true));
            apply_write_params(opts, params);
            apply_download_wire_params(opts.download_wire, params);
            apply_general_params(opts, params);
            cli_files_apply_params(opts.files, params);
            selection_params(opts.selection, params);
            // -S/--format-sort(-force) reach the library layer
            // under their upstream ydl_opts names (always set,
            // like upstream: [] / false are the defaults). The
            // effective list includes the compat-options
            // format-sort ytdl_default extension.
            {
                std::vector<Value> vs;
                for (const std::string& f : effective_format_sort(opts))
                    vs.emplace_back(f);
                params.set("format_sort",
                           Value(Value::Array(std::move(vs))));
                params.set("format_sort_force",
                           Value(opts.format_sort_force));
            }
            // Format-selection dests (upstream ydl_opts):
            // extractors and the library selector/sorter read
            // these; the CLI consumer resolves the same values
            // via effective_allow_multiple_*_streams().
            params.set("allow_multiple_video_streams",
                       Value(effective_allow_multiple_video_streams(
                           opts)));
            params.set("allow_multiple_audio_streams",
                       Value(effective_allow_multiple_audio_streams(
                           opts)));
            params.set("prefer_free_formats",
                       Value(opts.prefer_free_formats));
            if (!opts.format_spec.empty())
                params.set("format", Value(opts.format_spec));
            // Network / geo params (upstream dest names). The
            // native HTTP layer consumes proxy/source_address
            // via HttpOptions (make_default_cli_deps); params
            // reach extractors and external downloaders, which
            // already read proxy/source_address/enable_file_urls/
            // geo_verification_proxy. (proxy param set above.)
            if (opts.source_address)
                params.set("source_address", Value(*opts.source_address));
            if (opts.geo_verification_proxy)
                params.set("geo_verification_proxy",
                           Value(*opts.geo_verification_proxy));
            if (opts.enable_file_urls)
                params.set("enable_file_urls", Value(true));
            if (opts.socket_timeout)
                params.set("socket_timeout", Value(*opts.socket_timeout));
            {
                // Upstream geo transform: geo_bypass becomes a
                // bool, a 2-letter value moves to
                // geo_bypass_country, a CIDR to
                // geo_bypass_ip_block. The X-Forwarded-For
                // header itself is injected via
                // cli_http_headers (params http_headers) and
                // the session default headers
                // (apply_network_to_http_options); extractor
                // _GEO_COUNTRIES auto-selection is not ported,
                // so --geo-bypass alone fakes no address.
                std::string low = lower(opts.geo_bypass);
                params.set("geo_bypass", Value(low != "never"));
                if (low != "default" && low != "never") {
                    if (opts.geo_bypass.size() == 2)
                        params.set("geo_bypass_country",
                                   Value(opts.geo_bypass));
                    else
                        params.set("geo_bypass_ip_block",
                                   Value(opts.geo_bypass));
                }
            }
            // Input/search options: params are what Generic
            // (default_search), _yes_playlist (noplaylist) and
            // Generic's embed handling (force_generic_extractor)
            // read upstream. default_search is set only when
            // given, so an explicit "" stays distinct from the
            // upstream default None -> "fixup_error".
            params.set("noplaylist", Value(opts.noplaylist));
            // Format checking / listing dests (upstream ydl_opts
            // check_formats/listformats/listformats_table) for
            // extractors and the library YoutubeDL consumers.
            // check_formats keeps its tri-state shape: 'selected'
            // string, True, False, absent = upstream None.
            switch (opts.check_formats) {
                case CheckFormatsMode::Selected:
                    params.set("check_formats", Value("selected"));
                    break;
                case CheckFormatsMode::All:
                    params.set("check_formats", Value(true));
                    break;
                case CheckFormatsMode::None:
                    params.set("check_formats", Value(false));
                    break;
                case CheckFormatsMode::Unset:
                    break;
            }
            if (opts.list_formats)
                params.set("listformats", Value(true));
            params.set("listformats_table",
                       Value(effective_listformats_table(opts)));
            params.set("force_generic_extractor",
                       Value(opts.force_generic_extractor));
            if (opts.default_search)
                params.set("default_search", Value(*opts.default_search));
            {
                // --add-headers/--referer/--user-agent reach
                // extractors/downloaders as params http_headers
                // (upstream __init__ 'http_headers': opts.headers;
                // Cookie excluded, it is jar-scoped instead).
                auto hh = cli_http_headers(opts);
                if (!hh.empty()) {
                    Value obj = Value::object({});
                    for (const auto& [k, v] : hh)
                        obj.set(k, Value(v));
                    params.set("http_headers", std::move(obj));
                }
            }
            if (opts.max_filesize)
                params.set("max_filesize",
                           Value(static_cast<long long>(*opts.max_filesize)));
            // Retry/rate options reach the library downloaders
            // and extractors as params (upstream ydl_opts keys,
            // defaults included). Explicit values also reach
            // the CLI direct paths via wrap_download_wire_deps
            // and external tools via external_retry_rate_params
            // (README for the remaining scope).
            {
                Value rr = retry_rate_params(opts);
                for (const auto& kv : rr.as_object())
                    params.set(kv.first, kv.second);
            }
            if (!opts.external_downloader.empty()) {
                Value ext = Value::object({});
                for (const auto& [k, v] : opts.external_downloader)
                    ext.set(k, Value(v));
                params.set("external_downloader", ext);
            }
            if (!opts.external_downloader_args.empty()) {
                Value eargs = Value::object({});
                for (const auto& [k, vs] :
                     opts.external_downloader_args) {
                    std::vector<Value> arr;
                    for (const auto& a : vs) arr.push_back(Value(a));
                    eargs.set(k, Value(Value::Array(std::move(arr))));
                }
                params.set("external_downloader_args", eargs);
            }
            if (opts.hls_prefer_native)
                params.set("hls_prefer_native",
                           Value(*opts.hls_prefer_native));
            if (opts.write_comments)
                params.set("getcomments", Value(true));
            if (want_write_info_json(opts))
                params.set("writeinfojson", Value(true));
            if (opts.write_description)
                params.set("writedescription", Value(true));
            params.set("clean_infojson",
                       Value(opts.clean_infojson.value_or(true)));
            params.set("allow_playlist_files",
                       Value(opts.allow_playlist_files.value_or(true)));
            // Format/extractor dests (upstream ydl_opts):
            // extractors read dynamic_mpd (MPD parsing) and
            // allow_unplayable_formats (DRM gates); the library
            // format merger reads merge_output_format. Defaults
            // are sent explicitly so a config/params layer below
            // cannot resurrect the opposite value.
            params.set("allow_unplayable_formats",
                       Value(opts.allow_unplayable_formats));
            params.set("dynamic_mpd", Value(opts.dynamic_mpd));
            if (opts.merge_output_format)
                params.set("merge_output_format",
                           Value(*opts.merge_output_format));
            if (opts.simulate) params.set("simulate", Value(true));
            if (opts.skip_download)
                params.set("skip_download", Value(true));
            // --test/--encoding/--bidi-workaround under their
            // upstream ydl_opts keys: library downloaders read
            // params['test'], YoutubeDL output reads the other
            // two.  encoding is set even when empty (upstream
            // passes opts.encoding through verbatim).
            if (opts.test) params.set("test", Value(true));
            if (opts.encoding)
                params.set("encoding", Value(*opts.encoding));
            if (opts.bidi_workaround)
                params.set("bidi_workaround", Value(true));
            return params;
    };

    if (!opts.load_info_filename.empty()) {
        // --load-info-json: process the saved info dict(s)
        // instead of extracting; URLs are ignored (upstream
        // download_with_info_file). '-' reads stdin.
        if (!opts.urls.empty())
            ferr << "WARNING: URLs are ignored due to "
                   "--load-info-json\n";
        std::string content;
        if (opts.load_info_filename == "-") {
            std::ostringstream ss;
            ss << std::cin.rdbuf();
            content = ss.str();
        } else {
            std::string path = expand_path(opts.load_info_filename);
            std::ifstream in(path, std::ios::binary);
            if (!in) {
                ferr << "ERROR: could not open info json file: "
                    << opts.load_info_filename << "\n";
                return 1;
            }
            std::ostringstream ss;
            ss << in.rdbuf();
            if (in.bad()) {
                ferr << "ERROR: could not read info json file: "
                    << opts.load_info_filename << "\n";
                return 1;
            }
            content = ss.str();
        }
        if (content.size() > (size_t(256) << 20)) {
            ferr << "ERROR: info json file too large: "
                << opts.load_info_filename << "\n";
            return 1;
        }
        Value parsed;
        try {
            parsed = parse_json_budgeted(content, 4000000,
                                         size_t(256) << 20);
        } catch (const std::exception& ex) {
            ferr << "ERROR: could not parse info json file "
                << opts.load_info_filename << ": " << ex.what()
                << "\n";
            return 1;
        }
        std::vector<Value> infos;
        if (parsed.is_array())
            infos = parsed.as_array();
        else
            infos = {parsed};
        int rc = 0;
        for (auto& info : infos) {
            if (!info.is_object()) {
                ferr << "ERROR: info json does not contain an "
                       "info dict: "
                    << opts.load_info_filename << "\n";
                rc = 1;
                continue;
            }
            // Upstream sanitize_info(clean) on load: with the
            // default clean, private keys and playlist entries
            // are dropped before processing.
            info = YoutubeDL::sanitize_info(
                info, opts.clean_infojson.value_or(true));
            try {
                ExtractContext ctx = make_context(
                    deps2.fetch, build_params(),
                    [&ferr](const std::string& msg) {
                        ferr << "WARNING: " << msg << "\n";
                    },
                    [&ferr](const std::string& msg) {
                        ferr << msg << "\n";
                    });
                attach_cookie_jar(ctx, deps2.cookie_jar);
                ctx.cookie_jar = deps2.cookie_jar;
                std::string extractor = fstr(info, "extractor");
                rc |= process_info(info, extractor,
                                   fstr(info, "webpage_url"), opts,
                                   deps2, ctx, out, ferr, 0,
                                   limits_state, sel_state);
                if (limits_state.max_reached) {
                    out << "[info] Maximum number of downloads "
                           "reached, stopping due to "
                           "--max-downloads\n";
                    if (!opts.break_per_input) {
                        out << "Aborting remaining downloads\n";
                        return 101;
                    }
                    limits_state = LimitsState{};
                }
            } catch (const std::exception& ex) {
                ferr << "ERROR: " << ex.what() << "\n";
                rc = 1;
            }
        }
        return rc;
    }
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
        auto url = normalize_url(raw_url, &url_error,
                                 opts.enable_file_urls);
        if (!url) {
            ferr << "ERROR: " << url_error << "\n";
            if (!general_ignore_errors(opts)) rc = 1;
            continue;
        }
        try {
            // Downloader/extractor params: --max-filesize reaches
            // the library downloaders as params["max_filesize"]
            // (bytes); the CLI's own download paths enforce the
            // same limit in download_format_to.
            Value params = build_params();
            // --dump-pages/--write-pages/--load-pages/
            // --print-traffic wrap the extraction fetcher (the
            // library has no consumer for these params yet).
            // Boundaries: traffic lines carry method + URL with
            // userinfo/query/fragment stripped, never headers,
            // cookies or bodies; .dump filenames are
            // video_id + md5(url+body) so no token-bearing URL
            // reaches the filesystem; writes are no-follow.
            WebpageFetcher fetch = deps2.fetch;
            if (opts.dump_intermediate_pages || opts.write_pages ||
                opts.load_pages || opts.debug_printtraffic) {
                auto inner = fetch;
                std::ostream& screen = cli_quiet(opts) ? ferr : out;
                const bool suppressed = cli_screen_suppressed(opts);
                fetch = [inner, &opts, &screen, &ferr, suppressed](
                            const FetchRequest& req)
                    -> std::optional<FetchResult> {
                    auto stripped = [](std::string u) {
                        if (size_t q = u.find_first_of("?#");
                            q != std::string::npos)
                            u = u.substr(0, q);
                        if (size_t scheme = u.find("://");
                            scheme != std::string::npos) {
                            size_t at = u.find('@', scheme + 3);
                            size_t slash = u.find('/', scheme + 3);
                            if (at != std::string::npos &&
                                (slash == std::string::npos || at < slash))
                                u = u.substr(0, scheme + 3) +
                                    u.substr(at + 1);
                        }
                        return sanitize_log_text(u);
                    };
                    auto dump_name = [&req]() {
                        std::string material =
                            req.url + "\0" + req.data.value_or("");
                        unsigned char digest[16];
                        unsigned int dlen = 0;
                        EVP_Digest(material.data(), material.size(),
                                   digest, &dlen, EVP_md5(), nullptr);
                        char hex[33];
                        for (int i = 0; i < 16; ++i)
                            std::snprintf(hex + i * 2, 3, "%02x",
                                          digest[i]);
                        std::string base =
                            req.video_id && !req.video_id->empty()
                                ? sanitize_filename_component(
                                      *req.video_id) +
                                      "_"
                                : "";
                        return base + hex + ".dump";
                    };
                    if (opts.load_pages) {
                        std::string name = dump_name();
                        if (!suppressed)
                            screen << "Loading request from " << name
                                   << "\n";
                        std::ifstream in(name, std::ios::binary);
                        if (in) {
                            std::ostringstream ss;
                            ss << in.rdbuf();
                            std::string content = ss.str();
                            FetchResult res{content, req.url};
                            if (req.max_bytes >= 0 &&
                                static_cast<long long>(content.size()) >
                                    req.max_bytes) {
                                res.failed = true;
                                res.downloaded_bytes =
                                    static_cast<long long>(
                                        content.size());
                            }
                            return res;
                        }
                        ferr << "WARNING: Unable to load request from "
                                "disk: "
                             << name << "\n";
                    }
                    if (opts.debug_printtraffic)
                        ferr << "[traffic] "
                             << (req.data ? "POST " : "GET ")
                             << stripped(req.url) << "\n";
                    auto res = inner(req);
                    if (opts.debug_printtraffic) {
                        if (res)
                            ferr << "[traffic] response "
                                 << res->content.size() << " bytes from "
                                 << stripped(res->final_url) << "\n";
                        else
                            ferr << "[traffic] request failed: "
                                 << stripped(req.url) << "\n";
                    }
                    if (res && !res->failed &&
                        opts.dump_intermediate_pages && !suppressed) {
                        screen << "Dumping request to "
                               << stripped(res->final_url) << "\n"
                               << base64_encode_bytes(
                                      string_to_bytes(res->content))
                               << "\n";
                    }
                    if (res && !res->failed && opts.write_pages) {
                        std::string name = dump_name();
                        if (!suppressed)
                            screen << "Saving request to " << name
                                   << "\n";
                        if (std::FILE* fp = open_output_nofollow(name)) {
                            bool ok =
                                res->content.empty() ||
                                std::fwrite(res->content.data(), 1,
                                            res->content.size(), fp) ==
                                    res->content.size();
                            if (std::fclose(fp) != 0) ok = false;
                            if (!ok)
                                ferr << "WARNING: could not write "
                                     << name << "\n";
                        } else {
                            ferr << "WARNING: could not write " << name
                                 << "\n";
                        }
                    }
                    return res;
                };
            }
            // Limits: params reach the library consumers
            // (HttpFD min/max-filesize, _match_entry views/age,
            // check_max_downloads); the CLI paths enforce the
            // same limits in process_video/download_format_to.
            if (opts.min_filesize)
                params.set("min_filesize",
                           Value(static_cast<long long>(*opts.min_filesize)));
            if (opts.min_views)
                params.set("min_views",
                           Value(static_cast<long long>(*opts.min_views)));
            if (opts.max_views)
                params.set("max_views",
                           Value(static_cast<long long>(*opts.max_views)));
            if (opts.age_limit)
                params.set("age_limit",
                           Value(static_cast<long long>(*opts.age_limit)));
            if (opts.max_downloads)
                params.set("max_downloads",
                           Value(static_cast<long long>(*opts.max_downloads)));
            if (opts.break_per_input)
                params.set("break_per_url", Value(true));
            ExtractContext ctx = make_context(
                fetch, params,
                [&ferr](const std::string& msg) {
                    ferr << "WARNING: " << msg << "\n";
                },
                [&ferr](const std::string& msg) { ferr << msg << "\n"; });
            attach_cookie_jar(ctx, deps2.cookie_jar);
            ctx.cookie_jar = deps2.cookie_jar;
            std::string extractor;
            Value info;
            if (opts.force_generic_extractor) {
                // Upstream: download() -> extract_info(...,
                // force_generic_extractor=params[...]) forces
                // ie_key='Generic' for the top-level URL only;
                // url_result hops without an ie_key are NOT
                // forced (resolve_info keeps normal dispatch),
                // so Generic's ytsearch:/https: results still
                // reach their extractors.
                InfoExtractor* generic = nullptr;
                for (const auto& e : all_extractors())
                    if (e->ie_key() == "Generic") {
                        generic = e.get();
                        break;
                    }
                if (!generic)
                    throw UnsupportedError(*url);
                extractor = "Generic";
                ScopedManifestBudget ambient(
                    ctx.shared_manifest_budget());
                info = generic->real_extract(*url, ctx);
            } else {
                if (InfoExtractor* ie = find_extractor(*url))
                    extractor = ie->ie_key();
                info = extract_url(*url, ctx);
            }
            rc |= process_info(info, extractor, *url, opts, deps2, ctx,
                               out, ferr, 0, limits_state, sel_state);
            if (limits_state.max_reached) {
                out << "[info] Maximum number of downloads reached, "
                       "stopping due to --max-downloads\n";
                if (!opts.break_per_input) {
                    out << "Aborting remaining downloads\n";
                    return 101;
                }
                // --break-per-input: reset and continue with
                // the next input URL.
                limits_state = LimitsState{};
            }
        } catch (const DownloadCancelled& e) {
            // --break-on-existing/--break-on-reject/breaking filter.
            // Upstream: without --break-per-input the remaining
            // downloads are aborted and the exit code is 101.
            if (!opts.break_per_input) {
                if (e.what() && *e.what())
                    out << "[info] " << e.what() << "\n";
                out << "Aborting remaining downloads\n";
                return 101;
            }
        } catch (const UnsupportedError& ex) {
            ferr << "ERROR: " << ex.what() << "\n";
            rc = 1;
        } catch (const std::exception& ex) {
            std::string msg = ex.what();
            ferr << "ERROR: " << (msg.empty() ? "extraction failed" : msg)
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
                    ferr << "Hint: this content may require a logged-in "
                           "session. Pass cookies from your browser with "
                           "--cookies-from-browser chrome (or firefox), "
                           "or a Netscape cookies.txt with --cookies "
                           "FILE.\n";
                else
                    ferr << "Hint: cookies were supplied but the site "
                           "still refused; they may be expired or from "
                           "an account without access. Re-export fresh "
                           "cookies and retry.\n";
            }
            if (!general_ignore_errors(opts)) rc = 1;
        } catch (...) {
            ferr << "ERROR: unknown extraction failure for " << raw_url << "\n";
            if (!general_ignore_errors(opts)) rc = 1;
        }
    }
    return rc;
}

}  // namespace cli_detail


}  // namespace ytdlp
