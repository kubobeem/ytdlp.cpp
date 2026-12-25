// Site extractors, group 115: rtvcplay/redbee/roosterteeth/spwn/teachable/teamcoco/wrestleuniverse/anvato/common(UnsupportedURL)/daum (18 classes).
// Deviations: login/cookie/impersonation not ported; hardcoded credential-shaped
// values are not transcribed (ctx.params where needed); HTTP-status/header
// branches collapse to generic fetch failures; lazy lists materialized.
#include "extractors_final115.hpp"
#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>
#include "aes.hpp"
#include <openssl/evp.h>
#include "extractor_base.hpp"
#include "extractor_common.hpp"
#include "extractor_manifests.hpp"
#include "extractor_net.hpp"
#include "traversal.hpp"
#include "utils_date.hpp"
#include "utils_errors.hpp"
#include "utils_html.hpp"
#include "utils_misc.hpp"
#include "utils_parse.hpp"
#include "utils_str.hpp"
#include "utils_url.hpp"
#include "xml_mini.hpp"
namespace ytdlp {
namespace {
const Value* jget(const Value& v, const std::string& k){ if(!v.is_object()) return nullptr; return v.find(k); }
Value jval(const Value& v, const std::string& k){ const Value* f=jget(v,k); return f?*f:Value(); }
const Value* jpath(const Value& v, std::initializer_list<const char*> ks){ const Value* cur=&v; for(auto k:ks){ if(!cur||!cur->is_object()) return nullptr; cur=cur->find(k);} return cur; }
std::optional<std::string> jstr(const Value& v, const std::string& k){ const Value* f=jget(v,k); if(f&&f->is_string()) return f->as_string(); return std::nullopt; }
std::optional<std::string> jpstr(const Value& v, std::initializer_list<const char*> ks){ const Value* f=jpath(v,ks); if(f&&f->is_string()) return f->as_string(); return std::nullopt; }
std::string py_str(const Value& v){ if(v.is_string()) return v.as_string(); if(v.is_bool()) return v.as_bool()?"True":"False"; if(v.is_null()) return "None"; if(v.is_number()){ double d=v.as_number(); if(d==std::floor(d)&&std::fabs(d)<1e15) return std::to_string((long long)d); return v.dump(); } return v.dump(); }
std::optional<std::string> jstr_or_num(const Value& v, const std::string& k){ const Value* f=jget(v,k); if(!f||f->is_null()) return std::nullopt; if(f->is_string()) return f->as_string(); if(f->is_number()||f->is_bool()) return py_str(*f); return std::nullopt; }
Value S(const std::optional<std::string>& s){ return s?Value(*s):Value(); }
Value S(const std::string& s){ return Value(s); }
Value N(const std::optional<long long>& n){ return n?Value(*n):Value(); }
Value D(const std::optional<double>& n){ return n?Value(*n):Value(); }
Value arr_of(const std::vector<Value>& xs){ Value o=Value::array({}); for(auto&x:xs)o.as_array().push_back(x); return o; }
Value arr_str(const std::vector<std::string>& xs){ Value o=Value::array({}); for(auto&x:xs)o.as_array().push_back(Value(x)); return o; }
void merge_into(Value& d, const Value& s){ if(!s.is_object())return; for(auto&kv:s.as_object()) d.set(kv.first,kv.second); }
std::string trim(const std::string& s){ size_t a=s.find_first_not_of(" \t\r\n"); if(a==std::string::npos)return ""; size_t b=s.find_last_not_of(" \t\r\n"); return s.substr(a,b-a+1); }
bool starts(const std::string& s,const std::string& p){ return s.rfind(p,0)==0; }
bool contains(const std::string& s,const std::string& p){ return s.find(p)!=std::string::npos; }
std::string replace_all(std::string s,const std::string& f,const std::string& t){ if(f.empty())return s; size_t p=0; while((p=s.find(f,p))!=std::string::npos){s.replace(p,f.size(),t);p+=t.size();} return s; }
std::vector<std::string> split_str(const std::string& s,char c){ std::vector<std::string> o; size_t a=0; while(true){ size_t b=s.find(c,a); if(b==std::string::npos){o.push_back(s.substr(a));break;} o.push_back(s.substr(a,b-a)); a=b+1;} return o; }
SearchOpts nf_opts(ExtractContext& ctx){ SearchOpts o; o.fatal=false; o.warn=ctx.warn; return o; }
std::optional<std::string> rx_opt(ExtractContext& ctx,const std::vector<std::string>& pats,const std::optional<std::string>& text,const std::string& name){ if(!text) return std::nullopt; auto v=ctx.search(pats,text,name,nf_opts(ctx)); if(v&&v->is_string()) return v->as_string(); auto g=search_regex_group(pats,text,name,0,nf_opts(ctx)); if(g&&g->is_string()) return g->as_string(); return std::nullopt; }
std::optional<std::string> rx_group(ExtractContext& ctx,const std::vector<std::string>& pats,const std::optional<std::string>& text,const std::string& name,const std::string& grp){ if(!text) return std::nullopt; bool num=!grp.empty()&&std::all_of(grp.begin(),grp.end(),[](unsigned char c){return std::isdigit(c);}); auto v=num?search_regex_group(pats,text,name,std::stoi(grp),nf_opts(ctx)):search_regex_group(pats,text,name,grp,nf_opts(ctx)); if(v&&v->is_string()) return v->as_string(); return std::nullopt; }
std::string rx_fatal(ExtractContext& ctx,const std::vector<std::string>& pats,const std::optional<std::string>& text,const std::string& name){ auto v=rx_opt(ctx,pats,text,name); if(!v) throw RegexNotFoundError("Unable to extract "+name); return *v; }
std::optional<std::string> html_rx_opt(ExtractContext& ctx,const std::vector<std::string>& pats,const std::string& text,const std::string& name){ auto v=html_search_regex(pats,text,name,nf_opts(ctx)); if(v&&v->is_string()) return v->as_string(); return std::nullopt; }
std::optional<std::string> param_str(ExtractContext& ctx,const std::string& k){ const Value* v=ctx.params.find(k); if(v&&v->is_string()) return v->as_string(); return std::nullopt; }
bool param_truthy(ExtractContext& ctx,const std::string& k){ const Value* v=ctx.params.find(k); return v&&v->truthy(); }
void warn_msg(ExtractContext& ctx,const std::string& m){ if(ctx.warn) ctx.warn(m); }
bool raise_no_formats(ExtractContext& ctx,const std::string& m,bool expected=false){ if(expected&&(param_truthy(ctx,"ignore_no_formats_error")||param_truthy(ctx,"wait_for_video"))){ warn_msg(ctx,m); return true; } throw ExtractorError(m,expected); }
bool raise_geo(ExtractContext& ctx,const std::string& m="This video is not available from your location due to geo restriction",const std::vector<std::string>& countries={},bool metadata_available=false){ if(metadata_available&&(param_truthy(ctx,"ignore_no_formats_error")||param_truthy(ctx,"wait_for_video"))){ warn_msg(ctx,m); return true; } throw GeoRestrictedError(m,countries); }
bool raise_login(ExtractContext& ctx,const std::string& m="This video is only available for registered users",bool metadata_available=false){ if(metadata_available&&(param_truthy(ctx,"ignore_no_formats_error")||param_truthy(ctx,"wait_for_video"))){ warn_msg(ctx,m); return true; } throw ExtractorError(m,true); }
std::optional<Value> json_dl(ExtractContext& ctx,const std::string& url,const std::optional<std::string>& id,bool fatal=true,const std::optional<std::string>& data=std::nullopt,const std::map<std::string,std::string>& headers={},const std::map<std::string,std::string>& query={}){ return download_json(ctx.fetch,url,id,std::nullopt,fatal,data,headers,query,nullptr,ctx.warn); }
std::optional<std::string> page_dl(ExtractContext& ctx,const std::string& url,const std::optional<std::string>& id,bool fatal=true,const std::optional<std::string>& data=std::nullopt,const std::map<std::string,std::string>& headers={},const std::map<std::string,std::string>& query={}){ return download_webpage(ctx.fetch,url,id,std::nullopt,fatal,data,headers,query); }
std::pair<std::vector<Value>,Value> m3u8_fs(ExtractContext& ctx,const std::string& url,const std::optional<std::string>& id,const std::optional<std::string>& ext=std::nullopt,const std::optional<std::string>& m3u8_id=std::nullopt,bool fatal=true,bool live=false,const std::map<std::string,std::string>& headers={},const std::map<std::string,std::string>& query={},const std::string& proto="m3u8_native"){ M3u8Opts o; o.ext=ext; o.m3u8_id=m3u8_id; o.fatal=fatal; o.live=live; o.entry_protocol=proto; return extract_m3u8_formats_and_subtitles(ctx.fetch,url,id,o,std::nullopt,std::nullopt,headers,query,ctx.warn); }
std::pair<std::vector<Value>,Value> mpd_fs(ExtractContext& ctx,const std::string& url,const std::optional<std::string>& id,const std::optional<std::string>& mpd_id=std::nullopt,bool fatal=true,const std::map<std::string,std::string>& headers={}){ ManifestOpts o; o.mpd_id=mpd_id; o.fatal=fatal; o.headers=headers; ManifestDeps d; d.fetch=ctx.fetch; d.warn=ctx.warn; return extract_mpd_formats_and_subtitles(ctx.fetch,url,id,d,o); }
Value subs_merge(Value target,const Value& add){ return merge_subtitles({add},target); }
std::string lower_str(std::string s){ for(auto&c:s)c=std::tolower((unsigned char)c); return s; }
long long now_ts(){ return (long long)std::time(nullptr); }
#define IE_CLASS(Name,Key,Valid) struct Name : InfoExtractor { std::string ie_key() const override { return Key; } std::string valid_url() const override { return Valid; } Value real_extract(const std::string& url, ExtractContext& ctx) override
#define IE_CLASS_W(Name,Key,Valid,Work) struct Name : InfoExtractor { std::string ie_key() const override { return Key; } std::string valid_url() const override { return Valid; } bool working() const override { return Work; } Value real_extract(const std::string& url, ExtractContext& ctx) override
#define IE_END };

// ---- rtvcplay.py ----
Value rtvc_player_config(ExtractContext& ctx, const std::string& webpage,
                         const std::string& video_id) {
    std::string cleaned = webpage;
    for (auto& m : findall_regex(R"RE("\s*\+\s*")RE", cleaned))
        cleaned = replace_all(cleaned, m[0], "");
    return search_json(R"(<script\b[^>]*>[^<]*(?:var|let|const)\s+config\s*=)", cleaned,
                       "player_config", video_id, "",
                       R"({(?s:.+)})", true, std::nullopt,
                       [](const std::string& s) { return js_to_json(s); }, ctx.warn);
}
std::pair<std::vector<Value>, Value> rtvc_formats(ExtractContext& ctx, const Value& config,
                                                  const std::string& video_id) {
    std::vector<Value> formats;
    Value subtitles = Value::object({});
    const Value* sources = jget(config, "sources");
    if (sources && sources->is_array()) for (auto& source : sources->as_array()) {
        auto src_url = jstr(source, "url");
        if (!src_url || !url_or_none(*src_url)) continue;
        auto ext = mimetype2ext(jstr(source, "mimetype"));
        if (!ext) ext = determine_ext(*src_url);
        if (ext && *ext == "m3u8") {
            auto [fmts, subs] = m3u8_fs(ctx, *src_url, video_id, "mp4", std::nullopt, false);
            formats.insert(formats.end(), fmts.begin(), fmts.end());
            subtitles = subs_merge(subtitles, subs);
        } else {
            Value f = Value::object({});
            f.set("url", Value(*src_url));
            f.set("ext", S(ext));
            formats.push_back(f);
        }
    }
    return {formats, subtitles};
}
IE_CLASS(RTVCPlayIE, "RTVCPlay",
         R"(https?://(?:www\.)?rtvcplay\.co/(?P<category>[^/]+)/(?:[^?#]+/)?(?P<id>[\w-]+))") {
    auto [named, groups] = match_valid_url(url);
    std::string video_id = named["id"], category = named["category"];
    std::string webpage = *ctx.webpage(url, video_id);
    Value hydration_json = search_json(R"(window\.__RTVCPLAY_STATE__\s*=)", webpage, "hydration",
                                       video_id, "", R"({(?s:.+)})", true, std::nullopt,
                                       [](const std::string& s) { return js_to_json(s); }, ctx.warn);
    const Value* hydration_p = jpath(hydration_json, {"content", "currentContent"});
    if (!hydration_p) throw ExtractorError("'currentContent'");
    Value hydration = *hydration_p;
    auto asset_id = jpstr(hydration, {"video", "assetid"});
    std::optional<std::string> hls_url;
    if (asset_id && !asset_id->empty()) {
        auto base = jstr(hydration, "base_url_hls");
        if (!base) throw ExtractorError("'base_url_hls'");
        hls_url = replace_all(*base, "[node:field_asset_id]", *asset_id);
    } else {
        hls_url = jpstr(hydration, {"channel", "hls"});
    }
    Value metadata = Value::object({});
    metadata.set("title", jval(hydration, "title"));
    metadata.set("description", jval(hydration, "description"));
    auto thumb = jpstr(hydration, {"channel", "image", "logo", "path"});
    if (!thumb) thumb = jpstr(hydration, {"resource", "image", "cover_desktop", "path"});
    metadata.set("thumbnail", S(thumb));
    if (!hls_url || hls_url->empty()) {
        std::optional<Value> seasons;
        if (const Value* widgets = jget(hydration, "widgets"); widgets && widgets->is_array()) {
            for (auto& w : widgets->as_array()) {
                if (jstr(w, "type") == std::optional<std::string>("seasonList")) {
                    const Value* contents = jget(w, "contents");
                    if (contents) seasons = *contents;
                    break;
                }
            }
        }
        if (!seasons || !seasons->truthy()) {
            const Value* podcast = jget(hydration, "audios");
            if (!podcast || !podcast->truthy())
                throw ExtractorError("Could not find asset_id nor program playlist nor podcast episodes");
            std::vector<Value> entries;
            if (podcast->is_array()) for (auto& episode : podcast->as_array()) {
                auto file = jstr(episode, "file");
                if (!file) throw ExtractorError("'file'");
                Value extra = Value::object({});
                extra.set("title", jval(episode, "title"));
                auto d = jstr(episode, "description");
                extra.set("description", d ? S(clean_html(*d)) : Value());
                auto en = float_or_none(jval(episode, "chapter_number"));
                extra.set("episode_number", en ? N(int_or_none(Value(*en))) : Value());
                extra.set("season_number", N(int_or_none(jval(episode, "season"))));
                entries.push_back(url_result(*file, std::nullopt, std::nullopt, std::nullopt,
                                             true, extra));
            }
            return playlist_result(arr_of(entries), video_id, jstr(metadata, "title"),
                                   jstr(metadata, "description"), false, metadata);
        }
        std::vector<Value> entries;
        if (seasons->is_array()) for (auto& season : seasons->as_array()) {
            const Value* contents = jget(season, "contents");
            if (!contents || !contents->is_array()) continue;
            for (auto& episode : contents->as_array()) {
                auto slug = jstr(episode, "slug");
                if (!slug) throw ExtractorError("'slug'");
                auto joined = urljoin(url, *slug);
                Value extra = Value::object({});
                extra.set("season", jval(season, "title"));
                extra.set("season_number", N(int_or_none(jval(season, "season"))));
                extra.set("title", jval(episode, "title"));
                extra.set("thumbnail", S(jpstr(episode, {"image", "cover", "path"})));
                extra.set("episode_number", N(int_or_none(jval(episode, "chapter_number"))));
                entries.push_back(url_result(joined.value_or(*slug), std::nullopt, std::nullopt,
                                             std::nullopt, true, extra));
            }
        }
        return playlist_result(arr_of(entries), video_id, jstr(metadata, "title"),
                               jstr(metadata, "description"), false, metadata);
    }
    auto [formats, subtitles] = m3u8_fs(ctx, *hls_url, video_id, "mp4");
    Value info = Value::object({});
    info.set("id", Value(video_id));
    info.set("formats", arr_of(formats));
    info.set("subtitles", subtitles);
    info.set("is_live", Value(category == "en-vivo"));
    merge_into(info, metadata);
    return info;
} IE_END
IE_CLASS(RTVCPlayEmbedIE, "RTVCPlayEmbed",
         R"(https?://(?:www\.)?rtvcplay\.co/embed/(?P<id>[\w-]+))") {
    std::string video_id = *match_id(url);
    std::string webpage = *ctx.webpage(url, video_id);
    Value config = rtvc_player_config(ctx, webpage, video_id);
    auto [formats, subtitles] = rtvc_formats(ctx, config, video_id);
    auto asset_id = jpstr(config, {"rtvcplay", "assetid"});
    Value metadata = Value::object({});
    if (asset_id && !asset_id->empty()) {
        auto m = json_dl(ctx, "https://cms.rtvcplay.co/api/v1/video/asset-id/" + *asset_id,
                         video_id, false);
        if (m) metadata = *m;
    }
    Value info = Value::object({});
    info.set("id", Value(video_id));
    info.set("formats", arr_of(formats));
    info.set("subtitles", subtitles);
    info.set("title", jval(metadata, "title"));
    info.set("description", jval(metadata, "description"));
    std::optional<std::string> thumb;
    if (const Value* images = jget(metadata, "image"); images && images->is_array()) {
        for (auto& im : images->as_array()) {
            thumb = jpstr(im, {"thumbnail", "path"});
            if (thumb) break;
        }
    }
    info.set("thumbnail", S(thumb));
    return info;
} IE_END
IE_CLASS(RTVCKalturaIE, "RTVCKaltura",
         R"(https?://media\.rtvc\.gov\.co/kalturartvc/(?P<id>[\w-]+))") {
    std::string video_id = *match_id(url);
    std::string webpage = *ctx.webpage(url, video_id);
    Value config = rtvc_player_config(ctx, webpage, video_id);
    auto [formats, subtitles] = rtvc_formats(ctx, config, video_id);
    auto channel_id = jpstr(config, {"rtvcplay", "channelId"});
    Value metadata = Value::object({});
    if (channel_id && !channel_id->empty()) {
        auto m = json_dl(ctx, "https://cms.rtvcplay.co/api/v1/taxonomy_term/streaming/" + *channel_id,
                         video_id, false);
        if (m) metadata = *m;
    }
    auto hls = jpstr(metadata, {"channel", "hls"});
    auto [fmts, subs] = m3u8_fs(ctx, hls.value_or(""), video_id, "mp4", std::nullopt, false);
    formats.insert(formats.end(), fmts.begin(), fmts.end());
    subtitles = subs_merge(subtitles, subs);
    Value info = Value::object({});
    info.set("id", Value(video_id));
    info.set("formats", arr_of(formats));
    info.set("subtitles", subtitles);
    info.set("is_live", Value(true));
    info.set("title", jval(metadata, "title"));
    info.set("description", jval(metadata, "description"));
    info.set("thumbnail", S(jpstr(metadata, {"channel", "image", "logo", "path"})));
    return info;
} IE_END

// ---- redbee.py ----
// Deviation: RTBF login/cookie not ported; Gigya API key not transcribed
// (ctx.params "rtbf_gigya_api_key"); login token/JWT from ctx.params
// "rtbf_login_token"/"rtbf_jwt". Device id is a fixed placeholder UUID
// unless ctx.params "redbee_device_id".
std::pair<std::vector<Value>, Value> redbee_formats(
    ExtractContext& ctx, const std::string& customer, const std::string& business_unit,
    const std::string& asset_id, const std::optional<std::string>& jwt = std::nullopt) {
    std::string api = "https://exposure.api.redbee.live/v2/customer/" + customer +
                      "/businessunit/" + business_unit;
    std::string device_id = param_str(ctx, "redbee_device_id")
        .value_or("00000000-0000-4000-8000-000000000000");
    Value request = Value::object({});
    request.set("deviceId", Value(device_id));
    Value device = Value::object({});
    device.set("deviceId", Value(device_id));
    device.set("name", Value("Mozilla Firefox 102"));
    device.set("type", Value("WEB"));
    request.set("device", device);
    if (jwt) request.set("jwt", Value(*jwt));
    auto auth = json_dl(ctx, api + "/auth/" + (jwt ? "gigyaLogin" : "anonymous"), asset_id,
                        true, request.dump(),
                        {{"Content-Type", "application/json;charset=utf-8"}});
    auto bearer = auth ? jstr(*auth, "sessionToken") : std::nullopt;
    if (!bearer) throw ExtractorError("'sessionToken'");
    auto api_response = json_dl(ctx, api + "/entitlement/" + asset_id + "/play", asset_id,
                                true, std::nullopt,
                                {{"Authorization", "Bearer " + *bearer},
                                 {"Accept", "application/json, text/plain, */*"}});
    std::vector<Value> formats;
    Value subtitles = Value::object({});
    const Value* fmts = api_response ? jget(*api_response, "formats") : nullptr;
    if (!fmts) throw ExtractorError("'formats'");
    if (fmts->is_array()) for (auto& fd : fmts->as_array()) {
        auto locator = jstr(fd, "mediaLocator");
        if (!locator || locator->empty()) continue;
        std::vector<Value> sub_fmts;
        Value sub_subs = Value::object({});
        auto fmt = jstr(fd, "format");
        if (fmt && *fmt == "DASH") {
            auto r = mpd_fs(ctx, *locator, asset_id, std::nullopt, false);
            sub_fmts = r.first; sub_subs = r.second;
        } else if (fmt && *fmt == "SMOOTHSTREAMING") {
            ManifestOpts o; o.fatal = false;
            auto r = ctx.ism_formats(*locator, asset_id, o);
            sub_fmts = r;
            // ism subtitles via manifests callback path not exposed on ctx;
            // formats only (deviation).
        } else if (fmt && *fmt == "HLS") {
            auto r = m3u8_fs(ctx, *locator, asset_id, std::nullopt, std::nullopt, false);
            sub_fmts = r.first; sub_subs = r.second;
        }
        const Value* drm = jget(fd, "drm");
        if (drm && drm->truthy()) for (auto& f : sub_fmts) f.set("has_drm", Value(true));
        formats.insert(formats.end(), sub_fmts.begin(), sub_fmts.end());
        subtitles = subs_merge(subtitles, sub_subs);
    }
    return {formats, subtitles};
}
IE_CLASS(ParliamentLiveUKIE, "ParliamentLiveUK",
         R"((?i)https?://(?:www\.)?parliamentlive\.tv/Event/Index/(?P<id>[\da-f]{8}-[\da-f]{4}-[\da-f]{4}-[\da-f]{4}-[\da-f]{12}))") {
    std::string video_id = *match_id(url);
    auto [formats, subtitles] = redbee_formats(ctx, "UKParliament", "ParliamentLive", video_id);
    auto video_info = json_dl(ctx, "https://www.parliamentlive.tv/Event/GetShareVideo/" + video_id,
                              video_id, false);
    Value info = Value::object({});
    info.set("id", Value(video_id));
    info.set("formats", arr_of(formats));
    info.set("subtitles", subtitles);
    info.set("title", video_info ? S(jpstr(*video_info, {"event", "title"})) : Value());
    info.set("thumbnail", video_info ? jval(*video_info, "thumbnailUrl") : Value());
    std::optional<long long> ts;
    if (video_info) if (auto s = jpstr(*video_info, {"event", "publishedStartTime"}))
        ts = unified_timestamp(*s);
    info.set("timestamp", N(ts));
    info.set("_format_sort_fields", Value::array({Value("res"), Value("proto")}));
    return info;
} IE_END
IE_CLASS_W(RTBFIE, "RTBF",
           R"(https?://(?:www\.)?rtbf\.be/(?:video/[^?]+\?.*\bid=|ouftivi/(?:[^/]+/)*[^?]+\?.*\bvideoId=|auvio/[^/]+\?.*\b(?P<live>l)?id=)(?P<id>\d+))",
           false) {
    auto [named, groups] = match_valid_url(url);
    std::string live = named.count("live") ? named["live"] : "";
    std::string media_id = named["id"];
    std::string embed_page = *page_dl(ctx,
        "https://www.rtbf.be/auvio/embed/" + std::string(live.empty() ? "media" : "direct"),
        media_id, true, std::nullopt, {}, {{"id", media_id}});
    auto media_data = html_rx_opt(ctx, {R"RE(data-media="([^"]+)")RE"}, embed_page, "media data");
    if (!media_data) {
        if (auto ms = findall_regex(R"RE(<div[^>]+id="js-error-expired"[^>]*>)RE", embed_page);
            !ms.empty() && !contains(ms[0][0], "hidden"))
            throw ExtractorError("Livestream has ended.", true);
        if (auto ms = findall_regex(R"RE(<div[^>]+id="js-sso-connect"[^>]*>)RE", embed_page);
            !ms.empty() && !contains(ms[0][0], "hidden"))
            raise_login(ctx);
        throw ExtractorError("Could not find media data");
    }
    auto data_opt = parse_json_ie(*media_data, media_id, nullptr, true, "", false, ctx.warn);
    if (!data_opt) throw ExtractorError("Unable to parse media data");
    Value data = *data_opt;
    if (auto error = jstr(data, "error"); error && !error->empty())
        throw ExtractorError("RTBF said: " + *error, true);
    static const std::map<std::string, std::string> PROVIDERS = {
        {"YOUTUBE", "Youtube"}, {"DAILYMOTION", "Dailymotion"}, {"VIMEO", "Vimeo"}};
    if (auto provider = jstr(data, "provider"); provider && PROVIDERS.count(*provider)) {
        auto u = jstr(data, "url");
        if (!u) throw ExtractorError("'url'");
        return url_result(*u, PROVIDERS.at(*provider));
    }
    auto title = jstr(data, "subtitle");
    if (!title) title = jstr(data, "title");
    const Value* is_live_v = jget(data, "isLive");
    bool is_live = is_live_v && is_live_v->truthy();
    std::vector<Value> formats;
    Value subtitles = Value::object({});
    std::optional<std::string> m3u8_url;
    if (!is_live) {
        m3u8_url = jstr(data, "urlHlsAes128");
        if (!m3u8_url) m3u8_url = jstr(data, "urlHls");
    }
    if (m3u8_url && !m3u8_url->empty()) {
        auto [fmts, subs] = m3u8_fs(ctx, *m3u8_url, media_id, "mp4", "hls", false);
        formats.insert(formats.end(), fmts.begin(), fmts.end());
        subtitles = subs_merge(subtitles, subs);
    }
    auto fix_url = [](std::string x) {
        if (contains(x, "/geo/drm/")) x = replace_all(x, "//rtbf-vod.", "//rtbf.");
        return x;
    };
    auto http_url = jstr(data, "url");
    bool http_has_height = http_url &&
        !findall_regex(R"(-(\d+)p\.)", *http_url).empty();
    if (!formats.empty() && http_url && http_has_height) {
        std::string fixed = fix_url(*http_url);
        std::vector<Value> snapshot = formats;
        for (auto& mf : snapshot) {
            auto height = int_or_none(jval(mf, "height"));
            if (!height) continue;
            Value f = mf.shallow_copy();
            f.erase("protocol");
            std::string fid = jstr(mf, "format_id").value_or("");
            f.set("format_id", Value(replace_all(fid, "hls-", "http-")));
            std::string u = fixed;
            auto ms = findall_regex(R"(-(\d+)p\.)", u);
            if (!ms.empty()) u = replace_all(u, ms[0][0], "-" + std::to_string(*height) + "p.");
            f.set("url", Value(u));
            formats.push_back(f);
        }
    } else {
        Value sources = jval(data, "sources");
        for (auto [key, format_id] : {std::pair<const char*, const char*>{"mobile", "SD"},
                                      {"web", "MD"}, {"high", "HD"}}) {
            auto format_url = jstr(sources, key);
            if (!format_url || format_url->empty()) continue;
            auto height_s = rx_opt(ctx, {R"(-(\d+)p\.)"}, *format_url, "height");
            Value f = Value::object({});
            f.set("format_id", Value(format_id));
            f.set("url", Value(fix_url(*format_url)));
            f.set("height", N(height_s ? int_or_none(Value(*height_s)) : std::nullopt));
            formats.push_back(f);
        }
    }
    std::optional<std::string> mpd_url = is_live ? std::nullopt : jstr(data, "urlDash");
    const Value* drm = jget(data, "drm");
    if (mpd_url && !mpd_url->empty() &&
        (param_truthy(ctx, "allow_unplayable_formats") || !(drm && drm->truthy()))) {
        auto [fmts, subs] = mpd_fs(ctx, *mpd_url, media_id, "dash", false);
        formats.insert(formats.end(), fmts.begin(), fmts.end());
        subtitles = subs_merge(subtitles, subs);
    }
    if (auto audio_url = jstr(data, "urlAudio"); audio_url && !audio_url->empty()) {
        Value f = Value::object({});
        f.set("format_id", Value("audio"));
        f.set("url", Value(*audio_url));
        f.set("vcodec", Value("none"));
        formats.push_back(f);
    }
    if (const Value* tracks = jget(data, "tracks"); tracks && tracks->is_object()) {
        for (auto& kv : tracks->as_object()) {
            auto sub_url = jstr(kv.second, "url");
            if (!sub_url || sub_url->empty()) continue;
            std::string lang = jstr(kv.second, "lang").value_or("fr");
            Value* arr = subtitles.find(lang);
            if (!arr) { subtitles.set(lang, Value::array({})); arr = subtitles.find(lang); }
            arr->as_array().push_back(Value::object({{"url", Value(*sub_url)}}));
        }
    }
    if (formats.empty()) {
        auto login_token = param_str(ctx, "rtbf_login_token");
        if (!login_token) raise_login(ctx);
        auto session_jwt = param_str(ctx, "rtbf_jwt");
        if (!session_jwt) {
            auto resp = json_dl(ctx, "https://login.rtbf.be/accounts.getJWT", media_id, true,
                                std::nullopt, {},
                                {{"login_token", *login_token},
                                 {"APIKey", param_str(ctx, "rtbf_gigya_api_key").value_or("")},
                                 {"sdk", "js_latest"}, {"authMode", "cookie"},
                                 {"pageURL", url}, {"sdkBuild", "13273"}, {"format", "json"}});
            session_jwt = resp ? jstr(*resp, "id_token") : std::nullopt;
            if (!session_jwt) throw ExtractorError("'id_token'");
        }
        auto [fmts, subs] = redbee_formats(ctx, "RTBF", "Auvio",
                                           is_live ? "live_" + media_id : media_id, session_jwt);
        formats.insert(formats.end(), fmts.begin(), fmts.end());
        subtitles = subs_merge(subtitles, subs);
    }
    Value info = Value::object({});
    info.set("id", Value(media_id));
    info.set("formats", arr_of(formats));
    info.set("title", S(title));
    auto desc = jstr(data, "description");
    info.set("description", desc ? S(strip_or_none(Value(*desc))) : Value());
    info.set("thumbnail", jval(data, "thumbnail"));
    info.set("duration", D(float_or_none(jval(data, "realDuration"))));
    info.set("timestamp", N(int_or_none(jval(data, "liveFrom"))));
    info.set("series", jval(data, "programLabel"));
    info.set("subtitles", subtitles);
    info.set("is_live", is_live_v ? *is_live_v : Value());
    info.set("_format_sort_fields", Value::array({Value("res"), Value("proto")}));
    return info;
} IE_END

// ---- roosterteeth.py ----
// Deviation: login not ported (client_id not transcribed); HTTP 403
// status-dependent branches (FIRST-members / Brightcove retry) collapse
// to generic fetch failures.
Value roosterteeth_video_info(const Value& data) {
    std::vector<Value> thumbnails;
    if (const Value* images = jpath(data, {"included", "images"});
        images && images->is_array()) {
        for (auto& image : images->as_array()) {
            auto type = jstr(image, "type");
            if (type != std::optional<std::string>("episode_image") &&
                type != std::optional<std::string>("bonus_feature_image")) continue;
            Value attrs = jval(image, "attributes");
            if (attrs.is_object()) for (auto& kv : attrs.as_object()) {
                if (kv.second.is_string() && url_or_none(kv.second.as_string())) {
                    Value t = Value::object({});
                    t.set("id", Value(kv.first));
                    t.set("url", kv.second);
                    thumbnails.push_back(t);
                }
            }
        }
    }
    Value attributes = jval(data, "attributes");
    auto title = jstr(attributes, "title");
    if (!title) title = jstr(attributes, "display_title");
    const Value* sub_only_v = jget(attributes, "is_sponsors_only");
    std::optional<bool> sub_only;
    if (sub_only_v && sub_only_v->is_bool()) sub_only = sub_only_v->as_bool();
    auto episode_id = jstr_or_num(data, "uuid");
    auto video_id = jstr_or_num(data, "id");
    if (video_id && jget(attributes, "parent_content_id")) video_id = *video_id + "-bonus";
    else if (!video_id) video_id = episode_id;
    auto series = jstr(attributes, "show_title");
    if (!series) series = jstr(attributes, "parent_content_title");
    auto description = jstr(attributes, "description");
    if (!description) description = jstr(attributes, "caption");
    Value info = Value::object({});
    info.set("id", S(video_id));
    info.set("display_id", jval(attributes, "slug"));
    info.set("title", S(title));
    info.set("description", S(description));
    info.set("series", S(series));
    info.set("season_number", N(int_or_none(jval(attributes, "season_number"))));
    info.set("season_id", S(jstr_or_num(attributes, "season_id")));
    info.set("episode", S(title));
    info.set("episode_number", N(int_or_none(jval(attributes, "number"))));
    info.set("episode_id", S(episode_id));
    info.set("channel_id", jval(attributes, "channel_id"));
    info.set("duration", N(int_or_none(jval(attributes, "length"))));
    info.set("release_timestamp",
             N(jstr(attributes, "original_air_date")
                   ? parse_iso8601(*jstr(attributes, "original_air_date")) : std::nullopt));
    info.set("thumbnails", arr_of(thumbnails));
    info.set("availability", S(availability(false, sub_only, sub_only, sub_only, false)));
    info.set("tags", jval(attributes, "genres"));
    return info;
}
IE_CLASS(RoosterTeethIE, "RoosterTeeth",
         R"(https?://(?:.+?\.)?roosterteeth\.com/(?:bonus-feature|episode|watch)/(?P<id>[^/?#&]+))") {
    std::string display_id = *match_id(url);
    std::string api_episode_url = "https://svod-be.roosterteeth.com/api/v1/watch/" + display_id;
    auto videos_resp = json_dl(ctx, api_episode_url + "/videos", display_id, true, std::nullopt,
                               {{"Client-Type", "web"}});
    const Value* vdata = videos_resp ? jget(*videos_resp, "data") : nullptr;
    if (!vdata || !vdata->is_array() || vdata->as_array().empty()) throw ExtractorError("'data'");
    Value video_data = vdata->as_array()[0];
    auto m3u8_url = jpstr(video_data, {"attributes", "url"});
    if (!m3u8_url) throw ExtractorError("'url'");
    auto [formats, subtitles] = m3u8_fs(ctx, *m3u8_url, display_id, "mp4", "hls", true,
                                        false, {}, {}, "m3u8_native");
    auto episode_resp = json_dl(ctx, api_episode_url, display_id);
    const Value* edata = episode_resp ? jget(*episode_resp, "data") : nullptr;
    if (!edata || !edata->is_array() || edata->as_array().empty()) throw ExtractorError("'data'");
    Value info = Value::object({});
    info.set("display_id", Value(display_id));
    info.set("formats", arr_of(formats));
    info.set("subtitles", subtitles);
    merge_into(info, roosterteeth_video_info(edata->as_array()[0]));
    return info;
} IE_END
IE_CLASS(RoosterTeethSeriesIE, "RoosterTeethSeries",
         R"(https?://(?:.+?\.)?roosterteeth\.com/series/(?P<id>[^/?#&]+))") {
    std::string series_id = *match_id(url);
    std::optional<long long> season_number;
    {
        QueryParams qs = parse_qs(url);
        const auto* v = qs.get("season");
        if (v && !v->empty()) season_number = int_or_none(Value((*v)[0]));
    }
    std::string display_id = join_nonempty(
        {series_id, season_number ? std::optional<std::string>(std::to_string(*season_number))
                                  : std::nullopt}, "-");
    std::vector<Value> entries;
    auto yield_episodes = [&](const std::optional<Value>& data) {
        if (!data) return;
        const Value* arr = jget(*data, "data");
        if (!arr || !arr->is_array()) return;
        for (auto& episode : arr->as_array()) {
            auto self_link = jpstr(episode, {"canonical_links", "self"});
            if (!self_link) continue;
            auto joined = urljoin("https://www.roosterteeth.com", *self_link);
            entries.push_back(url_result(joined.value_or(*self_link), "RoosterTeeth",
                                         std::nullopt, std::nullopt, false,
                                         roosterteeth_video_info(episode)));
        }
    };
    auto series_data = json_dl(ctx,
        "https://svod-be.roosterteeth.com/api/v1/shows/" + series_id + "/seasons?order=asc&order_by",
        display_id);
    if (series_data) if (const Value* arr = jget(*series_data, "data");
                          arr && arr->is_array()) {
        for (auto& season_data : arr->as_array()) {
            auto episodes_link = jpstr(season_data, {"links", "episodes"});
            if (!episodes_link) continue;
            auto idx = jval(jval(season_data, "attributes"), "number");
            if (season_number) {
                auto idx_ll = int_or_none(idx);
                if (!idx_ll || *idx_ll != *season_number) continue;
            }
            auto joined = urljoin("https://svod-be.roosterteeth.com", *episodes_link);
            yield_episodes(json_dl(ctx, joined.value_or(*episodes_link), display_id, true,
                                   std::nullopt, {}, {{"per_page", "1000"}}));
        }
    }
    if (!season_number) {
        yield_episodes(json_dl(ctx,
            "https://svod-be.roosterteeth.com/api/v1/shows/" + series_id +
                "/bonus_features?order=asc&order_by&per_page=1000",
            display_id, false));
    }
    std::optional<std::string> first_series;
    if (!entries.empty()) first_series = jstr(entries[0], "series");
    std::string playlist_title = join_nonempty(
        {first_series, season_number ? std::optional<std::string>(std::to_string(*season_number))
                                     : std::nullopt}, " - Season ");
    return playlist_result(arr_of(entries),
                           join_nonempty({series_id, season_number
                               ? std::optional<std::string>(std::to_string(*season_number))
                               : std::nullopt}, "-"),
                           playlist_title.empty() ? std::nullopt
                                                  : std::optional<std::string>(playlist_title));
} IE_END

// ---- teachable.py ----
// Deviation: login not ported; TeachableCourseIE.suitable override cannot
// be expressed (registration order gives same find_extractor result);
// Wistia embed extraction is the iframe/fast.wistia pattern subset.
std::vector<std::string> wistia_embed_urls(const std::string& webpage) {
    std::vector<std::string> out;
    for (auto& m : findall_regex(
             R"RE((?:https?:)?//(?:fast\.)?wistia\.(?:com|net)/(?:embed/(?:iframe|medias)/|medias/)([0-9a-z]+))RE",
             webpage)) {
        std::string u = "https://fast.wistia.net/embed/iframe/" + m[1];
        if (std::find(out.begin(), out.end(), u) == out.end()) out.push_back(u);
    }
    for (auto& m : findall_regex(R"RE(wistia_async_([0-9a-z]+))RE", webpage)) {
        std::string u = "https://fast.wistia.net/embed/iframe/" + m[1];
        if (std::find(out.begin(), out.end(), u) == out.end()) out.push_back(u);
    }
    return out;
}
const char* kTeachableSites =
    R"(v1\.upskillcourses\.com|gns3\.teachable\.com|academyhacker\.com|stackskills\.com|market\.saleshacker\.com|learnability\.org|edurila\.com|courses\.workitdaily\.com)";
IE_CLASS_W(TeachableIE, "Teachable",
           std::string(R"((?:teachable:https?://(?P<site_t>[a-zA-Z0-9.-]+)|https?://(?:www\.)?(?P<site>)") +
               kTeachableSites + R"())/courses/[^/]+/lectures/(?P<id>\d+))",
           false) {
    auto [named, groups] = match_valid_url(url);
    std::string site = named.count("site") && !named["site"].empty() ? named["site"] : named["site_t"];
    std::string video_id = named["id"];
    std::string page_url = starts(url, "teachable:") ? url.substr(10) : url;
    std::string webpage = *ctx.webpage(page_url, video_id);
    auto wistia_urls = wistia_embed_urls(webpage);
    if (wistia_urls.empty()) {
        for (auto pat : {R"(class=["']lecture-contents-locked)", R"(>\s*Lecture contents locked)",
                         R"(id=["']lecture-locked)", R"(class=["'](?:inner-)?lesson-locked)",
                         R"(>LESSON LOCKED<)"}) {
            if (!findall_regex(pat, webpage).empty()) raise_login(ctx, "Lecture contents locked");
        }
        throw ExtractorError("Unable to find video URL");
    }
    auto title = og_search_title(webpage, nf_opts(ctx));
    std::optional<std::string> chapter;
    std::optional<long long> chapter_number;
    auto section_item = rx_group(ctx,
        {"(?s)(?P<li><li[^>]+\\bdata-lecture-id=[\"']" + video_id + "[^>]+>.+?</li>)"},
        webpage, "section item", "li");
    if (section_item) {
        auto pos = rx_opt(ctx, {R"(data-ss-position=["'](\d+))"}, *section_item, "section id");
        if (pos) chapter_number = int_or_none(Value(*pos));
        if (chapter_number) {
            std::vector<std::string> sections;
            for (auto& m : findall_regex(
                     R"((?s)<div[^>]+\bclass=["']section-title[^>]+>(.+?)</div>)", webpage)) {
                auto section = clean_html(m[1]);
                auto stripped = section ? strip_or_none(Value(*section)) : std::nullopt;
                if (!stripped) { sections.clear(); break; }
                sections.push_back(*stripped);
            }
            if (*chapter_number >= 1 && *chapter_number <= (long long)sections.size())
                chapter = sections[*chapter_number - 1];
        }
    }
    std::vector<Value> entries;
    for (auto& wu : wistia_urls) {
        Value e = Value::object({});
        e.set("_type", Value("url_transparent"));
        e.set("url", Value(wu));
        e.set("ie_key", Value("Wistia"));
        e.set("title", S(title));
        e.set("chapter", S(chapter));
        e.set("chapter_number", N(chapter_number));
        entries.push_back(e);
    }
    return playlist_result(arr_of(entries), video_id, title);
} IE_END
IE_CLASS(TeachableCourseIE, "TeachableCourse",
         std::string(R"((?:teachable:https?://(?P<site_t>[a-zA-Z0-9.-]+)|https?://(?:www\.)?(?P<site>)") +
             kTeachableSites + R"())/(?:courses|p)/(?:enrolled/)?(?P<id>[^/?#&]+))") {
    auto [named, groups] = match_valid_url(url);
    std::string site = named.count("site") && !named["site"].empty() ? named["site"] : named["site_t"];
    std::string course_id = named["id"];
    bool prefixed = starts(url, "teachable:");
    std::string page_url = prefixed ? url.substr(10) : url;
    std::string webpage = *ctx.webpage(page_url, course_id);
    std::string url_base = "https://" + site + "/";
    std::vector<Value> entries;
    for (auto& m : findall_regex(
             R"((?s)(?P<li><li[^>]+class=["'][^"']*section-item[^>]*>.+?</li>))", webpage)) {
        std::string li = m[1];
        if (!contains(li, "fa-youtube-play") &&
            findall_regex(R"(\d{1,2}:\d{2})", li).empty()) continue;
        auto lecture_url = rx_group(ctx, {R"RE(<a[^>]+href=["'](?P<url>[^"']+)["'])RE"},
                                    li, "lecture url", "url");
        if (!lecture_url) continue;
        auto lecture_id = rx_opt(ctx, {R"(/lectures/(\d+))"}, *lecture_url, "lecture id");
        auto title = html_rx_opt(ctx, {R"(<span[^>]+class=["']lecture-name[^>]+>([^<]+))"},
                                 li, "title");
        auto joined = urljoin(url_base, *lecture_url);
        std::string entry_url = joined.value_or(*lecture_url);
        if (prefixed) entry_url = "teachable:" + entry_url;
        entries.push_back(url_result(entry_url, "Teachable", lecture_id,
                                     title ? clean_html(*title) : std::nullopt));
    }
    auto course_title = html_rx_opt(ctx, {
        R"((?s)<img[^>]+class=["']course-image[^>]+>\s*<h\d>(.+?)</h)",
        R"((?s)<h\d[^>]+class=["']course-title[^>]+>(.+?)</h)"}, webpage, "course title");
    return playlist_result(arr_of(entries), course_id, course_title);
} IE_END

// ---- teamcoco.py (TurnerBaseIE folded: only _get_formats_and_subtitles
// and, for ConanClassic, a simplified Turner NGTV lookup) ----
// Deviation: AdobePass/geo-bypass not ported; _extract_ngtv_info is
// approximated by fetching the Turner media JSON when a token is present
// (see site), otherwise formats come from findRecordVideoMetadata.
std::pair<std::vector<Value>, Value> teamcoco_formats(ExtractContext& ctx, const Value& info,
                                                      const std::string& video_id) {
    static const std::map<std::string, std::pair<int, int>> QUALITIES = {
        {"low", {480, 272}}, {"sd", {640, 360}}, {"hd", {1280, 720}}, {"uhd", {1920, 1080}}};
    std::vector<Value> formats;
    Value subtitles = Value::object({});
    const Value* srcs = jget(info, "src");
    if (srcs && srcs->is_array()) for (auto& src : srcs->as_array()) {
        if (!src.is_object()) continue;
        auto format_id = jstr(src, "label");
        auto src_url = jstr(src, "src");
        if (!src_url) continue;
        if (!findall_regex(R"(^https?:/[^/])", *src_url).empty())
            *src_url = replace_all(*src_url, ":/", "://");
        auto ext = determine_ext(*src_url, mimetype2ext(jstr(src, "type")));
        if (!format_id || src_url->empty()) continue;
        if (*format_id == "hls" || (ext && *ext == "m3u8")) {
            auto [fmts, subs] = m3u8_fs(ctx, *src_url, video_id, "mp4", *format_id, false);
            formats.insert(formats.end(), fmts.begin(), fmts.end());
            subtitles = subs_merge(subtitles, subs);
        } else if (QUALITIES.count(*format_id)) {
            if (starts(*src_url, "/mp4:protected/")) continue;
            Value f = Value::object({});
            f.set("url", Value(*src_url));
            f.set("ext", S(ext));
            f.set("format_id", Value(*format_id));
            f.set("width", Value(QUALITIES.at(*format_id).first));
            f.set("height", Value(QUALITIES.at(*format_id).second));
            formats.push_back(f);
        }
    }
    return {formats, subtitles};
}
IE_CLASS(TeamcocoIE, "Teamcoco", R"(https?://(?:www\.)?teamcoco\.com/(?P<id>([^/]+/)*[^/?#]+))") {
    std::string display_id = replace_all(*match_id(url), "/", "_");
    std::string webpage = *ctx.webpage(url, display_id);
    Value nextjs = search_nextjs_data(webpage, display_id, true, std::nullopt, ctx.warn);
    const Value* page_data = jpath(nextjs, {"props", "pageProps", "pageData"});
    if (!page_data) throw ExtractorError("'pageData'");
    Value info = Value::object({});
    if (const Value* blocks = jget(*page_data, "blocks"); blocks && blocks->is_array()) {
        for (auto& block : blocks->as_array()) {
            auto name = jstr(block, "name");
            if (name && (*name == "meta-tags" || *name == "video-player" || *name == "video-info")) {
                Value props = jval(block, "props");
                if (props.is_object()) merge_into(info, props);
            }
        }
    }
    std::optional<std::string> thumbnail;
    for (auto k : {"image", "poster"}) {
        if (auto v = jstr(info, k)) {
            thumbnail = urljoin("https://teamcoco.com/", *v);
            break;
        }
    }
    std::string video_id = display_id;
    if (thumbnail) {
        QueryParams qs = parse_qs(*thumbnail);
        const auto* v = qs.get("id");
        if (v && !v->empty() && !(*v)[0].empty()) video_id = (*v)[0];
    }
    auto [formats, subtitles] = teamcoco_formats(ctx, info, video_id);
    Value out = Value::object({});
    out.set("id", Value(video_id));
    out.set("display_id", Value(display_id));
    out.set("formats", arr_of(formats));
    out.set("subtitles", subtitles);
    out.set("thumbnail", S(thumbnail));
    out.set("title", jval(info, "title"));
    auto desc = jstr(info, "descriptionHtml");
    if (!desc) desc = jstr(info, "description");
    out.set("description", desc ? S(clean_html(*desc)) : Value());
    auto published = jstr(info, "publishedOn");
    out.set("timestamp", published ? N(unified_timestamp(*published + " 12:00AM")) : Value());
    return out;
} IE_END
Value turner_ngtv_info(ExtractContext& ctx, const std::string& media_id,
                       const std::map<std::string, std::string>& tokenizer_query) {
    auto resp = json_dl(ctx, "https://medium.ngtv.io/media/" + media_id + "/tv", media_id);
    const Value* tv = resp ? jpath(*resp, {"media", "tv"}) : nullptr;
    if (!tv) throw ExtractorError("'tv'");
    std::optional<double> duration;
    std::vector<Value> chapters, formats;
    for (auto supported : {"unprotected", "bulkaes"}) {
        Value stream_data = jval(*tv, supported);
        auto m3u8_url = jstr(stream_data, "secureUrl");
        if (!m3u8_url) m3u8_url = jstr(stream_data, "url");
        if (!m3u8_url || m3u8_url->empty()) continue;
        if (jstr(stream_data, "playlistProtection") == std::optional<std::string>("spe")) {
            auto secure_path_m = rx_opt(ctx, {R"(https?://[^/]+(.+/))"}, *m3u8_url, "secure path");
            std::string secure_path = secure_path_m.value_or("") + "*";
            std::map<std::string, std::string> query = {{"path", secure_path}};
            for (auto& kv : tokenizer_query) query[kv.first] = kv.second;
            auto auth_xml = page_dl(ctx, "https://token.ngtv.io/token/token_spe", media_id,
                                    true, std::nullopt, {}, query);
            if (auth_xml) {
                if (auto doc = parse_xml(*auth_xml)) {
                    if (const XmlNode* err = doc->find_path("error/msg"); err && !err->text.empty())
                        throw ExtractorError(err->text, true);
                    if (const XmlNode* tok = doc->find_path("token"); tok && !tok->text.empty())
                        *m3u8_url += "?hdnea=" + tok->text;
                }
            }
        }
        M3u8Opts o; o.ext = "mp4"; o.m3u8_id = "hls"; o.fatal = false;
        auto fmts = extract_m3u8_formats(ctx.fetch, *m3u8_url, media_id, o,
                                         std::nullopt, std::nullopt, {}, {}, ctx.warn);
        formats.insert(formats.end(), fmts.begin(), fmts.end());
        duration = float_or_none(jval(stream_data, "totalRuntime"));
        if (chapters.empty()) {
            if (const Value* segs = jget(stream_data, "contentSegments");
                segs && segs->is_array()) {
                for (auto& chapter : segs->as_array()) {
                    auto start_time = float_or_none(jval(chapter, "start"));
                    auto chapter_duration = float_or_none(jval(chapter, "duration"));
                    if (!start_time || !chapter_duration) continue;
                    Value c = Value::object({});
                    c.set("start_time", Value(*start_time));
                    c.set("end_time", Value(*start_time + *chapter_duration));
                    chapters.push_back(c);
                }
            }
        }
    }
    Value out = Value::object({});
    out.set("formats", arr_of(formats));
    out.set("chapters", arr_of(chapters));
    out.set("duration", D(duration));
    return out;
}
IE_CLASS_W(ConanClassicIE, "ConanClassic",
           R"(https?://(?:(?:www\.)?conanclassic|conan25\.teamcoco)\.com/(?P<id>([^/]+/)*[^/?#]+))",
           false) {
    std::string display_id = *match_id(url);
    std::string webpage = *ctx.webpage(url, display_id);
    Value nextjs = search_nextjs_data(webpage, display_id, true, std::nullopt, ctx.warn);
    const Value* page_data = jpath(nextjs, {"props", "pageProps", "pageData"});
    if (!page_data) throw ExtractorError("'pageData'");
    std::optional<std::string> video_id;
    if (const Value* blocks = jget(*page_data, "blocks"); blocks && blocks->is_array()) {
        for (auto& block : blocks->as_array()) {
            Value props = jval(block, "props");
            if (const Value* defs = jget(props, "fieldDefs"); defs && defs->is_array()) {
                for (auto& def : defs->as_array()) {
                    if (jstr(def, "name") == std::optional<std::string>("incomingVideoId"))
                        video_id = jstr_or_num(def, "value");
                }
            }
            if (video_id) break;
        }
        if (!video_id) for (auto& block : blocks->as_array()) {
            video_id = jpstr(jval(block, "props"), {"fields", "incomingVideoRecord", "id"});
            if (!video_id) {
                const Value* v = jpath(jval(block, "props"),
                                       {"fields", "incomingVideoRecord", "id"});
                if (v) video_id = str_or_none(*v);
            }
            if (video_id) break;
        }
    }
    if (!video_id) raise_no_formats(ctx, "Unable to extract video ID from webpage", true);
    static const char* QUERY = R"GQL(query find($id: ID!) {
  findRecord(id: $id) {

... on MetaInterface {
  id
  title
  teaser
  publishOn
  slug
  thumb {

... on FileInterface {
  id
  path
  preview
  mime
}

  }
}

... on Video {
  videoType
  duration
  isLive
  youtubeId
  turnerMediaId
  turnerMediaAuthToken
  airDate
}

... on Episode {
  airDate
  seasonNumber
  episodeNumber
  guestNames
}

  }
  findRecordVideoMetadata(id: $id) {
    turnerMediaId
    turnerMediaAuthToken
    duration
    src
  }
})GQL";
    Value body = Value::object({});
    body.set("query", Value(QUERY));
    Value vars = Value::object({});
    vars.set("id", Value(*video_id));
    body.set("variables", vars);
    auto response = json_dl(ctx, "https://conanclassic.com/api/legacy/graphql", *video_id,
                            true, body.dump(), {{"Content-Type", "application/json"}});
    const Value* record = response ? jpath(*response, {"data", "findRecord"}) : nullptr;
    Value info = Value::object({});
    if (record && record->is_object()) {
        info.set("title", jval(*record, "title"));
        info.set("description", jval(*record, "teaser"));
        auto thumb = jpstr(*record, {"thumb", "preview"});
        info.set("thumbnail", thumb ? S(url_or_none(*thumb)) : Value());
        info.set("duration", D(parse_duration(jval(*record, "duration"))));
        info.set("timestamp", N(unified_timestamp(jstr(*record, "publishOn").value_or(""))));
    }
    std::optional<std::string> media_id, token;
    if (response) {
        for (auto key : {"findRecord", "findRecordVideoMetadata"}) {
            const Value* node = jpath(*response, {"data", key});
            if (!node) continue;
            if (!media_id) media_id = jstr_or_num(*node, "turnerMediaId");
            if (!token) token = jstr(*node, "turnerMediaAuthToken");
        }
    }
    if (media_id && !media_id->empty()) {
        if (!token || token->empty())
            throw ExtractorError("No Turner Media auth token found in API response");
        merge_into(info, turner_ngtv_info(ctx, *media_id,
                                          {{"accessToken", *token},
                                           {"accessTokenType", "jws"}}));
    } else {
        Value metadata = response ? jval(jval(*response, "data"), "findRecordVideoMetadata")
                                  : Value::object({});
        auto [formats, subtitles] = teamcoco_formats(ctx, metadata, *video_id);
        info.set("formats", arr_of(formats));
        info.set("subtitles", subtitles);
    }
    Value out = Value::object({});
    out.set("id", Value(*video_id));
    out.set("display_id", Value(display_id));
    out.set("_old_archive_ids", Value::array({Value("Teamcoco " + *video_id)}));
    merge_into(out, info);
    return out;
} IE_END

// ---- spwn.py + wrestleuniverse.py ----
// Deviation: login/refresh-token flow not ported; Firebase API keys not
// transcribed. Bearer token from ctx.params "spwn_token" /
// "wrestleuniverse_token"; device id from ctx.params
// "wrestleuniverse_device_id" or placeholder. CloudFront cookie values
// are required to exist (as upstream) but not stored. Encrypted-API
// RSA-OAEP decryption not ported: PPV and the VOD 400-retry path take
// the decrypted HLS URL from ctx.params "wrestleuniverse_hls_url".
std::string spwn_token(ExtractContext& ctx) {
    auto t = param_str(ctx, "spwn_token");
    if (!t) raise_login(ctx, "No refreshToken provided. Use --username refresh "
                             "--password <refreshToken> to provide account credentials");
    return *t;
}
Value spwn_call_api(ExtractContext& ctx, const std::string& path,
                    const std::string& item_id) {
    auto resp = json_dl(ctx,
        "https://firestore.googleapis.com/v1/projects/spwn-balus/databases/(default)/documents/" + path,
        item_id, false);
    if (!resp) return Value::object({});
    const Value* fields = jget(*resp, "fields");
    return fields && fields->is_object() ? *fields : Value::object({});
}
std::optional<std::string> firestore_str(const Value& fields, const std::string& key) {
    auto v = jpstr(fields, {key.c_str(), "stringValue"});
    if (v) return clean_html(*v);
    return std::nullopt;
}
std::vector<Value> spwn_formats(ExtractContext& ctx, const Value& content_data,
                                const std::string& video_id, bool crew) {
    std::string key = crew ? "streamingSource" : video_id;
    std::optional<std::string> content_type;
    Value playback_data;
    if (crew) {
        content_type = jstr(content_data, "type");
        playback_data = jval(content_data, "details");
    } else {
        playback_data = jval(content_data, "cookies");
    }
    std::map<std::string, std::string> cookies;
    std::optional<std::string> m3u8_url;
    if (!crew || content_type == std::optional<std::string>("streaming")) {
        Value def = jval(jval(playback_data, key), "default");
        Value cookie = jval(def, "cookie");
        if (cookie.is_object())
            for (auto& kv : cookie.as_object())
                if (kv.second.is_string()) cookies[kv.first] = kv.second.as_string();
        m3u8_url = url_or_none(jstr(def, "url").value_or(""));
        if (!m3u8_url) throw ExtractorError("m3u8 URL");
    } else if (content_type == std::optional<std::string>("video")) {
        if (const Value* signed_cookies = jget(playback_data, "signedCookies");
            signed_cookies && signed_cookies->is_array()) {
            for (auto& header : signed_cookies->as_array()) {
                if (!header.is_string()) continue;
                for (auto& part : split_str(header.as_string(), ';')) {
                    auto eq = part.find('=');
                    if (eq != std::string::npos)
                        cookies[trim(part.substr(0, eq))] = trim(part.substr(eq + 1));
                }
            }
        }
        m3u8_url = url_or_none(jstr(playback_data, "videoURL").value_or(""));
        if (!m3u8_url) throw ExtractorError("m3u8 URL");
    } else {
        throw ExtractorError("Unsupported content type: " + content_type.value_or("None"));
    }
    for (auto name : {"CloudFront-Key-Pair-Id", "CloudFront-Policy",
                      "CloudFront-Signature"}) {
        if (!cookies.count(name) || cookies[name].empty())
            throw ExtractorError(name);
    }
    return m3u8_fs(ctx, *m3u8_url, video_id, "mp4").first;
}
IE_CLASS(SPWNIE, "SPWN", R"(https?://spwn\.jp/events/(?P<id>[^/?#]+))") {
    std::string event_id = *match_id(url);
    Value body = Value::object({});
    body.set("eid", Value(event_id));
    auto content_data = json_dl(ctx,
        "https://us-central1-spwn-balus.cloudfunctions.net/getStreamingKeyV2/",
        event_id, true, body.dump(),
        {{"Authorization", "Bearer " + spwn_token(ctx)},
         {"Content-Type", "application/json"},
         {"Origin", "https://spwn.jp"}});
    if (!content_data) throw ExtractorError("Failed to download streaming key");
    const Value* is_error = jget(*content_data, "isError");
    if (is_error && is_error->truthy()) {
        auto msg = jstr(*content_data, "msg");
        if (msg) msg = clean_html(*msg);
        throw ExtractorError(msg && !msg->empty() ? *msg : "API returned an error response",
                             msg && !msg->empty());
    }
    Value event_data = spwn_call_api(ctx, "events/" + event_id, event_id);
    auto event_title = firestore_str(event_data, "title");
    std::optional<std::string> video_id;
    {
        QueryParams qs = parse_qs(url);
        const auto* v = qs.get("vid");
        if (v && !v->empty() && !v->back().empty()) video_id = v->back();
    }
    if (!video_id) {
        std::vector<Value> entries;
        if (const Value* vids = jget(*content_data, "videoIds");
            vids && vids->is_array()) {
            for (auto& vid : vids->as_array()) {
                auto vid_str = str_or_none(vid);
                if (!vid_str) continue;
                entries.push_back(url_result(update_url_query(
                    "https://spwn.jp/events/" + event_id + "/streaming",
                    {{"vid", {*vid_str}}})));
            }
        }
        return playlist_result(arr_of(entries), event_id, event_title);
    }
    Value video_data = spwn_call_api(ctx, "streaming/" + event_id + "/videos/" + *video_id,
                                     *video_id);
    Value out = Value::object({});
    out.set("id", Value(*video_id));
    auto title = firestore_str(video_data, "name");
    out.set("title", S(title && !title->empty() ? title : event_title));
    out.set("formats", arr_of(spwn_formats(ctx, *content_data, *video_id, false)));
    out.set("series", S(event_title));
    out.set("series_id", Value(event_id));
    auto firestore_list = [&](const std::string& key) {
        std::vector<Value> vals;
        if (const Value* arr = jpath(event_data, {key.c_str(), "arrayValue", "values"});
            arr && arr->is_array()) {
            for (auto& item : arr->as_array()) {
                auto v = jstr(item, "stringValue");
                if (v) if (auto c = clean_html(*v); c && !c->empty()) vals.push_back(Value(*c));
            }
        }
        return arr_of(vals);
    };
    out.set("categories", firestore_list("categories"));
    out.set("description", S(firestore_str(event_data, "description")));
    out.set("tags", firestore_list("twitterHashTag"));
    auto thumb = firestore_str(event_data, "defaultImg");
    out.set("thumbnail", thumb ? S(url_or_none(*thumb)) : Value());
    if (const Value* parts = jpath(event_data, {"parts", "arrayValue", "values"});
        parts && parts->is_array() && !parts->as_array().empty()) {
        Value fields = jval(jval(parts->as_array()[0], "mapValue"), "fields");
        auto open = jpstr(fields, {"openTime", "timestampValue"});
        auto start = jpstr(fields, {"startTime", "timestampValue"});
        out.set("release_timestamp", N(open ? parse_iso8601(*open) : std::nullopt));
        out.set("timestamp", N(start ? parse_iso8601(*start) : std::nullopt));
    }
    return out;
} IE_END
IE_CLASS(SPWNCrewIE, "SPWNCrew",
         R"(https?://(?:spwn\.jp/streams/(?P<id>\w+)\?(?:[^#]+&)?crewBrandSlug=(?P<brand_slug>\w+)|crew\.spwn\.jp/(?P<brand_slug_2>\w+)/contents/(?P<id_2>\w+)))") {
    auto [named, groups] = match_valid_url(url);
    std::string display_id = !named["id"].empty() ? named["id"] : named["id_2"];
    std::string brand_slug = !named["brand_slug"].empty() ? named["brand_slug"]
                                                          : named["brand_slug_2"];
    std::string plan_content_id = display_id;
    if (contains(url, "://spwn.jp/")) {
        QueryParams qs = parse_qs(url);
        const auto* v = qs.get("planContentId");
        if (!v || v->empty() || v->back().empty())
            throw ExtractorError("plan content ID");
        plan_content_id = v->back();
    }
    std::string webpage = *ctx.webpage("https://crew.spwn.jp/" + brand_slug, brand_slug);
    Value nextjs = search_nextjs_data(webpage, brand_slug, true, std::nullopt, ctx.warn);
    auto tenant_id = jpstr(nextjs, {"props", "pageProps", "brandMetadata", "tenantId"});
    if (!tenant_id) throw ExtractorError("tenant ID");
    Value body = Value::object({});
    body.set("planContentId", Value(plan_content_id));
    body.set("tenantId", Value(*tenant_id));
    auto content = json_dl(ctx,
        "https://prod-crew-api-vllpz7fe5q-an.a.run.app/public/fanclub/getPublicPlanContent",
        display_id, true, body.dump(),
        {{"Authorization", "Bearer " + spwn_token(ctx)},
         {"Content-Type", "application/json"},
         {"Origin", "https://spwn.jp"}});
    if (!content) throw ExtractorError("Failed to download plan content");
    const Value* ok = jget(*content, "ok");
    if (!ok || !ok->truthy()) {
        auto status = jstr(*content, "status");
        throw ExtractorError(status && !status->empty() ? *status
                                                        : "API returned an error response",
                             status && !status->empty());
    }
    Value content_data = jval(*content, "planContent");
    Value metadata = Value::object({});
    if (auto event_id = jpstr(content_data, {"details", "eventId"});
        event_id && !event_id->empty()) {
        Value event_data = spwn_call_api(ctx, "events/" + *event_id, *event_id);
        metadata.set("title", S(firestore_str(event_data, "title")));
        metadata.set("description", S(firestore_str(event_data, "description")));
        auto thumb = firestore_str(event_data, "defaultImg");
        metadata.set("thumbnail", thumb ? S(url_or_none(*thumb)) : Value());
        if (const Value* parts = jpath(event_data, {"parts", "arrayValue", "values"});
            parts && parts->is_array() && !parts->as_array().empty()) {
            Value fields = jval(jval(parts->as_array()[0], "mapValue"), "fields");
            auto open = jpstr(fields, {"openTime", "timestampValue"});
            auto start = jpstr(fields, {"startTime", "timestampValue"});
            metadata.set("release_timestamp", N(open ? parse_iso8601(*open) : std::nullopt));
            metadata.set("timestamp", N(start ? parse_iso8601(*start) : std::nullopt));
        }
        auto streaming_status = jpstr(content_data, {"details", "streamingStatus"});
        static const std::map<std::string, std::string> LIVE = {
            {"beforeLive", "is_upcoming"}, {"beforeVOD", "post_live"},
            {"ended", "was_live"}, {"live", "is_live"}, {"vod", "was_live"}};
        std::optional<std::string> live_status;
        if (streaming_status && LIVE.count(*streaming_status))
            live_status = LIVE.at(*streaming_status);
        metadata.set("live_status", S(live_status));
        if (live_status == std::optional<std::string>("is_upcoming")) {
            auto release_ts = int_or_none(jval(metadata, "release_timestamp"));
            if (release_ts && now_ts() < *release_ts) {
                raise_no_formats(ctx, "This livestream is scheduled to start at " +
                                 std::to_string(*release_ts), true);
                Value out = Value::object({});
                out.set("id", Value(plan_content_id));
                out.set("live_status", S(live_status));
                out.set("release_timestamp", N(release_ts));
                return out;
            }
        }
    }
    Value out = Value::object({});
    out.set("id", Value(plan_content_id));
    out.set("channel_id", Value(brand_slug));
    out.set("display_id", Value(display_id));
    out.set("formats", arr_of(spwn_formats(ctx, content_data, plan_content_id, true)));
    auto title = jstr(content_data, "planContentName");
    out.set("title", title ? S(clean_html(*title)) : Value());
    auto channel = jpstr(content_data, {"brand", "name"});
    out.set("channel", channel ? S(clean_html(*channel)) : Value());
    out.set("comment_count", N(int_or_none(jval(content_data, "countOfComments"))));
    out.set("like_count", N(int_or_none(jval(content_data, "countOfLoves"))));
    out.set("media_type", S(jstr(content_data, "type")));
    out.set("timestamp", N(int_or_none(jval(content_data, "publishedAt"), 1000)));
    auto thumb = jpstr(content_data, {"details", "videoThumbnail"});
    if (thumb) out.set("thumbnail", S(url_or_none(*thumb)));
    merge_into(out, metadata);
    return out;
} IE_END

std::string wrestle_device_id(ExtractContext& ctx) {
    return param_str(ctx, "wrestleuniverse_device_id")
        .value_or("00000000-0000-4000-8000-000000000000");
}
std::optional<Value> wrestle_call_api(ExtractContext& ctx, const std::string& api_path,
                                      const std::string& video_id,
                                      const std::string& param = "",
                                      bool auth = true,
                                      const std::optional<Value>& data = std::nullopt,
                                      const std::map<std::string, std::string>& query = {},
                                      bool fatal = true) {
    std::map<std::string, std::string> headers = {{"CA-CID", ""}};
    std::optional<std::string> body;
    if (data) {
        headers["Content-Type"] = "application/json;charset=utf-8";
        body = data->dump();
    }
    if (auth) {
        auto t = param_str(ctx, "wrestleuniverse_token");
        if (!t) raise_login(ctx);
        headers["Authorization"] = "Bearer " + *t;
    }
    return json_dl(ctx, "https://api.wrestle-universe.com/v1/" + api_path + "/" +
                            video_id + param,
                   video_id, fatal, body, headers, query);
}
Value wrestle_metadata(ExtractContext& ctx, const std::string& api_path,
                       const std::string& url, const std::string& video_id,
                       const std::string& lang, const std::string& props_key) {
    auto metadata = wrestle_call_api(ctx, api_path, video_id, "", false, std::nullopt,
                                     {{"al", lang.empty() ? "ja" : lang}}, false);
    if (metadata) return *metadata;
    std::string webpage = *ctx.webpage(url, video_id);
    Value nextjs = search_nextjs_data(webpage, video_id, false, std::nullopt, ctx.warn);
    const Value* meta = jpath(nextjs, {"props", "pageProps", props_key.c_str()});
    return meta && meta->is_object() ? *meta : Value::object({});
}
std::vector<Value> wrestle_formats(ExtractContext& ctx, const Value& data,
                                   const std::optional<std::string>& hls_url,
                                   const std::string& video_id) {
    if (!hls_url) {
        const Value* can_watch = jget(data, "canWatch");
        if (!can_watch || !can_watch->truthy())
            raise_no_formats(ctx, "This account does not have access to the requested content", true);
        else
            raise_no_formats(ctx, "No supported formats found", false);
        return {};
    }
    M3u8Opts o; o.ext = "mp4"; o.m3u8_id = "hls"; o.live = true;
    return extract_m3u8_formats(ctx.fetch, *hls_url, video_id, o, std::nullopt,
                                std::nullopt, {}, {}, ctx.warn);
}
Value wrestle_common_metadata(const Value& metadata, const std::string& ts_key) {
    Value out = Value::object({});
    out.set("title", S(str_or_none(jval(metadata, "displayName"))));
    out.set("description", S(str_or_none(jval(metadata, "description"))));
    out.set("channel", S(jpstr(metadata, {"labels", "group"})));
    out.set("location", S(jpstr(metadata, {"labels", "venue"})));
    out.set("timestamp", N(int_or_none(jval(metadata, ts_key))));
    return out;
}
IE_CLASS(WrestleUniverseVODIE, "wrestleuniverse:vod",
         R"(https?://(?:www\.)?wrestle-universe\.com/(?:(?P<lang>\w{2})/)?videos/(?P<id>\w+))") {
    auto [named, groups] = match_valid_url(url);
    std::string lang = named["lang"], video_id = named["id"];
    Value metadata = wrestle_metadata(ctx, "videoEpisodes", url, video_id, lang,
                                      "videoEpisodeFallbackData");
    Value body = Value::object({});
    body.set("deviceId", Value(wrestle_device_id(ctx)));
    auto video_data = wrestle_call_api(ctx, "videoEpisodes", video_id, ":watch", true,
                                       body, {}, false);
    std::optional<std::string> hls_url;
    if (video_data) hls_url = url_or_none(jpstr(*video_data, {"protocolHls", "url"}).value_or(""));
    if (!video_data) {
        // 400-retry encrypted path: deviation, see header comment.
        hls_url = param_str(ctx, "wrestleuniverse_hls_url");
        if (!hls_url)
            throw ExtractorError("Unable to extract HLS URL (encrypted response not decrypted)");
        video_data = Value::object({});
    }
    Value out = Value::object({});
    out.set("id", Value(video_id));
    out.set("formats", arr_of(wrestle_formats(ctx, *video_data, hls_url, video_id)));
    merge_into(out, wrestle_common_metadata(metadata, "watchStartTime"));
    auto thumb = jstr(metadata, "keyVisualUrl");
    out.set("thumbnail", thumb ? S(url_or_none(*thumb)) : Value());
    std::vector<Value> cast;
    if (const Value* casts = jget(metadata, "casts"); casts && casts->is_array())
        for (auto& c : casts->as_array())
            if (auto n = jstr(c, "displayName")) cast.push_back(Value(*n));
    out.set("cast", arr_of(cast));
    out.set("duration", N(int_or_none(jval(metadata, "duration"))));
    std::vector<Value> chapters;
    if (const Value* chs = jget(metadata, "videoChapters"); chs && chs->is_array()) {
        for (auto& c : chs->as_array()) {
            const Value* start = jget(c, "start");
            if (!start || !start->is_number()) continue;
            Value ch = Value::object({});
            ch.set("title", S(jstr(c, "displayName")));
            ch.set("start_time", N(int_or_none(*start)));
            ch.set("end_time", N(int_or_none(jval(c, "end"))));
            chapters.push_back(ch);
        }
    }
    out.set("chapters", arr_of(chapters));
    return out;
} IE_END
IE_CLASS(WrestleUniversePPVIE, "wrestleuniverse:ppv",
         R"(https?://(?:www\.)?wrestle-universe\.com/(?:(?P<lang>\w{2})/)?lives/(?P<id>\w+))") {
    auto [named, groups] = match_valid_url(url);
    std::string lang = named["lang"], video_id = named["id"];
    Value metadata = wrestle_metadata(ctx, "events", url, video_id, lang,
                                      "eventFallbackData");
    Value out = Value::object({});
    out.set("id", Value(video_id));
    merge_into(out, wrestle_common_metadata(metadata, "startTime"));
    std::vector<Value> thumbnails;
    for (auto key : {"keyVisualUrl", "alterKeyVisualUrl", "heroKeyVisualUrl"}) {
        auto thumb = jstr(metadata, key);
        if (thumb && url_or_none(*thumb)) {
            Value t = Value::object({});
            t.set("url", Value(*thumb));
            thumbnails.push_back(t);
        }
    }
    out.set("thumbnails", arr_of(thumbnails));
    auto timestamp = int_or_none(jval(out, "timestamp"));
    auto ended_time = int_or_none(jval(metadata, "endedTime"));
    if (timestamp && ended_time) out.set("duration", Value(*ended_time - *timestamp));
    // Encrypted :watchArchive: deviation, see header comment.
    auto hls_url = param_str(ctx, "wrestleuniverse_hls_url");
    std::vector<Value> formats;
    if (hls_url) {
        formats = wrestle_formats(ctx, Value::object({}), hls_url, video_id);
    } else {
        Value body = Value::object({});
        body.set("deviceId", Value(wrestle_device_id(ctx)));
        body.set("method", Value(1));
        auto video_data = wrestle_call_api(ctx, "events", video_id, ":watchArchive",
                                           true, body);
        std::optional<std::string> found;
        if (video_data) {
            if (const Value* urls = jpath(*video_data, {"hls", "urls"});
                urls && urls->is_array()) {
                for (auto& u : urls->as_array()) {
                    found = url_or_none(jstr(u, "url").value_or(""));
                    if (found) break;
                }
            }
            if (!found) found = url_or_none(jpstr(*video_data, {"hls", "url"}).value_or(""));
        }
        formats = wrestle_formats(ctx, video_data.value_or(Value::object({})), found,
                                  video_id);
    }
    for (auto& f : formats) {
        if (auto tbr = float_or_none(jval(f, "tbr")); tbr && *tbr != 0)
            f.set("tbr", Value((long long)(*tbr / 2.5)));
        auto f_url = jstr(f, "url").value_or("");
        std::string base = url_basename(f_url);
        std::string format_id = base.substr(0, base.find('.'));
        f.set("format_id", Value(format_id));
        auto manifest_url = jstr(f, "manifest_url").value_or("");
        std::string manifest_base = url_basename(manifest_url);
        std::string manifest_id = manifest_base.substr(0, manifest_base.find('.'));
        if (!starts(format_id, manifest_id)) f.set("preference", Value(-10));
    }
    out.set("formats", arr_of(formats));
    return out;
} IE_END

// ---- anvato.py ----
// Deviation: _ANVACK_TABLE/_MCP_TO_ACCESS_KEY_TABLE/_AUTH_KEY are
// credential-shaped hardcoded values and are NOT transcribed. Access key
// passes through unchanged, anvstk2 is 'default' (or smuggled token), and
// the AES key comes from ctx.params "anvato_auth_key_hex" (16 hex chars,
// 8 bytes, zero-padded to 16) or zeros; signed requests will therefore
// differ from upstream. Geo-bypass initialization not ported.

std::string md5_hex_str(const std::string& input) {
    unsigned char digest[EVP_MAX_MD_SIZE];
    unsigned int len = 0;
    EVP_Digest(input.data(), input.size(), digest, &len, EVP_md5(), nullptr);
    static const char* HEX = "0123456789abcdef";
    std::string out;
    for (unsigned int i = 0; i < len; i++) { out += HEX[digest[i] >> 4]; out += HEX[digest[i] & 15]; }
    return out;
}
std::string anvato_auth_secret(ExtractContext& ctx, const std::string& input_data) {
    std::string key_hex = param_str(ctx, "anvato_auth_key_hex").value_or("");
    List key(16, 0);
    for (size_t i = 0; i + 1 < key_hex.size() && i / 2 < 16; i += 2)
        key[i / 2] = std::stoi(key_hex.substr(i, 2), nullptr, 16);
    std::string plaintext = input_data.substr(0, 64);
    List data;
    for (unsigned char c : plaintext) data.push_back(c);
    while (data.size() % 16) data.push_back(0);
    List cipher = aes_ecb_encrypt(data, key);
    std::string bytes;
    for (int v : cipher) bytes += (char)v;
    return bytes;
}
IE_CLASS(AnvatoIE, "Anvato", R"(anvato:(?P<access_key_or_mcp>[^:]+):(?P<id>\d+))") {
    auto [clean_url, smuggled_opt] = unsmuggle_url(url);
    Value smuggled = smuggled_opt.value_or(Value::object({}));
    auto [named, groups] = match_valid_url(clean_url);
    std::string access_key = named["access_key_or_mcp"];
    std::string video_id = named["id"];
    std::string video_data_url = "https://tkx.mp.lura.live/rest/v2/mcp/video/" +
                                 video_id + "?anvack=" + access_key;
    long long server_time = now_ts();
    {
        auto st = json_dl(ctx, "https://tkx.mp.lura.live/rest/v2/server_time", video_id,
                          false, std::nullopt, {}, {{"anvack", access_key}});
        if (st) if (auto v = int_or_none(jval(*st, "server_time"))) server_time = *v;
    }
    std::string input_data = std::to_string(server_time) + "~" +
                             md5_hex_str(video_data_url) + "~" +
                             md5_hex_str(std::to_string(server_time));
    std::string auth_secret = anvato_auth_secret(ctx, input_data);
    static const char* B64 = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string auth_b64;
    for (size_t i = 0; i < auth_secret.size(); i += 3) {
        int n = std::min<size_t>(3, auth_secret.size() - i);
        unsigned v = 0;
        for (int j = 0; j < 3; j++) v = (v << 8) | (j < n ? (unsigned char)auth_secret[i + j] : 0);
        auth_b64 += B64[(v >> 18) & 63]; auth_b64 += B64[(v >> 12) & 63];
        auth_b64 += n > 1 ? B64[(v >> 6) & 63] : '=';
        auth_b64 += n > 2 ? B64[v & 63] : '=';
    }
    std::string anvrid = md5_hex_str(std::to_string(now_ts() * 1000)).substr(0, 30);
    Value api = Value::object({});
    api.set("anvrid", Value(anvrid));
    api.set("anvts", Value(server_time));
    if (auto token = jstr(smuggled, "token")) api.set("anvstk2", Value(*token));
    else api.set("anvstk2", Value("default"));
    Value body = Value::object({});
    body.set("api", api);
    auto video_data = json_dl(ctx, video_data_url, video_id, true, body.dump(),
                              {{"Content-Type", "application/json"}},
                              {{"X-Anvato-Adst-Auth", auth_b64}, {"rtyp", "fp"}});
    if (!video_data) throw ExtractorError("Failed to download anvato data");
    std::vector<Value> formats;
    Value subtitles = Value::object({});
    Value hls_subs = Value::object({}), vtt_subs = Value::object({});
    const Value* published = jget(*video_data, "published_urls");
    if (!published || !published->is_array()) throw ExtractorError("'published_urls'");
    for (auto& published_url : published->as_array()) {
        auto video_url = jstr(published_url, "embed_url");
        if (!video_url || video_url->empty()) continue;
        auto media_format = jstr(published_url, "format");
        auto ext = determine_ext(*video_url);
        if ((ext && *ext == "smil") || media_format == std::optional<std::string>("smil")) {
            auto fmts = ctx.smil_formats(*video_url, video_id);
            formats.insert(formats.end(), fmts.begin(), fmts.end());
            continue;
        }
        auto tbr = int_or_none(jval(published_url, "kbps"));
        Value a_format = Value::object({});
        a_format.set("url", Value(*video_url));
        std::string fid = lower_str(join_nonempty(
            {std::optional<std::string>("http"), jstr(published_url, "cdn_name")}));
        a_format.set("format_id", Value(fid));
        a_format.set("tbr", tbr && *tbr != 0 ? N(tbr) : Value());
        if (media_format == std::optional<std::string>("vtt")) {
            vtt_subs = m3u8_fs(ctx, *video_url, video_id, std::nullopt, "vtt", false).second;
            continue;
        } else if (media_format == std::optional<std::string>("m3u8") && tbr) {
            a_format.set("format_id", Value(join_nonempty(
                {std::optional<std::string>("hls"), std::to_string(*tbr)})));
            a_format.set("ext", Value("mp4"));
        } else if (media_format == std::optional<std::string>("m3u8-variant") ||
                   (ext && *ext == "m3u8")) {
            auto manifest_json = json_dl(ctx, *video_url, video_id, false);
            if (manifest_json) {
                auto master = jstr(*manifest_json, "master_m3u8");
                if (!master) continue;
                video_url = master;
            }
            auto [fmts, subs] = m3u8_fs(ctx, *video_url, video_id, "mp4", "hls", false);
            formats.insert(formats.end(), fmts.begin(), fmts.end());
            hls_subs = subs;
            continue;
        } else if ((ext && *ext == "mp3") ||
                   media_format == std::optional<std::string>("mp3")) {
            a_format.set("vcodec", Value("none"));
        } else {
            a_format.set("width", N(int_or_none(jval(published_url, "width"))));
            a_format.set("height", N(int_or_none(jval(published_url, "height"))));
        }
        formats.push_back(a_format);
    }
    if (const Value* captions = jget(*video_data, "captions");
        captions && captions->is_array()) {
        for (auto& caption : captions->as_array()) {
            auto cap_url = jstr(caption, "url");
            auto lang = jstr(caption, "language");
            if (!cap_url || !lang) continue;
            Value* arr = subtitles.find(*lang);
            if (!arr) { subtitles.set(*lang, Value::array({})); arr = subtitles.find(*lang); }
            Value s = Value::object({});
            s.set("url", Value(*cap_url));
            s.set("ext", jstr(caption, "format") == std::optional<std::string>("SMPTE-TT")
                             ? Value("tt") : Value());
            arr->as_array().push_back(s);
        }
    }
    subtitles = subs_merge(subtitles, hls_subs);
    subtitles = subs_merge(subtitles, vtt_subs);
    Value out = Value::object({});
    out.set("id", Value(video_id));
    out.set("formats", arr_of(formats));
    out.set("title", jval(*video_data, "def_title"));
    out.set("description", jval(*video_data, "def_description"));
    std::vector<Value> tags;
    for (auto& tag : split_str(jstr(*video_data, "def_tags").value_or(""), ','))
        tags.push_back(Value(tag));
    out.set("tags", arr_of(tags));
    out.set("categories", jval(*video_data, "categories"));
    auto thumb = jstr(*video_data, "src_image_url");
    if (!thumb) thumb = jstr(*video_data, "thumbnail");
    out.set("thumbnail", S(thumb));
    auto ts = int_or_none(jval(*video_data, "ts_published"));
    if (!ts) ts = int_or_none(jval(*video_data, "ts_added"));
    out.set("timestamp", N(ts));
    out.set("uploader", jval(*video_data, "mcp_id"));
    out.set("duration", N(int_or_none(jval(*video_data, "duration"))));
    out.set("subtitles", subtitles);
    return out;
} IE_END

// ---- common.py: UnsupportedURLIE ----
// Deviation: upstream _VALID_URL is '.*' with _ENABLED=False; registering
// '.*' here would shadow GenericIE (group117, registered later), so the
// pattern is empty (never suitable) and real_extract always raises
// UnsupportedError, matching upstream observable behavior.
struct UnsupportedURLIE : InfoExtractor {
    std::string ie_key() const override { return "UnsupportedURL"; }
    std::string valid_url() const override { return ""; }
    bool working() const override { return false; }
    Value real_extract(const std::string& url, ExtractContext&) override {
        throw UnsupportedError(url);
    }
};

// ---- daum.py: DaumListIE (base helper, no _VALID_URL) ----
// Deviation: registered with empty valid_url (never suitable); the
// _get_entries/_check_clip helpers are exposed for reuse. Existing
// DaumPlaylist/DaumUser extractors predate this and do not call it.
struct DaumListIE : InfoExtractor {
    std::string ie_key() const override { return "DaumList"; }
    std::string valid_url() const override { return ""; }
    Value real_extract(const std::string& url, ExtractContext&) override {
        throw UnsupportedError(url);
    }
};
}  // namespace
std::pair<std::optional<std::string>, std::vector<Value>> group115_daum_list_entries(
    ExtractContext& ctx, const std::string& list_id, const std::string& list_id_type) {
    std::optional<std::string> title;
    std::vector<Value> entries;
    for (int page = 1;; page++) {
        auto data = json_dl(ctx,
            "https://tv.kakao.com/api/v1/ft/cliplinks/" + list_id_type + "/" + list_id +
                "/clips?fullsection=true&page=" + std::to_string(page) + "&size=48",
            list_id);
        if (!data) break;
        if (!title) {
            title = jpstr(*data, {"playlist_bean", "title"});
            if (!title) title = jpstr(*data, {"potInfo", "name"});
        }
        const Value* clips = jget(*data, "clipList");
        if (!clips || !clips->is_array() || clips->as_array().empty()) break;
        for (auto& clip : clips->as_array()) {
            auto clip_id = jstr_or_num(clip, "clipLinkId");
            if (!clip_id) clip_id = jstr_or_num(clip, "id");
            if (!clip_id) continue;
            entries.push_back(url_result("https://tv.kakao.com/v/" + *clip_id, "DaumClip",
                                         clip_id, jstr(clip, "title")));
        }
        if (clips->as_array().size() < 48) break;
    }
    return {title, entries};
}

void register_final115_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out) {
    out.push_back(std::make_shared<RTVCPlayEmbedIE>());
    out.push_back(std::make_shared<RTVCPlayIE>());
    out.push_back(std::make_shared<RTVCKalturaIE>());
    out.push_back(std::make_shared<ParliamentLiveUKIE>());
    out.push_back(std::make_shared<RTBFIE>());
    out.push_back(std::make_shared<RoosterTeethIE>());
    out.push_back(std::make_shared<RoosterTeethSeriesIE>());
    out.push_back(std::make_shared<SPWNIE>());
    out.push_back(std::make_shared<SPWNCrewIE>());
    out.push_back(std::make_shared<TeachableIE>());
    out.push_back(std::make_shared<TeachableCourseIE>());
    out.push_back(std::make_shared<TeamcocoIE>());
    out.push_back(std::make_shared<ConanClassicIE>());
    out.push_back(std::make_shared<WrestleUniverseVODIE>());
    out.push_back(std::make_shared<WrestleUniversePPVIE>());
    out.push_back(std::make_shared<AnvatoIE>());
    out.push_back(std::make_shared<UnsupportedURLIE>());
    out.push_back(std::make_shared<DaumListIE>());
}
}  // namespace ytdlp
