// Tests for downloader_youtube_live_chat (YoutubeLiveChatFD).
// Network is a fake UrlOpener keyed by URL -- nothing real is
// fetched, and sleep/clock are injected so no test waits.
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <memory>
#include <map>
#include <string>
#include <vector>

#include <unistd.h>

#include "downloader_registry.hpp"
#include "downloader_youtube_live_chat.hpp"
#include "networking.hpp"
#include "test_common.hpp"

using namespace ytdlp;

namespace {

std::string tmpdir(const std::string& name) {
    std::string dir =
        "/tmp/ytlc_" + name + "_" + std::to_string((long long)getpid());
    std::string cmd = "mkdir -p " + dir;
    (void)std::system(cmd.c_str());
    return dir;
}

std::string read_file(const std::string& path) {
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) return "";
    std::string out;
    char buf[4096];
    size_t n;
    while ((n = std::fread(buf, 1, sizeof buf, f)) > 0) out.append(buf, n);
    std::fclose(f);
    return out;
}

bool file_exists(const std::string& path) {
    FILE* f = std::fopen(path.c_str(), "rb");
    if (f) std::fclose(f);
    return f != nullptr;
}

struct RecordedRequest {
    std::string url;
    std::string body;  // "" for GET
    std::map<std::string, std::string> headers;
};

struct FakeOpener {
    // url -> queued bodies; the last body repeats when exhausted.
    std::map<std::string, std::deque<std::string>> bodies;
    std::map<std::string, int> http_errors;  // throw HTTPError N times first
    std::map<std::string, int> http_error_status;  // default 500
    std::vector<RecordedRequest> requests;

    UrlOpener as_opener() {
        return [this](const Request& req) {
            RecordedRequest rec;
            rec.url = req.url();
            if (req.data())
                rec.body.assign(req.data()->begin(), req.data()->end());
            for (const auto& [k, v] : req.headers().items())
                rec.headers[k] = v;
            requests.push_back(rec);
            auto err = http_errors.find(req.url());
            if (err != http_errors.end() && err->second > 0) {
                --err->second;
                auto resp = std::make_shared<Response>(
                    std::vector<uint8_t>{}, req.url(),
                    std::vector<std::pair<std::string, std::string>>{},
                    http_error_status.count(req.url())
                        ? http_error_status[req.url()]
                        : 500);
                throw HTTPError(resp);
            }
            auto it = bodies.find(req.url());
            if (it == bodies.end() || it->second.empty())
                throw DownloadError("unexpected url: " + req.url());
            std::string body = it->second.front();
            if (it->second.size() > 1) it->second.pop_front();
            return std::make_shared<Response>(
                std::vector<uint8_t>(body.begin(), body.end()), req.url(),
                std::vector<std::pair<std::string, std::string>>{}, 200);
        };
    }
};

const std::string kWatchUrl =
    "https://www.youtube.com/watch?v=vid1&bpctr=9999999999&has_verified=1";
const std::string kReplayPageUrl =
    "https://www.youtube.com/live_chat_replay?continuation=TOK0";
const std::string kReplayApiUrl =
    "https://www.youtube.com/youtubei/v1/live_chat/"
    "get_live_chat_replay?key=TESTKEY";
const std::string kLivePageUrl =
    "https://www.youtube.com/live_chat?continuation=TOK0";
const std::string kLiveApiUrl =
    "https://www.youtube.com/youtubei/v1/live_chat/get_live_chat"
    "?key=TESTKEY";

std::string watch_page(const std::string& continuation = "TOK0",
                       bool with_ytcfg = true) {
    std::string page = "<html><script>var ytInitialData = ";
    if (continuation.empty()) {
        page += "{\"contents\":{}}";
    } else {
        page +=
            "{\"contents\":{\"twoColumnWatchNextResults\":"
            "{\"conversationBar\":{\"liveChatRenderer\":"
            "{\"continuations\":[{\"reloadContinuationData\":"
            "{\"continuation\":\"" +
            continuation + "\"}}]}}}}}";
    }
    page += ";</script>";
    if (with_ytcfg) {
        page +=
            "<script>ytcfg.set({\"INNERTUBE_API_KEY\":\"TESTKEY\","
            "\"INNERTUBE_CONTEXT\":{\"client\":"
            "{\"visitorData\":\"VD1\",\"clientName\":\"WEB\","
            "\"clientVersion\":\"2.0\"}}});</script>";
    }
    page += "</html>";
    return page;
}

