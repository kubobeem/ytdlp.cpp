// Port of yt_dlp/utils/networking.py (303 lines).
// Only the pure helpers are ported. The RequestHandler / networking
// backends live in yt_dlp/networking/ (core) and are NOT ported.
// Differences from Python (deliberate):
//  - HTTPHeaderDict keeps insertion order (Python dict order) via an
//    ordered vector; sensitive() returns the original-case pairs.
//    title() is ASCII-only (Python's str.title() is Unicode-aware).
//    Values are stored as raw bytes; Python decodes bytes values as
//    latin-1 and strips Unicode whitespace, here strip() is ASCII.
//  - std_headers is a function returning a fresh dict each call (Python
//    builds it once at import, so the random User-Agent is fixed per
//    process; here it is fresh per call).
//  - clean_proxies(): _parse_proxy() is reimplemented for the scheme
//    only (user/password/hostport are discarded). proxy_bypass() for
//    system settings (macOS/Windows) always returns False on Linux.
//  - select_proxy(): proxies['no'] == None raises AttributeError in
//    Python; here it throws std::invalid_argument. An invalid port in
//    the URL raises ValueError in Python (.port); here invalid_argument.
//  - normalize_url(): urlsplit/urlparse/urlunsplit are reimplemented.
//    IDNA encoding is punycode (RFC 3492) with ASCII-only case folding
//    and no NFKC normalization (Python uses IDNA 2003 nameprep, which
//    also does NFKC + full case folding). Pure-ASCII labels are kept
//    verbatim, exactly like Python's ToASCII fast path. urlsplit's
//    invalid-IPv6 check and _checknetloc (NFKC) are not implemented.
//  - random_user_agent() uses std::mt19937 seeded from random_device.
#pragma once

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace ytdlp {

// ---- HTTPHeaderDict (case-insensitive, keeps original casing) ----
class HTTPHeaderDict {
public:
    HTTPHeaderDict() = default;
    explicit HTTPHeaderDict(const std::vector<std::pair<std::string, std::string>>& items);
    explicit HTTPHeaderDict(const std::map<std::string, std::string>& items);

    // Original-case mapping, in insertion order.
    std::vector<std::pair<std::string, std::string>> sensitive() const;
    // Canonical (title-cased) items, in insertion order.
    const std::vector<std::pair<std::string, std::string>>& items() const { return entries_; }

    bool contains(const std::string& key) const;
    std::optional<std::string> get(const std::string& key) const;
    std::string get(const std::string& key, const std::string& default_value) const;
    std::string operator[](const std::string& key) const;  // throws out_of_range
    void set(const std::string& key, const std::string& value);
    void erase(const std::string& key);  // throws out_of_range
    std::optional<std::string> pop(const std::string& key);  // nullopt if missing
    std::string pop(const std::string& key, const std::string& default_value);
    std::pair<std::string, std::string> popitem();  // throws out_of_range if empty
    std::string setdefault(const std::string& key, const std::string& default_value = "");
    void clear();
    HTTPHeaderDict copy() const;
    bool empty() const { return entries_.empty(); }
    size_t size() const { return entries_.size(); }

    void update(const HTTPHeaderDict& other);
    void update(const std::map<std::string, std::string>& other);
    void update(const std::vector<std::pair<std::string, std::string>>& items);

    HTTPHeaderDict operator|(const HTTPHeaderDict& other) const;
    HTTPHeaderDict operator|(const std::map<std::string, std::string>& other) const;
    HTTPHeaderDict& operator|=(const HTTPHeaderDict& other);
    HTTPHeaderDict& operator|=(const std::map<std::string, std::string>& other);

    static std::string title_case(const std::string& key);

private:
    // entries_: canonical key -> value, insertion order.
    // original_keys_: canonical key -> first-seen original spelling.
    std::vector<std::pair<std::string, std::string>> entries_;
    std::vector<std::pair<std::string, std::string>> original_keys_;

    int find(const std::string& canonical) const;
};

HTTPHeaderDict operator|(const std::map<std::string, std::string>& lhs,
                         const HTTPHeaderDict& rhs);

std::string random_user_agent();
HTTPHeaderDict std_headers();

// proxies: key -> url, nullopt means None ('__noproxy__' / no proxy).
using Proxies = std::map<std::string, std::optional<std::string>>;
// urllib.request.getproxies_environment() over an explicit env list
// (fixture-testable; no getenv). Two passes so lowercase *_proxy
// wins over uppercase, a lowercase empty value removes the entry,
// and REQUEST_METHOD (CGI, CVE-2016-1000110) drops non-lowercase
// http_proxy. Any <scheme>_proxy is kept (http/https/all/no/ftp/...).
std::vector<std::pair<std::string, std::string>> current_environment();
Proxies getproxies_from_environment(
    const std::vector<std::pair<std::string, std::string>>& env);
// YoutubeDL.proxies: explicit --proxy (empty -> '__noproxy__') as
// {'all': ...}, else environment + http->https compat fallback.
Proxies resolve_proxies(
    const std::optional<std::string>& param_proxy,
    const std::vector<std::pair<std::string, std::string>>& env);
// scheme://user:pass@host -> scheme://user:***@host; also the
// scheme-less user:pass@host form. For logs/errors only.
std::string redact_proxy_url(const std::string& proxy);
void clean_proxies(std::map<std::string, std::optional<std::string>>& proxies,
                   HTTPHeaderDict& headers);
void clean_headers(HTTPHeaderDict& headers);

// urllib.parse.urlparse / urlunsplit equivalent (implemented in
// utils_networking.cpp; shared with utils_url).
struct ParsedUrl {
    std::string scheme, netloc, path, params, query, fragment;
};

// Authority parsing shared by the cookie jar and the HTTP fetcher, so
// the two can never disagree about which host a URL names. The
// authority ends at the first '/', '?' or '#' (a '?'/'#' before any
// '/' starts the query/fragment, it is not part of the host: in
// "https://evil.example?@victim.example/" the host is evil.example).
// valid=false when there is no "://" (or leading "//"), the scheme is
// not a token, the host is empty or contains whitespace/control/'@'/
// '?'/'#'/'\\' or other non-host characters, or the port is not a
// number in range. Callers must not send or accept cookies for, or
// fetch, a URL whose authority does not parse.
struct UrlAuthority {
    bool valid = false;
    std::string scheme;  // lowercased; "http" for protocol-relative
    std::string host;    // lowercased, no port/userinfo, [] kept for IPv6
    std::string path;    // always starts with '/'
    long port = -1;      // explicit port, else the scheme default, else -1
};
UrlAuthority parse_url_authority(const std::string& url);
// http/https URL with a parseable authority and no control characters
// anywhere (a CR/LF in a redirect target is header smuggling).
bool is_http_or_https_url(const std::string& url);

// RFC 9110 header field validation, shared by the in-process fetcher
// and the external downloaders: token names, and values without
// CR/LF/NUL (which would smuggle a second header).
bool valid_http_header_name(const std::string& name);
bool valid_http_header_value(const std::string& value);
bool valid_http_headers(const std::map<std::string, std::string>& headers);
// Hop-by-hop / message-framing headers (Host, Content-Length,
// Transfer-Encoding, Connection, TE, Trailer, Upgrade,
// Proxy-Connection, Expect, Proxy-Authorization, Keep-Alive):
// these describe one transport hop, never the resource, so a
// caller/extractor-supplied copy must not be forwarded -- a
// foreign Host misroutes the request (cookie scope stays with
// the URL host), a wrong Content-Length desyncs keep-alive
// framing (request smuggling), and Proxy-Authorization belongs
// to the proxy hop only. Case-insensitive.
bool is_hop_by_hop_header_name(const std::string& name);
ParsedUrl url_parse(const std::string& raw_url);
std::string url_unparse(const ParsedUrl& p);
// IDNA (ToASCII) encoding of a whole netloc, as in normalize_url.
std::string idna_encode_netloc(const std::string& netloc);

std::string remove_dot_segments(const std::string& path);
std::string escape_rfc3986(const std::string& s);
std::string normalize_url(const std::string& url);

// Unified proxy selector. Returns nullopt when no proxy applies.
std::optional<std::string> select_proxy(
    const std::string& url,
    const std::map<std::string, std::optional<std::string>>& proxies);

// Sensitive-header判定の唯一の実装 (in-process fetcher の
// リダイレクト、fragment の越境、external downloader の
// redirect/argv/session 振り分け、urllib_redirect_request で共有).
// Allowlist方式: 安全と分かるヘッダ以外はすべて敏感扱いにする.
// Authorization / Cookie / X-Api-Key / X-Radiko-AuthToken のような
// 資格情報はもちろん、未知のカスタムヘッダ (CDN認証に使われがち)
// も越境・リダイレクト追随・argv露出の対象から外す.
// Referer は CDN の hotlink 判定に必須なことが多く通すが、
// path/query の token を越境先へ漏らさないよう、異オリジンでは
// referer_for_target / referer_origin_only で origin 形に落とす.
// 一方 Origin /
// X-Forwarded-* / X-Real-IP / Via は送信元を名乗るヘッダで、
// 越境先へそのまま渡す理由がないため敏感扱いにする.
// Sec-Fetch-* / Sec-Ch-Ua* も前方一致では通さない:
// Sec-Fetch-Token のような資格情報っぽい名前が素通りするため、
// ブラウザが実際に付ける名前だけを完全一致で列挙する.
bool is_sensitive_http_header_name(const std::string& name);

// Referer is "safe" for hotlink checks, but its path/query may
// carry a token: resending it verbatim cross-origin leaks that
// token to the other origin. When the Referer's origin differs
// from the target URL's origin, reduce it to origin form
// ("https://host[:port]/"); same-origin it passes unchanged.
// An unparseable or non-http(s) Referer is dropped (nullopt).
std::optional<std::string> referer_for_target(const std::string& referer,
                                              const std::string& target_url);
// Origin-only form regardless of target (for tools that resend
// -headers on every redirect/segment request, where even a
// same-origin Referer would cross origins on a redirect).
std::optional<std::string> referer_origin_only(const std::string& referer);
bool is_referer_header_name(const std::string& name);

// Sub-request header scoping shared by the fragment downloader
// and the CLI (HLS variant/key/init/segment, fragments,
// sidecars): headers scoped to base_url keep sensitive entries
// only when target_url is the same origin (scheme+host+port);
// cross-origin, sensitive headers drop and Referer shrinks to
// origin form.  An empty/unparseable base proves nothing about
// the origin, so it strips too (fail-closed).
std::map<std::string, std::string> strip_sensitive_headers_cross_origin(
    const std::map<std::string, std::string>& headers,
    const std::string& base_url, const std::string& target_url);

// Cross-origin redirect check (legacy UrllibRH only).
bool should_strip_sensitive_headers(const std::string& old_url, const std::string& new_url);

// https -> http redirect (any host): headers and explicit
// cookies are already stripped/bound by origin, but a POST
// body resent on 307/308 would cross in cleartext.
bool is_https_downgrade(const std::string& old_url,
                        const std::string& new_url);

// Fail-closed bounds for the in-process fetcher's redirect /
// retry loops. The defaults are 10 redirects / 3 attempts and
// no CLI option raises them; a programmatic huge value must
// not turn a redirect loop or a 500 loop into an unbounded
// transfer (each hop/attempt body is charged, but an empty
// body charges 0 and would loop on count alone).
long clamp_max_redirects(long value);   // [0, 30]
int clamp_http_retries(int value);      // [1, 10]

// Exposed for tests: urllib.request.proxy_bypass_environment equivalent.
// hostport is "hostname[:port]"; no_proxy is the comma-separated list.
bool proxy_bypass_environment(const std::string& hostport, const std::string& no_proxy);
// Exposed for tests: scheme part of urllib.request._parse_proxy.
// Returns nullopt when the proxy has no scheme; throws std::invalid_argument
// for a "proxy URL with no authority" (e.g. "http:/x").
std::optional<std::string> parse_proxy_scheme(const std::string& proxy);

}  // namespace ytdlp
