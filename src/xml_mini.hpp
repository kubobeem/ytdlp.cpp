// Minimal XML DOM for manifest parsing (MPD / SMIL / F4M / ISM).
//
// yt-dlp uses xml.etree.ElementTree; there is no XML library in this
// project (and no new external dependency is wanted), so this is a small
// hand-written parser covering what manifests actually use: elements with
// attributes, text, CDATA, comments, processing instructions, DOCTYPE
// (skipped), and namespace prefixes resolved to ElementTree-style
// "{uri}local" expanded tags. Attribute names are expanded the same way
// (unprefixed attributes stay plain, per the XML spec).
//
// Deliberate limits (documented, like the rest of the port):
//  - No DTD validation / entity definitions; only the five predefined
//    entities plus numeric character references are unescaped.
//  - Malformed input returns nullopt instead of raising (callers decide
//    fatal vs non-fatal, like _download_xml_handle with fatal=False).
//  - findall_path implements the ElementTree path subset manifests need:
//    "./a/b", ".//a", "a", "{ns}a", "a/b". A bare segment matches only
//    tags with no namespace, like ElementTree.
#pragma once

#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace ytdlp {

// Interned string for element/attribute names. A manifest
// with a 10k namespace URI and thousands of children used to
// copy that URI into every node's tag and ns (34 KB in,
// ~143 MiB of tree); names are now shared, so a repeated
// name costs one copy per document. Behaves like the
// std::string it replaces for comparison/conversion.
class XmlSharedString {
public:
    XmlSharedString() : p_(empty_ptr()) {}
    XmlSharedString(const std::string& s)
        : p_(std::make_shared<const std::string>(s)) {}
    XmlSharedString(const char* s)
        : p_(std::make_shared<const std::string>(s ? s : "")) {}
    explicit XmlSharedString(
        std::shared_ptr<const std::string> p)
        : p_(p ? std::move(p) : empty_ptr()) {}
    const std::string& str() const { return *p_; }
    operator const std::string&() const { return *p_; }
    operator std::string_view() const { return std::string_view(*p_); }
    const char* c_str() const { return p_->c_str(); }
    size_t size() const { return p_->size(); }
    bool empty() const { return p_->empty(); }
    char operator[](size_t i) const { return (*p_)[i]; }
    auto begin() const { return p_->begin(); }
    auto end() const { return p_->end(); }
    // Identity: true when both share one interned copy.
    bool same_copy(const XmlSharedString& o) const {
        return p_ == o.p_;
    }
    friend bool operator==(const XmlSharedString& a,
                           const XmlSharedString& b) {
        return a.p_ == b.p_ || *a.p_ == *b.p_;
    }
    friend bool operator!=(const XmlSharedString& a,
                           const XmlSharedString& b) {
        return !(a == b);
    }
    friend bool operator<(const XmlSharedString& a,
                          const XmlSharedString& b) {
        return *a.p_ < *b.p_;
    }
    // Heterogeneous comparison against a plain string/view. Without
    // these, `tag == some_std_string` silently constructs a temporary
    // XmlSharedString (shared_ptr + string allocation) for every
    // comparison -- find_children/findall_path/attr do that per node.
    friend bool operator==(const XmlSharedString& a,
                           std::string_view b) {
        return std::string_view(*a.p_) == b;
    }
    friend bool operator==(std::string_view a,
                           const XmlSharedString& b) {
        return a == std::string_view(*b.p_);
    }
    friend bool operator!=(const XmlSharedString& a,
                           std::string_view b) {
        return !(a == b);
    }
    friend bool operator!=(std::string_view a,
                           const XmlSharedString& b) {
        return !(a == b);
    }
    // Exact std::string overloads: without them string -> view and
    // string -> XmlSharedString conversions are ambiguous.
    friend bool operator==(const XmlSharedString& a,
                           const std::string& b) {
        return *a.p_ == b;
    }
    friend bool operator==(const std::string& a,
                           const XmlSharedString& b) {
        return a == *b.p_;
    }
    friend bool operator!=(const XmlSharedString& a,
                           const std::string& b) {
        return !(a == b);
    }
    friend bool operator!=(const std::string& a,
                           const XmlSharedString& b) {
        return !(a == b);
    }
    friend bool operator==(const XmlSharedString& a, const char* b) {
        return std::string_view(*a.p_) == std::string_view(b ? b : "");
    }
    friend bool operator==(const char* a, const XmlSharedString& b) {
        return b == a;
    }
    friend bool operator!=(const XmlSharedString& a, const char* b) {
        return !(a == b);
    }
    friend bool operator!=(const char* a, const XmlSharedString& b) {
        return !(a == b);
    }
    friend std::string operator+(const std::string& a,
                                 const XmlSharedString& b) {
        return a + *b.p_;
    }
    friend std::string operator+(const XmlSharedString& a,
                                 const std::string& b) {
        return *a.p_ + b;
    }

private:
    static std::shared_ptr<const std::string> empty_ptr() {
        static auto e =
            std::make_shared<const std::string>();
        return e;
    }
    std::shared_ptr<const std::string> p_;
};

