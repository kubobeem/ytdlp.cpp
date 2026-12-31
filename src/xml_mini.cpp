#include "xml_mini.hpp"

#include "seeded_hash.hpp"

#include <unordered_map>
#include <cctype>
#include <cstdint>

namespace ytdlp {
namespace {


std::string trim_ws(const std::string& s) {
    size_t b = s.find_first_not_of(" \t\r\n");
    if (b == std::string::npos) return "";
    size_t e = s.find_last_not_of(" \t\r\n");
    return s.substr(b, e - b + 1);
}

// Append a Unicode code point as UTF-8.
void append_utf8(std::string& out, unsigned long cp) {
    if (cp < 0x80) {
        out += static_cast<char>(cp);
    } else if (cp < 0x800) {
        out += static_cast<char>(0xC0 | (cp >> 6));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    } else if (cp < 0x10000) {
        out += static_cast<char>(0xE0 | (cp >> 12));
        out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    } else {
        out += static_cast<char>(0xF0 | (cp >> 18));
        out += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
        out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    }
}

struct Parser {
    const std::string& s;
    size_t pos = 0;
    // Tree budget, charged before allocation: one element
    // node (with vector capacity slack and reallocation
    // peak), one attribute entry, text held twice
    // (text + text_before), and each distinct interned
    // name once. 64 MiB matches the manifest byte pool;
    // exceeding it is malformed-input nullopt, not OOM.
    static constexpr std::int64_t kTreeBudget = 64 << 20;
    std::int64_t budget_left = kTreeBudget;
    bool charge(std::int64_t n) {
        budget_left -= n;
        return budget_left >= 0;
    }
    std::unordered_map<std::string, XmlSharedString,
                       SeededStringHash> interned;
    XmlSharedString intern(const std::string& name) {
        auto it = interned.find(name);
        if (it != interned.end()) return it->second;
        charge(static_cast<std::int64_t>(name.size()) + 128);
        XmlSharedString shared(name);
        interned.emplace(name, shared);
        return shared;
    }
    // Namespace declarations in scope, innermost last
    // ("" = default), indexed by prefix below: a per-level
    // scope stack made lookup walk every ancestor level, so
    // 511 nested elements with 10000 children at the bottom
    // (103 KiB) took ~10 s of empty-map probes, and scanning
    // the declaration list made lookup linear in the number
    // of declarations in scope instead.
    // Each declaration gets a unique id so expanded names
    // can be cached by (decl id, local) without copying or
    // re-hashing the URI per child: a 4 KiB URI over 60000
    // children (244 KiB in) took 10.9 s copying/hashing the
    // URI three times per child at charge uri/8.
    struct NsDecl {
        std::string prefix;
        std::string uri;
        std::uint64_t id = 0;
    };
    std::vector<NsDecl> ns_decls;
    // In-scope declarations indexed by prefix (stack of
    // ns_decls indices, innermost last), so a lookup hashes
    // the prefix once instead of scanning every declaration
    // in scope: 2002 declarations on the root made each of
    // 40000 children scan ~2000 entries. The seeded hash
    // keeps crafted prefixes from flooding one bucket.
    std::unordered_map<std::string, std::vector<size_t>,
                       SeededStringHash>
        ns_index;
    size_t depth = 0;
    std::uint64_t next_decl_id = 1;
    struct Expanded {
        XmlSharedString ns;
        XmlSharedString local;
        XmlSharedString tag;
    };
    struct ExpKey {
        std::uint64_t decl_id;
        std::string local;
        bool operator==(const ExpKey& o) const {
            return decl_id == o.decl_id && local == o.local;
        }
    };
    struct ExpKeyHash {
        size_t operator()(const ExpKey& k) const {
            return SeededStringHash{}(k.local) ^
                   (static_cast<size_t>(k.decl_id) *
                    1099511628211ull);
        }
    };
    std::unordered_map<ExpKey, Expanded, ExpKeyHash> expanded;

    explicit Parser(const std::string& text) : s(text) {}

