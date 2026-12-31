// CLI wiring for filesystem / output options (worker 6/8):
// --paths/-P, typed --output/-o, --output-na-placeholder,
// --autonumber-{size,start}, --restrict/--windows-filenames (+ --no-*),
// --trim-filenames/--trim-file-names, overwrites tri-state
// (-w/--no-overwrites, --force/--yes-overwrites, --no-force-overwrites),
// --part/--no-part, --mtime/--no-mtime, --download-archive (+ --no-*),
// --break-on-existing (+ --no-*), --force-*-archive aliases, --id,
// -a/--batch-file short form, and the --load-info-json consumer.
//
// The hand-written CLI parser (cli_parse.cpp) previously reported most
// of these as "unknown option" even though the OptionParser layer
// (options_table.hpp) and the YoutubeDL library layer already know
// them.  This module owns the parse-side state and the CLI-side
// consumers so the connection points in cli_parse/cli_run stay minimal.
#pragma once

#include <map>
#include <optional>
#include <string>

#include "infodict.hpp"

namespace ytdlp {

enum class CliOverwrites {
    Default,   // neither flag given (existing CLI behaviour)
    Force,     // --force-overwrites / --yes-overwrites
    No,        // -w / --no-overwrites: overwrite nothing
    NoForce,   // --no-force-overwrites: media kept, sidecars overwritten
};

struct CliFileOptions {
    // --paths [TYPES:]PATH, keyed by type ("home" is the only type
    // with a CLI consumer; other types are rejected at parse time).
    std::map<std::string, std::string> paths;
    // Typed --output templates keyed by type.  Only "default" has a
    // CLI consumer; other types are rejected at parse time.
    std::map<std::string, std::string> outtmpl;
    bool outtmpl_explicit = false;
    std::optional<std::string> outtmpl_na_placeholder;
    std::optional<long long> autonumber_start;
    std::optional<long long> autonumber_size;
    std::optional<bool> restrict_filenames;
    std::optional<bool> windows_filenames;
    std::optional<long long> trim_file_name;
    CliOverwrites overwrites = CliOverwrites::Default;
    std::optional<bool> nopart;     // --part=false / --no-part=true
    std::optional<bool> updatetime; // --mtime / --no-mtime
    // --download-archive FILE; empty string == --no-download-archive.
    std::optional<std::string> download_archive;
    bool break_on_existing = false;
    bool force_write_download_archive = false;
    bool useid = false;  // --id (deprecated upstream, still wired)
};

// True when `name` (a long option including "--") belongs to this
// module.  cli_parse consults this before reporting unknown option.
bool cli_file_option_known(const std::string& name);
// True when the option takes a value.
bool cli_file_option_takes_value(const std::string& name);
// Apply one long option.  `value` is set for value options.
// Returns "" on success, else a user-facing error message.
std::string cli_file_option_apply(CliFileOptions& files,
                                  const std::string& name,
                                  const std::optional<std::string>& value);

// Reset the per-run autonumber counter (called once per run_cli).
void cli_files_reset_autonumber();

// Inject the params the library layer (YoutubeDL / downloaders)
// consumes, using upstream dest names.
void cli_files_apply_params(const CliFileOptions& files, Value& params);

// Effective output template: typed default (or `fallback`) with the
// --paths home prefix applied when the template is relative.
std::string cli_files_effective_template(const CliFileOptions& files,
                                         const std::string& fallback);

// Expand + sanitize the output path for one item, honouring
// restrict/windows/trim/na-placeholder/autonumber.  Metadata values
// can never introduce directory structure: separators inside values
// are neutralized during expansion and every component is rebuilt
// (same traversal boundary as cli_output's output_path_for).
// `effective_template` must come from cli_files_effective_template
// so the caller can run the containment check against it.
std::string cli_files_output_path(const CliFileOptions& files,
                                  const std::string& effective_template,
                                  const Value& info, const Value& format);

// Download archive.  Archive id is "<extractor.lower()> <id>"
// (upstream make_archive_id), plus any _old_archive_ids.
std::optional<std::string> cli_files_archive_id(
    const std::string& extractor, const Value& info);
// True when the item is recorded.  Sets *error on a malformed
// archive (oversized / unreadable non-missing file).
bool cli_files_in_archive(const CliFileOptions& files,
                          const std::string& extractor, const Value& info,
                          std::string* error);
// Append the item to the archive (no-follow, creates parent dirs).
// Returns "" on success / no archive configured, else an error.
std::string cli_files_record_archive(const CliFileOptions& files,
                                     const std::string& extractor,
                                     const Value& info);

// --load-info-json consumer: read + parse the info dict file
// (size/node capped).  Returns nullopt and sets *error on failure.
std::optional<Value> cli_files_load_info_json(const std::string& path,
                                              std::string* error);

}  // namespace ytdlp
