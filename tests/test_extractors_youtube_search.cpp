// Tests for extractors_youtube_search.cpp; expected values from
// _search.py/_notifications.py _TESTS. No site contacted; entries
// empty pending YoutubeTab (see header).
#include "extractor_base.hpp"
#include "extractors_youtube_search.hpp"
#include <string>
#include "test_common.hpp"
using namespace ytdlp;
int main(){
  auto ctx=make_context([](const FetchRequest&)->std::optional<FetchResult>{return std::nullopt;});
  auto info=extract_url("ytsearch5:youtube-dl test video",ctx);
  CHECK_EQ(info.get_string("id"),std::string("youtube-dl test video"));
  CHECK_EQ(info.get_string("title"),std::string("youtube-dl test video"));
  CHECK_EQ(info.get_string("search_params"),std::string("EgIQAfABAQ=="));
  info=extract_url("https://www.youtube.com/results?baz=bar&search_query=youtube-dl+test+video&filters=video",ctx);
  CHECK_EQ(info.get_string("id"),std::string("youtube-dl test video"));
  info=extract_url("https://www.youtube.com/results?search_query=%23cats",ctx);
  CHECK_EQ(info.get_string("id"),std::string("#cats"));
  info=extract_url("https://www.youtube.com/results?q=test&sp=EgQIBBgB",ctx);
  CHECK_EQ(info.get_string("id"),std::string("test"));
  CHECK_EQ(info.get_string("search_params"),std::string("EgQIBBgB"));
  info=extract_url("https://music.youtube.com/search?q=royalty+free+music",ctx);
  CHECK_EQ(info.get_string("title"),std::string("royalty free music"));
  info=extract_url("https://music.youtube.com/search?q=royalty+free+music#community+playlists",ctx);
  CHECK_EQ(info.get_string("title"),std::string("royalty free music - community playlists"));
  CHECK_EQ(info.get_string("search_params"),std::string("EgeKAQQoAEABagoQChADEAQQCRAF"));
  info=extract_url("https://music.youtube.com/search?q=x&sp=EgWKAQIIAWoKEAoQAxAEEAkQBQ%3D%3D",ctx);
  CHECK_EQ(info.get_string("title"),std::string("x - songs"));
  info=extract_url(":ytnotif",ctx);
  CHECK_EQ(info.get_string("id"),std::string("notifications"));
  info=extract_url(":ytnotifications",ctx);
  CHECK_EQ(info.get_string("title"),std::string("notifications"));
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
  CHECK_EQ(all_extractors().size(),1769u);
  return test_finish("test_extractors_youtube_search");
}
