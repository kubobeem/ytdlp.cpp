// Port of yt_dlp/downloader/f4m.py (F4mFD + FlvReader).
#include "downloader_f4m.hpp"

#include <unordered_map>
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <deque>
#include <limits>
#include <memory>
#include <thread>

#include "cookies.hpp"  // base64_decode_bytes, is_valid_utf8
#include "manifest_budget.hpp"
#include "safe_parse.hpp"
#include "seeded_hash.hpp"
#include "utils_errors.hpp"
#include "utils_html.hpp"  // fix_xml_ampersands
#include "utils_url.hpp"

namespace ytdlp {
namespace {


// ---- FlvReader helpers ----
uint32_t be32(const uint8_t* p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3];
}
uint64_t be64(const uint8_t* p) {
    uint64_t v = 0;
    for (int i = 0; i < 8; ++i) v = (v << 8) | p[i];
    return v;
}

void append_u32(std::vector<uint8_t>& out, uint32_t v) {
    out.push_back((uint8_t)(v >> 24));
    out.push_back((uint8_t)(v >> 16));
    out.push_back((uint8_t)(v >> 8));
    out.push_back((uint8_t)v);
}

// ---- Minimal namespace-aware XML tree (ElementTree subset) ----
std::string decode_entities_local(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    // Remember the first ';' found (and when none exists): a run
    // of '&' with a far-away or missing ';' otherwise rescanned
    // the whole text per '&' (quadratic).
    size_t known_semi = std::string::npos;
    bool no_semi = false;
    for (size_t i = 0; i < s.size();) {
        if (s[i] != '&') { out += s[i++]; continue; }
        if (no_semi) { out += s[i++]; continue; }
        if (known_semi == std::string::npos || known_semi < i) {
            known_semi = s.find(';', i);
            if (known_semi == std::string::npos) {
                no_semi = true;
                out += s[i++];
                continue;
            }
        }
        // Entities are short; a far-away ';' is not an entity end.
        size_t semi = known_semi;
        if (semi == std::string::npos || semi - i > 32) {
            out += s[i++];
            continue;
        }
        std::string_view ent(s.data() + i + 1, semi - i - 1);
        if (ent == "amp") out += '&';
        else if (ent == "lt") out += '<';
        else if (ent == "gt") out += '>';
        else if (ent == "quot") out += '"';
        else if (ent == "apos") out += '\'';
        else if (!ent.empty() && ent[0] == '#') {
            bool hex = ent.size() > 1 && (ent[1] == 'x' || ent[1] == 'X');
            auto code_v = hex ? parse_ll(ent.substr(2), 16)
                              : parse_ll(ent.substr(1));
            long long code = code_v.value_or(-1);
            if (code <= 0 || code > 0x10FFFF ||
                (code >= 0xD800 && code <= 0xDFFF)) {
                // Invalid code point: keep the entity literal rather
                // than emitting invalid UTF-8.
                out.append(s, i, semi - i + 1);
            } else if (code < 0x80) {
                out += (char)code;
            } else if (code < 0x800) {
                out += (char)(0xC0 | (code >> 6));
                out += (char)(0x80 | (code & 0x3F));
            } else if (code < 0x10000) {
                out += (char)(0xE0 | (code >> 12));
                out += (char)(0x80 | ((code >> 6) & 0x3F));
                out += (char)(0x80 | (code & 0x3F));
            } else {
                out += (char)(0xF0 | (code >> 18));
                out += (char)(0x80 | ((code >> 12) & 0x3F));
                out += (char)(0x80 | ((code >> 6) & 0x3F));
                out += (char)(0x80 | (code & 0x3F));
            }
        } else {
            out.append(s, i, semi - i + 1);
        }
        i = semi + 1;
    }
    return out;
}

struct XmlElement {
    std::string ns;
    std::string local;
    std::map<std::string, std::string> attrib;  // local name -> value
    std::string text;
    std::vector<XmlElement> children;

    const XmlElement* find(const std::string& ns_, const std::string& local_) const {
        for (const auto& c : children) {
            if (c.ns == ns_ && c.local == local_) return &c;
        }
        return nullptr;
    }
    std::vector<const XmlElement*> findall(const std::string& ns_, const std::string& local_) const {
        std::vector<const XmlElement*> out;
        for (const auto& c : children) {
            if (c.ns == ns_ && c.local == local_) out.push_back(&c);
        }
        return out;
    }
};

struct XmlParser {
    const std::string& s;
    size_t pos = 0;
    // Tree budget (see xml_mini): charged per element,
    // attribute and text chunk so a small manifest cannot
    // amplify into an unbounded tree.
    std::int64_t budget_left = 64 << 20;
    explicit XmlParser(const std::string& text) : s(text) {}

    [[noreturn]] void fail(const std::string& msg) { throw DownloadError("XML parse error: " + msg); }
    void charge(std::int64_t n) {
        budget_left -= n;
        if (budget_left < 0) fail("XML tree budget exceeded");
    }

