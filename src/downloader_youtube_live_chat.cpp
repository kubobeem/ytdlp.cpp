// Port of yt_dlp/downloader/youtube_live_chat.py (see header).
#include "downloader_youtube_live_chat.hpp"

#include <chrono>
#include <thread>

#include "extractor_common.hpp"  // parse_json_capped
#include "utils_misc.hpp"        // RetryManager, sanitize_retry_count
#include "youtube_base.hpp"      // extract_ytcfg / initial data / api headers
#include "youtube_video.hpp"     // live_chat pure parts + loop state

namespace ytdlp {
namespace {

std::vector<uint8_t> to_bytes(const std::string& s) {
    return {s.begin(), s.end()};
}

// json.dumps(v, ensure_ascii=False) separators (', ' / ': '), for
// the innertube request body. Scalar rendering (incl. string
// escaping) reuses Value::dump, same as youtube_video's fragment
// lines.
std::string dump_python_json(const Value& v) {
    if (v.is_array()) {
        std::string out = "[";
        bool first = true;
        for (const auto& item : v.as_array()) {
            if (!first) out += ", ";
            first = false;
            out += dump_python_json(item);
        }
        out += "]";
        return out;
    }
    if (v.is_object()) {
        std::string out = "{";
        bool first = true;
        for (const auto& kv : v.as_object()) {
            if (!first) out += ", ";
            first = false;
            out += Value(kv.first).dump();
            out += ": ";
            out += dump_python_json(kv.second);
        }
        out += "}";
        return out;
    }
    return v.dump();
}

long long default_now_ms() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::system_clock::now().time_since_epoch())
        .count();
}

}  // namespace

YoutubeLiveChatFD::YoutubeLiveChatFD(YdlHooks hooks, Value params,
                                     UrlOpener urlopen)
    : FragmentFD(std::move(hooks), std::move(params),
                 std::move(urlopen)) {
    sleeper_ = [](long long ms) {
        if (ms > 0)
            std::this_thread::sleep_for(std::chrono::milliseconds(ms));
    };
    now_ms_ = default_now_ms;
}

