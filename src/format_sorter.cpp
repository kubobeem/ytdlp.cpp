// utils/_utils.py FormatSorter.
#include "format_sorter.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <memory>
#include <regex>
#include <stdexcept>
#include <unordered_map>

#include "utils_errors.hpp"
#include "utils_parse.hpp"
#include "utils_url.hpp"

namespace ytdlp {
namespace {

const std::vector<std::string>& default_order() {
    static const std::vector<std::string> order = {
        "hidden", "aud_or_vid", "hasvid", "ie_pref", "lang", "quality",
        "res", "fps", "hdr:12", "vcodec", "channels", "acodec",
        "size", "br", "asr", "proto", "ext", "hasaud", "source", "id"};
    return order;
}

Value str_arr(std::initializer_list<const char*> items) {
    Value::Array a;
    for (const char* s : items) a.emplace_back(s);
    return Value(std::move(a));
}

Value opt_str_arr(std::initializer_list<std::optional<std::string>> items) {
    Value::Array a;
    for (auto& s : items) a.emplace_back(s ? Value(*s) : Value());
    return Value(std::move(a));
}

// The pristine settings table (utils/_utils.py FormatSorter.settings).
Value build_default_settings() {
    Value::Object t;
    auto add = [&](const std::string& name, Value::Object props) {
        t.emplace_back(name, Value(std::move(props)));
    };
    auto ordered = [&](std::vector<std::optional<std::string>> order, bool regex = false) {
        Value::Array a;
        for (auto& s : order) a.emplace_back(s ? Value(*s) : Value());
        return a;
    };
    add("vcodec", {{"type", Value("ordered")},
                   {"regex", Value(true)},
                   {"order", Value(ordered({"av0?1", "vp0?9\\.0?2", "vp0?9", "[hx]265|he?vc?",
                                            "[hx]264|avc", "vp0?8", "mp4v|h263", "theora", "",
                                            std::nullopt, "none"}))}});
    add("acodec", {{"type", Value("ordered")},
                   {"regex", Value(true)},
                   {"order", Value(ordered({"[af]lac", "wav|aiff", "opus", "vorbis|ogg", "aac",
                                            "mp?4a?", "mp3", "ac-?4", "e-?a?c-?3", "ac-?3", "dts",
                                            "", std::nullopt, "none"}))}});
    add("hdr", {{"type", Value("ordered")},
                {"regex", Value(true)},
                {"field", Value("dynamic_range")},
                {"order", Value(ordered({"dv", "(hdr)?12", "(hdr)?10\\+", "(hdr)?10", "hlg", "",
                                         "sdr", std::nullopt}))}});
    add("proto", {{"type", Value("ordered")},
                  {"regex", Value(true)},
                  {"field", Value("protocol")},
                  {"order", Value(ordered({"(ht|f)tps", "(ht|f)tp$", "m3u8.*", ".*dash",
                                           "websocket_frag", "rtmpe?", "", "ws|websocket", "f4"}))}});
    add("vext", {{"type", Value("ordered")},
                 {"field", Value("video_ext")},
                 {"order", Value(str_arr({"mp4", "mov", "webm", "flv", "", "none"}))},
                 {"order_free", Value(str_arr({"webm", "mp4", "mov", "flv", "", "none"}))}});
    add("aext", {{"type", Value("ordered")},
                 {"regex", Value(true)},
                 {"field", Value("audio_ext")},
                 {"order", Value(str_arr({"m4a", "aac", "mp3", "ogg", "opus", "web[am]", "", "none"}))},
                 {"order_free", Value(str_arr({"ogg", "opus", "web[am]", "mp3", "m4a", "aac", "", "none"}))}});
    add("hidden", {{"visible", Value(false)},
                   {"forced", Value(true)},
                   {"type", Value("extractor")},
                   {"max", Value(-1000)}});
    add("aud_or_vid", {{"visible", Value(false)},
                       {"forced", Value(true)},
                       {"type", Value("multiple")},
                       {"field", Value(str_arr({"vcodec", "acodec"}))}});
    add("ie_pref", {{"priority", Value(true)}, {"type", Value("extractor")}});
    add("hasvid", {{"priority", Value(true)},
                   {"field", Value("vcodec")},
                   {"type", Value("boolean")},
                   {"not_in_list", Value(str_arr({"none"}))}});
    add("hasaud", {{"field", Value("acodec")},
                   {"type", Value("boolean")},
                   {"not_in_list", Value(str_arr({"none"}))}});
    add("lang", {{"convert", Value("float")},
                 {"field", Value("language_preference")},
                 {"default", Value(-1)}});
    add("quality", {{"convert", Value("float")}, {"default", Value(-1)}});
    add("filesize", {{"convert", Value("bytes")}});
    add("fs_approx", {{"convert", Value("bytes")}, {"field", Value("filesize_approx")}});
    add("id", {{"convert", Value("string")}, {"field", Value("format_id")}});
    add("height", {{"convert", Value("float_none")}});
    add("width", {{"convert", Value("float_none")}});
    add("fps", {{"convert", Value("float_none")}});
    add("channels", {{"convert", Value("float_none")}, {"field", Value("audio_channels")}});
    add("tbr", {{"convert", Value("float_none")}});
    add("vbr", {{"convert", Value("float_none")}});
    add("abr", {{"convert", Value("float_none")}});
    add("asr", {{"convert", Value("float_none")}});
    add("source", {{"convert", Value("float")},
                   {"field", Value("source_preference")},
                   {"default", Value(-1)}});
    add("codec", {{"type", Value("combined")}, {"field", Value(str_arr({"vcodec", "acodec"}))}});
    add("br", {{"type", Value("multiple")},
               {"field", Value(str_arr({"tbr", "vbr", "abr"}))},
               {"convert", Value("float_none")}});
    add("size", {{"type", Value("multiple")},
                 {"field", Value(str_arr({"filesize", "fs_approx"}))},
                 {"convert", Value("bytes")}});
    add("ext", {{"type", Value("combined")}, {"field", Value(str_arr({"vext", "aext"}))}});
    add("res", {{"type", Value("multiple")}, {"field", Value(str_arr({"height", "width"}))}});
    auto alias = [&](const std::string& name, const std::string& field, bool deprecated = false) {
        Value::Object props{{"type", Value("alias")}, {"field", Value(field)}};
        if (deprecated) props.emplace_back("deprecated", Value(true));
        add(name, std::move(props));
    };
    alias("format_id", "id");
    alias("preference", "ie_pref");
    alias("language_preference", "lang");
    alias("source_preference", "source");
    alias("protocol", "proto");
    alias("filesize_approx", "fs_approx");
    alias("audio_channels", "channels");
    alias("dimension", "res", true);
    alias("resolution", "res", true);
    alias("extension", "ext", true);
    alias("bitrate", "br", true);
    alias("total_bitrate", "tbr", true);
    alias("video_bitrate", "vbr", true);
    alias("audio_bitrate", "abr", true);
    alias("framerate", "fps", true);
    alias("filesize_estimate", "size", true);
    alias("samplerate", "asr", true);
    alias("video_ext", "vext", true);
    alias("audio_ext", "aext", true);
    alias("video_codec", "vcodec", true);
    alias("audio_codec", "acodec", true);
    alias("video", "hasvid", true);
    alias("has_video", "hasvid", true);
    alias("audio", "hasaud", true);
    alias("has_audio", "hasaud", true);
    alias("extractor", "ie_pref", true);
    alias("extractor_preference", "ie_pref", true);
    return Value(std::move(t));
}

std::string lower_ascii(std::string s) {
    for (char& c : s) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    return s;
}

bool is_ascii_digits(const std::string& s) {
    if (s.empty()) return false;
    for (char c : s) {
        if (c < '0' || c > '9') return false;
    }
    return true;
}

// Python repr() of a float: shortest round-trip, integral floats keep '.0'.
std::string py_float_str(double d) {
    char buf[32];
    auto res = std::to_chars(buf, buf + sizeof(buf), d);
    std::string s(buf, res.ptr);
    if (s.find_first_of(".eEn") == std::string::npos) s += ".0";
    return s;
}

// Python re.match: match at the start of the string (not necessarily full).
// Compiled patterns are cached per thread: the ordered-field tables hold
// a fixed set of patterns, and compiling std::regex on every
// (format, field, candidate) triple dominated sort time (~1.5 ms/format
// on a 2000-format fixture). Invalid patterns cache as null and match
// nothing, exactly like the previous compile-and-catch behaviour.
bool re_match_at_start(const std::string& pattern, const std::string& text) {
    thread_local std::unordered_map<std::string, std::shared_ptr<const std::regex>> cache;
    auto it = cache.find(pattern);
    if (it == cache.end()) {
        std::shared_ptr<const std::regex> re;
        try {
            re = std::make_shared<const std::regex>("^(?:" + pattern + ")");
        } catch (const std::regex_error&) {
            re = nullptr;
        }
        it = cache.emplace(pattern, std::move(re)).first;
    }
    if (!it->second) return false;
    return std::regex_search(text, *it->second);
}

bool value_in_list(const Value& v, const Value& list) {
    if (!list.is_array()) return false;
    for (const auto& e : list.as_array()) {
        if (e == v) return true;
    }
    return false;
}

std::vector<std::string> split_colon(const std::string& s) {
    std::vector<std::string> out;
    size_t start = 0;
    while (true) {
        size_t pos = s.find(':', start);
        if (pos == std::string::npos) {
            out.push_back(s.substr(start));
            break;
        }
        out.push_back(s.substr(start, pos - start));
        start = pos + 1;
    }
    return out;
}

std::string join_comma(const std::vector<std::string>& items) {
    std::string out;
    for (size_t i = 0; i < items.size(); ++i) {
        if (i) out += ", ";
        out += items[i];
    }
    return out;
}

}  // namespace

Value& FormatSorter::shared_settings() {
    static Value settings = build_default_settings();
    return settings;
}

namespace {

// Three-way version of the tuple comparison below: -1 / 0 / +1.
// A NaN mid compares unequal to everything yet neither less nor
// greater; the previous two-call form reported such pairs as
// equivalent without consulting `last`, and so does this one.
int format_pref_compare(const FormatFieldPref& a, const FormatFieldPref& b) {
    if (a.tag != b.tag) return a.tag < b.tag ? -1 : 1;
    if (a.mid != b.mid) {
        // Numbers sort below strings (Python: mixed str/num fields put
        // strings higher); null sorts lowest.
        if (a.mid.is_null()) return -1;
        if (b.mid.is_null()) return 1;
        if (a.mid.is_number() && b.mid.is_number()) {
            if (a.mid.as_number() < b.mid.as_number()) return -1;
            if (b.mid.as_number() < a.mid.as_number()) return 1;
            return 0;  // NaN involved: equivalent, `last` not consulted
        }
        if (a.mid.is_string() && b.mid.is_string()) {
            int c = a.mid.as_string().compare(b.mid.as_string());
            return c < 0 ? -1 : 1;  // unequal strings never compare 0
        }
        // number < string; any other unequal pair (bool/array/object
        // mids from arbitrary sort fields) is equivalent, matching the
        // previous `return a.mid.is_number()` in both directions.
        if (a.mid.is_number()) return -1;
        if (b.mid.is_number()) return 1;
        return 0;
    }
    if (a.last < b.last) return -1;
    if (b.last < a.last) return 1;
    return 0;
}

}  // namespace

bool format_pref_less(const FormatFieldPref& a, const FormatFieldPref& b) {
    return format_pref_compare(a, b) < 0;
}

bool format_prefs_less(const std::vector<FormatFieldPref>& a,
                       const std::vector<FormatFieldPref>& b) {
    // Single pass: the previous form ran the per-field comparison
    // twice (a<b, then b<a) for every field up to the first difference.
    size_t n = std::min(a.size(), b.size());
    for (size_t i = 0; i < n; ++i) {
        int c = format_pref_compare(a[i], b[i]);
        if (c != 0) return c < 0;
    }
    return a.size() < b.size();
}

FormatSorter::FormatSorter(const Value& params, const std::vector<std::string>& field_preference,
                           FormatSorterHooks hooks)
    : hooks_(std::move(hooks)) {
    evaluate_params(params, field_preference);
}

const Value* FormatSorter::field_setting_ptr(const std::string& field,
                                             const std::string& key) {
    Value& settings = shared_settings();
    Value::Object& obj = settings.as_object();
    Value* prop = nullptr;
    auto cached = field_index_.find(field);
    if (cached != field_index_.end() && cached->second < obj.size() &&
        obj[cached->second].first == field) {
        prop = &obj[cached->second].second;
    } else {
        for (size_t i = 0; i < obj.size(); ++i) {
            if (obj[i].first == field) {
                prop = &obj[i].second;
                field_index_[field] = i;
                break;
            }
        }
    }
    if (!prop) {
        if (key == "forced" || key == "priority") {
            static const Value kFalse(false);
            return &kFalse;
        }
        if (hooks_.deprecated_feature) {
            hooks_.deprecated_feature(
                "Using arbitrary fields (" + field +
                ") for format sorting is deprecated and may be removed in a future version");
        }
        settings.set(field, Value::object({}));
        prop = settings.find(field);
        for (size_t i = 0; i < obj.size(); ++i) {
            if (&obj[i].second == prop) field_index_[field] = i;
        }
    }
    if (const Value* v = prop->find(key)) return v;
    Value def;
    if (key == "field") {
        std::string type = prop->get_string("type");
        if (type == "extractor") {
            def = Value("preference");
        } else if (type == "combined" || type == "multiple") {
            def = Value::array({Value(field)});
        } else {
            def = Value(field);
        }
    } else if (key == "convert") {
        std::string type = prop->get_string("type");
        if (type == "ordered") {
            def = Value("order");
        } else if (!field.empty()) {
            def = Value("float_string");
        } else {
            def = Value("ignore");
        }
    } else if (key == "type") {
        def = Value("field");
    } else if (key == "visible") {
        def = Value(true);
    } else if (key == "order") {
        def = Value::array({});
    } else if (key == "not_in_list") {
        def = Value::array({Value()});
    }
    prop->set(key, def);
    return prop->find(key);
}

Value FormatSorter::get_field_setting(const std::string& field, const std::string& key) {
    return *field_setting_ptr(field, key);
}

std::string FormatSorter::get_field_string(const std::string& field, const std::string& key) {
    const Value* v = field_setting_ptr(field, key);
    return v->is_string() ? v->as_string() : std::string();
}

bool FormatSorter::get_field_bool(const std::string& field, const std::string& key) {
    return field_setting_ptr(field, key)->truthy();
}

FormatSorter::Resolved FormatSorter::resolve_field_value(const std::string& field,
                                                         const Value& value_in, bool convert_none,
                                                         bool need_display) {
    Value value = value_in;
    if (value.is_null()) {
        if (!convert_none) return {Value(), "None"};
    } else if (value.is_string()) {
        std::string lowered = value.as_string();
        for (char& c : lowered) {
            if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
        }
        value = Value(std::move(lowered));
    }
    // Python calls value.lower() first, so a non-string non-null value
    // raises AttributeError there; here it is passed through unchanged.
    std::string conversion = get_field_string(field, "convert");
    if (conversion == "ignore") return {Value(), "None"};
    if (conversion == "string") {
        if (!need_display) return {value, std::string()};
        return {value, value.is_string() ? value.as_string()
                                         : value.is_number() ? py_float_str(value.as_number())
                                                             : "None"};
    }
    if (conversion == "float_none" || conversion == "float") {
        std::optional<double> d = float_or_none(value);
        if (!d) return {Value(), "None"};
        return {Value(*d), need_display ? py_float_str(*d) : std::string()};
    }
    if (conversion == "bytes") {
        if (!value.is_string()) return {Value(), "None"};
        std::optional<long long> n = parse_bytes(value.as_string());
        if (!n) return {Value(), "None"};
        return {Value(static_cast<double>(*n)), need_display ? std::to_string(*n) : std::string()};
    }
    if (conversion == "order") {
        // Fetch "regex" first: its lazy-default insertion can
        // reallocate the property object the order-list pointer
        // below points into. No settings mutation happens after
        // the list pointer is taken.
        bool use_regex = get_field_bool(field, "regex");
        const Value* order_list = nullptr;
        if (use_free_order_) {
            const Value* of = field_setting_ptr(field, "order_free");
            if (of->is_array() && !of->as_array().empty()) order_list = of;
        }
        if (!order_list) order_list = field_setting_ptr(field, "order");
        static const Value::Array kEmptyArray;
        const Value::Array& list =
            order_list->is_array() ? order_list->as_array() : kEmptyArray;
        double list_length = static_cast<double>(list.size());
        double empty_pos = list_length + 1;
        for (size_t i = 0; i < list.size(); ++i) {
            if (list[i].is_string() && list[i].as_string().empty()) {
                empty_pos = static_cast<double>(i);
                break;
            }
        }
        double result;
        if (use_regex && !value.is_null()) {
            result = list_length - empty_pos;  // not in list
            if (value.is_string()) {
                for (size_t i = 0; i < list.size(); ++i) {
                    if (list[i].is_string() && !list[i].as_string().empty() &&
                        re_match_at_start(list[i].as_string(), value.as_string())) {
                        result = list_length - static_cast<double>(i);
                        break;
                    }
                }
            }
        } else {
            result = list_length - empty_pos;
            for (size_t i = 0; i < list.size(); ++i) {
                if (list[i] == value) {
                    result = list_length - static_cast<double>(i);
                    break;
                }
            }
        }
        return {Value(result),
                need_display ? std::to_string(static_cast<long long>(result)) : std::string()};
    }
    // float_string (and anything else): str.isnumeric() is true for
    // ASCII digit strings only in this port (Python also accepts some
    // non-ASCII numerics, for which float() then raises; those fall
    // through to the string branch here instead of crashing).
    if (value.is_string() && is_ascii_digits(value.as_string())) {
        double d;
        try {
            d = std::stod(value.as_string());
        } catch (const std::out_of_range&) {
            d = HUGE_VAL;  // Python float('9' * 400) is inf, not an error
        }
        return {Value(d), need_display ? py_float_str(d) : std::string()};
    }
    shared_settings().find(field)->set("convert", Value("string"));
    if (!need_display) return {value, std::string()};
    if (value.is_string()) return {value, value.as_string()};
    return {value, value.is_number() ? py_float_str(value.as_number()) : "None"};
}

void FormatSorter::add_item(const std::string& field_in, bool reverse, bool closest,
                            const std::string& limit_text, bool has_limit_text) {
    std::string field = lower_ascii(field_in);
    if (std::find(order_.begin(), order_.end(), field) != order_.end()) return;
    order_.push_back(field);
    Resolved limit = resolve_field_value(field, has_limit_text ? Value(limit_text) : Value());
    Value& settings = shared_settings();
    Value* prop = settings.find(field);
    if (!prop) {
        settings.set(field, Value::object({}));
        prop = settings.find(field);
    }
    prop->set("reverse", Value(reverse));
    prop->set("closest", Value(limit.value.is_null() ? false : closest));
    prop->set("limit_text", has_limit_text ? Value(limit_text) : Value());
    prop->set("limit", limit.value);
    prop->set("limit_display", Value(limit.display));
}

// FormatSorter.regex, hand-parsed:
// ' *((?P<reverse>\+)?(?P<field>[a-zA-Z0-9_]+)((?P<separator>[~:])(?P<limit>.*?))?)? *$'
// Returns nullopt for an empty / whitespace-only item (field None).
struct SortItem {
    bool reverse = false;
    std::string field;
    bool closest = false;
    bool has_limit = false;
    std::string limit_text;
};

std::optional<SortItem> parse_sort_item(const std::string& item) {
    size_t i = 0;
    while (i < item.size() && item[i] == ' ') ++i;
    if (i == item.size()) return std::nullopt;
    SortItem out;
    if (item[i] == '+') {
        out.reverse = true;
        ++i;
    }
    size_t fs = i;
    while (i < item.size() &&
           (std::isalnum(static_cast<unsigned char>(item[i])) || item[i] == '_')) {
        ++i;
    }
    if (i == fs) {
        throw ExtractorError("Invalid format sort string \"" + item + "\" given by extractor");
    }
    out.field = item.substr(fs, i - fs);
    if (i < item.size() && (item[i] == '~' || item[i] == ':')) {
        out.closest = item[i] == '~';
        ++i;
        size_t end = item.size();
        while (end > i && item[end - 1] == ' ') --end;
        out.has_limit = true;
        out.limit_text = item.substr(i, end - i);
    } else {
        size_t j = i;
        while (j < item.size() && item[j] == ' ') ++j;
        if (j != item.size()) {
            throw ExtractorError("Invalid format sort string \"" + item + "\" given by extractor");
        }
    }
    return out;
}

void FormatSorter::evaluate_params(const Value& params,
                                   const std::vector<std::string>& field_preference) {
    use_free_order_ = params.get_bool("prefer_free_formats", false);
    const Value* fs = params.find("format_sort");
    if (fs && fs->is_array()) {
        for (const auto& f : fs->as_array()) {
            if (f.is_string()) sort_user_.push_back(f.as_string());
        }
    }
    sort_extractor_ = field_preference;

    std::vector<std::string> sort_list;
    for (const auto& f : default_order()) {
        if (get_field_bool(f, "forced")) sort_list.push_back(f);
    }
    if (!params.get_bool("format_sort_force", false)) {
        for (const auto& f : default_order()) {
            if (get_field_bool(f, "priority")) sort_list.push_back(f);
        }
    }
    sort_list.insert(sort_list.end(), sort_user_.begin(), sort_user_.end());
    sort_list.insert(sort_list.end(), sort_extractor_.begin(), sort_extractor_.end());
    sort_list.insert(sort_list.end(), default_order().begin(), default_order().end());

    for (const auto& item : sort_list) {
        std::optional<SortItem> parsed = parse_sort_item(item);
        if (!parsed) continue;
        std::string field = parsed->field;
        if (get_field_string(field, "type") == "alias") {
            std::string alias = field;
            field = get_field_string(field, "field");
            if (get_field_bool(alias, "deprecated") && hooks_.deprecated_feature) {
                hooks_.deprecated_feature("Format sorting alias " + alias +
                                          " is deprecated and may be removed in a future "
                                          "version. Please use " +
                                          field + " instead");
            }
        }
        bool has_multiple_fields = get_field_string(field, "type") == "combined";
        bool has_multiple_limits =
            parsed->has_limit && has_multiple_fields && !get_field_bool(field, "same_limit");
        std::vector<std::string> fields;
        if (has_multiple_fields) {
            Value fv = get_field_setting(field, "field");
            if (fv.is_array()) {
                for (const auto& f : fv.as_array()) {
                    if (f.is_string()) fields.push_back(f.as_string());
                }
            } else if (fv.is_string()) {
                fields.push_back(fv.as_string());
            }
        } else {
            fields.push_back(field);
        }
        std::vector<std::optional<std::string>> limits;
        if (has_multiple_limits) {
            for (auto& part : split_colon(parsed->limit_text)) limits.push_back(part);
        } else if (parsed->has_limit) {
            limits.push_back(parsed->limit_text);
        }
        for (size_t i = 0; i < fields.size(); ++i) {
            std::optional<std::string> lt;
            if (i < limits.size()) {
                lt = limits[i];
            } else if (parsed->has_limit && !has_multiple_limits) {
                lt = limits[0];
            }
            add_item(fields[i], parsed->reverse, parsed->closest, lt ? *lt : std::string(),
                     lt.has_value());
        }
    }
    if (params.get_bool("verbose", false)) print_verbose_info();
}

void FormatSorter::print_verbose_info() const {
    if (!hooks_.write_debug) return;
    if (!sort_user_.empty()) {
        hooks_.write_debug("Sort order given by user: " + join_comma(sort_user_));
    }
    if (!sort_extractor_.empty()) {
        hooks_.write_debug("Sort order given by extractor: " + join_comma(sort_extractor_));
    }
    std::string out = "Formats sorted by: ";
    bool first = true;
    for (const auto& field : order_) {
        if (!const_cast<FormatSorter*>(this)->get_field_bool(field, "visible")) continue;
        if (!first) out += ", ";
        first = false;
        if (const_cast<FormatSorter*>(this)->get_field_bool(field, "reverse")) out += "+";
        out += field;
        Value lt = const_cast<FormatSorter*>(this)->get_field_setting(field, "limit_text");
        if (!lt.is_null()) {
            out += const_cast<FormatSorter*>(this)->get_field_bool(field, "closest") ? "~" : ":";
            out += lt.as_string();
            out += "(";
            out += const_cast<FormatSorter*>(this)->get_field_string(field, "limit_display");
            out += ")";
        }
    }
    hooks_.write_debug(out);
}

FormatFieldPref FormatSorter::calculate_field_preference_from_value(
    const std::string& field, const std::string& type, const Value& value_in) {
    Value value = value_in;
    // Scalars are extracted from the settings table up front (same
    // lookup order as before, so lazy-default insertions happen in
    // the same sequence); no Value copies are taken per format.
    bool reverse = get_field_bool(field, "reverse");
    bool closest = get_field_bool(field, "closest");
    const Value* limit_v = field_setting_ptr(field, "limit");
    bool limit_is_null = limit_v->is_null();
    bool limit_is_number = limit_v->is_number();
    double limit_num = limit_v->as_number();

    if (type == "extractor") {
        const Value* maxv = field_setting_ptr(field, "max");
        if (value.is_null() ||
            (maxv->is_number() && value.is_number() && value.as_number() >= maxv->as_number())) {
            value = Value(-1);
        }
    } else if (type == "boolean") {
        // Evaluate each list before fetching the next: a lazy-default
        // insertion for the second can reallocate the property object
        // the first pointer points into.
        const Value* in_list = field_setting_ptr(field, "in_list");
        bool ok = true;
        if (in_list->is_array()) ok = value_in_list(value, *in_list);
        const Value* not_in_list = field_setting_ptr(field, "not_in_list");
        if (ok && not_in_list->is_array()) ok = !value_in_list(value, *not_in_list);
        value = Value(ok ? 0 : -1);
    } else if (type == "ordered") {
        value = resolve_field_value(field, value, true, false).value;
    }

    std::optional<double> def;
    const Value* defv = field_setting_ptr(field, "default");
    if (defv->is_number()) def = defv->as_number();
    std::optional<double> val_num = float_or_none(value, 1, 1, def);
    const Value* convert_v = field_setting_ptr(field, "convert");
    bool convert_is_string = convert_v->is_string() && convert_v->as_string() == "string";
    bool is_num = !convert_is_string && val_num.has_value();
    if (is_num) value = Value(*val_num);

    if (value.is_null()) return FormatFieldPref{-10, Value(0), 0};
    if (!is_num) return FormatFieldPref{1, value, 0};
    double v = value.as_number();
    if (closest) {
        double lim = limit_is_number ? limit_num : 0;
        return FormatFieldPref{0, Value(-std::abs(v - lim)), reverse ? (v - lim) : (lim - v)};
    }
    if (!reverse && (limit_is_null || v <= limit_num)) {
        return FormatFieldPref{0, Value(v), 0};
    }
    if (limit_is_null || (reverse && v == limit_num) || v > limit_num) {
        return FormatFieldPref{0, Value(-v), 0};
    }
    return FormatFieldPref{-1, Value(v), 0};
}

FormatFieldPref FormatSorter::calculate_field_preference(Value& format,
                                                         const std::string& field) {
    std::string type = get_field_string(field, "type");
    auto get_value = [&](const std::string& f) {
        const Value* fv = field_setting_ptr(f, "field");
        if (!fv->is_string()) return Value();
        const Value* v = format.find(fv->as_string());
        return v ? *v : Value();
    };
    if (type == "multiple") {
        // Copy subfield names first: get_value() can insert lazy
        // defaults into the settings table, which must not invalidate
        // the array being iterated.
        std::vector<std::string> subfields;
        const Value* fields_v = field_setting_ptr(field, "field");
        if (fields_v->is_array()) {
            for (const auto& f : fields_v->as_array()) {
                if (f.is_string()) subfields.push_back(f.as_string());
            }
        }
        std::vector<Value> vals;
        vals.reserve(subfields.size());
        for (const auto& f : subfields) vals.push_back(get_value(f));
        Value value;
        if (field == "aud_or_vid") {
            bool any = false;
            for (const auto& v : vals) {
                if (!(v.is_string() && v.as_string() == "none")) any = true;
            }
            value = Value(any ? 1 : 0);
        } else if (field == "br" || field == "size") {
            for (const auto& v : vals) {
                if (v.truthy()) {
                    value = v;
                    break;
                }
            }
        } else if (field == "res") {
            double best = 0;
            bool found = false;
            for (const auto& v : vals) {
                if (v.truthy() && v.is_number()) {
                    if (!found || v.as_number() < best) best = v.as_number();
                    found = true;
                }
            }
            value = Value(found ? best : 0);
        }
        // Only 'field' is allowed in multiple for now (Python comment);
        // unknown multiple fields get None, like a missing function.
        return calculate_field_preference_from_value(field, "field", value);
    }
    return calculate_field_preference_from_value(field, type, get_value(field));
}

std::vector<FormatFieldPref> FormatSorter::calculate_preference(Value& format) {
    fill_sorting_fields(format);
    std::vector<FormatFieldPref> out;
    out.reserve(order_.size());
    for (const auto& field : order_) out.push_back(calculate_field_preference(format, field));
    return out;
}

void FormatSorter::sort_formats(Value& formats) {
    if (!formats.is_array()) return;
    Value::Array& arr = formats.as_array();
    std::vector<std::vector<FormatFieldPref>> keys(arr.size());
    for (size_t i = 0; i < arr.size(); ++i) keys[i] = calculate_preference(arr[i]);
    std::vector<size_t> idx(arr.size());
    for (size_t i = 0; i < idx.size(); ++i) idx[i] = i;
    std::stable_sort(idx.begin(), idx.end(),
                     [&](size_t a, size_t b) { return format_prefs_less(keys[a], keys[b]); });
    Value::Array sorted;
    sorted.reserve(arr.size());
    // idx is a permutation, so each element moves exactly once
    // instead of being copied (string + shared_ptr refcounts).
    for (size_t i : idx) sorted.push_back(std::move(arr[i]));
    arr = std::move(sorted);
}

void FormatSorter::fill_sorting_fields(Value& format) {
    const Value* proto = format.find("protocol");
    if (!proto || !proto->truthy()) {
        format.set("protocol", Value(determine_protocol(format)));
    }
    const Value* ext = format.find("ext");
    if ((!ext || !ext->truthy()) && format.find("url")) {
        // Python: determine_ext(url).lower(); a None result raises
        // AttributeError there. Here an undeterminable ext is left unset.
        std::optional<std::string> e = determine_ext(format.get_string("url"));
        if (e) format.set("ext", Value(lower_ascii(*e)));
    }
    const Value* vcodec = format.find("vcodec");
    bool vcodec_none = vcodec && vcodec->is_string() && vcodec->as_string() == "none";
    const Value* acodec = format.find("acodec");
    bool acodec_none = acodec && acodec->is_string() && acodec->as_string() == "none";
    const Value* extv = format.find("ext");
    Value ext_val = extv ? *extv : Value();
    if (vcodec_none) {
        format.set("audio_ext", acodec_none ? Value("none") : ext_val);
        format.set("video_ext", Value("none"));
    } else {
        format.set("video_ext", ext_val);
        format.set("audio_ext", Value("none"));
    }
    const Value* pref = format.find("preference");
    const Value* extv2 = format.find("ext");
    const Value* vcv = format.find("vcodec");
    if ((!pref || pref->is_null()) && extv2 && extv2->is_string() &&
        extv2->as_string() == "flv" &&
        re_match_at_start("[hx]265|he?vc?", vcv && vcv->is_string() ? vcv->as_string() : "")) {
        format.set("preference", Value(-100));
    }
    auto num = [&](const char* k) -> std::optional<double> {
        const Value* v = format.find(k);
        return (v && v->is_number()) ? std::optional<double>(v->as_number()) : std::nullopt;
    };
    if (vcodec_none) format.set("vbr", Value(0));
    if (acodec_none) format.set("abr", Value(0));
    const Value* vbr = format.find("vbr");
    if ((!vbr || !vbr->truthy()) && !vcodec_none) {
        std::optional<double> tbr = num("tbr"), abr = num("abr");
        std::optional<double> r = (tbr && abr) ? std::optional<double>(*tbr - *abr) : std::nullopt;
        if (r && *r == 0) r = std::nullopt;  // `try_call(...) or None`
        format.set("vbr", r ? Value(*r) : Value());
    }
    const Value* abr = format.find("abr");
    if ((!abr || !abr->truthy()) && !acodec_none) {
        std::optional<double> tbr = num("tbr"), vbr2 = num("vbr");
        std::optional<double> r = (tbr && vbr2) ? std::optional<double>(*tbr - *vbr2) : std::nullopt;
        if (r && *r == 0) r = std::nullopt;
        format.set("abr", r ? Value(*r) : Value());
    }
    const Value* tbr = format.find("tbr");
    if (!tbr || !tbr->truthy()) {
        std::optional<double> v = num("vbr"), a = num("abr");
        std::optional<double> r = (v && a) ? std::optional<double>(*v + *a) : std::nullopt;
        if (r && *r == 0) r = std::nullopt;
        format.set("tbr", r ? Value(*r) : Value());
    }
}

}  // namespace ytdlp
