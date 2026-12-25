// Tests for src/extractors_group51.cpp (japandiet / stacommu /
// taptap). The fetcher serves canned pages, so no real site is
// contacted. Fixtures are the same canned pages/JSON as in
// cpp/scripts/oracle_group51.py; expected values are from its
// output. Two fixture differences, both documented in the oracle:
// shugiin pages are UTF-8 here (euc-jp bytes there, matching
// Python's encoding='euc-jp'), and the stacommu/theater hls key/iv
// are really RSA-OAEP-encrypted to the port's generated public key
// by the fetcher below (the oracle's fake Cryptodome cipher is the
// identity over base64(plaintext)); the decrypted values asserted
// are identical.
#include "extractor_base.hpp"
#include "extractors_final51.hpp"

#include <openssl/bio.h>
#include <openssl/evp.h>
#include <openssl/pem.h>
#include <openssl/rsa.h>

#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "cookies.hpp"  // base64 helpers
#include "test_common.hpp"
#include "utils_url.hpp"  // smuggle_url

using namespace ytdlp;

static const char* kM3u8Master = R"G51(#EXTM3U
#EXT-X-VERSION:3
#EXT-X-MEDIA:TYPE=SUBTITLES,GROUP-ID="subs",NAME="Japanese",LANGUAGE="ja",URI="ja.vtt"
#EXT-X-STREAM-INF:BANDWIDTH=800000,RESOLUTION=640x360,CODECS="avc1.4d401e,mp4a.40.2",SUBTITLES="subs"
low.m3u8
#EXT-X-STREAM-INF:BANDWIDTH=2500000,RESOLUTION=1280x720,CODECS="avc1.64001f,mp4a.40.2",SUBTITLES="subs"
high.m3u8
)G51";
static const char* kM3u8Ppv = R"G51(#EXTM3U
#EXT-X-VERSION:3
#EXT-X-STREAM-INF:BANDWIDTH=1000000,RESOLUTION=640x360,CODECS="avc1.4d401e,mp4a.40.2"
live-b-low.m3u8
#EXT-X-STREAM-INF:BANDWIDTH=2500000,RESOLUTION=1280x720,CODECS="avc1.64001f,mp4a.40.2"
live-a-high.m3u8
)G51";
static const char* kM3u8Hev = R"G51(#EXTM3U
#EXT-X-VERSION:3
#EXT-X-STREAM-INF:BANDWIDTH=800000,RESOLUTION=640x360,CODECS="hev1.1.6.L120.90,mp4a.40.2"
hev-low.m3u8
#EXT-X-STREAM-INF:BANDWIDTH=2500000,RESOLUTION=1280x720,CODECS="avc1.64001f,mp4a.40.2"
avc-high.m3u8
)G51";

// ---- japandiet ----
static const char* kShugiinIndex = R"G51(<html><body>
<table>
<tr><td><a href="/jp/index.php?room_id=room01" class="play_live"><img src="live.gif"></a></td>
<td class="s12_14"> 内閣<b>委員会</b> </td></tr>
<tr><td><a href="/jp/index.php?room_id=room02" class="play_live"><img src="live.gif"></a></td>
<td class="s12_14">外務委員会</td></tr>
</table>
</body></html>)G51";
static const char* kShugiinVod = R"G51(<html><body>
<input type="hidden" id="vtag_src_base_vod" value="http://cdn.example.com/shugiin/vod.m3u8">
<table>
<tr><td align="left">ウクライナ大統領国会演説（オンライン） (60分)</td></tr>
<tr><td>開会日</td><td>:</td><TD>令和4年3月23日</TD></tr>
</table>
<A HREF="index.php?ex=VL&time=0" class="play_vod">開会</A>
<A HREF="index.php?ex=VL&time=600" class="play_vod"><img src="thumb.gif"></A>
<A HREF="index.php?ex=VL&time=abc" class="play_vod">質疑</A>
<A HREF="index.php?ex=VL&time=3600.5" class="play_vod">閉会</A>
<TR class="s14_24"><TD>前半</TD><TD>30分</TD></TR>
<TR class="s14_24"><TD>後半</TD><TD>1時間30分</TD></TR>
</body></html>)G51";
static const char* kShugiinVodFallback = R"G51(<html><body>
<input type="hidden" id="vtag_src_base_vod" value="https://cdn.example.com/shugiin/vod2.m3u8">
<TD><IMG src="/img/spacer.gif" height="15">予算委員会<IMG src="/img/spacer.gif"></TD>
<TR class="s14_24"><TD>全体</TD><TD>2時間</TD></TR>
</body></html>)G51";
static const char* kShugiinVodNoM3u8 = R"G51(<html><body>
<TR class="s14_24"><TD>全体</TD><TD>2時間</TD></TR>
</body></html>)G51";
static const char* kSangiinPage = R"G51(<html><body>
<dl>
<dt>開会日</dt><dd>2022年10月7日</dd>
<dt>会議名</dt><dd>本会議</dd>
</dl>
<h3>会議の経過</h3><span>議事の経過テキスト。</span>
<script>var videopath = 'https://cdn.example.com/sangiin/archive.m3u8';</script>
</body></html>)G51";
static const char* kSangiinLivePage = R"G51(<html><body>
<dl>
<dt>開会日</dt><dd>令和4年10月27日</dd>
<dt>会議名</dt><dd>法務委員会</dd>
<dt>公報掲載時刻</dt><dd>10:00</dd>
</dl>
<script>var videopath = "https://cdn.example.com/sangiin/live.m3u8";</script>
</body></html>)G51";