bool YoutubeLiveChatFD::real_download(const std::string& filename,
                                      const Value& info_dict) {
    const std::string protocol = info_dict.get_string("protocol");
    if (protocol != "youtube_live_chat" &&
        protocol != "youtube_live_chat_replay")
        throw DownloadError(
            "YoutubeLiveChatFD: unsupported protocol '" + protocol +
            "'");
    const std::string video_id = info_dict.get_string("video_id");
    if (video_id.empty())
        throw DownloadError("YoutubeLiveChatFD: no video_id in info dict");
    const std::string url = info_dict.get_string("url");
    if (url.empty())
        throw DownloadError("YoutubeLiveChatFD: no url in info dict");

    to_screen("[" + fd_name() + "] Downloading live chat");
    if (!param_bool("skip_download", false) &&
        protocol == "youtube_live_chat")
        report_warning(
            "Live chat download runs until the livestream ends. "
            "If you wish to download the video simultaneously, run a "
            "separate yt-dlp instance");

    const bool test = param_bool("test", false);
    const long long start_time_ms = now_ms_();

    FragCtx ctx;
    ctx.filename = filename;
    ctx.live = LiveMode::Yes;  // upstream ctx['live'] = True
    prepare_and_start_frag_download(ctx, info_dict);

    // dl_fragment: info http_headers merged under per-request
    // headers (upstream HTTPHeaderDict(info, headers)); with no
    // per-request headers, download_fragment applies the info
    // headers itself (incl. cross-origin sensitive stripping).
    auto dl_fragment = [&](const std::string& frag_url,
                           const std::optional<std::string>& data,
                           const std::optional<HTTPHeaderDict>& headers) {
        return download_fragment(ctx, frag_url, info_dict, headers, data);
    };

    // Initial watch page: continuation + ytcfg live there.
    ctx.fragment_index = 0;
    if (!dl_fragment(url, std::nullopt, std::nullopt)) return false;
    auto raw_initial = read_fragment(ctx);
    if (!raw_initial) return false;
    const std::string initial_page(raw_initial->begin(),
                                   raw_initial->end());
    auto initial_data = youtube_extract_yt_initial_data(initial_page);
    if (!initial_data) return false;  // upstream RegexNotFoundError
    auto continuation_id =
        youtube_live_chat_initial_continuation(*initial_data);
    // No data yet but required to call append_fragment (upstream);
    // also settles the watch-page transfer against the budget.
    append_fragment(ctx, {});

    Value ytcfg = youtube_extract_ytcfg(initial_page);
    if (!ytcfg.is_object() || ytcfg.as_object().empty()) return false;
    const std::string api_key = ytcfg.get_string("INNERTUBE_API_KEY");
    const Value* context_v = ytcfg.find("INNERTUBE_CONTEXT");
    if (api_key.empty() || !context_v || !context_v->is_object() ||
        !context_v->truthy())
        return false;
    const Value innertube_context = context_v->deep_copy();
    std::optional<std::string> visitor_data;
    if (const Value* client = innertube_context.find("client");
        client && client->is_object()) {
        if (const Value* vd = client->find("visitorData");
            vd && vd->is_string() && !vd->as_string().empty())
            visitor_data = vd->as_string();
    }

    YoutubeLiveChatLoopState state =
        youtube_live_chat_begin(protocol, continuation_id);

    // download_and_parse_fragment: fragment_retries on HTTPError
    // only; a failed fragment download is an immediate failure
    // (upstream returns (False, None, None, None) without retry).
    auto download_and_parse =
        [&](const YoutubeLiveChatRequest& req,
            const std::optional<std::string>& data,
            const std::optional<HTTPHeaderDict>& headers,
            YoutubeLiveChatFragment& out) -> bool {
        int frag_retries = sanitize_retry_count(
            param_number("fragment_retries", 10), 10000);
        RetryManager rm(frag_retries,
                        [&](const std::string& err, int count,
                            int retries) {
                            report_retry(err, count, retries,
                                         req.frag_index);
                        });
        while (rm.next()) {
            try {
                ctx.fragment_index = req.frag_index;
                ctx.fragment_filename_sanitized.clear();
                if (!dl_fragment(req.url, data, headers)) return false;
                auto raw = read_fragment(ctx);
                if (!raw) return false;
                const std::string page(raw->begin(), raw->end());
                // extract_yt_initial_data, else plain JSON
                // (upstream: RegexNotFoundError or falsy -> loads).
                std::optional<Value> data_v =
                    youtube_extract_yt_initial_data(page);
                if (!data_v || !data_v->truthy()) {
                    try {
                        data_v = parse_json_capped(page);
                    } catch (const std::exception& e) {
                        throw DownloadError(
                            "YoutubeLiveChatFD: unparseable live chat "
                            "fragment " +
                            std::to_string(req.frag_index) + ": " +
                            e.what());
                    }
                }
                Value continuation =
                    youtube_live_chat_continuation_contents(*data_v);
                YoutubeLiveChatFragment fragment;
                switch (req.parse_mode) {
                    case YoutubeLiveChatParseMode::Live:
                        fragment = youtube_parse_live_chat_live(
                            continuation, start_time_ms, state.offset);
                        break;
                    case YoutubeLiveChatParseMode::RefreshBeginning:
                        if (auto refresh =
                                youtube_live_chat_refresh_beginning(
                                    continuation)) {
                            fragment = *refresh;
                        } else {
                            fragment =
                                youtube_parse_live_chat_replay(
                                    continuation);
                        }
                        break;
                    case YoutubeLiveChatParseMode::Replay:
                        fragment = youtube_parse_live_chat_replay(
                            continuation);
                        break;
                }
                if (fragment.offset_malformed)
                    throw DownloadError(
                        "YoutubeLiveChatFD: malformed "
                        "videoOffsetTimeMsec in fragment " +
                        std::to_string(req.frag_index));
                // Upstream sleeps inside parse_actions_live, before
                // appending; capped / dropped when non-positive.
                if (auto sleep_ms =
                        youtube_live_chat_sleep_ms(fragment.timeout_ms))
                    sleeper_(*sleep_ms);
                append_fragment(ctx, to_bytes(fragment.fragment));
                out = std::move(fragment);
                return true;
            } catch (const HTTPError& err) {
                rm.set_error(err.what());
                continue;
            }
        }
        return false;
    };

    while (auto req = youtube_live_chat_next_request(
               state, api_key, innertube_context)) {
        if (req->frag_index > max_fragments_) {
            report_warning(
                "Live chat fragment limit (" +
                std::to_string(max_fragments_) +
                ") reached; stopping. The downloaded chat may be "
                "incomplete");
            break;
        }
        std::optional<std::string> data;
        std::optional<HTTPHeaderDict> headers;
        if (req->body) {
            // Frag > 1: innertube POST. Headers are regenerated per
            // fragment (upstream), merged over the info headers.
            HTTPHeaderDict merged;
            if (const Value* hh = info_dict.find("http_headers");
                hh && hh->is_object()) {
                for (const auto& kv : hh->as_object())
                    if (kv.second.is_string())
                        merged.set(kv.first, kv.second.as_string());
            }
            YoutubeApiHeaderOptions options;
            options.params = params_;
            options.ytcfg = ytcfg;
            options.visitor_data = visitor_data;
            options.timestamp = now_ms_() / 1000;
            merged.update(youtube_generate_api_headers(options));
            merged.set("content-type", "application/json");
            headers = merged;
            data = dump_python_json(*req->body) + "\n";
        }
        YoutubeLiveChatFragment fragment;
        bool success = download_and_parse(*req, data, headers, fragment);
        YoutubeLiveChatLoopStep step =
            youtube_live_chat_advance(state, fragment, success, test);
        switch (step) {
            case YoutubeLiveChatLoopStep::Fail:
                return false;
            case YoutubeLiveChatLoopStep::Looping:
                report_warning(
                    "Live chat continuation repeated; stopping. The "
                    "downloaded chat may be incomplete");
                return finish_frag_download(ctx, info_dict);
            case YoutubeLiveChatLoopStep::TestBreak:
            case YoutubeLiveChatLoopStep::Finish:
                return finish_frag_download(ctx, info_dict);
            case YoutubeLiveChatLoopStep::Continue:
                break;
        }
    }
    // No initial continuation (upstream: while loop never runs), or
    // the fragment cap stopped us: finish what we have. An empty
    // file fails in finish_frag_download, like upstream.
    return finish_frag_download(ctx, info_dict);
}

}  // namespace ytdlp
