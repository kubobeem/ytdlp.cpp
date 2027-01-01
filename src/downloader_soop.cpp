// Port of yt_dlp/downloader/soop.py; see downloader_soop.hpp.
#include "downloader_soop.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <stdexcept>

#include "downloader_hls.hpp"
#include "http_internal.hpp"  // http_detail::SessionJar (per-jar mutex)
#include "utils_url.hpp"

namespace ytdlp {
namespace {

bool has_control_or_space(const std::string& s) {
    return std::any_of(s.begin(), s.end(), [](unsigned char c) {
        return c <= 0x20 || c == 0x7f;
    });
}

bool is_http_url(const std::string& s) {
    return (s.rfind("http://", 0) == 0 || s.rfind("https://", 0) == 0) &&
           !has_control_or_space(s);
}

// Python str() of an int-valued id; non-integral numbers keep a
// plain decimal form. Returns nullopt for non-finite values.
std::optional<std::string> id_string(const Value& v) {
    if (v.is_string()) return v.as_string();
    if (!v.is_number() || !std::isfinite(v.as_number())) return std::nullopt;
    double n = v.as_number();
    if (n == std::floor(n) && std::fabs(n) < 9.0e15)
        return std::to_string(static_cast<long long>(n));
    char buf[64];
    std::snprintf(buf, sizeof buf, "%.15g", n);
    return std::string(buf);
}

double wall_now() {
    using namespace std::chrono;
    return duration<double>(system_clock::now().time_since_epoch()).count();
}

}  // namespace

std::optional<SoopRefreshParams> soop_refresh_params(const Value& info,
                                                     std::string* error) {
    auto fail = [error](const std::string& msg) -> std::optional<SoopRefreshParams> {
        if (error) *error = msg;
        return std::nullopt;
    };
    const Value* rp = info.find("_cookie_refresh_params");
    if (!rp || !rp->is_object())
        return fail("soopvod format is missing '_cookie_refresh_params' "
                    "(the soop extractor must supply it); refusing to "
                    "download without CloudFront cookie refresh");
    SoopRefreshParams out;
    const Value* m3u8 = rp->find("m3u8_url");
    if (!m3u8 || !m3u8->is_string() || !is_http_url(m3u8->as_string()))
        return fail("soopvod '_cookie_refresh_params.m3u8_url' is missing "
                    "or not an http(s) URL");
    out.m3u8_url = m3u8->as_string();
    for (const char* key : {"strm_id", "video_id"}) {
        const Value* v = rp->find(key);
        auto s = v ? id_string(*v) : std::nullopt;
        if (!s || s->empty() || has_control_or_space(*s))
            return fail(std::string("soopvod '_cookie_refresh_params.") + key +
                        "' is missing or malformed");
        (key[0] == 's' ? out.strm_id : out.video_id) = *s;
    }
    if (const Value* last = rp->find("_last_refresh")) {
        if (!last->is_number() || !std::isfinite(last->as_number()) ||
            last->as_number() < 0)
            return fail("soopvod '_cookie_refresh_params._last_refresh' "
                        "is not a valid timestamp");
        out.last_refresh = last->as_number();
    }
    return out;
}

Request soop_cloudfront_auth_request(const SoopRefreshParams& params,
                                     const std::string& referer_url) {
    HTTPHeaderDict headers;
    headers.set("Referer", referer_url);
    headers.set("Origin", "https://vod.sooplive.com");
    auto body = urlencode_postdata({
        {"type", {"vod"}},
        {"strm_id", {params.strm_id}},
        {"title_no", {params.video_id}},
        {"url", {params.m3u8_url}},
    });
    // Request(data=...) sets Content-Type to
    // application/x-www-form-urlencoded, like upstream.
    return Request("https://live.sooplive.com/api/private_auth.php", body,
                   headers, {}, {}, std::string("POST"));
}

double soop_cloudfront_expiration(const std::vector<Cookie>& cookies) {
    double best = 0;
    for (const Cookie& c : cookies) {
        if (c.name.find("CloudFront") == std::string::npos) continue;
        if (!c.expires || *c.expires == 0) continue;
        double exp = static_cast<double>(*c.expires);
        if (best == 0 || exp < best) best = exp;
    }
    return best;
}

double soop_cloudfront_expiration(
    const std::shared_ptr<YoutubeDLCookieJar>& jar, const std::string& url) {
    if (!jar) return 0;
    http_detail::SessionJar session(jar);
    std::lock_guard<std::mutex> lock(*session.mu);
    return soop_cloudfront_expiration(jar->get_cookies_for_url(url));
}

bool soop_should_refresh(double now, double expiration, double last_refresh) {
    // Cookie TTL is 90 seconds, but let's give ourselves a
    // 15-second cushion (upstream comment).
    return (expiration != 0 && now >= expiration - 15) ||
           (expiration == 0 && now - last_refresh >= 75);
}

SoopCookieRefresher::SoopCookieRefresher(SoopRefreshParams params,
                                         ExpiryFn expiry_fn,
                                         RefreshFn refresh_fn, LogFn log_fn,
                                         std::chrono::milliseconds interval,
                                         NowFn now_fn)
    : params_(std::move(params)),
      expiry_fn_(std::move(expiry_fn)),
      refresh_fn_(std::move(refresh_fn)),
      log_fn_(std::move(log_fn)),
      now_fn_(now_fn ? std::move(now_fn) : NowFn(wall_now)),
      interval_(interval),
      last_refresh_(params_.last_refresh) {}

SoopCookieRefresher::~SoopCookieRefresher() { stop(); }

void SoopCookieRefresher::start() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (started_) return;
    started_ = true;
    thread_ = std::thread([this] { loop(); });
}

