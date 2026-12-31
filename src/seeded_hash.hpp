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
struct SeededStringHash {
    using is_transparent = void;
    size_t operator()(std::string_view s) const {
        static const size_t seed = [] {
            std::random_device rd;
            return (static_cast<size_t>(rd()) << 32) ^ rd();
        }();
        size_t h = seed ^ s.size();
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
