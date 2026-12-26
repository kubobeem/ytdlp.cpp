// Linear-time regular expression engine (Thompson NFA / Pike VM).
//
// Why this exists: libstdc++'s std::regex matcher is a recursive
// backtracker. It uses roughly one stack frame per character a
// quantifier consumes, so a greedy run of ~16 KiB overflows the
// default 8 MiB stack (measured 2026-12-26: every unbounded
// quantifier shape -- a+, [^<]*, .*?, (?:(?!\1).)+, [\s\S]*? --
// segfaults at 50k characters), and nested quantifiers such as
// (a+)+$ backtrack exponentially ((a+)+$ on 30 a's + '!' does not
// finish in 5 s). Extractor patterns run over unbounded external
// input (webpages, manifests, subtitle files), so both failure
// modes are reachable with ordinary pages.
//
// This engine compiles the pattern subset PyRegex can produce
// (ECMAScript syntax after pp_metadataparser's translation: no
// lookaround, named groups already lowered to plain captures) to a
// Thompson NFA and simulates all threads in lockstep (Pike VM),
// giving leftmost-first (Perl-like) match and capture semantics in
// O(text * program) time and O(program) stack -- no recursion over
// the input at all.
//
// Deliberately unsupported (compile() returns nullopt and the
// caller falls back to std::regex): backreferences (\1, \k<..>),
// lookaround, possessive quantifiers, and anything else outside
// the subset. Those patterns keep the old behaviour (and the old
// risk, bounded by the CLI's big-stack thread).
//
// Byte semantics match the current std::regex ECMAScript setup:
// '.' excludes \n and \r, ^/$ anchor at the very start/end of the
// text, \d/\w/\s are ASCII, icase folds ASCII only.
#pragma once

#include <bitset>
#include <cstddef>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace ytdlp {

// One capture group of a RegexMatch. Mirrors the slice of
// std::sub_match the callers use.
struct RegexSubMatch {
    bool matched = false;
    std::string text;  // captured text (empty when unmatched)

    std::string str() const { return text; }
    operator std::string() const { return text; }
    bool empty() const { return text.empty(); }
    size_t length() const { return text.size(); }
    size_t size() const { return text.size(); }
};

// Match result mirroring the slice of std::smatch the callers use:
// group 0 is the whole match, groups 1..n the captures in order.
struct RegexMatch {
    std::vector<RegexSubMatch> groups;
    long pos = -1;  // byte offset of group 0 in the searched text

    size_t size() const { return groups.size(); }
    bool empty() const { return groups.empty(); }
    const RegexSubMatch& operator[](size_t i) const { return groups[i]; }
    long position() const { return pos; }
    long length() const {
        return groups.empty() ? 0 : static_cast<long>(groups[0].text.size());
    }
};

class LinearRegex {
public:
    // Compile an ECMAScript-subset pattern. Returns nullopt when
    // the pattern uses a construct outside the subset (the caller
    // should fall back to std::regex, which also surfaces genuine
    // syntax errors). icase folds ASCII letters.
    static std::optional<LinearRegex> compile(const std::string& pattern,
                                              bool icase);

    // Leftmost-first search starting at byte offset `start`
    // (anchors and \b still see the whole text, like Python's
    // re.search with pos). Fills `m` and returns true on a match.
    bool search(const std::string& text, size_t start, RegexMatch& m) const;
    // Anchored at `start`, must consume through the end of text
    // (Python re.fullmatch / std::regex_match).
    bool fullmatch(const std::string& text, size_t start, RegexMatch& m) const;
    // Anchored at `start`, may end anywhere (std::regex_search
    // with match_continuous).
    bool match_at(const std::string& text, size_t start, RegexMatch& m) const;

    size_t group_count() const { return groups_; }

    // NFA instruction (internal; public only so the compiler in
    // linear_regex.cpp can build programs).
    struct Inst {
        enum Op { kChar, kSplit, kJmp, kSave, kAssert, kMatch } op;
        std::bitset<256> cls;  // kChar: accepted bytes
        int x = -1;            // kSplit/kJmp: target; kSave: slot
        int y = -1;            // kSplit: lower-priority target
        int assert_kind = 0;   // kAssert: 0=^ 1=$ 2=\b 3=\B
    };
    std::vector<Inst> prog_;
    size_t groups_ = 0;
    // Search prefilter computed at compile time: bytes that can
    // start a match, whether an empty match is possible, and
    // whether every match must start at offset 0 (leading ^).
    std::bitset<256> first_bits_;
    bool empty_possible_ = false;
    bool anchored_start_ = false;

    enum Mode { kSearch, kFull, kAt };
    bool run(const std::string& text, size_t start, Mode mode,
             RegexMatch& m) const;
};

}  // namespace ytdlp
