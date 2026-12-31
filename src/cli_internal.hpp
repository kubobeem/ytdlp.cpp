// Internal helpers shared by the cli_*.cpp translation units.
// Not part of the public API (see cli.hpp).
#pragma once

#include <cstdio>
#include <map>
#include <optional>
#include <ostream>
#include <streambuf>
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
// Verbosity/display resolution (upstream __init__.py semantics):
// quiet defaults to get-*/-j/--print-json, noprogress to quiet.
bool cli_quiet(const CliOptions& opts);
bool cli_noprogress(const CliOptions& opts);
// Screen (info) output is suppressed in quiet mode unless verbose
// (then it goes to stderr, like upstream's screen stream).
bool cli_screen_suppressed(const CliOptions& opts);
// Terminal boundary for log/screen text: C0 (except tab), DEL and
// C1 controls become '?'. Data output (JSON, --get-*) is exempt.
std::string sanitize_log_text(const std::string& s);
// --color policy for "stdout"/"stderr": always/never/no_color are
// absolute; auto* consults NO_COLOR/TERM/isatty of the real fd.
bool cli_color_enabled(const CliOptions& opts, const char* stream);
// Line filter for the CLI error stream: sanitizes control chars,
// drops WARNING lines under --no-warnings (or demotes them to
// [debug] under --verbose), and colors WARNING:/ERROR: heads when
// the stderr color policy allows. Progress (CR) segments pass.
class CliErrFilterBuf : public std::streambuf {
  public:
    CliErrFilterBuf(std::ostream& sink, const CliOptions& opts);
    ~CliErrFilterBuf() override;
    void flush_partial();
  protected:
    int overflow(int c) override;
    int sync() override;
  private:
    void emit_segment(char delim);
    std::ostream& sink_;
    CliOptions opts_;
    std::string line_;
};

// Defined in cli_run.cpp. SponsorBlock after_filter step: fetch
// segments for mark/remove categories and set
// info["sponsorblock_chapters"]. Returns false (with *error set)
// when the API cannot be reached / the reply is over budget:
// fail-closed, never silently skip a requested removal.
bool apply_sponsorblock_fetch(Value& info, const std::string& extractor,
                              const CliOptions& opts, const CliDeps& deps,
                              std::ostream& out, std::ostream& err,
                              std::string* error);
// SponsorBlock post_process step: run ModifyChaptersPP over the
// downloaded file (mark chapters arranged, remove segments cut).
// No-op when no sponsorblock categories are active.
int apply_sponsorblock_modify_chapters(const Value& info,
                                       const std::string& media_path,
                                       const CliOptions& opts,
                                       std::ostream& out,
                                       std::ostream& err);

// Defined in cli_output.cpp.
std::string sanitize_ext(const std::string& ext);
std::string output_path_for(const std::string& tmpl, const Value& info,
                            const Value& format,
                            const CliOptions* opts = nullptr);
// Template with any --paths home prefix folded in, for the
// containment check (the home dir is user-specified, so the
// resolved path must stay under it, not under ".").
std::string effective_output_template(const CliOptions& opts);
bool output_path_contained(const std::string& tmpl, const std::string& path);
bool is_symlink_path(const std::string& path);
void remove_partial_output(const std::string& path);
bool has_video(const Value& f);
bool has_audio(const Value& f);

}  // namespace cli_detail
}  // namespace ytdlp
