// Thompson NFA / Pike VM implementation. See linear_regex.hpp.
#include "linear_regex.hpp"

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <utility>

namespace ytdlp {
namespace {

using Bits = std::bitset<256>;

bool is_word_byte(unsigned char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
           (c >= '0' && c <= '9') || c == '_';
}
unsigned char fold_ascii(unsigned char c) {
    if (c >= 'a' && c <= 'z') return static_cast<unsigned char>(c - 'a' + 'A');
    if (c >= 'A' && c <= 'Z') return static_cast<unsigned char>(c - 'A' + 'a');
    return c;
}

Bits class_bits(char kind) {  // d w s D W S
    Bits b;
    for (int i = 0; i < 256; ++i) {
        unsigned char c = static_cast<unsigned char>(i);
        bool in = false;
        switch (kind) {
            case 'd': case 'D': in = c >= '0' && c <= '9'; break;
            case 'w': case 'W': in = is_word_byte(c); break;
            case 's': case 'S':
                in = c == ' ' || c == '\t' || c == '\n' || c == '\r' ||
                     c == '\f' || c == '\v';
                break;
        }
        if (kind == 'D' || kind == 'W' || kind == 'S') in = !in;
        if (in) b.set(static_cast<size_t>(i));
    }
    return b;
}

// ---- AST ----
struct Node {
    enum Kind { kEmpty, kClass, kAssert, kGroup, kConcat, kAlt, kRepeat, kBackref, kAtomic } kind;
    Bits cls;                 // kClass
    int assert_kind = 0;      // kAssert
    int group = 0;            // kGroup (1-based)
    std::vector<Node> kids;   // kGroup/kRepeat: 1; kConcat/kAlt: n
    int min_rep = 0;          // kRepeat
    int max_rep = -1;         // kRepeat, -1 = unbounded
    bool greedy = true;       // kRepeat
    bool possessive = false;  // kRepeat (single-class body only)
    bool grouped = false;     // came from (...) / (?:...): a repeat
                              // of a parenthesised assertion ((?:\b)+)
                              // is legal where \b+ is not
    explicit Node(Kind k) : kind(k) {}
};

struct ParseError {};

// Can this node match the empty string? Repeats of a nullable
// body ((?:|a)*, (a*)*) have empty-iteration semantics a Pike VM
// does not reproduce (backtracking discards the empty iteration
// and exits the repeat; the VM would explore consuming branches
// the backtracker never reaches, and captures differ). Those
// patterns fall back to std::regex.
bool nullable(const Node& n) {
    switch (n.kind) {
        case Node::kEmpty: return true;
        case Node::kClass: return false;
        case Node::kAssert: return true;
        case Node::kGroup: return nullable(n.kids[0]);
        case Node::kAtomic: return nullable(n.kids[0]);
        case Node::kConcat:
            for (const Node& k : n.kids)
                if (!nullable(k)) return false;
            return true;
        case Node::kAlt:
            for (const Node& k : n.kids)
                if (nullable(k)) return true;
            return false;
        case Node::kRepeat:
            return n.min_rep == 0 || nullable(n.kids[0]);
        case Node::kBackref:
            // A backreference to an unmatched group matches empty
            // (ECMAScript semantics, as in the std::regex fallback
            // this replaces), so it can be nullable.
            return true;
    }
    return false;
}

struct Parser {
    const std::string& pat;
    bool icase;
    // Backtracking VM: also accept backreferences and repeats of
    // nullable bodies (the Pike VM cannot reproduce either).
    bool allow_backtrack = false;
    size_t i = 0;
    int groups = 0;
    int depth = 0;

    Parser(const std::string& p, bool ic) : pat(p), icase(ic) {}

    bool eof() const { return i >= pat.size(); }
    char peek() const { return eof() ? '\0' : pat[i]; }
    char peek2() const { return i + 1 < pat.size() ? pat[i + 1] : '\0'; }

    void add_char(Bits& b, unsigned char c) const {
        b.set(c);
        if (icase) b.set(fold_ascii(c));
    }
    Node char_node(unsigned char c) const {
        Node n(Node::kClass);
        add_char(n.cls, c);
        return n;
    }

    Node parse_alt() {
        std::vector<Node> branches;
        branches.push_back(parse_concat());
        while (peek() == '|') {
            ++i;
            branches.push_back(parse_concat());
        }
        if (branches.size() == 1) return std::move(branches[0]);
        Node n(Node::kAlt);
        n.kids = std::move(branches);
        return n;
    }

    Node parse_concat() {
        std::vector<Node> items;
        while (!eof() && peek() != '|' && peek() != ')')
            items.push_back(parse_repeat());
        if (items.empty()) return Node(Node::kEmpty);
        if (items.size() == 1) return std::move(items[0]);
        Node n(Node::kConcat);
        n.kids = std::move(items);
        return n;
    }

    // Try to read {n} / {n,} / {n,m} at i. On success consumes it
    // and returns true; a '{' that is not a valid counted
    // repetition is a literal (already escaped by the PyRegex
    // translation, but stay permissive here too).
    bool parse_counted(int& lo, int& hi) {
        size_t j = i + 1;
        auto digits = [&](long& v) {
            bool any = false;
            v = 0;
            while (j < pat.size() && pat[j] >= '0' && pat[j] <= '9') {
                v = v * 10 + (pat[j] - '0');
                // Generous bound: a{100000000} is one run
                // instruction and (ab){100000000} a counter
                // pair on the backtracking VM, so neither
                // expands. Rejecting a large bound here used
                // to send the pattern to the std::regex
                // fallback, whose matcher recurses per
                // consumed character.
                if (v > 100000000) throw ParseError{};
                ++j;
                any = true;
            }
            return any;
        };
        long a = 0, b = -1;
        if (!digits(a)) return false;
        if (j < pat.size() && pat[j] == ',') {
            ++j;
            if (j < pat.size() && pat[j] != '}') {
                if (!digits(b)) return false;
            }
        } else {
            b = a;
        }
        if (j >= pat.size() || pat[j] != '}') return false;
        if (b >= 0 && b < a) throw ParseError{};
        lo = static_cast<int>(a);
        hi = static_cast<int>(b);
        i = j + 1;
        return true;
    }

    Node parse_repeat() {
        Node atom = parse_atom();
        // A bare assertion cannot be repeated (\b+, ^+, $*):
        // Python raises "nothing to repeat", while both engines
        // here and std::regex would happily accept it. The
        // parenthesised form ((?:\b)+) stays legal.
        if (atom.kind == Node::kAssert && !atom.grouped &&
            (peek() == '*' || peek() == '+' || peek() == '?' ||
             peek() == '{')) {
            if (peek() != '{') throw ParseError{};
            size_t save = i;
            int lo = 0, hi = 0;
            bool counted = false;
            try { counted = parse_counted(lo, hi); } catch (...) {}
            i = save;
            if (counted) throw ParseError{};
        }
        while (true) {
            int lo = 0, hi = 0;
            char c = peek();
            if (c == '*') { lo = 0; hi = -1; ++i; }
            else if (c == '+') { lo = 1; hi = -1; ++i; }
            else if (c == '?') { lo = 0; hi = 1; ++i; }
            else if (c == '{') {
                size_t save = i;
                if (!parse_counted(lo, hi)) { i = save; break; }
            } else break;
            bool greedy = true;
            bool possessive = false;
            if (peek() == '?') { greedy = false; ++i; }
            else if (peek() == '+') {
                // Possessive quantifier. Only the backtracking VM
                // runs it: over a single character class (a++,
                // [^x]*+) it compiles to one maximal-run
                // instruction, over anything else ((ab)++) the
                // repeat is wrapped in an atomic group. Handing
                // either to std::regex instead was actively
                // harmful: ECMAScript reads a++ as the nested
                // quantifier (a+)+ and backtracks exponentially,
                // and the timed fallback then had to abandon the
                // worker, which poisoned the fallback slot pool
                // for unrelated patterns.
                if (!allow_backtrack) throw ParseError{};
                possessive = true;
                ++i;
            }
            if (hi != 1 && nullable(atom) && !allow_backtrack) throw ParseError{};
            Node n(Node::kRepeat);
            n.min_rep = lo;
            n.max_rep = hi;
            n.greedy = greedy;
            n.possessive = possessive;
            n.kids.push_back(std::move(atom));
            atom = std::move(n);
            // A second quantifier directly after the first (a**)
            // is a syntax error in ECMAScript; let the fallback
            // report it. (a*)* etc. go through parse_atom.
            char d = peek();
            if (d == '*' || d == '+' || d == '?') throw ParseError{};
            if (d == '{') {
                size_t save = i;
                int l2 = 0, h2 = 0;
                bool counted = false;
                try { counted = parse_counted(l2, h2); } catch (...) {}
                i = save;
                if (counted) throw ParseError{};
            }
            break;
        }
        return atom;
    }

    int hex_val(char c) const {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        return -1;
    }

