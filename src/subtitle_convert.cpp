#include "subtitle_convert.hpp"

#include <cctype>
#include <cmath>
#include <cstdio>
#include <vector>

#include "utils_parse.hpp"  // dfxp2srt, srt/ass timecodes

namespace ytdlp {
namespace {

struct Cue {
    double start = 0;
    double end = 0;
    std::vector<std::string> lines;
};

// A hostile subtitle must not amplify: cap cues well above any real
// file (a 3-hour film at one cue/second is ~10k).
constexpr size_t kMaxCues = 2000000;

std::string trim(const std::string& s) {
    size_t b = s.find_first_not_of(" \t\r\n");
    if (b == std::string::npos) return "";
    return s.substr(b, s.find_last_not_of(" \t\r\n") - b + 1);
}

std::vector<std::string> split_lines(const std::string& data) {
    std::vector<std::string> lines;
    std::string cur;
    for (size_t i = 0; i < data.size(); ++i) {
        char c = data[i];
        if (c == '\r') {
            if (i + 1 < data.size() && data[i + 1] == '\n') ++i;
            lines.push_back(cur);
            cur.clear();
        } else if (c == '\n') {
            lines.push_back(cur);
            cur.clear();
        } else {
            cur += c;
        }
    }
    lines.push_back(cur);
    return lines;
}

// "HH:MM:SS.mmm" / "MM:SS.mmm" (comma also accepted, SRT style).
bool parse_timestamp(const std::string& tok, double* out) {
    std::string t = trim(tok);
    if (t.empty() || t.size() > 32) return false;
    std::vector<double> parts;
    size_t pos = 0;
    while (pos <= t.size()) {
        size_t colon = t.find(':', pos);
        std::string part = t.substr(pos, colon - pos);
        if (part.empty()) return false;
        for (char& c : part)
            if (c == ',') c = '.';
        char* endp = nullptr;
        double v = std::strtod(part.c_str(), &endp);
        if (!endp || *endp != '\0' || !std::isfinite(v) || v < 0)
            return false;
        parts.push_back(v);
        if (colon == std::string::npos) break;
        pos = colon + 1;
    }
    if (parts.size() == 2)
        *out = parts[0] * 60 + parts[1];
    else if (parts.size() == 3)
        *out = parts[0] * 3600 + parts[1] * 60 + parts[2];
    else
        return false;
    return std::isfinite(*out) && *out <= 1e9;
}

// "start --> end [settings...]"
bool parse_timing_line(const std::string& line, double* start, double* end) {
    size_t arrow = line.find("-->");
    if (arrow == std::string::npos) return false;
    if (!parse_timestamp(line.substr(0, arrow), start)) return false;
    std::string rest = trim(line.substr(arrow + 3));
    size_t sp = rest.find_first_of(" \t");
    return parse_timestamp(rest.substr(0, sp), end);
}

std::vector<Cue> parse_cues(const std::string& data, bool is_vtt) {
    std::string body = data;
    // Strip UTF-8 BOM.
    if (body.compare(0, 3, "\xEF\xBB\xBF") == 0) body.erase(0, 3);
    auto lines = split_lines(body);
    std::vector<Cue> cues;
    size_t i = 0;
    if (is_vtt) {
        // Skip the WEBVTT header block.
        if (!lines.empty() && lines[0].rfind("WEBVTT", 0) == 0) {
            while (i < lines.size() && !trim(lines[i]).empty()) ++i;
        }
    }
    while (i < lines.size() && cues.size() < kMaxCues) {
        // Skip blank lines between blocks.
        while (i < lines.size() && trim(lines[i]).empty()) ++i;
        if (i >= lines.size()) break;
        // Collect one block (until a blank line).
        size_t block_start = i;
        while (i < lines.size() && !trim(lines[i]).empty()) ++i;
        // Find the timing line within the block (cue id / SRT index
        // may precede it; NOTE/STYLE/REGION blocks have none).
        for (size_t j = block_start; j < i; ++j) {
            double start = 0, end = 0;
            if (!parse_timing_line(lines[j], &start, &end)) continue;
            Cue cue;
            cue.start = start;
            cue.end = end;
            for (size_t k = j + 1; k < i; ++k) cue.lines.push_back(lines[k]);
            if (!cue.lines.empty()) cues.push_back(std::move(cue));
            break;
        }
    }
    return cues;
}

std::string decode_entities(const std::string& s) {
    std::string out;
    for (size_t i = 0; i < s.size();) {
        if (s[i] != '&') { out += s[i++]; continue; }
        size_t semi = s.find(';', i);
        if (semi == std::string::npos || semi - i > 10) {
            out += s[i++];
            continue;
        }
        std::string ent = s.substr(i + 1, semi - i - 1);
        if (ent == "amp") out += '&';
        else if (ent == "lt") out += '<';
        else if (ent == "gt") out += '>';
        else if (ent == "quot") out += '"';
        else if (ent == "apos") out += '\'';
        else if (ent == "nbsp") out += ' ';
        else { out.append(s, i, semi - i + 1); }
        i = semi + 1;
    }
    return out;
}

// Keep <b>/<i>/<u>, drop every other tag but keep its text.
// mode: 0 = SRT/VTT markup, 1 = ASS override tags.
std::string convert_markup(const std::string& line, int mode) {
    std::string out;
    for (size_t i = 0; i < line.size();) {
        if (line[i] != '<') {
            // Literal braces would start an override block in ASS.
            if (mode == 1 && (line[i] == '{' || line[i] == '}')) out += '\\';
            out += line[i++];
            continue;
        }
        size_t gt = line.find('>', i);
        if (gt == std::string::npos) { out += line[i++]; continue; }
        std::string tag = trim(line.substr(i + 1, gt - i - 1));
        bool closing = !tag.empty() && tag[0] == '/';
        std::string name = closing ? tag.substr(1) : tag;
        size_t sp = name.find_first_of(" \t.");
        name = name.substr(0, sp);
        for (char& c : name)
            c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        if (name == "b" || name == "i" || name == "u") {
            if (mode == 0) {
                out += closing ? "</" + name + ">" : "<" + name + ">";
            } else {
                out += "{\\" + name + (closing ? "0}" : "1}");
            }
        }
        i = gt + 1;
    }
    return decode_entities(out);
}

std::string vtt_timestamp(double seconds) {
    long long ms = std::llround(seconds * 1000);
    if (ms < 0) ms = 0;
    long long h = ms / 3600000, m = (ms / 60000) % 60,
              s = (ms / 1000) % 60, milli = ms % 1000;
    char buf[40];
    if (h > 0)
        std::snprintf(buf, sizeof buf, "%02lld:%02lld:%02lld.%03lld", h, m, s,
                      milli);
    else
        std::snprintf(buf, sizeof buf, "%02lld:%02lld.%03lld", m, s, milli);
    return buf;
}

std::string emit_srt(const std::vector<Cue>& cues) {
    std::string out;
    for (size_t i = 0; i < cues.size(); ++i) {
        out += std::to_string(i + 1) + "\n" +
               srt_subtitles_timecode(cues[i].start) + " --> " +
               srt_subtitles_timecode(cues[i].end) + "\n";
        for (auto& line : cues[i].lines) out += convert_markup(line, 0) + "\n";
        out += "\n";
    }
    return out;
}

std::string emit_vtt(const std::vector<Cue>& cues) {
    std::string out = "WEBVTT\n\n";
    for (size_t i = 0; i < cues.size(); ++i) {
        out += vtt_timestamp(cues[i].start) + " --> " +
               vtt_timestamp(cues[i].end) + "\n";
        for (auto& line : cues[i].lines) out += convert_markup(line, 0) + "\n";
        if (i + 1 < cues.size()) out += "\n";
    }
    return out;
}

std::string emit_ass(const std::vector<Cue>& cues) {
    std::string out =
        "[Script Info]\n"
        "; Script generated by ytdlp.cpp\n"
        "ScriptType: v4.00+\n"
        "PlayResX: 384\n"
        "PlayResY: 288\n"
        "ScaledBorderAndShadow: yes\n"
        "YCbCr Matrix: None\n"
        "\n"
        "[V4+ Styles]\n"
        "Format: Name, Fontname, Fontsize, PrimaryColour, SecondaryColour, "
        "OutlineColour, BackColour, Bold, Italic, Underline, StrikeOut, "
        "ScaleX, ScaleY, Spacing, Angle, BorderStyle, Outline, Shadow, "
        "Alignment, MarginL, MarginR, MarginV, Encoding\n"
        "Style: Default,Arial,16,&Hffffff,&Hffffff,&H0,&H0,0,0,0,0,100,100,"
        "0,0,1,1,0,2,10,10,10,1\n"
        "\n"
        "[Events]\n"
        "Format: Layer, Start, End, Style, Name, MarginL, MarginR, "
        "MarginV, Effect, Text\n";
    for (auto& cue : cues) {
        out += "Dialogue: 0," + ass_subtitles_timecode(cue.start) + "," +
               ass_subtitles_timecode(cue.end) + ",Default,,0,0,0,,";
        for (size_t i = 0; i < cue.lines.size(); ++i) {
            if (i) out += "\\N";
            out += convert_markup(cue.lines[i], 1);
        }
        out += "\n";
    }
    return out;
}

}  // namespace

std::optional<std::string> convert_subtitles_pure(const std::string& data,
                                                  const std::string& from_ext,
                                                  const std::string& to_ext) {
    if (to_ext != "srt" && to_ext != "vtt" && to_ext != "ass")
        return std::nullopt;
    std::vector<Cue> cues;
    if (from_ext == "vtt") {
        cues = parse_cues(data, true);
    } else if (from_ext == "srt") {
        cues = parse_cues(data, false);
    } else if (from_ext == "dfxp" || from_ext == "ttml" || from_ext == "tt") {
        // Upstream: dfxp2srt first, then convert from SRT.
        try {
            cues = parse_cues(dfxp2srt(data), false);
        } catch (...) {
            return std::nullopt;
        }
    } else {
        return std::nullopt;
    }
    if (cues.empty()) return std::nullopt;
    if (to_ext == "srt") return emit_srt(cues);
    if (to_ext == "vtt") return emit_vtt(cues);
    return emit_ass(cues);
}

}  // namespace ytdlp
