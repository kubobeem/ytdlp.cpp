// Port of the pure helpers of yt_dlp/extractor/common.py.
// See extractor_common.hpp for the deliberate differences.
#include "extractor_common.hpp"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <set>

#include "manifest_budget.hpp"
#include "pp_metadataparser.hpp"
#include "utils_errors.hpp"
#include "utils_html.hpp"
#include "utils_parse.hpp"
#include "utils_url.hpp"

namespace ytdlp {
namespace {

// Run the first pattern that matches; fills the smatch and returns the
// PyRegex used (for group names), or nullptr when nothing matched.
std::shared_ptr<const PyRegex> find_match(const std::vector<std::string>& patterns,
                                          const std::string& text, RegexMatch& m,
                                          const SearchOpts& opts) {
    std::string prefix;
    if (opts.icase) prefix += "(?i)";
    if (opts.dotall) prefix += "(?s)";
    for (const std::string& pat : patterns) {
        auto re = PyRegex::cached(prefix + pat);
        if (re->search_match(text, m)) return re;
    }
    return nullptr;
}

// First non-null group of a match (Python: next(g for g in groups()
// if g is not None)); nullopt when every group is None.
std::optional<std::string> first_group(const RegexMatch& m) {
    for (size_t i = 1; i < m.size(); ++i) {
        if (m[i].matched) return m[i].str();
    }
    return std::nullopt;
}

std::optional<Value> search_impl(const std::vector<std::string>& patterns,
                                 const std::optional<std::string>& text,
                                 const std::string& name, const SearchOpts& opts,
                                 const std::function<std::optional<Value>(const PyRegex&,
                                                                          const RegexMatch&)>& pick) {
    RegexMatch m;
    std::shared_ptr<const PyRegex> re;
    if (text) re = find_match(patterns, *text, m, opts);
    if (re) {
        if (auto v = pick(*re, m)) return v;
        // A match with no usable group is still a match in Python
        // (group() would return None); fall through to default/fatal.
    }
    if (opts.default_value) return *opts.default_value;
    if (opts.fatal) throw RegexNotFoundError("Unable to extract " + name);
    if (opts.warn) opts.warn("unable to extract " + name);
    return std::nullopt;
}

std::string lower_str(const std::string& s) {
    std::string out = s;
    for (char& c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

bool opt_str_eq(const Value& v, const std::string& want) {
    return v.is_string() && lower_str(v.as_string()) == lower_str(want);
}

// Case-insensitive substring search; npos when not found.
// Boyer-Moore-Horspool over lowercased bytes: the naive scan was
// O(n*m) with a tolower per byte (200KB page, late <meta: ~262x
// slower than std::string::find in the 2026-12-24 measurement).
size_t find_ci(const std::string& haystack, const std::string& needle, size_t from = 0) {
    const size_t n = haystack.size(), m = needle.size();
    if (m == 0 || n < m || from > n - m) return std::string::npos;
    auto lc = [](char c) {
        return static_cast<unsigned char>(std::tolower(static_cast<unsigned char>(c)));
    };
    std::string pat(m, '\0');
    for (size_t j = 0; j < m; ++j) pat[j] = static_cast<char>(lc(needle[j]));
    size_t skip[256];
    for (size_t k = 0; k < 256; ++k) skip[k] = m;
    for (size_t j = 0; j + 1 < m; ++j) skip[static_cast<unsigned char>(pat[j])] = m - 1 - j;
    size_t i = from;
    while (i + m <= n) {
        size_t j = m;
        while (j > 0 && lc(haystack[i + j - 1]) == static_cast<unsigned char>(pat[j - 1])) --j;
        if (j == 0) return i;
        i += skip[lc(haystack[i + m - 1])];
    }
    return std::string::npos;
}

// ---- Hand scans for the og:/title patterns ----
//
// These used to run through std::regex, whose matcher recurses once
// per character a quantifier consumes: a page with a 30k-character
// <title> or og:content value overflowed the stack and segfaulted
// (the same failure rta_search already hand-scans around). The scans
// below replicate the regexes exactly, including leftmost-match and
// pattern-order semantics, in linear time:
//
//   og pattern 1: <meta[^>]+?PROPERTY[^>]+?CONTENT
//   og pattern 2: <meta[^>]+?CONTENT[^>]+?PROPERTY
//   PROPERTY = (?:name|property)=(?:'og(?:&#x3A;|[:-])PROP'
//                                  |"og(?:&#x3A;|[:-])PROP"
//                                  |\s*og(?:&#x3A;|[:-])PROP\b)
//   CONTENT  = content=(?:"([^"]+?)"|'([^']+?)'|\s*([^\s"'=<>\`]+))
//   title: (?s)<title\b[^>]*>([^<]+)</title>
//
// Key facts that make the scans simple: the [^>]+? runs cannot cross
// a '>', so for a given "<meta" the first PROPERTY match after it is
// the only one that can succeed in pattern 1 (any later one has a
// strictly smaller window for CONTENT), and a CONTENT match either
// works for pattern 2 (a PROPERTY follows it before the next '>')
// or not, independent of which "<meta" precedes it.

bool is_space_byte(char c) {
    return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' || c == '\v';
}
bool is_word_byte(char c) {
    unsigned char u = static_cast<unsigned char>(c);
    return std::isalnum(u) || c == '_';
}
// Literal match at pos, optionally case-insensitive (SearchOpts.icase
// used to prefix the regex with (?i)).
bool lit_at(const std::string& s, size_t pos, const std::string& lit, bool icase) {
    if (pos + lit.size() > s.size()) return false;
    for (size_t k = 0; k < lit.size(); ++k) {
        char a = s[pos + k], b = lit[k];
        if (icase) {
            a = static_cast<char>(std::tolower(static_cast<unsigned char>(a)));
            b = static_cast<char>(std::tolower(static_cast<unsigned char>(b)));
        }
        if (a != b) return false;
    }
    return true;
}
size_t find_lit(const std::string& s, const std::string& lit, size_t from, bool icase) {
    if (!icase) return s.find(lit, from);
    return find_ci(s, lit, from);
}

struct OgMatch {
    size_t start;  // start of the PROPERTY / CONTENT match
    size_t end;    // one past its end
    size_t value_begin;  // CONTENT capture (unused for PROPERTY)
    size_t value_end;
    bool quoted = false;  // CONTENT value was quoted
};

// PROPERTY match starting exactly at pos (pos at "name=" or
// "property="); fills end and returns true on a match.
bool og_property_at(const std::string& html, size_t pos, const std::string& prop,
                    bool icase, size_t& end) {
    size_t p = pos;
    if (lit_at(html, p, "name=", icase)) p += 5;
    else if (lit_at(html, p, "property=", icase)) p += 9;
    else return false;
    // 'og...PROP' / "og...PROP"
    if (p < html.size() && (html[p] == '\'' || html[p] == '"')) {
        char quote = html[p];
        size_t q = p + 1;
        if (!lit_at(html, q, "og", icase)) return false;
        q += 2;
        if (lit_at(html, q, "&#x3A;", icase)) q += 6;
        else if (q < html.size() && (html[q] == ':' || html[q] == '-')) ++q;
        else return false;
        if (!lit_at(html, q, prop, icase)) return false;
        q += prop.size();
        if (q >= html.size() || html[q] != quote) return false;
        end = q + 1;
        return true;
    }
    // \s*og...PROP\b
    size_t q = p;
    while (q < html.size() && is_space_byte(html[q])) ++q;
    if (!lit_at(html, q, "og", icase)) return false;
    q += 2;
    if (lit_at(html, q, "&#x3A;", icase)) q += 6;
    else if (q < html.size() && (html[q] == ':' || html[q] == '-')) ++q;
    else return false;
    if (!lit_at(html, q, prop, icase)) return false;
    q += prop.size();
    // \b: prop ends in a word character in every real use; check the
    // general boundary anyway.
    bool before = q > 0 && is_word_byte(html[q - 1]);
    bool after = q < html.size() && is_word_byte(html[q]);
    if (before == after) return false;
    end = q;
    return true;
}

// CONTENT match starting exactly at pos (pos at "content=").
// quote_dead[q] remembers a search start from which no quote q
// exists in the rest of the page, so a page full of unclosed
// content=" values does not rescan to the end for each one.
bool og_content_at(const std::string& html, size_t pos, bool icase, OgMatch& out,
                   size_t* quote_dead = nullptr) {
    if (!lit_at(html, pos, "content=", icase)) return false;
    size_t p = pos + 8;
    out.start = pos;
    if (p < html.size() && (html[p] == '"' || html[p] == '\'')) {
        char quote = html[p];
        size_t qi = quote == '\'' ? 0 : 1;
        if (quote_dead && quote_dead[qi] != std::string::npos &&
            quote_dead[qi] <= p + 1)
            return false;
        size_t close = html.find(quote, p + 1);
        if (close == std::string::npos && quote_dead)
            quote_dead[qi] = p + 1;
        // ([^"]+?) needs at least one character before the quote.
        if (close == std::string::npos || close == p + 1) return false;
        out.value_begin = p + 1;
        out.value_end = close;
        out.end = close + 1;
        out.quoted = true;
        return true;
    }
    size_t q = p;
    while (q < html.size() && is_space_byte(html[q])) ++q;
    size_t v = q;
    while (v < html.size() && !is_space_byte(html[v]) && html[v] != '"' &&
           html[v] != '\'' && html[v] != '=' && html[v] != '<' && html[v] != '>' &&
           html[v] != '`')
        ++v;
    if (v == q) return false;
    out.value_begin = q;
    out.value_end = v;
    out.end = v;
    return true;
}

// All PROPERTY matches (for prop) and CONTENT matches in the page, in
// document order. Overlapping occurrences are all listed, like regex
// backtracking would try them.
std::vector<OgMatch> og_property_matches(const std::string& html, const std::string& prop,
                                         bool icase) {
    std::vector<OgMatch> out;
    for (const char* lit : {"name=", "property="}) {
        for (size_t pos = find_lit(html, lit, 0, icase); pos != std::string::npos;
             pos = find_lit(html, lit, pos + 1, icase)) {
            size_t end;
            if (og_property_at(html, pos, prop, icase, end))
                out.push_back({pos, end, 0, 0});
        }
    }
    std::sort(out.begin(), out.end(),
              [](const OgMatch& a, const OgMatch& b) { return a.start < b.start; });
    return out;
}
std::vector<OgMatch> og_content_matches(const std::string& html, bool icase) {
    std::vector<OgMatch> out;
    size_t quote_dead[2] = {std::string::npos, std::string::npos};
    for (size_t pos = find_lit(html, "content=", 0, icase); pos != std::string::npos;
         pos = find_lit(html, "content=", pos + 1, icase)) {
        OgMatch m;
        if (og_content_at(html, pos, icase, m, quote_dead)) out.push_back(m);
    }
    return out;
}

// First match with start >= from, or nullptr.
const OgMatch* og_first_from(const std::vector<OgMatch>& matches, size_t from) {
    auto it = std::lower_bound(matches.begin(), matches.end(), from,
                               [](const OgMatch& m, size_t v) { return m.start < v; });
    return it == matches.end() ? nullptr : &*it;
}

// One og pattern (property_first selects pattern 1 vs 2) over the
// page; returns the CONTENT capture of the leftmost match.
std::optional<std::string> og_scan_one(const std::string& html, const std::string& prop,
                                       bool icase, bool property_first) {
    std::vector<OgMatch> props = og_property_matches(html, prop, icase);
    if (props.empty()) return std::nullopt;
    std::vector<OgMatch> contents = og_content_matches(html, icase);
    if (contents.empty()) return std::nullopt;
    auto capture = [&](const OgMatch& c) {
        return html.substr(c.value_begin, c.value_end - c.value_begin);
    };
    // First-'>' searches with a one-entry cache (plus the
    // smallest start known to have no '>' after it). Searching
    // from each <meta / content= instead rescanned to the end of
    // a page with no '>' at all, once per candidate (quadratic).
    size_t gt_cache_from = std::string::npos;
    size_t gt_cache_result = std::string::npos;
    size_t gt_dead_from = std::string::npos;
    auto next_gt = [&](size_t from) {
        if (gt_dead_from != std::string::npos && from >= gt_dead_from)
            return std::string::npos;
        if (gt_cache_from != std::string::npos &&
            gt_cache_from <= from && from <= gt_cache_result)
            return gt_cache_result;
        size_t result = html.find('>', from);
        if (result == std::string::npos) {
            if (from < gt_dead_from) gt_dead_from = from;
        } else {
            gt_cache_from = from;
            gt_cache_result = result;
        }
        return result;
    };
    if (!property_first) {
        // Keep only CONTENT matches that a PROPERTY can follow.
        std::vector<OgMatch> usable;
        for (OgMatch c : contents) {
            if (c.quoted) {
                // Capture end is fixed by the closing quote: first
                // PROPERTY at >= end+1 with no '>' in between.
                const OgMatch* p = og_first_from(props, c.end + 1);
                if (!p) continue;
                size_t gt = next_gt(c.end);
                if (gt != std::string::npos && gt < p->start) continue;
                usable.push_back(c);
                continue;
            }
            // Unquoted capture is greedy but backtracks: if no
            // PROPERTY follows the full value, the capture can
            // shrink so that a PROPERTY overlapping its tail (e.g.
            // content=valuename="og:title") still matches, with
            // the shrunken tail as the [^>]+? filler. Greedy first:
            // full value when a PROPERTY follows it before any '>'.
            const OgMatch* p = og_first_from(props, c.value_end + 1);
            size_t gt = next_gt(c.value_end);
            if (p && (gt == std::string::npos || gt >= p->start)) {
                usable.push_back(c);
                continue;
            }
            // Largest PROPERTY start inside the value (leaving at
            // least one capture char and one filler char).
            auto it = std::upper_bound(
                props.begin(), props.end(), c.value_end,
                [](size_t v, const OgMatch& m) { return v < m.start; });
            const OgMatch* overlap =
                it != props.begin() && (it - 1)->start >= c.value_begin + 2
                    ? &*(it - 1)
                    : nullptr;
            if (overlap) {
                c.value_end = overlap->start - 1;
                usable.push_back(c);
            }
        }
        contents = std::move(usable);
        if (contents.empty()) return std::nullopt;
    }
    for (size_t meta = find_lit(html, "<meta", 0, icase); meta != std::string::npos;
         meta = find_lit(html, "<meta", meta + 1, icase)) {
        // [^>]+? after "<meta": the next piece starts at >= meta+6
        // and at or before the first '>' after "<meta".
        size_t gt = next_gt(meta + 5);
        size_t limit = gt == std::string::npos ? html.size() : gt;
        if (property_first) {
            const OgMatch* p = og_first_from(props, meta + 6);
            if (!p || p->start > limit) continue;
            const OgMatch* c = og_first_from(contents, p->end + 1);
            if (c && c->start <= limit) return capture(*c);
        } else {
            const OgMatch* c = og_first_from(contents, meta + 6);
            if (c && c->start <= limit) return capture(*c);
        }
    }
    return std::nullopt;
}

// og_regexes(prop) tried in order, like _search_regex over the list.
std::optional<std::string> og_scan(const std::string& html, const std::string& prop,
                                   bool icase) {
    if (auto v = og_scan_one(html, prop, icase, true)) return v;
    return og_scan_one(html, prop, icase, false);
}

// (?s)<title\b[^>]*>([^<]+)</title>, leftmost match capture.
std::optional<std::string> title_scan(const std::string& html, bool icase) {
    // Cached first-'>' / first-'<' positions: candidate starts
    // only move forward, so a cached position at or after the
    // current search start is still the first one. Without this,
    // many nested "<title" starts before one far-away '>'
    // rescanned the gap for each candidate (quadratic). A search
    // that finds nothing ends the scan instead of continuing:
    // search starts (and so gt and v) only move forward, so no
    // later candidate can match either, and continuing would
    // rescan to the end for every remaining "<title" start in a
    // page with no '<' after the '>' (quadratic; npos alone
    // cannot tell "not searched yet" from "none in the rest").
    size_t cached_gt = std::string::npos;
    size_t cached_lt = std::string::npos;
    for (size_t pos = find_lit(html, "<title", 0, icase); pos != std::string::npos;
         pos = find_lit(html, "<title", pos + 1, icase)) {
        size_t p = pos + 6;
        // \b after "title"
        bool after = p < html.size() && is_word_byte(html[p]);
        if (after) continue;  // 'e' is a word char, so no boundary
        if (cached_gt == std::string::npos || cached_gt < p)
            cached_gt = html.find('>', p);
        size_t gt = cached_gt;
        if (gt == std::string::npos) return std::nullopt;
        size_t v = gt + 1;
        if (cached_lt == std::string::npos || cached_lt < v)
            cached_lt = html.find('<', v);
        if (cached_lt == std::string::npos) return std::nullopt;
        size_t lt = cached_lt;
        if (lt == v) continue;  // ([^<]+)
        if (!lit_at(html, lt, "</title>", icase)) continue;
        return html.substr(v, lt - v);
    }
    return std::nullopt;
}

}  // namespace

// ---- Result builders ----

Value url_result(const std::string& url, const std::optional<std::string>& ie_key,
                 const std::optional<std::string>& video_id,
                 const std::optional<std::string>& video_title, bool url_transparent,
                 const Value& extra) {
    // Python builds a fresh dict sharing extra's values; a deep copy
    // would duplicate any nested entries/formats tree for nothing.
    Value out = extra.shallow_copy();
    std::string final_url = url;
    if (ie_key) {
        out.set("ie_key", Value(*ie_key));
        if (*ie_key == "Generic") {
            // Silence fallback warning if this is an intentional generic result.
            final_url = smuggle_url(url, Value::object({{"to_generic", Value(true)}}));
        }
    }
    if (video_id) out.set("id", Value(*video_id));
    if (video_title) out.set("title", Value(*video_title));
    out.set("_type", Value(url_transparent ? "url_transparent" : "url"));
    out.set("url", Value(final_url));
    return out;
}

Value playlist_result(const Value& entries, const std::optional<std::string>& playlist_id,
                      const std::optional<std::string>& playlist_title,
                      const std::optional<std::string>& playlist_description,
                      bool multi_video, const Value& extra) {
    Value out = extra.shallow_copy();
    if (playlist_id) out.set("id", Value(*playlist_id));
    if (playlist_title) out.set("title", Value(*playlist_title));
    if (playlist_description) out.set("description", Value(*playlist_description));
    out.set("_type", Value(multi_video ? "multi_video" : "playlist"));
    // Share the entries array (Python: {'entries': entries, ...}).
    // Deep-copying it doubled peak RSS on large playlists
    // (20k entries: +165 MiB measured) while the caller kept its own.
    out.set("entries", entries);
    return out;
}

Value playlist_from_matches(const std::vector<std::string>& matches,
                            const std::optional<std::string>& playlist_id,
                            const std::optional<std::string>& playlist_title,
                            const std::optional<std::string>& ie_key,
                            const Value& video_kwargs, const Value& extra) {
    std::set<std::string> seen;
    Value::Array entries;
    for (const std::string& m : matches) {
        if (!seen.insert(m).second) continue;  // orderedSet
        // Python: url_result(m, ie, **video_kwargs); url_transparent is a
        // keyword-only arg of url_result, not a plain extra field.
        bool transparent = false;
        Value kwargs = video_kwargs.shallow_copy();  // only a top-level erase follows
        if (kwargs.is_object()) {
            if (const Value* t = kwargs.find("url_transparent")) {
                if (t->is_bool()) transparent = t->as_bool();
                kwargs.erase("url_transparent");
            }
        }
        entries.push_back(url_result(m, ie_key, std::nullopt, std::nullopt, transparent, kwargs));
    }
    return playlist_result(Value(std::move(entries)), playlist_id, playlist_title,
                           std::nullopt, false, extra);
}

// ---- Regex search ----

std::optional<Value> search_regex(const std::vector<std::string>& patterns,
                                  const std::optional<std::string>& text,
                                  const std::string& name, const SearchOpts& opts) {
    return search_impl(patterns, text, name, opts,
                       [](const PyRegex&, const RegexMatch& m) -> std::optional<Value> {
                           if (auto g = first_group(m)) return Value(*g);
                           return std::nullopt;
                       });
}

std::optional<Value> search_regex_group(const std::vector<std::string>& patterns,
                                        const std::optional<std::string>& text,
                                        const std::string& name, const std::string& group,
                                        const SearchOpts& opts) {
    return search_impl(patterns, text, name, opts,
                       [&](const PyRegex& re, const RegexMatch& m) -> std::optional<Value> {
                           auto idx = re.group_index(group);
                           if (!idx) return std::nullopt;  // unknown group name
                           if (*idx < m.size() && m[*idx].matched) return Value(m[*idx].str());
                           return Value();  // group did not participate -> None
                       });
}

std::optional<Value> search_regex_group(const std::vector<std::string>& patterns,
                                        const std::optional<std::string>& text,
                                        const std::string& name, int group,
                                        const SearchOpts& opts) {
    return search_impl(patterns, text, name, opts,
                       [&](const PyRegex&, const RegexMatch& m) -> std::optional<Value> {
                           size_t idx = static_cast<size_t>(group);
                           if (idx < m.size() && m[idx].matched) return Value(m[idx].str());
                           if (idx < m.size()) return Value();
                           return std::nullopt;
                       });
}

std::optional<Value> search_regex_groups(const std::vector<std::string>& patterns,
                                         const std::optional<std::string>& text,
                                         const std::string& name,
                                         const std::vector<std::string>& groups,
                                         const SearchOpts& opts) {
    return search_impl(patterns, text, name, opts,
                       [&](const PyRegex& re, const RegexMatch& m) -> std::optional<Value> {
                           Value::Array out;
                           for (const std::string& g : groups) {
                               auto idx = re.group_index(g);
                               if (!idx) {
                                   out.push_back(Value());
                                   continue;
                               }
                               out.push_back(*idx < m.size() && m[*idx].matched
                                                 ? Value(m[*idx].str())
                                                 : Value());
                           }
                           return Value(std::move(out));
                       });
}

static std::optional<Value> clean_result(const std::optional<Value>& v) {
    if (!v) return std::nullopt;
    if (v->is_string()) {
        auto c = clean_html(v->as_string());
        return c ? Value(*c) : Value();
    }
    if (v->is_array()) {
        Value::Array out;
        for (const Value& item : v->as_array()) {
            if (item.is_string()) {
                auto c = clean_html(item.as_string());
                out.push_back(c ? Value(*c) : Value());
            } else {
                out.push_back(item);
            }
        }
        return Value(std::move(out));
    }
    return v;
}

std::optional<Value> html_search_regex(const std::vector<std::string>& patterns,
                                       const std::optional<std::string>& text,
                                       const std::string& name, const SearchOpts& opts) {
    return clean_result(search_regex(patterns, text, name, opts));
}

std::optional<Value> html_search_regex_group(const std::vector<std::string>& patterns,
                                             const std::optional<std::string>& text,
                                             const std::string& name,
                                             const std::string& group, const SearchOpts& opts) {
    return clean_result(search_regex_group(patterns, text, name, group, opts));
}

std::optional<Value> html_search_regex_groups(const std::vector<std::string>& patterns,
                                              const std::optional<std::string>& text,
                                              const std::string& name,
                                              const std::vector<std::string>& groups,
                                              const SearchOpts& opts) {
    return clean_result(search_regex_groups(patterns, text, name, groups, opts));
}

// ---- OpenGraph / meta helpers ----

std::vector<std::string> og_regexes(const std::string& prop) {
    // Python content_re, with the trailing (?=\s|/?>) lookahead dropped:
    // the value character class already excludes every terminator, so a
    // greedy match is equivalent (see header).
    std::string content_re =
        R"RE(content=(?:"([^"]+?)"|'([^']+?)'|\s*([^\s"'=<>\`]+)))RE";
    std::string property_re = "(?:name|property)=(?:'og(?:&#x3A;|[:-])" + py_re_escape(prop) +
                              "'|\"og(?:&#x3A;|[:-])" + py_re_escape(prop) +
                              "\"|\\s*og(?:&#x3A;|[:-])" + py_re_escape(prop) + "\\b)";
    std::string tmpl = "<meta[^>]+?%s[^>]+?%s";
    auto fill = [&](const std::string& a, const std::string& b) {
        std::string out = tmpl;
        size_t pos = out.find("%s");
        out.replace(pos, 2, a);
        pos = out.find("%s");
        out.replace(pos, 2, b);
        return out;
    };
    return {fill(property_re, content_re), fill(content_re, property_re)};
}

std::optional<std::string> og_search_property(const std::vector<std::string>& props,
                                              const std::string& html,
                                              const std::optional<std::string>& name,
                                              const SearchOpts& opts) {
    // Hand scan (see og_scan above) instead of the og_regexes()
    // patterns: same matches, no std::regex stack overflow on long
    // content values. Pattern order is preserved: for each prop in
    // order, pattern 1 over the whole page, then pattern 2.
    for (const std::string& p : props) {
        if (auto v = og_scan(html, p, opts.icase)) return unescape_html(*v);
    }
    std::string display = name ? *name : "OpenGraph " + (props.empty() ? std::string() : props[0]);
    if (opts.default_value) {
        if (opts.default_value->is_string())
            return unescape_html(opts.default_value->as_string());
        return std::nullopt;
    }
    if (opts.fatal) throw RegexNotFoundError("Unable to extract " + display);
    if (opts.warn) opts.warn("unable to extract " + display);
    return std::nullopt;
}

std::optional<std::string> og_search_thumbnail(const std::string& html, const SearchOpts& opts) {
    SearchOpts o = opts;
    o.fatal = false;
    return og_search_property({"image"}, html, "thumbnail URL", o);
}

std::optional<std::string> og_search_description(const std::string& html, const SearchOpts& opts) {
    SearchOpts o = opts;
    o.fatal = false;
    return og_search_property({"description"}, html, std::nullopt, o);
}

std::optional<std::string> og_search_title(const std::string& html, const SearchOpts& opts) {
    SearchOpts o = opts;
    o.fatal = false;
    return og_search_property({"title"}, html, std::nullopt, o);
}

std::optional<std::string> og_search_video_url(const std::string& html, const std::string& name,
                                               bool secure, const SearchOpts& opts) {
    std::vector<std::string> props;
    if (secure) props.push_back("video:secure_url");
    props.push_back("video");
    props.push_back("video:url");
    for (const std::string& p : props) {
        if (auto v = og_scan(html, p, opts.icase)) return clean_html(*v);
    }
    if (opts.default_value) {
        if (opts.default_value->is_string()) return clean_html(opts.default_value->as_string());
        return std::nullopt;
    }
    if (opts.fatal) throw RegexNotFoundError("Unable to extract " + name);
    if (opts.warn) opts.warn("unable to extract " + name);
    return std::nullopt;
}

std::optional<std::string> og_search_url(const std::string& html, const SearchOpts& opts) {
    return og_search_property({"url"}, html, std::nullopt, opts);
}

std::optional<std::string> html_extract_title(const std::string& html, const std::string& name,
                                              const SearchOpts& opts) {
    // Hand scan (see title_scan above): a long <title> used to
    // overflow the std::regex stack.
    if (auto v = title_scan(html, opts.icase)) return clean_html(*v);
    if (opts.default_value) {
        if (opts.default_value->is_string()) return clean_html(opts.default_value->as_string());
        return std::nullopt;
    }
    if (opts.warn) opts.warn("unable to extract " + name);
    return std::nullopt;
}

std::optional<std::string> html_search_meta(const std::vector<std::string>& names,
                                            const std::string& html,
                                            const std::optional<std::string>& display_name,
                                            const SearchOpts& opts) {
    // Tag scan (see header): <meta ...> up to the first '>', attributes
    // via extract_attributes, first name in list order wins.
    for (const std::string& want : names) {
        size_t pos = 0;
        while (true) {
            size_t start = find_ci(html, "<meta", pos);
            if (start == std::string::npos) break;
            size_t gt = html.find('>', start);
            if (gt == std::string::npos) break;
            std::string tag = html.substr(start, gt - start + 1);
            pos = gt + 1;
            Value attrs = extract_attributes(tag);
            static const char* kKeys[] = {"itemprop", "name", "property", "id", "http-equiv"};
            bool hit = false;
            for (const char* k : kKeys) {
                const Value* v = attrs.find(k);
                if (v && opt_str_eq(*v, want)) { hit = true; break; }
            }
            if (!hit) continue;
            const Value* content = attrs.find("content");
            if (!content || !content->is_string()) continue;
            auto cleaned = clean_html(content->as_string());
            if (cleaned) return cleaned;
            return std::nullopt;
        }
    }
    SearchOpts o = opts;
    std::string display = display_name ? *display_name : (names.empty() ? std::string() : names[0]);
    if (o.default_value && o.default_value->is_string()) return o.default_value->as_string();
    if (o.default_value) return std::nullopt;
    if (o.fatal) throw RegexNotFoundError("Unable to extract " + display);
    if (o.warn) o.warn("unable to extract " + display);
    return std::nullopt;
}

// ---- Linear HTML scans ----
// Hand-written equivalents of webpage-wide regexes whose
// backreference / tempered-greedy shape made std::regex recurse
// once per character (segfault on tens of KiB; see
// linear_regex.hpp). Each is a single left-to-right scan.

namespace {

// Last occurrence of lit starting in [lo, hi], or npos. The search
// stays inside the range: std::string::rfind would scan the whole
// prefix before lo when the tag contains no candidate, which made
// a page of nested "<script" / "<iframe" starts before one far
// '>' quadratic (140 KiB took ~15 s).
size_t find_last_lit_in_range(const std::string& s, const std::string& lit,
                              size_t lo, size_t hi) {
    if (lo > hi || lo >= s.size()) return std::string::npos;
    if (hi >= s.size()) hi = s.size() - 1;
    for (size_t i = hi + 1; i-- > lo;) {
        if (s.compare(i, lit.size(), lit) == 0) return i;
    }
    return std::string::npos;
}

}  // namespace

std::vector<std::string> ld_json_blocks(const std::string& html) {
    // <script[^>]+type=(["'])application/ld\+json\1[^>]*>([\s\S]*?)</script>
    static const std::string kOpen = "<script";
    static const std::string kType = "type=";
    static const std::string kMime = "application/ld+json";
    static const std::string kClose = "</script>";
    std::vector<std::string> out;
    size_t pos = 0;
    while (true) {
        size_t tag = html.find(kOpen, pos);
        if (tag == std::string::npos) break;
        size_t gt = html.find('>', tag + kOpen.size());
        if (gt == std::string::npos) break;
        // [^>]+type= : at least one non-'>' char between "<script"
        // and "type=", and the whole type attribute inside the tag.
        // The greedy [^>]+ makes the LAST usable type= in the tag
        // win, so scan candidates from the end of the tag.
        bool matched = false;
        size_t content_begin = 0;
        for (size_t t = find_last_lit_in_range(html, kType,
                                               tag + kOpen.size() + 1, gt);
             t != std::string::npos;
             t = find_last_lit_in_range(html, kType,
                                        tag + kOpen.size() + 1, t - 1)) {
            size_t q = t + kType.size();
            if (q >= gt) continue;
            char quote = html[q];
            if (quote != '"' && quote != '\'') continue;
            size_t mime = q + 1;
            if (html.compare(mime, kMime.size(), kMime) != 0) continue;
            size_t after = mime + kMime.size();
            if (after >= gt || html[after] != quote) continue;
            matched = true;
            content_begin = gt + 1;
            break;
        }
        if (!matched) {
            // Skip the whole tag, not just "<script": a nested
            // "<script" inside it could only match through the
            // same type= and the same '>', which would have made
            // this tag match too, so no match is lost. Resuming
            // at tag + 1 rescanned the tag for every nested start
            // (quadratic on "<script" repeated before one '>').
            pos = gt + 1;
            continue;
        }
        size_t close = html.find(kClose, content_begin);
        if (close == std::string::npos) {
            // No closing tag after this block, so no later block
            // can close either; rescanning from each later <script
            // would be quadratic on a page of unclosed blocks.
            break;
        }
        out.push_back(html.substr(content_begin, close - content_begin));
        pos = close + kClose.size();
    }
    return out;
}

std::vector<std::string> data_html_values(const std::string& html) {
    // \bdata-html=(["'])((?:(?!\1).)+)\1
    // '.' excludes line terminators, so the value is non-empty,
    // contains no quote of the opening kind and no \n / \r.
    static const std::string kAttr = "data-html=";
    auto is_word = [](char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
               (c >= '0' && c <= '9') || c == '_';
    };
    std::vector<std::string> out;
    size_t pos = 0;
    while (true) {
        size_t at = html.find(kAttr, pos);
        if (at == std::string::npos) break;
        pos = at + 1;
        if (at > 0 && is_word(html[at - 1])) continue;  // \b
        size_t q = at + kAttr.size();
        if (q >= html.size()) break;
        char quote = html[q];
        if (quote != '"' && quote != '\'') continue;
        size_t begin = q + 1;
        size_t end = begin;
        while (end < html.size() && html[end] != quote &&
               html[end] != '\n' && html[end] != '\r')
            ++end;
        if (end >= html.size() || html[end] != quote || end == begin)
            continue;
        out.push_back(html.substr(begin, end - begin));
        pos = end + 1;
    }
    return out;
}

std::vector<std::string> iframe_src_values(const std::string& html) {
    // <iframe[^>]+\bsrc=["']([^"']+)["']
    // The greedy [^>]+ makes the last usable src= in the tag win.
    static const std::string kOpen = "<iframe";
    static const std::string kSrc = "src=";
    auto is_word = [](char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
               (c >= '0' && c <= '9') || c == '_';
    };
    std::vector<std::string> out;
    size_t pos = 0;
    while (true) {
        size_t tag = html.find(kOpen, pos);
        if (tag == std::string::npos) break;
        size_t gt = html.find('>', tag + kOpen.size());
        // The pattern does not require a closing '>': an
        // unclosed tag at end of input (<iframe src="a") still
        // matches, with [^>]+ running to the end of the text.
        // Breaking here dropped those matches.
        const size_t tag_end =
            gt == std::string::npos ? html.size() : gt;
        bool matched = false;
        size_t match_end = 0;
        for (size_t t = find_last_lit_in_range(html, kSrc,
                                               tag + kOpen.size() + 1, gt);
             t != std::string::npos;
             t = find_last_lit_in_range(html, kSrc,
                                        tag + kOpen.size() + 1, t - 1)) {
            if (is_word(html[t - 1])) continue;  // \b before src
            size_t q = t + kSrc.size();
            if (q >= tag_end) continue;
            char quote = html[q];
            if (quote != '"' && quote != '\'') continue;
            size_t begin = q + 1;
            size_t end = begin;
            while (end < html.size() && html[end] != '"' &&
                   html[end] != '\'')
                ++end;
            if (end >= html.size() || end == begin) continue;
            out.push_back(html.substr(begin, end - begin));
            matched = true;
            match_end = end + 1;
            break;
        }
        // Unmatched: skip the whole tag (see ld_json_blocks; a
        // nested "<iframe" could only match through the same src=
        // and '>', which would have made this tag match too).
        // With no '>' at all there is no later tag to skip to:
        // a nested "<iframe" could only match through a src=
        // this scan already rejected.
        if (!matched && gt == std::string::npos) break;
        pos = matched ? match_end : gt + 1;
    }
    return out;
}

std::optional<std::string> dc_search_uploader(const std::string& html) {
    SearchOpts o;
    o.fatal = false;
    return html_search_meta({"dc.creator"}, html, "uploader", o);
}

std::optional<int> rta_search(const std::string& html) {
    // See http://www.rtalabel.org/index.php?content=howtofaq#single
    {
        RegexMatch m;
        PyRegex re(R"((?i)<meta\s+name="rating"\s+content="RTA-5042-1996-1400-1577-RTA")");
        if (re.search_match(html, m)) return 18;
    }
    std::optional<int> age_limit;
    auto note_age = [&](int age) {
        age_limit = std::max(age_limit.value_or(0), age);
    };
    {
        RegexMatch m;
        PyRegex re(
            R"(Proudly Labeled <a href="http://www\.rtalabel\.org/" title="Restricted to Adults">RTA</a>)");
        if (re.search_match(html, m)) note_age(18);
    }
    // The remaining two markers are scanned by hand instead of with
    // std::regex: libstdc++'s backtracking matcher recurses once per
    // character consumed by [^<]* / \s*, so a page with a long text
    // run (e.g. a ~1.4MB YouTube watch page's inline script, >50k
    // chars without '<') overflowed the stack and segfaulted.
    // >[^<]*you acknowledge you are at least (\d+) years old
    {
        static const std::string kPhrase = "you acknowledge you are at least ";
        static const std::string kSuffix = " years old";
        // Last '>' / '<' before each phrase occurrence, maintained
        // in one forward pass (occurrences only move forward).
        // rfind from each occurrence rescanned the whole prefix
        // when the markers were absent or far behind, which made
        // a page repeating the phrase quadratic.
        size_t scan = 0;
        size_t last_gt = std::string::npos;
        size_t last_lt = std::string::npos;
        for (size_t pos = html.find(kPhrase); pos != std::string::npos;
             pos = html.find(kPhrase, pos + 1)) {
            while (scan < pos) {
                if (html[scan] == '>') last_gt = scan;
                else if (html[scan] == '<') last_lt = scan;
                ++scan;
            }
            if (pos == 0) continue;
            size_t gt = last_gt;
            if (gt == std::string::npos) continue;
            size_t lt = last_lt;
            if (lt != std::string::npos && lt > gt) continue;
            size_t d = pos + kPhrase.size();
            size_t dend = d;
            while (dend < html.size() &&
                   std::isdigit(static_cast<unsigned char>(html[dend])))
                ++dend;
            if (dend == d) continue;
            if (html.compare(dend, kSuffix.size(), kSuffix) != 0) continue;
            int age = 18;
            try {
                age = std::stoi(html.substr(d, dend - d));
            } catch (...) {
                age = 18;
            }
            note_age(age);
            break;
        }
    }
    // >\s*(?:18\s+U(?:\.S\.C\.|SC)\s+)?(?:§+\s*)?2257\b
    {
        auto is_space = [](char c) {
            return c == ' ' || c == '\t' || c == '\n' || c == '\r' ||
                   c == '\f' || c == '\v';
        };
        for (size_t gt = html.find('>'); gt != std::string::npos;
             gt = html.find('>', gt + 1)) {
            size_t p = gt + 1;
            while (p < html.size() && is_space(html[p])) ++p;
            size_t q = p;
            // Optional "18 U.S.C. " / "18 USC " prefix; on failure the
            // regex backtracks to the group being absent.
            if (html.compare(q, 2, "18") == 0) {
                size_t r = q + 2;
                size_t ws = r;
                while (r < html.size() && is_space(html[r])) ++r;
                if (r > ws && r < html.size() && html[r] == 'U') {
                    ++r;
                    size_t tail = std::string::npos;
                    if (html.compare(r, 5, ".S.C.") == 0) tail = r + 5;
                    else if (html.compare(r, 2, "SC") == 0) tail = r + 2;
                    if (tail != std::string::npos) {
                        size_t s = tail;
                        while (s < html.size() && is_space(html[s])) ++s;
                        if (s > tail) q = s;
                    }
                }
            }
            // Optional section signs (UTF-8 C2 A7, repeated) + spaces.
            size_t r = q;
            bool any_section = false;
            while (r + 1 < html.size() &&
                   static_cast<unsigned char>(html[r]) == 0xC2 &&
                   static_cast<unsigned char>(html[r + 1]) == 0xA7) {
                r += 2;
                any_section = true;
            }
            if (any_section) {
                while (r < html.size() && is_space(html[r])) ++r;
                q = r;
            }
            if (html.compare(q, 4, "2257") != 0) continue;
            size_t after = q + 4;
            if (after < html.size() &&
                (std::isalnum(static_cast<unsigned char>(html[after])) ||
                 html[after] == '_'))
                continue;
            note_age(18);
            break;
        }
    }
    return age_limit;
}

std::optional<int> media_rating_search(const std::string& html) {
    SearchOpts o;
    o.fatal = false;
    auto rating = html_search_meta({"rating"}, html, std::nullopt, o);
    if (!rating) return std::nullopt;
    static const std::pair<const char*, int> kTable[] = {
        {"safe for kids", 0}, {"general", 8}, {"14 years", 14}, {"mature", 17}, {"restricted", 19},
    };
    std::string low = lower_str(*rating);
    for (const auto& kv : kTable) {
        if (low == kv.first) return kv.second;
    }
    return std::nullopt;
}

std::optional<int> family_friendly_search(const std::string& html) {
    SearchOpts o;
    o.default_value = Value();
    auto ff = html_search_meta({"isFamilyFriendly"}, html, std::nullopt, o);
    if (!ff) return std::nullopt;
    static const std::pair<const char*, int> kTable[] = {
        {"1", 0}, {"true", 0}, {"0", 18}, {"false", 18},
    };
    std::string low = lower_str(*ff);
    for (const auto& kv : kTable) {
        if (low == kv.first) return kv.second;
    }
    return std::nullopt;
}

std::optional<std::string> twitter_search_player(const std::string& html) {
    SearchOpts o;
    o.fatal = false;
    return html_search_meta({"twitter:player"}, html, "twitter card player", o);
}

// ---- HTML forms ----

static std::string strip_html_comments(const std::string& html) {
    // Python: re.sub(r'<!--(?:(?!<!--).)*-->', '', html) -- the body
    // cannot contain '<!--'; a nested '<!--' restarts the match.
    // The first '-->' found is remembered across restarts: it is
    // still the first one for every nested start whose body would
    // begin at or before it, so a run of nested '<!--' before a
    // single '-->' is one scan, not one rescan per nesting level
    // (20000 nested starts over 80 KiB took ~19 s before).
    std::string out;
    size_t pos = 0;
    size_t known_end = std::string::npos;
    while (pos < html.size()) {
        size_t start = html.find("<!--", pos);
        if (start == std::string::npos) { out += html.substr(pos); break; }
        out += html.substr(pos, start - pos);
        if (known_end == std::string::npos || known_end < start + 4)
            known_end = html.find("-->", start + 4);
        size_t end = known_end;
        if (end == std::string::npos) break;  // unterminated: drop the rest
        size_t nested = html.find("<!--", start + 4);
        if (nested != std::string::npos && nested < end) {
            // The regex would fail here and re-search from the nested start.
            pos = nested;
            continue;
        }
        pos = end + 3;
        known_end = std::string::npos;
    }
    return out;
}

Value hidden_inputs(const std::string& html) {
    std::string cleaned = strip_html_comments(html);
    Value::Object out;
    RegexMatch m;
    PyRegex re(R"((?i)(<input[^>]+>))");
    // Shared budget for the whole scan, as in findall_regex.
    PyRegex::SearchBudget budget = PyRegex::make_budget(
        cleaned.size(), std::chrono::seconds(20));
    size_t off = 0;
    while (re.search_match_from(cleaned, off, m, &budget)) {
        std::string tag = m[1].str();
        off = static_cast<size_t>(m.position()) + m.length();
        Value attrs = extract_attributes(tag);
        const Value* type = attrs.find("type");
        std::string t = (type && type->is_string()) ? type->as_string() : "";
        if (t != "hidden" && t != "submit") continue;
        const Value* name_v = attrs.find("name");
        if (!name_v || !name_v->is_string()) name_v = attrs.find("id");
        const Value* value = attrs.find("value");
        if (!name_v || !name_v->is_string() || !value || !value->is_string()) continue;
        out.push_back({name_v->as_string(), Value(value->as_string())});
    }
    return Value(std::move(out));
}

Value form_hidden_inputs(const std::string& form_id, const std::string& html) {
    std::string pat = "(?is)<form[^>]+?id=([\"'])" + py_re_escape(form_id) +
                      "\\1[^>]*>(?P<form>.+?)</form>";
    auto form = search_regex_group({pat}, html, form_id + " form", "form", SearchOpts{});
    if (!form || !form->is_string()) return Value::object({});
    return hidden_inputs(form->as_string());
}

// ---- Formats ----

void remove_duplicate_formats(Value& formats) {
    if (!formats.is_array()) return;
    std::set<std::string> seen_urls;
    std::set<std::string> seen_fragment_keys;
    Value::Array unique;
    for (const Value& f : formats.as_array()) {
        if (!f.is_object()) { unique.push_back(f); continue; }
        const Value* fragments = f.find("fragments");
        if (fragments && fragments->is_array() && !fragments->as_array().empty()) {
            std::vector<std::string> keys;
            for (const Value& frag : fragments->as_array()) {
                std::string frag_url;
                const Value* u = frag.find("url");
                if (u && u->is_string()) frag_url = u->as_string();
                else {
                    const Value* base = f.find("fragment_base_url");
                    const Value* path = frag.find("path");
                    if (base && base->is_string() && path && path->is_string()) {
                        auto joined = urljoin(base->as_string(), path->as_string());
                        frag_url = joined ? *joined : "";
                    }
                }
                std::string br;
                const Value* byte_range = frag.find("byte_range");
                if (byte_range && byte_range->is_object()) {
                    const Value* s = byte_range->find("start");
                    const Value* e = byte_range->find("end");
                    br = (s ? s->dump() : "null") + "," + (e ? e->dump() : "null");
                }
                keys.push_back(frag_url + "|" + br);
            }
            std::sort(keys.begin(), keys.end());
            std::string key;
            for (const std::string& k : keys) { key += k; key += '\x1f'; }
            if (seen_fragment_keys.insert(key).second) unique.push_back(f);
        } else if (fragments && !fragments->is_null() && !fragments->is_array()) {
            // Not a list: Python keeps it when callable; no callables exist
            // in the C++ data model, so keep it (conservative).
            unique.push_back(f);
        } else {
            const Value* url = f.find("url");
            std::string u = (url && url->is_string()) ? url->as_string() : "";
            if (seen_urls.insert(u).second) unique.push_back(f);
        }
    }
    formats = Value(std::move(unique));
}

// ---- URLs / IDs / titles ----

std::string proto_relative_url(const std::string& url, const std::string& scheme) {
    std::string s = scheme;
    if (!s.empty() && s.back() == ':') s.pop_back();
    auto out = sanitize_url(url, s);
    return out ? *out : url;
}

std::string generic_id(const std::string& url) {
    std::string u = url;
    while (!u.empty() && u.back() == '/') u.pop_back();
    size_t slash = u.rfind('/');
    std::string last = slash == std::string::npos ? u : u.substr(slash + 1);
    size_t dot = last.rfind('.');
    if (dot != std::string::npos) last = last.substr(0, dot);
    return url_unquote(last);
}

std::optional<std::string> generic_title(const std::string& url, const std::string& webpage,
                                         const std::optional<std::string>& def) {
    if (auto t = og_search_title(webpage)) return t;
    if (auto t = html_extract_title(webpage)) return t;
    auto base = url_basename(url);
    {
        std::string stem = base;
        size_t dot = stem.rfind('.');
        if (dot != std::string::npos) stem = stem.substr(0, dot);
        std::string title = url_unquote(stem);
        if (!title.empty()) return title;
    }
    return def;
}

// ---- Coercion ----

std::optional<long long> ie_int(const Value& v, const std::string& name, bool fatal,
                                WarnFn warn, double scale, std::optional<long long> def) {
    auto res = int_or_none(v, scale, def);
    if (res) return res;
    std::string msg = "Failed to extract " + name + ": Could not parse value " + v.dump();
    if (fatal) throw ExtractorError(msg);
    if (warn) warn(msg);
    return std::nullopt;
}

std::optional<double> ie_float(const Value& v, const std::string& name, bool fatal,
                               WarnFn warn, double scale, double invscale,
                               std::optional<double> def) {
    auto res = float_or_none(v, scale, invscale, def);
    if (res) return res;
    std::string msg = "Failed to extract " + name + ": Could not parse value " + v.dump();
    if (fatal) throw ExtractorError(msg);
    if (warn) warn(msg);
    return std::nullopt;
}

// ---- Subtitles ----

Value merge_subtitle_items(const Value& list1, const Value& list2) {
    std::set<std::string> seen;
    Value::Array out;
    auto add = [&](const Value& item) {
        std::string key;
        if (item.is_object()) {
            const Value* u = item.find("url");
            const Value* d = item.find("data");
            key = (u ? u->dump() : "null") + "\x1f" + (d ? d->dump() : "null");
        }
        if (seen.insert(key).second) out.push_back(item);
    };
    if (list1.is_array()) for (const Value& item : list1.as_array()) add(item);
    if (list2.is_array()) for (const Value& item : list2.as_array()) add(item);
    return Value(std::move(out));
}

Value merge_subtitles(const std::vector<Value>& dicts, const Value& target) {
    Value out = target.deep_copy();
    for (const Value& d : dicts) {
        if (!d.is_object()) continue;
        for (const auto& kv : d.as_object()) {
            const Value* cur = out.find(kv.first);
            Value merged = merge_subtitle_items(cur ? *cur : Value::array({}), kv.second);
            out.set(kv.first, std::move(merged));
        }
    }
    return out;
}

// ---- Availability ----

std::optional<std::string> availability(const std::optional<bool>& is_private,
                                        const std::optional<bool>& needs_premium,
                                        const std::optional<bool>& needs_subscription,
                                        const std::optional<bool>& needs_auth,
                                        const std::optional<bool>& is_unlisted) {
    bool all_known = is_private && needs_premium && needs_subscription && needs_auth && is_unlisted;
    if (is_private && *is_private) return "private";
    if (needs_premium && *needs_premium) return "premium_only";
    if (needs_subscription && *needs_subscription) return "subscriber_only";
    if (needs_auth && *needs_auth) return "needs_auth";
    if (is_unlisted && *is_unlisted) return "unlisted";
    if (all_known) return "public";
    return std::nullopt;
}

// ---- Chapters ----

namespace {
// Python repr of a chapter start (float: integral values keep ".0",
// except the int 0 sentinel) / of duration (int from lengthSeconds).
std::string py_num(double v, bool as_float) {
    if (v == std::trunc(v) && std::fabs(v) < 9e15) {
        std::string s = std::to_string(static_cast<long long>(v));
        if (as_float && v != 0) s += ".0";
        return s;
    }
    char buf[64];
    auto r = std::to_chars(buf, buf + sizeof buf, v);
    if (r.ec == std::errc()) return std::string(buf, r.ptr);
    std::snprintf(buf, sizeof buf, "%.17g", v);
    return buf;
}
}  // namespace

std::optional<Value> extract_chapters_helper(
    const std::vector<std::pair<std::optional<double>,
                                std::optional<std::string>>>& chapter_list,
    const std::optional<double>& duration, bool strict, WarnFn warn) {
    if (!duration || *duration == 0) return std::nullopt;
    auto list = chapter_list;
    if (!strict) {
        std::stable_sort(list.begin(), list.end(),
                         [](const auto& a, const auto& b) {
                             return a.first.value_or(0) < b.first.value_or(0);
                         });
    }
    struct Chapter {
        double start;
        std::optional<std::string> title;
    };
    std::vector<Chapter> chapters = {{0, std::nullopt}};
    for (size_t idx = 0; idx < list.size(); ++idx) {
        const auto& [start, title] = list[idx];
        if (!start) {
            if (warn) warn("Incomplete chapter " + std::to_string(idx));
        } else if (chapters.back().start <= *start && *start <= *duration) {
            chapters.push_back({*start, title});
        } else {
            bool dup = false;
            for (const auto& c : chapters) {
                if (c.start == *start && c.title == title) { dup = true; break; }
            }
            if (!dup && warn) {
                std::string issue =
                    *start > *duration
                        ? py_num(*start, true) + " > " + py_num(*duration, false)
                        : py_num(*start, true) + " < " +
                              py_num(chapters.back().start, true);
                warn("Invalid start time (" + issue + ") for chapter \"" +
                     title.value_or("None") + "\"");
            }
        }
    }
    Value::Array out;
    for (size_t i = 1; i < chapters.size(); ++i) {
        out.push_back(Value::object(
            {{"start_time", Value(chapters[i].start)},
             {"title", chapters[i].title ? Value(*chapters[i].title) : Value()}}));
    }
    return Value(std::move(out));
}

std::optional<Value> extract_chapters_from_description(const std::string& description,
                                                       const std::optional<double>& duration,
                                                       WarnFn warn) {
    if (!duration || *duration == 0) return std::nullopt;
    const std::string dur_re = R"((?:\d+:)?\d{1,2}:\d{2})";
    // Python: re.findall(r'(?m)^\s*(%s)\b\W*\s(%s)\s*$' % ...).
    // PyRegex has no (?m), so try each line start against the
    // remaining text: ^ anchors at the suffix start, \s/\W may
    // cross newlines (bare timestamp line -> next line is the
    // title), '.' may not, and the trailing (?:\n|$) stands in for
    // (?m)$. Matches are non-overlapping, leftmost first, exactly
    // like findall: after a match, scanning resumes at its end.
    auto find_all = [&](const std::string& pat, bool duration_first) {
        std::vector<std::pair<std::optional<double>, std::optional<std::string>>>
            found;
        PyRegex re(pat);
        size_t pos = 0;  // current line start
        while (pos <= description.size()) {
            RegexMatch m;
            if (re.search_match(description.substr(pos), m) &&
                m.position() == 0 && m.size() > 2) {
                std::string d = duration_first ? m[1].str() : m[2].str();
                std::string t = duration_first ? m[2].str() : m[1].str();
                found.push_back({parse_duration(d), t});
                size_t end = pos + static_cast<size_t>(m.length());
                if (end <= pos) break;  // cannot happen: pattern eats >= 1
                // Resume at the first line start at or after match end
                // (the pattern consumes the terminating newline, so
                // end is normally itself a line start or EOF).
                if (end >= description.size()) break;
                if (end > 0 && description[end - 1] == '\n') {
                    pos = end;
                } else {
                    size_t nl = description.find('\n', end);
                    if (nl == std::string::npos) break;
                    pos = nl + 1;
                }
            } else {
                size_t nl = description.find('\n', pos);
                if (nl == std::string::npos) break;
                pos = nl + 1;
            }
        }
        return found;
    };
    // PyRegex classes are ASCII byte classes: a literal \W would
    // eat UTF-8 title bytes (Japanese titles vanished into the
    // separator). Restrict the separator to ASCII non-word bytes
    // plus U+3000 (Python \s); a title starting with an emoji
    // keeps it, where Python's \W* would swallow it (residual).
    const std::string sep = "[^\\w\\x80-\\xFF]*(?:\\s|\\xE3\\x80\\x80)";
    std::string pat1 = "^\\s*(" + dur_re + ")" + sep + "(.+?)\\s*(?:\\n|$)";
    std::string pat2 = "^\\s*(.+?)" + sep + "(" + dur_re + ")\\s*(?:\\n|$)";
    // strict=False upstream reports via write_debug, not
    // report_warning, so warn is intentionally not forwarded.
    (void)warn;
    auto r1 = extract_chapters_helper(find_all(pat1, true), duration, false);
    if (r1 && r1->is_array() && !r1->as_array().empty()) return r1;
    auto r2 = extract_chapters_helper(find_all(pat2, false), duration, false);
    if (r2 && r2->is_array() && !r2->as_array().empty()) return r2;
    return r1 ? r1 : r2;
}

// ---- JSON ----

// parse_json_ie used to call the plain, unbounded parse_json:
// a webpage-capped 64 MiB "[0,0,0,...]" built ~32M Values
// (gigabytes) before any manifest budget saw it.  Parse with
// the construction budget instead: per document the devalue
// limits (1M nodes / 64 MiB of decoded strings), drawn from
// the ambient extraction budget's shared JSON pool when one
// is installed, so successive documents -- and the
// ignore_extra retries below, including failed attempts --
// cannot each spend a fresh allowance.  Outside an
// extraction the per-document cap still bounds a single
// parse.  Exceeding the budget throws std::invalid_argument
// like a malformed document, so fatal/warn handling in
// parse_json_ie is unchanged.  Exported as parse_json_capped
// for the direct untrusted-input parses that do not go
// through parse_json_ie (archive.org playlist attribute,
// RTP atob array): same caps, same shared pool.
Value parse_json_capped(const std::string& text) {
    ManifestBudgetPtr budget = ambient_manifest_budget();
    long long max_nodes = ManifestBudget::kMaxJsonNodesPerDocument;
    long long max_bytes =
        ManifestBudget::kMaxJsonStringBytesPerDocument;
    if (budget) {
        max_nodes = std::min(max_nodes, budget->json_nodes_left);
        max_bytes =
            std::min(max_bytes, budget->json_string_bytes_left);
    }
    size_t nodes_used = 0;
    size_t bytes_used = 0;
    try {
        Value v = parse_json_budgeted(
            text, static_cast<size_t>(std::max<long long>(max_nodes, 0)),
            static_cast<size_t>(std::max<long long>(max_bytes, 0)),
            &nodes_used, &bytes_used);
        if (budget)
            budget->charge_json(static_cast<long long>(nodes_used),
                                static_cast<long long>(bytes_used));
        return v;
    } catch (...) {
        if (budget)
            budget->charge_json(static_cast<long long>(nodes_used),
                                static_cast<long long>(bytes_used));
        throw;
    }
}

std::optional<Value> parse_json_ie(const std::string& json_string,
                                   const std::optional<std::string>& video_id,
                                   const JsonTransform& transform, bool fatal,
                                   const std::string& errnote, bool ignore_extra,
                                   WarnFn warn) {
    std::string src = transform ? transform(json_string) : json_string;
    auto fail = [&](const std::string& why) -> std::optional<Value> {
        std::string msg = errnote.empty() ? "Failed to parse JSON" : errnote;
        if (video_id) msg += " (" + *video_id + ")";
        msg += ": " + why;
        if (fatal) throw ExtractorError(msg);
        if (warn) warn(msg);
        return std::nullopt;
    };
    try {
        return parse_json_capped(src);
    } catch (const std::exception& e) {
        if (!ignore_extra) return fail(e.what());
        // ignore_extra (Python: raw_decode, first JSON value only):
        // truncate at the end of the first balanced value, then retry.
        size_t start = src.find_first_not_of(" \t\r\n");
        if (start != std::string::npos && (src[start] == '{' || src[start] == '[')) {
            char open = src[start];
            char close = open == '{' ? '}' : ']';
            int depth = 0;
            bool in_str = false;
            bool esc = false;
            for (size_t i = start; i < src.size(); ++i) {
                char c = src[i];
                if (in_str) {
                    if (esc) esc = false;
                    else if (c == '\\') esc = true;
                    else if (c == '"') in_str = false;
                    continue;
                }
                if (c == '"') in_str = true;
                else if (c == open) ++depth;
                else if (c == close && --depth == 0) {
                    try {
                        return parse_json_capped(src.substr(0, i + 1));
                    } catch (const std::exception&) {
                        break;
                    }
                }
            }
        }
        // Legacy fallback: retry with the text truncated at the last '}'.
        size_t last = src.rfind('}');
        if (last != std::string::npos && last + 1 < src.size()) {
            try {
                return parse_json_capped(src.substr(0, last + 1));
            } catch (const std::exception&) {
                // fall through to the failure path
            }
        }
        return fail(e.what());
    }
}

Value search_json(const std::string& start_pattern, const std::optional<std::string>& text,
                  const std::string& name, const std::optional<std::string>& video_id,
                  const std::string& end_pattern, const std::string& contains_pattern,
                  bool fatal, const std::optional<Value>& def,
                  const JsonTransform& transform, WarnFn warn) {
    bool has_default = def.has_value();
    Value default_value = has_default ? *def : Value::object({});
    bool use_fatal = has_default ? false : fatal;
    std::string pat = "(?:" + start_pattern + ")\\s*(?P<json>" + contains_pattern +
                      ")\\s*(?:" + end_pattern + ")";
    SearchOpts o;
    o.fatal = use_fatal;
    o.warn = warn;
    if (has_default) o.default_value = Value();
    auto json_string = search_regex_group({pat}, text, name, "json", o);
    if (!json_string || !json_string->is_string() || json_string->as_string().empty()) {
        return default_value;
    }
    auto parsed = parse_json_ie(json_string->as_string(), video_id, transform,
                                /*fatal=*/false, "", true, /*warn=*/nullptr);
    if (!parsed) {
        if (use_fatal) {
            throw ExtractorError("Unable to extract " + name + " - Failed to parse JSON");
        }
        if (!has_default && warn) warn("Unable to extract " + name + " - Failed to parse JSON");
        return default_value;
    }
    return *parsed;
}

Value search_nextjs_data(const std::string& webpage,
                         const std::optional<std::string>& video_id,
                         bool fatal, const std::optional<Value>& def, WarnFn warn) {
    std::optional<Value> d = def;
    if (d && d->is_string() && d->as_string() == "{}") {
        if (warn) warn("using `default='{}'` is deprecated, use `default={}` instead");
        d = Value::object({});
    }
    return search_json(R"(<script[^>]+id=[\'"]__NEXT_DATA__[\'"][^>]*>)", webpage,
                       "next.js data", video_id, "</script>", R"({(?s:.+)})", fatal, d, nullptr, warn);
}

}  // namespace ytdlp