    // Escape outside a class. Returns the node.
    Node parse_escape() {
        // pat[i] == '\\'
        ++i;
        if (eof()) throw ParseError{};
        char c = pat[i++];
        switch (c) {
            case 'd': case 'w': case 's': case 'D': case 'W': case 'S': {
                Node n(Node::kClass);
                n.cls = class_bits(c);
                return n;
            }
            case 'b': { Node n(Node::kAssert); n.assert_kind = 2; return n; }
            case 'B': { Node n(Node::kAssert); n.assert_kind = 3; return n; }
            case 'n': return char_node('\n');
            case 'r': return char_node('\r');
            case 't': return char_node('\t');
            case 'f': return char_node('\f');
            case 'v': return char_node('\v');
            case '0':
                if (peek() >= '0' && peek() <= '9') throw ParseError{};
                return char_node('\0');
            case 'x': {
                int h1 = eof() ? -1 : hex_val(pat[i]);
                int h2 = i + 1 < pat.size() ? hex_val(pat[i + 1]) : -1;
                if (h1 < 0 || h2 < 0) throw ParseError{};
                i += 2;
                return char_node(static_cast<unsigned char>(h1 * 16 + h2));
            }
            case 'u': {
                long v = 0;
                for (int k = 0; k < 4; ++k) {
                    if (eof() || hex_val(pat[i]) < 0) throw ParseError{};
                    v = v * 16 + hex_val(pat[i++]);
                }
                if (v < 0x80) return char_node(static_cast<unsigned char>(v));
                // Encode as UTF-8 bytes (Python semantics; the
                // std::regex fallback would match a lone byte).
                std::string enc;
                if (v < 0x800) {
                    enc += static_cast<char>(0xC0 | (v >> 6));
                    enc += static_cast<char>(0x80 | (v & 0x3F));
                } else {
                    enc += static_cast<char>(0xE0 | (v >> 12));
                    enc += static_cast<char>(0x80 | ((v >> 6) & 0x3F));
                    enc += static_cast<char>(0x80 | (v & 0x3F));
                }
                Node n(Node::kConcat);
                for (unsigned char b : enc) n.kids.push_back(char_node(b));
                return n;
            }
            case 'c': {
                if (eof()) throw ParseError{};
                unsigned char cc = static_cast<unsigned char>(pat[i++]);
                return char_node(static_cast<unsigned char>(cc & 0x1F));
            }
            default:
                if (c >= '1' && c <= '9') {
                    if (!allow_backtrack) throw ParseError{};  // backref
                    Node n(Node::kBackref);
                    n.group = c - '0';
                    return n;
                }
                if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'))
                    throw ParseError{};  // unknown letter escape
                return char_node(static_cast<unsigned char>(c));
        }
    }

    // One class item: either a single byte or a whole bitset
    // (\d etc.). Sets is_set for the latter.
    unsigned char parse_class_char(Bits& set, bool& is_set) {
        is_set = false;
        if (peek() == '\\') {
            ++i;
            if (eof()) throw ParseError{};
            char c = pat[i++];
            switch (c) {
                case 'd': case 'w': case 's': case 'D': case 'W': case 'S':
                    set = class_bits(c);
                    is_set = true;
                    return 0;
                case 'b': return '\b';
                case 'n': return '\n';
                case 'r': return '\r';
                case 't': return '\t';
                case 'f': return '\f';
                case 'v': return '\v';
                case '0': return '\0';
                case 'x': {
                    int h1 = eof() ? -1 : hex_val(pat[i]);
                    int h2 = i + 1 < pat.size() ? hex_val(pat[i + 1]) : -1;
                    if (h1 < 0 || h2 < 0) throw ParseError{};
                    i += 2;
                    return static_cast<unsigned char>(h1 * 16 + h2);
                }
                case 'u': {
                    long v = 0;
                    for (int k = 0; k < 4; ++k) {
                        if (eof() || hex_val(pat[i]) < 0) throw ParseError{};
                        v = v * 16 + hex_val(pat[i++]);
                    }
                    if (v > 0xFF) throw ParseError{};
                    return static_cast<unsigned char>(v);
                }
                default:
                    if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                        (c >= '0' && c <= '9'))
                        throw ParseError{};
                    return static_cast<unsigned char>(c);
            }
        }
        return static_cast<unsigned char>(pat[i++]);
    }

    Node parse_class() {
        // pat[i] == '['
        ++i;
        bool negate = false;
        if (peek() == '^') { negate = true; ++i; }
        Bits bits;
        bool first = true;
        while (true) {
            if (eof()) throw ParseError{};
            if (peek() == ']' && !first) { ++i; break; }
            first = false;
            // POSIX class [:alpha:] etc.
            if (peek() == '[' && peek2() == ':') {
                size_t close = pat.find(":]", i + 2);
                if (close != std::string::npos) {
                    std::string name = pat.substr(i + 2, close - (i + 2));
                    bool neg = false;
                    if (!name.empty() && name[0] == '^') {
                        neg = true;
                        name = name.substr(1);
                    }
                    Bits pb;
                    bool known = true;
                    for (int k = 0; k < 256; ++k) {
                        unsigned char c = static_cast<unsigned char>(k);
                        bool in = false;
                        if (name == "alpha") in = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
                        else if (name == "digit") in = c >= '0' && c <= '9';
                        else if (name == "alnum") in = is_word_byte(c) && c != '_';
                        else if (name == "space") in = c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' || c == '\v';
                        else if (name == "upper") in = c >= 'A' && c <= 'Z';
                        else if (name == "lower") in = c >= 'a' && c <= 'z';
                        else if (name == "xdigit") in = hex_val(static_cast<char>(c)) >= 0;
                        else if (name == "punct") in = c > ' ' && c < 0x7F && !is_word_byte(c);
                        else if (name == "cntrl") in = c < 0x20 || c == 0x7F;
                        else if (name == "print") in = c >= ' ' && c < 0x7F;
                        else if (name == "graph") in = c > ' ' && c < 0x7F;
                        else if (name == "blank") in = c == ' ' || c == '\t';
                        else known = false;
                        if (neg) in = !in;
                        if (in) pb.set(static_cast<size_t>(k));
                    }
                    if (!known) throw ParseError{};
                    bits |= pb;
                    i = close + 2;
                    continue;
                }
            }
            Bits set;
            bool is_set = false;
            unsigned char lo = parse_class_char(set, is_set);
            if (is_set) {
                bits |= set;
                continue;
            }
            if (peek() == '-' && i + 1 < pat.size() && pat[i + 1] != ']') {
                ++i;  // '-'
                Bits set2;
                bool is_set2 = false;
                unsigned char hi = parse_class_char(set2, is_set2);
                if (is_set2 || hi < lo) throw ParseError{};
                for (int k = lo; k <= hi; ++k)
                    add_char(bits, static_cast<unsigned char>(k));
            } else {
                add_char(bits, lo);
            }
        }
        if (negate) bits.flip();
        Node n(Node::kClass);
        n.cls = bits;
        return n;
    }

    Node parse_atom() {
        if (++depth > 512) throw ParseError{};
        Node result = parse_atom_inner();
        --depth;
        return result;
    }

    Node parse_atom_inner() {
        char c = peek();
        if (c == '(') {
            ++i;
            int group = 0;
            bool atomic = false;
            if (peek() == '?') {
                if (peek2() == ':') {
                    i += 2;
                } else if (peek2() == '>') {
                    // Atomic group (?>...): backtracking VM only.
                    if (!allow_backtrack) throw ParseError{};
                    atomic = true;
                    i += 2;
                } else {
                    throw ParseError{};  // lookaround / named / flags
                }
            } else {
                group = ++groups;
            }
            Node inner = parse_alt();
            if (peek() != ')') throw ParseError{};
            ++i;
            if (atomic) {
                Node n(Node::kAtomic);
                n.kids.push_back(std::move(inner));
                return n;
            }
            if (group == 0) {
                inner.grouped = true;
                return inner;
            }
            Node n(Node::kGroup);
            n.group = group;
            n.kids.push_back(std::move(inner));
            return n;
        }
        if (c == '[') return parse_class();
        if (c == '.') {
            ++i;
            Node n(Node::kClass);
            n.cls.set();
            n.cls.reset('\n');
            n.cls.reset('\r');
            return n;
        }
        if (c == '^') { ++i; Node n(Node::kAssert); n.assert_kind = 0; return n; }
        if (c == '$') { ++i; Node n(Node::kAssert); n.assert_kind = 1; return n; }
        if (c == '\\') return parse_escape();
        if (c == '*' || c == '+' || c == '?') throw ParseError{};
        ++i;
        return char_node(static_cast<unsigned char>(c));
    }
};

// ---- Compiler: AST -> Thompson NFA fragments ----
struct Compiler {
    using Inst = LinearRegex::Inst;
    std::vector<Inst> prog;
    int depth = 0;
    bool backtrack = false;  // emit kRepeatChar for class repeats
    // Pike-VM counted-repeat expansion accounting (see
    // compile_repeat): total expanded instructions from
    // outermost repeats, and the current repeat nesting.
    size_t repeat_expanded = 0;
    int repeat_depth = 0;

    struct Frag {
        int start;
        // Dangling outs: (instruction index, field) where field
        // 0 = x, 1 = y.
        std::vector<std::pair<int, int>> outs;
    };

    int emit(Inst in) {
        // Program cap: bounds compile memory/time for expanded
        // counted repeats (the pattern text itself is capped by
        // callers, and single-char/counter repeats do not expand
        // at all). 65536, not 20000: PeerTube's _VALID_URL
        // alternates ~1300 instance hostnames (~28k pattern
        // characters, ~30k instructions), and at the old cap it
        // fell to the std::regex fallback, whose compile of a
        // thousand-branch alternation is not portable -- libc++
        // (macOS) blew the fallback compile deadline, so the
        // extractor silently stopped dispatching there. A wide
        // program's match work is already charged per live
        // thread against the step budget / deadline, so the
        // larger cap does not widen the match-time bound.
        // Counted-repeat expansion is budgeted separately in
        // compile_repeat: a 30k program built by expanding
        // (?:ab){1000} ten times keeps ~30k Pike threads live
        // per character and blows the match deadline, where
        // the backtracking VM counter-ises the same repeats
        // and runs in milliseconds -- widening this cap alone
        // regressed exactly that pattern from the counter
        // path onto the Pike VM.
        if (prog.size() > 65536) throw ParseError{};
        prog.push_back(in);
        return static_cast<int>(prog.size()) - 1;
    }
    void patch(const std::vector<std::pair<int, int>>& outs, int target) {
        for (auto [idx, field] : outs) {
            if (field == 0) prog[static_cast<size_t>(idx)].x = target;
            else prog[static_cast<size_t>(idx)].y = target;
        }
    }

    Frag compile(const Node& n) {
        if (++depth > 1024) throw ParseError{};
        Frag f = compile_inner(n);
        --depth;
        return f;
    }

