// Site extractors, group 35: NHK / CBS News / NetEase Music.
// See extractors_group35.hpp for the list and the excluded secret.
#include "extractors_group35.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <map>
#include <regex>
#include <set>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#include <openssl/evp.h>

#include "aes.hpp"      // aes_ecb_encrypt / pkcs7_padding (netease eapi)
#include "cookies.hpp"  // base64_decode_bytes
#include "extractor_common.hpp"
#include "extractor_manifests.hpp"
#include "extractor_net.hpp"
#include "traversal.hpp"
#include "utils_date.hpp"
#include "utils_errors.hpp"
#include "utils_html.hpp"
#include "utils_misc.hpp"
#include "utils_parse.hpp"
#include "utils_str.hpp"
#include "utils_url.hpp"
#include "xml_mini.hpp"

namespace ytdlp {
namespace {

// Non-fatal search returning the matched string, or nullopt.
std::optional<std::string> rx_opt(ExtractContext& ctx, const std::vector<std::string>& pats,
                                  const std::string& text, const std::string& name) {
    SearchOpts o;
    o.fatal = false;
    o.warn = ctx.warn;
    auto v = ctx.search(pats, text, name, o);
    if (v && v->is_string()) return v->as_string();
    auto g0 = search_regex_group(pats, text, name, 0, o);
    if (!g0 || !g0->is_string()) return std::nullopt;
    return g0->as_string();
}
std::optional<std::string> html_rx_opt(ExtractContext& ctx, const std::vector<std::string>& pats,
                                       const std::string& text, const std::string& name) {
    SearchOpts o;
    o.fatal = false;
    o.warn = ctx.warn;
    auto v = html_search_regex(pats, text, name, o);
    if (v && v->is_string()) {
        auto c = clean_html(v->as_string());
        return c ? c : v->as_string();
    }
    auto g0 = search_regex_group(pats, text, name, 0, o);
    if (!g0 || !g0->is_string()) return std::nullopt;
    auto c = clean_html(g0->as_string());
    return c ? c : g0->as_string();
}
Value str_or_null(const std::optional<std::string>& s) {
    return s ? Value(*s) : Value();
}
Value ll_or_null(const std::optional<long long>& v) {
    return v ? Value(static_cast<double>(*v)) : Value();
}
const Value* jget(const Value& v, const std::string& key) {
    if (!v.is_object()) return nullptr;
    return v.find(key);
}
std::optional<std::string> jstr(const Value& v, const std::string& key) {
    const Value* f = jget(v, key);
    if (f && f->is_string()) return f->as_string();
    return std::nullopt;
}
std::optional<std::string> jstr_or_num(const Value& v, const std::string& key) {
    const Value* f = jget(v, key);
    if (!f) return std::nullopt;
    return str_or_none(*f);
}
bool starts_with(const std::string& s, const std::string& prefix) {
    return s.rfind(prefix, 0) == 0;
}
bool contains(const std::string& s, const std::string& sub) {
    return s.find(sub) != std::string::npos;
}
std::vector<std::string> split_char(const std::string& s, char sep) {
    std::vector<std::string> out;
    size_t pos = 0;
    while (pos <= s.size()) {
        size_t comma = s.find(sep, pos);
        out.push_back(comma == std::string::npos ? s.substr(pos)
                                                  : s.substr(pos, comma - pos));
        if (comma == std::string::npos) break;
        pos = comma + 1;
    }
    return out;
}
std::string trim_ws(const std::string& s) {
    size_t a = s.find_first_not_of(" \t\r\n");
    if (a == std::string::npos) return "";
    size_t b = s.find_last_not_of(" \t\r\n");
    return s.substr(a, b - a + 1);
}
std::string join_strings(const std::vector<std::string>& parts, const std::string& delim) {
    std::string out;
    for (size_t i = 0; i < parts.size(); ++i) {
        if (i) out += delim;
        out += parts[i];
    }
    return out;
}
// traverse_obj(..., {str}) on a list of dicts: subkey strings, in order.
std::vector<std::string> str_list(const Value* arr, const std::string& subkey = "") {
    std::vector<std::string> out;
    if (!arr || !arr->is_array()) return out;
    for (const auto& e : arr->as_array()) {
        if (subkey.empty()) {
            if (e.is_string()) out.push_back(e.as_string());
        } else if (e.is_object()) {
            if (auto s = jstr(e, subkey)) out.push_back(*s);
        }
    }
    return out;
}
Value str_array(const std::vector<std::string>& items) {
    Value out = Value::array({});
    for (const auto& s : items) out.as_array().push_back(Value(s));
    return out;
}
// Python unified_timestamp: numbers pass through, strings are parsed.
std::optional<long long> unified_ts(const Value* v) {
    if (!v) return std::nullopt;
    if (v->is_number()) return static_cast<long long>(v->as_number());
    if (v->is_string()) return unified_timestamp(v->as_string());
    return std::nullopt;
}
std::optional<long long> int_scaled(const Value* v, double scale = 1) {
    if (!v) return std::nullopt;
    return int_or_none(*v, scale);
}
std::optional<double> float_scaled(const Value* v, double scale = 1) {
    if (!v) return std::nullopt;
    return float_or_none(*v, scale);
}
// Set key only when present (traverse_obj dict spec drops None values).
void set_opt(Value& out, const std::string& key, const std::optional<std::string>& v) {
    if (v) out.set(key, Value(*v));
}
void set_opt_ll(Value& out, const std::string& key, const std::optional<long long>& v) {
    if (v) out.set(key, Value(static_cast<double>(*v)));
}
void set_opt_num(Value& out, const std::string& key, const std::optional<double>& v) {
    if (v) out.set(key, Value(*v));
}

// Boilerplate for the common one-class-per-file extractors.
#define IE_CLASS(name, key, valid)                                    \
    class name : public InfoExtractor {                              \
    public:                                                          \
        std::string ie_key() const override { return key; }         \
        std::string valid_url() const override { return valid; }    \
        Value real_extract(const std::string& url, ExtractContext& ctx) override {

#define IE_END } };

// Python make_archive_id: f'{ie_key().lower()} {video_id}' where ie_key()
// is the class name minus 'IE', not IE_NAME.
std::string archive_id(const std::string& class_key, const std::string& video_id) {
    std::string k = class_key;
    std::transform(k.begin(), k.end(), k.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return k + " " + video_id;
}

// Later dict wins (Python's {**a, **b}); nulls in b do not overwrite.
Value merge_over(const Value& a, const Value& b) {
    Value out = a.deep_copy();
    if (!b.is_object()) return out;
    if (!out.is_object()) out = Value::object({});
    for (const auto& [k, v] : b.as_object()) {
        if (!v.is_null()) out.set(k, v);
    }
    return out;
}

SearchOpts nonfatal_opts(ExtractContext& ctx) {
    SearchOpts o;
    o.fatal = false;
    o.warn = ctx.warn;
    return o;
}

// md5 hex digest, like hashlib.md5(s.encode()).hexdigest().
std::string md5_hex(const std::string& s) {
    unsigned char digest[EVP_MAX_MD_SIZE];
    unsigned int len = 0;
    EVP_Digest(s.data(), s.size(), digest, &len, EVP_md5(), nullptr);
    static const char* hex = "0123456789abcdef";
    std::string out;
    for (unsigned int i = 0; i < len; ++i) {
        out += hex[digest[i] >> 4];
        out += hex[digest[i] & 15];
    }
    return out;
}

// ---- raw DEFLATE inflate (zlib.decompress(..., -MAX_WBITS)) ----
// No zlib is linked into this project, and CBSNewsEmbed needs raw
// inflate; this is a compact RFC 1951 decoder (stored / fixed /
// dynamic Huffman blocks). Throws ExtractorError on malformed input
// where Python would raise zlib.error.
struct BitReader {
    const std::vector<uint8_t>& data;
    size_t pos = 0;  // byte position
    int bit = 0;     // bit position within the byte
    explicit BitReader(const std::vector<uint8_t>& d) : data(d) {}
    int bits(int n) {
        int v = 0;
        for (int i = 0; i < n; ++i) {
            if (pos >= data.size()) throw ExtractorError("Truncated deflate stream");
            v |= ((data[pos] >> bit) & 1) << i;
            if (++bit == 8) { bit = 0; ++pos; }
        }
        return v;
    }
    void align_byte() {
        if (bit) { bit = 0; ++pos; }
    }
};
struct Huffman {
    // Canonical Huffman: counts per code length + symbols sorted by code.
    int counts[16] = {};
    std::vector<int> symbols;
    Huffman() = default;
    Huffman(const std::vector<int>& lengths) { build(lengths); }
    void build(const std::vector<int>& lengths) {
        for (int l : lengths) counts[l]++;
        counts[0] = 0;
        int offsets[16] = {};
        for (int i = 1; i < 16; ++i) offsets[i] = offsets[i - 1] + counts[i - 1];
        symbols.assign(lengths.size(), 0);
        size_t total = 0;
        for (size_t s = 0; s < lengths.size(); ++s) {
            if (lengths[s]) {
                symbols[offsets[lengths[s]]++] = static_cast<int>(s);
                ++total;
            }
        }
        symbols.resize(total);
    }
    int decode(BitReader& br) const {
        int code = 0, first = 0, index = 0;
        for (int len = 1; len < 16; ++len) {
            code |= br.bits(1);
            int count = counts[len];
            if (code - first < count) return symbols[index + (code - first)];
            index += count;
            first = (first + count) << 1;
            code <<= 1;
        }
        throw ExtractorError("Invalid deflate Huffman code");
    }
};
std::string inflate_raw(const std::vector<uint8_t>& data) {
    static const int kLengthBase[] = {3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23,
                                      27, 31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163,
                                      195, 227, 258};
    static const int kLengthExtra[] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2,
                                       3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
    static const int kDistBase[] = {1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97,
                                    129, 193, 257, 385, 513, 769, 1025, 1537, 2049, 3073,
                                    4097, 6145, 8193, 12289, 16385, 24577};
    static const int kDistExtra[] = {0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6,
                                     6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13};
    BitReader br(data);
    std::string out;
    bool final_block = false;
    while (!final_block) {
        final_block = br.bits(1) != 0;
        int type = br.bits(2);
        if (type == 0) {  // stored
            br.align_byte();
            if (br.pos + 4 > data.size()) throw ExtractorError("Truncated deflate stream");
            int len = data[br.pos] | (data[br.pos + 1] << 8);
            br.pos += 4;  // LEN + NLEN (NLEN not verified, like zlib's fast path)
            if (br.pos + len > data.size()) throw ExtractorError("Truncated deflate stream");
            out.append(reinterpret_cast<const char*>(data.data() + br.pos), len);
            br.pos += len;
            continue;
        }
        Huffman lit, dist;
        if (type == 1) {  // fixed
            std::vector<int> lit_lengths(288), dist_lengths(32, 5);
            for (int i = 0; i < 144; ++i) lit_lengths[i] = 8;
            for (int i = 144; i < 256; ++i) lit_lengths[i] = 9;
            for (int i = 256; i < 280; ++i) lit_lengths[i] = 7;
            for (int i = 280; i < 288; ++i) lit_lengths[i] = 8;
            lit.build(lit_lengths);
            dist.build(dist_lengths);
        } else if (type == 2) {  // dynamic
            int hlit = br.bits(5) + 257;
            int hdist = br.bits(5) + 1;
            int hclen = br.bits(4) + 4;
            static const int kOrder[] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};
            std::vector<int> code_lengths(19, 0);
            for (int i = 0; i < hclen; ++i) code_lengths[kOrder[i]] = br.bits(3);
            Huffman code_huff(code_lengths);
            std::vector<int> lengths;
            while (static_cast<int>(lengths.size()) < hlit + hdist) {
                int sym = code_huff.decode(br);
                if (sym < 16) {
                    lengths.push_back(sym);
                } else if (sym == 16) {
                    if (lengths.empty()) throw ExtractorError("Invalid deflate repeat");
                    int prev = lengths.back();
                    int repeat = 3 + br.bits(2);
                    lengths.insert(lengths.end(), repeat, prev);
                } else if (sym == 17) {
                    lengths.insert(lengths.end(), 3 + br.bits(3), 0);
                } else {
                    lengths.insert(lengths.end(), 11 + br.bits(7), 0);
                }
            }
            lengths.resize(hlit + hdist);
            lit.build(std::vector<int>(lengths.begin(), lengths.begin() + hlit));
            dist.build(std::vector<int>(lengths.begin() + hlit, lengths.end()));
        } else {
            throw ExtractorError("Invalid deflate block type");
        }
        while (true) {
            int sym = lit.decode(br);
            if (sym < 256) {
                out += static_cast<char>(sym);
            } else if (sym == 256) {
                break;
            } else {
                int idx = sym - 257;
                if (idx >= 29) throw ExtractorError("Invalid deflate length code");
                int length = kLengthBase[idx] + br.bits(kLengthExtra[idx]);
                int dist_sym = dist.decode(br);
                if (dist_sym >= 30) throw ExtractorError("Invalid deflate distance code");
                int distance = kDistBase[dist_sym] + br.bits(kDistExtra[dist_sym]);
                if (distance > static_cast<int>(out.size()))
                    throw ExtractorError("Invalid deflate distance");
                size_t start = out.size() - distance;
                for (int i = 0; i < length; ++i) out += out[start + i];
            }
        }
    }
    return out;
}

// =====================================================================
// nhk.py
// =====================================================================

// NhkBaseIE._call_api
Value nhk_call_api(ExtractContext& ctx, const std::string& m_id, const std::string& lang,
                   bool is_video, bool is_episode, bool is_clip) {
    std::string content_format = is_video ? "video" : "audio";
    std::string content_type = is_clip ? "clips" : "episodes";
    std::string extra_page, page_type;
    if (!is_episode) {
        extra_page = "/" + content_format + "_" + content_type;
        page_type = "programs";
    } else {
        page_type = content_type;
    }
    std::string api_url = "https://api.nhkworld.jp/showsapi/v1/" + lang + "/" +
                          content_format + "_" + page_type + "/" + m_id + extra_page;
    auto json = ctx.json(api_url, join_nonempty({m_id, lang}));
    if (!json) throw ExtractorError("Unable to download NHK API JSON");
    return *json;
}

struct NhkVodMatch {
    std::string lang, type, id;
};
// NhkVodIE._match_valid_url(url).group('lang', 'type', 'id'); the three
// upstream _VALID_URL patterns tried in order.
std::optional<NhkVodMatch> nhk_match_vod_url(const std::string& url) {
    static const char* kPatterns[] = {
        R"(https?://www3\.nhk\.or\.jp/nhkworld/([a-z]{2})/shows/(?:(video)/)?(\d{4}[\da-z]\d+)/?(?:$|[?#]))",
        R"(https?://www3\.nhk\.or\.jp/nhkworld/([a-z]{2})/(?:ondemand|shows)/(audio)/([^/?#]+?-\d{8}-[\da-z]+))",
        R"(https?://www3\.nhk\.or\.jp/nhkworld/([a-z]{2})/ondemand/(video)/(\d{4}[\da-z]\d+))",
    };
    for (const char* pat : kPatterns) {
        auto matches = findall_regex(pat, url);
        // findall_regex searches anywhere; _match_valid_url anchors at 0.
        if (!matches.empty() && starts_with(url, matches[0][0].substr(0, 4)) &&
            url.rfind(matches[0][0], 0) == 0) {
            return NhkVodMatch{matches[0][1], matches[0][2], matches[0][3]};
        }
    }
    return std::nullopt;
}

// NhkBaseIE._extract_episode_info
Value nhk_extract_episode_info(ExtractContext& ctx, const std::string& url,
                               const std::optional<Value>& episode_in) {
    auto match = nhk_match_vod_url(url);
    if (!match) throw UnsupportedError(url);
    bool is_video = match->type != "audio";
    Value episode;
    if (episode_in) {
        episode = *episode_in;
    } else {
        episode = nhk_call_api(ctx, match->id, match->lang, is_video, true,
                               match->id.rfind("9999", 0) == 0);
    }
    std::string video_id = join_nonempty(
        {jstr_or_num(episode, "id"), jstr_or_num(episode, "lang")});
    std::optional<std::string> title = jstr(episode, "title");
    std::optional<std::string> series;
    for (const char* key : {"video_program", "audio_program"}) {
        const Value* prog = jget(episode, key);
        if (prog && prog->is_object()) {
            if (auto t = jstr(*prog, "title"); t && !t->empty()) {
                series = t;
                break;
            }
        }
    }
    std::optional<std::string> episode_name = title;
    if (series && title) {
        title = *series + " - " + *title;
    } else if (series && !title) {
        title = series;
        series = std::nullopt;
        episode_name = std::nullopt;
    } else {
        episode_name = std::nullopt;
    }
    Value info = Value::object({});
    info.set("id", Value(video_id));
    info.set("title", str_or_null(title));
    info.set("series", str_or_null(series));
    info.set("episode", str_or_null(episode_name));
    // traverse_obj dict spec: None / empty-list values are dropped.
    if (auto s = jstr(episode, "description")) info.set("description", Value(*s));
    set_opt_ll(info, "release_timestamp", unified_ts(jget(episode, "first_broadcasted_at")));
    auto categories = str_list(jget(episode, "categories"), "name");
    if (!categories.empty()) info.set("categories", str_array(categories));
    auto tags = str_list(jget(episode, "tags"), "name");
    if (!tags.empty()) info.set("tags", str_array(tags));
    Value thumbnails = Value::array({});
    if (const Value* images = jget(episode, "images"); images && images->is_array()) {
        for (const auto& image : images->as_array()) {
            if (!image.is_object()) continue;
            auto img_url = jstr(image, "url");
            if (!img_url || img_url->empty()) continue;  // lambda _, v: v['url']
            Value thumb = Value::object({});
            if (auto joined = urljoin(url, *img_url)) thumb.set("url", Value(*joined));
            set_opt_ll(thumb, "width", int_scaled(jget(image, "width")));
            set_opt_ll(thumb, "height", int_scaled(jget(image, "height")));
            thumbnails.as_array().push_back(thumb);
        }
    }
    if (!thumbnails.as_array().empty()) info.set("thumbnails", thumbnails);
    if (auto s = jstr(episode, "url")) {
        if (auto joined = urljoin(url, *s)) info.set("webpage_url", Value(*joined));
    }
    info.set("extractor_key", Value("NhkVod"));
    info.set("extractor", Value("NhkVod"));

    // stream_info = traverse_obj(episode, (('video', 'audio'), {dict}, any))
    const Value* stream_info = nullptr;
    for (const char* key : {"video", "audio"}) {
        const Value* v = jget(episode, key);
        if (v && v->is_object() && !v->as_object().empty()) {
            stream_info = v;
            break;
        }
    }
    std::optional<std::string> stream_url;
    if (stream_info) stream_url = jstr(*stream_info, "url");
    if (!stream_url || stream_url->empty()) {
        // raise_no_formats(..., expected=True)
        throw ExtractorError("Stream not found; it has most likely expired", true);
    }
    if (is_video) {
        auto [formats, subtitles] = ctx.m3u8_formats_and_subtitles(*stream_url, video_id);
        Value fmt_arr = Value::array({});
        for (auto& f : formats) fmt_arr.as_array().push_back(f);
        info.set("formats", fmt_arr);
        info.set("subtitles", subtitles);
        set_opt_ll(info, "duration", int_scaled(jget(*stream_info, "duration")));
        set_opt_ll(info, "timestamp", unified_ts(jget(*stream_info, "published_at")));
    } else {
        std::string audio_path = remove_end(*stream_url, ".m4a");
        std::string m3u8_url =
            urljoin("https://vod-stream.nhk.jp", audio_path).value_or(audio_path) +
            "/index.m3u8";
        M3u8Opts o;
        o.ext = std::string("m4a");
        o.entry_protocol = "m3u8_native";
        o.m3u8_id = std::string("hls");
        o.fatal = false;
        auto formats = ctx.m3u8_formats(m3u8_url, match->id, o);
        Value fmt_arr = Value::array({});
        for (auto& f : formats) {
            f.set("language", Value(match->lang));
            fmt_arr.as_array().push_back(f);
        }
        info.set("formats", fmt_arr);
    }
    return info;
}

// Deviation: upstream _VALID_URL is a list of three patterns; the
// single-pattern base joins them with alternation and renamed groups
// (lang2/type2/id2, ...), so match_id() only sees the first pattern's
// id. real_extract parses the URL itself (nhk_match_vod_url).
IE_CLASS(NhkVodIE, "NhkVod",
         R"RE(https?://www3\.nhk\.or\.jp/nhkworld/(?P<lang>[a-z]{2})/shows/(?:(?P<type>video)/)?(?P<id>\d{4}[\da-z]\d+)/?(?:$|[?#])|https?://www3\.nhk\.or\.jp/nhkworld/(?P<lang2>[a-z]{2})/(?:ondemand|shows)/(?P<type2>audio)/(?P<id2>[^/?#]+?-\d{8}-[\da-z]+)|https?://www3\.nhk\.or\.jp/nhkworld/(?P<lang3>[a-z]{2})/ondemand/(?P<type3>video)/(?P<id3>\d{4}[\da-z]\d+))RE")
    return nhk_extract_episode_info(ctx, url, std::nullopt);
IE_END

// Deviation: upstream suitable() returns False for URLs NhkVodIE
// matches; suitable() is not virtual in the C++ base, so this pattern
// also matches episode URLs. Registration order (NhkVod first) makes
// find_extractor pick the episode extractor, as upstream does.
IE_CLASS(NhkVodProgramIE, "NhkVodProgram",
         R"RE(https?://www3\.nhk\.or\.jp/nhkworld/(?P<lang>[a-z]{2})/(?:shows|tv)/(?:(?P<type>audio)/programs/)?(?P<id>\w+)/?(?:\?(?:[^#]+&)?type=(?P<episode_type>clip|(?:radio|tv)Episode))?)RE")
    auto groups = match_valid_url(url).first;
    std::string lang = groups.count("lang") ? groups.at("lang") : "";
    std::string m_type = groups.count("type") ? groups.at("type") : "";
    std::string program_id = groups.count("id") ? groups.at("id") : "";
    std::string episode_type =
        groups.count("episode_type") ? groups.at("episode_type") : "";
    Value episodes = nhk_call_api(ctx, program_id, lang, m_type != "audio", false,
                                  episode_type == "clip");
    Value entries = Value::array({});
    if (const Value* items = jget(episodes, "items"); items && items->is_array()) {
        for (const auto& episode : items->as_array()) {
            if (!episode.is_object()) continue;
            auto ep_url = jstr(episode, "url");
            if (!ep_url || ep_url->empty()) continue;  // lambda _, v: v['url']
            entries.as_array().push_back(nhk_extract_episode_info(
                ctx, urljoin(url, *ep_url).value_or(*ep_url), episode));
        }
    }
    auto html = ctx.webpage(url, program_id);
    if (!html) throw ExtractorError("Unable to download webpage");
    auto meta_from_classes = [&html](const std::vector<std::string>& classes)
        -> std::optional<std::string> {
        for (const auto& cls : classes) {
            auto element = get_element_by_class(cls, *html);
            if (element) {
                auto cleaned = clean_html(*element);
                if (cleaned && !cleaned->empty()) return cleaned;
            }
        }
        return std::nullopt;
    };
    auto program_title = meta_from_classes(
        {"p-programDetail__title", "pProgramHero__logoText",
         "tAudioProgramMain__title", "p-program-name"});
    auto program_description = meta_from_classes(
        {"p-programDetail__text", "pProgramHero__description",
         "tAudioProgramMain__info", "p-program-description"});
    Value extra = Value::object({});
    if (program_title) extra.set("series", Value(*program_title));
    return playlist_result(entries, program_id, program_title, program_description,
                           false, extra);
IE_END

IE_CLASS(NhkForSchoolBangumiIE, "NhkForSchoolBangumi",
         R"RE(https?://www2\.nhk\.or\.jp/school/movie/(?P<type>bangumi|clip)\.cgi\?das_id=(?P<id>[a-zA-Z0-9_-]+))RE")
    auto groups = match_valid_url(url).first;
    std::string program_type = groups.count("type") ? groups.at("type") : "";
    std::string video_id = groups.count("id") ? groups.at("id") : "";
    auto webpage = ctx.webpage("https://www2.nhk.or.jp/school/movie/" + program_type +
                                   ".cgi?das_id=" + video_id,
                               video_id);
    if (!webpage) throw ExtractorError("Unable to download webpage");
    std::map<std::string, std::string> base_values, program_values;
    for (auto& m : findall_regex(R"RE(var\s+([a-zA-Z_]+)\s*=\s*"([^"]+?)";)RE", *webpage))
        base_values[m[1]] = m[2];
    // programObj values; upstream uses a \2 backreference for the quote
    // kind, split into two patterns here.
    for (auto& m : findall_regex(
             R"RE((?:program|clip)Obj\.([a-zA-Z_]+)\s*=\s*"([^"]+?)";)RE", *webpage))
        program_values[m[1]] = m[2];
    for (auto& m : findall_regex(
             R"RE((?:program|clip)Obj\.([a-zA-Z_]+)\s*=\s*'([^"]+?)';)RE", *webpage))
        program_values[m[1]] = m[2];
    std::vector<std::optional<double>> chapter_durations;
    for (auto& m : findall_regex(R"RE(chapterTime\.push\('([0-9:]+?)'\);)RE", *webpage))
        chapter_durations.push_back(parse_duration(m[1]));
    std::vector<std::string> chapter_titles;
    for (auto& m : findall_regex(
             R"RE(<div class="cpTitle"><span>(scene\s*\d+)?</span>([^<]+?)</div>)RE",
             *webpage)) {
        chapter_titles.push_back(
            trim_ws(m[1] + " " + unescape_html(m[2])));
    }
    std::optional<std::string> version;
    if (base_values.count("r_version")) version = base_values["r_version"];
    else if (program_values.count("version")) version = program_values["version"];
    if (version) video_id = split_char(video_id, '_')[0] + "_" + *version;
    M3u8Opts o;
    o.ext = std::string("mp4");
    o.m3u8_id = std::string("hls");
    auto formats = ctx.m3u8_formats(
        "https://nhks-vh.akamaihd.net/i/das/" + video_id.substr(0, 8) + "/" + video_id +
            "_V_000.f4v/master.m3u8",
        video_id, o);
    std::optional<double> duration;
    if (base_values.count("r_duration")) duration = parse_duration(base_values["r_duration"]);
    Value chapters;  // null unless durations/titles line up
    if (!chapter_durations.empty() && !chapter_titles.empty() &&
        chapter_durations.size() == chapter_titles.size()) {
        chapters = Value::array({});
        for (size_t i = 0; i < chapter_durations.size(); ++i) {
            Value chapter = Value::object({});
            chapter.set("start_time", chapter_durations[i]
                                          ? Value(*chapter_durations[i]) : Value());
            std::optional<double> end =
                i + 1 < chapter_durations.size() ? chapter_durations[i + 1] : duration;
            chapter.set("end_time", end ? Value(*end) : Value());
            chapter.set("title", Value(chapter_titles[i]));
            chapters.as_array().push_back(chapter);
        }
    }
    Value fmt_arr = Value::array({});
    for (auto& f : formats) fmt_arr.as_array().push_back(f);
    Value out = Value::object({});
    out.set("id", Value(video_id));
    out.set("title", program_values.count("name") ? Value(program_values["name"]) : Value());
    out.set("duration", duration ? Value(*duration) : Value());
    // Python: unified_timestamp(base_values['r_upload']) (KeyError when
    // absent; an ExtractorError here).
    if (!base_values.count("r_upload"))
        throw ExtractorError("Unable to extract upload date");
    out.set("timestamp", ll_or_null(unified_timestamp(base_values["r_upload"])));
    out.set("formats", fmt_arr);
    out.set("chapters", chapters);
    return out;
IE_END

const char* kNhkSubjects =
    "rika|syakai|kokugo|sansuu|seikatsu|doutoku|ongaku|taiiku|zukou|gijutsu|"
    "katei|sougou|eigo|tokkatsu|tokushi|sonota";

IE_CLASS(NhkForSchoolSubjectIE, "NhkForSchoolSubject",
         std::string(R"RE(https?://www\.nhk\.or\.jp/school/(?P<id>)RE") + kNhkSubjects +
             R"RE()/?(?:[\?#].*)?$)RE")
    std::string subject_id = match_id(url).value_or("");
    auto webpage = ctx.webpage(url, subject_id);
    if (!webpage) throw ExtractorError("Unable to download webpage");
    std::vector<std::string> matches;
    for (auto& m : findall_regex("href=\"((?:https?://www\\.nhk\\.or\\.jp)?/school/" +
                                     subject_id + "/[^/]+/)\"",
                                 *webpage)) {
        matches.push_back(urljoin(url, m[1]).value_or(m[1]));
    }
    auto title = html_rx_opt(
        ctx, {R"RE((?s)<span\s+class="subjectName">\s*<img\s*[^<]+>\s*([^<]+?)</span>)RE"},
        *webpage, "title");
    return playlist_from_matches(matches, subject_id, title);
IE_END

IE_CLASS(NhkForSchoolProgramListIE, "NhkForSchoolProgramList",
         std::string(R"RE(https?://www\.nhk\.or\.jp/school/(?P<id>(?:)RE") +
             kNhkSubjects + R"RE()/[a-zA-Z0-9_-]+))RE")
    std::string program_id = match_id(url).value_or("");
    auto webpage = ctx.webpage("https://www.nhk.or.jp/school/" + program_id + "/",
                               program_id);
    if (!webpage) throw ExtractorError("Unable to download webpage");
    auto title = generic_title("", *webpage);
    if (!title)
        title = html_rx_opt(ctx, {R"RE(<h3>([^<]+?)とは？\s*</h3>)RE"}, *webpage, "title");
    if (title) {
        *title = std::regex_replace(
            *title, std::regex(R"(\s*\|\s*NHK\s+for\s+School\s*$)"), "");
    }
    auto description = html_rx_opt(
        ctx, {R"RE((?s)<div\s+class="programDetail\s*">\s*<p>[^<]+</p>)RE"}, *webpage,
        "description");
    auto bangumi_list = ctx.json(
        "https://www.nhk.or.jp/school/" + program_id + "/meta/program.json", program_id);
    if (!bangumi_list) throw ExtractorError("Unable to download program JSON");
    Value entries = Value::array({});
    if (const Value* part = jget(*bangumi_list, "part"); part && part->is_array()) {
        for (const auto& item : part->as_array()) {
            if (!item.is_object()) continue;
            auto das_id = jstr_or_num(item, "part-video-dasid");
            if (!das_id) continue;
            entries.as_array().push_back(url_result(
                "https://www2.nhk.or.jp/school/movie/bangumi.cgi?das_id=" + *das_id));
        }
    }
    return playlist_result(entries, program_id, title, description);
IE_END

// ---- NhkRadiruIE helpers (_format_* / _make_* ported from NHK's JS) ----

std::string nhk_format_act_list(const Value* act_list) {
    // role_groups: insertion-ordered by first appearance of the role.
    std::vector<std::pair<std::optional<std::string>, std::vector<const Value*>>> groups;
    if (act_list && act_list->is_array()) {
        for (const auto& act : act_list->as_array()) {
            if (!act.is_object()) continue;
            auto role = jstr(act, "role");
            auto it = std::find_if(groups.begin(), groups.end(),
                                   [&role](const auto& g) { return g.first == role; });
            if (it == groups.end()) {
                groups.push_back({role, {&act}});
            } else {
                it->second.push_back(&act);
            }
        }
    }
    std::vector<std::optional<std::string>> formatted;
    for (const auto& [role, acts] : groups) {
        for (size_t i = 0; i < acts.size(); ++i) {
            std::string res = (i == 0 && role) ? "【" + *role + "】" : "";
            if (auto title = jstr(*acts[i], "title"); title && !title->empty())
                res += *title + "…";
            formatted.push_back(
                join_nonempty({res, jstr(*acts[i], "name")}, ""));
        }
    }
    return join_nonempty(formatted, "，");
}

std::optional<std::string> nhk_make_artists(const Value& track, const std::string& key) {
    std::vector<std::string> artists;
    const Value* arr = jget(track, key);
    if (arr && arr->is_array()) {
        for (const auto& artist : arr->as_array()) {
            if (!artist.is_object()) continue;
            std::vector<std::optional<std::string>> parts;
            if (auto role = jstr(artist, "role"); role && !role->empty())
                parts.push_back(*role + "…");
            if (auto part = jstr(artist, "part"); part && !part->empty())
                parts.push_back("（" + *part + "）");
            if (auto name = jstr(artist, "name"); name && !name->empty())
                parts.push_back(*name);
            std::string res = join_nonempty(parts, "");
            if (!res.empty()) artists.push_back(res);
        }
    }
    if (artists.empty()) return std::nullopt;
    return join_strings(artists, "、");
}

std::optional<std::string> nhk_make_duration(const Value& track, const std::string& key) {
    const Value* v = jget(track, key);
    if (!v) return std::nullopt;
    auto d = parse_duration(*v);
    if (!d) return std::nullopt;
    long long total = static_cast<long long>(*d);
    long long hours = total / 3600;
    long long minutes = (total % 3600) / 60;
    long long seconds = total % 60;
    std::string res = "（";
    if (hours > 0) res += std::to_string(hours) + "時間";
    if (minutes > 0) res += std::to_string(minutes) + "分";
    char buf[16];
    std::snprintf(buf, sizeof(buf), "%02lld秒）", seconds);
    res += buf;
    return res;
}

std::string nhk_format_music_list(const Value* music_list) {
    std::vector<std::string> tracks;
    if (music_list && music_list->is_array()) {
        for (const auto& track : music_list->as_array()) {
            if (!track.is_object()) continue;
            std::vector<std::optional<std::string>> details;
            if (auto name = jstr(track, "name"); name && !name->empty())
                details.push_back("「" + *name + "」");
            if (auto v = jstr(track, "lyricist"); v && !v->empty())
                details.push_back(*v + ":作詞");
            if (auto v = jstr(track, "composer"); v && !v->empty())
                details.push_back(*v + ":作曲");
            if (auto v = jstr(track, "arranger"); v && !v->empty())
                details.push_back(*v + ":編曲");
            details.push_back(nhk_make_artists(track, "byArtist"));
            details.push_back(nhk_make_duration(track, "duration"));
            std::string label = join_nonempty(
                {jstr(track, "label"), jstr(track, "code")}, " ");
            if (!label.empty()) details.push_back("＜" + label + "＞");
            if (auto location = jstr(track, "location");
                location && !location->empty())
                details.push_back("～" + *location + "～");
            tracks.push_back(join_nonempty(details, "\n"));
        }
    }
    return join_strings(tracks, "\n\n");
}

std::string nhk_format_description(const Value& response) {
    const Value* detailed = jget(response, "detailedDescription");
    std::optional<std::string> epg80, epg200;
    if (detailed && detailed->is_object()) {
        epg80 = jstr(*detailed, "epg80");
        epg200 = jstr(*detailed, "epg200");
    }
    const Value* misc = jget(response, "misc");
    std::optional<std::string> act, music;
    if (misc && misc->is_object()) {
        if (const Value* act_list = jget(*misc, "actList"))
            act = nhk_format_act_list(act_list);
        if (const Value* music_list = jget(*misc, "musicList"))
            music = nhk_format_music_list(music_list);
    }
    return join_nonempty({join_nonempty({epg80, epg200}, "\n\n"), act, music}, "\n\n");
}

// _get_thumbnails: dict items in insertion order, skipping 'copyright'.
Value nhk_get_thumbnails(const Value* data, const std::optional<std::string>& name,
                         int preference) {
    Value thumbnails = Value::array({});
    if (!data || !data->is_object()) return thumbnails;
    for (const auto& [size, thumb] : data->as_object()) {
        if (size == "copyright" || !thumb.is_object()) continue;
        auto thumb_url = jstr(thumb, "url");
        if (!thumb_url || !url_or_none(*thumb_url)) continue;
        Value entry = Value::object({});
        entry.set("url", Value(*thumb_url));
        entry.set("width", ll_or_null(int_scaled(jget(thumb, "width"))));
        entry.set("height", ll_or_null(int_scaled(jget(thumb, "height"))));
        entry.set("preference", Value(preference));
        entry.set("id", Value(join_nonempty({name, size})));
        thumbnails.as_array().push_back(entry);
        preference -= 1;
    }
    return thumbnails;
}
const Value* nhk_dig(const Value& root, const std::vector<std::string>& path) {
    const Value* cur = &root;
    for (const auto& key : path) {
        if (!cur || !cur->is_object()) return nullptr;
        cur = cur->find(key);
    }
    return cur;
}

// _extract_extended_metadata. Deviation: upstream caches the API URL
// template in a class variable from _real_initialize; here the config
// XML is fetched (fatal=False) on every extraction that needs it, and
// a missing template yields no extended metadata, as upstream's
// try_call failure does.
Value nhk_extract_extended_metadata(ExtractContext& ctx, const std::string& episode_id,
                                    const std::vector<std::string>& aa_vinfo) {
    if (aa_vinfo.size() < 4) return Value::object({});
    std::string service_area = aa_vinfo[2];
    std::string service = service_area, area;
    if (auto comma = service_area.find(','); comma != std::string::npos) {
        service = service_area.substr(0, comma);
        area = service_area.substr(comma + 1);
    }
    std::string date_id = aa_vinfo[3];
    auto config = ctx.xml("https://www.nhk.or.jp/radio/config/config_web.xml",
                          std::nullopt, false);
    if (!config) return Value::object({});
    auto tmpl = xml_find_text(*config, "url_program_detail");
    if (!tmpl || tmpl->empty()) return Value::object({});
    std::string detail_url = "https:" + *tmpl;
    std::string broadcast_event_id = join_nonempty({service, area, date_id});
    if (auto pos = detail_url.find("{broadcastEventId}"); pos != std::string::npos)
        detail_url.replace(pos, std::strlen("{broadcastEventId}"), broadcast_event_id);
    auto response = ctx.json(detail_url, episode_id, false,
                             std::string("Failed to download extended metadata"));
    if (!response) return Value::object({});
    if (const Value* error = jget(*response, "error");
        error && error->is_object()) {
        if (ctx.warn) {
            ctx.warn("Failed to get extended metadata. API returned Error " +
                     join_nonempty({jstr_or_num(*error, "statuscode"),
                                    jstr(*error, "message")},
                                   ": "));
        }
        return Value::object({});
    }
    std::optional<std::string> station;
    if (const Value* published = nhk_dig(*response, {"publishedOn"}))
        station = jstr(*published, "broadcastDisplayName");
    Value thumbnails = Value::array({});
    auto append_thumbs = [&thumbnails](const Value& more) {
        for (const auto& t : more.as_array()) thumbnails.as_array().push_back(t);
    };
    append_thumbs(nhk_get_thumbnails(nhk_dig(*response, {"about", "eyecatch"}),
                                     std::nullopt, -1));
    if (const Value* list = nhk_dig(*response, {"about", "eyecatchList"});
        list && list->is_array()) {
        for (size_t num = 0; num < list->as_array().size(); ++num) {
            // join_nonempty('list', num): 0 is falsy and dropped.
            std::string name = num == 0 ? "list" : "list-" + std::to_string(num);
            append_thumbs(nhk_get_thumbnails(&list->as_array()[num], name, -2));
        }
    }
    append_thumbs(nhk_get_thumbnails(
        nhk_dig(*response, {"about", "partOfSeries", "eyecatch"}),
        std::string("series"), -3));

    Value out = Value::object({});
    out.set("description", Value(nhk_format_description(*response)));
    Value cast = Value::array({});
    if (const Value* misc = jget(*response, "misc"); misc && misc->is_object()) {
        for (const auto& name : str_list(jget(*misc, "actList"), "name"))
            cast.as_array().push_back(Value(name));
    }
    out.set("cast", cast);
    out.set("thumbnails", thumbnails);
    set_opt(out, "title", jstr(*response, "name"));
    set_opt_ll(out, "timestamp", unified_ts(jget(*response, "endDate")));
    set_opt_ll(out, "release_timestamp", unified_ts(jget(*response, "startDate")));
    if (const Value* d = jget(*response, "duration")) {
        if (auto dur = parse_duration(*d)) out.set("duration", Value(*dur));
    }
    if (const Value* group = jget(*response, "identifierGroup");
        group && group->is_object()) {
        set_opt(out, "series", jstr(*group, "radioSeriesName"));
        set_opt(out, "series_id", jstr(*group, "radioSeriesId"));
        set_opt(out, "episode", jstr(*group, "radioEpisodeName"));
        set_opt(out, "episode_id", jstr(*group, "radioEpisodeId"));
        std::vector<std::string> categories;
        if (const Value* genre = jget(*group, "genre");
            genre && genre->is_array()) {
            for (const auto& g : genre->as_array()) {
                if (!g.is_object()) continue;
                if (auto n = jstr(g, "name1")) categories.push_back(*n);
                if (auto n = jstr(g, "name2")) categories.push_back(*n);
            }
        }
        if (!categories.empty())
            out.set("categories", str_array(ordered_set(categories)));
    }
    set_opt(out, "channel", station);
    set_opt(out, "uploader", station);
    return filter_dict(out);
}

Value nhk_radiru_episode_info(ExtractContext& ctx, const Value& episode,
                              const std::string& programme_id, const Value& series_meta) {
    std::string episode_id =
        programme_id + "_" + jstr_or_num(episode, "id").value_or("");
    std::vector<std::string> aa_vinfo;
    if (auto aa = jstr(episode, "aa_contents_id")) aa_vinfo = split_char(*aa, ';');
    Value extended = nhk_extract_extended_metadata(ctx, episode_id, aa_vinfo);
    std::string fallback_start, fallback_end;
    if (aa_vinfo.size() > 4) {
        auto parts = split_char(aa_vinfo[4], '_');
        fallback_start = parts[0];
        if (parts.size() > 1) fallback_end = parts[1];
    }
    Value out = series_meta.deep_copy();
    out.set("id", Value(episode_id));
    Value fmt_arr = Value::array({});
    if (auto stream_url = jstr(episode, "stream_url")) {
        M3u8Opts o;
        o.fatal = false;
        for (auto& f : ctx.m3u8_formats(*stream_url, episode_id, o))
            fmt_arr.as_array().push_back(f);
    }
    out.set("formats", fmt_arr);
    out.set("container", Value("m4a_dash"));
    out.set("was_live", Value(true));
    out.set("title", str_or_null(jstr(episode, "program_title")));
    out.set("description", str_or_null(jstr(episode, "program_sub_title")));
    out.set("timestamp", ll_or_null(unified_timestamp(fallback_end)));
    out.set("release_timestamp", ll_or_null(unified_timestamp(fallback_start)));
    return merge_over(out, extended);
}

Value nhk_radiru_news_info(ExtractContext& ctx, const Value& headline,
                           const std::string& programme_id, const Value& series_meta) {
    std::string episode_id =
        programme_id + "_" + jstr_or_num(headline, "headline_id").value_or("");
    const Value* episode = nullptr;
    if (const Value* file_list = jget(headline, "file_list");
        file_list && file_list->is_array() && !file_list->as_array().empty() &&
        file_list->as_array()[0].is_object()) {
        episode = &file_list->as_array()[0];
    }
    Value empty = Value::object({});
    const Value& ep = episode ? *episode : empty;
    Value out = series_meta.deep_copy();
    out.set("id", Value(episode_id));
    Value fmt_arr = Value::array({});
    if (auto file_name = jstr(ep, "file_name")) {
        M3u8Opts o;
        o.fatal = false;
        for (auto& f : ctx.m3u8_formats(*file_name, episode_id, o))
            fmt_arr.as_array().push_back(f);
    }
    out.set("formats", fmt_arr);
    out.set("container", Value("m4a_dash"));
    out.set("was_live", Value(true));
    out.set("series", str_or_null(jstr(series_meta, "title")));
    std::optional<std::string> thumbnail;
    if (auto img = jstr(headline, "headline_image")) thumbnail = url_or_none(*img);
    if (!thumbnail) thumbnail = jstr(series_meta, "thumbnail");
    out.set("thumbnail", str_or_null(thumbnail));
    set_opt(out, "title", jstr(ep, "file_title"));
    set_opt(out, "description", jstr(ep, "file_title_sub"));
    set_opt_ll(out, "timestamp", unified_ts(jget(ep, "open_time")));
    if (auto aa = jstr(ep, "aa_vinfo4"))
        set_opt_ll(out, "release_timestamp",
                   unified_timestamp(split_char(*aa, '_')[0]));
    return out;
}

IE_CLASS(NhkRadiruIE, "NhkRadiru",
         R"RE(https?://www\.nhk\.or\.jp/radio/(?:player/ondemand|ondemand/detail)\.html\?p=(?P<site>[\da-zA-Z]+)_(?P<corner>[\da-zA-Z]+)(?:_(?P<headline>[\da-zA-Z]+))?)RE")
    auto groups = match_valid_url(url).first;
    std::string site_id = groups.count("site") ? groups.at("site") : "";
    std::string corner_id = groups.count("corner") ? groups.at("corner") : "";
    std::optional<std::string> headline_id;
    if (groups.count("headline")) headline_id = groups.at("headline");
    std::string programme_id = site_id + "_" + corner_id;

    if (site_id == "18439M2W42") {
        auto meta_json = ctx.json(
            "https://www.nhk.or.jp/s-media/news/news-site/list/v1/all.json",
            programme_id);
        if (!meta_json) throw ExtractorError("Unable to download news JSON");
        const Value* main_obj = jget(*meta_json, "main");
        Value meta = main_obj ? *main_obj : Value::object({});
        Value series_meta = Value::object({});
        set_opt(series_meta, "title", jstr(meta, "program_name"));
        set_opt(series_meta, "channel", jstr(meta, "media_name"));
        set_opt(series_meta, "uploader", jstr(meta, "media_name"));
        std::optional<std::string> thumbnail;
        for (const char* key : {"thumbnail_c", "thumbnail_p"}) {
            if (auto t = jstr(meta, key)) {
                thumbnail = url_or_none(*t);
                if (thumbnail) break;
            }
        }
        set_opt(series_meta, "thumbnail", thumbnail);
        const Value* detail_list = jget(meta, "detail_list");
        if (headline_id) {
            if (detail_list && detail_list->is_array()) {
                for (const auto& headline : detail_list->as_array()) {
                    if (headline.is_object() &&
                        jstr_or_num(headline, "headline_id") == headline_id) {
                        return nhk_radiru_news_info(ctx, headline, programme_id,
                                                    series_meta);
                    }
                }
            }
            throw ExtractorError(
                "Content not found; it has most likely expired", true);
        }
        Value entries = Value::array({});
        if (detail_list && detail_list->is_array()) {
            for (const auto& headline : detail_list->as_array()) {
                if (headline.is_object())
                    entries.as_array().push_back(
                        nhk_radiru_news_info(ctx, headline, programme_id, series_meta));
            }
        }
        Value extra = series_meta.deep_copy();
        auto title = jstr(series_meta, "title");
        extra.erase("title");
        return playlist_result(entries, programme_id, title,
                               jstr(meta, "site_detail"), false, extra);
    }

    auto meta_json = ctx.json(
        "https://www.nhk.or.jp/radio-api/app/v1/web/ondemand/series", programme_id,
        true, std::nullopt,
        {{"site_id", site_id}, {"corner_site_id", corner_id}});
    if (!meta_json) throw ExtractorError("Unable to download series JSON");
    const Value& meta = *meta_json;
    std::string fallback_station =
        join_nonempty({std::string("NHK"), jstr(meta, "radio_broadcast")}, " ");
    Value series_meta = Value::object({});
    series_meta.set("series", Value(join_nonempty(
                                  {jstr(meta, "title"), jstr(meta, "corner_name")}, " ")));
    series_meta.set("series_id", Value(programme_id));
    std::optional<std::string> thumbnail;
    if (auto t = jstr(meta, "thumbnail_url")) thumbnail = url_or_none(*t);
    series_meta.set("thumbnail", str_or_null(thumbnail));
    series_meta.set("channel", Value(fallback_station));
    series_meta.set("uploader", Value(fallback_station));

    const Value* episodes = jget(meta, "episodes");
    if (headline_id) {
        long long wanted = std::atoll(headline_id->c_str());
        if (episodes && episodes->is_array()) {
            for (const auto& episode : episodes->as_array()) {
                if (!episode.is_object()) continue;
                const Value* id = jget(episode, "id");
                if (id && id->is_number() &&
                    static_cast<long long>(id->as_number()) == wanted) {
                    return nhk_radiru_episode_info(ctx, episode, programme_id,
                                                   series_meta);
                }
            }
        }
        throw ExtractorError("Content not found; it has most likely expired", true);
    }
    Value entries = Value::array({});
    if (episodes && episodes->is_array()) {
        for (const auto& episode : episodes->as_array()) {
            if (episode.is_object())
                entries.as_array().push_back(
                    nhk_radiru_episode_info(ctx, episode, programme_id, series_meta));
        }
    }
    return playlist_result(entries, programme_id, jstr(series_meta, "series"),
                           jstr(meta, "series_description"), false, series_meta);
IE_END

IE_CLASS(NhkRadioNewsPageIE, "NhkRadioNewsPage",
         R"RE(https?://www\.nhk\.or\.jp/radionews/?(?:$|[?#]))RE")
    (void)url;
    (void)ctx;
    return url_result(
        "https://www.nhk.or.jp/radio/ondemand/detail.html?p=18439M2W42_01",
        std::string("NhkRadiru"));
IE_END

// Recursive search for the <item> element holding <area>text</area>.
const XmlNode* nhk_find_area_item(const XmlNode& node, const std::string& area) {
    for (const auto& child : node.children) {
        if (child.local == "area" && trim_ws(child.text) == area) return &node;
    }
    for (const auto& child : node.children) {
        if (const XmlNode* found = nhk_find_area_item(child, area)) return found;
    }
    return nullptr;
}
void nhk_collect_areas(const XmlNode& node, std::vector<std::string>& out) {
    if (node.local == "area") out.push_back(trim_ws(node.text));
    for (const auto& child : node.children) nhk_collect_areas(child, out);
}

IE_CLASS(NhkRadiruLiveIE, "NhkRadiruLive",
         R"RE(https?://www\.nhk\.or\.jp/radio/player/\?ch=(?P<id>r[12]|fm))RE")
    std::string station = match_id(url).value_or("");
    auto area_arg = configuration_arg(ctx.params, "area", "NhkRadiruLive",
                                      std::vector<std::string>{"tokyo"});
    std::string area = area_arg.empty() ? "tokyo" : area_arg[0];
    auto config_text = ctx.xml("https://www.nhk.or.jp/radio/config/config_web.xml",
                               station);
    if (!config_text) throw ExtractorError("Unable to download area information");
    auto config = parse_xml(*config_text);
    if (!config) throw ExtractorError("Unable to parse area information");
    const XmlNode* data = nhk_find_area_item(*config, area);
    if (!data) {
        std::vector<std::string> areas;
        nhk_collect_areas(*config, areas);
        throw ExtractorError("Invalid area. Valid areas are: " +
                                 join_strings(areas, ", "),
                             true);
    }
    auto child_text = [&data](const std::string& tag) -> std::optional<std::string> {
        const XmlNode* child = data->find_child(tag);
        if (!child) return std::nullopt;
        return trim_ws(child->text);
    };
    std::optional<Value> noa_info;
    if (auto noa_tmpl = xml_find_text(*config_text, "url_program_noa")) {
        std::string noa_url = "https:" + *noa_tmpl;
        if (auto pos = noa_url.find("{area}"); pos != std::string::npos)
            noa_url.replace(pos, std::strlen("{area}"), child_text("areakey").value_or(""));
        noa_info = ctx.json(noa_url, station, false);
    }
    std::string noa_station = station == "fm" ? "r3" : station;
    const Value* broadcast_service = nullptr;
    if (noa_info) broadcast_service = nhk_dig(*noa_info, {noa_station, "publishedOn"});
    Value out = Value::object({});
    if (broadcast_service && broadcast_service->is_object()) {
        set_opt(out, "title", jstr(*broadcast_service, "broadcastDisplayName"));
        set_opt(out, "id", jstr(*broadcast_service, "id"));
    }
    out.set("_old_archive_ids",
            str_array({archive_id("NhkRadiruLive", join_nonempty({station, area}))}));
    Value thumbnails = Value::array({});
    bool have_thumbnails = false;
    if (broadcast_service && broadcast_service->is_object()) {
        if (const Value* logo = jget(*broadcast_service, "logo");
            logo && logo->is_array()) {
            have_thumbnails = true;
            for (const auto& entry : logo->as_array()) {
                if (!entry.is_object()) continue;
                Value thumb = Value::object({});
                set_opt(thumb, "url", jstr(entry, "url"));
                set_opt_ll(thumb, "width", int_scaled(jget(entry, "width")));
                set_opt_ll(thumb, "height", int_scaled(jget(entry, "height")));
                thumbnails.as_array().push_back(thumb);
            }
        }
    }
    out.set("thumbnails", have_thumbnails ? thumbnails : Value());
    Value fmt_arr = Value::array({});
    if (auto hls = child_text(station + "hls")) {
        for (auto& f : ctx.m3u8_formats(*hls, station))
            fmt_arr.as_array().push_back(f);
    }
    out.set("formats", fmt_arr);
    out.set("is_live", Value(true));
    return out;
IE_END

// =====================================================================
// cbsnews.py
// =====================================================================

// CBSNewsBaseIE._ANVACK is a hardcoded Anvato access key and is not
// transcribed (see header); Anvato delegation URLs carry this
// placeholder instead and must be filled in from cbsnews.py to work
// against the real service.
const char* kCbsAnvackPlaceholder = "<redacted>";

const std::vector<std::pair<std::string, std::optional<std::string>>>& cbs_locales() {
    static const std::vector<std::pair<std::string, std::optional<std::string>>> kLocales = {
        {"atlanta", std::nullopt}, {"baltimore", "BAL"}, {"boston", "BOS"},
        {"chicago", "CHI"},        {"colorado", "DEN"},  {"detroit", "DET"},
        {"losangeles", "LA"},      {"miami", "MIA"},     {"minnesota", "MIN"},
        {"newyork", "NY"},         {"philadelphia", "PHI"}, {"pittsburgh", "PIT"},
        {"sacramento", "SAC"},     {"sanfrancisco", "SF"},  {"texas", "DAL"},
    };
    return kLocales;
}
std::string cbs_locale_re() {
    std::vector<std::string> names;
    for (const auto& [name, code] : cbs_locales()) names.push_back(name);
    return join_strings(names, "|");
}

// CBSNewsBaseIE._get_item
Value cbs_get_item(ExtractContext& ctx, const std::string& webpage,
                   const std::string& display_id) {
    Value payload = search_json(R"RE(CBSNEWS\.defaultPayload\s*=)RE", webpage, "payload",
                                display_id, "", R"RE({(?s:.+)})RE", false,
                                Value::object({}), nullptr, ctx.warn);
    if (const Value* items = jget(payload, "items");
        items && items->is_array() && !items->as_array().empty() &&
        items->as_array()[0].is_object()) {
        return items->as_array()[0];
    }
    return Value::object({});
}
// CBSNewsBaseIE._get_video_url
std::optional<std::string> cbs_get_video_url(const Value& item) {
    for (const char* key : {"video", "video2"}) {
        if (auto v = jstr(item, key)) {
            if (auto valid = url_or_none(*v)) return valid;
        }
    }
    return std::nullopt;
}
// CBSNewsBaseIE._extract_playlist (nullopt when no embeds)
std::optional<Value> cbs_extract_playlist(ExtractContext& ctx, const std::string& webpage,
                                          const std::string& playlist_id) {
    Value entries = Value::array({});
    for (auto& m : findall_regex(
             R"RE(<iframe[^>]+data-src="(https?://(?:www\.)?cbsnews\.com/embed/video/[^#]*#[^"]+)")RE",
             webpage)) {
        entries.as_array().push_back(
            url_result(m[1], std::string("CBSNewsEmbed")));
    }
    if (entries.as_array().empty()) return std::nullopt;
    auto title = html_search_meta({"og:title", "twitter:title"}, webpage, std::nullopt,
                                  nonfatal_opts(ctx));
    auto description = html_search_meta(
        {"og:description", "twitter:description", "description"}, webpage,
        std::nullopt, nonfatal_opts(ctx));
    return playlist_result(entries, playlist_id, title, description);
}
// CBSNewsBaseIE._extract_video
Value cbs_extract_video(ExtractContext& ctx, const Value& item,
                        const std::string& video_url, const std::string& video_id,
                        const std::string& class_key) {
    Value formats = Value::array({});
    auto ext = mimetype2ext(jstr(item, "format"), determine_ext(video_url));
    if (ext && *ext == "mp4") {
        formats.as_array().push_back(Value::object(
            {{"url", Value(video_url)}, {"ext", Value("mp4")}}));
    } else {
        auto manifest = ctx.webpage(video_url, video_id);
        if (!manifest) throw ExtractorError("Unable to download m3u8 information");
        auto anvato_id = rx_opt(ctx, {R"RE(anvato-(\d+))RE"}, *manifest, "Anvato ID");
        if (anvato_id) {
            Value extra = Value::object({});
            extra.set("_old_archive_ids",
                      str_array({archive_id(class_key, *anvato_id)}));
            return url_result(
                smuggle_url("anvato:" + std::string(kCbsAnvackPlaceholder) + ":" +
                                *anvato_id,
                            Value::object({{"token", Value("default")}})),
                std::string("Anvato"), std::nullopt, std::nullopt, true, extra);
        }
        M3u8Opts o;
        o.ext = std::string("mp4");
        o.m3u8_id = std::string("hls");
        auto [fmts, subs] = parse_m3u8_formats_and_subtitles(*manifest, video_url, o,
                                                             nullptr, ctx.warn);
        (void)subs;
        for (auto& f : fmts) formats.as_array().push_back(f);
    }
    Value out = Value::object({});
    out.set("id", Value(video_id));
    out.set("formats", formats);
    // traverse_obj dict spec (get_all=False): first present wins, None dropped.
    std::optional<std::string> title = jstr(item, "fulltitle");
    if (!title) title = jstr(item, "title");
    set_opt(out, "title", title);
    if (const Value* dek = jget(item, "dek"); dek && !dek->is_null())
        out.set("description", *dek);
    set_opt_num(out, "timestamp", float_scaled(jget(item, "timestamp"), 1000));
    set_opt_num(out, "duration", float_scaled(jget(item, "duration")));
    if (auto captions = jstr(item, "captions")) {
        if (url_or_none(*captions)) {
            out.set("subtitles",
                    Value::object({{"en", Value::array({Value::object(
                                              {{"url", Value(*captions)},
                                               {"ext", Value("dfxp")}})})}}));
        }
    }
    if (const Value* images = jget(item, "images"); images && images->is_object()) {
        std::optional<std::string> thumbnail;
        for (const char* key : {"hd", "sd"}) {
            if (auto img = jstr(*images, key)) {
                thumbnail = url_or_none(*img);
                if (thumbnail) break;
            }
        }
        set_opt(out, "thumbnail", thumbnail);
    }
    if (const Value* type = jget(item, "type"); type && !type->is_null())
        out.set("is_live", Value(type->is_string() && type->as_string() == "live"));
    if (const Value* full = jget(item, "isFullEpisode"); full && full->truthy()) {
        set_opt_ll(out, "season_number", int_scaled(jget(item, "season")));
        set_opt_ll(out, "episode_number", int_scaled(jget(item, "episode")));
    }
    return out;
}

IE_CLASS(CBSNewsEmbedIE, "cbsnews:embed",
         R"RE(https?://(?:www\.)?cbsnews\.com/embed/video[^#]*#(?P<id>.+))RE")
    std::string embed_id = match_id(url).value_or("");
    std::string decoded = url_unquote(embed_id);
    std::vector<uint8_t> compressed;
    try {
        compressed = base64_decode_bytes(decoded);
    } catch (const std::exception&) {
        throw ExtractorError("Unable to decode embed data");
    }
    std::string json_text = inflate_raw(compressed);
    auto parsed = parse_json_ie(json_text, std::nullopt, nullptr, true, "", false,
                                ctx.warn);
    if (!parsed) throw ExtractorError("Unable to parse embed JSON");
    Value item = Value::object({});
    if (const Value* video = jget(*parsed, "video"); video && video->is_object()) {
        if (const Value* items = jget(*video, "items");
            items && items->is_array() && !items->as_array().empty() &&
            items->as_array()[0].is_object()) {
            item = items->as_array()[0];
        }
    }
    // Python: item['mpxRefId'] (KeyError when absent).
    auto video_id = jstr_or_num(item, "mpxRefId");
    if (!video_id) throw ExtractorError("Unable to extract video id");
    auto video_url = cbs_get_video_url(item);
    if (!video_url)
        throw ExtractorError("This video is no longer available", true);
    return cbs_extract_video(ctx, item, *video_url, *video_id, "CBSNewsEmbed");
IE_END

IE_CLASS(CBSNewsIE, "cbsnews",
         R"RE(https?://(?:www\.)?cbsnews\.com/(?:news|video)/(?P<id>[\w-]+))RE")
    std::string display_id = match_id(url).value_or("");
    auto webpage = ctx.webpage(url, display_id);
    if (!webpage) throw ExtractorError("Unable to download webpage");
    if (auto playlist = cbs_extract_playlist(ctx, *webpage, display_id))
        return *playlist;
    Value item = cbs_get_item(ctx, *webpage, display_id);
    std::string video_id = jstr_or_num(item, "mpxRefId").value_or(display_id);
    auto video_url = cbs_get_video_url(item);
    if (!video_url) {
        // raise_no_formats('No video content was found', expected=True)
        throw ExtractorError("No video content was found", true, "", video_id);
    }
    return cbs_extract_video(ctx, item, *video_url, video_id, "CBSNews");
IE_END

// CBSLocalBaseIE._real_extract (shared by CBSLocal / CBSLocalArticle)
Value cbs_local_extract(ExtractContext& ctx, const std::string& url,
                        const std::string& display_id, const std::string& class_key) {
    auto webpage = ctx.webpage(url, display_id);
    if (!webpage) throw ExtractorError("Unable to download webpage");
    Value item = cbs_get_item(ctx, *webpage, display_id);
    std::string video_id = jstr_or_num(item, "mpxRefId").value_or(display_id);
    auto video_url = cbs_get_video_url(item);
    if (!video_url) {
        auto anv_params = rx_opt(
            ctx,
            {R"RE(<iframe[^>]+\bdata-src="https?://w3\.mp\.lura\.live/player/prod/v3/anvload\.html\?key=([^"]+)")RE"},
            *webpage, "Anvato URL");
        if (!anv_params) {
            if (auto playlist = cbs_extract_playlist(ctx, *webpage, display_id))
                return *playlist;
            throw ExtractorError("No video content was found", true, "", video_id);
        }
        // base64.urlsafe_b64decode(f'{anv_params}===')
        std::string b64 = *anv_params;
        std::replace(b64.begin(), b64.end(), '-', '+');
        std::replace(b64.begin(), b64.end(), '_', '/');
        std::string anv_json;
        try {
            auto bytes = base64_decode_bytes(b64 + "===");
            anv_json.assign(bytes.begin(), bytes.end());
        } catch (const std::exception&) {
            throw ExtractorError("Unable to decode Anvato parameters");
        }
        auto anv_data = parse_json_ie(anv_json, video_id, nullptr, true, "", false,
                                      ctx.warn);
        if (!anv_data) throw ExtractorError("Unable to parse Anvato parameters");
        // Python: anv_data['v'] (KeyError when absent).
        auto anvato_id = jstr_or_num(*anv_data, "v");
        if (!anvato_id) throw ExtractorError("Unable to extract Anvato id");
        std::string anvack = jstr(*anv_data, "anvack").value_or(kCbsAnvackPlaceholder);
        if (anvack.empty()) anvack = kCbsAnvackPlaceholder;
        std::string token = jstr(*anv_data, "token").value_or("default");
        if (token.empty()) token = "default";
        Value extra = Value::object({});
        extra.set("_old_archive_ids",
                  str_array({archive_id(class_key, *anvato_id)}));
        return url_result(
            smuggle_url("anvato:" + anvack + ":" + *anvato_id,
                        Value::object({{"token", Value(token)}})),
            std::string("Anvato"), std::nullopt, std::nullopt, true, extra);
    }
    return cbs_extract_video(ctx, item, *video_url, video_id, class_key);
}

IE_CLASS(CBSLocalIE, "CBSLocal",
         R"RE(https?://(?:www\.)?cbsnews\.com/(?:)RE" + cbs_locale_re() +
             R"RE()/(?:live/)?video/(?P<id>[\w-]+))RE")
    return cbs_local_extract(ctx, url, match_id(url).value_or(""), "CBSLocal");
IE_END

IE_CLASS(CBSLocalArticleIE, "CBSLocalArticle",
         R"RE(https?://(?:www\.)?cbsnews\.com/(?:)RE" + cbs_locale_re() +
             R"RE()/(?:news)/(?P<id>[\w-]+))RE")
    return cbs_local_extract(ctx, url, match_id(url).value_or(""),
                             "CBSLocalArticle");
IE_END

// CBSNewsLiveBaseIE._real_extract
Value cbs_live_extract(ExtractContext& ctx, const std::optional<std::string>& video_id) {
    if (!video_id || video_id->empty())
        throw ExtractorError("Livestream is not available", true);
    auto rundown = ctx.json("https://feeds-cbsn.cbsnews.com/2.0/rundown/", *video_id,
                            true, std::nullopt,
                            {{"partner", "cbsnsite"},
                             {"edition", *video_id},
                             {"type", "live"}});
    if (!rundown) throw ExtractorError("Unable to download rundown JSON");
    const Value* data = nullptr;
    if (const Value* navigation = jget(*rundown, "navigation");
        navigation && navigation->is_object()) {
        if (const Value* arr = jget(*navigation, "data");
            arr && arr->is_array() && !arr->as_array().empty() &&
            arr->as_array()[0].is_object()) {
            data = &arr->as_array()[0];
        }
    }
    Value empty = Value::object({});
    const Value& item = data ? *data : empty;
    std::optional<std::string> video_url;
    if (auto dai = jstr(item, "videoUrlDAI")) video_url = url_or_none(*dai);
    if (!video_url) {
        if (const Value* base_obj = jget(item, "videoUrl");
            base_obj && base_obj->is_object()) {
            if (auto base = jstr(*base_obj, "base")) video_url = url_or_none(*base);
        }
    }
    if (!video_url) throw UserNotLive(*video_id);
    M3u8Opts o;
    o.ext = std::string("mp4");
    o.m3u8_id = std::string("hls");
    auto [formats, subtitles] = ctx.m3u8_formats_and_subtitles(*video_url, *video_id, o);
    Value out = Value::object({});
    out.set("id", Value(*video_id));
    Value fmt_arr = Value::array({});
    for (auto& f : formats) fmt_arr.as_array().push_back(f);
    out.set("formats", fmt_arr);
    out.set("subtitles", subtitles);
    out.set("is_live", Value(true));
    set_opt(out, "title", jstr(item, "headline"));
    set_opt(out, "description", jstr(item, "rundown_slug"));
    if (const Value* images = jget(item, "images"); images && images->is_object()) {
        std::optional<std::string> thumbnail;
        if (auto img = jstr(*images, "thumbnail_url_hd"))
            thumbnail = url_or_none(*img);
        set_opt(out, "thumbnail", thumbnail);
    }
    return out;
}

IE_CLASS(CBSLocalLiveIE, "CBSLocalLive",
         R"RE(https?://(?:www\.)?cbsnews\.com/(?P<id>)RE" + cbs_locale_re() +
             R"RE()/(?:live)/?(?:[?#]|$))RE")
    std::string locale = match_id(url).value_or("");
    std::optional<std::string> video_id;
    for (const auto& [name, code] : cbs_locales()) {
        if (name == locale && code) video_id = "CBSN-" + *code;
    }
    return cbs_live_extract(ctx, video_id);
IE_END

IE_CLASS(CBSNewsLiveIE, "cbsnews:live",
         R"RE(https?://(?:www\.)?cbsnews\.com/live/?(?:[?#]|$))RE")
    (void)url;
    return cbs_live_extract(ctx, std::string("CBSN-US"));
IE_END

IE_CLASS(CBSNewsLiveVideoIE, "cbsnews:livevideo",
         R"RE(https?://(?:www\.)?cbsnews\.com/live/video/(?P<id>[^/?#]+))RE")
    std::string display_id = match_id(url).value_or("");
    auto video_info = ctx.json("http://feeds.cbsn.cbsnews.com/rundown/story",
                               display_id, true, std::nullopt,
                               {{"device", "desktop"}, {"dvr_slug", display_id}});
    if (!video_info) throw ExtractorError("Unable to download video JSON");
    Value out = Value::object({});
    out.set("id", Value(display_id));
    out.set("display_id", Value(display_id));
    Value fmt_arr = Value::array({});
    // Python: video_info['url'] (KeyError when absent).
    auto akamai_url = jstr(*video_info, "url");
    if (!akamai_url) throw ExtractorError("Unable to extract video URL");
    for (auto& f : ctx.akamai_formats(*akamai_url, display_id))
        fmt_arr.as_array().push_back(f);
    out.set("formats", fmt_arr);
    set_opt(out, "title", jstr(*video_info, "headline"));
    std::optional<std::string> thumbnail;
    if (auto img = jstr(*video_info, "thumbnail_url_hd"))
        thumbnail = url_or_none(*img);
    set_opt(out, "thumbnail", thumbnail);
    if (const Value* dur = jget(*video_info, "segmentDur")) {
        if (auto parsed = parse_duration(*dur)) out.set("duration", Value(*parsed));
    }
    return out;
IE_END

// =====================================================================
// neteasemusic.py
// =====================================================================

const char* kNetEaseApiBase = "http://music.163.com/api/";

// NetEaseMusicBaseIE._create_eapi_cipher. The AES key and separator
// are protocol constants from upstream (obfuscation, not credentials).
std::string netease_eapi_cipher(const std::string& api_path, const Value& query_body,
                                const Value& cookies) {
    Value body = query_body.deep_copy();
    body.set("header", cookies);
    std::string request_text = body.dump();
    std::string message = "nobody" + api_path + "use" + request_text + "md5forencrypt";
    std::string digest = md5_hex(message);
    std::string plain = api_path + "-36cd479b6b5-" + request_text +
                        "-36cd479b6b5-" + digest;
    List data(plain.begin(), plain.end());
    data = pkcs7_padding(data);
    const char* key_text = "e82ckenh8dichen8";
    List key(key_text, key_text + std::strlen(key_text));
    List encrypted = aes_ecb_encrypt(data, key);
    static const char* hex = "0123456789ABCDEF";
    std::string out = "params=";
    for (uint8_t b : encrypted) {
        out += hex[b >> 4];
        out += hex[b & 15];
    }
    return out;
}

// NetEaseMusicBaseIE._download_eapi_json.
// Deviations: no cookie store in ExtractContext, so the MUSIC_U login
// cookie is never sent; no _x_forwarded_for_ip, so no X-Real-IP
// header; requestId's random suffix is fixed to 0000.
Value netease_download_eapi_json(ExtractContext& ctx, const std::string& path,
                                 const std::string& video_id, const Value& query_body) {
    long long now_ms = static_cast<long long>(std::time(nullptr)) * 1000;
    Value cookies = Value::object({
        {"osver", Value("undefined")},
        {"deviceId", Value("undefined")},
        {"appver", Value("8.0.0")},
        {"versioncode", Value("140")},
        {"mobilename", Value("undefined")},
        {"buildver", Value("1623435496")},
        {"resolution", Value("1920x1080")},
        {"__csrf", Value("")},
        {"os", Value("pc")},
        {"channel", Value("undefined")},
        {"requestId", Value(std::to_string(now_ms) + "_0000")},
    });
    std::string cookie_header;
    for (const auto& [k, v] : cookies.as_object()) {
        if (!cookie_header.empty()) cookie_header += "; ";
        cookie_header += k + "=" + v.as_string();
    }
    auto json = download_json(
        ctx.fetch, "https://interface3.music.163.com/eapi" + path, video_id,
        std::nullopt, true, netease_eapi_cipher("/api" + path, query_body, cookies),
        {{"Referer", "https://music.163.com"}, {"Cookie", cookie_header}}, {},
        nullptr, ctx.warn);
    if (!json) throw ExtractorError("Unable to download eapi JSON");
    return *json;
}

Value netease_call_player_api(ExtractContext& ctx, const std::string& song_id,
                              const std::string& level) {
    return netease_download_eapi_json(
        ctx, "/song/enhance/player/url/v1", song_id,
        Value::object({{"ids", Value("[" + song_id + "]")},
                       {"level", Value(level)},
                       {"encodeType", Value("flac")}}));
}

// NetEaseMusicBaseIE._extract_formats
Value netease_extract_formats(ExtractContext& ctx, const Value& info) {
    static const char* kLevels[] = {"standard", "higher", "exhigh", "lossless",
                                    "hires",    "jyeffect", "jymaster", "sky"};
    std::string song_id = jstr_or_num(info, "id").value_or("");
    Value formats = Value::array({});
    for (const char* level_c : kLevels) {
        std::string level = level_c;
        Value response = netease_call_player_api(ctx, song_id, level);
        const Value* song = nullptr;
        if (const Value* data = jget(response, "data");
            data && data->is_array()) {
            for (const auto& entry : data->as_array()) {
                if (!entry.is_object()) continue;
                if (auto u = jstr(entry, "url"); u && url_or_none(*u)) {
                    song = &entry;
                    break;
                }
            }
        }
        if (!song) break;  // removed or geo-restricted
        std::optional<std::string> actual_level = jstr(*song, "level");
        if (actual_level && *actual_level != level) {
            if (level == "lossless" || level == "jymaster") break;
            continue;
        }
        Value format = Value::object({});
        format.set("url", Value(jstr(*song, "url").value_or("")));
        format.set("format_id", Value(level));
        format.set("vcodec", Value("none"));
        set_opt(format, "ext", jstr(*song, "type"));
        set_opt_ll(format, "abr", int_scaled(jget(*song, "br"), 1000));
        set_opt_ll(format, "filesize", int_scaled(jget(*song, "size")));
        formats.as_array().push_back(format);
        if (!actual_level) break;  // only one level (netease:program)
    }
    if (formats.as_array().empty()) {
        throw GeoRestrictedError(
            "No media links found; possibly due to geo restriction", {"CN"});
    }
    return formats;
}

// NetEaseMusicBaseIE._query_api
Value netease_query_api(ExtractContext& ctx, const std::string& endpoint,
                        const std::string& video_id) {
    auto result = ctx.json(std::string(kNetEaseApiBase) + endpoint, video_id, true,
                           std::nullopt, {}, {{"Referer", kNetEaseApiBase}});
    if (!result) throw ExtractorError("Unable to download API JSON");
    std::optional<long long> code;
    if (const Value* c = jget(*result, "code"); c && c->is_number())
        code = static_cast<long long>(c->as_number());
    std::string message = jstr(*result, "message").value_or("");
    if (code && *code == -462) {
        // raise_login_required; upstream appends the cookies FAQ hint.
        throw ExtractorError("Login required to download: " + message, true);
    }
    if (!code || *code != 200) {
        throw ExtractorError("Failed to get meta info: " +
                             (code ? std::to_string(*code) : std::string("None")) +
                             " " + message);
    }
    return *result;
}

// NetEaseMusicBaseIE._get_entries
Value netease_get_entries(const Value* songs_data) {
    Value entries = Value::array({});
    if (!songs_data || !songs_data->is_array()) return entries;
    for (const auto& song : songs_data->as_array()) {
        if (!song.is_object()) continue;
        const Value* id = jget(song, "id");
        if (!id || !int_or_none(*id)) continue;
        std::string song_id = str_or_none(*id).value_or("");
        entries.as_array().push_back(url_result(
            "http://music.163.com/#/song?id=" + song_id,
            std::string("NetEaseMusic"), song_id, jstr(song, "name")));
    }
    return entries;
}

// NetEaseMusicIE._process_lyrics (nullopt when no lyrics)
std::optional<Value> netease_process_lyrics(const Value& lyrics_info) {
    std::optional<std::string> original, translated;
    if (const Value* lrc = jget(lyrics_info, "lrc"); lrc && lrc->is_object())
        original = jstr(*lrc, "lyric");
    if (const Value* tlyric = jget(lyrics_info, "tlyric");
        tlyric && tlyric->is_object())
        translated = jstr(*tlyric, "lyric");
    if (!original || original->empty() ||
        *original == "[99:00.00]纯音乐，请欣赏\n") {
        return std::nullopt;
    }
    auto lyric_entry = [](const std::string& data) {
        return Value::array({Value::object(
            {{"data", Value(data)}, {"ext", Value("lrc")}})});
    };
    if (!translated || translated->empty()) {
        return Value::object({{"lyrics", lyric_entry(*original)}});
    }
    auto collect = [](const std::string& lrc) {
        std::vector<std::pair<std::string, std::string>> out;
        for (auto& m : findall_regex(
                 R"RE(\[([0-9]{2}):([0-9]{2})[:.]([0-9]{2,})\]([^\n]+))RE", lrc)) {
            out.push_back({"[" + m[1] + ":" + m[2] + "." + m[3] + "]", m[4]});
        }
        return out;
    };
    std::map<std::string, std::string> translation;
    for (const auto& [ts, text] : collect(*translated)) translation[ts] = text;
    std::vector<std::string> merged_lines;
    for (const auto& [ts, text] : collect(*original)) {
        std::optional<std::string> trans;
        if (translation.count(ts)) trans = translation[ts];
        merged_lines.push_back(join_nonempty({ts + text, trans}, " / "));
    }
    return Value::object({{"lyrics_merged", lyric_entry(join_strings(merged_lines, "\n"))},
                          {"lyrics", lyric_entry(*original)},
                          {"lyrics_translated", lyric_entry(*translated)}});
}

IE_CLASS(NetEaseMusicIE, "netease:song",
         R"RE(https?://(?:y\.)?music\.163\.com/(?:[#m]/)?song\?.*?\bid=(?P<id>[0-9]+))RE")
    std::string song_id = match_id(url).value_or("");
    Value detail = netease_query_api(
        ctx, "song/detail?id=" + song_id + "&ids=%5B" + song_id + "%5D", song_id);
    const Value* songs = jget(detail, "songs");
    if (!songs || !songs->is_array() || songs->as_array().empty())
        throw ExtractorError("Unable to extract song info");
    const Value& info = songs->as_array()[0];
    Value formats = netease_extract_formats(ctx, info);
    Value lyrics_info = netease_query_api(
        ctx, "song/lyric?id=" + song_id + "&lv=-1&tv=-1", song_id);
    auto lyrics = netease_process_lyrics(lyrics_info);

    Value out = Value::object({});
    out.set("id", Value(song_id));
    out.set("formats", formats);
    std::vector<std::string> alt_names = str_list(jget(info, "transNames"));
    for (const auto& alias : str_list(jget(info, "alias")))
        alt_names.push_back(alias);
    out.set("alt_title", alt_names.empty()
                             ? Value()
                             : Value(join_strings(alt_names, "/")));
    auto creators = str_list(jget(info, "artists"), "name");
    out.set("creators", creators.empty() ? Value() : str_array(creators));
    const Value* album = jget(info, "album");
    std::vector<std::string> album_artists;
    if (album && album->is_object())
        album_artists = str_list(jget(*album, "artists"), "name");
    out.set("album_artists",
            album_artists.empty() ? Value() : str_array(album_artists));
    if (lyrics) {
        std::optional<std::string> description;
        for (const char* key : {"lyrics_merged", "lyrics"}) {
            if (const Value* arr = jget(*lyrics, key);
                arr && arr->is_array() && !arr->as_array().empty()) {
                description = jstr(arr->as_array()[0], "data");
                if (description) break;
            }
        }
        set_opt(out, "description", description);
        out.set("subtitles", *lyrics);
    }
    set_opt(out, "title", jstr(info, "name"));
    if (album && album->is_object()) {
        set_opt_ll(out, "timestamp", int_scaled(jget(*album, "publishTime"), 1000));
        std::optional<std::string> thumbnail;
        if (auto pic = jstr(*album, "picUrl")) thumbnail = url_or_none(*pic);
        set_opt(out, "thumbnail", thumbnail);
        set_opt(out, "album", jstr(*album, "name"));
    }
    set_opt_ll(out, "duration", int_scaled(jget(info, "duration"), 1000));
    set_opt_ll(out, "average_rating", int_scaled(jget(info, "score")));
    return out;
IE_END

IE_CLASS(NetEaseMusicAlbumIE, "netease:album",
         R"RE(https?://music\.163\.com/(?:#/)?album\?id=(?P<id>[0-9]+))RE")
    std::string album_id = match_id(url).value_or("");
    auto webpage = ctx.webpage("https://music.163.com/album?id=" + album_id, album_id);
    if (!webpage) throw ExtractorError("Unable to download webpage");
    Value songs = search_json(
        R"RE(<textarea[^>]+\bid="song-list-pre-data"[^>]*>)RE", *webpage, "metainfo",
        album_id, R"RE(</textarea>)RE", R"RE(\[(?s:.+)\])RE", true, std::nullopt,
        nullptr, ctx.warn);
    auto title = og_search_property({"title"}, *webpage, std::string("title"),
                                    nonfatal_opts(ctx));
    auto description = html_rx_opt(
        ctx,
        {R"RE(<div[^>]+\bid="album-desc-more"[^>]*>(.*?)</div>)RE",
         R"RE(<div[^>]+\bid="album-desc-dot"[^>]*>(.*?)</div>)RE"},
        *webpage, "description");
    auto thumbnail = og_search_property({"image"}, *webpage, std::string("thumbnail"),
                                        nonfatal_opts(ctx));
    auto release_date = html_search_meta({"music:release_date"}, *webpage,
                                         std::string("date"), nonfatal_opts(ctx));
    Value extra = Value::object({});
    extra.set("thumbnail", str_or_null(thumbnail));
    extra.set("upload_date",
              str_or_null(release_date ? unified_strdate(*release_date)
                                       : std::nullopt));
    return playlist_result(netease_get_entries(&songs), album_id, title, description,
                           false, extra);
IE_END

IE_CLASS(NetEaseMusicSingerIE, "netease:singer",
         R"RE(https?://music\.163\.com/(?:#/)?artist\?id=(?P<id>[0-9]+))RE")
    std::string singer_id = match_id(url).value_or("");
    Value info = netease_query_api(ctx, "artist/" + singer_id + "?id=" + singer_id,
                                   singer_id);
    const Value* artist = jget(info, "artist");
    std::optional<std::string> artist_name;
    std::vector<std::optional<std::string>> aliases;
    if (artist && artist->is_object()) {
        artist_name = jstr(*artist, "name");
        // traverse ('trans', ('alias', ...)) collects both, in order.
        if (auto trans = jstr(*artist, "trans")) aliases.push_back(trans);
        for (const auto& alias : str_list(jget(*artist, "alias")))
            aliases.push_back(alias);
    }
    std::string name = join_nonempty(
        {artist_name, join_nonempty(aliases, ";")}, " - ");
    return playlist_result(netease_get_entries(jget(info, "hotSongs")), singer_id,
                           name);
IE_END

IE_CLASS(NetEaseMusicListIE, "netease:playlist",
         R"RE(https?://music\.163\.com/(?:#/)?(?:playlist|discover/toplist)\?id=(?P<id>[0-9]+))RE")
    std::string list_id = match_id(url).value_or("");
    Value info = netease_download_eapi_json(
        ctx, "/v3/playlist/detail", list_id,
        Value::object({{"id", Value(list_id)},
                       {"t", Value("-1")},
                       {"n", Value("500")},
                       {"s", Value("0")}}));
    const Value* playlist = jget(info, "playlist");
    Value empty = Value::object({});
    const Value& pl = playlist && playlist->is_object() ? *playlist : empty;
    Value metainfo = Value::object({});
    set_opt(metainfo, "title", jstr(pl, "name"));
    set_opt(metainfo, "description", jstr(pl, "description"));
    auto tags = str_list(jget(pl, "tags"));
    if (!tags.empty()) metainfo.set("tags", str_array(tags));
    if (const Value* creator = jget(pl, "creator");
        creator && creator->is_object()) {
        set_opt(metainfo, "uploader", jstr(*creator, "nickname"));
        set_opt(metainfo, "uploader_id", jstr_or_num(*creator, "userId"));
    }
    set_opt_ll(metainfo, "timestamp", int_scaled(jget(pl, "updateTime"), 1000));
    if (const Value* special = jget(pl, "specialType");
        special && special->is_number() && special->as_number() == 10) {
        std::string title = jstr(metainfo, "title").value_or("");
        std::optional<std::string> date;
        if (const Value* ts = jget(metainfo, "timestamp"); ts && ts->is_number())
            date = strftime_or_none(static_cast<long long>(ts->as_number()),
                                    "%Y-%m-%d");
        metainfo.set("title", Value(title + " " + date.value_or("")));
    }
    Value extra = metainfo.deep_copy();
    auto title = jstr(metainfo, "title");
    auto description = jstr(metainfo, "description");
    extra.erase("title");
    extra.erase("description");
    return playlist_result(netease_get_entries(jget(pl, "tracks")), list_id, title,
                           description, false, extra);
IE_END

IE_CLASS(NetEaseMusicMvIE, "netease:mv",
         R"RE(https?://music\.163\.com/(?:#/)?mv\?id=(?P<id>[0-9]+))RE")
    std::string mv_id = match_id(url).value_or("");
    Value detail = netease_query_api(ctx, "mv/detail?id=" + mv_id + "&type=mp4", mv_id);
    const Value* data = jget(detail, "data");
    if (!data || !data->is_object()) throw ExtractorError("Unable to extract MV info");
    const Value& info = *data;
    Value formats = Value::array({});
    if (const Value* brs = jget(info, "brs"); brs && brs->is_object()) {
        for (const auto& [br, mv_url] : brs->as_object()) {
            Value format = Value::object({});
            format.set("url", mv_url);
            format.set("ext", Value("mp4"));
            format.set("format_id", Value(br + "p"));
            format.set("height", ll_or_null(int_or_none(Value(br))));
            formats.as_array().push_back(format);
        }
    }
    Value out = Value::object({});
    out.set("id", Value(mv_id));
    out.set("formats", formats);
    auto creators = str_list(jget(info, "artists"), "name");
    if (!creators.empty()) {
        out.set("creators", str_array(creators));
    } else {
        Value fallback = Value::array({});
        fallback.as_array().push_back(str_or_null(jstr(info, "artistName")));
        out.set("creators", fallback);
    }
    set_opt(out, "title", jstr(info, "name"));
    // (('desc', 'briefDesc'), {str}, filter) with get_all=False.
    std::optional<std::string> description;
    for (const char* key : {"desc", "briefDesc"}) {
        if (auto v = jstr(info, key); v && !v->empty()) {
            description = v;
            break;
        }
    }
    set_opt(out, "description", description);
    if (auto publish = jstr(info, "publishTime"))
        set_opt(out, "upload_date", unified_strdate(*publish));
    std::optional<std::string> thumbnail;
    if (auto cover = jstr(info, "cover")) thumbnail = url_or_none(*cover);
    set_opt(out, "thumbnail", thumbnail);
    set_opt_ll(out, "duration", int_scaled(jget(info, "duration"), 1000));
    set_opt_ll(out, "view_count", int_scaled(jget(info, "playCount")));
    set_opt_ll(out, "like_count", int_scaled(jget(info, "likeCount")));
    set_opt_ll(out, "comment_count", int_scaled(jget(info, "commentCount")));
    return out;
IE_END

IE_CLASS(NetEaseMusicProgramIE, "netease:program",
         R"RE(https?://music\.163\.com/(?:#/)?(?:dj|program)\?id=(?P<id>[0-9]+))RE")
    std::string program_id = match_id(url).value_or("");
    Value detail = netease_query_api(ctx, "dj/program/detail?id=" + program_id,
                                     program_id);
    const Value* program = jget(detail, "program");
    if (!program || !program->is_object())
        throw ExtractorError("Unable to extract program info");
    const Value& info = *program;
    Value metainfo = Value::object({});
    set_opt(metainfo, "title", jstr(info, "name"));
    set_opt(metainfo, "description", jstr(info, "description"));
    if (const Value* dj = jget(info, "dj"); dj && dj->is_object())
        set_opt(metainfo, "creator", jstr(*dj, "brand"));
    std::optional<std::string> thumbnail;
    if (auto cover = jstr(info, "coverUrl")) thumbnail = url_or_none(*cover);
    set_opt(metainfo, "thumbnail", thumbnail);
    set_opt_ll(metainfo, "timestamp", int_scaled(jget(info, "createTime"), 1000));

    const Value* main_song = jget(info, "mainSong");
    Value empty = Value::object({});
    const Value& main = main_song && main_song->is_object() ? *main_song : empty;
    const Value* songs = jget(info, "songs");
    bool has_songs = songs && songs->is_array() && !songs->as_array().empty();
    std::optional<std::string> playlist_id;
    if (has_songs) playlist_id = program_id;
    if (!yes_playlist(ctx.params, playlist_id, jstr_or_num(main, "id"), Value(),
                      "program", "song", ctx.screen)) {
        Value out = Value::object({});
        out.set("id", Value(jstr_or_num(main, "id").value_or("")));
        out.set("formats", netease_extract_formats(ctx, main));
        set_opt_ll(out, "duration", int_scaled(jget(main, "duration"), 1000));
        return merge_over(out, metainfo);
    }
    Value all_songs = Value::array({});
    all_songs.as_array().push_back(main);
    if (songs && songs->is_array()) {
        for (const auto& song : songs->as_array())
            all_songs.as_array().push_back(song);
    }
    Value extra = metainfo.deep_copy();
    auto title = jstr(metainfo, "title");
    auto description = jstr(metainfo, "description");
    extra.erase("title");
    extra.erase("description");
    return playlist_result(netease_get_entries(&all_songs), program_id, title,
                           description, false, extra);
IE_END

IE_CLASS(NetEaseMusicDjRadioIE, "netease:djradio",
         R"RE(https?://music\.163\.com/(?:#/)?djradio\?id=(?P<id>[0-9]+))RE")
    std::string dj_id = match_id(url).value_or("");
    const long long kPageSize = 1000;
    Value metainfo = Value::object({});
    Value entries = Value::array({});
    for (long long offset = 0;; offset += kPageSize) {
        Value info = netease_query_api(
            ctx,
            "dj/program/byradio?asc=false&limit=" + std::to_string(kPageSize) +
                "&radioId=" + dj_id + "&offset=" + std::to_string(offset),
            dj_id);
        const Value* programs = jget(info, "programs");
        if (programs && programs->is_array()) {
            for (const auto& program : programs->as_array()) {
                if (!program.is_object()) continue;
                auto program_id = jstr_or_num(program, "id");
                entries.as_array().push_back(url_result(
                    "http://music.163.com/#/program?id=" + program_id.value_or(""),
                    std::string("NetEaseMusicProgram"), program_id,
                    jstr(program, "name")));
            }
        }
        if (metainfo.as_object().empty() && programs && programs->is_array() &&
            !programs->as_array().empty() && programs->as_array()[0].is_object()) {
            if (const Value* radio = jget(programs->as_array()[0], "radio");
                radio && radio->is_object()) {
                set_opt(metainfo, "title", jstr(*radio, "name"));
                set_opt(metainfo, "description", jstr(*radio, "desc"));
            }
        }
        const Value* more = jget(info, "more");
        if (!more || !more->truthy()) break;
    }
    return playlist_result(entries, dj_id, jstr(metainfo, "title"),
                           jstr(metainfo, "description"));
IE_END

}  // namespace

void register_group35_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out) {
    out.push_back(std::make_shared<NhkVodIE>());
    out.push_back(std::make_shared<NhkVodProgramIE>());
    out.push_back(std::make_shared<NhkForSchoolBangumiIE>());
    out.push_back(std::make_shared<NhkForSchoolSubjectIE>());
    out.push_back(std::make_shared<NhkForSchoolProgramListIE>());
    out.push_back(std::make_shared<NhkRadiruIE>());
    out.push_back(std::make_shared<NhkRadioNewsPageIE>());
    out.push_back(std::make_shared<NhkRadiruLiveIE>());
    out.push_back(std::make_shared<CBSNewsEmbedIE>());
    out.push_back(std::make_shared<CBSNewsIE>());
    out.push_back(std::make_shared<CBSLocalIE>());
    out.push_back(std::make_shared<CBSLocalArticleIE>());
    out.push_back(std::make_shared<CBSLocalLiveIE>());
    out.push_back(std::make_shared<CBSNewsLiveIE>());
    out.push_back(std::make_shared<CBSNewsLiveVideoIE>());
    out.push_back(std::make_shared<NetEaseMusicIE>());
    out.push_back(std::make_shared<NetEaseMusicAlbumIE>());
    out.push_back(std::make_shared<NetEaseMusicSingerIE>());
    out.push_back(std::make_shared<NetEaseMusicListIE>());
    out.push_back(std::make_shared<NetEaseMusicMvIE>());
    out.push_back(std::make_shared<NetEaseMusicProgramIE>());
    out.push_back(std::make_shared<NetEaseMusicDjRadioIE>());
}

}  // namespace ytdlp
