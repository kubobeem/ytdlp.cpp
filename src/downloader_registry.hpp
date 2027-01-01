// Downloader registry: port of yt_dlp/downloader/__init__.py
// (get_suitable_downloader / _get_suitable_downloader / PROTOCOL_MAP /
// shorten_protocol_name) plus the make_downloader factory.
//
// Python returns downloader classes; C++ returns canonical names:
//   "http" (HttpFD), "hls" (HlsFD), "ffmpeg" (FFmpegFD), "dash"
//   (DashSegmentsFD), "f4m" (F4mFD), "ism" (IsmFD), "mhtml"
//   (MhtmlFD), external exe names ("curl", "axel", "wget",
//   "aria2c", "httpie"), "rtmp" (RtmpFD, ffmpeg-delegated),
//   and the unported names ("niconico_live", "fc2_live",
//   (MhtmlFD), "niconico_live" (NiconicoLiveFD), external exe
//   names ("curl", "axel", "wget", "aria2c", "httpie"), and the
//   unported names ("rtmp", "fc2_live",
//   "websocket_frag", "youtube_live_chat", "bunnycdn", "soopvod").
//   "aria2c", "httpie"), and the
//   "fc2_live" (FC2LiveFD: heartbeat + ffmpeg; needs an injected
//   WebSocket, fails closed without one), and the unported names
//   ("rtmp", "niconico_live", "websocket_frag",
//   "youtube_live_chat", "bunnycdn", "soopvod").
//   "aria2c", "httpie"), "youtube_live_chat"
//   (YoutubeLiveChatFD, both live and replay protocols), and the
//   unported names ("rtmp", "niconico_live", "fc2_live",
//   "websocket_frag", "bunnycdn", "soopvod").
//   "bunnycdn" (BunnyCdnFD), and the unported names ("rtmp",
//   "niconico_live", "fc2_live", "websocket_frag",
//   "youtube_live_chat", "soopvod").
//   "soopvod" (SoopVodFD), and the unported names ("rtmp",
//   "youtube_live_chat", "bunnycdn").
// get_suitable_downloader_name returns "" for Python's None.
//
// Availability probes (ffmpeg -bsfs, curl -V, check_executable) run
// through the injected ProcessRunner, so tests never exec real
// binaries; the default runner is the real one.
#pragma once
#include <memory>
#include <optional>
#include <string>
#include "downloader_common.hpp"
#include "downloader_http.hpp"  // UrlOpener
#include "infodict.hpp"
#include "process_runner.hpp"

namespace ytdlp {

// PROTOCOL_MAP (protocol -> downloader name), incl. entries whose
// downloader is not ported yet (make_downloader returns nullptr);
// rtmp/rtmpe map to RtmpFD (ffmpeg-delegated, see
// downloader_external.hpp).
const std::map<std::string, std::string>& protocol_map();

std::string shorten_protocol_name(const std::string& proto, bool simplify = false);

// Mirrors get_suitable_downloader(info_dict, params, default='http',
// protocol=None, to_stdout=False).  `info` is copied internally
// (Python mutates info_dict['protocol']).  Returns "" when Python
// returns None.  `default_name` is the fallback for unknown protocols
// (Python's default=None in the hls/dash fragment-delegation calls;
// "http" for the top-level call).
std::string get_suitable_downloader_name(const Value& info, const Value& params,
                                         const std::string& protocol = "",
                                         bool to_stdout = false,
                                         ProcessRunner runner = default_process_runner(),
                                         const std::string& default_name = "http");

// Factory: build the downloader for a name from
// get_suitable_downloader_name / protocol_map /
// get_external_downloader_name.  Returns nullptr for unported
// downloaders (niconico_live, fc2_live, websocket_frag,
// youtube_live_chat, bunnycdn, soopvod).  `jar` mirrors
// ydl.cookiejar.
// downloaders (rtmp, fc2_live,
// downloaders (rtmp, niconico_live,
// websocket_frag, youtube_live_chat, bunnycdn, soopvod) and for
// downloaders (rtmp, niconico_live, fc2_live,
// youtube_live_chat, bunnycdn, soopvod) and for
// websocket_frag, bunnycdn, soopvod) and for
// websocket_frag, youtube_live_chat, soopvod) and for
// websocket_frag, youtube_live_chat, bunnycdn) and for
// names not yet wired up (dash/f4m/ism until their modules land
// land -- see README).  `jar` mirrors ydl.cookiejar.
std::unique_ptr<FileDownloader> make_downloader(const std::string& name, YdlHooks hooks,
                                                const Value& params, UrlOpener urlopen,
                                                ProcessRunner runner = default_process_runner(),
                                                std::shared_ptr<YoutubeDLCookieJar> jar = nullptr);
// exe_path: the --downloader name/path as given ("/opt/my-curl");
// external downloaders probe and run that path instead of the
// canonical executable name.
std::unique_ptr<FileDownloader> make_downloader(const std::string& name, YdlHooks hooks,
                                                const Value& params, UrlOpener urlopen,
                                                ProcessRunner runner,
                                                std::shared_ptr<YoutubeDLCookieJar> jar,
                                                const std::string& exe_path);

}  // namespace ytdlp
