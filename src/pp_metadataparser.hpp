// Port of yt_dlp/postprocessor/metadataparser.py (128 lines).
// Python's `re` is translated to ECMAScript syntax by the small
// PyRegex helper below and executed on the linear-time Pike VM in
// linear_regex.hpp (std::regex's recursive backtracker segfaults
// on long greedy runs and hangs on nested quantifiers).
// Backreference patterns run on a step-budgeted backtracking VM
// in the same header; std::regex remains only for patterns both
// engines reject, over a capped input window. Differences
// from Python (deliberate):
//  - (?P<name>...) named groups become plain captures (names are
//    tracked separately); (?s) is honoured by rewriting '.' to
//    [\s\S]; (?i) maps to std::regex::icase. Lookbehind (?<!...),
//    (?m) and other constructs std::regex cannot express throw
//    std::invalid_argument at compile time.
//  - field_to_template() validates through an injected validator
//    (YoutubeDL.validate_outtmpl is core); the default validator
//    accepts everything.
//  - evaluate_outtmpl() is core too; when PpYdl has no callback, a
//    minimal %(field)s substitution is used as a fallback.
//  - MetadataFromFieldPP.to_action() is implemented by scanning for
//    the first unescaped ':' instead of the lookbehind regex, which
//    std::regex cannot express.
#pragma once

#include <chrono>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <regex>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "infodict.hpp"
#include "linear_regex.hpp"
#include "postprocessor.hpp"
#include "regex_stack.hpp"

namespace ytdlp {

// ---- Python `re` -> std::regex (ECMAScript) ----

// Compiled Python-style regex: linear-time engine (std::regex
// fallback for backreferences) + ordered group names.
// The std::regex fallback slot pool is exhausted by abandoned
// (timed-out) workers. Raised inside the fallback runner and
// converted by the bool/subn APIs below to a warned no-match /
// partial result, so one poisoned pattern cannot take down an
// unrelated extraction that happens to need the fallback.
struct RegexFallbackUnavailable : std::runtime_error {
    using std::runtime_error::runtime_error;
};

class PyRegex {
public:
    // Allowance shared across the searches of one findall/subn/
    // hidden-inputs loop: backtracking-VM steps, and a wall-clock
    // deadline for the std::regex fallback (and for the loop
    // itself). Without it each search got a fresh budget and a
    // loop over many positions was unbounded in total even
    // though every single search was bounded.
    struct SearchBudget {
        size_t steps = 0;
        bool has_deadline = false;
        std::chrono::steady_clock::time_point deadline{};
    };
    // One budget sized to the text being scanned as a whole.
    // The step allowance is the same for every caller; the
    // wall-clock deadline defaults to subn's, while findall-style
    // scans over a whole page pass a longer one (their step
    // allowance still bounds backtracking work, and the fallback
    // pool still bounds abandoned workers).
    static SearchBudget make_budget(
        size_t text_size,
        std::chrono::steady_clock::duration deadline =
            std::chrono::seconds(4));
    // Throws std::invalid_argument on unsupported constructs.
    explicit PyRegex(const std::string& pattern);
    // Pattern-keyed cache: compiling std::regex dominates dispatch
    // (955 extractors x suitable()), so identical patterns share one
    // compiled PyRegex. Failures are cached and rethrown as-is.
    static std::shared_ptr<const PyRegex> cached(const std::string& pattern);
    const std::vector<std::string>& group_names() const { return names_; }
    // Absolute (1-based) capture index of a named group, if it exists.
    std::optional<size_t> group_index(const std::string& name) const;
    const std::string& pattern() const { return pattern_; }