    Frag compile_inner(const Node& n) {
        switch (n.kind) {
            case Node::kEmpty: {
                Inst in; in.op = Inst::kJmp;
                int pc = emit(in);
                return {pc, {{pc, 0}}};
            }
            case Node::kClass: {
                Inst in; in.op = Inst::kChar; in.cls = n.cls;
                int pc = emit(in);
                return {pc, {{pc, 0}}};
            }
            case Node::kAssert: {
                Inst in; in.op = Inst::kAssert; in.assert_kind = n.assert_kind;
                int pc = emit(in);
                return {pc, {{pc, 0}}};
            }
            case Node::kGroup: {
                Inst s1; s1.op = Inst::kSave; s1.x = 2 * n.group;
                int pc1 = emit(s1);
                Frag body = compile(n.kids[0]);
                prog[static_cast<size_t>(pc1)].y = body.start;
                Inst s2; s2.op = Inst::kSave; s2.x = 2 * n.group + 1;
                int pc2 = emit(s2);
                patch(body.outs, pc2);
                return {pc1, {{pc2, 1}}};
            }
            case Node::kConcat: {
                Frag cur = compile(n.kids[0]);
                int start = cur.start;
                for (size_t k = 1; k < n.kids.size(); ++k) {
                    Frag next = compile(n.kids[k]);
                    patch(cur.outs, next.start);
                    cur = std::move(next);
                }
                return {start, std::move(cur.outs)};
            }
            case Node::kAlt: {
                // Chain of splits in priority order.
                std::vector<Frag> branches;
                for (const Node& kid : n.kids) branches.push_back(compile(kid));
                std::vector<std::pair<int, int>> outs;
                for (auto& b : branches)
                    outs.insert(outs.end(), b.outs.begin(), b.outs.end());
                int start = branches.back().start;
                for (size_t k = branches.size() - 1; k-- > 0;) {
                    Inst in; in.op = Inst::kSplit;
                    in.x = branches[k].start;
                    in.y = start;
                    start = emit(in);
                }
                return {start, std::move(outs)};
            }
            case Node::kAtomic: {
                Inst b; b.op = Inst::kAtomicBegin;
                int pcb = emit(b);
                Frag body = compile(n.kids[0]);
                prog[static_cast<size_t>(pcb)].x = body.start;
                Inst e; e.op = Inst::kAtomicEnd;
                int pce = emit(e);
                patch(body.outs, pce);
                return {pcb, {{pce, 0}}};
            }
            case Node::kRepeat:
                return compile_repeat(n);
            case Node::kBackref: {
                Inst in; in.op = Inst::kBackref; in.x = n.group;
                int pc = emit(in);
                return {pc, {{pc, 1}}};
            }
        }
        throw ParseError{};
    }

    Frag star(const Node& body_node, bool greedy) {
        Inst in; in.op = Inst::kSplit;
        int pc = emit(in);
        Frag body = compile(body_node);
        prog[static_cast<size_t>(pc)].x = greedy ? body.start : -1;
        prog[static_cast<size_t>(pc)].y = greedy ? -1 : body.start;
        patch(body.outs, pc);
        return {pc, {{pc, greedy ? 1 : 0}}};
    }
    Frag quest(const Node& body_node, bool greedy) {
        Inst in; in.op = Inst::kSplit;
        int pc = emit(in);
        Frag body = compile(body_node);
        prog[static_cast<size_t>(pc)].x = greedy ? body.start : -1;
        prog[static_cast<size_t>(pc)].y = greedy ? -1 : body.start;
        std::vector<std::pair<int, int>> outs = body.outs;
        outs.push_back({pc, greedy ? 1 : 0});
        return {pc, std::move(outs)};
    }

    // A repeat body that consumes exactly one character from a
    // class per iteration, optionally through capture/atomic
    // groups ((a), ((a)), (?>a)): the class plus the groups
    // whose capture is that character. Such repeats compile to
    // a single run instruction instead of a split per character.
    bool single_char_body(const Node& n, Bits& cls,
                          std::vector<int>& cap_groups) {
        switch (n.kind) {
            case Node::kClass:
                cls = n.cls;
                return true;
            case Node::kGroup:
                if (!single_char_body(n.kids[0], cls, cap_groups))
                    return false;
                cap_groups.push_back(n.group);
                return true;
            case Node::kAtomic:
                return single_char_body(n.kids[0], cls, cap_groups);
            default:
                return false;
        }
    }

    // Instruction count of a node as expansion would emit it,
    // saturating at kSizeCap. A counted repeat multiplies its
    // body: counting AST nodes instead (one per repeat, however
    // large its bound) let nested counted repeats slip past
    // the counter decision at every level -- a {2} repeat
    // nested 15 deep is a 139-character pattern whose
    // expansion doubles per level, so both engines hit the
    // program cap, rejected the pattern, and the std::regex
    // fallback then threw std::regex_error out of the PyRegex
    // constructor. With
    // the expanded size, the level whose expansion crosses the
    // threshold compiles to a counter pair and the body is
    // emitted once.
    static constexpr size_t kSizeCap = size_t(1) << 20;
    static size_t sat_add(size_t a, size_t b) {
        size_t total = a + b;
        return total > kSizeCap ? kSizeCap : total;
    }
    static size_t sat_mul(size_t a, size_t b) {
        if (a != 0 && b > kSizeCap / a) return kSizeCap;
        return a * b;
    }
    // Copies expansion emits for a repeat: min plain copies
    // plus (max-min) quests, or min copies plus one star copy
    // when unbounded.
    static size_t repeat_copies(const Node& n) {
        if (n.max_rep == 0) return 0;
        if (n.max_rep < 0)
            return static_cast<size_t>(n.min_rep) + 1;
        return static_cast<size_t>(n.max_rep);
    }
    size_t expanded_size(const Node& n) {
        switch (n.kind) {
            case Node::kEmpty:
            case Node::kClass:
            case Node::kAssert:
            case Node::kBackref:
                return 1;
            case Node::kGroup:
            case Node::kAtomic:
                return sat_add(2, expanded_size(n.kids[0]));
            case Node::kConcat: {
                size_t total = 0;
                for (const Node& k : n.kids) {
                    total = sat_add(total, expanded_size(k));
                    if (total >= kSizeCap) break;
                }
                return total;
            }
            case Node::kAlt: {
                size_t total = n.kids.size() - 1;  // splits
                for (const Node& k : n.kids) {
                    total = sat_add(total, expanded_size(k));
                    if (total >= kSizeCap) break;
                }
                return total;
            }
            case Node::kRepeat: {
                // A single-character body is one run
                // instruction on the backtracking VM (and a
                // possessive one likewise), however large the
                // bound; only expansion multiplies.
                Bits cls;
                std::vector<int> cap_groups;
                if (backtrack &&
                    single_char_body(n.kids[0], cls, cap_groups))
                    return 1;
                // A possessive repeat over any other body is a
                // committed-iteration marker pair around one
                // copy of the body, however large the bound:
                // (?:a|ab){2,5000}+ must not be sized as 5000
                // body copies, or an outer repeat would
                // counter-ise (or the program cap reject) a
                // pattern that emits a dozen instructions.
                if (backtrack && n.possessive)
                    return sat_add(2, expanded_size(n.kids[0]));
                size_t copies = repeat_copies(n);
                if (copies == 0) return 1;  // {0}: one jump
                // Each copy is the body plus at most one
                // split (quest/star copies).
                return sat_mul(copies,
                               sat_add(expanded_size(n.kids[0]), 1));
            }
        }
        return kSizeCap;
    }

    // Counted repeat as a counter pair (backtracking VM only):
    // kRepBegin decides body-vs-exit from the thread's repeat
    // frame, kRepEnd loops back. Used when expanding the
    // repeat would exceed the program cap, which previously
    // rejected the pattern in both engines and left it to
    // the std::regex fallback ((ab){50000} recursing over a
    // 100k run on a timed worker).
    Frag compile_repeat_counter(const Node& n) {
        Inst b; b.op = Inst::kRepBegin;
        b.min_rep = n.min_rep;
        b.max_rep = n.max_rep;
        b.greedy = n.greedy;
        b.nullable_body = nullable(n.kids[0]);
        int pcb = emit(b);
        Frag body = compile(n.kids[0]);
        prog[static_cast<size_t>(pcb)].x = body.start;
        Inst e; e.op = Inst::kRepEnd; e.x = pcb;
        int pce = emit(e);
        patch(body.outs, pce);
        // Both the begin (exit choice) and the end (empty
        // iteration exit) jump to whatever follows.
        return {pcb, {{pcb, 1}, {pce, 1}}};
    }

    bool repeat_needs_counter(const Node& n) {
        if (!backtrack) return false;
        // A repeat of a nullable body always counter-ises,
        // however small the bound. Expanded to split/star
        // copies, an empty iteration loops back to the split
        // and the VM explores consuming branches a backtracker
        // never reaches after an empty iteration (it discards
        // the empty iteration and exits the repeat): (?:a*?)+
        // matched "a" where Python matches "", and the
        // epsilon-run guard then killed the exit alternatives
        // of an enclosing atomic group ((?>(?:|a)*) reported
        // no match on "c"). The counter pair's empty-iteration
        // exit at kRepEnd is exactly that guard. (A quest,
        // max 1, cannot loop and stays expanded.)
        if (nullable(n.kids[0]) &&
            (n.max_rep < 0 || n.max_rep > 1))
            return true;
        if (repeat_copies(n) <= 1) return false;
        size_t expanded = expanded_size(n);
        if (expanded > 4096) return true;
        // Many medium repeats can also sum past the program
        // cap ((ab){1000} ten times): counter-ise a repeat
        // whose expansion would push the program near the cap
        // instead of rejecting the whole pattern to the
        // fallback.
        return prog.size() + expanded > 16000;
    }

