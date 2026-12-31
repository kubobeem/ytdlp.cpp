// See extractors_youtube_search.hpp for deviations.
#include "extractors_youtube_search.hpp"
#include <algorithm>
#include <cctype>
#include <set>
#include <string>
#include <utility>
#include <vector>
#include "extractor_common.hpp"
#include "extractor_search.hpp"
#include "utils_errors.hpp"
#include "utils_url.hpp"
#include "youtube_base.hpp"
#include "youtube_tab.hpp"
namespace ytdlp {
namespace {
std::string lower(std::string s){for(auto&c:s)c=std::tolower((unsigned char)c);return s;}
const Value* dig(const Value* v, std::initializer_list<const char*> ks){
  for(auto k:ks){ if(!v) return nullptr; v=v->find(k);} return v;}
std::string digs(const Value* v, std::initializer_list<const char*> ks){
  auto p=dig(v,ks); return p&&p->is_string()?p->as_string():"";}
Value empty_playlist(const std::string& id,const std::string& title){
  return playlist_result(Value::array({}),id,title,std::nullopt,false,
                         Value::object({}));
}
// Pinned INNERTUBE_CLIENTS defaults for web / web_music
// (_base.py); see header for the _download_ytcfg deviation.
Value default_ytcfg(bool music){
  Value client=Value::object({
    {"clientName",Value(music?"WEB_REMIX":"WEB")},
    {"clientVersion",Value(music?"1.20260707.12.00"
                                 :"2.20260708.00.00")}});
  Value context=Value::object({{"client",client}});
  return Value::object({
    {"INNERTUBE_HOST",
     Value(music?"music.youtube.com":"www.youtube.com")},
    {"INNERTUBE_CONTEXT",context},
    {"INNERTUBE_CONTEXT_CLIENT_NAME",Value(music?67:1)}});
}
// YoutubeTabBaseInfoExtractor._search_results: POST
// youtubei/v1/search, yield _extract_entries per page, merge
// the continuation query into data for the next page
// (data.update(continuation_list[0])) until none is returned.
// limit < 0 means all pages (upstream islice laziness becomes
// an early stop once limit entries are collected).
std::vector<Value> search_entries(
    ExtractContext& ctx,const std::string& query,
    const std::optional<std::string>& params,bool music,
    long long limit){
  Value ytcfg=default_ytcfg(music);
  std::string host=youtube_select_api_hostname(
      ctx.params,std::nullopt,
      music?"music.youtube.com":"www.youtube.com");
  Value data=youtube_search_request_data(query,params.value_or(""));
  std::optional<Value> continuation;
  std::optional<Value> prev;
  std::set<std::string> seen_tokens;
  std::vector<Value> out;
  for(int page=1;;++page){
    if(continuation){
      std::string token=continuation->get_string("continuation");
      if(!token.empty()&&!seen_tokens.insert(token).second){
        if(ctx.warn) ctx.warn(
            "Detected YouTube feed looping - assuming end of feed.");
        break;
      }
      for(auto&[k,v]:continuation->as_object()) data.set(k,v);
    }
    Value body=Value::object({});
    body.set("context",youtube_extract_context(
        ytcfg,youtube_preferred_lang(ctx.params).value_or("en")));
    for(auto&[k,v]:data.as_object()) body.set(k,v);
    FetchRequest req;
    req.url="https://"+host+"/youtubei/v1/search";
    req.video_id="query \""+query+"\" page "+std::to_string(page);
    req.data=body.dump();
    req.query={{"prettyPrint","false"}};
    auto visitor=youtube_resolve_visitor_data(
        ctx.params,prev?std::vector<Value>{*prev}
                        :std::vector<Value>{});
    req.headers=youtube_generate_api_headers(ctx.params,ytcfg,
                                             visitor,host);
    req.headers["Content-Type"]="application/json";
    std::optional<FetchResult> res;
    try{ if(ctx.fetch) res=ctx.fetch(req); }
    catch(...){ res=std::nullopt; }
    if(!res||res->failed)
      throw ExtractorError("Unable to download API page");
    Value response;
    try{ response=parse_json(res->content); }
    catch(...){ throw ExtractorError("Unable to download API page"); }
    if(!response.is_object())
      throw ExtractorError("Unable to download API page");
    auto alerts=youtube_extract_and_report_alerts(response);
    if(ctx.warn)
      for(auto&w:alerts.warnings) ctx.warn(w);
    if(alerts.error) throw ExtractorError(*alerts.error);
    prev=response;
    auto entries=youtube_search_entries_from_response(
        response,continuation);
    for(auto&e:entries){
      if(limit>=0&&(long long)out.size()>=limit) break;
      out.push_back(e);
    }
    if(limit>=0&&(long long)out.size()>=limit) break;
    if(!continuation) break;
  }
  return out;
}
Value search_playlist(ExtractContext& ctx,const std::string& query,
                      const std::optional<std::string>& params,
                      bool music,const std::string& title){
  auto entries=search_entries(ctx,query,params,music,-1);
  Value arr=Value::array({});
  for(auto&e:entries) arr.as_array().push_back(e);
  // params is an internal request parameter, not an info key.
  Value extra=Value::object({});
  return playlist_result(arr,title,title,std::nullopt,false,extra);
}
std::string query_of(const std::string& url){
  auto qs=parse_qs(url);
  const auto* q=qs.get("search_query");
  if(!q||q->empty()) q=qs.get("q");
  return (q&&!q->empty())?q->front():"";
}
std::optional<std::string> sp_of(const std::string& url){
  auto qs=parse_qs(url); const auto* sp=qs.get("sp");
  if(sp&&!sp->empty()&&!sp->front().empty()) return sp->front();
  return std::nullopt;
}

class YoutubeSearchIE : public SearchInfoExtractor {
public:
  std::string ie_key() const override { return "YoutubeSearch"; }
  std::string search_key() const override { return "ytsearch"; }
  // _SEARCH_PARAMS = 'EgIQAfABAQ==' (videos only), default
  // client 'web' (YoutubeTabBaseInfoExtractor._search_results).
  // It is an internal request parameter upstream, not an
  // info-dict key, so it is not surfaced in the result.
  std::vector<Value> search_results(const std::string& query,
                                    ExtractContext& ctx,
                                    long long limit) override {
    return search_entries(ctx,query,
                          std::string("EgIQAfABAQ=="),false,limit);
  }
};
class YoutubeSearchURLIE : public InfoExtractor {
public:
  std::string ie_key() const override { return "YoutubeSearchURL"; }
  std::string valid_url() const override {
    return R"(https?://(?:www\.)?youtube\.com/(?:results|search)\?([^#]+&)?(?:search_query|q)=(?:[^&]+)(?:[&#]|$))";
  }
  Value real_extract(const std::string& url, ExtractContext& ctx) override {
    auto q=query_of(url);
    return search_playlist(ctx,q,sp_of(url),false,q);
  }
};
class YoutubeMusicSearchURLIE : public InfoExtractor {
public:
  std::string ie_key() const override { return "YoutubeMusicSearchURL"; }
  std::string valid_url() const override {
    return R"(https?://music\.youtube\.com/search\?([^#]+&)?(?:search_query|q)=(?:[^&]+)(?:[&#]|$))";
  }
  Value real_extract(const std::string& url, ExtractContext& ctx) override {
    static const std::vector<std::pair<std::string,std::string>> kSections={
      {"albums","EgWKAQIYAWoKEAoQAxAEEAkQBQ=="},
      {"artists","EgWKAQIgAWoKEAoQAxAEEAkQBQ=="},
      {"community playlists","EgeKAQQoAEABagoQChADEAQQCRAF"},
      {"featured playlists","EgeKAQQoADgBagwQAxAJEAQQDhAKEAU=="},
      {"songs","EgWKAQIIAWoKEAoQAxAEEAkQBQ=="},
      {"videos","EgWKAQIQAWoKEAoQAxAEEAkQBQ=="}};
    auto q=query_of(url); auto params=sp_of(url);
    std::optional<std::string> section;
    if(params){
      section=params;
      for(auto&[k,v]:kSections) if(v==*params) section=k;
    }else{
      auto pos=url.find('#');
      std::string frag=pos==std::string::npos?"":url.substr(pos+1);
      if(auto hash=frag.find('#');hash!=std::string::npos) frag.erase(hash);
      std::string sec=lower(url_unquote_plus(frag));
      for(auto&[k,v]:kSections) if(k==sec){section=k;params=v;}
    }
    std::string title=section?q+" - "+*section:q;  // join_nonempty
    return search_playlist(ctx,q,params,true,title);
  }
};
class YoutubeNotificationsIE : public InfoExtractor {
public:
  std::string ie_key() const override { return "YoutubeNotifications"; }
  std::string valid_url() const override { return R"(:ytnotif(?:ication)?s?)"; }
  Value real_extract(const std::string&, ExtractContext&) override {
    return empty_playlist("notifications","notifications");
  }
};
}  // namespace

std::optional<Value> youtube_parse_notification_renderer(const Value& n){
  std::string video_id=digs(&n,{"navigationEndpoint","watchEndpoint","videoId"});
  std::string url="https://www.youtube.com/watch?v="+video_id;
  std::string channel_id;
  if(video_id.empty()){
    const Value* browse=dig(&n,{"navigationEndpoint","browseEndpoint"});
    std::string bid=browse?digs(browse,{"browseId"}):"";
    // ucid_or_none: UC + 22 chars of [0-9A-Za-z_-]
    bool ok=bid.size()==24&&bid.rfind("UC",0)==0&&
      std::all_of(bid.begin()+2,bid.end(),[](char c){
        return std::isalnum((unsigned char)c)||c=='_'||c=='-';});
    if(ok) channel_id=bid;
    std::string canon=browse?digs(browse,{"canonicalBaseUrl"}):"";
    std::string post_id;
    auto p=canon.find("/post/");
    if(p!=std::string::npos) post_id=canon.substr(p+6);
    if(channel_id.empty()||post_id.empty()) return std::nullopt;
    url="https://www.youtube.com/channel/"+channel_id+"/community?lb="+post_id;
  }
  std::string channel;
  if(auto* items=dig(&n,{"contextualMenu","menuRenderer","items"});
     items&&items->is_array()&&items->as_array().size()>1){
    channel=digs(&items->as_array()[1],
      {"menuServiceItemRenderer","text","runs"});
    // runs is a list; dig manually
    auto* runs=dig(&items->as_array()[1],{"menuServiceItemRenderer","text","runs"});
    if(runs&&runs->is_array()&&runs->as_array().size()>1)
      channel=runs->as_array()[1].get_string("text");
    else channel="";
  }
  std::string title_text;
  if(auto* sm=n.find("shortMessage");sm&&sm->is_object()){
    // _get_text: simpleText first, then runs; a bare string is None.
    if(auto* simple=sm->find("simpleText");
       simple&&simple->is_string()&&!simple->as_string().empty())
      title_text=simple->as_string();
    else if(auto* runs=sm->find("runs");runs&&runs->is_array())
      for(auto&r:runs->as_array()) title_text+=r.get_string("text");
  }
  // remove soft hyphens (U+00AD = C2 AD in UTF-8)
  for(size_t i=0;(i=title_text.find("\xc2\xad",i))!=std::string::npos;)
    title_text.erase(i,2);
  std::string title;
  // Upstream re.search(rf'{channel}[^:]+: (.+)', text): unanchored,
  // [^:]+ cannot cross the first ':', (.+) stops at a newline, and an
  // empty channel still matches. The channel is matched literally
  // here (upstream does not regex-escape it).
  for(size_t from=0;;){
    size_t pos=channel.empty()?from:title_text.find(channel,from);
    if(pos==std::string::npos||pos>=title_text.size()) break;
    size_t rest=pos+channel.size();
    size_t colon=title_text.find(':',rest);
    if(colon!=std::string::npos&&colon>rest&&colon+1<title_text.size()&&
       title_text[colon+1]==' '){
      size_t begin=colon+2;
      size_t end=title_text.find('\n',begin);
      if(end==std::string::npos) end=title_text.size();
      if(end>begin){title=title_text.substr(begin,end-begin);break;}
    }
    from=pos+1;
  }
  Value out=Value::object({});
  out.set("_type",Value("url")); out.set("url",Value(url));
  out.set("ie_key",Value(video_id.empty()?"YoutubeTab":"Youtube"));
  out.set("video_id",video_id.empty()?Value():Value(video_id));
  out.set("title",title.empty()?Value():Value(title));
  out.set("channel_id",channel_id.empty()?Value():Value(channel_id));
  out.set("channel",channel.empty()?Value():Value(channel));
  out.set("uploader",channel.empty()?Value():Value(channel));
  // thumbnails/timestamp: _extract_thumbnails/_parse_time_text not
  // ported for this shape; upstream keys kept as empty/null.
  out.set("thumbnails",Value::array({}));
  out.set("timestamp",Value());
  return out;
}

void register_youtube_search_extractors(
    std::vector<std::shared_ptr<InfoExtractor>>& out){
  out.push_back(std::make_shared<YoutubeSearchIE>());
  out.push_back(std::make_shared<YoutubeSearchURLIE>());
  out.push_back(std::make_shared<YoutubeMusicSearchURLIE>());
  out.push_back(std::make_shared<YoutubeNotificationsIE>());
}
}  // namespace ytdlp
