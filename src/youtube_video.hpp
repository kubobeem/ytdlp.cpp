// YouTube video pure helpers (2026-12-25): port of the dependency-free
// parts of yt_dlp/extractor/youtube/_video.py (player JS variant/URL
// construction, chapters/heatmap/comment/storyboard parsing,
// playability checks, player context). Network/Innertube/format
// extraction (_extract_formats_and_subtitles, _real_extract, PO token,
// extraction loop, PO token fetch, signature/n solving) is NOT here
// yet; the pure format-stream/manifest processing below is. Deviations: extractor-arg values and
// "now" are caller-injected; warnings are dropped; upstream raises
// KeyError when a forced variant belongs to the other STS family
// (e.g. variant=tcl on a v5 player) -- here the original path is kept;
// _generate_comment_continuation is not ported yet.
#pragma once
#include <optional>
#include <string>
#include <utility>
#include <map>
#include <set>
#include <tuple>
#include <vector>
#include <functional>
#include "extractor_common.hpp"
namespace ytdlp {

// _PLAYER_JS_VARIANT_MAP (v5 then v8, insertion order preserved).
const std::vector<std::pair<std::string, std::string>>&
youtube_player_js_variant_map();

// _get_player_js_version: config value -> (sts, hash) or (nullopt,nullopt).
std::pair<std::optional<std::string>, std::optional<std::string>>
youtube_get_player_js_version(const std::string& config_value);
// _player_js_variant: config value -> validated variant name.
std::string youtube_player_js_variant(const std::string& config_value);

// _extract_player_info: nullopt where upstream raises ExtractorError.
std::optional<std::string> youtube_extract_player_info(
    const std::string& player_url);
struct PlayerIdVariantPath {
  std::optional<std::string> player_id;
  std::optional<std::string> variant;
  std::string player_path;
};
PlayerIdVariantPath youtube_get_player_id_variant_and_path(
    const std::string& player_url);
std::string youtube_player_js_cache_key(const std::string& player_url);

// _construct_player_url: exactly one of (player_id+variant) / player_url.
std::optional<std::string> youtube_construct_player_url(
    const std::optional<std::string>& player_id,
    const std::optional<std::string>& variant,
    const std::optional<std::string>& player_url,
    const std::string& variant_config = "",
    const std::string& version_config = "actual");
// _extract_player_url over ytcfg objects (raw=false applies construct).
std::optional<std::string> youtube_extract_player_url(
    const std::vector<Value>& ytcfgs, bool raw = false,
    const std::string& variant_config = "",
    const std::string& version_config = "actual");

// _extract_chapters_from_json / _from_engagement_panel: chapter list
// Value (array) or nullopt when duration missing (helper semantics).
std::optional<Value> youtube_extract_chapters_from_json(
    const Value& data, std::optional<double> duration);
Value youtube_extract_chapters_from_engagement_panel(
    const Value& data, std::optional<double> duration);
// _extract_heatmap: array Value or nullopt.
std::optional<Value> youtube_extract_heatmap(const Value& data);

// _extract_comment / _extract_comment_old (now injected for timestamp).
std::optional<Value> youtube_extract_comment(
    const Value& entities, const std::optional<std::string>& parent,
    long long now);
std::optional<Value> youtube_extract_comment_old(
    const Value& comment_renderer,
    const std::optional<std::string>& parent, long long now);

// _get_checkok_params / _generate_player_context.
Value youtube_get_checkok_params();
Value youtube_generate_player_context(
    std::optional<long long> sts = std::nullopt,
    bool use_ad_playback_context = false,
    const std::optional<std::string>& encrypted_context = std::nullopt);

// _is_agegated / _is_gated_community / _is_unplayable / _is_error_response.
bool youtube_is_agegated(const Value& player_response);
bool youtube_is_gated_community(const Value& player_response);
bool youtube_is_unplayable(const Value& player_response);
bool youtube_is_error_response(const Value& player_response);

// _real_extract age_limit expression: 18 iff isFamilySafe is False,
// meta isFamilyFriendly == 'false', or og:restrictions:age == '18+'.
int youtube_age_limit(std::optional<bool> is_family_safe,
                      const std::optional<std::string>& meta_family_friendly,
                      const std::optional<std::string>& og_age_restriction);
// _real_extract info['availability'] expression. badges are
// BadgeType names; is_private_detail is videoDetails.isPrivate
// (bool only), is_unlisted_micro microformat isUnlisted (bool only).
// Upstream precedence: premium/subscription badges count only when
// initial_data is present and is_private is known.
std::optional<std::string> youtube_video_availability(
    const std::vector<std::string>& badges,
    std::optional<bool> is_private_detail,
    std::optional<bool> is_unlisted_micro, bool has_initial_data,
    int age_limit);

// No-formats player-error classification (_real_extract inline
// block): kind is geo/sign_in/captcha/rate_limited/generic; nullopt
// when upstream would not raise (empty reason). Geo countries are
// the caller's (availableCountries / regionsAllowed).
struct YoutubeNoFormatsError {
  std::string kind;
  std::string message;
};
std::optional<YoutubeNoFormatsError> youtube_classify_no_formats(
    const std::vector<Value>& playability_statuses,
    bool is_authenticated);

// _extract_storyboard: storyboard format dicts.
std::vector<Value> youtube_extract_storyboard(
    const std::vector<Value>& player_responses, double duration);

// _extract_from_webpage pure part: Invidious alternate link (stops
// extraction upstream) else lazyYT + yvii video ids, in that order.
struct WebpageEmbeds {
  std::optional<std::string> invidious_url;
  std::vector<std::string> video_ids;
};
WebpageEmbeds youtube_extract_embeds_from_webpage(const std::string& webpage);

// ---- _extract_formats_and_subtitles pure parts ----
// q() over the fixed quality list; -1 for unknown/None.
int youtube_format_quality_value(const std::optional<std::string>& quality);
bool youtube_is_super_resolution(const std::string& url);
std::string youtube_solve_sig(const std::string& s,
                              const std::vector<int>& spec);
// build_fragments: range-chunked fragment dicts for a format with
// url+filesize (CHUNK_SIZE = 10MiB).
std::vector<Value> youtube_build_fragments(const Value& fmt);
// gvs_pot_required policy check.
bool youtube_gvs_pot_required(bool required, bool not_required_with_player_token,
                              bool not_required_for_premium,
                              bool is_premium_subscriber,
                              bool has_player_token);
// get_manifest_n_challenge.
std::optional<std::string> youtube_manifest_n_challenge(
    const std::string& manifest_url);

// Stateful format processing shared across player responses
// (language_map / itag_qualities / res_qualities / itags in upstream).
// Warnings (DRM/damaged/missing-pot) are dropped; config values that
// upstream reads from extractor args / params are injected.

// GVS PO-token policy for one client/protocol (injected; upstream reads
// it from the client ytcfg). Callbacks replace network/cache access:
// fetch_pot(required), sig_spec(player_url, sig_len), n_result(player_url,
// challenge). Empty callback = unavailable (format/manifest skipped,
// matching upstream cache-miss behaviour).
struct YoutubePotPolicy {
  bool required = false;
  bool not_required_with_player_token = false;
  bool not_required_for_premium = false;
  bool recommended = false;
};
struct YoutubeFormatCallbacks {
  std::function<std::optional<std::string>(bool)> fetch_pot;
  std::function<std::optional<std::vector<int>>(
      const std::optional<std::string>&, long long)>
      sig_spec;
  std::function<std::optional<std::string>(
      const std::optional<std::string>&, const std::string&)>
      n_result;
};
// 1st pass of _extract_formats_and_subtitles: collect n/sig challenges
// per player_url (nullopt key when client has no player URL).
struct YoutubeChallenges {
  std::map<std::optional<std::string>, std::set<std::string>> n;
  std::map<std::optional<std::string>, std::set<long long>> s;
};
YoutubeChallenges youtube_collect_challenges(
    const std::vector<Value>& player_responses,
    const std::map<std::string, std::optional<std::string>>& player_url_map);

struct YoutubeFormatProcessor {
  bool all_formats = false;        // formats=duplicate
  bool verbose = false;
  bool missing_pot_allowed = false;  // formats=missing_pot
  bool skip_bad_formats = true;      // formats=incomplete absent
  bool skip_player_js = false;       // player_skip=js
  bool dashy = false;                // formats=dashy
  bool live_from_start = false;      // --live-from-start param
  std::string live_status;           // e.g. "is_live"/"post_live"/other
  std::optional<long long> available_at;

