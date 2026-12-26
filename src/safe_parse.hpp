// Non-throwing numeric parsers for untrusted text (extractor pages,
// manifests, cookie files, user options).
//
// std::stoi/stoll/stod throw std::invalid_argument / std::out_of_range;
// in extractor code those exceptions escape as crashes or opaque
// failures on malformed site data. The helpers here never throw:
//
//  - parse_ll / parse_double: strict full-consume parse, nullopt on
//    any invalid character, overflow, or non-finite result. Use when
//    the caller can treat "not a number" as missing data.
//  - safe_stoll / safe_stoi / safe_stod: drop-in replacements with
//    the std::sto* signatures for call sites that already validated
//    the shape with a regex (digit groups etc.). Invalid input yields
//    0, overflow clamps to the type's range, and *used (when given)
//    reports the consumed length exactly like std::sto* (0 when no
//    conversion was performed).
#pragma once

#include <cerrno>
#include <cmath>
#include <cstddef>
#include <cstdlib>
#include <limits>
#include <optional>
#include <string>
#include <string_view>

namespace ytdlp {

// Strict base-10 (or `base`) integer parse of the whole string.
// Leading/trailing whitespace is NOT skipped; trim first if needed.
inline std::optional<long long> parse_ll(std::string_view s, int base = 10) {
    if (s.empty()) return std::nullopt;
    size_t i = 0;
    bool neg = false;
    if (s[i] == '+' || s[i] == '-') {
        neg = s[i] == '-';
        ++i;
    }
    if (base == 16 && i + 1 < s.size() && s[i] == '0' &&
        (s[i + 1] == 'x' || s[i + 1] == 'X'))
        i += 2;
    if (i >= s.size()) return std::nullopt;
    const unsigned long long limit =
        neg ? static_cast<unsigned long long>(
                  (std::numeric_limits<long long>::max)()) + 1ULL
            : static_cast<unsigned long long>(
                  (std::numeric_limits<long long>::max)());
    unsigned long long acc = 0;
    bool any = false;
    for (; i < s.size(); ++i) {
        char c = s[i];
        int digit;
        if (c >= '0' && c <= '9') digit = c - '0';
        else if (c >= 'a' && c <= 'z') digit = c - 'a' + 10;
        else if (c >= 'A' && c <= 'Z') digit = c - 'A' + 10;
        else return std::nullopt;
        if (digit >= base) return std::nullopt;
        any = true;
        if (acc > (limit - static_cast<unsigned long long>(digit)) /
                      static_cast<unsigned long long>(base))
            return std::nullopt;  // overflow
        acc = acc * static_cast<unsigned long long>(base) +
              static_cast<unsigned long long>(digit);
    }
    if (!any) return std::nullopt;
    if (neg) {
        if (acc == limit) return (std::numeric_limits<long long>::min)();
        return -static_cast<long long>(acc);
    }
    return static_cast<long long>(acc);
}

inline std::optional<int> parse_int(std::string_view s, int base = 10) {
    auto v = parse_ll(s, base);
    if (!v || *v < (std::numeric_limits<int>::min)() ||
        *v > (std::numeric_limits<int>::max)())
        return std::nullopt;
    return static_cast<int>(*v);
}

// Strict double parse of the whole string; rejects inf/nan spellings
// and overflow to infinity. Accepts what strtod accepts otherwise
// (decimal and hex float), but requires full consumption.
inline std::optional<double> parse_double(std::string_view s) {
    if (s.empty() || s.size() > 512) return std::nullopt;
    // strtod skips leading whitespace and accepts "inf"/"nan"; the
    // strict contract here rejects both.
    char first = s[0];
    if (first == ' ' || first == '\t' || first == '\n' || first == '\r')
        return std::nullopt;
    std::string buf(s);
    errno = 0;
    char* end = nullptr;
    double v = std::strtod(buf.c_str(), &end);
    if (end != buf.c_str() + buf.size()) return std::nullopt;
    if (!std::isfinite(v)) return std::nullopt;
    if (errno == ERANGE && (v == HUGE_VAL || v == -HUGE_VAL))
        return std::nullopt;
    return v;
}

// ---- drop-in std::sto* replacements (never throw) -------------------

inline long long safe_stoll(const std::string& s, size_t* used = nullptr,
                            int base = 10) {
    if (used) *used = 0;
    // Mirror std::stoll's leading-whitespace skip and prefix parse.
    size_t i = 0;
    while (i < s.size() && (s[i] == ' ' || s[i] == '\t' || s[i] == '\n' ||
                            s[i] == '\r' || s[i] == '\f' || s[i] == '\v'))
        ++i;
    size_t start = i;
    if (i < s.size() && (s[i] == '+' || s[i] == '-')) ++i;
    if (base == 0) base = 10;
    size_t digits_begin = i;
    if (base == 16 && i + 1 < s.size() && s[i] == '0' &&
        (s[i + 1] == 'x' || s[i + 1] == 'X'))
        i += 2;
    size_t scan = i;
    while (scan < s.size()) {
        char c = s[scan];
        int digit;
        if (c >= '0' && c <= '9') digit = c - '0';
        else if (c >= 'a' && c <= 'z') digit = c - 'a' + 10;
        else if (c >= 'A' && c <= 'Z') digit = c - 'A' + 10;
        else break;
        if (digit >= base) break;
        ++scan;
    }
    if (scan == i || (scan == digits_begin)) {
        // No digits (also covers a bare "0x" with nothing after it,
        // where std::stoll would consume just the "0").
        if (base == 16 && i > digits_begin) {
            if (used) *used = digits_begin + 1;
            return 0;
        }
        return 0;
    }
    auto v = parse_ll(std::string_view(s).substr(start, scan - start), base);
    if (used) *used = scan;
    if (v) return *v;
    // Overflow: clamp like strtoll does.
    return (!s.empty() && s[start] == '-')
               ? (std::numeric_limits<long long>::min)()
               : (std::numeric_limits<long long>::max)();
}

inline int safe_stoi(const std::string& s, size_t* used = nullptr,
                     int base = 10) {
    long long v = safe_stoll(s, used, base);
    if (v < (std::numeric_limits<int>::min)())
        return (std::numeric_limits<int>::min)();
    if (v > (std::numeric_limits<int>::max)())
        return (std::numeric_limits<int>::max)();
    return static_cast<int>(v);
}

inline long safe_stol(const std::string& s, size_t* used = nullptr,
                      int base = 10) {
    long long v = safe_stoll(s, used, base);
    if (v < (std::numeric_limits<long>::min)())
        return (std::numeric_limits<long>::min)();
    if (v > (std::numeric_limits<long>::max)())
        return (std::numeric_limits<long>::max)();
    return static_cast<long>(v);
}

inline double safe_stod(const std::string& s, size_t* used = nullptr) {
    if (used) *used = 0;
    if (s.size() > 4096) return 0.0;
    errno = 0;
    char* end = nullptr;
    double v = std::strtod(s.c_str(), &end);
    if (end == s.c_str()) return 0.0;
    if (used) *used = static_cast<size_t>(end - s.c_str());
    if (!std::isfinite(v)) {
        // Overflow / inf / nan spellings: clamp to a finite value so
        // downstream arithmetic cannot propagate inf/nan silently.
        if (std::isnan(v)) return 0.0;
        return v > 0 ? (std::numeric_limits<double>::max)()
                     : -(std::numeric_limits<double>::max)();
    }
    return v;
}

}  // namespace ytdlp
