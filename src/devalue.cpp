#include "devalue.hpp"

#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <unordered_set>
#include <utility>
#include <variant>

#include "cookies.hpp"  // base64_decode_bytes

namespace ytdlp {
namespace {

// Integer value of a Number, or nullopt when not an integral number.
std::optional<long long> as_int(const Value& v) {
    if (!v.is_number()) return std::nullopt;
    double d = v.as_number();
    if (std::isnan(d) || std::isinf(d) || std::floor(d) != d) return std::nullopt;
    if (d < static_cast<double>(std::numeric_limits<long long>::min()) ||
        d > static_cast<double>(std::numeric_limits<long long>::max())) return std::nullopt;
    return static_cast<long long>(d);
}

double read_le_double(const uint8_t* p, size_t size) {
    // Little-endian read of a float of the given size (4 or 8 bytes).
    uint64_t bits = 0;
    for (size_t i = 0; i < size; ++i) bits |= static_cast<uint64_t>(p[i]) << (8 * i);
    if (size == 8) {
        double d;
        std::memcpy(&d, &bits, 8);
        return d;
    }
    float f;
    uint32_t b32 = static_cast<uint32_t>(bits);
    std::memcpy(&f, &b32, 4);
    return f;
}

double read_le_int(const uint8_t* p, size_t size) {
    // Little-endian read of a signed integer of 1, 2, 4 or 8 bytes.
    uint64_t bits = 0;
    for (size_t i = 0; i < size; ++i) bits |= static_cast<uint64_t>(p[i]) << (8 * i);
    if (size == 1) return static_cast<int8_t>(bits & 0xff);
    if (size == 2) return static_cast<int16_t>(bits & 0xffff);
    if (size == 4) return static_cast<int32_t>(bits & 0xffffffff);
    return static_cast<double>(static_cast<int64_t>(bits));
}

double read_le_unsigned(const uint8_t* p, size_t size) {
    uint64_t bits = 0;
    for (size_t i = 0; i < size; ++i) bits |= static_cast<uint64_t>(p[i]) << (8 * i);
    return static_cast<double>(bits);
}

double half_to_double(uint16_t h) {
    // IEEE 754 binary16 -> double.
    int sign = (h >> 15) & 1;
    int exp = (h >> 10) & 0x1f;
    int mant = h & 0x3ff;
    double v;
    if (exp == 0) {
        v = std::ldexp(mant, -24);
    } else if (exp == 31) {
        v = mant ? std::numeric_limits<double>::quiet_NaN()
                 : std::numeric_limits<double>::infinity();
    } else {
        v = std::ldexp(mant + 1024, exp - 25);
    }
    return sign ? -v : v;
}

struct ArrayTypeInfo {
    char code;      // struct typecode
    size_t size;    // item size in bytes
    bool is_float;  // float / half-float
    bool is_signed; // integer signedness (ignored for floats)
};

const std::map<std::string, ArrayTypeInfo>& array_type_lookup() {
    static const std::map<std::string, ArrayTypeInfo> kLookup = {
        {"Int8Array", {'b', 1, false, true}},
        {"Uint8Array", {'B', 1, false, false}},
        {"Uint8ClampedArray", {'B', 1, false, false}},
        {"Int16Array", {'h', 2, false, true}},
        {"Uint16Array", {'H', 2, false, false}},
        {"Float16Array", {'e', 2, true, true}},
        {"Int32Array", {'i', 4, false, true}},
        {"Uint32Array", {'I', 4, false, false}},
        {"Float32Array", {'f', 4, true, true}},
        {"Float64Array", {'d', 8, true, true}},
        {"BigInt64Array", {'q', 8, false, true}},
        {"BigUint64Array", {'Q', 8, false, false}},
    };
    return kLookup;
}

// One stack entry. Either resolve `source` (an index into parsed) into
// target[index], or run a reviver on the already-resolved target[index].
struct Frame {
    Value target;  // Array or Object container (shared, mutated in place)
    std::variant<long long, std::string> index;  // array offset / object key
    // source >= 0: parsed index to resolve. reviver: run after resolution.
    bool is_reviver = false;
    long long source = 0;
    std::string reviver_name;
    long long reviver_source = 0;
    std::function<Value(const Value&)> reviver;
};

void assign(Value& target, const std::variant<long long, std::string>& index, Value v) {
    if (std::holds_alternative<long long>(index)) {
        long long i = std::get<long long>(index);
        target.as_array().at(static_cast<size_t>(i)) = std::move(v);
    } else {
        target.set(std::get<std::string>(index), std::move(v));
    }
}

Value fetch(const Value& target, const std::variant<long long, std::string>& index) {
    if (std::holds_alternative<long long>(index)) {
        return target.as_array().at(static_cast<size_t>(std::get<long long>(index)));
    }
    const Value* v = target.find(std::get<std::string>(index));
    return v ? *v : Value();
}

}  // namespace

std::pair<Value, std::string> devalue_parse_iter(
    const Value& parsed, const DevalueRevivers& revivers) {
    std::string first_error;
    auto note_error = [&first_error](const std::string& e) {
        if (first_error.empty()) first_error = e;
    };

    std::map<long long, Value> resolved = {
        {-1, Value()}, {-2, Value()},
        {-3, Value(std::numeric_limits<double>::quiet_NaN())},
        {-4, Value(std::numeric_limits<double>::infinity())},
        {-5, Value(-std::numeric_limits<double>::infinity())},
        {-6, Value(-0.0)},
    };

    if (parsed.is_number()) {
        auto i = as_int(parsed);
        // Python: `if parsed not in resolved or parsed == -2: raise`
        if (!i || *i == -2 || resolved.find(*i) == resolved.end()) {
            return {Value(), "invalid integer input"};
        }
        return {resolved[*i], ""};
    }
    if (!parsed.is_array()) return {Value(), "expected int or list as input"};
    if (parsed.as_array().empty()) return {Value(), "expected a non-empty list as input"};
    const Value::Array& parsed_arr = parsed.as_array();

    Value return_value = Value::array({Value()});
    // Identities of containers created here (not aliased from the
    // parsed input), for dismantling a rejected result below.
    std::unordered_set<const void*> created_containers;
    std::vector<Frame> stack;
    stack.push_back(Frame{return_value, 0LL, false, 0, "", 0, nullptr});

    while (!stack.empty()) {
        Frame frame = stack.back();
        stack.pop_back();

        if (frame.is_reviver) {
            try {
                Value cur = fetch(frame.target, frame.index);
                assign(frame.target, frame.index, frame.reviver(cur));
            } catch (const std::exception& e) {
                note_error("failed to parse " + std::to_string(frame.reviver_source) +
                           " as '" + frame.reviver_name + "': " + e.what());
                assign(frame.target, frame.index, Value());
            }
            continue;
        }

        long long source = frame.source;
        auto res_it = resolved.find(source);
        if (res_it != resolved.end()) {
            assign(frame.target, frame.index, res_it->second);
            continue;
        }
        if (source < 0) {
            note_error("invalid index: " + std::to_string(source));
            continue;
        }
        if (source >= static_cast<long long>(parsed_arr.size())) {
            note_error("list index out of range");
            continue;
        }
        const Value& value = parsed_arr[static_cast<size_t>(source)];

        Value result;
        bool created_container = false;
        if (value.is_array()) {
            const Value::Array& arr = value.as_array();
            if (!arr.empty() && arr[0].is_string()) {
                std::string type_name = arr[0].as_string();
                auto rev_it = revivers.find(type_name);
                if (rev_it != revivers.end()) {
                    auto child = as_int(arr.size() > 1 ? arr[1] : Value());
                    if (!child || *child == source) {
                        note_error("'" + type_name +
                                   "' cannot point to itself (index: " + std::to_string(source) + ")");
                        continue;
                    }
                    Frame rev;
                    rev.target = frame.target;
                    rev.index = frame.index;
                    rev.is_reviver = true;
                    rev.reviver_name = type_name;
                    rev.reviver_source = *child;
                    rev.reviver = rev_it->second;
                    stack.push_back(rev);
                    Frame child_frame;
                    child_frame.target = frame.target;
                    child_frame.index = frame.index;
                    child_frame.source = *child;
                    stack.push_back(child_frame);
                    continue;
                }
                if (type_name == "Date") {
                    result = arr.size() > 1 && arr[1].is_string() ? Value(arr[1].as_string()) : Value();
                } else if (type_name == "Set") {
                    result = Value::Array(arr.size() - 1, Value());
                    created_container = true;
                    for (size_t off = 0; off + 1 < arr.size(); ++off) {
                        auto src = as_int(arr[off + 1]);
                        if (!src) { note_error("invalid index in Set"); continue; }
                        stack.push_back(Frame{result, static_cast<long long>(off), false, *src, "", 0, nullptr});
                    }
                } else if (type_name == "Map") {
                    result = Value::array({});
                    created_container = true;
                    for (size_t off = 1; off + 1 < arr.size(); off += 2) {
                        auto k = as_int(arr[off]);
                        auto v = as_int(arr[off + 1]);
                        if (!k || !v) { note_error("invalid index in Map"); continue; }
                        Value pair = Value::array({Value(), Value()});
                        stack.push_back(Frame{pair, 0LL, false, *k, "", 0, nullptr});
                        stack.push_back(Frame{pair, 1LL, false, *v, "", 0, nullptr});
                        result.as_array().push_back(pair);
                    }
                } else if (type_name == "RegExp") {
                    result = arr.size() > 1 && arr[1].is_string() ? Value(arr[1].as_string()) : Value();
                } else if (type_name == "Object") {
                    result = arr.size() > 1 ? arr[1] : Value();
                } else if (type_name == "BigInt") {
                    // int(value[1]) in Python; value[1] is a digit string.
                    if (arr.size() > 1 && arr[1].is_string()) {
                        try {
                            result = Value(static_cast<double>(std::stoll(arr[1].as_string())));
                        } catch (...) {
                            result = Value();
                        }
                    } else {
                        result = Value();
                    }
                } else if (type_name == "null") {
                    result = Value::object({});
                    created_container = true;
                    for (size_t off = 1; off + 1 < arr.size(); off += 2) {
                        if (!arr[off].is_string()) { note_error("invalid key in null-object"); continue; }
                        auto v = as_int(arr[off + 1]);
                        if (!v) { note_error("invalid index in null-object"); continue; }
                        stack.push_back(Frame{result, arr[off].as_string(), false, *v, "", 0, nullptr});
                    }
                } else if (type_name == "ArrayBuffer") {
                    try {
                        if (arr.size() < 2 || !arr[1].is_string())
                            throw std::runtime_error("Invalid ArrayBuffer encoding");
                        if (arr[1].as_string().size() > (90u << 20))
                            throw std::runtime_error("ArrayBuffer too large");
                        auto bytes = base64_decode_bytes(arr[1].as_string());
                        if (bytes.size() > (64u << 20))
                            throw std::runtime_error("ArrayBuffer too large");
                        result = Value(std::string(bytes.begin(), bytes.end()));
                    } catch (const std::exception& e) {
                        note_error(std::string("Invalid ArrayBuffer at ") + std::to_string(source) + ": " + e.what());
                        result = Value();
                    }
                } else if (array_type_lookup().count(type_name) || type_name == "DataView") {
                    try {
                        if (arr.size() < 2) throw std::runtime_error("Missing ArrayBuffer reference");
                        std::string data;
                        if (arr[1].is_string()) {
                            auto bytes = base64_decode_bytes(arr[1].as_string());
                            data = std::string(bytes.begin(), bytes.end());
                        } else {
                            auto buffer_index = as_int(arr[1]);
                            if (!buffer_index || *buffer_index < 0 ||
                                *buffer_index >= static_cast<long long>(parsed_arr.size()))
                                throw std::runtime_error("Invalid ArrayBuffer index");
                            auto buf_it = resolved.find(*buffer_index);
                            if (buf_it != resolved.end()) {
                                if (!buf_it->second.is_string())
                                    throw std::runtime_error("Invalid ArrayBuffer reference");
                                data = buf_it->second.as_string();
                            } else {
                                const Value& buffer = parsed_arr[static_cast<size_t>(*buffer_index)];
                                if (!buffer.is_array() || buffer.as_array().size() < 2 ||
                                    !buffer.as_array()[0].is_string() ||
                                    buffer.as_array()[0].as_string() != "ArrayBuffer" ||
                                    !buffer.as_array()[1].is_string())
                                    throw std::runtime_error("Invalid ArrayBuffer reference");
                                auto bytes = base64_decode_bytes(buffer.as_array()[1].as_string());
                                data = std::string(bytes.begin(), bytes.end());
                                resolved[*buffer_index] = Value(data);
                            }
                        }
                        auto offset_v = arr.size() > 2 ? as_int(arr[2]) : std::optional<long long>(0);
                        if (!offset_v || *offset_v < 0) throw std::runtime_error("Invalid byte offset");
                        size_t offset = static_cast<size_t>(*offset_v);
                        std::optional<long long> length =
                            arr.size() > 3 ? as_int(arr[3]) : std::nullopt;
                        if (arr.size() > 3 && !length) throw std::runtime_error("Invalid length");

                        if (type_name == "DataView") {
                            size_t end = length ? offset + static_cast<size_t>(*length) : data.size();
                            if (offset > data.size() || end > data.size())
                                throw std::runtime_error("View exceeds ArrayBuffer length");
                            result = Value(data.substr(offset, end - offset));
                        } else {
                            const ArrayTypeInfo& info = array_type_lookup().at(type_name);
                            if (offset % info.size)
                                throw std::runtime_error("Byte offset is not aligned");
                            if (offset > data.size())
                                throw std::runtime_error("View exceeds ArrayBuffer length");
                            size_t end;
                            if (!length) {
                                if ((data.size() - offset) % info.size)
                                    throw std::runtime_error("Byte length is not a multiple of item size");
                                end = data.size();
                            } else {
                                end = offset + static_cast<size_t>(*length) * info.size;
                                if (end > data.size())
                                    throw std::runtime_error("View exceeds ArrayBuffer length");
                            }
                            if ((end - offset) / info.size > (1u << 20))
                                throw std::runtime_error("TypedArray too large");
                            Value::Array items;
                            for (size_t p = offset; p < end; p += info.size) {
                                const auto* bytes = reinterpret_cast<const uint8_t*>(data.data() + p);
                                double v;
                                if (info.code == 'e') {
                                    uint16_t h = static_cast<uint16_t>(bytes[0] | (bytes[1] << 8));
                                    v = half_to_double(h);
                                } else if (info.is_float) {
                                    v = read_le_double(bytes, info.size);
                                } else if (info.is_signed) {
                                    v = read_le_int(bytes, info.size);
                                } else {
                                    v = read_le_unsigned(bytes, info.size);
                                }
                                items.push_back(Value(v));
                            }
                            result = Value(std::move(items));
                        }
                    } catch (const std::exception& e) {
                        note_error(std::string("Invalid ") + type_name + " at " +
                                   std::to_string(source) + ": " + e.what());
                        result = Value();
                    }
                } else {
                    note_error("Invalid type at " + std::to_string(source) + ": '" + type_name + "'");
                    result = Value();
                }
            } else {
                result = Value::Array(arr.size(), Value());
                created_container = true;
                for (size_t off = 0; off < arr.size(); ++off) {
                    auto src = as_int(arr[off]);
                    if (!src) { note_error("invalid index in array"); continue; }
                    stack.push_back(Frame{result, static_cast<long long>(off), false, *src, "", 0, nullptr});
                }
            }
        } else if (value.is_object()) {
            result = Value::object({});
            created_container = true;
            for (const auto& [key, child] : value.as_object()) {
                auto src = as_int(child);
                if (!src) { note_error("invalid index in object"); continue; }
                stack.push_back(Frame{result, key, false, *src, "", 0, nullptr});
            }
        } else {
            result = value;
        }

        assign(frame.target, frame.index, result);
        resolved[source] = result;
        if (created_container) {
            created_containers.insert(result.is_array()
                                          ? static_cast<const void*>(&result.as_array())
                                          : static_cast<const void*>(&result.as_object()));
        }
    }

    // The index graph can describe structures the JSON parser would
    // never produce: cycles ([[1],{"a":0}]), nesting far past the
    // JSON depth cap (a chain of 100k single-element arrays), and
    // DAGs that expand exponentially when serialized ([[1,1],[2,2],
    // ...]). Value::dump/deep_copy/destruction recurse over the
    // result, so validate it iteratively before handing it out:
    // depth at most the JSON cap, expanded node count bounded.
    {
        constexpr int kMaxDepth = 512;
        constexpr size_t kMaxExpandedNodes = size_t(1) << 20;
        // Expanded byte budget too: a DAG reusing one 100 KB leaf
        // string stays under the node cap while dump() expands to
        // gigabytes. Charge string/key bytes on every visit.
        constexpr size_t kMaxExpandedBytes = size_t(64) << 20;
        bool too_deep = false;
        bool too_large = false;
        size_t visits = 0;
        size_t expanded_bytes = 0;
        std::vector<std::pair<Value, int>> walk;
        walk.emplace_back(return_value.as_array().at(0), 0);
        while (!walk.empty() && !too_deep && !too_large) {
            auto [v, depth] = std::move(walk.back());
            walk.pop_back();
            if (++visits > kMaxExpandedNodes) { too_large = true; break; }
            if (depth > kMaxDepth) { too_deep = true; break; }
            if (v.is_string()) {
                expanded_bytes += v.as_string().size() + 2;
                if (expanded_bytes > kMaxExpandedBytes) { too_large = true; break; }
            } else if (v.is_array()) {
                expanded_bytes += 2;
                for (const Value& e : v.as_array()) walk.emplace_back(e, depth + 1);
            } else if (v.is_object()) {
                expanded_bytes += 2;
                for (const auto& kv : v.as_object()) {
                    expanded_bytes += kv.first.size() + 3;
                    walk.emplace_back(kv.second, depth + 1);
                }
                if (expanded_bytes > kMaxExpandedBytes) { too_large = true; break; }
            }
        }
        if (too_deep || too_large) {
            note_error(too_deep ? "devalue data nested too deep"
                                : "devalue data expands too large");
            // Dismantle the containers created here so destroying
            // the cyclic/deep graph does not recurse either. Each
            // is also held by `resolved`, so clearing one cannot
            // cascade into destroying the next.
            std::vector<Value> pending;
            std::unordered_set<const void*> seen;
            pending.push_back(return_value.as_array().at(0));
            while (!pending.empty()) {
                Value v = std::move(pending.back());
                pending.pop_back();
                const void* id = v.is_array()
                                     ? static_cast<const void*>(&v.as_array())
                                     : v.is_object()
                                           ? static_cast<const void*>(&v.as_object())
                                           : nullptr;
                if (!id || !seen.insert(id).second) continue;
                if (v.is_array()) {
                    for (const Value& e : v.as_array()) pending.push_back(e);
                    if (created_containers.count(id)) v.as_array().clear();
                } else {
                    for (const auto& kv : v.as_object()) pending.push_back(kv.second);
                    if (created_containers.count(id)) v.as_object().clear();
                }
            }
            return {Value(), first_error};
        }
    }

    return {return_value.as_array().at(0), first_error};
}

Value devalue_parse(const Value& parsed, const DevalueRevivers& revivers) {
    auto [value, err] = devalue_parse_iter(parsed, revivers);
    if (!err.empty()) throw DevalueError(err);
    return value;
}

}  // namespace ytdlp
