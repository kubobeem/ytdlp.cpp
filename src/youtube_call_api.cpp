// See youtube_call_api.hpp for the contract and the security
// boundaries. Upstream reference: _base.py _call_api /
// _extract_response (yt-dlp 2026.12.12).
#include "youtube_call_api.hpp"

#include <algorithm>
#include <cctype>
#include <chrono>

#include "utils_errors.hpp"
#include "utils_networking.hpp"

namespace ytdlp {
namespace {

std::string lower(std::string s) {
  for (char& c : s) c = static_cast<char>(std::tolower(
                          static_cast<unsigned char>(c)));
  return s;
}

// Bare host[:port] only: no scheme, userinfo, path, query or
// control characters can be smuggled through innertube_host.
bool valid_api_host(const std::string& host) {
  if (host.empty() || host.size() > 253) return false;
  std::string name = host;
  if (size_t colon = host.rfind(':'); colon != std::string::npos) {
    name = host.substr(0, colon);
    std::string port = host.substr(colon + 1);
    if (port.empty() || port.size() > 5) return false;
    long long p = 0;
    for (char c : port) {
      if (!std::isdigit(static_cast<unsigned char>(c))) return false;
      p = p * 10 + (c - '0');
    }
    if (p <= 0 || p > 65535) return false;
  }
  if (name.empty() || name.front() == '.' || name.back() == '.' ||
      name.front() == '-' || name.back() == '-')
    return false;
  bool prev_dot = false;
  for (char c : name) {
    unsigned char u = static_cast<unsigned char>(c);
    if (!(std::isalnum(u) || c == '-' || c == '.')) return false;
    if (c == '.' && prev_dot) return false;
    prev_dot = c == '.';
  }
  return true;
}

bool valid_endpoint(const std::string& ep) {
  if (ep.empty() || ep.size() > 128 || ep.front() == '/' ||
      ep.back() == '/')
    return false;
  if (ep.find("..") != std::string::npos) return false;
  for (char c : ep) {
    unsigned char u = static_cast<unsigned char>(c);
    if (!(std::isalnum(u) || c == '/' || c == '_' || c == '-' ||
          c == '.'))
      return false;
  }
  return true;
}

bool valid_api_key(const std::string& key) {
  if (key.empty() || key.size() > 256) return false;
  for (char c : key) {
    unsigned char u = static_cast<unsigned char>(c);
    if (!(std::isalnum(u) || c == '_' || c == '-')) return false;
  }
  return true;
}

bool is_credential_header(const std::string& name) {
  std::string n = lower(name);
  return n == "authorization" || n == "cookie" || n == "x-origin" ||
         n == "x-goog-pageid" || n == "x-goog-authuser";
}

std::optional<Value> fail(ExtractContext& ctx,
                          const YoutubeCallApiOptions& options,
                          const std::string& message) {
  if (options.fatal) throw ExtractorError(message, true);
  if (options.warn_on_failure && ctx.warn) ctx.warn(message);
  return std::nullopt;
}

long long wall_clock_seconds() {
  return std::chrono::duration_cast<std::chrono::seconds>(
             std::chrono::system_clock::now().time_since_epoch())
      .count();
}

}  // namespace

bool youtube_is_api_auth_host(const std::string& host) {
  std::string name = lower(host);
  if (size_t colon = name.rfind(':'); colon != std::string::npos)
    name.erase(colon);
  for (const char* domain :
       {"youtube.com", "youtube-nocookie.com", "youtubekids.com"}) {
    std::string d(domain);
    if (name == d) return true;
    if (name.size() > d.size() + 1 &&
        name.compare(name.size() - d.size(), d.size(), d) == 0 &&
        name[name.size() - d.size() - 1] == '.')
      return true;
  }
  return false;
}

std::optional<Value> youtube_call_api(
    ExtractContext& ctx, const YoutubeCallApiOptions& options) {
  if (!valid_endpoint(options.ep))
    return fail(ctx, options,
                options.errnote + ": invalid Innertube endpoint");
  std::string host = youtube_select_api_hostname(
      ctx.params, options.api_hostname,
      youtube_get_innertube_host(options.default_client));
  if (!valid_api_host(host))
    return fail(ctx, options,
                options.errnote + ": invalid Innertube host");
  const bool auth_host = youtube_is_api_auth_host(host);

  // Body: context first, query merged over it (upstream).
  Value body = Value::object({});
  Value context = options.context
                      ? *options.context
                      : youtube_extract_context(
                            options.ytcfg.value_or(Value::object({})),
                            youtube_preferred_lang(ctx.params)
                                .value_or("en"),
                            options.default_client);
  body.set("context", context);
  if (options.query.is_object())
    for (const auto& [k, v] : options.query.as_object())
      body.set(k, v);

  // Headers: generate_api_headers (client name/version,
  // origin, visitor id, UA, cookie auth) + content-type +
  // caller extras. SID cookies are only looked up for
  // YouTube hosts, scoped to the canonical origin upstream
  // reads them from (_youtube_cookies).
  YoutubeApiHeaderOptions header_options;
  header_options.params = ctx.params;
  header_options.ytcfg = options.ytcfg;
  header_options.delegated_session_id = options.delegated_session_id;
  header_options.user_session_id = options.user_session_id;
  header_options.session_index = options.session_index;
  header_options.visitor_data = options.visitor_data;
  header_options.api_hostname = host;
  header_options.default_client = options.default_client;
  header_options.timestamp =
      options.timestamp ? options.timestamp : wall_clock_seconds();
  if (auth_host && ctx.cookies_for_url) {
    try {
      header_options.sid_cookies =
          ctx.cookies_for_url("https://www.youtube.com");
    } catch (...) {
      header_options.sid_cookies.clear();
    }
  }
  std::map<std::string, std::string> headers =
      youtube_generate_api_headers(header_options);
  if (!auth_host) {
    // generate_api_headers derives X-Goog-PageId/AuthUser from
    // ytcfg even without cookies; those identify the account,
    // so they do not cross to a non-YouTube origin either.
    for (auto it = headers.begin(); it != headers.end();) {
      if (is_credential_header(it->first))
        it = headers.erase(it);
      else
        ++it;
    }
  }
  headers["Content-Type"] = "application/json";
  for (const auto& [k, v] : options.headers) {
    if (!auth_host && is_credential_header(k)) continue;
    if (!valid_http_header_value(v)) continue;
    headers[k] = v;
  }

  FetchRequest req;
  req.url = "https://" + host + "/youtubei/v1/" + options.ep;
  req.video_id = options.video_id;
  req.data = body.dump();
  req.headers = std::move(headers);
  req.query = {{"prettyPrint", "false"}};
  // youtube:innertube_key extractor-arg wins over the caller
  // key (upstream _configuration_arg order, casesense).
  std::optional<std::string> key = options.api_key;
  auto key_arg = configuration_arg(
      ctx.params, "innertube_key", "youtube",
      std::vector<std::string>{key.value_or("")}, true);
  if (!key_arg.empty() && !key_arg[0].empty()) key = key_arg[0];
  if (key && !key->empty()) {
    if (valid_api_key(*key)) {
      req.query["key"] = *key;
    } else if (ctx.warn) {
      ctx.warn("Ignoring invalid Innertube API key");
    }
  }
  if (options.max_bytes >= 0) req.max_bytes = options.max_bytes;

  if (options.budget && !options.budget->charge())
    return fail(ctx, options,
                options.errnote +
                    ": Innertube request budget exhausted");
  if (!ctx.fetch)
    return fail(ctx, options, options.errnote + ": no fetcher");
  std::optional<FetchResult> res;
  try {
    res = ctx.fetch(req);
  } catch (const ExtractorError&) {
    throw;
  } catch (...) {
    res = std::nullopt;
  }
  if (!res || res->failed)
    return fail(ctx, options, options.errnote);
  if (options.max_bytes >= 0 &&
      static_cast<long long>(res->content.size()) > options.max_bytes)
    return fail(ctx, options,
                options.errnote + ": API response over size cap");
  Value response;
  try {
    response = parse_json(res->content);
  } catch (...) {
    return fail(ctx, options, options.errnote);
  }
  if (!response.is_object())
    return fail(ctx, options, options.errnote);
  return response;
}

std::optional<Value> youtube_extract_response(
    ExtractContext& ctx, const YoutubeExtractResponseOptions& options) {
  long long retries = options.max_retries;
  if (retries < 0) {
    retries = 3;
    if (const Value* v = ctx.params.find("extractor_retries");
        v && v->is_number())
      retries = static_cast<long long>(v->as_number());
  }
  retries = std::clamp<long long>(retries, 0, 10);
  const bool raise_incomplete = !configuration_arg(
                                     ctx.params,
                                     "raise_incomplete_data", "youtube",
                                     std::nullopt, false)
                                     .empty();

  YoutubeCallApiOptions call = options.call;
  // _extract_response always calls _call_api fatal=True and
  // decides itself what is retryable / fatal.
  call.fatal = true;
  for (long long attempt = 0;; ++attempt) {
    std::optional<Value> response;
    try {
      response = youtube_call_api(ctx, call);
    } catch (const ExtractorError& e) {
      // Budget exhaustion is a hard stop, not a transient
      // network error: retrying would only re-refuse.
      bool budget_spent =
          call.budget && call.budget->exhausted() &&
          std::string(e.what()).find("budget exhausted") !=
              std::string::npos;
      if (!budget_spent && attempt < retries) continue;
      if (options.call.fatal) throw;
      if (options.call.warn_on_failure && ctx.warn) ctx.warn(e.what());
      return std::nullopt;
    }
    // Alerts: warnings always surface; an ERROR alert is
    // fatal unless it is the retryable 'unknown error'.
    auto alerts = youtube_extract_and_report_alerts(*response);
    if (ctx.warn)
      for (const auto& w : alerts.warnings) ctx.warn(w);
    if (alerts.error) {
      std::string msg = lower(*alerts.error);
      if (msg.find("unknown error") != std::string::npos &&
          attempt < retries)
        continue;
      if (options.call.fatal)
        throw ExtractorError(*alerts.error, true);
      if (ctx.warn) ctx.warn(*alerts.error);
      return std::nullopt;
    }
    if (!options.check_get_keys.empty()) {
      bool complete = false;
      for (const auto& path : options.check_get_keys) {
        const Value* p = &*response;
        for (const std::string& k : path) {
          if (!p) break;
          p = p->find(k);
        }
        if (p && p->truthy()) complete = true;
      }
      if (!complete) {
        if (attempt < retries) continue;
        const std::string message =
            "Incomplete data received from YouTube API";
        if (raise_incomplete || options.call.fatal)
          throw ExtractorError(message, true);
        if (ctx.warn) ctx.warn(message);
        return std::nullopt;
      }
    }
    return response;
  }
}
}  // namespace ytdlp
