// YouTube initial-fetch connection layer: port of the wiring
// around the already-ported pure helpers, i.e. upstream
// YoutubeIE.extract_id / IE_NAME, YoutubeBaseInfoExtractor
// _real_initialize / _request_webpage, YoutubeIE
// _download_initial_webpage / _download_initial_data /
// _initial_extract, and YoutubeTabBaseInfoExtractor
// _extract_webpage / _extract_from_playlist (incl. the bounded
// _extract_inline_playlist paging loop).
//
// All network access goes through ExtractContext::fetch (injected),
// so fixture tests serve canned pages and no real site is contacted.
// Deviations, all explicit:
// - ExtractContext carries no cookie jar, so _real_initialize's
//   PREF/SOCS mutations are returned in the state and sent as a
//   Cookie header on the initial webpage request (the only request
//   this layer makes that upstream would have sent them on); the
//   caller's cookie snapshot is injected via options. When no
//   snapshot is known, auth is treated as absent (matching the
//   existing no-auth YoutubeIE path) instead of guessing.
// - _initial_extract stops before _extract_player_responses
//   (player-client selection is a separate担当); it returns
//   webpage/ytcfg/initial_data/is_premium_subscriber. Callers that
//   only need the webpage (API-key fallback) pass
//   fetch_initial_data=false so no extra API request is spent.
// - The fetcher collapses HTTP status into nullopt, so retry
//   decisions cannot see upstream's 403/429 break-out; every fetch
//   failure is retried up to extractor_retries (default 3, hard cap
//   10 attempts' retries) and then reported, never silently.
// - Inline-playlist paging is capped (options.max_inline_pages,
//   default 100) with an explicit truncation warning; upstream is
//   unbounded. A repeated page signature also stops the loop.
#pragma once

#include <functional>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "extractor_base.hpp"

