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
#include "youtube_call_api.hpp"
#include "youtube_tab.hpp"
namespace ytdlp {
namespace {
std::string lower(std::string s){for(auto&c:s)c=std::tolower((unsigned char)c);return s;}
const Value* dig(const Value* v, std::initializer_list<const char*> ks){
  for(auto k:ks){ if(!v) return nullptr; v=v->find(k);} return v;}
std::string digs(const Value* v, std::initializer_list<const char*> ks){
  auto p=dig(v,ks); return p&&p->is_string()?p->as_string():"";}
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
  const std::string client=music?"web_music":"web";
  Value ytcfg=youtube_get_default_ytcfg(client);
  Value data=youtube_search_request_data(query,params.value_or(""));
  std::optional<Value> continuation;
  std::optional<Value> prev;
  std::set<std::string> seen_tokens;
  std::vector<Value> out;
  // Hard page cap where upstream is unbounded (fail-closed:
  // the budget refusal surfaces as an explicit error).
  YoutubeApiBudget budget{200};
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
    YoutubeExtractResponseOptions opts;
    opts.call.ep="search";
    opts.call.query=data;
    opts.call.video_id="query \""+query+"\" page "+std::to_string(page);
    opts.call.ytcfg=ytcfg;
    opts.call.default_client=client;
    opts.call.visitor_data=youtube_resolve_visitor_data(
        ctx.params,prev?std::vector<Value>{*prev}
                        :std::vector<Value>{});
    opts.call.budget=&budget;
    // Upstream check_get_keys: first key of each content path.
    opts.check_get_keys={{"contents"},{"onResponseReceivedCommands"},
                         {"continuationContents"}};
    auto response=youtube_extract_response(ctx,opts);
    if(!response) throw ExtractorError("Unable to download API page");
    prev=response;
    auto entries=youtube_search_entries_from_response(
        *response,continuation);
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
  // _notifications.py _real_extract + _notification_menu_entries:
  // POST notification/get_notification_menu, follow the ctoken
  // continuation. _LOGIN_REQUIRED upstream: without auth cookies
  // the API answers an alert/error, which surfaces explicitly
  // instead of an empty playlist. The ytcfg webpage download is
  // not done (pinned default web client, like search); cookie
  // auth headers are wired through youtube_call_api.
  Value real_extract(const std::string&, ExtractContext& ctx) override {
    // _LOGIN_REQUIRED = True upstream: without YouTube account
    // cookies this is the login-required error, not an empty
    // playlist (16); the authenticated fetch is 13's wiring.
    youtube_initialize_auth_ctx(ctx.cookie_jar, ctx.params, true,
                                ctx.warn);
    Value ytcfg=youtube_get_default_ytcfg("web");
    std::optional<Value> continuation;
    std::optional<Value> prev;
    std::set<std::string> seen_ctokens;
    Value entries=Value::array({});
    YoutubeApiBudget budget{200};
    for(int page=1;;++page){
      Value query=youtube_notification_menu_query(continuation);
      std::string ctoken=query.get_string("ctoken");
      if(!ctoken.empty()&&!seen_ctokens.insert(ctoken).second){
        if(ctx.warn) ctx.warn(
            "Detected YouTube feed looping - assuming end of feed.");
        break;
      }
      YoutubeExtractResponseOptions opts;
      opts.call.ep="notification/get_notification_menu";
      opts.call.query=query;
      opts.call.video_id="page "+std::to_string(page);
      opts.call.ytcfg=ytcfg;
      opts.call.visitor_data=youtube_resolve_visitor_data(
          ctx.params,prev?std::vector<Value>{*prev}
                          :std::vector<Value>{});
      opts.call.budget=&budget;
      opts.check_get_keys={{"actions"}};
      auto response=youtube_extract_response(ctx,opts);
      if(!response)
        throw ExtractorError("Unable to download API page");
      prev=response;
      for(auto&e:youtube_extract_notification_menu(
              *response,&continuation))
        entries.as_array().push_back(e);
      if(!continuation) break;
    }
    return playlist_result(entries,"notifications","notifications",
                           std::nullopt,false,Value::object({}));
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
