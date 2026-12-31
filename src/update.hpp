// Port of yt_dlp/update.py (628 lines).
// The networking part is NOT ported: yt_dlp/networking/ is core and must
// not be touched. All HTTP goes through an injected Downloader callable
// (std::function), so tests feed canned GitHub API JSON / assets.
// Differences from Python (deliberate):
//  - Ydl is a small struct of callbacks (report_warning / report_error /
//    to_screen / write_debug) plus a shared int* download_retcode. There
//    is no _format_err: the "unofficial build" warning is plain text,
//    without the ANSI colour codes Python adds.
//  - Python's UpdateInfo.binary_name default is evaluated once at class
//    definition time (None when running from source); here it is computed
//    live from the Updater's variant at query_update() time.
//  - _get_system_deprecation() is Python-version specific: always nullopt.
//  - _get_variant_and_executable_path(): there is no sys.frozen /
//    zipimporter in C++, so auto-detection returns "unknown" (with the
//    real executable path from /proc/self/exe). native_exe_variant()
//    implements the platform.machine()/libc mapping from the frozen
//    branch, for callers that need it.
//  - system_identifier() mirrors the Python shape but reports the C++
//    runtime ("C++17 (native ...)") instead of a Python version.
//  - update(): instead of Python's Windows atexit deletion of the
//    .old file (ping + del), removal is attempted immediately and,
//    if the running exe is locked, the stale .old is cleaned up at
//    the start of the next update(); if fname is missing but
//    fname.old exists (crashed/failed previous update), it is
//    restored first (rollback recovery). restart() and
//    current_git_head() exec argv directly via process_runner
//    (no std::system/popen, no shell).
//  - Python's update()/query_update() return None on failure paths;
//    here they return false / std::nullopt.
//  - _process_update_spec(): a malformed lock line (too few fields)
//    raises ValueError in Python; here it is skipped.
//  - query_update() with requested_tag == 'latest' and no
//    requested_version: Python's resolved_tag is None; here it falls
//    back to the requested tag ('latest').
//  - JSON parsing in _call_api() is a small hand-rolled extractor for
//    the top-level string fields tag_name/target_commitish/name/body
//    (no nlohmann/json or other external library).
#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace ytdlp {

// ---- errors thrown by a Downloader (cf. networking/exceptions.py) ----
class HttpError : public std::runtime_error {
public:
    explicit HttpError(int status, const std::string& what = "");
    int status() const { return status_; }

private:
    int status_;
};

class NetworkError : public std::runtime_error {
public:
    explicit NetworkError(const std::string& what) : std::runtime_error(what) {}
};

// _GitHubError: GitHub answered with an error webpage (HTTP 200).
class GitHubError : public std::runtime_error {
public:
    explicit GitHubError(const std::string& what) : std::runtime_error(what) {}
};

// Downloader: fetch url with headers, return the raw body bytes.
// Throws HttpError{status} / NetworkError on failure.
using Downloader = std::function<std::vector<uint8_t>(
    const std::string& url, const std::map<std::string, std::string>& headers)>;

// Minimal YoutubeDL interface used by update.py: only the methods the
// updater calls. download_retcode is shared by pointer (Python keeps it
// as ydl._download_retcode; _report_error() sets it to 100).
struct Ydl {
    std::function<void(const std::string&)> report_warning = [](const std::string&) {};
    // report_error(msg, expected): expected=true maps to Python's tb=False.
    std::function<void(const std::string&, bool)> report_error = [](const std::string&, bool) {};
    std::function<void(const std::string&)> to_screen = [](const std::string&) {};
    std::function<void(const std::string&)> write_debug = [](const std::string&) {};
    int* download_retcode = nullptr;
};

