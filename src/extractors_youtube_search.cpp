// See extractors_youtube_search.hpp for deviations.
#include "extractors_youtube_search.hpp"
#include <algorithm>
#include <cctype>
#include <string>
#include <utility>
#include <vector>
#include "extractor_common.hpp"
#include "extractor_search.hpp"
#include "utils_url.hpp"
namespace ytdlp {
namespace {
std::string lower(std::string s){for(auto&c:s)c=std::tolower((unsigned char)c);return s;}
const Value* dig(const Value* v, std::initializer_list<const char*> ks){
  for(auto k:ks){ if(!v) return nullptr; v=v->find(k);} return v;}
std::string digs(const Value* v, std::initializer_list<const char*> ks){
  auto p=dig(v,ks); return p&&p->is_string()?p->as_string():"";}
Value empty_playlist(const std::string& id,const std::string& title,
                     const std::optional<std::string>& params){
  Value extra=Value::object({});
  if(params) extra.set("search_params",Value(*params));
  return playlist_result(Value::array({}),id,title,std::nullopt,false,extra);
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
  std::vector<Value> search_results(const std::string&, ExtractContext&,
                                    long long) override { return {}; }
  // _SEARCH_PARAMS = 'EgIQAfABAQ==' (videos only); carried in extra
  // via get_n_results title path below is not possible, so override:
  Value real_extract(const std::string& url, ExtractContext& ctx) override {
    auto r=SearchInfoExtractor::real_extract(url,ctx);
    r.set("search_params",Value("EgIQAfABAQ=="));
    return r;
  }
};
class YoutubeSearchURLIE : public InfoExtractor {
public:
  std::string ie_key() const override { return "YoutubeSearchURL"; }
  std::string valid_url() const override {
    return R"(https?://(?:www\.)?youtube\.com/(?:results|search)\?([^#]+&)?(?:search_query|q)=(?:[^&]+)(?:[&#]|$))";
  }
  Value real_extract(const std::string& url, ExtractContext&) override {
    auto q=query_of(url);
    return empty_playlist(q,q,sp_of(url));
  }
};
class YoutubeMusicSearchURLIE : public InfoExtractor {
public:
  std::string ie_key() const override { return "YoutubeMusicSearchURL"; }
  std::string valid_url() const override {
    return R"(https?://music\.youtube\.com/search\?([^#]+&)?(?:search_query|q)=(?:[^&]+)(?:[&#]|$))";
  }
  Value real_extract(const std::string& url, ExtractContext&) override {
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
      std::string sec=lower(url_unquote_plus(frag));
      for(auto&[k,v]:kSections) if(k==sec){section=k;params=v;}
    }
    std::string title=section?q+" - "+*section:q;  // join_nonempty
    return empty_playlist(title,title,params);
  }
};
class YoutubeNotificationsIE : public InfoExtractor {
public:
  std::string ie_key() const override { return "YoutubeNotifications"; }
  std::string valid_url() const override { return R"(:ytnotif(?:ication)?s?)"; }
  Value real_extract(const std::string&, ExtractContext&) override {
    return empty_playlist("notifications","notifications",std::nullopt);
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
  if(auto* sm=n.find("shortMessage")){
    if(sm->is_string()) title_text=sm->as_string();
    else if(auto* runs=sm->find("runs"); runs&&runs->is_array())
      for(auto&r:runs->as_array()) title_text+=r.get_string("text");
    else title_text=sm->get_string("simpleText");
  }
  // remove soft hyphens (U+00AD = C2 AD in UTF-8)
  for(size_t i=0;(i=title_text.find("\xc2\xad",i))!=std::string::npos;)
    title_text.erase(i,2);
  std::string title;
  if(!channel.empty()&&title_text.rfind(channel,0)==0){
    auto colon=title_text.find(": ",channel.size());
    if(colon!=std::string::npos) title=title_text.substr(colon+2);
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
