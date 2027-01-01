// See youtube_initial.hpp for scope and deviations.
#include "youtube_initial.hpp"

#include <algorithm>
#include <cmath>
#include <set>

#include "utils_errors.hpp"
#include "utils_url.hpp"
#include "youtube_base.hpp"
#include "youtube_tab.hpp"
#include "youtube_video.hpp"

namespace ytdlp {
namespace {

void warn(ExtractContext& ctx, YoutubeInitialState& state,
          const std::string& msg) {
    state.warnings.push_back(msg);
    if (ctx.warn) ctx.warn(msg);
}

// extractor_retries param (upstream RetryManager default 3),
// hard-capped so a huge/inf value cannot spend unbounded requests.
int extractor_retries(const Value& params) {
    const Value* v = params.find("extractor_retries");
    if (!v || !v->is_number()) return 3;
    double n = v->as_number();
    if (!(n >= 0)) return 0;
    if (n > 10) return 10;
    return static_cast<int>(n);
}

bool arg_contains(const Value& params, const std::string& key,
                  const std::string& ie_key, const std::string& needle) {
    auto args = configuration_arg(params, key, ie_key, std::nullopt, false);
    return std::find(args.begin(), args.end(), needle) != args.end();
}

const Value* dig(const Value& v, std::initializer_list<const char*> ks) {
    const Value* p = &v;
    for (auto k : ks) {
        if (!p || !p->is_object()) return nullptr;
        p = p->find(k);
    }
    return p;
}

std::string cookie_header(const std::map<std::string, std::string>& cookies) {
    std::string out;
    for (const auto& [name, value] : cookies) {
        // Header-injection guard: cookie names/values with CR/LF
        // or ';' in the name never reach the wire.
        if (name.empty() ||
            name.find_first_of("\r\n;=") != std::string::npos ||
            value.find_first_of("\r\n") != std::string::npos)
            continue;
        if (!out.empty()) out += "; ";
        out += name + "=" + value;
    }
    return out;
}

// One innertube POST (upstream _call_api shape, bounded): context
// from ytcfg, generated API headers, prettyPrint=false, and the
// ytcfg INNERTUBE_API_KEY as `key` only when the page supplied
// one. Returns parsed JSON or nullopt (warned, non-fatal).
std::optional<Value> call_api(ExtractContext& ctx,
                              YoutubeInitialState& state,
                              const YoutubeInitialOptions& options,
                              const std::string& ep, const Value& query,
                              const std::string& item_id,
                              const Value& ytcfg,
                              const std::string& default_client,
                              const std::string& errnote) {
    Value body = Value::object({});
    std::string lang =
        youtube_preferred_lang(ctx.params).value_or("en");
    body.set("context",
             youtube_extract_context(ytcfg, lang, default_client));
    if (query.is_object())
        for (const auto& [k, v] : query.as_object()) body.set(k, v);
    std::string host = youtube_select_api_hostname(
        ctx.params, std::nullopt,
        youtube_get_innertube_host(default_client).empty()
            ? "www.youtube.com"
            : youtube_get_innertube_host(default_client));
    FetchRequest req;
    req.url = "https://" + host + "/youtubei/v1/" + ep;
    req.video_id = item_id;
    req.data = body.dump();
    auto visitor = youtube_resolve_visitor_data(ctx.params, {ytcfg});
    req.headers =
        youtube_generate_api_headers(ctx.params, ytcfg, visitor, host);
    req.headers["Content-Type"] = "application/json";
    req.query = {{"prettyPrint", "false"}};
    if (std::string key = ytcfg.get_string("INNERTUBE_API_KEY");
        !key.empty())
        req.query["key"] = key;
    auto res = youtube_request_webpage(ctx, state, options, req,
                                       /*fatal=*/false, errnote);
    if (!res) return std::nullopt;
    try {
        return parse_json(res->content);
    } catch (...) {
        warn(ctx, state, item_id + ": " + errnote +
                             " (invalid JSON in API response)");
        return std::nullopt;
    }
}

}  // namespace

std::string youtube_ie_name(const std::string& ie_key) {
    static const std::map<std::string, std::string> kNames = {
        {"Youtube", "youtube"},
        {"YoutubeTab", "youtube:tab"},
        {"YoutubePlaylist", "youtube:playlist"},
        {"YoutubeSearch", "youtube:search"},
        {"YoutubeSearchURL", "youtube:search_url"},
        {"YoutubeMusicSearchURL", "youtube:music:search_url"},
        {"YoutubeNotifications", "youtube:notif"},
        {"YoutubeClip", "youtube:clip"},
        {"YoutubeYtUser", "youtube:user"},
        {"YoutubeFavourites", "youtube:favorites"},
        {"YoutubeWatchLater", "youtube:watchlater"},
        {"YoutubeRecommended", "youtube:recommended"},
        {"YoutubeSubscriptions", "youtube:subscriptions"},
        {"YoutubeHistory", "youtube:history"},
        {"YoutubeShortsAudioPivot", "youtube:shorts:pivot:audio"},
        {"YoutubeConsentRedirect", "youtube:consent"},
        {"YoutubeTruncatedURL", "youtube:truncated_url"},
        {"YoutubeTruncatedID", "youtube:truncated_id"},
    };
    auto it = kNames.find(ie_key);
    // Common IE_NAME rule (class name minus IE == ie_key) for the
    // rest, e.g. YoutubeYtBe / YoutubeLivestreamEmbed.
    return it == kNames.end() ? ie_key : it->second;
}

std::string youtube_extract_id(const std::string& url) {
    for (const auto& ie : all_extractors()) {
        if (ie->ie_key() != "Youtube") continue;
        if (ie->suitable(url))
            if (auto id = ie->match_id(url); id && !id->empty())
                return *id;
        break;
    }
    throw ExtractorError("Invalid URL: " + url, true);
}

void youtube_real_initialize(ExtractContext& ctx,
                             YoutubeInitialState& state,
                             const YoutubeInitialOptions& options) {
    // _webpage_client selection (cached_property upstream).
    auto configured =
        configuration_arg(ctx.params, "webpage_client", "youtube",
                          std::nullopt, false);
    auto client = youtube_webpage_client(
        configured.empty() ? std::nullopt
                           : std::optional<std::string>(configured[0]));
    state.webpage_client = client.client;
    if (client.warning) warn(ctx, state, *client.warning);

    const std::map<std::string, std::string> empty;
    const auto& cookies = options.cookies_known ? options.cookies : empty;
    state.authenticated =
        options.cookies_known && youtube_has_auth_cookie_values(cookies);

    // _initialize_pref: PREF hl/tz always (re)set upstream.
    std::string pref_existing;
    if (auto it = cookies.find("PREF"); it != cookies.end())
        pref_existing = it->second;
    std::string lang = youtube_preferred_lang(ctx.params).value_or("en");
    state.set_cookies["PREF"] =
        youtube_pref_cookie_value(pref_existing, lang);
    // _initialize_consent.
    std::string socs;
    if (auto it = cookies.find("SOCS"); it != cookies.end())
        socs = it->second;
    if (youtube_should_set_consent(state.authenticated, socs))
        state.set_cookies["SOCS"] = "CAI";
    // _initialize_cookie_auth.
    auto auth = youtube_initialize_cookie_auth(state.authenticated);
    state.passed_auth_cookies = auth.passed_auth_cookies;
    // _check_login_required.
    if (youtube_login_required(options.login_required,
                               state.authenticated))
        throw ExtractorError(
            "Login details are needed to download this content. " +
                youtube_login_hint("cookies"),
            true);
    state.initialized = true;
}

std::optional<FetchResult> youtube_request_webpage(
    ExtractContext& ctx, YoutubeInitialState& state,
    const YoutubeInitialOptions& options, const FetchRequest& request,
    bool fatal, const std::string& errnote) {
    ++state.requests;
    std::optional<FetchResult> res;
    try {
        res = ctx.fetch(request);
    } catch (...) {
        res = std::nullopt;
    }
    if (res && res->failed) res = std::nullopt;
    // Cookie-rotation check (upstream _request_webpage tail).
    if (state.passed_auth_cookies && options.cookie_provider) {
        if (!youtube_has_auth_cookie_values(options.cookie_provider()))
            warn(ctx, state,
                 "The provided YouTube account cookies are no longer "
                 "valid. They have likely been rotated in the browser "
                 "as a security measure.");
    }
    if (!res) {
        std::string msg = errnote;
        if (request.video_id && !request.video_id->empty())
            msg = *request.video_id + ": " + errnote;
        if (fatal) throw ExtractorError(msg, true);
        warn(ctx, state, msg);
        return std::nullopt;
    }
    return res;
}

std::optional<std::string> youtube_download_initial_webpage(
    ExtractContext& ctx, YoutubeInitialState& state,
    const YoutubeInitialOptions& options, const std::string& webpage_url,
    const std::string& webpage_client, const std::string& video_id) {
    if (webpage_url.empty()) return std::nullopt;
    if (arg_contains(ctx.params, "player_skip", "youtube", "webpage"))
        return std::nullopt;
    FetchRequest req;
    req.url = webpage_url;
    req.video_id = video_id;
    req.query = {{"bpctr", "9999999999"}, {"has_verified", "1"}};
    auto pp = configuration_arg(ctx.params, "player_params", "youtube",
                                std::nullopt, true);
    std::string pp_value = pp.empty() ? "" : pp[0];
    if (pp_value.empty()) {
        Value def = youtube_get_default_ytcfg(webpage_client);
        pp_value = def.get_string("PLAYER_PARAMS");
    }
    if (!pp_value.empty()) req.query["pp"] = pp_value;
    Value def = youtube_get_default_ytcfg(webpage_client);
    if (const Value* ua =
            dig(def, {"INNERTUBE_CONTEXT", "client", "userAgent"});
        ua && ua->is_string() && !ua->as_string().empty())
        req.headers["User-Agent"] = ua->as_string();
    if (std::string cookie = cookie_header(state.set_cookies);
        !cookie.empty())
        req.headers["Cookie"] = cookie;
    // _download_webpage_with_retries: attempts = retries + 1.
    int attempts = extractor_retries(ctx.params) + 1;
    for (int attempt = 0; attempt < attempts; ++attempt) {
        bool last = attempt == attempts - 1;
        // Intermediate failures stay quiet (upstream reports the
        // retry, then only the final error); the final failure
        // warns once via youtube_request_webpage.
        auto saved_warn = ctx.warn;
        size_t saved_warnings = state.warnings.size();
        if (!last) ctx.warn = nullptr;
        auto res = youtube_request_webpage(ctx, state, options, req,
                                           /*fatal=*/false,
                                           "Unable to download webpage");
        ctx.warn = saved_warn;
        if (!last && !res) state.warnings.resize(saved_warnings);
        if (res) return res->content;
    }
    return std::nullopt;
}

std::optional<Value> youtube_download_initial_data(
    ExtractContext& ctx, YoutubeInitialState& state,
    const YoutubeInitialOptions& options, const std::string& video_id,
    const std::optional<std::string>& webpage,
    const std::string& webpage_client, const Value& webpage_ytcfg) {
    std::optional<Value> initial_data;
    if (webpage && !webpage->empty() &&
        !arg_contains(ctx.params, "webpage_skip", "youtube",
                      "initial_data")) {
        initial_data = youtube_extract_yt_initial_data(*webpage);
        if (initial_data &&
            !dig(*initial_data, {"contents"})) {
            warn(ctx, state,
                 "Incomplete data received in embedded initial data; "
                 "re-fetching using API.");
            initial_data = std::nullopt;
        }
    }
    if (!initial_data &&
        !arg_contains(ctx.params, "player_skip", "youtube",
                      "initial_data")) {
        Value query = Value::object({{"videoId", Value(video_id)}});
        Value checkok = youtube_get_checkok_params();
        if (checkok.is_object())
            for (const auto& [k, v] : checkok.as_object())
                query.set(k, v);
        auto data = call_api(ctx, state, options, "next", query, video_id,
                             webpage_ytcfg, webpage_client,
                             "Unable to download initial data API JSON");
        // check_get_keys='contents': a response without contents
        // is not usable initial data.
        if (data && dig(*data, {"contents"})) initial_data = data;
        else if (data)
            warn(ctx, state,
                 video_id +
                     ": initial data API response had no contents; "
                     "continuing without initial data");
    }
    return initial_data;
}

YoutubeInitialExtract youtube_initial_extract(
    ExtractContext& ctx, YoutubeInitialState& state,
    const YoutubeInitialOptions& options, const std::string& url,
    const Value& smuggled_data, const std::string& webpage_url,
    const std::string& webpage_client, const std::string& video_id,
    bool fetch_initial_data) {
    (void)url;
    (void)smuggled_data;  // only forwarded to requested-clients upstream
    YoutubeInitialExtract out;
    out.webpage = youtube_download_initial_webpage(
        ctx, state, options, webpage_url, webpage_client, video_id);
    Value ytcfg = out.webpage ? youtube_extract_ytcfg(*out.webpage)
                              : Value::object({});
    if (!ytcfg.truthy())
        ytcfg = youtube_get_default_ytcfg(webpage_client);
    out.webpage_ytcfg = ytcfg;
    if (fetch_initial_data)
        out.initial_data = youtube_download_initial_data(
            ctx, state, options, video_id, out.webpage, webpage_client,
            out.webpage_ytcfg);
    out.is_premium_subscriber =
        out.initial_data &&
        youtube_is_premium_subscriber(*out.initial_data,
                                      state.authenticated);
    return out;
}

std::pair<std::optional<std::string>, Value> youtube_extract_webpage(
    ExtractContext& ctx, YoutubeInitialState& state,
    const YoutubeInitialOptions& options, const std::string& url,
    const std::string& item_id, bool fatal) {
    std::optional<std::string> webpage;
    Value data = Value::object({});
    int attempts = extractor_retries(ctx.params) + 1;
    for (int attempt = 0; attempt < attempts; ++attempt) {
        bool last = attempt == attempts - 1;
        FetchRequest req;
        req.url = url;
        req.video_id = item_id;
        auto saved_warn = ctx.warn;
        size_t saved_warnings = state.warnings.size();
        if (!last) ctx.warn = nullptr;
        auto res = youtube_request_webpage(ctx, state, options, req,
                                           /*fatal=*/false,
                                           "Unable to download webpage");
        ctx.warn = saved_warn;
        if (!last && !res) state.warnings.resize(saved_warnings);
        if (!res) {
            if (last && fatal)
                throw ExtractorError(
                    item_id + ": Unable to download webpage", true);
            continue;
        }
        webpage = res->content;
        auto parsed = youtube_extract_yt_initial_data(*webpage);
        data = parsed ? *parsed : Value::object({});
        // _extract_and_report_alerts.
        auto alerts = youtube_extract_and_report_alerts(data, true);
        for (const auto& w : alerts.warnings) warn(ctx, state, w);
        if (alerts.error) {
            if (fatal) throw ExtractorError(*alerts.error, true);
            warn(ctx, state, *alerts.error);
            break;
        }
        // Incomplete ytInitialData: retry (upstream issue #116).
        if (!dig(data, {"contents"}) &&
            !dig(data, {"currentVideoEndpoint"}) &&
            !dig(data, {"onResponseReceivedActions"})) {
            data = Value::object({});
            if (last) {
                std::string msg =
                    item_id + ": Incomplete yt initial data received";
                if (fatal) throw ExtractorError(msg, true);
                warn(ctx, state, msg);
            }
            continue;
        }
        break;
    }
    return {webpage, data};
}

Value youtube_extract_from_playlist(
    ExtractContext& ctx, YoutubeInitialState& state,
    const YoutubeInitialOptions& options, const std::string& item_id,
    const std::string& url, const Value& data, const Value& playlist,
    const Value& ytcfg) {
    std::string title = playlist.get_string("title");
    if (title.empty())
        if (const Value* t = dig(data, {"titleText", "simpleText"});
            t && t->is_string())
            title = t->as_string();
    std::string playlist_id = playlist.get_string("playlistId");
    if (playlist_id.empty()) playlist_id = item_id;
    std::string endpoint_url;
    if (const Value* u = dig(playlist, {"endpoint", "commandMetadata",
                                        "webCommandMetadata", "url"});
        u && u->is_string())
        endpoint_url = u->as_string();
    std::optional<std::string> playlist_url;
    if (!endpoint_url.empty()) playlist_url = urljoin(url, endpoint_url);
    // Known-unviewable mixes: MLCT or RLTD + 22 word chars.
    bool unviewable = playlist_id == "MLCT" ||
                      (playlist_id.size() == 26 &&
                       playlist_id.rfind("RLTD", 0) == 0 &&
                       playlist_id.find_first_not_of(
                           "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqr"
                           "stuvwxyz0123456789_-",
                           4) == std::string::npos);
    if (playlist_url && *playlist_url != url && !unviewable)
        return url_result(*playlist_url, "YoutubeTab", playlist_id,
                          title.empty() ? std::nullopt
                                        : std::optional<std::string>(title));

    // _extract_inline_playlist, bounded.
    std::vector<Value> entries;
    std::set<std::string> seen_ids;
    Value current = playlist;
    std::string last_id;
    int max_pages = std::max(1, std::min(options.max_inline_pages, 1000));
    for (int page = 1; page <= max_pages; ++page) {
        auto videos = youtube_playlist_entries(current);
        if (videos.empty()) break;
        std::vector<std::string> ids;
        for (const auto& v : videos) ids.push_back(v.get_string("id"));
        int start = youtube_inline_playlist_start(ids, last_id);
        size_t added = 0;
        for (size_t i = static_cast<size_t>(std::max(start, 0));
             i < videos.size(); ++i) {
            if (!ids[i].empty() && !seen_ids.insert(ids[i]).second)
                continue;
            entries.push_back(videos[i]);
            ++added;
        }
        if (!ids.empty()) last_id = ids.back();
        if (added == 0) break;  // repeated page: upstream would spin
        if (page == max_pages) {
            warn(ctx, state,
                 playlist_id +
                     ": inline playlist truncated at page cap (" +
                     std::to_string(max_pages) + " pages, " +
                     std::to_string(entries.size()) + " entries)");
            break;
        }
        Value query = youtube_inline_playlist_query(
            current, playlist_id, last_id,
            static_cast<long long>(videos.size()));
        auto response = call_api(
            ctx, state, options, "next", query,
            playlist_id + " page " + std::to_string(page + 1), ytcfg,
            "web", "Unable to download playlist page API JSON");
        if (!response) break;
        const Value* next_playlist = dig(
            *response, {"contents", "twoColumnWatchNextResults",
                        "playlist", "playlist"});
        if (!next_playlist || !next_playlist->is_object()) break;
        current = *next_playlist;
    }
    Value::Array arr;
    for (auto& e : entries) arr.push_back(std::move(e));
    return playlist_result(
        Value(std::move(arr)), playlist_id,
        title.empty() ? std::nullopt
                      : std::optional<std::string>(title));
}

}  // namespace ytdlp
