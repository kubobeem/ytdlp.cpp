#include "extractor_manifests.hpp"

#include <algorithm>
#include <climits>
#include <cmath>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <list>
#include <memory>
#include <set>
#include <string_view>
#include <unordered_map>
#include <unordered_set>

#include "extractor_common.hpp"
#include "iso639_map.hpp"
#include "pp_metadataparser.hpp"  // PyRegex
#include "utils_date.hpp"
#include "utils_html.hpp"
#include "utils_misc.hpp"
#include "utils_parse.hpp"
#include "utils_url.hpp"

namespace ytdlp {
namespace {

// ---- small local helpers ----

std::string trim_str(const std::string& s) {
    size_t b = s.find_first_not_of(" \t\r\n");
    if (b == std::string::npos) return "";
    size_t e = s.find_last_not_of(" \t\r\n");
    return s.substr(b, e - b + 1);
}

// Manifest numbers (bandwidth, width, duration, ...) are short.
// A value far longer than any number is not parsed -- and, just
// as importantly, not copied into a Value per representation /
// track before the budget has charged for it.
constexpr size_t kMaxNumericAttrBytes = 128;
const std::string* attr_ptr(const XmlNode& node, const char* name);
std::optional<long long> ion_attr(const XmlNode& node, const char* name,
                                  double scale = 1) {
    const std::string* s = attr_ptr(node, name);
    if (!s || s->size() > kMaxNumericAttrBytes) return std::nullopt;
    return int_or_none(Value(*s), scale);
}
std::optional<long long> ion_str(const std::optional<std::string>& s, double scale = 1) {
    if (!s || s->size() > kMaxNumericAttrBytes) return std::nullopt;
    return int_or_none(Value(*s), scale);
}
std::optional<double> fon_str(const std::optional<std::string>& s, double scale = 1,
                              double invscale = 1) {
    if (!s || s->size() > kMaxNumericAttrBytes) return std::nullopt;
    return float_or_none(Value(*s), scale, invscale);
}
std::optional<std::string> obj_str(const Value& v, const char* key) {
    const Value* f = v.find(key);
    return (f && f->is_string()) ? std::optional<std::string>(f->as_string()) : std::nullopt;
}
Value str_or_null(const std::optional<std::string>& s) {
    return s ? Value(*s) : Value();
}
Value num_or_null(const std::optional<double>& d) {
    return d ? Value(*d) : Value();
}
Value ll_or_null(const std::optional<long long>& v) {
    return v ? Value(static_cast<double>(*v)) : Value();
}
long long clamp_ll_from_double(double v);  // defined with the MPD helpers below
bool starts_with(const std::string& s, const std::string& p) {
    return s.rfind(p, 0) == 0;
}
bool starts_with_http(const std::string& s) {
    return starts_with(s, "http://") || starts_with(s, "https://");
}
// urllib.parse.urljoin (never nullopt in Python; here fall back to rel).
std::string join_url(const std::string& base, const std::string& rel) {
    auto r = urljoin(base, rel);
    return r ? *r : rel;
}
std::string base_url_of(const std::string& url) {
    try {
        return base_url(url);
    } catch (...) {
        return "";
    }
}
std::optional<std::string> det_ext(const std::string& url) {
    return determine_ext(url, std::nullopt);
}
std::string strip_qmarks(const std::string& s) {
    // Python str.strip('?'): strip leading/trailing '?' characters.
    size_t b = s.find_first_not_of('?');
    if (b == std::string::npos) return "";
    size_t e = s.find_last_not_of('?');
    return s.substr(b, e - b + 1);
}
// re.sub with a PyRegex pattern; returns the replaced string.
std::string re_sub(const std::string& pattern, const std::string& repl,
                   const std::string& text) {
    try {
        PyRegex rx(pattern);
        return rx.subn(repl, text).first;
    } catch (...) {
        return text;
    }
}
bool re_search(const std::string& pattern, const std::string& text,
               std::map<std::string, std::string>* groups = nullptr) {
    try {
        PyRegex rx(pattern);
        if (groups) return rx.search(text, *groups);
        RegexMatch m;
        return rx.search_match(text, m);
    } catch (...) {
        return false;
    }
}
// _xpath_ns: prefix each non-empty, non-'.' segment with {ns}.
std::string xpath_ns(const std::string& path, const std::optional<std::string>& ns) {
    if (!ns || ns->empty()) return path;
    std::string out;
    size_t start = 0;
    bool first = true;
    while (true) {
        size_t slash = path.find('/', start);
        std::string seg = path.substr(start, slash == std::string::npos ? std::string::npos : slash - start);
        if (!first) out += '/';
        first = false;
        if (seg.empty() || seg == ".") out += seg;
        else out += "{" + *ns + "}" + seg;
        if (slash == std::string::npos) break;
        start = slash + 1;
    }
    return out;
}
// Python: _parse_smil_namespace / MPD namespace: ^\{([^}]+)?\}TAG$ (case-insensitive).
std::optional<std::string> root_namespace(const XmlNode& doc, const std::string& tag) {
    if (doc.local.size() != tag.size()) return std::nullopt;
    for (size_t i = 0; i < tag.size(); ++i)
        if (std::tolower(static_cast<unsigned char>(doc.local[i])) !=
            std::tolower(static_cast<unsigned char>(tag[i])))
            return std::nullopt;
    if (doc.ns.empty()) return std::nullopt;
    return doc.ns;
}

// Apply the parse_codecs result to a format dict (Python: **codecs).
// Python's parse_codecs fills the missing side with 'none' and always
// includes dynamic_range (null when no HDR codec); the C++
// ParseCodecsResult leaves them empty, so fill them here.
void apply_codecs(Value& f, const ParseCodecsResult& c) {
    if (!c.present) return;
    f.set("vcodec", Value(c.vcodec.value_or("none")));
    f.set("acodec", Value(c.acodec.value_or("none")));
    if (c.scodec) f.set("scodec", Value(*c.scodec));
    f.set("dynamic_range", c.dynamic_range ? Value(*c.dynamic_range) : Value());
}

ManifestOpts sub_opts(const ManifestOpts& o) {
    ManifestOpts s = o;
    s.fatal = false;
    return s;
}

// The shared budget for these deps, created on first use so
// sub-manifests reached through the same deps share one pool.
ManifestBudgetPtr budget_of(const ManifestDeps& deps) {
    return manifest_budget_or_new(deps.budget);
}

// Cap on a BaseURL (MPD element text, F4M baseURL): it is a
// directory URL, and every format built under it retains a copy,
// so a shared ~1 MB BaseURL with 1000 representations retained
// ~1 GB.  32 KiB is far above any real (even signed) base URL;
// past it the format is skipped rather than retained.
constexpr size_t kMaxBaseUrlBytes = 32768;

// 128-bit FNV-1a pair, for dedup/stream-number keys over long
// shared strings: keying a std::set/map by the string itself
// retains another full copy of every distinct URL (and compares
// long keys repeatedly), which is the same amplification the
// budget exists to stop.  Two independent 64-bit hashes make an
// accidental collision negligible; a collision would only merge
// two dedup/stream-number entries.
struct Hash128 {
    uint64_t a = 0, b = 0;
    bool operator==(const Hash128& o) const { return a == o.a && b == o.b; }
};
struct Hash128Hasher {
    size_t operator()(const Hash128& h) const {
        return static_cast<size_t>(h.a ^ (h.b << 1));
    }
};
Hash128 hash128_of(std::string_view sv) {
    uint64_t a = 1469598103934665603ULL, b = 1099511628211ULL ^ 0x9e3779b97f4a7c15ULL;
    for (unsigned char c : sv) {
        a = (a ^ c) * 1099511628211ULL;
        b = (b ^ (c + 0x9e3779b97f4a7c15ULL + (b << 6) + (b >> 2))) *
            14029467366897019727ULL;
    }
    a ^= sv.size() + 0x9e3779b97f4a7c15ULL;
    b ^= sv.size() * 0xbf58476d1ce4e5b9ULL;
    return {a, b};
}

// Attribute value without copying it (XmlNode::attr copies);
// nullptr when absent.  The pointer borrows from the XML tree.
const std::string* attr_ptr(const XmlNode& node, const char* name) {
    // attrib.find(name) constructs a temporary XmlSharedString
    // key (a heap allocation) for every lookup, and manifest
    // parsing does ~15 lookups per representation/track.
    // Elements carry a handful of attributes, so scan them in
    // place; fall back to the map for attribute-heavy elements.
    if (node.attrib.size() <= 16) {
        for (const auto& kv : node.attrib)
            if (kv.first.str() == name) return &kv.second;
        return nullptr;
    }
    auto it = node.attrib.find(name);
    return it == node.attrib.end() ? nullptr : &it->second;
}
long long size_of(const std::string* s) {
    return s ? static_cast<long long>(s->size()) : 0;
}
long long size_of(const std::optional<std::string>& s) {
    return s ? static_cast<long long>(s->size()) : 0;
}

// Move-append sub-manifest formats (inserting by copy duplicated
// every retained string of every sub-format).
void append_formats(std::vector<Value>& out, std::vector<Value>&& sub) {
    out.reserve(out.size() + sub.size());
    for (Value& f : sub) out.push_back(std::move(f));
}

}  // namespace

// ---- shared download ----

std::optional<std::pair<XmlNode, std::string>> download_xml_doc(
    const WebpageFetcher& fetch, const std::string& url,
    const std::optional<std::string>& video_id, bool fatal, bool fix_ampersands,
    ManifestBudgetPtr budget, WarnFn2 warn, ManifestKind expected) {
    if (!budget) budget = ambient_manifest_budget();
    // Fetch once (the budgeted fetch carries the final URL
    // after redirects, like Python's urlh.url, and charges
    // the hop and the document bytes to the shared pool);
    // parse the body as XML.
    auto handle = request_webpage_budgeted(
        fetch, url, video_id, std::nullopt, fatal, std::nullopt,
        {}, {}, budget, warn, expected);
    if (!handle) return std::nullopt;
    std::string text = std::move(handle->content);
    if (fix_ampersands) text = trim_str(fix_xml_ampersands(text));
    auto doc = parse_xml(text);
    if (!doc) {
        if (fatal) throw ExtractorError("Failed to parse XML", false, "", video_id);
        return std::nullopt;
    }
    return std::make_pair(std::move(*doc), handle->final_url);
}

// ---- F4M ----

std::vector<Value> parse_f4m_formats(const XmlNode& manifest,
                                     const std::string& manifest_url,
                                     const std::optional<std::string>& video_id,
                                     const ManifestDeps& deps,
                                     const ManifestOpts& opts) {
    bool fatal = opts.fatal && !deps.ignore_no_formats_error;
    // A media entry can point at another F4M manifest, which
    // can point back: cap the nesting depth explicitly instead
    // of relying on the byte budget (a tiny self-referential
    // manifest hops ~100k times before that binds, overflowing
    // the stack first).
    ManifestBudgetPtr budget = budget_of(deps);
    ManifestDepthGuard depth(budget);
    if (!depth.ok()) {
        if (deps.warn)
            deps.warn("F4M manifest nesting too deep; ignoring it");
        return {};
    }
    // Akamai playerVerificationChallenge: unsupported, bail out.
    const XmlNode* pv = manifest.find_child("{http://ns.adobe.com/f4m/1.0}pv-2.0");
    if (pv && pv->text.find(';') != std::string::npos) {
        std::string challenge = pv->text.substr(0, pv->text.find(';'));
        if (!trim_str(challenge).empty()) return {};
    }

    std::vector<Value> formats;
    std::string manifest_version = "1.0";
    auto media_nodes = manifest.find_children("{http://ns.adobe.com/f4m/1.0}media");
    if (media_nodes.empty()) {
        manifest_version = "2.0";
        media_nodes = manifest.find_children("{http://ns.adobe.com/f4m/2.0}media");
    }
    // remove_encrypted_media (downloader/f4m.py).
    std::vector<const XmlNode*> kept;
    for (const XmlNode* n : media_nodes) {
        if (n->attrib.count("drmAdditionalHeaderId") ||
            n->attrib.count("drmAdditionalHeaderSetId"))
            continue;
        kept.push_back(n);
    }
    media_nodes = kept;
    if (media_nodes.empty()) return formats;

    // get_base_url (downloader/f4m.py): xpath_text baseURL, stripped.
    // Measured in place first: copying (and trimming) a possibly
    // huge baseURL text before the cap check below paid the
    // allocation the cap exists to refuse, once per nesting level.
    std::optional<std::string> manifest_base_url;
    {
        // xpath_text([1.0, 2.0], default=None): the first
        // element present wins, even when its text is empty
        // (then the result is None); it does not fall through
        // to the 2.0 element.
        const XmlNode* base_el =
            manifest.find_child("{http://ns.adobe.com/f4m/1.0}baseURL");
        if (!base_el)
            base_el =
                manifest.find_child("{http://ns.adobe.com/f4m/2.0}baseURL");
        if (base_el && !base_el->text.empty()) {
            const std::string& text = base_el->text;
            size_t b = text.find_first_not_of(" \t\r\n");
            size_t e = text.find_last_not_of(" \t\r\n");
            size_t trimmed =
                b == std::string::npos ? 0 : e - b + 1;
            // Every media format retains a copy of the base URL
            // (in both url and manifest_url); an over-long shared
            // base is the amplification, so refuse it instead of
            // copying it per media.
            if (trimmed > kMaxBaseUrlBytes) {
                if (deps.warn)
                    deps.warn("F4M baseURL is implausibly long; "
                              "ignoring the manifest");
                return formats;
            }
            manifest_base_url =
                trimmed ? text.substr(b, trimmed) : std::string();
        }
    }

    const XmlNode* bootstrap_info = manifest.find_child_any(
        {"{http://ns.adobe.com/f4m/1.0}bootstrapInfo",
         "{http://ns.adobe.com/f4m/2.0}bootstrapInfo"});

    std::optional<std::string> vcodec;
    {
        // Same xpath_text first-element-wins rule as baseURL.
        const XmlNode* mime_el =
            manifest.find_child("{http://ns.adobe.com/f4m/1.0}mimeType");
        if (!mime_el)
            mime_el =
                manifest.find_child("{http://ns.adobe.com/f4m/2.0}mimeType");
        if (mime_el && starts_with(mime_el->text, "audio/"))
            vcodec = "none";
    }

    // Python reassigns manifest_url for every set-level media
    // entry, so a later relative entry resolves against the
    // previous entry's resolved URL (its directory), not the
    // original manifest URL, when there is no baseURL.  Keep
    // that resolved URL across iterations; until the first
    // entry resolves, borrow manifest_url without copying it
    // (a long signed URL copied per entry before any charge
    // was the amplification the budget exists to stop).
    std::optional<std::string> resolved_url;
    // int_or_none via Python int(): underscores between digits
    // are accepted (int('8_00') == 800); py_int rejects them.
    auto ion_f4m_attr = [](const XmlNode& node, const char* name) {
        const std::string* s = attr_ptr(node, name);
        if (!s || s->size() > kMaxNumericAttrBytes) return ion_attr(node, name);
        if (s->find('_') == std::string::npos) return ion_attr(node, name);
        std::string cleaned;
        cleaned.reserve(s->size());
        for (size_t k = 0; k < s->size(); ++k) {
            if ((*s)[k] == '_') {
                bool prev_digit =
                    k > 0 && std::isdigit(static_cast<unsigned char>((*s)[k - 1]));
                bool next_digit = k + 1 < s->size() &&
                                  std::isdigit(static_cast<unsigned char>((*s)[k + 1]));
                if (!prev_digit || !next_digit) return ion_attr(node, name);
                continue;
            }
            cleaned += (*s)[k];
        }
        return int_or_none(Value(cleaned));
    };
    for (size_t i = 0; i < media_nodes.size(); ++i) {
        const XmlNode& media_el = *media_nodes[i];
        auto tbr = ion_f4m_attr(media_el, "bitrate");
        auto width = ion_f4m_attr(media_el, "width");
        auto height = ion_f4m_attr(media_el, "height");
        // Python: join_nonempty(f4m_id, tbr or i), and
        // join_nonempty drops falsy values, so a missing/zero
        // bitrate at index 0 yields just f4m_id (or '').
        std::optional<std::string> id_part;
        if (tbr && *tbr != 0)
            id_part = std::to_string(*tbr);
        else if (i != 0)
            id_part = std::to_string(i);
        std::string format_id = join_nonempty({opts.f4m_id, id_part}, "-");
        std::string cur_manifest_url;
        if (!bootstrap_info) {
            const std::string* media_url_ptr = nullptr;
            if (manifest_version == "2.0")
                media_url_ptr = attr_ptr(media_el, "href");
            if (!media_url_ptr) media_url_ptr = attr_ptr(media_el, "url");
            if (!media_url_ptr || media_url_ptr->empty()) continue;
            // Charge the hop before copying the shared base/media
            // URL into cur_manifest_url (and possibly fetching a
            // sub-manifest): nested f4m/m3u8 hops draw from the
            // same budget, so a self-referential manifest chain
            // exhausts it instead of recursing without bound.
            // Direct formats below charge their own slot; the
            // sub-parsers charge theirs.
            const std::string& prev_url =
                resolved_url ? *resolved_url : manifest_url;
            long long hop_bytes =
                size_of(manifest_base_url) +
                static_cast<long long>(media_url_ptr->size()) +
                static_cast<long long>(prev_url.size());
            if (!budget->take_retained(deps.warn, hop_bytes)) continue;
            std::optional<std::string> media_url = *media_url_ptr;
            cur_manifest_url =
                starts_with_http(*media_url)
                    ? *media_url
                    : ((manifest_base_url && !manifest_base_url->empty()
                            ? *manifest_base_url
                            : [&] {
                                  size_t slash = prev_url.rfind('/');
                                  return slash == std::string::npos
                                             ? prev_url
                                             : prev_url.substr(0, slash);
                              }()) +
                       "/" + *media_url);
            // Python's manifest_url reassignment: this entry's
            // resolved URL is the next entry's resolution base,
            // including f4m/m3u8 sub-manifest entries.
            resolved_url = cur_manifest_url;
            auto ext = det_ext(cur_manifest_url);
            // A sub-manifest entry's fetch charges one hop
            // plus its bytes inside extract_f4m_formats /
            // extract_m3u8_formats (request_webpage_budgeted),
            // on top of the retained-byte charge above: that
            // charge is ~512 bytes for a tiny entry, so a
            // branching chain of tiny manifests (depth-capped,
            // but unbounded in total) fetched ~100k manifests
            // before it bound.  Refused a hop, the sub-parse
            // returns no formats and the entry is not demoted
            // to a direct format below.
            if (ext && *ext == "f4m") {
                // Python recurses with fatal=fatal (not forced
                // False) and does not pass m3u8_id down.
                ManifestOpts sub = opts;
                sub.fatal = fatal;
                sub.m3u8_id = std::nullopt;
                auto f4m_formats = extract_f4m_formats(deps.fetch, cur_manifest_url,
                                                       video_id, deps, sub);
                if (f4m_formats.size() == 1) {
                    Value& f = f4m_formats[0];
                    // Python: f.update({'tbr': f.get('tbr') or tbr, ...})
                    // (falsy values fall back to the parent's).
                    auto or_parent = [](Value& f, const char* key,
                                        const std::optional<long long>& parent) {
                        const Value* v = f.find(key);
                        if (v && v->is_number() && v->as_number() != 0) return;
                        f.set(key, parent ? Value(static_cast<double>(*parent)) : Value());
                    };
                    or_parent(f, "tbr", tbr);
                    or_parent(f, "width", width);
                    or_parent(f, "height", height);
                    // Python: format_id kept unless tbr is truthy.
                    if (tbr && *tbr != 0) f.set("format_id", Value(format_id));
                    f.set("vcodec", str_or_null(vcodec));
                }
                append_formats(formats, std::move(f4m_formats));
                continue;
            }
            if (ext && *ext == "m3u8") {
                M3u8Opts mo;
                mo.ext = "mp4";
                mo.preference = opts.preference;
                mo.quality = opts.quality;
                mo.m3u8_id = opts.m3u8_id;
                mo.fatal = fatal;
                mo.budget = budget;
                auto sub = extract_m3u8_formats(deps.fetch, cur_manifest_url, video_id,
                                                mo, std::nullopt, std::nullopt, {}, {},
                                                deps.warn);
                append_formats(formats, std::move(sub));
                continue;
            }
        }
        // url and manifest_url both retain cur_manifest_url
        // (the manifest URL itself on the bootstrap path, where
        // it is only copied once the charge has passed).
        const std::string& direct_url =
            bootstrap_info ? manifest_url : cur_manifest_url;
        if (!budget->take_format(
                deps.warn,
                2 * static_cast<long long>(direct_url.size()) +
                    static_cast<long long>(format_id.size())))
            continue;
        if (bootstrap_info) cur_manifest_url = manifest_url;
        Value f = Value::object({
            {"format_id", Value(format_id)},
            {"url", Value(cur_manifest_url)},
            {"manifest_url", Value(std::move(cur_manifest_url))},
            {"ext", bootstrap_info ? Value("flv") : Value()},
            {"protocol", Value("f4m")},
            {"tbr", ll_or_null(tbr)},
            {"width", ll_or_null(width)},
            {"height", ll_or_null(height)},
            {"vcodec", str_or_null(vcodec)},
            {"preference", num_or_null(opts.preference)},
            {"quality", num_or_null(opts.quality)},
        });
        formats.push_back(std::move(f));
    }
    return formats;
}

std::vector<Value> extract_f4m_formats(const WebpageFetcher& fetch,
                                       const std::string& manifest_url,
                                       const std::optional<std::string>& video_id,
                                       const ManifestDeps& deps,
                                       const ManifestOpts& opts) {
    bool fatal = opts.fatal && !deps.ignore_no_formats_error;
    // A shared budget that can charge no further format
    // makes the fetch pure waste (nested entries past the
    // format cap used to download their manifests anyway).
    if (budget_of(deps)->format_budget_spent()) return {};
    auto res = download_xml_doc(fetch, manifest_url, video_id, fatal, true,
                     budget_of(deps), deps.warn, ManifestKind::F4m);
    if (!res) return {};
    return parse_f4m_formats(res->first, res->second, video_id, deps, opts);
}

// ---- SMIL ----

namespace {

// Language -> index into a subtitles object's entries.  The
// object is an insertion-ordered vector, so finding a language
// (Value::find, and Value::set's duplicate check) is a linear
// scan comparing every distinct language key seen so far --
// quadratic in the distinct-language count, times the keys'
// common-prefix length, and language attributes are not
// length-capped everywhere.  Callers building or merging into
// one subtitles object keep an index alongside it; the key
// copy it retains is charged with the track that introduced
// the language.  The index must start empty for an empty
// object and only ever be used with that object.
using SubtitleIndex = std::unordered_map<std::string, size_t>;

// The array for `lang`, created empty on first use.  Appends
// directly instead of Value::set, whose duplicate check is
// the linear scan the index exists to avoid.
Value& subtitle_array(Value& subtitles, const std::string& lang,
                      SubtitleIndex& index) {
    auto it = index.find(lang);
    if (it != index.end())
        return subtitles.as_object()[it->second].second;
    index.emplace(lang, subtitles.as_object().size());
    subtitles.as_object().emplace_back(lang, Value::array({}));
    return subtitles.as_object().back().second;
}

// Python: _merge_subtitles(subs, target=subtitles) — append each
// language's items into the target dict.
void merge_subs_into(Value& target, const Value& src,
                     SubtitleIndex& index) {
    if (!src.is_object()) return;
    if (!target.is_object()) target = Value::object({});
    for (const auto& [lang, items] : src.as_object()) {
        if (!items.is_array()) continue;
        Value& cur = subtitle_array(target, lang, index);
        if (cur.is_array())
            for (const auto& it : items.as_array())
                cur.as_array().push_back(it);
    }
}
// Move version for a subtitles value the caller is done with:
// copying it duplicated every retained subtitle URL.
void merge_subs_into(Value& target, Value&& src,
                     SubtitleIndex& index) {
    if (!src.is_object()) return;
    if (!target.is_object()) target = Value::object({});
    for (auto& [lang, items] : src.as_object()) {
        if (!items.is_array()) continue;
        Value& cur = subtitle_array(target, lang, index);
        if (cur.is_array())
            for (Value& it : items.as_array())
                cur.as_array().push_back(std::move(it));
    }
}

std::string smil_video_id(const std::string& smil_url) {
    std::string base = url_basename(smil_url);
    size_t dot = base.rfind('.');
    if (dot != std::string::npos) base = base.substr(0, dot);
    return base;
}

}  // namespace

Value parse_smil_subtitles(const XmlNode& smil,
                           const std::optional<std::string>& ns,
                           const std::string& subtitles_lang,
                           ManifestBudgetPtr budget_in, WarnFn2 warn) {
    ManifestBudgetPtr budget = manifest_budget_or_new(budget_in);
    Value subtitles = Value::object({});
    SubtitleIndex subtitle_index;
    std::unordered_set<Hash128, Hash128Hasher> urls;
    for (const XmlNode* ts : smil.findall_path(xpath_ns(".//textstream", ns))) {
        const std::string* src_ptr = attr_ptr(*ts, "src");
        if (!src_ptr || src_ptr->empty()) continue;
        if (!urls.insert(hash128_of(*src_ptr)).second) continue;
        // The language is retained as the subtitles key (and
        // again in the index); measure it in place and charge
        // it with the track instead of copying an uncapped
        // attribute per textstream uncharged.
        const std::string* lang_ptr = attr_ptr(*ts, "systemLanguage");
        if (!lang_ptr) lang_ptr = attr_ptr(*ts, "systemLanguageName");
        if (!lang_ptr) lang_ptr = attr_ptr(*ts, "lang");
        long long lang_bytes =
            lang_ptr ? static_cast<long long>(lang_ptr->size())
                     : static_cast<long long>(subtitles_lang.size());
        if (!budget->take_format(
                warn, static_cast<long long>(src_ptr->size()) +
                          2 * lang_bytes + 64))
            continue;
        std::optional<std::string> src = *src_ptr;
        std::optional<std::string> ext = ts->attr("ext");
        if (!ext) ext = mimetype2ext(ts->attr("type"));
        if (!ext) ext = determine_ext(*src);
        std::string lang = lang_ptr ? *lang_ptr : subtitles_lang;
        Value entry = Value::object({
            {"url", Value(*src)},
            {"ext", str_or_null(ext)},
        });
        subtitle_array(subtitles, lang, subtitle_index)
            .as_array()
            .push_back(std::move(entry));
    }
    return subtitles;
}

std::pair<std::vector<Value>, Value> parse_smil_formats_and_subtitles(
    const XmlNode& smil, const std::string& smil_url,
    const std::optional<std::string>& video_id, const ManifestDeps& deps,
    const ManifestOpts& opts) {
    auto ns = root_namespace(smil, "smil");
    ManifestBudgetPtr budget = budget_of(deps);
    // Sub-manifest nesting cap, shared with F4M (see there):
    // SMIL entries hop to F4M/m3u8/MPD/ISM, and an F4M hop can
    // lead back through another manifest type.
    ManifestDepthGuard depth(budget);
    if (!depth.ok()) {
        if (deps.warn)
            deps.warn("SMIL manifest nesting too deep; ignoring it");
        return {{}, Value::object({})};
    }
    std::vector<Value> formats;
    Value subtitles = Value::object({});
    SubtitleIndex subtitle_index;
    // The shared base is copied into every entry URL; measure
    // it in place and refuse an implausibly long one (like the
    // MPD/F4M BaseURL cap) instead of copying it first.
    std::string base = smil_url;
    for (const XmlNode* meta : smil.findall_path(xpath_ns("./head/meta", ns))) {
        const std::string* b = attr_ptr(*meta, "base");
        if (!b) b = attr_ptr(*meta, "httpBase");
        if (b && !b->empty()) {
            if (b->size() <= kMaxBaseUrlBytes) base = *b;
            else if (deps.warn)
                deps.warn("SMIL base is implausibly long; ignoring it");
            break;
        }
    }
    long long rtmp_count = 0, http_count = 0, m3u8_count = 0, imgs_count = 0;
    std::unordered_set<Hash128, Hash128Hasher> srcs;

    std::vector<const XmlNode*> media;
    for (const char* p : {".//video", ".//audio", ".//media"}) {
        auto found = smil.findall_path(xpath_ns(p, ns));
        media.insert(media.end(), found.begin(), found.end());
    }
    for (const XmlNode* medium : media) {
        const std::string* src_ptr = attr_ptr(*medium, "src");
        if (!src_ptr || src_ptr->empty()) continue;
        if (!srcs.insert(hash128_of(*src_ptr)).second) continue;
        // Charge the hop (shared base + src copies, possibly a
        // sub-manifest fetch) before building anything from it;
        // direct formats charge their slot below and sub-parsers
        // charge theirs, all from this one budget.
        if (!budget->take_retained(
                deps.warn,
                static_cast<long long>(src_ptr->size() + base.size())))
            continue;
        std::optional<std::string> src = *src_ptr;

        // Python: medium.get('system-bitrate') or medium.get('systemBitrate')
        // (empty values fall through, like `or`).
        auto attr_or = [](const XmlNode& n, const char* a, const char* b) {
            auto v = n.attr(a);
            if (v && !v->empty()) return v;
            auto w = n.attr(b);
            if (w && !w->empty()) return w;
            return std::optional<std::string>();
        };
        std::optional<double> bitrate;
        if (auto bs = attr_or(*medium, "system-bitrate", "systemBitrate"))
            bitrate = fon_str(bs, 1000);
        auto filesize = ion_str(attr_or(*medium, "size", "fileSize"));
        auto width = ion_str(medium->attr("width"));
        auto height = ion_str(medium->attr("height"));
        auto proto = medium->attr("proto");
        auto ext = medium->attr("ext");
        std::optional<std::string> src_ext = det_ext(*src);
        if (!src_ext) src_ext = ext;
        auto streamer = medium->attr("streamer").value_or(base);

        if ((proto && *proto == "rtmp") || starts_with(streamer, "rtmp")) {
            if (!budget->take_format(
                    deps.warn,
                    static_cast<long long>(streamer.size() + src->size())))
                continue;
            ++rtmp_count;
            long long fid_n = bitrate ? clamp_ll_from_double(*bitrate) : rtmp_count;
            formats.push_back(Value::object({
                {"url", Value(streamer)},
                {"play_path", Value(*src)},
                {"ext", Value("flv")},
                {"format_id", Value("rtmp-" + std::to_string(fid_n))},
                {"tbr", num_or_null(bitrate)},
                {"filesize", ll_or_null(filesize)},
                {"width", ll_or_null(width)},
                {"height", ll_or_null(height)},
            }));
            continue;
        }

        std::string src_url = starts_with(*src, "http") ? *src : join_url(base + "/", *src);
        src_url = trim_str(src_url);

        // Sub-manifest branches charge one hop plus the
        // document bytes inside their extract_* fetch
        // (request_webpage_budgeted): the retained-byte
        // charge above is ~512 bytes for a tiny entry, so a
        // SMIL of nothing but sub-manifest entries fetched
        // ~100k manifests before it bound.  The depth cap
        // bounds nesting, not this total.  An entry refused
        // a hop yields no formats and is not demoted to a
        // plain HTTP format below.
        if ((proto && *proto == "m3u8") || (src_ext && *src_ext == "m3u8")) {
            M3u8Opts mo;
            mo.ext = ext.value_or("mp4");
            mo.m3u8_id = "hls";
            mo.fatal = false;
            mo.budget = budget;
            auto [m3u8_formats, m3u8_subs] =
                extract_m3u8_formats_and_subtitles(deps.fetch, src_url, video_id, mo,
                                                   std::nullopt, std::nullopt, {}, {},
                                                   deps.warn);
            merge_subs_into(subtitles, std::move(m3u8_subs),
                            subtitle_index);
            if (m3u8_formats.size() == 1) {
                ++m3u8_count;
                long long fid_n = bitrate ? clamp_ll_from_double(*bitrate) : m3u8_count;
                m3u8_formats[0].set("format_id", Value("hls-" + std::to_string(fid_n)));
                m3u8_formats[0].set("tbr", num_or_null(bitrate));
                m3u8_formats[0].set("width", ll_or_null(width));
                m3u8_formats[0].set("height", ll_or_null(height));
            }
            append_formats(formats, std::move(m3u8_formats));
        } else if (src_ext && *src_ext == "f4m") {
            std::string f4m_url = src_url;
            std::map<std::string, std::string> params = opts.f4m_params;
            if (params.empty()) params = {{"hdcore", "3.2.0"}, {"plugin", "flowplayer-3.2.0.1"}};
            QueryParams qp;
            for (const auto& [k, v] : params) qp.set(k, {v});
            f4m_url += (f4m_url.find('?') != std::string::npos ? "&" : "?") + urlencode_query(qp);
            ManifestOpts sub = sub_opts(opts);
            sub.f4m_id = "hds";
            auto f4m_formats = extract_f4m_formats(deps.fetch, f4m_url, video_id, deps, sub);
            append_formats(formats, std::move(f4m_formats));
        } else if (src_ext && *src_ext == "mpd") {
            ManifestOpts sub = sub_opts(opts);
            sub.mpd_id = "dash";
            auto [mpd_formats, mpd_subs] =
                extract_mpd_formats_and_subtitles(deps.fetch, src_url, video_id, deps, sub);
            append_formats(formats, std::move(mpd_formats));
            merge_subs_into(subtitles, std::move(mpd_subs),
                            subtitle_index);
        } else if (re_search(R"(\.ism/[Mm]anifest)", src_url)) {
            ManifestOpts sub = sub_opts(opts);
            sub.ism_id = "mss";
            auto [ism_formats, ism_subs] =
                extract_ism_formats_and_subtitles(deps.fetch, src_url, video_id, deps, sub);
            append_formats(formats, std::move(ism_formats));
            merge_subs_into(subtitles, std::move(ism_subs),
                            subtitle_index);
        } else if (starts_with(src_url, "http") &&
                   // The validation fetch downloads the whole
                   // body.  Check the format could be charged
                   // before spending it, and charge the fetch
                   // itself as a hop plus its bytes: plain
                   // entries used to fetch every entry at full
                   // size, uncharged -- 20000 distinct 100 KB
                   // bodies was 2 GB of validation traffic for
                   // at most 4096 retained formats, and the
                   // retained-byte pool alone allowed ~100k
                   // such fetches.
                   budget->can_take_format(
                       static_cast<long long>(src_url.size())) &&
                   is_valid_url(deps.fetch, *src, video_id,
                                "video", {}, nullptr, budget,
                                deps.warn)) {
            if (!budget->take_format(
                    deps.warn, static_cast<long long>(src_url.size())))
                continue;
            ++http_count;
            long long fid_n = (bitrate && *bitrate != 0)
                                  ? clamp_ll_from_double(*bitrate)
                                  : http_count;
            formats.push_back(Value::object({
                {"url", Value(src_url)},
                {"ext", Value(ext.value_or(src_ext.value_or("flv")))},
                {"format_id", Value("http-" + std::to_string(fid_n))},
                {"tbr", num_or_null(bitrate)},
                {"filesize", ll_or_null(filesize)},
                {"width", ll_or_null(width)},
                {"height", ll_or_null(height)},
            }));
        }
    }

    for (const XmlNode* medium : smil.findall_path(xpath_ns(".//imagestream", ns))) {
        const std::string* src_ptr = attr_ptr(*medium, "src");
        if (!src_ptr || src_ptr->empty()) continue;
        if (!srcs.insert(hash128_of(*src_ptr)).second) continue;
        if (!budget->take_format(
                deps.warn, static_cast<long long>(src_ptr->size())))
            continue;
        std::optional<std::string> src = *src_ptr;
        ++imgs_count;
        formats.push_back(Value::object({
            {"format_id", Value("imagestream-" + std::to_string(imgs_count))},
            {"url", Value(*src)},
            {"ext", str_or_null(mimetype2ext(medium->attr("type")))},
            {"acodec", Value("none")},
            {"vcodec", Value("none")},
            {"width", ll_or_null(ion_str(medium->attr("width")))},
            {"height", ll_or_null(ion_str(medium->attr("height")))},
            {"format_note", Value("SMIL storyboards")},
        }));
    }

    merge_subs_into(subtitles,
                    parse_smil_subtitles(smil, ns, "en", budget,
                                         deps.warn),
                    subtitle_index);
    return {formats, subtitles};
}

Value parse_smil(const XmlNode& smil, const std::string& smil_url,
                 const std::optional<std::string>& video_id,
                 const ManifestDeps& deps, const ManifestOpts& opts) {
    auto ns = root_namespace(smil, "smil");
    auto [formats, subtitles] =
        parse_smil_formats_and_subtitles(smil, smil_url, video_id, deps, opts);
    std::string vid = smil_video_id(smil_url);
    std::optional<std::string> title, description, upload_date;
    for (const XmlNode* meta : smil.findall_path(xpath_ns("./head/meta", ns))) {
        auto name = meta->attr("name");
        auto content = meta->attr("content");
        if (!name || !content || name->empty() || content->empty()) continue;
        if (!title && *name == "title") title = content;
        else if (!description && (*name == "description" || *name == "abstract")) description = content;
        else if (!upload_date && *name == "date") upload_date = unified_strdate(*content);
    }
    Value thumbnails = Value::array({});
    ManifestBudgetPtr budget = budget_of(deps);
    for (const XmlNode* image : smil.findall_path(xpath_ns(".//image", ns))) {
        const std::string* src_ptr = attr_ptr(*image, "src");
        if (!src_ptr || src_ptr->empty()) continue;
        if (!budget->take_retained(
                deps.warn, static_cast<long long>(src_ptr->size())))
            continue;
        std::optional<std::string> src = *src_ptr;
        thumbnails.as_array().push_back(Value::object({
            {"id", str_or_null(image->attr("type"))},
            {"url", Value(*src)},
            {"width", ll_or_null(ion_str(image->attr("width")))},
            {"height", ll_or_null(ion_str(image->attr("height")))},
        }));
    }
    return Value::object({
        {"id", Value(vid)},
        {"title", Value(title.value_or(vid))},
        {"description", str_or_null(description)},
        {"upload_date", str_or_null(upload_date)},
        {"thumbnails", thumbnails},
        {"formats", Value(formats)},
        {"subtitles", subtitles},
    });
}

std::pair<std::vector<Value>, Value> extract_smil_formats_and_subtitles(
    const WebpageFetcher& fetch, const std::string& smil_url,
    const std::optional<std::string>& video_id, const ManifestDeps& deps,
    const ManifestOpts& opts) {
    bool fatal = opts.fatal && !deps.ignore_no_formats_error;
    if (budget_of(deps)->format_budget_spent())
        return {{}, Value::object({})};
    auto res = download_xml_doc(fetch, smil_url, video_id, fatal, false,
                     budget_of(deps), deps.warn, ManifestKind::Smil);
    if (!res) return {{}, Value::object({})};
    return parse_smil_formats_and_subtitles(res->first, res->second, video_id, deps, opts);
}

std::vector<Value> extract_smil_formats(const WebpageFetcher& fetch,
                                        const std::string& smil_url,
                                        const std::optional<std::string>& video_id,
                                        const ManifestDeps& deps,
                                        const ManifestOpts& opts) {
    auto [fmts, subs] = extract_smil_formats_and_subtitles(fetch, smil_url, video_id, deps, opts);
    if (!subs.is_null() && subs.is_object() && !subs.as_object().empty() && deps.warn)
        deps.warn("Ignoring subtitle tracks found in the SMIL manifest");
    return fmts;
}

Value extract_smil_info(const WebpageFetcher& fetch, const std::string& smil_url,
                        const std::optional<std::string>& video_id,
                        const ManifestDeps& deps, const ManifestOpts& opts) {
    bool fatal = opts.fatal && !deps.ignore_no_formats_error;
    auto res = download_xml_doc(fetch, smil_url, video_id, fatal, false,
                     budget_of(deps), deps.warn, ManifestKind::Smil);
    if (!res) return Value::object({});
    return parse_smil(res->first, res->second, video_id, deps, opts);
}

// ---- MPD / DASH ----

namespace {

struct SegS {
    long long t = 0;
    long long d = 0;
    long long r = 0;
};

// Multisegment info inherited Period -> AdaptationSet ->
// Representation.  The heavy fields are shared pointers: copying
// MsInfo per representation used to copy the shared media /
// initialization templates and the whole SegmentList URL vector
// (and timeline) for every representation, which is exactly the
// shared-string amplification the budget stops -- a ~1 MB media
// template or a long SegmentList times 1000 representations,
// all before any fragment was charged.  Sharing also gives the
// prepared-template cache a stable identity to key on.
struct MsInfo {
    std::optional<long long> total_number;
    std::shared_ptr<const std::vector<SegS>> s;
    long long start_number = 1;
    long long timescale = 1;
    std::optional<double> segment_duration;
    std::shared_ptr<const std::string> initialization_url;
    std::shared_ptr<const std::vector<std::string>> segment_urls;
    bool has_segment_urls = false;
    std::shared_ptr<const std::string> media;
    std::shared_ptr<const std::string> initialization;
    std::vector<Value> fragments;
    bool has_fragments = false;
};

// Fragment charging lives in ManifestBudget (manifest_budget.hpp):
// a SegmentTimeline repeat count (or a duration/segment-duration
// quotient, or an ISM repeat) is a tiny input that expands to
// that many fragment entries, so each fragment is charged its
// expanded URL length plus per-entry overhead against the shared
// fragment pool before it is allocated.  Format/track count and
// retained format bytes are charged to the same budget object
// (separate pools) before each format is built, since the shared
// BaseURL/template strings a format retains were previously
// uncharged until -- and unless -- fragments were generated.

// Saturating integer parse for manifest attributes: Python ints are
// unbounded, so int("99999999999999999999") succeeds upstream and
// only blows up later as a repeat count. Clamp instead of letting
// std::stoll throw out of the parser.
long long parse_ll_saturating(const std::string& s, long long fallback = 0) {
    constexpr long long kSat = 4000000000000LL;
    try {
        size_t used = 0;
        long long v = std::stoll(s, &used);
        (void)used;
        // In-range-but-huge values (r=LLONG_MAX) used to pass
        // through and overflow at r+1 / segment arithmetic;
        // saturate like sat_add_ll does.
        return v > kSat ? kSat : (v < -kSat ? -kSat : v);
    } catch (const std::out_of_range&) {
        size_t i = s.find_first_not_of(" \t\r\n");
        return (i != std::string::npos && s[i] == '-') ? -kSat : kSat;
    } catch (...) {
        return fallback;
    }
}
// double -> long long clamped, for bitrate/duration fields that
// arrive as 1e308-scale doubles (cast would be UB).
long long clamp_ll_from_double(double v) {
    if (!std::isfinite(v)) return 0;
    if (v > 9.0e18) return 9000000000000000000LL;
    if (v < -9.0e18) return -9000000000000000000LL;
    return static_cast<long long>(v);
}
// a + b saturated to +-4e12 (manifest counts/times never legitimately
// approach this; it only keeps hostile values out of UB territory).
long long sat_add_ll(long long a, long long b) {
    constexpr long long kSat = 4000000000000LL;
    if (b > 0 && a > kSat - b) return kSat;
    if (b < 0 && a < -kSat - b) return -kSat;
    long long v = a + b;
    return v > kSat ? kSat : (v < -kSat ? -kSat : v);
}
// Python // is floor division; C++ / truncates toward zero.
// b != 0 at every call site.  __int128 keeps LLONG_MIN / -1 out
// of UB; the result is clamped back to long long.
long long floor_div_ll(long long a, long long b) {
    __int128 q = static_cast<__int128>(a) / b;
    __int128 r = static_cast<__int128>(a) % b;
    if (r != 0 && ((r < 0) != (b < 0))) --q;
    if (q > LLONG_MAX) return LLONG_MAX;
    if (q < LLONG_MIN) return LLONG_MIN;
    return static_cast<long long>(q);
}
double parse_double_or(const std::string& s, double fallback = 0) {
    try {
        return std::stod(s);
    } catch (...) {
        return fallback;
    }
}

// Cap on a prepared segment template. Real templates are a few
// hundred bytes; the cap exists because $RepresentationID$
// substitution multiplies the representation id by its occurrence
// count in the template, and that expansion used to happen before
// any budget saw it: a ~100 KB media template repeating the token
// ~5500 times with a 100 KB id is a ~200 KB manifest expanding to
// a 555 MB template (and ~1 GB RSS) before the first fragment was
// charged. 1 MiB is far above any real template and bounds the
// pre-charge allocation; fragments built from a template at the
// cap are still charged per expanded URL by the budget.
constexpr size_t kMaxTemplateBytes = size_t(1) << 20;

// $...$ template -> %(...)d form, then apply with integer values.
// Supports %d with optional zero-pad/width (e.g. %(Number)05d); a '%%'
// left by the escaping step becomes a literal '%'. Returns nullopt
// when the $RepresentationID$-expanded template would exceed
// kMaxTemplateBytes; the expanded length is computed before
// allocating anything.
std::optional<std::string> prepare_template(
    const std::string& tmpl, const std::optional<std::string>& rep_id,
    const std::vector<std::string>& identifiers) {
    std::string t;
    if (rep_id) {
        static constexpr std::string_view kToken = "$RepresentationID$";
        size_t occurrences = 0;
        for (size_t p = 0; (p = tmpl.find(kToken, p)) != std::string::npos;
             p += kToken.size())
            ++occurrences;
        // Expanded length, checked against the cap before
        // allocating: each occurrence swaps the token for the id.
        if (tmpl.size() > kMaxTemplateBytes) return std::nullopt;
        size_t expanded = tmpl.size();
        if (rep_id->size() > kToken.size()) {
            size_t growth = rep_id->size() - kToken.size();
            if (occurrences > (kMaxTemplateBytes - tmpl.size()) / growth)
                return std::nullopt;
            expanded += occurrences * growth;
        } else {
            expanded -= occurrences * (kToken.size() - rep_id->size());
        }
        // Single-pass build (in-place replace is quadratic in the
        // occurrence count), reserving the exact expanded length.
        t.reserve(expanded);
        size_t p = 0;
        while (true) {
            size_t hit = tmpl.find(kToken, p);
            if (hit == std::string::npos) {
                t.append(tmpl, p, std::string::npos);
                break;
            }
            t.append(tmpl, p, hit - p);
            t += *rep_id;
            p = hit + kToken.size();
        }
    } else {
        if (tmpl.size() > kMaxTemplateBytes) return std::nullopt;
        t = tmpl;
    }
    std::string out;
    bool in_template = false;
    for (char c : t) {
        out += c;
        if (c == '$') in_template = !in_template;
        else if (c == '%' && !in_template) out += c;
    }
    std::string alt;
    for (size_t i = 0; i < identifiers.size(); ++i) {
        if (i) alt += '|';
        alt += identifiers[i];
    }
    out = re_sub("\\$(" + alt + ")\\$", "%(\\1)d", out);
    out = re_sub("\\$(" + alt + ")%([^$]+)\\$", "%(\\1)\\2", out);
    // Python: t.replace('$$', '$') -- non-overlapping, so a
    // run of n '$' becomes ceil(n/2), not one ('$$$' -> '$$').
    // Single pass: in-place replace is quadratic on a template
    // made of nothing but "$$" pairs.
    if (out.find("$$") != std::string::npos) {
        std::string collapsed;
        collapsed.reserve(out.size());
        for (size_t i = 0; i < out.size();) {
            if (out[i] == '$') {
                size_t run = 0;
                while (i < out.size() && out[i] == '$') { ++i; ++run; }
                collapsed.append((run + 1) / 2, '$');
            } else {
                collapsed += out[i++];
            }
        }
        out = std::move(collapsed);
    }
    return out;
}

// Template values as a tiny view list, not std::map: fragment
// generation built a heap-node map per fragment just to pass
// two or three numbers in.
using TemplateVals =
    std::initializer_list<std::pair<std::string_view, long long>>;
long long template_val(TemplateVals vals, std::string_view name) {
    for (const auto& kv : vals)
        if (kv.first == name) return kv.second;
    return 0;
}

// One %(Name)<spec><conv> placeholder, formatted like
// Python's % operator on an int (the only values MPD
// templates substitute): flags -/+/' '/0/#, width, precision
// and the d/i/u/o/x/X/s/c/f/e/g conversions.  Width and
// precision come from the manifest, so both are capped at
// 32: $Number%999999999d$ must not allocate a gigabyte of
// padding per fragment (Python would; the budget charges
// the capped length, see template_expanded_length).
std::string format_template_value(std::string_view spec, char conv,
                                  long long v) {
    bool left = false, plus = false, space = false, zero = false,
         alt = false;
    long long width = 0, prec = -1;
    size_t i = 0;
    for (; i < spec.size(); ++i) {
        char c = spec[i];
        if (c == '-') left = true;
        else if (c == '+') plus = true;
        else if (c == ' ') space = true;
        else if (c == '0') zero = true;
        else if (c == '#') alt = true;
        else break;
    }
    for (; i < spec.size() && std::isdigit(static_cast<unsigned char>(spec[i])); ++i) {
        width = width * 10 + (spec[i] - '0');
        if (width > 32) width = 32;
    }
    if (i < spec.size() && spec[i] == '.') {
        prec = 0;
        for (++i; i < spec.size() &&
                  std::isdigit(static_cast<unsigned char>(spec[i])); ++i) {
            prec = prec * 10 + (spec[i] - '0');
            if (prec > 32) prec = 32;
        }
    }
    // Any remaining spec characters (length modifiers h/l,
    // '*', ...) are ignored, as Python ignores h/l.
    auto pad = [&](std::string body, bool zero_pad) {
        if (static_cast<long long>(body.size()) >= width) return body;
        std::string fill(static_cast<size_t>(width) - body.size(),
                         zero_pad ? '0' : ' ');
        return left ? body + fill : fill + body;
    };
    if (conv == 's' || conv == 'r' || conv == 'a') {
        std::string body = std::to_string(v);
        if (prec >= 0 && static_cast<long long>(body.size()) > prec)
            body.resize(static_cast<size_t>(prec));
        return pad(body, false);  // Python ignores 0/+/' ' for %s
    }
    if (conv == 'c') {
        std::string body;
        if (v >= 0 && v <= 0x10FFFF) {  // Python raises outside
            if (v < 0x80) {
                body += static_cast<char>(v);
            } else if (v < 0x800) {
                body += static_cast<char>(0xC0 | (v >> 6));
                body += static_cast<char>(0x80 | (v & 0x3F));
            } else if (v < 0x10000) {
                body += static_cast<char>(0xE0 | (v >> 12));
                body += static_cast<char>(0x80 | ((v >> 6) & 0x3F));
                body += static_cast<char>(0x80 | (v & 0x3F));
            } else {
                body += static_cast<char>(0xF0 | (v >> 18));
                body += static_cast<char>(0x80 | ((v >> 12) & 0x3F));
                body += static_cast<char>(0x80 | ((v >> 6) & 0x3F));
                body += static_cast<char>(0x80 | (v & 0x3F));
            }
        }
        return pad(body, false);
    }
    if (conv == 'f' || conv == 'F' || conv == 'e' || conv == 'E' ||
        conv == 'g' || conv == 'G') {
        std::string fmt = "%";
        if (left) fmt += '-';
        if (plus) fmt += '+';
        if (space) fmt += ' ';
        if (alt) fmt += '#';
        if (zero) fmt += '0';
        if (width > 0) fmt += std::to_string(width);
        if (prec >= 0) fmt += "." + std::to_string(prec);
        fmt += conv;
        char buf[256];
        std::snprintf(buf, sizeof(buf), fmt.c_str(),
                      static_cast<double>(v));
        return buf;
    }
    // Integer conversions d/i/u/o/x/X.
    unsigned long long mag =
        v < 0 ? 0ULL - static_cast<unsigned long long>(v)
              : static_cast<unsigned long long>(v);
    unsigned base = (conv == 'o') ? 8 : (conv == 'x' || conv == 'X') ? 16 : 10;
    std::string digits;
    if (mag == 0) digits = "0";  // Python: '%.0d' % 0 == '0'
    while (mag > 0) {
        unsigned d = static_cast<unsigned>(mag % base);
        digits += static_cast<char>(d < 10 ? '0' + d
                                           : (conv == 'X' ? 'A' : 'a') + d - 10);
        mag /= base;
    }
    std::reverse(digits.begin(), digits.end());
    if (prec > static_cast<long long>(digits.size()))
        digits.insert(0, static_cast<size_t>(prec) - digits.size(), '0');
    std::string prefix;
    if (v < 0) prefix = "-";
    else if (plus) prefix = "+";
    else if (space) prefix = " ";
    if (alt && conv == 'o') prefix += "0o";
    if (alt && (conv == 'x' || conv == 'X'))
        prefix += (conv == 'X' ? "0X" : "0x");
    std::string body = prefix + digits;
    if (zero && !left && static_cast<long long>(body.size()) < width)
        body.insert(prefix.size(),
                    static_cast<size_t>(width) - body.size(), '0');
    return pad(body, false);
}

bool is_template_conv(char c) {
    return std::string_view("diouxXscfeEgGraA").find(c) !=
           std::string_view::npos;
}

std::string apply_template(const std::string& tmpl, TemplateVals vals) {
    std::string out;
    // The result is close to the template length (identifiers swap
    // for short digit strings); reserve it, capped so a hostile
    // template cannot force a huge up-front allocation. Callers
    // charge the expanded length before calling this.
    out.reserve(std::min(tmpl.size(), kMaxTemplateBytes));
    for (size_t i = 0; i < tmpl.size();) {
        if (tmpl[i] == '%' && i + 1 < tmpl.size() && tmpl[i + 1] == '%') {
            out += '%';
            i += 2;
            continue;
        }
        if (tmpl[i] == '%' && i + 1 < tmpl.size() && tmpl[i + 1] == '(') {
            size_t close = tmpl.find(')', i + 2);
            if (close == std::string::npos) { out += tmpl[i++]; continue; }
            std::string_view name(tmpl.data() + i + 2, close - (i + 2));
            size_t j = close + 1;
            while (j < tmpl.size() && !is_template_conv(tmpl[j]))
                ++j;
            std::string_view spec(tmpl.data() + close + 1,
                                  j - (close + 1));
            if (j >= tmpl.size()) { out.append(tmpl, i, close + 1 - i); i = close + 1; continue; }
            long long v = template_val(vals, name);
            out += format_template_value(spec, tmpl[j], v);
            i = j + 1;
            continue;
        }
        if (tmpl[i] == '%') { out += tmpl[i++]; continue; }
        size_t pct = tmpl.find('%', i);
        if (pct == std::string::npos) {
            out.append(tmpl, i, std::string::npos);
            break;
        }
        out.append(tmpl, i, pct - i);
        i = pct;
    }
    return out;
}

// Length of apply_template(tmpl, vals) without building it, mirroring
// its parsing (including the width/precision caps), so the fragment
// budget can be charged the expanded URL length before allocating.
long long template_expanded_length(const std::string& tmpl,
                                   TemplateVals vals) {
    long long total = 0;
    for (size_t i = 0; i < tmpl.size();) {
        if (tmpl[i] == '%' && i + 1 < tmpl.size() && tmpl[i + 1] == '%') {
            total += 1;
            i += 2;
            continue;
        }
        if (tmpl[i] == '%' && i + 1 < tmpl.size() && tmpl[i + 1] == '(') {
            size_t close = tmpl.find(')', i + 2);
            if (close == std::string::npos) { total += 1; ++i; continue; }
            std::string_view name(tmpl.data() + i + 2, close - (i + 2));
            size_t j = close + 1;
            while (j < tmpl.size() && !is_template_conv(tmpl[j]))
                ++j;
            std::string_view spec(tmpl.data() + close + 1,
                                  j - (close + 1));
            if (j >= tmpl.size()) {
                total += static_cast<long long>(close + 1 - i);
                i = close + 1;
                continue;
            }
            long long v = template_val(vals, name);
            total += static_cast<long long>(
                format_template_value(spec, tmpl[j], v).size());
            i = j + 1;
            continue;
        }
        total += 1;
        ++i;
    }
    return total;
}

// Namespace-expanded MPD tag names, built once per parse.
// add_ns("SegmentList") etc. rebuilt (and heap-allocated) the
// same "{uri}name" string for every representation.
struct MpdTags {
    std::string segment_timeline, s, initialization, segment_list,
        segment_url, segment_template, content_protection, base_url,
        period, adaptation_set, representation;
};

MsInfo extract_multisegment_info(const XmlNode& element, const MsInfo& parent,
                                 const MpdTags& tags) {
    MsInfo ms = parent;
    auto extract_common = [&](const XmlNode& source) {
        const XmlNode* timeline = source.find_child(tags.segment_timeline);
        if (timeline) {
            auto s_els = timeline->find_children(tags.s);
            if (!s_els.empty()) {
                ms.total_number = 0;
                auto segs = std::make_shared<std::vector<SegS>>();
                segs->reserve(s_els.size());
                for (const XmlNode* s : s_els) {
                    const std::string* d = attr_ptr(*s, "d");
                    if (!d) continue;  // Python raises KeyError; skip instead
                    long long r = 0;
                    if (const std::string* rv = attr_ptr(*s, "r"))
                        r = parse_ll_saturating(*rv);
                    // Saturate: r can be astronomically large. (r=-1,
                    // "repeat until the next S" in the DASH spec, is
                    // range(-1) == no repeats upstream, and stays so
                    // in the generation loops below.)
                    *ms.total_number = sat_add_ll(*ms.total_number, sat_add_ll(1, r));
                    SegS seg;
                    const std::string* t = attr_ptr(*s, "t");
                    seg.t = t ? parse_ll_saturating(*t) : 0;
                    seg.d = parse_ll_saturating(*d);
                    seg.r = r;
                    segs->push_back(seg);
                }
                ms.s = std::move(segs);
            }
        }
        if (const std::string* v = attr_ptr(source, "startNumber"))
            ms.start_number = parse_ll_saturating(*v, ms.start_number);
        if (const std::string* v = attr_ptr(source, "timescale"))
            ms.timescale = parse_ll_saturating(*v, ms.timescale);
        if (const std::string* v = attr_ptr(source, "duration"))
            ms.segment_duration = parse_double_or(*v);
    };
    auto extract_init = [&](const XmlNode& source) {
        const XmlNode* init = source.find_child(tags.initialization);
        if (init) {
            if (const std::string* u = attr_ptr(*init, "sourceURL"))
                ms.initialization_url =
                    std::make_shared<const std::string>(*u);
        }
    };
    const XmlNode* seg_list = element.find_child(tags.segment_list);
    if (seg_list) {
        extract_common(*seg_list);
        extract_init(*seg_list);
        auto urls = seg_list->find_children(tags.segment_url);
        if (!urls.empty()) {
            auto seg_urls =
                std::make_shared<std::vector<std::string>>();
            seg_urls->reserve(urls.size());
            ms.has_segment_urls = true;
            for (const XmlNode* u : urls)
                if (const std::string* m = attr_ptr(*u, "media"))
                    seg_urls->push_back(*m);
            ms.segment_urls = std::move(seg_urls);
        }
    } else {
        const XmlNode* tmpl = element.find_child(tags.segment_template);
        if (tmpl) {
            extract_common(*tmpl);
            if (const std::string* m = attr_ptr(*tmpl, "media"))
                ms.media = std::make_shared<const std::string>(*m);
            if (const std::string* in = attr_ptr(*tmpl, "initialization"))
                ms.initialization =
                    std::make_shared<const std::string>(*in);
            else extract_init(*tmpl);
        }
    }
    return ms;
}

// Prepared-template cache for one MPD parse.  The media /
// initialization template is shared by every representation
// under it, and prepare_template copies it (plus regex passes
// over it) each time: a ~1 MB shared template with 1000
// representations was 1000 preparations of 1 MB before the
// fragment budget -- which truncates after ~64 such fragments
// -- could stop it.  The cache therefore lives for the whole
// parse, not one AdaptationSet: a Period-level template shared
// by many sets was re-prepared per set.  Keyed by the shared
// template string's identity (MsInfo shares it), and the entry
// keeps the source string alive so its address cannot be
// reused by a different template while the entry exists.
//
// Eviction is LRU under a total retained-byte cap, counted
// honestly: an entry retains both the source string and the
// prepared form (which '%' escaping can grow to twice the
// source), so the old "8 entries per kind, each at most
// kMaxTemplateBytes" bound was really ~51 MiB across both
// kinds plus the scratch entry, not the ~16 MiB it read as.
// The cap below covers every entry of both kinds and the
// scratch entries together.  A hard entry cap with no
// eviction also thrashed: the ninth distinct template was
// re-prepared for every representation, before the caller's
// fragment-budget spent check could skip it, so preparation
// work grew with the representation count.  Two things bound
// that now: the spent check runs here, before preparing (a
// template whose fragments can no longer be charged is never
// prepared, and the negative result is cached), and every
// preparation that does run is charged to the budget's
// prepare pool by source size.
//
// A template mentioning $RepresentationID$ used to bypass the
// cache and re-prepare per representation.  It is now prepared
// once with a sentinel in place of the id; materialising it
// for a representation is a single substitution pass (with
// '%' in the id escaped, so the id stays literal through
// apply_template instead of being re-interpreted as template
// syntax).  approx_expanded_base is the expanded fragment
// length excluding the id's contribution, so the caller can
// tell -- before materialising anything -- whether the
// fragment budget can still afford one fragment from it.
struct PreparedTemplate {
    std::shared_ptr<const std::string> src_keep;
    std::optional<std::string> prepared;  // sentinel form
    bool rejected = false;
    // Source contains the sentinel byte: fall back to preparing
    // per representation (the spent check still applies first,
    // and each preparation is charged to the prepare pool).
    bool per_rep = false;
    // Not prepared because the fragment budget cannot afford
    // one fragment from it (spent), or because the prepare
    // pool is exhausted (unavailable).  Both are cached as
    // negative entries; the pools only shrink, so a spent
    // entry stays spent for a representation id no shorter
    // than the one it was judged with.
    bool spent = false;
    bool unavailable = false;
    // The "expands too large" warning has been emitted for
    // this entry; without it a rejected shared template warns
    // once per representation.
    mutable bool warned = false;
    long long rep_token_count = 0;
    long long approx_expanded_base = 0;
};
constexpr std::string_view kRepIdSentinel = "\x01RepresentationID\x01";
static_assert(kRepIdSentinel.size() == 18, "same length as the token");

long long approx_expanded(const PreparedTemplate& entry,
                          const std::optional<std::string>& rep_id) {
    // No representation id: Python leaves $RepresentationID$
    // in the template verbatim, so it still costs its length.
    return entry.approx_expanded_base +
           entry.rep_token_count *
               static_cast<long long>(rep_id ? rep_id->size()
                                             : kRepIdSentinel.size());
}

// The prepared template for one representation: the cached
// string itself when it has no $RepresentationID$, otherwise a
// copy with the sentinel replaced by the (escaped) id, built
// into `own`.  Nullopt when the expanded template would exceed
// the template cap.  Callers check the fragment budget against
// approx_expanded() first, so this copy only happens while a
// fragment from it can still be charged.
const std::string* materialize_template(
    const PreparedTemplate& entry,
    const std::optional<std::string>& rep_id,
    const std::vector<std::string>& identifiers,
    std::optional<std::string>& own, ManifestBudgetPtr budget,
    WarnFn2 warn) {
    if (entry.rejected || entry.spent || entry.unavailable)
        return nullptr;
    if (entry.per_rep) {
        // Charged at twice the source size: preparation
        // passes over the source and builds a prepared form
        // that '%' escaping can grow to twice the source, so
        // the source size alone understated the work and the
        // bytes by up to half.
        if (!budget->take_prepare(
                warn,
                2 * static_cast<long long>(entry.src_keep->size())))
            return nullptr;
        own = prepare_template(*entry.src_keep, rep_id, identifiers);
        return own ? &*own : nullptr;
    }
    if (!entry.prepared) return nullptr;
    if (entry.rep_token_count == 0) return &*entry.prepared;
    std::string id = rep_id.value_or("$RepresentationID$");
    // Escape '%' so apply_template renders the id literally.
    std::string escaped;
    escaped.reserve(id.size());
    for (char c : id) {
        escaped += c;
        if (c == '%') escaped += '%';
    }
    long long expanded =
        static_cast<long long>(entry.prepared->size()) +
        entry.rep_token_count *
            (static_cast<long long>(escaped.size()) -
             static_cast<long long>(kRepIdSentinel.size()));
    if (expanded > static_cast<long long>(kMaxTemplateBytes))
        return nullptr;
    own = std::string();
    own->reserve(static_cast<size_t>(expanded));
    const std::string& tmpl = *entry.prepared;
    size_t pos = 0;
    while (true) {
        size_t hit = tmpl.find(kRepIdSentinel, pos);
        if (hit == std::string::npos) {
            own->append(tmpl, pos, std::string::npos);
            break;
        }
        own->append(tmpl, pos, hit - pos);
        *own += escaped;
        pos = hit + kRepIdSentinel.size();
    }
    return &*own;
}

struct TemplateCache {
    // Entry count and total retained bytes (source + prepared
    // form + per-entry overhead, both kinds and the scratch
    // entries together).  One entry retains at most a
    // kMaxTemplateBytes source plus a prepared form of about
    // twice that, well under the byte cap, so insertion after
    // evicting least-recently-used entries always fits.
    static constexpr size_t kMaxEntries = 64;
    static constexpr long long kMaxRetainedBytes = 16LL << 20;
    static constexpr long long kEntryOverhead = 256;