    void skip_misc() {
        while (true) {
            while (pos < s.size() && (s[pos] == ' ' || s[pos] == '\t' || s[pos] == '\n' || s[pos] == '\r')) ++pos;
            if (s.compare(pos, 2, "<?") == 0) {
                size_t e = s.find("?>", pos);
                if (e == std::string::npos) fail("unterminated processing instruction");
                pos = e + 2;
            } else if (s.compare(pos, 4, "<!--") == 0) {
                size_t e = s.find("-->", pos);
                if (e == std::string::npos) fail("unterminated comment");
                pos = e + 3;
            } else if (s.compare(pos, 9, "<!DOCTYPE") == 0) {
                size_t e = s.find('>', pos);
                if (e == std::string::npos) fail("unterminated doctype");
                pos = e + 1;
            } else {
                break;
            }
        }
    }

    std::string parse_name() {
        size_t start = pos;
        while (pos < s.size() && (std::isalnum((unsigned char)s[pos]) || s[pos] == '_' ||
                                  s[pos] == '-' || s[pos] == '.' || s[pos] == ':')) {
            ++pos;
        }
        if (pos == start) fail("expected element/attribute name");
        return s.substr(start, pos - start);
    }

    // Namespace scope as a persistent chain: each element
    // records only its own xmlns declarations and points at
    // its parent scope. Copying the whole inherited map per
    // nesting level (the old copy-on-write) let 20000
    // declarations on the root amplify through 200 nested
    // elements that each redeclared one prefix: every level
    // copied all 20000 entries, charged once at declaration.
    struct NsScope {
        std::shared_ptr<const NsScope> parent;
        std::unordered_map<std::string, std::string,
                           SeededStringHash> decls;
        // levels_out counts chain links walked: each one
        // re-hashes the prefix, so the caller charges
        // prefix.size() * levels against the tree budget.
        // A long undeclared prefix at depth 256 otherwise
        // amplifies ~1 MiB of input into seconds of hashing
        // (1 MB -> 4.6 s, 10 MB -> 23.1 s measured).
        const std::string* lookup(const std::string& prefix,
                                  std::int64_t& levels_out) const {
            levels_out = 0;
            for (const NsScope* cur = this; cur;
                 cur = cur->parent.get()) {
                ++levels_out;
                auto it = cur->decls.find(prefix);
                if (it != cur->decls.end()) return &it->second;
            }
            return nullptr;
        }
    };

    // Split prefix:local; resolve the namespace from the scope.
    std::pair<std::string, std::string> resolve_name(
        const std::string& name, const NsScope& scope) {
        size_t colon = name.find(':');
        std::string prefix = colon == std::string::npos
                                 ? ""
                                 : name.substr(0, colon);
        std::int64_t levels = 0;
        const std::string* uri = scope.lookup(prefix, levels);
        charge((static_cast<std::int64_t>(prefix.size()) + 8) *
               levels);
        return {uri ? *uri : "",
                colon == std::string::npos
                    ? name
                    : name.substr(colon + 1)};
    }