    Frag compile_repeat(const Node& n) {
        const Node& body = n.kids[0];
        Bits cls;
        std::vector<int> cap_groups;
        bool single_char = single_char_body(body, cls, cap_groups);
        if (n.possessive && single_char) {
            Inst in; in.op = Inst::kPossessiveChar; in.cls = cls;
            in.min_rep = n.min_rep;
            in.max_rep = n.max_rep;
            in.cap_groups = cap_groups;
            int pc = emit(in);
            return {pc, {{pc, 0}}};
        }
        if (!n.possessive && backtrack && single_char) {
            // Plain class repeat on the backtracking VM: one
            // instruction, alternatives compressed into a single
            // stack entry (see run_backtrack). The split-per-
            // character form held one alternative per character
            // until an enclosing atomic group exited -- (?>a+)b
            // over 9M a's measured 662 MiB RSS.
            Inst in; in.op = Inst::kRepeatChar; in.cls = cls;
            in.min_rep = n.min_rep;
            in.max_rep = n.max_rep;
            in.greedy = n.greedy;
            in.cap_groups = cap_groups;
            int pc = emit(in);
            return {pc, {{pc, 0}}};
        }
        if (n.possessive) {
            // Possessive repeat over a group/alternation: a
            // committed-iteration marker pair, not an atomic
            // group around the plain repeat. The atomic form
            // still backtracks inside the repeat to reach the
            // minimum count or a longer overall match, so
            // (?:a|ab){2,}+ matched "aba" where Python (each
            // iteration committed to its first body match:
            // "a", then the second iteration fails at "b" with
            // the count below the minimum) reports no match.
            Inst b; b.op = Inst::kPossBegin;
            b.min_rep = n.min_rep;
            b.max_rep = n.max_rep;
            b.nullable_body = nullable(body);
            int pcb = emit(b);
            Frag inner = compile(body);
            prog[static_cast<size_t>(pcb)].x = inner.start;
            Inst e; e.op = Inst::kPossEnd; e.x = pcb;
            int pce = emit(e);
            patch(inner.outs, pce);
            // Both the begin (iteration-failure exit) and the
            // end (count/empty-iteration exit) jump to
            // whatever follows the repeat.
            return {pcb, {{pcb, 1}, {pce, 1}}};
        }
        if (repeat_needs_counter(n)) return compile_repeat_counter(n);
        if (!backtrack) {
            // The Pike VM has no counter pair, so a counted
            // repeat expands to one body copy per count and
            // every copy is a live thread per character.
            // Budget the total expansion from outermost
            // repeats (nested repeats are already inside the
            // outer repeat's expanded_size) at the old
            // program cap's neighbourhood: past it, reject
            // here so PyRegex falls to the backtracking VM,
            // which counter-ises these repeats, instead of
            // admitting a program whose match cannot finish
            // inside its deadline. Wide alternations (the
            // PeerTube host list) expand nothing and are
            // bounded only by the emit() program cap.
            if (repeat_depth == 0) {
                repeat_expanded =
                    sat_add(repeat_expanded, expanded_size(n));
                if (repeat_expanded > 16000) throw ParseError{};
            }
            ++repeat_depth;
            Frag f = compile_repeat_plain(n);
            --repeat_depth;
            return f;
        }
        return compile_repeat_plain(n);
    }

    Frag compile_repeat_plain(const Node& n) {
        const Node& body = n.kids[0];
        if (n.max_rep == 0) {  // {0} / {0,0}
            Inst in; in.op = Inst::kJmp;
            int pc = emit(in);
            return {pc, {{pc, 0}}};
        }
        std::optional<Frag> cur;
        int start = -1;
        auto append = [&](Frag f) {
            if (!cur) {
                start = f.start;
                cur = std::move(f);
            } else {
                patch(cur->outs, f.start);
                cur->outs = std::move(f.outs);
            }
        };
        for (int k = 0; k < n.min_rep; ++k) append(compile(body));
        if (n.max_rep < 0) {
            if (n.min_rep == 0) {
                append(star(body, n.greedy));
            } else {
                // body{min,} == body{min-1} body+ ; the copies
                // above already cover min, so append body* --
                // capture semantics match backtracking (the star
                // iterations are the extra ones).
                append(star(body, n.greedy));
            }
        } else {
            for (int k = n.min_rep; k < n.max_rep; ++k)
                append(quest(body, n.greedy));
        }
        if (!cur) {  // min=0,max=0 handled above; defensive
            Inst in; in.op = Inst::kJmp;
            int pc = emit(in);
            return {pc, {{pc, 0}}};
        }
        return {start, std::move(cur->outs)};
    }
};

}  // namespace

namespace {
std::optional<LinearRegex> compile_impl(const std::string& pattern,
                                        bool icase, bool backtrack) {
    using Inst = LinearRegex::Inst;
    try {
        Parser parser(pattern, icase);
        parser.allow_backtrack = backtrack;
        Node ast = parser.parse_alt();
        if (!parser.eof()) throw ParseError{};  // stray ')'
        Compiler compiler;
        compiler.backtrack = backtrack;
        Inst save0; save0.op = Inst::kSave; save0.x = 0;
        int pc0 = compiler.emit(save0);
        Compiler::Frag body = compiler.compile(ast);
        compiler.prog[static_cast<size_t>(pc0)].y = body.start;
        Inst save1; save1.op = Inst::kSave; save1.x = 1;
        int pc1 = compiler.emit(save1);
        compiler.patch(body.outs, pc1);
        Inst match; match.op = Inst::kMatch;
        int pcm = compiler.emit(match);
        compiler.prog[static_cast<size_t>(pc1)].y = pcm;
        LinearRegex re;
        re.prog_ = std::move(compiler.prog);
        re.groups_ = static_cast<size_t>(parser.groups);
        re.backtrack_ = backtrack;
        re.icase_ = icase;
        // Prefilter analysis: epsilon-reachable instructions from
        // the start. Track reachability with and without passing
        // a ^ assert.
        {
            std::vector<char> seen_any(re.prog_.size(), 0);
            std::vector<char> seen_no_bol(re.prog_.size(), 0);
            std::vector<std::pair<int, bool>> stack{{0, false}};
            bool any_no_bol = false;
            while (!stack.empty()) {
                auto [pc, via_bol] = stack.back();
                stack.pop_back();
                if (pc < 0) continue;
                char& seen = via_bol ? seen_any[static_cast<size_t>(pc)]
                                     : seen_no_bol[static_cast<size_t>(pc)];
                if (seen) continue;
                seen = 1;
                const Inst& in = re.prog_[static_cast<size_t>(pc)];
                switch (in.op) {
                    case Inst::kChar:
                        re.first_bits_ |= in.cls;
                        if (!via_bol) any_no_bol = true;
                        break;
                    case Inst::kPossessiveChar:
                    case Inst::kRepeatChar:
                        if (in.min_rep > 0) {
                            re.first_bits_ |= in.cls;
                            if (!via_bol) any_no_bol = true;
                        } else {
                            // May match empty: what follows is also
                            // epsilon-reachable.
                            re.empty_possible_ = true;
                            stack.emplace_back(in.x, via_bol);
                        }
                        break;
                    case Inst::kMatch:
                        re.empty_possible_ = true;
                        if (!via_bol) any_no_bol = true;
                        break;
                    case Inst::kJmp:
                    case Inst::kAtomicBegin:
                    case Inst::kAtomicEnd:
                        stack.emplace_back(in.x, via_bol);
                        break;
                    case Inst::kSplit:
                        stack.emplace_back(in.x, via_bol);
                        stack.emplace_back(in.y, via_bol);
                        break;
                    case Inst::kSave:
                        stack.emplace_back(in.y, via_bol);
                        break;
                    case Inst::kAssert:
                        stack.emplace_back(in.x,
                                           via_bol || in.assert_kind == 0);
                        break;
                    case Inst::kRepBegin:
                        // Body is reachable; the exit is too
                        // when the repeat may run zero times.
                        stack.emplace_back(in.x, via_bol);
                        if (in.min_rep == 0 || in.nullable_body)
                            stack.emplace_back(in.y, via_bol);
                        break;
                    case Inst::kRepEnd:
                    case Inst::kPossEnd:
                        stack.emplace_back(in.y, via_bol);
                        break;
                    case Inst::kPossBegin:
                        // Body is reachable; the exit is too
                        // when the repeat may run zero times or
                        // an empty iteration exits it at once.
                        stack.emplace_back(in.x, via_bol);
                        if (in.min_rep == 0 || in.nullable_body)
                            stack.emplace_back(in.y, via_bol);
                        break;
                    case Inst::kBackref:
                        // First byte depends on the capture (and an
                        // unmatched group matches empty): no
                        // prefiltering, and the match may be empty.
                        re.first_unknown_ = true;
                        re.empty_possible_ = true;
                        if (!via_bol) any_no_bol = true;
                        stack.emplace_back(in.y, via_bol);
                        break;
                }
            }
            re.anchored_start_ = !any_no_bol;
        }
        return re;
    } catch (const ParseError&) {
        return std::nullopt;
    }
}
}  // namespace

std::optional<LinearRegex> LinearRegex::compile(const std::string& pattern,
                                                bool icase) {
    return compile_impl(pattern, icase, false);
}

std::optional<LinearRegex> LinearRegex::compile_backtracking(
    const std::string& pattern, bool icase) {
    return compile_impl(pattern, icase, true);
}