// Version constants, ported verbatim from yt_dlp/version.py.
// VARIANT / UPDATE_HINT are None there, hence std::nullopt defaults.
struct VersionInfo {
    std::string version = "2026.12.06";  // __version__
    std::string release_git_head = "7912b5ffb83f2ec6781f7945c295edd493522224";  // RELEASE_GIT_HEAD
    std::optional<std::string> variant;  // VARIANT
    std::optional<std::string> update_hint;  // UPDATE_HINT
    std::string channel = "stable";  // CHANNEL
    std::string origin = "yt-dlp/yt-dlp";  // ORIGIN
};

inline VersionInfo default_version_info() { return VersionInfo{}; }

inline const std::map<std::string, std::string>& update_sources() {
    static const std::map<std::string, std::string> sources = {
        {"stable", "yt-dlp/yt-dlp"},
        {"nightly", "yt-dlp/yt-dlp-nightly-builds"},
        {"master", "yt-dlp/yt-dlp-master-builds"},
    };
    return sources;
}

inline const std::string& repository() {
    static const std::string repo = "yt-dlp/yt-dlp";
    return repo;
}

// ---- pure helpers (mirroring update.py module-level functions) ----

// _VERSION_RE.fullmatch: (\d+\.)*\d+
bool is_version_string(const std::string& s);
// version_tuple(): split on [-.] and parse each part as int.
// Throws std::invalid_argument on a non-numeric part (Python: ValueError).
std::vector<long long> version_tuple(const std::string& v);
// _make_label(origin, tag, version=None)
std::string make_label(const std::string& origin, const std::string& tag,
                       const std::optional<std::string>& version = std::nullopt);
// _sha256_file(path): hex SHA-256 of the file. Throws on open/read error.
std::string sha256_file(const std::string& path);
// SHA-256 hex of in-memory bytes (used for the downloaded asset check).
std::string sha256_hex(const std::vector<uint8_t>& data);
// system_identifier(): 'C++17 (native <machine> <bits>) - <platform>
// (OpenSSL <ver>[, glibc <ver>])' -- same shape as Python's, but for the
// C++ runtime instead of a Python interpreter.
std::string system_identifier();
// _get_system_deprecation(): Python-version specific; always nullopt here.
inline std::optional<std::string> get_system_deprecation() { return std::nullopt; }
// What the variant of a PyInstaller-style exe on THIS machine would be
// (e.g. 'linux_exe' on glibc x86_64 Linux). Implements the
// platform.machine()/libc mapping from _get_variant_and_executable_path().
std::string native_exe_variant();
// _FILE_SUFFIXES lookup: 'yt-dlp' + suffix, or nullopt if not updateable
// by name (e.g. 'source' / 'unknown').
std::optional<std::string> binary_name_for_variant(const std::string& variant);
// is_non_updateable() for an explicit variant. variant_explicit is true
// when VARIANT was set (Python's `VARIANT`); it selects the 'unknown'
// vs 'other' fallback for variants missing from _NON_UPDATEABLE_REASONS.
std::optional<std::string> non_updateable_reason(
    const std::string& variant,
    const std::optional<std::string>& update_hint = std::nullopt,
    bool variant_explicit = false);
// _get_outdated_warning(): 90-day rule on __version__. Needs the
// non-updateable reason for the third line; pass it in (nullopt means
// updateable, so the 'Run "yt-dlp --update"...' text is used).
std::optional<std::string> outdated_warning(
    const VersionInfo& version, const std::optional<std::string>& non_updateable);
// Extract a top-level string field from a flat JSON object, honouring
// escapes (\" \\ \/ \b \f \n \r \t \uXXXX). Nullopt if absent/not a string.
std::optional<std::string> extract_json_string_field(const std::string& json,
                                                     const std::string& key);
// POSIX shell quoting of an argv list (Python shlex.join equivalent).
std::string shell_quote_argv(const std::vector<std::string>& argv);