    struct Slot {
        bool init_kind;
        const std::string* key;
        PreparedTemplate entry;
        long long bytes;
    };
    // Front is most recently used.  A caller holds at most one
    // entry reference (the initialization template) while
    // asking for the other kind, and that entry is at the
    // front; eviction from the back therefore never
    // invalidates a reference in use, and the front entry is
    // never evicted to make room.
    std::list<Slot> lru;
    std::unordered_map<const std::string*, std::list<Slot>::iterator>
        media_index;
    std::unordered_map<const std::string*, std::list<Slot>::iterator>
        init_index;
    long long retained_bytes = 0;
    // For an over-cap template, which is not cached at all
    // (retaining its source would defeat the cap).  One per
    // kind, so asking for one kind cannot overwrite an entry
    // of the other kind a caller still holds.
    PreparedTemplate media_scratch;
    PreparedTemplate init_scratch;
    long long media_scratch_bytes = 0;
    long long init_scratch_bytes = 0;

    static long long entry_bytes(const PreparedTemplate& entry) {
        long long bytes = kEntryOverhead;
        if (entry.src_keep)
            bytes += static_cast<long long>(entry.src_keep->size());
        if (entry.prepared)
            bytes += static_cast<long long>(entry.prepared->size());
        return bytes;
    }
    void evict_for(long long bytes) {
        while (!lru.empty() &&
               (lru.size() >= kMaxEntries ||
                retained_bytes + bytes > kMaxRetainedBytes)) {
            if (lru.size() == 1) break;  // never the front entry
            Slot& victim = lru.back();
            auto& index = victim.init_kind ? init_index : media_index;
            index.erase(victim.key);
            retained_bytes -= victim.bytes;
            lru.pop_back();
        }
    }
    const PreparedTemplate& insert(bool init_kind,
                                   PreparedTemplate&& entry) {
        long long bytes = entry_bytes(entry);
        evict_for(bytes);
        if (lru.size() >= kMaxEntries ||
            retained_bytes + bytes > kMaxRetainedBytes) {
            // Only the front entry is left and it alone fills
            // the cache: serve this one from scratch, counted
            // against the same cap by evicting for it first.
            PreparedTemplate& scratch =
                init_kind ? init_scratch : media_scratch;
            long long& scratch_bytes =
                init_kind ? init_scratch_bytes : media_scratch_bytes;
            retained_bytes -= scratch_bytes;
            scratch = std::move(entry);
            scratch_bytes = bytes;
            retained_bytes += scratch_bytes;
            return scratch;
        }
        lru.push_front(Slot{init_kind, entry.src_keep.get(),
                            std::move(entry), bytes});
        retained_bytes += bytes;
        auto& index = init_kind ? init_index : media_index;
        index.emplace(lru.front().key, lru.begin());
        return lru.front().entry;
    }

