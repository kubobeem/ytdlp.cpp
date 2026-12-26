#pragma once

#include <cstddef>
#include <functional>

namespace ytdlp {

// Run fn() with enough stack for std::regex matching over a text of
// input_size characters. libstdc++'s matcher recurses roughly once
// per character a quantifier consumes (measured ~0.3 KiB/char for a
// plain greedy run, ~1.3 KiB/char for a quantified alternation), so
// matching attacker-controlled text on a default 8 MiB stack
// segfaults around 10-30k characters. Small inputs, and callers
// already running on a large enough stack (e.g. the CLI worker
// thread), run inline; larger ones run on a short-lived thread whose
// stack is sized to the input (virtual reservation, committed on
// touch). Exceptions from fn() are rethrown in the caller. Throws
// std::runtime_error when no sufficiently large stack can be created
// rather than risking the overflow. YTDLP_CPP_NO_BIG_STACK=1 opts
// out, like the CLI worker thread.
void run_with_regex_stack(size_t input_size, const std::function<void()>& fn);

}  // namespace ytdlp
