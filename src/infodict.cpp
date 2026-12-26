// Minimal JSON value type. See infodict.hpp.
#include "infodict.hpp"

#include <cmath>
#include <cstdio>
#include <stdexcept>
#include <unordered_map>

namespace ytdlp {

bool Value::truthy() const {
    switch (type_) {
        case Type::Null: return false;
        case Type::Bool: return bool_;
        case Type::Number: return num_ != 0;
        case Type::String: return !str_.empty();
        case Type::Array: return arr_ && !arr_->empty();
        case Type::Object: return obj_ && !obj_->empty();
    }
    return false;
}

const Value* Value::find(const std::string& key) const {
    if (type_ != Type::Object || !obj_) return nullptr;
    for (const auto& kv : *obj_) {
        if (kv.first == key) return &kv.second;
    }
    return nullptr;
}

Value* Value::find(const std::string& key) {
    if (type_ != Type::Object || !obj_) return nullptr;
    for (auto& kv : *obj_) {
        if (kv.first == key) return &kv.second;
    }
    return nullptr;
}

void Value::set(const std::string& key, Value v) {
    if (type_ != Type::Object) {
        type_ = Type::Object;
        obj_ = std::make_shared<Object>();
    }
    for (auto& kv : *obj_) {
        if (kv.first == key) {
            kv.second = std::move(v);
            return;
        }
    }
    obj_->emplace_back(key, std::move(v));
}

bool Value::erase(const std::string& key) {
    if (type_ != Type::Object || !obj_) return false;
    for (auto it = obj_->begin(); it != obj_->end(); ++it) {
        if (it->first == key) {
            obj_->erase(it);
            return true;
        }
    }
    return false;
}

std::string Value::get_string(const std::string& key, const std::string& def) const {
    const Value* v = find(key);
    return (v && v->is_string()) ? v->as_string() : def;
}

double Value::get_number(const std::string& key, double def) const {
    const Value* v = find(key);
    return (v && v->is_number()) ? v->as_number() : def;
}

bool Value::get_bool(const std::string& key, bool def) const {
    const Value* v = find(key);
    return (v && v->is_bool()) ? v->as_bool() : def;
}

Value Value::shallow_copy() const {
    if (type_ == Type::Array) return Value(*arr_);
    if (type_ == Type::Object) return Value(*obj_);
    return *this;
}

Value Value::deep_copy() const {
    if (type_ == Type::Array) {
        Array out;
        for (const auto& item : *arr_) out.push_back(item.deep_copy());
        return Value(std::move(out));
    }
    if (type_ == Type::Object) {
        Object out;
        for (const auto& kv : *obj_) out.emplace_back(kv.first, kv.second.deep_copy());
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
        case Type::Array: return *arr_ == *other.arr_;
        case Type::Object: return *obj_ == *other.obj_;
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

void dump_into(const Value& v, std::string& out) {
    switch (v.type()) {
        case Value::Type::Null: out += "null"; break;
        case Value::Type::Bool: out += v.as_bool() ? "true" : "false"; break;
        case Value::Type::Number: {
            double d = v.as_number();
            if (!std::isfinite(d)) throw std::invalid_argument("non-finite number in JSON");
            if (d == std::trunc(d) && std::fabs(d) < 9007199254740992.0) {
                char buf[32];
                std::snprintf(buf, sizeof buf, "%lld", static_cast<long long>(d));
                out += buf;
            } else {
                char buf[40];
                std::snprintf(buf, sizeof buf, "%.17g", d);
                out += buf;
            }
            break;
        }
        case Value::Type::String: out += json_escape(v.as_string()); break;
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
                out += json_escape(kv.first);
                out += ':';
                dump_into(kv.second, out);
            }
            out += '}';
            break;
        }
    }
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
            size_t close = s.find('"', i);
            if (close != std::string::npos && close - i < 4096) out.reserve(close - i);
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
    Value parse_value(int depth = 0) {
        if (depth > kMaxDepth) fail("nesting too deep");
        charge_node();
        skip_ws();
        if (i >= s.size()) fail("unexpected end");
        char c = s[i];
        if (c == '"') return Value(parse_string());
        if (c == '{') {
            ++i;
            Value::Object obj;
            // Key -> position index, built lazily once the object is
            // big enough that the linear duplicate scan (O(k^2) for
            // k keys, ~7x on 200-key objects) would dominate.
            std::unordered_map<std::string, size_t> index;
            bool indexed = false;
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
                if (!indexed && obj.size() >= 16) {
                    index.reserve(obj.size() * 2);
                    for (size_t k = 0; k < obj.size(); ++k) index.emplace(obj[k].first, k);
                    indexed = true;
                }
                if (indexed) {
                    auto it = index.find(key);
                    if (it != index.end()) {
                        obj[it->second].second = std::move(v);
                    } else {
                        index.emplace(key, obj.size());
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
        if (c == '[') {
            ++i;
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
        try {
            return Value(std::stod(s.substr(start, i - start)));
        } catch (...) {
            fail("bad number");
        }
    }
};

}  // namespace

std::string Value::dump() const {
    std::string out;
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
    static const char* kHex = "0123456789abcdef";
    std::string out = "\"";
    for (unsigned char c : s) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20) {
                    out += "\\u00";
                    out += kHex[c >> 4];
                    out += kHex[c & 0xF];
                } else {
                    out += static_cast<char>(c);
                }
        }
    }
    out += '"';
    return out;
}

}  // namespace ytdlp
