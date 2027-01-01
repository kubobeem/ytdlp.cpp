// YouTube redirect extractors. See extractors_youtube_redirect.hpp.
// All classes only rewrite the URL into a YoutubeTab url_result; no
// fetching. initialize() auth runs first (youtube_base):
// _LOGIN_REQUIRED is true for Favourites/Subscriptions/History
// (feeds base), false for WatchLater/Recommended, as upstream.
#include "extractors_youtube_redirect.hpp"

#include <cstdint>
#include <string>
#include <vector>

#include "cookies.hpp"  // base64_encode_bytes
#include "extractor_common.hpp"
#include "utils_errors.hpp"
#include "utils_parse.hpp"  // url_or_none
#include "utils_url.hpp"    // parse_qs, url_quote
#include "youtube_base.hpp"

namespace ytdlp {
namespace {

// YoutubeBaseInfoExtractor._PLAYLIST_ID_RE
const char* kPlaylistIdRe =
    R"((?:(?:PL|LL|EC|UU|FL|RD|UL|TL|PU|OLAK5uy_)[0-9A-Za-z-_]{10,}|RDMM|WL|LL|LM))";

#define IE_CLASS(name, key, valid) IE_CLASS_LOGIN(name, key, valid, false)
#define IE_CLASS_LOGIN(name, key, valid, login_required)              \
    class name : public InfoExtractor {                               \
    public:                                                           \
        std::string ie_key() const override { return key; }           \
        std::string valid_url() const override { return valid; }      \
        Value real_extract(const std::string& url,                    \
                           ExtractContext& ctx) override {            \
            youtube_initialize_auth_ctx(ctx.cookie_jar, ctx.params,   \
                                        login_required, ctx.warn);
#define IE_END } };

IE_CLASS(YoutubeYtBeIE, "YoutubeYtBe",
         std::string(R"(https?://youtu\.be/(?P<id>[0-9A-Za-z_-]{11})/*?.*?\blist=(?P<playlist_id>)") +
             kPlaylistIdRe + ")")
    auto [named, groups] = match_valid_url(url);
    (void)groups;
    // Python update_url_query keeps dict order v,list,feature; built
    // by hand because core update_url_query takes a sorted std::map.
    return url_result("https://www.youtube.com/watch?v=" + named["id"] +
                          "&list=" + named["playlist_id"] +
                          "&feature=youtu.be",
                      "YoutubeTab", named["playlist_id"]);
IE_END

IE_CLASS(YoutubeLivestreamEmbedIE, "YoutubeLivestreamEmbed",
         R"(https?://(?:\w+\.)?youtube\.com/embed/live_stream/?\?(?:[^#]+&)?channel=(?P<id>[^&#]+))")
    auto channel_id = match_id(url).value_or("");
    return url_result("https://www.youtube.com/channel/" + channel_id +
                          "/live",
                      "YoutubeTab", channel_id);
IE_END

IE_CLASS(YoutubeYtUserIE, "YoutubeYtUser", R"(ytuser:(?P<id>.+))")
    auto user_id = match_id(url).value_or("");
    return url_result("https://www.youtube.com/user/" + user_id,
                      "YoutubeTab", user_id);
IE_END

IE_CLASS_LOGIN(YoutubeFavouritesIE, "YoutubeFavourites",
         R"(:ytfav(?:ou?rite)?s?)", true)
    (void)url;
    return url_result("https://www.youtube.com/playlist?list=LL",
                      "YoutubeTab");
IE_END

IE_CLASS(YoutubeWatchLaterIE, "YoutubeWatchLater", R"(:ytwatchlater)")
    (void)url;
    return url_result("https://www.youtube.com/playlist?list=WL",
                      "YoutubeTab");
IE_END

// YoutubeFeedsInfoExtractor subclasses: feed name baked in.
IE_CLASS(YoutubeRecommendedIE, "YoutubeRecommended",
         R"(https?://(?:www\.)?youtube\.com/?(?:[?#]|$)|:ytrec(?:ommended)?)")
    (void)url;
    return url_result("https://www.youtube.com/feed/recommended",
                      "YoutubeTab");
IE_END

IE_CLASS_LOGIN(YoutubeSubscriptionsIE, "YoutubeSubscriptions",
         R"(:ytsub(?:scription)?s?)", true)
    (void)url;
    return url_result("https://www.youtube.com/feed/subscriptions",
                      "YoutubeTab");
IE_END

IE_CLASS_LOGIN(YoutubeHistoryIE, "YoutubeHistory", R"(:ythis(?:tory)?)", true)
    (void)url;
    return url_result("https://www.youtube.com/feed/history",
                      "YoutubeTab");
IE_END

IE_CLASS(YoutubeShortsAudioPivotIE, "YoutubeShortsAudioPivot",
         R"(https?://(?:www\.)?youtube\.com/source/(?P<id>[\w-]{11})/shorts)")
    auto video_id = match_id(url).value_or("");
    // pb_params = b'\xf2\x05+\n)\x12\'\n\x0b%b\x12\x0b%b\x1a\x0b%b'
    // with the video id substituted three times.
    std::vector<uint8_t> pb = {0xf2, 0x05, '+', '\n', ')', 0x12, '\'',
                               '\n', 0x0b};
    auto append_id = [&] {
        pb.insert(pb.end(), video_id.begin(), video_id.end());
    };
    append_id();
    pb.push_back(0x12);
    pb.push_back(0x0b);
    append_id();
    pb.push_back(0x1a);
    pb.push_back(0x0b);
    append_id();
    // Upstream urllib.parse.quote defaults to safe='/'.
    std::string bp = url_quote(base64_encode_bytes(pb), "/");
    return url_result(
        "https://www.youtube.com/feed/sfv_audio_pivot?bp=" + bp,
        "YoutubeTab");
IE_END

IE_CLASS(YoutubeConsentRedirectIE, "YoutubeConsentRedirect",
         R"(https?://consent\.youtube\.com/m\?)")
    auto qs = parse_qs(url);
    const auto* cont = qs.get("continue");
    std::optional<std::string> redirect;
    if (cont && !cont->empty()) redirect = url_or_none(cont->back());
    if (!redirect)
        throw ExtractorError("Invalid cookie consent redirect URL",
                             true);
    return url_result(*redirect);
IE_END

#undef IE_CLASS
#undef IE_CLASS_LOGIN
#undef IE_END
}  // namespace

void register_youtube_redirect_extractors(
    std::vector<std::shared_ptr<InfoExtractor>>& out) {
    out.push_back(std::make_shared<YoutubeYtBeIE>());
    out.push_back(std::make_shared<YoutubeLivestreamEmbedIE>());
    out.push_back(std::make_shared<YoutubeYtUserIE>());
    out.push_back(std::make_shared<YoutubeFavouritesIE>());
    out.push_back(std::make_shared<YoutubeWatchLaterIE>());
    out.push_back(std::make_shared<YoutubeRecommendedIE>());
    out.push_back(std::make_shared<YoutubeSubscriptionsIE>());
    out.push_back(std::make_shared<YoutubeHistoryIE>());
    out.push_back(std::make_shared<YoutubeShortsAudioPivotIE>());
    out.push_back(std::make_shared<YoutubeConsentRedirectIE>());
}
}  // namespace ytdlp