// Transparent comparator so attrib.find("name") / find(string) do
// not construct a temporary XmlSharedString key (allocation) per
// lookup. Ordering is plain lexicographic, same as before.
struct XmlSharedStringLess {
    using is_transparent = void;
    bool operator()(const XmlSharedString& a,
                    const XmlSharedString& b) const {
        return a.str() < b.str();
    }
    bool operator()(const XmlSharedString& a,
                    std::string_view b) const {
        return std::string_view(a.str()) < b;
    }
    bool operator()(std::string_view a,
                    const XmlSharedString& b) const {
        return a < std::string_view(b.str());
    }
    bool operator()(const XmlSharedString& a, const char* b) const {
        return std::string_view(a.str()) < std::string_view(b ? b : "");
    }
    bool operator()(const char* a, const XmlSharedString& b) const {
        return std::string_view(a ? a : "") < std::string_view(b.str());
    }
    bool operator()(const XmlSharedString& a,
                    const std::string& b) const {
        return a.str() < b;
    }
    bool operator()(const std::string& a,
                    const XmlSharedString& b) const {
        return a < b.str();
    }
};

struct XmlNode {
    // Expanded tag: "{uri}local" when namespaced, else the plain name.
    XmlSharedString tag;
    XmlSharedString ns;     // namespace URI ("" when none)
    XmlSharedString local;  // local name without prefix
    // Attribute map: keys are expanded the same way as tags.
    std::map<XmlSharedString, std::string, XmlSharedStringLess> attrib;
    std::vector<XmlNode> children;
    // Direct text content (concatenated, entity-unescaped). Whitespace
    // is kept verbatim; callers strip when Python does (.strip()).
    std::string text;
    // Text before the first child element (Python ElementTree's
    // `.text`). Equals `text` for leaf elements; differs when an element
    // has both children and interleaved text (e.g. HBO's <sources>).
    std::string text_before;

    // Attribute lookup; nullopt when absent.
    std::optional<std::string> attr(const std::string& name) const;
    // First direct child whose expanded tag equals `tag`, or nullptr.
    const XmlNode* find_child(const std::string& tag) const;
    // First direct child matching any of the tags, or nullptr
    // (Python: xpath_element with a list of paths).
    const XmlNode* find_child_any(const std::vector<std::string>& tags) const;
    // Direct children whose expanded tag equals `tag`.
    std::vector<const XmlNode*> find_children(const std::string& tag) const;
    // ElementTree-style findall over a path (see header comment).
    // Returns pointers into this node (stable while the tree lives).
    std::vector<const XmlNode*> findall_path(const std::string& path) const;
    // First match of findall_path, or nullptr.
    const XmlNode* find_path(const std::string& path) const;
    // Text of the first element found by any of the paths (Python:
    // xpath_text); nullopt when no element, or its text is empty.
    // Note: Python's xpath_text returns element.text verbatim (None when
    // the element has no text); here an empty string counts as no text.
    std::optional<std::string> xpath_text(const std::vector<std::string>& paths) const;
};

// Parse an XML document. Returns nullopt on malformed input,
// and on a tree whose charged size exceeds the budget
// (elements, attributes and text are charged as they are
// built, so a small input cannot amplify into an unbounded
// tree: 1M "<a/>" is 4 MB in and ~246 MiB of nodes).
std::optional<XmlNode> parse_xml(const std::string& text);

// Unescape the five predefined XML entities + numeric references.
std::string xml_unescape(const std::string& s);

// Split an expanded "{uri}local" tag into (uri, local).
std::pair<std::string, std::string> split_expanded_tag(const std::string& tag);

}  // namespace ytdlp
