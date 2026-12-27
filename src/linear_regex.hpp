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
// Deliberately unsupported by compile() (returns nullopt):
// backreferences (\1, \k<..>), repeats of nullable bodies,
// lookaround, possessive quantifiers, atomic groups, and
// anything else outside the subset. compile_backtracking()
// accepts backreferences, repeats of nullable bodies, atomic
// groups ((?>...)), and possessive quantifiers (a++, [^x]*+,
// (ab)++, .{2,3}+ -- a possessive repeat over a single character
// class compiles to one maximal-run instruction; any other
// possessive repeat runs as a committed-iteration loop: each
// iteration takes the body's first match and is never revisited,
// which is not the same as an atomic group around the repeat --
// (?:a|ab){2,}+ does not match "aba" in Python, while
// (?>(?:a|ab){2,}) does, because the atomic group may still
// backtrack inside itself to reach the minimum count), and runs
// them on an explicit-stack backtracking VM with a hard step
// budget, so nested quantifiers plus a backreference
// (((a+)+)b\1 on a run of a's) stop after a bounded number of
// steps and report no match instead of hanging exponentially or
// recursing per character on the C++ stack. Only patterns both
// compilers reject (lookaround, unknown escapes) still reach
// std::regex in the caller.
//
// Byte semantics match the current std::regex ECMAScript setup:
// '.' excludes \n and \r, ^/$ anchor at the very start/end of the
// text, \d/\w/\s are ASCII, icase folds ASCII only.
#pragma once

#include <bitset>
#include <chrono>
#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace ytdlp {

// One capture group of a RegexMatch. Mirrors the slice of
// std::sub_match the callers use. The text is a span into one
// shared copy of the whole match (owner), not a per-group copy:
// nested groups over a webpage-sized match used to duplicate
// the input once per group (eight nested captures over a
// 64 MiB page allocated ~512 MiB). A span into the caller's
// text would dangle when the searched string is a temporary,
// so the match owns its buffer and every group views into it.
struct RegexSubMatch {
    bool matched = false;
    std::shared_ptr<const std::string> owner;
    std::string_view text;  // captured text (empty when unmatched)