    XmlElement parse_element(
        std::shared_ptr<const NsScope> scope,
        int depth = 0) {
        // Deeply nested manifests would otherwise overflow the stack
        // through this recursion (and XmlElement destruction).
        if (depth > 256) fail("element nesting too deep");
        charge(512);
        // s[pos] == '<'
        ++pos;
        std::string qname = parse_name();
        XmlElement el;
        // Attributes (xmlns declarations update the scope for
        // children). Own declarations go in a fresh chain link;
        // inherited ones are never copied.
        std::shared_ptr<NsScope> own_scope;
        auto mutable_child_scope = [&]() -> decltype(own_scope->decls)& {
            if (!own_scope) {
                own_scope = std::make_shared<NsScope>();
                own_scope->parent = scope;
            }
            return own_scope->decls;
        };
        bool self_closing = false;
        while (true) {
            while (pos < s.size() && (s[pos] == ' ' || s[pos] == '\t' || s[pos] == '\n' || s[pos] == '\r')) ++pos;
            if (pos >= s.size()) fail("unexpected end of input in tag");
            if (s.compare(pos, 2, "/>") == 0) {
                pos += 2;
                self_closing = true;
                break;
            }
            if (s[pos] == '>') {
                ++pos;
                break;
            }
            std::string aname = parse_name();
            while (pos < s.size() && (s[pos] == ' ' || s[pos] == '\t')) ++pos;
            if (pos >= s.size() || s[pos] != '=') fail("expected '=' after attribute");
            ++pos;
            while (pos < s.size() && (s[pos] == ' ' || s[pos] == '\t')) ++pos;
            if (pos >= s.size() || (s[pos] != '"' && s[pos] != '\'')) fail("expected quoted value");
            char quote = s[pos++];
            size_t start = pos;
            size_t end = s.find(quote, pos);
            if (end == std::string::npos) fail("unterminated attribute value");
            std::string aval = decode_entities_local(s.substr(start, end - start));
            charge(128 + static_cast<std::int64_t>(aname.size() +
                                                   aval.size()));
            pos = end + 1;
            if ((aname == "xmlns" ||
                 aname.rfind("xmlns:", 0) == 0) &&
                aval.size() > 4096)
                fail("namespace URI too long");
            if (aname == "xmlns") {
                charge(128);  // scope-chain node, beyond the attr
                mutable_child_scope()[""] = std::move(aval);
            } else if (aname.rfind("xmlns:", 0) == 0) {
                charge(128);
                mutable_child_scope()[aname.substr(6)] = std::move(aval);
            } else {
                size_t colon = aname.find(':');
                std::string local = colon == std::string::npos ? aname : aname.substr(colon + 1);
                el.attrib[local] = std::move(aval);
            }
        }
        // Own xmlns declarations apply to this element too
        // (XML namespaces), not only to its children: a root
        // <manifest xmlns="..."> resolved against the empty
        // parent scope before. Resolve once, here, instead
        // of before and after the attribute loop (the first
        // resolution was discarded and re-walked the chain).
        std::tie(el.ns, el.local) = resolve_name(
            qname, own_scope ? *own_scope : *scope);
        charge(static_cast<std::int64_t>(el.ns.size() +
                                         el.local.size()));
        if (self_closing) return el;
        // Children / text.
        while (true) {
            if (pos >= s.size()) fail("unexpected end of input in element");
            if (s.compare(pos, 2, "</") == 0) {
                pos += 2;
                std::string close = parse_name();
                while (pos < s.size() && (s[pos] == ' ' || s[pos] == '\t')) ++pos;
                if (pos >= s.size() || s[pos] != '>') fail("expected '>' in close tag");
                ++pos;
                if (close != qname) fail("mismatched close tag: " + close);
                return el;
            }
            if (s.compare(pos, 4, "<!--") == 0) {
                size_t e = s.find("-->", pos);
                if (e == std::string::npos) fail("unterminated comment");
                pos = e + 3;
                continue;
            }
            if (s.compare(pos, 9, "<![CDATA[") == 0) {
                size_t e = s.find("]]>", pos);
                if (e == std::string::npos) fail("unterminated CDATA");
                charge(static_cast<std::int64_t>(e - (pos + 9)));
                el.text += s.substr(pos + 9, e - (pos + 9));
                pos = e + 3;
                continue;
            }
            if (s[pos] == '<') {
                el.children.push_back(parse_element(
                    own_scope ? std::shared_ptr<const NsScope>(own_scope)
                              : scope,
                    depth + 1));
                continue;
            }
            size_t lt = s.find('<', pos);
            std::string chunk = s.substr(pos, lt == std::string::npos ? std::string::npos : lt - pos);
            charge(static_cast<std::int64_t>(chunk.size()));
            el.text += decode_entities_local(chunk);
            pos = lt == std::string::npos ? s.size() : lt;
        }
    }
};

XmlElement parse_xml_document(const std::string& text) {
    XmlParser p(text);
    p.skip_misc();
    if (p.pos >= text.size() || text[p.pos] != '<') p.fail("no root element");
    return p.parse_element(
        std::make_shared<const XmlParser::NsScope>());
}

// xpath_text(doc, path): text of the first matching child (1.0 or 2.0 ns).
std::optional<std::string> xpath_text_local(const XmlElement& doc, const std::string& local) {
    for (int ver : {1, 2}) {
        std::string ns = "http://ns.adobe.com/f4m/" + std::to_string(ver) + ".0";
        if (const XmlElement* e = doc.find(ns, local)) return e->text;
    }
    return std::nullopt;
}

}  // namespace

// ---- FlvReader ----
std::vector<uint8_t> FlvReader::read_bytes(size_t n) {
    // pos_ <= data_.size() is an invariant; compare against the
    // remaining length so pos_ + n cannot overflow.
    if (n > data_.size() - pos_) {
        throw DataTruncatedError("FlvReader error: need " + std::to_string(n) +
                                 " bytes while only " + std::to_string(data_.size() - pos_) +
                                 " bytes got");
    }
    std::vector<uint8_t> out(data_.begin() + (long)pos_,
                             data_.begin() + (long)(pos_ + n));
    pos_ += n;
    return out;
}

uint64_t FlvReader::read_unsigned_long_long() {
    if (data_.size() - pos_ < 8) read_bytes(8);  // throws with context
    uint64_t v = be64(data_.data() + pos_);
    pos_ += 8;
    return v;
}
uint32_t FlvReader::read_unsigned_int() {
    if (data_.size() - pos_ < 4) read_bytes(4);  // throws with context
    uint32_t v = be32(data_.data() + pos_);
    pos_ += 4;
    return v;
}
uint8_t FlvReader::read_unsigned_char() {
    if (pos_ >= data_.size()) read_bytes(1);  // throws with context
    return data_[pos_++];
}
std::vector<uint8_t> FlvReader::read_string() {
    // NUL-terminated: one memchr scan + one copy, instead of a
    // read_bytes(1) allocation per byte.
    const uint8_t* begin = data_.data() + pos_;
    size_t remaining = data_.size() - pos_;
    const void* hit = std::memchr(begin, 0, remaining);
    if (!hit) {
        pos_ = data_.size();
        throw DataTruncatedError(
            "FlvReader error: unterminated string");
    }
    size_t len = static_cast<const uint8_t*>(hit) - begin;
    std::vector<uint8_t> res(begin, begin + len);
    pos_ += len + 1;
    return res;
}