    bool eof() const { return pos >= s.size(); }
    bool starts_with(const std::string& p) const {
        return s.compare(pos, p.size(), p) == 0;
    }
    void skip_ws() {
        while (pos < s.size() && std::isspace(static_cast<unsigned char>(s[pos]))) ++pos;
    }
    // Skip one misc item (PI / comment / DOCTYPE). Returns false when the
    // next thing is not a misc item.
    bool skip_misc() {
        if (starts_with("<?")) {
            size_t e = s.find("?>", pos + 2);
            if (e == std::string::npos) return false;
            pos = e + 2;
            return true;
        }
        if (starts_with("<!--")) {
            size_t e = s.find("-->", pos + 4);
            if (e == std::string::npos) return false;
            pos = e + 3;
            return true;
        }
        if (starts_with("<!DOCTYPE") || starts_with("<!doctype")) {
            // Skip to '>', honouring a [...] internal subset.
            size_t i = pos;
            int bracket = 0;
            while (i < s.size()) {
                if (s[i] == '[') ++bracket;
                if (s[i] == ']') --bracket;
                if (s[i] == '>' && bracket <= 0) break;
                ++i;
            }
            if (i >= s.size()) return false;
            pos = i + 1;
            return true;
        }
        return false;
    }

    const NsDecl* lookup_decl(const std::string& prefix) {
        // Charge by whether the name is namespace-well-formed.
        // The index above hashes the prefix once, O(prefix),
        // at any depth, so a declared prefix -- and the
        // empty prefix, whose absent default namespace is
        // well-formed -- is charged that actual work,
        // prefix + 8. The old (prefix + 8) * depth charge
        // billed a per-level scope walk the index eliminated,
        // so a 511-deep document with 20000 unprefixed
        // children at the bottom (203 KiB, ~10 ms to parse)
        // was refused by ~82 MB of phantom charge alone.
        // An undeclared non-empty prefix is the opposite
        // case: namespace-aware parsers (ElementTree, the
        // oracle) reject it outright as an unbound prefix,
        // and this parser only tolerates it leniently, as a
        // plain local name. Keep the old depth-multiplied
        // charge for that case alone, so the lenient path
        // keeps its pre-index budget contract -- a 1000-char
        // undeclared prefix at depth 202 over 2000 elements
        // is refused (~389 MiB charged) instead of passing
        // at ~3 MiB -- while well-formed documents are
        // never billed for depth they do not cost. Small or
        // shallow undeclared prefixes still parse, as
        // before; only deep repetition exhausts the budget.
        // Innermost (latest) declaration wins, matching the
        // old per-level map shadowing.
        auto it = ns_index.find(prefix);
        const bool found =
            it != ns_index.end() && !it->second.empty();
        std::int64_t work =
            static_cast<std::int64_t>(prefix.size()) + 8;
        if (!found && !prefix.empty())
            work *= static_cast<std::int64_t>(depth);
        charge(work);
        if (!found) return nullptr;
        return &ns_decls[it->second.back()];
    }

    Expanded expand_common(const std::string& raw, bool is_attr) {
        size_t colon = raw.find(':');
        std::string prefix, local;
        if (colon == std::string::npos) {
            local = raw;
        } else {
            prefix = raw.substr(0, colon);
            local = raw.substr(colon + 1);
        }
        const NsDecl* decl = nullptr;
        static const NsDecl xml_decl{
            "xml", "http://www.w3.org/XML/1998/namespace",
            ~std::uint64_t{0}};
        if (!prefix.empty()) {
            decl = (prefix == "xml") ? &xml_decl
                                     : lookup_decl(prefix);
        } else if (!is_attr) {
            // Default namespace applies to elements, not
            // attributes.
            decl = lookup_decl("");
        }
        const std::string empty;
        const std::string& uri = decl ? decl->uri : empty;
        ExpKey key{decl ? decl->id : 0, local};
        auto it = expanded.find(key);
        if (it != expanded.end()) {
            charge(16);
            return it->second;
        }
        // Cache miss: the URI is copied and hashed here, so
        // charge it in full (the old uri/8 undercharged the
        // per-child copy+hash by an order of magnitude).
        charge(static_cast<std::int64_t>(uri.size() +
                                         local.size()) + 128);
        Expanded e;
        e.ns = intern(uri);
        e.local = intern(local);
        e.tag = uri.empty() ? e.local
                            : intern("{" + uri + "}" + local);
        expanded.emplace(std::move(key), e);
        return e;
    }

    XmlSharedString expand_name(const std::string& raw,
                                bool is_attr) {
        return expand_common(raw, is_attr).tag;
    }