namespace {

// Capture slots with intrusive (non-atomic) refcounting and a
// per-run free-list pool: the VM copies capture sets on every
// branch, and shared_ptr + vector allocation per copy dominated
// the runtime (measured ~3-5x slower than std::regex before).
struct CapsObj {
    int ref = 1;
    long slots[1];
};
// Raised when a run's capture-slot pool would grow past
// LinearRegex::kCapsMemoryLimit; both VMs catch it and fail
// closed with no match, like a step-budget exhaustion.
struct CapsMemoryExceeded {};

struct CapsPool {
    size_t nslots;
    size_t allocated = 0;  // bytes of slot sets ever malloc'd
    std::vector<CapsObj*> free_list;
    explicit CapsPool(size_t n) : nslots(n) {}
    ~CapsPool() {
        for (CapsObj* p : free_list) std::free(p);
    }
    CapsObj* acquire() {
        if (!free_list.empty()) {
            CapsObj* p = free_list.back();
            free_list.pop_back();
            p->ref = 1;
            return p;
        }
        size_t bytes = sizeof(CapsObj) + (nslots - 1) * sizeof(long);
        if (allocated + bytes > LinearRegex::kCapsMemoryLimit)
            throw CapsMemoryExceeded{};
        allocated += bytes;
        void* mem = std::malloc(bytes);
        return new (mem) CapsObj();
    }
    void release(CapsObj* p) {
        if (--p->ref == 0) free_list.push_back(p);
    }
};
struct Caps {
    CapsObj* p = nullptr;
    CapsPool* pool = nullptr;
    Caps() = default;
    Caps(CapsObj* obj, CapsPool* pl) : p(obj), pool(pl) {}
    Caps(const Caps& o) : p(o.p), pool(o.pool) {
        if (p) ++p->ref;
    }
    Caps(Caps&& o) noexcept : p(o.p), pool(o.pool) { o.p = nullptr; }
    Caps& operator=(const Caps& o) {
        if (this != &o) {
            if (p) pool->release(p);
            p = o.p;
            pool = o.pool;
            if (p) ++p->ref;
        }
        return *this;
    }
    Caps& operator=(Caps&& o) noexcept {
        if (this != &o) {
            if (p) pool->release(p);
            p = o.p;
            pool = o.pool;
            o.p = nullptr;
        }
        return *this;
    }
    ~Caps() {
        if (p) pool->release(p);
    }
};

struct Thread {
    int pc;
    Caps caps;
};

bool assert_ok(int kind, const std::string& text, size_t pos) {
    switch (kind) {
        case 0: return pos == 0;
        case 1: return pos == text.size();
        case 2: case 3: {
            bool before = pos > 0 && is_word_byte(static_cast<unsigned char>(text[pos - 1]));
            bool after = pos < text.size() && is_word_byte(static_cast<unsigned char>(text[pos]));
            return kind == 2 ? (before != after) : (before == after);
        }
    }
    return false;
}

}  // namespace

namespace {

// Fill a RegexMatch from capture slots: one shared copy of
// the whole match, every group a span into it (see
// RegexSubMatch). Groups are inside the whole match for
// every construct these engines accept; a group outside it
// (defensive) gets its own copy rather than a dangling span.
void build_match(RegexMatch& m, const std::string& text,
                 const long* caps, size_t groups) {
    m.groups.assign(groups + 1, RegexSubMatch{});
    long a0 = caps[0], b0 = caps[1];
    std::shared_ptr<const std::string> owner;
    if (a0 >= 0 && b0 >= a0)
        owner = std::make_shared<const std::string>(
            text.substr(static_cast<size_t>(a0),
                        static_cast<size_t>(b0 - a0)));
    for (size_t g = 0; g <= groups; ++g) {
        long a = caps[2 * g], b = caps[2 * g + 1];
        if (a < 0 || b < a) continue;
        m.groups[g].matched = true;
        if (owner && a >= a0 && b <= b0) {
            m.groups[g].owner = owner;
            m.groups[g].text = std::string_view(
                owner->data() + (a - a0), static_cast<size_t>(b - a));
        } else {
            auto own = std::make_shared<const std::string>(
                text.substr(static_cast<size_t>(a),
                            static_cast<size_t>(b - a)));
            m.groups[g].text = *own;
            m.groups[g].owner = std::move(own);
        }
    }
    m.pos = a0;
}

}  // namespace

bool LinearRegex::run(const std::string& text, size_t start,
                      Mode mode, RegexMatch& m, size_t* budget,
                      const Deadline* deadline,
                      bool forbid_empty_at_start) const {
    const bool anchored_full = mode == kFull;
    const bool anchored = mode != kSearch;
    const size_t n = text.size();
    if (start > n) return false;
    const size_t nslots = 2 * (groups_ + 1);
    // Shared loop budget, charged for the work actually done:
    // every live thread examined at a position, every
    // epsilon-closure visit, every capture-slot copy, every
    // byte the prefilter skips, and the match copy below.
    // Charging one step per scanned position instead under-
    // counted a wide alternation by its thread count: 200
    // branches over a 20k text ran a findall loop for ~20 s
    // with most of the allowance still unspent. A single call
    // without a shared allowance gets the same-sized budget
    // of its own (step_budget, as the backtracking VM always
    // had): unbudgeted, 1000 capture branches over a 2000-byte
    // text burned seconds copying capture slots at every
    // position, and 4500 branches over one byte held hundreds
    // of MiB of slot sets. The pool's own byte cap
    // (kCapsMemoryLimit) bounds the live copies between step
    // checks. The allowance scales with the program size
    // (see pike_step_budget): the shared loop budget's flat
    // 16 steps/byte is a loop total, not a per-search cost a
    // wide program can meet.
    const size_t step_limit =
        budget ? *budget : pike_step_budget(n, prog_.size());
    // A single unbudgeted call also gets a wall-clock bound:
    // the step allowance alone reaches 1<<30 for a wide
    // program over a short text, and a non-capture wide
    // alternation charges inside its per-byte allowance, so
    // it spent the whole allowance (measured 11.46 s) with
    // no deadline anywhere. Shared-budget loops keep their
    // own deadline; this only covers calls with neither.
    Deadline own_deadline;
    if (!budget && !deadline && large_program_work(n)) {
        // Only large-program/long-text work gets the
        // wall-clock bound: a narrow pattern walking a long
        // input is legitimate linear work (a possessive
        // search over 9 MB needs many seconds under a
        // sanitizer) and its step budget already binds it.
        // The bound grows with the text but is capped at
        // 8 s total: padding the text used to stretch it
        // to 14-17 s.
        own_deadline = std::chrono::steady_clock::now() +
                       std::chrono::seconds(4) +
                       std::chrono::milliseconds(
                           std::min<size_t>(n / 2000, 4000));
        deadline = &own_deadline;
    }
    size_t steps = 0;
    size_t deadline_checked_at = 0;
    auto finish = [&](bool result) {
        if (budget) *budget = steps >= *budget ? 0 : *budget - steps;
        return result;
    };

    CapsPool pool(nslots);
    std::vector<Thread> clist, nlist;
    std::vector<std::pair<int, Caps>> stack;
    std::vector<int> seen(prog_.size(), 0);
    int generation = 0;

    // Epsilon closure: add pc and everything reachable without
    // consuming input, in priority order. Iterative DFS; the
    // explicit stack is bounded by the program size, never by
    // the input length.
    auto add_thread = [&](std::vector<Thread>& list, int pc, size_t pos,
                          Caps caps) {
        stack.clear();
        stack.emplace_back(pc, std::move(caps));
        while (!stack.empty()) {
            // One closure can copy capture slots per branch
            // (thousands of groups behind an alternation), so
            // the budget is checked inside it, not only
            // between positions. The caller sees steps past
            // the limit and reports no match. The deadline is
            // checked here too: one closure over thousands of
            // branches is the bulk of a position's work, so
            // checking only between positions let a single
            // closure run far past a loop's deadline.
            if (steps > step_limit) return;
            if (deadline &&
                steps - deadline_checked_at >= 0x10000) {
                deadline_checked_at = steps;
                if (std::chrono::steady_clock::now() >= *deadline) {
                    steps = step_limit + 1;
                    return;
                }
            }
            auto [cur_pc, cur_caps] = std::move(stack.back());
            stack.pop_back();
            if (cur_pc < 0 || seen[static_cast<size_t>(cur_pc)] == generation)
                continue;
            ++steps;  // epsilon-closure visit
            seen[static_cast<size_t>(cur_pc)] = generation;
            const Inst& in = prog_[static_cast<size_t>(cur_pc)];
            switch (in.op) {
                case Inst::kJmp:
                case Inst::kAtomicBegin:  // backtracking VM only
                case Inst::kAtomicEnd:    // backtracking VM only
                    stack.emplace_back(in.x, std::move(cur_caps));
                    break;
                case Inst::kSplit:
                    stack.emplace_back(in.y, cur_caps);
                    stack.emplace_back(in.x, std::move(cur_caps));
                    break;
                case Inst::kSave: {
                    if (cur_caps.p->ref == 1) {
                        // Sole owner: mutate in place, no copy.
                        cur_caps.p->slots[static_cast<size_t>(in.x)] =
                            static_cast<long>(pos);
                        stack.emplace_back(in.y, std::move(cur_caps));
                    } else {
                        // The slot copy is real work per
                        // branch; charge it so a many-group
                        // pattern cannot multiply the budget
                        // by the group count.
                        steps += nslots;
                        Caps next(pool.acquire(), &pool);
                        std::memcpy(next.p->slots, cur_caps.p->slots,
                                    nslots * sizeof(long));
                        next.p->slots[static_cast<size_t>(in.x)] =
                            static_cast<long>(pos);
                        stack.emplace_back(in.y, std::move(next));
                    }
                    break;
                }
                case Inst::kAssert:
                    if (assert_ok(in.assert_kind, text, pos))
                        stack.emplace_back(in.x, std::move(cur_caps));
                    break;
                case Inst::kChar:
                case Inst::kMatch:
                case Inst::kPossessiveChar:  // backtracking VM only
                case Inst::kRepeatChar:      // backtracking VM only
                case Inst::kRepBegin:        // backtracking VM only
                case Inst::kRepEnd:          // backtracking VM only
                case Inst::kPossBegin:       // backtracking VM only
                case Inst::kPossEnd:         // backtracking VM only
                case Inst::kBackref:  // backtracking VM only
                    list.push_back({cur_pc, std::move(cur_caps)});
                    break;
            }
        }
    };

    Caps matched_caps;
    bool have_match = false;
    // Budget/deadline exhaustion mid-scan fails closed with
    // no match, even when a match was already recorded: the
    // recorded match is only final once every higher-priority
    // thread has died, and exhaustion by definition happens
    // while they are still alive and could still extend or
    // replace it ((?:a+b|a) over a long run of a's recorded
    // "a" long before the a+b branch could win). Returning
    // the provisional match handed callers a wrong span and
    // wrong captures; a loop that already collected matches
    // keeps those, it just stops here.
    auto give_up = [&]() { return finish(false); };
    ++generation;
    for (size_t pos = start;; ++pos) {
        // The position itself, plus a share of the
        // prog-sized seen/thread bookkeeping every position
        // touches: charging 1 let a ~10k program over 200k
        // text run ~22 s inside its allowance.
        steps += 1 + prog_.size() / 64;
        if (steps > step_limit) return give_up();
        if (deadline && steps - deadline_checked_at >= 0x10000) {
            deadline_checked_at = steps;
            if (std::chrono::steady_clock::now() >= *deadline)
                return give_up();
        }
        if (!have_match && (!anchored || pos == start)) {
            bool inject = true;
            if (!anchored && pos > start) {
                if (anchored_start_) inject = false;
                else if (!empty_possible_ &&
                         (pos >= n || !first_bits_.test(
                                           static_cast<unsigned char>(
                                               text[pos]))))
                    inject = false;
            }
            if (inject) {
                steps += nslots;  // capture-slot initialisation
                Caps caps(pool.acquire(), &pool);
                for (size_t s = 0; s < nslots; ++s) caps.p->slots[s] = -1;
                add_thread(clist, 0, pos, std::move(caps));
            }
        }
        ++generation;
        nlist.clear();
        // Every live thread is examined at this position; a
        // wide alternation keeps hundreds alive per byte.
        steps += clist.size();
        if (steps > step_limit) return give_up();
        for (const Thread& t : clist) {
            const Inst& in = prog_[static_cast<size_t>(t.pc)];
            if (in.op == Inst::kMatch) {
                if (forbid_empty_at_start && pos == start &&
                    t.caps.p->slots[0] == static_cast<long>(start)) {
                    // Empty match at the forbidden offset: do
                    // not record it and do not cut the lower-
                    // priority threads, which may still match
                    // non-empty starting here (|a after an
                    // empty match). This thread dies.
                    continue;
                }
                if (!anchored_full || pos == n) {
                    matched_caps = t.caps;
                    have_match = true;
                    break;  // lower-priority threads are cut
                }
                continue;  // fullmatch: this thread dies, others live
            }
            if (pos < n &&
                in.cls.test(static_cast<unsigned char>(text[pos])))
                add_thread(nlist, in.x, pos + 1, t.caps);
        }
        if (steps > step_limit) return give_up();
        if (pos == n) break;
        clist.swap(nlist);
        if (clist.empty() && (have_match || anchored)) break;
        // Unanchored search with no live threads and no match yet
        // keeps injecting at the next position. When the
        // prefilter skips injection and nothing is live, jump
        // straight to the next candidate byte.
        if (clist.empty() && !have_match && !anchored &&
            !empty_possible_ && !anchored_start_) {
            // Chunked so the deadline/budget checks at the top
            // of the loop run at least every 64 KiB skipped:
            // one unbounded skip over a webpage-sized text
            // with no candidate byte ran far past both.
            size_t next = pos + 1;
            size_t chunk_end = std::min(n, pos + 1 + 0x10000);
            while (next < chunk_end &&
                   !first_bits_.test(static_cast<unsigned char>(text[next])))
                ++next;
            steps += next - (pos + 1);  // bytes the prefilter scanned
            if (steps > step_limit) return give_up();
            if (next >= n) break;
            pos = next - 1;  // loop increments to next
        }
    }

    clist.clear();
    nlist.clear();
    stack.clear();
    if (!have_match) return finish(false);
    const long* caps = matched_caps.p->slots;
    {
        // The shared match copy and the per-group span table
        // are real work per match; charge both so a loop
        // copying a webpage-sized match (or materialising
        // hundreds of groups) per iteration cannot multiply
        // past the allowance. Callers that copy every group
        // out (findall) charge those copies themselves.
        steps += static_cast<size_t>(caps[1] - caps[0]) + groups_ + 1;
        if (steps > step_limit) return finish(false);
    }
    build_match(m, text, caps, groups_);
    return finish(true);
}

