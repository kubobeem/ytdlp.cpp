// Port of yt_dlp/downloader/bunnycdn.py (see downloader_bunnycdn.hpp).
#include "downloader_bunnycdn.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <random>
#include <thread>

#include <openssl/evp.h>

#include "downloader_hls.hpp"
#include "networking.hpp"

namespace ytdlp {
namespace {

// Caps for extractor-supplied ping data (attacker-controlled in
// the hostile-webpage case): a ping URL/secret is a token, not a
// document.
constexpr size_t kMaxPingUrlSize = 16384;
constexpr size_t kMaxSecretSize = 4096;
constexpr size_t kMaxContextIdSize = 4096;
constexpr size_t kMaxPingHeaders = 64;
constexpr size_t kMaxHeaderValueSize = 8192;
// Ping response bodies are discarded; cap the read so a hostile
// or broken endpoint cannot stream unbounded bytes at us.
constexpr size_t kMaxPingBodySize = 1024 * 1024;

bool has_control_bytes(const std::string& s) {
    for (unsigned char c : s)
        if (c < 0x20 || c == 0x7f) return true;
    return false;
}

bool starts_with_ci(const std::string& s, const char* prefix) {
    size_t n = std::string(prefix).size();
    if (s.size() < n) return false;
    for (size_t i = 0; i < n; ++i)
        if (std::tolower((unsigned char)s[i]) != prefix[i]) return false;
    return true;
}

// RFC 9110 token characters for a header field name.
bool valid_header_name(const std::string& s) {
    if (s.empty() || s.size() > 256) return false;
    for (unsigned char c : s) {
        if (std::isalnum(c)) continue;
        switch (c) {
            case '!': case '#': case '$': case '%': case '&': case '\'':
            case '*': case '+': case '-': case '.': case '^': case '_':
            case '`': case '|': case '~':
                continue;
            default:
                return false;
        }
    }
    return true;
}

std::optional<std::string> string_field(const Value& obj, const char* key,
                                        size_t max_size) {
    const Value* v = obj.find(key);
    if (!v || !v->is_string()) return std::nullopt;
    const std::string& s = v->as_string();
    if (s.empty() || s.size() > max_size || has_control_bytes(s))
        return std::nullopt;
    return s;
}

double default_random_fraction() {
    // random.random(): uniform in [0.0, 1.0).
    static thread_local std::mt19937_64 rng{std::random_device{}()};
    return std::uniform_real_distribution<double>(0.0, 1.0)(rng);
}

}  // namespace

BunnyCdnFD::BunnyCdnFD(YdlHooks hooks, Value params, UrlOpener urlopen,
                       ProcessRunner runner,
                       std::shared_ptr<YoutubeDLCookieJar> cookiejar)
    : FileDownloader(std::move(hooks), std::move(params)),
      urlopen_(std::move(urlopen)),
      runner_(std::move(runner)),
      cookiejar_(std::move(cookiejar)),
      random_fraction_(default_random_fraction) {}

std::optional<BunnyCdnPingData> BunnyCdnFD::parse_ping_data(
    const Value& info_dict) {
    const Value* raw = info_dict.find("_bunnycdn_ping_data");
    if (!raw || !raw->is_object()) return std::nullopt;
    BunnyCdnPingData data;
    auto url = string_field(*raw, "url", kMaxPingUrlSize);
    auto secret = string_field(*raw, "secret", kMaxSecretSize);
    auto context_id = string_field(*raw, "context_id", kMaxContextIdSize);
    if (!url || !secret || !context_id) return std::nullopt;
    // Upstream appends '?hash=...' unconditionally; a ping URL
    // with its own query/fragment (or whitespace, or a non-http
    // scheme) would produce a malformed/leaky request.
    if (!starts_with_ci(*url, "http://") && !starts_with_ci(*url, "https://"))
        return std::nullopt;
    if (url->find_first_of("?# \t") != std::string::npos) return std::nullopt;
    data.url = *url;
    data.secret = *secret;
    data.context_id = *context_id;
    if (const Value* headers = raw->find("headers")) {
        if (!headers->is_object()) return std::nullopt;
        if (headers->as_object().size() > kMaxPingHeaders) return std::nullopt;
        for (const auto& kv : headers->as_object()) {
            if (!valid_header_name(kv.first) || !kv.second.is_string())
                return std::nullopt;
            const std::string& value = kv.second.as_string();
            if (value.size() > kMaxHeaderValueSize || has_control_bytes(value))
                return std::nullopt;
            data.headers.set(kv.first, value);
        }
    }
    return data;
}

std::string BunnyCdnFD::format_ping_time(double time) {
    // The ping time is whole elapsed seconds plus a fraction
    // rounded to 6 decimals, so fixed 6-decimal formatting with
    // trailing zeros trimmed reproduces Python's str(float)
    // exactly over this domain (2.0, 2.1, 2.123456, 10.000001).
    char buf[64];
    std::snprintf(buf, sizeof buf, "%.6f", time);
    std::string out = buf;
    if (out.find('.') != std::string::npos) {
        while (!out.empty() && out.back() == '0') out.pop_back();
        if (!out.empty() && out.back() == '.') out += '0';
    }
    return out;
}

std::string BunnyCdnFD::ping_hash(const std::string& secret,
                                  const std::string& context_id,
                                  const std::string& time_str) {
    // f'{secret}_{context_id}_{time}_false_1080' (paused='false',
    // resolution=1080, both hard-coded upstream).
    std::string input = secret + "_" + context_id + "_" + time_str + "_false_1080";
    unsigned char digest[EVP_MAX_MD_SIZE];
    unsigned int len = 0;
    EVP_Digest(input.data(), input.size(), digest, &len, EVP_md5(), nullptr);
    static const char* kHex = "0123456789abcdef";
    std::string out;
    out.reserve(len * 2);
    for (unsigned int i = 0; i < len; ++i) {
        out += kHex[digest[i] >> 4];
        out += kHex[digest[i] & 15];
    }
    return out;
}

std::string BunnyCdnFD::ping_url(const BunnyCdnPingData& data, double time) {
    std::string time_str = format_ping_time(time);
    return data.url + "?hash=" + ping_hash(data.secret, data.context_id, time_str) +
           "&time=" + time_str + "&paused=false&resolution=1080";
}

void BunnyCdnFD::set_ping_interval_seconds(double seconds) {
    if (std::isfinite(seconds) && seconds > 0) ping_interval_ = seconds;
}

void BunnyCdnFD::ping_loop(const BunnyCdnPingData& data) {
    // Site sends ping every 4 seconds, but this throttles the
    // download. Pinging every 2 seconds seems to work. (upstream)
    double current_time = 0;
    while (true) {
        {
            std::unique_lock<std::mutex> lock(stop_mutex_);
            if (stop_cv_.wait_for(lock,
                                  std::chrono::duration<double>(ping_interval_),
                                  [this] { return stop_; }))
                return;
        }
        current_time += ping_interval_;
        double fraction = random_fraction_ ? random_fraction_() : 0.0;
        if (!std::isfinite(fraction)) fraction = 0.0;
        fraction = std::clamp(fraction, 0.0, 1.0);
        // round(random.random(), 6)
        double time = current_time + std::round(fraction * 1e6) / 1e6;
        try {
            auto response = urlopen_(Request(ping_url(data, time), std::nullopt,
                                             data.headers));
            if (response) {
                size_t total = 0;
                while (total < kMaxPingBodySize) {
                    auto chunk = response->read(
                        std::min<size_t>(65536, kMaxPingBodySize - total));
                    if (chunk.empty()) break;
                    total += chunk.size();
                }
                response->close();
            }
        } catch (const HTTPError& e) {
            // No exception text: it can embed the ping URL, which
            // carries the session hash.
            to_screen("[" + fd_name() + "] Ping failed: HTTP " +
                      std::to_string(e.status));
        } catch (...) {
            to_screen("[" + fd_name() + "] Ping failed");
        }
    }
}

bool BunnyCdnFD::real_download(const std::string& filename,
                               const Value& info_dict) {
    to_screen("[" + fd_name() + "] Downloading from BunnyCDN");
    auto ping_data = parse_ping_data(info_dict);
    if (!ping_data) {
        report_error("[" + fd_name() +
                     "] Missing or invalid _bunnycdn_ping_data; refusing "
                     "to download without the MediaCage ping");
        return false;
    }
    if (!urlopen_) {
        report_error("[" + fd_name() + "] No URL opener available");
        return false;
    }
    HlsFD fd(hooks_, params_, urlopen_, runner_, cookiejar_);
    fd.set_download_budget(download_budget_);
    for (const auto& ph : progress_hooks_) fd.add_progress_hook(ph);

    {
        std::lock_guard<std::mutex> lock(stop_mutex_);
        stop_ = false;
    }
    std::thread ping_thread([this, &ping_data] { ping_loop(*ping_data); });
    bool result = false;
    try {
        result = fd.real_download(filename, info_dict);
    } catch (...) {
        {
            std::lock_guard<std::mutex> lock(stop_mutex_);
            stop_ = true;
        }
        stop_cv_.notify_all();
        ping_thread.join();
        throw;
    }
    {
        std::lock_guard<std::mutex> lock(stop_mutex_);
        stop_ = true;
    }
    stop_cv_.notify_all();
    ping_thread.join();
    return result;
}

}  // namespace ytdlp