    void expand_element_name(const std::string& raw,
                             XmlNode& out) {
        Expanded e = expand_common(raw, false);
        out.ns = e.ns;
        out.local = e.local;
        out.tag = e.tag;
    }

    // Parse one element starting at '<'. Returns false on malformed input.
    // Depth cap: parse_element and the XmlNode destructor recurse per
    // nesting level (and each level copies the namespace stack), so
    // unbounded nesting in an untrusted manifest would overflow the
    // stack / blow up quadratically. 512 is far above real manifests.
    static constexpr size_t kMaxDepth = 512;
    bool parse_element(XmlNode& out) {
        if (!charge(512)) return false;  // node + slack/peak
        if (depth >= kMaxDepth) return false;
        struct DepthGuard {
            Parser& p;
            ~DepthGuard() { --p.depth; }
        } depth_guard{*this};
        ++depth;
        if (eof() || s[pos] != '<') return false;
        ++pos;  // '<'
        size_t name_beg = pos;
        while (pos < s.size() && !std::isspace(static_cast<unsigned char>(s[pos]))
               && s[pos] != '>' && s[pos] != '/')
            ++pos;
        if (pos == name_beg) return false;
        std::string raw_tag = s.substr(name_beg, pos - name_beg);

        // Attributes (raw, expanded after xmlns collection).
        std::vector<std::pair<std::string, std::string>> raw_attrs;
        bool self_closing = false;
        while (true) {
            skip_ws();
            if (eof()) return false;
            if (s[pos] == '>') { ++pos; break; }
            if (s[pos] == '/') {
                if (pos + 1 < s.size() && s[pos + 1] == '>') {
                    pos += 2;
                    self_closing = true;
                    break;
                }
                return false;
            }
            size_t a_beg = pos;
            while (pos < s.size() && !std::isspace(static_cast<unsigned char>(s[pos]))
                   && s[pos] != '=' && s[pos] != '>' && s[pos] != '/')
                ++pos;
            if (pos == a_beg) return false;
            std::string a_name = s.substr(a_beg, pos - a_beg);
            skip_ws();
            std::string a_val;
            if (pos < s.size() && s[pos] == '=') {
                ++pos;
                skip_ws();
                if (eof() || (s[pos] != '"' && s[pos] != '\'')) return false;
                char q = s[pos++];
                size_t v_beg = pos;
                size_t v_end = s.find(q, pos);
                if (v_end == std::string::npos) return false;
                a_val = xml_unescape(s.substr(v_beg, v_end - v_beg));
                pos = v_end + 1;
            }
            if (!charge(128 +
                        static_cast<std::int64_t>(a_name.size()) +
                        static_cast<std::int64_t>(a_val.size())))
                return false;
            raw_attrs.emplace_back(a_name, a_val);
        }

        // New namespace scope from xmlns declarations on this
        // element; the guard truncates them on every exit.
        struct NsGuard {
            Parser& p;
            size_t mark;
            ~NsGuard() {
                // Unwind the index in step with the decl
                // stack, innermost first, so a shadowed
                // outer declaration becomes visible again.
                while (p.ns_decls.size() > mark) {
                    std::string prefix =
                        p.ns_decls.back().prefix;
                    p.ns_decls.pop_back();
                    auto it = p.ns_index.find(prefix);
                    if (it != p.ns_index.end()) {
                        it->second.pop_back();
                        if (it->second.empty())
                            p.ns_index.erase(it);
                    }
                }
            }
        } ns_guard{*this, ns_decls.size()};
        for (const auto& [k, v] : raw_attrs) {
            // Namespace URIs are tens of bytes; a MiB-long
            // one is retained and copied per lookup before
            // any charge can stop it.
            if ((k == "xmlns" || k.rfind("xmlns:", 0) == 0) &&
                v.size() > 4096)
                return false;
            if (k == "xmlns" || k.rfind("xmlns:", 0) == 0) {
                std::string prefix =
                    k == "xmlns" ? "" : k.substr(6);
                // The declaration retains a second copy of
                // the URI beside raw_attrs, the index keeps
                // its own copy of the prefix (plus a stack
                // entry per declaration); charge all of it.
                auto [index_it, new_prefix] =
                    ns_index.try_emplace(prefix);
                charge(static_cast<std::int64_t>(v.size()) +
                       static_cast<std::int64_t>(prefix.size()) +
                       (new_prefix ? 192 : 80));
                index_it->second.push_back(ns_decls.size());
                ns_decls.push_back(NsDecl{
                    std::move(prefix), v, next_decl_id++});
            }
        }
        expand_element_name(raw_tag, out);
        if (budget_left < 0) return false;
        for (const auto& [k, v] : raw_attrs) {
            if (k == "xmlns" || k.rfind("xmlns:", 0) == 0) continue;
            out.attrib[expand_name(k, true)] = v;
            if (budget_left < 0) return false;
        }

        if (self_closing) {
            return true;
        }
        // Content: text / child elements / CDATA / comments / PIs.
        while (true) {
            if (eof()) { return false; }
            if (starts_with("</")) {
                size_t e = s.find('>', pos);
                if (e == std::string::npos) { return false; }
                std::string close_raw = trim_ws(s.substr(pos + 2, e - (pos + 2)));
                pos = e + 1;
                // ElementTree rejects mismatched close tags; be lenient
                // and accept any close tag here (manifests are machine
                // generated and well-formed in practice).
                (void)close_raw;
                return true;
            }
            if (starts_with("<!--")) {
                size_t e = s.find("-->", pos + 4);
                if (e == std::string::npos) { return false; }
                pos = e + 3;
                continue;
            }
            if (starts_with("<![CDATA[")) {
                size_t e = s.find("]]>", pos + 9);
                if (e == std::string::npos) { return false; }
                std::string cdata = s.substr(pos + 9, e - (pos + 9));
                if (!charge(2 * static_cast<std::int64_t>(
                                    cdata.size()))) {
                    return false;
                }
                out.text += cdata;
                if (out.children.empty()) out.text_before += cdata;
                pos = e + 3;
                continue;
            }
            if (starts_with("<?")) {
                size_t e = s.find("?>", pos + 2);
                if (e == std::string::npos) { return false; }
                pos = e + 2;
                continue;
            }
            if (s[pos] == '<') {
                XmlNode child;
                if (!parse_element(child)) { return false; }
                out.children.push_back(std::move(child));
                continue;
            }
            size_t lt = s.find('<', pos);
            if (lt == std::string::npos) lt = s.size();
            std::string chunk = xml_unescape(s.substr(pos, lt - pos));
            if (!charge(2 * static_cast<std::int64_t>(
                                chunk.size()))) {
                return false;
            }
            out.text += chunk;
            if (out.children.empty()) out.text_before += chunk;
            pos = lt;
        }
    }
};

// Split a path into segments, keeping empty segments (for "//").
// Slashes inside "{...}" namespace braces are not separators.
std::vector<std::string> split_path(const std::string& path) {
    std::vector<std::string> segs;
    std::string cur;
    int depth = 0;
    for (char c : path) {
        if (c == '{') ++depth;
        if (c == '}') --depth;
        if (c == '/' && depth == 0) {
            segs.push_back(cur);
            cur.clear();
        } else {
            cur += c;
        }
    }
    segs.push_back(cur);
    return segs;
}

void collect_descendants(const XmlNode& node, const std::string& tag,
                         std::vector<const XmlNode*>& out) {
    for (const auto& c : node.children) {
        if (c.tag == tag) out.push_back(&c);
        collect_descendants(c, tag, out);
    }
}

void findall_rec(const XmlNode& node, const std::vector<std::string>& segs,
                 size_t i, bool descendant, std::vector<const XmlNode*>& out) {
    if (i >= segs.size()) {
        out.push_back(&node);
        return;
    }
    const std::string& seg = segs[i];
    if (seg.empty()) {
        // "//": the next segment matches descendants at any depth
        // (ElementTree does not include the node itself).
        if (i + 1 >= segs.size()) return;
        const std::string& next = segs[i + 1];
        std::vector<const XmlNode*> hits;
        collect_descendants(node, next, hits);
        for (const XmlNode* h : hits) findall_rec(*h, segs, i + 2, false, out);
        return;
    }
    if (descendant) {
        std::vector<const XmlNode*> hits;
        collect_descendants(node, seg, hits);
        for (const XmlNode* h : hits) findall_rec(*h, segs, i + 1, false, out);
        return;
    }
    for (const auto& c : node.children) {
        if (c.tag == seg) findall_rec(c, segs, i + 1, false, out);
    }
}

}  // namespace

std::pair<std::string, std::string> split_expanded_tag(const std::string& tag) {
    if (tag.size() >= 2 && tag[0] == '{') {
        size_t close = tag.find('}');
        if (close != std::string::npos)
            return {tag.substr(1, close - 1), tag.substr(close + 1)};
    }
    return {"", tag};
}

std::string xml_unescape(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] != '&') { out += s[i]; continue; }
        // Entities are at most 10 chars ("&#1114111;"); only look
        // that far for the ';' instead of scanning the rest of the
        // text for every '&' (quadratic on '&' runs with no ';').
        size_t semi = std::string::npos;
        for (size_t j = i + 1; j < s.size() && j <= i + 10; ++j) {
            if (s[j] == ';') { semi = j; break; }
        }
        if (semi == std::string::npos) { out += '&'; continue; }
        std::string ent = s.substr(i + 1, semi - i - 1);
        if (ent == "amp") out += '&';
        else if (ent == "lt") out += '<';
        else if (ent == "gt") out += '>';
        else if (ent == "apos") out += '\'';
        else if (ent == "quot") out += '"';
        else if (!ent.empty() && ent[0] == '#') {
            unsigned long cp = 0;
            bool ok = false;
            try {
                if (ent.size() > 2 && (ent[1] == 'x' || ent[1] == 'X')) {
                    cp = std::stoul(ent.substr(2), nullptr, 16);
                    ok = true;
                } else {
                    cp = std::stoul(ent.substr(1), nullptr, 10);
                    ok = true;
                }
            } catch (...) {
                ok = false;
            }
            if (ok && cp > 0 && cp <= 0x10FFFF) append_utf8(out, cp);
            else { out += '&'; out += ent; out += ';'; }
        } else {
            out += '&';
            out += ent;
            out += ';';
        }
        i = semi;
    }
    return out;
}