// Explicit-stack backtracking VM for the patterns the Pike VM
// cannot run (backreferences, nullable repeats). Leftmost-first
// semantics like std::regex, but the thread stack lives on the
// heap (no recursion per consumed character) and a hard step
// budget bounds the total work: nested quantifiers that would
// backtrack exponentially exhaust the budget and report no
// match instead of hanging. The budget is shared across all
// start positions of one search, so a long text cannot multiply
// the work either.
bool LinearRegex::run_backtrack(const std::string& text, size_t start,
                                Mode mode, RegexMatch& m,
                                size_t* budget,
                                const Deadline* deadline,
                                bool forbid_empty_at_start) const {
    const size_t n = text.size();
    if (start > n) return false;
    // Shared allowance (subn) or this call's own budget, sized
    // to the input (see step_budget). Steps used are deducted
    // from a shared allowance on every exit path.
    const size_t step_limit = budget ? *budget : step_budget(n);
    Deadline own_deadline;
    if (!budget && !deadline && large_program_work(n)) {
        // Only large-program/long-text work gets the
        // wall-clock bound: a narrow pattern walking a long
        // input is legitimate linear work (a possessive
        // search over 9 MB needs many seconds under a
        // sanitizer) and its step budget already binds it.
        // The bound grows with the text but is capped at
        // 8 s total: padding the text used to stretch it
        // to 14-17 s.
        own_deadline = std::chrono::steady_clock::now() +
                       std::chrono::seconds(4) +
                       std::chrono::milliseconds(
                           std::min<size_t>(n / 2000, 4000));
        deadline = &own_deadline;
    }
    size_t steps = 0;
    size_t deadline_checked_at = 0;
    auto finish = [&](bool result) {
        if (budget) *budget = steps >= *budget ? 0 : *budget - steps;
        return result;
    };
    const size_t nslots = 2 * (groups_ + 1);
    // A path that traverses more epsilon instructions than this
    // without consuming input is looping through a nullable
    // repeat; kill that path and backtrack. Repeats of a
    // nullable body counter-ise (or run as possessive markers)
    // and exit on an empty iteration, so this is now only a
    // safety net for epsilon cycles no repeat guard covers,
    // not the empty-iteration semantics itself: relying on it
    // for that killed the exit alternatives of an enclosing
    // atomic group, whose epsilon counts had grown with every
    // empty loop iteration ((?>(?:|a)*) found no match).
    const int max_epsilon_run = static_cast<int>(prog_.size()) * 4 + 16;
    // Deadline check for the bulk scans below (backreference
    // comparison, class-run scans, alternative truncation):
    // they charge their bytes to the step budget, but one scan
    // over a webpage-sized run otherwise runs far past a
    // loop's deadline before the next per-step check.
    auto deadline_passed = [&] {
        return deadline &&
               std::chrono::steady_clock::now() >= *deadline;
    };

    // One active counter repeat (kRepBegin/kRepEnd) on a
    // thread: iterations completed and where the current
    // iteration started (empty-iteration guard).
    struct RepFrame {
        int begin_pc;
        int count;
        size_t iter_start;
    };
    struct BThread {
        // pc -2: atomic marker; -3: kRepeatChar alternative;
        // -4: possessive-iteration marker (the iteration above
        // it failed: exit the repeat when the completed count
        // reaches the minimum, else fail the path).
        int pc;
        int epsilon_run;
        size_t pos;  // -3: run start; -4: iteration start
        Caps caps;   // -4: captures from before the iteration
        int rep_pc = -1;    // -3/-4: the repeat instruction
        size_t rep_len = 0;  // -3: next run length to try;
                             // -4: iterations completed
        // Counter repeats in flight, shared between branch
        // threads (copied only when a repeat begins/ends, so
        // a split inside a repeat does not allocate per
        // alternative).
        std::shared_ptr<const std::vector<RepFrame>> reps;
    };
    CapsPool pool(nslots);
    std::vector<BThread> stack;
    // Fail closed past the stack cap (see kBacktrackStackLimit):
    // abort the whole search with no match rather than letting
    // retained alternatives grow with the input.
    struct StackLimitExceeded {};
    auto push = [&](BThread t) {
        if (stack.size() >= kBacktrackStackLimit)
            throw StackLimitExceeded{};
        stack.push_back(std::move(t));
    };
    // Capture set for a single-char repeat of length len starting
    // at pos: each wrapping group captured the last character.
    // len==0 keeps the incoming captures (the repeat never ran).
    // Returns false when the slot copy exhausts the step budget.
    auto repeat_caps = [&](const LinearRegex::Inst& in, size_t pos,
                           size_t len, Caps caps, Caps& out) {
        if (len == 0 || in.cap_groups.empty()) {
            out = std::move(caps);
            return true;
        }
        if (caps.p->ref == 1) {
            out = std::move(caps);
        } else {
            steps += nslots;
            if (steps > step_limit) return false;
            Caps next(pool.acquire(), &pool);
            std::memcpy(next.p->slots, caps.p->slots,
                        nslots * sizeof(long));
            out = std::move(next);
        }
        for (int g : in.cap_groups) {
            out.p->slots[2 * static_cast<size_t>(g)] =
                static_cast<long>(pos + len - 1);
            out.p->slots[2 * static_cast<size_t>(g) + 1] =
                static_cast<long>(pos + len);
        }
        return true;
    };

    // Start positions to try, leftmost first.
    size_t first = start;
    size_t last = mode == kSearch ? n : start;
    if (mode == kSearch && anchored_start_) {
        if (start > 0) return finish(false);  // ^ can only match at 0
        last = 0;
    }
    try {
    for (size_t attempt = first; attempt <= last; ++attempt) {
        if (++steps > step_limit) return finish(false);
        if (mode == kSearch && attempt > first && !empty_possible_ &&
            !first_unknown_ &&
            (attempt >= n ||
             !first_bits_.test(static_cast<unsigned char>(text[attempt]))))
            continue;
        stack.clear();
        steps += nslots;  // capture-slot initialisation
        if (steps > step_limit) return finish(false);
        Caps caps(pool.acquire(), &pool);
        for (size_t i = 0; i < nslots; ++i) caps.p->slots[i] = -1;
        push({0, 0, attempt, std::move(caps)});
        while (!stack.empty()) {
            if (++steps > step_limit) return finish(false);
            if (deadline && steps - deadline_checked_at >= 0x10000) {
                deadline_checked_at = steps;
                if (std::chrono::steady_clock::now() >= *deadline)
                    return finish(false);
            }
            BThread t = std::move(stack.back());
            stack.pop_back();
            if (t.pc == -3) {
                // Compressed kRepeatChar alternative: try the
                // next run length (one shorter when greedy, one
                // longer when lazy), keeping a single stack entry
                // for all remaining lengths. t.caps is the
                // capture set from before the repeat.
                const Inst& rin = prog_[static_cast<size_t>(t.rep_pc)];
                size_t len = t.rep_len;
                if (!rin.greedy) {
                    // The extra character must be in the class;
                    // if it is not, no longer length can match.
                    if (t.pos + len > n ||
                        !rin.cls.test(static_cast<unsigned char>(
                            text[t.pos + len - 1])))
                        continue;
                }
                size_t cap = rin.max_rep < 0
                                 ? n - t.pos
                                 : std::min(static_cast<size_t>(
                                                rin.max_rep),
                                            n - t.pos);
                bool more = rin.greedy
                                ? len > static_cast<size_t>(rin.min_rep)
                                : len < cap;
                if (more) {
                    BThread alt = t;
                    alt.rep_len = rin.greedy ? len - 1 : len + 1;
                    push(std::move(alt));
                }
                if (len == 0 && t.epsilon_run >= max_epsilon_run)
                    continue;
                Caps out;
                if (!repeat_caps(rin, t.pos, len, std::move(t.caps),
                                 out))
                    return finish(false);
                push({rin.x, len ? 0 : t.epsilon_run + 1,
                      t.pos + len, std::move(out), -1, 0,
                      std::move(t.reps)});
                continue;
            }
            if (t.pc == -4) {
                // A possessive iteration failed outright (every
                // alternative the body pushed has been tried).
                // The iterations before it are committed, so
                // the only question is the minimum count: exit
                // the repeat with the captures from before the
                // failed iteration, or fail this path and let
                // alternatives from before the repeat run.
                const Inst& bin = prog_[static_cast<size_t>(t.rep_pc)];
                if (t.rep_len >= static_cast<size_t>(bin.min_rep))
                    push({bin.y, 0, t.pos, std::move(t.caps), -1, 0,
                          std::move(t.reps)});
                continue;
            }
            if (t.pc < 0) continue;  // atomic marker, body failed
            const Inst& in = prog_[static_cast<size_t>(t.pc)];
            switch (in.op) {
                case Inst::kChar:
                    if (t.pos < n &&
                        in.cls.test(static_cast<unsigned char>(text[t.pos])))
                        push(
                            {in.x, 0, t.pos + 1, std::move(t.caps), -1, 0,
                             std::move(t.reps)});
                    break;
                case Inst::kSplit:
                    if (t.epsilon_run >= max_epsilon_run) break;
                    push(
                        {in.y, t.epsilon_run + 1, t.pos, t.caps, -1, 0,
                         t.reps});
                    push({in.x, t.epsilon_run + 1, t.pos, std::move(t.caps), -1, 0,
                             std::move(t.reps)});
                    break;
                case Inst::kJmp:
                    if (t.epsilon_run < max_epsilon_run)
                        push({in.x, t.epsilon_run + 1, t.pos, std::move(t.caps), -1, 0,
                             std::move(t.reps)});
                    break;
                case Inst::kSave: {
                    if (t.epsilon_run >= max_epsilon_run) break;
                    if (t.caps.p->ref == 1) {
                        t.caps.p->slots[static_cast<size_t>(in.x)] =
                            static_cast<long>(t.pos);
                        push({in.y, t.epsilon_run + 1, t.pos, std::move(t.caps), -1, 0,
                             std::move(t.reps)});
                    } else {
                        // The slot copy is real work per branch;
                        // charge it so a many-group pattern cannot
                        // multiply the budget by the group count.
                        steps += nslots;
                        if (steps > step_limit) return finish(false);
                        Caps next(pool.acquire(), &pool);
                        std::memcpy(next.p->slots, t.caps.p->slots,
                                    nslots * sizeof(long));
                        next.p->slots[static_cast<size_t>(in.x)] =
                            static_cast<long>(t.pos);
                        push({in.y, t.epsilon_run + 1, t.pos, std::move(next),
                              -1, 0, std::move(t.reps)});
                    }
                    break;
                }
                case Inst::kAssert:
                    if (t.epsilon_run < max_epsilon_run &&
                        assert_ok(in.assert_kind, text, t.pos))
                        push({in.x, t.epsilon_run + 1, t.pos, std::move(t.caps), -1, 0,
                             std::move(t.reps)});
                    break;
                case Inst::kBackref: {
                    size_t g = static_cast<size_t>(in.x);
                    long a = g <= groups_ ? t.caps.p->slots[2 * g] : -1;
                    long b = g <= groups_ ? t.caps.p->slots[2 * g + 1] : -1;
                    if (a < 0 || b < a) {
                        // Unmatched group: matches empty
                        // (ECMAScript, as the old fallback did).
                        if (t.epsilon_run < max_epsilon_run)
                            push({in.y, t.epsilon_run + 1, t.pos, std::move(t.caps), -1, 0,
                             std::move(t.reps)});
                        break;
                    }
                    size_t len = static_cast<size_t>(b - a);
                    if (t.pos + len > n) break;
                    bool eq = true;
                    size_t compared = 0;
                    for (size_t k = 0; k < len; ++k) {
                        ++compared;
                        if ((compared & 0xFFFF) == 0 &&
                            deadline_passed())
                            return finish(false);
                        unsigned char want = static_cast<unsigned char>(
                            text[static_cast<size_t>(a) + k]);
                        unsigned char got =
                            static_cast<unsigned char>(text[t.pos + k]);
                        if (icase_) {
                            if (want >= 'A' && want <= 'Z') want += 32;
                            if (got >= 'A' && got <= 'Z') got += 32;
                        }
                        if (want != got) { eq = false; break; }
                    }
                    // Charge every compared byte to the step
                    // budget. Uncharged, ^(a+)\1b over a run of
                    // a's compares O(n^2) bytes inside O(n) VM
                    // steps (measured 31 ms at 10k, 1245 ms at
                    // 80k) and the budget never fires.
                    steps += compared;
                    if (steps > step_limit) return finish(false);
                    if (eq)
                        push({in.y, len ? 0 : t.epsilon_run + 1, t.pos + len,
                              std::move(t.caps), -1, 0,
                              std::move(t.reps)});
                    break;
                }
                case Inst::kPossessiveChar: {
                    // Maximal run, single successor thread: no
                    // backtracking into the run (possessive
                    // semantics). The scan is charged to the
                    // budget like a backreference comparison.
                    size_t limit = in.max_rep < 0
                                       ? n - t.pos
                                       : std::min(static_cast<size_t>(
                                                      in.max_rep),
                                                  n - t.pos);
                    size_t run = 0;
                    while (run < limit &&
                           in.cls.test(static_cast<unsigned char>(
                               text[t.pos + run]))) {
                        ++run;
                        if ((run & 0xFFFF) == 0 && deadline_passed())
                            return finish(false);
                    }
                    steps += run;
                    if (steps > step_limit) return finish(false);
                    if (run >= static_cast<size_t>(in.min_rep)) {
                        Caps out;
                        if (!repeat_caps(in, t.pos, run,
                                         std::move(t.caps), out))
                            return finish(false);
                        push({in.x, run ? 0 : t.epsilon_run + 1,
                              t.pos + run, std::move(out), -1, 0,
                              std::move(t.reps)});
                    }
                    break;
                }
                case Inst::kRepeatChar: {
                    // Plain repeat over one character class:
                    // scan the run once and push ONE compressed
                    // alternative for every other length, instead
                    // of one split alternative per character
                    // (which an enclosing atomic group retained
                    // until it exited: (?>a+)b over 9M a's held
                    // 9M stack entries, 662 MiB RSS). The scan is
                    // charged to the budget.
                    size_t cap = in.max_rep < 0
                                     ? n - t.pos
                                     : std::min(static_cast<size_t>(
                                                    in.max_rep),
                                                n - t.pos);
                    size_t len;
                    if (in.greedy) {
                        len = 0;
                        while (len < cap &&
                               in.cls.test(static_cast<unsigned char>(
                                   text[t.pos + len]))) {
                            ++len;
                            if ((len & 0xFFFF) == 0 &&
                                deadline_passed())
                                return finish(false);
                        }
                        steps += len;
                        if (steps > step_limit) return finish(false);
                        if (len < static_cast<size_t>(in.min_rep))
                            break;
                    } else {
                        len = static_cast<size_t>(in.min_rep);
                        if (len > cap) break;
                        size_t k = 0;
                        while (k < len &&
                               in.cls.test(static_cast<unsigned char>(
                                   text[t.pos + k]))) {
                            ++k;
                            if ((k & 0xFFFF) == 0 &&
                                deadline_passed())
                                return finish(false);
                        }
                        steps += k;
                        if (steps > step_limit) return finish(false);
                        if (k < len) break;
                    }
                    bool more = in.greedy
                                    ? len > static_cast<size_t>(
                                                in.min_rep)
                                    : len < cap;
                    if (more) {
                        BThread alt{-3, t.epsilon_run, t.pos, t.caps};
                        alt.reps = t.reps;
                        alt.rep_pc = t.pc;
                        alt.rep_len = in.greedy ? len - 1 : len + 1;
                        push(std::move(alt));
                    }
                    if (len == 0 && t.epsilon_run >= max_epsilon_run)
                        break;
                    Caps out;
                    if (!repeat_caps(in, t.pos, len,
                                     std::move(t.caps), out))
                        return finish(false);
                    push({in.x, len ? 0 : t.epsilon_run + 1,
                          t.pos + len, std::move(out), -1, 0,
                          std::move(t.reps)});
                    break;
                }
                case Inst::kRepBegin: {
                    // Counter repeat: the frame on top of the
                    // thread's repeat stack is this repeat when
                    // re-entered from kRepEnd, absent on first
                    // entry. Greedy tries another iteration
                    // before exiting, lazy the reverse; the
                    // exit alternative carries the captures
                    // from before the iteration, so a failed
                    // iteration rolls its captures back.
                    if (t.epsilon_run >= max_epsilon_run) break;
                    bool reentry = t.reps && !t.reps->empty() &&
                                   t.reps->back().begin_pc == t.pc;
                    int count = reentry ? t.reps->back().count : 0;
                    size_t depth = t.reps ? t.reps->size() : 0;
                    bool can_more = in.max_rep < 0 ||
                                    count < in.max_rep;
                    bool can_exit = count >= in.min_rep;
                    // The body thread copies the whole frame
                    // stack (one frame per enclosing counter
                    // repeat) and allocates; the exit thread
                    // shares it on first entry and copies it
                    // minus this frame on re-entry. Charge the
                    // copies and allocations: uncharged, deeply
                    // nested counter repeats did O(depth) heap
                    // work per iteration for one step.
                    size_t charge = 1;
                    if (can_more) charge += depth + 8;
                    if (can_exit && reentry && depth > 1)
                        charge += depth - 1 + 8;
                    steps += charge;
                    if (steps > step_limit) return finish(false);
                    auto body_thread = [&] {
                        auto reps =
                            std::make_shared<std::vector<RepFrame>>(
                                t.reps ? *t.reps
                                       : std::vector<RepFrame>{});
                        if (reentry)
                            reps->back() = {t.pc, count + 1, t.pos};
                        else
                            reps->push_back({t.pc, count + 1, t.pos});
                        return BThread{in.x, t.epsilon_run + 1,
                                       t.pos, t.caps, -1, 0,
                                       std::move(reps)};
                    };
                    auto exit_thread = [&] {
                        std::shared_ptr<const std::vector<RepFrame>>
                            reps;
                        if (!reentry) {
                            reps = t.reps;
                        } else if (depth > 1) {
                            auto rest = std::make_shared<
                                std::vector<RepFrame>>(*t.reps);
                            rest->pop_back();
                            reps = std::move(rest);
                        }
                        return BThread{in.y, t.epsilon_run + 1,
                                       t.pos, t.caps, -1, 0,
                                       std::move(reps)};
                    };
                    if (in.greedy) {
                        if (can_exit && can_more)
                            push(exit_thread());
                        if (can_more)
                            push(body_thread());
                        else if (can_exit)
                            push(exit_thread());
                    } else {
                        if (can_exit && can_more)
                            push(body_thread());
                        if (can_exit)
                            push(exit_thread());
                        else if (can_more)
                            push(body_thread());
                    }
                    break;
                }
                case Inst::kRepEnd: {
                    if (!t.reps || t.reps->empty() ||
                        t.reps->back().begin_pc != in.x)
                        break;
                    if (t.pos == t.reps->back().iter_start) {
                        // Empty iteration: further iterations
                        // would also match empty (the captures
                        // from this one stand), so exit the
                        // repeat instead of counting to min.
                        std::shared_ptr<const std::vector<RepFrame>>
                            reps;
                        if (t.reps->size() > 1) {
                            // Frame-stack copy + allocation,
                            // charged like kRepBegin's.
                            steps += t.reps->size() + 8;
                            if (steps > step_limit)
                                return finish(false);
                            auto rest = std::make_shared<
                                std::vector<RepFrame>>(*t.reps);
                            rest->pop_back();
                            reps = std::move(rest);
                        }
                        // The empty-iteration exit is progress,
                        // not another epsilon loop turn: reset
                        // the run so an enclosing atomic group
                        // or repeat does not inherit a count
                        // grown by empty iterations.
                        push({in.y, 0, t.pos, std::move(t.caps), -1,
                              0, std::move(reps)});
                    } else {
                        push({in.x, t.epsilon_run + 1, t.pos,
                              std::move(t.caps), -1, 0,
                              std::move(t.reps)});
                    }
                    break;
                }
                case Inst::kAtomicBegin: {
                    if (t.epsilon_run >= max_epsilon_run) break;
                    // Marker below every alternative the atomic
                    // body pushes; kAtomicEnd truncates the stack
                    // back to it, discarding those alternatives
                    // (the cut). If the body fails outright the
                    // marker is popped and discarded, and
                    // alternatives from before the group remain.
                    push({-2, 0, t.pos, Caps()});
                    push({in.x, t.epsilon_run + 1, t.pos, std::move(t.caps), -1, 0,
                             std::move(t.reps)});
                    break;
                }
                case Inst::kPossBegin: {
                    if (t.epsilon_run >= max_epsilon_run) break;
                    if (in.max_rep == 0) {
                        push({in.y, t.epsilon_run + 1, t.pos,
                              std::move(t.caps), -1, 0,
                              std::move(t.reps)});
                        break;
                    }
                    // Marker below every alternative the first
                    // iteration pushes, carrying the count (0),
                    // the iteration start, and the captures
                    // from before it. kPossEnd truncates back
                    // to the marker, committing the iteration;
                    // if the iteration fails outright the marker
                    // itself is popped and decides the exit
                    // (see the -4 case above). Alternatives from
                    // before the repeat stay below the marker
                    // and remain reachable when what follows
                    // the repeat fails.
                    push({-4, 0, t.pos, t.caps, t.pc, 0, t.reps});
                    push({in.x, t.epsilon_run + 1, t.pos,
                          std::move(t.caps), -1, 0,
                          std::move(t.reps)});
                    break;
                }
                case Inst::kPossEnd: {
                    // The body matched: discard every alternative
                    // it left (the iteration is committed to its
                    // first match) and either start the next
                    // iteration under a fresh marker or exit.
                    // An empty iteration exits at once, whatever
                    // the count: further iterations would match
                    // empty too, and Python counts the empty
                    // iteration as satisfying the minimum
                    // ((?:|a){2,}+ matches "" on "a", (?:a?){2,}+
                    // matches "" on "").
                    while (!stack.empty() && stack.back().pc != -4) {
                        stack.pop_back();
                        if ((++steps & 0xFFFF) == 0 &&
                            deadline_passed())
                            return finish(false);
                    }
                    if (steps > step_limit) return finish(false);
                    if (stack.empty()) break;  // no marker: defensive
                    BThread marker = std::move(stack.back());
                    stack.pop_back();
                    const Inst& bin = prog_[static_cast<size_t>(in.x)];
                    size_t count = marker.rep_len + 1;
                    bool done = t.pos == marker.pos ||
                                (bin.max_rep >= 0 &&
                                 count >= static_cast<size_t>(
                                              bin.max_rep));
                    if (done) {
                        push({in.y, 0, t.pos, std::move(t.caps), -1,
                              0, std::move(t.reps)});
                    } else {
                        push({-4, 0, t.pos, t.caps, in.x, count,
                              t.reps});
                        push({bin.x, 0, t.pos, std::move(t.caps), -1,
                              0, std::move(t.reps)});
                    }
                    break;
                }
                case Inst::kAtomicEnd: {
                    // No epsilon-run check here: the cut is
                    // progress, and the alternatives that reach
                    // it after empty loop iterations inside the
                    // group carry counts grown by those loops --
                    // breaking on the count discarded exactly
                    // the exit paths that should match
                    // ((?>(?:|a)*) on "c"). Reset the run for
                    // what follows instead.
                    // Discarding retained alternatives is work
                    // proportional to their count; charge it.
                    while (!stack.empty() && stack.back().pc != -2) {
                        stack.pop_back();
                        if ((++steps & 0xFFFF) == 0 &&
                            deadline_passed())
                            return finish(false);
                    }
                    if (steps > step_limit) return finish(false);
                    if (!stack.empty()) stack.pop_back();  // marker
                    push({in.x, 0, t.pos, std::move(t.caps), -1, 0,
                             std::move(t.reps)});
                    break;
                }
                case Inst::kMatch: {
                    if (mode == kFull && t.pos != n) break;
                    if (forbid_empty_at_start && attempt == start &&
                        t.pos == start &&
                        t.caps.p->slots[0] ==
                            static_cast<long>(start))
                        break;  // empty at the forbidden offset
                    // Charge the shared match copy and the
                    // per-group span table (see run()).
                    steps += static_cast<size_t>(
                                 t.caps.p->slots[1] -
                                 t.caps.p->slots[0]) +
                             groups_ + 1;
                    if (steps > step_limit) return finish(false);
                    build_match(m, text, t.caps.p->slots, groups_);
                    return finish(true);
                }
            }
        }
        if (attempt == n) break;
    }
    } catch (const StackLimitExceeded&) {
        return finish(false);
    } catch (const CapsMemoryExceeded&) {
        return finish(false);
    }
    return finish(false);
}

