// Port of yt_dlp/postprocessor/metadataparser.py. See the header.
#include "pp_metadataparser.hpp"
#include <algorithm>

#include <atomic>
#include <cctype>
#include <cmath>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <mutex>
#include <regex>
#include <stdexcept>
#include <thread>
#include <unordered_map>

#if defined(__unix__) || defined(__APPLE__)
#include <pthread.h>
#endif
#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace ytdlp {
namespace {

bool is_word_char(unsigned char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
           c == '_' || c >= 0x80;
}

bool fullmatch_word(const std::string& s) {
    if (s.empty()) return false;
    for (unsigned char c : s) {
        if (!is_word_char(c)) return false;
    }
    return true;
}

// Find '%(<word>)s' in the string; returns the match position or npos.
size_t find_outtmpl_field(const std::string& s, size_t from, size_t& field_begin,
                          size_t& field_end, std::string& field) {
    while (true) {
        size_t p = s.find("%(", from);
        if (p == std::string::npos) return std::string::npos;
        size_t close = s.find(")s", p + 2);
        if (close == std::string::npos) return std::string::npos;
        std::string name = s.substr(p + 2, close - (p + 2));
        bool word = !name.empty();
        for (unsigned char c : name) {
            if (!is_word_char(c)) word = false;
        }
        if (word) {
            field_begin = p;
            field_end = close + 2;
            field = name;
            return p;
        }
        from = p + 2;
    }
}


// Rewrite backreferences to a quote capture group --
// (["'])...\1, the single most common backreference shape in
// extractor patterns (attribute values, ld+json type) -- as a
// plain quote class: (["'])...["']. This accepts mismatched
// quotes (a deviation several extractors already document) and
// lets the pattern run on the linear-time engine instead of the
// std::regex fallback. Group numbering is preserved.
//
// Only safe when the text between the quote group and the
// backreference cannot itself match a quote character: with
// (["'])(?P<value>.*?)\1 the value is JSON in single quotes
// containing double quotes, and a plain ["'] terminator would
// stop at the first inner double quote. Those patterns keep
// the backreference (and the std::regex fallback).
bool segment_can_match_quote(const std::string& seg) {
    for (size_t i = 0; i < seg.size(); ++i) {
        char c = seg[i];
        if (c == '\\' && i + 1 < seg.size()) {
            char n = seg[++i];
            if (n == 'D' || n == 'W' || n == 'S') return true;
            if (n == 'x' && i + 2 < seg.size()) {
                std::string hex = seg.substr(i + 1, 2);
                if (hex == "22" || hex == "27") return true;
                i += 2;
            }
            if (n == '"' || n == '\'') return true;
            continue;
        }
        if (c == '.') return true;
        if (c == '"' || c == '\'') return true;
        if (c == '[') {
            // Character class: can it match " or '?
            size_t j = i + 1;
            bool negate = j < seg.size() && seg[j] == '^';
            if (negate) ++j;
            bool has_dq = false, has_sq = false;
            bool first = true;
            for (; j < seg.size() && (seg[j] != ']' || first); ++j) {
                first = false;
                char d = seg[j];
                if (d == '\\' && j + 1 < seg.size()) {
                    char n = seg[++j];
                    if (n == 'D' || n == 'W' || n == 'S') {
                        if (!negate) return true;
                        has_dq = has_sq = true;  // excluded by negation
                    }
                    if (n == '"') has_dq = true;
                    if (n == '\'') has_sq = true;
                    continue;
                }
                if (d == '"') has_dq = true;
                if (d == '\'') has_sq = true;
                // Range covering a quote, e.g. [!-~]
                if (d == '-' && j > i + 1 && j + 1 < seg.size() &&
                    seg[j + 1] != ']') {
                    unsigned char lo =
                        static_cast<unsigned char>(seg[j - 1]);
                    unsigned char hi =
                        static_cast<unsigned char>(seg[j + 1]);
                    if (lo <= '"' && '"' <= hi) has_dq = true;
                    if (lo <= '\'' && '\'' <= hi) has_sq = true;
                }
            }
            if (negate ? !(has_dq && has_sq) : (has_dq || has_sq))
                return true;
            i = j;
        }
    }
    return false;
}

std::string eliminate_quote_backrefs(const std::string& pat) {
    // First pass: map capturing-group index -> (replacement,
    // offset just past the group) for groups whose body is just
    // a quote class/alternation.
    std::map<int, std::pair<std::string, size_t>> quote_groups;
    int group = 0;
    bool in_class = false;
    for (size_t i = 0; i < pat.size(); ++i) {
        char c = pat[i];
        if (c == '\\') { ++i; continue; }
        if (in_class) {
            if (c == ']') in_class = false;
            continue;
        }
        if (c == '[') { in_class = true; continue; }
        if (c != '(') continue;
        if (i + 1 < pat.size() && pat[i + 1] == '?') continue;  // (?:...)
        ++group;
        // Find the matching ')' (quote groups have no nesting,
        // but scan properly anyway).
        int depth = 1;
        bool cls = false;
        size_t j = i + 1;
        for (; j < pat.size() && depth > 0; ++j) {
            char d = pat[j];
            if (d == '\\') { ++j; continue; }
            if (cls) {
                if (d == ']') cls = false;
                continue;
            }
            if (d == '[') cls = true;
            else if (d == '(') ++depth;
            else if (d == ')') --depth;
        }
        if (depth != 0) break;
        std::string body = pat.substr(i + 1, j - i - 2);
        static const char* kQuoteBodies[] = {
            "[\"']", "[\\\"']", "['\"]", "[\\'\"]", "[\"\\']",
            "'|\"", "\"|'", "[\"']?", "[\\\"']?",
        };
        for (const char* qb : kQuoteBodies) {
            if (body == qb) {
                quote_groups[group] = {
                    body.back() == '?' ? "[\"']?" : "[\"']", j};
                break;
            }
        }
    }
    if (quote_groups.empty()) return pat;
    // Second pass: replace \N outside character classes when
    // the segment since the quote group cannot match a quote.
    std::string out;
    in_class = false;
    for (size_t i = 0; i < pat.size(); ++i) {
        char c = pat[i];
        if (c == '\\' && i + 1 < pat.size()) {
            char n = pat[i + 1];
            if (!in_class && n >= '1' && n <= '9') {
                auto it = quote_groups.find(n - '0');
                if (it != quote_groups.end() &&
                    !segment_can_match_quote(pat.substr(
                        it->second.second, i - it->second.second))) {
                    out += it->second.first;
                    ++i;
                    continue;
                }
            }
            out += c;
            out += n;
            ++i;
            continue;
        }
        if (c == '[') in_class = true;
        else if (c == ']') in_class = false;
        out += c;
    }
    return out;
}

// Translate a Python `re` pattern to std::regex ECMAScript.
// Fills group names in order and the absolute (1-based) capture index
// of each named group; sets icase for (?i). Throws
// std::invalid_argument on unsupported constructs.
std::string translate_pattern(const std::string& pattern, std::vector<std::string>& names,
                              std::map<std::string, size_t>& name_index, bool& icase) {
    std::string out;
    bool dotall = false;
    bool in_class = false;
    size_t i = 0;
    size_t group_count = 0;  // capturing groups opened so far
    // What the previous token was, for multiple-repeat checks:
    // Python rejects a+++ / a+?+ / a{2}{3} ("multiple repeat"),
    // but std::regex ECMAScript reads a+++ as nested quantifiers
    // ((a+)+)+ and accepts it, so the engines downstream cannot
    // be trusted to report the error. A quantifier may carry one
    // lazy ('?') or possessive ('+') suffix.
    // kPrevAssert: a bare assertion or global-flags group (\b, ^,
    // $, (?i)) -- Python rejects a quantifier after it ("nothing
    // to repeat": \b+, ^+, a(?i)+b), while the engines downstream
    // accept \b+ and read a(?i)+b as a+b, so reject it here.
    enum Prev { kPrevNone, kPrevAtom, kPrevQuant, kPrevSuffix,
                kPrevAssert };
    Prev prev = kPrevNone;
    auto starts_with = [&](const std::string& prefix, size_t pos) {
        return pattern.compare(pos, prefix.size(), prefix) == 0;
    };
    while (i < pattern.size()) {
        char c = pattern[i];
        if (c == '\\' && i + 1 < pattern.size()) {
            char esc = pattern[i + 1];
            out += c;
            out += esc;
            i += 2;
            if (!in_class)
                prev = (esc == 'b' || esc == 'B' || esc == 'A' ||
                        esc == 'Z' || esc == 'z')
                           ? kPrevAssert
                           : kPrevAtom;
            continue;
        }
        if (c == '[') {
            in_class = true;
            out += c;
            ++i;
            if (i < pattern.size() && pattern[i] == '^') {
                out += '^';
                ++i;
            }
            if (i < pattern.size() && pattern[i] == ']') {
                out += ']';
                ++i;
            }
            continue;
        }
        if (c == ']') {
            in_class = false;
            out += c;
            ++i;
            prev = kPrevAtom;
            continue;
        }
        if (!in_class && (c == '{' || c == '}')) {
            // Python treats a '{' that does not form a valid counted
            // repetition ({n}, {n,}, {n,m}) as a literal; libstdc++
            // ECMAScript throws on it, so escape it. A valid quantifier
            // is copied verbatim (including its closing '}').
            if (c == '{') {
                size_t close = pattern.find('}', i + 1);
                bool valid = false;
                if (close != std::string::npos) {
                    std::string body = pattern.substr(i + 1, close - (i + 1));
                    size_t comma = body.find(',');
                    std::string a = comma == std::string::npos ? body : body.substr(0, comma);
                    std::string b = comma == std::string::npos ? "" : body.substr(comma + 1);
                    auto all_digits = [](const std::string& s) {
                        return !s.empty() &&
                               std::all_of(s.begin(), s.end(), [](unsigned char ch) {
                                   return ch >= '0' && ch <= '9';
                               });
                    };
                    valid = all_digits(a) &&
                            (comma == std::string::npos || b.empty() || all_digits(b));
                }
                if (valid) {
                    if (prev == kPrevQuant || prev == kPrevSuffix)
                        throw std::invalid_argument("multiple repeat");
                    if (prev == kPrevNone || prev == kPrevAssert)
                        throw std::invalid_argument("nothing to repeat");
                    out += pattern.substr(i, close - i + 1);
                    i = close + 1;
                    prev = kPrevQuant;
                } else {
                    out += "\\{";
                    ++i;
                    prev = kPrevAtom;
                }
            } else {
                out += "\\}";
                ++i;
                prev = kPrevAtom;
            }
            continue;
        }
        if (!in_class && (c == '*' || c == '+' || c == '?')) {
            if (prev == kPrevNone || prev == kPrevAssert)
                throw std::invalid_argument("nothing to repeat");
            if (prev == kPrevQuant && (c == '?' || c == '+')) {
                prev = kPrevSuffix;  // lazy / possessive suffix
            } else if (prev == kPrevQuant || prev == kPrevSuffix) {
                throw std::invalid_argument("multiple repeat");
            } else {
                prev = kPrevQuant;
            }
            out += c;
            ++i;
            continue;
        }
        if (!in_class && c == '.' && dotall) {
            out += "[\\s\\S]";
            ++i;
            prev = kPrevAtom;
            continue;
        }
        if (!in_class && c == '(' && i + 1 < pattern.size() && pattern[i + 1] == '?') {
            // (?P<name>...), (?<name>...), (?flags), (?flags:...), (?:...)
            if (starts_with("(?P<", i)) {
                size_t close = pattern.find('>', i + 4);
                if (close == std::string::npos) throw std::invalid_argument("bad (?P< group");
                std::string name = pattern.substr(i + 4, close - (i + 4));
                names.push_back(name);
                name_index[name] = ++group_count;
                out += '(';
                i = close + 1;
                prev = kPrevNone;
                continue;
            }
            if (starts_with("(?<", i) && i + 3 < pattern.size() && pattern[i + 3] != '=' &&
                pattern[i + 3] != '!') {
                size_t close = pattern.find('>', i + 3);
                if (close == std::string::npos) throw std::invalid_argument("bad (?< group");
                std::string name = pattern.substr(i + 3, close - (i + 3));
                names.push_back(name);
                name_index[name] = ++group_count;
                out += '(';
                i = close + 1;
                prev = kPrevNone;
                continue;
            }
            if (starts_with("(?<=", i) || starts_with("(?<!", i) || starts_with("(?=", i) ||
                starts_with("(?!", i)) {
                throw std::invalid_argument("lookaround is not supported by std::regex");
            }
            if (starts_with("(?:", i) || starts_with("(?>", i)) {
                // Non-capturing and atomic groups pass through;
                // the backtracking VM runs the atomic form.
                out += pattern.substr(i, 3);
                i += 3;
                prev = kPrevNone;
                continue;
            }
            // (?flags) or (?flags:...)
            size_t close = pattern.find_first_of(":)", i + 2);
            if (close == std::string::npos) throw std::invalid_argument("bad (? group");
            std::string flags = pattern.substr(i + 2, close - (i + 2));
            for (char f : flags) {
                if (f == 's') dotall = true;
                else if (f == 'i') icase = true;
                else if (f == 'm' || f == 'x' || f == 'a' || f == 'u' || f == 'L') {
                    throw std::invalid_argument(std::string("unsupported regex flag (?") + f +
                                                ")");
                } else if (f == '-') {
                    // (?i-s) style flag removal: not supported.
                    throw std::invalid_argument("flag removal (?...) is not supported");
                } else {
                    throw std::invalid_argument(std::string("unknown regex flag (?") + f + ")");
                }
            }
            if (pattern[close] == ':') {
                out += "(?:";
                prev = kPrevNone;
            } else {
                // (?flags) is zero-width, not an atom: a quantifier
                // after it (a(?i)+b) is an error, not a repeat of
                // the preceding atom.
                prev = kPrevAssert;
            }
            i = close + 1;
            continue;
        }
        if (!in_class && c == '(') ++group_count;  // plain capturing group
        if (!in_class)
            prev = (c == '(' || c == '|')
                       ? kPrevNone
                       : (c == '^' || c == '$') ? kPrevAssert : kPrevAtom;
        out += c;
        ++i;
    }
    return out;
}

}  // namespace

