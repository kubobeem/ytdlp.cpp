// Minimal JSON value type. See infodict.hpp.
#include "infodict.hpp"

#include <cerrno>
#include <charconv>
#include <cmath>
#include <cstdlib>
#include <cstdio>
#include <stdexcept>
#include <unordered_map>

#include "seeded_hash.hpp"

namespace ytdlp {

bool Value::truthy() const {
    switch (type_) {
        case Type::Null: return false;
        case Type::Bool: return bool_;
        case Type::Number: return num_ != 0;
        case Type::String: return !str_.empty();
        case Type::Array: return ptr_ && !as_array().empty();
        case Type::Object: return ptr_ && !as_object().empty();
    }
    return false;
}

const Value* Value::find(std::string_view key) const {
    if (type_ != Type::Object || !ptr_) return nullptr;
    for (const auto& kv : as_object()) {
        if (kv.first.compare(key) == 0) return &kv.second;
    }
    return nullptr;
}

Value* Value::find(std::string_view key) {
    if (type_ != Type::Object || !ptr_) return nullptr;
    for (auto& kv : as_object()) {
        if (kv.first.compare(key) == 0) return &kv.second;
    }
    return nullptr;
}

void Value::set(std::string_view key, Value v) {
    // Whole-object assignment, not member poking: with the
    // union, a String value must be destroyed before ptr_
    // can be written.
    if (type_ != Type::Object || !ptr_) *this = Value(Object{});
    for (auto& kv : as_object()) {
        if (kv.first.compare(key) == 0) {
            kv.second = std::move(v);
            return;
        }
    }
    as_object().emplace_back(std::string(key), std::move(v));
}

bool Value::erase(std::string_view key) {
    if (type_ != Type::Object || !ptr_) return false;
    for (auto it = as_object().begin(); it != as_object().end(); ++it) {
        if (it->first.compare(key) == 0) {
            as_object().erase(it);
            return true;
        }
    }
    return false;
}

std::string Value::get_string(std::string_view key, const std::string& def) const {
    const Value* v = find(key);
    return (v && v->is_string()) ? v->as_string() : def;
}

double Value::get_number(std::string_view key, double def) const {
    const Value* v = find(key);
    return (v && v->is_number()) ? v->as_number() : def;
}

bool Value::get_bool(std::string_view key, bool def) const {
    const Value* v = find(key);
    return (v && v->is_bool()) ? v->as_bool() : def;
}

Value Value::shallow_copy() const {
    if (type_ == Type::Array) return Value(as_array());
    if (type_ == Type::Object) return Value(as_object());
    return *this;
}

Value Value::deep_copy() const {
    if (type_ == Type::Array) {
        Array out;
        out.reserve(as_array().size());
        for (const auto& item : as_array()) out.push_back(item.deep_copy());
        return Value(std::move(out));
    }
    if (type_ == Type::Object) {
        Object out;
        out.reserve(as_object().size());
        for (const auto& kv : as_object()) out.emplace_back(kv.first, kv.second.deep_copy());
        return Value(std::move(out));
    }
    return *this;
}

bool Value::operator==(const Value& other) const {
    if (type_ != other.type_) return false;
    switch (type_) {
        case Type::Null: return true;
        case Type::Bool: return bool_ == other.bool_;
        case Type::Number: return num_ == other.num_;
        case Type::String: return str_ == other.str_;
        case Type::Array: return as_array() == other.as_array();
        case Type::Object: return as_object() == other.as_object();
    }
    return false;
}

namespace {

void append_utf8(std::string& out, uint32_t cp) {
    if (cp < 0x80) {
        out += static_cast<char>(cp);
    } else if (cp < 0x800) {
        out += static_cast<char>(0xC0 | (cp >> 6));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    } else if (cp < 0x10000) {
        out += static_cast<char>(0xE0 | (cp >> 12));
        out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    } else {
        out += static_cast<char>(0xF0 | (cp >> 18));
        out += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
        out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    }
}

// Append s as a quoted JSON string literal directly into out.
// Bulk-appends plain runs; the old json_escape built a fresh string
// char by char for every key/value, so dump() allocated once per
// string in the tree (10k allocations on a 5k-format info dict).
void append_json_escaped(std::string& out, const std::string& s) {
    static const char* kHex = "0123456789abcdef";
    out += '"';
    size_t run = 0;
    for (size_t i = 0; i < s.size(); ++i) {
        unsigned char c = static_cast<unsigned char>(s[i]);
        const char* esc = nullptr;
        char ubuf[7];
        switch (c) {
            case '"': esc = "\\\""; break;
            case '\\': esc = "\\\\"; break;
            case '\b': esc = "\\b"; break;
            case '\f': esc = "\\f"; break;
            case '\n': esc = "\\n"; break;
            case '\r': esc = "\\r"; break;
            case '\t': esc = "\\t"; break;
            default:
                if (c < 0x20) {
                    ubuf[0] = '\\'; ubuf[1] = 'u'; ubuf[2] = '0';
                    ubuf[3] = '0'; ubuf[4] = kHex[c >> 4];
                    ubuf[5] = kHex[c & 0xF]; ubuf[6] = '\0';
                    esc = ubuf;
                }
                break;
        }
        if (esc) {
            if (i > run) out.append(s, run, i - run);
            out += esc;
            run = i + 1;
        }
    }
    if (s.size() > run) out.append(s, run, s.size() - run);
    out += '"';
}

void dump_into(const Value& v, std::string& out) {
    switch (v.type()) {
        case Value::Type::Null: out += "null"; break;
        case Value::Type::Bool: out += v.as_bool() ? "true" : "false"; break;
        case Value::Type::Number: {
            double d = v.as_number();
            if (!std::isfinite(d)) throw std::invalid_argument("non-finite number in JSON");
            if (d == std::trunc(d) && std::fabs(d) < 9007199254740992.0) {
                // to_chars instead of snprintf: dump() formats every
                // number in the tree and snprintf dominates it.
                char buf[32];
                auto r = std::to_chars(buf, buf + sizeof buf,
                                       static_cast<long long>(d));
                out.append(buf, r.ptr);
            } else {
                char buf[40];
                std::snprintf(buf, sizeof buf, "%.17g", d);
                out += buf;
            }
            break;
        }
        case Value::Type::String: append_json_escaped(out, v.as_string()); break;
        case Value::Type::Array: {
            out += '[';
            bool first = true;
            for (const auto& item : v.as_array()) {
                if (!first) out += ',';
                first = false;
                dump_into(item, out);
            }
            out += ']';
            break;
        }
        case Value::Type::Object: {
            out += '{';
            bool first = true;
            for (const auto& kv : v.as_object()) {
                if (!first) out += ',';
                first = false;
                append_json_escaped(out, kv.first);
                out += ':';
                dump_into(kv.second, out);
            }
            out += '}';
            break;
        }
    }
}

// Rough serialized size, saturating at kCap, so dump() can reserve
// once instead of reallocating/copying ~2x the output as it grows.
// Escaped strings may exceed the estimate; reserve is a hint only.
size_t dump_size_estimate(const Value& v, size_t cap) {
    auto add = [cap](size_t a, size_t b) {
        return (b >= cap - a) ? cap : a + b;
    };
    switch (v.type()) {
        case Value::Type::Null: return 4;
        case Value::Type::Bool: return 5;
        case Value::Type::Number: return 24;
        case Value::Type::String: {
            size_t n = v.as_string().size();
            return add(n, 2) > cap ? cap : add(n, 2);
        }
        case Value::Type::Array: {
            size_t total = 2;
            for (const auto& item : v.as_array()) {
                total = add(total, 1);
                total = add(total, dump_size_estimate(item, cap - total));
                if (total >= cap) return cap;
            }
            return total;
        }
        case Value::Type::Object: {
            size_t total = 2;
            for (const auto& kv : v.as_object()) {
                total = add(total, kv.first.size() + 4);
                total = add(total, dump_size_estimate(kv.second, cap - total));
                if (total >= cap) return cap;
            }
            return total;
        }
    }
    return 0;
}

struct Parser {
    const std::string& s;
    size_t i = 0;
    // Construction budget (see parse_json_budgeted); the plain
    // parse_json leaves both limits at SIZE_MAX.
    size_t max_nodes = SIZE_MAX;
    size_t max_string_bytes = SIZE_MAX;
    size_t nodes_used = 0;
    size_t string_bytes_used = 0;
    explicit Parser(const std::string& text) : s(text) {}