    std::string str() const { return std::string(text); }
    operator std::string() const { return std::string(text); }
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
    // Like compile(), but also accepts backreferences and repeats
    // of nullable bodies, executed by the step-budgeted
    // backtracking VM (search/fullmatch/match_at dispatch on it).
    // Exhausting the budget reports no match.
    static std::optional<LinearRegex> compile_backtracking(
        const std::string& pattern, bool icase);
    bool backtracking() const { return backtrack_; }
    // VM steps one search/fullmatch/match_at call may take on
    // the backtracking VM before giving up (no match). The floor
    // bounds small-input exponential patterns; above it the
    // budget grows with the input, because a legitimate match
    // over a long run (a++b over 9M a's, ^(a+)\1b over two 5M
    // runs) legitimately takes a few steps per character and a
    // fixed cap rejected it. 16 steps/character is well above
    // what a non-backtracking path spends, so an exponential
    // pattern still stops after O(input) work.
    static constexpr size_t kBacktrackStepBudget = 8000000;
    // Hard cap on backtracking-VM stack entries. The step budget
    // grows with the input, so without this a plain repeat inside
    // an atomic group (or any shape whose alternatives are all
    // retained) held one stack entry per character: (?>a+)b over
    // 9M a's measured 662 MiB RSS. Single-character-class repeats
    // now compress their alternatives into one entry (see
    // kRepeatChar), and anything still exceeding this cap fails
    // closed with no match instead of growing without bound.
    static constexpr size_t kBacktrackStackLimit = size_t(1) << 20;
    // Hard cap on capture-slot memory one run may allocate
    // (live sets plus the pool's free list). The step budget
    // charges a slot copy by its slot count, but the copies
    // alive at once are what RSS sees: thousands of capture
    // branches each hold a slot set sized by the total group
    // count, so live capture memory grows with branches x
    // groups. Past the cap the run fails closed with no match.
    static constexpr size_t kCapsMemoryLimit = size_t(16) << 20;
    static size_t step_budget(size_t input_size) {
        // Cap 128M like the Pike allowance, not 1G: a
        // 474-instruction backtracking program over 9M a's
        // ran 22.7 s inside the old cap with no deadline.
        // Legitimate long-run matches spend a few steps per
        // character, far under the cap.
        const size_t cap = size_t(128) << 20;
        size_t scaled = input_size > cap / 16 ? cap
                                               : input_size * 16;
        return scaled > kBacktrackStepBudget ? scaled
                                             : kBacktrackStepBudget;
    }
    // Step allowance for one Pike VM call with no shared
    // budget. It cannot be step_budget(): a Pike search
    // legitimately spends O(program) charged steps per byte
    // (injection, epsilon closure, live threads), so 16
    // steps/byte refused ordinary matches -- eight nested
    // groups over a 1 MiB run charge ~36M steps, and an
    // expanded counted repeat (((ab){50}){50}, a ~10k
    // program) charges ~1000 steps/byte over its 10k text.
    // Scaling the per-byte allowance with the program size
    // keeps those, while the capture-copy charge (slot count
    // per copy, quadratic in a wide capture alternation) and
    // the capture-memory cap still stop the shapes that
    // burned seconds and hundreds of MiB: 1000 capture
    // branches over 2000 bytes charge ~2M steps per position
    // against an allowance of ~24M total. The floor and the
    // absolute cap match step_budget()'s.
    static size_t pike_step_budget(size_t input_size,
                                   size_t program_size) {
        // 128M, not 1G: a large program over a long text
        // (100 branches, prog ~10k, 200k text) charged
        // inside the old cap while running ~22 s.
        const size_t cap = size_t(128) << 20;
        size_t per_byte = 64 + 2 * program_size;
        if (input_size > (cap - kBacktrackStepBudget) / per_byte)
            return cap;
        size_t total = kBacktrackStepBudget + input_size * per_byte;
        return total > cap ? cap : total;
    }

    // Leftmost-first search starting at byte offset `start`
    // (anchors and \b still see the whole text, like Python's
    // re.search with pos). Fills `m` and returns true on a match.
    // budget, when given, is a step allowance shared across
    // calls (a findall/subn loop): the call deducts the steps
    // it used and stops when the allowance is exhausted. When
    // no shared allowance is given, one call still runs under
    // its own allowance (pike_step_budget / step_budget): a wide
    // alternation of capture groups keeps a thread and a
    // capture-slot copy per branch per position, so an
    // unbudgeted single search over a short text could burn
    // seconds and hundreds of MiB (4500 branches over one
    // character measured 2.6 s / 324 MiB) even though the Pike
    // VM is linear in the text for a fixed program. Exhausting
    // either allowance reports no match. Both
    // engines charge it for the work they actually do -- the
    // Pike VM per live thread per position, per epsilon-closure
    // visit and per capture-slot copy, the backtracking VM per
    // step -- so a loop that rescans the text per match is
    // bounded in total, not per search. deadline, when given,
    // is checked periodically inside the scan as well, so one
    // search over a huge text cannot run far past a loop's
    // deadline.
    // forbid_empty_at_start is the Python scanner rule after an
    // empty match in findall/subn: the next match may not be
    // another empty match at the same offset, but a non-empty
    // match starting there (a lower-priority alternative the
    // empty match beat, as in |a) still counts, as does any
    // match starting later.
    using Deadline = std::chrono::steady_clock::time_point;
    bool search(const std::string& text, size_t start, RegexMatch& m,
                size_t* budget = nullptr,
                const Deadline* deadline = nullptr,
                bool forbid_empty_at_start = false) const;
    // Anchored at `start`, must consume through the end of text
    // (Python re.fullmatch / std::regex_match).
    bool fullmatch(const std::string& text, size_t start, RegexMatch& m,
                   size_t* budget = nullptr,
                   const Deadline* deadline = nullptr) const;
    // Anchored at `start`, may end anywhere (std::regex_search
    // with match_continuous).
    bool match_at(const std::string& text, size_t start, RegexMatch& m,
                  size_t* budget = nullptr,
                  const Deadline* deadline = nullptr) const;

