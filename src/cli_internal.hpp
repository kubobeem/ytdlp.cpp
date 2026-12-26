// Internal helpers shared by the cli_*.cpp translation units.
// Not part of the public API (see cli.hpp).
#pragma once

#include <cstdio>
#include <map>
#include <optional>
#include <ostream>
#include <string>
#include <vector>

#include "cli.hpp"

namespace ytdlp {
namespace cli_detail {

// Defined in cli_parse.cpp.
std::string lower(std::string s);
std::string trim(const std::string& s);
bool starts_with(const std::string& s, const std::string& p);
bool contains_ci(const std::string& s, const std::string& sub);
std::string fstr(const Value& v, const std::string& key);
double fnum(const Value& v, const std::string& key, double def = 0);
bool fhas(const Value& v, const std::string& key);
std::string human_bytes(double n);
std::string human_duration(double sec);
bool path_lexists(const std::string& path);
bool path_is_symlink(const std::string& path);
std::optional<std::string> resolve_path_symlinks(const std::string& path);
bool rename_replace(const std::string& tmp, const std::string& final_path);
// A claimed temp sibling plus the identity of the inode created
// for it, so a tool's output can be verified to still be that
// file (not a swapped-in symlink/FIFO/other regular file)
// before it is renamed over the destination.
struct ClaimedTemp {
    std::string path;
    unsigned long long dev = 0;
    unsigned long long ino = 0;
    bool have_id = false;
};
// When claimed is given, the inode identity is captured from
// the creating fd, not from a later lstat of the path.
std::string make_temp_sibling(const std::string& final_path,
                              ClaimedTemp* claimed = nullptr);
ClaimedTemp claim_temp_sibling(const std::string& final_path);
bool claimed_temp_intact(const ClaimedTemp& tmp);
std::FILE* open_output_nofollow(const std::string& path);
void maybe_warn_outdated(const CliOptions& opts, const CliDeps& deps,
                         std::ostream& err);

// Defined in cli_output.cpp.
std::string sanitize_ext(const std::string& ext);
std::string output_path_for(const std::string& tmpl, const Value& info,
                            const Value& format);
bool output_path_contained(const std::string& tmpl, const std::string& path);
bool is_symlink_path(const std::string& path);
void remove_partial_output(const std::string& path);
bool has_video(const Value& f);
bool has_audio(const Value& f);

}  // namespace cli_detail
}  // namespace ytdlp
