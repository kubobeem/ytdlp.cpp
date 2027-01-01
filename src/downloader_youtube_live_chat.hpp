// YoutubeLiveChatFD: port of yt_dlp/downloader/youtube_live_chat.py
// (protocols youtube_live_chat / youtube_live_chat_replay).
//
// The pure parts already live in youtube_video.{hpp,cpp} (action
// parsing, continuation handling, endpoint/request planning, loop
// state); this class is the acquisition loop that connects them:
// watch page -> initial continuation + ytcfg -> frag 1 chat page ->
// innertube POSTs until the continuation is exhausted, appending
// one processed fragment per page through FragmentFD (so
// max_filesize / shared-budget accounting covers both the raw
// transfers and the assembled .json output).
//
// Sleep and clock are injectable so tests never wait in real time:
// the live timeoutMs pause goes through set_sleeper (default:
// std::this_thread::sleep_for, already capped at 120s by
// youtube_live_chat_sleep_ms) and the live start timestamp through
// set_now_ms (default: system clock).
//
// Deviations from upstream (deliberate, fail-closed):
//  - Unknown protocol / missing video_id / missing url throw
//    DownloadError up front (upstream KeyError / NameError midway).
//  - A repeated continuation id stops the loop with a warning and
//    finishes the file (upstream spins forever); see
//    youtube_live_chat_advance.
//  - A hard fragment cap (default 1,000,000, set_max_fragments for
//    tests) stops a hostile endless-unique-continuation replay the
//    same way, with a warning. Live chat is otherwise unbounded by
//    design, like upstream.
//  - Malformed replay offset / unparseable fragment JSON throw
//    DownloadError before anything is appended (upstream raises
//    ValueError from int() / json.loads at the same point).
//  - Retry layering matches upstream: fragment_retries covers
//    HTTPError escaping a fragment download (non-5xx in this
//    port's HttpFD); 5xx/transport errors are retried by the inner
//    HttpFD under the "retries" param, and a fragment download
//    returning false is an immediate failure, not retried.
//  - No cookie-auth (SAPISID) headers: this FD takes no cookie jar,
//    like F4mFD/IsmFD/MhtmlFD. generate_api_headers still emits the
//    client/visitor headers from the watch-page ytcfg.
#pragma once
#include <functional>
#include <string>

#include "downloader_fragment.hpp"
#include "infodict.hpp"

namespace ytdlp {

class YoutubeLiveChatFD : public FragmentFD {
public:
    YoutubeLiveChatFD(YdlHooks hooks = YdlHooks(),
                      Value params = Value::object({}),
                      UrlOpener urlopen = nullptr);
    std::string fd_name() const override { return "youtube_live_chat"; }
    bool real_download(const std::string& filename,
                       const Value& info_dict) override;

    // Test hooks: replace the real sleep / wall clock.
    void set_sleeper(std::function<void(long long ms)> sleeper) {
        sleeper_ = std::move(sleeper);
    }
    void set_now_ms(std::function<long long()> now_ms) {
        now_ms_ = std::move(now_ms);
    }
    void set_max_fragments(long long max_fragments) {
        max_fragments_ = max_fragments;
    }

private:
    std::function<void(long long ms)> sleeper_;
    std::function<long long()> now_ms_;
    long long max_fragments_ = 1000000;
};

}  // namespace ytdlp