namespace {
// The Pike VM's capture pool throws CapsMemoryExceeded past
// its byte cap (the backtracking VM catches it internally);
// here it becomes the same fail-closed no-match a step-budget
// exhaustion reports. A shared budget is not deducted on this
// path -- the caller's loop sees no match and stops, and its
// deadline bounds any caller that keeps trying.
template <typename Run>
bool run_fail_closed(Run&& run) {
    try {
        return run();
    } catch (const CapsMemoryExceeded&) {
        return false;
    }
}
}  // namespace

bool LinearRegex::search(const std::string& text, size_t start,
                         RegexMatch& m, size_t* budget,
                         const Deadline* deadline,
                         bool forbid_empty_at_start) const {
    return run_fail_closed([&] {
        return backtrack_
                   ? run_backtrack(text, start, kSearch, m, budget,
                                   deadline, forbid_empty_at_start)
                   : run(text, start, kSearch, m, budget, deadline,
                         forbid_empty_at_start);
    });
}

bool LinearRegex::fullmatch(const std::string& text, size_t start,
                            RegexMatch& m, size_t* budget,
                            const Deadline* deadline) const {
    return run_fail_closed([&] {
        return backtrack_
                   ? run_backtrack(text, start, kFull, m, budget,
                                   deadline)
                   : run(text, start, kFull, m, budget, deadline);
    });
}

bool LinearRegex::match_at(const std::string& text, size_t start,
                           RegexMatch& m, size_t* budget,
                           const Deadline* deadline) const {
    return run_fail_closed([&] {
        return backtrack_
                   ? run_backtrack(text, start, kAt, m, budget,
                                   deadline)
                   : run(text, start, kAt, m, budget, deadline);
    });
}

}  // namespace ytdlp
