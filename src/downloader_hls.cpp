// Port of yt_dlp/downloader/hls.py (HlsFD).
#include "downloader_hls.hpp"
#include "cookies.hpp"  // base64_decode_bytes

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <string_view>

#include "downloader_external.hpp"
#include "manifest_budget.hpp"
#include "downloader_registry.hpp"
#include "utils_str.hpp"
#include "utils_url.hpp"
#include "webvtt.hpp"

namespace ytdlp {
namespace {

// Manifest lines are visited as trimmed views into the manifest
// text.  The previous split-into-vector<string> plus a trimming
// copy per line allocated twice per line in every pass
// (can_download, has_drm, count_fragments, build_fragments each
// re-split the whole manifest), so a 200k-fragment playlist paid
// millions of allocations before any fragment was built.  The
// callback returns false to stop early.
std::string_view trim_view(std::string_view s) {
    size_t a = 0;
    while (a < s.size() && std::isspace((unsigned char)s[a])) ++a;
    size_t b = s.size();
    while (b > a && std::isspace((unsigned char)s[b - 1])) --b;
    return s.substr(a, b - a);
}

template <typename Fn>
void for_each_trimmed_line(const std::string& s, Fn&& fn) {
    size_t start = 0;
    while (start <= s.size()) {
        size_t pos = s.find('\n', start);
        std::string_view raw(
            s.data() + start,
            (pos == std::string::npos ? s.size() : pos) - start);
        if (!fn(trim_view(raw))) return;
        if (pos == std::string::npos) break;
        start = pos + 1;
    }
}

bool starts_with_local(std::string_view s, std::string_view p) {
    return s.size() >= p.size() && s.compare(0, p.size(), p) == 0;
}

bool ends_with_local(std::string_view s, std::string_view p) {
    return s.size() >= p.size() &&
           s.compare(s.size() - p.size(), p.size(), p) == 0;
}

std::vector<std::string> split_char_local2(const std::string& s, char c) {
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

// binascii.unhexlify (Python raises binascii.Error on bad input).
std::vector<uint8_t> unhexlify_local(const std::string& hex) {
    if (hex.size() % 2 != 0) throw std::invalid_argument("unhexlify: odd-length string");
    std::vector<uint8_t> out;
    auto nibble = [](char c) -> int {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        throw std::invalid_argument("unhexlify: non-hex character");
    };
    for (size_t i = 0; i < hex.size(); i += 2) {
        out.push_back((uint8_t)(nibble(hex[i]) * 16 + nibble(hex[i + 1])));
    }
    return out;
}

std::string bytes_to_string_local(const std::vector<uint8_t>& b) {
    return std::string(b.begin(), b.end());
}

std::string remove_start_local(const std::string& s, const std::string& prefix) {
    return starts_with_local(s, prefix) ? s.substr(prefix.size()) : s;
}

// urllib.parse.parse_qs on a bare query string.
std::map<std::string, std::vector<std::string>> parse_query_string_local(const std::string& qs) {
    std::map<std::string, std::vector<std::string>> out;
    for (const auto& field : split_char_local2(qs, '&')) {
        if (field.empty()) continue;
        size_t eq = field.find('=');
        std::string name = url_unquote_plus(eq == std::string::npos ? field : field.substr(0, eq));
        std::string value = eq == std::string::npos ? "" : url_unquote_plus(field.substr(eq + 1));
        out[name].push_back(value);
    }
    return out;
}

std::string urljoin_or(const std::string& base, const std::string& path) {
    auto u = urljoin(base, path);
    return u ? *u : path;
}

// True when `line` is exactly `tag` or `tag:value`.  Plain prefix
// matching also matched e.g. #EXT-X-DISCONTINUITY-SEQUENCE for
// #EXT-X-DISCONTINUITY and #EXT-X-KEYFOO for #EXT-X-KEY.
bool is_tag(std::string_view line, std::string_view tag) {
    return line == tag ||
           (line.size() > tag.size() && line.compare(0, tag.size(), tag) == 0 &&
            line[tag.size()] == ':');
}

// Value after "tag:" ("" when the line is the bare tag).  Callers
// must have checked is_tag(); never throws like substr() past end.
std::string_view tag_value(std::string_view line, std::string_view tag) {
    if (line.size() <= tag.size()) return "";
    return line.substr(tag.size() + 1);
}

// Strict non-negative integer: whole string (after trim), digits
// only, no sign, bounded.  Replaces std::stoll, which threw
// std::invalid_argument/out_of_range on manifest-controlled input
// and silently accepted prefixes ("12abc" -> 12, "-5" -> -5).
bool parse_nonneg_ll(std::string_view s, long long& out,
                     long long max_value = (long long)4e18) {
    std::string_view t = trim_view(s);
    if (t.empty() || t.size() > 19) return false;
    for (char c : t) {
        if (c < '0' || c > '9') return false;
    }
    long long v = 0;
    auto res = std::from_chars(t.data(), t.data() + t.size(), v);
    if (res.ec != std::errc() || res.ptr != t.data() + t.size()) return false;
    if (v < 0 || v > max_value) return false;
    out = v;
    return true;
}

// "length[@start]" byte-range spec with overflow-checked end.
bool parse_byte_range_spec(std::string_view spec, long long default_start,
                           std::pair<long long, long long>& out) {
    std::string_view t = trim_view(spec);
    size_t at = t.find('@');
    if (at != std::string_view::npos &&
        t.find('@', at + 1) != std::string_view::npos)
        return false;
    long long length = 0;
    if (!parse_nonneg_ll(t.substr(0, at), length) || length == 0) return false;
    long long start = default_start;
    if (at != std::string_view::npos &&
        !parse_nonneg_ll(t.substr(at + 1), start))
        return false;
    if (start < 0 || length > std::numeric_limits<long long>::max() - start) return false;
    out = {start, start + length};
    return true;
}

// Linear, quote-aware attribute scanner for one tag line
// (NAME=value,NAME="quoted value",...).  Replaces regex search over
// the whole manifest, which was quadratic on a long line full of
// #EXT-X-KEY: prefixes (ReDoS) and matched tag-like text inside
// segment URLs / comments / other attributes' quoted values.
// Every attribute occurrence, in order, as views (no allocation
// on key-rotating playlists).  Duplicate attributes are invalid
// HLS, but a last-wins map let a duplicated URI="skd://..." /
// KEYFORMAT / METHOD hide behind a benign second value in
// has_drm()/can_download() (upstream's regex sees the first
// occurrence); the key judgment below therefore inspects all
// occurrences and fails closed on any bad one.  The callback
// returns false to stop early.
template <typename Fn>
void for_each_tag_attr(std::string_view attrs, Fn&& fn) {
    size_t i = 0;
    while (i < attrs.size()) {
        while (i < attrs.size() && (attrs[i] == ',' || attrs[i] == ' ' || attrs[i] == '\t')) ++i;
        size_t name_start = i;
        while (i < attrs.size() && attrs[i] != '=' && attrs[i] != ',') ++i;
        if (i >= attrs.size() || attrs[i] != '=') break;
        std::string_view attr_name =
            trim_view(attrs.substr(name_start, i - name_start));
        ++i;  // '='
        std::string_view value;
        if (i < attrs.size() && attrs[i] == '"') {
            ++i;
            size_t value_start = i;
            while (i < attrs.size() && attrs[i] != '"') ++i;
            value = attrs.substr(value_start, i - value_start);
            if (i < attrs.size()) ++i;  // closing quote
        } else {
            size_t value_start = i;
            while (i < attrs.size() && attrs[i] != ',') ++i;
            value = trim_view(attrs.substr(value_start, i - value_start));
        }
        if (!attr_name.empty() && !fn(attr_name, value)) return;
    }
}

std::string lower_local(std::string_view s) {
    std::string out(s);
    for (char& c : out) c = (char)std::tolower((unsigned char)c);
    return out;
}

// Segment/key URLs from a manifest may only be http(s): file://,
// ftp://, data:, javascript: etc. must never reach the opener.
// Requires "://" plus a non-empty host and no whitespace/control
// characters (which could smuggle a second request line / path).
bool is_http_url(const std::string& url) {
    if (url.empty() || url.size() > 16384) return false;
    for (unsigned char c : url) {
        if (c <= ' ' || c == 0x7f) return false;
    }
    // Shared authority parsing with the fetcher/cookie jar.
    return is_http_or_https_url(url);
}

// Per-manifest relative-URL joiner.  urljoin() re-parses the base
// (and the segment path) and rebuilds the result through several
// intermediate strings for every fragment, and is_http_url() then
// re-parses the authority of the result -- roughly twenty
// allocations per fragment, all for a prefix that never changes.
// For the common shape (http(s) base, plain relative segment name)
// the joined URL is exactly prefix + segment, so the prefix and
// the extra-query suffix are computed and validated once here and
// each fragment is one concatenation.  Anything the fast path
// cannot prove identical to urljoin()+update_url_query() (scheme
// or authority in the segment, absolute path, dot segments,
// doubled slashes, ';' params, '#' fragment, tab/CR that urlparse
// strips, a query to merge extra params into, ...) falls back to
// the original code path unchanged.
struct FastJoin {
    bool ok = false;
    // prefix + "x" passed is_http_url(): scheme/authority/dir are
    // valid and contain no space/control, so a fast-joined URL
    // whose segment also has none is valid iff within the length
    // cap is_http_url() enforces.
    bool prefix_valid = false;
    std::string prefix;        // scheme://netloc + base directory
    std::string query_suffix;  // "?k=v&..." or "" (extra query)
    bool has_extra_query = false;
    std::string scheme;  // base scheme when http/https (for // refs)
};

FastJoin make_fast_join(
    const std::string& man_url,
    const std::map<std::string, std::vector<std::string>>& extra_query) {
    FastJoin fj;
    fj.has_extra_query = !extra_query.empty();
    if (fj.has_extra_query) {
        // update_url_query() on a URL with no query of its own:
        // the extra params in map order, empty value lists erase
        // (a no-op here).  Precompute the encoded suffix once
        // instead of re-parsing/re-encoding per fragment.
        QueryParams q;
        for (const auto& kv : extra_query) {
            if (!kv.second.empty()) q.set(kv.first, kv.second);
        }
        std::string encoded = urlencode_query(q);
        if (!encoded.empty()) fj.query_suffix = "?" + encoded;
    }
    ParsedUrl b = url_parse(man_url);
    if (b.scheme == "http" || b.scheme == "https") fj.scheme = b.scheme;
    // urlparse strips \t\r\n anywhere in the base; a base carrying
    // them does not join by plain prefix concatenation.
    if (man_url.find_first_of("\t\r\n") != std::string::npos) return fj;
    if (fj.scheme.empty() || b.netloc.empty()) return fj;
    std::string dir;
    size_t slash = b.path.rfind('/');
    if (slash == std::string::npos)
        dir = "/";
    else
        dir = b.path.substr(0, slash + 1);
    // urljoin collapses "//" and removes dot segments in the
    // merged path; a clean directory makes both identities.
    if (dir.find("//") != std::string::npos ||
        dir.find("/.") != std::string::npos)
        return fj;
    fj.prefix = b.scheme + "://" + b.netloc + dir;
    fj.prefix_valid = is_http_url(fj.prefix + "x");
    fj.ok = true;
    return fj;
}

// Try the fast join for one segment/key/map reference.  Returns
// false when the caller must use the general urljoin path.  On
// success `out` is the joined URL (extra query applied) and
// `known_valid` says is_http_url(out) is already proven.
bool fast_join(const FastJoin& fj, std::string_view ref, std::string& out,
               bool& known_valid) {
    known_valid = false;
    if (ref.empty()) return false;
    // Absolute http(s) reference: urljoin returns it verbatim
    // (scheme_slashes branch, no urlparse), so only the
    // is_http_url check remains.  Protocol-relative: urljoin
    // prepends the base scheme.  Extra-query merging still goes
    // through the general path.
    if (!fj.has_extra_query) {
        auto starts_ci = [](std::string_view t, const char* p) {
            size_t n = std::char_traits<char>::length(p);
            if (t.size() < n) return false;
            for (size_t i = 0; i < n; ++i)
                if (std::tolower((unsigned char)t[i]) != p[i]) return false;
            return true;
        };
        if (starts_ci(ref, "http://") || starts_ci(ref, "https://")) {
            out = std::string(ref);
            return true;
        }
        if (!fj.scheme.empty() && starts_with_local(ref, "//")) {
            out = fj.scheme + ":" + std::string(ref);
            return true;
        }
    }
    if (!fj.ok || ref[0] == '/') return false;
    if (ref == "." || ref == ".." || starts_with_local(ref, "./") ||
        starts_with_local(ref, "../"))
        return false;
    bool seen_slash = false;
    bool seen_query = false;
    for (size_t i = 0; i < ref.size(); ++i) {
        unsigned char c = (unsigned char)ref[i];
        // Space/control: urljoin keeps most, is_http_url rejects;
        // tab/CR are stripped by urlparse and could become valid.
        // Either way the general path decides.
        if (c <= ' ' || c == 0x7f) return false;
        if (c == ';' || c == '#') return false;  // params / fragment
        if (c == ':') {
            // A ':' before any '/' is a scheme to urlparse's
            // split_type -- even after a '?' ("seg.ts?a=b:c"
            // parses with scheme "seg.ts?a=b" and urljoin returns
            // it as-is).  After a '/' it is ordinary path text.
            if (!seen_slash) return false;
        } else if (c == '/') {
            seen_slash = true;
            // "//" collapses and "/." starts a dot segment in
            // urljoin's merged path.
            if (i + 1 < ref.size() && (ref[i + 1] == '/' || ref[i + 1] == '.'))
                return false;
        } else if (c == '?') {
            if (i == 0) return false;  // query-only reference
            seen_query = true;
        }
    }
    // A query of its own plus extra params to merge needs
    // update_url_query()'s parse/merge/re-encode.
    if (seen_query && fj.has_extra_query) return false;
    std::string_view body = ref;
    // urljoin/url_unparse drops an empty query ("seg.ts?").
    if (body.back() == '?') body.remove_suffix(1);
    out.clear();
    out.reserve(fj.prefix.size() + body.size() + fj.query_suffix.size());
    out += fj.prefix;
    out += body;
    if (!seen_query) out += fj.query_suffix;
    known_valid = fj.prefix_valid && out.size() <= 16384;
    return true;
}

// double (from JSON state) -> long long clamped to [lo, hi], no UB
// on NaN/inf/huge values.
long long clamp_ll_from_double(double v, long long lo, long long hi) {
    if (!std::isfinite(v)) return lo;
    if (v <= (double)lo) return lo;
    if (v >= (double)hi) return hi;
    return (long long)v;
}

bool is_ad_fragment_start(std::string_view s) {
    return (starts_with_local(s, "#ANVATO-SEGMENT-INFO") &&
            s.find("type=ad") != std::string_view::npos) ||
           (starts_with_local(s, "#UPLYNK-SEGMENT") && ends_with_local(s, ",ad"));
}

bool is_ad_fragment_end(std::string_view s) {
    return (starts_with_local(s, "#ANVATO-SEGMENT-INFO") &&
            s.find("type=master") != std::string_view::npos) ||
           (starts_with_local(s, "#UPLYNK-SEGMENT") &&
            ends_with_local(s, ",segment"));
}

// re.search(r'(?m)#EXT-X-MEDIA-SEQUENCE:(?!0$)', s): a media-sequence
// line whose value is not exactly "0".
bool has_live_media_sequence(const std::string& s) {
    bool found = false;
    for_each_trimmed_line(s, [&](std::string_view line) {
        if (is_tag(line, "#EXT-X-MEDIA-SEQUENCE") &&
            trim_view(tag_value(line, "#EXT-X-MEDIA-SEQUENCE")) != "0") {
            found = true;
            return false;
        }
        return true;
    });
    return found;
}

Value fragments_to_value(const std::vector<Fragment>& fragments) {
    Value::Array arr;
    arr.reserve(fragments.size());
    for (const auto& f : fragments) {
        Value::Object obj;
        obj.emplace_back("frag_index", Value((double)f.frag_index));
        obj.emplace_back("url", Value(f.url));
        obj.emplace_back("decrypt_info", f.decrypt_info);
        if (f.byte_range) {
            Value::Object br;
            br.emplace_back("start", Value((double)f.byte_range->first));
            br.emplace_back("end", Value((double)f.byte_range->second));
            obj.emplace_back("byte_range", Value(br));
        } else {
            obj.emplace_back("byte_range", Value(Value::Object{}));
        }
        obj.emplace_back("media_sequence", Value((double)f.media_sequence));
        arr.push_back(Value(obj));
    }
    return Value(arr);
}

}  // namespace

HlsFD::HlsFD(YdlHooks hooks, Value params, UrlOpener urlopen, ProcessRunner runner,
             std::shared_ptr<YoutubeDLCookieJar> cookiejar)
    : FragmentFD(std::move(hooks), std::move(params), std::move(urlopen)),
      runner_(runner ? std::move(runner) : default_process_runner()),
      cookiejar_(std::move(cookiejar)) {}

namespace {

// DRM markers in one #EXT-X-KEY / #EXT-X-SESSION-KEY attribute set.
bool key_attrs_have_drm(std::string_view attrs) {
    bool drm = false;
    for_each_tag_attr(attrs, [&](std::string_view name,
                                 std::string_view value) {
        if ((name == "URI" &&
             lower_local(value.substr(0, 6)) == "skd://") ||
            (name == "KEYFORMAT" &&
             (value == "com.apple.streamingkeydelivery" ||
              value == "com.microsoft.playready"))) {
            drm = true;
            return false;
        }
        return true;
    });
    return drm;
}

}  // namespace

bool HlsFD::has_drm(const std::string& manifest) {
    // Line-based exact-tag/attribute matching instead of a regex
    // over the whole manifest: linear time (no ReDoS on a long line
    // of #EXT-X-KEY: prefixes) and no false positives from tag-like
    // text in segment URLs, comments, or quoted attribute values.
    bool found = false;
    for_each_trimmed_line(manifest, [&](std::string_view line) {
        if (is_tag(line, "#EXT-X-FAXS-CM")) {
            found = true;
            return false;
        }
        const char* tag = nullptr;
        if (is_tag(line, "#EXT-X-KEY")) tag = "#EXT-X-KEY";
        else if (is_tag(line, "#EXT-X-SESSION-KEY")) tag = "#EXT-X-SESSION-KEY";
        else return true;
        if (key_attrs_have_drm(tag_value(line, tag))) {
            found = true;
            return false;
        }
        return true;
    });
    return found;
}

bool HlsFD::can_download(const std::string& manifest, const Value& info_dict,
                         bool allow_unplayable_formats) {
    if (info_dict.get_bool("is_live", false)) return false;
    if (allow_unplayable_formats) return true;
    // One pass for the METHOD/KEYFORMAT judgment and the DRM
    // check (this used to scan the manifest once for METHOD and
    // then again inside has_drm(), each time re-splitting it into
    // copied lines).  Exact METHOD match (the old prefix check
    // let AES-1280 / NONEXYZ through, which then was not
    // decrypted at all), in any attribute position, line-based
    // like has_drm().  Every METHOD occurrence must be
    // downloadable (a duplicated bad METHOD must not hide behind
    // a benign one, in either order), and a KEYFORMAT other than
    // the default "identity" means the key at URI is not a raw
    // AES-128 key -- delegate instead of decrypting with the
    // wrong key format.  SESSION-KEY is master-only per spec; if
    // it shows up in a media playlist it is judged the same way
    // rather than ignored (upstream ignores it).
    bool ok = true;
    for_each_trimmed_line(manifest, [&](std::string_view line) {
        if (is_tag(line, "#EXT-X-FAXS-CM")) {
            ok = false;
            return false;
        }
        const char* tag = nullptr;
        if (is_tag(line, "#EXT-X-KEY")) tag = "#EXT-X-KEY";
        else if (is_tag(line, "#EXT-X-SESSION-KEY"))
            tag = "#EXT-X-SESSION-KEY";
        else return true;
        bool have_method = false;
        for_each_tag_attr(
            tag_value(line, tag),
            [&](std::string_view name, std::string_view value) {
                if (name == "METHOD") {
                    have_method = true;
                    if (value != "NONE" && value != "AES-128")
                        ok = false;
                } else if (name == "KEYFORMAT" &&
                           value != "identity") {
                    ok = false;
                } else if (name == "URI" &&
                           lower_local(value.substr(0, 6)) ==
                               "skd://") {
                    ok = false;
                }
                return ok;
            });
        if (!have_method) ok = false;
        return ok;
    });
    return ok;
}

std::pair<long long, long long> HlsFD::count_fragments(const std::string& manifest) {
    long long media_frags = 0, ad_frags = 0;
    bool ad_frag_next = false;
    for_each_trimmed_line(manifest, [&](std::string_view line) {
        if (line.empty()) return true;
        if (line[0] == '#') {
            if (is_ad_fragment_start(line)) ad_frag_next = true;
            else if (is_ad_fragment_end(line)) ad_frag_next = false;
            return true;
        }
        if (ad_frag_next) ++ad_frags;
        else ++media_frags;
        return true;
    });
    return {media_frags, ad_frags};
}

bool HlsFD::build_fragments(const std::string& manifest, const std::string& man_url,
                            const Value& info_dict, long long resume_index,
                            std::vector<Fragment>& out) {
    std::map<std::string, std::vector<std::string>> extra_segment_query, extra_key_query;
    std::string eps = info_dict.get_string("extra_param_to_segment_url");
    if (!eps.empty()) extra_segment_query = parse_query_string_local(eps);
    std::string epk = info_dict.get_string("extra_param_to_key_url");
    if (!epk.empty()) extra_key_query = parse_query_string_local(epk);

    std::optional<long long> format_index;
    if (const Value* fi = info_dict.find("format_index")) {
        if (fi->is_number())
            format_index = clamp_ll_from_double(fi->as_number(), 0, (long long)1e9);
    }

    Value decrypt_info = Value::object({{"METHOD", Value("NONE")}});
    std::optional<std::vector<uint8_t>> external_aes_key, external_aes_iv;
    if (const Value* hls_aes = info_dict.find("hls_aes")) {
        try {
            if (const Value* k = hls_aes->find("key")) {
                if (k->is_string() && !k->as_string().empty()) {
                    std::string hex = remove_start_local(k->as_string(), "0x");
                    hex = remove_start_local(hex, "0X");
                    if (hex.size() > 64) throw DownloadError("Invalid length for HLS AES-128 key");
                    external_aes_key = unhexlify_local(hex);
                    if (external_aes_key->size() != 16 && external_aes_key->size() != 24 &&
                        external_aes_key->size() != 32) {
                        throw DownloadError("Invalid length for HLS AES-128 key");
                    }
                }
            }
            if (const Value* iv = hls_aes->find("iv")) {
                if (iv->is_string() && !iv->as_string().empty()) {
                    std::string hex = remove_start_local(iv->as_string(), "0x");
                    hex = remove_start_local(hex, "0X");
                    if (hex.size() > 32) throw DownloadError("Invalid length for HLS AES IV");
                    if (hex.size() < 32) hex = std::string(32 - hex.size(), '0') + hex;
                    external_aes_iv = unhexlify_local(hex);
                }
            }
        } catch (const std::invalid_argument&) {
            throw DownloadError("Invalid hex in HLS AES key/IV");
        }
    }

    long long media_sequence = 0;
    std::optional<std::pair<long long, long long>> byte_range;
    long long byte_range_offset = 0;
    long long discontinuity_count = 0;
    long long frag_index = 0;
    bool ad_frag_next = false;

    // Join prefixes / extra-query suffixes, computed once (see
    // FastJoin).  The key joiner carries whichever extra query the
    // key branch below would have applied.
    FastJoin segment_join = make_fast_join(man_url, extra_segment_query);
    FastJoin key_join = make_fast_join(
        man_url, !extra_key_query.empty() ? extra_key_query
                                          : extra_segment_query);
    if (resume_index == 0 && !format_index) {
        // Roughly one fragment per two lines (#EXTINF + segment);
        // reserving avoids repeated Fragment moves while growing.
        size_t lines = (size_t)std::count(manifest.begin(), manifest.end(),
                                          '\n');
        out.reserve(out.size() + lines / 2 + 1);
    }

    bool ok = true;
    for_each_trimmed_line(manifest, [&](std::string_view line) {
        if (line.empty()) return true;
        if (line[0] != '#') {
            if (format_index && discontinuity_count != *format_index) return true;
            if (ad_frag_next) return true;
            ++frag_index;
            if (frag_index <= resume_index) return true;
            std::string frag_url;
            bool known_valid = false;
            if (!fast_join(segment_join, line, frag_url, known_valid)) {
                frag_url = urljoin_or(man_url, std::string(line));
                if (!extra_segment_query.empty())
                    frag_url = update_url_query(frag_url, extra_segment_query);
            }
            if (!known_valid && !is_http_url(frag_url)) {
                report_error("Refusing non-http(s) HLS segment URL");
                ok = false;
                return false;
            }
            Fragment f;
            f.frag_index = frag_index;
            f.url = std::move(frag_url);
            f.decrypt_info = decrypt_info;
            f.byte_range = byte_range;
            f.media_sequence = media_sequence;
            out.push_back(std::move(f));
            ++media_sequence;
            if (byte_range) {
                byte_range_offset = byte_range->second;
                byte_range = std::nullopt;
            }
        } else if (is_tag(line, "#EXT-X-MAP")) {
            if (format_index && discontinuity_count != *format_index) return true;
            if (frag_index > 0) {
                report_error("Initialization fragment found after media fragments, unable to download");
                ok = false;
                return false;
            }
            ++frag_index;
            auto map_info = parse_m3u8_attributes(
                std::string(tag_value(line, "#EXT-X-MAP")));
            std::string frag_url;
            bool known_valid = false;
            auto uri_it = map_info.find("URI");
            if (uri_it != map_info.end() && !uri_it->second.empty() &&
                !fast_join(segment_join, uri_it->second, frag_url,
                           known_valid)) {
                frag_url = urljoin_or(man_url, uri_it->second);
                if (!extra_segment_query.empty())
                    frag_url = update_url_query(frag_url, extra_segment_query);
            }
            if (!known_valid && !is_http_url(frag_url)) {
                report_error("Refusing non-http(s) HLS initialization segment URL");
                ok = false;
                return false;
            }
            std::optional<std::pair<long long, long long>> map_byte_range;
            auto br_it = map_info.find("BYTERANGE");
            if (br_it != map_info.end()) {
                std::pair<long long, long long> range;
                if (!parse_byte_range_spec(br_it->second, 0, range)) {
                    report_error("Invalid BYTERANGE in HLS initialization segment");
                    ok = false;
                    return false;
                }
                map_byte_range = range;
            }
            Fragment f;
            f.frag_index = frag_index;
            f.url = std::move(frag_url);
            f.decrypt_info = decrypt_info;
            f.byte_range = map_byte_range;
            f.media_sequence = media_sequence;
            out.push_back(std::move(f));
            ++media_sequence;
        } else if (is_tag(line, "#EXT-X-KEY")) {
            std::string decrypt_url = decrypt_info.get_string("URI");
            auto attrs = parse_m3u8_attributes(
                std::string(tag_value(line, "#EXT-X-KEY")));
            Value::Object obj;
            for (const auto& kv : attrs) obj.emplace_back(kv.first, Value(kv.second));
            decrypt_info = Value(obj);
            if (decrypt_info.get_string("METHOD") == "AES-128") {
                if (external_aes_iv) {
                    decrypt_info.set("IV", Value(bytes_to_string_local(*external_aes_iv)));
                } else if (decrypt_info.contains("IV")) {
                    // Strip only an actual 0x prefix (the old code
                    // blindly dropped the first two characters) and
                    // reject over-long / non-hex IVs instead of
                    // letting unhexlify throw out of the parser.
                    std::string iv_hex = decrypt_info.get_string("IV");
                    iv_hex = remove_start_local(iv_hex, "0x");
                    iv_hex = remove_start_local(iv_hex, "0X");
                    if (iv_hex.empty() || iv_hex.size() > 32) {
                        report_error("Invalid IV in HLS key tag");
                        ok = false;
                        return false;
                    }
                    if (iv_hex.size() < 32) iv_hex = std::string(32 - iv_hex.size(), '0') + iv_hex;
                    try {
                        decrypt_info.set("IV",
                                         Value(bytes_to_string_local(unhexlify_local(iv_hex))));
                    } catch (const std::invalid_argument&) {
                        report_error("Invalid IV in HLS key tag");
                        ok = false;
                        return false;
                    }
                }
                if (external_aes_key) {
                    decrypt_info.set("KEY", Value(bytes_to_string_local(*external_aes_key)));
                } else {
                    std::string raw_uri = decrypt_info.get_string("URI");
                    if (raw_uri.empty()) {
                        report_error("AES-128 HLS key tag without URI");
                        ok = false;
                        return false;
                    }
                    // data: key URIs carry the key inline (some
                    // packagers emit data:text/plain;base64,...).
                    // Decode it here instead of fetching; scheme
                    // match is case-insensitive.
                    if (lower_local(raw_uri.substr(0, 5)) == "data:") {
                        size_t comma = raw_uri.find(',');
                        if (comma == std::string::npos ||
                            lower_local(raw_uri.substr(0, comma))
                                    .find(";base64") == std::string::npos) {
                            report_error("Unsupported data: HLS key URI");
                            ok = false;
                            return false;
                        }
                        try {
                            auto key = base64_decode_bytes(
                                raw_uri.substr(comma + 1));
                            if (key.size() != 16) {
                                report_error("Invalid data: HLS key length");
                                ok = false;
                                return false;
                            }
                            decrypt_info.set(
                                "KEY", Value(bytes_to_string_local(key)));
                            decrypt_info.set("URI", Value(raw_uri));
                        } catch (...) {
                            report_error("Invalid data: HLS key URI");
                            ok = false;
                            return false;
                        }
                    } else {
                    std::string uri;
                    bool known_valid = false;
                    if (!fast_join(key_join, raw_uri, uri, known_valid)) {
                        uri = urljoin_or(man_url, raw_uri);
                        if (!extra_key_query.empty() || !extra_segment_query.empty()) {
                            uri = update_url_query(
                                uri, !extra_key_query.empty() ? extra_key_query : extra_segment_query);
                        }
                    }
                    if (!known_valid && !is_http_url(uri)) {
                        report_error("Refusing non-http(s) HLS key URL");
                        ok = false;
                        return false;
                    }
                    decrypt_info.set("URI", Value(uri));
                    if (decrypt_url != uri) decrypt_info.set("KEY", Value());
                    }
                }
            }
        } else if (is_tag(line, "#EXT-X-MEDIA-SEQUENCE")) {
            long long seq = 0;
            if (!parse_nonneg_ll(tag_value(line, "#EXT-X-MEDIA-SEQUENCE"), seq,
                                 4611686018427387904LL)) {
                report_error("Invalid EXT-X-MEDIA-SEQUENCE in HLS manifest");
                ok = false;
                return false;
            }
            media_sequence = seq;
        } else if (is_tag(line, "#EXT-X-BYTERANGE")) {
            std::pair<long long, long long> range;
            if (!parse_byte_range_spec(tag_value(line, "#EXT-X-BYTERANGE"),
                                       byte_range_offset, range)) {
                report_error("Invalid EXT-X-BYTERANGE in HLS manifest");
                ok = false;
                return false;
            }
            byte_range = range;
        } else if (is_ad_fragment_start(line)) {
            ad_frag_next = true;
        } else if (is_ad_fragment_end(line)) {
            ad_frag_next = false;
        } else if (line == "#EXT-X-DISCONTINUITY") {
            // Exact match: #EXT-X-DISCONTINUITY-SEQUENCE is a
            // different tag and must not bump the count.
            ++discontinuity_count;
        }
        return true;
    });
    return ok;
}

bool downloader_supports_manifest(const std::string&, const std::string&) {
    return false;  // FileDownloader.supports_manifest default (None).
}

bool HlsFD::real_download(const std::string& filename, const Value& info_dict) {
    std::string man_url = info_dict.get_string("url");
    std::string s;
    const Value* mpd = info_dict.find("hls_media_playlist_data");
    if (mpd && mpd->is_string() && !mpd->as_string().empty()) {
        to_screen("[hlsnative] Using m3u8 manifest from extracted info");
        if (static_cast<long long>(mpd->as_string().size()) >
            ManifestBudget::kMaxManifestBytes) {
            report_error("HLS manifest too large");
            return false;
        }
        s = mpd->as_string();
    } else {
        to_screen("[hlsnative] Downloading m3u8 manifest");
        auto urlh = urlopen_request(prepare_url(info_dict, man_url));
        man_url = urlh->url();
        // A Content-Type that unambiguously is not HLS (an
        // HTML error page, a media file) is not a playlist,
        // however the body happens to parse; unknown/generic
        // types are accepted (CDNs mislabel playlists).
        if (!manifest_content_type_acceptable(
                ManifestKind::Hls,
                urlh->get_header("Content-Type").value_or(""))) {
            report_error("HLS manifest Content-Type is not HLS");
            return false;
        }
        // Bounded read, one byte past the per-manifest cap:
        // an unbounded read() buffered however large a body
        // the endpoint chose to send.
        std::vector<uint8_t> bytes = urlh->read(
            static_cast<size_t>(ManifestBudget::kMaxManifestBytes) + 1);
        if (static_cast<long long>(bytes.size()) >
            ManifestBudget::kMaxManifestBytes) {
            report_error("HLS manifest too large");
            return false;
        }
        s.assign(bytes.begin(), bytes.end());
    }

    bool allow_unplayable = param_bool("allow_unplayable_formats", false);
    bool can_dl = can_download(s, info_dict, allow_unplayable);
    std::optional<std::string> message;
    if (can_dl) {
        FFmpegFD ff_probe(hooks_, params_, urlopen_, runner_, cookiejar_);
        bool has_ffmpeg = ff_probe.available();
        if (info_dict.get_string("extractor_key") == "Generic" && has_live_media_sequence(s)) {
            message = "Live HLS streams are not supported by the native downloader. If this is a "
                      "livestream, please " +
                      std::string(has_ffmpeg ? "" : "install ffmpeg and ") +
                      "add \"--downloader ffmpeg --hls-use-mpegts\" to your command";
        }
    }
    if (!can_dl) {
        if (has_drm(s) && !allow_unplayable) {
            const Value* has_drm_v = info_dict.find("has_drm");
            if (has_drm_v && has_drm_v->truthy() && param_bool("test", false)) {
                to_screen("[hlsnative] This format is DRM protected");
            } else {
                report_error("This format is DRM protected; Try selecting another format with "
                             "--format or add --check-formats to automatically fallback to the "
                             "next best format");
            }
            return false;
        }
        std::string msg = message.value_or("Unsupported features have been detected");
        FFmpegFD fd(hooks_, params_, urlopen_, runner_, cookiejar_);
        fd.set_download_budget(download_budget_);
        if (!fd.available()) {
            report_error(msg +
                         " and ffmpeg could not be found to delegate "
                         "to (not on PATH and no --ffmpeg-location); "
                         "install ffmpeg or select another format");
            return false;
        }
        report_warning(msg + "; extraction will be delegated to " + fd.get_basename());
        return fd.real_download(filename, info_dict);
    }
    if (message) report_warning(*message);

    bool is_webvtt = info_dict.get_string("ext") == "vtt";
    std::string real_name;
    if (!is_webvtt) {
        // Python: get_suitable_downloader(..., None, protocol='m3u8_frag_urls')
        // -- default=None, so unknown protocols yield None ("").
        real_name = get_suitable_downloader_name(info_dict, params_, "m3u8_frag_urls",
                                                 filename == "-", runner_, "");
        if (!real_name.empty() && !downloader_supports_manifest(real_name, s)) real_name.clear();
    }
    if (!real_name.empty()) {
        to_screen("[hlsnative] Fragment downloads will be delegated to " + real_name);
    }

    auto [media_frags, ad_frags] = count_fragments(s);
    FragCtx ctx;
    ctx.filename = filename;
    ctx.total_frags = media_frags;
    ctx.ad_frags = ad_frags;

    if (!real_name.empty()) {
        prepare_external_frag_download(ctx);
    } else {
        prepare_and_start_frag_download(ctx, info_dict);
    }

    std::vector<Fragment> fragments;
    if (!build_fragments(s, man_url, info_dict, ctx.fragment_index, fragments)) return false;

    // We only download the first fragment during the test
    if (param_bool("test", false) && !fragments.empty()) fragments.resize(1);

    if (!real_name.empty()) {
        Value info_copy = info_dict.deep_copy();
        info_copy.set("fragments", fragments_to_value(fragments));
        auto fd = make_downloader(real_name, hooks_, params_, urlopen_, runner_, cookiejar_);
        if (!fd) return false;
        fd->set_download_budget(download_budget_);
        return fd->real_download(filename, info_copy);
    }

    if (is_webvtt) {
        // pack_fragment / fin_fragments (hls.py): re-time cues across
        // fragments, drop duplicates via a sliding window in
        // ctx.extra_state ('webvtt_*' keys).
        auto pack_fragment = [this, &ctx](const std::vector<uint8_t>& frag_content,
                                          long long frag_index) -> std::vector<uint8_t> {
            std::string output;
            long long adjust = 0;
            bool overflow = false;
            std::optional<int64_t> mpegts_last;
            Value& extra = ctx.extra_state;
            for (auto block : parse_fragment_bytes(frag_content)) {
                if (block.kind == BlockKind::Cue) {
                    if (mpegts_last) extra.set("webvtt_mpegts_last", Value((long long)*mpegts_last));
                    else extra.set("webvtt_mpegts_last", Value());
                    if (overflow) {
                        long long adj = clamp_ll_from_double(
                            extra.get_number("webvtt_mpegts_adjust", 0), 0, 1048576LL);
                        extra.set("webvtt_mpegts_adjust", Value(adj + 1));
                        overflow = false;
                    }
                    block.start += adjust;
                    block.end += adjust;

                    Value::Array window;
                    if (const Value* w = extra.find("webvtt_dedup_window")) {
                        if (w->is_array()) window = w->as_array();
                    }
                    std::vector<Block> ready;
                    bool is_new = true;
                    size_t i = 0;
                    while (i < window.size()) {
                        Block wblock = Block::from_json(window[i].as_string());
                        ++i;
                        if (wblock.hinges(block)) {
                            wblock.end = block.end;
                            window[i - 1] = Value(wblock.as_json());
                            is_new = false;
                            continue;
                        }
                        if (wblock == block) {
                            is_new = false;
                            continue;
                        }
                        if (wblock.end > block.start) continue;
                        ready.push_back(wblock);
                        --i;
                        window.erase(window.begin() + (long)i);
                    }
                    if (is_new) window.push_back(Value(block.as_json()));
                    extra.set("webvtt_dedup_window", Value(window));
                    for (const auto& b : ready) b.write_into(output);
                    continue;
                }
                if (block.kind == BlockKind::Magic) {
                    // 33-bit MPEG-TS timestamp plus a wrap count.
                    // All shifting/addition in uint64_t with the wrap
                    // count clamped: the old signed `adj0 << 33` was
                    // UB for negative/large adj0 read from state.
                    constexpr uint64_t kMpegtsModulus = uint64_t{1} << 33;
                    uint64_t raw = (uint64_t)block.mpegts.value_or(0) & (kMpegtsModulus - 1);
                    uint32_t adj0 = (uint32_t)clamp_ll_from_double(
                        extra.get_number("webvtt_mpegts_adjust", 0), 0, 1048576LL);
                    uint64_t mpegts_u = raw + ((uint64_t)adj0 << 33);
                    long long last = clamp_ll_from_double(
                        extra.get_number("webvtt_mpegts_last", 0), 0,
                        std::numeric_limits<long long>::max() / 2);
                    if (mpegts_u < (uint64_t)last) {
                        overflow = true;
                        mpegts_u += kMpegtsModulus;
                    }
                    int64_t mpegts = (int64_t)mpegts_u;
                    mpegts_last = mpegts;
                    if (frag_index == 1) {
                        extra.set("webvtt_mpegts", Value((long long)mpegts));
                        extra.set("webvtt_local", Value((long long)block.local.value_or(0)));
                    } else {
                        long long base = clamp_ll_from_double(
                            extra.get_number("webvtt_mpegts", 0),
                            std::numeric_limits<long long>::min() / 2,
                            std::numeric_limits<long long>::max() / 2);
                        long long local_base = clamp_ll_from_double(
                            extra.get_number("webvtt_local", 0),
                            std::numeric_limits<long long>::min() / 2,
                            std::numeric_limits<long long>::max() / 2);
                        adjust = ((long long)mpegts - base) -
                                 (block.local.value_or(0) - local_base);
                        continue;
                    }
                } else if (block.kind == BlockKind::Style || block.kind == BlockKind::Region) {
                    // Python HeaderBlock (non-Magic): warn and discard
                    // when found in the middle of the stream.
                    if (frag_index != 1) {
                        report_warning("Discarding a header block found in the middle of the "
                                       "stream; if the subtitles display incorrectly, please "
                                       "report this");
                        continue;
                    }
                }
                block.write_into(output);
            }
            return std::vector<uint8_t>(output.begin(), output.end());
        };
        auto fin_fragments = [&ctx]() -> std::vector<uint8_t> {
            const Value* w = ctx.extra_state.find("webvtt_dedup_window");
            if (!w || !w->is_array() || w->as_array().empty()) return {};
            std::string output;
            for (const auto& cue : w->as_array()) {
                Block::from_json(cue.as_string()).write_into(output);
            }
            return std::vector<uint8_t>(output.begin(), output.end());
        };

        if (fragments.size() == 1) {
            return download_and_append_fragments(ctx, fragments, info_dict);
        }
        FragDownloadOptions opts;
        opts.pack_func = pack_fragment;
        opts.finish_func = fin_fragments;
        return download_and_append_fragments(ctx, fragments, info_dict, opts);
    }

    return download_and_append_fragments(ctx, fragments, info_dict);
}

}  // namespace ytdlp
