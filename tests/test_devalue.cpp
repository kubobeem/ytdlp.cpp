// Tests for src/devalue.{hpp,cpp} (port of yt_dlp/utils/jslib/devalue.py).
// Expected values come from the Python oracle (/tmp/oracle_nuxt.py).
#include "devalue.hpp"

#include <chrono>
#include <cmath>

#include "test_common.hpp"

using namespace ytdlp;

static Value j(const std::string& s) { return parse_json(s); }

int main() {
    // Basic: Reactive reviver (identity) resolves {"a": 2} -> "v".
    {
        DevalueRevivers rev;
        rev["Reactive"] = [](const Value& v) { return v; };
        Value v = devalue_parse(j(R"([["Reactive",1],{"a":2},"v"])"), rev);
        CHECK(v.is_object());
        CHECK_EQ(v.get_string("a"), "v");
    }
    // Date -> ISO string as-is (Python returns a datetime).
    {
        Value v = devalue_parse(j(R"([["Date","2024-01-02T03:04:05"]])"));
        CHECK_EQ(v.as_string(), "2024-01-02T03:04:05");
    }
    // Set -> array, Map -> array of pairs.
    {
        Value v = devalue_parse(j(R"([["Set",1,2],"a","b"])"));
        CHECK(v.is_array() && v.as_array().size() == 2);
        CHECK_EQ(v.as_array()[0].as_string(), "a");
        CHECK_EQ(v.as_array()[1].as_string(), "b");
        Value m = devalue_parse(j(R"([["Map",1,2,3,4],"k1","v1","k2","v2"])"));
        CHECK(m.is_array() && m.as_array().size() == 2);
        CHECK_EQ(m.as_array()[0].as_array()[0].as_string(), "k1");
        CHECK_EQ(m.as_array()[0].as_array()[1].as_string(), "v1");
        CHECK_EQ(m.as_array()[1].as_array()[0].as_string(), "k2");
    }
    // Typed array via ArrayBuffer reference.
    {
        Value v = devalue_parse(j(R"([["Uint8Array",1],["ArrayBuffer","AQID"]])"));
        CHECK(v.is_array() && v.as_array().size() == 3);
        CHECK_NEAR(v.as_array()[0].as_number(), 1, 0);
        CHECK_NEAR(v.as_array()[2].as_number(), 3, 0);
        Value w = devalue_parse(j(R"([["Int16Array",1],["ArrayBuffer","AP8A/w=="]])"));
        CHECK(w.is_array() && w.as_array().size() == 2);
        CHECK_NEAR(w.as_array()[0].as_number(), -256, 0);
        CHECK_NEAR(w.as_array()[1].as_number(), -256, 0);
        // ArrayBuffer itself -> raw-bytes string.
        Value b = devalue_parse(j(R"([["ArrayBuffer","AQID"]])"));
        CHECK(b.is_string() && b.as_string().size() == 3);
        CHECK_EQ((unsigned char)b.as_string()[0], 1u);
        CHECK_EQ((unsigned char)b.as_string()[2], 3u);
    }
    // 'null' type -> object with resolved values.
    {
        Value v = devalue_parse(j(R"([["null","k",1],"v"])"));
        CHECK_EQ(v.get_string("k"), "v");
    }
    // BigInt -> number (double; exact here).
    {
        Value v = devalue_parse(j(R"([["BigInt","123456789012345678"]])"));
        CHECK_NEAR(v.as_number(), 123456789012345678.0, 1.0);
    }
    // Special integer codes.
    {
        CHECK(devalue_parse(j("-1")).is_null());
        CHECK(std::isnan(devalue_parse(j("-3")).as_number()));
        CHECK(std::isinf(devalue_parse(j("-4")).as_number()));
        CHECK_THROWS(devalue_parse(j("0")));  // 0 is not a resolved code
        // Plain values resolve through the index table.
        Value v = devalue_parse(j(R"([1,"x"])"));
        CHECK_EQ(v.as_number(), 1.0);
    }
    // Errors: parse_iter reports the first error, parse throws it.
    {
        auto [v, err] = devalue_parse_iter(j(R"([["Nope",1],"x"])"));
        CHECK(!err.empty());
        CHECK(v.is_null());
        CHECK_THROWS(devalue_parse(j(R"([["Nope",1],"x"])")));
        CHECK_THROWS(devalue_parse(j("7")));
        CHECK_THROWS(devalue_parse(j("[]")));
        CHECK_THROWS(devalue_parse(j("-2")));
        auto [v2, err2] = devalue_parse_iter(j("5"));
        CHECK(!err2.empty());
        // A reviver that throws becomes a parse_iter error, value stays null.
        DevalueRevivers rev;
        rev["Reactive"] = [](const Value&) -> Value { throw std::runtime_error("boom"); };
        auto [v3, err3] = devalue_parse_iter(j(R"([["Reactive",1],"x"])"), rev);
        CHECK(!err3.empty());
        CHECK(v3.is_null());
    }
    // Nuxt revivers: json.loads for EmptyRef, identity for Ref.
    {
        DevalueRevivers rev;
        rev["Ref"] = [](const Value& v) { return v; };
        rev["EmptyRef"] = [](const Value& v) { return parse_json(v.as_string()); };
        Value v = devalue_parse(j(R"([["Ref",1],["EmptyRef",2],"{\"k\": 7}"])"), rev);
        CHECK_EQ(v.get_number("k"), 7.0);
    }
    // DAG byte expansion: one 100 KB leaf reused 2^10 times is
    // under the node cap but over the expanded-byte budget.
    {
        Value::Array parsed;
        for (int i = 0; i < 10; ++i)
            parsed.push_back(Value::array(
                {Value((double)(i + 1)), Value((double)(i + 1))}));
        parsed.push_back(Value(std::string(100000, 'x')));
        auto [v, err] = devalue_parse_iter(Value(std::move(parsed)));
        CHECK(!err.empty());
        CHECK(v.is_null());
    }
    // Construction-time charging: the budget must bite while
    // building, not after. Each case below is a small input whose
    // result copies/expands far past 64 MiB / 1M nodes; all must be
    // rejected (and, by construction, after at most ~64 MiB of
    // charged copies rather than gigabytes).
    {
        // One 100 KB string referenced 10000 times (~120 KB input):
        // every reference is a fresh string copy.
        Value::Array root;
        for (int i = 0; i < 10000; ++i) root.push_back(Value(1.0));
        Value::Array parsed;
        parsed.push_back(Value(std::move(root)));
        parsed.push_back(Value(std::string(100000, 'x')));
        auto [v, err] = devalue_parse_iter(Value(std::move(parsed)));
        CHECK(!err.empty());
        CHECK(v.is_null());
        // The same shape at a normal scale still resolves.
        Value::Array root2;
        for (int i = 0; i < 100; ++i) root2.push_back(Value(1.0));
        Value::Array parsed2;
        parsed2.push_back(Value(std::move(root2)));
        parsed2.push_back(Value(std::string(100000, 'x')));
        auto [v2, err2] = devalue_parse_iter(Value(std::move(parsed2)));
        CHECK(err2.empty());
        CHECK(v2.is_array() && v2.as_array().size() == 100u);
        CHECK(v2.as_array()[99].as_string().size() == 100000u);
    }
    {
        // 1 MiB of zero bytes, base64: 'A' * 1398102 + "==".
        std::string b64(1398102, 'A');
        b64 += "==";
        auto make_views = [&](const char* type, int count) {
            Value::Array root;
            for (int i = 0; i < count; ++i) root.push_back(Value((double)(i + 1)));
            Value::Array parsed;
            parsed.push_back(Value(std::move(root)));
            for (int i = 0; i < count; ++i)
                parsed.push_back(Value::array(
                    {Value(type), Value((double)(count + 1))}));
            parsed.push_back(Value::array({Value("ArrayBuffer"), Value(b64)}));
            return Value(std::move(parsed));
        };
        // DataView x100 over one buffer: each view copies 1 MiB.
        auto [v, err] = devalue_parse_iter(make_views("DataView", 100));
        CHECK(!err.empty());
        CHECK(v.is_null());
        // Float64Array x20 over the same buffer: 131072 items each,
        // 2.6M Values in total, over the 1M node budget.
        auto [v2, err2] = devalue_parse_iter(make_views("Float64Array", 20));
        CHECK(!err2.empty());
        CHECK(v2.is_null());
        // Normal scales still resolve.
        auto [v3, err3] = devalue_parse_iter(make_views("DataView", 10));
        CHECK(err3.empty());
        CHECK(v3.is_array() && v3.as_array().size() == 10u);
        CHECK(v3.as_array()[0].as_string().size() == (1u << 20));
        auto [v4, err4] = devalue_parse_iter(make_views("Float64Array", 2));
        CHECK(err4.empty());
        CHECK(v4.is_array() && v4.as_array().size() == 2u);
        CHECK(v4.as_array()[1].as_array().size() == 131072u);
        // A view with an explicit small length over a big buffer is
        // charged by the view length, not the buffer.
        Value::Array parsed;
        parsed.push_back(Value::array({Value("DataView"), Value(1.0),
                                       Value(0.0), Value(4.0)}));
        parsed.push_back(Value::array({Value("ArrayBuffer"), Value(b64)}));
        auto [v5, err5] = devalue_parse_iter(Value(std::move(parsed)));
        CHECK(err5.empty());
        CHECK(v5.is_string() && v5.as_string().size() == 4u);
        // Negative view length is invalid, not a huge substr.
        Value::Array parsed6;
        parsed6.push_back(Value::array({Value("DataView"), Value(1.0),
                                        Value(0.0), Value(-1.0)}));
        parsed6.push_back(Value::array({Value("ArrayBuffer"), Value("AQID")}));
        auto [v6, err6] = devalue_parse_iter(Value(std::move(parsed6)));
        CHECK(!err6.empty());
        CHECK(v6.is_null());
    }
    // Budgeted JSON parse: "[[0],[0],...]" is 4 bytes per two
    // nodes. Unbounded, 1M repetitions (~4 MB) allocated ~370 MB
    // before any later check could reject it; the budget must
    // bite during the parse.
    {
        std::string text = "[";
        for (int i = 0; i < 1000000; ++i) {
            if (i) text += ',';
            text += "[0]";
        }
        text += ']';
        size_t nodes_used = 0, bytes_used = 0;
        auto t0 = std::chrono::steady_clock::now();
        CHECK_THROWS(parse_json_budgeted(text, size_t(1) << 20,
                                         size_t(64) << 20, &nodes_used,
                                         &bytes_used));
        double secs = std::chrono::duration<double>(
                          std::chrono::steady_clock::now() - t0)
                          .count();
        CHECK(secs < 5.0);
        CHECK(nodes_used > (size_t(1) << 20));
        CHECK(nodes_used <= (size_t(1) << 20) + 1);
        // Normal documents parse identically and report consumption.
        Value v = parse_json_budgeted(R"({"a":[1,"xy"],"b":null})", 100, 100,
                                      &nodes_used, &bytes_used);
        CHECK_EQ(v.find("a")->as_array()[1].as_string(), "xy");
        CHECK_EQ(nodes_used, 5u);   // object, array, 1, "xy", null
        CHECK_EQ(bytes_used, 4u);   // "a" + "xy" + "b"
        // String budget: keys and values both count.
        CHECK_THROWS(parse_json_budgeted(R"({"abcdefghij":1})", 100, 5));
        // Plain parse_json is unaffected.
        CHECK(parse_json("[[0],[0]]").is_array());
    }
    // Reviver results are charged deep, not by top-level size: a
    // reviver returning a 2M-node tree is rejected, while an
    // identity reviver over an already-charged child is free.
    {
        DevalueRevivers rev;
        rev["Big"] = [](const Value&) {
            Value::Array inner(2000000, Value(0.0));
            return Value(std::move(inner));
        };
        auto [v, err] = devalue_parse_iter(j(R"([["Big",1],"x"])"), rev);
        CHECK(!err.empty());
        CHECK(v.is_null());
        // A modest reviver tree still resolves.
        DevalueRevivers rev2;
        rev2["Wrap"] = [](const Value& child) {
            return Value::object({{"wrapped", child}});
        };
        Value w = devalue_parse(j(R"([["Wrap",1],"x"])"), rev2);
        CHECK_EQ(w.get_string("wrapped"), "x");
    }
    // Large objects: assign used to linear-scan the object per key
    // (40k keys ~18 s). Slot-based assignment must be fast and
    // keep duplicate-key semantics identical to the small path:
    // a duplicated key sits at its last occurrence's position and
    // takes its first occurrence's value.
    {
        auto dup_case = [](int filler) {
            // parsed[0] = object; values are indices into parsed.
            Value::Object obj;
            obj.emplace_back("dup", Value(1.0));  // -> "first"
            for (int i = 0; i < filler; ++i)
                obj.emplace_back("k" + std::to_string(i), Value(3.0));
            obj.emplace_back("dup", Value(2.0));  // -> "second"
            Value::Array parsed;
            parsed.push_back(Value(std::move(obj)));
            parsed.push_back(Value("first"));
            parsed.push_back(Value("second"));
            parsed.push_back(Value("filler"));
            return devalue_parse(Value(std::move(parsed)));
        };
        for (int filler : {2, 100}) {
            Value v = dup_case(filler);
            CHECK(v.is_object());
            CHECK_EQ(v.as_object().size(), static_cast<size_t>(filler) + 1);
            // Keys land in reverse payload order (frames resolve
            // off a stack); "dup" is assigned first (its last
            // occurrence) and overwritten last (its first), so it
            // sits at the front with the first occurrence's value.
            CHECK_EQ(v.as_object()[0].first, "dup");
            CHECK_EQ(v.get_string("dup"), "first");
            CHECK_EQ(v.as_object().back().first, "k0");
        }
        // 40k distinct keys, object and null-object forms.
        for (int form = 0; form < 2; ++form) {
            Value::Array parsed;
            if (form == 0) {
                Value::Object obj;
                for (int i = 0; i < 40000; ++i)
                    obj.emplace_back("key" + std::to_string(i), Value(1.0));
                parsed.push_back(Value(std::move(obj)));
            } else {
                Value::Array null_obj;
                null_obj.push_back(Value("null"));
                for (int i = 0; i < 40000; ++i) {
                    null_obj.push_back(Value("key" + std::to_string(i)));
                    null_obj.push_back(Value(1.0));
                }
                parsed.push_back(Value(std::move(null_obj)));
            }
            parsed.push_back(Value("v"));
            auto t0 = std::chrono::steady_clock::now();
            Value v = devalue_parse(Value(std::move(parsed)));
            double secs = std::chrono::duration<double>(
                              std::chrono::steady_clock::now() - t0)
                              .count();
            CHECK(secs < 2.0);
            CHECK(v.is_object() && v.as_object().size() == 40000u);
            CHECK_EQ(v.get_string("key39999"), "v");
            CHECK_EQ(v.get_string("key0"), "v");
        }
    }

    // Construction-time budget: a 1M-key object must be rejected
    // by the slot charge before its entries/frames/hash are
    // built (it used to peak at ~350 MiB RSS), in both the
    // object and null-object forms.
    for (int form = 0; form < 2; ++form) {
        Value::Array parsed;
        if (form == 0) {
            Value::Object obj;
            obj.reserve(1000000);
            for (int i = 0; i < 1000000; ++i)
                obj.emplace_back("key" + std::to_string(i), Value(1.0));
            parsed.push_back(Value(std::move(obj)));
        } else {
            Value::Array null_obj;
            null_obj.reserve(2000001);
            null_obj.push_back(Value("null"));
            for (int i = 0; i < 1000000; ++i) {
                null_obj.push_back(Value("key" + std::to_string(i)));
                null_obj.push_back(Value(1.0));
            }
            parsed.push_back(Value(std::move(null_obj)));
        }
        parsed.push_back(Value("v"));
        auto [v, err] = devalue_parse_iter(Value(std::move(parsed)));
        CHECK(!err.empty());
        CHECK(v.is_null());
    }

    return test_finish("devalue");
}
