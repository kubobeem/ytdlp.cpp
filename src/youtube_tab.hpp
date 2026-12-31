// YouTube tab renderer parsing (2026-12-25): pure parts of
// yt_dlp/extractor/youtube/_tab.py (YoutubeTabBaseInfoExtractor).
// Network/tab fetching (_entries, _extract_data, YoutubeTabIE,
// YoutubePlaylistIE) is NOT here yet. Deviations: approximate_date
// and "now" are caller-injected (config/clock in Python); the
// accessibility-label duration fallback regex is simplified to a
// scan for "<n> <unit>" after "ago"; _grid_entries generic
// endpoint-URL branch reduces suitable()/_match_id of
// Tab/Playlist/Video to common channel/handle/playlist/watch
// shapes (no invidious/reserved-name table). _shelf_entries and
// _hashtag_tile_entry keep Python urljoin(base, None) == base, so
// a missing endpoint still yields the base-URL entry;
// shortsLockup accessibilityText title fallback is simplified to a
// ", ... views - play Short" suffix strip.
#pragma once
#include <optional>
#include <string>
#include <vector>
#include "extractor_common.hpp"
namespace ytdlp {

// _extract_basic_item_renderer: nullopt when no known renderer.
std::optional<Value> youtube_extract_basic_item_renderer(const Value& item);

// _extract_video
Value youtube_extract_video_renderer(const Value& renderer,
                                     bool approximate_date = false,
                                     long long now = 0);
// _extract_channel_renderer
Value youtube_extract_channel_renderer(const Value& renderer);
// _grid_entries (playlist/video/channel only; see header note)
std::vector<Value> youtube_grid_entries(const Value& grid_renderer,
                                        bool approximate_date = false,
                                        long long now = 0);
// _extract_lockup_view_model: nullopt for missing/unsupported type.
std::optional<Value> youtube_extract_lockup_view_model(
    const Value& view_model, bool approximate_date = false,
    long long now = 0);
// _rich_entries / _shelf_entries / _playlist_entries
std::vector<Value> youtube_rich_entries(const Value& rich_grid_renderer,
                                        bool approximate_date = false,
                                        long long now = 0);
std::vector<Value> youtube_shelf_entries(const Value& shelf_renderer,
                                         bool skip_channels = false,
                                         bool approximate_date = false,
                                         long long now = 0);
std::vector<Value> youtube_playlist_entries(const Value& video_list_renderer,
                                            bool approximate_date = false,
                                            long long now = 0);
// _music_reponsive_list_entry (upstream spelling)
std::optional<Value> youtube_music_responsive_list_entry(
    const Value& renderer);
// _video_entry / _hashtag_tile_entry / _post_thread_entries /
// _post_thread_continuation_entries / _report_history_entries.
// Deviation: YoutubeIE.suitable/_match_id are reduced to the common
// watch/youtu.be/shorts/live/embed URL shapes (list= exclusion and
// 11-char ids kept).
std::optional<Value> youtube_video_entry(const Value& renderer,
                                         bool approximate_date = false,
                                         long long now = 0);
std::optional<Value> youtube_hashtag_tile_entry(const Value& renderer);
std::vector<Value> youtube_post_thread_entries(const Value& renderer,
                                               bool approximate_date = false,
                                               long long now = 0);
std::vector<Value> youtube_post_thread_continuation_entries(
    const Value& continuation, bool approximate_date = false,
    long long now = 0);
std::vector<Value> youtube_report_history_entries(const Value& renderer);
// _extract_entries: continuation is reset, then set from the last
// renderer that carries one (Python continuation_list[0]).
std::vector<Value> youtube_extract_entries(const Value& parent_renderer,
                                           std::optional<Value>& continuation,
                                           bool approximate_date = false,
                                           long long now = 0);
// _get_uncropped / _extract_tab_id_and_name / _has_tab.
std::optional<std::string> youtube_get_uncropped(
    const std::optional<std::string>& url);
std::pair<std::string, std::string> youtube_extract_tab_id_and_name(
    const Value& tab);
bool youtube_has_tab(const Value& tabs, const std::string& tab_id);
// _extract_tab_renderers / _extract_selected_tab /
// _extract_sidebar_info_renderer.
std::vector<Value> youtube_extract_tab_renderers(const Value& response);
std::optional<Value> youtube_extract_selected_tab(const Value& tabs);
std::optional<Value> youtube_extract_sidebar_info_renderer(
    const Value& data, const std::string& info_renderer);
// _availability / _extract_availability.
std::optional<std::string> youtube_availability(
    std::optional<bool> is_private, std::optional<bool> needs_premium,
    std::optional<bool> needs_subscription,
    std::optional<bool> needs_auth, std::optional<bool> is_unlisted);
std::optional<std::string> youtube_extract_availability(
    const Value& data);
// _rich_grid_entries / _shelf_entries_from_content.
std::vector<Value> youtube_rich_grid_entries(const Value& contents,
                                             bool approximate_date = false,
                                             long long now = 0);
std::vector<Value> youtube_shelf_entries_from_content(
    const Value& shelf_renderer, bool approximate_date = false,
    long long now = 0);
// _extract_notification_renderer / _extract_notification_menu
// (pure parts; continuation returned via out param).
std::optional<Value> youtube_extract_notification_renderer(
    const Value& notification, bool approximate_date = false,
    long long now = 0);
std::vector<Value> youtube_extract_notification_menu(
    const Value& response, std::optional<Value>* continuation,
    bool approximate_date = false, long long now = 0);
// _extract_metadata_from_tabs (channel/community/post + playlist
// header semantics; now=0 uses wall clock like upstream, fixtures
// inject it for modified_date).
Value youtube_extract_metadata_from_tabs(const std::string& item_id,
                                         const Value& data,
                                         long long now = 0);
// passthrough_smuggled_data inner _smuggle.
Value youtube_smuggle_info(Value info, Value smuggled_data);
// _empty_playlist / _search_results request data.
Value youtube_empty_playlist(const std::string& item_id,
                             const Value& data, long long now = 0);
Value youtube_search_request_data(const std::string& query,
                                  const std::string& params);
// _search_results response parsing: content_keys in upstream
// order, first non-empty path wins, then _extract_entries.
// Continuation (next page query) via out param, reset first.
std::vector<Value> youtube_search_entries_from_response(
    const Value& response, std::optional<Value>& continuation,
    bool approximate_date = false, long long now = 0);
// _reload_with_unavailable_videos query / _report_playlist_authcheck.
bool youtube_is_playlist_data(const Value& data);
Value youtube_reload_unavailable_query(const std::string& item_id);
std::string youtube_playlist_authcheck_message(bool has_ytcfg,
                                               bool authenticated);
// _extract_from_tabs title / _extract_tab_endpoint routing.
std::string youtube_tabs_title(const Value& metadata,
                               const Value& selected_tab);
std::string youtube_tab_endpoint_name(const Value& resolve_response);
int youtube_inline_playlist_start(
    const std::vector<std::string>& ids, const std::string& last_id);
// _extract_inline_playlist next-page query construction from the
// last playlistPanelVideoRenderer watchEndpoint (network paging
// stays with the caller). index falls back to the video count.
Value youtube_inline_playlist_query(const Value& playlist,
                                    const std::string& playlist_id,
                                    const std::string& last_id,
                                    long long video_count);
// _notification_menu_entries continuation query: ctoken from the
// continuation renderer, empty object on the first page.
Value youtube_notification_menu_query(
    const std::optional<Value>& continuation);
}  // namespace ytdlp
