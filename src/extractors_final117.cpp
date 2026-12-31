// Site extractors, group 117: lecturio/generic/kaltura/odnoklassniki/reddit/rtp/slideslive/stageplus/thechosen/tumblr/go/goplay/youtube-playlist (15 classes).
// Deviations: login/cookie/impersonation not ported; hardcoded credential-shaped
// values are not transcribed (ctx.params where needed); HTTP-status/header
// branches collapse to generic fetch failures; lazy lists materialized.
// GenericIE/YoutubePlaylistIE are partial: see their sections.
#include "extractors_final117.hpp"
#include "extractors_final91.hpp"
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
std::pair<std::vector<Value>,Value> mpd_fs(ExtractContext& ctx,const std::string& url,const std::optional<std::string>& id,const std::optional<std::string>& mpd_id=std::nullopt,bool fatal=true,const std::map<std::string,std::string>& headers={}){ ManifestOpts o; o.mpd_id=mpd_id; o.fatal=fatal; o.headers=headers; ManifestDeps d = ctx.manifest_deps(); return extract_mpd_formats_and_subtitles(ctx.fetch,url,id,d,o); }
Value subs_merge(Value target,const Value& add){ return merge_subtitles({add},target); }
std::string lower_str(std::string s){ for(auto&c:s)c=std::tolower((unsigned char)c); return s; }
long long now_ts(){ return (long long)std::time(nullptr); }
#define IE_CLASS(Name,Key,Valid) struct Name : InfoExtractor { std::string ie_key() const override { return Key; } std::string valid_url() const override { return Valid; } Value real_extract(const std::string& url, ExtractContext& ctx) override
#define IE_CLASS_W(Name,Key,Valid,Work) struct Name : InfoExtractor { std::string ie_key() const override { return Key; } std::string valid_url() const override { return Valid; } bool working() const override { return Work; } Value real_extract(const std::string& url, ExtractContext& ctx) override
#define IE_END };

