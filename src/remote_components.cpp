// remote_components.cpp -- see remote_components.hpp.
#include "remote_components.hpp"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <set>
#include <utility>

#include <openssl/evp.h>

#include "cache.hpp"
#include "infodict.hpp"

namespace ytdlp {
namespace {

constexpr const char* kCacheSection = "challenge-solver";
// Upstream has no size cap; the real scripts are well under
// 1 MiB.  Refuse absurd bodies before hashing/caching them.
constexpr size_t kMaxScriptBytes = 16u << 20;

std::string strip(const std::string& s) {
    size_t b = 0, e = s.size();
    while (b < e && std::isspace(static_cast<unsigned char>(s[b]))) ++b;
    while (e > b && std::isspace(static_cast<unsigned char>(s[e - 1]))) --e;
    return s.substr(b, e - b);
}

bool contains(const std::vector<std::string>& v, const std::string& x) {
    return std::find(v.begin(), v.end(), x) != v.end();
}

const char* type_name(EjsScriptType type) {
    return type == EjsScriptType::Lib ? "lib" : "core";
}

const std::string& pinned_hash(const EjsPins& pins, EjsScriptType type) {
    return type == EjsScriptType::Lib ? pins.lib_min_sha3_512
                                      : pins.core_min_sha3_512;
}

// Upstream version_tuple(v, lenient=True)[:2] comparison: the
// first two dot-separated numeric components.  Non-numeric or
// missing components never match (upstream would raise / compare
// unequal; either way the script is not used).
std::optional<std::pair<long long, long long>> version_major_minor(
    const std::string& v) {
    long long parts[2] = {0, 0};
    size_t pos = 0;
    for (int i = 0; i < 2; ++i) {
        size_t end = v.find('.', pos);
        std::string part = v.substr(
            pos, end == std::string::npos ? std::string::npos : end - pos);
        if (part.empty() ||
            !std::all_of(part.begin(), part.end(), [](char c) {
                return std::isdigit(static_cast<unsigned char>(c)) != 0;
            }))
            return std::nullopt;
        try {
            parts[i] = std::stoll(part);
        } catch (...) {
            return std::nullopt;
        }
        if (end == std::string::npos) {
            if (i == 0) return std::nullopt;  // no minor component
            break;
        }
        pos = end + 1;
    }
    return std::pair{parts[0], parts[1]};
}

bool version_supported(const std::string& version, const EjsPins& pins) {
    auto got = version_major_minor(version);
    auto want = version_major_minor(pins.version);
    return got && want && *got == *want;
}

bool hash_matches(const std::string& code, EjsScriptType type,
                  const EjsPins& pins) {
    return sha3_512_hex(code) == pinned_hash(pins, type);
}

void evict_cache(Cache* cache, EjsScriptType type) {
    if (!cache) return;
    try {
        std::error_code ec;
        std::filesystem::remove(
            cache->cache_filename(kCacheSection, type_name(type)), ec);
    } catch (...) {
        // Best effort: a stale entry is re-verified (and rejected)
        // on every load, so failing to evict is not a safety issue.
    }
}

}  // namespace

const std::vector<std::string>& supported_remote_components() {
    // yt_dlp/__init__.py registration order.
    static const std::vector<std::string> kSupported = {"ejs:github",
                                                        "ejs:npm"};
    return kSupported;
}

CleanedRemoteComponents clean_remote_components(
    const std::vector<std::string>& requested) {
    CleanedRemoteComponents out;
    std::vector<std::string> unsupported;
    for (const std::string& raw : requested) {
        std::string value = strip(raw);
        if (value.empty()) continue;
        if (contains(supported_remote_components(), value)) {
            if (!contains(out.kept, value)) out.kept.push_back(value);
        } else if (!contains(unsupported, value)) {
            unsupported.push_back(value);
        }
    }
    if (!unsupported.empty()) {
        // YoutubeDL._clean_remote_components warning text.
        out.warning = "Ignoring unsupported remote component(s): ";
        for (size_t i = 0; i < unsupported.size(); ++i) {
            if (i) out.warning += ", ";
            out.warning += unsupported[i];
        }
        out.warning += ". Supported remote components: ";
        const auto& supported = supported_remote_components();
        for (size_t i = 0; i < supported.size(); ++i) {
            if (i) out.warning += ", ";
            out.warning += supported[i];
        }
        out.warning += ".";
    }
    return out;
}

std::string remote_components_unsupported_error(
    const std::vector<std::string>& kept) {
    if (contains(kept, "ejs:npm"))
        return "--remote-components ejs:npm is not supported: the "
               "challenge solver runs sandboxed without network or "
               "npm access in this build, and the npm packages it "
               "would fetch have no pinned integrity hashes to "
               "verify against (use ejs:github, whose scripts are "
               "verified against pinned SHA3-512 hashes)";
    return "";
}

EjsPins ejs_default_pins() {
    // Upstream jsc/_builtin/vendor/_info.py (yt-dlp 2026.12.12).
    return EjsPins{
        "0.9.0",
        "598d95a352b2dbdd2717ae55345ecb3518a1477dcec6793146871981c499bafe"
        "2febc192374db02084c9be17b6f79be63d77ce5bf891ea05a621b7f4c8a7fbbb",
        "cd871f794977551e678f0a4ab4be2200210ebdc6a577778c66ffc93b890ed95"
        "ace74f4c861d308e8624fd53330bb658ef2a593b2c84a636bab2bfa945ceb9ac2",
    };
}

std::string sha3_512_hex(const std::string& data) {
    unsigned char digest[EVP_MAX_MD_SIZE];
    unsigned int len = 0;
    if (EVP_Digest(data.data(), data.size(), digest, &len,
                   EVP_sha3_512(), nullptr) != 1)
        return "";
    static constexpr char kHex[] = "0123456789abcdef";
    std::string out;
    out.reserve(len * 2);
    for (unsigned int i = 0; i < len; ++i) {
        out += kHex[digest[i] >> 4];
        out += kHex[digest[i] & 0xf];
    }
    return out;
}

std::string ejs_github_url(EjsScriptType type,
                           const std::string& version) {
    return "https://github.com/yt-dlp/ejs/releases/download/" + version +
           "/yt.solver." + type_name(type) + ".min.js";
}

EjsScriptResult load_ejs_script(EjsScriptType type,
                                const std::vector<std::string>& allowed,
                                const RemoteComponentFetcher& fetch,
                                Cache* cache, const EjsPins& pins) {
    EjsScriptResult result;
    const std::string name = type_name(type);

    // Cache source (upstream _cached_source, verified in
    // _get_script).  A cached copy is usable without the
    // ejs:github allowance: the allowance gates fetching, and
    // upstream likewise consults the cache before the web source.
    if (cache) {
        try {
            if (auto data = cache->load(kCacheSection, name)) {
                Value entry = parse_json(*data);
                std::string version = entry.get_string("version");
                std::string variant = entry.get_string("variant");
                std::string code = entry.get_string("code");
                if (variant == "minified" && !code.empty() &&
                    code.size() <= kMaxScriptBytes &&
                    version_supported(version, pins) &&
                    hash_matches(code, type, pins)) {
                    result.code = std::move(code);
                    result.source = "cache";
                    return result;
                }
                // Outdated or unverifiable: evict, never execute.
                evict_cache(cache, type);
            }
        } catch (...) {
            evict_cache(cache, type);
        }
    }

    // Web source (upstream _web_release_source): gated on the
    // explicit allowance, checked before any network access.
    if (!contains(allowed, "ejs:github")) {
        result.skipped = true;
        result.error = "remote component ejs:github is not allowed "
                       "(pass --remote-components ejs:github to "
                       "allow fetching the challenge solver " +
                       name + " script)";
        return result;
    }
    const std::string url = ejs_github_url(type, pins.version);
    std::optional<std::string> body;
    if (fetch) {
        try {
            body = fetch(url);
        } catch (...) {
            body = std::nullopt;
        }
    }
    if (!body || body->empty()) {
        result.error = "failed to download challenge solver " + name +
                       " script from " + url;
        return result;
    }
    if (body->size() > kMaxScriptBytes) {
        result.error = "challenge solver " + name +
                       " script from " + url + " is too large (" +
                       std::to_string(body->size()) + " bytes)";
        return result;
    }
    // Verify before caching or returning: upstream caches first
    // and evicts on mismatch in _get_script, which has the same
    // net effect (the script is never executed); not caching an
    // unverified body at all is strictly safer.
    if (!hash_matches(*body, type, pins)) {
        result.error = "hash mismatch on challenge solver " + name +
                       " script downloaded from " + url +
                       " (sha3-512 " + sha3_512_hex(*body) +
                       "); refusing to use it";
        return result;
    }
    if (cache) {
        try {
            Value entry = Value::object({});
            entry.set("version", Value(pins.version));
            entry.set("variant", Value("minified"));
            entry.set("code", Value(*body));
            cache->store(kCacheSection, name, entry.dump());
        } catch (...) {
            // Cache is best-effort; the verified script still runs.
        }
    }
    result.code = std::move(*body);
    result.source = "web";
    return result;
}

std::string build_ejs_stdin(
    const std::string& lib_code, const std::string& core_code,
    const std::string& player_js,
    const std::vector<std::string>& sig_challenges,
    const std::vector<std::string>& n_challenges) {
    Value::Array requests;
    auto add_request = [&requests](const char* type,
                                   const std::vector<std::string>& ch) {
        if (ch.empty()) return;
        Value::Array arr;
        for (const std::string& c : ch) arr.push_back(Value(c));
        Value req = Value::object({});
        req.set("type", Value(type));
        req.set("challenges", Value(std::move(arr)));
        requests.push_back(std::move(req));
    };
    add_request("sig", sig_challenges);
    add_request("n", n_challenges);
    Value data = Value::object({});
    data.set("type", Value("player"));
    data.set("player", Value(player_js));
    data.set("requests", Value(std::move(requests)));
    data.set("output_preprocessed", Value(true));
    // Upstream _construct_stdin, verbatim shape.
    return lib_code +
           "\nfunction require(name) {\n"
           "  const result = (lib?.lib ?? lib)[name];\n"
           "  if (!result) {\n"
           "    throw `Missing library: ${name}`;\n"
           "  }\n"
           "  return result;\n"
           "}\n"
           "if (typeof structuredClone !== \"function\") {\n"
           "  function structuredClone(x) { return "
           "JSON.parse(JSON.stringify(x)); }\n"
           "}\n" +
           core_code +
           "\nconsole.log(JSON.stringify(jsc.default(" + data.dump() +
           ")));\n";
}

EjsSolveOutput parse_ejs_stdout(
    const std::string& stdout_text,
    const std::vector<std::string>& sig_challenges,
    const std::vector<std::string>& n_challenges) {
    EjsSolveOutput out;
    Value parsed;
    try {
        parsed = parse_json(stdout_text);
    } catch (...) {
        out.error = "challenge solver returned invalid JSON";
        return out;
    }
    if (!parsed.is_object()) {
        out.error = "challenge solver returned a non-object result";
        return out;
    }
    if (parsed.get_string("type") == "error") {
        out.error = parsed.get_string("error", "challenge solver error");
        return out;
    }
    const Value* responses = parsed.find("responses");
    if (!responses || !responses->is_array()) {
        out.error = "challenge solver result has no responses";
        return out;
    }
    // Responses align with the requests build_ejs_stdin sent:
    // sig (when non-empty) first, then n.
    struct Slot {
        const std::vector<std::string>* challenges;
        std::map<std::string, std::string>* dest;
    };
    std::vector<Slot> slots;
    if (!sig_challenges.empty()) slots.push_back({&sig_challenges, &out.sig});
    if (!n_challenges.empty()) slots.push_back({&n_challenges, &out.n});
    const Value::Array& arr = responses->as_array();
    for (size_t i = 0; i < slots.size() && i < arr.size(); ++i) {
        const Value& resp = arr[i];
        if (!resp.is_object() || resp.get_string("type") == "error")
            continue;  // upstream: error response for this request
        const Value* data = resp.find("data");
        if (!data || !data->is_object()) continue;
        for (const std::string& challenge : *slots[i].challenges) {
            const Value* v = data->find(challenge);
            if (v && v->is_string() && !v->as_string().empty())
                (*slots[i].dest)[challenge] = v->as_string();
        }
    }
    return out;
}

}  // namespace ytdlp