  std::optional<std::string> original_language;  // language_map[10]
  std::optional<std::string> default_language;   // language_map[5]
  std::map<std::string, std::string> itag_qualities;
  // Insertion-ordered like upstream's dict: manifest quality fallback
  // takes min() by height distance, ties keep the earliest inserted.
  std::vector<std::pair<long long, std::optional<std::string>>>
      res_qualities{{0, std::nullopt}};
  // itags: itag -> set of (proto, language)
  std::map<std::optional<std::string>,
           std::set<std::pair<std::string, std::optional<std::string>>>> itags;

  // get_language_code_and_preference (updates language_map).
  std::pair<std::optional<std::string>, int> language_code_and_preference(
      const Value& fmt_stream);
  // get_stream_id: (itag, audioTrack.id, isDrc)
  std::tuple<std::optional<std::string>, std::optional<std::string>, bool>
  stream_id(const Value& fmt_stream) const;
  // process_format_stream; nullopt when missing-pot format is skipped.
  std::optional<Value> process_format_stream(
      const Value& fmt_stream, const std::string& proto, bool missing_pot,
      const std::string& client_name, std::optional<double> duration,
      bool super_resolution = false);
  // Cross-response state from upstream locals. Membership-only
  // (upstream stream_ids list is only tested with `in`); a set keeps
  // the dedup check O(log n) instead of a linear scan per format.
  std::set<std::tuple<std::optional<std::string>,
                      std::optional<std::string>, bool>>
      stream_ids;
  std::map<std::string, std::string> gvs_pots;  // per client_name

