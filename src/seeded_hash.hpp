#pragma once

#include <cstddef>
#include <random>
#include <string>
#include <string_view>

namespace ytdlp {

// Randomly seeded string hash for maps keyed by untrusted
// input (JSON keys, devalue slots, regex patterns, XML
// names). std::hash<string> is deterministic, so crafted
// keys flood one bucket and turn lookups quadratic
// (393 KiB / 30000 names took 10.7 s vs 0.024 s seeded).
// One seed per process; transparent so string_view keys
// hash identically to the same string.
// The seed initializer lives in its own noinline function:
// std::random_device construction needs a multi-KiB stack frame
// (5,072 bytes at -O3 with libstdc++), and when the lambda was
// inlined into operator() that frame was reserved by every
// caller -- including each level of the recursive JSON parser,
// which segfaulted on the Windows/MSYS default main-thread
// stack (~1-2 MiB) at its 512-deep nesting cap instead of
// throwing. Here the fat frame exists once, on first use.
#if defined(__GNUC__) || defined(__clang__)
__attribute__((noinline))
#endif
inline size_t seeded_string_hash_seed() {
    static const size_t seed = [] {
        std::random_device rd;
        return (static_cast<size_t>(rd()) << 32) ^ rd();
    }();
    return seed;
}

struct SeededStringHash {
    using is_transparent = void;
    size_t operator()(std::string_view s) const {
        size_t h = seeded_string_hash_seed() ^ s.size();
        for (unsigned char c : s) {
            h ^= c;
            h *= 1099511628211ull;
            h ^= h >> 29;
        }
        return h;
    }
    size_t operator()(const std::string& s) const {
        return (*this)(std::string_view(s));
    }
};

}  // namespace ytdlp
