#include "extractor_net.hpp"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cmath>
#include <set>
#include <string_view>
#include <unordered_map>
#include <unordered_set>

#include "devalue.hpp"
#include "downloader_hls.hpp"
#include "extractor_common.hpp"
#include "pp_metadataparser.hpp"  // PyRegex
#include "traversal.hpp"
#include "utils_html.hpp"
#include "utils_misc.hpp"
#include "utils_networking.hpp"  // strip_sensitive_headers_cross_origin
#include "utils_parse.hpp"
#include "utils_str.hpp"
#include "utils_url.hpp"

namespace ytdlp {

ManifestBudgetPtr& ambient_manifest_budget_slot() {
    thread_local ManifestBudgetPtr slot;
    return slot;
}

namespace {

void warn_or_drop(const WarnFn2& warn, const std::string& msg) {
    if (warn) warn(msg);
}

std::string lower_ascii(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

bool starts_with(const std::string& s, const std::string& p) {
    return s.size() >= p.size() && s.compare(0, p.size(), p) == 0;
}

// Python json.dumps of a parsed value, for the Nuxt arg substitution.
std::string json_dumps(const Value& v) {
    if (v.is_null()) return "null";
    if (v.is_bool()) return v.as_bool() ? "true" : "false";
    if (v.is_number()) {
        double d = v.as_number();
        if (d == std::floor(d) && std::abs(d) < 9e15) {
            return std::to_string(static_cast<long long>(d));
        }
        char buf[40];
        std::snprintf(buf, sizeof(buf), "%.17g", d);
        return buf;
    }
    if (v.is_string()) return json_escape(v.as_string());
    if (v.is_array()) {
        std::string out = "[";
        bool first = true;
        for (const auto& item : v.as_array()) {
            if (!first) out += ",";
            first = false;
            out += json_dumps(item);
        }
        return out + "]";
    }
    std::string out = "{";
    bool first = true;
    for (const auto& [k, item] : v.as_object()) {
        if (!first) out += ",";
        first = false;
        out += json_escape(k) + ":" + json_dumps(item);
    }
    return out + "}";
}

}  // namespace

// All re.findall matches of a pattern: repeated search from the
// end of the previous match, like Python's findall
// (non-overlapping, left to right). Offset search instead of
// copying the remainder each iteration (that was O(n^2) copying
// on webpage-sized text with many matches).
std::vector<std::vector<std::string>> findall_regex(const std::string& pattern, const std::string& text) {
    std::vector<std::vector<std::string>> out;
    PyRegex rx(pattern);
    // One budget for the whole scan: per-search budgets reset on
    // every match, so a pattern expensive at every position was
    // unbounded in total (measured 51 s for ((?:(a+)\1b)|a) over
    // ten 4000-a blocks). Exhausting it returns the matches so
    // far, like subn.
    PyRegex::SearchBudget budget = PyRegex::make_budget(
        text.size(), std::chrono::seconds(20));
    const size_t allowance = budget.steps;
    size_t pos = 0;
    RegexMatch m;
    // Python scanner rule after an empty match (see subn):
    // the next match may not be empty at the same offset, but
    // a non-empty match starting there still counts. The
    // std::regex fallback cannot express that, so it keeps
    // advancing past an empty match -- by a whole UTF-8
    // codepoint, not one byte, and an empty match reported
    // inside a codepoint after an empty match at its start
    // is skipped the same way (see subn).
    auto utf8_len = [&text](size_t at) {
        unsigned char lead = static_cast<unsigned char>(text[at]);
        size_t len = lead >= 0xF0 ? 4 : lead >= 0xE0 ? 3
                     : lead >= 0xC2 ? 2 : 1;
        if (at + len > text.size()) return size_t(1);
        for (size_t k = 1; k < len; ++k)
            if ((static_cast<unsigned char>(text[at + k]) & 0xC0) !=
                0x80)
                return size_t(1);
        return len;
    };
    bool forbid_empty = false;
    size_t empty_at = 0;
    while (pos <= text.size() &&
           rx.search_match_from(text, pos, m, &budget,
                                forbid_empty)) {
        if (forbid_empty && m.length() == 0 &&
            static_cast<size_t>(m.position()) > empty_at &&
            static_cast<size_t>(m.position()) <
                empty_at + utf8_len(empty_at)) {
            pos = empty_at + utf8_len(empty_at);
            forbid_empty = false;
            continue;
        }
        // Copying every group out is the expensive part when
        // groups nest: 200 nested groups over a 1 MiB text
        // copied ~210 MB (each match's groups are spans into
        // one shared buffer until this loop materialises them
        // all). Charge the copies -- bytes plus a per-group
        // allocation allowance -- against the same budget and
        // stop with the matches so far when it runs out,
        // instead of materialising without bound. A single
        // match copying more than the whole allowance is
        // refused outright.
        size_t copy_cost = 0;
        for (size_t i = 0; i < m.size(); ++i)
            copy_cost += m[i].text.size() + 16;
        if (copy_cost > allowance) break;
        bool last = copy_cost >= budget.steps;
        budget.steps = last ? 0 : budget.steps - copy_cost;
        std::vector<std::string> groups;
        groups.reserve(m.size());
        for (size_t i = 0; i < m.size(); ++i) groups.push_back(m[i].str());
        out.push_back(std::move(groups));
        if (last) break;
        size_t adv = static_cast<size_t>(m.position()) + m.length();
        if (m.length() == 0) {
            if (adv >= text.size()) break;
            if (rx.fallback()) {
                pos = adv + utf8_len(adv);
                forbid_empty = false;
            } else {
                pos = adv;
                empty_at = adv;
                forbid_empty = true;
            }
        } else {
            pos = adv;
            forbid_empty = false;
        }
    }
    return out;
}

// ---- fetching ----

std::optional<FetchResult> request_webpage(
    const WebpageFetcher& fetch, const std::string& url,
    const std::optional<std::string>& video_id,
    const std::optional<std::string>& errnote, bool fatal,
    const std::optional<std::string>& data,
    const std::map<std::string, std::string>& headers,
    const std::map<std::string, std::string>& query) {
    if (!fetch) {
        if (fatal) throw ExtractorError(errnote.value_or("Unable to download webpage"), false, "", video_id);
        return std::nullopt;
    }
    FetchRequest req{url, video_id, data, headers, query};
    auto res = fetch(req);
    if (!res || res->failed) {
        if (fatal) {
            throw ExtractorError(errnote.value_or("Unable to download webpage"), false, "", video_id);
        }
        return std::nullopt;
    }
    return res;
}

std::optional<FetchResult> request_webpage_budgeted(
    const WebpageFetcher& fetch, const std::string& url,
    const std::optional<std::string>& video_id,
    const std::optional<std::string>& errnote, bool fatal,
    const std::optional<std::string>& data,
    const std::map<std::string, std::string>& headers,
    const std::map<std::string, std::string>& query,
    const ManifestBudgetPtr& budget, WarnFn2 warn,
    ManifestKind expected, long long max_doc_bytes) {
    if (!budget) {
        // No shared pool: a manifest fetch still gets its
        // per-document cap and Content-Type gate from a
        // local budget, instead of bypassing both.  Only a
        // plain (non-manifest) validation fetch stays plain.
        if (expected == ManifestKind::Unknown && max_doc_bytes < 0)
            return request_webpage(fetch, url, video_id, errnote,
                                   fatal, data, headers, query);
        return request_webpage_budgeted(
            fetch, url, video_id, errnote, fatal, data, headers,
            query, std::make_shared<ManifestBudget>(), warn,
            expected, max_doc_bytes);
    }
    // Charge the hop before fetching: the count is what stops
    // a branching manifest fetching without bound, and it
    // must bind before the network work happens, not after.
    if (!budget->take_hop(warn)) return std::nullopt;
    if (!fetch) {
        if (fatal)
            throw ExtractorError(
                errnote.value_or("Unable to download webpage"),
                false, "", video_id);
        return std::nullopt;
    }
    FetchRequest req{url, video_id, data, headers, query};
    // The byte pool left is the body cap, so a real fetcher
    // aborts the transfer at the pool. A fetcher that ignores
    // the cap is still charged the full body below and the
    // document is discarded when it overruns, which bounds
    // the total at the pool plus one document.
    req.max_bytes = budget->hop_bytes_left;
    if (max_doc_bytes >= 0 && max_doc_bytes < req.max_bytes)
        req.max_bytes = max_doc_bytes;
    auto res = fetch(req);
    if (!res) {
        // No body was reported; a fetcher honouring max_bytes
        // reports failures with their downloaded byte count
        // instead (see FetchResult::failed), so an error or
        // over-cap body is charged rather than free.
        if (fatal)
            throw ExtractorError(
                errnote.value_or("Unable to download webpage"),
                false, "", video_id);
        return std::nullopt;
    }
    // Charge at least the body actually retained: a fetcher
    // reporting fewer downloaded bytes than it returned
    // (decompressed size, a partial count, a lying fixture)
    // must not make the retained document cheaper than it
    // is, or repeated fetches retain unbounded bytes against
    // a pool that only ever saw the reported count.
    long long downloaded = static_cast<long long>(res->content.size());
    if (res->downloaded_bytes > downloaded)
        downloaded = res->downloaded_bytes;
    bool within_pool = budget->take_hop_bytes(warn, downloaded);
    if (res->failed) {
        if (fatal)
            throw ExtractorError(
                errnote.value_or("Unable to download webpage"),
                false, "", video_id);
        return std::nullopt;
    }
    if (!within_pool) return std::nullopt;
    if (max_doc_bytes >= 0 && downloaded > max_doc_bytes) {
        // A fetcher that ignored the cap: the bytes are
        // charged above, the document is discarded.  Like a
        // pool refusal this is truncation, not a fetch
        // failure, so it does not throw even when fatal.
        warn_or_drop(warn,
                     "Manifest document exceeds the " +
                         std::to_string(max_doc_bytes) +
                         "-byte per-manifest limit; ignoring it");
        return std::nullopt;
    }
    if (!manifest_content_type_acceptable(expected,
                                          res->content_type)) {
        // Name only the classified kinds, never the raw
        // header: it is attacker-controlled and unbounded.
        warn_or_drop(
            warn,
            std::string("Manifest Content-Type is ") +
                manifest_kind_name(classify_manifest_content_type(
                    res->content_type)) +
                ", not " + manifest_kind_name(expected) +
                "; ignoring it");
        return std::nullopt;
    }
    return res;
}

std::optional<std::string> download_webpage(
    const WebpageFetcher& fetch, const std::string& url,
    const std::optional<std::string>& video_id,
    const std::optional<std::string>& errnote, bool fatal,
    const std::optional<std::string>& data,
    const std::map<std::string, std::string>& headers,
    const std::map<std::string, std::string>& query) {
    auto res = request_webpage(fetch, url, video_id, errnote, fatal, data, headers, query);
    if (!res) return std::nullopt;
    return res->content;
}

std::optional<Value> download_json(
    const WebpageFetcher& fetch, const std::string& url,
    const std::optional<std::string>& video_id,
    const std::optional<std::string>& errnote, bool fatal,
    const std::optional<std::string>& data,
    const std::map<std::string, std::string>& headers,
    const std::map<std::string, std::string>& query,
    const std::function<std::string(const std::string&)>& transform, WarnFn2 warn) {
    auto content = download_webpage(fetch, url, video_id, errnote, fatal, data, headers, query);
    if (!content) return std::nullopt;
    auto parsed = parse_json_ie(*content, video_id, transform, fatal,
                                errnote.value_or(""), false, warn);
    if (!parsed) return std::nullopt;
    return *parsed;
}

std::optional<std::string> download_xml(
    const WebpageFetcher& fetch, const std::string& url,
    const std::optional<std::string>& video_id,
    const std::optional<std::string>& errnote, bool fatal,
    const std::optional<std::string>& data,
    const std::map<std::string, std::string>& headers,
    const std::map<std::string, std::string>& query,
    ManifestBudgetPtr budget, WarnFn2 warn) {
    // Python parses with ElementTree here; the C++ port returns the raw
    // text and leaves element lookup to xml_find_text (see header).
    if (!budget) budget = ambient_manifest_budget();
    auto res = request_webpage_budgeted(fetch, url, video_id, errnote,
                                        fatal, data, headers, query,
                                        budget, warn, ManifestKind::Xml);
    if (!res) return std::nullopt;
    return res->content;
}

std::optional<std::string> xml_find_text(const std::string& xml, const std::string& tag) {
    std::string open = "<" + tag;
    size_t pos = 0;
    while (true) {
        size_t start = xml.find(open, pos);
        if (start == std::string::npos) return std::nullopt;
        size_t after = start + open.size();
        // Tag name must end at whitespace, '>' or '/' (not a longer name).
        if (after < xml.size() && xml[after] != '>' && xml[after] != '/' &&
            !std::isspace(static_cast<unsigned char>(xml[after]))) {
            pos = after;
            continue;
        }
        size_t gt = xml.find('>', start);
        if (gt == std::string::npos) return std::nullopt;
        if (xml[gt - 1] == '/') return std::string("");  // self-closing
        std::string close = "</" + tag + ">";
        size_t end = xml.find(close, gt + 1);
        if (end == std::string::npos) return std::nullopt;
        std::string inner = xml.substr(gt + 1, end - gt - 1);
        // Strip any nested tags (flat config files do not nest, but a
        // nested tag would otherwise leak markup into the text).
        std::string text;
        bool in_tag = false;
        for (char c : inner) {
            if (c == '<') in_tag = true;
            else if (c == '>') in_tag = false;
            else if (!in_tag) text += c;
        }
        size_t b = text.find_first_not_of(" \t\r\n");
        size_t e = text.find_last_not_of(" \t\r\n");
        if (b == std::string::npos) return std::string("");
        return unescape_html(text.substr(b, e - b + 1));
    }
}

bool is_valid_url(const WebpageFetcher& fetch, const std::string& url,
                  const std::optional<std::string>& video_id, const std::string& item,
                  const std::map<std::string, std::string>& headers, ScreenFn screen,
                  ManifestBudgetPtr budget, WarnFn2 warn) {
    std::string u = proto_relative_url(url, "http:");
    if (!starts_with(u, "http://") && !starts_with(u, "https://")) return true;
    if (!budget) budget = ambient_manifest_budget();
    try {
        // Budgeted when a budget is in play: this fetch
        // downloads the whole body, and a manifest of plain
        // entries used to spend it once per entry, uncharged,
        // however large each body was. A refused hop comes
        // back as no result, not an exception, and is
        // reported as an invalid URL like a failed fetch.
        auto res = request_webpage_budgeted(
            fetch, u, video_id, std::nullopt, true, std::nullopt,
            headers, {}, budget, warn, ManifestKind::Unknown,
            -1);  // plain entry, not a manifest: pool only
        return res.has_value();
    } catch (const ExtractorError& e) {
        if (screen) screen((video_id ? *video_id + ": " : "") + item + " URL is invalid, skipping: " + e.cause);
        return false;
    }
}

// ---- playlist / extractor args ----

bool yes_playlist(const Value& params,
                  const std::optional<std::string>& playlist_id,
                  const std::optional<std::string>& video_id,
                  const Value& smuggled_data,
                  const std::string& playlist_label, const std::string& video_label,
                  ScreenFn screen) {
    if (!playlist_id || !video_id) return !video_id;
    if (smuggled_data.is_object()) {
        const Value* force = smuggled_data.find("force_noplaylist");
        if (force && !force->is_null()) return !force->truthy();
    }
    std::string vid = *video_id == "true" ? "" : " " + *video_id;
    std::string pid = *playlist_id == "true" ? "" : " " + *playlist_id;
    const Value* nopl = params.is_object() ? params.find("noplaylist") : nullptr;
    if (nopl && nopl->truthy()) {
        if (screen) screen("Downloading just the " + video_label + vid + " because of --no-playlist");
        return false;
    }
    if (screen) {
        screen("Downloading " + playlist_label + pid + " - add --no-playlist to download just the " +
               video_label + vid);
    }
    return true;
}

std::vector<std::string> configuration_arg(
    const Value& params, const std::string& key, const std::string& ie_key,
    const std::optional<std::vector<std::string>>& def, bool casesense) {
    // traverse_obj(params, ('extractor_args', ie_key.lower(), key))
    Value val;
    if (params.is_object()) {
        const Value* ea = params.find("extractor_args");
        if (ea && ea->is_object()) {
            const Value* ie = ea->find(lower_ascii(ie_key));
            if (ie && ie->is_object()) {
                const Value* v = ie->find(key);
                if (v) val = *v;
            }
        }
    }
    if (val.is_null()) {
        if (def) return *def;
        return {};
    }
    std::vector<std::string> out;
    if (val.is_array()) {
        for (const auto& item : val.as_array()) {
            if (item.is_string()) out.push_back(casesense ? item.as_string() : lower_ascii(item.as_string()));
        }
    } else if (val.is_string()) {
        out.push_back(casesense ? val.as_string() : lower_ascii(val.as_string()));
    }
    return out;
}

// ---- Next.js / Nuxt ----

Value search_nextjs_v13_data(const std::string& webpage,
                             const std::optional<std::string>& video_id,
                             bool fatal, WarnFn2 warn) {
    Value nextjs_data = Value::object({});
    std::function<void(const Value&)> flatten = [&](const Value& flight_data) {
        if (!flight_data.is_array()) return;
        const auto& a = flight_data.as_array();
        if (a.size() == 4 && a[0].is_string() && a[0].as_string() == "$") {
            const Value& name = a[1];
            const Value& data = a[3];
            if (!data.is_object()) return;
            Value d = data.deep_copy();
            const Value* children = d.find("children");
            Value ch = children ? *children : Value();
            d.erase("children");
            if (!d.as_object().empty() && name.is_string()) {
                PyRegex rx(R"(\$L[0-9a-f]+)");
                RegexMatch m;
                if (rx.match(name.as_string(), m)) {
                    nextjs_data.set(name.as_string().substr(2), d);
                }
            }
            flatten(ch);
            return;
        }
        for (const auto& f : a) flatten(f);
    };

    std::string flight_text;
    for (const auto& m : findall_regex(
             R"(<script\b[^>]*>self\.__next_f\.push\((\[.+?\])\)</script>)", webpage)) {
        if (m.size() < 2) continue;
        auto segment = parse_json_ie(m[1], video_id, nullptr, fatal,
                                     fatal ? "" : "", false, warn);
        if (!segment) continue;
        if (!segment->is_array() || segment->as_array().size() != 2) continue;
        const auto& seg = segment->as_array();
        if (!seg[0].is_number() || seg[0].as_number() != 1) continue;
        if (seg[1].is_string()) flight_text += seg[1].as_string();
    }

    size_t pos = 0;
    while (pos < flight_text.size()) {
        size_t nl = flight_text.find('\n', pos);
        std::string line = flight_text.substr(pos, nl == std::string::npos ? std::string::npos : nl - pos);
        pos = nl == std::string::npos ? flight_text.size() : nl + 1;
        size_t b = line.find_first_not_of(" \t\r");
        if (b != std::string::npos) line = line.substr(b);
        size_t colon = line.find(':');
        if (colon == std::string::npos) continue;
        std::string prefix = line.substr(0, colon);
        std::string body = line.substr(colon + 1);
        bool hex_only = !prefix.empty() &&
            std::all_of(prefix.begin(), prefix.end(), [](unsigned char c) {
                return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
            });
        if (!hex_only) continue;
        if (body.size() >= 2 && body.front() == '[' && body.back() == ']') {
            auto parsed = parse_json_ie(body, video_id, nullptr, false, "", false, nullptr);
            if (parsed) flatten(*parsed);
        } else if (body.size() >= 2 && body.front() == '{' && body.back() == '}') {
            auto data = parse_json_ie(body, video_id, nullptr, false, "", false, nullptr);
            if (data) nextjs_data.set(prefix, *data);
        }
    }
    return nextjs_data;
}

Value search_nuxt_data(const std::string& webpage,
                       const std::optional<std::string>& video_id,
                       const std::string& context_name, bool fatal, WarnFn2 warn) {
    // re.escape(context_name)
    std::string rectx = py_re_escape(context_name);
    std::string function_re =
        R"(\(function\((?P<arg_keys>.*?)\){.*?\breturn\s+(?P<js>{.*?})\s*;?\s*}\((?P<arg_vals>.*?)\))";
    SearchOpts o;
    o.fatal = fatal;
    o.warn = warn;
    auto groups = search_regex_groups(
        {R"(<script>\s*window\.)" + rectx + "=" + function_re + R"(\s*\)\s*;?\s*</script>)",
         rectx + R"(\(.*?)" + function_re},
        webpage, context_name, {"js", "arg_keys", "arg_vals"}, o);
    if (!groups || !groups->is_array() || groups->as_array().size() != 3) return Value::object({});
    const auto& g = groups->as_array();
    if (g[0].is_null()) return Value::object({});
    std::string js = g[0].as_string();
    std::string arg_keys = g[1].is_string() ? g[1].as_string() : "";
    std::string arg_vals = g[2].is_string() ? g[2].as_string() : "";

    auto parsed_vals = parse_json_ie(
        "[" + arg_vals + "]", video_id,
        [](const std::string& s) { return js_to_json(s); }, fatal, "", false, warn);
    std::vector<std::string> keys;
    {
        size_t start = 0;
        while (start <= arg_keys.size()) {
            size_t comma = arg_keys.find(',', start);
            std::string k = arg_keys.substr(start, comma == std::string::npos ? std::string::npos : comma - start);
            size_t kb = k.find_first_not_of(" \t");
            size_t ke = k.find_last_not_of(" \t");
            if (kb != std::string::npos) keys.push_back(k.substr(kb, ke - kb + 1));
            if (comma == std::string::npos) break;
            start = comma + 1;
        }
    }
    std::map<std::string, std::string> args;
    if (parsed_vals && parsed_vals->is_array()) {
        const auto& vals = parsed_vals->as_array();
        for (size_t i = 0; i < keys.size() && i < vals.size(); ++i) {
            args[keys[i]] = json_dumps(vals[i]);
        }
    }
    auto ret = parse_json_ie(
        js, video_id,
        [args](const std::string& s) { return js_to_json(s, args); }, fatal, "", false, warn);
    if (!ret) return Value::object({});
    Value traversed = traverse_obj(*ret, TravPath{TravKey::str_key("data"), TravKey::int_key(0)});
    if (traversed.is_null()) return Value::object({});
    return traversed;
}

Value resolve_nuxt_array(const Value& array,
                         const std::optional<std::string>& video_id,
                         bool fatal, const std::optional<Value>& def, WarnFn2 warn) {
    bool has_default = def.has_value();
    auto fail = [&](const std::string& msg) -> Value {
        if (fatal) throw ExtractorError(msg, false, "", video_id);
        if (!has_default) warn_or_drop(warn, msg);
        return has_default ? *def : Value::object({});
    };
    if (!array.is_array() || array.as_array().empty()) {
        return fail("Unable to resolve Nuxt JSON data: invalid input");
    }
    DevalueRevivers revivers;
    auto indirect = [](const Value& v) { return v; };
    // EmptyRef/EmptyShallowRef carry embedded JSON text. Parsing it
    // unbounded let a few MB of "[[0],[0],...]" allocate hundreds
    // of MB inside the reviver, before devalue's own budget ever
    // saw the result. Parse against a budget shared by every such
    // reviver in this payload, at the same limits devalue enforces
    // on the resolved tree (1M nodes / 64 MiB of strings), so the
    // embedded documents together cannot outgrow what the outer
    // payload is allowed to become. Consumption is deducted even
    // on failure: a rejected parse still allocated its partial
    // tree.
    struct JsonBudget {
        size_t nodes_left = size_t(1) << 20;
        size_t bytes_left = size_t(64) << 20;
    };
    auto json_budget = std::make_shared<JsonBudget>();
    auto json_reviver = [json_budget](const Value& v) -> Value {
        if (!v.is_string()) throw std::invalid_argument("json reviver needs a string");
        size_t nodes_used = 0;
        size_t bytes_used = 0;
        try {
            Value parsed = parse_json_budgeted(v.as_string(), json_budget->nodes_left,
                                               json_budget->bytes_left, &nodes_used,
                                               &bytes_used);
            json_budget->nodes_left -= nodes_used;
            json_budget->bytes_left -= bytes_used;
            return parsed;
        } catch (...) {
            json_budget->nodes_left -=
                std::min(nodes_used, json_budget->nodes_left);
            json_budget->bytes_left -=
                std::min(bytes_used, json_budget->bytes_left);
            throw;
        }
    };
    revivers["NuxtError"] = indirect;
    revivers["EmptyShallowRef"] = json_reviver;
    revivers["EmptyRef"] = json_reviver;
    revivers["ShallowRef"] = indirect;
    revivers["ShallowReactive"] = indirect;
    revivers["Ref"] = indirect;
    revivers["Reactive"] = indirect;
    revivers["skipHydrate"] = indirect;
    auto [value, err] = devalue_parse_iter(array, revivers);
    if (!err.empty()) {
        return fail("Error resolving Nuxt JSON: " + err);
    }
    if (value.is_null()) return has_default ? *def : Value::object({});
    return value;
}

Value search_nuxt_json(const std::string& webpage,
                       const std::optional<std::string>& video_id,
                       bool fatal, const std::optional<Value>& def, WarnFn2 warn) {
    bool has_default = def.has_value();
    Value array = search_json(
        R"(<script\b[^>]+\bid="__NUXT_DATA__"[^>]*>)", webpage, "Nuxt JSON data", video_id,
        "", R"(\[(?s:.+)\])", fatal, has_default ? std::optional<Value>(Value()) : std::nullopt,
        nullptr, warn);
    if (array.is_null() || (array.is_array() && array.as_array().empty())) {
        return has_default ? *def : Value::object({});
    }
    return resolve_nuxt_array(array, video_id, fatal, def, warn);
}

// ---- JWPlayer ----

namespace {

// Extract the balanced {...} or [...] starting at pos (which must point at
// the opening bracket), skipping over string literals and escapes.
// Returns the substring including the brackets, or nullopt.
std::optional<std::string> balanced_bracket(const std::string& s, size_t pos) {
    if (pos >= s.size() || (s[pos] != '{' && s[pos] != '[')) return std::nullopt;
    char open = s[pos], close = open == '{' ? '}' : ']';
    int depth = 0;
    bool in_str = false;
    char quote = 0;
    for (size_t i = pos; i < s.size(); ++i) {
        char c = s[i];
        if (in_str) {
            if (c == '\\') { ++i; continue; }
            if (c == quote) in_str = false;
            continue;
        }
        if (c == '"' || c == '\'') { in_str = true; quote = c; continue; }
        if (c == open) ++depth;
        else if (c == close) {
            if (--depth == 0) return s.substr(pos, i - pos + 1);
        }
    }
    return std::nullopt;
}

void skip_ws(const std::string& s, size_t& i) {
    while (i < s.size() && std::isspace(static_cast<unsigned char>(s[i]))) ++i;
}

// 128-bit FNV-1a pair for JWPlayer source dedup: keying a
// set by the URL itself retained a second copy of every
// distinct source URL (500k plain sources kept ~100 MiB of
// dedup keys alone, before the formats they produced).
struct SourceHash {
    uint64_t a = 0, b = 0;
    bool operator==(const SourceHash& o) const {
        return a == o.a && b == o.b;
    }
};
struct SourceHashHasher {
    size_t operator()(const SourceHash& h) const {
        return static_cast<size_t>(h.a ^ (h.b << 1));
    }
};
SourceHash source_hash_of(const std::string& url) {
    SourceHash h{1469598103934665603ULL,
                 1099511628211ULL ^ 0x9e3779b97f4a7c15ULL};
    for (unsigned char c : url) {
        h.a = (h.a ^ c) * 1099511628211ULL;
        h.b = (h.b ^ (c + 0x9e3779b97f4a7c15ULL + (h.b << 6) +
                      (h.b >> 2))) *
              14029467366897019727ULL;
    }
    h.a ^= url.size() + 0x9e3779b97f4a7c15ULL;
    h.b ^= url.size() * 0xbf58476d1ce4e5b9ULL;
    return h;
}

// Parse one jwplayer source into formats (Python: _parse_jwplayer_formats).
// Plain and audio sources are charged to the budget like any
// other format: they used to bypass the format cap entirely,
// so 20000 plain sources produced 20000 formats (and the
// dedup set retained every URL) while manifest sources were
// hop-charged. Manifest sources charge their hop and bytes
// inside the extract_* callback (request_webpage_budgeted),
// like every other manifest fetch.
std::vector<Value> parse_jwplayer_formats(
    const Value& sources, const std::optional<std::string>& video_id,
    const std::optional<std::string>& m3u8_id, const std::optional<std::string>& mpd_id,
    const std::optional<std::string>& base_url, const ManifestExtractors& manifests,
    WarnFn2 warn, const ManifestBudgetPtr& budget) {
    std::vector<Value> formats;
    if (!sources.is_array()) return formats;
    std::unordered_set<SourceHash, SourceHashHasher> urls;
    for (const auto& source : sources.as_array()) {
        // No format can be charged any more, so no remaining
        // source can add one; stop instead of walking (and
        // dedup-hashing) the rest of a hostile source list.
        if (budget->format_budget_spent()) break;
        if (!source.is_object()) continue;
        const Value* file_v = source.find("file");
        std::string source_url;
        if (file_v && file_v->is_string()) {
            auto joined = urljoin_opt(base_url, proto_relative_url(file_v->as_string()));
            if (joined) source_url = *joined;
        }
        if (source_url.empty() ||
            !urls.insert(source_hash_of(source_url)).second)
            continue;
        // Borrow the type in place: copying a possibly huge
        // type/label string per source, before any charge,
        // was its own amplification.
        const Value* type_v = source.find("type");
        std::string_view source_type =
            (type_v && type_v->is_string())
                ? std::string_view(type_v->as_string())
                : std::string_view();
        auto ext = determine_ext(
            source_url,
            source_type.size() <= 128
                ? mimetype2ext(std::string(source_type))
                : std::nullopt);
        std::string ext_s = ext.value_or("");
        auto is_type = [&](const char* t) {
            return source_type == t;
        };
        if (is_type("hls") || ext_s == "m3u8" || source_url.find("format=m3u8-aapl") != std::string::npos) {
            if (manifests.m3u8) {
                auto [fmts, subs] = manifests.m3u8(source_url, video_id, m3u8_id);
                for (Value& f : fmts) formats.push_back(std::move(f));
            }
        } else if (is_type("dash") || ext_s == "mpd" || source_url.find("format=mpd-time-csf") != std::string::npos) {
            if (manifests.mpd) {
                auto [fmts, subs] = manifests.mpd(source_url, video_id, mpd_id);
                for (Value& f : fmts) formats.push_back(std::move(f));
            }
        } else if (ext_s == "smil") {
            if (manifests.smil) {
                auto [fmts, subs] = manifests.smil(source_url, video_id, std::nullopt);
                for (Value& f : fmts) formats.push_back(std::move(f));
            }
        } else if (source_type.rfind("audio", 0) == 0 || ext_s == "oga" || ext_s == "aac" ||
                   ext_s == "mp3" || ext_s == "mpeg" || ext_s == "vorbis") {
            if (!budget->take_format(
                    warn, static_cast<long long>(source_url.size() +
                                                 ext_s.size())))
                continue;
            Value f = Value::object({{"url", Value(source_url)},
                                     {"vcodec", Value("none")},
                                     {"ext", Value(ext_s)}});
            formats.push_back(std::move(f));
        } else {
            const Value* label_v = source.find("label");
            long long label_bytes =
                (label_v && label_v->is_string())
                    ? static_cast<long long>(
                          label_v->as_string().size())
                    : 0;
            // url is retained once (twice on the rtmp split
            // below, as url + play_path), format_id retains
            // the label.
            if (!budget->take_format(
                    warn, 2 * static_cast<long long>(
                              source_url.size()) +
                              label_bytes +
                              static_cast<long long>(ext_s.size())))
                continue;
            auto format_id = str_or_none(label_v ? *label_v : Value());
            auto height = int_or_none(source.find("height") ? *source.find("height") : Value());
            if (!height && format_id) {
                auto res = parse_resolution(*format_id);
                auto it = res.find("height");
                if (it != res.end()) height = it->second;
            }
            Value f = Value::object({
                {"url", Value(source_url)},
                {"width", int_or_none(source.find("width") ? *source.find("width") : Value())
                              ? Value(static_cast<double>(*int_or_none(source.find("width") ? *source.find("width") : Value())))
                              : Value()},
                {"height", height ? Value(static_cast<double>(*height)) : Value()},
                {"tbr", int_or_none(source.find("bitrate") ? *source.find("bitrate") : Value(), 1000)
                            ? Value(static_cast<double>(*int_or_none(source.find("bitrate") ? *source.find("bitrate") : Value(), 1000)))
                            : Value()},
                {"filesize", int_or_none(source.find("filesize") ? *source.find("filesize") : Value())
                                 ? Value(static_cast<double>(*int_or_none(source.find("filesize") ? *source.find("filesize") : Value())))
                                 : Value()},
                {"ext", Value(ext_s)},
                {"format_id", format_id ? Value(*format_id) : Value()},
            });
            if (starts_with(source_url, "rtmp")) {
                f.set("ext", Value("flv"));
                // re.split(r'((?:mp4|mp3|flv):)', source_url, maxsplit=1)
                size_t best = std::string::npos;
                std::string best_sep;
                for (const char* sep : {"mp4:", "mp3:", "flv:"}) {
                    size_t p = source_url.find(sep);
                    if (p != std::string::npos && (best == std::string::npos || p < best)) {
                        best = p;
                        best_sep = sep;
                    }
                }
                if (best != std::string::npos) {
                    f.set("url", Value(source_url.substr(0, best)));
                    f.set("play_path", Value(best_sep + source_url.substr(best + best_sep.size())));
                }
            }
            formats.push_back(std::move(f));
        }
    }
    return formats;
}

}  // namespace

Value find_jwplayer_data(const std::string& webpage,
                         const std::optional<std::string>& video_id,
                         WarnFn2 warn) {
    // Python's _find_jwplayer_data uses a _search_json call whose pattern
    // contains a lookbehind and a conditional group, neither of which
    // std::regex supports. The equivalent scan is done by hand here:
    // jwplayer('id').setup({...}) or jwplayer('id').load([{...}, ...]).
    size_t search_from = 0;
    while (true) {
        size_t jw = webpage.find("jwplayer", search_from);
        if (jw == std::string::npos) return Value();
        size_t i = jw + 8;
        skip_ws(webpage, i);
        if (i >= webpage.size() || webpage[i] != '(') { search_from = jw + 8; continue; }
        ++i;
        skip_ws(webpage, i);
        if (i >= webpage.size() || (webpage[i] != '"' && webpage[i] != '\'')) { search_from = jw + 8; continue; }
        char q = webpage[i++];
        size_t qend = webpage.find(q, i);
        if (qend == std::string::npos) { search_from = jw + 8; continue; }
        i = qend + 1;
        skip_ws(webpage, i);
        if (i >= webpage.size() || webpage[i] != ')') { search_from = jw + 8; continue; }
        ++i;
        // Scan forward to .setup( / .load([, stopping at </script>.
        size_t script_end = webpage.find("</script>", i);
        size_t limit = script_end == std::string::npos ? webpage.size() : script_end;
        size_t dot = webpage.find('.', i);
        bool is_load = false;
        size_t json_start = std::string::npos;
        while (dot != std::string::npos && dot < limit) {
            size_t j = dot + 1;
            skip_ws(webpage, j);
            if (webpage.compare(j, 5, "setup") == 0) {
                j += 5;
                skip_ws(webpage, j);
                if (j < limit && webpage[j] == '(') {
                    ++j;
                    skip_ws(webpage, j);
                    if (j < limit && webpage[j] == '{') { json_start = j; break; }
                }
            } else if (webpage.compare(j, 4, "load") == 0) {
                j += 4;
                skip_ws(webpage, j);
                if (j < limit && webpage[j] == '(') {
                    ++j;
                    skip_ws(webpage, j);
                    if (j < limit && webpage[j] == '[') { is_load = true; json_start = j; break; }
                }
            }
            dot = webpage.find('.', dot + 1);
        }
        if (json_start == std::string::npos) { search_from = jw + 8; continue; }
        auto json_text = balanced_bracket(webpage, json_start);
        if (!json_text) { search_from = jw + 8; continue; }
        if (is_load) {
            // Python's regex strips the brackets and usually fails to parse
            // multi-item loads; take the first object (documented difference).
            size_t brace = json_text->find('{');
            if (brace == std::string::npos) return Value();
            auto obj = balanced_bracket(*json_text, brace);
            if (!obj) return Value();
            auto parsed = parse_json_ie(*obj, video_id,
                                        [](const std::string& s) { return js_to_json(s); },
                                        false, "", true, nullptr);
            return parsed ? *parsed : Value();
        }
        auto parsed = parse_json_ie(*json_text, video_id,
                                    [](const std::string& s) { return js_to_json(s); },
                                    false, "", true, nullptr);
        if (!parsed) {
            warn_or_drop(warn, "Unable to extract JWPlayer data - Failed to parse JSON");
            return Value();
        }
        return *parsed;
    }
}

Value parse_jwplayer_data(const Value& jwplayer_data,
                          const std::optional<std::string>& video_id,
                          bool require_title,
                          const std::optional<std::string>& m3u8_id,
                          const std::optional<std::string>& mpd_id,
                          const std::optional<std::string>& base_url,
                          const ManifestExtractors& manifests, WarnFn2 warn) {
    Value entries = Value::array({});
    if (!jwplayer_data.is_object()) return entries;
    // One budget for every playlist item: the extraction's
    // ambient pool when there is one, else a local pool for
    // this data alone. Plain sources, subtitle tracks and
    // the entries themselves all draw from it, so a playlist
    // of plain sources is capped like any other manifest
    // instead of producing a format per source.
    ManifestBudgetPtr budget = manifest_budget_or_new(
        ManifestBudgetPtr{});
    const Value* playlist_v = jwplayer_data.find("playlist");
    // Borrow the items in place: copying the playlist array
    // (and deep-copying each item, sources and all) doubled
    // the retained data before any budget saw it.
    std::vector<const Value*> playlist_items;
    if (playlist_v && playlist_v->is_array()) {
        playlist_items.reserve(playlist_v->as_array().size());
        for (const Value& item : playlist_v->as_array())
            playlist_items.push_back(&item);
    } else if (playlist_v && !playlist_v->is_null()) {
        playlist_items = {playlist_v};
    } else {
        playlist_items = {&jwplayer_data};
    }
    auto str_bytes = [](const Value& obj, const char* key) {
        const Value* v = obj.find(key);
        return (v && v->is_string())
                   ? static_cast<long long>(v->as_string().size())
                   : 0LL;
    };
    for (const Value* item_ptr : playlist_items) {
        const Value& vd = *item_ptr;
        if (!vd.is_object()) continue;
        // Charge the entry itself (id/title/description/
        // thumbnail/... copies) before building it or
        // fetching any of its manifest sources: a playlist
        // of items with no usable formats otherwise retained
        // an entry per item, uncharged.
        long long entry_bytes =
            str_bytes(vd, "mediaid") + str_bytes(vd, "title") +
            str_bytes(vd, "description") +
            str_bytes(vd, "subtitle") + str_bytes(vd, "image") +
            str_bytes(vd, "genre") +
            (base_url ? static_cast<long long>(base_url->size())
                      : 0) +
            (video_id ? static_cast<long long>(video_id->size())
                      : 0);
        if (!budget->take_retained(warn, entry_bytes, 4096))
            continue;
        const Value* sources = vd.find("sources");
        Value flat_sources;
        if (!sources) {
            flat_sources = Value::array({vd});
            sources = &flat_sources;
        }
        std::string this_video_id;
        if (video_id) {
            this_video_id = *video_id;
        } else {
            const Value* mid = vd.find("mediaid");
            if (mid && mid->is_string()) this_video_id = mid->as_string();
        }
        auto formats = parse_jwplayer_formats(
            *sources, this_video_id.empty() ? std::nullopt : std::optional<std::string>(this_video_id),
            m3u8_id, mpd_id, base_url, manifests, warn, budget);

        Value subtitles = Value::object({});
        std::unordered_map<std::string, size_t> subtitle_labels;
        // traverse_obj(video_data, ('tracks', lambda _, v: v['kind'] in ...))
        const Value* tracks = vd.find("tracks");
        if (tracks && tracks->is_array()) {
            for (const auto& track : tracks->as_array()) {
                if (budget->format_budget_spent()) break;
                if (!track.is_object()) continue;
                const Value* kind = track.find("kind");
                if (!kind || !kind->is_string()) continue;
                // Compare in place, case-insensitively: the
                // kind string is not length-capped, and
                // lower-casing a copy per track was uncharged.
                std::string_view k = kind->as_string();
                auto kind_is = [&](const char* want) {
                    size_t n = std::char_traits<char>::length(want);
                    if (k.size() != n) return false;
                    for (size_t i = 0; i < n; ++i)
                        if (std::tolower(
                                static_cast<unsigned char>(k[i])) !=
                            want[i])
                            return false;
                    return true;
                };
                if (!kind_is("captions") && !kind_is("subtitles"))
                    continue;
                const Value* file_v = track.find("file");
                if (!file_v || !file_v->is_string()) continue;
                const Value* label_v = track.find("label");
                long long label_bytes =
                    (label_v && label_v->is_string() &&
                     !label_v->as_string().empty())
                        ? static_cast<long long>(
                              label_v->as_string().size())
                        : 2;
                // The joined URL and the label (retained as
                // the subtitles key and again in the index)
                // are charged before either is copied.
                long long track_bytes =
                    static_cast<long long>(
                        file_v->as_string().size()) +
                    (base_url ? static_cast<long long>(
                                    base_url->size())
                              : 0) +
                    2 * label_bytes;
                if (!budget->take_format(warn, track_bytes))
                    continue;
                auto track_url = urljoin_opt(base_url, file_v->as_string());
                if (!track_url || track_url->empty()) continue;
                std::string label = "en";
                if (label_v && label_v->is_string() && !label_v->as_string().empty()) label = label_v->as_string();
                Value sub = Value::object({{"url", Value(proto_relative_url(*track_url))}});
                // Indexed append: find + set rescanned every
                // label per track, and copying the array out
                // and back made tracks under one label
                // quadratic in their count.
                auto lit = subtitle_labels.find(label);
                if (lit != subtitle_labels.end()) {
                    subtitles.as_object()[lit->second]
                        .second.as_array()
                        .push_back(std::move(sub));
                } else {
                    subtitle_labels.emplace(
                        label, subtitles.as_object().size());
                    subtitles.as_object().emplace_back(
                        label, Value::array({std::move(sub)}));
                }
            }
        }

        auto get_str = [&](const char* key) -> std::optional<std::string> {
            const Value* v = vd.find(key);
            if (v && v->is_string()) return v->as_string();
            return std::nullopt;
        };
        auto clean = [&](const std::optional<std::string>& s) -> Value {
            if (!s) return Value();
            auto c = clean_html(s);
            return c ? Value(*c) : Value();
        };
        const Value* title_v = vd.find("title");
        Value title;
        if (require_title) {
            title = title_v && title_v->is_string() ? Value(unescape_html(title_v->as_string())) : Value();
        } else {
            title = title_v && title_v->is_string() ? Value(unescape_html(title_v->as_string())) : Value();
        }
        const Value* image_v = vd.find("image");
        std::optional<std::string> thumb;
        if (image_v && image_v->is_string()) {
            auto joined = urljoin_opt(base_url, proto_relative_url(image_v->as_string()));
            if (joined) thumb = *joined;
        }
        const Value* pubdate = vd.find("pubdate");
        const Value* duration_v = jwplayer_data.find("duration");
        if (!duration_v) duration_v = vd.find("duration");
        Value entry = Value::object({
            {"id", Value(this_video_id)},
            {"title", title},
            {"description", clean(get_str("description"))},
            {"thumbnail", thumb ? Value(*thumb) : Value()},
            {"timestamp", int_or_none(pubdate ? *pubdate : Value())
                              ? Value(static_cast<double>(*int_or_none(pubdate ? *pubdate : Value())))
                              : Value()},
            {"duration", float_or_none(duration_v ? *duration_v : Value())
                             ? Value(*float_or_none(duration_v ? *duration_v : Value()))
                             : Value()},
            {"subtitles", std::move(subtitles)},
            {"alt_title", clean(get_str("subtitle"))},
            {"genre", clean(get_str("genre"))},
            {"channel", clean([&]() -> std::optional<std::string> {
                 auto d = dict_get(vd, {Value("category"), Value("channel")});
                 return d.is_string() ? std::optional<std::string>(d.as_string()) : std::nullopt;
             }())},
            {"season_number", int_or_none(vd.find("season") ? *vd.find("season") : Value())
                                  ? Value(static_cast<double>(*int_or_none(vd.find("season") ? *vd.find("season") : Value())))
                                  : Value()},
            {"episode_number", int_or_none(vd.find("episode") ? *vd.find("episode") : Value())
                                   ? Value(static_cast<double>(*int_or_none(vd.find("episode") ? *vd.find("episode") : Value())))
                                   : Value()},
            {"release_year", int_or_none(vd.find("releasedate") ? *vd.find("releasedate") : Value())
                                 ? Value(static_cast<double>(*int_or_none(vd.find("releasedate") ? *vd.find("releasedate") : Value())))
                                 : Value()},
            {"age_limit", int_or_none(vd.find("age_restriction") ? *vd.find("age_restriction") : Value())
                              ? Value(static_cast<double>(*int_or_none(vd.find("age_restriction") ? *vd.find("age_restriction") : Value())))
                              : Value()},
        });
        if (formats.size() == 1) {
            const Value* u = formats[0].find("url");
            if (u && u->is_string()) {
                PyRegex yt(R"(^(?:http|//).*(?:youtube\.com|youtu\.be)/.+)");
                RegexMatch m;
                if (yt.search_match(u->as_string(), m)) {
                    entry.set("_type", Value("url_transparent"));
                    entry.set("url", Value(u->as_string()));
                    entries.as_array().push_back(std::move(entry));
                    continue;
                }
            }
        }
        entry.set("formats",
                  Value(Value::Array(std::move(formats))));
        entries.as_array().push_back(std::move(entry));
    }
    if (entries.as_array().size() == 1) return entries.as_array()[0];
    return playlist_result(entries);
}

Value extract_jwplayer_data(const std::string& webpage,
                            const std::optional<std::string>& video_id,
                            bool require_title,
                            const std::optional<std::string>& m3u8_id,
                            const std::optional<std::string>& mpd_id,
                            const std::optional<std::string>& base_url,
                            const ManifestExtractors& manifests, WarnFn2 warn) {
    Value data = find_jwplayer_data(webpage, video_id, warn);
    return parse_jwplayer_data(data, video_id, require_title, m3u8_id, mpd_id, base_url, manifests, warn);
}

// ---- m3u8 (HLS) ----

namespace {

// Line views into the playlist text, visited in place:
// copying every line doubled the retained size of a large
// playlist, and even a vector of views is a second structure
// proportional to the line count. The callback returns false
// to stop early (a capped discontinuity count).
template <typename Fn>
void for_each_line(const std::string& s, Fn&& fn) {
    size_t pos = 0;
    while (pos <= s.size()) {
        size_t nl = s.find('\n', pos);
        std::string_view line(
            s.data() + pos,
            (nl == std::string::npos ? s.size() : nl) - pos);
        if (!line.empty() && line.back() == '\r')
            line.remove_suffix(1);
        if (!fn(line)) return;
        if (nl == std::string::npos) break;
        pos = nl + 1;
    }
}
// Discontinuity index count (discontinuities + 1), counted
// in place and capped: more indices than format slots can
// ever remain would only be truncated by the caller.
long long discontinuity_count(const std::string& doc,
                              long long cap) {
    long long count = 1;
    size_t pos = 0;
    while (pos < doc.size() && count <= cap) {
        if (doc.compare(pos, 20, "#EXT-X-DISCONTINUITY") == 0)
            ++count;
        size_t nl = doc.find('\n', pos);
        if (nl == std::string::npos) break;
        pos = nl + 1;
    }
    return count > cap ? cap : count;
}
bool starts_with_view(std::string_view s, const char* p) {
    size_t n = std::char_traits<char>::length(p);
    return s.size() >= n && s.compare(0, n, p) == 0;
}

Value opt_str(const std::optional<std::string>& s) {
    return s ? Value(*s) : Value();
}
Value opt_num(const std::optional<double>& d) {
    return d ? Value(*d) : Value();
}
Value opt_ll(const std::optional<long long>& v) {
    return v ? Value(static_cast<double>(*v)) : Value();
}
std::string join_id(const std::vector<std::optional<std::string>>& parts) {
    return join_nonempty(parts, "-");
}

// Hand scans for the two regexes the STREAM-INF loop used to
// compile (PyRegex construction, not the cached form) and run for
// every variant of a master playlist.  Each is the exact
// leftmost-match semantics of its pattern on one line / URL.

// (?P<width>\d+)[xX](?P<height>\d+) searched in `s`.  On a match
// the digit runs are returned as views (the caller stoll()s them,
// preserving the old overflow behaviour).  Skipping a whole digit
// run that is not followed by [xX]<digit> is safe: a match
// starting inside the run would need the same [xX] and the same
// following character, and the run's own start is leftmost.
bool scan_resolution(std::string_view s, std::string_view& width,
                     std::string_view& height) {
    size_t i = 0;
    while (i < s.size()) {
        if (s[i] < '0' || s[i] > '9') {
            ++i;
            continue;
        }
        size_t j = i;
        while (j < s.size() && s[j] >= '0' && s[j] <= '9') ++j;
        if (j + 1 < s.size() && (s[j] == 'x' || s[j] == 'X') &&
            s[j + 1] >= '0' && s[j + 1] <= '9') {
            size_t k = j + 1;
            while (k < s.size() && s[k] >= '0' && s[k] <= '9') ++k;
            width = s.substr(i, j - i);
            height = s.substr(j + 1, k - (j + 1));
            return true;
        }
        i = j;
    }
    return false;
}

// audio.*?(?:%3D|=)(\d+)(?:-video.*?(?:%3D|=)(\d+))? searched in
// `s` (a variant URL, so no newline for '.' to stop at).  The
// lazy .*? makes the first '=' / "%3D" that is followed by a
// digit win; the optional -video group must start immediately
// after the audio digits and likewise takes its first
// '=' / "%3D" followed by a digit, or is absent.
bool scan_usp_bitrates(std::string_view s, std::string_view& abr,
                       std::optional<std::string_view>& vbr) {
    auto digits_after_eq = [](std::string_view t, size_t from,
                              std::string_view& digits, size_t& end) {
        for (size_t i = from; i < t.size(); ++i) {
            size_t d = std::string_view::npos;
            if (t[i] == '=')
                d = i + 1;
            else if (t[i] == '%' && i + 2 < t.size() &&
                     t.compare(i, 3, "%3D") == 0)
                d = i + 3;
            if (d == std::string_view::npos || d >= t.size() ||
                t[d] < '0' || t[d] > '9')
                continue;
            size_t k = d;
            while (k < t.size() && t[k] >= '0' && t[k] <= '9') ++k;
            digits = t.substr(d, k - d);
            end = k;
            return true;
        }
        return false;
    };
    size_t audio = s.find("audio");
    if (audio == std::string_view::npos) return false;
    size_t end = 0;
    if (!digits_after_eq(s, audio + 5, abr, end)) return false;
    vbr = std::nullopt;
    if (s.compare(end, 6, "-video") == 0) {
        std::string_view v;
        size_t vend = 0;
        if (digits_after_eq(s, end + 6, v, vend)) vbr = v;
    }
    return true;
}

}  // namespace

std::optional<double> parse_m3u8_vod_duration(
    const std::string& m3u8_doc, const std::optional<std::string>& video_id, WarnFn2 warn) {
    (void)video_id;
    (void)warn;
    if (m3u8_doc.find("#EXT-X-ENDLIST") == std::string::npos) return std::nullopt;
    double total = 0;
    for_each_line(m3u8_doc, [&](std::string_view line) {
        if (!starts_with_view(line, "#EXTINF:")) return true;
        std::string_view rest = line.substr(8);
        size_t comma = rest.find(',');
        std::string_view num = rest.substr(0, comma);
        // Python float() parses the whole token and int(inf/nan)
        // raises; fail closed instead of a prefix parse ("10abc"
        // -> 10) or a UB cast of a non-finite total.  from_chars
        // on the view first (no per-fragment copy, no locale);
        // anything it does not consume whole (leading space/'+',
        // trailing space) falls back to stod with the same
        // whole-token + finite checks.
#if defined(__cpp_lib_to_chars) && __cpp_lib_to_chars >= 201611L
        double value = 0;
        auto res = std::from_chars(num.data(), num.data() + num.size(),
                                   value);
        if (res.ec == std::errc() &&
            res.ptr == num.data() + num.size()) {
            if (std::isfinite(value)) total += value;
            return true;
        }
#endif
        try {
            std::string num_str(num);
            size_t used = 0;
            double v = std::stod(num_str, &used);
            while (used < num_str.size() &&
                   (num_str[used] == ' ' || num_str[used] == '\t' ||
                    num_str[used] == '\r'))
                ++used;
            if (used == num_str.size() && std::isfinite(v))
                total += v;
        } catch (...) {
            // Python would raise here; treat a bad duration as 0 for this line.
        }
        return true;
    });
    if (!std::isfinite(total) || total > 9.0e15 || total < -9.0e15)
        return std::nullopt;
    long long total_int = static_cast<long long>(total);
    return total_int == 0 ? std::nullopt : std::optional<double>(static_cast<double>(total_int));
}

std::pair<std::vector<Value>, Value> parse_m3u8_formats_and_subtitles(
    const std::string& m3u8_doc,
    const std::optional<std::string>& m3u8_url,
    const M3u8Opts& opts,
    const std::function<std::optional<long long>(const std::string&)>& split_count,
    WarnFn2 warn) {
    // Formats/tracks are charged before they are built: the
    // base/manifest URL is shared by every format, so each one
    // retains another copy of it (a long signed base URL with
    // thousands of STREAM-INF/MEDIA entries amplified the
    // playlist into gigabytes of format dicts, and the
    // discontinuity-index expansion copies the whole media
    // playlist URL -- a data URI of the document itself -- once
    // per index).
    ManifestBudgetPtr budget = manifest_budget_or_new(opts.budget);
    std::vector<Value> formats;
    Value subtitles = Value::object({});
    bool has_drm = HlsFD::has_drm(m3u8_doc);
    std::string base = m3u8_url.value_or("");

    auto format_url = [&](const std::string& url) {
        if (starts_with(url, "http://") || starts_with(url, "https://")) return url;
        auto joined = urljoin(base, url);
        return joined.value_or(url);
    };
    // _extract_m3u8_playlist_indices, as a count: the index
    // list itself is never materialised. Rebuilding a vector
    // of up to a format-budget of indices for every variant
    // (and then walking it, charging a format that a shared
    // 10 MiB NAME made unaffordable, 200000 times over) was
    // quadratic in the variant count -- 13 s on a 20 MiB
    // master. Callers iterate the count and stop at the
    // first format the budget refuses: every index of one
    // variant charges the same retained bytes, and the
    // budget only shrinks, so later indices cannot succeed
    // where an earlier one failed.
    struct IndexCount {
        long long count = 0;  // 0 = no formats for this entry
        bool null_index = true;  // the single index is None
    };
    auto playlist_indices = [&](const std::optional<std::string>& manifest_url,
                                const std::optional<std::string>& doc) {
        if (!opts.hls_split_discontinuity)
            return IndexCount{1, true};
        long long cap = budget->formats_left + 1;
        if (doc)
            return IndexCount{
                discontinuity_count(*doc, cap), false};
        if (manifest_url && split_count) {
            // Resolving indices fetches the variant playlist;
            // once no format can be charged that fetch is
            // pure waste. A variant whose retained bytes the
            // budget cannot afford is likewise not fetched:
            // the caller checks can_take_format first.
            if (budget->format_budget_spent())
                return IndexCount{0, false};
            auto count = split_count(*manifest_url);
            if (!count) return IndexCount{0, false};
            return IndexCount{*count > cap ? cap : *count,
                              false};
        }
        return IndexCount{1, true};
    };

    if (m3u8_doc.find("#EXT-X-TARGETDURATION") != std::string::npos) {
        // Media playlist: return as-is.
        std::string url;
        if (m3u8_url) {
            url = *m3u8_url;
        } else {
            std::vector<uint8_t> bytes(m3u8_doc.begin(), m3u8_doc.end());
            url = encode_data_uri(bytes, "application/x-mpegurl");
        }
        IndexCount indices =
            playlist_indices(std::nullopt, m3u8_doc);
        for (long long i = 0; i < indices.count; ++i) {
            std::optional<long long> idx =
                indices.null_index
                    ? std::nullopt
                    : std::optional<long long>(i);
            if (!budget->take_format(warn, (long long)url.size()))
                break;
            Value f = Value::object({
                {"format_id", Value(join_id({opts.m3u8_id, (idx && *idx != 0) ? std::optional<std::string>(std::to_string(*idx)) : std::nullopt}))},
                {"format_index", opt_ll(idx)},
                {"url", Value(url)},
                {"ext", opt_str(opts.ext)},
                {"protocol", Value(opts.entry_protocol)},
                {"preference", opt_num(opts.preference)},
                {"quality", opt_num(opts.quality)},
                {"has_drm", Value(has_drm)},
            });
            formats.push_back(std::move(f));
        }
        return {formats, subtitles};
    }

    // Hashed, not ordered: group ids can be long with a long
    // common prefix, and an ordered map pays that prefix on
    // every comparison of every lookup.  The retained key copy
    // is charged with the group entry below.
    std::unordered_map<std::string,
                       std::vector<std::map<std::string, std::string>>>
        groups;
    // Language -> index into subtitles' object entries, so
    // appending a subtitle track is not a linear scan over
    // every distinct (possibly long, common-prefix) language
    // key seen so far.  The key copy is charged with the
    // track's retained bytes below.
    std::unordered_map<std::string, size_t> subtitle_langs;
    std::map<std::string, std::string> last_stream_inf;

    auto extract_media = [&](std::string_view line) {
        // Python passes the whole line to parse_m3u8_attributes, whose
        // key pattern ([A-Z0-9-]+) skips the '#EXT-X-MEDIA:' prefix; the
        // C++ port's pattern would swallow it into the first key, so the
        // prefix is stripped here.
        auto media = parse_m3u8_attributes(std::string(line.substr(13)));
        // Borrow attribute values in place: copying them out
        // (NAME above all) before the budget charge duplicated
        // a possibly megabyte-long value per MEDIA line.
        auto get = [&](const char* k) -> const std::string* {
            auto it = media.find(k);
            return it == media.end() ? nullptr : &it->second;
        };
        const std::string* media_type = get("TYPE");
        const std::string* group_id = get("GROUP-ID");
        const std::string* name = get("NAME");
        // Python: if not (media_type and group_id and name): return
        if (!media_type || media_type->empty() || !group_id ||
            group_id->empty() || !name || name->empty())
            return;
        // Only the first entry of a group is ever read back
        // (stream name / audio URI); retaining every MEDIA line's
        // attribute map kept a second copy of the playlist.  The
        // retained first entry is charged for every attribute it
        // keeps: distinct GROUP-IDs each retaining a long NAME
        // used to accumulate gigabytes the format budget never
        // saw.  Past the budget the group is simply not retained
        // (stream-name lookup falls back to the group id).
        if (groups.find(*group_id) == groups.end()) {
            long long attr_bytes = (long long)group_id->size();
            for (const auto& [k, v] : media)
                attr_bytes += (long long)(k.size() + v.size()) + 64;
            if (budget->take_retained(warn, attr_bytes))
                groups[*group_id].push_back(media);
        }
        if (*media_type == "SUBTITLES") {
            const std::string* uri = get("URI");
            if (!uri || uri->empty()) return;  // Python: if not media.get('URI')
            const std::string* language = get("LANGUAGE");
            if (!budget->take_format(
                    warn, (long long)(uri->size() + base.size() +
                                      (language ? language->size() : 3) +
                                      64)))
                return;
            std::string url = format_url(*uri);
            auto ext = determine_ext(url);
            std::string ext_s = ext.value_or("");
            // determine_ext -> None upstream, not "".
            Value sub = Value::object(
                {{"url", Value(url)},
                 {"ext", ext ? Value(ext_s) : Value()}});
            if (ext_s == "m3u8") {
                sub.set("ext", Value("vtt"));
                sub.set("protocol", Value("m3u8_native"));
            }
            std::string lang =
                (language && !language->empty()) ? *language : "und";
            auto lit = subtitle_langs.find(lang);
            if (lit != subtitle_langs.end()) {
                subtitles.as_object()[lit->second]
                    .second.as_array()
                    .push_back(std::move(sub));
            } else {
                // Append directly: Value::set rescans the
                // object for the key, which is the quadratic
                // the index exists to avoid.
                subtitle_langs.emplace(
                    lang, subtitles.as_object().size());
                subtitles.as_object().emplace_back(
                    lang, Value::array({std::move(sub)}));
            }
        }
        if (*media_type != "VIDEO" && *media_type != "AUDIO") return;
        const std::string* media_url = get("URI");
        if (!media_url || media_url->empty()) return;  // Python: if media_url:
        // The format is charged in the index loop below, before
        // the format dict copies manifest_url.  NAME is retained
        // twice (format_id and format_note) and GROUP-ID twice
        // (format_id and _audio_group_id), so both are charged
        // twice, along with the language and m3u8_id copies.
        std::string manifest_url = format_url(*media_url);
        bool is_audio = *media_type == "AUDIO";
        const std::string* def = get("DEFAULT");
        const std::string* auto_sel = get("AUTOSELECT");
        const std::string* language = get("LANGUAGE");
        bool is_alternate = (def && *def == "NO") || (auto_sel && *auto_sel == "NO");
        long long retained =
            (long long)(manifest_url.size() + base.size() +
                        2 * name->size() + 2 * group_id->size() +
                        (language ? language->size() : 0) +
                        (opts.m3u8_id ? opts.m3u8_id->size() : 0));
        // Do not fetch the variant playlist to count its
        // discontinuities when this entry's format could not
        // be charged anyway (a shared long NAME).
        if (!budget->can_take_format(retained)) return;
        IndexCount indices =
            playlist_indices(manifest_url, std::nullopt);
        for (long long i = 0; i < indices.count; ++i) {
            std::optional<long long> idx =
                indices.null_index
                    ? std::nullopt
                    : std::optional<long long>(i);
            if (!budget->take_format(warn, retained)) break;
            Value f = Value::object({
                {"format_id", Value(join_id({opts.m3u8_id, *group_id, *name,
                                             (idx && *idx != 0) ? std::optional<std::string>(std::to_string(*idx)) : std::nullopt}))},
                {"format_note", Value(*name)},
                {"format_index", opt_ll(idx)},
                {"url", Value(manifest_url)},
                {"manifest_url", opt_str(m3u8_url)},
                {"language",
                 (language && !language->empty()) ? Value(*language)
                                                  : Value()},
                {"ext", opt_str(opts.ext)},
                {"protocol", Value(opts.entry_protocol)},
                {"preference", opt_num(opts.preference)},
                {"quality", opt_num(opts.quality)},
                {"has_drm", Value(has_drm)},
                {"vcodec", is_audio ? Value("none") : Value()},
                {"source_preference", (is_audio && is_alternate) ? Value(-2.0) : Value()},
                {"_audio_group_id", (is_audio && !is_alternate) ? Value(*group_id) : Value()},
            });
            formats.push_back(std::move(f));
        }
    };

    // The stream name a format_id will retain, borrowed in
    // place so its length can be charged before it is copied:
    // a megabyte-long NAME (on the STREAM-INF line, or on the
    // VIDEO group it references) copied into every variant's
    // format_id was previously charged nothing at all.
    auto stream_name_ptr = [&]() -> const std::string* {
        // Python truthiness: an empty NAME falls through to the
        // VIDEO rendition group, an empty VIDEO id is no group,
        // and an empty rendition NAME falls back to the group id.
        auto it = last_stream_inf.find("NAME");
        if (it != last_stream_inf.end() && !it->second.empty())
            return &it->second;
        auto vg = last_stream_inf.find("VIDEO");
        if (vg == last_stream_inf.end() || vg->second.empty())
            return nullptr;
        auto git = groups.find(vg->second);
        if (git == groups.end() || git->second.empty()) return &vg->second;
        auto name_it = git->second[0].find("NAME");
        if (name_it != git->second[0].end() && !name_it->second.empty())
            return &name_it->second;
        return &vg->second;
    };

    for_each_line(m3u8_doc, [&](std::string_view line) {
        if (starts_with_view(line, "#EXT-X-MEDIA:"))
            extract_media(line);
        return true;
    });
    for_each_line(m3u8_doc, [&](std::string_view line) {
        // Once no format can be charged, every remaining variant
        // is skipped by the can_take_format gate below without a
        // warning or any other side effect -- but only after its
        // STREAM-INF attributes were parsed and its URL joined.
        // Stop the scan instead: a master with tens of thousands
        // of variants past the format cap cost a full attribute
        // parse + urljoin per dead variant.
        if (budget->format_budget_spent()) return false;
        if (starts_with_view(line, "#EXT-X-STREAM-INF:")) {
            last_stream_inf = parse_m3u8_attributes(std::string(line.substr(18)));
        } else if (!line.empty() && line[0] == '#' ) {
            return true;
        } else if (line.find_first_not_of(" \t\r") == std::string_view::npos) {
            return true;
        } else {
            size_t s = line.find_first_not_of(" \t\r");
            size_t e = line.find_last_not_of(" \t\r");
            std::string stream_line(line.substr(s, e - s + 1));
            // Borrow attribute values in place instead of copying
            // each one out per variant.
            auto get_inf = [&](const char* k) -> const std::string* {
                auto it = last_stream_inf.find(k);
                return it == last_stream_inf.end() ? nullptr : &it->second;
            };
            auto bw = get_inf("AVERAGE-BANDWIDTH");
            if (!bw || bw->empty()) bw = get_inf("BANDWIDTH");
            // A bandwidth is a short number; do not copy an
            // absurdly long value into the parser per variant.
            auto tbr_v = (bw && bw->size() <= 64)
                             ? float_or_none(Value(*bw), 1000)
                             : std::optional<double>();
            // BANDWIDTH=inf/nan: upstream crashes formatting the
            // format_id; fail closed to no tbr instead of storing
            // a non-finite number (invalid JSON downstream).
            if (tbr_v && !std::isfinite(*tbr_v)) tbr_v = std::nullopt;
            std::string manifest_url = format_url(stream_line);
            // Charge every attribute value the format may retain
            // a copy of (NAME in format_id, CODECS split into
            // codec fields, AUDIO group id, language, ...): the
            // sum of the STREAM-INF values is an upper bound on
            // those copies.  A group NAME reached through VIDEO=
            // is not in this line's attributes, so add it too.
            long long attr_bytes = 0;
            for (const auto& [k, v] : last_stream_inf)
                attr_bytes += (long long)v.size();
            const std::string* stream_name =
                opts.live ? nullptr : stream_name_ptr();
            long long group_name_bytes = 0;
            auto name_attr = last_stream_inf.find("NAME");
            if (stream_name &&
                (name_attr == last_stream_inf.end() ||
                 name_attr->second.empty()) &&
                last_stream_inf.count("VIDEO") &&
                stream_name != &last_stream_inf["VIDEO"])
                group_name_bytes = (long long)stream_name->size();
            long long retained =
                (long long)(manifest_url.size() + base.size()) +
                attr_bytes + group_name_bytes +
                (opts.m3u8_id ? (long long)opts.m3u8_id->size() : 0) +
                256;
            // As in extract_media: no variant fetch for a
            // format the budget cannot afford.
            if (!budget->can_take_format(retained)) {
                last_stream_inf.clear();
                return true;
            }
            IndexCount indices =
                playlist_indices(manifest_url, std::nullopt);
            for (long long i = 0; i < indices.count; ++i) {
                std::optional<long long> idx =
                    indices.null_index
                        ? std::nullopt
                        : std::optional<long long>(i);
                if (!budget->take_format(warn, retained)) break;
                std::vector<std::optional<std::string>> fid_parts = {
                    opts.m3u8_id, std::nullopt,
                    (idx && *idx != 0) ? std::optional<std::string>(std::to_string(*idx)) : std::nullopt};
                if (!opts.live) {
                    if (stream_name) {
                        fid_parts[1] = *stream_name;
                    } else {
                        // Python: '%d' % (tbr or len(formats)) --
                        // tbr == 0 is falsy, and a huge tbr must
                        // not overflow the cast.
                        long long fallback =
                            (tbr_v && *tbr_v != 0 &&
                             std::fabs(*tbr_v) <= 9.0e15)
                                ? static_cast<long long>(*tbr_v)
                                : static_cast<long long>(formats.size());
                        fid_parts[1] = std::to_string(fallback);
                    }
                }
                Value f = Value::object({
                    {"format_id", Value(join_id(fid_parts))},
                    {"format_index", opt_ll(idx)},
                    {"url", Value(manifest_url)},
                    {"manifest_url", opt_str(m3u8_url)},
                    {"tbr", opt_num(tbr_v)},
                    {"ext", opt_str(opts.ext)},
                    {"fps", [&]() -> Value {
                         auto v = get_inf("FRAME-RATE");
                         if (!v) return Value();
                         auto d = float_or_none(Value(*v));
                         return (d && std::isfinite(*d)) ? Value(*d)
                                                         : Value();
                     }()},
                    {"protocol", Value(opts.entry_protocol)},
                    {"preference", opt_num(opts.preference)},
                    {"quality", opt_num(opts.quality)},
                    {"has_drm", Value(has_drm)},
                });
                auto yt_id = get_inf("YT-EXT-AUDIO-CONTENT-ID");
                if (yt_id && !yt_id->empty()) {
                    size_t dot = yt_id->find('.');
                    f.set("language", Value(dot == std::string::npos ? *yt_id : yt_id->substr(0, dot)));
                }
                if (const std::string* resolution =
                        get_inf("RESOLUTION")) {
                    std::string_view width, height;
                    if (scan_resolution(*resolution, width, height)) {
                        // Saturate instead of std::stoll, which
                        // threw out_of_range on a >19-digit
                        // RESOLUTION (Python int is unbounded;
                        // the cap is a documented divergence).
                        auto saturating =
                            [](std::string_view digits) {
                                double v = 0;
                                for (char c : digits) {
                                    v = v * 10 + (c - '0');
                                    if (v >= 1.0e15) return 1.0e15;
                                }
                                return v;
                            };
                        f.set("width", Value(saturating(width)));
                        f.set("height", Value(saturating(height)));
                    }
                }
                {
                    std::string_view abr_s;
                    std::optional<std::string_view> vbr_s;
                    if (scan_usp_bitrates(
                            f.find("url")->as_string(), abr_s,
                            vbr_s)) {
                        auto abr = float_or_none(
                            Value(std::string(abr_s)), 1000);
                        if (abr && !std::isfinite(*abr))
                            abr = std::nullopt;
                        std::optional<double> vbr;
                        if (vbr_s)
                            vbr = float_or_none(
                                Value(std::string(*vbr_s)), 1000);
                        if (vbr && !std::isfinite(*vbr))
                            vbr = std::nullopt;
                        f.set("vbr", opt_num(vbr));
                        f.set("abr", opt_num(abr));
                    }
                }
                const std::string* codecs_s = get_inf("CODECS");
                auto codecs = parse_codecs(codecs_s ? *codecs_s : "");
                if (codecs.present) {
                    // Upstream parse_codecs fills the missing
                    // side with 'none' (audio-only CODECS must
                    // yield vcodec='none' so ext becomes m4a and
                    // the AUDIO-group logic below does not claim
                    // it) and always carries dynamic_range; the
                    // two-unknown fallback carries neither fill
                    // nor dynamic_range.
                    f.set("vcodec",
                          Value(codecs.vcodec.value_or("none")));
                    f.set("acodec",
                          Value(codecs.acodec.value_or("none")));
                    if (codecs.scodec) f.set("scodec", Value(*codecs.scodec));
                    if (!codecs.two_unknown)
                        f.set("dynamic_range",
                              codecs.dynamic_range
                                  ? Value(*codecs.dynamic_range)
                                  : Value());
                }
                auto audio_group_id = get_inf("AUDIO");
                const Value* vcodec_v = f.find("vcodec");
                std::string vcodec_s = (vcodec_v && vcodec_v->is_string()) ? vcodec_v->as_string() : "";
                if (audio_group_id && !audio_group_id->empty() &&
                    codecs.present && vcodec_s != "none") {
                    f.set("_audio_group_id", Value(*audio_group_id));
                    auto git = groups.find(*audio_group_id);
                    if (git != groups.end() && !git->second.empty()) {
                        auto uri_it = git->second[0].find("URI");
                        if (uri_it != git->second[0].end()) f.set("acodec", Value("none"));
                    }
                }
                if (!f.find("ext") || f.find("ext")->is_null()) {
                    f.set("ext", Value(vcodec_s == "none" ? "m4a" : "mp4"));
                }
                auto progressive_uri = get_inf("PROGRESSIVE-URI");
                formats.push_back(std::move(f));
                if (progressive_uri && !progressive_uri->empty() &&
                    budget->take_format(
                        warn, manifest_retained_estimate(formats.back()) +
                                  (long long)progressive_uri->size())) {
                    Value http_f = formats.back().deep_copy();
                    http_f.erase("manifest_url");
                    std::string fid = formats.back().get_string("format_id");
                    // Python str.replace replaces every occurrence.
                    for (size_t hls_pos = fid.find("hls-");
                         hls_pos != std::string::npos;
                         hls_pos = fid.find("hls-", hls_pos + 5))
                        fid.replace(hls_pos, 4, "http-");
                    http_f.set("format_id", Value(fid));
                    http_f.set("protocol", Value("http"));
                    http_f.set("url", Value(*progressive_uri));
                    formats.push_back(std::move(http_f));
                }
            }
            last_stream_inf.clear();
        }
        return true;
    });

    // Audio-only formats that only carry a GROUP-ID get a source_preference
    // from the quality of the video formats grouped with them.
    {
        std::vector<const Value*> video_with_group;
        for (const auto& fmt : formats) {
            const Value* vc = fmt.find("vcodec");
            const Value* ag = fmt.find("_audio_group_id");
            if (vc && vc->is_string() && vc->as_string() != "none" && ag && ag->is_string()) {
                video_with_group.push_back(&fmt);
            }
        }
        std::stable_sort(video_with_group.begin(), video_with_group.end(),
                  [](const Value* a, const Value* b) {
                      double ta = a->get_number("tbr", 0), tb = b->get_number("tbr", 0);
                      if (ta != tb) return ta < tb;
                      return a->get_number("width", 0) < b->get_number("width", 0);
                  });
        // First-seen order, hashed: a linear dedup scan (and a
        // linear rank lookup per audio format below) over
        // distinct group ids is quadratic in the group count,
        // times the common-prefix length of the ids.
        std::vector<std::string> audio_groups_by_quality;
        std::unordered_map<std::string, size_t> audio_group_rank;
        for (const Value* fmt : video_with_group) {
            std::string g = fmt->get_string("_audio_group_id");
            if (audio_group_rank.emplace(
                    g, audio_groups_by_quality.size()).second)
                audio_groups_by_quality.push_back(std::move(g));
        }
        std::map<std::string, std::string> audio_quality_map;
        if (audio_groups_by_quality.size() > 1) {
            audio_quality_map[audio_groups_by_quality.front()] = "low";
            audio_quality_map[audio_groups_by_quality.back()] = "high";
        }
        for (auto& fmt : formats) {
            const Value* ag = fmt.find("_audio_group_id");
            std::string gid = (ag && ag->is_string()) ? ag->as_string() : "";
            fmt.erase("_audio_group_id");
            if (audio_quality_map.empty() || gid.empty()) continue;
            const Value* vc = fmt.find("vcodec");
            if (!vc || !vc->is_string() || vc->as_string() != "none") continue;
            auto rank_it = audio_group_rank.find(gid);
            fmt.set("source_preference",
                    Value(static_cast<double>(
                        rank_it == audio_group_rank.end()
                            ? -1
                            : static_cast<long long>(rank_it->second))));
            std::string note = fmt.get_string("format_note");
            std::string q = audio_quality_map.count(gid) ? audio_quality_map[gid] : "";
            fmt.set("format_note", Value(join_nonempty(
                {note.empty() ? std::nullopt : std::optional<std::string>(note),
                 q.empty() ? std::nullopt : std::optional<std::string>(q)}, ", ")));
        }
    }

    return {formats, subtitles};
}

std::pair<std::vector<Value>, Value> extract_m3u8_formats_and_subtitles(
    const WebpageFetcher& fetch, const std::string& m3u8_url,
    const std::optional<std::string>& video_id, const M3u8Opts& opts,
    const std::optional<std::string>& errnote, const std::optional<std::string>& data,
    const std::map<std::string, std::string>& headers,
    const std::map<std::string, std::string>& query, WarnFn2 warn) {
    if (m3u8_url.empty()) {
        if (errnote && *errnote == "false") return {{}, Value::object({})};
        std::string msg = errnote.value_or("Failed to obtain m3u8 URL");
        if (opts.fatal) throw ExtractorError(msg, false, "", video_id);
        warn_or_drop(warn, msg);
        return {{}, Value::object({})};
    }
    // One budget for the master fetch, the parse and the
    // variant fetches below. The master document itself is
    // charged a hop and its bytes like every other manifest
    // fetch: a caller looping over playlist URLs otherwise
    // downloaded each master uncharged, and the hop pool
    // only ever saw the variant fetches.
    ManifestBudgetPtr budget = manifest_budget_or_new(opts.budget);
    // A shared budget that can no longer charge any format
    // or track makes the fetch pure waste.
    if ((opts.budget || ambient_manifest_budget()) &&
        budget->format_budget_spent())
        return {{}, Value::object({})};
    auto response = request_webpage_budgeted(
        fetch, m3u8_url, video_id,
        errnote.value_or("Failed to download m3u8 information"),
        opts.fatal, data, headers, query, budget, warn,
        ManifestKind::Hls);
    if (!response) return {{}, Value::object({})};
    if (response->content.size() < 7 || response->content.compare(0, 7, "#EXTM3U") != 0) {
        std::string msg = "Response data has no m3u header";
        if (opts.fatal) throw ExtractorError(msg, false, "", video_id);
        warn_or_drop(warn, msg);
        return {{}, Value::object({})};
    }
    std::string final_url = response->final_url.empty() ? m3u8_url : response->final_url;
    M3u8Opts parse_opts = opts;
    parse_opts.budget = budget;
    std::function<std::optional<long long>(const std::string&)> split_count;
    if (opts.hls_split_discontinuity) {
        // Discontinuity count per variant URL, fetched once:
        // variants routinely share one media playlist (and a
        // hostile master can repeat one URL hundreds of
        // times), and each repeat used to re-download the
        // whole playlist -- 200 variants over one 5.6 MB
        // playlist was 201 fetches and 1.1 GB, none of it
        // charged.  Keyed by URL hash like the DASH stream
        // numbers, so retaining the cache does not retain a
        // copy of every (possibly long) variant URL; a failed
        // fetch is cached too, so it is not retried per
        // variant.  A hop refusal is NOT cached: the pool
        // only shrinks, so re-checking is O(1), while caching
        // a refusal per distinct URL retained an entry for
        // every variant past the pool (500k variants kept
        // ~100 MiB of refusal cache).  Distinct URLs are
        // bounded by the budget's hop count and byte pool,
        // charged in request_webpage_budgeted.
        struct UrlHash {
            uint64_t a = 0, b = 0;
            bool operator==(const UrlHash& o) const {
                return a == o.a && b == o.b;
            }
        };
        struct UrlHashHasher {
            size_t operator()(const UrlHash& h) const {
                return static_cast<size_t>(h.a ^ (h.b << 1));
            }
        };
        auto url_hash = [](const std::string& url) {
            UrlHash h{1469598103934665603ULL,
                      1099511628211ULL ^ 0x9e3779b97f4a7c15ULL};
            for (unsigned char c : url) {
                h.a = (h.a ^ c) * 1099511628211ULL;
                h.b = (h.b ^ (c + 0x9e3779b97f4a7c15ULL +
                              (h.b << 6) + (h.b >> 2))) *
                      14029467366897019727ULL;
            }
            h.a ^= url.size() + 0x9e3779b97f4a7c15ULL;
            h.b ^= url.size() * 0xbf58476d1ce4e5b9ULL;
            return h;
        };
        auto cache = std::make_shared<
            std::unordered_map<UrlHash, std::optional<long long>,
                               UrlHashHasher>>();
        split_count = [&, cache](const std::string& manifest_url)
            -> std::optional<long long> {
            UrlHash key = url_hash(manifest_url);
            auto it = cache->find(key);
            if (it != cache->end()) return it->second;
            // No hop left: refuse without caching (see above).
            // take_hop in the budgeted fetch would refuse too,
            // but it cannot tell the caller apart from a fetch
            // failure, which is cached.
            if (budget->hops_left <= 0 ||
                budget->hop_bytes_left <= 0) {
                budget->take_hop(warn);  // emit the one warning
                return std::nullopt;
            }
            // The master-scoped headers/data/query must not be
            // resent to a variant playlist on another origin
            // (playlist URLs are attacker-controllable): strip
            // sensitive headers cross-origin and drop the POST
            // body / query (token carriers) unless the variant
            // is same-origin with the master URL.
            UrlAuthority master_auth = parse_url_authority(m3u8_url);
            UrlAuthority variant_auth = parse_url_authority(manifest_url);
            bool same_origin = master_auth.valid && variant_auth.valid &&
                               master_auth.scheme == variant_auth.scheme &&
                               master_auth.host == variant_auth.host &&
                               master_auth.port == variant_auth.port;
            auto doc = request_webpage_budgeted(
                fetch, manifest_url, video_id, std::nullopt,
                opts.fatal, same_origin ? data : std::nullopt,
                strip_sensitive_headers_cross_origin(headers, m3u8_url,
                                                     manifest_url),
                same_origin ? query
                            : std::map<std::string, std::string>{},
                budget, warn, ManifestKind::Hls);
            if (!doc) {
                cache->emplace(key, std::nullopt);
                return std::nullopt;
            }
            long long count = discontinuity_count(
                doc->content, ManifestBudget::kMaxFormats + 1);
            cache->emplace(key, count);
            return count;
        };
    }
    return parse_m3u8_formats_and_subtitles(response->content, final_url, parse_opts, split_count, warn);
}

std::vector<Value> extract_m3u8_formats(
    const WebpageFetcher& fetch, const std::string& m3u8_url,
    const std::optional<std::string>& video_id, const M3u8Opts& opts,
    const std::optional<std::string>& errnote, const std::optional<std::string>& data,
    const std::map<std::string, std::string>& headers,
    const std::map<std::string, std::string>& query, WarnFn2 warn) {
    auto [fmts, subs] = extract_m3u8_formats_and_subtitles(
        fetch, m3u8_url, video_id, opts, errnote, data, headers, query, warn);
    if (!subs.is_null() && subs.is_object() && !subs.as_object().empty()) {
        warn_or_drop(warn, "Ignoring subtitles in HLS playlist");
    }
    return fmts;
}

}  // namespace ytdlp
