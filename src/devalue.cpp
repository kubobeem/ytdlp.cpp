#include "devalue.hpp"

#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <variant>

#include "cookies.hpp"  // base64_decode_bytes
#include "seeded_hash.hpp"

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

// Construction budget, charged *before* the allocation it pays for.
//
// The index graph amplifies a small payload: one 100 KB leaf string
// referenced 10000 times is ~120 KB of input but every reference is a
// fresh std::string copy in the result (Value strings are by value),
// a TypedArray expands its backing buffer into one Value per item,
// and a DataView substr copies the viewed bytes per view. Validating
// the finished tree (the walk at the end of devalue_parse_iter) is
// too late: gigabytes are already allocated by then. So charge
// cumulatively while building, against the same limits the final
// walk enforces:
//  - bytes: every string/key copy actually made (a referenced string
//    is charged per reference, since each is a real copy), every
//    base64 decode (estimated before decoding), every DataView
//    result (its expanded length);
//  - nodes: every container slot created (array/Set/Map/object
//    entries) and every TypedArray item, before allocating them.
// Exceeding either throws BudgetExceeded, which aborts the whole
// parse; the partially built graph is dismantled iteratively.
constexpr int kMaxDepth = 512;
constexpr size_t kMaxNodes = size_t(1) << 20;
constexpr size_t kMaxBytes = size_t(64) << 20;

struct BudgetExceeded {};  // not a std::exception: branch handlers must not swallow it

struct Budget {
    size_t bytes = 0;
    size_t nodes = 0;
    void charge_bytes(size_t n) {
        if (n > kMaxBytes - bytes) throw BudgetExceeded{};
        bytes += n;
    }
    void charge_nodes(size_t n) {
        if (n > kMaxNodes - nodes) throw BudgetExceeded{};
        nodes += n;
    }
    // Charge n container slots at a realistic per-slot byte
    // cost, before allocating them.  Node count alone priced a
    // 1M-key object at the node cap while its transient
    // construction state -- one stack Frame per key, the
    // entries vector, the slot hash map, and the result object
    // itself -- measured ~357 MB RSS.  The per-slot charges
    // below (frame + result slot + entries/hash share) make
    // the byte budget bind first, at roughly the memory the
    // construction actually holds.
    void charge_slots(size_t n, size_t bytes_per_slot) {
        charge_nodes(n);
        if (bytes_per_slot && n > (kMaxBytes - bytes) / bytes_per_slot)
            throw BudgetExceeded{};
        bytes += n * bytes_per_slot;
    }
};
// Per-slot construction charges (see Budget::charge_slots).
constexpr size_t kArraySlotCharge = 320;   // frame + result Value
constexpr size_t kObjectEntryCharge = 448; // + entries pair + slot hash
constexpr size_t kMapPairCharge = 768;     // pair container + 2 frames
constexpr size_t kTypedItemCharge = 96;    // one Value in the array
constexpr size_t kRevivedSlotCharge = 128; // walk queue + retained slot

// Upper bound on the decoded size of a base64 string, for charging
// before decoding. Padding only shrinks the result.
size_t base64_decoded_estimate(const std::string& s) {
    size_t pad = 0;
    if (!s.empty() && s.back() == '=') ++pad;
    if (s.size() > 1 && s[s.size() - 2] == '=') ++pad;
    size_t est = ((s.size() + 3) / 4) * 3;
    return est > pad ? est - pad : 0;
}

// Type names come from the payload and can be megabytes long; keep
// them out of error strings (which would copy them per reference).
std::string short_name(const std::string& s) {
    return s.size() > 64 ? s.substr(0, 64) + "..." : s;
}

// One stack entry. Either resolve `source` (an index into parsed) into
// target[index], or run a reviver on the already-resolved target[index].
struct Frame {
    Value target;  // Array or Object container (shared, mutated in place)
    std::variant<long long, std::string> index;  // array offset / object key
    // source >= 0: parsed index to resolve. reviver: run after resolution.
    // The reviver name/function are borrowed from the revivers
    // map (which outlives the parse): copying them into every
    // frame inflated the per-key transient this budget prices.
    bool is_reviver = false;
    long long source = 0;
    const std::string* reviver_name = nullptr;
    long long reviver_source = 0;
    const std::function<Value(const Value&)>* reviver = nullptr;
    // index is a slot position in an object (see push_object_frames),
    // not an array offset.
    bool index_is_slot = false;
};

