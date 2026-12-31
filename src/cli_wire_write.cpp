// See cli_wire_write.hpp.
#include "cli_wire_write.hpp"

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <set>

#include "cli.hpp"
#include "youtubedl.hpp"  // YoutubeDL::sanitize_info

#if defined(__unix__) || defined(__APPLE__)
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace ytdlp {
namespace {

std::string lower(std::string s) {
    for (char& c : s)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}
std::string fstr(const Value& v, const std::string& key) {
    const Value* f = v.find(key);
    return (f && f->is_string()) ? f->as_string() : "";
}
// "dir/name.mp4" -> "dir/name" (same rule as cli_sidecars).
std::string stem_of(const std::string& path) {
    size_t slash = path.find_last_of("/\\");
    size_t dot = path.rfind('.');
    if (dot != std::string::npos && dot > 0 &&
        (slash == std::string::npos || dot > slash + 1))
        return path.substr(0, dot);
    return path;
}
std::string base_of(const std::string& path) {
    size_t slash = path.find_last_of("/\\");
    return slash == std::string::npos ? path : path.substr(slash + 1);
}

// Write without following a pre-planted symlink/FIFO/hardlink
// (same discipline as cli_sidecars' write_file_no_follow).
bool write_no_follow(const std::string& path, const std::string& data) {
#if defined(__unix__) || defined(__APPLE__)
    int fd = ::open(path.c_str(),
                    O_WRONLY | O_CREAT | O_NONBLOCK | O_NOFOLLOW | O_CLOEXEC,
                    0644);
    if (fd < 0) return false;
    struct stat st {};
    bool ok = ::fstat(fd, &st) == 0 && S_ISREG(st.st_mode) &&
              st.st_nlink == 1 && ::ftruncate(fd, 0) == 0;
    size_t off = 0;
    while (ok && off < data.size()) {
        ssize_t n = ::write(fd, data.data() + off, data.size() - off);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) { ok = false; break; }
        off += static_cast<size_t>(n);
    }
    if (::close(fd) != 0) ok = false;
    return ok;
#else
    std::error_code ec;
    auto status = std::filesystem::symlink_status(path, ec);
    if (!ec && status.type() != std::filesystem::file_type::not_found &&
        !std::filesystem::is_regular_file(status))
        return false;
    if (!ec && std::filesystem::is_regular_file(status) &&
        std::filesystem::hard_link_count(path, ec) > 1)
        return false;
    std::ofstream fp(path, std::ios::binary | std::ios::trunc);
    fp << data;
    fp.close();
    return static_cast<bool>(fp);
#endif
}

bool path_lexists(const std::string& path) {
    std::error_code ec;
    return std::filesystem::symlink_status(path, ec).type() !=
           std::filesystem::file_type::not_found;
}

// Credential-bearing keys never land in a written infojson, even
// with --no-clean-info-json (same set the embed-info-json path
// strips; upstream writes them, this is a deliberate boundary).
Value strip_credentials(const Value& v) {
    static const std::set<std::string> kKeys = {
        "http_headers", "cookie", "cookies", "authorization",
        "password", "token", "access_token", "refresh_token"};
    if (v.is_object()) {
        Value out = Value::object({});
        for (const auto& [k, val] : v.as_object())
            if (!kKeys.count(lower(k)))
                out.set(k, strip_credentials(val));
        return out;
    }
    if (v.is_array()) {
        Value out = Value::array({});
        for (const auto& e : v.as_array())
            out.as_array().push_back(strip_credentials(e));
        return out;
    }
    return v;
}

std::string xml_escape(const std::string& s) {
    std::string out;
    for (char c : s) {
        switch (c) {
            case '&': out += "&amp;"; break;
            case '<': out += "&lt;"; break;
            case '>': out += "&gt;"; break;
            case '"': out += "&quot;"; break;
            default: out += c;
        }
    }
    return out;
}

// Only plain http(s) URLs with no controls/whitespace may become
// an internet shortcut (a newline would inject extra keys into
// .url/.desktop files; other schemes are refused outright).
bool link_url_ok(const std::string& url) {
    std::string u = lower(url.substr(0, 8));
    if (u.rfind("http://", 0) != 0 && u.rfind("https://", 0) != 0)
        return false;
    for (unsigned char c : url)
        if (c <= 0x20 || c == 0x7f || c == '\\') return false;
    return url.size() > 8;
}

std::string link_content(const std::string& type, const std::string& url,
                         const std::string& stem) {
    if (type == "url")
        return "[InternetShortcut]\r\nURL=" + url + "\r\n";
    if (type == "webloc")
        return "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
               "<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\" "
               "\"http://www.apple.com/DTDs/PropertyList-1.0.dtd\">\n"
               "<plist version=\"1.0\">\n<dict>\n\t<key>URL</key>\n"
               "\t<string>" +
               xml_escape(url) + "</string>\n</dict>\n</plist>\n";
    // desktop: Name is the file stem, escaped per desktop-entry
    // localestring rules (space/tab/newline/CR/backslash).
    std::string name;
    for (char c : base_of(stem)) {
        switch (c) {
            case ' ': name += "\\s"; break;
            case '\t': name += "\\t"; break;
            case '\n': name += "\\n"; break;
            case '\r': name += "\\r"; break;
            case '\\': name += "\\\\"; break;
            default: name += c;
        }
    }
    return "[Desktop Entry]\nEncoding=UTF-8\nName=" + name +
           "\nType=Link\nURL=" + url + "\nIcon=text-html\n";
}

int write_one(const std::string& label, const std::string& path,
              const std::string& data, std::ostream& out,
              std::ostream& err) {
    out << "[info] Writing " << label << " to: " << path << "\n";
    if (!write_no_follow(path, data)) {
        err << "ERROR: cannot write " << label << " file " << path
            << " (refusing symlink/non-regular target or I/O error)\n";
        return 1;
    }
    return 0;
}

int write_description_and_infojson(const Value& info,
                                   const std::string& stem,
                                   const char* label,
                                   const CliOptions& opts,
                                   std::ostream& out, std::ostream& err) {
    int rc = 0;
    if (opts.write.write_description) {
        const Value* d = info.find("description");
        if (!d || d->is_null() || !d->is_string())
            out << "[info] There's no " << label
                << " description to write\n";
        else
            rc |= write_one(std::string(label) + " description",
                            stem + ".description", d->as_string(), out,
                            err);
    }
    if (opts.write.write_info_json.value_or(false)) {
        Value clean = strip_credentials(YoutubeDL::sanitize_info(
            info, opts.write.clean_infojson));
        rc |= write_one(std::string(label) + " metadata as JSON",
                        stem + ".info.json", clean.dump() + "\n", out,
                        err);
    }
    return rc;
}

}  // namespace