void SoopCookieRefresher::stop() {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        stop_ = true;
    }
    cv_.notify_all();
    if (thread_.joinable()) thread_.join();
}

void SoopCookieRefresher::loop() {
    while (true) {
        {
            std::unique_lock<std::mutex> lock(mutex_);
            if (cv_.wait_for(lock, interval_, [this] { return stop_; }))
                return;
        }
        try {
            double now = now_fn_();
            double expiration = expiry_fn_ ? expiry_fn_() : 0;
            if (!soop_should_refresh(now, expiration, last_refresh_.load()))
                continue;
            ++attempts_;
            refresh_fn_();
            // Upstream stamps the time captured before the
            // request, and only on success.
            last_refresh_.store(now);
        } catch (const std::exception& e) {
            if (log_fn_)
                log_fn_("[soop_vod] Cookie refresh attempt failed: " +
                        std::string(e.what()));
        } catch (...) {
            if (log_fn_)
                log_fn_("[soop_vod] Cookie refresh attempt failed: "
                        "unknown error");
        }
    }
}

SoopVodFD::SoopVodFD(YdlHooks hooks, Value params, UrlOpener urlopen,
                     ProcessRunner runner,
                     std::shared_ptr<YoutubeDLCookieJar> cookiejar)
    : FileDownloader(std::move(hooks), std::move(params)),
      urlopen_(std::move(urlopen)),
      runner_(std::move(runner)),
      cookiejar_(std::move(cookiejar)) {}

bool SoopVodFD::real_download(const std::string& filename,
                              const Value& info_dict) {
    std::string error;
    auto refresh_params = soop_refresh_params(info_dict, &error);
    if (!refresh_params) {
        report_error(error);
        return false;
    }
    std::string referer_url = info_dict.get_string("webpage_url");
    if (!is_http_url(referer_url)) {
        report_error("soopvod format is missing a valid 'webpage_url' "
                     "(needed as the cookie-refresh Referer); refusing "
                     "to download without CloudFront cookie refresh");
        return false;
    }
    if (!urlopen_) {
        report_error("soopvod downloader has no URL opener wired; "
                     "CloudFront cookie refresh cannot run");
        return false;
    }
    if (!cookiejar_) {
        report_error("soopvod downloader has no cookie jar wired; "
                     "CloudFront cookie refresh cannot work");
        return false;
    }

    to_screen("[soop_vod] Downloading Soop subscription VOD HLS");
    HlsFD fd(hooks_, params_, urlopen_, runner_, cookiejar_);
    fd.set_download_budget(download_budget_);
    for (const auto& ph : progress_hooks_) fd.add_progress_hook(ph);

    auto jar = cookiejar_;
    std::string m3u8_url = refresh_params->m3u8_url;
    SoopCookieRefresher refresher(
        *refresh_params,
        [jar, m3u8_url] { return soop_cloudfront_expiration(jar, m3u8_url); },
        [this, params = *refresh_params, referer_url] {
            auto resp = urlopen_(soop_cloudfront_auth_request(params, referer_url));
            if (!resp) throw std::runtime_error("urlopen returned no response");
            // Drain (capped) like upstream's .read(); see header.
            size_t drained = 0;
            while (drained < (1u << 20)) {
                auto chunk = resp->read(65536);
                if (chunk.empty()) break;
                drained += chunk.size();
            }
            resp->close();
        },
        [this](const std::string& msg) { to_screen(msg); });
    refresher.start();
    try {
        bool ok = fd.real_download(filename, info_dict);
        refresher.stop();
        return ok;
    } catch (...) {
        refresher.stop();
        throw;
    }
}

}  // namespace ytdlp