Value chat_info(const std::string& protocol) {
    return Value::object({
        {"url", Value(kWatchUrl)},
        {"video_id", Value("vid1")},
        {"ext", Value("json")},
        {"protocol", Value(protocol)},
    });
}

std::string replay_page(const std::string& offset,
                        const std::string& continuation,
                        const std::string& ctp = "") {
    std::string page =
        "{\"continuationContents\":{\"liveChatContinuation\":"
        "{\"actions\":[{\"replayChatItemAction\":"
        "{\"videoOffsetTimeMsec\":\"" +
        offset + "\",\"actions\":[{\"addChatItemAction\":{}}]}}]";
    if (!continuation.empty()) {
        page +=
            ",\"continuations\":[{\"liveChatReplayContinuationData\":"
            "{\"continuation\":\"" +
            continuation + "\"";
        if (!ctp.empty())
            page += ",\"clickTrackingParams\":\"" + ctp + "\"";
        page += "}}]";
    }
    page += "}}}";
    return page;
}

struct Harness {
    FakeOpener opener;
    std::vector<long long> sleeps;
    std::vector<std::string> warnings;
    // FileDownloader holds a mutex (not movable): build in place.
    std::unique_ptr<YoutubeLiveChatFD> make_fd(
        Value params = Value::object({})) {
        YdlHooks hooks;
        hooks.report_warning = [this](const std::string& m) {
            warnings.push_back(m);
        };
        auto fd = std::make_unique<YoutubeLiveChatFD>(
            hooks, params, opener.as_opener());
        fd->set_sleeper([this](long long ms) { sleeps.push_back(ms); });
        fd->set_now_ms([] { return 1700000000000LL; });
        return fd;
    }
};

}  // namespace

