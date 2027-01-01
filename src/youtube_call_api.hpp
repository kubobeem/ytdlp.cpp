// YouTube Innertube connection layer: port of
// YoutubeBaseInfoExtractor._call_api / _extract_response
// (yt_dlp/extractor/youtube/_base.py, pinned 2026.12.12).
//
// The pure helpers (youtube_extract_context,
// youtube_generate_api_headers, youtube_select_api_hostname,
// SID authorization, alerts) already existed in youtube_base;
// this module is the single request path that wires them to
// ExtractContext::fetch, replacing the hand-rolled youtubei
// POSTs that used to live in the player / comments / search
// extractors (each with a different subset of the wiring:
// innertube_host / innertube_key extractor-args, visitor data,
// cookie-auth Authorization, alerts, error handling).
//
// Security boundaries (deliberate deviations from upstream,
// which relies on the HTTP layer):
// - The API hostname (extractor-arg innertube_host, caller
//   api_hostname, or the client table) must be a bare
//   host[:port]; anything carrying a scheme, path, userinfo or
//   control characters is refused before any fetch.
// - Cookie-derived auth (SAPISIDHASH Authorization, X-Origin,
//   X-Goog-PageId/AuthUser) is only generated when the host is
//   a YouTube host (youtube.com / youtube-nocookie.com /
//   youtubekids.com or a subdomain). An innertube_host pointing
//   elsewhere still gets the request (upstream behaviour), but
//   never the credentials, and caller-supplied
//   Authorization/Cookie/X-Origin extra headers are stripped
//   for such hosts. SID cookie values come from
//   ExtractContext::cookies_for_url scoped to
//   https://www.youtube.com, never from params.
// - Requests are budgeted: an optional caller-owned
//   YoutubeApiBudget is charged before the fetch and refuses
//   (fail-closed) once spent, and every response body is
//   capped (FetchRequest::max_bytes plus a post-check for
//   fetchers that ignore the cap).
// - Failure is explicit: fatal=true throws ExtractorError,
//   fatal=false warns and returns nullopt. Nothing silently
//   returns an empty object.
#pragma once
#include <map>
#include <optional>
#include <string>
#include <vector>
#include "extractor_base.hpp"
#include "youtube_base.hpp"
namespace ytdlp {

// Caller-owned request budget shared across one extraction
// (e.g. comment paging, notification pages). Charge happens
// before the fetch, so a refused request never reaches the
// network. max_requests < 0 means unbounded (not recommended;
// every in-tree caller passes a cap).
struct YoutubeApiBudget {
  long long max_requests = -1;
  long long used = 0;
  bool charge() {
    if (max_requests >= 0 && used >= max_requests) return false;
    ++used;
    return true;
  }
  bool exhausted() const {
    return max_requests >= 0 && used >= max_requests;
  }
};

struct YoutubeCallApiOptions {
  // Endpoint below /youtubei/v1/ ("player", "next", "search",
  // "browse", "notification/get_notification_menu", ...).
  std::string ep;
  // Request fields merged over {"context": ...} (upstream
  // data.update(query): a "context" key here wins).
  Value query = Value::object({});
  std::optional<std::string> video_id;  // item id for notes
  bool fatal = true;
  // When fatal=false the failure warns through ctx.warn,
  // unless the caller aggregates failures itself (player
  // client fallback, comment paging) and reports once.
  bool warn_on_failure = true;
  std::string errnote = "Unable to download API page";
  // Extra headers, merged last like upstream (subject to the
  // credential stripping above and CR/LF rejection).
  std::map<std::string, std::string> headers;
  // Explicit innertube context; when absent it is built with
  // youtube_extract_context(ytcfg, preferred lang,
  // default_client).
  std::optional<Value> context;
  std::optional<Value> ytcfg;
  // Caller api key; the youtube:innertube_key extractor-arg
  // wins over it (upstream order). Empty = keyless request.
  std::optional<std::string> api_key;
  std::optional<std::string> api_hostname;
  std::string default_client = "web";
  std::optional<std::string> visitor_data;
  std::optional<std::string> delegated_session_id;
  std::optional<std::string> user_session_id;
  std::optional<long long> session_index;
  // Response body cap in bytes (transfer + retained).
  long long max_bytes = 32LL << 20;
  YoutubeApiBudget* budget = nullptr;
  // Injected clock for the SAPISIDHASH timestamp (unix
  // seconds); 0 = wall clock. Tests pin it.
  long long timestamp = 0;
};

// True for youtube.com / youtube-nocookie.com /
// youtubekids.com and their subdomains (case-insensitive, an
// optional :port is ignored). This is the only set of hosts
// that may receive cookie-derived auth headers.
bool youtube_is_api_auth_host(const std::string& host);

// _call_api: one Innertube POST, parsed JSON object out.
// Throws ExtractorError when fatal and the request fails,
// is refused (bad host/endpoint, budget spent), or the body
// is not a JSON object; warns and returns nullopt otherwise.
std::optional<Value> youtube_call_api(ExtractContext& ctx,
                                      const YoutubeCallApiOptions& options);

struct YoutubeExtractResponseOptions {
  YoutubeCallApiOptions call;
  // _extract_response check_get_keys: alternative key paths,
  // at least one of which must be present and truthy, else
  // the data is "incomplete" and the request is retried
  // (bounded) before giving up. Empty = no completeness
  // check.
  std::vector<std::vector<std::string>> check_get_keys;
  // Retry bound for fetch failures and 'unknown error'
  // alerts (upstream RetryManager over extractor_retries;
  // -1 = read params extractor_retries, default 3, clamped
  // to [0, 10]). No sleeping here: request pacing belongs to
  // the fetcher (--sleep-requests), unlike upstream's
  // RetryManager sleep.
  long long max_retries = -1;
};

// _extract_response: _call_api plus alert reporting
// (warnings to ctx.warn, ERROR alerts fatal unless the
// message is the retryable 'unknown error') and the
// incomplete-data retry. Returns nullopt only when
// call.fatal is false or incomplete data persists without
// youtube:raise_incomplete_data; both warn explicitly.
std::optional<Value> youtube_extract_response(
    ExtractContext& ctx, const YoutubeExtractResponseOptions& options);
}  // namespace ytdlp
