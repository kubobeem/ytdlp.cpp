// Minimal JSON value type shared by the postprocessor / plugin ports.
// yt-dlp info dicts are arbitrary JSON-shaped data; there is no other
// JSON library in this project (cache.py keeps raw JSON text), so this
// small variant + parser/serializer lives here. Numbers are doubles
// (Python ints/floats both land here; integral doubles dump as ints).
#pragma once

#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace ytdlp {

class Value {
public:
    enum class Type { Null, Bool, Number, String, Array, Object };

    using Array = std::vector<Value>;
    // Objects keep insertion order (Python dicts do too).
    using Object = std::vector<std::pair<std::string, Value>>;

    // Storage is a union (string | shared container) so a Value is
    // 48 bytes, not 80: a 20k-entry playlist tree holds ~1M Values,
    // and the old layout paid for a std::string plus two shared_ptrs
    // in every scalar node. Copying a container Value still shares
    // it (shared_ptr), exactly as before; copying a string copies it.
    Value() : type_(Type::Null), ptr_() {}  // null
    Value(std::nullptr_t) : type_(Type::Null), ptr_() {}
    Value(bool b) : type_(Type::Bool), bool_(b), ptr_() {}
    Value(int i) : type_(Type::Number), num_(i), ptr_() {}
    Value(long long i) : type_(Type::Number), num_(static_cast<double>(i)), ptr_() {}
    Value(double d) : type_(Type::Number), num_(d), ptr_() {}
    Value(const char* s) : type_(Type::String), str_(s ? s : "") {}
    Value(std::string s) : type_(Type::String), str_(std::move(s)) {}
    Value(Array a)
        : type_(Type::Array), ptr_(std::make_shared<Array>(std::move(a))) {}
    Value(Object o)
        : type_(Type::Object), ptr_(std::make_shared<Object>(std::move(o))) {}

    Value(const Value& other) : type_(other.type_), bool_(other.bool_), num_(other.num_) {
        if (type_ == Type::String) new (&str_) std::string(other.str_);
        else new (&ptr_) std::shared_ptr<void>(other.ptr_);
    }
    Value(Value&& other) noexcept
        : type_(other.type_), bool_(other.bool_), num_(other.num_) {
        if (type_ == Type::String) {
            new (&str_) std::string(std::move(other.str_));
            other.str_.~basic_string();
            new (&other.ptr_) std::shared_ptr<void>();
        } else {
            new (&ptr_) std::shared_ptr<void>(std::move(other.ptr_));
        }
        other.type_ = Type::Null;
    }
    Value& operator=(const Value& other) {
        if (this != &other) {
            Value tmp(other);
            *this = std::move(tmp);
        }
        return *this;
    }
    Value& operator=(Value&& other) noexcept {
        if (this != &other) {
            destroy();
            type_ = other.type_;
            bool_ = other.bool_;
            num_ = other.num_;
            if (type_ == Type::String) {
                new (&str_) std::string(std::move(other.str_));
                other.str_.~basic_string();
                new (&other.ptr_) std::shared_ptr<void>();
            } else {
                new (&ptr_) std::shared_ptr<void>(std::move(other.ptr_));
            }
            other.type_ = Type::Null;
        }
        return *this;
    }
    ~Value() { destroy(); }
    // Moves are noexcept (above): without that, vector<Value>/
    // Object reallocation (parse, deep_copy) falls back to
    // copying every element, re-allocating each long string/key.

    static Value array(std::initializer_list<Value> items) { return Value(Array(items)); }
    static Value object(std::initializer_list<std::pair<std::string, Value>> items) {
        return Value(Object(items));
    }

    Type type() const { return type_; }
    bool is_null() const { return type_ == Type::Null; }
    bool is_bool() const { return type_ == Type::Bool; }
    bool is_number() const { return type_ == Type::Number; }
    bool is_string() const { return type_ == Type::String; }
    bool is_array() const { return type_ == Type::Array; }
    bool is_object() const { return type_ == Type::Object; }

    // Python truthiness ("" / 0 / [] / {} / null are falsy).
    bool truthy() const;

    bool as_bool() const { return bool_; }
    double as_number() const { return num_; }
    // Non-strings read as "" (the pre-union layout always held an
    // empty string); unchecked callers on malformed upstream data
    // rely on that instead of reading the shared_ptr as a string.
    const std::string& as_string() const {
        if (type_ == Type::String) return str_;
        static const std::string empty;
        return empty;
    }
    const Array& as_array() const { return *static_cast<const Array*>(ptr_.get()); }
    Array& as_array() { return *static_cast<Array*>(ptr_.get()); }
    const Object& as_object() const { return *static_cast<const Object*>(ptr_.get()); }
    Object& as_object() { return *static_cast<Object*>(ptr_.get()); }

    // Object lookup; nullptr when absent or not an object. Keys are
    // string_views so literal/long keys cost no temporary std::string
    // per call (std::string keys convert implicitly).
    const Value* find(std::string_view key) const;
    Value* find(std::string_view key);
    bool contains(std::string_view key) const { return find(key) != nullptr; }
    // Insert or replace (appends when new, like dict assignment).
    // The key string is only materialized when inserting a new key.
    void set(std::string_view key, Value v);
    bool erase(std::string_view key);

    // Typed getters with defaults (missing / wrong type -> default).
    std::string get_string(std::string_view key, const std::string& def = "") const;
    double get_number(std::string_view key, double def = 0) const;
    bool get_bool(std::string_view key, bool def = false) const;

    // dict(d) in Python: a new object sharing the values (shallow copy).
    Value shallow_copy() const;
    // copy.deepcopy: fully independent copy.
    Value deep_copy() const;

    bool operator==(const Value& other) const;
    bool operator!=(const Value& other) const { return !(*this == other); }

    // JSON text (compact, no spaces). Throws std::invalid_argument on
    // non-finite numbers.
    std::string dump() const;

private:
    void destroy() {
        if (type_ == Type::String) str_.~basic_string();
        else ptr_.~shared_ptr();
    }

    Type type_ = Type::Null;
    bool bool_ = false;
    double num_ = 0;
    union {
        std::string str_;             // Type::String
        std::shared_ptr<void> ptr_;   // Type::Array/Object (shared)
    };
};

// Throws std::invalid_argument on malformed JSON. Duplicate object keys:
// last one wins (like Python's json.loads).
Value parse_json(const std::string& text);

// parse_json with a construction budget, charged *during* the parse
// so a hostile document is rejected before it has allocated far
// more than the budget allows: every value (container or scalar)
// costs one node, every string (keys included) costs its decoded
// length in bytes. A small text can describe a huge tree
// ("[[0],[0],...]" is 4 bytes per two nodes, and each node is a
// ~100-byte Value plus its container allocation), so callers that
// parse untrusted embedded JSON should bound it this way instead
// of validating the finished tree. Exceeding either limit throws
// std::invalid_argument, like a malformed document. When the
// out-parameters are given they receive the amounts consumed, so a
// caller parsing several documents against one shared budget can
// deduct them (they are set even when the parse throws).
Value parse_json_budgeted(const std::string& text, size_t max_nodes,
                          size_t max_string_bytes,
                          size_t* nodes_used = nullptr,
                          size_t* string_bytes_used = nullptr);

// Escape a string as a JSON string literal (with quotes).
std::string json_escape(const std::string& s);

}  // namespace ytdlp