void assign(Value& target, const Frame& frame, Value v) {
    if (std::holds_alternative<long long>(frame.index)) {
        long long i = std::get<long long>(frame.index);
        if (frame.index_is_slot) {
            target.as_object().at(static_cast<size_t>(i)).second = std::move(v);
        } else {
            target.as_array().at(static_cast<size_t>(i)) = std::move(v);
        }
    } else {
        target.set(std::get<std::string>(frame.index), std::move(v));
    }
}

// Pointer to the already-resolved child, without copying it (a string
// child copy is exactly the amplification the budget exists to stop).
const Value* fetch_ptr(const Value& target, const Frame& frame) {
    if (std::holds_alternative<long long>(frame.index)) {
        long long i = std::get<long long>(frame.index);
        if (frame.index_is_slot)
            return &target.as_object().at(static_cast<size_t>(i)).second;
        return &target.as_array().at(static_cast<size_t>(i));
    }
    return target.find(std::get<std::string>(frame.index));
}

// Queue child-resolution frames for an object under construction.
// `entries` are the valid (key, source index) pairs in payload
// order; frames are pushed in that order, so the stack resolves
// them in reverse, exactly as before.
//
// Small objects keep the plain path: assign() finds the key with
// Value::set's linear scan. That scan is quadratic in the key
// count (40k keys took ~18 s), so past a small threshold the
// object is pre-filled with null placeholders and each frame
// carries its slot position instead of the key. Placeholder order
// reproduces the old semantics: frames resolve in reverse payload
// order, so set() appended keys in that order (a duplicated key
// lands where its last occurrence resolves, i.e. early) and the
// first occurrence's value, assigned last, wins. Scanning
// `entries` in reverse and appending first-seen keys yields that
// same order, and every duplicate frame writes the same slot in
// the same reverse order, so the same value wins.
void push_object_frames(Value& result,
                        const std::vector<std::pair<std::string, long long>>& entries,
                        std::vector<Frame>& stack) {
    constexpr size_t kSlotThreshold = 16;
    // Reserve once: growing the frame stack / result object by
    // doubling transiently holds two copies of each.
    stack.reserve(stack.size() + entries.size());
    if (entries.size() <= kSlotThreshold) {
        for (const auto& [key, src] : entries)
            stack.push_back(Frame{result, key, false, src, nullptr, 0, nullptr});
        return;
    }
    // Keyed by view into `entries` (which outlives this call):
    // copying every key into the hash map was another full set
    // of key allocations on top of the entries and the result.
    std::unordered_map<std::string_view, size_t,
                       SeededStringHash> slot_of;
    slot_of.reserve(entries.size() * 2);
    result.as_object().reserve(entries.size());
    for (auto it = entries.rbegin(); it != entries.rend(); ++it) {
        if (slot_of.emplace(it->first, result.as_object().size()).second)
            result.as_object().emplace_back(it->first, Value());
    }
    for (const auto& [key, src] : entries) {
        Frame frame;
        frame.target = result;
        frame.index = static_cast<long long>(
            slot_of.find(std::string_view(key))->second);
        frame.index_is_slot = true;
        frame.source = src;
        stack.push_back(std::move(frame));
    }
}