bool apply_write_flag(const std::string& name,
                      const std::string& inline_val, WriteOptions& w,
                      std::string* error) {
    auto set = [&](bool WriteOptions::*field, bool v) {
        w.*field = v;
        return true;
    };
    bool handled = true;
    if (name == "--write-description") set(&WriteOptions::write_description, true);
    else if (name == "--no-write-description") set(&WriteOptions::write_description, false);
    else if (name == "--write-info-json") w.write_info_json = true;
    else if (name == "--no-write-info-json") w.write_info_json = false;
    else if (name == "--write-playlist-metafiles") set(&WriteOptions::allow_playlist_files, true);
    else if (name == "--no-write-playlist-metafiles") set(&WriteOptions::allow_playlist_files, false);
    else if (name == "--clean-info-json" || name == "--clean-infojson")
        set(&WriteOptions::clean_infojson, true);
    else if (name == "--no-clean-info-json" || name == "--no-clean-infojson")
        set(&WriteOptions::clean_infojson, false);
    else if (name == "--write-comments" || name == "--get-comments")
        set(&WriteOptions::get_comments, true);
    else if (name == "--no-write-comments" || name == "--no-get-comments")
        set(&WriteOptions::get_comments, false);
    else if (name == "--write-link") set(&WriteOptions::write_link, true);
    else if (name == "--write-url-link") set(&WriteOptions::write_url_link, true);
    else if (name == "--write-webloc-link") set(&WriteOptions::write_webloc_link, true);
    else if (name == "--write-desktop-link") set(&WriteOptions::write_desktop_link, true);
    else if (name == "--write-annotations" ||
             name == "--no-write-annotations")
        w.deprecated.push_back(name);
    else
        handled = false;
    if (handled && !inline_val.empty() && error)
        *error = "option " + name + " does not take a value";
    return handled;
}

void finalize_write_options(CliOptions& opts) {
    if (opts.all_subs && !opts.embed_subs && !opts.write_auto_subs)
        opts.write_subs = true;
    if (opts.write.get_comments && !opts.write.write_info_json &&
        !opts.embed_info_json &&
        (!opts.dump_json || opts.print_json || opts.dump_single_json))
        opts.write.write_info_json = true;
}