// ---- stacommu / theatercomplextown ----
// %KEY% / %IV% are replaced with RSA-OAEP ciphertexts (see header).
static const char* kStacommuVodInfo =
    R"G51({"displayName": "スタコミュAWARDの裏側", "description": "VOD description.", "watchStartTime": 1679652000, "keyVisualUrl": "https://image.stacommu.jp/abc/abc", "casts": [{"displayName": "Cast A"}, {"displayName": "Cast B"}, {"other": 1}], "duration": 250})G51";
static const char* kStacommuVodHls =
    R"G51({"canWatch": true, "protocolHls": {"url": "https://cdn.example.com/stacommu/vod/master.m3u8", "encryptType": 1, "key": "%KEY%", "iv": "%IV%"}})G51";
static const char* kStacommuNextjsPage =
    R"G51(<html><head><script id="__NEXT_DATA__" type="application/json">{"props": {"pageProps": {"dehydratedState": {"queries": [{"state": {"data": {"displayName": "Nextjs Title", "watchStartTime": "1682506800", "keyVisualUrl": "not a url", "casts": [], "duration": "312"}}}]}}}}</script></head><body></body></html>)G51";
static const char* kStacommuVodHlsPlain =
    R"G51({"canWatch": false, "protocolHls": {"url": "https://cdn.example.com/stacommu/plain/master.m3u8", "encryptType": 0, "key": "should-not-appear", "iv": "should-not-appear"}})G51";
static const char* kStacommuLoginInfo =
    R"G51({"displayName": "Locked Title"})G51";
static const char* kStacommuLoginHls =
    R"G51({"canWatch": false, "protocolHls": {}})G51";
static const char* kStacommuNoformatHls =
    R"G51({"canWatch": true, "protocolHls": {"encryptType": 0}})G51";
static const char* kStacommuLiveInfo =
    R"G51({"displayName": "仲村悠菜 2023/05/04", "startTime": 1683195647, "keyVisualUrl": "https://image.stacommu.jp/def/def", "duration": "5322"})G51";
static const char* kStacommuLiveHls =
    R"G51({"canWatch": true, "hls": {"urls": ["https://cdn.example.com/ppv/live-b.m3u8", "https://cdn.example.com/ppv/other.m3u8"], "encryptType": 1, "key": "%KEY%", "iv": "%IV%"}})G51";
static const char* kTheaterVodInfo =
    R"G51({"displayName": "演劇ドラフトグランプリ2023", "description": "Theater description.", "watchStartTime": 1699016400, "keyVisualUrl": "https://image.theater-complex.town/ghi/ghi", "casts": [{"displayName": "玉城 裕規"}, {"displayName": "石川 凌雅"}], "duration": 868})G51";
static const char* kTheaterVodHls =
    R"G51({"canWatch": true, "protocolHls": {"url": "https://cdn.example.com/theater/vod/master.m3u8", "encryptType": 0}})G51";
static const char* kTheaterPpvInfo =
    R"G51({"displayName": "BREAK FREE STARS", "startTime": 1699155000, "keyVisualUrl": "https://image.theater-complex.town/jkl/jkl", "duration": 8378})G51";
static const char* kTheaterPpvHls =
    R"G51({"canWatch": true, "hls": {"urls": ["https://cdn.example.com/theater-ppv/live-b.m3u8"], "encryptType": 1, "key": "%KEY%", "iv": "%IV%"}})G51";

// ---- taptap ----
static const char* kTaptapMoment =
    R"G51({"data": {"moment": {"created_time": 1633453402, "edited_time": 1633459999, "author": {"user": {"name": "乌酱", "id": 532896}}, "topic": {"title": "Moment Title", "summary": "Moment summary.", "videos": [{"video_id": 111}, {"video_id": 222}, {"video_id": 111}], "pin_video": {"video_id": 333}}}}})G51";
static const char* kTaptapApp =
    R"G51({"data": {"title": "原神", "description": {"text": "<p>App <b>description</b>.</p>"}, "app_videos": [{"video_id": 444}], "videos": [{"video_id": 555}, {"video_id": 444}]}})G51";
static const char* kTaptapAppIntl =
    R"G51({"data": {"app": {"title": "Intl App", "description": {"text": "Intl description."}, "app_videos": [{"video_id": 666}]}}})G51";
static const char* kTaptapPostIntl =
    R"G51({"data": {"post": {"published_time": 1614664951, "edited_time": 1614664951, "user": {"name": "TapTap Editor", "id": 80224473}, "title": "Post Title", "list_fields": {"summary": "Post summary."}, "videos": [{"video_id": 777}], "pin_video": {"video_id": 777}}}})G51";

static bool starts_with(const std::string& s, const std::string& prefix) {
    return s.rfind(prefix, 0) == 0;
}
static bool contains(const std::string& s, const std::string& sub) {
    return s.find(sub) != std::string::npos;
}
static std::string replace_all(std::string s, const std::string& from,
                               const std::string& to) {
    size_t pos = 0;
    while ((pos = s.find(from, pos)) != std::string::npos) {
        s.replace(pos, from.size(), to);
        pos += to.size();
    }
    return s;
}

