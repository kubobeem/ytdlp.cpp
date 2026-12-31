// Port of yt_dlp/downloader/mhtml.py (see downloader_mhtml.hpp).
#include "downloader_mhtml.hpp"

#include <cmath>
#include <cstdio>
#include <random>

#include "utils_date.hpp"
#include "utils_html.hpp"
#include "utils_parse.hpp"
#include "utils_url.hpp"

namespace ytdlp {
namespace {

// _STYLESHEET after Python's two re.sub minification passes
// (verified against the pinned upstream as an oracle).
constexpr const char* kStylesheet =
    "html,body{margin:0;padding:0;height:100vh;}"
    "html{overflow-y:scroll;scroll-snap-type:y mandatory;}"
    "body{scroll-snap-type:y mandatory;display:flex;flex-flow:column;}"
    "body>figure{max-width:100vw;max-height:100vh;scroll-snap-align:center;}"
    "body>figure>figcaption{text-align:center;height:2.5em;}"
    "body>figure>img{display:block;margin:auto;max-width:100%;"
    "max-height:calc(100vh - 5em);}";

// yt_dlp.__version__ of the pinned upstream this port tracks.
constexpr const char* kYtDlpVersion = "2026.12.12";

// A hostile fragments array must not turn the stub into an
// unbounded allocation before any budget check runs (the stub is
// charged through append_direct, but only after it is built).
constexpr size_t kMaxFragments = 1000000;

std::string hex_upper(uint8_t b) {
    const char* h = "0123456789ABCDEF";
    return {h[b >> 4], h[b & 15]};
}

// Strip CR/LF and other control bytes from a value that lands in a
// MIME header line (header-injection guard; see header notes).
std::string sanitize_header_value(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (unsigned char c : s) {
        if (c < 0x20 || c == 0x7f) continue;
        out += (char)c;
    }
    return out;
}

std::vector<uint8_t> to_bytes(const std::string& s) {
    return {s.begin(), s.end()};
}

bool starts_with(const std::vector<uint8_t>& v, const char* prefix) {
    size_t n = std::string(prefix).size();
    if (v.size() < n) return false;
    for (size_t i = 0; i < n; ++i)
        if (v[i] != (uint8_t)prefix[i]) return false;
    return true;
}

std::string make_boundary() {
    // str(uuid.uuid4()).replace('-', ''): 32 hex chars.
    std::random_device rd;
    const char* h = "0123456789abcdef";
    std::string out;
    out.reserve(32);
    for (int i = 0; i < 32; ++i) out += h[rd() & 15];
    return out;
}

}  // namespace

MhtmlFD::MhtmlFD(YdlHooks hooks, Value params, UrlOpener urlopen)
    : FragmentFD(std::move(hooks), std::move(params), std::move(urlopen)) {}

std::string MhtmlFD::escape_mime(const std::string& s) {
    // quopri.encodestring(s.encode(), header=True), then bytes
    // below 0x20 (which quopri leaves raw, e.g. tab) become =XX.
    std::string out = "=?utf-8?Q?";
    for (unsigned char c : s) {
        if (c == ' ') {
            out += '_';
        } else if (c == '_' || c == '=' || c >= 0x7f) {
            out += '=';
            out += hex_upper(c);
        } else if (c < 0x20) {
            out += '=';
            out += hex_upper(c);
        } else {
            out += (char)c;
        }
    }
    out += "?=";
    return out;
}

std::string MhtmlFD::gen_cid(long long i, const std::string& frag_boundary) {
    return std::to_string(i) + "." + frag_boundary + "@yt-dlp.github.io.invalid";
}

std::string MhtmlFD::gen_stub(const Value::Array& fragments,
                              const std::string& frag_boundary,
                              const std::string& title) {
    std::string out =
        "<!DOCTYPE html><html><head>"
        "<meta name=\"generator\" content=\"yt-dlp ";
    out += kYtDlpVersion;
    out += "\"><title>";
    out += escape_html(title);
    out += "</title><style>";
    out += kStylesheet;
    out += "</style><body>";

    std::optional<double> t0 = 0;
    for (size_t i = 0; i < fragments.size(); ++i) {
        out += "<figure>";
        const Value* dur = fragments[i].find("duration");
        std::optional<double> t1;
        if (t0 && dur && dur->is_number() && std::isfinite(dur->as_number())) {
            t1 = *t0 + dur->as_number();
            out += "<figcaption>Slide #" + std::to_string(i + 1) + ": " +
                   srt_subtitles_timecode(*t0) + " \xe2\x80\x93 " +
                   srt_subtitles_timecode(*t1) + " (duration: " +
                   ytdlp::format_seconds(dur->as_number(), ":", true) + ")</figcaption>";
        } else {
            out += "<figcaption>Slide #" + std::to_string(i + 1) + "</figcaption>";
        }
        out += "<img src=\"cid:" + gen_cid((long long)i, frag_boundary) + "\">";
        out += "</figure>";
        t0 = t1;
    }
    return out;
}

std::optional<std::string> MhtmlFD::image_type(const std::vector<uint8_t>& h) {
    // imghdr.what(None, h=content) magic checks, in imghdr's order
    // for the types that can appear as storyboard images.
    if (h.size() >= 10 && h[0] == 0xff && h[1] == 0xd8 && h[2] == 0xff &&
        (starts_with(std::vector<uint8_t>(h.begin() + 6, h.end()), "JFIF") ||
         starts_with(std::vector<uint8_t>(h.begin() + 6, h.end()), "Exif")))
        return "jpeg";
    if (starts_with(h, "\x89PNG\r\n\x1a\n")) return "png";
    if (starts_with(h, "GIF87a") || starts_with(h, "GIF89a")) return "gif";
    if (h.size() >= 12 && starts_with(h, "RIFF") &&
        std::string(h.begin() + 8, h.begin() + 12) == "WEBP")
        return "webp";
    if (starts_with(h, "BM")) return "bmp";
    if (starts_with(h, "II*\0") || starts_with(h, "MM\0*")) return "tiff";
    if (starts_with(h, "#define ")) return "xbm";
    if (h.size() >= 2 && h[0] == 'P' && h[1] >= '1' && h[1] <= '6' &&
        (h.size() == 2 || h[2] == ' ' || h[2] == '\t' || h[2] == '\n' || h[2] == '\r')) {
        // imghdr: P1/P4 pbm, P2/P5 pgm, P3/P6 ppm.
        if (h[1] == '1' || h[1] == '4') return "pbm";
        if (h[1] == '2' || h[1] == '5') return "pgm";
        return "ppm";
    }
    if (starts_with(h, "\x59\xa6\x6a\x95")) return "rast";
    if (starts_with(h, "\x76\x2f\x31\x01")) return "exr";
    if (starts_with(h, "\x01\xda")) return "rgb";
    return std::nullopt;
}

bool MhtmlFD::real_download(const std::string& filename, const Value& info_dict) {
    const Value* fragments_v = info_dict.find("fragments");
    if (!fragments_v || !fragments_v->is_array())
        throw DownloadError("MhtmlFD: no fragments in info dict");
    const Value::Array& all_fragments = fragments_v->as_array();
    if (all_fragments.size() > kMaxFragments)
        throw DownloadError("MhtmlFD: too many fragments (" +
                            std::to_string(all_fragments.size()) + ")");
    size_t fragment_count = param_bool("test", false) && !all_fragments.empty()
                                ? 1
                                : all_fragments.size();
    Value::Array fragments(all_fragments.begin(),
                           all_fragments.begin() + (long)fragment_count);

    // Validate up front (see header notes): every fragment that
    // will be appended needs a finite, non-negative duration for
    // its X.yt-dlp.Duration header.
    for (const Value& fragment : fragments) {
        const Value* dur = fragment.find("duration");
        if (!dur || !dur->is_number() || !std::isfinite(dur->as_number()) ||
            dur->as_number() < 0)
            throw DownloadError("MhtmlFD: fragment without a valid duration");
    }

    std::string fragment_base_url = info_dict.get_string("fragment_base_url");
    std::string title = info_dict.get_string("title");
    if (title.empty()) title = info_dict.get_string("format_id");
    std::string origin = info_dict.get_string("webpage_url");
    if (origin.empty()) origin = info_dict.get_string("url");

    FragCtx ctx;
    ctx.filename = filename;
    ctx.total_frags = (long long)fragments.size();
    prepare_and_start_frag_download(ctx, info_dict);

    // extra_state survives in the .ytdl file across resumes
    // (mime_boundary / header_written); only fill in what's missing.
    if (!ctx.extra_state.is_object()) ctx.extra_state = Value::object({});
    if (!ctx.extra_state.contains("mime_boundary"))
        ctx.extra_state.set("mime_boundary", Value(make_boundary()));
    if (!ctx.extra_state.contains("header_written"))
        ctx.extra_state.set("header_written", Value(false));
    std::string frag_boundary = ctx.extra_state.get_string("mime_boundary");

    const Value* header_written = ctx.extra_state.find("header_written");
    if (!header_written || !header_written->truthy()) {
        std::string stub = gen_stub(fragments, frag_boundary, title);
        std::string header =
            "MIME-Version: 1.0\r\n"
            "From: <nowhere@yt-dlp.github.io.invalid>\r\n"
            "To: <nowhere@yt-dlp.github.io.invalid>\r\n"
            "Subject: " + escape_mime(title) + "\r\n"
            "Content-type: multipart/related; boundary=\"" + frag_boundary +
            "\"; type=\"text/html\"\r\n"
            "X.yt-dlp.Origin: " + sanitize_header_value(origin) + "\r\n"
            "\r\n"
            "--" + frag_boundary + "\r\n"
            "Content-Type: text/html; charset=utf-8\r\n"
            "Content-Length: " + std::to_string(stub.size()) + "\r\n"
            "\r\n";
        append_direct(ctx, to_bytes(header + stub + "\r\n"));
        ctx.extra_state.set("header_written", Value(true));
        if (do_ytdl_file(ctx)) write_ytdl_file(ctx);
    }

    for (size_t i = 0; i < fragments.size(); ++i) {
        if ((long long)i + 1 <= ctx.fragment_index) continue;
        const Value& fragment = fragments[i];

        std::string fragment_url = fragment.get_string("url");
        if (fragment_url.empty()) {
            std::string path = fragment.get_string("path");
            auto joined = fragment_base_url.empty()
                              ? std::nullopt
                              : urljoin(fragment_base_url, path);
            if (!joined)
                throw DownloadError(
                    "MhtmlFD: fragment without url or fragment_base_url");
            fragment_url = *joined;
        }

        ctx.fragment_index = (long long)i + 1;
        bool success = download_fragment(ctx, fragment_url, info_dict);
        if (!success) continue;
        auto frag_content = read_fragment(ctx);
        if (!frag_content) continue;

        char duration_buf[64];
        std::snprintf(duration_buf, sizeof duration_buf, "%f",
                      fragment.get_number("duration"));
        std::string frag_header =
            "--" + frag_boundary + "\r\n"
            "Content-ID: <" + gen_cid((long long)i, frag_boundary) + ">\r\n"
            "Content-type: image/" +
            image_type(*frag_content).value_or("jpeg") + "\r\n"
            "Content-length: " + std::to_string(frag_content->size()) + "\r\n"
            "Content-location: " + sanitize_header_value(fragment_url) + "\r\n"
            "X.yt-dlp.Duration: " + duration_buf + "\r\n"
            "\r\n";
        std::vector<uint8_t> part = to_bytes(frag_header);
        part.insert(part.end(), frag_content->begin(), frag_content->end());
        part.push_back('\r');
        part.push_back('\n');
        append_fragment(ctx, part);
    }

    append_direct(ctx, to_bytes("--" + frag_boundary + "--\r\n\r\n"));
    return finish_frag_download(ctx, info_dict);
}

}  // namespace ytdlp