// ---- lecturio.py (login not ported) ----
IE_CLASS(LecturioIE, "Lecturio",
         R"(https://(?:app\.lecturio\.com/(?:[^/?#]+/(?P<nt>[^/?#&]+)\.lecture|(?:#/)?lecture/c/\d+/(?P<id>\d+))|(?:www\.)?lecturio\.de/(?:[^/?#]+/)+(?P<nt_de>[^/?#&]+)\.vortrag))") {
    auto [named, groups] = match_valid_url(url);
    std::string nt = !named["nt"].empty() ? named["nt"] : named["nt_de"];
    std::string lecture_id = named["id"];
    std::string display_id = !nt.empty() ? nt : lecture_id;
    std::string api_path = !lecture_id.empty() ? "lectures/" + lecture_id
                                               : "lecture/" + nt + ".json";
    auto video = json_dl(ctx, "https://app.lecturio.com/api/en/latest/html5/" + api_path,
                         display_id);
    if (!video) throw ExtractorError("Failed to download lecture");
    auto title_raw = jstr(*video, "title");
    if (!title_raw) throw ExtractorError("'title'");
    std::string title = trim(*title_raw);
    if (lecture_id.empty()) {
        auto pid = jstr(*video, "productId");
        if (!pid) pid = jstr(*video, "uid");
        if (pid) {
            auto spid = split_str(*pid, '_');
            if (spid.size() == 2) lecture_id = spid[1];
        }
    }
    std::vector<Value> formats;
    const Value* media = jpath(*video, {"content", "media"});
    if (!media || !media->is_array()) throw ExtractorError("'media'");
    for (auto& format_ : media->as_array()) {
        if (!format_.is_object()) continue;
        auto file_ = jstr(format_, "file");
        if (!file_ || file_->empty()) continue;
        if (determine_ext(*file_) == std::optional<std::string>("smil")) continue;
        auto file_url = url_or_none(*file_);
        if (!file_url) continue;
        auto label = str_or_none(jval(format_, "label"));
        Value f = Value::object({});
        f.set("url", Value(*file_url));
        f.set("format_id", S(label));
        f.set("filesize", N(int_or_none(jval(format_, "fileSize"), 1, 1000)));
        if (label) {
            auto ms = findall_regex(R"(^(\d+)p\s*\(([^)]+)\))", *label);
            if (!ms.empty()) {
                f.set("format_id", Value(ms[0][2]));
                f.set("height", N(int_or_none(Value(ms[0][1]))));
            }
        }
        formats.push_back(f);
    }
    static const std::map<std::string, std::string> CC_LANGS = {
        {"Arabic", "ar"}, {"Bulgarian", "bg"}, {"German", "de"}, {"English", "en"},
        {"Spanish", "es"}, {"Persian", "fa"}, {"French", "fr"}, {"Japanese", "ja"},
        {"Polish", "pl"}, {"Pashto", "ps"}, {"Russian", "ru"}};
    Value subtitles = Value::object({}), automatic_captions = Value::object({});
    if (const Value* captions = jget(*video, "captions");
        captions && captions->is_array()) {
        for (auto& cc : captions->as_array()) {
            auto cc_url = jstr(cc, "url");
            if (!cc_url || cc_url->empty()) continue;
            auto cc_label = jstr(cc, "translatedCode");
            auto lang = jstr(cc, "languageCode");
            if (!lang) {
                lang = rx_opt(ctx, {R"(/([a-z]{2})_)"}, *cc_url, "lang");
                if (!lang) {
                    if (cc_label && !cc_label->empty())
                        lang = split_str(*cc_label, ' ')[0];
                    else lang = "en";
                }
            }
            auto original_lang = rx_opt(ctx, {R"(/[a-z]{2}_([a-z]{2})_)"}, *cc_url,
                                        "original lang");
            bool is_auto = (cc_label && contains(*cc_label, "auto-translated")) ||
                           original_lang.has_value();
            Value& dict = is_auto ? automatic_captions : subtitles;
            std::string key = CC_LANGS.count(*lang) ? CC_LANGS.at(*lang) : *lang;
            Value* arr = dict.find(key);
            if (!arr) { dict.set(key, Value::array({})); arr = dict.find(key); }
            arr->as_array().push_back(Value::object({{"url", Value(*cc_url)}}));
        }
    }
    Value out = Value::object({});
    out.set("id", Value(!lecture_id.empty() ? lecture_id : nt));
    out.set("title", Value(title));
    out.set("formats", arr_of(formats));
    out.set("subtitles", subtitles);
    out.set("automatic_captions", automatic_captions);
    return out;
} IE_END
IE_CLASS(LecturioCourseIE, "LecturioCourse",
         R"(https?://app\.lecturio\.com/(?:[^/]+/(?P<nt>[^/?#&]+)\.course|(?:#/)?course/c/(?P<id>\d+)))") {
    auto [named, groups] = match_valid_url(url);
    std::string nt = named["nt"], course_id = named["id"];
    std::string display_id = !nt.empty() ? nt : course_id;
    std::string api_path = !course_id.empty() ? "courses/" + course_id
                                              : "course/content/" + nt + ".json";
    auto course = json_dl(ctx, "https://app.lecturio.com/api/en/latest/html5/" + api_path,
                          display_id);
    if (!course) throw ExtractorError("Failed to download course");
    std::vector<Value> entries;
    if (const Value* lectures = jget(*course, "lectures");
        lectures && lectures->is_array()) {
        for (auto& lecture : lectures->as_array()) {
            auto lecture_id = str_or_none(jval(lecture, "id"));
            auto lecture_url = jstr(lecture, "url");
            std::string entry_url;
            if (lecture_url && !lecture_url->empty())
                entry_url = urljoin(url, *lecture_url).value_or(*lecture_url);
            else
                entry_url = "https://app.lecturio.com/#/lecture/c/" + course_id + "/" +
                            lecture_id.value_or("");
            entries.push_back(url_result(entry_url, "Lecturio", lecture_id));
        }
    }
    auto desc = jstr(*course, "description");
    return playlist_result(arr_of(entries), display_id, jstr(*course, "title"),
                           desc ? clean_html(*desc) : std::nullopt);
} IE_END
IE_CLASS(LecturioDeCourseIE, "LecturioDeCourse",
         R"(https?://(?:www\.)?lecturio\.de/[^/]+/(?P<id>[^/?#&]+)\.kurs)") {
    std::string display_id = *match_id(url);
    std::string webpage = *ctx.webpage(url, display_id);
    std::vector<Value> entries;
    for (auto& m : findall_regex(
             R"RE((?s)<td[^>]+\bdata-lecture-id=["'](\d+).+?\bhref=["']([^"']+\.vortrag)["'][^>]*>)RE",
             webpage)) {
        auto lecture_url = urljoin(url, m[2]);
        entries.push_back(url_result(lecture_url.value_or(m[2]), "Lecturio", m[1]));
    }
    auto title = rx_opt(ctx, {R"(<h1[^>]*>([^<]+))"}, webpage, "title");
    return playlist_result(arr_of(entries), display_id, title);
} IE_END

// ---- thechosen.py: TheChosenGroupIE (FrontroGroupBaseIE folded) ----
// Deviation: cookie auth header not ported; token from ctx.params
// "thechosen_access_token" when present.
IE_CLASS_W(TheChosenGroupIE, "TheChosenGroup",
           R"(https?://(?:www\.)?watch\.thechosen\.tv/group/(?P<id>[0-9]+))", false) {
    std::string group_id = *match_id(url);
    Value body = Value::object({});
    body.set("operationName", Value("PaginatedStaticPageContainer"));
    Value vars = Value::object({});
    vars.set("channelID", Value("12884901895"));
    vars.set("first", Value(500));
    vars.set("pageContainerID", Value(group_id));
    body.set("variables", vars);
    body.set("query", Value(
        "query PaginatedStaticPageContainer($channelID: ID!, $pageContainerID: ID!) {\n"
        "                              pageContainer(ChannelID: $channelID, PageContainerID: $pageContainerID) {\n"
        "                                ... on StaticPageContainer { id title updatedAt createdAt itemRefs {edges {node {\n"
        "                                        id contentItem { ... on ItemVideo { videoItem: item {\n"
        "                                            id\n"
        "                                        }}}\n"
        "                                    }}}\n"
        "                                }\n"
        "                              }\n"
        "                            }"));
    std::map<std::string, std::string> headers = {{"content-type", "application/json"}};
    if (auto tok = param_str(ctx, "thechosen_access_token"))
        headers["authorization"] = "Bearer " + *tok;
    auto resp = json_dl(ctx, "https://api.frontrow.cc/query", group_id, true, body.dump(),
                        headers);
    const Value* metadata = resp ? jpath(*resp, {"data", "pageContainer"}) : nullptr;
    if (!metadata) throw ExtractorError("'pageContainer'");
    std::vector<Value> entries;
    if (const Value* edges = jpath(*metadata, {"itemRefs", "edges"});
        edges && edges->is_array()) {
        for (auto& edge : edges->as_array()) {
            auto video_id = jpstr(edge, {"node", "contentItem", "videoItem", "id"});
            if (!video_id) {
                const Value* v = jpath(edge, {"node", "contentItem", "videoItem", "id"});
                if (v) video_id = str_or_none(*v);
            }
            if (!video_id) continue;
            entries.push_back(url_result("https://watch.thechosen.tv/watch/" + *video_id,
                                         "TheChosen", video_id));
        }
    }
    Value extra = Value::object({});
    extra.set("title", S(str_or_none(jval(*metadata, "title"))));
    extra.set("timestamp", N(jstr(*metadata, "createdAt")
                                 ? parse_iso8601(*jstr(*metadata, "createdAt"))
                                 : std::nullopt));
    extra.set("modified_timestamp", N(jstr(*metadata, "updatedAt")
                                          ? parse_iso8601(*jstr(*metadata, "updatedAt"))
                                          : std::nullopt));
    return playlist_result(arr_of(entries), group_id, jstr(extra, "title"),
                           std::nullopt, false, extra);
} IE_END

// ---- reddit.py ----
// Deviation: login/cookie/impersonation session setup not ported (note
// upstream's `if not self._is_logged_in` checks the method object, so the
// old-reddit session request never runs anyway).
std::string truncate72(const std::string& s) {
    if (s.size() <= 72) return s;
    return s.substr(0, 69) + "...";
}
IE_CLASS(RedditIE, "Reddit",
         R"(https?://(?:\w+\.)?reddit(?:media)?\.com/(?P<slug>(?:(?:r|user)/[^/]+/)?comments/(?P<id>[^/?#&]+)))") {
    auto [named, groups] = match_valid_url(url);
    std::string slug = named["slug"], video_id = named["id"];
    auto data_resp = json_dl(ctx, "https://www.reddit.com/" + slug + "/.json", video_id, false);
    if (!data_resp)
        raise_login(ctx, "Account authentication is required");
    if (int_or_none(jval(*data_resp, "error")) == std::optional<long long>(403)) {
        auto reason = jstr(*data_resp, "reason");
        if (reason == std::optional<std::string>("quarantined"))
            raise_login(ctx, "Quarantined subreddit; an account that has opted in is required");
        if (reason == std::optional<std::string>("private"))
            raise_login(ctx, "Private subreddit; an account that has been approved is required");
        throw ExtractorError("HTTP Error 403 Forbidden; reason given: " +
                             reason.value_or("None"));
    }
    const Value* data_p = nullptr;
    if (data_resp->is_array() && !data_resp->as_array().empty()) {
        const Value* children = jpath(data_resp->as_array()[0], {"data", "children"});
        if (children && children->is_array() && !children->as_array().empty())
            data_p = jget(children->as_array()[0], "data");
    }
    if (!data_p) throw ExtractorError("Unable to extract post data");
    Value data = *data_p;
    auto video_url = jstr(data, "url");
    if (!video_url) throw ExtractorError("'url'");
    std::vector<Value> thumbnails;
    auto add_thumbnail = [&](const Value& src) {
        if (!src.is_object()) return;
        auto thumb_url = url_or_none(jstr(src, "url").value_or(""));
        if (!thumb_url) return;
        Value t = Value::object({});
        t.set("url", Value(unescape_html(*thumb_url)));
        t.set("width", N(int_or_none(jval(src, "width"))));
        t.set("height", N(int_or_none(jval(src, "height"))));
        Value hh = Value::object({});
        hh.set("Accept", Value("*/*"));
        t.set("http_headers", hh);
        thumbnails.push_back(t);
    };
    if (const Value* images = jpath(data, {"preview", "images"});
        images && images->is_array()) {
        for (auto& image : images->as_array()) {
            if (!image.is_object()) continue;
            add_thumbnail(jval(image, "source"));
            if (const Value* res = jget(image, "resolutions"); res && res->is_array())
                for (auto& r : res->as_array()) add_thumbnail(r);
        }
    }
    Value info = Value::object({});
    info.set("thumbnails", arr_of(thumbnails));
    const Value* over18 = jget(data, "over_18");
    info.set("age_limit", over18 && over18->is_bool()
                              ? Value(over18->as_bool() ? 18 : 0) : Value());
    auto title = str_or_none(jval(data, "title"));
    info.set("title", title ? Value(truncate72(*title)) : Value());
    info.set("alt_title", S(title));
    auto desc = str_or_none(jval(data, "selftext"));
    if (desc && !desc->empty()) info.set("description", Value(*desc));
    info.set("timestamp", N(int_or_none(jval(data, "created_utc"))));
    info.set("uploader", S(str_or_none(jval(data, "author"))));
    info.set("channel_id", S(str_or_none(jval(data, "subreddit"))));
    info.set("like_count", N(int_or_none(jval(data, "ups"))));
    info.set("dislike_count", N(int_or_none(jval(data, "downs"))));
    info.set("comment_count", N(int_or_none(jval(data, "num_comments"))));
    auto host_of = [](const std::string& u) {
        auto ms = findall_regex(R"(^https?://([^/?#]+))", u);
        return ms.empty() ? std::string() : ms[0][1];
    };
    std::string netloc = host_of(*video_url);
    if (contains(netloc, "reddit.com") && contains(*video_url, "/" + video_id + "/")) {
        std::vector<Value> entries;
        if (const Value* mm = jget(data, "media_metadata"); mm && mm->is_object()) {
            for (auto& kv : mm->as_object()) {
                const Value& media = kv.second;
                if (!media.is_object()) continue;
                auto media_id = jstr_or_num(media, "id");
                if (!media_id || jstr(media, "e") != std::optional<std::string>("RedditVideo"))
                    continue;
                std::vector<Value> formats;
                if (auto hls = jstr(media, "hlsUrl"); hls && !hls->empty()) {
                    M3u8Opts o; o.ext = "mp4"; o.m3u8_id = "hls"; o.fatal = false;
                    auto fmts = extract_m3u8_formats(ctx.fetch, unescape_html(*hls),
                                                     video_id, o, std::nullopt,
                                                     std::nullopt, {}, {}, ctx.warn);
                    formats.insert(formats.end(), fmts.begin(), fmts.end());
                }
                if (auto dash = jstr(media, "dashUrl"); dash && !dash->empty()) {
                    auto fmts = mpd_fs(ctx, unescape_html(*dash), video_id, "dash", false).first;
                    formats.insert(formats.end(), fmts.begin(), fmts.end());
                }
                if (!formats.empty()) {
                    Value entry = Value::object({});
                    entry.set("id", Value(*media_id));
                    entry.set("display_id", Value(video_id));
                    entry.set("formats", arr_of(formats));
                    merge_into(entry, info);
                    entries.push_back(entry);
                }
            }
        }
        if (!entries.empty())
            return playlist_result(arr_of(entries), video_id,
                                   jstr(info, "title"), std::nullopt, false, info);
        raise_no_formats(ctx, "No media found", true);
        Value out = info;
        out.set("id", Value(video_id));
        return out;
    }
    const Value* reddit_video = nullptr;
    {
        const Value* rv = jpath(data, {"secure_media", "media", "reddit_video"});
        if (!rv || !rv->truthy()) {
            if (const Value* cross = jget(data, "crosspost_parent_list");
                cross && cross->is_array()) {
                for (auto& parent : cross->as_array()) {
                    rv = jpath(parent, {"secure_media", "media", "reddit_video"});
                    if (rv && rv->truthy()) break;
                    rv = nullptr;
                }
            }
        }
        reddit_video = rv;
    }
    if (reddit_video && reddit_video->truthy()) {
        auto dash_url = jstr(*reddit_video, "dash_url");
        auto hls_url = jstr(*reddit_video, "hls_url");
        auto fallback_url = jstr(*reddit_video, "fallback_url");
        if (!fallback_url) throw ExtractorError("'fallback_url'");
        std::string display_id = video_id;
        video_id = rx_opt(ctx, {R"(https?://v\.redd\.it/([^/?#&]+))"}, *fallback_url,
                          "video_id").value_or(display_id);
        std::string dash_playlist_url = dash_url && !dash_url->empty()
            ? unescape_html(*dash_url)
            : "https://v.redd.it/" + video_id + "/DASHPlaylist.mpd";
        std::string hls_playlist_url = hls_url && !hls_url->empty()
            ? unescape_html(*hls_url)
            : "https://v.redd.it/" + video_id + "/HLSPlaylist.m3u8";
        {
            QueryParams qs = parse_qs(hls_playlist_url);
            const auto* f = qs.get("f");
            std::string fval = f && !f->empty() && !(*f)[0].empty()
                ? (*f)[0] + ",subsAll" : "hd,subsAll";
            hls_playlist_url = update_url_query(hls_playlist_url, {{"f", {fval}}});
        }
        std::vector<Value> formats;
        Value fb = Value::object({});
        fb.set("url", Value(unescape_html(*fallback_url)));
        fb.set("height", N(int_or_none(jval(*reddit_video, "height"))));
        fb.set("width", N(int_or_none(jval(*reddit_video, "width"))));
        fb.set("tbr", N(int_or_none(jval(*reddit_video, "bitrate_kbps"))));
        fb.set("acodec", Value("none"));
        fb.set("vcodec", Value("h264"));
        fb.set("ext", Value("mp4"));
        fb.set("format_id", Value("fallback"));
        fb.set("format_note", Value("DASH video, mp4_dash"));
        formats.push_back(fb);
        auto [hls_fmts, subtitles] = m3u8_fs(ctx, hls_playlist_url, display_id, "mp4",
                                             "hls", false);
        formats.insert(formats.end(), hls_fmts.begin(), hls_fmts.end());
        auto [dash_fmts, dash_subs] = mpd_fs(ctx, dash_playlist_url, display_id, "dash", false);
        formats.insert(formats.end(), dash_fmts.begin(), dash_fmts.end());
        subtitles = subs_merge(subtitles, dash_subs);
        if (!subtitles.truthy()) {
            std::string caption_url = "https://v.redd.it/" + video_id + "/wh_ben_en.vtt";
            if (is_valid_url(ctx.fetch, caption_url, video_id, "subtitles", {}, ctx.screen)) {
                subtitles = Value::object({});
                subtitles.set("en", Value::array(
                    {Value::object({{"url", Value(caption_url)}})}));
            }
        }
        Value out = info;
        out.set("id", Value(video_id));
        out.set("display_id", Value(display_id));
        out.set("formats", arr_of(formats));
        out.set("subtitles", subtitles);
        out.set("duration", N(int_or_none(jval(*reddit_video, "duration"))));
        return out;
    }
    if (netloc == "v.redd.it") {
        raise_no_formats(ctx, "This video is processing", true);
        Value out = info;
        auto parts = split_str(*video_url, '/');
        out.set("id", Value(parts.size() > 3 ? parts[3] : video_id));
        out.set("display_id", Value(video_id));
        return out;
    }
    Value out = info;
    out.set("display_id", Value(video_id));
    out.set("_type", Value("url_transparent"));
    out.set("url", Value(*video_url));
    return out;
} IE_END

// ---- odnoklassniki.py (cookie clearing not ported) ----
IE_CLASS(OdnoklassnikiIE, "Odnoklassniki",
         R"(https?://(?:www\.)?(?:odnoklassniki|ok)\.ru/(?:video(?P<embed>embed)?/|web-api/video/moviePlayer/|live/|dk\?.*?st\.mvId=)(?P<id>[\d-]+))") {
    std::optional<long long> start_time;
    {
        QueryParams qs = parse_qs(url);
        const auto* v = qs.get("fromTime");
        if (v && !v->empty()) start_time = int_or_none(Value((*v)[0]));
    }
    auto [clean_url, smuggled_opt] = unsmuggle_url(url);
    Value smuggled = smuggled_opt.value_or(Value::object({}));
    auto [named, groups] = match_valid_url(clean_url);
    std::string video_id = named["id"];
    bool is_embed = !named["embed"].empty();
    std::string mode = is_embed ? "videoembed" : "video";
    std::map<std::string, std::string> headers;
    if (auto ref = jstr(smuggled, "referrer")) headers["Referer"] = *ref;
    std::string webpage = *page_dl(ctx, "https://ok.ru/" + mode + "/" + video_id, video_id,
                                   true, std::nullopt, headers);
    std::optional<std::string> error;
    {
        auto ms = findall_regex(
            R"RE((?s)class=["'][^"']*vp_video_stub_txt[^"']*["'][^>]*>(.+?)<)RE",
            webpage);
        if (!ms.empty()) error = clean_html(ms[0][1]);
        if (error) error = trim(*error);
        if (error && error->empty()) error = std::nullopt;
    }
    if (error == std::optional<std::string>(
            "The author of this video has not been found or is blocked") &&
        !jstr(smuggled, "referrer") && mode == "videoembed") {
        Value sm = Value::object({});
        sm.set("referrer", Value("https://boosty.to"));
        return url_result(smuggle_url(clean_url, sm), "Odnoklassniki");
    }
    if (error) throw ExtractorError(*error, true);
    if (contains(webpage, ">Access to this video is restricted</div>")) raise_login(ctx);
    auto player_json = rx_group(ctx,
        {"data-options=([\"'])(?P<player>\\{.+?" + video_id + ".+?\\})\\1"},
        webpage, "player", "player");
    if (!player_json) throw ExtractorError("Unable to extract player");
    auto player_opt = parse_json_ie(unescape_html(*player_json), video_id, nullptr, true,
                                    "", false, ctx.warn);
    if (!player_opt) throw ExtractorError("Unable to parse player");
    Value player = *player_opt;
    const Value* external = jget(player, "isExternalPlayer");
    if (external && external->truthy()) {
        if (auto u = jstr(player, "url"); u && !u->empty()) return url_result(*u);
    }
    Value flashvars = jval(player, "flashvars");
    Value metadata = jval(flashvars, "metadata");
    if (!metadata.truthy()) {
        std::vector<std::pair<std::string, std::vector<std::string>>> form;
        if (auto loc = jstr(flashvars, "location")) form.push_back({"st.location", {*loc}});
        auto metadata_url = jstr(flashvars, "metadataUrl");
        if (!metadata_url) throw ExtractorError("'metadataUrl'");
        std::string decoded = *metadata_url;
        for (size_t i = 0; i + 2 < decoded.size();) {
            if (decoded[i] == '%') {
                decoded.replace(i, 3, 1, (char)std::stoi(decoded.substr(i + 1, 2), nullptr, 16));
            } else i++;
        }
        auto m = json_dl(ctx, decoded, video_id, true, url_encode(form),
                         {{"Content-Type", "application/x-www-form-urlencoded"}});
        if (!m) throw ExtractorError("Failed to download metadata");
        metadata = *m;
    }
    const Value* movie_p = jget(metadata, "movie");
    if (!movie_p) throw ExtractorError("'movie'");
    Value movie = *movie_p;
    auto provider = jstr(metadata, "provider");
    std::optional<std::string> title;
    if (provider == std::optional<std::string>("UPLOADED_ODKL")) {
        title = jstr(movie, "title");
        if (!title) throw ExtractorError("'title'");
    } else title = jstr(movie, "title");
    Value author = jval(metadata, "author");
    auto upload_date_meta = html_search_meta({"ya:ovs:upload_date"}, webpage,
                                             "upload date", nf_opts(ctx));
    auto adult = html_search_meta({"ya:ovs:adult"}, webpage, "age limit", nf_opts(ctx));
    Value subtitles = Value::object({});
    if (const Value* tracks = jget(movie, "subtitleTracks");
        tracks && tracks->is_array()) {
        for (auto& sub : tracks->as_array()) {
            if (!sub.is_object()) continue;
            auto sub_url = jstr(sub, "url");
            if (!sub_url || sub_url->empty()) continue;
            std::string lang = jstr(sub, "language").value_or("en");
            Value* arr = subtitles.find(lang);
            if (!arr) { subtitles.set(lang, Value::array({})); arr = subtitles.find(lang); }
            Value s = Value::object({});
            s.set("url", Value(*sub_url));
            s.set("ext", Value("vtt"));
            arr->as_array().push_back(s);
        }
    }
    Value info = Value::object({});
    info.set("id", Value(video_id));
    info.set("title", S(title));
    info.set("thumbnail", jval(movie, "poster"));
    info.set("duration", N(int_or_none(jval(movie, "duration"))));
    info.set("upload_date", S(upload_date_meta ? unified_strdate(*upload_date_meta)
                                               : std::nullopt));
    info.set("uploader", jval(author, "name"));
    info.set("uploader_id", jval(author, "id"));
    info.set("like_count", N(int_or_none(jval(metadata, "likeCount"))));
    info.set("age_limit", adult ? Value(*adult == "true" ? 18 : 0) : Value());
    info.set("start_time", N(start_time));
    info.set("subtitles", subtitles);
    if (provider == std::optional<std::string>("USER_YOUTUBE")) {
        info.set("_type", Value("url_transparent"));
        auto cid = jstr(movie, "contentId");
        if (!cid) throw ExtractorError("'contentId'");
        info.set("url", Value(*cid));
        return info;
    }
    if (!title || title->empty()) throw ExtractorError("Unable to extract title");
    const std::vector<std::string> quality_ids = {"4", "0", "1", "2", "3", "5", "6", "7"};
    std::vector<Value> formats;
    if (const Value* videos = jget(metadata, "videos"); videos && videos->is_array()) {
        for (auto& f : videos->as_array()) {
            auto fu = jstr(f, "url");
            if (!fu || !url_or_none(*fu)) continue;
            Value fmt = Value::object({});
            fmt.set("url", Value(*fu));
            fmt.set("ext", Value("mp4"));
            fmt.set("format_id", jval(f, "name"));
            formats.push_back(fmt);
        }
    }
    auto m3u8_url = jstr(metadata, "hlsManifestUrl");
    if (!m3u8_url) m3u8_url = jstr(metadata, "ondemandHls");
    if (m3u8_url && !m3u8_url->empty()) {
        M3u8Opts o; o.ext = "mp4"; o.entry_protocol = "m3u8_native"; o.m3u8_id = "hls";
        o.fatal = false;
        auto fmts = extract_m3u8_formats(ctx.fetch, *m3u8_url, video_id, o, std::nullopt,
                                         std::nullopt, {}, {}, ctx.warn);
        formats.insert(formats.end(), fmts.begin(), fmts.end());
    }
    for (auto [mpd_id, mpd_key] : {std::pair<const char*, const char*>{"dash", "ondemandDash"},
                                   {"webm", "metadataWebmUrl"}}) {
        auto mpd_url = jstr(metadata, mpd_key);
        if (mpd_url && !mpd_url->empty()) {
            auto fmts = mpd_fs(ctx, *mpd_url, video_id, mpd_id, false).first;
            formats.insert(formats.end(), fmts.begin(), fmts.end());
        }
    }
    if (auto dash_manifest = jstr(metadata, "metadataEmbedded");
        dash_manifest && !dash_manifest->empty()) {
        if (auto doc = parse_xml(*dash_manifest)) {
            ManifestOpts o;
            ManifestDeps deps = ctx.manifest_deps();
            auto fmts = parse_mpd_formats(*doc, "mpd", "", "", deps, o);
            formats.insert(formats.end(), fmts.begin(), fmts.end());
        }
    }
    for (auto& fmt : formats) {
        auto fu = jstr(fmt, "url");
        if (!fu) continue;
        auto fmt_type = rx_opt(ctx, {R"(\btype[/=](\d))"}, *fu, "format type");
        if (fmt_type) {
            fmt.set("quality", Value(qualities_quality(quality_ids, *fmt_type)));
        }
    }
    if (auto live_m3u8 = jstr(metadata, "hlsMasterPlaylistUrl");
        live_m3u8 && !live_m3u8->empty()) {
        auto fmts = m3u8_fs(ctx, *live_m3u8, video_id, "mp4", "hls", false).first;
        formats.insert(formats.end(), fmts.begin(), fmts.end());
    }
    if (auto rtmp_url = jstr(metadata, "rtmpUrl"); rtmp_url && !rtmp_url->empty()) {
        Value f = Value::object({});
        f.set("url", Value(*rtmp_url));
        f.set("format_id", Value("rtmp"));
        f.set("ext", Value("flv"));
        formats.push_back(f);
    }
    if (formats.empty() && jget(metadata, "paymentInfo") &&
        jget(metadata, "paymentInfo")->truthy())
        raise_no_formats(ctx, "This video is paid, subscribe to download it", true);
    info.set("formats", arr_of(formats));
    return info;
} IE_END

// ---- kaltura.py ----
std::string kaltura_widget_id(const std::string& partner_id) {
    return contains(partner_id, "_") ? partner_id : "_" + partner_id;
}
Value kaltura_api_call(ExtractContext& ctx, const std::string& video_id,
                       std::vector<Value> actions,
                       const std::optional<std::string>& service_url) {
    Value params = actions[0];
    for (size_t i = 1; i < actions.size(); i++)
        params.set(std::to_string(i), actions[i]);
    auto data = json_dl(ctx, service_url.value_or("http://cdnapi.kaltura.com") +
                            "/api_v3/service/multirequest",
                        video_id, true, params.dump(),
                        {{"Content-Type", "application/json"},
                         {"Accept-Encoding", "gzip, deflate, br"}});
    if (!data || !data->is_array()) throw ExtractorError("Invalid Kaltura API response");
    auto& arr = data->as_array();
    for (size_t idx = 0; idx < arr.size(); idx++) {
        if (!arr[idx].is_object()) continue;
        if (jstr(arr[idx], "objectType") ==
            std::optional<std::string>("KalturaAPIException")) {
            throw ExtractorError("kaltura said: " + jstr(arr[idx], "message").value_or("") +
                                 " (" + std::to_string(idx) + ")");
        }
    }
    if (arr.size() > 1) {
        const Value* obj = jpath(arr[1], {"objects"});
        arr[1] = obj && obj->is_array() && !obj->as_array().empty()
                     ? obj->as_array()[0] : Value();
    }
    return *data;
}
struct KalturaInfo { Value info; Value flavor_assets; Value captions; };
KalturaInfo kaltura_get_video_info(ExtractContext& ctx, const std::string& video_id,
                                   const std::string& partner_id,
                                   const std::optional<std::string>& service_url,
                                   const std::string& player_type) {
    auto session_action = [&](const std::string& action) {
        Value a = Value::object({});
        a.set("expiry", Value(86400));
        a.set("service", Value("session"));
        a.set("action", Value(action));
        a.set("widgetId", Value(kaltura_widget_id(partner_id)));
        return a;
    };
    auto info_action = [&] {
        Value a = Value::object({});
        a.set("action", Value("list"));
        Value filter = Value::object({});
        filter.set("redirectFromEntryId", Value(video_id));
        a.set("filter", filter);
        a.set("service", Value("baseentry"));
        a.set("ks", Value("{1:result:ks}"));
        Value rp = Value::object({});
        rp.set("type", Value(1));
        rp.set("fields", Value("createdAt,dataUrl,duration,name,plays,thumbnailUrl,userId"));
        a.set("responseProfile", rp);
        return a;
    };
    auto flavor_action = [&] {
        Value a = Value::object({});
        a.set("action", Value("getbyentryid"));
        a.set("entryId", Value(video_id));
        a.set("service", Value("flavorAsset"));
        a.set("ks", Value("{1:result:ks}"));
        return a;
    };
    auto captions_action = [&] {
        Value a = Value::object({});
        a.set("action", Value("list"));
        a.set("filter:entryIdEqual", Value(video_id));
        a.set("service", Value("caption_captionasset"));
        a.set("ks", Value("{1:result:ks}"));
        return a;
    };
    if (player_type == "kwidget") {
        Value header = Value::object({});
        header.set("service", Value("multirequest"));
        header.set("apiVersion", Value("3.1"));
        header.set("expiry", Value(86400));
        header.set("clientTag", Value("kwidget:v2.89"));
        header.set("format", Value(1));
        header.set("ignoreNull", Value(1));
        header.set("action", Value("null"));
        Value second = session_action("startwidgetsession");
        second.set("format", Value(9));
        second.set("apiVersion", Value("3.1"));
        second.set("clientTag", Value("kwidget:v2.89"));
        second.set("ignoreNull", Value(1));
        second.set("ks", Value("{1:result:ks}"));
        Value data = kaltura_api_call(ctx, video_id,
            {header, session_action("startWidgetSession"), second, info_action(),
             flavor_action(), captions_action()}, service_url);
        auto& arr = data.as_array();
        if (arr.size() < 5) throw ExtractorError("Invalid Kaltura API response");
        const Value* objects = jget(arr[2], "objects");
        Value info = objects && objects->is_array() && !objects->as_array().empty()
                         ? objects->as_array()[0] : Value::object({});
        return {info, arr[3], arr[4]};
    }
    Value header = Value::object({});
    header.set("apiVersion", Value("3.3.0"));
    header.set("clientTag", Value("html5:v3.1.0"));
    header.set("format", Value(1));
    header.set("ks", Value(""));
    header.set("partnerId", Value(partner_id));
    Value data = kaltura_api_call(ctx, video_id,
        {header, session_action("startWidgetSession"), info_action(), flavor_action(),
         captions_action()}, service_url);
    auto& arr = data.as_array();
    if (arr.size() < 4) throw ExtractorError("Invalid Kaltura API response");
    return {arr[1], arr[2], arr[3]};
}
std::string b64_encode_str(const std::string& in) {
    static const char* T = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    for (size_t i = 0; i < in.size(); i += 3) {
        int n = std::min<size_t>(3, in.size() - i);
        unsigned v = 0;
        for (int j = 0; j < 3; j++) v = (v << 8) | (j < n ? (unsigned char)in[i + j] : 0);
        out += T[(v >> 18) & 63]; out += T[(v >> 12) & 63];
        out += n > 1 ? T[(v >> 6) & 63] : '=';
        out += n > 2 ? T[v & 63] : '=';
    }
    return out;
}
Value kaltura_per_video(ExtractContext& ctx, const Value& smuggled,
                        const std::string& entry_id, const Value& info,
                        const std::optional<std::string>& ks, const Value& flavor_assets,
                        const Value& captions) {
    std::optional<std::string> referrer;
    if (auto source_url = jstr(smuggled, "source_url")) {
        auto ms = findall_regex(R"(^([a-zA-Z][\w+.-]*)://([^/?#]+))", *source_url);
        if (!ms.empty()) referrer = b64_encode_str(ms[0][1] + "://" + ms[0][2]);
    }
    auto sign_url = [&](std::string u) {
        if (ks) u += "/ks/" + *ks;
        if (referrer) u += "?referrer=" + *referrer;
        return u;
    };
    auto data_url = jstr(info, "dataUrl");
    if (!data_url) throw ExtractorError("'dataUrl'");
    if (contains(*data_url, "/flvclipper/")) {
        auto pos = data_url->find("/flvclipper/");
        *data_url = data_url->substr(0, pos) + "/serveFlavor";
    }
    std::vector<Value> formats;
    Value subtitles = Value::object({});
    if (flavor_assets.is_array()) for (auto& f0 : flavor_assets.as_array()) {
        Value f = f0;
        if (int_or_none(jval(f, "status")) != std::optional<long long>(2)) continue;
        auto file_ext = jstr(f, "fileExt");
        if (file_ext == std::optional<std::string>("chun")) continue;
        if (!param_truthy(ctx, "allow_unplayable_formats") &&
            file_ext == std::optional<std::string>("wvm")) continue;
        if (!file_ext || file_ext->empty()) {
            file_ext = jstr(f, "containerFormat") == std::optional<std::string>("qt")
                           ? "mov" : "mp4";
            f.set("fileExt", Value(*file_ext));
        }
        auto flavor_id = jstr_or_num(f, "id");
        if (!flavor_id) throw ExtractorError("'id'");
        std::string video_url = sign_url(*data_url + "/flavorId/" + *flavor_id);
        std::string format_id = *file_ext + "-" + py_str(jval(f, "bitrate"));
        const Value* is_original = jget(f, "isOriginal");
        if (is_original && is_original->is_bool() && is_original->as_bool() &&
            !is_valid_url(ctx.fetch, video_url, entry_id, format_id, {}, ctx.screen))
            continue;
        std::optional<std::string> vcodec;
        auto frame_rate = float_or_none(jval(f, "frameRate"));
        if (!jget(f, "videoCodecId") && frame_rate && *frame_rate == 0) vcodec = "none";
        else vcodec = jstr(f, "videoCodecId");
        Value fmt = Value::object({});
        fmt.set("format_id", Value(format_id));
        fmt.set("ext", S(file_ext));
        fmt.set("tbr", N(int_or_none(jval(f, "bitrate"))));
        fmt.set("fps", N(int_or_none(jval(f, "frameRate"))));
        fmt.set("filesize_approx", N(int_or_none(jval(f, "size"), 1, 1024)));
        fmt.set("container", jval(f, "containerFormat"));
        fmt.set("vcodec", S(vcodec));
        fmt.set("height", N(int_or_none(jval(f, "height"))));
        fmt.set("width", N(int_or_none(jval(f, "width"))));
        fmt.set("url", Value(video_url));
        formats.push_back(fmt);
    }
    if (contains(*data_url, "/playManifest/")) {
        std::string m3u8_url = sign_url(replace_all(*data_url, "format/url", "format/applehttp"));
        M3u8Opts o; o.ext = "mp4"; o.entry_protocol = "m3u8_native"; o.m3u8_id = "hls";
        o.fatal = false;
        auto [fmts, subs] = extract_m3u8_formats_and_subtitles(
            ctx.fetch, m3u8_url, entry_id, o, std::nullopt, std::nullopt, {}, {}, ctx.warn);
        formats.insert(formats.end(), fmts.begin(), fmts.end());
        subtitles = subs_merge(subtitles, subs);
    }
    if (captions.is_object()) {
        if (const Value* objects = jget(captions, "objects");
            objects && objects->is_array()) {
            static const std::map<long long, std::string> CAPTION_TYPES = {
                {1, "srt"}, {2, "ttml"}, {3, "vtt"}};
            for (auto& caption : objects->as_array()) {
                if (int_or_none(jval(caption, "status")) != std::optional<long long>(2))
                    continue;
                auto caption_id = jstr_or_num(caption, "id");
                if (!caption_id || caption_id->empty()) continue;
                auto caption_format = int_or_none(jval(caption, "format"));
                std::string lang = jstr(caption, "languageCode")
                                       .value_or(jstr(caption, "language").value_or(""));
                Value* arr = subtitles.find(lang);
                if (!arr) { subtitles.set(lang, Value::array({})); arr = subtitles.find(lang); }
                Value s = Value::object({});
                s.set("url", Value("http://cdnapi.kaltura.com/api_v3/service/"
                                   "caption_captionasset/action/serve/captionAssetId/" +
                                   *caption_id));
                auto ext = jstr(caption, "fileExt");
                if (!ext && caption_format && CAPTION_TYPES.count(*caption_format))
                    ext = CAPTION_TYPES.at(*caption_format);
                s.set("ext", Value(ext.value_or("ttml")));
                arr->as_array().push_back(s);
            }
        }
    }
    Value out = Value::object({});
    out.set("id", Value(entry_id));
    out.set("title", jval(info, "name"));
    out.set("formats", arr_of(formats));
    out.set("subtitles", subtitles);
    auto desc = jstr(info, "description");
    out.set("description", desc ? S(clean_html(*desc)) : Value());
    out.set("thumbnail", jval(info, "thumbnailUrl"));
    out.set("duration", jval(info, "duration"));
    out.set("timestamp", jval(info, "createdAt"));
    auto user_id = jstr_or_num(info, "userId");
    out.set("uploader_id", user_id && *user_id != "None" ? S(user_id) : Value());
    out.set("view_count", N(int_or_none(jval(info, "plays"))));
    return out;
}
IE_CLASS(KalturaIE, "Kaltura",
         R"((?:kaltura:(?P<partner_id>\w+):(?P<id>\w+)(?::(?P<player_type>\w+))?|https?://(?:(?:www|cdnapi(?:sec)?)\.)?kaltura\.com(?::\d+)?/(?:index\.php/(?:kwidget|extwidget/preview)|html5/html5lib/[^/]+/mwEmbedFrame\.php)(?:/(?P<path>[^?]+))?(?:\?(?P<query>.*))?))") {
    auto [clean_url, smuggled_opt] = unsmuggle_url(url);
    Value smuggled = smuggled_opt.value_or(Value::object({}));
    auto [named, groups] = match_valid_url(clean_url);
    std::string partner_id = named["partner_id"], entry_id = named["id"];
    std::string player_type = named["player_type"];
    std::optional<std::string> ks;
    if (player_type.empty())
        player_type = contains(clean_url, "html5lib/v2") ? "kwidget" : "html5";
    KalturaInfo kinfo;
    if (!partner_id.empty() && !entry_id.empty()) {
        kinfo = kaltura_get_video_info(ctx, entry_id, partner_id,
                                       jstr(smuggled, "service_url"), player_type);
    } else {
        std::string path = named["path"], query = named["query"];
        if (path.empty() && query.empty()) throw ExtractorError("Invalid URL", true);
        std::map<std::string, std::vector<std::string>> params;
        if (!query.empty()) {
            QueryParams qp = parse_qs("?" + query);
            for (auto& item : qp.items) params[item.first] = item.second;
        }
        if (!path.empty()) {
            auto splitted = split_str(path, '/');
            for (size_t i = 0; i + 1 < splitted.size(); i += 2)
                params[splitted[i]] = {splitted[i + 1]};
        }
        auto param0 = [&](const std::string& k) -> std::optional<std::string> {
            auto it = params.find(k);
            if (it == params.end() || it->second.empty()) return std::nullopt;
            return it->second[0];
        };
        if (auto wid = param0("wid")) {
            partner_id = starts(*wid, "_") ? wid->substr(1) : *wid;
        } else if (auto p = param0("p")) partner_id = *p;
        else if (auto p = param0("partner_id")) partner_id = *p;
        else throw ExtractorError("Invalid URL", true);
        if (auto eid = param0("entry_id")) {
            entry_id = *eid;
            kinfo = kaltura_get_video_info(ctx, entry_id, partner_id, std::nullopt, player_type);
        } else if (param0("uiconf_id") && param0("flashvars[referenceId]")) {
            std::string reference_id = *param0("flashvars[referenceId]");
            std::string webpage = *ctx.webpage(clean_url, reference_id);
            Value entry_data = search_json(R"(window\.kalturaIframePackageData\s*=)", webpage,
                                           "kalturaIframePackageData", reference_id, "",
                                           R"({(?s:.+)})", true, std::nullopt, nullptr,
                                           ctx.warn);
            const Value* result = jget(entry_data, "entryResult");
            if (!result) throw ExtractorError("'entryResult'");
            kinfo.info = jval(*result, "meta");
            kinfo.flavor_assets = jval(jval(*result, "contextData"), "flavorAssets");
            entry_id = jstr_or_num(kinfo.info, "id").value_or("");
            try {
                kinfo = kaltura_get_video_info(ctx, entry_id, partner_id, std::nullopt,
                                               player_type);
            } catch (const ExtractorError&) {
                // keep iframe package data (upstream suppresses)
            }
        } else if (param0("uiconf_id") && param0("flashvars[playlistAPI.kpl0Id]")) {
            std::string playlist_id = *param0("flashvars[playlistAPI.kpl0Id]");
            std::string webpage = *ctx.webpage(clean_url, playlist_id);
            Value playlist_data = search_json(R"(window\.kalturaIframePackageData\s*=)",
                                              webpage, "kalturaIframePackageData",
                                              playlist_id, "", R"({(?s:.+)})", true,
                                              std::nullopt, nullptr, ctx.warn);
            const Value* result = jget(playlist_data, "playlistResult");
            if (!result) throw ExtractorError("'playlistResult'");
            std::vector<Value> entries;
            if (const Value* items = jpath(*result, {playlist_id.c_str(), "items"});
                items && items->is_array()) {
                for (auto& item : items->as_array()) {
                    auto item_id = jstr_or_num(item, "id");
                    if (!item_id) continue;
                    entries.push_back(url_result(
                        "kaltura:" + partner_id + ":" + *item_id + ":" + player_type,
                        "Kaltura", item_id));
                }
            }
            return playlist_result(arr_of(entries), playlist_id,
                                   jpstr(*result, {playlist_id.c_str(), "name"}));
        } else {
            throw ExtractorError("Invalid URL", true);
        }
        ks = param0("flashvars[ks]");
    }
    return kaltura_per_video(ctx, smuggled, entry_id, kinfo.info, ks, kinfo.flavor_assets,
                             kinfo.captions);
} IE_END

// ---- rtp.py ----
// Deviation: guest-token auth hash not transcribed (ctx.params
// "rtp_auth_hash"/"rtp_auth_timestamp", or direct "rtp_auth_token");
// without it extraction falls back to HTML as upstream does on failure.
// JSON-LD is a local simplified subset.
std::optional<std::string> rtp_cleanup_media_url(const std::string& url) {
    auto ms = findall_regex(R"(^https?://([^/?#]+))", url);
    if (!ms.empty() && ms[0][1] == "streaming-ondemand.rtp.pt") return std::nullopt;
    return replace_all(replace_all(url, "/drm-fps/", "/hls/"), "/drm-dash/", "/dash/");
}
std::pair<std::vector<Value>, Value> rtp_formats(ExtractContext& ctx,
                                                 const std::vector<std::string>& media_urls,
                                                 const std::string& display_id) {
    std::vector<Value> formats;
    Value subtitles = Value::object({});
    std::vector<std::string> seen;
    for (auto& raw : media_urls) {
        auto cleaned = url_or_none(raw) ? rtp_cleanup_media_url(raw) : std::nullopt;
        if (!cleaned) continue;
        if (std::find(seen.begin(), seen.end(), *cleaned) != seen.end()) continue;
        seen.push_back(*cleaned);
        auto ext = determine_ext(*cleaned);
        if (ext && *ext == "m3u8") {
            auto [fmts, subs] = m3u8_fs(ctx, *cleaned, display_id, std::nullopt, "hls", false);
            formats.insert(formats.end(), fmts.begin(), fmts.end());
            subtitles = subs_merge(subtitles, subs);
        } else if (ext && *ext == "mpd") {
            auto [fmts, subs] = mpd_fs(ctx, *cleaned, display_id, "dash", false);
            formats.insert(formats.end(), fmts.begin(), fmts.end());
            subtitles = subs_merge(subtitles, subs);
        } else {
            Value f = Value::object({});
            f.set("url", Value(*cleaned));
            f.set("format_id", Value("http"));
            formats.push_back(f);
        }
    }
    return {formats, subtitles};
}
Value rtp_extract_asset(ExtractContext& ctx, const Value& asset_data,
                        const std::string& episode_id, const Value& episode_info,
                        bool archive_compat) {
    auto asset_id = jstr_or_num(asset_data, "asset_id").value_or("");
    Value asset_urls = jval(asset_data, "asset_url");
    std::vector<std::string> media_urls;
    for (auto key : {"hls", "dash"}) {
        if (auto u = jpstr(asset_urls, {key, "stream_url"})) media_urls.push_back(*u);
    }
    for (auto key : {"url_hls", "url_dash"}) {
        if (auto u = jpstr(asset_urls, {"multibitrate", key})) media_urls.push_back(*u);
    }
    auto [formats, subtitles] = rtp_formats(ctx, media_urls, asset_id);
    if (const Value* vtt_list = jpath(asset_urls, {"subtitles", "vtt_list"});
        vtt_list && vtt_list->is_array()) {
        for (auto& sub_data : vtt_list->as_array()) {
            auto file = jstr(sub_data, "file");
            if (!file || !url_or_none(*file)) continue;
            std::string lang = jstr(sub_data, "code").value_or("pt");
            Value* arr = subtitles.find(lang);
            if (!arr) { subtitles.set(lang, Value::array({})); arr = subtitles.find(lang); }
            Value s = Value::object({});
            s.set("url", Value(*file));
            s.set("name", jval(sub_data, "language"));
            arr->as_array().push_back(s);
        }
    }
    Value out = episode_info;
    out.set("id", Value(asset_id));
    out.set("episode_id", Value(episode_id));
    out.set("_old_archive_ids", archive_compat
        ? Value::array({Value("rtp " + episode_id)}) : Value());
    out.set("formats", arr_of(formats));
    out.set("subtitles", subtitles);
    auto thumb = jstr(asset_data, "asset_thumbnail");
    if (thumb && url_or_none(*thumb)) out.set("thumbnail", Value(*thumb));
    out.set("duration", D(parse_duration(jval(asset_data, "asset_duration"))));
    auto web_url = jpstr(asset_data, {"web", "url"});
    if (web_url && url_or_none(*web_url)) out.set("webpage_url", Value(*web_url));
    return out;
}
std::string rtp_unobfuscate(const std::string& data) {
    std::string out = data;
    for (auto& m : findall_regex(
             R"RE(atob\s*\(\s*decodeURIComponent\s*\(\s*(\[[0-9A-Za-z%,'"]*\])\s*\.\s*join\(\s*(?:""|'')\s*\)\s*\)\s*\))RE",
             data)) {
        // Untrusted atob array literal: capped parse (same
        // budget as parse_json_ie), not plain parse_json.
        // Budget excess throws invalid_argument, as a
        // malformed array did before.
        Value arr_opt = parse_json_capped(m[1]);
        if (!arr_opt.is_array()) continue;
        std::string joined;
        for (auto& part : arr_opt.as_array())
            if (part.is_string()) joined += part.as_string();
        std::string decoded;
        for (size_t i = 0; i < joined.size();) {
            if (joined[i] == '%' && i + 2 < joined.size()) {
                decoded += (char)std::stoi(joined.substr(i + 1, 2), nullptr, 16);
                i += 3;
            } else decoded += joined[i++];
        }
        // base64 decode (iso-8859-1 bytes kept as-is)
        static const std::string T =
            "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
        std::string bytes;
        int val = 0, bits = -8;
        for (char c : decoded) {
            auto pos = T.find(c);
            if (pos == std::string::npos) continue;
            val = (val << 6) | (int)pos;
            bits += 6;
            if (bits >= 0) { bytes += (char)((val >> bits) & 0xff); bits -= 8; }
        }
        out = replace_all(out, m[0], Value(bytes).dump());
    }
    return out;
}
Value json_ld_simple(ExtractContext& ctx, const std::string& webpage,
                     const std::string& video_id) {
    Value out = Value::object({});
    for (auto& m : findall_regex(
             R"RE((?s)<script[^>]+type=["']application/ld\+json["'][^>]*>(.+?)</script>)RE",
             webpage)) {
        auto data = parse_json_ie(trim(m[1]), video_id, nullptr, false, "", true, ctx.warn);
        if (!data || !data->is_object()) continue;
        auto type = jstr(*data, "@type");
        if (!type || !contains(*type, "Video")) continue;
        if (auto v = str_or_none(jval(*data, "name"))) out.set("title", Value(*v));
        if (auto v = str_or_none(jval(*data, "description"))) out.set("description", Value(*v));
        if (auto v = jstr(*data, "thumbnailUrl")) out.set("thumbnail", Value(*v));
        if (auto v = jstr(*data, "uploadDate"))
            out.set("timestamp", N(parse_iso8601(*v)));
        if (auto v = jstr(*data, "duration"))
            out.set("duration", D(parse_duration(Value(*v))));
        break;
    }
    return out;
}
IE_CLASS(RTPIE, "rtp",
         R"(https?://(?:www\.)?rtp\.pt/play/(?:[^/#?]+/)?(?P<program_id>p\d+)/(?P<episode_id>e\d+)(?:/[^/#?]+/(?P<asset_id>\d+))?)") {
    auto [named, groups] = match_valid_url(url);
    std::string program_id = named["program_id"], episode_id = named["episode_id"];
    std::string asset_id = named["asset_id"];
    auto fallback_warning = [&](const std::string& name) {
        std::string cap = name;
        if (!cap.empty()) cap[0] = std::toupper((unsigned char)cap[0]);
        warn_msg(ctx, cap + " not found in API response; falling back to web extraction");
    };
    std::optional<Value> api_result;
    {
        std::optional<std::string> auth_token = param_str(ctx, "rtp_auth_token");
        if (!auth_token) {
            if (auto hash = param_str(ctx, "rtp_auth_hash")) {
                auto resp = json_dl(ctx, "https://rtpplayapi.rtp.pt/play/api/2/token-manager",
                                    "", false, std::nullopt,
                                    {{"Accept", "*/*"},
                                     {"rtp-play-auth", "RTPPLAY_MOBILE_IOS"},
                                     {"rtp-play-auth-hash", *hash},
                                     {"rtp-play-auth-timestamp",
                                      param_str(ctx, "rtp_auth_timestamp").value_or("")},
                                     {"User-Agent", "rtpplay/2.0.66 (pt.rtp.rtpplay; build:2066; iOS 15.8.3) Alamofire/5.9.1"}});
                if (resp) auth_token = jpstr(*resp, {"token", "token"});
            }
        }
        if (!auth_token) {
            fallback_warning("auth token");
        } else {
            auto resp = json_dl(ctx,
                "https://www.rtp.pt/play/api/1/get-episode/" + program_id.substr(1) + "/" +
                    episode_id.substr(1),
                asset_id.empty() ? episode_id : asset_id, false, std::nullopt,
                {{"Accept", "*/*"},
                 {"Authorization", "Bearer " + *auth_token},
                 {"User-Agent", "rtpplay/2.0.66 (pt.rtp.rtpplay; build:2066; iOS 15.8.3) Alamofire/5.9.1"}},
                {{"include_assets", "true"}, {"include_webparams", "true"}});
            const Value* episode_data = resp ? jget(*resp, "result") : nullptr;
            if (!episode_data || !episode_data->is_object()) {
                fallback_warning("episode data");
            } else {
                Value episode = jval(*episode_data, "episode");
                Value episode_info = Value::object({});
                episode_info.set("id", Value(episode_id));
                episode_info.set("episode_id", Value(episode_id));
                episode_info.set("series_id", Value(program_id));
                auto title = str_or_none(jval(episode, "episode_title"));
                if (!title || title->empty()) title = str_or_none(jval(episode, "program_title"));
                episode_info.set("title", S(title));
                auto alt = str_or_none(jval(episode, "episode_subtitle"));
                if (alt && !alt->empty()) episode_info.set("alt_title", Value(*alt));
                auto desc = str_or_none(jval(episode, "episode_description"));
                if (!desc || desc->empty()) desc = str_or_none(jval(episode, "episode_summary"));
                episode_info.set("description", S(desc));
                episode_info.set("timestamp", N(jstr(episode, "episode_air_date")
                    ? parse_iso8601(*jstr(episode, "episode_air_date"), ' ') : std::nullopt));
                episode_info.set("modified_timestamp", N(jstr(episode, "episode_lastchanged")
                    ? parse_iso8601(*jstr(episode, "episode_lastchanged"), ' ') : std::nullopt));
                episode_info.set("duration",
                                 D(parse_duration(jval(episode, "episode_duration_complete"))));
                auto ep_title = str_or_none(jval(episode, "episode_title"));
                if (ep_title && !ep_title->empty()) episode_info.set("episode", Value(*ep_title));
                episode_info.set("episode_number",
                                 N(int_or_none(jval(episode, "episode_number"))));
                auto season = str_or_none(jval(episode, "program_season"));
                if (season && !season->empty()) episode_info.set("season", Value(*season));
                auto series = str_or_none(jval(episode, "program_title"));
                if (series && !series->empty()) episode_info.set("series", Value(*series));
                std::vector<Value> assets;
                if (const Value* arr = jget(*episode_data, "assets");
                    arr && arr->is_array()) {
                    for (auto& a : arr->as_array())
                        if (jget(a, "asset_id") && jget(a, "asset_id")->truthy())
                            assets.push_back(a);
                }
                if (assets.empty()) {
                    fallback_warning("asset IDs");
                } else if (!asset_id.empty()) {
                    bool found = false;
                    for (auto& a : assets) {
                        if (jstr_or_num(a, "asset_id") == std::optional<std::string>(asset_id)) {
                            api_result = rtp_extract_asset(ctx, a, episode_id, episode_info, false);
                            found = true;
                            break;
                        }
                    }
                    if (!found) fallback_warning("asset " + asset_id);
                } else if (yes_playlist(ctx.params,
                                        assets.size() > 1
                                            ? std::optional<std::string>(episode_id)
                                            : std::nullopt,
                                        jstr_or_num(assets[0], "asset_id"), Value(),
                                        "multi-part episode", "individual part", ctx.screen)) {
                    std::vector<Value> entries;
                    for (size_t i = 0; i < assets.size(); i++)
                        entries.push_back(rtp_extract_asset(ctx, assets[i], episode_id,
                                                            episode_info, i == 0));
                    api_result = playlist_result(arr_of(entries), episode_id,
                                                 jstr(episode_info, "title"),
                                                 std::nullopt, false, episode_info);
                } else {
                    api_result = rtp_extract_asset(ctx, assets[0], episode_id, episode_info, true);
                }
            }
        }
    }
    if (api_result) return *api_result;
    std::string webpage = *ctx.webpage(url, asset_id.empty() ? episode_id : asset_id);
    std::optional<Value> old_archive_ids;
    if (asset_id.empty()) {
        auto found = rx_opt(ctx, {R"RE(\basset_id\s*:\s*"(\d+)")RE"}, webpage, "asset ID");
        if (!found) throw ExtractorError("Unable to extract asset ID");
        asset_id = *found;
        old_archive_ids = Value::array({Value("rtp " + episode_id)});
    }
    std::vector<std::string> media_urls;
    auto matches = findall_regex(
        R"RE((?:var\s+f\s*=|RTPPlayer\({[^}]+file:)\s*({[^}]+}|"[^"]+"))RE", webpage);
    if (!matches.empty()) {
        std::string last = matches.back()[1];
        std::string unobfuscated = rtp_unobfuscate(last);
        auto parsed = parse_json_ie(js_to_json(unobfuscated), asset_id, nullptr, false,
                                    "", true, ctx.warn);
        if (parsed && parsed->is_object()) {
            for (auto& kv : parsed->as_object())
                if (kv.second.is_string()) media_urls.push_back(kv.second.as_string());
        } else if (parsed && parsed->is_string()) {
            media_urls.push_back(parsed->as_string());
        }
    }
    auto [formats, subtitles] = rtp_formats(ctx, media_urls, asset_id);
    Value out = Value::object({});
    out.set("id", Value(asset_id));
    out.set("episode_id", Value(episode_id));
    out.set("series_id", Value(program_id));
    out.set("formats", arr_of(formats));
    out.set("subtitles", subtitles);
    out.set("description", S(html_search_meta({"og:description", "twitter:description"},
                                               webpage, std::nullopt, nf_opts(ctx))));
    out.set("thumbnail", S(html_search_meta({"og:image", "twitter:image"}, webpage,
                                            std::nullopt, nf_opts(ctx))));
    merge_into(out, json_ld_simple(ctx, webpage, asset_id));
    out.set("title", S(html_search_meta({"og:title", "twitter:title"}, webpage,
                                        std::nullopt, nf_opts(ctx))));
    out.set("_old_archive_ids", old_archive_ids.value_or(Value()));
    return out;
} IE_END