int main() {
    // ---- registry wiring ----
    {
        auto fd = make_downloader("youtube_live_chat", YdlHooks(),
                                  Value::object({}), nullptr);
        CHECK(fd != nullptr);
        CHECK_EQ(fd->fd_name(), "youtube_live_chat");
        CHECK_EQ(protocol_map().at("youtube_live_chat"),
                 "youtube_live_chat");
        CHECK_EQ(protocol_map().at("youtube_live_chat_replay"),
                 "youtube_live_chat");
        CHECK_EQ(get_suitable_downloader_name(
                     chat_info("youtube_live_chat_replay"),
                     Value::object({})),
                 "youtube_live_chat");
        CHECK_EQ(get_suitable_downloader_name(
                     chat_info("youtube_live_chat"), Value::object({})),
                 "youtube_live_chat");
    }

    // ---- replay: refresh beginning, then two API pages ----
    {
        Harness h;
        h.opener.bodies[kWatchUrl] = {watch_page()};
        // Frag 1 chat page: header refresh (unfiltered replay) wins,
        // actions on this page are not appended.
        h.opener.bodies[kReplayPageUrl] = {
            "<script>var ytInitialData = "
            "{\"continuationContents\":{\"liveChatContinuation\":"
            "{\"header\":{\"liveChatHeaderRenderer\":"
            "{\"viewSelector\":{\"sortFilterSubMenuRenderer\":"
            "{\"subMenuItems\":[{\"x\":1},{\"continuation\":"
            "{\"reloadContinuationData\":{\"continuation\":\"TOK1\","
            "\"trackingParams\":\"TP1\"}}}]}}}},"
            "\"actions\":[{\"replayChatItemAction\":"
            "{\"videoOffsetTimeMsec\":\"111\"}}]}}};</script>"};
        h.opener.bodies[kReplayApiUrl] = {replay_page("8000", "TOK2", "CTP2"),
                                          replay_page("20000", "")};
        auto fd = h.make_fd();
        std::string out = tmpdir("replay") + "/chat.json";
        CHECK(fd->real_download(out, chat_info("youtube_live_chat_replay")));
        std::string content = read_file(out);
        CHECK(content.find("\"videoOffsetTimeMsec\": \"8000\"") !=
              std::string::npos);
        CHECK(content.find("\"videoOffsetTimeMsec\": \"20000\"") !=
              std::string::npos);
        CHECK(content.find("111") == std::string::npos);
        // Exactly two lines.
        size_t lines = 0;
        for (char c : content)
            if (c == '\n') ++lines;
        CHECK_EQ(lines, (size_t)2);
        // Request sequence: watch, chat page, API, API.
        CHECK_EQ(h.opener.requests.size(), (size_t)4);
        CHECK_EQ(h.opener.requests[0].url, kWatchUrl);
        CHECK_EQ(h.opener.requests[1].url, kReplayPageUrl);
        CHECK_EQ(h.opener.requests[2].url, kReplayApiUrl);
        CHECK_EQ(h.opener.requests[3].url, kReplayApiUrl);
        // Frag 2 body: refresh continuation, offset 0 -> player 0,
        // clickTracking from the refresh, visitorData in context.
        const std::string& body2 = h.opener.requests[2].body;
        CHECK(body2.find("\"continuation\": \"TOK1\"") !=
              std::string::npos);
        CHECK(body2.find("\"playerOffsetMs\": \"0\"") !=
              std::string::npos);
        CHECK(body2.find("\"clickTrackingParams\": \"TP1\"") !=
              std::string::npos);
        CHECK(body2.find("\"visitorData\": \"VD1\"") !=
              std::string::npos);
        CHECK(!body2.empty() && body2.back() == '\n');
        // Frag 3 body: offset 8000 -> playerOffsetMs 3000, CTP2.
        const std::string& body3 = h.opener.requests[3].body;
        CHECK(body3.find("\"continuation\": \"TOK2\"") !=
              std::string::npos);
        CHECK(body3.find("\"playerOffsetMs\": \"3000\"") !=
              std::string::npos);
        CHECK(body3.find("\"clickTrackingParams\": \"CTP2\"") !=
              std::string::npos);
        // API headers: content-type + generated api headers.
        CHECK_EQ(h.opener.requests[2].headers["Content-Type"],
                 "application/json");
        CHECK(h.opener.requests[2].headers.count("Origin") == 1);
        CHECK(h.sleeps.empty());
    }

    // ---- replay without refresh: frag 1 actions are appended ----
    {
        Harness h;
        h.opener.bodies[kWatchUrl] = {watch_page()};
        h.opener.bodies[kReplayPageUrl] = {replay_page("1000", "TOK1")};
        h.opener.bodies[kReplayApiUrl] = {replay_page("2000", "")};
        auto fd = h.make_fd();
        std::string out = tmpdir("replay2") + "/chat.json";
        CHECK(fd->real_download(out, chat_info("youtube_live_chat_replay")));
        std::string content = read_file(out);
        CHECK(content.find("\"1000\"") != std::string::npos);
        CHECK(content.find("\"2000\"") != std::string::npos);
        CHECK_EQ(h.opener.requests.size(), (size_t)3);
    }

    // ---- live: pseudo-actions, timeoutMs sleep via injected sleeper ----
    {
        Harness h;
        h.opener.bodies[kWatchUrl] = {watch_page()};
        auto live_page = [](const std::string& ts_usec,
                            const std::string& continuation,
                            long long timeout_ms) {
            std::string page =
                "{\"continuationContents\":{\"liveChatContinuation\":"
                "{\"actions\":[{\"addChatItemAction\":{\"item\":"
                "{\"liveChatTextMessageRenderer\":"
                "{\"timestampUsec\":\"" +
                ts_usec + "\"}}}}]";
            if (!continuation.empty()) {
                page +=
                    ",\"continuations\":[{\"timedContinuationData\":"
                    "{\"continuation\":\"" +
                    continuation + "\",\"timeoutMs\":" +
                    std::to_string(timeout_ms) + "}}]";
            }
            page += "}}}";
            return page;
        };
        h.opener.bodies[kLivePageUrl] = {
            live_page("1700000005000000", "L1", 5000)};
        // Second page: no continuation, huge timeout must be capped.
        h.opener.bodies[kLiveApiUrl] = {
            "{\"continuationContents\":{\"liveChatContinuation\":"
            "{\"actions\":[{\"addChatItemAction\":{\"item\":"
            "{\"liveChatTextMessageRenderer\":"
            "{\"timestampUsec\":\"1700000009000000\"}}}}],"
            "\"continuations\":[{\"invalidationContinuationData\":"
            "{\"timeoutMs\":999999999}}]}}}"};
        auto fd = h.make_fd();
        std::string out = tmpdir("live") + "/chat.json";
        CHECK(fd->real_download(out, chat_info("youtube_live_chat")));
        std::string content = read_file(out);
        CHECK(content.find("\"videoOffsetTimeMsec\": \"5000\"") !=
              std::string::npos);
        CHECK(content.find("\"videoOffsetTimeMsec\": \"9000\"") !=
              std::string::npos);
        CHECK(content.find("\"isLive\": true") != std::string::npos);
        // Sleep recorded, not performed: 5000 verbatim, then capped.
        CHECK_EQ(h.sleeps.size(), (size_t)2);
        CHECK_EQ(h.sleeps[0], 5000LL);
        CHECK_EQ(h.sleeps[1], 120000LL);
        // Live warning emitted; API body carries L1.
        CHECK_EQ(h.warnings.size(), (size_t)1);
        CHECK(h.warnings[0].find("livestream ends") !=
              std::string::npos);
        CHECK_EQ(h.opener.requests[2].url, kLiveApiUrl);
        CHECK(h.opener.requests[2].body.find("\"continuation\": \"L1\"") !=
              std::string::npos);
    }

    // ---- test param: one fragment only ----
    {
        Harness h;
        h.opener.bodies[kWatchUrl] = {watch_page()};
        h.opener.bodies[kReplayPageUrl] = {replay_page("1000", "TOK1")};
        Value params = Value::object({{"test", Value(true)}});
        auto fd = h.make_fd(params);
        std::string out = tmpdir("test") + "/chat.json";
        CHECK(fd->real_download(out, chat_info("youtube_live_chat_replay")));
        CHECK_EQ(h.opener.requests.size(), (size_t)2);
        CHECK(read_file(out).find("\"1000\"") != std::string::npos);
    }

    // ---- repeated continuation: stop with warning, keep file ----
    {
        Harness h;
        h.opener.bodies[kWatchUrl] = {watch_page()};
        h.opener.bodies[kReplayPageUrl] = {replay_page("1000", "TOK0")};
        auto fd = h.make_fd();
        std::string out = tmpdir("loop") + "/chat.json";
        CHECK(fd->real_download(out, chat_info("youtube_live_chat_replay")));
        CHECK_EQ(h.opener.requests.size(), (size_t)2);
        CHECK_EQ(h.warnings.size(), (size_t)1);
        CHECK(read_file(out).find("\"1000\"") != std::string::npos);
    }

    // ---- fragment cap: stop with warning, keep file ----
    {
        Harness h;
        h.opener.bodies[kWatchUrl] = {watch_page()};
        h.opener.bodies[kReplayPageUrl] = {replay_page("1000", "TOK1")};
        h.opener.bodies[kReplayApiUrl] = {replay_page("2000", "TOK2")};
        auto fd = h.make_fd();
        fd->set_max_fragments(1);
        std::string out = tmpdir("cap") + "/chat.json";
        CHECK(fd->real_download(out, chat_info("youtube_live_chat_replay")));
        CHECK_EQ(h.opener.requests.size(), (size_t)2);
        CHECK_EQ(h.warnings.size(), (size_t)1);
        CHECK(h.warnings[0].find("fragment limit") != std::string::npos);
    }

    // ---- HTTPError escaping a fragment retries (fragment_retries;
    // non-5xx escapes the inner HttpFD, 5xx is its own layer) ----
    {
        Harness h;
        h.opener.bodies[kWatchUrl] = {watch_page()};
        h.opener.bodies[kReplayPageUrl] = {replay_page("1000", "TOK1")};
        h.opener.bodies[kReplayApiUrl] = {replay_page("2000", "")};
        h.opener.http_errors[kReplayApiUrl] = 1;
        h.opener.http_error_status[kReplayApiUrl] = 404;
        Value params = Value::object({
            {"retries", Value(0.0)},
            {"fragment_retries", Value(2.0)},
        });
        auto fd = h.make_fd(params);
        std::string out = tmpdir("retry") + "/chat.json";
        CHECK(fd->real_download(out, chat_info("youtube_live_chat_replay")));
        // watch + page + failed API + retried API
        CHECK_EQ(h.opener.requests.size(), (size_t)4);
        CHECK(read_file(out).find("\"2000\"") != std::string::npos);
    }

    // ---- 5xx retries in the inner HttpFD ("retries" param) ----
    {
        Harness h;
        h.opener.bodies[kWatchUrl] = {watch_page()};
        h.opener.bodies[kReplayPageUrl] = {replay_page("1000", "TOK1")};
        h.opener.bodies[kReplayApiUrl] = {replay_page("2000", "")};
        h.opener.http_errors[kReplayApiUrl] = 1;  // 500 once
        Value params = Value::object({
            {"retries", Value(1.0)},
            {"fragment_retries", Value(0.0)},
        });
        auto fd = h.make_fd(params);
        std::string out = tmpdir("retry5xx") + "/chat.json";
        CHECK(fd->real_download(out, chat_info("youtube_live_chat_replay")));
        CHECK_EQ(h.opener.requests.size(), (size_t)4);
        CHECK(read_file(out).find("\"2000\"") != std::string::npos);
    }

    // ---- max_filesize budget: tiny limit fails, no output ----
    {
        Harness h;
        h.opener.bodies[kWatchUrl] = {watch_page()};
        Value params =
            Value::object({{"max_filesize", Value(10.0)}});
        auto fd = h.make_fd(params);
        std::string out = tmpdir("budget") + "/chat.json";
        bool ok = true;
        try {
            ok = fd->real_download(out,
                                  chat_info("youtube_live_chat_replay"));
        } catch (const std::exception&) {
            ok = false;
        }
        CHECK(!ok);
        CHECK(!file_exists(out));
    }

    // ---- fail-closed paths ----
    {
        Harness h;
        auto fd = h.make_fd();
        std::string out = tmpdir("fail") + "/chat.json";
        CHECK_THROWS(fd->real_download(out, chat_info("https")));
        Value no_vid = chat_info("youtube_live_chat_replay");
        no_vid.set("video_id", Value(""));
        CHECK_THROWS(fd->real_download(out, no_vid));
    }
    {
        // No ytcfg on the watch page: upstream returns False.
        Harness h;
        h.opener.bodies[kWatchUrl] = {watch_page("TOK0", false)};
        auto fd = h.make_fd();
        std::string out = tmpdir("noytcfg") + "/chat.json";
        CHECK(!fd->real_download(out,
                                chat_info("youtube_live_chat_replay")));
        CHECK_EQ(h.opener.requests.size(), (size_t)1);
    }
    {
        // No initial data at all: upstream returns False.
        Harness h;
        h.opener.bodies[kWatchUrl] = {"<html>nothing</html>"};
        auto fd = h.make_fd();
        std::string out = tmpdir("noinit") + "/chat.json";
        CHECK(!fd->real_download(out,
                                chat_info("youtube_live_chat_replay")));
    }
    {
        // No liveChatRenderer continuation: loop never runs, the
        // empty file fails finish (upstream behaviour).
        Harness h;
        h.opener.bodies[kWatchUrl] = {watch_page("")};
        auto fd = h.make_fd();
        std::string out = tmpdir("nocont") + "/chat.json";
        CHECK(!fd->real_download(out,
                                chat_info("youtube_live_chat_replay")));
        CHECK_EQ(h.opener.requests.size(), (size_t)1);
        CHECK(!file_exists(out));
    }
    {
        // Malformed replay offset raises before appending.
        Harness h;
        h.opener.bodies[kWatchUrl] = {watch_page()};
        h.opener.bodies[kReplayPageUrl] = {
            "{\"continuationContents\":{\"liveChatContinuation\":"
            "{\"actions\":[{\"replayChatItemAction\":{}}]}}}"};
        auto fd = h.make_fd();
        std::string out = tmpdir("badoffset") + "/chat.json";
        CHECK_THROWS(fd->real_download(
            out, chat_info("youtube_live_chat_replay")));
        CHECK(!file_exists(out));
    }
    {
        // Unparseable fragment JSON raises (upstream json.loads).
        Harness h;
        h.opener.bodies[kWatchUrl] = {watch_page()};
        h.opener.bodies[kReplayPageUrl] = {"not json at all"};
        auto fd = h.make_fd();
        std::string out = tmpdir("badjson") + "/chat.json";
        CHECK_THROWS(fd->real_download(
            out, chat_info("youtube_live_chat_replay")));
        CHECK(!file_exists(out));
    }

    return test_finish("downloader_youtube_live_chat");
}