// ---- ytdlp.cpp's own GitHub releases (kubobeem/ytdlp.cpp) ----
// The Updater above is the upstream yt-dlp port (yt-dlp_* binary
// assets). This project's own releases ship archives instead:
//   ytdlp-cpp-<tag>-linux-x86_64.tar.gz
//   ytdlp-cpp-<tag>-linux-arm64.tar.gz
//   ytdlp-cpp-<tag>-windows-x86_64.zip
//   SHA256SUMS
// (see .github/workflows/release.yml). The helpers below select
// exactly one of those assets and verify it against SHA256SUMS.
// Verification is fail-closed: a missing/duplicate asset, a
// missing/duplicate checksum entry, or a hash mismatch is an
// error, never "skip verification" (stricter than upstream's
// suffix match + warn-and-continue in query_update()).
struct ReleaseAsset {
    std::string name;
    std::string url;  // browser_download_url
    std::optional<long long> size;
};

struct OwnRelease {
    std::string tag;      // as published, e.g. "v0.1.4"
    std::string version;  // tag without a leading 'v'
    std::string html_url;
    std::vector<ReleaseAsset> assets;
};

// Archive name for (tag, os, arch); os/arch accept the usual
// spellings (linux/win32/windows, x86_64/amd64, aarch64/arm64).
// Nullopt for combinations with no published asset (e.g.
// windows/arm64, darwin) or a malformed tag.
std::optional<std::string> own_release_asset_name(const std::string& tag,
                                                  const std::string& os,
                                                  const std::string& arch);
// Same for this machine (compile-time OS + uname machine).
std::optional<std::string> native_own_release_asset_name(
    const std::string& tag);

// Parse a GitHub releases/latest JSON body. Nullopt when the tag
// is missing/malformed, an asset name is duplicated or contains
// a path separator/control character, or a download URL is not
// https://github.com/... (the only host release assets use).
std::optional<OwnRelease> parse_own_release(const std::string& json);

// Exact-name asset lookup; nullopt when absent (duplicates were
// already rejected by parse_own_release).
std::optional<ReleaseAsset> select_release_asset(const OwnRelease& release,
                                                 const std::string& name);
// Asset for (os, arch) plus the SHA256SUMS asset, in that order;
// nullopt when either is missing.
std::optional<std::pair<ReleaseAsset, ReleaseAsset>> select_own_release_assets(
    const OwnRelease& release, const std::string& os,
    const std::string& arch);

// SHA256SUMS entry for an exact filename. Lines must be
// "<64 hex><space><space-or-*><filename>"; a duplicate entry
// (even an identical one) or a malformed line naming the file
// yields nullopt. Other files' lines are ignored.
std::optional<std::string> sha256sums_entry(const std::string& sums_text,
                                            const std::string& filename);
// True only when the entry exists and equals sha256(bytes).
bool verify_sha256sums_entry(const std::vector<uint8_t>& bytes,
                             const std::string& sums_text,
                             const std::string& filename);

struct UpdateInfo {
    std::string tag;
    std::optional<std::string> version;
    std::optional<std::string> requested_version;
    std::optional<std::string> commit;
    std::optional<std::string> binary_name;
    std::optional<std::string> checksum;
};

struct UpdaterConfig {
    VersionInfo version;  // CHANNEL/ORIGIN/__version__/etc; replaceable for tests
    std::map<std::string, std::string> sources = update_sources();
    // detect_variant() seam: if set, this variant is used directly
    // (tests pass 'source' / 'linux_exe' / ...). Otherwise VARIANT from
    // VersionInfo wins, else auto-detection ("unknown", see header).
    std::optional<std::string> variant_override;
    // Executable path for filename()/update(). Empty = auto-detect
    // (/proc/self/exe, else argv[0]).
    std::string executable_path;
    // Command line for restart(). Empty = unknown (restart() throws).
    std::vector<std::string> argv;
};

class Updater {
public:
    // target: as passed to `yt-dlp --update <target>`; nullopt = no
    // target (use the default channel). Mirrors Updater.__init__.
    Updater(Ydl& ydl, Downloader downloader,
            std::optional<std::string> target = std::nullopt,
            UpdaterConfig config = {});