  bool needs_live_processing() const;
  // process_https_formats over one response's streaming_formats.
  std::vector<Value> process_https_formats(
      const std::vector<Value>& streaming_formats,
      const std::string& client_name,
      const std::optional<std::string>& player_url,
      std::optional<double> duration, const YoutubePotPolicy& policy,
      bool is_premium_subscriber, bool player_token_provided,
      const YoutubeFormatCallbacks& callbacks);
  // skip_manifests set computation.
  std::set<std::string> skip_manifests(
      std::set<std::string> config_skip,
      std::optional<double> duration) const;
  // HLS/DASH manifest URL transform (n solve + pot path append).
  // nullopt = manifest skipped (missing pot not allowed, or n
  // challenge present but unsolved). missing_pot_out is set for
  // process_manifest_format.
  std::optional<std::string> transform_manifest_url(
      const std::string& manifest_url, const std::string& proto,
      const std::string& client_name,
      const std::optional<std::string>& player_url,
      const YoutubePotPolicy& policy, bool is_premium_subscriber,
      bool player_token_provided, const YoutubeFormatCallbacks& callbacks,
      bool& missing_pot_out);
  // process_manifest_format: mutates f in place; false = duplicate skip.
  bool process_manifest_format(Value& f, const std::string& proto,
                               const std::string& client_name,
                               const std::optional<std::string>& itag,
                               bool missing_pot);
};

// _list_formats pure parts: live_broadcast_details (traverse list) +
// live_status derivation; formats/subtitles extraction stays caller-side.
struct YoutubeListFormatsMeta {
  Value live_broadcast_details;
  std::optional<std::string> live_status;
};
YoutubeListFormatsMeta youtube_list_formats_meta(const Value& microformats,
                                                 const Value& video_details);
// _list_formats DRM tail: if every format has_drm (vacuously true for
// none), set has_drm=true on all.
void youtube_apply_all_drm(std::vector<Value>& formats);
// _is_premium_subscriber (is_authenticated injected).
bool youtube_is_premium_subscriber(const Value& initial_data,
                                   bool is_authenticated);
// _get_available_at_timestamp (now injected; debug line dropped).
double youtube_available_at_timestamp(const Value& player_response,
                                      double now);

// _real_extract subtitle/automatic-caption construction (pure part).
// POT policy per client and the subs POT fetch are injected; warnings
// are dropped and the missing-languages report is returned as data
// (skipped_clients + remaining need_* sets). automatic_captions is the
// HLS/DASH-merged starting dict; formats get audio language filled in.
struct YoutubeSubsOptions {
  bool get_translated_subs = false;
  bool is_premium_subscriber = false;
  std::map<std::string, YoutubePotPolicy> pot_policy_by_client;
  std::function<std::optional<std::string>(const std::string& client_name)>
      fetch_subs_pot;
};
struct YoutubeSubsResult {
  Value subtitles = Value::object({});
  Value automatic_captions = Value::object({});
  std::set<std::string> skipped_clients;
  std::set<std::string> need_subs_langs;
  std::set<std::string> need_caps_langs;
};
YoutubeSubsResult youtube_extract_subtitles(
    const std::vector<Value>& player_responses, Value automatic_captions,
    std::vector<Value>& formats, const YoutubeSubsOptions& options);
// _generate_comment_continuation: initial comment-section
// continuation token (protobuf-shaped, base64).
std::string youtube_generate_comment_continuation(
    const std::string& video_id);
// live_chat subtitle entry from initial_data, or nullopt
// when there is no liveChatRenderer continuation.
// _comment_entries pure parts (network paging stays with the
// caller): sort-menu continuation from a comments header, and
// one page of comment threads with upstream dedup/pinned
// semantics. Tracker state is carried across pages by caller.
struct YoutubeCommentTracker {
  std::set<std::string> seen_comment_ids;
  std::set<std::string> pinned_comment_ids;
  long long running_total = 0;
  long long total_parent_comments = 0;
  long long total_reply_comments = 0;
  bool looping_detected = false;
};
std::optional<Value> youtube_comment_sort_continuation(
    const Value& contents, const std::string& comment_sort);
std::vector<Value> youtube_comment_thread_entries(
    const Value& contents, const Value& entity_payloads,
    const std::optional<std::string>& parent, long long now,
    YoutubeCommentTracker& tracker);
// YoutubeLiveChatFD pure parts: action parsing for replay/live
// fragments (network loop and sleeping stay with the caller).
// Fragment lines use upstream json.dumps(..., ensure_ascii=False)
// separators (', ' / ': '); float rendering still goes through
// Value::dump (%.17g), so non-integral floats may differ in text.
// has_offset distinguishes upstream offset=None (replay page with
// no replayChatItemAction) from a real offset of 0. When
// offset_malformed is set, upstream int(...) raised before
// appending/returning: the caller must discard fragment and
// continuation instead of treating the page as parsed.
struct YoutubeLiveChatFragment {
  std::string fragment;
  std::optional<std::string> continuation_id;
  long long offset = 0;
  bool has_offset = false;
  bool offset_malformed = false;
  std::optional<std::string> click_tracking_params;
  std::optional<long long> timeout_ms;
};
std::optional<long long> youtube_parse_live_timestamp(
    const Value& action);
YoutubeLiveChatFragment youtube_parse_live_chat_replay(
    const Value& live_chat_continuation);
YoutubeLiveChatFragment youtube_parse_live_chat_live(
    const Value& live_chat_continuation, long long start_time_ms,
    long long live_offset);
std::optional<YoutubeLiveChatFragment>
youtube_live_chat_refresh_beginning(
    const Value& live_chat_continuation);
std::optional<Value> youtube_live_chat_subtitle(
    const Value& initial_data, const std::string& video_id,
    const std::string& live_status);
// YoutubeLiveChatFD loop decisions (pure; network/sleep stay with
// the caller, who is担当B's downloader wiring). Mirrors upstream
// real_download: frag 1 fetches the chat page, later frags POST
// to the innertube endpoint with currentPlayerState offset-5000
// (floored at 0) and clickTracking when present. Deviations for
// safety, both explicit: a repeated continuation id stops the
// loop (upstream would spin forever), and the refresh sleep is
// capped at 120s / dropped when non-positive (upstream sleeps
// timeoutMs/1000 verbatim, raising on negatives).
enum class YoutubeLiveChatParseMode { Live, RefreshBeginning, Replay };
YoutubeLiveChatParseMode youtube_live_chat_parse_mode(
    const std::string& protocol, long long frag_index);
std::optional<std::string> youtube_live_chat_initial_continuation(
    const Value& initial_data);
// continuationContents.liveChatContinuation, or {} when absent
// (upstream try_get(...) or {}).
Value youtube_live_chat_continuation_contents(const Value& data);
struct YoutubeLiveChatEndpoints {
  std::string api_url;
  std::string chat_page_url;
};
// nullopt for protocols other than youtube_live_chat[_replay]
// (upstream leaves url undefined there).
std::optional<YoutubeLiveChatEndpoints> youtube_live_chat_endpoints(
    const std::string& protocol, const std::string& api_key,
    const std::string& continuation_id);
Value youtube_live_chat_request_body(
    const Value& innertube_context,
    const std::string& continuation_id, long long frag_index,
    long long offset,
    const std::optional<std::string>& click_tracking_params);
std::optional<long long> youtube_live_chat_sleep_ms(
    std::optional<long long> timeout_ms);
struct YoutubeLiveChatLoopState {
  std::string protocol;
  long long frag_index = 0;
  long long offset = 0;
  std::optional<std::string> continuation_id;
  std::optional<std::string> click_tracking_params;
  std::set<std::string> seen_continuations;
  bool looping_detected = false;
};
YoutubeLiveChatLoopState youtube_live_chat_begin(
    const std::string& protocol,
    std::optional<std::string> initial_continuation);
struct YoutubeLiveChatRequest {
  std::string url;
  std::optional<Value> body;  // nullopt on frag 1 (page fetch)
  long long frag_index = 0;
  YoutubeLiveChatParseMode parse_mode =
      YoutubeLiveChatParseMode::Replay;
};
// Plans the next fragment request and advances frag_index.
// nullopt when the loop is done (no continuation) or the
// protocol is unknown.
std::optional<YoutubeLiveChatRequest> youtube_live_chat_next_request(
    YoutubeLiveChatLoopState& state, const std::string& api_key,
    const Value& innertube_context);
enum class YoutubeLiveChatLoopStep {
  Continue,
  Finish,     // continuation exhausted
  Fail,       // fragment download failed
  TestBreak,  // params test: one fragment only
  Looping,    // repeated continuation id (safety stop)
};
YoutubeLiveChatLoopStep youtube_live_chat_advance(
    YoutubeLiveChatLoopState& state,
    const YoutubeLiveChatFragment& fragment, bool success,
    bool test);
// _invalid_player_response / _needs_live_processing.
std::optional<std::string> youtube_invalid_player_response(
    const Value& pr, const std::string& video_id);
bool youtube_needs_live_processing(const std::string& live_status,
                                   bool live_from_start);
// adjust_incomplete_format / set_audio_lang_from_orig_subs_lang.
Value youtube_adjust_incomplete_format(
    Value fmt, const std::string& note_suffix = "(Last 2 hours)",
    long long pref_adjustment = -10);
Value youtube_set_audio_lang_from_orig_subs_lang(
    Value formats, const std::string& lang_code);
// _get_requested_clients selection (default/all/excluded).
struct YoutubeRequestedClients {
  std::vector<std::string> requested;
  std::vector<std::string> excluded;
};
YoutubeRequestedClients youtube_get_requested_clients(
    const std::vector<std::string>& configured,
    const std::vector<std::string>& default_clients,
    const std::vector<std::string>& allowed_clients);
// Full _get_requested_clients: default set by auth/premium/JS
// runtime, unsupported-client warnings, exclusion (first
// occurrence only), music-url web_music append and cookie
// support filtering while authenticated, orderedSet dedup.
// error is set where upstream raises ExtractorError (empty
// selection before cookie filtering; an all-cookie-unsupported
// selection returns empty without error, like upstream).
struct YoutubeResolvedClients {
  std::vector<std::string> clients;
  std::vector<std::string> warnings;
  std::optional<std::string> error;
};
YoutubeResolvedClients youtube_resolve_requested_clients(
    const std::vector<std::string>& configured, bool authenticated,
    bool premium, bool js_runtime_available, const std::string& url,
    bool smuggled_is_music_url = false);
// extract_header / feed_entry pure parts.
std::string youtube_extract_header_continuation(const Value& contents,
                                              bool sort_new);
std::string youtube_feed_entry(const Value& feed_data,
                               const std::string& name);
// _report_pot_* skipped message builders (no token values).
std::string youtube_pot_format_skipped_message(
    const std::string& video_id, const std::string& client_name,
    const std::string& proto);
std::string youtube_pot_subtitles_skipped_message(
    const std::string& video_id, const std::string& client_name);
// append_client: first existing, unused, non-excluded client.
std::string youtube_append_client(
    const std::vector<std::string>& candidates,
    const std::vector<std::string>& known_clients,
    const std::vector<std::string>& excluded_clients,
    const std::vector<std::string>& used_clients);
// _player_js_variant_override_map: 'actual' clears overrides.
bool youtube_player_js_variant_is_actual(
    const std::vector<std::string>& input_values);
bool youtube_live_lack_early_segments(long long download_start,
                                      long long live_start);
// _webpage_client selection (warning text returned, not emitted).
struct YoutubeWebpageClient {
  std::string client;
  std::optional<std::string> warning;
};
YoutubeWebpageClient youtube_webpage_client(
    const std::optional<std::string>& configured);
// _get_config_po_token parsing/validation over extractor-arg strings
// ("CLIENT.CONTEXT+TOKEN", legacy "CLIENT+TOKEN" assumes GVS).
// Token values are caller-supplied; warnings/debug lines are returned
// as data and never include the token value itself (upstream includes
// the whole config string in the invalid-format warning; here it is
// redacted -- documented divergence).
struct YoutubeConfigPoToken {
  std::optional<std::string> token;
  std::vector<std::string> warnings;
  std::vector<std::string> debug;
};
YoutubeConfigPoToken youtube_get_config_po_token(
    const std::vector<std::string>& token_strs,
    const std::string& client, const std::string& context);
// _report_pot_* severity decision: true = report_warning,
// false = write_debug only.
bool youtube_pot_format_skipped_is_warning(const std::string& client_name);
bool youtube_pot_subtitles_skipped_is_warning(
    const std::string& client_name, bool subs_wanted);
// _prepare_live_from_start_formats pure transform: keep is_from_start
// formats, stamp is_live/protocol, drop is_from_start when not live.
// Fragment generation / manifest refetch stay with the caller.
std::vector<Value> youtube_prepare_live_from_start_formats(
    const std::vector<Value>& formats, bool is_live);
// _live_adaptive_fragments pure decisions.
int youtube_live_adaptive_url_feed_delay(int no_fragment_score);
bool youtube_live_adaptive_should_stop(int no_fragment_score);
// _load/_store_player_data_from_cache cache identity:
// (section "youtube-<name>", join_nonempty(cache_key, keys...)).
std::pair<std::string, std::string> youtube_player_data_cache_id(
    const std::string& name, const std::string& player_url,
    const std::vector<std::optional<std::string>>& cache_keys);
}  // namespace ytdlp