std::optional<std::string> XmlNode::attr(const std::string& name) const {
    auto it = attrib.find(std::string_view(name));
    if (it == attrib.end()) return std::nullopt;
    return it->second;
}

const XmlNode* XmlNode::find_child(const std::string& tag) const {
    for (const auto& c : children)
        if (c.tag == tag) return &c;
    return nullptr;
}

const XmlNode* XmlNode::find_child_any(const std::vector<std::string>& tags) const {
    for (const auto& t : tags) {
        const XmlNode* c = find_child(t);
        if (c) return c;
    }
    return nullptr;
}

std::vector<const XmlNode*> XmlNode::find_children(const std::string& tag) const {
    std::vector<const XmlNode*> out;
    for (const auto& c : children)
        if (c.tag == tag) out.push_back(&c);
    return out;
}

std::vector<const XmlNode*> XmlNode::findall_path(const std::string& path) const {
    std::vector<std::string> segs = split_path(path);
    // Leading "." means "this node"; a leading "" (path starting with
    // "/") is not used by the callers.
    size_t start = 0;
    if (!segs.empty() && segs[0] == ".") start = 1;
    std::vector<const XmlNode*> out;
    findall_rec(*this, segs, start, false, out);
    return out;
}

const XmlNode* XmlNode::find_path(const std::string& path) const {
    auto v = findall_path(path);
    return v.empty() ? nullptr : v[0];
}

std::optional<std::string> XmlNode::xpath_text(const std::vector<std::string>& paths) const {
    for (const auto& p : paths) {
        const XmlNode* el = find_path(p);
        if (el && !el->text.empty()) return el->text;
    }
    return std::nullopt;
}

std::optional<XmlNode> parse_xml(const std::string& text) {
    Parser p(text);
    while (true) {
        p.skip_ws();
        if (p.eof()) return std::nullopt;
        if (p.starts_with("<?") || p.starts_with("<!--")
            || p.starts_with("<!DOCTYPE") || p.starts_with("<!doctype")) {
            if (!p.skip_misc()) return std::nullopt;
            continue;
        }
        break;
    }
    XmlNode root;
    if (!p.parse_element(root)) return std::nullopt;
    return root;
}

}  // namespace ytdlp
