// Literal port of yt_dlp/webvtt.py
//
// The upstream regexes are tempered-greedy ((?:(?!-->)[^\r\n])+
// etc.) and ran over whole subtitle files: std::regex recurses
// per character, so one long cue line overflowed the stack.
// The remaining patterns run on the linear-time engine
// (linear_regex.hpp, anchored match_at); the tempered shapes
// are hand-scanned below (a line not containing "-->").
#include "webvtt.hpp"
#include "infodict.hpp"
#include "linear_regex.hpp"
#include <sstream>

namespace ytdlp {

static long long floor_div(long long a, long long b) {
    long long q = a / b, r = a % b;
    if (r != 0 && ((r < 0) != (b < 0))) --q;
    return q;
}
static long long floor_mod(long long a, long long b) { return a - floor_div(a, b) * b; }

int64_t parse_ts_to_ticks(int64_t h, int64_t m, int64_t s, int64_t ms) {
    return 90 * (h * 3600000LL + m * 60000LL + s * 1000LL + ms);
}
std::string format_ts(int64_t ts) {
    long long msec_total = floor_div(ts + 45, 90);
    long long secs = floor_div(msec_total, 1000), msec = floor_mod(msec_total, 1000);
    long long mins = floor_div(secs, 60); secs = floor_mod(secs, 60);
    long long hrs = floor_div(mins, 60); mins = floor_mod(mins, 60);
    char buf[64];
    std::snprintf(buf, sizeof(buf), "%02lld:%02lld:%02lld.%03lld", hrs, mins, secs, msec);
    return buf;
}
// ---- _MatchParser ----
struct MatchParser {
    const std::string* data;
    size_t pos = 0;
    explicit MatchParser(const std::string& d) : data(&d) {}
    MatchParser(const std::string* d, size_t p) : data(d), pos(p) {}
    bool eof() const { return pos >= data->size(); }
    // Anchored linear-regex match at pos.
    std::optional<RegexMatch> match_re(const LinearRegex& re) const {
        RegexMatch m;
        if (re.match_at(*data, pos, m)) return m;
        return std::nullopt;
    }
    std::optional<RegexMatch> consume_re(const LinearRegex& re) {
        auto m = match_re(re);
        if (m) pos += static_cast<size_t>(m->length());
        return m;
    }
    bool consume_str(const std::string& s) {
        if (data->compare(pos, s.size(), s) == 0) { pos += s.size(); return true; }
        return false;
    }
    // One newline at p: \r\n | \r | \n. Returns its length, or 0.
    size_t nl_len(size_t p) const {
        if (data->compare(p, 2, "\r\n") == 0) return 2;
        if (p < data->size() && ((*data)[p] == '\r' || (*data)[p] == '\n'))
            return 1;
        return 0;
    }
    // _REGEX_NL: \r\n | \r | \n | $ (empty at EOF)
    bool consume_nl() {
        if (size_t len = nl_len(pos)) { pos += len; return true; }
        if (pos >= data->size()) return true; // $ matches empty at EOF
        return false;
    }
    bool consume_blank() { // (?:\r\n|[\r\n])+
        size_t start = pos;
        while (size_t len = nl_len(pos)) pos += len;
        return pos > start;
    }
    void consume_opt_ws() {
        while (pos < data->size() && ((*data)[pos] == ' ' || (*data)[pos] == '\t')) ++pos;
    }
    // A line at p: [content_begin, content_end) plus the newline
    // ending it. Returns (content_end, after_newline), or nullopt
    // when the line has no terminating newline.
    std::optional<std::pair<size_t, size_t>> line_at(size_t p) const {
        size_t e = p;
        while (e < data->size() && (*data)[e] != '\r' && (*data)[e] != '\n')
            ++e;
        size_t len = nl_len(e);
        if (!len) return std::nullopt;
        return std::pair{e, e + len};
    }
    bool contains_arrow(size_t begin, size_t end) const {
        if (end - begin < 3) return false;
        for (size_t i = begin; i + 3 <= end; ++i)
            if (data->compare(i, 3, "-->") == 0) return true;
        return false;
    }
    // ((?:(?!-->)[^\r\n])+(?:\r\n|[\r\n]))* (?:\r\n|[\r\n]) at p:
    // zero or more non-empty arrow-free lines, then a blank line.
    // Returns the position after the blank line, or nullopt.
    // Greedy like the regex: as many lines as possible, but the
    // final blank line must remain -- so scan lines first, then
    // require the blank; on failure give back lines one at a
    // time (a "line" that is empty cannot be given back, so in
    // practice only the greedy split can succeed).
    std::optional<size_t> lines_then_blank(size_t p) const {
        std::vector<size_t> starts{p};
        size_t cur = p;
        while (true) {
            auto line = line_at(cur);
            if (!line || line->first == cur ||
                contains_arrow(cur, line->first))
                break;
            cur = line->second;
            starts.push_back(cur);
        }
        for (size_t k = starts.size(); k-- > 0;) {
            size_t at = starts[k];
            if (size_t len = nl_len(at)) return at + len;
        }
        return std::nullopt;
    }
    MatchParser child() const { return MatchParser(data, pos); }
    void commit_from(const MatchParser& c) { pos = c.pos; }
    [[noreturn]] void fail() const {
        std::string near = data->substr(pos, 100);
        throw ParseError(pos, "'" + near + "'");
    }
};

static const LinearRegex& re_ts() {
    static const LinearRegex r =
        *LinearRegex::compile(R"((?:([0-9]+):)?([0-9]{2}):([0-9]{2})\.([0-9]{3})?)", false);
    return r;
}
static const LinearRegex& re_magic() {
    static const LinearRegex r =
        *LinearRegex::compile("(?:\xEF\xBB\xBF)?WEBVTT([ \t][^\r\n]*)?(?:\r\n|[\r\n])", false);
    return r;
}
static const LinearRegex& re_tsmap_mpegts() {
    static const LinearRegex r = *LinearRegex::compile("MPEGTS:([0-9]+)", false);
    return r;
}
static const LinearRegex& re_tsmap_sep() {
    static const LinearRegex r = *LinearRegex::compile("[ \t]*,[ \t]*", false);
    return r;
}
static const LinearRegex& re_arrow() {
    static const LinearRegex r = *LinearRegex::compile(R"([ \t]+-->[ \t]+)", false);
    return r;
}
static const LinearRegex& re_payload() {
    static const LinearRegex r =
        *LinearRegex::compile(R"([^\r\n]+(?:\r\n|[\r\n])?)", false);
    return r;
}

// (?:(?!-->)[^\r\n])+:(?:(?!-->)[^\r\n])+(?:\r\n|[\r\n])
static std::optional<std::string> consume_meta(MatchParser& p) {
    auto line = p.line_at(p.pos);
    if (!line || p.contains_arrow(p.pos, line->first)) return std::nullopt;
    size_t colon = p.data->find(':', p.pos);
    if (colon == std::string::npos || colon == p.pos ||
        colon + 1 >= line->first)
        return std::nullopt;
    std::string raw = p.data->substr(p.pos, line->second - p.pos);
    p.pos = line->second;
    return raw;
}

// STYLE[ \t]*(?:\r\n|[\r\n]) lines* blank
// REGION[ \t]* lines* blank
// NOTE(?:\r\n|[ \t\r\n]) lines* blank
// where lines* blank is lines_then_blank(). Returns raw text.
static std::optional<std::string> consume_raw_block(MatchParser& p,
                                                    BlockKind kind) {
    const std::string& d = *p.data;
    size_t start = p.pos;
    size_t cur = start;
    if (kind == BlockKind::Style) {
        if (d.compare(cur, 5, "STYLE") != 0) return std::nullopt;
        cur += 5;
        while (cur < d.size() && (d[cur] == ' ' || d[cur] == '\t')) ++cur;
        size_t len = p.nl_len(cur);
        if (!len) return std::nullopt;
        cur += len;
    } else if (kind == BlockKind::Region) {
        if (d.compare(cur, 6, "REGION") != 0) return std::nullopt;
        cur += 6;
        while (cur < d.size() && (d[cur] == ' ' || d[cur] == '\t')) ++cur;
    } else {  // Comment
        if (d.compare(cur, 4, "NOTE") != 0) return std::nullopt;
        cur += 4;
        if (size_t len = p.nl_len(cur)) {
            cur += len;
        } else if (cur < d.size() && (d[cur] == ' ' || d[cur] == '\t')) {
            ++cur;
        } else {
            return std::nullopt;
        }
    }
    auto end = p.lines_then_blank(cur);
    if (!end) return std::nullopt;
    p.pos = *end;
    return d.substr(start, *end - start);
}

// (((?:(?!-->)[^\r\n])+)(?:\r\n|[\r\n])) -- cue identifier line.
static std::optional<std::string> consume_cue_id(MatchParser& p) {
    auto line = p.line_at(p.pos);
    if (!line || line->first == p.pos ||
        p.contains_arrow(p.pos, line->first))
        return std::nullopt;
    std::string id = p.data->substr(p.pos, line->first - p.pos);
    p.pos = line->second;
    return id;
}

// [ \t]+((?:(?!-->)[^\r\n])+)
static std::optional<std::string> consume_settings(MatchParser& p) {
    const std::string& d = *p.data;
    size_t cur = p.pos;
    while (cur < d.size() && (d[cur] == ' ' || d[cur] == '\t')) ++cur;
    if (cur == p.pos) return std::nullopt;
    size_t e = cur;
    while (e < d.size() && d[e] != '\r' && d[e] != '\n') ++e;
    if (e == cur || p.contains_arrow(cur, e)) return std::nullopt;
    std::string settings = d.substr(cur, e - cur);
    p.pos = e;
    return settings;
}

static int64_t group_int(const RegexMatch& m, size_t i) {
    if (i >= m.size() || !m[i].matched) return 0;
    return std::stoll(m[i].str());
}
static std::optional<std::string> group_opt(const RegexMatch& m, size_t i) {
    if (i >= m.size() || !m[i].matched) return std::nullopt;
    return m[i].str();
}
static int64_t parse_ts_match(const RegexMatch& m) {
    return parse_ts_to_ticks(group_int(m, 1), group_int(m, 2), group_int(m, 3), group_int(m, 4));
}
static std::optional<int64_t> int_or_none_str(const std::string& s) {
    try { size_t n = 0; long long v = std::stoll(s, &n); if (n != s.size()) return std::nullopt; return v; }
    catch (...) { return std::nullopt; }
}

static std::pair<std::optional<int64_t>, std::optional<int64_t>>
parse_tsmap(MatchParser& parser) {
    MatchParser p = parser.child();
    std::optional<int64_t> local, mpegts;
    while (true) {
        if (p.consume_str("LOCAL:")) {
            auto mt = p.consume_re(re_ts());
            if (!mt) p.fail();
            local = parse_ts_match(*mt);
        } else {
            auto mm = p.consume_re(re_tsmap_mpegts());
            if (mm) {
                mpegts = int_or_none_str((*mm)[1].str());
                if (!mpegts) p.fail();
            } else p.fail();
        }
        if (p.consume_re(re_tsmap_sep())) continue;
        if (p.consume_nl()) break;
        p.fail();
    }
    parser.commit_from(p);
    return {local, mpegts};
}

static Block parse_magic(MatchParser& parser) {
    MatchParser p = parser.child();
    auto m = p.consume_re(re_magic());
    if (!m) p.fail();
    auto extra = group_opt(*m, 1);
    std::optional<int64_t> local, mpegts;
    std::string meta;
    while (!p.consume_nl()) {
        if (p.consume_str("X-TIMESTAMP-MAP=")) {
            auto pr = parse_tsmap(p);
            local = pr.first; mpegts = pr.second;
            continue;
        }
        auto mm = consume_meta(p);
        if (mm) { meta += *mm; continue; }
        p.fail();
    }
    parser.commit_from(p);
    Block b; b.kind = BlockKind::Magic; b.extra = extra; b.local = local; b.mpegts = mpegts; b.meta = meta;
    return b;
}

static std::optional<Block> parse_raw_block(MatchParser& parser, BlockKind kind) {
    auto raw = consume_raw_block(parser, kind);
    if (!raw) return std::nullopt;
    Block b; b.kind = kind; b.raw = *raw; return b;
}

static std::optional<Block> parse_cue(MatchParser& parser) {
    MatchParser p = parser.child();
    std::optional<std::string> id;
    if (auto mid = consume_cue_id(p)) id = *mid;
    auto m0 = p.consume_re(re_ts());
    if (!m0) return std::nullopt;
    if (!p.consume_re(re_arrow())) return std::nullopt;
    auto m1 = p.consume_re(re_ts());
    if (!m1) return std::nullopt;
    auto settings = consume_settings(p);
    p.consume_opt_ws();
    if (!p.consume_nl()) return std::nullopt;
    int64_t start = parse_ts_match(*m0), end = parse_ts_match(*m1);
    std::string text;
    while (true) {
        auto mp = p.consume_re(re_payload());
        if (!mp) break;
        text += (*mp)[0].str();
    }
    parser.commit_from(p);
    Block b; b.kind = BlockKind::Cue; b.id = id; b.start = start; b.end = end;
    b.settings = settings; b.text = text; return b;
}

void Block::write_into(std::string& out) const {
    if (kind == BlockKind::Magic) {
        out += "WEBVTT";
        if (extra) out += *extra;
        out += "\n";
        if ((local && *local) || (mpegts && *mpegts)) {
            out += "X-TIMESTAMP-MAP=LOCAL:";
            out += format_ts(local ? *local : 0);
            out += ",MPEGTS:";
            out += std::to_string(mpegts ? *mpegts : 0);
            out += "\n";
        }
        if (!meta.empty()) out += meta;
        out += "\n";
        return;
    }
    if (kind == BlockKind::Cue) {
        if (id) { out += *id; out += "\n"; }
        out += format_ts(start); out += " --> "; out += format_ts(end);
        if (settings) { out += " "; out += *settings; }
        out += "\n"; out += text; out += "\n";
        return;
    }
    out += raw;
}

std::string Block::as_json() const {
    std::string o = "{";
    o += "\"id\":"; o += id ? json_escape(*id) : "null";
    o += ",\"start\":" + std::to_string(start);
    o += ",\"end\":" + std::to_string(end);
    o += ",\"text\":" + json_escape(text);
    o += ",\"settings\":"; o += settings ? json_escape(*settings) : "null";
    o += "}"; return o;
}

bool Block::hinges(const Block& o) const {
    if (text != o.text) return false;
    if (settings != o.settings) return false;
    return start <= end && end == o.start && o.start <= o.end;
}
bool Block::operator==(const Block& o) const {
    return kind == o.kind && id == o.id && start == o.start && end == o.end &&
           text == o.text && settings == o.settings;
}

// Minimal JSON object parser for CueBlock.as_json shape.
static std::string json_parse_string(const std::string& s, size_t& p) {
    // s[p] == '"'
    ++p; std::string o;
    while (p < s.size()) {
        char c = s[p++];
        if (c == '"') break;
        if (c == '\\' && p < s.size()) {
            char e = s[p++];
            switch (e) {
                case 'n': o += '\n'; break; case 'r': o += '\r'; break; case 't': o += '\t'; break;
                case 'b': o += '\b'; break; case 'f': o += '\f'; break; case '/': o += '/'; break;
                case '\\': o += '\\'; break; case '"': o += '"'; break;
                case 'u': {
                    unsigned cp = std::stoul(s.substr(p, 4), nullptr, 16); p += 4;
                    if (cp >= 0xD800 && cp <= 0xDBFF && p + 6 <= s.size() && s[p] == '\\' && s[p+1] == 'u') {
                        unsigned lo = std::stoul(s.substr(p + 2, 4), nullptr, 16); p += 6;
                        cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                    }
                    if (cp < 0x80) o += (char)cp;
                    else if (cp < 0x800) { o += (char)(0xC0 | (cp >> 6)); o += (char)(0x80 | (cp & 0x3F)); }
                    else if (cp < 0x10000) { o += (char)(0xE0 | (cp >> 12)); o += (char)(0x80 | ((cp >> 6) & 0x3F)); o += (char)(0x80 | (cp & 0x3F)); }
                    else { o += (char)(0xF0 | (cp >> 18)); o += (char)(0x80 | ((cp >> 12) & 0x3F)); o += (char)(0x80 | ((cp >> 6) & 0x3F)); o += (char)(0x80 | (cp & 0x3F)); }
                    break;
                }
                default: o += e; break;
            }
        } else o += c;
    }
    return o;
}
Block Block::from_json(const std::string& json) {
    Block b; b.kind = BlockKind::Cue;
    size_t p = 0;
    auto skip = [&]{ while (p < json.size() && (json[p]==' '||json[p]=='\n'||json[p]=='\t'||json[p]=='\r')) ++p; };
    skip(); if (p < json.size() && json[p] == '{') ++p;
    while (p < json.size()) {
        skip(); if (p < json.size() && json[p] == '}') break;
        std::string key = json_parse_string(json, p);
        skip(); if (p < json.size() && json[p] == ':') ++p; skip();
        if (p < json.size() && json[p] == '"') {
            std::string v = json_parse_string(json, p);
            if (key == "id") b.id = v; else if (key == "text") b.text = v; else if (key == "settings") b.settings = v;
        } else if (json.compare(p, 4, "null") == 0) {
            p += 4;
            if (key == "id") b.id = std::nullopt; else if (key == "settings") b.settings = std::nullopt;
        } else {
            size_t e = json.find_first_of(",}", p);
            long long v = std::stoll(json.substr(p, e - p));
            if (key == "start") b.start = v; else if (key == "end") b.end = v;
            p = e;
        }
        skip(); if (p < json.size() && json[p] == ',') { ++p; continue; }
        break;
    }
    return b;
}

std::vector<Block> parse_fragment(const std::string& frag) {
    MatchParser parser(frag);
    std::vector<Block> out;
    out.push_back(parse_magic(parser));
    while (!parser.eof()) {
        if (parser.consume_blank()) continue;
        auto b = parse_raw_block(parser, BlockKind::Region);
        if (b) { out.push_back(*b); continue; }
        b = parse_raw_block(parser, BlockKind::Style);
        if (b) { out.push_back(*b); continue; }
        b = parse_raw_block(parser, BlockKind::Comment);
        if (b) { out.push_back(*b); continue; }
        break;
    }
    while (!parser.eof()) {
        if (parser.consume_blank()) continue;
        auto b = parse_raw_block(parser, BlockKind::Comment);
        if (b) { out.push_back(*b); continue; }
        auto c = parse_cue(parser);
        if (c) { out.push_back(*c); continue; }
        parser.fail();
    }
    return out;
}
std::vector<Block> parse_fragment_bytes(const std::vector<uint8_t>& frag) {
    return parse_fragment(std::string(frag.begin(), frag.end()));
}

} // namespace ytdlp