void apply_write_params(const CliOptions& opts, Value& params) {
    // Subtitles/thumbnails: extractor gating + library consumers.
    if (opts.write_subs) params.set("writesubtitles", Value(true));
    if (opts.write_auto_subs)
        params.set("writeautomaticsub", Value(true));
    if (opts.all_subs) params.set("allsubtitles", Value(true));
    if (opts.list_subs) params.set("listsubtitles", Value(true));
    if (!opts.sub_langs.empty()) {
        Value langs = Value::array({});
        for (const auto& l : opts.sub_langs)
            langs.as_array().push_back(Value(l));
        params.set("subtitleslangs", langs);
    }
    if (!opts.sub_format.empty())
        params.set("subtitlesformat", Value(opts.sub_format));
    if (opts.write_all_thumbnails)
        params.set("writethumbnail", Value("all"));
    else if (opts.write_thumbnail)
        params.set("writethumbnail", Value(true));
    if (opts.list_thumbnails) params.set("list_thumbnails", Value(true));
    // Metadata-write dests (upstream param names).
    if (opts.write.write_description)
        params.set("writedescription", Value(true));
    if (opts.write.write_info_json.value_or(false))
        params.set("writeinfojson", Value(true));
    params.set("allow_playlist_files",
               Value(opts.write.allow_playlist_files));
    params.set("clean_infojson", Value(opts.write.clean_infojson));
    if (opts.write.get_comments) {
        params.set("getcomments", Value(true));
        // Some ported extractors gate on this spelling instead.
        params.set("get_comments", Value(true));
    }
    if (opts.write.write_link) params.set("writelink", Value(true));
    if (opts.write.write_url_link)
        params.set("writeurllink", Value(true));
    if (opts.write.write_webloc_link)
        params.set("writewebloclink", Value(true));
    if (opts.write.write_desktop_link)
        params.set("writedesktoplink", Value(true));
}

bool metadata_files_requested(const CliOptions& opts) {
    const WriteOptions& w = opts.write;
    return w.write_description || w.write_info_json.value_or(false) ||
           w.write_link || w.write_url_link || w.write_webloc_link ||
           w.write_desktop_link;
}

int write_metadata_files(const Value& info, const std::string& media_path,
                         const CliOptions& opts, std::ostream& out,
                         std::ostream& err) {
    if (!metadata_files_requested(opts) || media_path.empty() ||
        media_path == "-")
        return 0;
    std::string stem = stem_of(media_path);
    int rc = write_description_and_infojson(info, stem, "video", opts,
                                            out, err);
    const WriteOptions& w = opts.write;
    std::set<std::string> types;
    if (w.write_url_link) types.insert("url");
    if (w.write_webloc_link) types.insert("webloc");
    if (w.write_desktop_link) types.insert("desktop");
    if (w.write_link) {
#if defined(__APPLE__)
        types.insert("webloc");
#elif defined(_WIN32)
        types.insert("url");
#else
        types.insert("desktop");
#endif
    }
    if (!types.empty()) {
        std::string url = fstr(info, "webpage_url");
        if (!link_url_ok(url)) {
            err << "WARNING: cannot write internet shortcut file "
                   "because the webpage URL is unknown or disallowed\n";
        } else {
            for (const auto& type : types) {
                std::string path = stem + "." + type;
                // Upstream: an existing shortcut is kept (its
                // overwrites check is effectively keep-if-present).
                if (path_lexists(path) && !opts.force_overwrites) {
                    out << "[info] Internet shortcut (." << type
                        << ") is already present\n";
                    continue;
                }
                rc |= write_one("internet shortcut (." + type + ")", path,
                                link_content(type, url, stem), out, err);
            }
        }
    }
    return rc;
}

int write_playlist_metafiles(const Value& info, const CliOptions& opts,
                             std::ostream& out, std::ostream& err) {
    if (!opts.write.allow_playlist_files || opts.simulate ||
        (!opts.write.write_description &&
         !opts.write.write_info_json.value_or(false)))
        return 0;
    // The CLI has one output template (no pl_* types yet): expand
    // it against the playlist info and use its stem.
    Value fmt = Value::object({{"ext", Value("NA")}});
    std::string path = expand_output_template(opts.output_template, info,
                                              fmt);
    if (path.empty() || path == "-") return 0;
    std::error_code ec;
    std::filesystem::path fpath(path);
    if (fpath.has_parent_path())
        std::filesystem::create_directories(fpath.parent_path(), ec);
    return write_description_and_infojson(info, stem_of(path), "playlist",
                                          opts, out, err);
}

}  // namespace ytdlp