// Encrypt plaintext to the public key in the encrypted-API request
// body (token = base64(PEM)), like the real server would.
static std::string rsa_encrypt_for_request(const std::string& body,
                                           const std::string& plaintext) {
    Value req = parse_json(body);
    const Value* token = req.find("token");
    if (!token || !token->is_string()) return "";
    std::string pem = base64_decode_str(token->as_string());
    std::unique_ptr<BIO, decltype(&BIO_free)> bio(
        BIO_new_mem_buf(pem.data(), static_cast<int>(pem.size())), &BIO_free);
    std::unique_ptr<EVP_PKEY, decltype(&EVP_PKEY_free)> pkey(
        PEM_read_bio_PUBKEY(bio.get(), nullptr, nullptr, nullptr),
        &EVP_PKEY_free);
    if (!pkey) return "";
    std::unique_ptr<EVP_PKEY_CTX, decltype(&EVP_PKEY_CTX_free)> ctx(
        EVP_PKEY_CTX_new(pkey.get(), nullptr), &EVP_PKEY_CTX_free);
    size_t out_len = 0;
    if (!ctx || EVP_PKEY_encrypt_init(ctx.get()) <= 0 ||
        EVP_PKEY_CTX_set_rsa_padding(ctx.get(), RSA_PKCS1_OAEP_PADDING) <= 0 ||
        EVP_PKEY_CTX_set_rsa_oaep_md(ctx.get(), EVP_sha1()) <= 0 ||
        EVP_PKEY_CTX_set_rsa_mgf1_md(ctx.get(), EVP_sha1()) <= 0 ||
        EVP_PKEY_encrypt(ctx.get(), nullptr, &out_len,
                         reinterpret_cast<const unsigned char*>(
                             plaintext.data()),
                         plaintext.size()) <= 0)
        return "";
    Bytes cipher(out_len);
    if (EVP_PKEY_encrypt(ctx.get(), cipher.data(), &out_len,
                         reinterpret_cast<const unsigned char*>(
                             plaintext.data()),
                         plaintext.size()) <= 0)
        return "";
    cipher.resize(out_len);
    return base64_encode_bytes(cipher);
}
static std::string fill_key_iv(const char* tmpl, const std::string& body,
                               const std::string& key_plain,
                               const std::string& iv_plain) {
    std::string out = replace_all(tmpl, "%KEY%",
                                  rsa_encrypt_for_request(body, key_plain));
    return replace_all(out, "%IV%", rsa_encrypt_for_request(body, iv_plain));
}

static std::vector<FetchRequest> g_requests;