std::tuple<uint64_t, std::string, std::vector<uint8_t>> FlvReader::read_box_info() {
    uint64_t real_size = read_unsigned_int();
    auto type_bytes = read_bytes(4);
    std::string box_type(type_bytes.begin(), type_bytes.end());
    size_t header_end = 8;
    if (real_size == 1) {
        real_size = read_unsigned_long_long();
        header_end = 16;
    }
    std::vector<uint8_t> box_data;
    if (real_size == 0) {
        // size 0: box extends to end of file (Python: read(-8) reads all).
        box_data = read_bytes(data_.size() - pos_);
    } else if (real_size >= header_end) {
        uint64_t payload = real_size - header_end;
        if (payload > (uint64_t)(std::numeric_limits<size_t>::max)())
            throw DataTruncatedError("FlvReader error: box too large");
        box_data = read_bytes((size_t)payload);
    } else {
        // 2..header_end-1: smaller than its own header. The old code
        // silently returned empty data, which made the mdat scan loop
        // walk garbage; treat it as the truncation it is.
        throw DataTruncatedError("FlvReader error: box smaller than header");
    }
    return {real_size, std::move(box_type), std::move(box_data)};
}

FlvReader::AsrtInfo FlvReader::read_asrt() {
    read_unsigned_char();  // version
    read_bytes(3);         // flags
    uint8_t quality_entry_count = read_unsigned_char();
    for (uint8_t i = 0; i < quality_entry_count; ++i) read_string();
    uint32_t segment_run_count = read_unsigned_int();
    AsrtInfo out;
    // Each entry needs 8 bytes; don't reserve past what can exist.
    out.segment_run.reserve(
        std::min<size_t>(segment_run_count, (data_.size() - pos_) / 8 + 1));
    for (uint32_t i = 0; i < segment_run_count; ++i) {
        uint32_t first_segment = read_unsigned_int();
        uint32_t fragments_per_segment = read_unsigned_int();
        out.segment_run.emplace_back(first_segment, fragments_per_segment);
    }
    return out;
}

FlvReader::AfrtInfo FlvReader::read_afrt() {
    read_unsigned_char();  // version
    read_bytes(3);         // flags
    read_unsigned_int();   // time scale
    uint8_t quality_entry_count = read_unsigned_char();
    for (uint8_t i = 0; i < quality_entry_count; ++i) read_string();
    uint32_t fragments_count = read_unsigned_int();
    AfrtInfo out;
    out.fragments.reserve(
        std::min<size_t>(fragments_count, (data_.size() - pos_) / 16 + 1));
    for (uint32_t i = 0; i < fragments_count; ++i) {
        AfrtFragment f;
        f.first = read_unsigned_int();
        f.ts = read_unsigned_long_long();
        f.duration = read_unsigned_int();
        if (f.duration == 0) f.discontinuity_indicator = read_unsigned_char();
        out.fragments.push_back(f);
    }
    return out;
}

FlvReader::BootInfo FlvReader::read_abst() {
    read_unsigned_char();  // version
    read_bytes(3);         // flags
    read_unsigned_int();   // BootstrapinfoVersion
    uint8_t flags = read_unsigned_char();
    bool live = (flags & 0x20) != 0;
    read_unsigned_int();   // time scale
    read_unsigned_long_long();  // CurrentMediaTime
    read_unsigned_long_long();  // SmpteTimeCodeOffset
    read_string();  // MovieIdentifier
    uint8_t server_count = read_unsigned_char();
    for (uint8_t i = 0; i < server_count; ++i) read_string();
    uint8_t quality_count = read_unsigned_char();
    for (uint8_t i = 0; i < quality_count; ++i) read_string();
    read_string();  // DrmData
    read_string();  // MetaData
    uint8_t segments_count = read_unsigned_char();
    BootInfo out;
    out.live = live;
    for (uint8_t i = 0; i < segments_count; ++i) {
        auto [_sz, box_type, box_data] = read_box_info();
        if (box_type != "asrt") throw std::runtime_error("FlvReader: expected asrt box");
        out.segments.push_back(FlvReader(box_data).read_asrt());
    }
    uint8_t fragments_run_count = read_unsigned_char();
    for (uint8_t i = 0; i < fragments_run_count; ++i) {
        auto [_sz, box_type, box_data] = read_box_info();
        if (box_type != "afrt") throw std::runtime_error("FlvReader: expected afrt box");
        out.fragments.push_back(FlvReader(box_data).read_afrt());
    }
    return out;
}

FlvReader::BootInfo FlvReader::read_bootstrap_info() {
    auto [_sz, box_type, box_data] = read_box_info();
    if (box_type != "abst") throw std::runtime_error("FlvReader: expected abst box");
    return FlvReader(box_data).read_abst();
}

