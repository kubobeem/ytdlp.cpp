// Fixture tests for safe_parse.hpp: the non-throwing numeric parsers
// used on untrusted extractor/manifest/cookie/option text.  This
// header had no direct test references despite call sites across
// src/ (utils_parse, extractor_manifests, downloader_*, cookies_*).
#include "test_common.hpp"
#include "../src/safe_parse.hpp"

#include <limits>
#include <string>

using namespace ytdlp;

namespace {
constexpr long long kLlMax = (std::numeric_limits<long long>::max)();
constexpr long long kLlMin = (std::numeric_limits<long long>::min)();

void check_ll(const char* s, long long want, int base = 10) {
    auto v = parse_ll(s, base);
    CHECK(v.has_value());
    if (v) CHECK_EQ(*v, want);
}
void check_ll_bad(const char* s, int base = 10) {
    CHECK(!parse_ll(s, base).has_value());
}
void check_dbl(const char* s, double want) {
    auto v = parse_double(s);
    CHECK(v.has_value());
    if (v) CHECK_NEAR(*v, want, 1e-12);
}
void check_dbl_bad(const char* s) { CHECK(!parse_double(s).has_value()); }
}  // namespace

int main() {
    // ---- parse_ll: strict full-consume ----
    check_ll("0", 0);
    check_ll("-0", 0);
    check_ll("+42", 42);
    check_ll("00042", 42);
    check_ll("-9223372036854775808", kLlMin);
    check_ll("9223372036854775807", kLlMax);
    check_ll_bad("9223372036854775808");    // overflow
    check_ll_bad("-9223372036854775809");   // underflow
    check_ll_bad("99999999999999999999999999");
    check_ll_bad("");
    check_ll_bad("+");
    check_ll_bad("-");
    check_ll_bad(" 42");   // no whitespace skip (documented)
    check_ll_bad("42 ");
    check_ll_bad("42x");
    check_ll_bad("4.2");
    check_ll_bad("1_000");
    check_ll_bad("--1");
    check_ll_bad("+-1");
    // bases
    check_ll("ff", 255, 16);
    check_ll("0xff", 255, 16);
    check_ll("-0X10", -16, 16);
    check_ll_bad("0x", 16);
    check_ll_bad("fg", 16);
    check_ll("101", 5, 2);
    check_ll_bad("102", 2);
    check_ll("z", 35, 36);
    check_ll("10", 8, 8);

    // ---- parse_int: range-checked ----
    CHECK(parse_int("2147483647").value_or(0) == 2147483647);
    CHECK(parse_int("-2147483648").value_or(0) == (-2147483647 - 1));
    CHECK(!parse_int("2147483648").has_value());
    CHECK(!parse_int("-2147483649").has_value());
    CHECK(!parse_int("x").has_value());

    // ---- parse_double: strict, finite only ----
    check_dbl("0", 0.0);
    check_dbl("1.5", 1.5);
    check_dbl("-2.25", -2.25);
    check_dbl(".5", 0.5);
    check_dbl("5.", 5.0);
    check_dbl("1e3", 1000.0);
    check_dbl("1E-3", 0.001);
    check_dbl("0x1p4", 16.0);  // hex float, strtod-accepted
    check_dbl_bad("");
    check_dbl_bad("inf");
    check_dbl_bad("-inf");
    check_dbl_bad("+infinity");
    check_dbl_bad("nan");
    check_dbl_bad("1e999");    // overflow to inf
    check_dbl_bad("-1e999");
    check_dbl_bad(" 1.5");     // leading whitespace rejected
    check_dbl_bad("1.5 ");     // trailing junk
    check_dbl_bad("1.5x");
    check_dbl_bad(".");
    check_dbl_bad("e3");
    check_dbl_bad(std::string(513, '1').c_str());  // length cap
    {  // underflow to zero is finite and accepted
        auto v = parse_double("1e-999");
        CHECK(v.has_value() && *v == 0.0);
    }

    // ---- safe_stoll: std::stoll-shaped, never throws ----
    {
        size_t used = 99;
        CHECK_EQ(safe_stoll("42abc", &used), 42LL);
        CHECK_EQ(used, 2u);
        CHECK_EQ(safe_stoll("  -17x", &used), -17LL);
        CHECK_EQ(used, 5u);  // whitespace + sign + digits, like std::stoll
        CHECK_EQ(safe_stoll("abc", &used), 0LL);
        CHECK_EQ(used, 0u);
        CHECK_EQ(safe_stoll("", &used), 0LL);
        CHECK_EQ(used, 0u);
        CHECK_EQ(safe_stoll("+", &used), 0LL);
        CHECK_EQ(used, 0u);
        // Overflow clamps instead of throwing std::out_of_range.
        CHECK_EQ(safe_stoll("99999999999999999999", &used), kLlMax);
        CHECK_EQ(used, 20u);
        CHECK_EQ(safe_stoll("-99999999999999999999"), kLlMin);
        // Hex prefix handling, including the bare-"0x" corner where
        // std::stoll consumes just the "0".
        CHECK_EQ(safe_stoll("0xff", &used, 16), 255LL);
        CHECK_EQ(used, 4u);
        CHECK_EQ(safe_stoll("-0x10", &used, 16), -16LL);
        CHECK_EQ(used, 5u);
        CHECK_EQ(safe_stoll("0x", &used, 16), 0LL);
        CHECK_EQ(used, 1u);
        CHECK_EQ(safe_stoll("0xg", &used, 16), 0LL);
        CHECK_EQ(used, 1u);
        // Prefix stops at the first digit invalid in the base.
        CHECK_EQ(safe_stoll("102", &used, 2), 2LL);
        CHECK_EQ(used, 2u);
        CHECK_EQ(safe_stoll("42"), 42LL);  // used == nullptr is fine
    }

    // ---- safe_stoi / safe_stol: clamp to the narrower type ----
    CHECK_EQ(safe_stoi("99999999999999999999"),
             (std::numeric_limits<int>::max)());
    CHECK_EQ(safe_stoi("-99999999999999999999"),
             (std::numeric_limits<int>::min)());
    CHECK_EQ(safe_stoi("123"), 123);
    CHECK_EQ(safe_stol("-123"), -123L);

    // ---- safe_stod: finite clamp, never throws ----
    {
        size_t used = 99;
        CHECK_NEAR(safe_stod("1.5x", &used), 1.5, 1e-12);
        CHECK_EQ(used, 3u);
        CHECK_NEAR(safe_stod("abc", &used), 0.0, 1e-12);
        CHECK_EQ(used, 0u);
        CHECK_NEAR(safe_stod(""), 0.0, 1e-12);
        // inf/nan/overflow spellings clamp to finite values so
        // downstream arithmetic cannot propagate inf/nan.
        CHECK_EQ(safe_stod("inf"), (std::numeric_limits<double>::max)());
        CHECK_EQ(safe_stod("-inf"), -(std::numeric_limits<double>::max)());
        CHECK_EQ(safe_stod("1e999"), (std::numeric_limits<double>::max)());
        CHECK_EQ(safe_stod("nan"), 0.0);
        CHECK_EQ(safe_stod(std::string(4097, '1')), 0.0);  // length cap
    }

    return test_finish("safe_parse");
}
