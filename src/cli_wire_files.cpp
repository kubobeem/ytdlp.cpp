// See cli_wire_files.hpp.
#include "cli_wire_files.hpp"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <set>
#include <utility>

#if defined(__unix__) || defined(__APPLE__)
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif
#ifndef O_NOFOLLOW
#define O_NOFOLLOW 0
#endif
#ifndef O_CLOEXEC
#define O_CLOEXEC 0
#endif

#include "cli.hpp"
#include "utils_misc.hpp"

namespace ytdlp {
namespace {

constexpr size_t kMaxOptValue = 4096;
constexpr std::uintmax_t kMaxArchiveBytes = 64ull << 20;
constexpr std::uintmax_t kMaxInfoJsonBytes = 32ull << 20;

std::string lower_of(std::string s) {
    for (char& c : s)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

bool parse_ll(const std::string& s, long long lo, long long hi,
              long long* out) {
    if (s.empty() || s.size() > 20) return false;
    size_t i = (s[0] == '-' || s[0] == '+') ? 1 : 0;
    if (i >= s.size()) return false;
    for (size_t k = i; k < s.size(); ++k)
        if (!std::isdigit(static_cast<unsigned char>(s[k]))) return false;
    try {
        long long v = std::stoll(s);
        if (v < lo || v > hi) return false;
        *out = v;
        return true;
    } catch (...) {
        return false;
    }
}

// Upstream _dict_from_options_callback semantics: an optional
// comma-separated TYPES prefix (case-insensitive) before the first
// ':' selects the key(s); anything else is the default key with the
// whole value (so "C:\dir" and "%(title)s: %(id)s" stay intact).
struct TypedValue {
    std::vector<std::string> keys;
    std::string value;
};
TypedValue split_typed(const std::string& v,
                       const std::set<std::string>& allowed,
                       const std::string& default_key) {
    size_t colon = v.find(':');
    if (colon != std::string::npos && colon > 0) {
        std::string prefix = lower_of(v.substr(0, colon));
        std::vector<std::string> keys;
        size_t pos = 0;
        bool ok = true;
        while (pos <= prefix.size()) {
            size_t comma = prefix.find(',', pos);
            std::string k = prefix.substr(pos, comma - pos);
            if (!allowed.count(k)) { ok = false; break; }
            keys.push_back(k);
            if (comma == std::string::npos) break;
            pos = comma + 1;
        }
        if (ok && !keys.empty())
            return {keys, v.substr(colon + 1)};
    }
    return {{default_key}, v};
}

const std::set<std::string>& paths_types() {
    static const std::set<std::string> t = {
        "home", "temp", "chapter", "subtitle", "thumbnail",
        "description", "annotation", "infojson", "link", "pl_video",
        "pl_thumbnail", "pl_description", "pl_infojson"};
    return t;
}
const std::set<std::string>& outtmpl_types() {
    static const std::set<std::string> t = {
        "chapter", "subtitle", "thumbnail", "description",
        "annotation", "infojson", "link", "pl_video", "pl_thumbnail",
        "pl_description", "pl_infojson"};
    return t;
}

std::atomic<long long> g_autonumber{1};

std::string utf8_truncate(const std::string& s, size_t codepoints) {
    size_t i = 0, n = 0;
    while (i < s.size() && n < codepoints) {
        unsigned char c = static_cast<unsigned char>(s[i]);
        size_t len = c < 0x80 ? 1 : (c & 0xE0) == 0xC0 ? 2
                     : (c & 0xF0) == 0xE0 ? 3
                     : (c & 0xF8) == 0xF0 ? 4 : 1;
        i += std::min(len, s.size() - i);
        ++n;
    }
    return s.substr(0, i);
}

std::string cap_component_bytes(std::string s) {
    if (s.size() > 200) {
        size_t cut = 200;
        while (cut > 0 &&
               (static_cast<unsigned char>(s[cut]) & 0xC0) == 0x80)
            --cut;
        s = s.substr(0, cut);
    }
    return s;
}

// --no-windows-filenames: minimal sanitization.  Separators and
// control bytes were already neutralized in metadata values during
// expansion; here only traversal components and length are bounded.
std::string sanitize_component_minimal(const std::string& s) {
    std::string out;
    for (unsigned char c : s) {
        if (c < 0x20 || c == 0x7f || c == '/' || c == '\\')
            out += '_';
        else
            out += static_cast<char>(c);
    }
    if (out.empty() || out == "." || out == "..") return "_";
    return cap_component_bytes(out);
}

std::vector<std::string> split_components(const std::string& p) {
    std::vector<std::string> out;
    size_t pos = 0;
    while (pos <= p.size()) {
        size_t slash = p.find_first_of("/\\", pos);
        out.push_back(p.substr(pos, slash - pos));
        if (slash == std::string::npos) break;
        pos = slash + 1;
    }
    return out;
}
bool is_drive(const std::string& c) {
    return c.size() == 2 &&
           std::isalpha(static_cast<unsigned char>(c[0])) && c[1] == ':';
}

std::string field_str(const Value& v, const std::string& key) {
    const Value* f = v.find(key);
    return f && f->is_string() ? f->as_string() : std::string();
}

}  // namespace

bool cli_file_option_takes_value(const std::string& name) {
    static const std::set<std::string> v = {
        "--paths", "--output", "--output-na-placeholder",
        "--autonumber-size", "--autonumber-start", "--trim-filenames",
        "--trim-file-names", "--download-archive"};
    return v.count(name) != 0;
}

bool cli_file_option_known(const std::string& name) {
    if (cli_file_option_takes_value(name)) return true;
    static const std::set<std::string> f = {
        "--restrict-filenames", "--no-restrict-filenames",
        "--windows-filenames", "--no-windows-filenames",
        "--no-overwrites", "--force-overwrites", "--yes-overwrites",
        "--no-force-overwrites", "--part", "--no-part", "--mtime",
        "--no-mtime", "--no-download-archive", "--break-on-existing",
        "--no-break-on-existing", "--force-write-archive",
        "--force-write-download-archive", "--force-download-archive",
        "--id"};
    return f.count(name) != 0;
}

std::string cli_file_option_apply(CliFileOptions& files,
                                  const std::string& name,
                                  const std::optional<std::string>& value) {
    auto need = [&]() -> const std::string* {
        return value ? &*value : nullptr;
    };
    if (cli_file_option_takes_value(name)) {
        const std::string* v = need();
        if (!v) return "option " + name + " requires a value";
        if (v->size() > kMaxOptValue)
            return "option " + name + " value is too long";
    }
    if (name == "--paths") {
        TypedValue t = split_typed(*value, paths_types(), "home");
        for (const auto& k : t.keys) {
            if (k != "home")
                return "--paths type '" + k +
                       "' is not supported by this CLI (only 'home' "
                       "has a consumer); refusing to silently ignore it";
            files.paths[k] = t.value;
        }
    } else if (name == "--output") {
        TypedValue t = split_typed(*value, outtmpl_types(), "default");
        for (const auto& k : t.keys) {
            if (k != "default")
                return "--output type '" + k +
                       "' is not supported by this CLI (only the "
                       "default template has a consumer); refusing to "
                       "silently ignore it";
            if (t.value == "-")
                return "--output '-' (media to stdout) is not "
                       "supported by this CLI";
            if (t.value.empty())
                return "--output template must not be empty";
            files.outtmpl[k] = t.value;
            files.outtmpl_explicit = true;
        }
    } else if (name == "--output-na-placeholder") {
        files.outtmpl_na_placeholder = *value;
    } else if (name == "--autonumber-start" ||
               name == "--autonumber-size" ||
               name == "--trim-filenames" ||
               name == "--trim-file-names") {
        long long n = 0;
        long long hi = name == "--autonumber-size" ? 32 : 1000000000LL;
        if (name.rfind("--trim", 0) == 0) hi = 10000;
        if (!parse_ll(*value, -1000000000LL, hi, &n))
            return "invalid " + name + " value: " + *value;
        if (name == "--autonumber-start") files.autonumber_start = n;
        else if (name == "--autonumber-size") {
            if (n < 0) return "invalid --autonumber-size value: " + *value;
            files.autonumber_size = n;
        } else files.trim_file_name = n;
    } else if (name == "--download-archive") {
        files.download_archive = *value;
    } else if (name == "--no-download-archive") {
        files.download_archive = std::string();
    } else if (name == "--restrict-filenames") {
        files.restrict_filenames = true;
    } else if (name == "--no-restrict-filenames") {
        files.restrict_filenames = false;
    } else if (name == "--windows-filenames") {
        files.windows_filenames = true;
    } else if (name == "--no-windows-filenames") {
        files.windows_filenames = false;
    } else if (name == "--no-overwrites") {
        files.overwrites = CliOverwrites::No;
    } else if (name == "--force-overwrites" ||
               name == "--yes-overwrites") {
        files.overwrites = CliOverwrites::Force;
    } else if (name == "--no-force-overwrites") {
        files.overwrites = CliOverwrites::NoForce;
    } else if (name == "--part") {
        // Downloads already go to a temp sibling and are renamed
        // into place, so the final name never holds partial data.
        files.nopart = false;
    } else if (name == "--no-part") {
        return "--no-part is not supported by this CLI (downloads "
               "always use a temp file so a planted symlink at the "
               "destination is never followed)";
    } else if (name == "--mtime") {
        return "--mtime is not supported by this CLI (the download "
               "path does not capture Last-Modified); refusing to "
               "silently ignore it";
    } else if (name == "--no-mtime") {
        files.updatetime = false;
    } else if (name == "--break-on-existing") {
        files.break_on_existing = true;
    } else if (name == "--no-break-on-existing") {
        files.break_on_existing = false;
    } else if (name == "--force-write-archive" ||
               name == "--force-write-download-archive" ||
               name == "--force-download-archive") {
        files.force_write_download_archive = true;
    } else if (name == "--id") {
        files.useid = true;
    } else {
        return "unknown option: " + name;
    }
    return "";
}

void cli_files_reset_autonumber() { g_autonumber.store(1); }

void cli_files_apply_params(const CliFileOptions& files, Value& params) {
    if (!files.paths.empty()) {
        Value d = Value::object({});
        for (const auto& [k, v] : files.paths) d.set(k, Value(v));
        params.set("paths", d);
    }
    if (!files.outtmpl.empty()) {
        Value d = Value::object({});
        for (const auto& [k, v] : files.outtmpl) d.set(k, Value(v));
        params.set("outtmpl", d);
    }
    if (files.outtmpl_na_placeholder)
        params.set("outtmpl_na_placeholder",
                   Value(*files.outtmpl_na_placeholder));
    if (files.autonumber_start)
        params.set("autonumber_start",
                   Value(static_cast<long long>(*files.autonumber_start)));
    if (files.autonumber_size)
        params.set("autonumber_size",
                   Value(static_cast<long long>(*files.autonumber_size)));
    if (files.restrict_filenames)
        params.set("restrictfilenames", Value(*files.restrict_filenames));
    if (files.windows_filenames)
        params.set("windowsfilenames", Value(*files.windows_filenames));
    if (files.trim_file_name)
        params.set("trim_file_name",
                   Value(static_cast<long long>(*files.trim_file_name)));
    switch (files.overwrites) {
        case CliOverwrites::Force: params.set("overwrites", Value(true)); break;
        case CliOverwrites::No: params.set("overwrites", Value(false)); break;
        case CliOverwrites::NoForce: params.set("overwrites", Value()); break;
        case CliOverwrites::Default: break;
    }
    if (files.nopart) params.set("nopart", Value(*files.nopart));
    if (files.updatetime) params.set("updatetime", Value(*files.updatetime));
    if (files.download_archive) {
        if (files.download_archive->empty())
            params.set("download_archive", Value());
        else
            params.set("download_archive", Value(*files.download_archive));
    }
    if (files.break_on_existing)
        params.set("break_on_existing", Value(true));
    if (files.force_write_download_archive)
        params.set("force_write_download_archive", Value(true));
    if (files.useid) params.set("useid", Value(true));
}

std::string cli_files_effective_template(const CliFileOptions& files,
                                         const std::string& fallback) {
    std::string tmpl = fallback;
    auto it = files.outtmpl.find("default");
    if (it != files.outtmpl.end()) tmpl = it->second;
    auto home_it = files.paths.find("home");
    if (home_it == files.paths.end() || home_it->second.empty())
        return tmpl;
    bool tmpl_absolute =
        !tmpl.empty() && (tmpl[0] == '/' || tmpl[0] == '\\' ||
                          (tmpl.size() >= 3 && is_drive(tmpl.substr(0, 2)) &&
                           (tmpl[2] == '/' || tmpl[2] == '\\')));
    if (tmpl_absolute) return tmpl;  // upstream: --paths ignored
    std::string home = expand_path(home_it->second);
    while (home.size() > 1 && (home.back() == '/' || home.back() == '\\'))
        home.pop_back();
    if (home.empty() || home == ".") return tmpl;
    // The home prefix is literal text, not a template: escape '%'
    // so expansion cannot interpret it, and metadata still cannot
    // climb out (containment is checked against this template).
    std::string literal;
    for (char c : home) {
        if (c == '%') literal += "%%";
        else literal += c;
    }
    return literal + "/" + tmpl;
}

std::string cli_files_output_path(const CliFileOptions& files,
                                  const std::string& tmpl,
                                  const Value& info, const Value& format) {
    Value info2 = info.shallow_copy();
    std::string tmpl2 = tmpl;
    if (tmpl.find("%(autonumber)") != std::string::npos ||
        tmpl.find("%(video_autonumber)") != std::string::npos) {
        long long start = files.autonumber_start.value_or(1);
        long long n = start - 1 + g_autonumber.fetch_add(1);
        long long width = files.autonumber_size.value_or(5);
        std::string num = std::to_string(n);
        if (n >= 0 && width > 0 &&
            static_cast<long long>(num.size()) < width)
            num = std::string(static_cast<size_t>(width) - num.size(),
                              '0') + num;
        info2.set("autonumber", Value(num));
        info2.set("video_autonumber", Value(num));
    }
    if (files.outtmpl_na_placeholder &&
        *files.outtmpl_na_placeholder != "NA") {
        // expand_output_template hard-codes "NA" for missing fields;
        // rewrite specs whose field is absent/falsy to the literal
        // placeholder (with '%' escaped) before expanding.
        std::string placeholder;
        for (char c : *files.outtmpl_na_placeholder) {
            if (c == '%') placeholder += "%%";
            else if (c == '/' || c == '\\' ||
                     static_cast<unsigned char>(c) < 0x20)
                placeholder += '_';
            else placeholder += c;
        }
        std::string out;
        for (size_t i = 0; i < tmpl2.size();) {
            if (tmpl2[i] == '%' && i + 1 < tmpl2.size() &&
                tmpl2[i + 1] == '(') {
                size_t close = tmpl2.find(')', i + 2);
                if (close != std::string::npos) {
                    std::string field =
                        tmpl2.substr(i + 2, close - (i + 2));
                    size_t j = close + 1;
                    while (j < tmpl2.size() &&
                           (std::isdigit(static_cast<unsigned char>(
                                tmpl2[j])) ||
                            tmpl2[j] == '.'))
                        ++j;
                    if (j < tmpl2.size() &&
                        (tmpl2[j] == 's' || tmpl2[j] == 'd' ||
                         tmpl2[j] == 'f'))
                        ++j;
                    const Value* fv = format.find(field);
                    const Value* iv = info2.find(field);
                    bool present = (fv && fv->truthy()) ||
                                   (iv && iv->truthy());
                    if (!present) {
                        out += placeholder;
                        i = j;
                        continue;
                    }
                }
            }
            out += tmpl2[i++];
        }
        tmpl2 = out;
    }

    std::string expanded = expand_output_template(tmpl2, info2, format);
    std::string ext;
    for (unsigned char c : field_str(format, "ext")) {
        if (std::isalnum(c))
            ext += static_cast<char>(std::tolower(c));
        if (ext.size() >= 16) break;
    }
    if (ext.empty()) {
        for (unsigned char c : field_str(info, "ext")) {
            if (std::isalnum(c))
                ext += static_cast<char>(std::tolower(c));
            if (ext.size() >= 16) break;
        }
    }
    if (tmpl.find("%(ext)s") == std::string::npos && !ext.empty()) {
        std::string suffix = "." + ext;
        if (expanded.size() < suffix.size() ||
            lower_of(expanded.substr(expanded.size() - suffix.size())) !=
                suffix)
            expanded += suffix;
    }

    bool tmpl_absolute =
        !tmpl.empty() && (tmpl[0] == '/' || tmpl[0] == '\\');
    bool tmpl_drive = tmpl.size() >= 3 && is_drive(tmpl.substr(0, 2)) &&
                      (tmpl[2] == '/' || tmpl[2] == '\\');
    bool has_dotdot = false, has_dot = false;
    for (const auto& c : split_components(tmpl)) {
        if (c == "..") has_dotdot = true;
        if (c == ".") has_dot = true;
    }
    auto sanitize = [&](const std::string& comp) {
        if (files.restrict_filenames.value_or(false))
            return sanitize_filename_component(
                sanitize_filename(comp, true));
        if (files.windows_filenames && !*files.windows_filenames)
            return sanitize_component_minimal(comp);
        if (files.windows_filenames && *files.windows_filenames)
            return sanitize_filename_component(
                sanitize_filename(comp, false));
        return sanitize_filename_component(comp);
    };
    std::string out;
    if (tmpl_drive) out = tmpl.substr(0, 2);
    else if (tmpl_absolute) out = "/";
    std::vector<std::string> comps;
    for (const auto& comp : split_components(expanded)) {
        if (comp.empty()) continue;
        if (is_drive(comp) && tmpl_drive && comps.empty()) continue;
        std::string clean;
        if (comp == ".." && has_dotdot) clean = comp;
        else if (comp == "." && has_dot) clean = comp;
        else clean = sanitize(comp);
        comps.push_back(clean);
    }
    if (!expanded.empty() &&
        (expanded.back() == '/' || expanded.back() == '\\'))
        comps.push_back("video");
    if (comps.empty()) comps.push_back("video");

    if (files.trim_file_name && *files.trim_file_name > 0) {
        // Trim the final component's stem (excluding up to two
        // extension parts, mirroring prepare_filename).  Directory
        // components are never truncated, so trimming cannot
        // manufacture a "." / ".." component.
        std::string& last = comps.back();
        std::vector<std::string> parts;
        std::string rest = last;
        for (int k = 0; k < 2; ++k) {
            size_t dot = rest.rfind('.');
            if (dot == std::string::npos || dot == 0) break;
            parts.push_back(rest.substr(dot + 1));
            rest = rest.substr(0, dot);
        }
        std::reverse(parts.begin(), parts.end());
        rest = utf8_truncate(
            rest, static_cast<size_t>(*files.trim_file_name));
        while (!rest.empty() && (rest.back() == '.' || rest.back() == ' '))
            rest.pop_back();
        if (rest.empty() || rest == "." || rest == "..") rest = "_";
        last = rest;
        for (const auto& p : parts) last += "." + p;
    }

    for (const auto& c : comps) {
        if (!out.empty() && out.back() != '/') out += '/';
        out += c;
    }
    if (out.empty()) out = "video";
    return out;
}

std::optional<std::string> cli_files_archive_id(
    const std::string& extractor, const Value& info) {
    std::string id = field_str(info, "id");
    if (id.empty()) {
        const Value* v = info.find("id");
        if (v && v->is_number())
            id = std::to_string(static_cast<long long>(v->as_number()));
    }
    std::string ie = extractor;
    if (ie.empty()) ie = field_str(info, "extractor_key");
    if (ie.empty()) ie = field_str(info, "extractor");
    if (id.empty() || ie.empty()) return std::nullopt;
    // A hostile id must not inject extra archive lines.
    for (unsigned char c : id)
        if (c <= 0x20 || c == 0x7f) return std::nullopt;
    for (unsigned char c : ie)
        if (c <= 0x20 || c == 0x7f) return std::nullopt;
    if (id.size() > 512 || ie.size() > 128) return std::nullopt;
    return lower_of(ie) + " " + id;
}

namespace {
std::set<std::string> read_archive(const std::string& path,
                                   std::string* error) {
    std::set<std::string> ids;
    std::error_code ec;
    if (!std::filesystem::exists(path, ec)) return ids;
    auto size = std::filesystem::file_size(path, ec);
    if (ec || size > kMaxArchiveBytes) {
        if (error) *error = "download archive is too large or unreadable: " + path;
        return ids;
    }
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        if (error) *error = "could not open download archive: " + path;
        return ids;
    }
    std::string line;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.size() <= 1024) ids.insert(line);
    }
    return ids;
}
bool archive_active(const CliFileOptions& files) {
    return files.download_archive && !files.download_archive->empty();
}
}  // namespace