FlvReader::BootInfo read_bootstrap_info(const std::vector<uint8_t>& bootstrap_bytes) {
    return FlvReader(bootstrap_bytes).read_bootstrap_info();
}

std::vector<std::pair<long long, long long>> build_fragments_list(
    const FlvReader::BootInfo& boot_info) {
    if (boot_info.segments.empty() || boot_info.fragments.empty() ||
        boot_info.fragments[0].fragments.empty()) {
        throw DownloadError("F4M: bootstrap info has no fragments");
    }
    const auto& segment_run_table = boot_info.segments[0];
    const auto& fragment_run_entry_table = boot_info.fragments[0].fragments;
    // A hostile bootstrap can claim billions of fragments; cap the
    // total (and check the counter addition) before allocating.
    constexpr long long kMaxFragments = 10000000;
    auto run_count = [&](uint32_t fragments_count_in) -> long long {
        uint32_t fragments_count = fragments_count_in;
        // Live HDS streams may report 0xFFFFFFFF fragments; cap it.
        if (fragments_count == 4294967295u && boot_info.live)
            fragments_count = 2;
        return fragments_count;
    };
    long long total = 0;
    for (const auto& [segment, fragments_count_in] : segment_run_table.segment_run) {
        (void)segment;
        total += run_count(fragments_count_in);
        if (total > kMaxFragments)
            throw DownloadError("F4M: bootstrap claims too many fragments");
    }
    long long fragments_counter = fragment_run_entry_table[0].first;
    if (fragments_counter > (std::numeric_limits<long long>::max)() - total)
        throw DownloadError("F4M: fragment counter overflow");
    std::vector<std::pair<long long, long long>> res;
    if (boot_info.live && total > 2) {
        // Live streams only keep the last 2 fragments; walk the run
        // table arithmetically instead of materialising all of them.
        long long skip = total - 2;
        for (const auto& [segment, fragments_count_in] :
             segment_run_table.segment_run) {
            long long count = run_count(fragments_count_in);
            if (skip >= count) {
                skip -= count;
                fragments_counter += count;
                continue;
            }
            for (long long i = skip; i < count; ++i)
                res.emplace_back(segment, fragments_counter + i);
            fragments_counter += count;
            skip = 0;
        }
        return res;
    }
    res.reserve((size_t)total);
    for (const auto& [segment, fragments_count_in] : segment_run_table.segment_run) {
        long long count = run_count(fragments_count_in);
        for (long long i = 0; i < count; ++i)
            res.emplace_back(segment, fragments_counter++);
    }
    return res;
}

// Header/metadata as bytes, so the downloader can write them
// through FragmentFD::append_direct (max_filesize accounting)
// instead of straight to the destination stream: the metadata
// tag alone can be up to 16 MiB.
std::vector<uint8_t> flv_header_bytes() {
    return {'F', 'L', 'V', 0x01, 0x05, 0x00, 0x00, 0x00,
            0x09, 0x00, 0x00, 0x00, 0x00};
}

void write_flv_header(OutputSink& stream) { stream.write(flv_header_bytes()); }

std::vector<uint8_t> metadata_tag_bytes(
    const std::optional<std::vector<uint8_t>>& metadata) {
    if (!metadata) return {};
    if (metadata->size() > 0xFFFFFF)
        throw DownloadError("F4M: metadata tag too large");
    std::vector<uint8_t> tag;
    tag.reserve(15 + metadata->size());
    tag.push_back(0x12);  // SCRIPT_TAG
    uint32_t len = (uint32_t)metadata->size();
    tag.push_back((uint8_t)(len >> 16));
    tag.push_back((uint8_t)(len >> 8));
    tag.push_back((uint8_t)len);
    for (int i = 0; i < 7; ++i) tag.push_back(0);
    tag.insert(tag.end(), metadata->begin(), metadata->end());
    append_u32(tag, 11 + len);
    return tag;
}

void write_metadata_tag(OutputSink& stream,
                        const std::optional<std::vector<uint8_t>>& metadata) {
    std::vector<uint8_t> tag = metadata_tag_bytes(metadata);
    if (!tag.empty()) stream.write(tag);
}

