// Site extractors, group 65. See extractors_group65.hpp.
#include "extractors_group65.hpp"

#include <algorithm>
#include <cctype>
#include <ctime>
#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "extractor_common.hpp"
#include "utils_date.hpp"
#include "utils_errors.hpp"
#include "utils_html.hpp"
#include "utils_parse.hpp"
#include "utils_str.hpp"
#include "utils_url.hpp"
#include "cookies.hpp"  // base64_decode_str

namespace ytdlp {
namespace {

const Value* jget(const Value& v, const std::string& key) {
    return v.is_object() ? v.find(key) : nullptr;
}
std::optional<std::string> jstr(const Value& v, const std::string& key) {
    const Value* f = jget(v, key);
    return f && f->is_string() ? std::optional<std::string>(f->as_string())
                               : std::nullopt;
}
std::optional<std::string> jstr_or_num(const Value& v, const std::string& key) {
    const Value* f = jget(v, key);
    if (!f) return std::nullopt;
    if (f->is_string()) return f->as_string();
    if (f->is_number())
        return std::to_string(static_cast<long long>(f->as_number()));
    return std::nullopt;
}
Value str_or_null(const std::optional<std::string>& s) {
    return s ? Value(*s) : Value();
}
Value ll_or_null(const std::optional<long long>& v) {
    return v ? Value(static_cast<double>(*v)) : Value();
}
std::optional<std::string> rx_opt(const std::vector<std::string>& pats,
                                  const std::string& text,
                                  const std::string& name,
                                  const std::string& group = "1") {
    SearchOpts o;
    o.fatal = false;
    bool numeric = !group.empty() &&
                   std::all_of(group.begin(), group.end(),
                               [](unsigned char c) { return std::isdigit(c); });
    auto v = numeric ? search_regex_group(pats, text, name, std::stoi(group), o)
                     : search_regex_group(pats, text, name, group, o);
    return v && v->is_string() ? std::optional<std::string>(v->as_string())
                               : std::nullopt;
}
std::string rx_fatal(const std::vector<std::string>& pats,
                     const std::string& text, const std::string& name,
                     const std::string& group = "1") {
    auto v = rx_opt(pats, text, name, group);
    if (!v) throw RegexNotFoundError("Unable to extract " + name);
    return *v;
}
Value arr_or_empty(const Value* v) {
    return v && v->is_array() ? *v : Value(Value::Array{});
}

#define IE_CLASS(name, key, valid)                                    \
    class name : public InfoExtractor {                              \
    public:                                                          \
        std::string ie_key() const override { return key; }         \
        std::string valid_url() const override { return valid; }    \
        Value real_extract(const std::string& url, ExtractContext& ctx) override {
#define IE_END } };

std::vector<std::string> find_all(const std::string& pattern,
                                  const std::string& text,
                                  const std::string& group = "1") {
    std::vector<std::string> out;
    std::string rest = text;
    while (true) {
        auto m = rx_opt({pattern}, rest, "find_all", group);
        if (!m) break;
        out.push_back(*m);
        auto pos = rest.find(*m);
        if (pos == std::string::npos) break;
        rest = rest.substr(pos + m->size());
        if (rest.empty()) break;
    }
    return out;
}
std::optional<std::string> meta_opt2(const std::vector<std::string>& names,
                                     const std::string& html) {
    SearchOpts o;
    o.fatal = false;
    return html_search_meta(names, html, std::nullopt, o);
}
std::optional<std::string> og_opt(const std::string& prop,
                                  const std::string& html) {
    SearchOpts o;
    o.fatal = false;
    return og_search_property({prop}, html, std::nullopt, o);
}
std::string remove_end_str(std::optional<std::string> s,
                           const std::string& suffix) {
    if (!s) return "";
    if (s->size() >= suffix.size() &&
        s->compare(s->size() - suffix.size(), suffix.size(), suffix) == 0)
        return s->substr(0, s->size() - suffix.size());
    return *s;
}
Value formats_value(std::vector<Value>& formats) {
    Value::Array arr;
    for (auto& f : formats) arr.push_back(f);
    return Value(arr);
}

// Deviations: TeleQuebec geo smuggling omitted (plain Brightcove URL).

std::optional<std::string> query_param(const std::string& url,
                                       const std::string& key) {
    return rx_opt({R"RE([?&])RE" + key + R"RE(=([^&#]+))RE"}, url, key);
}
Value merge_subs(Value target, const Value& subs) {
    if (subs.is_object())
        for (auto& kv : subs.as_object()) {
            Value::Array list;
            const Value* cur = target.find(kv.first);
            if (cur && cur->is_array()) list = cur->as_array();
            if (kv.second.is_array())
                for (auto& e : kv.second.as_array()) list.push_back(e);
            target.set(kv.first, Value(list));
        }
    return target;
}
// ---- redbulltv.py ----
// RedBull negative lookahead dropped (std::regex); AP-/rrn: URLs are
// claimed by RedBullTV/RedBullTVRrnContent registered earlier.
// ---- telequebec.py ----
Value telequebec_brightcove(const std::string& brightcove_id,
                            const std::string& player_id,
                            const std::string& account_id = "6150020952001") {
    return url_result("http://players.brightcove.net/" + account_id + "/" +
                          player_id + "_default/index.html?videoId=" +
                          brightcove_id,
                      std::string("BrightcoveNew"), std::nullopt,
                      std::nullopt, true);
}
IE_CLASS(TeleQuebecIE, "TeleQuebec",
         R"RE(https?://(?:zonevideo\.telequebec\.tv/media|coucou\.telequebec\.tv/videos)/(?P<id>\d+))RE")
    std::string media_id = match_id(url).value_or("");
    auto resp = ctx.json(
        "https://mnmedias.api.telequebec.tv/api/v3/media/" + media_id,
        media_id);
    const Value* media = resp ? jget(*resp, "media") : nullptr;
    Value media_v = media ? *media : Value::object({});
    std::string source_id;
    const Value* stream_infos = jget(media_v, "streamInfos");
    if (stream_infos && stream_infos->is_array())
        for (auto& si : stream_infos->as_array())
            if (jstr(si, "source").value_or("") == "Brightcove") {
                source_id = jstr_or_num(si, "sourceId").value_or("");
                break;
            }
    if (source_id.empty())
        throw ExtractorError("Unable to extract Brightcove source id");
    Value info = telequebec_brightcove(source_id, "22gPKdt7f");
    const Value* product = jget(media_v, "product");
    Value product_v = product ? *product : Value::object({});
    const Value* season = jget(product_v, "season");
    Value season_v = season ? *season : Value::object({});
    std::optional<std::string> description;
    const Value* descriptions = jget(media_v, "descriptions");
    if (descriptions && descriptions->is_array() &&
        !descriptions->as_array().empty())
        description = jstr(descriptions->as_array().back(), "text");
    info.set("description", str_or_null(description));
    const Value* serie = jget(season_v, "serie");
    info.set("series",
             str_or_null(serie ? jstr(*serie, "titre") : std::nullopt));
    info.set("season", str_or_null(jstr(season_v, "name")));
    const Value* sno = jget(season_v, "seasonNo");
    info.set("season_number", sno ? ll_or_null(int_or_none(*sno)) : Value());
    info.set("episode", str_or_null(jstr(product_v, "titre")));
    const Value* eno = jget(product_v, "episodeNo");
    info.set("episode_number", eno ? ll_or_null(int_or_none(*eno)) : Value());
    return info;
IE_END

IE_CLASS(TeleQuebecSquatIE, "TeleQuebecSquat",
         R"RE(https?://squat\.telequebec\.tv/videos/(?P<id>\d+))RE")
    std::string video_id = match_id(url).value_or("");
    auto video = ctx.json(
        "https://squat.api.telequebec.tv/v1/videos/" + video_id, video_id);
    Value video_v = video.value_or(Value::object({}));
    std::string media_id = jstr_or_num(video_v, "sourceId").value_or("");
    Value extra = Value::object({});
    extra.set("id", Value(media_id));
    extra.set("title", str_or_null(jstr(video_v, "titre")));
    extra.set("description", str_or_null(jstr(video_v, "description")));
    auto date = jstr(video_v, "datePublication");
    extra.set("timestamp",
              date ? ll_or_null(unified_timestamp(*date)) : Value());
    extra.set("series", str_or_null(jstr(video_v, "container")));
    extra.set("season", str_or_null(jstr(video_v, "saison")));
    const Value* ns = jget(video_v, "noSaison");
    extra.set("season_number", ns ? ll_or_null(int_or_none(*ns)) : Value());
    const Value* ep = jget(video_v, "episode");
    extra.set("episode_number", ep ? ll_or_null(int_or_none(*ep)) : Value());
    return url_result("http://zonevideo.telequebec.tv/media/" + media_id,
                      std::string("TeleQuebec"), media_id,
                      jstr(video_v, "titre"), true, extra);
IE_END

IE_CLASS(TeleQuebecEmissionIE, "TeleQuebecEmission",
         R"RE(https?://(?:[^/]+\.telequebec\.tv/emissions/|(?:www\.)?telequebec\.tv/)(?P<id>[^?#&]+))RE")
    std::string display_id = match_id(url).value_or("");
    auto webpage = ctx.webpage(url, display_id);
    if (!webpage) throw ExtractorError("Unable to download webpage");
    std::string media_id =
        rx_fatal({R"RE(mediaId\s*:\s*(\d+))RE"}, *webpage, "media id");
    return url_result("http://zonevideo.telequebec.tv/media/" + media_id,
                      std::string("TeleQuebec"));
IE_END

IE_CLASS(TeleQuebecLiveIE, "TeleQuebecLive",
         R"RE(https?://zonevideo\.telequebec\.tv/(?P<id>endirect))RE")
    return telequebec_brightcove("6159095684001", "skCsmi2Uw");
IE_END

IE_CLASS(TeleQuebecVideoIE, "TeleQuebecVideo",
         R"RE(https?://video\.telequebec\.tv/player(?:-live)?/(?P<id>\d+))RE")
    std::string asset_id = match_id(url).value_or("");
    auto call_api = [&](const std::string& path) {
        auto resp = ctx.json(
            "http://beacon.playback.api.brightcove.com/telequebec/api/assets/" +
                path,
            asset_id, true, std::nullopt,
            {{"device_layout", "web"}, {"device_type", "web"}});
        const Value* data = resp ? jget(*resp, "data") : nullptr;
        return data ? *data : Value::object({});
    };
    Value asset_data = call_api(asset_id);
    const Value* asset = jget(asset_data, "asset");
    Value asset_v = asset ? *asset : Value::object({});
    std::string stream_id;
    const Value* streams = jget(asset_v, "streams");
    if (streams && streams->is_array() && !streams->as_array().empty())
        stream_id = jstr_or_num(streams->as_array()[0], "id").value_or("");
    Value stream_data = call_api(asset_id + "/streams/" + stream_id);
    const Value* stream = jget(stream_data, "stream");
    Value stream_v = stream ? *stream : Value::object({});
    std::string stream_url = jstr(stream_v, "url").value_or("");
    const Value* vpd = jget(stream_v, "video_provider_details");
    std::string account_id =
        (vpd ? jstr_or_num(*vpd, "account_id") : std::nullopt)
            .value_or("6101674910001");
    Value info = telequebec_brightcove(stream_url, "default", account_id);
    auto desc = jstr(asset_v, "long_description");
    if (!desc || desc->empty()) desc = jstr(asset_v, "short_description");
    info.set("description", str_or_null(desc));
    info.set("series", str_or_null(jstr(asset_v, "series_original_name")));
    const Value* sn = jget(asset_v, "season_number");
    info.set("season_number", sn ? ll_or_null(int_or_none(*sn)) : Value());
    info.set("episode", str_or_null(jstr(asset_v, "original_name")));
    const Value* en = jget(asset_v, "episode_number");
    info.set("episode_number", en ? ll_or_null(int_or_none(*en)) : Value());
    return info;
IE_END

// ---- globalplayer.py ----
Value globalplayer_page_props(ExtractContext& ctx, const std::string& url,
                              const std::string& video_id) {
    auto webpage = ctx.webpage(url, video_id);
    if (!webpage) throw ExtractorError("Unable to download webpage");
    Value data = search_nextjs_data(*webpage, video_id);
    const Value* props = jget(data, "props");
    const Value* page_props = props ? jget(*props, "pageProps") : nullptr;
    return page_props ? *page_props : Value::object({});
}
std::string globalplayer_playback_url(const Value& data) {
    const Value* playback = jget(data, "playback");
    if (playback && playback->is_array())
        for (auto& entry : playback->as_array()) {
            if (jstr(entry, "canUse").value_or("") != "true") continue;
            auto u = jstr(entry, "url");
            if (u && url_or_none(*u)) return *u;
        }
    throw ExtractorError("Unable to extract playback URL");
}
void globalplayer_meta(Value& info, const Value& meta,
                       const std::string& image_key) {
    std::optional<std::string> thumbnail;
    if (image_key == "brandLogo" || image_key == "image") {
        auto direct = jstr(meta, image_key);
        if (direct) thumbnail = url_or_none(*direct);
    }
    if (!thumbnail) {
        const Value* image = jget(meta, "image");
        auto u = image ? jstr(*image, "url") : std::nullopt;
        if (u) thumbnail = url_or_none(*u);
    }
    info.set("thumbnail", str_or_null(thumbnail));
    auto desc = jstr(meta, "description");
    if (!desc) desc = jstr(meta, "tagline");
    info.set("description", str_or_null(desc));
    info.set("title", str_or_null(jstr(meta, "title").has_value()
                                      ? jstr(meta, "title")
                                      : jstr(meta, "name")));
}
IE_CLASS(GlobalPlayerLiveIE, "GlobalPlayerLive",
         R"RE(https?://www\.globalplayer\.com/live/(?P<id>\w+)/\w+)RE")
    std::string video_id = match_id(url).value_or("");
    Value props = globalplayer_page_props(ctx, url, video_id);
    const Value* station = jget(props, "station");
    Value meta = station ? *station : Value::object({});
    std::string station_id = jstr_or_num(meta, "id").value_or("");
    auto data = ctx.json(
        "https://bff-web-guacamole.musicradio.com/playables/" + station_id,
        video_id);
    Value info = Value::object({});
    info.set("id", Value(station_id));
    info.set("url",
             Value(globalplayer_playback_url(data.value_or(Value::object({})))));
    info.set("ext", Value("aac"));
    info.set("vcodec", Value("none"));
    info.set("is_live", Value(true));
    globalplayer_meta(info, meta, "brandLogo");
    return info;
IE_END

IE_CLASS(GlobalPlayerLivePlaylistIE, "GlobalPlayerLivePlaylist",
         R"RE(https?://www\.globalplayer\.com/playlists/(?P<id>\w+))RE")
    std::string video_id = match_id(url).value_or("");
    Value props = globalplayer_page_props(ctx, url, video_id);
    const Value* playlist = jget(props, "playlistData");
    Value meta = playlist ? *playlist : Value::object({});
    Value info = Value::object({});
    info.set("url", str_or_null(jstr(meta, "streamUrl")));
    info.set("ext", Value("aac"));
    info.set("vcodec", Value("none"));
    info.set("id", Value(video_id));
    info.set("is_live", Value(true));
    globalplayer_meta(info, meta, "image");
    return info;
IE_END

IE_CLASS(GlobalPlayerAudioIE, "GlobalPlayerAudio",
         R"RE(https?://www\.globalplayer\.com/(?P<path>(?P<podcast>podcasts)/|catchup/\w+/\w+/)(?P<id>\w+)/?(?:$|[?#]))RE")
    auto [named, groups] = match_valid_url(url);
    std::string video_id = named["id"], path = named["path"];
    bool podcast = !named["podcast"].empty();
    Value props = globalplayer_page_props(ctx, url, video_id);
    Value holder = Value::object({});
    if (podcast) {
        const Value* pi = jget(props, "podcastInfo");
        if (pi) holder = *pi;
    } else {
        const Value* cs = jget(props, "catchupShow");
        const Value* ci = jget(props, "catchupInfo");
        if (cs) holder = *cs;
        else if (ci) holder = *ci;
    }
    const Value* metadata = jget(holder, "metadata");
    Value meta = metadata ? *metadata : Value::object({});
    Value::Array entries;
    const Value* blocks = jget(holder, "blocks");
    const Value* items = nullptr;
    if (blocks && blocks->is_array() && blocks->as_array().size() > 1)
        items = jget(blocks->as_array()[1], "items");
    if (items && items->is_array())
        for (auto& block : items->as_array()) {
            std::string entry_id = jstr_or_num(block, "id").value_or("");
            auto data = ctx.json(
                "https://bff-web-guacamole.musicradio.com/playables/" +
                    entry_id,
                video_id);
            Value entry = Value::object({});
            entry.set("id", Value(entry_id));
            entry.set("url", Value(globalplayer_playback_url(
                                 data.value_or(Value::object({})))));
            entry.set("vcodec", Value("none"));
            entry.set("extractor", Value("GlobalPlayerAudioEpisode"));
            entry.set("extractor_key", Value("GlobalPlayerAudioEpisode"));
            entry.set("webpage_url",
                      Value("https://www.globalplayer.com/" + path +
                            "episodes/" + entry_id));
            globalplayer_meta(entry, block, "image");
            entries.push_back(entry);
        }
    Value info = playlist_result(Value(entries), video_id);
    globalplayer_meta(info, meta, "image");
    return info;
IE_END

IE_CLASS(GlobalPlayerAudioEpisodeIE, "GlobalPlayerAudioEpisode",
         R"RE(https?://www\.globalplayer\.com/(?:(?P<podcast>podcasts)|catchup/\w+/\w+)/episodes/(?P<id>\w+)/?(?:$|[?#]))RE")
    auto [named, groups] = match_valid_url(url);
    std::string video_id = named["id"];
    bool podcast = !named["podcast"].empty();
    Value props = globalplayer_page_props(ctx, url, video_id);
    const Value* holder =
        jget(props, podcast ? "podcastEpisode" : "catchupEpisode");
    const Value* metadata = holder ? jget(*holder, "metadata") : nullptr;
    Value meta = metadata ? *metadata : Value::object({});
    auto data = ctx.json(
        "https://bff-web-guacamole.musicradio.com/playables/" + video_id,
        video_id);
    Value info = Value::object({});
    info.set("id", Value(video_id));
    info.set("url",
             Value(globalplayer_playback_url(data.value_or(Value::object({})))));
    info.set("vcodec", Value("none"));
    globalplayer_meta(info, meta, "image");
    return info;
IE_END

IE_CLASS(GlobalPlayerVideoIE, "GlobalPlayerVideo",
         R"RE(https?://www\.globalplayer\.com/videos/(?P<id>\w+))RE")
    std::string video_id = match_id(url).value_or("");
    Value props = globalplayer_page_props(ctx, url, video_id);
    const Value* video_data = jget(props, "videoData");
    Value meta = video_data ? *video_data : Value::object({});
    Value info = Value::object({});
    info.set("id", Value(video_id));
    auto u = jstr(meta, "url");
    info.set("url", u ? str_or_null(url_or_none(*u)) : Value());
    globalplayer_meta(info, meta, "image");
    return info;
IE_END

}  // namespace

void register_group65_extractors(
    std::vector<std::shared_ptr<InfoExtractor>>& out) {
    out.push_back(std::make_shared<TeleQuebecIE>());
    out.push_back(std::make_shared<TeleQuebecSquatIE>());
    out.push_back(std::make_shared<TeleQuebecEmissionIE>());
    out.push_back(std::make_shared<TeleQuebecLiveIE>());
    out.push_back(std::make_shared<TeleQuebecVideoIE>());
    out.push_back(std::make_shared<GlobalPlayerLiveIE>());
    out.push_back(std::make_shared<GlobalPlayerLivePlaylistIE>());
    out.push_back(std::make_shared<GlobalPlayerAudioIE>());
    out.push_back(std::make_shared<GlobalPlayerAudioEpisodeIE>());
    out.push_back(std::make_shared<GlobalPlayerVideoIE>());
}

}  // namespace ytdlp