std::string py_re_escape(const std::string& s) {
    std::string out;
    for (unsigned char c : s) {
        bool special = c < 0x80 && !((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                                     (c >= '0' && c <= '9') || c == '_');
        if (special) out += '\\';
        out += static_cast<char>(c);
    }
    return out;
}

namespace {

// Stack budget for regex matching: base plus per-character allowance
// (see run_with_regex_stack in the header for the measurements).
constexpr size_t kRegexStackBase = size_t(16) << 20;
constexpr size_t kRegexStackPerChar = 1536;
// Inputs at most this large are matched inline: even a quantified
// alternation stays well inside a default 8 MiB stack.
constexpr size_t kRegexInlineLimit = 4096;

// Stack size of the run_with_regex_stack thread this thread is
// running on, or 0 when not inside one.
thread_local size_t regex_stack_size = 0;

// Size of the stack this thread was created with, when queryable;
// 0 when unknown (the caller then spawns to be safe).
size_t current_stack_size() {
#if defined(__linux__) && defined(__GLIBC__)
    pthread_attr_t attr;
    if (pthread_getattr_np(pthread_self(), &attr) != 0) return 0;
    size_t size = 0;
    int rc = pthread_attr_getstacksize(&attr, &size);
    pthread_attr_destroy(&attr);
    return rc == 0 ? size : 0;
#elif defined(__APPLE__)
    return pthread_get_stacksize_np(pthread_self());
#else
    return 0;
#endif
}

}  // namespace

void run_with_regex_stack(size_t input_size, const std::function<void()>& fn) {
    if (input_size > kRegexStackMaxInput)
        throw std::runtime_error("regex input too large to match safely");
    static const bool opted_out = std::getenv("YTDLP_CPP_NO_BIG_STACK") != nullptr;
    if (input_size <= kRegexInlineLimit || opted_out) {
        fn();
        return;
    }
    const size_t needed = kRegexStackBase + input_size * kRegexStackPerChar;
    // Already on a stack we sized for an outer regex, or on another
    // large stack (the CLI worker thread): run inline. A thread's
    // stack size never changes, so query it once per thread.
    static thread_local size_t own_stack_size = current_stack_size();
    if (regex_stack_size >= needed || own_stack_size >= needed) {
        fn();
        return;
    }
    struct Job {
        const std::function<void()>* fn;
        size_t stack_size;
        std::exception_ptr error;
    };
    Job job{&fn, needed, nullptr};
    bool ran = false;
#if defined(__unix__) || defined(__APPLE__)
    pthread_attr_t attr;
    if (pthread_attr_init(&attr) == 0) {
        // If the requested stack size is refused, do not create
        // the thread at all: running on a smaller stack is the
        // segfault this function exists to prevent. ran stays
        // false and the caller throws.
        if (pthread_attr_setstacksize(&attr, needed) != 0) {
            pthread_attr_destroy(&attr);
            throw std::runtime_error(
                "cannot create a thread with enough stack for regex matching");
        }
        pthread_t thread;
        struct Trampoline {
            static void* run(void* p) {
                auto* job = static_cast<Job*>(p);
                regex_stack_size = job->stack_size;
                try {
                    (*job->fn)();
                } catch (...) {
                    job->error = std::current_exception();
                }
                regex_stack_size = 0;
                return nullptr;
            }
        };
        if (pthread_create(&thread, &attr, &Trampoline::run, &job) == 0) {
            pthread_join(thread, nullptr);
            ran = true;
        }
        pthread_attr_destroy(&attr);
    }
#elif defined(_WIN32)
    struct Trampoline {
        static DWORD WINAPI run(void* p) {
            auto* job = static_cast<Job*>(p);
            regex_stack_size = job->stack_size;
            try {
                (*job->fn)();
            } catch (...) {
                job->error = std::current_exception();
            }
            regex_stack_size = 0;
            return 0;
        }
    };
    HANDLE thread = CreateThread(nullptr, needed, &Trampoline::run, &job,
                                 STACK_SIZE_PARAM_IS_A_RESERVATION, nullptr);
    if (thread) {
        WaitForSingleObject(thread, INFINITE);
        CloseHandle(thread);
        ran = true;
    }
#else
    // No thread API on this platform: match inline and accept the
    // default stack, as before.
    regex_stack_size = needed;
    try {
        fn();
    } catch (...) {
        job.error = std::current_exception();
    }
    regex_stack_size = 0;
    ran = true;
#endif
    if (!ran)
        throw std::runtime_error(
            "cannot create a thread with enough stack for regex matching");
    if (job.error) std::rethrow_exception(job.error);
}

namespace {

// Shapes that must not reach the std::regex fallback even
// when both budgeted engines reject the pattern for some
// other reason (an unknown escape, say). The check is on
// the aggregate expanded size -- what std::regex would
// materialise as NFA states -- not on any single bound:
// nested counted repeats with small bounds (((?:ab){2}){2}
// ... 15 deep, 139 characters) expand past libstdc++'s
// state limit and its compile threw std::regex_error out
// of the PyRegex constructor, and many medium repeats sum
// past it the same way. A single large bound is also
// refused ((ab){50000} recurses per consumed character in
// std::regex and abandons a timed worker, poisoning the
// fallback pool), as is a capture count past what the
// budgeted engines' program cap allows (the fallback match
// would materialise that many captures). Counted repeats
// the engines can run -- single-character runs and counter
// repeats -- never get here.
//
// The expanded-size limit grows with the pattern's own
// length, with slack, up to an absolute cap. What is refused
// is amplification, a small pattern expanding into a huge
// NFA; a pattern that is simply long -- PeerTube's
// _VALID_URL alternates ~1000 instance hostnames in 27k
// characters, past both engines' program cap -- materialises
// roughly the states the caller already wrote down, and
// std::regex compiled it fine before this check existed.
// The slack covers the parts of a legitimate long pattern
// whose expansion is a few times their written length (a
// [\da-zA-Z]{22} tail expands to ~66 states in 18
// characters; comparing against the bare pattern length
// refused the whole PeerTube shape once that tail was
// added). The absolute cap is what padding cannot buy past:
// padding with literal text counts toward the expanded size
// too, but padding with a long character class or empty
// groups raised the old max(20000, length) limit almost for
// free, so the estimate now also charges every group (empty
// non-capturing ones included -- 8000 of them compiled for
// seconds at an estimated size of ~1) and caps the total
// group and alternation-branch counts, whose compile cost in
// libstdc++ grows faster than the state count (10000
// one-character branches took seconds at an estimated size
// the old limit allowed). The compile itself also runs on a
// timed worker (see the constructor), so an estimate that
// still misses a shape costs a bounded wait and a typed
// refusal, not an unbounded compile.
struct FallbackShape {
    size_t expanded = 0;
    size_t groups = 0;
    size_t branches = 0;
    bool unsafe = false;
};

FallbackShape fallback_shape(const std::string& pat) {
    // Saturating expanded-size estimate, capped just past
    // the limit it is compared against.
    const size_t limit = std::min<size_t>(
        40000, std::max<size_t>(20000, pat.size() + 8192));
    const size_t kCap = limit + 1;
    auto sat_add = [&](size_t a, size_t b) {
        size_t total = a + b;
        return total > kCap ? kCap : total;
    };
    auto sat_mul = [&](size_t a, size_t b) {
        if (a != 0 && b > kCap / a) return kCap;
        return a * b;
    };
    struct Frame {
        size_t total = 0;      // completed alternation branches
        size_t branch = 0;     // current branch
        size_t last_atom = 0;  // last atom in the branch
        size_t overhead = 0;   // group save/atomic instructions
    };
    std::vector<Frame> stack(1);
    size_t groups = 0;    // every group open, capturing or not
    size_t branches = 0;  // every '|' separator
    auto add_atom = [&](size_t size) {
        Frame& f = stack.back();
        f.branch = sat_add(f.branch, size);
        f.last_atom = size;
    };
    for (size_t i = 0; i < pat.size();) {
        char c = pat[i];
        if (c == '\\') {
            // One atom, whatever the escape (unknown escapes
            // are why the pattern is on the fallback at all).
            i += 2;
            if (i - 1 < pat.size() && pat[i - 1] == 'x') i += 2;
            if (i - 1 < pat.size() && pat[i - 1] == 'u') i += 4;
            if (i > pat.size()) i = pat.size();
            add_atom(1);
            continue;
        }
        if (c == '[') {
            size_t class_begin = i;
            ++i;
            if (i < pat.size() && pat[i] == '^') ++i;
            if (i < pat.size() && pat[i] == ']') ++i;
            while (i < pat.size() && pat[i] != ']') {
                if (pat[i] == '\\') ++i;
                ++i;
            }
            if (i < pat.size()) ++i;  // ']'
            // One state, but a class written out over
            // thousands of characters is padding the limit
            // would otherwise grow by for free; charge a
            // little of its written length.
            size_t written = i - class_begin;
            add_atom(1 + std::min<size_t>(64, written / 16));
            continue;
        }
        if (c == '(') {
            // Every group costs std::regex compile time and
            // states, empty non-capturing ones included:
            // charge them all the same overhead and count
            // them all against the group cap.
            if (++groups > 4096) return {0, groups, branches, true};
            size_t overhead = 2;
            size_t advance = 1;
            if (i + 1 < pat.size() && pat[i + 1] == '?') {
                advance = 2;
                if (i + 2 < pat.size() &&
                    (pat[i + 2] == ':' || pat[i + 2] == '>' ||
                     pat[i + 2] == '=' || pat[i + 2] == '!')) {
                    advance = 3;
                } else {
                    // (?flags) / (?flags:...) / (?<name>...):
                    // scan to the ':' or ')' that ends it.
                    size_t j = i + 2;
                    while (j < pat.size() && pat[j] != ':' &&
                           pat[j] != ')')
                        ++j;
                    if (j < pat.size() && pat[j] == ')') {
                        // Zero-width flags group: not an atom
                        // a quantifier can repeat, but not free
                        // padding either.
                        add_atom(1);
                        i = j + 1;
                        continue;
                    }
                    advance = j - i + 1;
                }
            }
            Frame frame;
            frame.overhead = overhead;
            stack.push_back(frame);
            i += advance;
            continue;
        }
        if (c == ')') {
            ++i;
            if (stack.size() == 1) {
                add_atom(1);  // stray ')': std::regex will say so
                continue;
            }
            Frame done = stack.back();
            stack.pop_back();
            add_atom(sat_add(sat_add(done.total, done.branch),
                             done.overhead));
            continue;
        }
        if (c == '|') {
            if (++branches > 4096) return {0, groups, branches, true};
            Frame& f = stack.back();
            // Split plus the jump over the other branches.
            f.total = sat_add(f.total, sat_add(f.branch, 2));
            f.branch = 0;
            f.last_atom = 0;
            ++i;
            continue;
        }
        if (c == '*' || c == '+' || c == '?') {
            Frame& f = stack.back();
            f.branch = sat_add(f.branch, 1);  // split
            f.last_atom = sat_add(f.last_atom, 1);
            ++i;
            // Lazy/possessive suffix.
            if (i < pat.size() && (pat[i] == '?' || pat[i] == '+'))
                ++i;
            continue;
        }
        if (c == '{') {
            // {n} / {n,} / {n,m}: expansion multiplies the
            // previous atom by the copy count. A '{' that is
            // not a counted repetition is a literal atom.
            size_t j = i + 1;
            auto digits = [&](size_t& v) {
                bool any = false;
                v = 0;
                while (j < pat.size() && pat[j] >= '0' &&
                       pat[j] <= '9') {
                    if (v <= kCap)
                        v = v * 10 + static_cast<size_t>(pat[j] - '0');
                    ++j;
                    any = true;
                }
                return any;
            };
            size_t lo = 0, hi = 0;
            bool comma = false, counted = digits(lo);
            if (counted && j < pat.size() && pat[j] == ',') {
                comma = true;
                ++j;
                if (j < pat.size() && pat[j] != '}')
                    counted = digits(hi);
            } else {
                hi = lo;
            }
            if (!counted || j >= pat.size() || pat[j] != '}') {
                add_atom(1);
                ++i;
                continue;
            }
            if (lo > 4096 || hi > 4096)
                return {0, groups, branches, true};
            // Copies std::regex expands: {n,m} -> m (the
            // optional ones each with a split), {n,} -> n
            // copies plus a starred copy, {n} -> n.
            bool unbounded = comma && hi == 0;
            size_t copies = unbounded ? lo + 1 : hi;
            Frame& f = stack.back();
            size_t splits = unbounded ? 1
                            : copies > lo ? copies - lo : 0;
            size_t expanded = sat_add(
                sat_mul(copies, f.last_atom), splits);
            f.branch = sat_add(f.branch - f.last_atom, expanded);
            f.last_atom = expanded;
            i = j + 1;
            if (i < pat.size() && (pat[i] == '?' || pat[i] == '+'))
                ++i;  // lazy/possessive suffix
            continue;
        }
        add_atom(1);
        ++i;
    }
    size_t expanded = 0;
    for (const Frame& f : stack)
        expanded = sat_add(expanded, sat_add(f.total, f.branch));
    return {expanded, groups, branches, expanded > limit};
}

// Defined with the fallback worker pool below; declared here
// so the constructor can compile on a timed worker too.
bool run_fallback_timed(
    size_t input_size, std::function<void()> fn,
    std::chrono::steady_clock::time_point deadline);
}  // namespace

PyRegex::PyRegex(const std::string& pattern) : pattern_(pattern) {
    // Patterns come from extractors and from user metadata-parser
    // options; neither is anywhere near this size, and compiling a
    // multi-megabyte pattern (AST, NFA, std::regex) is itself a
    // memory/CPU amplifier.
    if (pattern.size() > (size_t(1) << 20))
        throw std::invalid_argument("regex pattern too large");
    translated_ = eliminate_quote_backrefs(
        translate_pattern(pattern, names_, name_index_, icase_));
    // Linear-time engine first: std::regex's recursive backtracker
    // segfaults on long greedy runs over webpage-sized input and
    // hangs on nested quantifiers. Patterns outside the linear
    // subset (backreferences, repeats of nullable bodies) run on
    // the step-budgeted backtracking VM; only patterns both
    // engines reject reach std::regex. Compiling a deeply
    // nested fallback pattern recurses in std::regex too, so
    // the compile runs on a fallback-pool worker whose stack
    // is sized by the pattern length, under a deadline: the
    // shape check above is an estimate, and shapes it misses
    // (thousands of empty groups or one-character branches)
    // compiled for seconds inline, with no bound at all. A
    // compile that misses the deadline is abandoned on its
    // worker -- the pool slot stays held until it finishes,
    // exactly like an abandoned match -- and refused with the
    // typed error. Every compile failure leaves as
    // std::invalid_argument (the documented contract): a raw
    // std::regex_error -- syntax error, or the NFA state limit
    // on an expanded counted repeat the shape check missed --
    // must not leak to callers that only expect the typed
    // error.
    linear_ = LinearRegex::compile(translated_, icase_);
    if (!linear_)
        backtrack_ = LinearRegex::compile_backtracking(translated_, icase_);
    if (!linear_ && !backtrack_) {
        if (translated_.size() > kRegexStackMaxInput)
            throw std::invalid_argument("regex pattern too large");
        FallbackShape shape = fallback_shape(translated_);
        if (shape.unsafe)
            throw std::invalid_argument(
                "regex pattern too large for the fallback engine");
        auto compile_inline = [this] {
            try {
                run_with_regex_stack(translated_.size(), [this] {
                    re_ = std::regex(
                        translated_,
                        std::regex::ECMAScript |
                            (icase_ ? std::regex::icase
                                    : std::regex::flag_type(0)));
                });
            } catch (const std::regex_error& e) {
                throw std::invalid_argument(
                    std::string("invalid regex pattern: ") +
                    e.what());
            }
        };
        // Small shapes compile inline as before: their
        // compile is milliseconds at these caps, and routing
        // them through the pool would make constructing an
        // ordinary fallback pattern fail whenever abandoned
        // match workers happen to hold every slot. Only
        // shapes large enough for the estimate to matter pay
        // for the timed worker.
        if (shape.expanded <= 8192 && shape.groups <= 512 &&
            shape.branches <= 512) {
            compile_inline();
            return;
        }
        // The job owns copies of everything it touches, so an
        // abandoned compile never reads this object.
        struct CompileState {
            std::string pat;
            bool icase;
            std::optional<std::regex> re;
            std::exception_ptr error;
        };
        auto state = std::make_shared<CompileState>(
            CompileState{translated_, icase_, std::nullopt,
                         nullptr});
        bool completed = false;
        try {
            completed = run_fallback_timed(
                translated_.size(),
                [state] {
                    try {
                        state->re = std::regex(
                            state->pat,
                            std::regex::ECMAScript |
                                (state->icase
                                     ? std::regex::icase
                                     : std::regex::flag_type(0)));
                    } catch (...) {
                        state->error = std::current_exception();
                    }
                },
                std::chrono::steady_clock::now() +
                    std::chrono::seconds(2));
        } catch (const RegexFallbackUnavailable&) {
            // Every pool slot is held by an abandoned worker.
            // The shape already passed the caps above, so
            // compile inline rather than refusing a legitimate
            // pattern (whose failure PyRegex::cached would
            // then remember) for another pattern's poisoning;
            // its matches will report the warned no-match
            // until a slot frees.
            compile_inline();
            return;
        }
        if (!completed)
            throw std::invalid_argument(
                "regex pattern too large for the fallback engine");
        if (state->error) {
            try {
                std::rethrow_exception(state->error);
            } catch (const std::regex_error& e) {
                throw std::invalid_argument(
                    std::string("invalid regex pattern: ") +
                    e.what());
            }
        }
        re_ = std::move(state->re);
    }
}

namespace {
// Convert a std::smatch (fallback path) to RegexMatch. position
// is relative to the iterator the search started from. One
// shared copy of the whole match; groups are spans into it,
// like the budgeted engines (per-group copies duplicated a
// nested capture once per group).
RegexMatch to_regex_match(const std::smatch& sm, long base) {
    RegexMatch m;
    m.groups.assign(sm.size(), RegexSubMatch{});
    std::shared_ptr<const std::string> owner;
    if (!sm.empty() && sm[0].matched)
        owner = std::make_shared<const std::string>(sm[0].str());
    for (size_t i = 0; i < sm.size(); ++i) {
        if (!sm[i].matched) continue;
        m.groups[i].matched = true;
        long off = owner ? static_cast<long>(sm[i].first - sm[0].first)
                         : -1;
        if (owner && off >= 0 &&
            off + static_cast<long>(sm[i].length()) <=
                static_cast<long>(owner->size())) {
            m.groups[i].owner = owner;
            m.groups[i].text = std::string_view(
                owner->data() + off,
                static_cast<size_t>(sm[i].length()));
        } else {
            auto own =
                std::make_shared<const std::string>(sm[i].str());
            m.groups[i].text = *own;
            m.groups[i].owner = std::move(own);
        }
    }
    m.pos = base + static_cast<long>(sm.position());
    return m;
}
}  // namespace

std::shared_ptr<const PyRegex> PyRegex::cached(const std::string& pattern) {
    static std::mutex mu;
    static std::unordered_map<std::string, std::shared_ptr<const PyRegex>> cache;
    static std::unordered_map<std::string, std::exception_ptr> failures;
    std::lock_guard<std::mutex> lock(mu);
    auto it = cache.find(pattern);
    if (it != cache.end()) return it->second;
    auto fit = failures.find(pattern);
    if (fit != failures.end()) std::rethrow_exception(fit->second);
    try {
        auto re = std::make_shared<const PyRegex>(pattern);
        cache.emplace(pattern, re);
        return re;
    } catch (...) {
        failures.emplace(pattern, std::current_exception());
        throw;
    }
}

std::optional<size_t> PyRegex::group_index(const std::string& name) const {
    auto it = name_index_.find(name);
    if (it == name_index_.end()) return std::nullopt;
    return it->second;
}

bool PyRegex::search_match(const std::string& text, RegexMatch& m) const {
    return search_match_from(text, 0, m);
}

namespace {
// Window cap for the std::regex fallback (patterns neither engine
// accepts: unknown escapes and the like): its matcher recurses
// per consumed character and backtracks without a step budget,
// so it only ever sees this much text at once. Search truncates
// the window (a match that starts past it, or extends past it,
// is missed); fullmatch and subn reject longer input instead of
// answering wrongly.
constexpr size_t kStdRegexMaxInput = size_t(256) << 10;

// Warn once per process when the fallback pool is exhausted;
// the bool APIs then report no match (and subn its partial
// result) instead of propagating an error into an unrelated
// extraction.
void warn_fallback_unavailable() {
    static std::atomic<bool> warned{false};
    if (!warned.exchange(true))
        std::fprintf(stderr,
                     "WARNING: regex fallback unavailable (too many "
                     "abandoned matches still running); reporting "
                     "no match\n");
}

// Time budget for one std::regex fallback match. The window cap
// alone does not bound time: a nested-quantifier pattern that
// reaches the fallback backtracks exponentially on a few dozen
// characters. std::regex has no step limit or cancellation, so
// the match runs on a worker thread and is abandoned after the
// budget, reporting no match (the same fail-closed answer the
// backtracking VM gives when its step budget runs out). The job
// owns copies of the window text and the compiled regex, so an
// abandoned worker never touches caller memory.
//
// At most kMaxFallbackWorkers workers exist at once, abandoned
// ones included: a slot is reserved before the worker is spawned
// and returned only when the worker actually finishes, so
// concurrent callers cannot each observe "fewer than the cap
// abandoned" and all spawn (measured before this: 16 parallel
// callers all abandoned a worker). Callers that find every slot
// held by live workers wait out their own budget for one to
// free. Callers that find every slot held by abandoned workers
// raise RegexFallbackUnavailable, which the bool/subn APIs
// convert to a warned no-match / partial result: propagating a
// generic error instead took down whole extractions whose only
// fault was needing the fallback after another pattern poisoned
// the pool. (Possessive and atomic patterns no longer reach
// this path at all; they run on the backtracking VM.)
constexpr auto kStdRegexTimeBudget = std::chrono::milliseconds(1000);
constexpr int kMaxFallbackWorkers = 4;

struct FallbackPool {
    std::mutex mu;
    std::condition_variable cv;
    int in_use = 0;     // reserved slots, abandoned included
    int abandoned = 0;  // subset of in_use past their budget
};

FallbackPool& fallback_pool() {
    static FallbackPool pool;
    return pool;
}

struct FallbackJob {
    std::mutex mu;
    std::condition_variable cv;
    bool done = false;
    bool abandoned = false;
    bool failed = false;
    std::function<void()> fn;
    size_t input_size = 0;
};

// Worker body. Exceptions (std::regex complexity limits, stack
// thread creation failure on platforms without a sized-stack
// spawn) fail the match closed instead of leaking to the caller:
// a fallback match that cannot run safely reports no match.
void fallback_worker_main(const std::shared_ptr<FallbackJob>& job,
                          bool sized_stack) {
    try {
        if (sized_stack) {
            job->fn();
        } else {
            run_with_regex_stack(job->input_size, job->fn);
        }
    } catch (...) {
        std::lock_guard<std::mutex> lock(job->mu);
        job->failed = true;
    }
    bool was_abandoned;
    {
        std::lock_guard<std::mutex> lock(job->mu);
        job->done = true;
        was_abandoned = job->abandoned;
    }
    {
        FallbackPool& pool = fallback_pool();
        std::lock_guard<std::mutex> lock(pool.mu);
        --pool.in_use;
        if (was_abandoned) --pool.abandoned;
    }
    job->cv.notify_all();
    fallback_pool().cv.notify_all();
}

// Run fn() (which must own everything it touches) on a worker
// thread whose stack is sized for the input, waiting at most
// until deadline. True when it completed in time; false on
// timeout, on worker/thread-creation failure, or when no slot
// freed up in time -- in the timeout case fn may still be
// running and its results must not be read. Throws
// RegexFallbackUnavailable when every slot is held by an
// abandoned worker (see above).
bool run_fallback_timed(size_t input_size, std::function<void()> fn,
                        std::chrono::steady_clock::time_point deadline) {
    FallbackPool& pool = fallback_pool();
    {
        std::unique_lock<std::mutex> lock(pool.mu);
        while (pool.in_use >= kMaxFallbackWorkers) {
            if (pool.abandoned >= kMaxFallbackWorkers)
                throw RegexFallbackUnavailable(
                    "regex fallback unavailable: too many abandoned "
                    "matches still running");
            // Wait a little past the deadline: workers admitted
            // just before this caller abandon at about the same
            // moment it times out, and whether the pool is
            // poisoned or merely busy should not depend on
            // that race.
            if (pool.cv.wait_until(lock, deadline +
                                             kStdRegexTimeBudget / 4) ==
                std::cv_status::timeout) {
                if (pool.abandoned >= kMaxFallbackWorkers)
                    throw RegexFallbackUnavailable(
                        "regex fallback unavailable: too many "
                        "abandoned matches still running");
                return false;
            }
        }
        ++pool.in_use;  // reserve before spawning, not on timeout
    }
    auto release_slot = [&pool] {
        {
            std::lock_guard<std::mutex> lock(pool.mu);
            --pool.in_use;
        }
        pool.cv.notify_all();
    };
    if (std::chrono::steady_clock::now() >= deadline) {
        release_slot();
        return false;
    }
    auto job = std::make_shared<FallbackJob>();
    job->fn = std::move(fn);
    job->input_size = input_size;

    // One thread, created with the stack the match needs. The
    // previous shape (a std::thread that itself spawned a
    // sized-stack thread) reserved two stacks per worker, up to
    // ~400 MiB of virtual space for a full window, and under a
    // tight address-space limit the inner creation failure
    // surfaced as an exception in the caller.
    bool spawned = false;
#if defined(__unix__) || defined(__APPLE__)
    pthread_t worker{};
    {
        struct SpawnArg {
            std::shared_ptr<FallbackJob> job;
            size_t stack_size;
        };
        struct Trampoline {
            static void* run(void* p) {
                auto* arg = static_cast<SpawnArg*>(p);
                regex_stack_size = arg->stack_size;
                fallback_worker_main(arg->job, true);
                regex_stack_size = 0;
                delete arg;
                return nullptr;
            }
        };
        const size_t needed =
            input_size <= kRegexInlineLimit
                ? 0
                : kRegexStackBase + input_size * kRegexStackPerChar;
        auto* arg = new SpawnArg{job, needed};
        pthread_attr_t attr;
        if (pthread_attr_init(&attr) == 0) {
            // A refused stack size means no worker at all:
            // running the match on a smaller stack is the
            // segfault the sizing exists to prevent.
            if ((needed == 0 ||
                 pthread_attr_setstacksize(&attr, needed) == 0) &&
                pthread_create(&worker, &attr, &Trampoline::run,
                               arg) == 0) {
                spawned = true;
            }
            pthread_attr_destroy(&attr);
        }
        if (!spawned) delete arg;
    }
#else
    std::thread worker;
    try {
        worker = std::thread([job] { fallback_worker_main(job, false); });
        spawned = true;
    } catch (...) {
        spawned = false;
    }
#endif
    if (!spawned) {
        // No worker thread available (address-space limit, thread
        // cap): fail closed. Running inline would give up both
        // the time budget and, on a small caller stack, safety.
        release_slot();
        return false;
    }
    auto join_worker = [&] {
#if defined(__unix__) || defined(__APPLE__)
        pthread_join(worker, nullptr);
#else
        worker.join();
#endif
    };
    auto detach_worker = [&] {
#if defined(__unix__) || defined(__APPLE__)
        pthread_detach(worker);
#else
        worker.detach();
#endif
    };
    std::unique_lock<std::mutex> lock(job->mu);
    if (job->cv.wait_until(lock, deadline, [&] { return job->done; })) {
        bool failed = job->failed;
        lock.unlock();
        join_worker();
        return !failed;
    }
    job->abandoned = true;
    lock.unlock();
    {
        std::lock_guard<std::mutex> pool_lock(pool.mu);
        ++pool.abandoned;
    }
    pool.cv.notify_all();
    detach_worker();
    return false;
}

struct FallbackSearchState {
    std::string window;
    std::regex re;
    bool matched = false;
    RegexMatch m;
};

// One timed std::regex search over text[begin:end). With
// anchored=true the match must start at begin (match_continuous),
// used to re-verify a window-edge candidate with shifted context.
// False when the time budget ran out (state must not be read).
bool fallback_search_window(const std::string& text, size_t begin,
                            size_t end, bool anchored,
                            const std::regex& re, RegexMatch& m,
                            bool& matched,
                            std::chrono::steady_clock::time_point deadline) {
    auto state = std::make_shared<FallbackSearchState>();
    // Include the byte before the window as context and start
    // the search one byte into the copy: match_prev_avail alone
    // tells std::regex the window is not the start of the text
    // but gives it no preceding byte to look at, so \b/\B at the
    // window start were judged as if preceded by a non-word
    // byte regardless of the real text (false \b matches and
    // missed \B matches when the window began mid-word). The
    // match still cannot start before begin.
    const size_t context = begin > 0 ? 1 : 0;
    state->window = text.substr(begin - context, end - begin + context);
    state->re = re;
    auto flags = std::regex_constants::match_flag_type(0);
    if (context) flags |= std::regex_constants::match_prev_avail;
    if (anchored) flags |= std::regex_constants::match_continuous;
    bool completed;
    try {
        completed = run_fallback_timed(
        end - begin + context,
        [state, begin, context, flags] {
            std::smatch sm;
            state->matched = std::regex_search(
                state->window.cbegin() +
                    static_cast<std::ptrdiff_t>(context),
                state->window.cend(), sm, state->re, flags);
            if (state->matched)
                state->m = to_regex_match(sm, static_cast<long>(begin));
        },
        deadline);
    } catch (const RegexFallbackUnavailable&) {
        warn_fallback_unavailable();
        return false;
    }
    if (!completed) return false;
    matched = state->matched;
    if (matched) m = state->m;
    return true;
}
}  // namespace

bool PyRegex::search_match_from(const std::string& text, size_t start,
                                RegexMatch& m) const {
    return search_match_from(text, start, m, nullptr);
}

PyRegex::SearchBudget PyRegex::make_budget(
    size_t text_size, std::chrono::steady_clock::duration deadline) {
    SearchBudget budget;
    budget.steps = LinearRegex::step_budget(text_size);
    budget.has_deadline = true;
    budget.deadline = std::chrono::steady_clock::now() + deadline;
    return budget;
}

bool PyRegex::search_match_from(const std::string& text, size_t start,
                                RegexMatch& m,
                                SearchBudget* budget,
                                bool forbid_empty_at_start) const {
    // The shared deadline bounds every engine's loop, including
    // the linear one (whose per-search cost is linear but which
    // a match-at-a-time loop can still multiply).
    if (budget && budget->has_deadline &&
        std::chrono::steady_clock::now() >= budget->deadline)
        return false;
    if (linear_)
        return linear_->search(
            text, start, m, budget ? &budget->steps : nullptr,
            budget && budget->has_deadline ? &budget->deadline
                                           : nullptr,
            forbid_empty_at_start);
    if (backtrack_)
        return backtrack_->search(
            text, start, m, budget ? &budget->steps : nullptr,
            budget && budget->has_deadline ? &budget->deadline
                                           : nullptr,
            forbid_empty_at_start);
    if (start > text.size()) return false;
    // A match that ends exactly at the window edge while more
    // text follows may be a false match: $ and \b see the window
    // end as the text end, and a greedy tail was cut short.
    // (Counting such matches in a findall loop produced ~262k
    // phantom matches on a long run.) Re-verify the candidate
    // anchored at its start with the window shifted to it, which
    // exposes the real following text; accept only a verified
    // match that no longer touches the edge. A candidate that
    // cannot be verified (starts at the window start, or still
    // touches the shifted edge) is rejected -- a missed match,
    // never a false one -- and a candidate the verification
    // refutes resumes the search just past its start.
    auto deadline = std::chrono::steady_clock::now() +
                    2 * kStdRegexTimeBudget;
    if (budget && budget->has_deadline)
        deadline = std::min(deadline, budget->deadline);
    auto window_deadline = [&deadline] {
        return std::min(std::chrono::steady_clock::now() +
                            kStdRegexTimeBudget,
                        deadline);
    };
    size_t cursor = start;
    for (int attempt = 0; attempt < 64; ++attempt) {
        if (attempt > 0 && std::chrono::steady_clock::now() > deadline)
            return false;
        size_t end = std::min(text.size(), cursor + kStdRegexMaxInput);
        RegexMatch cand;
        bool matched = false;
        if (!fallback_search_window(text, cursor, end, false, *re_, cand,
                                    matched, window_deadline()))
            return false;  // time budget exhausted: no match
        if (!matched) return false;
        size_t pos = static_cast<size_t>(cand.position());
        size_t match_end = pos + static_cast<size_t>(cand.length());
        if (end == text.size() || match_end < end) {
            m = cand;
            return true;
        }
        if (pos == cursor) return false;  // cannot shift to verify
        if (std::chrono::steady_clock::now() > deadline) return false;
        size_t vend = std::min(text.size(), pos + kStdRegexMaxInput);
        RegexMatch verified;
        bool vmatched = false;
        if (!fallback_search_window(text, pos, vend, true, *re_, verified,
                                    vmatched, window_deadline()))
            return false;
        if (vmatched) {
            size_t vend_match = pos +
                                static_cast<size_t>(verified.length());
            if (vend == text.size() || vend_match < vend) {
                m = verified;
                return true;
            }
            return false;  // still touches the edge: unverifiable
        }
        cursor = pos + 1;  // window-edge false match; keep looking
        if (cursor > text.size()) return false;
    }
    return false;
}

bool PyRegex::match(const std::string& text, RegexMatch& m) const {
    if (linear_) return linear_->fullmatch(text, 0, m);
    if (backtrack_) return backtrack_->fullmatch(text, 0, m);
    if (text.size() > kStdRegexMaxInput) return false;
    auto state = std::make_shared<FallbackSearchState>();
    state->window = text;
    state->re = *re_;
    bool completed;
    try {
        completed = run_fallback_timed(
        text.size(),
        [state] {
            std::smatch sm;
            state->matched =
                std::regex_match(state->window, sm, state->re);
            if (state->matched) state->m = to_regex_match(sm, 0);
        },
        std::chrono::steady_clock::now() + kStdRegexTimeBudget);
    } catch (const RegexFallbackUnavailable&) {
        warn_fallback_unavailable();
        return false;
    }
    if (!completed || !state->matched) return false;
    m = state->m;
    return true;
}

bool PyRegex::search(const std::string& text, std::map<std::string, std::string>& groups) const {
    RegexMatch m;
    if (!search_match(text, m)) return false;
    groups.clear();
    for (const auto& kv : name_index_) {
        size_t idx = kv.second;
        if (idx < m.size() && m[idx].matched) {
            groups[kv.first] = m[idx].str();
        }
    }
    return true;
}

std::pair<std::string, int> PyRegex::subn(const std::string& replacement,
                                          const std::string& text) const {
    // The linear and backtracking engines need no extra stack;
    // the std::regex fallback sizes its own worker per search.
    if (!linear_ && !backtrack_ && text.size() > kStdRegexMaxInput)
        throw std::runtime_error("regex input too large to match safely");
    return subn_inner(replacement, text);
}

std::pair<std::string, int> PyRegex::subn_inner(const std::string& replacement,
                                                const std::string& text) const {
    // Manual expansion: std::regex_replace's format language does not
    // cover Python's \g<name> / \N backrefs, so expand them ourselves.
    // The replacement template is parsed and validated once, up
    // front, like Python (an invalid group reference is an error
    // even when nothing matches): \g<name> and \g<number>, \1..\99
    // (two digits when present, so \12 is group 12, not group 1
    // plus a literal '2'), octal escapes (\0, \101), the letter
    // escapes \n \r \t \f \v \a \\, and a backslash before
    // punctuation kept literally. Unknown letter escapes, unknown
    // group names/numbers and a trailing backslash throw
    // std::invalid_argument; a group that did not participate
    // expands to nothing.
    size_t group_count = linear_ ? linear_->group_count()
                         : backtrack_ ? backtrack_->group_count()
                                      : re_->mark_count();
    struct Piece {
        long group;          // >= 0: capture index; -1: literal
        std::string literal;
    };
    std::vector<Piece> tmpl;
    auto add_literal = [&](std::string_view s) {
        if (s.empty()) return;
        if (!tmpl.empty() && tmpl.back().group < 0)
            tmpl.back().literal += s;
        else
            tmpl.push_back({-1, std::string(s)});
    };
    auto add_group = [&](size_t idx) {
        if (idx > group_count)
            throw std::invalid_argument("invalid group reference " +
                                        std::to_string(idx) +
                                        " in replacement");
        tmpl.push_back({static_cast<long>(idx), {}});
    };
    for (size_t i = 0; i < replacement.size();) {
        if (replacement[i] != '\\') {
            size_t j = replacement.find('\\', i);
            if (j == std::string::npos) j = replacement.size();
            add_literal(std::string_view(replacement).substr(i, j - i));
            i = j;
            continue;
        }
        if (i + 1 >= replacement.size())
            throw std::invalid_argument(
                "bad escape (end of replacement)");
        char esc = replacement[i + 1];
        if (esc == 'g') {
            if (i + 2 >= replacement.size() || replacement[i + 2] != '<')
                throw std::invalid_argument(
                    "bad escape \\g in replacement");
            size_t close = replacement.find('>', i + 3);
            if (close == std::string::npos)
                throw std::invalid_argument(
                    "missing >, unterminated name in replacement");
            std::string name =
                replacement.substr(i + 3, close - (i + 3));
            if (name.empty())
                throw std::invalid_argument(
                    "missing group name in replacement");
            bool numeric = std::all_of(
                name.begin(), name.end(),
                [](unsigned char c) { return c >= '0' && c <= '9'; });
            if (numeric) {
                size_t idx = 0;
                for (char c : name) {
                    idx = idx * 10 + static_cast<size_t>(c - '0');
                    if (idx > group_count) break;
                }
                add_group(idx);
            } else {
                auto it = name_index_.find(name);
                if (it == name_index_.end())
                    throw std::invalid_argument("unknown group name '" +
                                                name +
                                                "' in replacement");
                add_group(it->second);
            }
            i = close + 1;
            continue;
        }
        if (esc >= '0' && esc <= '9') {
            // Octal when the first digit is 0 or three octal
            // digits follow (\101 is 'A'); otherwise a group
            // reference of one or two digits.
            bool three_octal =
                i + 3 < replacement.size() &&
                replacement[i + 1] >= '0' && replacement[i + 1] <= '7' &&
                replacement[i + 2] >= '0' && replacement[i + 2] <= '7' &&
                replacement[i + 3] >= '0' && replacement[i + 3] <= '7';
            if (esc == '0' || three_octal) {
                size_t value = 0;
                size_t digits = 0;
                while (digits < 3 && i + 1 + digits < replacement.size() &&
                       replacement[i + 1 + digits] >= '0' &&
                       replacement[i + 1 + digits] <= '7') {
                    value = value * 8 +
                            static_cast<size_t>(
                                replacement[i + 1 + digits] - '0');
                    ++digits;
                }
                if (value > 0xFF)
                    throw std::invalid_argument(
                        "octal escape value outside of range "
                        "0-0o377 in replacement");
                char byte = static_cast<char>(value);
                add_literal(std::string_view(&byte, 1));
                i += 1 + digits;
                continue;
            }
            size_t idx = static_cast<size_t>(esc - '0');
            size_t advance = 2;
            if (i + 2 < replacement.size() &&
                replacement[i + 2] >= '0' &&
                replacement[i + 2] <= '9') {
                idx = idx * 10 +
                      static_cast<size_t>(replacement[i + 2] - '0');
                advance = 3;
            }
            add_group(idx);
            i += advance;
            continue;
        }
        const char* decoded = nullptr;
        switch (esc) {
            case 'n': decoded = "\n"; break;
            case 'r': decoded = "\r"; break;
            case 't': decoded = "\t"; break;
            case 'f': decoded = "\f"; break;
            case 'v': decoded = "\v"; break;
            case 'a': decoded = "\a"; break;
            case '\\': decoded = "\\"; break;
            default: break;
        }
        if (decoded) {
            add_literal(decoded);
        } else if ((esc >= 'a' && esc <= 'z') ||
                   (esc >= 'A' && esc <= 'Z')) {
            throw std::invalid_argument(std::string("bad escape \\") +
                                        esc + " in replacement");
        } else {
            // Backslash before punctuation stays literal.
            add_literal(std::string_view(replacement).substr(i, 2));
        }
        i += 2;
    }
    // The expanded bytes are charged against a cap before they
    // are materialised: a replacement repeating a capture
    // (\1\1\1...) over a large match otherwise expands without
    // bound (measured shape: ~10 GiB from a webpage-sized
    // field). Pieces are summed first, so refusing an
    // expansion allocates nothing large. Exhausting the cap
    // stops the substitution and returns what was done so far
    // plus the untouched rest, the same fail-closed shape as
    // exhausting the step budget.
    const size_t expansion_cap =
        std::max<size_t>(size_t(16) << 20, text.size() * 2);
    size_t expansion_used = 0;
    auto expand = [&](const RegexMatch& m)
        -> std::optional<std::string> {
        size_t total = 0;
        for (const Piece& piece : tmpl) {
            size_t size = piece.group >= 0
                              ? (static_cast<size_t>(piece.group) <
                                         m.size() &&
                                 m[static_cast<size_t>(piece.group)]
                                     .matched
                                     ? m[static_cast<size_t>(piece.group)]
                                           .text.size()
                                     : 0)
                              : piece.literal.size();
            total += size;
            if (total > expansion_cap - expansion_used)
                return std::nullopt;
        }
        std::string out;
        out.reserve(total);
        for (const Piece& piece : tmpl) {
            if (piece.group >= 0) {
                size_t idx = static_cast<size_t>(piece.group);
                if (idx < m.size() && m[idx].matched)
                    out += m[idx].text;
            } else {
                out += piece.literal;
            }
        }
        expansion_used += total;
        return out;
    };
    std::string out;
    int n = 0;
    size_t last = 0;
    RegexMatch m;
    // One allowance for the whole substitution: steps sized to
    // the text, and a wall-clock deadline. Per-search budgets
    // reset on every match, so a pattern that is expensive at
    // every position (measured: (?:(a+)\1b)|a over 4000 a's
    // took 3.4 s, one fresh budget per substituted character)
    // was unbounded in total. Exhausting the allowance stops
    // the substitution and returns what was done so far, the
    // same fail-closed shape as a single search exhausting
    // its budget.
    SearchBudget budget = make_budget(text.size());
    // Python scanner rule: after an empty match, the next
    // match may not be empty at the same offset, but a
    // non-empty match starting there still counts (|a on
    // "ba" substitutes the empty match at 1 and then the
    // 'a'; advancing one character instead, as this used to,
    // skipped the 'a'). The budgeted engines express that
    // directly; the std::regex fallback cannot, so it keeps
    // the advance-one-character behaviour.
    bool forbid_empty = false;
    // The scanner advances by character, and Python's
    // character is a codepoint: after an empty match at the
    // start of a multi-byte UTF-8 sequence, the next empty
    // match belongs after the whole sequence, not between
    // its bytes (x* substituted into a three-byte character
    // inserted the replacement between every byte, producing
    // invalid UTF-8). A non-empty match starting at the same
    // offset still counts, as the scanner rule requires; an
    // empty match the search reports inside the sequence is
    // skipped and the scan resumes after it. (A pattern that
    // itself matches part of a sequence -- '.' is one byte
    // in these engines -- still can; that is the engines'
    // documented byte semantics.)
    auto utf8_len = [&text](size_t pos) {
        unsigned char lead = static_cast<unsigned char>(text[pos]);
        size_t len = lead >= 0xF0 ? 4 : lead >= 0xE0 ? 3
                     : lead >= 0xC2 ? 2 : 1;
        if (pos + len > text.size()) return size_t(1);
        for (size_t k = 1; k < len; ++k)
            if ((static_cast<unsigned char>(text[pos + k]) & 0xC0) !=
                0x80)
                return size_t(1);
        return len;
    };
    size_t scan = 0;
    size_t empty_at = 0;
    while (std::chrono::steady_clock::now() < budget.deadline &&
           search_match_from(text, scan, m, &budget, forbid_empty)) {
        if (forbid_empty && m.length() == 0 &&
            static_cast<size_t>(m.position()) > empty_at &&
            static_cast<size_t>(m.position()) <
                empty_at + utf8_len(empty_at)) {
            scan = empty_at + utf8_len(empty_at);
            forbid_empty = false;
            continue;
        }
        std::optional<std::string> expanded = expand(m);
        if (!expanded) break;  // expansion cap: keep the rest as-is
        out += text.substr(last, static_cast<size_t>(m.position()) - last);
        out += *expanded;
        last = static_cast<size_t>(m.position()) + m.length();
        scan = last;
        ++n;
        if (m.length() == 0) {
            if (last >= text.size()) break;
            if (fallback()) {
                size_t len = utf8_len(last);
                out += text.substr(last, len);
                last += len;
                scan = last;
                forbid_empty = false;
            } else {
                empty_at = last;
                forbid_empty = true;
            }
        } else {
            forbid_empty = false;
        }
    }
    out += text.substr(last);
    return {out, n};
}
namespace {

// Python repr() of a str, for the screen/debug messages that use
// {value!r} upstream: single quotes unless the value contains a
// single quote but no double quote, backslash/newline/tab escapes,
// other control bytes as \xNN. Non-ASCII (UTF-8) passes through,
// like Python's printable-Unicode repr.
std::string py_repr(const std::string& s) {
    char quote = '\'';
    if (s.find('\'') != std::string::npos &&
        s.find('"') == std::string::npos)
        quote = '"';
    std::string out(1, quote);
    for (unsigned char c : s) {
        if (c == quote || c == '\\') {
            out += '\\';
            out += static_cast<char>(c);
        } else if (c == '\n') {
            out += "\\n";
        } else if (c == '\r') {
            out += "\\r";
        } else if (c == '\t') {
            out += "\\t";
        } else if (c < 0x20 || c == 0x7f) {
            char buf[8];
            std::snprintf(buf, sizeof buf, "\\x%02x", c);
            out += buf;
        } else {
            out += static_cast<char>(c);
        }
    }
    out += quote;
    return out;
}

// Python str() of an info value for the evaluate_outtmpl fallback:
// bool is True/False (not 1/0 or NA), containers use repr form.
std::string py_str_value(const Value& v) {
    if (v.is_string()) return v.as_string();
    if (v.is_bool()) return v.as_bool() ? "True" : "False";
    if (v.is_number()) return v.dump();
    if (v.is_array()) {
        std::string out = "[";
        bool first = true;
        for (const auto& item : v.as_array()) {
            if (!first) out += ", ";
            first = false;
            out += item.is_string() ? py_repr(item.as_string())
                                    : py_str_value(item);
        }
        return out + "]";
    }
    if (v.is_object()) {
        std::string out = "{";
        bool first = true;
        for (const auto& [k, item] : v.as_object()) {
            if (!first) out += ", ";
            first = false;
            out += py_repr(k) + ": " +
                   (item.is_string() ? py_repr(item.as_string())
                                     : py_str_value(item));
        }
        return out + "}";
    }
    return "NA";  // None: evaluate_outtmpl's default NA
}

// Python re.compile rejects duplicate group names and names that
// are not identifiers, and does not accept the (?<name>...) form
// at all. PyRegex itself stays lenient because extractor ports
// rely on it (e.g. merged alternations reusing (?P<mid>...)), so
// the check lives here, on the user-supplied metadata actions,
// where validate_action must raise like upstream. Non-ASCII name
// bytes are accepted as an approximation of str.isidentifier()
// (the same approximation is_word_char makes for \w); every
// ASCII violation (empty, digit-led, punctuation) is caught.
void validate_metadata_groups(const PyRegex& re,
                              const std::string& pattern) {
    std::map<std::string, bool> seen;
    for (const std::string& name : re.group_names()) {
        bool bad = name.empty() ||
                   (name[0] >= '0' && name[0] <= '9');
        for (unsigned char c : name) {
            if (c < 0x80 && !is_word_char(c)) bad = true;
        }
        if (bad)
            throw std::invalid_argument("bad character in group name '" +
                                        name + "'");
        if (seen.count(name))
            throw std::invalid_argument("redefinition of group name '" +
                                        name + "'");
        seen[name] = true;
    }
    // (?<name>...) outside escapes/character classes.
    bool in_class = false;
    for (size_t i = 0; i + 2 < pattern.size(); ++i) {
        char c = pattern[i];
        if (c == '\\') {
            ++i;
            continue;
        }
        if (in_class) {
            if (c == ']') in_class = false;
            continue;
        }
        if (c == '[') {
            in_class = true;
            continue;
        }
        if (c == '(' && pattern[i + 1] == '?' && pattern[i + 2] == '<' &&
            i + 3 < pattern.size() && pattern[i + 3] != '=' &&
            pattern[i + 3] != '!')
            throw std::invalid_argument(
                "unknown extension ?< in metadata regex");
    }
}

}  // namespace

std::string MetadataParserPP::format_to_regex(const std::string& fmt) {
    if (fullmatch_word(fmt)) {
        return "(?s)(?P<" + fmt + ">.+)";
    }
    size_t fb = 0, fe = 0;
    std::string field;
    if (find_outtmpl_field(fmt, 0, fb, fe, field) == std::string::npos) {
        return fmt;
    }
    std::string regex;
    size_t lastpos = 0;
    size_t from = 0;
    while (find_outtmpl_field(fmt, from, fb, fe, field) != std::string::npos) {
        regex += py_re_escape(fmt.substr(lastpos, fb - lastpos));
        regex += "(?P<" + field + ">.+)";
        lastpos = fe;
        from = fe;
    }
    if (lastpos < fmt.size()) regex += py_re_escape(fmt.substr(lastpos));
    return regex;
}

std::string MetadataParserPP::field_to_template(const std::string& tmpl) {
    // re.match(r'[a-zA-Z_]+$', tmpl): '$' also matches just before
    // a single trailing newline, so "title\n" is a plain field
    // name upstream and becomes "%(title\n)s".
    std::string core = tmpl;
    if (!core.empty() && core.back() == '\n') core.pop_back();
    bool plain = !core.empty();
    for (unsigned char c : core) {
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_')) plain = false;
    }
    if (plain) return "%(" + tmpl + ")s";
    // YoutubeDL.validate_outtmpl is core; the injected validator stands in.
    // The validator lives on the instance, so the static path accepts.
    return tmpl;
}

MetadataParserPP::Action MetadataParserPP::interpretter(const std::string& inp,
                                                        const std::string& out) {
    std::string tmpl = field_to_template(inp);
    if (validator_) {
        std::optional<std::string> err = validator_(tmpl);
        if (err) throw std::invalid_argument(*err);
    }
    PyRegex out_re(format_to_regex(out));
    validate_metadata_groups(out_re, out_re.pattern());
    std::string repr = "interpret(" + inp + ", " + out + ")";
    return Action{[this, tmpl, out_re, inp, out](Value& info) {
                      std::string data;
                      if (ydl_ && ydl_->evaluate_outtmpl) {
                          data = ydl_->evaluate_outtmpl(tmpl, info);
                      } else {
                          data = evaluate_outtmpl_fallback(tmpl, info);
                      }
                      write_debug("Searching for " + py_repr(out_re.pattern()) +
                                  " in " + py_repr(tmpl));
                      std::map<std::string, std::string> groups;
                      if (!out_re.search(data, groups)) {
                          to_screen("Could not interpret " + py_repr(inp) +
                                    " as " + py_repr(out));
                          return;
                      }
                      // groupdict() order is definition order, not
                      // alphabetical: info insertion order and the
                      // Parsed messages follow it upstream.
                      for (const std::string& attr : out_re.group_names()) {
                          auto it = groups.find(attr);
                          if (it == groups.end()) continue;
                          info.set(attr, Value(it->second));
                          to_screen("Parsed " + attr + " from " +
                                    py_repr(tmpl) + ": " +
                                    py_repr(it->second));
                      }
                  },
                  repr};
}

MetadataParserPP::Action MetadataParserPP::replacer(const std::string& field,
                                                    const std::string& search,
                                                    const std::string& replace) {
    PyRegex search_re(search);
    validate_metadata_groups(search_re, search);
    std::string repr = "replace(" + field + ", " + search + ", " + replace + ")";
    return Action{[this, field, search_re, search, replace](Value& info) {
                      const Value* val = info.find(field);
                      if (!val || val->is_null()) {
                          to_screen("Video does not have a " + field);
                          return;
                      }
                      if (!val->is_string()) {
                          // type(val).__name__: numbers are doubles
                          // here, and integral ones dump as ints
                          // (infodict.hpp), so they report as int.
                          const char* type_name =
                              val->is_bool()    ? "bool"
                              : val->is_array() ? "list"
                              : val->is_object()
                                  ? "dict"
                                  : (std::isfinite(val->as_number()) &&
                                     val->as_number() ==
                                         std::trunc(val->as_number()))
                                        ? "int"
                                        : "float";
                          report_warning("Cannot replace in field " + field +
                                         " since it is a " + type_name);
                          return;
                      }
                      write_debug("Replacing all " + py_repr(search) + " in " +
                                  field + " with " + py_repr(replace));
                      auto [replaced, n] = search_re.subn(replace, val->as_string());
                      info.set(field, Value(replaced));
                      if (n) {
                          to_screen("Changed " + field + " to: " + replaced);
                      } else {
                          to_screen("Did not find " + py_repr(search) +
                                    " in " + field);
                      }
                  },
                  repr};
}

void MetadataParserPP::validate_action(ActionKind kind, const std::vector<std::string>& args) {
    MetadataParserPP tmp(nullptr, {});
    if (kind == ActionKind::Interpret) {
        if (args.size() != 2) throw std::invalid_argument("INTERPRET needs (from, to)");
        (void)tmp.interpretter(args[0], args[1]);
    } else {
        if (args.size() != 3) throw std::invalid_argument("REPLACE needs (field, search, replace)");
        (void)tmp.replacer(args[0], args[1], args[2]);
    }
}

MetadataParserPP::MetadataParserPP(
    PpYdl* ydl, std::vector<std::pair<ActionKind, std::vector<std::string>>> actions)
    : PostProcessor(ydl, "MetadataParser") {
    for (const auto& [kind, args] : actions) {
        if (kind == ActionKind::Interpret) {
            if (args.size() != 2) throw std::invalid_argument("INTERPRET needs (from, to)");
            actions_.push_back(interpretter(args[0], args[1]));
        } else {
            if (args.size() != 3) throw std::invalid_argument("REPLACE needs (field, search, replace)");
            actions_.push_back(replacer(args[0], args[1], args[2]));
        }
    }
}

std::pair<std::vector<std::string>, Value> MetadataParserPP::run_impl(Value info) {
    for (auto& a : actions_) a.fn(info);
    return {{}, std::move(info)};
}

std::string MetadataParserPP::evaluate_outtmpl_fallback(const std::string& tmpl,
                                                        const Value& info) {
    // Minimal %(field)s substitution (Python's default NA is 'NA').
    std::string out;
    size_t last = 0, fb = 0, fe = 0;
    std::string field;
    while (find_outtmpl_field(tmpl, last, fb, fe, field) != std::string::npos) {
        out += tmpl.substr(last, fb - last);
        const Value* v = info.find(field);
        // %(field)s is str(value); missing/None is the NA default.
        out += v ? py_str_value(*v) : "NA";
        last = fe;
    }
    out += tmpl.substr(last);
    return out;
}

std::pair<std::string, std::string> MetadataFromFieldPP::to_action(const std::string& f) {
    // r'(?s)(?P<in>.*?)(?<!\\):(?P<out>.+)$': first ':' not preceded by '\'.
    for (size_t i = 0; i < f.size(); ++i) {
        if (f[i] == ':' && (i == 0 || f[i - 1] != '\\')) {
            std::string in = f.substr(0, i);
            std::string out = f.substr(i + 1);
            if (out.empty()) break;  // (.+) must match at least one char
            std::string unescaped;
            for (size_t j = 0; j < in.size(); ++j) {
                if (in[j] == '\\' && j + 1 < in.size() && in[j + 1] == ':') {
                    unescaped += ':';
                    ++j;
                } else {
                    unescaped += in[j];
                }
            }
            return {unescaped, out};
        }
    }
    throw std::invalid_argument("it should be FROM:TO, not '" + f + "'");
}

MetadataFromFieldPP::MetadataFromFieldPP(PpYdl* ydl, std::vector<std::string> formats)
    : MetadataParserPP(ydl, {}) {
    pp_name_ = "MetadataFromField";
    for (const auto& f : formats) {
        auto [in, out] = to_action(f);
        actions_.push_back(interpretter(in, out));
    }
}

MetadataFromTitlePP::MetadataFromTitlePP(PpYdl* ydl, const std::string& titleformat)
    : MetadataParserPP(ydl, {}) {
    pp_name_ = "MetadataFromTitle";
    actions_.push_back(interpretter("title", titleformat));
    deprecation_warning("yt_dlp.postprocessor.MetadataFromTitlePP is deprecated "
                        "and may be removed in a future version. Use "
                        "yt_dlp.postprocessor.MetadataFromFieldPP instead");
}

}  // namespace ytdlp