    size_t group_count() const { return groups_; }

    // NFA instruction (internal; public only so the compiler in
    // linear_regex.cpp can build programs).
    struct Inst {
        enum Op { kChar, kSplit, kJmp, kSave, kAssert, kMatch, kBackref,
                  kPossessiveChar, kAtomicBegin, kAtomicEnd,
                  kRepeatChar, kRepBegin, kRepEnd, kPossBegin, kPossEnd } op;
        std::bitset<256> cls;  // kChar: accepted bytes
        int x = -1;            // kSplit/kJmp: target; kSave: slot;
                               // kBackref: capture group (1-based)
        int y = -1;            // kSplit: lower-priority target;
                               // kSave/kBackref: next pc
        int assert_kind = 0;   // kAssert: 0=^ 1=$ 2=\b 3=\B
        int min_rep = 0;       // repeat bounds (kPossessiveChar,
                               // kRepeatChar, kRepBegin)
        int max_rep = -1;      // repeat bound: -1 = unbounded
        bool greedy = true;    // kRepeatChar/kRepBegin
        bool nullable_body = false;  // kRepBegin: body may match empty
        // kRepBegin: x = body start, y = after the repeat.
        // kRepEnd: x = the kRepBegin pc, y = after the repeat.
        // kPossBegin/kPossEnd: the same layout for a possessive
        // repeat whose body is not a single character class;
        // the VM commits each iteration (see run_backtrack).
        // A counted repeat whose expansion would blow the
        // program cap ((ab){50000}) compiles to this counter
        // pair on the backtracking VM instead of tens of
        // thousands of body copies -- or, before, falling
        // through to the std::regex fallback.
        // kPossessiveChar/kRepeatChar over a group wrapping one
        // character class ((a)++, ((a))+, (?:(a))+): capture
        // groups whose value is the last consumed character.
        std::vector<int> cap_groups;
    };
    std::vector<Inst> prog_;
    size_t groups_ = 0;
    // Search prefilter computed at compile time: bytes that can
    // start a match, whether an empty match is possible, and
    // whether every match must start at offset 0 (leading ^).
    std::bitset<256> first_bits_;
    bool empty_possible_ = false;
    bool anchored_start_ = false;
    // Backtracking VM only: a backreference (whose first byte
    // depends on the capture) is epsilon-reachable, so the
    // first-byte prefilter must not skip positions.
    bool first_unknown_ = false;
    bool backtrack_ = false;
    bool icase_ = false;

    // A large program over a long text: the shape whose
    // per-position thread work can spend a whole step
    // allowance in seconds. Gating on split count alone
    // was evadable -- 513 branches (512 splits), 100
    // branches with a ~10k program, even 2 branches with a
    // ~10k program all ran 10-22 s with no deadline -- so
    // the gate is program size times text length. A
    // counted-repeat expansion over a short text
    // (((ab){50}){50}, prog ~10k over 10k text, product
    // ~1e8) stays exempt: walking it is legitimate work
    // that a sanitizer build needs seconds for.
    bool large_program_work(size_t text_size) const {
        return prog_.size() > 512 &&
               prog_.size() > (size_t(1) << 27) / (text_size + 1);
    }

    enum Mode { kSearch, kFull, kAt };
    bool run(const std::string& text, size_t start, Mode mode,
             RegexMatch& m, size_t* budget,
             const Deadline* deadline,
             bool forbid_empty_at_start = false) const;
    bool run_backtrack(const std::string& text, size_t start, Mode mode,
                       RegexMatch& m, size_t* budget,
                       const Deadline* deadline,
                       bool forbid_empty_at_start = false) const;
};

}  // namespace ytdlp
