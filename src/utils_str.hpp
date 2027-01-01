// String helpers from yt_dlp/utils/_utils.py: js_to_json, strip_jsonp,
// truncate_string, remove_quotes/start/end, uppercase/lowercase_escape,
// limit_length, version_tuple, is_outdated_version, args_to_str,
// error_to_str, encode_compat_str, qualities, parse_m3u8_attributes,
// encode/decode_base_n, caesar, rot47, urshift, decode_packed_codes.
#pragma once
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace ytdlp {

std::string js_to_json(const std::string& code, const std::map<std::string, std::string>& vars = {},
                       bool strict = false);
std::string strip_jsonp(const std::string& code);
std::string truncate_string(const std::string& s, size_t left, size_t right = 0);
std::string remove_quotes(const std::string& s);
std::string remove_start(const std::string& s, const std::string& start);
std::string remove_end(const std::string& s, const std::string& end);
std::string uppercase_escape(const std::string& s);
std::string lowercase_escape(const std::string& s);
std::string limit_length(const std::string& s, size_t length);
std::vector<int> version_tuple(const std::string& v, bool lenient = false);
bool is_outdated_version(const std::string& version, const std::string& limit, bool assume_new = true);
// args_to_str renders argv as a copy-pasteable command line for the host
// shell: POSIX sh on non-Windows, cmd.exe on Windows (_WIN32). The two
// explicit variants exist so both quotings are testable on either host.
std::string args_to_str(const std::vector<std::string>& args);
std::string args_to_str_posix(const std::vector<std::string>& args);
std::string args_to_str_cmd(const std::vector<std::string>& args);
// error message of a std::exception (Python error_to_str).
std::string error_to_str(const std::exception& err);
std::string encode_compat_str(const std::string& s);
int qualities_quality(const std::vector<std::string>& quality_ids, const std::string& qid);
std::map<std::string, std::string> parse_m3u8_attributes(const std::string& attrib);
std::string encode_base_n(long long num, int n = 0, const std::string& table = "");
long long decode_base_n(const std::string& s, int n = 0, const std::string& table = "");
std::string caesar(const std::string& s, const std::string& alphabet, int shift);
std::string rot47(const std::string& s);
long long urshift(long long val, int n);
std::optional<std::string> decode_packed_codes(const std::string& code);

// --encoding / params['encoding'] (upstream write_string +
// YoutubeDL.encode): convert UTF-8 text to the named encoding,
// dropping characters it cannot represent (Python
// str.encode(enc, 'ignore')).  Empty encoding means the
// preferred encoding (UTF-8 here), matching write_string's
// falsy-encoding fallback.  Throws std::invalid_argument
// ("unknown encoding: X", Python LookupError's message) for a
// name this build cannot convert to: on POSIX (non-Android)
// iconv covers the full codec set; elsewhere a built-in table
// covers utf-8/ascii/latin-1/cp1252/utf-16/utf-32 families and
// anything else is an explicit error, never a silent no-op.
bool output_encoding_known(const std::string& encoding);
std::string encode_output_text(const std::string& text,
                               const std::string& encoding);

// --bidi-workaround / params['bidi_workaround'] (upstream
// YoutubeDL._bidi_workaround): run the message through bidiv,
// falling back to fribidi, both from PATH.  Returns nullopt
// when neither executable can be started (upstream then warns
// once and prints untransformed).  Upstream keeps a persistent
// pty child; this spawns per message, which is slower but
// keeps no fd/process state across messages.
bool bidi_workaround_available();
std::optional<std::string> bidi_workaround_transform(
    const std::string& message);

}  // namespace ytdlp