    // re.search: leftmost match; returns the named groups that
    // participated (None groups dropped, like filter_dict(groupdict())).
    // Empty map + false when there is no match.
    bool search(const std::string& text, std::map<std::string, std::string>& groups) const;
    // re.search with full positional groups: fills the RegexMatch
    // (group 0 is the whole match, groups 1..n are the captures in
    // order). False when there is no match. Used by
    // extractor_common._search_regex, which needs positional /
    // first-non-null group semantics.
    bool search_match(const std::string& text, RegexMatch& m) const;
    // re.search starting at a byte offset (anchors/\b still see
    // the whole text). For findall-style loops without copying
    // the remaining text each iteration.
    bool search_match_from(const std::string& text, size_t start,
                           RegexMatch& m) const;
    // As above, deducting from a shared SearchBudget (make_budget)
    // so a findall-style loop is bounded in total, not per match.
    // Exhausting the budget reports no match.
    // forbid_empty_at_start is the Python findall/subn scanner
    // rule after an empty match (see LinearRegex::search); the
    // std::regex fallback cannot express it and ignores it, so
    // loops over a fallback pattern must advance past an empty
    // match themselves (fallback() below).
    bool search_match_from(const std::string& text, size_t start,
                           RegexMatch& m, SearchBudget* budget,
                           bool forbid_empty_at_start = false) const;
    // re.fullmatch with full positional groups (whole text must match).
    bool match(const std::string& text, RegexMatch& m) const;
    // True when this pattern runs on the linear-time engine
    // (false = backtracking VM, e.g. backreferences, or the
    // capped std::regex fallback).
    bool linear() const { return linear_.has_value(); }
    // True when neither budgeted engine accepted the pattern
    // and it runs on the capped std::regex fallback.
    bool fallback() const { return re_.has_value(); }
    // re.subn: returns (new_string, number_of_substitutions).
    std::pair<std::string, int> subn(const std::string& replacement,
                                     const std::string& text) const;

private:
    std::pair<std::string, int> subn_inner(const std::string& replacement,
                                           const std::string& text) const;
    std::string pattern_;
    std::vector<std::string> names_;
    // Named group -> absolute capture index (1-based).
    std::map<std::string, size_t> name_index_;
    std::string translated_;
    bool icase_ = false;
    // Compiled once in the constructor; search/match/subn reuse it
    // instead of recompiling on every call. Exactly one of these
    // is set, in this preference order.
    std::optional<LinearRegex> linear_;
    std::optional<LinearRegex> backtrack_;
    std::optional<std::regex> re_;
};

// re.escape (Python 3.7+: only ASCII punctuation is escaped).
std::string py_re_escape(const std::string& s);

class MetadataParserPP : public PostProcessor {
public:
    struct Action {
        std::function<void(Value&)> fn;
        std::string repr;
    };
    enum class ActionKind { Interpret, Replace };

    // actions: list of (kind, args...). INTERPRET takes (from, to),
    // REPLACE takes (field, search, replace).
    MetadataParserPP(PpYdl* ydl, std::vector<std::pair<ActionKind, std::vector<std::string>>> actions);
    // validate_action(kind, args...): throws like the constructor.
    static void validate_action(ActionKind kind, const std::vector<std::string>& args);

    static std::string field_to_template(const std::string& tmpl);
    static std::string format_to_regex(const std::string& fmt);

    // Action factories (MetadataParserPP.Actions in Python).
    Action interpretter(const std::string& inp, const std::string& out);
    Action replacer(const std::string& field, const std::string& search,
                    const std::string& replace);

    std::pair<std::vector<std::string>, Value> run_impl(Value info) override;

    // Injected outtmpl validator (YoutubeDL.validate_outtmpl); returns
    // an error string or nullopt when the template is valid.
    using OuttmplValidator = std::function<std::optional<std::string>(const std::string&)>;
    void set_outtmpl_validator(OuttmplValidator v) { validator_ = std::move(v); }

protected:
    std::vector<Action> actions_;
    OuttmplValidator validator_;

    // Minimal %(field)s fallback when PpYdl has no evaluate_outtmpl.
    std::string evaluate_outtmpl_fallback(const std::string& tmpl, const Value& info);
};

class MetadataFromFieldPP : public MetadataParserPP {
public:
    MetadataFromFieldPP(PpYdl* ydl, std::vector<std::string> formats);
    // 'FROM:TO' with '\:' escaping, like the Python regex
    // r'(?s)(?P<in>.*?)(?<!\\):(?P<out>.+)$'.
    static std::pair<std::string, std::string> to_action(const std::string& f);
};

// Deprecated alias (Python: MetadataFromTitlePP).
class MetadataFromTitlePP : public MetadataParserPP {
public:
    MetadataFromTitlePP(PpYdl* ydl, const std::string& titleformat);
};

}  // namespace ytdlp