namespace ytdlp {

// IE_NAME equivalent: upstream class IE_NAME overrides for the
// YouTube extractors; anything else falls back to the common
// IE_NAME == ie_key rule.
std::string youtube_ie_name(const std::string& ie_key);

// YoutubeIE.extract_id: the 11-char id for a URL YoutubeIE is
// suitable for; throws ExtractorError("Invalid URL: ...")
// otherwise (upstream get_temp_id -> None -> raise).
std::string youtube_extract_id(const std::string& url);

struct YoutubeInitialOptions {
    // Injected youtube.com cookie snapshot (name -> value).
    // cookies_known=false means the caller has no jar access;
    // auth-dependent decisions then take the unauthenticated path.
    std::map<std::string, std::string> cookies;
    bool cookies_known = false;
    // _LOGIN_REQUIRED for this extractor (YoutubeIE: false).
    bool login_required = false;
    // Re-read cookies after each request for the _request_webpage
    // rotation check; empty = snapshot never changes.
    std::function<std::map<std::string, std::string>()> cookie_provider;
    // _extract_inline_playlist page cap (budget).
    int max_inline_pages = 100;
};

struct YoutubeInitialState {
    std::string ie_name = "youtube";
    std::string webpage_client = "web";
    bool initialized = false;
    bool passed_auth_cookies = false;
    bool authenticated = false;
    // PREF/SOCS mutations from _real_initialize, sent as Cookie
    // header on the initial webpage request.
    std::map<std::string, std::string> set_cookies;
    // Every warning this layer emitted (also sent to ctx.warn).
    std::vector<std::string> warnings;
    // Requests spent through youtube_request_webpage (budget).
    long long requests = 0;
};

// _real_initialize (base): _initialize_pref + _initialize_consent
// + _initialize_cookie_auth + _check_login_required, plus the
// _webpage_client selection (invalid value warns and falls back,
// upstream only_once). Throws ExtractorError when login is
// required but no auth cookies are present.
void youtube_real_initialize(ExtractContext& ctx,
                             YoutubeInitialState& state,
                             const YoutubeInitialOptions& options);

// _request_webpage: one fetch through ctx.fetch, with the
// cookie-rotation warning when auth cookies were passed at
// initialize time but are gone afterwards. Fatal failures throw
// ExtractorError(errnote); non-fatal warn and return nullopt.
std::optional<FetchResult> youtube_request_webpage(
    ExtractContext& ctx, YoutubeInitialState& state,
    const YoutubeInitialOptions& options, const FetchRequest& request,
    bool fatal = true,
    const std::string& errnote = "Unable to download webpage");

// _download_initial_webpage: nullopt when webpage_url is empty or
// player_skip contains "webpage" (no request spent). Otherwise
// GET with bpctr/has_verified (+pp from player_params extractor
// arg or the webpage client's PLAYER_PARAMS), the webpage
// client's User-Agent, and the initialize Cookie mutations;
// retried per extractor_retries (capped), non-fatal.
std::optional<std::string> youtube_download_initial_webpage(
    ExtractContext& ctx, YoutubeInitialState& state,
    const YoutubeInitialOptions& options,
    const std::string& webpage_url, const std::string& webpage_client,
    const std::string& video_id);

// _download_initial_data: embedded ytInitialData first (unless
// webpage_skip contains initial_data); incomplete embedded data
// (no contents) warns and falls through to the innertube `next`
// API (unless player_skip contains initial_data). API request
// carries context from webpage_ytcfg, checkok params, generated
// API headers, and the ytcfg INNERTUBE_API_KEY when present
// (runtime only, never logged). Non-fatal: nullopt on failure.
std::optional<Value> youtube_download_initial_data(
    ExtractContext& ctx, YoutubeInitialState& state,
    const YoutubeInitialOptions& options, const std::string& video_id,
    const std::optional<std::string>& webpage,
    const std::string& webpage_client, const Value& webpage_ytcfg);

struct YoutubeInitialExtract {
    std::optional<std::string> webpage;
    // extract_ytcfg(webpage), or the webpage client's default
    // ytcfg when the page carries none (upstream `or` fallback).
    Value webpage_ytcfg = Value::object({});
    std::optional<Value> initial_data;
    bool is_premium_subscriber = false;
};

// _initial_extract up to (not including) player responses.
// smuggled_data is accepted for signature parity; upstream only
// forwards it to _get_requested_clients, which is out of scope
// here. fetch_initial_data=false skips _download_initial_data
// entirely (bounded variant for webpage-only callers).
YoutubeInitialExtract youtube_initial_extract(
    ExtractContext& ctx, YoutubeInitialState& state,
    const YoutubeInitialOptions& options, const std::string& url,
    const Value& smuggled_data, const std::string& webpage_url,
    const std::string& webpage_client, const std::string& video_id,
    bool fetch_initial_data = true);

// YoutubeTabBaseInfoExtractor._extract_webpage: download +
// extract_yt_initial_data with retries on fetch failure and on
// incomplete initial data (no contents/currentVideoEndpoint/
// onResponseReceivedActions); fatal alerts honour `fatal`.
// Returns (webpage, data); data is {} when nothing usable arrived.
std::pair<std::optional<std::string>, Value> youtube_extract_webpage(
    ExtractContext& ctx, YoutubeInitialState& state,
    const YoutubeInitialOptions& options, const std::string& url,
    const std::string& item_id, bool fatal = true);

// YoutubeTabBaseInfoExtractor._extract_from_playlist: delegate to
// the playlist tab URL (url_result ie_key YoutubeTab) unless it
// is the same URL or a known-unviewable mix (MLCT / RLTD...), in
// which case inline entries are paged through the `next` API
// (bounded, see header) into a playlist_result.
Value youtube_extract_from_playlist(
    ExtractContext& ctx, YoutubeInitialState& state,
    const YoutubeInitialOptions& options, const std::string& item_id,
    const std::string& url, const Value& data, const Value& playlist,
    const Value& ytcfg);

}  // namespace ytdlp
