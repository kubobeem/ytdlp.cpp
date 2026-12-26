#pragma once

#include <cstddef>
#include <functional>

namespace ytdlp {

// Hard cap on the input size run_with_regex_stack will size a
// stack for. The stack allowance is ~1.5 KiB per input character
// (see below), so an uncapped 64 MiB webpage would reserve tens
// of GiB of stack and, on a long quantifier run, actually touch
// a large fraction of it. Inputs above the cap are rejected with
// std::runtime_error; callers that search long text must window
// or truncate before calling (PyRegex's std::regex fallback does)
// or use the linear/backtracking engines, which need no stack.
constexpr size_t kRegexStackMaxInput = size_t(1) << 20;

// Run fn() with enough stack for std::regex matching over a text of
// input_size characters. libstdc++'s matcher recurses roughly once
// per character a quantifier consumes (measured ~0.3 KiB/char for a
// plain greedy run, ~1.3 KiB/char for a quantified alternation), so
// matching attacker-controlled text on a default 8 MiB stack
// segfaults around 10-30k characters. Small inputs, and callers
// already running on a large enough stack (e.g. the CLI worker
// thread), run inline; larger ones run on a short-lived thread whose
// stack is sized to the input (virtual reservation, committed on
// touch). Exceptions from fn() are rethrown in the caller.
//
// Failure policy: if a thread with the full required stack cannot
// be created, this throws std::runtime_error instead of retrying
// on a smaller stack -- a half-sized stack is exactly the
// segfault this exists to prevent. It likewise throws when
// input_size exceeds kRegexStackMaxInput.
//
// YTDLP_CPP_NO_BIG_STACK (any value, including empty) opts out of
// the sized-stack thread entirely, here and for the CLI worker
// thread: matching then runs inline on the caller's stack, which
// restores the segfault risk on long quantifier runs. It is meant
// for address-space-constrained environments that accept that
// risk; the input cap above still applies.
void run_with_regex_stack(size_t input_size, const std::function<void()>& fn);

}  // namespace ytdlp