// ---- slideslive.py ----
// Deviation: domain_not_allowed retry uses final_url when available.
Value slideslive_player_info(ExtractContext& ctx, const std::string& data) {
    static const std::map<std::string, std::string> LOOKUP = {
        {"PRESENTATION-TITLE", "title"}, {"PRESENTATION-UPDATED-AT", "timestamp"},
        {"PRESENTATION-THUMBNAIL", "thumbnail"}, {"PLAYLIST-TYPE", "playlist_type"},
        {"VOD-VIDEO-SERVICE-NAME", "service_name"}, {"VOD-VIDEO-ID", "service_id"},
        {"VOD-VIDEO-SERVERS", "video_servers"}, {"VOD-SUBTITLES", "subtitles"},
        {"VOD-SLIDES-JSON-URL", "slides_json_url"}, {"VOD-SLIDES-XML-URL", "slides_xml_url"}};
    Value out = Value::object({});
    for (auto& line : split_str(data, '\n')) {
        if (!starts(line, "#EXT-SL-")) continue;
        auto pos = line.find(':');
        if (pos == std::string::npos) continue;
        std::string tag = line.substr(0, pos);
        auto it = LOOKUP.find(tag.substr(8));
        if (it == LOOKUP.end()) continue;
        out.set(it->second, Value(line.substr(pos + 1)));
    }
    for (auto key : {"video_servers", "subtitles"}) {
        if (auto v = jstr(out, key)) {
            auto parsed = parse_json_ie(*v, "", nullptr, false, "", true, ctx.warn);
            out.set(key, parsed && parsed->truthy() ? *parsed : Value::array({}));
        }
    }
    return out;
}
std::pair<std::vector<Value>, std::optional<double>> slideslive_formats_duration(
    ExtractContext& ctx, const std::string& cdn_hostname, const std::string& path,
    const std::string& video_id, bool skip_duration) {
    std::vector<Value> formats;
    std::optional<double> duration;
    M3u8Opts o; o.ext = "mp4"; o.m3u8_id = "hls"; o.fatal = false; o.live = true;
    auto hls_formats = extract_m3u8_formats(ctx.fetch,
        "https://" + cdn_hostname + "/" + path + "/master.m3u8", video_id, o,
        std::nullopt, std::nullopt, {}, {}, ctx.warn);
    if (!hls_formats.empty()) {
        if (!skip_duration) {
            if (auto u = jstr(hls_formats[0], "url")) {
                auto manifest = page_dl(ctx, *u, video_id, false);
                if (manifest) {
                    double total = 0;
                    bool any = false;
                    for (auto& m : findall_regex(R"(#EXTINF:([\d.]+))", *manifest)) {
                        total += std::stod(m[1]);
                        any = true;
                    }
                    if (any) duration = total;
                }
            }
        }
        formats.insert(formats.end(), hls_formats.begin(), hls_formats.end());
    }
    std::string mpd_url = "https://" + cdn_hostname + "/" + path + "/master.mpd";
    auto dash_formats = mpd_fs(ctx, mpd_url, video_id, "dash", false).first;
    if (!dash_formats.empty()) {
        if (!duration && !skip_duration) {
            auto manifest = page_dl(ctx, mpd_url, video_id, false);
            if (manifest) {
                if (auto doc = parse_xml(*manifest)) {
                    auto dur = doc->attr("mediaPresentationDuration");
                    if (dur) duration = parse_duration(Value(*dur));
                }
            }
        }
        formats.insert(formats.end(), dash_formats.begin(), dash_formats.end());
    }
    return {formats, duration};
}
IE_CLASS(SlidesLiveIE, "SlidesLive",
         R"(https?://slideslive\.com/(?:embed/(?:presentation/)?)?(?P<id>[0-9]+))") {
    std::string video_id = *match_id(url);
    QueryParams qs = parse_qs(url);
    std::map<std::string, std::string> headers;
    if (const auto* v = qs.get("embed_parent_url"); v && !v->empty())
        headers["Referer"] = v->back();
    if (const auto* v = qs.get("embed_container_origin"); v && !v->empty())
        headers["Origin"] = v->back();
    auto download_embed = [&](const std::map<std::string, std::string>& hdrs) {
        std::map<std::string, std::string> query;
        if (hdrs.count("Referer")) query["embed_parent_url"] = hdrs.at("Referer");
        if (hdrs.count("Origin")) query["embed_container_origin"] = hdrs.at("Origin");
        auto result = request_webpage(ctx.fetch,
            "https://slideslive.com/embed/presentation/" + video_id, video_id,
            std::nullopt, true, std::nullopt, hdrs, query);
        return result.value_or(FetchResult{});
    };
    FetchResult embed = download_embed(headers);
    std::string webpage = embed.content;
    if (contains(embed.final_url, "domain_not_allowed")) {
        QueryParams rqs = parse_qs(embed.final_url);
        const auto* domains = rqs.get("allowed_domains[]");
        if (!domains || domains->empty())
            throw ExtractorError(
                "This is an embed-only presentation. Try passing --referer", true);
        std::string domain = (*domains)[0];
        webpage = download_embed({{"Referer", "https://" + domain + "/"},
                                  {"Origin", "https://" + domain}}).content;
    }
    auto player_token = rx_opt(ctx, {
        R"RE(player_token["']?\s*[:=]\s*["']([^"']+)["'])RE",
        R"RE([?&]player_token=([^&#"']+))RE"}, webpage, "player token");
    if (!player_token) throw ExtractorError("Unable to extract player token");
    std::string player_data = *page_dl(ctx, "https://slideslive.com/player/" + video_id,
                                       video_id, true, std::nullopt, {},
                                       {{"player_token", *player_token}});
    Value player_info = slideslive_player_info(ctx, player_data);
    auto service_name_raw = jstr(player_info, "service_name");
    if (!service_name_raw) throw ExtractorError("'service_name'");
    std::string service_name = lower_str(*service_name_raw);
    auto service_id = jstr(player_info, "service_id");
    if (!service_id) throw ExtractorError("'service_id'");
    std::string slide_url_template = "https://slides.slideslive.com/%s/slides/original/%s%s";
    Value slides = Value::object({});
    struct SlideInfo { int id; std::optional<std::string> path; std::string ext;
                       std::optional<long long> start; };
    std::vector<SlideInfo> slides_info;
    if (auto slides_json_url = jstr(player_info, "slides_json_url");
        slides_json_url && !slides_json_url->empty()) {
        auto s = json_dl(ctx, *slides_json_url, video_id, false);
        if (s) slides = *s;
        std::string slide_ext_default = ".png";
        std::optional<std::string> slide_quality;
        if (const Value* q = jget(slides, "slide_qualities");
            q && q->is_array() && !q->as_array().empty())
            slide_quality = str_or_none(q->as_array()[0]);
        if (slide_quality) {
            slide_ext_default = ".jpg";
            slide_url_template = "https://cdn.slideslive.com/data/presentations/%s/slides/" +
                                 *slide_quality + "/%s%s";
        }
        if (const Value* arr = jget(slides, "slides"); arr && arr->is_array()) {
            int slide_id = 1;
            for (auto& slide : arr->as_array()) {
                if (!slide.is_object()) continue;
                slides_info.push_back({slide_id++,
                                       jpstr(slide, {"image", "name"}),
                                       jpstr(slide, {"image", "extname"})
                                           .value_or(slide_ext_default),
                                       int_or_none(jval(slide, "time"), 1000)});
            }
        }
    }
    if (!slides.truthy()) {
        if (auto slides_xml_url = jstr(player_info, "slides_xml_url");
            slides_xml_url && !slides_xml_url->empty()) {
            auto xml = page_dl(ctx, *slides_xml_url, video_id, false);
            if (xml) if (auto doc = parse_xml(*xml)) {
                slide_url_template =
                    "https://cdn.slideslive.com/data/presentations/%s/slides/big/%s%s";
                int slide_id = 0;
                for (auto* slide : doc->findall_path("./slide")) {
                    auto name_node = slide->find_path("./slideName");
                    auto time_node = slide->find_path("./timeSec");
                    slides_info.push_back({slide_id++,
                                           name_node ? std::optional<std::string>(name_node->text)
                                                     : std::nullopt,
                                           ".jpg",
                                           time_node ? int_or_none(Value(time_node->text))
                                                     : std::nullopt});
                }
            }
        }
    }
    std::vector<Value> chapters, thumbnails;
    if (auto thumb = jstr(player_info, "thumbnail"); thumb && url_or_none(*thumb)) {
        Value t = Value::object({});
        t.set("id", Value("cover"));
        t.set("url", Value(*thumb));
        thumbnails.push_back(t);
    }
    auto slide_url = [&](const SlideInfo& s) {
        std::string out = slide_url_template;
        auto pos = out.find("%s");
        out.replace(pos, 2, video_id);
        pos = out.find("%s");
        out.replace(pos, 2, s.path.value_or(""));
        pos = out.find("%s");
        out.replace(pos, 2, s.ext);
        return out;
    };
    for (auto& s : slides_info) {
        char idbuf[16];
        std::snprintf(idbuf, sizeof idbuf, "%03d", s.id);
        if (s.path) {
            Value t = Value::object({});
            t.set("id", Value(idbuf));
            t.set("url", Value(slide_url(s)));
            thumbnails.push_back(t);
        }
        Value c = Value::object({});
        c.set("title", Value(std::string("Slide ") + idbuf));
        c.set("start_time", N(s.start));
        chapters.push_back(c);
    }
    Value subtitles = Value::object({});
    if (const Value* subs = jget(player_info, "subtitles"); subs && subs->is_array()) {
        for (auto& sub : subs->as_array()) {
            if (!sub.is_object()) continue;
            auto webvtt_url = url_or_none(jstr(sub, "webvtt_url").value_or(""));
            if (!webvtt_url) continue;
            std::string lang = jstr(sub, "language").value_or("en");
            Value* arr = subtitles.find(lang);
            if (!arr) { subtitles.set(lang, Value::array({})); arr = subtitles.find(lang); }
            Value s = Value::object({});
            s.set("url", Value(*webvtt_url));
            s.set("ext", Value("vtt"));
            arr->as_array().push_back(s);
        }
    }
    Value info = Value::object({});
    info.set("id", Value(video_id));
    auto title = jstr(player_info, "title");
    if (!title || title->empty())
        title = html_search_meta({"title"}, webpage, std::nullopt, nf_opts(ctx)).value_or("");
    info.set("title", Value(title.value_or("")));
    info.set("timestamp", N(unified_timestamp(jstr(player_info, "timestamp").value_or(""))));
    info.set("is_live", Value(jstr(player_info, "playlist_type") !=
                              std::optional<std::string>("vod")));
    info.set("thumbnails", arr_of(thumbnails));
    info.set("chapters", arr_of(chapters));
    info.set("subtitles", subtitles);
    if (service_name == "url") {
        info.set("url", Value(*service_id));
    } else if (service_name == "yoda") {
        std::string cdn;
        if (const Value* servers = jget(player_info, "video_servers");
            servers && servers->is_array() && !servers->as_array().empty())
            cdn = str_or_none(servers->as_array()[0]).value_or("");
        auto [formats, duration] = slideslive_formats_duration(ctx, cdn, *service_id,
                                                               video_id, false);
        info.set("duration", D(duration));
        info.set("formats", arr_of(formats));
    } else {
        info.set("_type", Value("url_transparent"));
        info.set("url", Value(*service_id));
        std::string cap = service_name;
        if (!cap.empty()) cap[0] = std::toupper((unsigned char)cap[0]);
        info.set("ie_key", Value(cap));
        info.set("display_id", Value(video_id));
        if (service_name == "vimeo") {
            Value sm = Value::object({});
            sm.set("referer", Value(url));
            info.set("url", Value(smuggle_url(
                "https://player.vimeo.com/video/" + *service_id, sm)));
        }
    }
    std::vector<std::string> video_slides;
    if (const Value* arr = jget(slides, "slides"); arr && arr->is_array()) {
        for (auto& slide : arr->as_array())
            if (auto vid = jpstr(slide, {"video", "id"})) video_slides.push_back(*vid);
    }
    if (video_slides.empty()) return info;
    std::vector<Value> entries = {info};
    std::string videos_joined;
    for (size_t i = 0; i < video_slides.size(); i++) {
        if (i) videos_joined += ",";
        videos_joined += video_slides[i];
    }
    auto service_data = json_dl(ctx,
        "https://slideslive.com/player/" + video_id + "/slides_video_service_data",
        video_id, false, std::nullopt, {},
        {{"player_token", *player_token}, {"videos", videos_joined}});
    if (const Value* arr = jget(slides, "slides"); arr && arr->is_array()) {
        int slide_id = 1;
        for (auto& slide : arr->as_array()) {
            int cur = slide_id++;
            if (jpstr(slide, {"video", "service"}) != std::optional<std::string>("yoda"))
                continue;
            auto video_path = jpstr(slide, {"video", "id"});
            std::optional<std::string> cdn_hostname;
            if (service_data && video_path) {
                if (const Value* servers = jpath(*service_data,
                                                 {video_path->c_str(), "video_servers"});
                    servers && servers->is_array() && !servers->as_array().empty())
                    cdn_hostname = str_or_none(servers->as_array()[0]);
            }
            if (!cdn_hostname || !video_path) continue;
            auto [formats, dur] = slideslive_formats_duration(ctx, *cdn_hostname, *video_path,
                                                              video_id, true);
            if (formats.empty()) continue;
            char idbuf[16];
            std::snprintf(idbuf, sizeof idbuf, "%03d", cur);
            Value entry = Value::object({});
            entry.set("id", Value(video_id + "-" + idbuf));
            entry.set("title", Value(jstr(info, "title").value_or("") + " - Slide " + idbuf));
            entry.set("timestamp", jval(info, "timestamp"));
            entry.set("duration", N(int_or_none(
                jpstr(slide, {"video", "duration_ms"})
                    ? Value(*jpstr(slide, {"video", "duration_ms"})) : Value(), 1000)));
            entry.set("formats", arr_of(formats));
            entries.push_back(entry);
        }
    }
    return playlist_result(arr_of(entries), video_id + "-playlist", jstr(info, "title"));
} IE_END

// ---- stageplus.py (login/cookie not ported; token from ctx.params
// "stageplus_token", required) ----
IE_CLASS(StagePlusVODConcertIE, "StagePlusVODConcert",
         R"(https?://(?:www\.)?stage-plus\.com/video/(?P<id>vod_concert_\w+))") {
    std::string concert_id = *match_id(url);
    auto token = param_str(ctx, "stageplus_token");
    if (!token) raise_login(ctx);
    static const char* QUERY = R"GQL(query videoDetailPage($videoId: ID!, $sliderItemsFirst: Int = 24) {
  node(id: $videoId) {
    __typename
    ...LiveConcertFields
    ... on LiveConcert {
      artists {
        edges {
          role {
            ...RoleFields
          }
          node {
            id
            name
            sortName
          }
        }
      }
      isAtmos
      maxResolution
      groups {
        id
        name
        typeDisplayName
      }
      shortDescription
      performanceWorks {
        ...livePerformanceWorkFields
      }
      totalDuration
      sliders {
        ...contentContainerFields
      }
      vodConcert {
        __typename
        id
      }
    }
    ...VideoFields
    ... on Video {
      artists {
        edges {
          role {
            ...RoleFields
          }
          node {
            id
            name
            sortName
          }
        }
      }
      isAtmos
      maxResolution
      isLossless
      description
      productionDate
      takedownDate
      sliders {
        ...contentContainerFields
      }
    }
    ...VodConcertFields
    ... on VodConcert {
      artists {
        edges {
          role {
            ...RoleFields
          }
          node {
            id
            name
            sortName
          }
        }
      }
      isAtmos
      maxResolution
      groups {
        id
        name
        typeDisplayName
      }
      performanceWorks {
        ...PerformanceWorkFields
      }
      shortDescription
      productionDate
      takedownDate
      sliders {
        ...contentContainerFields
      }
    }
  }
}

fragment LiveConcertFields on LiveConcert {
  endTime
  id
  pictures {
    ...PictureFields
  }
  reruns {
    ...liveConcertRerunFields
  }
  publicationLevel
  startTime
  streamStartTime
  subtitle
  title
  typeDisplayName
  stream {
    ...liveStreamFields
  }
  trailerStream {
    ...streamFields
  }
  geoAccessCountries
  geoAccessMode
}

fragment PictureFields on Picture {
  id
  url
  type
}

fragment liveConcertRerunFields on LiveConcertRerun {
  streamStartTime
  endTime
  startTime
  stream {
    ...rerunStreamFields
  }
}

fragment rerunStreamFields on RerunStream {
  publicationLevel
  streamType
  url
}

fragment liveStreamFields on LiveStream {
  publicationLevel
  streamType
  url
}

fragment streamFields on Stream {
  publicationLevel
  streamType
  url
}

fragment RoleFields on Role {
  __typename
  id
  type
  displayName
}

fragment livePerformanceWorkFields on LivePerformanceWork {
  __typename
  id
  artists {
    ...artistWithRoleFields
  }
  groups {
    edges {
      node {
        id
        name
        typeDisplayName
      }
    }
  }
  work {
    ...workFields
  }
}

fragment artistWithRoleFields on ArtistWithRoleConnection {
  edges {
    role {
      ...RoleFields
    }
    node {
      id
      name
      sortName
    }
  }
}

fragment workFields on Work {
  id
  title
  movements {
    id
    title
  }
  composers {
    id
    name
  }
  genre {
    id
    title
  }
}

fragment contentContainerFields on CuratedContentContainer {
  __typename
  ...SliderFields
  ...BannerFields
}

fragment SliderFields on Slider {
  id
  headline
  items(first: $sliderItemsFirst) {
    edges {
      node {
        id
        __typename
        ...AlbumFields
        ...ArtistFields
        ...EpochFields
        ...GenreFields
        ...GroupFields
        ...LiveConcertFields
        ...PartnerFields
        ...PerformanceWorkFields
        ...VideoFields
        ...VodConcertFields
      }
    }
  }
}

fragment AlbumFields on Album {
  artistAndGroupDisplayInfo
  id
  pictures {
    ...PictureFields
  }
  title
}

fragment ArtistFields on Artist {
  id
  name
  roles {
    ...RoleFields
  }
  pictures {
    ...PictureFields
  }
}

fragment EpochFields on Epoch {
  id
  endYear
  pictures {
    ...PictureFields
  }
  startYear
  title
}

fragment GenreFields on Genre {
  id
  pictures {
    ...PictureFields
  }
  title
}

fragment GroupFields on Group {
  id
  name
  typeDisplayName
  pictures {
    ...PictureFields
  }
}

fragment PartnerFields on Partner {
  id
  name
  typeDisplayName
  subtypeDisplayName
  pictures {
    ...PictureFields
  }
}

fragment PerformanceWorkFields on PerformanceWork {
  __typename
  id
  artists {
    ...artistWithRoleFields
  }
  groups {
    edges {
      node {
        id
        name
        typeDisplayName
      }
    }
  }
  work {
    ...workFields
  }
  stream {
    ...streamFields
  }
  vodConcert {
    __typename
    id
  }
  duration
  cuePoints {
    mark
    title
  }
}

fragment VideoFields on Video {
  id
  archiveReleaseDate
  title
  subtitle
  pictures {
    ...PictureFields
  }
  stream {
    ...streamFields
  }
  trailerStream {
    ...streamFields
  }
  duration
  typeDisplayName
  duration
  geoAccessCountries
  geoAccessMode
  publicationLevel
  takedownDate
}

fragment VodConcertFields on VodConcert {
  id
  archiveReleaseDate
  pictures {
    ...PictureFields
  }
  subtitle
  title
  typeDisplayName
  totalDuration
  geoAccessCountries
  geoAccessMode
  trailerStream {
   ...streamFields
  }
  publicationLevel
  takedownDate
}

fragment BannerFields on Banner {
  description
  link
  pictures {
    ...PictureFields
  }
  title
})GQL";
    Value body = Value::object({});
    body.set("query", Value(QUERY));
    Value vars = Value::object({});
    vars.set("videoId", Value(concert_id));
    body.set("variables", vars);
    body.set("operationName", Value("videoDetailPage"));
    auto resp = json_dl(ctx, "https://audience.api.stageplus.io/graphql", concert_id, true,
                        body.dump(),
                        {{"authorization", "Bearer " + *token},
                         {"content-type", "application/json"},
                         {"Origin", "https://www.stage-plus.com"}});
    const Value* data = resp ? jpath(*resp, {"data", "node"}) : nullptr;
    if (!data) throw ExtractorError("'node'");
    Value metadata = Value::object({});
    metadata.set("title", jval(*data, "title"));
    metadata.set("description", S(str_or_none(jval(*data, "shortDescription"))));
    {
        std::vector<Value> artists;
        if (const Value* edges = jpath(*data, {"artists", "edges"});
            edges && edges->is_array()) {
            for (auto& e : edges->as_array())
                if (auto n = jpstr(e, {"node", "name"})) artists.push_back(Value(*n));
        }
        metadata.set("artists", arr_of(artists));
    }
    metadata.set("timestamp", N(unified_timestamp(
        jstr(*data, "archiveReleaseDate").value_or(""))));
    metadata.set("release_timestamp", N(unified_timestamp(
        jstr(*data, "productionDate").value_or(""))));
    std::vector<Value> thumbnails;
    if (const Value* pics = jget(*data, "pictures"); pics && pics->is_array()) {
        for (auto& pic : pics->as_array()) {
            auto pic_url = jstr(pic, "url");
            if (!pic_url || !url_or_none(*pic_url)) continue;
            Value t = Value::object({});
            t.set("id", jval(pic, "name"));
            t.set("url", Value(*pic_url));
            thumbnails.push_back(t);
        }
    }
    std::vector<Value> entries;
    int idx = 0;
    if (const Value* works = jget(*data, "performanceWorks");
        works && works->is_array()) {
        for (auto& video : works->as_array()) {
            auto video_id = jstr_or_num(video, "id");
            auto stream_url = jpstr(video, {"stream", "url"});
            if (!video_id || video_id->empty() || !stream_url || !url_or_none(*stream_url))
                continue;
            idx++;
            auto [formats, subtitles] = m3u8_fs(ctx, *stream_url, *video_id, "mp4", "hls",
                                                true, false, {}, {{"token", *token}});
            Value entry = Value::object({});
            entry.set("id", Value(*video_id));
            entry.set("formats", arr_of(formats));
            entry.set("subtitles", subtitles);
            entry.set("album", jval(metadata, "title"));
            entry.set("album_artists", jval(metadata, "artist"));
            entry.set("track_number", Value(idx));
            merge_into(entry, metadata);
            entry.set("title", S(jpstr(video, {"work", "title"})));
            entry.set("track", S(jpstr(video, {"work", "title"})));
            entry.set("duration", D(float_or_none(jval(video, "duration"))));
            std::vector<Value> chapters;
            if (const Value* cues = jget(video, "cuePoints"); cues && cues->is_array()) {
                for (auto& cue : cues->as_array()) {
                    auto mark = float_or_none(jval(cue, "mark"));
                    if (!mark) continue;
                    Value c = Value::object({});
                    c.set("title", jval(cue, "title"));
                    c.set("start_time", Value(*mark));
                    chapters.push_back(c);
                }
            }
            entry.set("chapters", arr_of(chapters));
            std::vector<Value> artists;
            if (const Value* edges = jpath(video, {"artists", "edges"});
                edges && edges->is_array()) {
                for (auto& e : edges->as_array())
                    if (auto n = jpstr(e, {"node", "name"})) artists.push_back(Value(*n));
            }
            entry.set("artists", arr_of(artists));
            std::vector<Value> composers;
            if (const Value* comps = jpath(video, {"work", "composers"});
                comps && comps->is_array()) {
                for (auto& c : comps->as_array())
                    if (auto n = jstr(c, "name")) composers.push_back(Value(*n));
            }
            entry.set("composers", arr_of(composers));
            entry.set("genre", S(jpstr(video, {"work", "genre", "title"})));
            entries.push_back(entry);
        }
    }
    Value extra = metadata;
    extra.set("thumbnails", thumbnails.empty() ? Value() : arr_of(thumbnails));
    return playlist_result(arr_of(entries), concert_id, jstr(metadata, "title"),
                           std::nullopt, false, extra);
} IE_END

// ---- tumblr.py (login not ported; API token fetched from login page as
// upstream, or ctx.params "tumblr_access_token") ----
IE_CLASS(TumblrIE, "Tumblr",
         R"(https?://(?P<blog_name_1>[^/?#&]+)\.tumblr\.com/(?:post|video|(?P<blog_name_2>[a-zA-Z\d-]+))/(?P<id>[0-9]+)(?:$|[/?#]))") {
    auto [named, groups] = match_valid_url(url);
    std::string blog = !named["blog_name_2"].empty() ? named["blog_name_2"]
                                                     : named["blog_name_1"];
    std::string video_id = named["id"];
    std::optional<std::string> access_token = param_str(ctx, "tumblr_access_token");
    if (!access_token) {
        auto login_page = page_dl(ctx, "https://www.tumblr.com/login", "", false);
        if (login_page)
            access_token = rx_opt(ctx, {R"RE("API_TOKEN":\s*"(\w+)")RE"}, *login_page,
                                  "API access token");
        if (!access_token)
            warn_msg(ctx, "Failed to get access token; metadata will be missing and "
                          "some videos may not work");
    }
    std::string post_url = "http://" + blog + ".tumblr.com/post/" + video_id;
    FetchResult page = request_webpage(ctx.fetch, post_url, video_id, std::nullopt, true,
                                       std::nullopt, {{"User-Agent", "WhatsApp/2.0"}}, {})
                           .value_or(FetchResult{});
    std::string webpage = page.content;
    std::string redirect_url = page.final_url;
    bool api_only = !findall_regex(R"((tumblr\.com|^)/(safe-mode|login_required|blog/view))",
                                   redirect_url).empty();
    if (api_only && !access_token)
        throw ExtractorError("Cannot get data for dashboard-only post without access token");
    Value post_json = Value::object({});
    if (access_token) {
        auto resp = json_dl(ctx,
            "https://www.tumblr.com/api/v2/blog/" + blog + "/posts/" + video_id + "/permalink",
            video_id, false, std::nullopt,
            {{"Authorization", "Bearer " + *access_token}});
        if (resp) {
            if (const Value* el = jpath(*resp, {"response", "timeline", "elements"});
                el && el->is_array() && !el->as_array().empty() &&
                el->as_array()[0].is_object())
                post_json = el->as_array()[0];
        }
    }
    std::vector<Value> content_json;
    {
        const Value* content = nullptr;
        if (const Value* trail = jget(post_json, "trail");
            trail && trail->is_array() && !trail->as_array().empty())
            content = jget(trail->as_array()[0], "content");
        if (!content) content = jget(post_json, "content");
        if (content && content->is_array())
            for (auto& item : content->as_array())
                if (item.is_object()) content_json.push_back(item);
    }
    std::optional<std::string> description;
    if (!content_json.empty()) {
        std::string joined;
        bool any = false;
        for (auto& item : content_json) {
            if (jstr(item, "type") == std::optional<std::string>("text")) {
                if (any) joined += "\n\n";
                joined += jstr(item, "text").value_or("");
                any = true;
            }
        }
        if (!joined.empty()) description = joined;
    } else {
        description = og_search_description(webpage, nf_opts(ctx));
    }
    auto uploader_id = jstr(post_json, "reblogged_root_name");
    if (!uploader_id) uploader_id = jstr(post_json, "blog_name");
    Value info_dict = Value::object({});
    info_dict.set("id", Value(video_id));
    auto summary = jstr(post_json, "summary");
    std::optional<std::string> title = summary;
    if (!title || title->empty()) {
        if (api_only) title = blog;
        else {
            title = html_rx_opt(ctx, {R"((?s)<title>(.*?)(?: \| Tumblr)?</title>)"},
                                webpage, "title");
            if (!title) title = blog;
        }
    }
    info_dict.set("title", S(title));
    info_dict.set("description", S(description));
    info_dict.set("uploader_id", S(uploader_id));
    info_dict.set("uploader_url", uploader_id
        ? Value("https://" + *uploader_id + ".tumblr.com/") : Value());
    std::optional<long long> timestamp;
    if (const Value* trail = jget(post_json, "trail");
        trail && trail->is_array() && !trail->as_array().empty())
        timestamp = int_or_none(jpath(trail->as_array()[0], {"post", "timestamp"})
                                    ? *jpath(trail->as_array()[0], {"post", "timestamp"})
                                    : Value());
    if (!timestamp) timestamp = int_or_none(jval(post_json, "timestamp"));
    info_dict.set("timestamp", N(timestamp));
    info_dict.set("like_count", N(int_or_none(jval(post_json, "like_count"))));
    info_dict.set("repost_count", N(int_or_none(jval(post_json, "reblog_count"))));
    {
        std::vector<Value> tags;
        if (const Value* t = jget(post_json, "tags"); t && t->is_array())
            for (auto& tag : t->as_array())
                if (auto s = str_or_none(tag)) tags.push_back(Value(*s));
        info_dict.set("tags", arr_of(tags));
    }
    const Value* nsfw = jget(post_json, "is_nsfw");
    info_dict.set("age_limit", nsfw && nsfw->is_bool()
                                   ? Value(nsfw->as_bool() ? 18 : 0) : Value());
    std::optional<Value> fallback_format;
    std::vector<Value> formats;
    auto video_url = og_search_video_url(webpage, "video url", true, nf_opts(ctx));
    std::vector<Value> entries;
    std::set<std::string> ignored_providers, unknown_providers;
    static const std::map<std::string, std::optional<std::string>> PROVIDERS = {
        {"instagram", "Instagram"}, {"vimeo", "Vimeo"}, {"youtube", "Youtube"},
        {"dailymotion", "Dailymotion"}, {"tiktok", "TikTok"},
        {"twitch_live", "TwitchStream"}, {"bandcamp", std::nullopt},
        {"soundcloud", std::nullopt}};
    Value last_video_json = Value::object({});
    for (auto& video_json : content_json) {
        auto type = jstr(video_json, "type");
        if (type != std::optional<std::string>("video") &&
            type != std::optional<std::string>("audio")) continue;
        last_video_json = video_json;
        Value media_json = jval(video_json, "media");
        if (api_only && !jstr(media_json, "url") && !jstr(video_json, "url"))
            throw ExtractorError("Failed to find video data for dashboard-only post");
        auto provider = jstr(video_json, "provider");
        if (!provider || *provider == "tumblr") {
            Value f = Value::object({});
            auto media_url = jstr(media_json, "url");
            f.set("url", S(media_url ? media_url : video_url));
            auto width = int_or_none(jval(media_json, "width"));
            if (!width) width = int_or_none(Value(og_search_property(
                {"video:width"}, webpage, std::nullopt, nf_opts(ctx)).value_or("")));
            auto height = int_or_none(jval(media_json, "height"));
            if (!height) height = int_or_none(Value(og_search_property(
                {"video:height"}, webpage, std::nullopt, nf_opts(ctx)).value_or("")));
            f.set("width", N(width));
            f.set("height", N(height));
            fallback_format = f;
            continue;
        }
        if (*provider == "spotify") {
            ignored_providers.insert(*provider);
            continue;
        }
        if (!PROVIDERS.count(*provider)) unknown_providers.insert(*provider);
        if (auto embed_url = jstr(video_json, "url"); embed_url && !embed_url->empty()) {
            std::optional<std::string> ie;
            if (PROVIDERS.count(*provider)) ie = PROVIDERS.at(*provider);
            entries.push_back(url_result(*embed_url, ie));
        }
    }
    std::optional<long long> duration;
    auto iframe_url = rx_opt(ctx,
        {"src='(https?://www\\.tumblr\\.com/video/" + blog + "/" + video_id + "/[^']+)'"},
        webpage, "iframe url");
    if (iframe_url) {
        std::string iframe = *page_dl(ctx, *iframe_url, video_id, true, std::nullopt,
                                      {{"Referer", redirect_url}});
        auto options_json = rx_group(ctx, {R"RE(data-crt-options=(["'])(?P<options>.+?)\1)RE"},
                                     iframe, "hd video url", "options");
        Value options = Value::object({});
        if (options_json) {
            auto parsed = parse_json_ie(*options_json, video_id, nullptr, false, "",
                                        true, ctx.warn);
            if (parsed) options = *parsed;
        }
        if (options.truthy()) {
            duration = int_or_none(jval(options, "duration"));
            auto hd_url = jstr(options, "hdUrl");
            if (hd_url && !hd_url->empty()) {
                std::vector<std::pair<std::string, std::string>> sources;
                auto sd_url = rx_group(ctx, {R"RE(<source[^>]+src=(["'])(?P<url>.+?)\1)RE"},
                                       iframe, "sd video url", "url");
                if (sd_url) sources.push_back({*sd_url, "sd"});
                sources.push_back({*hd_url, "hd"});
                int quality = 0;
                for (auto& [src_url, format_id] : sources) {
                    Value f = Value::object({});
                    f.set("url", Value(src_url));
                    f.set("format_id", Value(format_id));
                    f.set("height", N(int_or_none(Value(rx_opt(
                        ctx, {R"(_(\d+)\.\w+$)"}, src_url, "height").value_or("")))));
                    f.set("quality", Value(quality++));
                    formats.push_back(f);
                }
            }
        }
    }
    if (formats.empty() && fallback_format) formats.push_back(*fallback_format);
    if (!formats.empty()) {
        Value entry = info_dict;
        entry.set("formats", arr_of(formats));
        entry.set("duration", N(duration));
        std::optional<std::string> thumbnail;
        if (const Value* poster = jget(last_video_json, "poster");
            poster && poster->is_array() && !poster->as_array().empty())
            thumbnail = url_or_none(jstr(poster->as_array()[0], "url").value_or(""));
        if (!thumbnail) thumbnail = og_search_thumbnail(webpage, nf_opts(ctx));
        entry.set("thumbnail", S(thumbnail));
        entries.insert(entries.begin(), entry);
    }
    auto join_set = [](const std::set<std::string>& s) {
        std::string out;
        for (auto& x : s) { if (!out.empty()) out += ", "; out += x; }
        return out;
    };
    if (!ignored_providers.empty()) {
        if (entries.empty())
            throw ExtractorError("None of embed providers are supported: " +
                                 join_set(ignored_providers), true);
        warn_msg(ctx, "Skipped embeds from unsupported providers: " +
                      join_set(ignored_providers));
    }
    if (!unknown_providers.empty())
        warn_msg(ctx, "Unrecognized providers, please report: " + join_set(unknown_providers));
    if (entries.empty())
        raise_no_formats(ctx, "No video could be found in this post", true);
    if (entries.size() == 1) {
        Value out = info_dict;
        merge_into(out, entries[0]);
        return out;
    }
    Value out = info_dict;
    out.set("_type", Value("playlist"));
    out.set("entries", arr_of(entries));
    return out;
} IE_END

// ---- go.py (AdobePass via group91 public helpers) ----
// Deviation: per-site software_statement JWTs are NOT transcribed;
// taken from webpage config when present, else ctx.params
// "go_software_statement". Geo-bypass initialization not ported.
IE_CLASS(GoIE, "Go",
         R"(https?://(?:(?:www\.)?(?P<site>abc|freeform|disneynow|nationalgeographic)\.com/(?:tv/)?|fxnow\.(?P<site_fx>fxnetworks)\.com/)(?:video|episode|movies-and-specials)/(?P<id>[\da-f]{8}-(?:[\da-f]{4}-){3}[\da-f]{12}))") {
    auto [named, groups] = match_valid_url(url);
    std::string site = !named["site"].empty() ? named["site"] : named["site_fx"];
    std::string display_id = named["id"];
    struct SiteInfo { const char* brand; const char* requestor; const char* provider;
                      const char* resource; };
    static const std::map<std::string, SiteInfo> SITES = {
        {"abc", {"001", "dtci", "ABC", nullptr}},
        {"freeform", {"002", "ABCFamily", "ABCFamily", nullptr}},
        {"disneynow", {"011", "DisneyChannels", "DisneyChannels", "Disney"}},
        {"fxnetworks", {"025", "dtci", "fx", nullptr}},
        {"nationalgeographic", {"026", "dtci", "ngc", nullptr}}};
    const SiteInfo& site_info = SITES.at(site);
    std::string webpage = *ctx.webpage(url, display_id);
    auto global_var = [&](const std::string& name) {
        std::string escaped;
        for (char c : name) {
            if (std::string(".+*?()|[]{}^$\\").find(c) != std::string::npos) escaped += '\\';
            escaped += c;
        }
        std::string label = name;
        label.erase(std::remove(label.begin(), label.end(), '_'), label.end());
        return search_json("window\\[[\"']" + escaped + "[\"']\\]\\s*=", webpage,
                           label + " JSON", display_id, "", R"({(?s:.+)})", true,
                           std::nullopt, nullptr, ctx.warn);
    };
    Value config = global_var("__CONFIG__");
    auto global_name = jstr(config, "globalVar");
    if (!global_name) throw ExtractorError("'globalVar'");
    Value data = global_var(*global_name);
    std::optional<std::string> video_id;
    {
        const Value* layout = jpath(data, {"page", "content", "video", "layout"});
        if (layout) {
            video_id = jpstr(*layout, {"video", "id"});
            if (!video_id) video_id = jstr(*layout, "videoid");
            if (!video_id) {
                if (const Value* v = jpath(*layout, {"video", "id"})) video_id = str_or_none(*v);
            }
        }
    }
    if (!video_id) {
        video_id = rx_opt(ctx, {
            R"RE(data-(?:track-)?video[_-]id(?:_code)?=["']*((?:vdka|VDKA)\d+))RE",
            R"RE(\bvideoIdCode["']\s*:\s*["']((?:vdka|VDKA)\d+))RE"}, webpage, "video ID");
        if (!video_id) throw ExtractorError("Unable to extract video ID");
    }
    std::string brand = site_info.brand;
    auto videos_resp = json_dl(ctx,
        "http://api.contents.watchabc.go.com/vp2/ws/contents/3000/videos/" + brand +
            "/001/-1/-1/-1/" + *video_id + "/-1/-1.json",
        *video_id);
    const Value* videos = videos_resp ? jget(*videos_resp, "video") : nullptr;
    if (!videos || !videos->is_array() || videos->as_array().empty()) {
        warn_msg(ctx, "This video is DRM protected");
        throw ExtractorError("This video is DRM protected", true);
    }
    Value video_data = videos->as_array()[0];
    video_id = jstr_or_num(video_data, "id");
    auto title = jstr(video_data, "title");
    if (!video_id || !title) throw ExtractorError("Unable to extract video data");
    std::vector<Value> formats;
    Value subtitles = Value::object({});
    if (const Value* assets = jpath(video_data, {"assets", "asset"});
        assets && assets->is_array()) {
        for (auto& asset : assets->as_array()) {
            auto asset_url = jstr(asset, "value");
            if (!asset_url || asset_url->empty()) continue;
            auto format_id = jstr(asset, "format");
            auto ext = determine_ext(*asset_url);
            if (ext && *ext == "m3u8") {
                std::vector<std::pair<std::string, std::vector<std::string>>> form = {
                    {"video_id", {*video_id}},
                    {"video_type", {jstr(video_data, "type").value_or("")}},
                    {"brand", {brand}},
                    {"device", {"001"}},
                    {"app_name", {"webplayer-abc"}}};
                if (jstr(video_data, "accesslevel") == std::optional<std::string>("1")) {
                    std::optional<std::string> software_statement;
                    software_statement = jpstr(data, {"app", "config", "features", "auth",
                                                      "softwareStatement"});
                    if (!software_statement)
                        software_statement = jpstr(data, {"app", "config", "tvAuth",
                                                          "SOFTWARE_STATEMENTS", "PRODUCTION"});
                    if (!software_statement)
                        software_statement = param_str(ctx, "go_software_statement");
                    if (!software_statement)
                        throw ExtractorError("AdobePass software statement not available");
                    std::string resource = site_info.resource
                        ? site_info.resource
                        : frag91B::frag91B_adobepass_mvpd_resource(site_info.provider, *title,
                                                          *video_id, "");
                    auto auth = frag91B::frag91B_adobepass_extract_mvpd_auth(
                        ctx, url, video_id, site_info.requestor, resource,
                        *software_statement);
                    form.push_back({"token", {auth.value_or("")}});
                    form.push_back({"token_type", {"ap"}});
                    form.push_back({"adobe_requestor_id", {site_info.provider}});
                }
                auto entitlement = json_dl(ctx,
                    "https://prod.gatekeeper.us-abc.symphony.edgedatg.go.com/vp2/ws-secure/"
                    "entitlement/2020/playmanifest_secure.json",
                    *video_id, true, url_encode(form),
                    {{"Content-Type", "application/x-www-form-urlencoded"}});
                if (!entitlement) throw ExtractorError("Failed to download entitlement");
                if (const Value* errors = jpath(*entitlement, {"errors", "errors"});
                    errors && errors->is_array() && !errors->as_array().empty()) {
                    std::string messages;
                    for (auto& error : errors->as_array()) {
                        if (int_or_none(jval(error, "code")) == std::optional<long long>(1002))
                            raise_geo(ctx, jstr(error, "message").value_or(""), {"US"});
                        if (!messages.empty()) messages += ", ";
                        messages += jstr(error, "message").value_or("");
                    }
                    throw ExtractorError("Go said: " + messages, true);
                }
                auto session_key = jpstr(*entitlement, {"entitlement", "uplynkData",
                                                        "sessionKey"});
                if (!session_key) throw ExtractorError("'sessionKey'");
                std::string signed_url = *asset_url + "?" + *session_key;
                auto [fmts, subs] = m3u8_fs(ctx, signed_url, *video_id, "mp4",
                                            format_id.value_or("hls"), false);
                formats.insert(formats.end(), fmts.begin(), fmts.end());
                subtitles = subs_merge(subtitles, subs);
            } else {
                Value f = Value::object({});
                f.set("format_id", S(format_id));
                f.set("url", Value(*asset_url));
                f.set("ext", S(ext));
                if (!findall_regex(R"((?:/mp4/source/|_source\.mp4))", *asset_url).empty()) {
                    f.set("format_id", Value((format_id ? *format_id + "-" : "") + "SOURCE"));
                    f.set("quality", Value(1));
                } else {
                    auto ms = findall_regex(R"(/(\d+)x(\d+)/)", *asset_url);
                    if (!ms.empty()) {
                        auto height = int_or_none(Value(ms[0][2]));
                        f.set("format_id", Value(join_nonempty(
                            {format_id, height ? std::optional<std::string>(
                                                     std::to_string(*height) + "P")
                                               : std::nullopt})));
                        f.set("width", N(int_or_none(Value(ms[0][1]))));
                        f.set("height", N(height));
                    }
                }
                formats.push_back(f);
            }
        }
    }
    if (const Value* ccs = jpath(video_data, {"closedcaption", "src"});
        ccs && ccs->is_array()) {
        for (auto& cc : ccs->as_array()) {
            auto cc_url = jstr(cc, "value");
            if (!cc_url || cc_url->empty()) continue;
            auto ext = determine_ext(*cc_url);
            if (ext && *ext == "xml") ext = "ttml";
            std::string lang = jstr(cc, "lang").value_or("");
            Value* arr = subtitles.find(lang);
            if (!arr) { subtitles.set(lang, Value::array({})); arr = subtitles.find(lang); }
            Value s = Value::object({});
            s.set("url", Value(*cc_url));
            s.set("ext", S(ext));
            arr->as_array().push_back(s);
        }
    }
    std::vector<Value> thumbnails;
    if (const Value* thumbs = jpath(video_data, {"thumbnails", "thumbnail"});
        thumbs && thumbs->is_array()) {
        for (auto& thumbnail : thumbs->as_array()) {
            auto thumb_url = jstr(thumbnail, "value");
            if (!thumb_url || thumb_url->empty()) continue;
            Value t = Value::object({});
            t.set("url", Value(*thumb_url));
            t.set("width", N(int_or_none(jval(thumbnail, "width"))));
            t.set("height", N(int_or_none(jval(thumbnail, "height"))));
            thumbnails.push_back(t);
        }
    }
    Value out = Value::object({});
    out.set("id", Value(*video_id));
    out.set("title", Value(*title));
    auto desc = jstr(video_data, "longdescription");
    if (!desc || desc->empty()) desc = jstr(video_data, "description");
    out.set("description", S(desc));
    out.set("duration", N(int_or_none(
        jpath(video_data, {"duration", "value"}) ? *jpath(video_data, {"duration", "value"})
                                                : Value(), 1000)));
    {
        auto rating = jpstr(video_data, {"tvrating", "rating"});
        auto age = parse_age_limit(rating ? Value(*rating) : Value());
        out.set("age_limit", age ? Value(*age) : Value());
    }
    out.set("episode_number", N(int_or_none(jval(video_data, "episodenumber"))));
    out.set("series", S(jpstr(video_data, {"show", "title"})));
    out.set("season_number", N(int_or_none(
        jpath(video_data, {"season", "num"}) ? *jpath(video_data, {"season", "num"}) : Value())));
    out.set("thumbnails", arr_of(thumbnails));
    out.set("formats", arr_of(formats));
    out.set("subtitles", subtitles);
    std::optional<std::string> airdate;
    if (const Value* airdates = jpath(video_data, {"airdates", "airdate"});
        airdates && airdates->is_array() && !airdates->as_array().empty())
        airdate = str_or_none(airdates->as_array()[0]);
    out.set("timestamp", N(unified_timestamp(airdate.value_or(""))));
    return out;
} IE_END

// ---- goplay.py ----
// Deviation: AWS SRP login not ported; id token from ctx.params
// "goplay_id_token" (required, else login required). Geo headers omitted.
void goplay_find_meta(const Value& v, const std::string& path,
                      std::optional<Value>& found) {
    if (found) return;
    if (v.is_object()) {
        for (auto& kv : v.as_object()) {
            if ((kv.first == "video" || kv.first == "meta") && kv.second.is_object() &&
                jstr(kv.second, "path") == std::optional<std::string>(path)) {
                found = kv.second;
                return;
            }
            goplay_find_meta(kv.second, path, found);
            if (found) return;
        }
    } else if (v.is_array()) {
        for (auto& item : v.as_array()) {
            goplay_find_meta(item, path, found);
            if (found) return;
        }
    }
}
void goplay_collect_playlists(const Value& v, std::vector<Value>& out) {
    if (v.is_object()) {
        for (auto& kv : v.as_object()) {
            if (kv.first == "playlists" && kv.second.is_array()) {
                for (auto& item : kv.second.as_array())
                    if (item.is_object()) out.push_back(item);
            }
            goplay_collect_playlists(kv.second, out);
        }
    } else if (v.is_array()) {
        for (auto& item : v.as_array()) goplay_collect_playlists(item, out);
    }
}
IE_CLASS(GoPlayIE, "play.tv",
         R"(https?://(?:www\.)?play\.tv/video/(?:[^/?#]+/[^/?#]+/)?(?P<id>[^/#]+))") {
    std::string display_id = *match_id(url);
    auto id_token = param_str(ctx, "goplay_id_token");
    if (!id_token) raise_login(ctx);
    std::string webpage = *ctx.webpage(url, display_id);
    Value nextjs_data = search_nextjs_v13_data(webpage, display_id, true, ctx.warn);
    std::string path = url;
    {
        auto pos = path.find("://");
        if (pos != std::string::npos) {
            auto slash = path.find('/', pos + 3);
            path = slash == std::string::npos ? "/" : path.substr(slash);
        }
        auto q = path.find_first_of("?#");
        if (q != std::string::npos) path = path.substr(0, q);
    }
    std::optional<Value> meta_opt;
    goplay_find_meta(nextjs_data, path, meta_opt);
    if (!meta_opt) throw ExtractorError("Unable to extract video metadata");
    Value meta = *meta_opt;
    auto video_id = jstr_or_num(meta, "uuid");
    if (!video_id) throw ExtractorError("'uuid'");
    Value info_dict = Value::object({});
    info_dict.set("title", S(str_or_none(jval(meta, "title"))));
    auto desc = str_or_none(jval(meta, "description"));
    info_dict.set("description", desc ? Value(trim(*desc)) : Value());
    if (jpstr(meta, {"program", "subtype"}) != std::optional<std::string>("movie")) {
        std::vector<Value> playlists;
        goplay_collect_playlists(nextjs_data, playlists);
        for (auto& season_data : playlists) {
            const Value* episode_data = nullptr;
            if (const Value* videos = jget(season_data, "videos");
                videos && videos->is_array()) {
                for (auto& v : videos->as_array()) {
                    if (jstr_or_num(v, "videoId") == video_id) { episode_data = &v; break; }
                }
            }
            if (!episode_data) continue;
            auto season_number = int_or_none(jval(season_data, "season"));
            info_dict.set("episode", S(str_or_none(jval(*episode_data, "episodeTitle"))));
            info_dict.set("episode_number",
                          N(int_or_none(jval(*episode_data, "episodeNumber"))));
            info_dict.set("season_number", N(season_number));
            std::optional<std::string> series;
            if (auto title = jstr(info_dict, "title")) {
                series = rx_opt(ctx,
                    {"^(.+)? - S" + (season_number ? std::to_string(*season_number)
                                                    : std::string("None")) + " - "},
                    *title, "series");
            }
            info_dict.set("series", S(series));
            break;
        }
    }
    auto api = json_dl(ctx, "https://api.play.tv/web/v1/videos/long-form/" + *video_id,
                       *video_id, true, std::nullopt,
                       {{"Authorization", "Bearer " + *id_token}});
    if (!api) throw ExtractorError("Failed to download video data");
    std::vector<Value> formats;
    Value subtitles = Value::object({});
    if (jget(*api, "manifestUrls")) {
        auto hls = jpstr(*api, {"manifestUrls", "hls"});
        if (!hls) throw ExtractorError("'hls'");
        auto [fmts, subs] = m3u8_fs(ctx, *hls, *video_id, "mp4", "HLS");
        formats = fmts; subtitles = subs;
    } else {
        if (!jget(*api, "ssai")) throw ExtractorError("expecting Google SSAI stream");
        auto content_source_id = jpstr(*api, {"ssai", "contentSourceID"});
        auto ssai_video_id = jpstr(*api, {"ssai", "videoID"});
        if (!content_source_id || !ssai_video_id) throw ExtractorError("Invalid SSAI data");
        auto dai = json_dl(ctx,
            "https://dai.google.com/ondemand/dash/content/" + *content_source_id +
                "/vid/" + *ssai_video_id + "/streams",
            *video_id, true, std::string("{\"api-key\":\"null\"}"),
            {{"content-type", "application/json"}});
        auto stream_manifest = dai ? jstr(*dai, "stream_manifest") : std::nullopt;
        if (!stream_manifest) throw ExtractorError("'stream_manifest'");
        ManifestDeps deps = ctx.manifest_deps();
        ManifestOpts opts;
        auto periods = extract_mpd_periods(ctx.fetch, *stream_manifest, *video_id, deps, opts);
        std::vector<MpdPeriod> kept;
        for (auto& p : periods)
            if (!contains(p.id, "-ad-")) kept.push_back(p);
        auto [fmts, subs] = merge_mpd_periods(kept);
        formats = fmts; subtitles = subs;
    }
    info_dict.set("id", Value(*video_id));
    info_dict.set("formats", arr_of(formats));
    info_dict.set("subtitles", subtitles);
    return info_dict;
} IE_END

// ---- generic.py: GenericIE (PARTIAL) ----
// Implemented: scheme fixups/default_search, smuggled force_videoid/
// to_generic/referer, direct media/manifest links with content sniffing,
// embed delegation via find_extractor, JWPlayer, JSON-LD (simplified),
// HTML5 entries, og/twitter/file regexes, meta refresh, RSS entries.
// NOT ported (deviation): impersonation/Cloudflare, Content-Type and
// Last-Modified header handling, KVS/video.js players, most site-specific
// embed regexes, _extra_manifest_info details beyond live detection.
bool generic_known_ext(const std::string& ext) {
    static const std::set<std::string> KNOWN = {
        "mp4", "mkv", "webm", "avi", "mov", "flv", "wmv", "mpg", "mpeg", "m4v",
        "3gp", "ts", "m2ts", "vob", "ogv", "f4v", "rm", "rmvb", "asf",
        "mp3", "m4a", "aac", "ogg", "opus", "flac", "wav", "wma", "aiff",
        "m3u8", "mpd", "smil", "f4m", "ism", "xspf", "rss"};
    return KNOWN.count(lower_str(ext)) > 0;
}
Value generic_direct(ExtractContext& ctx, const std::string& url,
                     const std::string& video_id, const std::optional<std::string>& ext) {
    Value info = Value::object({});
    info.set("id", Value(video_id));
    info.set("title", Value(video_id));
    info.set("url", Value(url));
    info.set("ext", S(ext));
    info.set("direct", Value(true));
    return info;
}
IE_CLASS(GenericIE, "generic", R"(.*)") {
    auto [clean_url, smuggled_opt] = unsmuggle_url(url);
    Value smuggled = smuggled_opt.value_or(Value::object({}));
    std::string work_url = clean_url;
    // Scheme fixups
    if (starts(work_url, "//")) work_url = "https:" + work_url;
    bool has_scheme = !findall_regex(R"(^[a-zA-Z][\w+.-]*:)", work_url).empty();
    if (!has_scheme) {
        auto default_search = param_str(ctx, "default_search").value_or("fixup_error");
        if (default_search == "auto" || default_search == "ytsearch" ||
            starts(default_search, "ytsearch")) {
            return url_result("ytsearch:" + work_url, "YoutubeSearch");
        }
        if (contains(work_url, ".") && !contains(work_url, " "))
            work_url = "https://" + work_url;
        else
            throw UnsupportedError(url);
    }
    if (starts(work_url, "ytsearch:")) return url_result(work_url, "YoutubeSearch");
    std::string video_id = jstr(smuggled, "force_videoid").value_or(generic_id(work_url));
    auto ext = determine_ext(work_url);
    bool is_manifest = ext && (*ext == "m3u8" || *ext == "mpd" || *ext == "smil" ||
                               *ext == "f4m" || *ext == "ism" || *ext == "xspf" ||
                               *ext == "rss");
    std::map<std::string, std::string> headers;
    if (auto ref = jstr(smuggled, "referer")) headers["Referer"] = *ref;
    if (ext && generic_known_ext(*ext) && !is_manifest)
        return generic_direct(ctx, work_url, video_id, ext);
    // Fetch content (manifest or webpage) and sniff.
    FetchResult page = request_webpage(ctx.fetch, work_url, video_id, std::nullopt,
                                       false, std::nullopt, headers, {})
                           .value_or(FetchResult{});
    std::string content = page.content;
    std::string final_url = page.final_url.empty() ? work_url : page.final_url;
    if (content.empty() && !is_manifest) {
        if (ext && generic_known_ext(*ext)) return generic_direct(ctx, work_url, video_id, ext);
        throw ExtractorError("Unable to download webpage");
    }
    std::string trimmed = trim(content);
    bool sniff_m3u8 = starts(trimmed, "#EXTM3U");
    bool sniff_xml = starts(trimmed, "<?xml") || starts(trimmed, "<MPD") ||
                     starts(trimmed, "<smil") || starts(trimmed, "<rss") ||
                     starts(trimmed, "<feed");
    if (is_manifest || sniff_m3u8 || sniff_xml) {
        std::string manifest_ext = ext.value_or(sniff_m3u8 ? "m3u8" : "mpd");
        std::vector<Value> formats;
        Value subtitles = Value::object({});
        if (manifest_ext == "m3u8" || sniff_m3u8) {
            auto [fmts, subs] = m3u8_fs(ctx, final_url, video_id, "mp4");
            formats = fmts; subtitles = subs;
        } else if (manifest_ext == "mpd") {
            auto [fmts, subs] = mpd_fs(ctx, final_url, video_id);
            formats = fmts; subtitles = subs;
        } else if (manifest_ext == "smil") {
            formats = ctx.smil_formats(final_url, video_id);
        } else if (manifest_ext == "f4m") {
            formats = ctx.f4m_formats(final_url, video_id);
        } else if (manifest_ext == "ism") {
            formats = ctx.ism_formats(final_url, video_id);
        } else if (manifest_ext == "rss" || contains(trimmed, "<rss")) {
            std::vector<Value> entries;
            for (auto& m : findall_regex(R"RE(<enclosure[^>]+url=["']([^"']+)["'])RE", content))
                entries.push_back(url_result(m[1], std::nullopt, std::nullopt,
                                             std::nullopt, true));
            for (auto& m : findall_regex(R"RE(<link>(https?://[^<]+)</link>)RE", content))
                entries.push_back(url_result(m[1]));
            if (!entries.empty())
                return playlist_result(arr_of(entries), video_id, video_id);
        }
        if (!formats.empty()) {
            Value info = Value::object({});
            info.set("id", Value(video_id));
            info.set("title", Value(video_id));
            info.set("formats", arr_of(formats));
            info.set("subtitles", subtitles);
            bool live = contains(content, "#EXT-X-ENDLIST") == false && sniff_m3u8;
            if (live) info.set("live_status", Value("is_live"));
            return info;
        }
        if (ext && generic_known_ext(*ext))
            return generic_direct(ctx, work_url, video_id, ext);
    }
    std::string webpage = content;
    // Meta refresh
    if (auto refresh = rx_opt(ctx, {
            R"RE((?i)<meta[^>]+http-equiv=["']refresh["'][^>]+content=["'][^"']*url=([^"']+)["'])RE"},
            webpage, "meta refresh")) {
        auto joined = urljoin(final_url, trim(*refresh));
        if (joined && *joined != final_url) return url_result(*joined);
    }
    std::string title = generic_title(final_url, webpage).value_or(video_id);
    // JWPlayer
    {
        Value jw = extract_jwplayer_data(webpage, video_id, false, std::nullopt,
                                         std::nullopt, final_url, ctx.manifests, ctx.warn);
        if (jw.is_object() && jw.truthy() &&
            (jget(jw, "formats") || jget(jw, "entries"))) {
            if (!jget(jw, "id")) jw.set("id", Value(video_id));
            if (!jget(jw, "title")) jw.set("title", Value(title));
            return jw;
        }
    }
    // JSON-LD
    {
        Value ld = json_ld_simple(ctx, webpage, video_id);
        if (ld.truthy()) {
            ld.set("id", Value(video_id));
            if (!jget(ld, "title")) ld.set("title", Value(title));
            // contentUrl handled below via og/file search; keep metadata
            if (auto content_url = rx_opt(ctx, {R"RE("contentUrl"\s*:\s*"([^"]+)")RE"},
                                          webpage, "contentUrl")) {
                Value f = Value::object({});
                f.set("url", Value(*content_url));
                ld.set("formats", Value::array({f}));
                return ld;
            }
        }
    }
    // HTML5 entries
    {
        auto entries = ctx.html5_entries(final_url, webpage, video_id);
        if (!entries.empty()) {
            if (entries.size() == 1) {
                Value entry = entries[0];
                if (!jget(entry, "id")) entry.set("id", Value(video_id));
                if (!jget(entry, "title")) entry.set("title", Value(title));
                return entry;
            }
            return playlist_result(arr_of(entries), video_id, title);
        }
    }
    // Embed delegation: iframe/embed/a URLs handled by other extractors
    {
        std::vector<Value> entries;
        std::set<std::string> seen;
        std::vector<std::string> candidates;
        for (auto& m : findall_regex(
                 R"RE(<(?:iframe|embed)[^>]+src=(["'])(.+?)\1)RE", webpage))
            candidates.push_back(m[2]);
        for (auto& m : findall_regex(R"RE(<a[^>]+href=(["'])(https?://.+?)\1)RE", webpage))
            candidates.push_back(m[2]);
        for (auto& cand : candidates) {
            auto joined = urljoin(final_url, unescape_html(cand));
            if (!joined || seen.count(*joined)) continue;
            seen.insert(*joined);
            if (*joined == final_url) continue;
            InfoExtractor* ie = find_extractor(*joined);
            if (!ie) continue;
            std::string key = ie->ie_key();
            if (key == "generic" || key == "UnsupportedURL") continue;
            entries.push_back(url_result(*joined, key, std::nullopt, std::nullopt, true));
        }
        if (!entries.empty()) {
            if (entries.size() == 1) {
                Value entry = entries[0];
                entry.set("title", Value(title));
                return entry;
            }
            return playlist_result(arr_of(entries), video_id, title);
        }
    }
    // og:video / twitter player / file regexes
    std::vector<std::string> media_urls;
    if (auto og_video = og_search_video_url(webpage, "video url", true, nf_opts(ctx)))
        media_urls.push_back(*og_video);
    for (auto& m : findall_regex(
             R"RE((?:file|source|src|url)\s*[:=]\s*["'](https?://[^"']+\.(?:mp4|webm|m3u8|mpd|mp3|m4a)(?:\?[^"']*)?)["'])RE",
             webpage))
        media_urls.push_back(m[1]);
    std::vector<Value> formats;
    Value subtitles = Value::object({});
    std::set<std::string> seen_media;
    for (auto& media_url : media_urls) {
        auto joined = urljoin(final_url, unescape_html(media_url));
        if (!joined || seen_media.count(*joined)) continue;
        seen_media.insert(*joined);
        auto media_ext = determine_ext(*joined);
        if (media_ext && *media_ext == "m3u8") {
            auto [fmts, subs] = m3u8_fs(ctx, *joined, video_id, "mp4",
                                         std::nullopt, false);
            formats.insert(formats.end(), fmts.begin(), fmts.end());
            subtitles = subs_merge(subtitles, subs);
        } else if (media_ext && *media_ext == "mpd") {
            auto [fmts, subs] = mpd_fs(ctx, *joined, video_id, std::nullopt, false);
            formats.insert(formats.end(), fmts.begin(), fmts.end());
            subtitles = subs_merge(subtitles, subs);
        } else {
            Value f = Value::object({});
            f.set("url", Value(*joined));
            f.set("ext", S(media_ext));
            formats.push_back(f);
        }
    }
    if (!formats.empty()) {
        Value info = Value::object({});
        info.set("id", Value(video_id));
        info.set("title", Value(title));
        info.set("formats", arr_of(formats));
        info.set("subtitles", subtitles);
        info.set("thumbnail", S(og_search_thumbnail(webpage, nf_opts(ctx))));
        info.set("description", S(og_search_description(webpage, nf_opts(ctx))));
        return info;
    }
    throw UnsupportedError(url);
} IE_END

// ---- youtube/_tab.py: YoutubePlaylistIE (PARTIAL) ----
// Deviation: suitable() override (reject when YoutubeTab matches or a
// v= query is present) cannot be expressed; YoutubeTab itself is not
// ported, delegation is by name only.
IE_CLASS(YoutubePlaylistIE, "YoutubePlaylist", R"RE((?:(?:https?://)?(?:\w+\.)?(?:(?:youtube(?:kids)?\.com|(?:www\.)?redirect\.invidious\.io|(?:(?:www|dev)\.)?invidio\.us|(?:www\.)?invidious\.pussthecat\.org|(?:www\.)?invidious\.zee\.li|(?:www\.)?invidious\.ethibox\.fr|(?:www\.)?iv\.ggtyler\.dev|(?:www\.)?inv\.vern\.i2p|(?:www\.)?am74vkcrjp2d5v36lcdqgsj2m6x36tbrkhsruoegwfcizzabnfgf5zyd\.onion|(?:www\.)?inv\.riverside\.rocks|(?:www\.)?invidious\.silur\.me|(?:www\.)?inv\.bp\.projectsegfau\.lt|(?:www\.)?invidious\.g4c3eya4clenolymqbpgwz3q3tawoxw56yhzk4vugqrl6dtu3ejvhjid\.onion|(?:www\.)?invidious\.slipfox\.xyz|(?:www\.)?invidious\.esmail5pdn24shtvieloeedh7ehz3nrwcdivnfhfcedl7gf4kwddhkqd\.onion|(?:www\.)?inv\.vernccvbvyi5qhfzyqengccj7lkove6bjot2xhh5kajhwvidqafczrad\.onion|(?:www\.)?invidious\.tiekoetter\.com|(?:www\.)?iv\.odysfvr23q5wgt7i456o5t3trw2cw5dgn56vbjfbq2m7xsc5vqbqpcyd\.onion|(?:www\.)?invidious\.nerdvpn\.de|(?:www\.)?invidious\.weblibre\.org|(?:www\.)?inv\.odyssey346\.dev|(?:www\.)?invidious\.dhusch\.de|(?:www\.)?iv\.melmac\.space|(?:www\.)?watch\.thekitty\.zone|(?:www\.)?invidious\.privacydev\.net|(?:www\.)?ng27owmagn5amdm7l5s3rsqxwscl5ynppnis5dqcasogkyxcfqn7psid\.onion|(?:www\.)?invidious\.drivet\.xyz|(?:www\.)?vid\.priv\.au|(?:www\.)?euxxcnhsynwmfidvhjf6uzptsmh4dipkmgdmcmxxuo7tunp3ad2jrwyd\.onion|(?:www\.)?inv\.vern\.cc|(?:www\.)?invidious\.esmailelbob\.xyz|(?:www\.)?invidious\.sethforprivacy\.com|(?:www\.)?yt\.oelrichsgarcia\.de|(?:www\.)?yt\.artemislena\.eu|(?:www\.)?invidious\.flokinet\.to|(?:www\.)?invidious\.baczek\.me|(?:www\.)?y\.com\.sb|(?:www\.)?invidious\.epicsite\.xyz|(?:www\.)?invidious\.lidarshield\.cloud|(?:www\.)?yt\.funami\.tech|(?:www\.)?invidious\.3o7z6yfxhbw7n3za4rss6l434kmv55cgw2vuziwuigpwegswvwzqipyd\.onion|(?:www\.)?osbivz6guyeahrwp2lnwyjk2xos342h4ocsxyqrlaopqjuhwn2djiiyd\.onion|(?:www\.)?u2cvlit75owumwpy4dj2hsmvkq7nvrclkpht7xgyye2pyoxhpmclkrad\.onion|(?:(?:www|no)\.)?invidiou\.sh|(?:(?:www|fi)\.)?invidious\.snopyta\.org|(?:www\.)?invidious\.kabi\.tk|(?:www\.)?invidious\.mastodon\.host|(?:www\.)?invidious\.zapashcanon\.fr|(?:www\.)?(?:invidious(?:-us)?|piped)\.kavin\.rocks|(?:www\.)?invidious\.tinfoil-hat\.net|(?:www\.)?invidious\.himiko\.cloud|(?:www\.)?invidious\.reallyancient\.tech|(?:www\.)?invidious\.tube|(?:www\.)?invidiou\.site|(?:www\.)?invidious\.site|(?:www\.)?invidious\.xyz|(?:www\.)?invidious\.nixnet\.xyz|(?:www\.)?invidious\.048596\.xyz|(?:www\.)?invidious\.drycat\.fr|(?:www\.)?inv\.skyn3t\.in|(?:www\.)?tube\.poal\.co|(?:www\.)?tube\.connect\.cafe|(?:www\.)?vid\.wxzm\.sx|(?:www\.)?vid\.mint\.lgbt|(?:www\.)?vid\.puffyan\.us|(?:www\.)?yewtu\.be|(?:www\.)?yt\.elukerio\.org|(?:www\.)?yt\.lelux\.fi|(?:www\.)?invidious\.ggc-project\.de|(?:www\.)?yt\.maisputain\.ovh|(?:www\.)?ytprivate\.com|(?:www\.)?invidious\.13ad\.de|(?:www\.)?invidious\.toot\.koeln|(?:www\.)?invidious\.fdn\.fr|(?:www\.)?watch\.nettohikari\.com|(?:www\.)?invidious\.namazso\.eu|(?:www\.)?invidious\.silkky\.cloud|(?:www\.)?invidious\.exonip\.de|(?:www\.)?invidious\.riverside\.rocks|(?:www\.)?invidious\.blamefran\.net|(?:www\.)?invidious\.moomoo\.de|(?:www\.)?ytb\.trom\.tf|(?:www\.)?yt\.cyberhost\.uk|(?:www\.)?kgg2m7yk5aybusll\.onion|(?:www\.)?qklhadlycap4cnod\.onion|(?:www\.)?axqzx4s6s54s32yentfqojs3x5i7faxza6xo3ehd4bzzsg2ii4fv2iid\.onion|(?:www\.)?c7hqkpkpemu6e7emz5b4vyz7idjgdvgaaa3dyimmeojqbgpea3xqjoid\.onion|(?:www\.)?fz253lmuao3strwbfbmx46yu7acac2jz27iwtorgmbqlkurlclmancad\.onion|(?:www\.)?invidious\.l4qlywnpwqsluw65ts7md3khrivpirse744un3x7mlskqauz5pyuzgqd\.onion|(?:www\.)?owxfohz4kjyv25fvlqilyxast7inivgiktls3th44jhk3ej3i7ya\.b32\.i2p|(?:www\.)?4l2dgddgsrkf2ous66i6seeyi6etzfgrue332grh2n7madpwopotugyd\.onion|(?:www\.)?w6ijuptxiku4xpnnaetxvnkc5vqcdu7mgns2u77qefoixi63vbvnpnqd\.onion|(?:www\.)?kbjggqkzv65ivcqj6bumvp337z6264huv5kpkwuv6gu5yjiskvan7fad\.onion|(?:www\.)?grwp24hodrefzvjjuccrkw3mjq4tzhaaq32amf33dzpmuxe7ilepcmad\.onion|(?:www\.)?hpniueoejy4opn7bc4ftgazyqjoeqwlvh2uiku2xqku6zpoa4bf5ruid\.onion|(?:www\.)?piped\.kavin\.rocks|(?:www\.)?piped\.tokhmi\.xyz|(?:www\.)?piped\.syncpundit\.io|(?:www\.)?piped\.mha\.fi|(?:www\.)?watch\.whatever\.social|(?:www\.)?piped\.garudalinux\.org|(?:www\.)?piped\.rivo\.lol|(?:www\.)?piped-libre\.kavin\.rocks|(?:www\.)?yt\.jae\.fi|(?:www\.)?piped\.mint\.lgbt|(?:www\.)?il\.ax|(?:www\.)?piped\.esmailelbob\.xyz|(?:www\.)?piped\.projectsegfau\.lt|(?:www\.)?piped\.privacydev\.net|(?:www\.)?piped\.palveluntarjoaja\.eu|(?:www\.)?piped\.smnz\.de|(?:www\.)?piped\.adminforge\.de|(?:www\.)?watch\.whatevertinfoil\.de|(?:www\.)?piped\.qdi\.fi|(?:(?:www|cf)\.)?piped\.video|(?:www\.)?piped\.aeong\.one|(?:www\.)?piped\.moomoo\.me|(?:www\.)?piped\.chauvet\.pro|(?:www\.)?watch\.leptons\.xyz|(?:www\.)?pd\.vern\.cc|(?:www\.)?piped\.hostux\.net|(?:www\.)?piped\.lunar\.icu|(?:www\.)?hyperpipe\.surge\.sh|(?:www\.)?hyperpipe\.esmailelbob\.xyz|(?:www\.)?listen\.whatever\.social|(?:www\.)?music\.adminforge\.de)/.*?\?.*?\blist=)?(?P<id>(?:(?:PL|LL|EC|UU|FL|RD|UL|TL|PU|OLAK5uy_)[0-9A-Za-z-_]{10,}|RDMM|WL|LL|LM))))RE") {
    auto [named, groups] = match_valid_url(url);
    std::string playlist_id = named["id"];
    bool is_music_url = contains(url, "music.youtube.com/");
    QueryParams qs = parse_qs(url);
    std::string query;
    for (auto& item : qs.items) {
        for (auto& v : item.second) {
            if (!query.empty()) query += "&";
            query += item.first + "=" + v;
        }
    }
    if (query.empty()) query = "list=" + playlist_id;
    std::string tab_url = "https://www.youtube.com/playlist?" + query;
    if (is_music_url) {
        Value sm = Value::object({});
        sm.set("is_music_url", Value(true));
        tab_url = smuggle_url(tab_url, sm);
    }
    return url_result(tab_url, "YoutubeTab", playlist_id);
} IE_END

}  // namespace
void register_final117_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out) {
    out.push_back(std::make_shared<LecturioIE>());
    out.push_back(std::make_shared<LecturioCourseIE>());
    out.push_back(std::make_shared<LecturioDeCourseIE>());
    out.push_back(std::make_shared<KalturaIE>());
    out.push_back(std::make_shared<OdnoklassnikiIE>());
    out.push_back(std::make_shared<RedditIE>());
    out.push_back(std::make_shared<RTPIE>());
    out.push_back(std::make_shared<SlidesLiveIE>());
    out.push_back(std::make_shared<StagePlusVODConcertIE>());
    out.push_back(std::make_shared<TheChosenGroupIE>());
    out.push_back(std::make_shared<TumblrIE>());
    out.push_back(std::make_shared<GoIE>());
    out.push_back(std::make_shared<GoPlayIE>());
    out.push_back(std::make_shared<YoutubePlaylistIE>());
    out.push_back(std::make_shared<GenericIE>());
}
}  // namespace ytdlp