// Charge what a reviver handed back, before it is retained. The
// walk is deep: a reviver that parses embedded JSON (EmptyRef)
// returns a whole tree, and charging only its top-level size let
// a ~4 MB payload allocate hundreds of MB inside the reviver and
// keep it for the price of one array. Containers are charged
// once per identity (they are shared, so a DAG costs what was
// allocated; the final walk still bounds the expanded form),
// strings per occurrence (each is its own copy). Returning the
// resolved child itself (identity revivers) allocated nothing.
void charge_revived(Budget& budget, const Value& revived, const Value& cur) {
    bool same_container =
        (revived.is_array() && cur.is_array() &&
         &revived.as_array() == &cur.as_array()) ||
        (revived.is_object() && cur.is_object() &&
         &revived.as_object() == &cur.as_object());
    if (same_container) return;
    budget.charge_slots(1, kRevivedSlotCharge);  // the root slot
    std::vector<const Value*> pending{&revived};
    std::unordered_set<const void*> seen;
    while (!pending.empty()) {
        const Value* v = pending.back();
        pending.pop_back();
        if (v->is_string()) {
            budget.charge_bytes(v->as_string().size() +
                                kRevivedSlotCharge);
        } else if (v->is_array()) {
            if (!seen.insert(static_cast<const void*>(&v->as_array())).second)
                continue;
            // Charge the slots before queueing them, so a wide
            // container cannot inflate `pending` past the budget
            // on its way to being rejected.
            budget.charge_slots(v->as_array().size(),
                                kRevivedSlotCharge);
            for (const Value& e : v->as_array()) pending.push_back(&e);
        } else if (v->is_object()) {
            if (!seen.insert(static_cast<const void*>(&v->as_object())).second)
                continue;
            budget.charge_slots(v->as_object().size(),
                                kRevivedSlotCharge);
            for (const auto& kv : v->as_object()) {
                budget.charge_bytes(kv.first.size());
                pending.push_back(&kv.second);
            }
        }
    }
}

