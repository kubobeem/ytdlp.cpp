// Tests for extractors_youtube_search.cpp; expected values from
// _search.py/_notifications.py _TESTS. No site contacted; the
// fetcher serves canned Innertube search pages (page 1 with a
// continuation token, page 2 via onResponseReceivedCommands,
// and a tabbed ytmusic page).
#include "extractor_base.hpp"
#include "extractors_youtube_search.hpp"
#include <exception>
#include <string>
#include <vector>
#include "test_common.hpp"
using namespace ytdlp;
static std::string vid_section(const char* id){
  return std::string("{\"itemSectionRenderer\":{\"contents\":"
                     "[{\"videoRenderer\":{\"videoId\":\"")+id+
         "\",\"title\":{\"simpleText\":\"T\"}}}]}}";
}
static std::string page1(){
  return "{\"responseContext\":{\"visitorData\":\"VIS1\"},"
         "\"contents\":{\"twoColumnSearchResultsRenderer\":"
         "{\"primaryContents\":{\"sectionListRenderer\":"
         "{\"contents\":["+vid_section("v1")+
         ",{\"continuationItemRenderer\":"
         "{\"continuationEndpoint\":"
         "{\"continuationCommand\":{\"token\":\"TOK2\"},"
         "\"clickTrackingParams\":\"CTP2\"}}}]}}}}}";
}
static std::string page2(){
  return "{\"onResponseReceivedCommands\":"
         "[{\"appendContinuationItemsAction\":"
         "{\"continuationItems\":["+vid_section("v2")+"]}}]}";
}
static std::string music_page(){
  return "{\"contents\":{\"tabbedSearchResultsRenderer\":"
         "{\"tabs\":[{\"tabRenderer\":{\"content\":"
         "{\"sectionListRenderer\":{\"contents\":["+
         vid_section("m1")+"]}}}}]}}}";
}
int main(){
  std::vector<FetchRequest> requests;
  auto ctx=make_context([&](const FetchRequest& req)->std::optional<FetchResult>{
    requests.push_back(req);
    if(req.url.find("music.youtube.com")!=std::string::npos)
      return FetchResult{music_page(),req.url};
    if(req.data&&req.data->find("\"continuation\":\"TOK2\"")!=std::string::npos)
      return FetchResult{page2(),req.url};
    return FetchResult{page1(),req.url};
  });
  auto info=extract_url("ytsearch5:youtube-dl test video",ctx);
  CHECK_EQ(info.get_string("id"),std::string("youtube-dl test video"));
  CHECK_EQ(info.get_string("title"),std::string("youtube-dl test video"));
  CHECK(!info.find("search_params"));
  // Two pages: continuation followed once, then exhausted.
  CHECK_EQ(requests.size(),size_t(2));
  CHECK_EQ(requests[0].url,
           std::string("https://www.youtube.com/youtubei/v1/search"));
  CHECK(requests[0].data->find("\"clientName\":\"WEB\"")!=std::string::npos);
  CHECK(requests[0].data->find("\"params\":\"EgIQAfABAQ==\"")!=std::string::npos);
  CHECK(requests[0].data->find("youtube-dl test video")!=std::string::npos);
  CHECK_EQ(requests[0].query.at("prettyPrint"),std::string("false"));
  CHECK_EQ(requests[0].headers.at("X-YouTube-Client-Name"),std::string("1"));
  CHECK(requests[1].data->find("\"continuation\":\"TOK2\"")!=std::string::npos);
  CHECK(requests[1].data->find("\"clickTrackingParams\":\"CTP2\"")!=std::string::npos);
  CHECK_EQ(requests[1].headers.at("X-Goog-Visitor-Id"),std::string("VIS1"));
  const Value* entries=info.find("entries");
  CHECK(entries&&entries->is_array());
  CHECK_EQ(entries->as_array().size(),size_t(2));
  CHECK_EQ(entries->as_array()[0].get_string("id"),std::string("v1"));
  CHECK_EQ(entries->as_array()[1].get_string("id"),std::string("v2"));
  // Limit stops before fetching the next page (islice parity).
  size_t before=requests.size();
  info=extract_url("ytsearch1:youtube-dl test video",ctx);
  CHECK_EQ(requests.size(),before+1);
  CHECK_EQ(info.find("entries")->as_array().size(),size_t(1));
  info=extract_url("https://www.youtube.com/results?baz=bar&search_query=youtube-dl+test+video&filters=video",ctx);
  CHECK_EQ(info.get_string("id"),std::string("youtube-dl test video"));
  CHECK_EQ(info.find("entries")->as_array().size(),size_t(2));
  info=extract_url("https://www.youtube.com/results?search_query=%23cats",ctx);
  CHECK_EQ(info.get_string("id"),std::string("#cats"));
  info=extract_url("https://www.youtube.com/results?q=test&sp=EgQIBBgB",ctx);
  CHECK_EQ(info.get_string("id"),std::string("test"));
  CHECK(!info.find("search_params"));
  CHECK(requests[requests.size()-2].data->find("\"params\":\"EgQIBBgB\"")!=std::string::npos);
  CHECK(requests.back().data->find("\"continuation\":\"TOK2\"")!=std::string::npos);
  info=extract_url("https://music.youtube.com/search?q=royalty+free+music",ctx);
  CHECK_EQ(info.get_string("title"),std::string("royalty free music"));
  CHECK_EQ(info.find("entries")->as_array()[0].get_string("id"),std::string("m1"));
  CHECK_EQ(requests.back().url,
           std::string("https://music.youtube.com/youtubei/v1/search"));
  CHECK(requests.back().data->find("\"clientName\":\"WEB_REMIX\"")!=std::string::npos);
  CHECK_EQ(requests.back().headers.at("X-YouTube-Client-Name"),std::string("67"));
  info=extract_url("https://music.youtube.com/search?q=royalty+free+music#community+playlists",ctx);
  CHECK_EQ(info.get_string("title"),std::string("royalty free music - community playlists"));
  CHECK(!info.find("search_params"));
  info=extract_url("https://music.youtube.com/search?q=x&sp=EgWKAQIIAWoKEAoQAxAEEAkQBQ%3D%3D",ctx);
  CHECK_EQ(info.get_string("title"),std::string("x - songs"));
  info=extract_url("https://music.youtube.com/search?q=x#songs#extra",ctx);
  CHECK_EQ(info.get_string("title"),std::string("x - songs"));
  // Repeated continuation token terminates instead of looping.
  std::vector<FetchRequest> loop_requests;
  auto loop_ctx=make_context([&](const FetchRequest& req)->std::optional<FetchResult>{
    loop_requests.push_back(req);
    return FetchResult{page1(),req.url};
  });
  info=extract_url("ytsearchall:loop",loop_ctx);
  CHECK_EQ(loop_requests.size(),size_t(2));
  CHECK_EQ(info.find("entries")->as_array().size(),size_t(2));
  // Fetch failure is an explicit error, not an empty playlist.
  auto dead_ctx=make_context([](const FetchRequest&)->std::optional<FetchResult>{return std::nullopt;});
  bool threw=false;
  try{ extract_url("ytsearch1:x",dead_ctx); }
  catch(const std::exception& e){
    threw=std::string(e.what()).find("Unable to download API page")!=std::string::npos;
  }
  CHECK(threw);
  // Notifications are _LOGIN_REQUIRED upstream (16): anonymous
  // is refused before any fetch; placeholder account cookies
  // pass the gate (values are not credentials).
  threw=false;
  try{ extract_url(":ytnotif",dead_ctx); }
  catch(const std::exception&){ threw=true; }
  CHECK(threw);
  auto add_account_cookies=[](ExtractContext& c){
    c.cookie_jar=std::make_shared<YoutubeDLCookieJar>();
    for(const char* name:{"LOGIN_INFO","SAPISID"}){
      Cookie ck;ck.name=name;ck.value="placeholder";
      ck.domain=".youtube.com";ck.domain_specified=true;
      ck.domain_initial_dot=true;ck.secure=true;
      c.cookie_jar->set_cookie(ck);
    }
  };
  add_account_cookies(dead_ctx);
  // Notifications are wired to notification/get_notification_menu:
  // a dead fetcher is an explicit error, not an empty playlist.
  threw=false;
  try{ extract_url(":ytnotif",dead_ctx); }
  catch(const std::exception& e){
    threw=std::string(e.what()).find("Unable to download API page")!=std::string::npos;
  }
  CHECK(threw);
  {
    std::vector<FetchRequest> nreq;
    auto notif_page=[](const std::string& vid,const std::string& ctoken){
      std::string items=R"({"notificationRenderer":{)"
        R"("navigationEndpoint":{"watchEndpoint":{"videoId":")" + vid + R"("}},)"
        R"("shortMessage":{"simpleText":"Chan uploaded: T"},)"
        R"("contextualMenu":{"menuRenderer":{"items":[{},)"
        R"({"menuServiceItemRenderer":{"text":{"runs":)"
        R"([{"text":"Turn off"},{"text":"Chan"}]}}}]}}}})";
      if(!ctoken.empty())
        items+=R"(,{"continuationItemRenderer":{"continuationEndpoint":)"
               R"({"getNotificationMenuEndpoint":{"ctoken":")" + ctoken + R"("}}}})";
      return R"({"actions":[{"openPopupAction":{"popup":)"
             R"({"multiPageMenuRenderer":{"sections":)"
             R"([{"multiPageMenuNotificationSectionRenderer":)"
             R"({"items":[)" + items + R"(]}}]}}}}]})";
    };
    auto nctx=make_context([&](const FetchRequest& req)->std::optional<FetchResult>{
      nreq.push_back(req);
      if(req.data&&req.data->find("\"ctoken\":\"CT2\"")!=std::string::npos)
        return FetchResult{notif_page("vid00000002",""),req.url};
      return FetchResult{notif_page("vid00000001","CT2"),req.url};
    });
    add_account_cookies(nctx);
    info=extract_url(":ytnotifications",nctx);
    CHECK_EQ(info.get_string("id"),std::string("notifications"));
    CHECK_EQ(info.get_string("title"),std::string("notifications"));
    CHECK_EQ(nreq.size(),size_t(2));
    CHECK_EQ(nreq[0].url,std::string(
        "https://www.youtube.com/youtubei/v1/notification/get_notification_menu"));
    CHECK_EQ(info.find("entries")->as_array().size(),size_t(2));
    CHECK_EQ(info.find("entries")->as_array()[0].get_string("video_id"),
             std::string("vid00000001"));
    CHECK_EQ(info.find("entries")->as_array()[1].get_string("video_id"),
             std::string("vid00000002"));
  }
  // notificationRenderer: video form
  auto obj=[](std::initializer_list<std::pair<std::string,Value>> kv){return Value::object(kv);};
  Value runs=Value::array({obj({{"text",Value("Turn off")}}),obj({{"text",Value("Chan")}})});
  Value item=obj({{"menuServiceItemRenderer",obj({{"text",obj({{"runs",runs}})}})}});
  Value n=Value::object({});
  n.set("navigationEndpoint",obj({{"watchEndpoint",obj({{"videoId",Value("abc12345678")}})}}));
  n.set("contextualMenu",obj({{"menuRenderer",obj({{"items",Value::array({obj({}),item})}})}}));
  Value sm=Value::object({}); sm.set("runs",Value::array({obj({{"text",Value("Chan uploaded: My Video")}})})); n.set("shortMessage",sm);
  auto e=youtube_parse_notification_renderer(n);
  CHECK(e.has_value());
  CHECK_EQ(e->get_string("url"),std::string("https://www.youtube.com/watch?v=abc12345678"));
  CHECK_EQ(e->get_string("ie_key"),std::string("Youtube"));
  CHECK_EQ(e->get_string("title"),std::string("My Video"));
  CHECK_EQ(e->get_string("channel"),std::string("Chan"));
  Value browse=obj({{"browseId",Value("UC1234567890123456789012")},
    {"canonicalBaseUrl",Value("/channel/UC1234567890123456789012/post/Ugkx123")}});
  Value pp=obj({{"navigationEndpoint",obj({{"browseEndpoint",browse}})}});
  e=youtube_parse_notification_renderer(pp);
  CHECK(e.has_value());
  CHECK_EQ(e->get_string("url"),std::string("https://www.youtube.com/channel/UC1234567890123456789012/community?lb=Ugkx123"));
  CHECK_EQ(e->get_string("ie_key"),std::string("YoutubeTab"));
  CHECK(!youtube_parse_notification_renderer(Value::object({})).has_value());
  // simpleText wins over runs; empty channel still yields a title
  Value sm2=Value::object({});
  sm2.set("simpleText",Value("Someone uploaded: Simple Title"));
  sm2.set("runs",Value::array(
      {obj({{"text",Value("Someone uploaded: Runs Title")}})}));
  Value n2=Value::object({});
  n2.set("navigationEndpoint",obj({{"watchEndpoint",obj({{"videoId",Value("abc12345678")}})}}));
  n2.set("shortMessage",sm2);
  e=youtube_parse_notification_renderer(n2);
  CHECK(e.has_value());
  CHECK_EQ(e->get_string("title"),std::string("Simple Title"));
  // a bare-string shortMessage is None upstream (_get_text)
  Value n3=n2; n3.set("shortMessage",Value("Someone uploaded: Bare"));
  e=youtube_parse_notification_renderer(n3);
  CHECK(e.has_value()&&e->find("title")->is_null());
  // "Chan: Title" does not match {channel}[^:]+: (.+)
  Value n4=n; Value sm4=Value::object({});
  sm4.set("simpleText",Value("Chan: Direct")); n4.set("shortMessage",sm4);
  e=youtube_parse_notification_renderer(n4);
  CHECK(e.has_value()&&e->find("title")->is_null());
  CHECK_EQ(all_extractors().size(),1769u);
  return test_finish("test_extractors_youtube_search");
}