static ExtractContext ctx_for(const Value& params = Value::object({})) {
    WebpageFetcher fetch = [](const FetchRequest& req) -> std::optional<FetchResult> {
        g_requests.push_back(req);
        std::string url = req.url;
        if (auto h = url.find('#'); h != std::string::npos) url = url.substr(0, h);
        if (!req.query.empty()) {
            url += (url.find('?') == std::string::npos) ? "?" : "&";
            bool first = true;
            for (const auto& [k, v] : req.query) {
                if (!first) url += "&";
                first = false;
                url += k + "=" + v;
            }
        }
        std::string body = req.data.value_or("");
        // m3u8 manifests
        if (starts_with(url, "https://cdn.example.com/ppv/live-b.m3u8") ||
            starts_with(url, "https://cdn.example.com/theater-ppv/live-b.m3u8"))
            return FetchResult{kM3u8Ppv, url};
        if (starts_with(url, "https://cdn.example.com/taptap/hev.m3u8"))
            return FetchResult{kM3u8Hev, url};
        if (starts_with(url, "https://cdn.example.com/") && contains(url, ".m3u8"))
            return FetchResult{kM3u8Master, url};
        if (starts_with(url, "https://hlslive.shugiintv.go.jp/"))
            return FetchResult{kM3u8Master, url};
        // japandiet
        if (starts_with(url, "https://www.shugiintv.go.jp/jp/index.php?ex=VL")) {
            if (contains(url, "deli_id=53846")) return FetchResult{kShugiinVod, url};
            if (contains(url, "deli_id=99999")) return FetchResult{kShugiinVodFallback, url};
            return FetchResult{kShugiinVodNoM3u8, url};
        }
        if (starts_with(url, "https://www.shugiintv.go.jp/jp/index.php"))
            return FetchResult{kShugiinIndex, url};
        if (starts_with(url, "https://www.webtv.sangiin.go.jp/webtv/detail.php")) {
            if (contains(url, "sid=7076")) return FetchResult{kSangiinLivePage, url};
            return FetchResult{kSangiinPage, url};
        }
        // stacommu
        if (starts_with(url, "https://api.stacommu.jp/v1/videoEpisodes/")) {
            if (contains(url, ":watch")) {
                if (contains(url, "LOGINREQ")) return FetchResult{kStacommuLoginHls, url};
                if (contains(url, "NOFORMAT")) return FetchResult{kStacommuNoformatHls, url};
                if (contains(url, "NEXTJSID")) return FetchResult{kStacommuVodHlsPlain, url};
                return FetchResult{fill_key_iv(kStacommuVodHls, body,
                                               "0123456789abcdef0123456789abcdef",
                                               "fedcba9876543210fedcba9876543210"),
                                   url};
            }
            if (contains(url, "NEXTJSID")) return std::nullopt;
            if (contains(url, "LOGINREQ") || contains(url, "NOFORMAT"))
                return FetchResult{kStacommuLoginInfo, url};
            return FetchResult{kStacommuVodInfo, url};
        }
        if (starts_with(url, "https://www.stacommu.jp/videos/episodes/NEXTJSID"))
            return FetchResult{kStacommuNextjsPage, url};
        if (starts_with(url, "https://api.stacommu.jp/v1/events/")) {
            if (contains(url, ":watchArchive"))
                return FetchResult{fill_key_iv(kStacommuLiveHls, body,
                                               "aaaaaaaabbbbbbbbccccccccdddddddd",
                                               "11111111222222223333333344444444"),
                                   url};
            return FetchResult{kStacommuLiveInfo, url};
        }
        // theatercomplextown
        if (starts_with(url, "https://api.theater-complex.town/v1/videoEpisodes/")) {
            if (contains(url, ":watch")) return FetchResult{kTheaterVodHls, url};
            return FetchResult{kTheaterVodInfo, url};
        }
        if (starts_with(url, "https://api.theater-complex.town/v1/events/")) {
            if (contains(url, ":watchArchive"))
                return FetchResult{fill_key_iv(kTheaterPpvHls, body,
                                               "theaterkeytheaterkeytheaterkey12",
                                               "theaterivtheaterivtheateriv12345"),
                                   url};
            return FetchResult{kTheaterPpvInfo, url};
        }
        // taptap
        if (contains(url, "/webapiv2/video-resource/v1/multi-get")) {
            if (contains(url, "video_ids=111"))
                return FetchResult{R"G51({"data": {"list": [{"play_url": {"url_h265": "https://cdn.example.com/taptap/hev.m3u8", "url": "https://cdn.example.com/taptap/plain.m3u8"}, "info": {"duration": 66}, "thumbnail": {"original_url": "https://cdn.example.com/taptap/111.jpg", "url": "https://cdn.example.com/taptap/111s.jpg"}}]}})G51", url};
            if (contains(url, "video_ids=222"))
                return FetchResult{R"G51({"data": {"list": [{"play_url": {"url": "https://cdn.example.com/taptap/plain.m3u8"}, "info": {"duration": "90"}, "thumbnail": {"url": "https://cdn.example.com/taptap/222.jpg"}}]}})G51", url};
            if (contains(url, "video_ids=333"))
                return FetchResult{R"G51({"data": {"list": [{}]}})G51", url};
            if (contains(url, "video_ids=444"))
                return FetchResult{R"G51({"data": {"list": [{"play_url": {"url": "https://cdn.example.com/taptap/plain.m3u8"}, "info": {"duration": 26}, "thumbnail": {"original_url": "https://cdn.example.com/taptap/444.jpg"}}]}})G51", url};
            if (contains(url, "video_ids=555"))
                return FetchResult{R"G51({"data": {"list": [{"play_url": {"url_h265": "https://cdn.example.com/taptap/hev.m3u8"}, "info": {"duration": 295}}]}})G51", url};
            if (contains(url, "video_ids=666"))
                return FetchResult{R"G51({"data": {"list": [{"play_url": {"url": "https://cdn.example.com/taptap/plain.m3u8"}, "info": {"duration": 78}, "thumbnail": {"original_url": "https://cdn.example.com/taptap/666.jpg"}}]}})G51", url};
            if (contains(url, "video_ids=777"))
                return FetchResult{R"G51({"data": {"list": [{"play_url": {"url": "https://cdn.example.com/taptap/plain.m3u8"}, "info": {"duration": 122}, "thumbnail": {"original_url": "https://cdn.example.com/taptap/777.jpg"}}]}})G51", url};
            return std::nullopt;
        }
        if (starts_with(url, "https://www.taptap.cn/webapiv2/moment/v3/detail"))
            return FetchResult{kTaptapMoment, url};
        if (starts_with(url, "https://www.taptap.cn/webapiv2/app/v4/detail"))
            return FetchResult{kTaptapApp, url};
        if (starts_with(url, "https://www.taptap.io/webapiv2/i/app/v5/detail"))
            return FetchResult{kTaptapAppIntl, url};
        if (starts_with(url, "https://www.taptap.io/webapiv2/creation/post/v1/detail"))
            return FetchResult{kTaptapPostIntl, url};
        return std::nullopt;
    };
    return make_context(fetch, params);
}

static std::string strf(const Value& v, const char* key) {
    const Value* f = v.find(key);
    return (f && f->is_string()) ? f->as_string() : std::string("\x01");
}
static double numf(const Value& v, const char* key) {
    const Value* f = v.find(key);
    return (f && f->is_number()) ? f->as_number() : -1;
}
static bool has_key(const Value& v, const char* key) {
    return v.find(key) != nullptr;
}
static bool is_null_key(const Value& v, const char* key) {
    const Value* f = v.find(key);
    return f && f->is_null();
}
static size_t arr_size(const Value& v, const char* key) {
    const Value* f = v.find(key);
    return (f && f->is_array()) ? f->as_array().size() : 0;
}
static const Value& at_or_empty(const Value& v, const char* key, size_t i) {
    static const Value kEmpty = Value::object({});
    const Value* f = v.find(key);
    if (!f || !f->is_array() || i >= f->as_array().size()) return kEmpty;
    return f->as_array()[i];
}
static std::string error_msg(const std::function<Value()>& fn) {
    try {
        fn();
    } catch (const std::exception& e) {
        return e.what();
    }
    return "";
}

int main() {
    auto ctx = ctx_for();
    std::vector<std::shared_ptr<InfoExtractor>> ies;
    register_final51_extractors(ies);
    auto find_ie = [&](const std::string& key) -> InfoExtractor* {
        for (auto& ie : ies)
            if (ie->ie_key() == key) return ie.get();
        return nullptr;
    };

    // ---- registration ----
    {
        CHECK_EQ(ies.size(), 13);
        const char* keys[] = {"ShugiinItvLiveRoom", "ShugiinItvVod",
                              "ShugiinItvLive", "SangiinInstruction",
                              "Sangiin", "StacommuVOD", "StacommuLive",
                              "TheaterComplexTownVOD", "TheaterComplexTownPPV",
                              "TapTapMoment", "TapTapApp", "TapTapAppIntl",
                              "TapTapPostIntl"};
        for (size_t i = 0; i < ies.size(); ++i) {
            CHECK_EQ(ies[i]->ie_key(), keys[i]);
            CHECK(ies[i]->working());
        }
        // suitable() examples, incl. upstream only_matching URLs
        CHECK(find_ie("ShugiinItvLive")->suitable(
            "https://www.shugiintv.go.jp/jp/index.php"));
        CHECK(find_ie("ShugiinItvLive")->suitable(
            "https://www.shugiintv.go.jp/en"));
        CHECK(find_ie("ShugiinItvLiveRoom")->suitable(
            "https://www.shugiintv.go.jp/jp/index.php?room_id=room01"));
        CHECK(find_ie("ShugiinItvVod")->suitable(
            "https://www.shugiintv.go.jp/en/index.php?ex=VL&media_type=&deli_id=53846"));
        CHECK(find_ie("Sangiin")->suitable(
            "https://www.webtv.sangiin.go.jp/webtv/detail.php?sid=7052"));
        CHECK(find_ie("StacommuVOD")->suitable(
            "https://www.stacommu.jp/en/videos/episodes/aXcVKjHyAENEjard61soZZ"));
        CHECK(find_ie("StacommuLive")->suitable(
            "https://www.stacommu.jp/en/live/d2FJ3zLnndegZJCAEzGM3m"));
        CHECK(find_ie("TheaterComplexTownVOD")->suitable(
            "https://www.theater-complex.town/ja/videos/episodes/hoxqidYNoAn7bP92DN6p78"));
        CHECK(find_ie("TheaterComplexTownPPV")->suitable(
            "https://www.theater-complex.town/en/live/79akNM7bJeD5Fi9EP39aDp"));
        CHECK(find_ie("TapTapMoment")->suitable(
            "https://www.taptap.cn/moment/194618230982052443"));
        CHECK(find_ie("TapTapApp")->suitable("https://www.taptap.cn/app/168332"));
        CHECK(find_ie("TapTapAppIntl")->suitable("https://www.taptap.io/app/233287"));
        CHECK(find_ie("TapTapPostIntl")->suitable("https://www.taptap.io/post/571785"));
        // room URL dispatches to the room extractor, not Live
        InfoExtractor* first = nullptr;
        for (auto& ie : ies)
            if (ie->suitable(
                    "https://www.shugiintv.go.jp/jp/index.php?room_id=room01")) {
                first = ie.get();
                break;
            }
        CHECK(first != nullptr);
        CHECK_EQ(first ? first->ie_key() : "", "ShugiinItvLiveRoom");
    }

    // ---- japandiet: shugiin live playlist ----
    {
        Value info = find_ie("ShugiinItvLive")->real_extract(
            "https://www.shugiintv.go.jp/jp/index.php", ctx);
        CHECK_EQ(strf(info, "_type"), "playlist");
        CHECK_EQ(strf(info, "title"), "All proceedings for today");
        CHECK_EQ(arr_size(info, "entries"), 2);
        const Value& e0 = at_or_empty(info, "entries", 0);
        CHECK_EQ(strf(e0, "_type"), "url");
        CHECK_EQ(strf(e0, "id"), "room01");
        CHECK_EQ(strf(e0, "title"), "内閣委員会");
        // upstream ie_key is ShugiinItvLive, not the room extractor
        CHECK_EQ(strf(e0, "ie_key"), "ShugiinItvLive");
        CHECK(starts_with(strf(e0, "url"),
                          "https://www.shugiintv.go.jp/jp/index.php?room_id=room01#"));
        CHECK(contains(strf(e0, "url"), "__youtubedl_smuggle"));
        const Value& e1 = at_or_empty(info, "entries", 1);
        CHECK_EQ(strf(e1, "id"), "room02");
        CHECK_EQ(strf(e1, "title"), "外務委員会");
    }
    // ---- shugiin room (title looked up in the index) ----
    {
        Value info = find_ie("ShugiinItvLiveRoom")->real_extract(
            "https://www.shugiintv.go.jp/jp/index.php?room_id=room02", ctx);
        CHECK_EQ(strf(info, "id"), "room02");
        CHECK_EQ(strf(info, "title"), "外務委員会");
        CHECK(info.find("is_live") && info.find("is_live")->as_bool());
        CHECK_EQ(arr_size(info, "formats"), 2);
        CHECK_EQ(strf(at_or_empty(info, "formats", 0), "url"),
                 "https://hlslive.shugiintv.go.jp/room02/amlst:room02/low.m3u8");
        CHECK_EQ(strf(at_or_empty(info, "formats", 0), "format_id"), "800");
        CHECK_EQ(strf(at_or_empty(info, "formats", 1), "format_id"), "2500");
        const Value* subs = info.find("subtitles");
        CHECK(subs && subs->is_object());
        CHECK_EQ(arr_size(*subs, "ja"), 1);
        CHECK_EQ(strf(at_or_empty(*subs, "ja", 0), "url"),
                 "https://hlslive.shugiintv.go.jp/room02/amlst:room02/ja.vtt");
        CHECK_EQ(strf(at_or_empty(*subs, "ja", 0), "ext"), "vtt");
    }
    // ---- shugiin room (smuggled title, raw) ----
    {
        Value smuggled = Value::object({});
        smuggled.set("g", Value::array({Value("room01"),
                                        Value(" 内閣<b>委員会</b> ")}));
        std::string url = smuggle_url(
            "https://www.shugiintv.go.jp/jp/index.php?room_id=room01",
            smuggled);
        Value info = find_ie("ShugiinItvLiveRoom")->real_extract(url, ctx);
        CHECK_EQ(strf(info, "id"), "room01");
        CHECK_EQ(strf(info, "title"), " 内閣<b>委員会</b> ");
        CHECK_EQ(arr_size(info, "formats"), 2);
    }
    // ---- shugiin vod ----
    {
        Value info = find_ie("ShugiinItvVod")->real_extract(
            "https://www.shugiintv.go.jp/jp/index.php?ex=VL&media_type=&deli_id=53846",
            ctx);
        CHECK_EQ(strf(info, "id"), "53846");
        CHECK_EQ(strf(info, "title"), "ウクライナ大統領国会演説（オンライン）");
        // era arithmetic is upstream's: 令和4年 -> 2019 + 4 = 2023
        CHECK_EQ(strf(info, "release_date"), "20230323");
        CHECK_EQ(arr_size(info, "chapters"), 3);
        CHECK_EQ(strf(at_or_empty(info, "chapters", 0), "title"), "開会");
        CHECK_EQ(numf(at_or_empty(info, "chapters", 0), "start_time"), 0);
        CHECK(!has_key(at_or_empty(info, "chapters", 0), "end_time"));
        CHECK_EQ(strf(at_or_empty(info, "chapters", 1), "title"), "質疑");
        CHECK(is_null_key(at_or_empty(info, "chapters", 1), "start_time"));
        CHECK_EQ(strf(at_or_empty(info, "chapters", 2), "title"), "閉会");
        CHECK_NEAR(numf(at_or_empty(info, "chapters", 2), "start_time"),
                   3600.5, 1e-9);
        // last row 1時間30分 = 5400s on top of the last start
        CHECK_NEAR(numf(at_or_empty(info, "chapters", 2), "end_time"),
                   9000.5, 1e-9);
        // http m3u8 URL upgraded to https
        CHECK_EQ(strf(at_or_empty(info, "formats", 0), "manifest_url"),
                 "https://cdn.example.com/shugiin/vod.m3u8");
        CHECK_EQ(arr_size(info, "formats"), 2);
    }
    {
        Value info = find_ie("ShugiinItvVod")->real_extract(
            "https://www.shugiintv.go.jp/en/index.php?ex=VL&media_type=&deli_id=99999",
            ctx);
        CHECK_EQ(strf(info, "title"), "予算委員会");
        CHECK(is_null_key(info, "release_date"));
        CHECK_EQ(arr_size(info, "chapters"), 0);
        CHECK_EQ(arr_size(info, "formats"), 2);
    }
    {
        std::string msg = error_msg([&] {
            return find_ie("ShugiinItvVod")->real_extract(
                "https://www.shugiintv.go.jp/jp/index.php?ex=VL&deli_id=11111",
                ctx);
        });
        CHECK(contains(msg, "Unable to extract m3u8 url"));
    }
    // ---- sangiin ----
    {
        std::string msg = error_msg([&] {
            return find_ie("SangiinInstruction")->real_extract(
                "https://www.webtv.sangiin.go.jp/webtv/index.php", ctx);
        });
        CHECK(contains(msg, "Copy the link from the button"));
    }
    {
        Value info = find_ie("Sangiin")->real_extract(
            "https://www.webtv.sangiin.go.jp/webtv/detail.php?sid=7052", ctx);
        CHECK_EQ(strf(info, "id"), "7052");
        CHECK_EQ(strf(info, "title"), "2022年10月7日 本会議");
        CHECK_EQ(strf(info, "description"), "議事の経過テキスト。");
        CHECK_EQ(strf(info, "upload_date"), "20221007");
        CHECK(info.find("is_live") && !info.find("is_live")->as_bool());
        CHECK_EQ(arr_size(info, "formats"), 2);
        CHECK_EQ(strf(at_or_empty(info, "formats", 0), "manifest_url"),
                 "https://cdn.example.com/sangiin/archive.m3u8");
    }
    {
        Value info = find_ie("Sangiin")->real_extract(
            "https://www.webtv.sangiin.go.jp/webtv/detail.php?sid=7076", ctx);
        CHECK_EQ(strf(info, "title"), "令和4年10月27日 法務委員会");
        CHECK_EQ(strf(info, "upload_date"), "20231027");
        CHECK(is_null_key(info, "description"));
        CHECK(info.find("is_live") && info.find("is_live")->as_bool());
    }

    // ---- stacommu vod (encrypted hls key) ----
    {
        g_requests.clear();
        Value info = find_ie("StacommuVOD")->real_extract(
            "https://www.stacommu.jp/videos/episodes/aXcVKjHyAENEjard61soZZ",
            ctx);
        CHECK_EQ(strf(info, "id"), "aXcVKjHyAENEjard61soZZ");
        CHECK_EQ(strf(info, "title"), "スタコミュAWARDの裏側");
        CHECK_EQ(strf(info, "description"), "VOD description.");
        CHECK_EQ(numf(info, "timestamp"), 1679652000);
        CHECK_EQ(strf(info, "thumbnail"), "https://image.stacommu.jp/abc/abc");
        CHECK_EQ(arr_size(info, "cast"), 2);
        CHECK_EQ(at_or_empty(info, "cast", 0).as_string(), "Cast A");
        CHECK_EQ(at_or_empty(info, "cast", 1).as_string(), "Cast B");
        CHECK_EQ(numf(info, "duration"), 250);
        CHECK_EQ(arr_size(info, "formats"), 2);
        CHECK_EQ(strf(at_or_empty(info, "formats", 0), "format_id"), "hls");
        CHECK_EQ(strf(at_or_empty(info, "formats", 0), "url"),
                 "https://cdn.example.com/stacommu/vod/low.m3u8");
        const Value* aes = info.find("hls_aes");
        CHECK(aes && aes->is_object());
        CHECK_EQ(strf(*aes, "key"), "0123456789abcdef0123456789abcdef");
        CHECK_EQ(strf(*aes, "iv"), "fedcba9876543210fedcba9876543210");
        // encrypted-API request shape: deviceId + token + method,
        // CA-CID header, no Authorization (no login ported)
        bool saw_watch = false;
        for (const auto& req : g_requests) {
            if (!contains(req.url, ":watch")) continue;
            saw_watch = true;
            std::string body = req.data.value_or("");
            CHECK(contains(body, "\"deviceId\":\"00000000-0000-4000-8000-000000000000\""));
            CHECK(contains(body, "\"method\":1"));
            CHECK(contains(body, "\"token\":\""));
            CHECK(req.headers.count("CA-CID") == 1);
            CHECK(req.headers.count("Authorization") == 0);
            CHECK_EQ(req.headers.at("Content-Type"),
                     "application/json;charset=utf-8");
        }
        CHECK(saw_watch);
    }
    // ---- stacommu vod (metadata API down -> Next.js fallback,
    //      encryptType 0 -> hls_aes null, {int} duration dropped) ----
    {
        Value info = find_ie("StacommuVOD")->real_extract(
            "https://www.stacommu.jp/videos/episodes/NEXTJSID", ctx);
        CHECK_EQ(strf(info, "title"), "Nextjs Title");
        CHECK_EQ(numf(info, "timestamp"), 1682506800);
        CHECK(!has_key(info, "thumbnail"));
        CHECK(!has_key(info, "cast"));
        CHECK(!has_key(info, "duration"));
        CHECK(!has_key(info, "description"));
        CHECK(is_null_key(info, "hls_aes"));
        CHECK_EQ(arr_size(info, "formats"), 2);
    }
    // ---- stacommu vod login / no-format errors ----
    {
        std::string msg = error_msg([&] {
            return find_ie("StacommuVOD")->real_extract(
                "https://www.stacommu.jp/videos/episodes/LOGINREQ", ctx);
        });
        CHECK(contains(msg, "only available for registered users"));
        msg = error_msg([&] {
            return find_ie("StacommuVOD")->real_extract(
                "https://www.stacommu.jp/videos/episodes/NOFORMAT", ctx);
        });
        CHECK(contains(msg, "No supported formats found"));
    }
    // ---- stacommu live (ppv adjustments) ----
    {
        Value info = find_ie("StacommuLive")->real_extract(
            "https://www.stacommu.jp/live/d2FJ3zLnndegZJCAEzGM3m", ctx);
        CHECK_EQ(strf(info, "title"), "仲村悠菜 2023/05/04");
        CHECK_EQ(numf(info, "timestamp"), 1683195647);
        CHECK_EQ(numf(info, "duration"), 5322);
        CHECK_EQ(arr_size(info, "formats"), 2);
        const Value& f0 = at_or_empty(info, "formats", 0);
        CHECK_EQ(strf(f0, "format_id"), "live-b-low");
        CHECK_EQ(numf(f0, "tbr"), 400);
        CHECK(is_null_key(f0, "preference"));
        const Value& f1 = at_or_empty(info, "formats", 1);
        CHECK_EQ(strf(f1, "format_id"), "live-a-high");
        CHECK_EQ(numf(f1, "tbr"), 1000);
        CHECK_EQ(numf(f1, "preference"), -10);
        const Value* aes = info.find("hls_aes");
        CHECK(aes && aes->is_object());
        CHECK_EQ(strf(*aes, "key"), "aaaaaaaabbbbbbbbccccccccdddddddd");
        CHECK_EQ(strf(*aes, "iv"), "11111111222222223333333344444444");
    }
    // ---- theatercomplextown ----
    {
        Value info = find_ie("TheaterComplexTownVOD")->real_extract(
            "https://www.theater-complex.town/videos/episodes/hoxqidYNoAn7bP92DN6p78",
            ctx);
        CHECK_EQ(strf(info, "title"), "演劇ドラフトグランプリ2023");
        CHECK_EQ(arr_size(info, "cast"), 2);
        CHECK_EQ(at_or_empty(info, "cast", 0).as_string(), "玉城 裕規");
        CHECK_EQ(numf(info, "duration"), 868);
        CHECK(is_null_key(info, "hls_aes"));
        CHECK_EQ(arr_size(info, "formats"), 2);
    }
    {
        Value info = find_ie("TheaterComplexTownPPV")->real_extract(
            "https://www.theater-complex.town/ppv/wytW3X7khrjJBUpKuV3jen",
            ctx);
        CHECK_EQ(strf(info, "title"), "BREAK FREE STARS");
        CHECK_EQ(numf(info, "duration"), 8378);
        CHECK_EQ(strf(at_or_empty(info, "formats", 0), "format_id"),
                 "live-b-low");
        CHECK_EQ(numf(at_or_empty(info, "formats", 1), "preference"), -10);
        const Value* aes = info.find("hls_aes");
        CHECK(aes && aes->is_object());
        CHECK_EQ(strf(*aes, "key"), "theaterkeytheaterkeytheaterkey12");
        CHECK_EQ(strf(*aes, "iv"), "theaterivtheaterivtheateriv12345");
    }

    // ---- taptap moment ----
    {
        Value info = find_ie("TapTapMoment")->real_extract(
            "https://www.taptap.cn/moment/194618230982052443", ctx);
        CHECK_EQ(strf(info, "_type"), "playlist");
        CHECK_EQ(strf(info, "id"), "194618230982052443");
        CHECK_EQ(strf(info, "title"), "Moment Title");
        CHECK_EQ(strf(info, "description"), "Moment summary.");
        CHECK_EQ(numf(info, "timestamp"), 1633453402);
        CHECK_EQ(numf(info, "modified_timestamp"), 1633459999);
        CHECK_EQ(strf(info, "uploader"), "乌酱");
        CHECK_EQ(strf(info, "uploader_id"), "532896");
        // deduped; first-seen order (Python set order differs)
        CHECK_EQ(arr_size(info, "entries"), 3);
        const Value& e0 = at_or_empty(info, "entries", 0);
        CHECK_EQ(strf(e0, "id"), "111");
        CHECK_EQ(strf(e0, "title"), "Moment Title");
        CHECK_EQ(numf(e0, "duration"), 66);
        CHECK_EQ(strf(e0, "thumbnail"),
                 "https://cdn.example.com/taptap/111.jpg");
        CHECK_EQ(arr_size(e0, "formats"), 2);
        CHECK_EQ(strf(at_or_empty(e0, "formats", 0), "format_id"),
                 "800_h265");
        CHECK_EQ(strf(at_or_empty(e0, "formats", 1), "format_id"), "2500");
        const Value& e1 = at_or_empty(info, "entries", 1);
        CHECK_EQ(strf(e1, "id"), "222");
        CHECK_EQ(numf(e1, "duration"), 90);
        CHECK_EQ(strf(e1, "thumbnail"),
                 "https://cdn.example.com/taptap/222.jpg");
        CHECK_EQ(strf(at_or_empty(e1, "formats", 0), "format_id"), "800");
        const Value& e2 = at_or_empty(info, "entries", 2);
        CHECK_EQ(strf(e2, "id"), "333");
        CHECK_EQ(arr_size(e2, "formats"), 0);
        CHECK(!has_key(e2, "duration"));
        CHECK(!has_key(e2, "thumbnail"));
    }
    // ---- taptap app / app intl / post intl ----
    {
        Value info = find_ie("TapTapApp")->real_extract(
            "https://www.taptap.cn/app/168332", ctx);
        CHECK_EQ(strf(info, "id"), "168332");
        CHECK_EQ(strf(info, "title"), "原神");
        CHECK_EQ(strf(info, "description"), "App description.");
        CHECK_EQ(arr_size(info, "entries"), 2);
        CHECK_EQ(strf(at_or_empty(info, "entries", 0), "id"), "444");
        CHECK_EQ(numf(at_or_empty(info, "entries", 0), "duration"), 26);
        CHECK_EQ(strf(at_or_empty(info, "entries", 1), "id"), "555");
        CHECK_EQ(numf(at_or_empty(info, "entries", 1), "duration"), 295);
        CHECK_EQ(strf(at_or_empty(at_or_empty(info, "entries", 1),
                                  "formats", 0),
                      "format_id"),
                 "800_h265");
    }
    {
        Value info = find_ie("TapTapAppIntl")->real_extract(
            "https://www.taptap.io/app/233287", ctx);
        CHECK_EQ(strf(info, "id"), "233287");
        CHECK_EQ(strf(info, "title"), "Intl App");
        CHECK_EQ(strf(info, "description"), "Intl description.");
        CHECK_EQ(arr_size(info, "entries"), 1);
        CHECK_EQ(strf(at_or_empty(info, "entries", 0), "id"), "666");
        CHECK_EQ(numf(at_or_empty(info, "entries", 0), "duration"), 78);
    }
    {
        g_requests.clear();
        Value info = find_ie("TapTapPostIntl")->real_extract(
            "https://www.taptap.io/post/571785", ctx);
        CHECK_EQ(strf(info, "id"), "571785");
        CHECK_EQ(strf(info, "title"), "Post Title");
        CHECK_EQ(strf(info, "description"), "Post summary.");
        CHECK_EQ(numf(info, "timestamp"), 1614664951);
        CHECK_EQ(strf(info, "uploader"), "TapTap Editor");
        CHECK_EQ(strf(info, "uploader_id"), "80224473");
        CHECK_EQ(arr_size(info, "entries"), 1);
        CHECK_EQ(strf(at_or_empty(info, "entries", 0), "id"), "777");
        CHECK_EQ(numf(at_or_empty(info, "entries", 0), "duration"), 122);
        // info query key is id_str for PostIntl, X-UA is sent
        bool saw_id_str = false;
        for (const auto& req : g_requests) {
            if (contains(req.url, "creation/post")) {
                saw_id_str = req.query.count("id_str") == 1 &&
                             req.query.at("id_str") == "571785" &&
                             req.query.count("X-UA") == 1 &&
                             contains(req.query.at("X-UA"), "WebAppIntl2");
            }
        }
        CHECK(saw_id_str);
    }

    return test_finish("extractors_group51");
}