// Iteratively clear every container created here that is reachable
// from root, so destroying a cyclic/deep graph does not recurse.
// Only containers are queued (Value copies of them are shared_ptr
// bumps); queueing string Values would copy the very strings whose
// total size forced the rejection. Containers aliased from the
// parsed input or built by a reviver are traversed but not cleared.
// Each created container is also held by `resolved`/the frame stack,
// so clearing one cannot cascade into destroying the next.
void dismantle(const Value& root,
               const std::unordered_set<const void*>& created_containers) {
    std::vector<Value> pending;
    std::unordered_set<const void*> seen;
    if (root.is_array() || root.is_object()) pending.push_back(root);
    while (!pending.empty()) {
        Value v = std::move(pending.back());
        pending.pop_back();
        const void* id = v.is_array()
                             ? static_cast<const void*>(&v.as_array())
                             : static_cast<const void*>(&v.as_object());
        if (!seen.insert(id).second) continue;
        if (v.is_array()) {
            for (const Value& e : v.as_array())
                if (e.is_array() || e.is_object()) pending.push_back(e);
            if (created_containers.count(id)) v.as_array().clear();
        } else {
            for (const auto& kv : v.as_object())
                if (kv.second.is_array() || kv.second.is_object())
                    pending.push_back(kv.second);
            if (created_containers.count(id)) v.as_object().clear();
        }
    }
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

    Budget budget;
    Value return_value = Value::array({Value()});
    // Identities of containers created here (not aliased from the
    // parsed input), for dismantling a rejected result below.
    std::unordered_set<const void*> created_containers;
    std::vector<Frame> stack;
    stack.push_back(Frame{return_value, 0LL, false, 0, nullptr, 0, nullptr});

    try {
        budget.charge_slots(1, kArraySlotCharge);  // the root slot
        while (!stack.empty()) {
            Frame frame = std::move(stack.back());
            stack.pop_back();

            if (frame.is_reviver) {
                try {
                    static const Value kNull;
                    const Value* cur = fetch_ptr(frame.target, frame);
                    if (!cur) cur = &kNull;
                    Value revived = (*frame.reviver)(*cur);
                    charge_revived(budget, revived, *cur);
                    assign(frame.target, frame, std::move(revived));
                } catch (const BudgetExceeded&) {
                    throw;
                } catch (const std::exception& e) {
                    note_error("failed to parse " + std::to_string(frame.reviver_source) +
                               " as '" +
                                   short_name(frame.reviver_name
                                                  ? *frame.reviver_name
                                                  : std::string()) +
                                   "': " + e.what());
                    assign(frame.target, frame, Value());
                }
                continue;
            }

            long long source = frame.source;
            auto res_it = resolved.find(source);
            if (res_it != resolved.end()) {
                // Containers are shared (cheap; expanded size is the
                // final walk's concern). A string here is an
                // ArrayBuffer retained for TypedArray/DataView
                // backing: assigning it copies every byte.
                if (res_it->second.is_string())
                    budget.charge_bytes(res_it->second.as_string().size());
                assign(frame.target, frame, res_it->second);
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
                    const std::string& type_name = arr[0].as_string();
                    auto rev_it = revivers.find(type_name);
                    if (rev_it != revivers.end()) {
                        auto child = as_int(arr.size() > 1 ? arr[1] : Value());
                        if (!child || *child == source) {
                            note_error("'" + short_name(type_name) +
                                       "' cannot point to itself (index: " + std::to_string(source) + ")");
                            continue;
                        }
                        // Two stack frames per reviver reference.
                        budget.charge_bytes(2 * kArraySlotCharge);
                        Frame rev;
                        rev.target = frame.target;
                        rev.index = frame.index;
                        rev.index_is_slot = frame.index_is_slot;
                        rev.is_reviver = true;
                        rev.reviver_name = &rev_it->first;
                        rev.reviver_source = *child;
                        rev.reviver = &rev_it->second;
                        stack.push_back(std::move(rev));
                        Frame child_frame;
                        child_frame.target = frame.target;
                        child_frame.index = frame.index;
                        child_frame.index_is_slot = frame.index_is_slot;
                        child_frame.source = *child;
                        stack.push_back(std::move(child_frame));
                        continue;
                    }
                    if (type_name == "Date" || type_name == "RegExp") {
                        // RegExp flags in value[2] are ignored, as in Python.
                        if (arr.size() > 1 && arr[1].is_string()) {
                            budget.charge_bytes(arr[1].as_string().size());
                            result = Value(arr[1].as_string());
                        }
                    } else if (type_name == "Set") {
                        budget.charge_slots(arr.size() - 1,
                                            kArraySlotCharge);
                        result = Value::Array(arr.size() - 1, Value());
                        created_container = true;
                        for (size_t off = 0; off + 1 < arr.size(); ++off) {
                            auto src = as_int(arr[off + 1]);
                            if (!src) { note_error("invalid index in Set"); continue; }
                            stack.push_back(Frame{result, static_cast<long long>(off), false, *src, nullptr, 0, nullptr});
                        }
                    } else if (type_name == "Map") {
                        size_t pairs = arr.size() > 1 ? (arr.size() - 1) / 2 : 0;
                        budget.charge_nodes(pairs * 2);  // pair slots
                        budget.charge_slots(pairs, kMapPairCharge);
                        result = Value::array({});
                        created_container = true;
                        result.as_array().reserve(pairs);
                        for (size_t off = 1; off + 1 < arr.size(); off += 2) {
                            auto k = as_int(arr[off]);
                            auto v = as_int(arr[off + 1]);
                            if (!k || !v) { note_error("invalid index in Map"); continue; }
                            Value pair = Value::array({Value(), Value()});
                            stack.push_back(Frame{pair, 0LL, false, *k, nullptr, 0, nullptr});
                            stack.push_back(Frame{pair, 1LL, false, *v, nullptr, 0, nullptr});
                            result.as_array().push_back(pair);
                        }
                    } else if (type_name == "Object") {
                        if (arr.size() > 1) {
                            // A string is copied; a container is
                            // aliased from the parsed input as-is.
                            if (arr[1].is_string())
                                budget.charge_bytes(arr[1].as_string().size());
                            result = arr[1];
                        }
                    } else if (type_name == "BigInt") {
                        // int(value[1]) in Python; value[1] is a digit string.
                        if (arr.size() > 1 && arr[1].is_string()) {
                            // Charged per reference: re-parsing a
                            // huge digit string per reference is the
                            // amplification, not the result.
                            budget.charge_bytes(arr[1].as_string().size());
                            try {
                                result = Value(static_cast<double>(std::stoll(arr[1].as_string())));
                            } catch (...) {
                                result = Value();
                            }
                        }
                    } else if (type_name == "null") {
                        size_t pairs = arr.size() > 1 ? (arr.size() - 1) / 2 : 0;
                        // Charge slots and key copies up front,
                        // before the entries vector / frames / slot
                        // hash allocate: charging inside the loop
                        // let a 1M-key object allocate most of its
                        // transient state before the budget bound.
                        size_t key_bytes = 0;
                        for (size_t off = 1; off + 1 < arr.size(); off += 2)
                            if (arr[off].is_string())
                                key_bytes += arr[off].as_string().size();
                        budget.charge_slots(pairs, kObjectEntryCharge);
                        budget.charge_bytes(key_bytes * 2);
                        result = Value::object({});
                        created_container = true;
                        std::vector<std::pair<std::string, long long>> entries;
                        entries.reserve(pairs);
                        for (size_t off = 1; off + 1 < arr.size(); off += 2) {
                            if (!arr[off].is_string()) { note_error("invalid key in null-object"); continue; }
                            auto v = as_int(arr[off + 1]);
                            if (!v) { note_error("invalid index in null-object"); continue; }
                            entries.emplace_back(arr[off].as_string(), *v);
                        }
                        push_object_frames(result, entries, stack);
                    } else if (type_name == "ArrayBuffer") {
                        try {
                            if (arr.size() < 2 || !arr[1].is_string())
                                throw std::runtime_error("Invalid ArrayBuffer encoding");
                            if (arr[1].as_string().size() > (90u << 20))
                                throw std::runtime_error("ArrayBuffer too large");
                            budget.charge_bytes(base64_decoded_estimate(arr[1].as_string()));
                            auto bytes = base64_decode_bytes(arr[1].as_string());
                            if (bytes.size() > (64u << 20))
                                throw std::runtime_error("ArrayBuffer too large");
                            result = Value(std::string(bytes.begin(), bytes.end()));
                        } catch (const BudgetExceeded&) {
                            throw;
                        } catch (const std::exception& e) {
                            note_error(std::string("Invalid ArrayBuffer at ") + std::to_string(source) + ": " + e.what());
                            result = Value();
                        }
                    } else if (array_type_lookup().count(type_name) || type_name == "DataView") {
                        try {
                            if (arr.size() < 2) throw std::runtime_error("Missing ArrayBuffer reference");
                            // View the backing bytes in place where
                            // possible: copying the whole buffer per
                            // view is the amplification. `owned`
                            // holds an inline decode; otherwise the
                            // bytes live in the parsed input or in
                            // the retained resolved buffer, both of
                            // which outlive this branch.
                            std::vector<uint8_t> owned;
                            const uint8_t* data = nullptr;
                            size_t data_size = 0;
                            if (arr[1].is_string()) {
                                if (arr[1].as_string().size() > (90u << 20))
                                    throw std::runtime_error("ArrayBuffer too large");
                                budget.charge_bytes(base64_decoded_estimate(arr[1].as_string()));
                                owned = base64_decode_bytes(arr[1].as_string());
                                if (owned.size() > (64u << 20))
                                    throw std::runtime_error("ArrayBuffer too large");
                                data = owned.data();
                                data_size = owned.size();
                            } else {
                                auto buffer_index = as_int(arr[1]);
                                if (!buffer_index || *buffer_index < 0 ||
                                    *buffer_index >= static_cast<long long>(parsed_arr.size()))
                                    throw std::runtime_error("Invalid ArrayBuffer index");
                                auto buf_it = resolved.find(*buffer_index);
                                if (buf_it != resolved.end()) {
                                    if (!buf_it->second.is_string())
                                        throw std::runtime_error("Invalid ArrayBuffer reference");
                                    const std::string& buf = buf_it->second.as_string();
                                    data = reinterpret_cast<const uint8_t*>(buf.data());
                                    data_size = buf.size();
                                } else {
                                    const Value& buffer = parsed_arr[static_cast<size_t>(*buffer_index)];
                                    if (buffer.is_string()) {
                                        const std::string& buf = buffer.as_string();
                                        data = reinterpret_cast<const uint8_t*>(buf.data());
                                        data_size = buf.size();
                                    } else if (buffer.is_array() && buffer.as_array().size() >= 2 &&
                                               buffer.as_array()[0].is_string() &&
                                               buffer.as_array()[0].as_string() == "ArrayBuffer" &&
                                               buffer.as_array()[1].is_string()) {
                                        const std::string& enc = buffer.as_array()[1].as_string();
                                        if (enc.size() > (90u << 20))
                                            throw std::runtime_error("ArrayBuffer too large");
                                        budget.charge_bytes(base64_decoded_estimate(enc));
                                        auto bytes = base64_decode_bytes(enc);
                                        if (bytes.size() > (64u << 20))
                                            throw std::runtime_error("ArrayBuffer too large");
                                        // Retain for later views (and
                                        // for the buffer's own slot,
                                        // charged again if assigned).
                                        resolved[*buffer_index] =
                                            Value(std::string(bytes.begin(), bytes.end()));
                                        const std::string& buf =
                                            resolved[*buffer_index].as_string();
                                        data = reinterpret_cast<const uint8_t*>(buf.data());
                                        data_size = buf.size();
                                    } else {
                                        throw std::runtime_error("Invalid ArrayBuffer reference");
                                    }
                                }
                            }
                            auto offset_v = arr.size() > 2 ? as_int(arr[2]) : std::optional<long long>(0);
                            if (!offset_v || *offset_v < 0) throw std::runtime_error("Invalid byte offset");
                            size_t offset = static_cast<size_t>(*offset_v);
                            std::optional<long long> length =
                                arr.size() > 3 ? as_int(arr[3]) : std::nullopt;
                            if (arr.size() > 3 && !length) throw std::runtime_error("Invalid length");
                            if (length && *length < 0) throw std::runtime_error("Invalid length");
                            if (offset > data_size)
                                throw std::runtime_error("View exceeds ArrayBuffer length");

                            if (type_name == "DataView") {
                                size_t view_len = length ? static_cast<size_t>(*length)
                                                         : data_size - offset;
                                if (view_len > data_size - offset)
                                    throw std::runtime_error("View exceeds ArrayBuffer length");
                                // Expanded bytes, charged before the copy.
                                budget.charge_bytes(view_len);
                                result = Value(std::string(
                                    reinterpret_cast<const char*>(data + offset), view_len));
                            } else {
                                const ArrayTypeInfo& info = array_type_lookup().at(type_name);
                                if (offset % info.size)
                                    throw std::runtime_error("Byte offset is not aligned");
                                size_t count;
                                if (!length) {
                                    if ((data_size - offset) % info.size)
                                        throw std::runtime_error("Byte length is not a multiple of item size");
                                    count = (data_size - offset) / info.size;
                                } else {
                                    count = static_cast<size_t>(*length);
                                    if (count > (data_size - offset) / info.size)
                                        throw std::runtime_error("View exceeds ArrayBuffer length");
                                }
                                if (count > (1u << 20))
                                    throw std::runtime_error("TypedArray too large");
                                // One Value per item, charged
                                // before allocating the array.
                                budget.charge_slots(count,
                                                    kTypedItemCharge);
                                Value::Array items;
                                items.reserve(count);
                                for (size_t i = 0; i < count; ++i) {
                                    const uint8_t* bytes = data + offset + i * info.size;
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
                                created_container = true;
                            }
                        } catch (const BudgetExceeded&) {
                            throw;
                        } catch (const std::exception& e) {
                            note_error(std::string("Invalid ") + short_name(type_name) + " at " +
                                       std::to_string(source) + ": " + e.what());
                            result = Value();
                        }
                    } else {
                        note_error("Invalid type at " + std::to_string(source) + ": '" + short_name(type_name) + "'");
                        result = Value();
                    }
                } else {
                    budget.charge_slots(arr.size(), kArraySlotCharge);
                    result = Value::Array(arr.size(), Value());
                    created_container = true;
                    for (size_t off = 0; off < arr.size(); ++off) {
                        auto src = as_int(arr[off]);
                        if (!src) { note_error("invalid index in array"); continue; }
                        stack.push_back(Frame{result, static_cast<long long>(off), false, *src, nullptr, 0, nullptr});
                    }
                }
            } else if (value.is_object()) {
                // Slots and key copies charged up front (see the
                // null-object branch): the entries vector, frame
                // stack, slot hash and result object are all
                // allocated from this charge, not before it.
                size_t key_bytes = 0;
                for (const auto& kv : value.as_object())
                    key_bytes += kv.first.size();
                budget.charge_slots(value.as_object().size(),
                                    kObjectEntryCharge);
                budget.charge_bytes(key_bytes * 2);
                result = Value::object({});
                created_container = true;
                std::vector<std::pair<std::string, long long>> entries;
                entries.reserve(value.as_object().size());
                for (const auto& [key, child] : value.as_object()) {
                    auto src = as_int(child);
                    if (!src) { note_error("invalid index in object"); continue; }
                    entries.emplace_back(key, *src);
                }
                push_object_frames(result, entries, stack);
            } else {
                // Plain scalar/string leaf. A string is copied into
                // the result on every reference (it is not retained
                // in `resolved`), so charge per reference.
                if (value.is_string()) budget.charge_bytes(value.as_string().size());
                result = value;
            }

            // Only containers are retained for later references:
            // they must keep identity (shared mutation, cycles),
            // while retaining a string would add a second copy of
            // every leaf on top of the one in the tree. Scalars and
            // strings are re-resolved (and re-charged) per reference.
            if (result.is_array() || result.is_object()) resolved[source] = result;
            if (created_container) {
                created_containers.insert(result.is_array()
                                              ? static_cast<const void*>(&result.as_array())
                                              : static_cast<const void*>(&result.as_object()));
            }
            assign(frame.target, frame, std::move(result));
        }
    } catch (const BudgetExceeded&) {
        dismantle(return_value.as_array().at(0), created_containers);
        return {Value(), first_error.empty() ? "devalue data expands too large"
                                             : first_error};
    }

    // The index graph can describe structures the JSON parser would
    // never produce: cycles ([[1],{"a":0}]), nesting far past the
    // JSON depth cap (a chain of 100k single-element arrays), and
    // DAGs that expand exponentially when serialized ([[1,1],[2,2],
    // ...]). Value::dump/deep_copy/destruction recurse over the
    // result, so validate it iteratively before handing it out:
    // depth at most the JSON cap, expanded node/byte counts bounded.
    // Construction charging above bounds what was allocated; this
    // walk bounds what sharing expands to. It walks pointers, not
    // Value copies, so checking a shared 100 KB leaf does not copy
    // it per visit.
    {
        bool too_deep = false;
        bool too_large = false;
        size_t visits = 1;  // the root, counted when queued below
        size_t expanded_bytes = 0;
        std::vector<std::pair<const Value*, int>> walk;
        walk.emplace_back(&return_value.as_array().at(0), 0);
        while (!walk.empty() && !too_deep && !too_large) {
            auto [v, depth] = walk.back();
            walk.pop_back();
            if (depth > kMaxDepth) { too_deep = true; break; }
            if (v->is_string()) {
                expanded_bytes += v->as_string().size() + 2;
                if (expanded_bytes > kMaxBytes) { too_large = true; break; }
            } else if (v->is_array()) {
                expanded_bytes += 2;
                for (const Value& e : v->as_array()) {
                    if (++visits > kMaxNodes) { too_large = true; break; }
                    walk.emplace_back(&e, depth + 1);
                }
            } else if (v->is_object()) {
                expanded_bytes += 2;
                for (const auto& kv : v->as_object()) {
                    expanded_bytes += kv.first.size() + 3;
                    if (expanded_bytes > kMaxBytes) { too_large = true; break; }
                    if (++visits > kMaxNodes) { too_large = true; break; }
                    walk.emplace_back(&kv.second, depth + 1);
                }
            }
        }
        if (too_deep || too_large) {
            note_error(too_deep ? "devalue data nested too deep"
                                : "devalue data expands too large");
            dismantle(return_value.as_array().at(0), created_containers);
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
