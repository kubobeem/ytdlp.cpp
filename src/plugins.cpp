// Port of yt_dlp/plugins.py. See the header.
#include "plugins.hpp"

#include "options.hpp"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <unistd.h>

namespace ytdlp {
namespace fs = std::filesystem;

namespace {

std::vector<std::string> dedup_keep_order(const std::vector<std::string>& items) {
    std::vector<std::string> out;
    for (const auto& x : items) {
        if (std::find(out.begin(), out.end(), x) == out.end()) out.push_back(x);
    }
    return out;
}

bool ends_with(const std::string& s, const std::string& suffix) {
    return s.size() >= suffix.size() &&
           s.compare(s.size() - suffix.size(), suffix.size(), suffix) == 0;
}

std::vector<std::string> split_dots(const std::string& s) {
    std::vector<std::string> out;
    size_t start = 0;
    while (true) {
        size_t dot = s.find('.', start);
        if (dot == std::string::npos) {
            out.push_back(s.substr(start));
            break;
        }
        out.push_back(s.substr(start, dot - start));
        start = dot + 1;
    }
    return out;
}

std::string join_path(const std::vector<std::string>& parts) {
    std::string out;
    for (size_t i = 0; i < parts.size(); ++i) {
        if (i) out += '/';
        out += parts[i];
    }
    return out;
}

uint16_t read_u16(const std::vector<uint8_t>& d, size_t off) {
    return static_cast<uint16_t>(d[off] | (d[off + 1] << 8));
}

uint32_t read_u32(const std::vector<uint8_t>& d, size_t off) {
    return static_cast<uint32_t>(d[off]) | (static_cast<uint32_t>(d[off + 1]) << 8) |
           (static_cast<uint32_t>(d[off + 2]) << 16) |
           (static_cast<uint32_t>(d[off + 3]) << 24);
}

// A dotted-name component / module stem: no separators, no "..".
bool valid_name_part(const std::string& part) {
    if (part.empty() || part.size() > 255) return false;
    for (char c : part) {
        bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                  (c >= '0' && c <= '9') || c == '_' || c == '$';
        if (!ok) return false;
    }
    return true;
}

// Normalizes a zip entry name to a safe relative POSIX path.
// Returns "" for unsafe names: absolute, drive-letter, NUL, or any
// ".." component (backslashes count as separators too).
std::string normalize_zip_entry(const std::string& raw, bool& is_dir) {
    is_dir = !raw.empty() && (raw.back() == '/' || raw.back() == '\\');
    if (raw.empty() || raw.size() > 4096) return "";
    if (raw.find('\0') != std::string::npos) return "";
    if (raw[0] == '/' || raw[0] == '\\') return "";
    if (raw.size() >= 2 && raw[1] == ':' &&
        ((raw[0] >= 'a' && raw[0] <= 'z') || (raw[0] >= 'A' && raw[0] <= 'Z')))
        return "";
    std::vector<std::string> parts;
    size_t start = 0;
    while (start <= raw.size()) {
        size_t slash = raw.find_first_of("/\\", start);
        std::string part = raw.substr(
            start, slash == std::string::npos ? std::string::npos : slash - start);
        if (part == "..") return "";  // traversal
        if (!part.empty() && part != ".") parts.push_back(part);
        if (slash == std::string::npos) break;
        start = slash + 1;
    }
    return join_path(parts);
}

struct ZipEntry {
    std::string name;  // normalized, no trailing slash
    bool is_dir = false;
};

// Reads and validates only the central directory (tail + CD segment),
// enforcing archive/entry/count/uncompressed-size/ratio limits.
// Returns {} on any structural violation; unsafe entry names are
// skipped individually.
std::vector<ZipEntry> read_zip_entries(const std::string& archive) {
    std::error_code ec;
    uintmax_t file_size = fs::file_size(archive, ec);
    if (ec || file_size < 22 || file_size > kMaxZipArchiveSize) return {};
    std::ifstream in(archive, std::ios::binary);
    if (!in) return {};
    size_t tail_size = static_cast<size_t>(std::min<uintmax_t>(file_size, 22 + 65535));
    std::vector<uint8_t> tail(tail_size);
    in.seekg(static_cast<std::streamoff>(file_size - tail_size));
    if (!in.read(reinterpret_cast<char*>(tail.data()), static_cast<std::streamsize>(tail_size)))
        return {};
    // Find EOCD whose comment length lands exactly at EOF.
    size_t eocd = std::string::npos;
    for (size_t i = tail_size - 22 + 1; i-- > 0;) {
        if (tail[i] == 0x50 && tail[i + 1] == 0x4B && tail[i + 2] == 0x05 &&
            tail[i + 3] == 0x06 &&
            i + 22 + read_u16(tail, i + 20) == tail_size) {
            eocd = i;
            break;
        }
    }
    if (eocd == std::string::npos) return {};
    size_t eocd_pos = static_cast<size_t>(file_size) - tail_size + eocd;
    uint16_t disk = read_u16(tail, eocd + 4);
    uint16_t cd_disk = read_u16(tail, eocd + 6);
    uint16_t entries_disk = read_u16(tail, eocd + 8);
    uint16_t total = read_u16(tail, eocd + 10);
    uint32_t cd_size = read_u32(tail, eocd + 12);
    uint32_t cd_offset = read_u32(tail, eocd + 16);
    if (disk != 0 || cd_disk != 0 || entries_disk != total) return {};
    if (total > kMaxZipEntries) return {};
    // ZIP64 sentinels: unsupported rather than trusting 64-bit fields.
    if (total == 0xFFFF || cd_size == 0xFFFFFFFFu || cd_offset == 0xFFFFFFFFu)
        return {};
    if (cd_size > kMaxZipCentralDirSize) return {};
    if (static_cast<uint64_t>(cd_offset) + cd_size > eocd_pos) return {};
    if (cd_size < static_cast<uint64_t>(total) * 46) return {};

    std::vector<uint8_t> cd(cd_size);
    in.seekg(cd_offset);
    if (cd_size && !in.read(reinterpret_cast<char*>(cd.data()),
                            static_cast<std::streamsize>(cd_size)))
        return {};
    std::vector<ZipEntry> out;
    uint64_t total_uncompressed = 0;
    size_t p = 0;
    for (uint16_t n = 0; n < total; ++n) {
        if (p + 46 > cd.size()) return {};
        if (read_u32(cd, p) != 0x02014b50) return {};
        uint32_t compressed = read_u32(cd, p + 20);
        uint32_t uncompressed = read_u32(cd, p + 24);
        uint16_t name_len = read_u16(cd, p + 28);
        uint16_t extra_len = read_u16(cd, p + 30);
        uint16_t comment_len = read_u16(cd, p + 32);
        uint16_t disk_start = read_u16(cd, p + 34);
        uint32_t local_offset = read_u32(cd, p + 42);
        if (disk_start != 0 || local_offset >= cd_offset) return {};
        if (name_len == 0 || name_len > 4096) return {};
        if (p + 46 + name_len + extra_len + comment_len > cd.size()) return {};
        // Zip-bomb limits on the declared (expanded) sizes.
        if (uncompressed > kMaxZipEntryUncompressed) return {};
        total_uncompressed += uncompressed;
        if (total_uncompressed > kMaxZipTotalUncompressed) return {};
        if (uncompressed > (1u << 20) &&
            static_cast<uint64_t>(uncompressed) >
                static_cast<uint64_t>(compressed) * 100 + (1u << 20))
            return {};
        std::string raw(cd.begin() + static_cast<long>(p + 46),
                        cd.begin() + static_cast<long>(p + 46 + name_len));
        bool is_dir = false;
        std::string name = normalize_zip_entry(raw, is_dir);
        if (!name.empty()) out.push_back({name, is_dir});
        p += 46 + name_len + extra_len + comment_len;
    }
    return out;
}

}  // namespace

std::set<std::string> dirs_in_zip(const std::string& archive) {
    std::set<std::string> out;
    for (const auto& e : read_zip_entries(archive)) {
        // Parents of the entry (Path(file).parents, excluding '.');
        // a directory entry contributes itself as well.
        std::string cur = e.name;
        if (e.is_dir) out.insert(cur);
        while (true) {
            size_t slash = cur.rfind('/');
            if (slash == std::string::npos) break;
            cur = cur.substr(0, slash);
            if (!cur.empty()) out.insert(cur);
        }
    }
    return out;
}

std::vector<std::string> zip_namelist(const std::string& archive) {
    std::vector<std::string> out;
    for (const auto& e : read_zip_entries(archive))
        out.push_back(e.is_dir ? e.name + "/" : e.name);
    return out;
}

PluginSystem::PluginSystem()
    : executable_path_(get_executable_path(Env::from_real_environ())) {
    const char* base = __FILE__;
    base_package_path_ = fs::path(base).parent_path().parent_path().string();
}

void PluginSystem::register_plugin_spec(PluginSpec spec) {
    if (specs_.find(spec.module_name) == specs_.end()) {
        specs_.emplace(spec.module_name, std::move(spec));
    }
}

std::vector<std::string> PluginSystem::candidate_plugin_paths(const std::string& candidate) {
    fs::path p(candidate);
    std::error_code ec;
    if (!fs::is_directory(p, ec)) {
        throw std::invalid_argument("Invalid plugin directory: " + candidate);
    }
    std::vector<std::string> out;
    for (const auto& entry : fs::directory_iterator(p, ec)) {
        out.push_back(entry.path().string());
    }
    return out;
}

std::vector<std::string> PluginSystem::default_plugin_paths() const {
    std::vector<std::string> roots;
    auto add_roots = [&](const std::vector<std::string>& dirs, const std::string& folder) {
        for (const auto& d : dedup_keep_order(dirs)) {
            if (d == base_package_path_) continue;
            std::error_code ec;
            fs::path dir = fs::path(d) / folder;
            if (!fs::is_directory(dir, ec)) continue;
            for (const auto& entry : fs::directory_iterator(dir, ec)) {
                roots.push_back(entry.path().string());
            }
        }
    };
    // yt-dlp config folders: <dir>/plugins
    Env env = Env::from_real_environ();
    std::vector<std::string> cfg;
    for (const auto& d : get_user_config_dirs("yt-dlp", env)) cfg.push_back(d);
    for (const auto& d : get_system_config_dirs("yt-dlp")) cfg.push_back(d);
    add_roots(cfg, "plugins");
    // yt-dlp-plugins folders
    std::vector<std::string> plug;
    plug.push_back(executable_path_);
    for (const auto& d : get_user_config_dirs("", env)) plug.push_back(d);
    for (const auto& d : get_system_config_dirs("")) plug.push_back(d);
    add_roots(plug, "yt-dlp-plugins");
    // PYTHONPATH directories (sys.path, minus the base package path)
    for (const auto& p : sys_path_) {
        if (p == base_package_path_) continue;
        roots.push_back(p);
    }
    return roots;
}

std::vector<std::string> PluginSystem::search_locations(const std::string& fullname) const {
    std::vector<std::string> parts = split_dots(fullname);
    for (const auto& part : parts)
        if (!valid_name_part(part)) return {};  // no "../" escape from plugin dirs
    std::vector<std::string> out;
    for (const auto& candidate : plugin_dirs) {
        std::vector<std::string> locations;
        if (candidate == "default") {
            locations = default_plugin_paths();
        } else {
            locations = candidate_plugin_paths(candidate);
        }
        for (const auto& path : dedup_keep_order(locations)) {
            fs::path cand = fs::path(path) / join_path(parts);
            std::error_code ec;
            try {
                if (fs::is_directory(cand, ec)) {
                    out.push_back(cand.string());
                } else if ((ends_with(path, ".zip") || ends_with(path, ".egg") ||
                            ends_with(path, ".whl")) &&
                           fs::is_regular_file(path, ec)) {
                    if (dirs_in_zip(path).count(join_path(parts))) {
                        out.push_back(cand.string());
                    }
                }
            } catch (const std::exception&) {
                std::cerr << "Permission error while accessing modules in \"" << path << "\"\n";
            }
        }
    }
    return dedup_keep_order(out);
}

std::vector<std::string> PluginSystem::find_spec(const std::string& fullname) const {
    std::vector<std::string> locs = search_locations(fullname);
    if (locs.empty()) throw ModuleNotFoundError(fullname);
    return locs;
}

void PluginSystem::invalidate_caches() {
    // dirs_in_zip has no cache in this port (re-read each time).
}

std::vector<std::string> PluginSystem::directories() const {
    try {
        return find_spec(kPluginPackageName);
    } catch (const ModuleNotFoundError&) {
        return {};
    }
}

std::vector<PluginSystem::ModuleRef> PluginSystem::iter_modules(
    const std::string& subpackage) const {
    std::vector<ModuleRef> out;
    if (!valid_name_part(subpackage)) return out;
    std::string fullname = std::string(kPluginPackageName) + "." + subpackage;
    std::vector<std::string> locs;
    try {
        locs = find_spec(fullname);
    } catch (const ModuleNotFoundError&) {
        return out;
    }
    for (const auto& loc : locs) {
        std::error_code ec;
        if (!fs::is_directory(loc, ec)) {
            // Zip location: the loc is '<zip>/yt_dlp_plugins/<sub>'.
            std::string suffix = "/" + std::string(kPluginPackageName) + "/" + subpackage;
            if (ends_with(loc, suffix)) {
                std::string zip = loc.substr(0, loc.size() - suffix.size());
                std::string prefix = std::string(kPluginPackageName) + "/" + subpackage + "/";
                for (const auto& name : zip_namelist(zip)) {
                    if (name.rfind(prefix, 0) != 0) continue;
                    std::string rest = name.substr(prefix.size());
                    if (rest.empty() || rest.find('/') != std::string::npos) continue;
                    std::string stem = ends_with(rest, ".py")
                                           ? rest.substr(0, rest.size() - 3) : "";
                    if (!stem.empty() && valid_name_part(stem)) {
                        out.push_back({fullname + "." + stem, zip + "!" + name});
                    }
                }
            }
            continue;
        }
        for (const auto& entry : fs::directory_iterator(loc, ec)) {
            fs::path p = entry.path();
            std::string stem = p.stem().string();
            if (p.extension() == ".py" && valid_name_part(stem)) {
                out.push_back({fullname + "." + stem, p.string()});
            } else if (entry.is_directory(ec) && valid_name_part(p.filename().string()) &&
                       fs::exists(p / "__init__.py", ec)) {
                out.push_back({fullname + "." + p.filename().string(), p.string()});
            }
        }
    }
    return out;
}

std::map<std::string, PluginClass> PluginSystem::get_regular_classes(
    const std::vector<PluginClass>& classes, const std::string& module_name,
    const std::string& suffix) {
    std::map<std::string, PluginClass> out;
    for (const auto& cls : classes) {
        if (cls.name.size() < suffix.size() ||
            cls.name.compare(cls.name.size() - suffix.size(), suffix.size(), suffix) != 0) {
            continue;
        }
        if (cls.module_name.rfind(module_name, 0) != 0) continue;
        if (!cls.name.empty() && cls.name[0] == '_') continue;
        if (!cls.all.empty() &&
            std::find(cls.all.begin(), cls.all.end(), cls.name) == cls.all.end()) {
            continue;
        }
        if (cls.plugin_name.has_value()) continue;
        out[cls.name] = cls;
    }
    return out;
}

std::map<std::string, PluginClass> PluginSystem::load_plugins(const std::string& module_name) {
    if (!valid_name_part(module_name)) return {};
    auto spec_it = specs_.find(module_name);
    if (spec_it == specs_.end()) return {};
    PluginSpec& spec = spec_it->second;
    std::map<std::string, PluginClass> regular;
    const char* no_plugins = std::getenv("YTDLP_NO_PLUGINS");
    if ((no_plugins && *no_plugins) || plugin_dirs.empty()) return regular;

    for (const auto& mod : iter_modules(module_name)) {
        std::vector<std::string> parts = split_dots(mod.module_name);
        bool underscore = false;
        for (const auto& part : parts) {
            if (!part.empty() && part[0] == '_') underscore = true;
        }
        if (underscore) continue;
        try {
            if (!loader_) continue;
            std::vector<PluginClass> classes = loader_(mod.module_name, mod.path);
            for (const auto& [name, cls] :
                 get_regular_classes(classes, mod.module_name, spec.suffix)) {
                regular[name] = cls;
            }
        } catch (const std::exception& e) {
            std::cerr << "Error while importing module '" << mod.module_name << "'\n"
                      << e.what() << "\n";
            continue;
        }
    }

    // Compat: old plugin system using __init__.py next to the executable.
    if (std::find(plugin_dirs.begin(), plugin_dirs.end(), "default") != plugin_dirs.end()) {
        fs::path compat =
            fs::path(executable_path_) / kCompatPluginPackageName / module_name / "__init__.py";
        std::error_code ec;
        if (loader_ && fs::exists(compat, ec)) {
            try {
                std::string mod_name = std::string(kCompatPluginPackageName) + "." + module_name;
                std::vector<PluginClass> classes = loader_(mod_name, compat.string());
                for (const auto& [name, cls] :
                     get_regular_classes(classes, mod_name, spec.suffix)) {
                    regular[name] = cls;
                }
            } catch (const std::exception& e) {
                std::cerr << "Error while importing module '" << module_name << "'\n"
                          << e.what() << "\n";
            }
        }
    }

    spec.plugin_destination = regular;
    // Prepend to the main lookup (merge_dicts: regular wins).
    for (const auto& [k, v] : spec.destination) {
        if (regular.find(k) == regular.end()) regular[k] = v;
    }
    spec.destination = regular;
    return regular;
}

void PluginSystem::load_all_plugins() {
    for (const auto& [name, spec] : specs_) {
        (void)spec;
        load_plugins(name);
    }
    all_plugins_loaded = true;
}

}  // namespace ytdlp