    void charge_node() {
        if (++nodes_used > max_nodes) fail("JSON expands past node budget");
    }
    void charge_string(size_t n) {
        // The decoded string already exists when this runs, but it
        // is at most the input length; what the budget stops is
        // retaining unboundedly many of them in the tree.
        if (n > max_string_bytes - string_bytes_used)
            fail("JSON expands past string budget");
        string_bytes_used += n;
    }

    [[noreturn]] void fail(const std::string& msg) {
        throw std::invalid_argument("JSON parse error at " + std::to_string(i) + ": " + msg);
    }
    void skip_ws() {
        while (i < s.size() && (s[i] == ' ' || s[i] == '\t' || s[i] == '\n' || s[i] == '\r')) ++i;
    }
    uint32_t hex4() {
        if (i + 4 > s.size()) fail("bad \\u escape");
        uint32_t v = 0;
        for (int k = 0; k < 4; ++k) {
            char h = s[i++];
            v <<= 4;
            if (h >= '0' && h <= '9') v |= static_cast<uint32_t>(h - '0');
            else if (h >= 'a' && h <= 'f') v |= static_cast<uint32_t>(h - 'a' + 10);
            else if (h >= 'A' && h <= 'F') v |= static_cast<uint32_t>(h - 'A' + 10);
            else fail("bad \\u escape");
        }
        return v;
    }
    std::string parse_string() {
        if (i >= s.size() || s[i] != '"') fail("expected string");
        ++i;
        std::string out;
        // Reserve up to the closing quote when it is near; bulk-append
        // plain runs below instead of one char at a time.
        {
            // Reserve up to the raw span, bounded by the remaining
            // string budget (so a budgeted parse never pre-allocates
            // past what it may retain) and a 1 MiB cap. Decoded size
            // is <= raw span, and charge_string() below is unchanged.
            size_t close = s.find('"', i);
            if (close != std::string::npos) {
                size_t want = close - i;
                size_t budget_left = max_string_bytes - string_bytes_used;
                if (want > budget_left) want = budget_left;
                if (want > (size_t{1} << 20)) want = size_t{1} << 20;
                out.reserve(want);
            }
        }
        while (i < s.size()) {
            char c = s[i];
            if (c == '"') {
                ++i;
                charge_string(out.size());
                return out;
            }
            if (c == '\\') {
                ++i;
                if (i >= s.size()) break;
                char e = s[i++];
                switch (e) {
                    case '"': out += '"'; break;
                    case '\\': out += '\\'; break;
                    case '/': out += '/'; break;
                    case 'b': out += '\b'; break;
                    case 'f': out += '\f'; break;
                    case 'n': out += '\n'; break;
                    case 'r': out += '\r'; break;
                    case 't': out += '\t'; break;
                    case 'u': {
                        uint32_t cp = hex4();
                        if (cp >= 0xD800 && cp <= 0xDBFF && i + 1 < s.size() && s[i] == '\\' &&
                            s[i + 1] == 'u') {
                            i += 2;
                            uint32_t lo = hex4();
                            if (lo >= 0xDC00 && lo <= 0xDFFF) {
                                cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                            } else {
                                append_utf8(out, cp);
                                cp = lo;
                            }
                        }
                        append_utf8(out, cp);
                        break;
                    }
                    default: fail("bad escape");
                }
                continue;
            }
            if (static_cast<unsigned char>(c) < 0x20) fail("control char in string");
            size_t run = i;
            while (run < s.size() && s[run] != '"' && s[run] != '\\' &&
                   static_cast<unsigned char>(s[run]) >= 0x20) ++run;
            out.append(s, i, run - i);
            i = run;
        }
        fail("unterminated string");
    }
    // Depth cap: parse_value, Value::dump and the Value destructor
    // are all recursive, so unbounded nesting in untrusted JSON
    // (e.g. 100k '[') would overflow the C++ stack. 512 is far
    // above real info dicts / manifests (Python's json.loads gives
    // up far earlier, at its recursion limit).
    static constexpr int kMaxDepth = 512;
    // parse_object/parse_array are separate functions, not branches
    // of parse_value: at -O3 the combined function had a 5,424-byte
    // stack frame (the object branch's unordered_map index plus
    // every inlined container operation), so the 512-deep nesting
    // cap needed ~2.8 MiB of stack and segfaulted on the
    // Windows/MSYS default (~1-2 MiB) main-thread stack instead of
    // throwing. Split, each recursion level is parse_value plus one
    // small container frame. noinline keeps -O3 from folding them
    // back into parse_value and recreating the fat frame.
#if defined(__GNUC__) || defined(__clang__)
#define YTDLP_NOINLINE __attribute__((noinline))
#else
#define YTDLP_NOINLINE
#endif
    YTDLP_NOINLINE Value parse_object(int depth) {
        ++i;  // '{'
        Value::Object obj;
        // Key -> position index, built lazily once the object is
        // big enough that the linear duplicate scan (O(k^2) for
        // k keys, ~7x on 200-key objects) would dominate. Heap-held
        // so the (usually unused) map does not inflate every
        // recursion level's stack frame.
        std::unique_ptr<std::unordered_map<std::string, size_t,
                                           SeededStringHash>> index;
        skip_ws();
        if (i < s.size() && s[i] == '}') {
            ++i;
            return Value(std::move(obj));
        }
        while (true) {
            skip_ws();
            std::string key = parse_string();
            skip_ws();
            if (i >= s.size() || s[i] != ':') fail("expected ':'");
            ++i;
            Value v = parse_value(depth + 1);
            if (!index && obj.size() >= 16) {
                index = std::make_unique<std::unordered_map<
                    std::string, size_t, SeededStringHash>>();
                index->reserve(obj.size() * 2);
                for (size_t k = 0; k < obj.size(); ++k)
                    index->emplace(obj[k].first, k);
            }
            if (index) {
                auto it = index->find(key);
                if (it != index->end()) {
                    obj[it->second].second = std::move(v);
                } else {
                    index->emplace(key, obj.size());
                    obj.emplace_back(std::move(key), std::move(v));
                }
            } else {
                bool replaced = false;
                for (auto& kv : obj) {
                    if (kv.first == key) {
                        kv.second = std::move(v);
                        replaced = true;
                        break;
                    }
                }
                if (!replaced) obj.emplace_back(std::move(key), std::move(v));
            }
            skip_ws();
            if (i < s.size() && s[i] == ',') {
                ++i;
                continue;
            }
            if (i < s.size() && s[i] == '}') {
                ++i;
                return Value(std::move(obj));
            }
            fail("expected ',' or '}'");
        }
    }
    YTDLP_NOINLINE Value parse_array(int depth) {
        ++i;  // '['
        Value::Array arr;
        skip_ws();
        if (i < s.size() && s[i] == ']') {
            ++i;
            return Value(std::move(arr));
        }
        while (true) {
            arr.push_back(parse_value(depth + 1));
            skip_ws();
            if (i < s.size() && s[i] == ',') {
                ++i;
                continue;
            }
            if (i < s.size() && s[i] == ']') {
                ++i;
                return Value(std::move(arr));
            }
            fail("expected ',' or ']'");
        }
    }
#undef YTDLP_NOINLINE
    Value parse_value(int depth = 0) {
        if (depth > kMaxDepth) fail("nesting too deep");
        charge_node();
        skip_ws();
        if (i >= s.size()) fail("unexpected end");
        char c = s[i];
        if (c == '"') return Value(parse_string());
        if (c == '{') return parse_object(depth);
        if (c == '[') return parse_array(depth);
        if (s.compare(i, 4, "true") == 0) {
            i += 4;
            return Value(true);
        }
        if (s.compare(i, 5, "false") == 0) {
            i += 5;
            return Value(false);
        }
        if (s.compare(i, 4, "null") == 0) {
            i += 4;
            return Value(nullptr);
        }
        // Strict JSON number: -?(0|[1-9][0-9]*)(\.[0-9]+)?([eE][+-]?[0-9]+)?
        // (The old code swallowed any of [0-9.eE+-], so "2+3" parsed as 2
        // and jsinterp's json.loads() fallback returned the left operand.)
        size_t start = i;
        if (i < s.size() && s[i] == '-') ++i;
        if (i >= s.size() || !std::isdigit((unsigned char)s[i])) fail("bad number");
        if (s[i] == '0') ++i;
        else while (i < s.size() && std::isdigit((unsigned char)s[i])) ++i;
        if (i < s.size() && s[i] == '.') {
            ++i;
            if (i >= s.size() || !std::isdigit((unsigned char)s[i])) fail("bad number");
            while (i < s.size() && std::isdigit((unsigned char)s[i])) ++i;
        }
        if (i < s.size() && (s[i] == 'e' || s[i] == 'E')) {
            ++i;
            if (i < s.size() && (s[i] == '+' || s[i] == '-')) ++i;
            if (i >= s.size() || !std::isdigit((unsigned char)s[i])) fail("bad number");
            while (i < s.size() && std::isdigit((unsigned char)s[i])) ++i;
        }
        if (i < s.size() && (std::isalnum((unsigned char)s[i]) || s[i] == '.' || s[i] == '+' || s[i] == '-'))
            fail("bad number");
        // strtod (unlike the old std::stod) does not throw on
        // overflow/underflow: 1e999 would silently become inf, which
        // dump() then rejects as non-finite. Restore stod semantics
        // via errno: ERANGE covers overflow to HUGE_VAL and
        // underflow to zero/subnormal, exactly what stod rejected.
        errno = 0;
        double d = std::strtod(s.c_str() + start, nullptr);
        if (errno == ERANGE) fail("bad number");
        return Value(d);
    }
};

}  // namespace

std::string Value::dump() const {
    std::string out;
    out.reserve(dump_size_estimate(*this, size_t{64} << 20));
    dump_into(*this, out);
    return out;
}

Value parse_json(const std::string& text) {
    Parser p(text);
    Value v = p.parse_value();
    p.skip_ws();
    if (p.i != text.size()) throw std::invalid_argument("trailing data after JSON value");
    return v;
}

Value parse_json_budgeted(const std::string& text, size_t max_nodes,
                          size_t max_string_bytes, size_t* nodes_used,
                          size_t* string_bytes_used) {
    Parser p(text);
    p.max_nodes = max_nodes;
    p.max_string_bytes = max_string_bytes;
    try {
        Value v = p.parse_value();
        p.skip_ws();
        if (p.i != text.size())
            throw std::invalid_argument("trailing data after JSON value");
        if (nodes_used) *nodes_used = p.nodes_used;
        if (string_bytes_used) *string_bytes_used = p.string_bytes_used;
        return v;
    } catch (...) {
        if (nodes_used) *nodes_used = p.nodes_used;
        if (string_bytes_used) *string_bytes_used = p.string_bytes_used;
        throw;
    }
}

std::string json_escape(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 2);
    append_json_escaped(out, s);
    return out;
}

}  // namespace ytdlp