namespace {

const char* kF4mNs1 = "http://ns.adobe.com/f4m/1.0";

std::string trim_local2(const std::string& s) {
    size_t a = 0;
    while (a < s.size() && std::isspace((unsigned char)s[a])) ++a;
    size_t b = s.size();
    while (b > a && std::isspace((unsigned char)s[b - 1])) --b;
    return s.substr(a, b - a);
}

std::string strip_ws_local(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (char c : s) {
        if (!std::isspace((unsigned char)c)) out += c;
    }
    return out;
}

std::optional<std::string> get_base_url_local(const XmlElement& doc) {
    auto v = xpath_text_local(doc, "baseURL");
    if (!v) return std::nullopt;
    std::string t = trim_local2(*v);
    return t.empty() ? std::nullopt : std::optional<std::string>(t);
}

// Python: raw.decode('utf-8', 'ignore') -- invalid bytes and
// truncated/overlong/surrogate sequences are dropped, not an
// error.  Dropping one byte at a time on a bad sequence gives
// the same output: the continuation bytes that follow are
// themselves invalid lead bytes and are dropped in turn.
std::string utf8_decode_ignore(const std::vector<uint8_t>& raw) {
    std::string out;
    out.reserve(raw.size());
    for (size_t i = 0; i < raw.size();) {
        uint8_t c = raw[i];
        if (c < 0x80) {
            out += static_cast<char>(c);
            ++i;
            continue;
        }
        size_t len = 0;
        uint32_t cp = 0;
        uint32_t min_cp = 0;
        if ((c & 0xE0) == 0xC0) {
            len = 2;
            cp = c & 0x1F;
            min_cp = 0x80;
        } else if ((c & 0xF0) == 0xE0) {
            len = 3;
            cp = c & 0x0F;
            min_cp = 0x800;
        } else if ((c & 0xF8) == 0xF0) {
            len = 4;
            cp = c & 0x07;
            min_cp = 0x10000;
        } else {
            ++i;  // continuation byte or 0xF8..0xFF lead
            continue;
        }
        bool ok = i + len <= raw.size();
        for (size_t k = 1; ok && k < len; ++k) {
            uint8_t cc = raw[i + k];
            if ((cc & 0xC0) != 0x80) {
                ok = false;
                break;
            }
            cp = (cp << 6) | (cc & 0x3F);
        }
        if (!ok || cp < min_cp || cp > 0x10FFFF ||
            (cp >= 0xD800 && cp <= 0xDFFF)) {
            ++i;
            continue;
        }
        out.append(reinterpret_cast<const char*>(raw.data() + i), len);
        i += len;
    }
    return out;
}

// Python int(s) for the media bitrate: surrounding whitespace
// and single underscores between digits are accepted; anything
// else raises (ValueError), it does not default to -1.
long long py_int_strict(const std::string& s) {
    std::string t = trim_local2(s);
    std::string cleaned;
    cleaned.reserve(t.size());
    for (size_t k = 0; k < t.size(); ++k) {
        if (t[k] == '_') {
            bool prev_digit =
                k > 0 && std::isdigit(static_cast<unsigned char>(t[k - 1]));
            bool next_digit = k + 1 < t.size() &&
                              std::isdigit(static_cast<unsigned char>(t[k + 1]));
            if (!prev_digit || !next_digit)
                throw DownloadError("F4M: invalid bitrate: " + s);
            continue;
        }
        cleaned += t[k];
    }
    auto v = parse_ll(cleaned);
    if (!v) throw DownloadError("F4M: invalid bitrate: " + s);
    return *v;
}

}  // namespace

F4mFD::F4mFD(YdlHooks hooks, Value params, UrlOpener urlopen)
    : FragmentFD(std::move(hooks), std::move(params), std::move(urlopen)) {}

namespace {

std::vector<const XmlElement*> get_unencrypted_media(
    const XmlElement& doc, bool allow_unplayable,
    const std::function<void(const std::string&)>& report_error) {
    auto media = doc.findall(kF4mNs1, "media");
    if (media.empty()) {
        report_error("No media found");
        return {};
    }
    if (!allow_unplayable) {
        auto drm = doc.findall(kF4mNs1, "drmAdditionalHeader");
        auto drm_set = doc.findall(kF4mNs1, "drmAdditionalHeaderSet");
        for (const XmlElement* e : drm) {
            if (e->attrib.find("id") == e->attrib.end()) report_error("Missing ID in f4m DRM");
        }
        for (const XmlElement* e : drm_set) {
            if (e->attrib.find("id") == e->attrib.end()) report_error("Missing ID in f4m DRM");
        }
        std::vector<const XmlElement*> kept;
        for (const XmlElement* m : media) {
            if (m->attrib.find("drmAdditionalHeaderId") == m->attrib.end() &&
                m->attrib.find("drmAdditionalHeaderSetId") == m->attrib.end()) {
                kept.push_back(m);
            }
        }
        media = kept;
    }
    if (media.empty()) report_error("Unsupported DRM");
    return media;
}

}  // namespace