bool cli_files_in_archive(const CliFileOptions& files,
                          const std::string& extractor, const Value& info,
                          std::string* error) {
    if (!archive_active(files)) return false;
    auto ids = read_archive(*files.download_archive, error);
    if (error && !error->empty()) return false;
    if (auto id = cli_files_archive_id(extractor, info);
        id && ids.count(*id))
        return true;
    if (const Value* old = info.find("_old_archive_ids");
        old && old->is_array()) {
        for (const auto& e : old->as_array())
            if (e.is_string() && ids.count(e.as_string())) return true;
    }
    return false;
}

std::string cli_files_record_archive(const CliFileOptions& files,
                                     const std::string& extractor,
                                     const Value& info) {
    if (!archive_active(files)) return "";
    auto id = cli_files_archive_id(extractor, info);
    if (!id)
        return "could not record download archive: no extractor/id";
    const std::string& path = *files.download_archive;
    std::error_code ec;
    std::filesystem::path p(path);
    if (p.has_parent_path())
        std::filesystem::create_directories(p.parent_path(), ec);
    if (std::filesystem::is_symlink(std::filesystem::symlink_status(p, ec)))
        return "refusing to append to a symlinked download archive: " +
               path;
    std::string line = *id + "\n";
#if defined(__unix__) || defined(__APPLE__)
    int fd = ::open(path.c_str(),
                    O_WRONLY | O_APPEND | O_CREAT | O_NOFOLLOW | O_CLOEXEC,
                    0600);
    if (fd < 0) return "could not open download archive: " + path;
    const char* buf = line.data();
    size_t left = line.size();
    bool ok = true;
    while (left > 0) {
        ssize_t w = ::write(fd, buf, left);
        if (w <= 0) { ok = false; break; }
        buf += w;
        left -= static_cast<size_t>(w);
    }
    ::close(fd);
    if (!ok) return "could not write download archive: " + path;
#else
    std::ofstream out(path, std::ios::binary | std::ios::app);
    if (!out) return "could not open download archive: " + path;
    out << line;
    if (!out) return "could not write download archive: " + path;
#endif
    return "";
}

std::optional<Value> cli_files_load_info_json(const std::string& path,
                                              std::string* error) {
    auto fail = [&](const std::string& msg) -> std::optional<Value> {
        if (error) *error = msg;
        return std::nullopt;
    };
    std::error_code ec;
    auto size = std::filesystem::file_size(path, ec);
    if (ec) return fail("could not open --load-info-json file: " + path);
    if (size > kMaxInfoJsonBytes)
        return fail("--load-info-json file is too large (>32 MiB): " + path);
    std::ifstream in(path, std::ios::binary);
    if (!in) return fail("could not open --load-info-json file: " + path);
    std::string text;
    text.resize(static_cast<size_t>(size));
    if (size > 0 && !in.read(text.data(), static_cast<std::streamsize>(size)))
        return fail("could not read --load-info-json file: " + path);
    try {
        Value info = parse_json_budgeted(text, 200000, 16ull << 20);
        if (!info.is_object())
            return fail("--load-info-json file does not contain an "
                        "info dict object: " + path);
        return info;
    } catch (const std::exception& ex) {
        return fail(std::string("could not parse --load-info-json "
                                "file: ") + ex.what());
    }
}

}  // namespace ytdlp