    // Parsed target (cf. __init__ attributes).
    const std::string& requested_channel() const { return requested_channel_; }
    const std::string& requested_tag() const { return requested_tag_; }
    const std::optional<std::string>& requested_repo() const { return requested_repo_; }
    bool exact() const { return exact_; }
    const std::string& identifier() const { return identifier_; }
    bool restart_blocked() const { return restart_blocked_; }

    std::string current_version() const { return config_.version.version; }
    std::string current_commit() const { return config_.version.release_git_head; }

    // detect_variant() / _get_variant_and_executable_path()
    std::string detect_variant() const;
    std::pair<std::string, std::string> variant_and_executable_path() const;
    // current_git_head(): 'git -C <exe dir> rev-parse --short HEAD'
    // via direct exec, only when variant == 'source'.
    std::optional<std::string> current_git_head() const;

    std::optional<std::string> is_non_updateable() const;
    std::optional<std::string> binary_name() const;
    std::optional<std::string> outdated_warning() const;
    std::string filename() const;  // realpath of the executable path
    const std::vector<std::string>& cmd() const { return config_.argv; }

    // _download_asset(name, tag=None): latest/download or download/{tag}.
    // Throws GitHubError if the first 512 bytes contain '<!DOCTYPE html>'.
    std::vector<uint8_t> download_asset(const std::string& name,
                                        std::optional<std::string> tag = std::nullopt);
    // _get_version_info(tag) -> (requested_version, target_commitish).
    // A version-like tag returns (tag, nullopt) without any API call.
    std::pair<std::optional<std::string>, std::optional<std::string>> get_version_info(
        const std::string& tag);
    // _download_update_spec(source_tags): 404 skips to the next tag.
    std::optional<std::string> download_update_spec(
        const std::vector<std::optional<std::string>>& source_tags);
    // _process_update_spec(lockfile, resolved_tag): lockV2/lock, both
    // supported; nullopt when the build is blocked for this identifier.
    std::optional<std::string> process_update_spec(const std::string& lockfile,
                                                   const std::string& resolved_tag);
    // _version_compare(a, b): version-tuple >= if 'a.b' is version-like,
    // else a == b. (Must not be called when exact() is true, per Python.)
    bool version_compare(const std::string& a, const std::string& b) const;

    std::optional<UpdateInfo> query_update(bool output = false);
    // update(): no argument queries first (Python's NO_DEFAULT).
    // update(info): nullopt means "no update" -> false.
    bool update();
    bool update(const std::optional<UpdateInfo>& update_info);
    // restart(): execs cmd() directly (no shell), returns the
    // returncode (-signal when killed by one, -1 when not started).
    // Throws std::runtime_error when the command is unknown. When
    // blocked (unofficial repo / unverified build), reports the error
    // and returns ydl._download_retcode instead.
    int restart();
    void block_restart(const std::string& msg);

    // Error helpers (mirroring the _report_* methods; _report_error
    // sets *ydl.download_retcode = 100).
    void report_error(const std::string& msg, bool expected = false);
    bool report_permission_error(const std::string& file);
    bool report_network_error(const std::string& action, const std::string& delim = ";",
                              const std::optional<std::string>& tag = std::nullopt);

private:
    struct ApiInfo {
        std::optional<std::string> tag_name;
        std::optional<std::string> target_commitish;
        std::optional<std::string> name;
        std::optional<std::string> body;
    };
    ApiInfo call_api(const std::string& tag);

    Ydl& ydl_;
    Downloader downloader_;
    UpdaterConfig config_;
    std::string requested_channel_;
    std::string requested_tag_ = "latest";
    std::optional<std::string> requested_repo_;
    bool exact_ = false;
    std::string identifier_;
    bool restart_blocked_ = false;
    std::string restart_block_msg_;
};

// run_update(ydl): deprecated in Python; kept as a thin wrapper.
bool run_update(Ydl& ydl, Downloader downloader, UpdaterConfig config = {});

}  // namespace ytdlp