    const PreparedTemplate& get(
        bool init_kind,
        const std::shared_ptr<const std::string>& src,
        const std::vector<std::string>& identifiers,
        TemplateVals approx_vals,
        ManifestBudgetPtr budget, WarnFn2 warn,
        const std::optional<std::string>& rep_id) {
        auto& index = init_kind ? init_index : media_index;
        auto it = index.find(src.get());
        if (it != index.end()) {
            const PreparedTemplate& cached = it->second->entry;
            // A spent negative entry judged with a longer id
            // may be affordable for this shorter one; anything
            // else cached is final (the pools only shrink).
            bool retry = cached.spent &&
                         !budget->fragment_budget_spent_for(
                             approx_expanded(cached, rep_id));
            if (!retry) {
                lru.splice(lru.begin(), lru, it->second);
                return lru.front().entry;
            }
            retained_bytes -= it->second->bytes;
            lru.erase(it->second);
            index.erase(it);
        }
        PreparedTemplate entry;
        entry.src_keep = src;
        if (src->size() > kMaxTemplateBytes) {
            // prepare_template would reject it; do not retain a
            // copy of an over-cap template in the cache either.
            entry.rejected = true;
            entry.src_keep.reset();
            PreparedTemplate& scratch =
                init_kind ? init_scratch : media_scratch;
            long long& scratch_bytes =
                init_kind ? init_scratch_bytes : media_scratch_bytes;
            retained_bytes -= scratch_bytes;
            scratch = std::move(entry);
            scratch_bytes = entry_bytes(scratch);
            retained_bytes += scratch_bytes;
            return scratch;
        }
        static constexpr std::string_view kToken = "$RepresentationID$";
        for (size_t p = 0;
             (p = src->find(kToken, p)) != std::string::npos;
             p += kToken.size())
            ++entry.rep_token_count;
        entry.approx_expanded_base =
            static_cast<long long>(src->size()) -
            entry.rep_token_count *
                static_cast<long long>(kToken.size());
        if (entry.approx_expanded_base < 0)
            entry.approx_expanded_base = 0;
        // Spent check before preparing, on the source-size
        // estimate of the expanded fragment length.  The other
        // $...$ tokens shrink the true length, so a template
        // made of little else can be judged spent slightly
        // before the pool is truly exhausted for it; that only
        // truncates a little earlier, near exhaustion.  A
        // template whose fragments can no longer be charged
        // is not prepared at all, however often it recurs.
        if (budget->fragment_budget_spent_for(
                approx_expanded(entry, rep_id))) {
            entry.spent = true;
            return insert(init_kind, std::move(entry));
        }
        if (entry.rep_token_count > 0 &&
            src->find('\x01') != std::string::npos) {
            entry.per_rep = true;
            return insert(init_kind, std::move(entry));
        }
        // Twice the source size, as in materialize_template:
        // the prepared form can be that large.
        if (!budget->take_prepare(
                warn, 2 * static_cast<long long>(src->size()))) {
            entry.unavailable = true;
            return insert(init_kind, std::move(entry));
        }
        entry.prepared = prepare_template(
            *src,
            entry.rep_token_count
                ? std::optional<std::string>(kRepIdSentinel)
                : std::nullopt,
            identifiers);
        entry.rejected = !entry.prepared;
        if (entry.prepared)
            entry.approx_expanded_base =
                template_expanded_length(*entry.prepared,
                                         approx_vals) -
                entry.rep_token_count *
                    static_cast<long long>(kRepIdSentinel.size());
        return insert(init_kind, std::move(entry));
    }
    const PreparedTemplate& media_for(
        const std::shared_ptr<const std::string>& src,
        TemplateVals approx_vals,
        ManifestBudgetPtr budget, WarnFn2 warn,
        const std::optional<std::string>& rep_id) {
        return get(false, src, {"Number", "Bandwidth", "Time"},
                   approx_vals, budget, warn, rep_id);
    }
    const PreparedTemplate& init_for(
        const std::shared_ptr<const std::string>& src,
        TemplateVals approx_vals,
        ManifestBudgetPtr budget, WarnFn2 warn,
        const std::optional<std::string>& rep_id) {
        return get(true, src, {"Bandwidth"}, approx_vals, budget,
                   warn, rep_id);
    }
};

}  // namespace

std::vector<MpdPeriod> parse_mpd_periods(const XmlNode& mpd_doc,
                                         const std::optional<std::string>& mpd_id,
                                         const std::string& mpd_base_url_in,
                                         const std::optional<std::string>& mpd_url,
                                         const ManifestDeps& deps,
                                         const ManifestOpts& opts) {
    (void)opts;
    std::vector<MpdPeriod> out;
    if (!deps.dynamic_mpd && mpd_doc.attr("type").value_or("") == "dynamic")
        return out;
    auto ns = root_namespace(mpd_doc, "MPD");
    auto add_ns = [&](const std::string& p) { return xpath_ns(p, ns); };
    const MpdTags tags{add_ns("SegmentTimeline"), add_ns("S"),
                       add_ns("Initialization"), add_ns("SegmentList"),
                       add_ns("SegmentURL"), add_ns("SegmentTemplate"),
                       add_ns("ContentProtection"), add_ns("BaseURL"),
                       add_ns("Period"), add_ns("AdaptationSet"),
                       add_ns("Representation")};
    auto is_drm = [&](const XmlNode& el) {
        return el.find_child(tags.content_protection) != nullptr;
    };

    std::optional<double> mpd_duration;
    if (auto d = mpd_doc.attr("mediaPresentationDuration")) mpd_duration = parse_duration(*d);
    std::string mpd_base_url = mpd_base_url_in;  // Python mutates this local
    // Keyed by URL hash, not the URL: retaining a copy of every
    // distinct (possibly shared-and-long) format URL as a map
    // key was its own amplification.
    std::unordered_map<Hash128, long long, Hash128Hasher> stream_numbers;
    ManifestBudgetPtr budget = budget_of(deps);
    bool warned_base_url = false;
    // Prepared segment templates, cached for the whole parse
    // (see TemplateCache): a template shared across
    // AdaptationSets or Periods is prepared once.
    TemplateCache template_cache;

    // Shared-element lookups hoisted out of the representation
    // loop: find_child rescans the element's children, so
    // asking the AdaptationSet (whose children are the
    // representations) for its BaseURL / ContentProtection
    // per representation was quadratic in the representation
    // count, and likewise Period/MPD per representation.
    const std::string& base_url_tag = tags.base_url;
    const XmlNode* mpd_base_el = mpd_doc.find_child(base_url_tag);
    auto periods = mpd_doc.find_children(tags.period);
    for (size_t period_idx = 0; period_idx < periods.size(); ++period_idx) {
        const XmlNode& period = *periods[period_idx];
        MpdPeriod entry;
        // Period entries are retained too; a manifest of nothing
        // but empty Period elements must not accumulate them
        // uncharged.  Measure the id in place and charge before
        // copying it.  The budget only shrinks, so exhaustion
        // ends the parse.
        const std::string* period_id = attr_ptr(period, "id");
        long long period_id_bytes =
            period_id ? static_cast<long long>(period_id->size())
                      : 16;
        if (!budget->take_retained(deps.warn, period_id_bytes))
            break;
        entry.id = period_id ? *period_id
                             : "period-" + std::to_string(period_idx);
        std::optional<double> period_duration;
        if (const std::string* d = attr_ptr(period, "duration");
            d && d->size() <= kMaxNumericAttrBytes)
            period_duration = parse_duration(*d);
        // Python: parse_duration(...) or mpd_duration -- a
        // PT0S period duration falls back too.
        if (!period_duration || *period_duration == 0)
            period_duration = mpd_duration;
        MsInfo period_ms = extract_multisegment_info(period, MsInfo{}, tags);
        const XmlNode* period_base_el = period.find_child(base_url_tag);
        SubtitleIndex subtitle_index;

        for (const XmlNode* adaptation_set : period.find_children(tags.adaptation_set)) {
            MsInfo adapt_ms = extract_multisegment_info(*adaptation_set, period_ms, tags);
            const XmlNode* adapt_base_el =
                adaptation_set->find_child(base_url_tag);
            bool adapt_drm = is_drm(*adaptation_set);
            // parse_codecs over a shared long codecs attribute,
            // cached by attribute identity within the set.
            std::unordered_map<const std::string*, ParseCodecsResult>
                codecs_cache;
            for (const XmlNode* representation : adaptation_set->find_children(tags.representation)) {
                // Representation attributes win over AdaptationSet
                // ones, looked up in place: copying the merged
                // attribute map per representation duplicated every
                // shared attribute string (a long shared codecs /
                // mimeType value times the representation count).
                auto geta_ptr = [&](const char* k) -> const std::string* {
                    if (const std::string* v = attr_ptr(*representation, k))
                        return v;
                    return attr_ptr(*adaptation_set, k);
                };
                const std::string* mime_ptr = geta_ptr("mimeType");
                if (!mime_ptr) continue;  // Python raises KeyError
                // A mime type is a short token; an implausibly long
                // shared one is retained/copied per representation
                // (and echoed in warnings), so skip it outright.
                if (mime_ptr->size() > 256) continue;
                std::string mime_type = *mime_ptr;
                const std::string* content_ptr = geta_ptr("contentType");
                std::string content_type =
                    content_ptr && content_ptr->size() <= 64
                        ? *content_ptr
                        : [&] {
                              size_t slash = mime_type.find('/');
                              return slash == std::string::npos
                                         ? mime_type
                                         : mime_type.substr(0, slash);
                          }();
                const std::string* codec_ptr = geta_ptr("codecs");
                std::string codec_str =
                    codec_ptr && codec_ptr->size() <= 4096 ? *codec_ptr : "";
                // Borrowed, not copied: a shared supplementalCodecs
                // value is retained in every format_note, so it is
                // measured here, charged with the format below,
                // and only copied once that charge has passed.
                const std::string* supplemental_ptr = geta_ptr(
                    "{urn:scte:dash:scte214-extensions}supplementalCodecs");
                ParseCodecsResult codecs;
                bool rawcc = false;
                if (mime_type == "application/x-rawcc") {
                    rawcc = true;
                } else if (codec_ptr) {
                    auto cit = codecs_cache.find(codec_ptr);
                    if (cit != codecs_cache.end()) {
                        codecs = cit->second;
                    } else {
                        codecs = parse_codecs(codec_str);
                        codecs_cache.emplace(codec_ptr, codecs);
                    }
                } else {
                    codecs = parse_codecs(codec_str);
                }
                if (content_type != "video" && content_type != "audio" && content_type != "text") {
                    if (mime_type == "image/avif" || mime_type == "image/jpeg") {
                        content_type = mime_type;
                    } else if (codecs.vcodec && *codecs.vcodec != "none") {
                        content_type = "video";
                    } else if (codecs.acodec && *codecs.acodec != "none") {
                        content_type = "audio";
                    } else if (rawcc && codec_str != "none") {
                        // Python: codecs = {'scodec': codec_str},
                        // which the scodec branch classifies text.
                        content_type = "text";
                    } else if (codecs.scodec && *codecs.scodec != "none") {
                        content_type = "text";
                    } else {
                        auto ext = mimetype2ext(mime_type);
                        if (ext && (*ext == "tt" || *ext == "dfxp" || *ext == "ttml" ||
                                    *ext == "xml" || *ext == "json")) {
                            content_type = "text";
                        } else {
                            if (deps.warn)
                                deps.warn("Unknown MIME type " + mime_type + " in DASH manifest");
                            continue;
                        }
                    }
                }

                // BaseURL chain, measured before it is copied:
                // the shared Period/AdaptationSet text is retained
                // in every format under it, so its length is
                // charged (and capped) before building the string.
                // Levels are prepended innermost-first until the
                // result is an absolute http(s) URL, as before.
                const XmlNode* rep_base_el = nullptr;
                const std::string* base_parts[4] = {nullptr, nullptr,
                                                    nullptr, nullptr};
                size_t base_part_count = 0;
                long long base_len = 0;
                bool base_too_long = false;
                {
                    std::string prefix;  // first chars of the concatenation
                    rep_base_el =
                        representation->find_child(base_url_tag);
                    for (const XmlNode* b :
                         {rep_base_el, adapt_base_el, period_base_el,
                          mpd_base_el}) {
                        if (!b || b->text.empty()) continue;
                        if (b->text.size() > kMaxBaseUrlBytes)
                            base_too_long = true;
                        base_parts[base_part_count++] = &b->text;
                        base_len += static_cast<long long>(b->text.size());
                        // Only the first bytes are needed to spot
                        // an absolute URL; concatenating the whole
                        // (possibly huge, over-cap) BaseURL text
                        // to take substr(0, 8) copied it in full
                        // per representation, before any charge.
                        prefix = (b->text.substr(0, 8) + prefix)
                                     .substr(0, 8);
                        if (starts_with_http(prefix)) break;
                    }
                }
                if (base_too_long || base_len > (long long)kMaxBaseUrlBytes) {
                    if (!warned_base_url) {
                        warned_base_url = true;
                        if (deps.warn)
                            deps.warn("DASH BaseURL is implausibly long; "
                                      "skipping its representations");
                    }
                    continue;
                }
                const std::string* rep_id_ptr = geta_ptr("id");
                const std::string* lang_ptr = geta_ptr("lang");
                // Charge the format slot and the strings it will
                // retain (base URL in url/fragment_base_url, the
                // manifest URL, id, language, supplemental codecs)
                // before copying any of them.  This is the charge
                // that was missing: previously only generated
                // fragments were priced, so shared-string formats
                // accumulated without bound.
                long long retained_estimate =
                    2 * base_len +
                    static_cast<long long>(mpd_base_url.size()) +
                    size_of(mpd_url) + size_of(rep_id_ptr) +
                    size_of(lang_ptr) + size_of(supplemental_ptr) +
                    size_of(mpd_id) +
                    static_cast<long long>(codec_str.size()) + 256;
                if (!budget->take_format(deps.warn, retained_estimate))
                    continue;
                std::string base_url;
                base_url.reserve(static_cast<size_t>(base_len));
                for (size_t i = base_part_count; i-- > 0;)
                    base_url += *base_parts[i];
                if (!mpd_base_url.empty() && !base_url.empty() && base_url[0] == '/') {
                    base_url = join_url(mpd_base_url, base_url);
                } else if (!mpd_base_url.empty() && !starts_with_http(base_url)) {
                    if (mpd_base_url.empty() || mpd_base_url.back() != '/') mpd_base_url += '/';
                    base_url = mpd_base_url + base_url;
                }
                std::optional<std::string> representation_id =
                    rep_id_ptr ? std::optional<std::string>(*rep_id_ptr)
                               : std::nullopt;
                std::optional<std::string> lang =
                    lang_ptr ? std::optional<std::string>(*lang_ptr)
                             : std::nullopt;
                const XmlNode* url_el = rep_base_el;
                std::optional<long long> filesize;
                if (url_el) {
                    filesize = ion_attr(
                        *url_el,
                        "{http://youtube.com/yt/2012/10/10}contentLength");
                }
                // Numeric attributes are parsed in place (and
                // length-capped), never copied out first.
                auto ion_geta = [&](const char* k) {
                    const std::string* v = geta_ptr(k);
                    if (!v || v->size() > kMaxNumericAttrBytes)
                        return std::optional<long long>();
                    return int_or_none(Value(*v));
                };
                auto bandwidth = ion_geta("bandwidth");
                std::string format_id = representation_id.value_or(content_type);
                if (mpd_id && !mpd_id->empty())
                    format_id = *mpd_id + "-" + format_id;

                Value f;
                if (content_type == "video" || content_type == "audio") {
                    auto mt_ext = mimetype2ext(mime_type);
                    std::optional<std::string> lang_out;
                    if (lang && *lang != "mul" && *lang != "und" && *lang != "zxx" &&
                        *lang != "mis")
                        lang_out = *lang;
                    f = Value::object({
                        {"format_id", Value(format_id)},
                        {"manifest_url", str_or_null(mpd_url)},
                        {"ext", str_or_null(mt_ext)},
                        {"width", ll_or_null(ion_geta("width"))},
                        {"height", ll_or_null(ion_geta("height"))},
                        {"tbr", bandwidth ? Value(static_cast<double>(*bandwidth) / 1000.0) : Value()},
                        {"asr", ll_or_null(ion_geta("audioSamplingRate"))},
                        {"fps", ll_or_null(ion_geta("frameRate"))},
                        {"language", str_or_null(lang_out)},
                        {"format_note", Value(join_nonempty(
                                               {std::optional<std::string>("DASH " + content_type),
                                                supplemental_ptr
                                                    ? std::optional<std::string>(*supplemental_ptr)
                                                    : std::nullopt},
                                               ", "))},
                        {"filesize", ll_or_null(filesize)},
                        {"container", Value(mt_ext.value_or("") + "_dash")},
                    });
                    if (rawcc) f.set("scodec", Value(codec_str));
                    else apply_codecs(f, codecs);
                    if (content_type == "video") {
                        const Value* w = f.find("width");
                        const Value* h = f.find("height");
                        if (w && h && w->is_number() && h->is_number() && w->as_number() > 0 &&
                            h->as_number() > 0) {
                            double ar = std::round(w->as_number() / h->as_number() * 100.0) / 100.0;
                            const std::string* sar = geta_ptr("sar");
                            if (sar && sar->size() <= 64) {
                                PyRegex rx(R"(^([0-9]+):([0-9]+)$)");
                                RegexMatch m;
                                if (rx.match(*sar, m)) {
                                    double sar_ar = w->as_number() * std::stod(m[1].str()) /
                                                    (h->as_number() * std::stod(m[2].str()));
                                    if (sar_ar > 0) ar = std::round(sar_ar * 100.0) / 100.0;
                                }
                            }
                            f.set("aspect_ratio", Value(ar));
                        }
                    }
                } else if (content_type == "text") {
                    f = Value::object({
                        {"ext", str_or_null(mimetype2ext(mime_type))},
                        {"manifest_url", str_or_null(mpd_url)},
                        {"filesize", ll_or_null(filesize)},
                    });
                } else {  // image/avif, image/jpeg
                    f = Value::object({
                        {"format_id", Value(format_id)},
                        {"ext", Value("mhtml")},
                        {"manifest_url", str_or_null(mpd_url)},
                        {"format_note", Value("DASH storyboards (" +
                                              mimetype2ext(mime_type).value_or("") + ")")},
                        {"acodec", Value("none")},
                        {"vcodec", Value("none")},
                    });
                }
                if (adapt_drm || is_drm(*representation))
                    f.set("has_drm", Value(true));

                MsInfo rep_ms = extract_multisegment_info(*representation, adapt_ms, tags);
                // Prepared templates come from the parse-wide
                // cache (see TemplateCache).  The fragment budget
                // is checked against the template's approximate
                // expanded length before materialising a
                // per-representation copy, so once it cannot
                // afford one more fragment from this template,
                // no preparation or copying happens at all.
                bool init_charged = false;
                // Python substitutes $Bandwidth$ with the
                // bandwidth (None raises); a literal
                // initialization template needs no bandwidth
                // and is still used.  With a $Bandwidth$ token
                // and no bandwidth, keep the inherited
                // initialization_url instead of raising.
                bool init_needs_bandwidth =
                    rep_ms.initialization &&
                    (rep_ms.initialization->find("$Bandwidth$") !=
                         std::string::npos ||
                     rep_ms.initialization->find("$Bandwidth%") !=
                         std::string::npos);
                long long bw = bandwidth.value_or(0);
                if (rep_ms.initialization &&
                    (bandwidth || !init_needs_bandwidth) &&
                    (rep_ms.media || rep_ms.has_segment_urls)) {
                    const PreparedTemplate& init_entry =
                        template_cache.init_for(
                            rep_ms.initialization,
                            {{"Bandwidth", bw}}, budget,
                            deps.warn, representation_id);
                    const std::string* tmpl = nullptr;
                    std::optional<std::string> own_tmpl;
                    bool init_spent =
                        !init_entry.rejected &&
                        (init_entry.spent || init_entry.unavailable ||
                         budget->fragment_budget_spent_for(
                             approx_expanded(init_entry,
                                             representation_id)));
                    if (!init_spent)
                        tmpl = materialize_template(
                            init_entry, representation_id,
                            {"Bandwidth"}, own_tmpl, budget,
                            deps.warn);
                    if (init_spent) {
                        // Surface the truncation warning the
                        // fragment charge would have emitted
                        // (the prepare pool warns for itself).
                        if (!init_entry.unavailable)
                            (void)budget->take_fragment(
                                deps.warn,
                                approx_expanded(init_entry,
                                                representation_id));
                        rep_ms.initialization_url.reset();
                    } else if (tmpl) {
                        // The init URL is retained as a fragment;
                        // charge it before expanding the template
                        // into a copy.  (Charged here, not below:
                        // expansion is the allocation.)
                        long long init_len = template_expanded_length(
                            *tmpl, {{"Bandwidth", bw}});
                        if (budget->take_fragment(deps.warn, init_len)) {
                            init_charged = true;
                            rep_ms.initialization_url =
                                std::make_shared<const std::string>(
                                    apply_template(
                                        *tmpl, {{"Bandwidth", bw}}));
                        } else {
                            rep_ms.initialization_url.reset();
                        }
                    } else if (deps.warn && !init_entry.warned) {
                        init_entry.warned = true;
                        deps.warn("Initialization template expands too "
                                  "large; ignoring it");
                    }
                }
                auto location_key = [](const std::string& loc) {
                    return starts_with_http(loc) ? "url" : "path";
                };

                // Media template: omit preparation (and fragment
                // generation) once the fragment budget is spent
                // for a fragment of this template's expanded size.
                const std::string* media_template = nullptr;
                std::optional<std::string> own_media_template;
                bool media_template_rejected = false;
                bool media_template_spent = false;
                if (!rep_ms.has_segment_urls && rep_ms.media) {
                    const PreparedTemplate& media_entry =
                        template_cache.media_for(
                            rep_ms.media,
                            {{"Number", rep_ms.start_number},
                             {"Bandwidth", bandwidth.value_or(0)},
                             {"Time", 0}},
                            budget, deps.warn, representation_id);
                    if (media_entry.rejected) {
                        media_template_rejected = true;
                    } else if (media_entry.spent ||
                               media_entry.unavailable ||
                               budget->fragment_budget_spent_for(
                                   approx_expanded(media_entry,
                                                   representation_id))) {
                        // No fragment from this template can be
                        // charged any more: omit materialising
                        // (and generating) for this and every
                        // later representation.  Surface the
                        // truncation warning the fragment charge
                        // would have emitted (once, via the
                        // budget's warned flag; the prepare
                        // pool warns for itself).
                        if (!media_entry.unavailable)
                            (void)budget->take_fragment(
                                deps.warn,
                                approx_expanded(media_entry,
                                                representation_id));
                        media_template_spent = true;
                    } else {
                        media_template = materialize_template(
                            media_entry, representation_id,
                            {"Number", "Bandwidth", "Time"},
                            own_media_template, budget, deps.warn);
                        media_template_rejected = !media_template;
                    }
                    if (media_template_rejected && deps.warn &&
                        !media_entry.warned) {
                        media_entry.warned = true;
                        deps.warn("Media template expands too large; "
                                  "ignoring its fragments");
                    }
                }
                if (media_template_spent) {
                    // Same shape as budget-exhausted generation:
                    // an (empty) fragment list the init fragment
                    // can still attach to, not a bare base URL.
                    rep_ms.fragments.clear();
                    rep_ms.has_fragments = true;
                }
                // The initialization fragment is a fragment like any
                // other: charge it, or a long init URL per
                // representation bypasses the budget entirely.
                // Reserve before generating media fragments so they
                // cannot spend the budget out from under it.
                if (!init_charged && rep_ms.initialization_url &&
                    (rep_ms.media || rep_ms.has_segment_urls)) {
                    init_charged = budget->take_fragment(
                        deps.warn,
                        (long long)rep_ms.initialization_url->size());
                }
                if (media_template) {
                    std::string media_key = location_key(*media_template);
                    if (media_template->find("%(Number") != std::string::npos && !rep_ms.s) {
                        std::optional<double> segment_duration;
                        if (!rep_ms.total_number && rep_ms.segment_duration) {
                            // timescale/duration of 0: float_or_none
                            // upstream returns None, total becomes 0.
                            if (rep_ms.timescale != 0) {
                                double sd = *rep_ms.segment_duration / rep_ms.timescale;
                                segment_duration = sd;
                                double total = 0;
                                if (period_duration && sd != 0)
                                    total = *period_duration / sd;
                                // Clamp before the cast: a tiny segment
                                // duration over a huge period duration
                                // overflows long long (UB) otherwise.
                                if (!(total > 0)) total = 0;
                                if (total > 4e12) total = 4e12;
                                rep_ms.total_number =
                                    static_cast<long long>(std::ceil(total));
                            } else {
                                rep_ms.total_number = 0;
                            }
                        }
                        rep_ms.fragments.clear();
                        rep_ms.has_fragments = true;
                        long long total = rep_ms.total_number.value_or(0);
                        for (long long i = 0; i < total; ++i) {
                            long long n = sat_add_ll(rep_ms.start_number, i);
                            TemplateVals vals{
                                {"Number", n}, {"Bandwidth", bandwidth.value_or(0)}};
                            if (!budget->take_fragment(deps.warn,
                                             template_expanded_length(*media_template, vals)))
                                break;
                            std::string u = apply_template(*media_template, vals);
                            Value frag = Value::object({
                                {media_key, Value(u)},
                                {"duration", num_or_null(segment_duration)},
                            });
                            rep_ms.fragments.push_back(std::move(frag));
                        }
                    } else {
                        rep_ms.fragments.clear();
                        rep_ms.has_fragments = true;
                        long long segment_time = 0;
                        std::optional<long long> segment_d;
                        long long segment_number = rep_ms.start_number;
                        auto add_segment = [&]() {
                            TemplateVals vals{
                                {"Time", segment_time},
                                {"Bandwidth", bandwidth.value_or(0)},
                                {"Number", segment_number}};
                            if (!budget->take_fragment(deps.warn,
                                             template_expanded_length(*media_template, vals)))
                                return false;
                            std::string u = apply_template(*media_template, vals);
                            Value frag = Value::object({
                                {media_key, Value(u)},
                                {"duration", segment_d && rep_ms.timescale != 0
                                                 ? Value(static_cast<double>(*segment_d) /
                                                         rep_ms.timescale)
                                                 : Value()},
                            });
                            rep_ms.fragments.push_back(std::move(frag));
                            return true;
                        };
                        if (rep_ms.s) {
                            bool exhausted = false;
                            for (const SegS& s : *rep_ms.s) {
                                if (exhausted) break;
                                segment_time = s.t != 0 ? s.t : segment_time;
                                segment_d = s.d;
                                // r=-1 (or any negative) adds no repeats,
                                // matching upstream range(r).
                                long long count =
                                    s.r > 0 ? (s.r == LLONG_MAX ? LLONG_MAX
                                                                : s.r + 1)
                                            : 1;
                                for (long long i = 0; i < count; ++i) {
                                    if (i > 0)
                                        segment_time = sat_add_ll(
                                            segment_time, segment_d.value_or(0));
                                    if (!add_segment()) { exhausted = true; break; }
                                    segment_number = sat_add_ll(segment_number, 1);
                                }
                                segment_time =
                                    sat_add_ll(segment_time, segment_d.value_or(0));
                            }
                        }
                    }
                } else if (!rep_ms.has_segment_urls && rep_ms.media) {
                    // Media template rejected above: no fragments,
                    // like a budget-exhausted list.
                    rep_ms.fragments.clear();
                    rep_ms.has_fragments = true;
                } else if (rep_ms.has_segment_urls && rep_ms.s) {
                    rep_ms.fragments.clear();
                    rep_ms.has_fragments = true;
                    size_t segment_index = 0;
                    const std::vector<std::string>& seg_urls =
                        *rep_ms.segment_urls;
                    bool spent = false;
                    for (const SegS& s : *rep_ms.s) {
                        if (spent) break;
                        std::optional<double> duration;
                        if (rep_ms.timescale != 0)
                            duration = static_cast<double>(s.d) / rep_ms.timescale;
                        // Upstream range(r + 1): r=-1 yields nothing here.
                        long long count =
                            s.r >= 0
                                ? (s.r == LLONG_MAX ? LLONG_MAX : s.r + 1)
                                : 0;
                        for (long long i = 0; i < count; ++i) {
                            if (segment_index >= seg_urls.size()) break;
                            if (!budget->take_fragment(
                                    deps.warn,
                                    (long long)seg_urls[segment_index].size())) {
                                spent = true;
                                break;
                            }
                            std::string uri = seg_urls[segment_index++];
                            rep_ms.fragments.push_back(Value::object({
                                {location_key(uri), Value(uri)},
                                {"duration", num_or_null(duration)},
                            }));
                        }
                    }
                } else if (rep_ms.has_segment_urls) {
                    rep_ms.fragments.clear();
                    rep_ms.has_fragments = true;
                    std::optional<double> segment_duration;
                    if (rep_ms.segment_duration && rep_ms.timescale != 0)
                        segment_duration = *rep_ms.segment_duration / rep_ms.timescale;
                    for (const std::string& u : *rep_ms.segment_urls) {
                        if (!budget->take_fragment(deps.warn, (long long)u.size())) break;
                        Value frag = Value::object({{location_key(u), Value(u)}});
                        // Python: if segment_duration: -- 0 omits
                        // the key, unlike the timeline branch.
                        if (segment_duration && *segment_duration != 0)
                            frag.set("duration", Value(*segment_duration));
                        rep_ms.fragments.push_back(std::move(frag));
                    }
                }

                // Period duration from fragment durations, before
                // the fragment list is moved into the format.
                if (rep_ms.has_fragments &&
                    (!period_duration || *period_duration == 0)) {
                    double sum = 0;
                    bool all = true;
                    for (const auto& fr : rep_ms.fragments) {
                        const Value* d = fr.find("duration");
                        if (!d || !d->is_number()) { all = false; break; }
                        sum += d->as_number();
                    }
                    if (all && !rep_ms.fragments.empty())
                        period_duration = sum;
                }
                if (rep_ms.has_fragments) {
                    f.set("url", Value(mpd_url.value_or(base_url)));
                    f.set("fragment_base_url", Value(base_url));
                    // Move the fragment list in: copying it duplicated
                    // every fragment URL a second time.
                    Value frags(std::move(rep_ms.fragments));
                    if (rep_ms.initialization_url) {
                        const std::string& init_url =
                            *rep_ms.initialization_url;
                        // Python: if not f.get('url'): f['url'] = init url
                        if (f.get_string("url").empty())
                            f.set("url", Value(init_url));
                        if (init_charged)
                            frags.as_array().insert(
                                frags.as_array().begin(),
                                Value::object({{location_key(init_url),
                                                Value(init_url)}}));
                    }
                    f.set("fragments", std::move(frags));
                    f.set("protocol", Value((mime_type == "image/avif" || mime_type == "image/jpeg")
                                                ? "mhtml"
                                                : "http_dash_segments"));
                } else {
                    f.set("url", Value(base_url));
                }

                if (content_type == "video" || content_type == "audio" ||
                    content_type == "image/avif" || content_type == "image/jpeg") {
                    const Value* url_v = f.find("url");
                    Hash128 url_key = hash128_of(
                        url_v && url_v->is_string() ? url_v->as_string()
                                                    : std::string_view{});
                    f.set("manifest_stream_number",
                          Value(static_cast<double>(
                              stream_numbers[url_key])));
                    stream_numbers[url_key] += 1;
                    entry.formats.push_back(std::move(f));
                } else if (content_type == "text") {
                    std::string lang_key = (lang && !lang->empty()) ? *lang : "und";
                    subtitle_array(entry.subtitles, lang_key,
                                   subtitle_index)
                        .as_array()
                        .push_back(std::move(f));
                }
            }
        }
        out.push_back(std::move(entry));
    }
    return out;
}

std::pair<std::vector<Value>, Value> merge_mpd_periods(
    const std::vector<MpdPeriod>& periods, WarnFn2 warn) {
    std::vector<Value> formats;
    Value subtitles = Value::object({});
    SubtitleIndex subtitle_index;
    bool warned_multi_subs = false;
    // Merge key: all items except format_id / fragments /
    // manifest_stream_number (and is_dash_periods, added below).
    // The key used to be materialised as a JSON dump of the
    // format and retained in a std::map: with a shared long
    // BaseURL/manifest URL in every format that retained another
    // full copy per distinct format, and map comparisons over
    // long keys made merging quadratic in key length.  Hash the
    // key fields incrementally instead (no copy, no retained
    // key), bucket by the 128-bit hash, and confirm equality
    // against the retained format itself.
    auto key_excluded = [](const std::string& k) {
        return k == "format_id" || k == "fragments" ||
               k == "manifest_stream_number" || k == "is_dash_periods";
    };
    std::function<void(Hash128&, const Value&, int)> hash_value =
        [&](Hash128& h, const Value& v, int depth) {
            auto mix = [&h](std::string_view sv) {
                Hash128 part = hash128_of(sv);
                h.a = (h.a ^ part.a) * 1099511628211ULL;
                h.b = (h.b ^ part.b) * 14029467366897019727ULL;
            };
            if (depth > 32) {
                mix("deep");
            } else if (v.is_string()) {
                mix("s");
                mix(v.as_string());
            } else if (v.is_number()) {
                double d = v.as_number();
                mix("n");
                mix(std::string_view(
                    reinterpret_cast<const char*>(&d), sizeof(d)));
            } else if (v.is_bool()) {
                mix(v.as_bool() ? "t" : "f");
            } else if (v.is_array()) {
                mix("[");
                for (const Value& e : v.as_array()) hash_value(h, e, depth + 1);
                mix("]");
            } else if (v.is_object()) {
                mix("{");
                for (const auto& kv : v.as_object()) {
                    mix(kv.first);
                    hash_value(h, kv.second, depth + 1);
                }
                mix("}");
            } else {
                mix("0");
            }
        };
    auto format_hash = [&](const Value& f) {
        Hash128 h{1469598103934665603ULL, 1099511628211ULL};
        if (f.is_object()) {
            for (const auto& kv : f.as_object()) {
                if (key_excluded(kv.first)) continue;
                Hash128 part = hash128_of(kv.first);
                h.a = (h.a ^ part.a) * 1099511628211ULL;
                h.b = (h.b ^ part.b) * 14029467366897019727ULL;
                hash_value(h, kv.second, 0);
            }
        }
        return h;
    };
    auto key_equal = [&](const Value& a, const Value& b) {
        if (!a.is_object() || !b.is_object()) return a == b;
        size_t count_a = 0, count_b = 0;
        for (const auto& kv : a.as_object())
            if (!key_excluded(kv.first)) ++count_a;
        for (const auto& kv : b.as_object())
            if (!key_excluded(kv.first)) ++count_b;
        if (count_a != count_b) return false;
        for (const auto& kv : a.as_object()) {
            if (key_excluded(kv.first)) continue;
            const Value* bv = b.find(kv.first);
            if (!bv || !(*bv == kv.second)) return false;
        }
        return true;
    };
    std::unordered_map<Hash128, std::vector<size_t>, Hash128Hasher>
        by_hash;
    for (const MpdPeriod& period : periods) {
        for (const Value& f : period.formats) {
            Hash128 h = format_hash(f);
            size_t found = formats.size();
            auto it = by_hash.find(h);
            if (it != by_hash.end()) {
                for (size_t idx : it->second) {
                    if (key_equal(formats[idx], f)) {
                        found = idx;
                        break;
                    }
                }
            }
            if (found == formats.size()) {
                Value merged = f;  // one copy, only for a new format
                merged.set("is_dash_periods", Value(true));
                by_hash[h].push_back(formats.size());
                formats.push_back(std::move(merged));
            } else if (const Value* nf = f.find("fragments")) {
                Value* existing = &formats[found];
                Value* ef = existing->find("fragments");
                if (ef && nf->is_array() && ef->is_array()) {
                    ef->as_array().reserve(ef->as_array().size() +
                                           nf->as_array().size());
                    for (const auto& fr : nf->as_array())
                        ef->as_array().push_back(fr);
                } else if (!ef) {
                    existing->set("fragments", *nf);
                }
            }
        }
        if (!subtitles.as_object().empty() && !period.subtitles.as_object().empty() &&
            !warned_multi_subs) {
            warned_multi_subs = true;
            if (warn) warn("Found subtitles in multiple periods in the DASH manifest");
        }
        merge_subs_into(subtitles, period.subtitles, subtitle_index);
    }
    return {formats, subtitles};
}

std::pair<std::vector<Value>, Value> parse_mpd_formats_and_subtitles(
    const XmlNode& mpd_doc, const std::optional<std::string>& mpd_id,
    const std::string& mpd_base_url, const std::optional<std::string>& mpd_url,
    const ManifestDeps& deps, const ManifestOpts& opts) {
    auto periods = parse_mpd_periods(mpd_doc, mpd_id, mpd_base_url, mpd_url, deps, opts);
    return merge_mpd_periods(periods, deps.warn);
}

std::vector<Value> parse_mpd_formats(
    const XmlNode& mpd_doc, const std::optional<std::string>& mpd_id,
    const std::string& mpd_base_url, const std::optional<std::string>& mpd_url,
    const ManifestDeps& deps, const ManifestOpts& opts) {
    auto [fmts, subs] = parse_mpd_formats_and_subtitles(mpd_doc, mpd_id, mpd_base_url,
                                                       mpd_url, deps, opts);
    if (!subs.as_object().empty() && deps.warn)
        deps.warn("Ignoring subtitle tracks found in the DASH manifest");
    return fmts;
}

std::vector<MpdPeriod> extract_mpd_periods(const WebpageFetcher& fetch,
                                           const std::string& mpd_url,
                                           const std::optional<std::string>& video_id,
                                           const ManifestDeps& deps,
                                           const ManifestOpts& opts) {
    bool fatal = opts.fatal && !deps.ignore_no_formats_error;
    if (budget_of(deps)->format_budget_spent()) return {};
    auto res = download_xml_doc(fetch, mpd_url, video_id, fatal, false,
                     budget_of(deps), deps.warn, ManifestKind::Dash);
    if (!res) return {};
    std::string final_url = res->second;
    std::string mpd_base;
    try {
        mpd_base = base_url(final_url);
    } catch (...) {
        mpd_base = "";
    }
    return parse_mpd_periods(res->first, opts.mpd_id, mpd_base, final_url, deps, opts);
}

std::pair<std::vector<Value>, Value> extract_mpd_formats_and_subtitles(
    const WebpageFetcher& fetch, const std::string& mpd_url,
    const std::optional<std::string>& video_id, const ManifestDeps& deps,
    const ManifestOpts& opts) {
    auto periods = extract_mpd_periods(fetch, mpd_url, video_id, deps, opts);
    return merge_mpd_periods(periods, deps.warn);
}

std::vector<Value> extract_mpd_formats(const WebpageFetcher& fetch,
                                       const std::string& mpd_url,
                                       const std::optional<std::string>& video_id,
                                       const ManifestDeps& deps,
                                       const ManifestOpts& opts) {
    auto [fmts, subs] = extract_mpd_formats_and_subtitles(fetch, mpd_url, video_id, deps, opts);
    if (!subs.as_object().empty() && deps.warn)
        deps.warn("Ignoring subtitle tracks found in the DASH manifest");
    return fmts;
}

std::optional<long long> extract_mpd_vod_duration(
    const WebpageFetcher& fetch, const std::string& mpd_url,
    const std::optional<std::string>& video_id, const ManifestDeps& deps) {
    auto res = download_xml_doc(fetch, mpd_url, video_id, false, false,
                     budget_of(deps), deps.warn, ManifestKind::Dash);
    if (!res) return std::nullopt;
    auto d = res->first.attr("mediaPresentationDuration");
    if (!d) return std::nullopt;
    auto dur = parse_duration(*d);
    if (!dur) return std::nullopt;
    return clamp_ll_from_double(*dur);
}

// ---- ISM / Smooth Streaming ----

std::pair<std::vector<Value>, Value> parse_ism_formats_and_subtitles(
    const XmlNode& ism_doc, const std::string& ism_url,
    const std::optional<std::string>& ism_id, WarnFn2 warn,
    ManifestBudgetPtr budget_in) {
    std::vector<Value> formats;
    Value subtitles = Value::object({});
    SubtitleIndex subtitle_index;
    // Hoisted: find_child rescans the document's children, so
    // asking per track was tracks x streams.
    bool has_protection = ism_doc.find_child("Protection") != nullptr;
    const std::string* is_live = attr_ptr(ism_doc, "IsLive");
    if (is_live && *is_live == "TRUE") return {formats, subtitles};
    auto duration_v = ion_attr(ism_doc, "Duration");
    if (!duration_v) return {formats, subtitles};  // Python raises KeyError
    long long duration = *duration_v;
    // Upstream `int_or_none(...) or 10000000`: 0 also falls back, and
    // must not reach the division below.
    long long timescale = ion_attr(ism_doc, "TimeScale").value_or(0);
    if (timescale == 0) timescale = 10000000;
    ManifestBudgetPtr budget = manifest_budget_or_new(budget_in);

    for (const XmlNode* stream : ism_doc.find_children("StreamIndex")) {
        const std::string* type_ptr = attr_ptr(*stream, "Type");
        std::string stream_type =
            type_ptr && type_ptr->size() <= 16 ? *type_ptr : "";
        if (stream_type != "video" && stream_type != "audio" && stream_type != "text")
            continue;
        const std::string* url_pattern = attr_ptr(*stream, "Url");
        if (!url_pattern) continue;  // Python raises KeyError
        // The Url pattern is shared by every QualityLevel track
        // and retained (expanded) in each track's fragment URLs
        // and download params; a ~100 KB pattern with 10000
        // tracks was 10000 retained formats after the fragment
        // budget was spent.  The pattern itself is capped at the
        // template cap, and each track is charged for retaining
        // it below, so the aggregate is bounded by the retained
        // budget however many tracks share the pattern.
        if (url_pattern->size() > kMaxTemplateBytes) {
            if (warn)
                warn("ISM URL pattern is implausibly long; "
                     "ignoring the stream");
            continue;
        }
        long long stream_timescale = ion_attr(*stream, "TimeScale").value_or(0);
        if (stream_timescale == 0) stream_timescale = timescale;
        // Upstream: duration * stream_timescale // timescale
        // (exact floor division).  The product of two long longs
        // fits in __int128; clamp to the same +-4e12 fail-closed
        // bound the double computation used.
        __int128 sd = static_cast<__int128>(duration) * stream_timescale;
        __int128 sd_q = sd / timescale;
        if (sd % timescale != 0 && ((sd < 0) != (timescale < 0))) --sd_q;
        long long stream_duration =
            sd_q > 4000000000000LL
                ? 4000000000000LL
                : (sd_q < -4000000000000LL
                       ? -4000000000000LL
                       : static_cast<long long>(sd_q));
        // Borrowed until charged per track below; the language
        // is a short code, so an over-long value is not copied
        // (or fed to the ISO lookup) at all.
        const std::string* stream_name_ptr = attr_ptr(*stream, "Name");
        const std::string* language_ptr = attr_ptr(*stream, "Language");
        // An over-long Language is never copied, but upstream
        // still maps it through short2long (first 2 chars, since
        // its length is not 3); do the same on a 2-byte slice.
        std::string stream_language =
            language_ptr && language_ptr->size() <= 64
                ? *language_ptr
                : (language_ptr
                       ? iso639_short2long(language_ptr->substr(0, 2))
                       : std::string());
        if (stream_language.empty()) stream_language = "und";
        if (stream_language.size() != 3) {
            std::string l = iso639_short2long(stream_language);
            stream_language = l.empty() ? "und" : l;
        }
        // Hoisted out of the track loop: find_children rescanned
        // (and reallocated) the stream's children per track, which
        // is quadratic in tracks x fragments.
        auto quality_levels = stream->find_children("QualityLevel");
        auto c_els = stream->find_children("c");
        for (const XmlNode* track : quality_levels) {
            // FourCC is a 4-char code, compared in place: copying
            // it (and echoing it in the warning) per track let a
            // long shared value amplify before any charge.
            const std::string* fourcc_ptr = attr_ptr(*track, "FourCC");
            std::optional<std::string> fourcc;
            // Upstream: track.get('FourCC') or
            // KNOWN_TAGS.get(track.get('AudioTag')) -- a missing
            // *or empty* FourCC falls back to AudioTag, while a
            // present non-empty FourCC never does, however long
            // it is (an over-long one stays nullopt here so the
            // warning below does not echo it).
            if (fourcc_ptr && !fourcc_ptr->empty() &&
                fourcc_ptr->size() <= 16)
                fourcc = *fourcc_ptr;
            if (!fourcc_ptr || fourcc_ptr->empty()) {
                static const std::map<std::string, std::string> kKnown = {
                    {"255", "AACL"}, {"65534", "EC-3"}};
                const std::string* at = attr_ptr(*track, "AudioTag");
                if (at && at->size() <= 16) {
                    auto it = kKnown.find(*at);
                    if (it != kKnown.end()) fourcc = it->second;
                }
            }
            if (!fourcc || (*fourcc != "H264" && *fourcc != "AVC1" && *fourcc != "AACL" &&
                            *fourcc != "TTML" && *fourcc != "EC-3")) {
                if (warn) warn((fourcc ? *fourcc : std::string("None")) + " is not a supported codec");
                continue;
            }
            auto bitrate_v = ion_attr(*track, "Bitrate");
            if (!bitrate_v) continue;  // Python raises KeyError
            long long tbr = floor_div_ll(*bitrate_v, 1000);  // Python //
            auto dim_attr = [&](const char* max_name,
                                const char* name) {
                const std::string* v = attr_ptr(*track, max_name);
                if (v && !v->empty()) return ion_attr(*track, max_name);
                return ion_attr(*track, name);
            };
            auto width = dim_attr("MaxWidth", "Width");
            auto height = dim_attr("MaxHeight", "Height");
            auto sampling_rate = ion_attr(*track, "SamplingRate");

            // Charge the track slot and its retained strings
            // (shared Url pattern, codec-private data, stream
            // name/language, manifest URL in url+manifest_url)
            // before copying the pattern for this track.  Past
            // the budget the track is skipped entirely, however
            // many QualityLevels the stream declares.
            const std::string* codec_private =
                attr_ptr(*track, "CodecPrivateData");
            long long retained_estimate =
                static_cast<long long>(url_pattern->size()) +
                size_of(codec_private) + size_of(stream_name_ptr) +
                static_cast<long long>(stream_language.size()) +
                2 * static_cast<long long>(ism_url.size()) + 128;
            if (!budget->take_format(warn, retained_estimate))
                continue;

            // {bitrate}/{Bitrate} substitution in one pass (the
            // regex over the shared pattern per track was
            // quadratic in pattern length x track count), with
            // the expanded length checked before allocating.
            // Upstream re.sub(r'{[Bb]itrate}', track.attrib['Bitrate'],
            // ...) inserts the raw attribute ("00128000", "+128000"),
            // not the normalized integer.  ion_attr above already
            // capped it at 128 bytes and proved it parses as an int,
            // so it cannot carry re.sub replacement escapes.
            const std::string* bitrate_raw = attr_ptr(*track, "Bitrate");
            std::string bitrate_str =
                bitrate_raw ? *bitrate_raw : std::to_string(*bitrate_v);
            long long bitrate_tokens = 0;
            for (const char* token : {"{bitrate}", "{Bitrate}"}) {
                size_t pos = 0;
                while ((pos = url_pattern->find(token, pos)) !=
                       std::string::npos) {
                    ++bitrate_tokens;
                    pos += 9;
                }
            }
            long long expanded_pattern =
                static_cast<long long>(url_pattern->size()) +
                bitrate_tokens *
                    (static_cast<long long>(bitrate_str.size()) - 9);
            if (expanded_pattern > (long long)kMaxTemplateBytes) {
                if (warn)
                    warn("ISM URL pattern expands too large; "
                         "ignoring the track");
                continue;
            }
            std::string track_url_pattern;
            track_url_pattern.reserve(
                static_cast<size_t>(expanded_pattern));
            for (size_t pos = 0; pos < url_pattern->size();) {
                if (url_pattern->compare(pos, 9, "{bitrate}") == 0 ||
                    url_pattern->compare(pos, 9, "{Bitrate}") == 0) {
                    track_url_pattern += bitrate_str;
                    pos += 9;
                } else {
                    track_url_pattern += (*url_pattern)[pos++];
                }
            }
            // urllib.parse.urljoin(base, "") is base; the utils
            // urljoin port returns nullopt for an empty path, so
            // an empty Url pattern is special-cased to the
            // manifest URL (already charged in retained_estimate,
            // and fragment URLs are charged by expanded length).
            track_url_pattern = track_url_pattern.empty()
                ? ism_url
                : join_url(ism_url, track_url_pattern);
            if (track_url_pattern.size() > kMaxTemplateBytes) {
                if (warn)
                    warn("ISM URL pattern expands too large; "
                         "ignoring the track");
                continue;
            }
            // {start time}/{start_time} occurrences, counted once:
            // the per-fragment expanded length and substitution
            // below used to rescan (and in-place replace through)
            // the whole pattern for every fragment, which is
            // quadratic in pattern length x fragment count -- a
            // pattern repeating the token 10000 times priced out
            // at ~66 s. The digit string cannot form a new token,
            // so this count is exact for every fragment.
            long long start_token_count = 0;
            for (const char* token : {"{start time}", "{start_time}"}) {
                size_t p = 0;
                while ((p = track_url_pattern.find(token, p)) !=
                       std::string::npos) {
                    ++start_token_count;
                    p += 12;
                }
            }

            std::vector<Value> fragments;
            long long frag_time = 0;
            bool fragments_spent = false;
            for (size_t fi = 0; fi < c_els.size() && !fragments_spent;
                 ++fi) {
                const XmlNode* frag_el = c_els[fi];
                // Upstream: int_or_none(t) or fragment_ctx['time']
                // -- an explicit t="0" keeps the previous fragment
                // time instead of resetting to 0.
                if (auto t = ion_str(frag_el->attr("t")); t && *t != 0)
                    frag_time = *t;
                long long repeat = ion_str(frag_el->attr("r")).value_or(1);
                if (repeat == 0) repeat = 1;
                auto frag_duration = ion_str(frag_el->attr("d"));
                if (!frag_duration || *frag_duration == 0) {
                    long long next_time;
                    if (fi + 1 < c_els.size()) {
                        auto nt = ion_str(c_els[fi + 1]->attr("t"));
                        next_time = nt.value_or(stream_duration);
                    } else {
                        next_time = stream_duration;
                    }
                    // next/frag are full-range ll attrs: the
                    // subtraction (and LLONG_MIN / -1) overflowed.
                    // Python // floors; C++ / truncates.
                    __int128 diff = (__int128)next_time - frag_time;
                    __int128 q = diff / repeat;
                    if (diff % repeat != 0 &&
                        (diff < 0) != (repeat < 0))
                        --q;
                    frag_duration = q > LLONG_MAX ? LLONG_MAX
                                    : q < LLONG_MIN ? LLONG_MIN
                                                    : (long long)q;
                }
                for (long long i = 0; i < repeat; ++i) {
                    // Charge the expanded URL length (pattern with
                    // {start time}/{start_time} substituted), before
                    // building it. Both tokens are 12 chars.
                    std::string time_str = std::to_string(frag_time);
                    long long expanded =
                        (long long)track_url_pattern.size() +
                        start_token_count * ((long long)time_str.size() - 12);
                    if (!budget->take_fragment(warn, expanded)) {
                        fragments_spent = true;
                        break;
                    }
                    // Substitute both tokens in one pass (in-place
                    // replace per occurrence is quadratic in the
                    // pattern length).
                    std::string u;
                    u.reserve(static_cast<size_t>(expanded));
                    for (size_t p = 0; p < track_url_pattern.size();) {
                        if (track_url_pattern.compare(p, 12, "{start time}") == 0 ||
                            track_url_pattern.compare(p, 12, "{start_time}") == 0) {
                            u += time_str;
                            p += 12;
                        } else {
                            u += track_url_pattern[p++];
                        }
                    }
                    fragments.push_back(Value::object({
                        {"url", Value(u)},
                        {"duration", Value(static_cast<double>(*frag_duration) /
                                          stream_timescale)},
                    }));
                    frag_time = sat_add_ll(frag_time, *frag_duration);
                }
            }

            Value download_params = Value::object({
                {"stream_type", Value(stream_type)},
                {"duration", Value(static_cast<double>(stream_duration))},
                {"timescale", Value(static_cast<double>(stream_timescale))},
                {"fourcc", Value(*fourcc)},
                {"language", Value(stream_language)},
                {"codec_private_data", str_or_null(track->attr("CodecPrivateData"))},
            });
            if (stream_type == "text") {
                Value sub = Value::object({
                    {"ext", Value("ismt")},
                    {"protocol", Value("ism")},
                    {"url", Value(ism_url)},
                    {"manifest_url", Value(ism_url)},
                    {"fragments", Value(std::move(fragments))},
                    {"_download_params", std::move(download_params)},
                });
                subtitle_array(subtitles, stream_language,
                               subtitle_index)
                    .as_array()
                    .push_back(std::move(sub));
            } else {
                std::optional<std::string> tbr_s =
                    tbr != 0 ? std::optional<std::string>(std::to_string(tbr)) : std::nullopt;
                std::string format_id = join_nonempty(
                    {ism_id,
                     stream_name_ptr
                         ? std::optional<std::string>(*stream_name_ptr)
                         : std::nullopt,
                     tbr_s},
                    "-");
                download_params.set("width", Value(static_cast<double>(width.value_or(0))));
                download_params.set("height", Value(static_cast<double>(height.value_or(0))));
                download_params.set("sampling_rate", ll_or_null(sampling_rate));
                download_params.set("channels",
                                    ll_or_null(ion_str(track->attr("Channels").value_or("2"))));
                download_params.set("bits_per_sample",
                                    ll_or_null(ion_str(track->attr("BitsPerSample").value_or("16"))));
                download_params.set("nal_unit_length_field",
                                    ll_or_null(ion_str(track->attr("NALUnitLengthField").value_or("4"))));
                formats.push_back(Value::object({
                    {"format_id", Value(format_id)},
                    {"url", Value(ism_url)},
                    {"manifest_url", Value(ism_url)},
                    {"ext", Value(stream_type == "video" ? "ismv" : "isma")},
                    {"width", ll_or_null(width)},
                    {"height", ll_or_null(height)},
                    {"tbr", Value(static_cast<double>(tbr))},
                    {"asr", ll_or_null(sampling_rate)},
                    {"vcodec", Value(stream_type == "audio" ? "none" : *fourcc)},
                    {"acodec", Value(stream_type == "video" ? "none" : *fourcc)},
                    {"protocol", Value("ism")},
                    {"fragments", Value(std::move(fragments))},
                    {"has_drm", Value(has_protection)},
                    {"language", Value(stream_language)},
                    {"audio_channels", ll_or_null(ion_str(track->attr("Channels")))},
                    {"_download_params", std::move(download_params)},
                }));
            }
        }
    }
    return {formats, subtitles};
}

std::pair<std::vector<Value>, Value> extract_ism_formats_and_subtitles(
    const WebpageFetcher& fetch, const std::string& ism_url,
    const std::optional<std::string>& video_id, const ManifestDeps& deps,
    const ManifestOpts& opts) {
    bool fatal = opts.fatal && !deps.ignore_no_formats_error;
    if (budget_of(deps)->format_budget_spent())
        return {{}, Value::object({})};
    auto res = download_xml_doc(fetch, ism_url, video_id, fatal, false,
                     budget_of(deps), deps.warn, ManifestKind::Ism);
    if (!res) return {{}, Value::object({})};
    return parse_ism_formats_and_subtitles(res->first, res->second, opts.ism_id, deps.warn,
                                           budget_of(deps));
}

std::vector<Value> extract_ism_formats(const WebpageFetcher& fetch,
                                       const std::string& ism_url,
                                       const std::optional<std::string>& video_id,
                                       const ManifestDeps& deps,
                                       const ManifestOpts& opts) {
    auto [fmts, subs] = extract_ism_formats_and_subtitles(fetch, ism_url, video_id, deps, opts);
    if (!subs.as_object().empty() && deps.warn)
        deps.warn("Ignoring subtitle tracks found in the ISM manifest");
    return fmts;
}

// ---- Akamai ----

namespace {

std::string replace_all(std::string s, const std::string& from, const std::string& to) {
    if (from.empty()) return s;
    size_t p = 0;
    while ((p = s.find(from, p)) != std::string::npos) {
        s.replace(p, from.size(), to);
        p += to.size();
    }
    return s;
}

}  // namespace

std::pair<std::vector<Value>, Value> extract_akamai_formats_and_subtitles(
    const WebpageFetcher& fetch, const std::string& manifest_url_in,
    const std::optional<std::string>& video_id, const ManifestDeps& deps,
    const std::map<std::string, std::string>& hosts, const ManifestOpts& opts) {
    std::string manifest_url = manifest_url_in;
    bool signed_url = manifest_url.find("hdnea=") != std::string::npos;
    if (!signed_url) {
        manifest_url = strip_qmarks(re_sub(
            R"((?:b=[\d,-]+|(?:__a__|attributes)=off|__b__=\d+)&?)", "", manifest_url));
    }
    ManifestBudgetPtr budget = budget_of(deps);
    std::vector<Value> formats;
    Value subtitles = Value::object({});
    SubtitleIndex subtitle_index;
    const std::string hdcore_sign = "hdcore=3.7.0";

    std::string f4m_url = re_sub(R"((https?://[^/]+)/i/)", R"(\1/z/)", manifest_url);
    f4m_url = replace_all(f4m_url, "/master.m3u8", "/manifest.f4m");
    auto hds_it = hosts.find("hds");
    if (hds_it != hosts.end())
        f4m_url = re_sub(R"((https?://)[^/]+)", "\\1" + hds_it->second, f4m_url);
    if (f4m_url.find("hdcore=") == std::string::npos)
        f4m_url += (f4m_url.find('?') != std::string::npos ? "&" : "?") + hdcore_sign;
    ManifestOpts sub = sub_opts(opts);
    sub.f4m_id = "hds";
    // Both derived manifests charge their hop and bytes in
    // their extract_* fetch.
    std::vector<Value> f4m_formats =
        extract_f4m_formats(fetch, f4m_url, video_id, deps, sub);
    for (auto& entry : f4m_formats) {
        entry.set("extra_param_to_segment_url", Value(hdcore_sign));
        formats.push_back(std::move(entry));
    }

    std::string m3u8_url = re_sub(R"((https?://[^/]+)/z/)", R"(\1/i/)", manifest_url);
    m3u8_url = replace_all(m3u8_url, "/manifest.f4m", "/master.m3u8");
    auto hls_it = hosts.find("hls");
    if (hls_it != hosts.end())
        m3u8_url = re_sub(R"((https?://)[^/]+)", "\\1" + hls_it->second, m3u8_url);
    M3u8Opts mo;
    mo.ext = "mp4";
    mo.entry_protocol = "m3u8_native";
    mo.m3u8_id = "hls";
    mo.fatal = false;
    mo.budget = budget;
    std::vector<Value> m3u8_formats;
    Value m3u8_subs = Value::object({});
    {
        auto got = extract_m3u8_formats_and_subtitles(
            fetch, m3u8_url, video_id, mo, std::nullopt, std::nullopt,
            {}, {}, deps.warn);
        m3u8_formats = std::move(got.first);
        m3u8_subs = std::move(got.second);
    }
    size_t m3u8_count = m3u8_formats.size();
    size_t m3u8_start = formats.size();
    append_formats(formats, std::move(m3u8_formats));
    merge_subs_into(subtitles, std::move(m3u8_subs), subtitle_index);

    auto http_it = hosts.find("http");
    if (http_it != hosts.end() && m3u8_count > 0 && !signed_url) {
        const std::string repl_re = R"(https?://[^/]+/i/([^,]+),([^/]+),([^/]+)\.csmil/.+)";
        PyRegex rx("^" + repl_re);
        RegexMatch m;
        if (rx.search_match(m3u8_url, m)) {
            std::string quals = m[2].str();
            std::vector<std::string> qualities;
            size_t start = 0;
            while (true) {
                size_t comma = quals.find(',', start);
                qualities.push_back(quals.substr(
                    start, comma == std::string::npos ? std::string::npos : comma - start));
                if (comma == std::string::npos) break;
                start = comma + 1;
            }
            size_t qlen = qualities.size();
            if (m3u8_count == qlen || m3u8_count == qlen + 1) {
                size_t i = 0;
                for (size_t fi = 0; fi < m3u8_count; ++fi) {
                    // By index: pushing http copies may reallocate.
                    const Value& f = formats[m3u8_start + fi];
                    const Value* vc = f.find("vcodec");
                    if (vc && vc->is_string() && vc->as_string() == "none") continue;
                    if (i >= qualities.size()) break;
                    for (const char* protocol : {"http", "https"}) {
                        // Each http/https copy retains the whole
                        // format again; charge it before deep_copy.
                        if (!budget->take_format(
                                deps.warn,
                                manifest_retained_estimate(
                                    formats[m3u8_start + fi]) +
                                    (long long)http_it->second.size()))
                            continue;
                        Value http_f = formats[m3u8_start + fi].deep_copy();
                        http_f.erase("manifest_url");
                        std::string http_url = re_sub(
                            repl_re,
                            std::string(protocol) + "://" + http_it->second +
                                "/\\g<1>" + qualities[i] + "\\3",
                            f.get_string("url"));
                        http_f.set("format_id",
                                   Value(replace_all(f.get_string("format_id"), "hls-",
                                                     std::string(protocol) + "-")));
                        http_f.set("url", Value(std::move(http_url)));
                        http_f.set("protocol", Value(protocol));
                        formats.push_back(std::move(http_f));
                    }
                    ++i;
                }
            }
        }
    }
    return {formats, subtitles};
}

std::vector<Value> extract_akamai_formats(
    const WebpageFetcher& fetch, const std::string& manifest_url,
    const std::optional<std::string>& video_id, const ManifestDeps& deps,
    const std::map<std::string, std::string>& hosts, const ManifestOpts& opts) {
    auto [fmts, subs] =
        extract_akamai_formats_and_subtitles(fetch, manifest_url, video_id, deps, hosts, opts);
    if (!subs.as_object().empty() && deps.warn)
        deps.warn("Ignoring subtitle tracks found in the akamai manifest");
    return fmts;
}

// ---- Wowza ----

std::vector<Value> extract_wowza_formats(
    const WebpageFetcher& fetch, const std::string& url_in,
    const std::optional<std::string>& video_id, const ManifestDeps& deps,
    const std::string& m3u8_entry_protocol,
    const std::vector<std::string>& skip_protocols) {
    auto has_skip = [&](const std::string& p) {
        return std::find(skip_protocols.begin(), skip_protocols.end(), p) !=
               skip_protocols.end();
    };
    std::string query;
    size_t qpos = url_in.find('?');
    if (qpos != std::string::npos) {
        size_t hpos = url_in.find('#', qpos);
        query = url_in.substr(qpos + 1, hpos == std::string::npos ? std::string::npos
                                                                  : hpos - qpos - 1);
    }
    std::string url = re_sub(R"(/(?:manifest|playlist|jwplayer)\.(?:m3u8|f4m|mpd|smil))", "",
                             url_in);
    std::map<std::string, std::string> g;
    if (!re_search(R"((?:(?:http|rtmp)(?P<s>s)?:)?(?P<url>//[^?]+))", url, &g))
        return {};
    std::string url_base = g.count("url") ? g["url"] : "";
    std::string http_base_url =
        "http" + (g.count("s") ? g["s"] : std::string("")) + ":" + url_base;
    auto manifest_url = [&](const std::string& manifest) {
        std::string m = http_base_url + "/" + manifest;
        if (!query.empty()) m += "?" + query;
        return m;
    };
    // All four sub-manifests draw from the one budget in deps
    // (m3u8 via its opts), so their formats accumulate against
    // a single pool instead of four full allowances.
    ManifestBudgetPtr budget = budget_of(deps);
    std::vector<Value> formats;
    ManifestOpts sub = sub_opts(ManifestOpts{});
    if (!has_skip("m3u8")) {
        M3u8Opts mo;
        mo.ext = "mp4";
        mo.entry_protocol = m3u8_entry_protocol;
        mo.m3u8_id = "hls";
        mo.fatal = false;
        mo.budget = budget;
        auto f = extract_m3u8_formats(fetch, manifest_url("playlist.m3u8"), video_id, mo,
                                      std::nullopt, std::nullopt, {}, {}, deps.warn);
        append_formats(formats, std::move(f));
    }
    if (!has_skip("f4m")) {
        sub.f4m_id = "hds";
        auto f = extract_f4m_formats(fetch, manifest_url("manifest.f4m"), video_id, deps, sub);
        append_formats(formats, std::move(f));
    }
    if (!has_skip("dash")) {
        sub.mpd_id = "dash";
        auto f = extract_mpd_formats(fetch, manifest_url("manifest.mpd"), video_id, deps, sub);
        append_formats(formats, std::move(f));
    }
    if (re_search(R"((?:/smil:|\.smil))", url_base)) {
        if (!has_skip("smil")) {
            auto f = extract_smil_formats(fetch, manifest_url("jwplayer.smil"), video_id,
                                          deps, sub);
            append_formats(formats, std::move(f));
        }
    } else if (!has_skip("rtmp") &&
               budget->take_format(deps.warn,
                                   (long long)url_base.size())) {
        formats.push_back(Value::object({
            {"url", Value("rtmp:" + url_base)},
            {"format_id", Value("rtmp")},
            {"protocol", Value("rtmp")},
        }));
    }
    return formats;
}

// ---- HTML5 media entries ----

namespace {

// First non-empty attribute among the keys (Python dict_get + strip_or_none).
std::optional<std::string> attr_first(const Value& attrs,
                                      const std::vector<std::string>& keys) {
    for (const auto& k : keys) {
        const Value* v = attrs.find(k);
        if (v && v->is_string() && !trim_str(v->as_string()).empty())
            return trim_str(v->as_string());
    }
    return std::nullopt;
}

// Scan the page for media tags. Two passes like Python's two findall
// calls: self-closing tags first (document order), then paired tags
// (document order). Returns (opening tag text, inner content, media type).
struct MediaTag {
    std::string tag_text;
    std::string content;
    std::string media_type;
};

std::vector<MediaTag> scan_media_tags(const std::string& webpage) {
    std::vector<MediaTag> self_closing, paired;
    auto is_media_tag = [](const std::string& name, std::string* type) {
        for (const char* p : {"amp-", "dl8-live-", "dl8-", ""}) {
            for (const char* t : {"video", "audio"}) {
                if (name == std::string(p) + t) {
                    *type = t;
                    return true;
                }
            }
        }
        return false;
    };
    size_t pos = 0;
    while (pos < webpage.size()) {
        size_t lt = webpage.find('<', pos);
        if (lt == std::string::npos) break;
        size_t gt = webpage.find('>', lt);
        if (gt == std::string::npos) break;
        // Skip comments / PIs / closing tags.
        if (lt + 1 < webpage.size() && (webpage[lt + 1] == '!' || webpage[lt + 1] == '?' ||
                                        webpage[lt + 1] == '/')) {
            pos = gt + 1;
            continue;
        }
        size_t name_end = lt + 1;
        while (name_end < gt && !std::isspace(static_cast<unsigned char>(webpage[name_end])) &&
               webpage[name_end] != '/')
            ++name_end;
        std::string name = webpage.substr(lt + 1, name_end - (lt + 1));
        std::string type;
        if (!is_media_tag(name, &type)) {
            pos = gt + 1;
            continue;
        }
        std::string tag_text = webpage.substr(lt, gt - lt + 1);
        bool self_close = gt > lt && webpage[gt - 1] == '/';
        if (self_close) {
            self_closing.push_back({tag_text, "", type});
            pos = gt + 1;
            continue;
        }
        std::string close = "</" + name + ">";
        size_t close_pos = webpage.find(close, gt + 1);
        if (close_pos == std::string::npos) {
            pos = gt + 1;
            continue;
        }
        paired.push_back({tag_text, webpage.substr(gt + 1, close_pos - (gt + 1)), type});
        pos = close_pos + close.size();
    }
    std::vector<MediaTag> out = self_closing;
    out.insert(out.end(), paired.begin(), paired.end());
    return out;
}

Value parse_content_type(const std::string& content_type) {
    Value f = Value::object({});
    if (content_type.empty()) return f;
    std::map<std::string, std::string> g;
    if (!re_search(R"((?P<mimetype>[^/]+/[^;]+)(?:;\s*codecs=\"?(?P<codecs>[^\"]+))?)",
                   content_type, &g))
        return f;
    auto it = g.find("codecs");
    ParseCodecsResult codecs = parse_codecs(it == g.end() ? "" : it->second);
    apply_codecs(f, codecs);
    auto mt = g.find("mimetype");
    if (mt != g.end()) f.set("ext", str_or_null(mimetype2ext(mt->second)));
    return f;
}

}  // namespace

std::vector<Value> parse_html5_media_entries(
    const std::string& base_url, const std::string& webpage,
    const std::optional<std::string>& video_id, const ManifestDeps& deps,
    const ManifestOpts& opts) {
    ManifestBudgetPtr budget = budget_of(deps);
    auto absolute_url = [&](const std::optional<std::string>& u) {
        if (!u) return std::optional<std::string>();
        return urljoin_opt(base_url, *u);
    };

    // (is_plain_url, formats) for one src.
    auto media_formats = [&](const std::string& src, const std::string& cur_media_type,
                             const Value& type_info) {
        std::string full_url = absolute_url(src).value_or(src);
        std::optional<std::string> ext = obj_str(type_info, "ext");
        if (!ext) ext = det_ext(full_url);
        if (ext && *ext == "m3u8") {
            // One hop plus the document bytes per referenced
            // sub-manifest, charged in the extract fetch: a
            // page of nothing but <video src=*.m3u8> tags
            // otherwise fetches a manifest per tag, unbounded
            // in total.
            M3u8Opts mo;
            mo.ext = "mp4";
            mo.entry_protocol = opts.m3u8_entry_protocol;
            mo.preference = opts.preference;
            mo.quality = opts.quality;
            mo.m3u8_id = opts.m3u8_id;
            mo.fatal = false;
            mo.budget = budget;
            auto f = extract_m3u8_formats(deps.fetch, full_url, video_id, mo,
                                          std::nullopt, std::nullopt, opts.headers, {},
                                          deps.warn);
            return std::make_pair(false, std::move(f));
        }
        if (ext && *ext == "mpd") {
            ManifestOpts sub = sub_opts(opts);
            // NOTE: _headers are not forwarded to the MPD download (the
            // extract_mpd_* API has no headers parameter); the fetcher
            // sees the manifest URL only.
            auto f = extract_mpd_formats(deps.fetch, full_url, video_id, deps, sub);
            return std::make_pair(false, std::move(f));
        }
        // Plain URL format: charged before it is retained (the
        // shared base_url is copied into it by the join above,
        // and again as the Referer header below).
        if (!budget->take_format(
                deps.warn,
                static_cast<long long>(full_url.size() + base_url.size())))
            return std::make_pair(true, std::vector<Value>{});
        Value one = Value::object({
            {"url", Value(std::move(full_url))},
            {"vcodec", cur_media_type == "audio" ? Value("none") : Value()},
            {"ext", str_or_null(ext)},
        });
        return std::make_pair(true, std::vector<Value>{std::move(one)});
    };

    std::vector<Value> entries;
    for (const MediaTag& mt : scan_media_tags(webpage)) {
        Value media_info = Value::object({
            {"formats", Value::array({})},
            {"subtitles", Value::object({})},
        });
        Value attrs = extract_attributes(mt.tag_text);
        auto src = attr_first(attrs, {"src", "data-video-src", "data-src", "data-source"});
        if (src) {
            Value f = parse_content_type(obj_str(attrs, "type").value_or(""));
            auto [plain, formats] = media_formats(*src, mt.media_type, f);
            (void)plain;
            for (auto& fm : formats)
                media_info.find("formats")->as_array().push_back(
                    std::move(fm));
        }
        auto poster = obj_str(attrs, "poster");
        media_info.set("thumbnail", str_or_null(absolute_url(poster)));
        if (!mt.content.empty()) {
            for (const auto& m : findall_regex(R"((<source[^>]+>))", mt.content)) {
                if (m.size() < 2) continue;
                Value s_attr = extract_attributes(m[1]);
                auto ssrc = attr_first(s_attr, {"src", "data-video-src", "data-src", "data-source"});
                if (!ssrc) continue;
                Value f = parse_content_type(obj_str(s_attr, "type").value_or(""));
                auto [is_plain, formats] = media_formats(*ssrc, mt.media_type, f);
                if (is_plain && !formats.empty()) {
                    std::vector<std::string> labels;
                    for (const char* lbl : {"label", "title"}) {
                        auto v = obj_str(s_attr, lbl);
                        if (v && !v->empty()) labels.push_back(*v);
                    }
                    auto width = ion_str(obj_str(s_attr, "width"));
                    auto height = ion_str(obj_str(s_attr, "height"));
                    if (!height) height = ion_str(obj_str(s_attr, "res"));
                    if (!width || !height) {
                        for (const auto& lbl : labels) {
                            auto res = parse_resolution(lbl);
                            if (res.empty()) continue;
                            if (!width && res.count("width")) width = res["width"];
                            if (!height && res.count("height")) height = res["height"];
                        }
                    }
                    std::optional<long long> tbr;
                    for (const auto& lbl : labels) {
                        tbr = parse_bitrate(lbl);
                        if (tbr) break;
                    }
                    f.set("width", ll_or_null(width));
                    f.set("height", ll_or_null(height));
                    f.set("tbr", ll_or_null(tbr));
                    f.set("format_id", str_or_null(obj_str(s_attr, "label")
                                                       ? obj_str(s_attr, "label")
                                                       : obj_str(s_attr, "title")));
                    const Value& first = formats[0];
                    f.set("url", Value(first.get_string("url")));
                    if (const Value* vc = first.find("vcodec"))
                        f.set("vcodec", *vc);
                    if (const Value* e = first.find("ext")) f.set("ext", *e);
                    media_info.find("formats")->as_array().push_back(
                        std::move(f));
                } else {
                    for (auto& fm : formats)
                        media_info.find("formats")->as_array().push_back(
                            std::move(fm));
                }
            }
            SubtitleIndex subtitle_index;
            for (const auto& m : findall_regex(R"((<track[^>]+>))", mt.content)) {
                if (m.size() < 2) continue;
                Value t_attr = extract_attributes(m[1]);
                auto kind = obj_str(t_attr, "kind");
                if (kind && *kind != "subtitles" && *kind != "captions") continue;
                auto tsrc = attr_first(t_attr, {"src"});
                if (!tsrc) continue;
                std::string lang = obj_str(t_attr, "srclang")
                                       .value_or(obj_str(t_attr, "lang")
                                                     .value_or(obj_str(t_attr, "label")
                                                                   .value_or("")));
                if (!budget->take_format(
                        deps.warn,
                        static_cast<long long>(tsrc->size() +
                                               base_url.size() +
                                               lang.size())))
                    continue;
                Value* subs = media_info.find("subtitles");
                Value entry = Value::object({
                    {"url", Value(absolute_url(tsrc).value_or(*tsrc))},
                });
                subtitle_array(*subs, lang, subtitle_index)
                    .as_array()
                    .push_back(std::move(entry));
            }
        }
        {
            // The Referer (shared base_url) and opts.headers are
            // copied into every format; charge those retained
            // copies and drop formats past the budget instead of
            // retaining the copies uncharged.
            long long header_bytes =
                static_cast<long long>(base_url.size());
            for (const auto& [k, v] : opts.headers)
                header_bytes +=
                    static_cast<long long>(k.size() + v.size());
            auto& fmt_arr = media_info.find("formats")->as_array();
            std::vector<Value> kept;
            kept.reserve(fmt_arr.size());
            for (Value& f : fmt_arr) {
                if (!budget->take_retained(deps.warn, header_bytes))
                    continue;
                Value* hh = f.find("http_headers");
                if (!hh || !hh->is_object()) {
                    f.set("http_headers",
                          Value::object({{"Referer", Value(base_url)}}));
                    hh = f.find("http_headers");
                } else {
                    hh->set("Referer", Value(base_url));
                }
                for (const auto& [k, v] : opts.headers)
                    hh->set(k, Value(v));
                kept.push_back(std::move(f));
            }
            fmt_arr = std::move(kept);
        }
        const Value* fmts = media_info.find("formats");
        const Value* subs = media_info.find("subtitles");
        bool has_fmts = fmts && fmts->is_array() && !fmts->as_array().empty();
        bool has_subs = subs && subs->is_object() && !subs->as_object().empty();
        if (has_fmts || has_subs) entries.push_back(std::move(media_info));
    }
    return entries;
}

}  // namespace ytdlp