bool F4mFD::real_download(const std::string& filename, const Value& info_dict) {
    std::string man_url = info_dict.get_string("url");
    std::optional<double> requested_bitrate;
    if (const Value* tbr = info_dict.find("tbr")) {
        if (tbr->is_number()) requested_bitrate = tbr->as_number();
    }
    to_screen("[f4m] Downloading f4m manifest");

    auto urlh = urlopen_request(prepare_url(info_dict, man_url));
    man_url = urlh->url();
    if (!manifest_content_type_acceptable(
            ManifestKind::F4m,
            urlh->get_header("Content-Type").value_or("")))
        throw DownloadError("F4M: manifest Content-Type is not F4M");
    // Bounded read (one byte past the cap), not read() whole
    // and a size check afterwards.
    std::vector<uint8_t> raw = urlh->read(
        static_cast<size_t>(ManifestBudget::kMaxManifestBytes) + 1);
    if (static_cast<long long>(raw.size()) >
        ManifestBudget::kMaxManifestBytes)
        throw DownloadError("F4M: manifest too large");
    // Python decodes with errors='ignore', not strict UTF-8.
    std::string manifest =
        trim_local2(fix_xml_ampersands(utf8_decode_ignore(raw)));

    XmlElement doc = parse_xml_document(manifest);
    bool allow_unplayable = param_bool("allow_unplayable_formats", false);
    auto media_list = get_unencrypted_media(doc, allow_unplayable,
                                            [this](const std::string& m) { report_error(m); });
    if (media_list.empty()) return false;

    std::vector<std::pair<long long, const XmlElement*>> formats;
    for (const XmlElement* m : media_list) {
        long long bitrate = -1;
        auto it = m->attrib.find("bitrate");
        if (it != m->attrib.end()) bitrate = py_int_strict(it->second);
        formats.emplace_back(bitrate, m);
    }
    const XmlElement* media = nullptr;
    if (!requested_bitrate || formats.size() == 1) {
        // Python sorted() is stable: among equal bitrates the
        // last media in document order is the "best" one.
        std::stable_sort(formats.begin(), formats.end(),
                  [](const auto& a, const auto& b) { return a.first < b.first; });
        media = formats.back().second;
    } else {
        for (const auto& [br, m] : formats) {
            if ((double)br == *requested_bitrate) {
                media = m;
                break;
            }
        }
        if (!media) throw DownloadError("F4M: no media with requested bitrate");
    }

    std::string man_base_url = get_base_url_local(doc).value_or(man_url);
    auto url_it = media->attrib.find("url");
    if (url_it == media->attrib.end()) throw DownloadError("F4M: media has no url");
    std::string base_url;
    {
        auto u = urljoin(man_base_url, url_it->second);
        base_url = u ? *u : url_it->second;
    }
    const XmlElement* bootstrap_node = doc.find(kF4mNs1, "bootstrapInfo");
    if (!bootstrap_node) throw DownloadError("F4M: manifest has no bootstrapInfo");

    // _parse_bootstrap_node
    FlvReader::BootInfo boot_info;
    std::optional<std::string> bootstrap_url;
    auto get_bootstrap_from_url = [this](const std::string& url) {
        auto resp = urlopen_request(Request(url));
        std::vector<uint8_t> bytes = resp->read(
            static_cast<size_t>(ManifestBudget::kMaxManifestBytes) + 1);
        if (static_cast<long long>(bytes.size()) >
            ManifestBudget::kMaxManifestBytes)
            throw DownloadError("F4M: bootstrap info too large");
        return read_bootstrap_info(bytes);
    };
    std::function<std::vector<std::pair<long long, long long>>(const std::string&, long long)>
        update_live_fragments = [&](const std::string& url, long long latest_fragment) {
            std::vector<std::pair<long long, long long>> list;
            int retries = 30;
            while (list.empty() && retries > 0) {
                auto bi = get_bootstrap_from_url(url);
                for (const auto& f : build_fragments_list(bi)) {
                    if (f.second > latest_fragment) list.push_back(f);
                }
                if (list.empty()) {
                    std::this_thread::sleep_for(std::chrono::seconds(5));
                    --retries;
                }
            }
            if (list.empty()) report_error("Failed to update fragments");
            return list;
        };
    {
        auto bu_it = bootstrap_node->attrib.find("url");
        // Python: if bootstrap_url: -- an empty url attribute
        // falls back to the inline bootstrap info.
        if (bu_it != bootstrap_node->attrib.end() && !bu_it->second.empty()) {
            auto u = urljoin(man_base_url, bu_it->second);
            bootstrap_url = u ? *u : bu_it->second;
            boot_info = get_bootstrap_from_url(*bootstrap_url);
        } else {
            std::vector<uint8_t> bootstrap = base64_decode_bytes(strip_ws_local(bootstrap_node->text));
            boot_info = read_bootstrap_info(bootstrap);
        }
    }
    bool live = boot_info.live;
    std::optional<std::vector<uint8_t>> metadata;
    if (const XmlElement* metadata_node = media->find(kF4mNs1, "metadata")) {
        // Price the metadata before decoding it: the tag can be
        // up to 16 MiB, and decoding (plus the tag copy) used to
        // happen before max_filesize was ever consulted, so a
        // tiny limit still paid the full allocation.  The
        // decoded size is estimated from the non-whitespace
        // base64 length without copying the text.
        size_t b64_len = 0;
        size_t padding = 0;
        for (char c : metadata_node->text) {
            if (std::isspace((unsigned char)c)) continue;
            ++b64_len;
            padding = c == '=' ? padding + 1 : 0;
        }
        size_t decoded_estimate =
            (b64_len / 4) * 3 + (b64_len % 4 ? 3 : 0);
        if (decoded_estimate > padding) decoded_estimate -= padding;
        if (decoded_estimate > 0xFFFFFF)
            throw DownloadError("F4M: metadata tag too large");
        if (auto max_filesize = max_filesize_from_params(params_);
            !live && max_filesize &&
            decoded_estimate + 15 + flv_header_bytes().size() >
                (size_t)*max_filesize)
            throw DownloadError(
                "File is larger than max-filesize (metadata tag of " +
                std::to_string(decoded_estimate) + " bytes > " +
                std::to_string(*max_filesize) + " bytes). Aborting.");
        metadata = base64_decode_bytes(strip_ws_local(metadata_node->text));
    }

    std::vector<std::pair<long long, long long>> fragments_list = build_fragments_list(boot_info);
    bool test = param_bool("test", false);
    if (test && !fragments_list.empty()) fragments_list.resize(1);
    long long total_frags = (long long)fragments_list.size();
    // Python: xpath_text(doc, _add_ns('pv-2.0')) -- 1.0
    // namespace only, unlike get_base_url's 1.0/2.0 pair.
    std::optional<std::string> akamai_pv;
    if (const XmlElement* pv_el = doc.find(kF4mNs1, "pv-2.0"))
        akamai_pv = pv_el->text;

    FragCtx ctx;
    ctx.filename = filename;
    ctx.total_frags = total_frags;
    ctx.live = live ? LiveMode::Yes : LiveMode::No;

    prepare_frag_download(ctx);

    if (ctx.complete_frags_downloaded_bytes == 0 && ctx.dest_stream) {
        append_direct(ctx, flv_header_bytes());
        if (!live && metadata) {
            // Write the tag in pieces through append_direct
            // (each piece charged to the budget as written)
            // instead of building a second 16 MiB copy of the
            // metadata as one tag buffer.
            if (metadata->size() > 0xFFFFFF)
                throw DownloadError("F4M: metadata tag too large");
            uint32_t len = (uint32_t)metadata->size();
            std::vector<uint8_t> tag_header;
            tag_header.push_back(0x12);  // SCRIPT_TAG
            tag_header.push_back((uint8_t)(len >> 16));
            tag_header.push_back((uint8_t)(len >> 8));
            tag_header.push_back((uint8_t)len);
            for (int i = 0; i < 7; ++i) tag_header.push_back(0);
            append_direct(ctx, tag_header);
            append_direct(ctx, *metadata);
            std::vector<uint8_t> trailer;
            append_u32(trailer, 11 + len);
            append_direct(ctx, trailer);
        }
    }

    ParsedUrl base_url_parsed = url_parse(base_url);
    start_frag_download(ctx, info_dict);

    std::deque<std::pair<long long, long long>> queue(fragments_list.begin(), fragments_list.end());
    long long frag_index = 0;
    while (!queue.empty()) {
        auto [seg_i, frag_i] = queue.front();
        queue.pop_front();
        ++frag_index;
        if (frag_index <= ctx.fragment_index) continue;
        std::string name = "Seg" + std::to_string(seg_i) + "-Frag" + std::to_string(frag_i);
        std::vector<std::string> query;
        if (!base_url_parsed.query.empty()) query.push_back(base_url_parsed.query);
        if (akamai_pv && !akamai_pv->empty()) {
            // Python: akamai_pv.strip(';') -- semicolons from
            // both ends, no whitespace trim, and the result is
            // appended even when it becomes empty.
            size_t b = akamai_pv->find_first_not_of(';');
            size_t e = akamai_pv->find_last_not_of(';');
            query.push_back(b == std::string::npos
                                ? std::string()
                                : akamai_pv->substr(b, e - b + 1));
        }
        std::string eps = info_dict.get_string("extra_param_to_segment_url");
        if (!eps.empty()) query.push_back(eps);
        ParsedUrl frag_url_parsed = base_url_parsed;
        frag_url_parsed.path = base_url_parsed.path + name;
        std::string q;
        for (size_t i = 0; i < query.size(); ++i) {
            if (i) q += '&';
            q += query[i];
        }
        frag_url_parsed.query = q;
        std::string frag_url = url_unparse(frag_url_parsed);

        bool success = download_fragment(ctx, frag_url, info_dict);
        if (!success) return false;
        auto down_data = read_fragment(ctx);
        if (!down_data) return false;
        FlvReader reader(*down_data);
        while (true) {
            std::string box_type;
            std::vector<uint8_t> box_data;
            try {
                auto [_sz, bt, bd] = reader.read_box_info();
                box_type = std::move(bt);
                box_data = std::move(bd);
            } catch (const DataTruncatedError&) {
                if (test) {
                    // In tests, segments may be truncated; write as is.
                    if (ctx.dest_stream) append_direct(ctx, *down_data);
                    break;
                }
                throw;
            }
            if (box_type == "mdat") {
                append_fragment(ctx, box_data);
                break;
            }
        }

        if (queue.empty() && !test && live && bootstrap_url) {
            auto fresh = update_live_fragments(*bootstrap_url, frag_i);
            total_frags += (long long)fresh.size();
            if (!fresh.empty() && fresh[0].second > frag_i + 1) {
                report_warning("Missed " + std::to_string(fresh[0].second - (frag_i + 1)) +
                               " fragments");
            }
            for (const auto& f : fresh) queue.push_back(f);
        }
    }

    return finish_frag_download(ctx, info_dict);
}

}  // namespace ytdlp
