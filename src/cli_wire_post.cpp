// See cli_wire_post.hpp for scope and security boundaries.
#include "cli_wire_post.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <regex>
#include <set>

namespace ytdlp {
namespace {

constexpr size_t kMaxValueBytes = 64 * 1024;
constexpr size_t kMaxListEntries = 256;
constexpr size_t kMaxExpandedBytes = 256 * 1024;

bool fail(std::string* error, const std::string& msg) {
    if (error) *error = msg;
    return false;
}

std::string lower(std::string s) {
    for (char& c : s)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string trim(const std::string& s) {
    size_t b = 0, e = s.size();
    while (b < e && std::isspace(static_cast<unsigned char>(s[b]))) ++b;
    while (e > b && std::isspace(static_cast<unsigned char>(s[e - 1]))) --e;
    return s.substr(b, e - b);
}

bool has_control(const std::string& s, bool allow_tab = false) {
    for (unsigned char c : s) {
        if (c < 0x20 && !(allow_tab && c == '\t')) return true;
        if (c == 0x7f) return true;
    }
    return false;
}

bool check_value(const std::string& name, const std::string& v,
                 std::string* error) {
    if (v.size() > kMaxValueBytes)
        return fail(error, "option " + name + " value too long");
    return true;
}

const std::set<std::string>& when_values() {
    static const std::set<std::string> kWhen = {
        "pre_process", "after_filter", "video",    "before_dl",
        "post_process", "after_move",  "after_video", "playlist"};
    return kWhen;
}

// Split "[WHEN:]rest"; when defaults to `def` when no known
// WHEN prefix is present (upstream _dict_from_options_callback
// with a when-regex key and a default key).
std::pair<std::string, std::string> split_when(const std::string& v,
                                               const std::string& def) {
    size_t colon = v.find(':');
    if (colon != std::string::npos) {
        std::string head = lower(v.substr(0, colon));
        if (when_values().count(head))
            return {head, v.substr(colon + 1)};
    }
    return {def, v};
}

std::vector<std::string> split_keep_empty(const std::string& s, char delim) {
    std::vector<std::string> out;
    size_t pos = 0;
    while (true) {
        size_t next = s.find(delim, pos);
        if (next == std::string::npos) {
            out.push_back(s.substr(pos));
            break;
        }
        out.push_back(s.substr(pos, next - pos));
        pos = next + 1;
    }
    return out;
}

// Minimal POSIX shlex split (upstream process='shlex' for
// --postprocessor-args).  Result stays an argv list.
std::optional<std::vector<std::string>> shlex_split(const std::string& s) {
    std::vector<std::string> out;
    std::string cur;
    bool in_token = false;
    enum { kNone, kSingle, kDouble } quote = kNone;
    for (size_t i = 0; i < s.size(); ++i) {
        char c = s[i];
        if (quote == kSingle) {
            if (c == '\'') quote = kNone;
            else cur += c;
            continue;
        }
        if (quote == kDouble) {
            if (c == '"') quote = kNone;
            else if (c == '\\' && i + 1 < s.size() &&
                     (s[i + 1] == '"' || s[i + 1] == '\\' ||
                      s[i + 1] == '$' || s[i + 1] == '`'))
                cur += s[++i];
            else cur += c;
            continue;
        }
        if (std::isspace(static_cast<unsigned char>(c))) {
            if (in_token) {
                out.push_back(cur);
                cur.clear();
                in_token = false;
            }
        } else if (c == '\'') {
            quote = kSingle;
            in_token = true;
        } else if (c == '"') {
            quote = kDouble;
            in_token = true;
        } else if (c == '\\' && i + 1 < s.size()) {
            cur += s[++i];
            in_token = true;
        } else {
            cur += c;
            in_token = true;
        }
        if (out.size() > kMaxListEntries) return std::nullopt;
    }
    if (quote != kNone) return std::nullopt;
    if (in_token) out.push_back(cur);
    return out;
}

bool word_chars(const std::string& s, bool allow_dash) {
    if (s.empty()) return false;
    for (unsigned char c : s) {
        if (std::isalnum(c) || c == '_') continue;
        if (allow_dash && c == '-') continue;
        return false;
    }
    return true;
}

const std::set<std::string>& deprecated_names() {
    static const std::set<std::string> kNames = {
        "--xattr-set-filesize", "--dump-user-agent",
        "--youtube-include-dash-manifest",
        "--no-youtube-skip-dash-manifest",
        "--youtube-skip-dash-manifest",
        "--no-youtube-include-dash-manifest",
        "--youtube-include-hls-manifest",
        "--no-youtube-skip-hls-manifest",
        "--youtube-skip-hls-manifest",
        "--no-youtube-include-hls-manifest",
        "--youtube-print-sig-code",
        "--sponskrub", "--no-sponskrub",
        "--sponskrub-cut", "--no-sponskrub-cut",
        "--sponskrub-force", "--no-sponskrub-force",
        "--prefer-avconv", "--no-prefer-ffmpeg",
        "--prefer-ffmpeg", "--no-prefer-avconv",
        "--call-home", "--no-call-home",
        "--include-ads", "--no-include-ads",
        "--write-annotations", "--no-write-annotations",
        "--sponskrub-location", "--sponskrub-args",
        "--cn-verification-proxy"};
    return kNames;
}

bool parse_ppa(CliWirePostOptions& o, const std::string& name,
               const std::string& v, std::string* error) {
    size_t colon = v.find(':');
    if (colon == std::string::npos || colon == 0)
        return fail(error, "invalid " + name + " value: " + v +
                               " (expected NAME:ARGS)");
    std::string key = lower(v.substr(0, colon));
    // NAME or PP+EXE, optionally with an _i/_o[0-9]* suffix on
    // the executable part (upstream help text).
    std::string base = key;
    size_t us = key.rfind('_');
    if (us != std::string::npos && us + 1 < key.size() &&
        (key[us + 1] == 'i' || key[us + 1] == 'o')) {
        std::string tail = key.substr(us + 2);
        if (tail.find_first_not_of("0123456789") == std::string::npos)
            base = key.substr(0, us);
    }
    size_t plus = base.find('+');
    bool ok = plus == std::string::npos
                  ? word_chars(base, false)
                  : word_chars(base.substr(0, plus), false) &&
                        word_chars(base.substr(plus + 1), false);
    if (!ok)
        return fail(error, "invalid " + name + " name: " +
                               v.substr(0, colon));
    auto args = shlex_split(v.substr(colon + 1));
    if (!args)
        return fail(error, "invalid " + name + " arguments for " + key);
    auto& slot = o.postprocessor_args[key];
    if (slot.size() + args->size() > kMaxListEntries)
        return fail(error, "too many " + name + " arguments for " + key);
    slot.insert(slot.end(), args->begin(), args->end());
    return true;
}

bool parse_extractor_args(CliWirePostOptions& o, const std::string& v,
                          std::string* error) {
    size_t colon = v.find(':');
    if (colon == std::string::npos || colon == 0)
        return fail(error, "invalid --extractor-args value: " + v +
                               " (expected IE_KEY:ARGS)");
    std::string ie = lower(trim(v.substr(0, colon)));
    if (!word_chars(ie, true))
        return fail(error, "invalid --extractor-args extractor: " +
                               v.substr(0, colon));
    // Same semantics the config patch verified against the
    // OptionParser layer: ';' segments, key lowercased with
    // '-'->'_', comma values with '\,' escape, trim, a key
    // without '=' gets [""], re-specifying an IE replaces it.
    Value dict = Value::object({});
    for (const std::string& seg :
         split_keep_empty(v.substr(colon + 1), ';')) {
        size_t eq = seg.find('=');
        std::string key = lower(trim(
            eq == std::string::npos ? seg : seg.substr(0, eq)));
        std::replace(key.begin(), key.end(), '-', '_');
        if (key.empty() && eq == std::string::npos && seg.empty()) {
            // Empty segment: upstream keeps {"": [""]}.
        } else if (!word_chars(key, false)) {
            return fail(error,
                        "invalid --extractor-args key in: " + v);
        }
        std::string vals =
            eq == std::string::npos ? "" : seg.substr(eq + 1);
        std::vector<Value> parts;
        std::string cur;
        for (size_t i = 0; i < vals.size(); ++i) {
            if (vals[i] == '\\' && i + 1 < vals.size() &&
                vals[i + 1] == ',') {
                cur += ',';
                ++i;
            } else if (vals[i] == ',') {
                parts.push_back(Value(trim(cur)));
                cur.clear();
            } else {
                cur += vals[i];
            }
        }
        parts.push_back(Value(trim(cur)));
        if (parts.size() > kMaxListEntries)
            return fail(error, "too many --extractor-args values");
        dict.set(key, Value(Value::Array(parts)));
    }
    o.extractor_args.set(ie, dict);
    return true;
}

bool parse_use_postprocessor(CliWirePostOptions& o, const std::string& v,
                             std::string* error) {
    if (o.add_postprocessors.size() >= kMaxListEntries)
        return fail(error, "too many --use-postprocessor options");
    size_t colon = v.find(':');
    std::string name = colon == std::string::npos ? v : v.substr(0, colon);
    if (!word_chars(name, true))
        return fail(error, "invalid --use-postprocessor name: " + name);
    Value obj = Value::object({});
    if (colon != std::string::npos && colon + 1 < v.size()) {
        for (const std::string& item :
             split_keep_empty(v.substr(colon + 1), ';')) {
            size_t eq = item.find('=');
            if (eq == std::string::npos || eq == 0)
                return fail(error,
                            "invalid --use-postprocessor argument: " +
                                item + " (expected NAME=VALUE)");
            std::string k = item.substr(0, eq);
            std::string val = item.substr(eq + 1);
            if (k == "when" && !when_values().count(lower(val)))
                return fail(error,
                            "invalid --use-postprocessor when: " + val);
            obj.set(k, Value(val));
        }
    }
    // Upstream strips a trailing "PP" from the key.
    if (name.size() > 2 && name.compare(name.size() - 2, 2, "PP") == 0)
        name = name.substr(0, name.size() - 2);
    obj.set("key", Value(name));
    o.add_postprocessors.push_back(obj);
    return true;
}

bool sensitive_field(const std::string& field) {
    std::string f = lower(field);
    static const char* kBad[] = {"cookie",   "password", "token",
                                 "secret",   "authorization",
                                 "http_headers", "url", "proxy"};
    for (const char* bad : kBad)
        if (f.find(bad) != std::string::npos) return true;
    return false;
}

}  // namespace

int cli_wire_post_arity(const std::string& name) {
    static const std::set<std::string> kFlag = {
        "--keep-video", "--no-keep-video",
        "--post-overwrites", "--no-post-overwrites",
        "--xattrs", "--xattr",
        "--no-exec", "--no-exec-before-download",
        "--split-tracks", "--no-split-tracks",
        "--no-remove-chapters",
        "--force-keyframes-at-cuts", "--no-force-keyframes-at-cuts",
        "--no-update"};
    static const std::set<std::string> kValue = {
        "--postprocessor-args", "--ppa",
        "--metadata-from-title", "--fixup", "--ffmpeg-location",
        "--exec", "--remove-chapters", "--use-postprocessor",
        "--sponsorblock-chapter-title", "--update-to",
        "--extractor-args"};
    if (kFlag.count(name) || deprecated_names().count(name)) return 0;
    if (kValue.count(name)) return 1;
    if (name == "--replace-in-metadata") return 3;
    return -1;
}

bool cli_wire_post_parse(CliWirePostOptions& o, const std::string& name,
                         const std::vector<std::string>& values,
                         std::string* error) {
    int arity = cli_wire_post_arity(name);
    if (arity < 0) return fail(error, "unknown option: " + name);
    if (static_cast<int>(values.size()) != arity)
        return fail(error, "option " + name + " requires " +
                               std::to_string(arity) + " value(s)");
    for (const std::string& v : values)
        if (!check_value(name, v, error)) return false;
    const std::string v = values.empty() ? "" : values[0];

    if (deprecated_names().count(name)) {
        if (o.deprecated_options.size() < kMaxListEntries)
            o.deprecated_options.push_back(name);
        return true;
    }
    if (name == "--postprocessor-args" || name == "--ppa")
        return parse_ppa(o, name, v, error);
    if (name == "--keep-video") o.keepvideo = true;
    else if (name == "--no-keep-video") o.keepvideo = false;
    else if (name == "--post-overwrites") o.nopostoverwrites = false;
    else if (name == "--no-post-overwrites") o.nopostoverwrites = true;
    else if (name == "--xattrs" || name == "--xattr") o.xattrs = true;
    else if (name == "--force-keyframes-at-cuts")
        o.force_keyframes_at_cuts = true;
    else if (name == "--no-force-keyframes-at-cuts")
        o.force_keyframes_at_cuts = false;
    else if (name == "--no-update") o.no_update = true;
    else if (name == "--no-exec") o.exec_cmd.clear();
    else if (name == "--no-remove-chapters") {
        o.remove_chapters.clear();
        o.remove_chapters_set = true;
    } else if (name == "--split-tracks" ||
               name == "--no-split-tracks" ||
               name == "--no-exec-before-download") {
        // Applied to the pre-existing CliOptions fields by the
        // cli_parse dispatch branch; nothing to record here.
    } else if (name == "--metadata-from-title") {
        if (v.empty() || has_control(v))
            return fail(error, "invalid --metadata-from-title value");
        o.metafromtitle = v;
    } else if (name == "--fixup") {
        static const std::set<std::string> kPolicy = {
            "never", "ignore", "warn", "detect_or_warn", "force"};
        if (!kPolicy.count(v))
            return fail(error, "invalid --fixup value: " + v +
                                   " (expected never, ignore, warn, "
                                   "detect_or_warn or force)");
        o.fixup = v;
    } else if (name == "--ffmpeg-location") {
        if (v.empty() || has_control(v))
            return fail(error, "invalid --ffmpeg-location value");
        o.ffmpeg_location = v;
    } else if (name == "--exec") {
        auto [when, cmd] = split_when(v, "after_move");
        if (trim(cmd).empty() || has_control(cmd, true))
            return fail(error, "invalid --exec command");
        auto& slot = o.exec_cmd[when];
        if (slot.size() >= kMaxListEntries)
            return fail(error, "too many --exec commands");
        slot.push_back(cmd);
    } else if (name == "--remove-chapters") {
        if (v.empty() || has_control(v))
            return fail(error, "invalid --remove-chapters value");
        try {
            std::regex probe(v);
            (void)probe;
        } catch (const std::regex_error&) {
            return fail(error,
                        "invalid --remove-chapters regex: " + v);
        }
        if (o.remove_chapters.size() >= kMaxListEntries)
            return fail(error, "too many --remove-chapters options");
        o.remove_chapters.push_back(v);
        o.remove_chapters_set = true;
    } else if (name == "--use-postprocessor") {
        return parse_use_postprocessor(o, v, error);
    } else if (name == "--sponsorblock-chapter-title") {
        if (has_control(v))
            return fail(error,
                        "invalid --sponsorblock-chapter-title value");
        o.sponsorblock_chapter_title = v;
    } else if (name == "--extractor-args") {
        return parse_extractor_args(o, v, error);
    } else if (name == "--replace-in-metadata") {
        // values = [FIELDS, REGEX, REPLACE]; FIELDS may carry a
        // WHEN: prefix (default pre_process).
        auto [when, fields] = split_when(values[0], "pre_process");
        if (fields.empty() || has_control(fields) ||
            has_control(values[1]) || has_control(values[2]))
            return fail(error, "invalid --replace-in-metadata value");
        try {
            std::regex probe(values[1]);
            (void)probe;
        } catch (const std::regex_error&) {
            return fail(error, "invalid --replace-in-metadata regex: " +
                                   values[1]);
        }
        auto& slot = o.replace_in_metadata[when];
        if (slot.size() >= kMaxListEntries)
            return fail(error, "too many --replace-in-metadata options");
        slot.push_back({fields, values[1], values[2]});
    } else if (name == "--update-to") {
        // No consumer: channel/tag self-update is not implemented
        // (the update patch wires --update only).  Explicit error
        // instead of silently ignoring the requested version.
        return fail(error,
                    "--update-to is not supported: only --update "
                    "(latest release) is wired; refusing to ignore "
                    "the requested channel/tag: " +
                        v);
    } else {
        return fail(error, "unknown option: " + name);
    }
    return true;
}

void cli_wire_post_apply_params(const CliWirePostOptions& o, Value& params) {
    if (!params.is_object()) params = Value::object({});
    if (!o.postprocessor_args.empty()) {
        Value dict = Value::object({});
        for (const auto& [key, args] : o.postprocessor_args) {
            std::vector<Value> vs;
            for (const std::string& a : args) vs.push_back(Value(a));
            dict.set(key, Value(Value::Array(vs)));
        }
        params.set("postprocessor_args", dict);
    }
    if (o.keepvideo) params.set("keepvideo", Value(*o.keepvideo));
    if (o.nopostoverwrites)
        params.set("nopostoverwrites", Value(*o.nopostoverwrites));
    if (!o.metafromtitle.empty())
        params.set("metafromtitle", Value(o.metafromtitle));
    if (o.xattrs) params.set("xattrs", Value(*o.xattrs));
    if (!o.fixup.empty()) params.set("fixup", Value(o.fixup));
    if (!o.ffmpeg_location.empty())
        params.set("ffmpeg_location", Value(o.ffmpeg_location));
    if (!o.exec_cmd.empty()) {
        Value dict = Value::object({});
        for (const auto& [when, cmds] : o.exec_cmd) {
            std::vector<Value> vs;
            for (const std::string& c : cmds) vs.push_back(Value(c));
            dict.set(when, Value(Value::Array(vs)));
        }
        params.set("exec_cmd", dict);
    }
    if (o.remove_chapters_set) {
        std::vector<Value> vs;
        for (const std::string& r : o.remove_chapters)
            vs.push_back(Value(r));
        params.set("remove_chapters", Value(Value::Array(vs)));
    }
    if (o.force_keyframes_at_cuts)
        params.set("force_keyframes_at_cuts",
                   Value(*o.force_keyframes_at_cuts));
    if (!o.add_postprocessors.empty())
        params.set("add_postprocessors",
                   Value(Value::Array(o.add_postprocessors)));
    if (!o.sponsorblock_chapter_title.empty())
        params.set("sponsorblock_chapter_title",
                   Value(o.sponsorblock_chapter_title));
    if (o.no_update) params.set("update_self", Value(false));
    if (!o.extractor_args.as_object().empty())
        params.set("extractor_args", o.extractor_args);
    if (!o.deprecated_options.empty()) {
        std::vector<Value> vs;
        for (const std::string& d : o.deprecated_options)
            vs.push_back(Value(d));
        params.set("deprecated_options", Value(Value::Array(vs)));
    }
    if (!o.replace_in_metadata.empty()) {
        // Merge into parse_metadata (upstream shape: dict of
        // when -> rows).  A pre-existing --parse-metadata list
        // is kept under pre_process as plain strings.
        Value dict = Value::object({});
        if (const Value* existing = params.find("parse_metadata")) {
            if (existing->is_array())
                dict.set("pre_process", *existing);
            else if (existing->is_object())
                dict = *existing;
        }
        for (const auto& [when, rows] : o.replace_in_metadata) {
            std::vector<Value> out;
            if (const Value* cur = dict.find(when);
                cur && cur->is_array())
                out = cur->as_array();
            for (const auto& row : rows) {
                std::vector<Value> cells;
                for (const std::string& c : row) cells.push_back(Value(c));
                out.push_back(Value(Value::Array(cells)));
            }
            dict.set(when, Value(Value::Array(out)));
        }
        params.set("parse_metadata", dict);
    }
}

std::string cli_wire_shell_quote(const std::string& s) {
    std::string out = "'";
    for (char c : s) {
        if (c == '\'') out += "'\\''";
        else out += c;
    }
    out += "'";
    return out;
}

std::optional<std::string> cli_wire_expand_exec(const std::string& cmd,
                                                const Value& info,
                                                const std::string& filepath,
                                                std::string* error) {
    if (cmd.size() > kMaxValueBytes || has_control(cmd, true)) {
        fail(error, "invalid --exec command");
        return std::nullopt;
    }
    std::string out;
    bool substituted = false;
    for (size_t i = 0; i < cmd.size();) {
        if (cmd.compare(i, 2, "{}") == 0) {
            out += cli_wire_shell_quote(filepath);
            substituted = true;
            i += 2;
            continue;
        }
        if (cmd.compare(i, 2, "%(") == 0) {
            size_t close = cmd.find(')', i + 2);
            if (close == std::string::npos || close + 1 >= cmd.size()) {
                fail(error, "invalid --exec template: " + cmd);
                return std::nullopt;
            }
            std::string field = cmd.substr(i + 2, close - (i + 2));
            // Upstream %(filepath,_filename|)q fallback syntax:
            // take the first alternative that has a value.
            std::vector<std::string> alts = split_keep_empty(field, ',');
            char conv = cmd[close + 1];
            if (conv != 'q' && conv != 'i' && conv != 'd' &&
                conv != 'f') {
                fail(error, std::string("unsupported --exec conversion %") +
                                conv + " (only q/i/d/f are allowed)");
                return std::nullopt;
            }
            std::string raw;
            bool have = false;
            bool numeric = false;
            double num = 0;
            for (std::string alt : alts) {
                alt = trim(alt);
                if (!alt.empty() && alt.back() == '|')
                    alt.pop_back();
                if (alt.empty()) continue;
                if (sensitive_field(alt)) {
                    fail(error, "refusing to expand credential-bearing "
                                "field %(" +
                                    alt + ") in --exec");
                    return std::nullopt;
                }
                if (alt == "filepath" || alt == "_filename") {
                    raw = filepath;
                    have = !filepath.empty();
                    break;
                }
                const Value* fv =
                    info.is_object() ? info.find(alt) : nullptr;
                if (!fv || fv->is_null()) continue;
                if (fv->is_string()) raw = fv->as_string();
                else if (fv->is_number()) {
                    numeric = true;
                    num = fv->as_number();
                    raw = fv->dump();
                } else if (fv->is_bool()) raw = fv->as_bool() ? "true" : "false";
                else continue;
                have = true;
                break;
            }
            if (!have) {
                fail(error, "no value for --exec field %(" + field + ")");
                return std::nullopt;
            }
            if (has_control(raw)) {
                fail(error, "refusing control characters in --exec "
                            "expansion of %(" +
                                field + ")");
                return std::nullopt;
            }
            if (conv == 'q') {
                out += cli_wire_shell_quote(raw);
            } else if (conv == 'f') {
                double d = numeric ? num : std::strtod(raw.c_str(), nullptr);
                if (!std::isfinite(d)) {
                    fail(error, "non-finite --exec %f value for %(" +
                                    field + ")");
                    return std::nullopt;
                }
                char buf[64];
                std::snprintf(buf, sizeof(buf), "%.6f", d);
                out += buf;
            } else {  // i / d
                char* end = nullptr;
                long long n = numeric
                                  ? static_cast<long long>(num)
                                  : std::strtoll(raw.c_str(), &end, 10);
                if (!numeric && (!end || *end != '\0')) {
                    fail(error, "non-integer --exec %" +
                                    std::string(1, conv) + " value for %(" +
                                    field + ")");
                    return std::nullopt;
                }
                out += std::to_string(n);
            }
            substituted = true;
            i = close + 2;
            continue;
        }
        out += cmd[i++];
        if (out.size() > kMaxExpandedBytes) {
            fail(error, "--exec expansion too long");
            return std::nullopt;
        }
    }
    if (!substituted) {
        if (filepath.empty()) {
            fail(error, "--exec command has no {} or %(field) and no "
                        "filepath to append");
            return std::nullopt;
        }
        out += " " + cli_wire_shell_quote(filepath);
    }
    if (out.size() > kMaxExpandedBytes) {
        fail(error, "--exec expansion too long");
        return std::nullopt;
    }
    return out;
}

bool cli_wire_run_exec(
    const CliWirePostOptions& opts, const std::string& when,
    const Value& info, const std::string& filepath,
    const std::function<int(const std::string&)>& runner,
    std::string* error) {
    auto it = opts.exec_cmd.find(when);
    if (it == opts.exec_cmd.end()) return true;
    if (!runner) return fail(error, "no --exec runner configured");
    for (const std::string& cmd : it->second) {
        auto expanded = cli_wire_expand_exec(cmd, info, filepath, error);
        if (!expanded) return false;
        int rc = runner(*expanded);
        if (rc != 0)
            return fail(error, "--exec command failed with exit code " +
                                   std::to_string(rc));
    }
    return true;
}

}  // namespace ytdlp
