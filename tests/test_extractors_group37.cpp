// Tests for src/extractors_group37.cpp (Twitter / A+E Networks / BBC).
// The fetcher serves canned pages, so no real site is contacted.
// Fixtures are the same canned pages/JSON as in
// cpp/scripts/oracle_group37.py; expected values are from running that
// oracle against upstream yt-dlp (80 cases: 68 successes, 12 errors).
#include "extractor_base.hpp"
#include "extractors_group37.hpp"

#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "test_common.hpp"

using namespace ytdlp;

static const std::map<std::string, std::string> kFixtures = {
    {"AEN_COLLECTION", R"G37({"data": {"list": {"id": "282", "display_title": "Collection Title", "items": [{"doc": {"canonical": "/shows/test/season-1/episode-1", "id": "6001"}}, {"doc": {"canonical": null, "id": "x"}}, {"doc": {"canonical": "/videos/clip-1", "id": 6002}}]}}})G37"},
    {"AEN_GRAPHQL_6001", R"G37({"data": {"video": {"title": "Episode Title", "publicUrl": "https://link.theplatform.com/s/PROV1/MEDIA7001", "programId": "7001", "tvSeasonNumber": 1, "tvSeasonEpisodeNumber": 2, "series": {"title": "Test Series"}}}})G37"},
    {"AEN_GRAPHQL_6002", R"G37({"data": {"video": {"title": "Movie Title", "publicUrl": "https://link.theplatform.com/s/PROV1/MEDIA7002", "programId": "7002", "tvSeasonNumber": 0, "tvSeasonEpisodeNumber": 0, "series": {"title": "Test Series"}}}})G37"},
    {"AEN_GRAPHQL_6003", R"G37({"data": {"video": {"title": "Player Title", "publicUrl": "https://link.theplatform.com/s/PROV1/MEDIA7003", "programId": "7003", "tvSeasonNumber": 1, "tvSeasonEpisodeNumber": 2, "series": {"title": "Test Series"}}}})G37"},
    {"AEN_GRAPHQL_6999", R"G37({"data": {"video": {"title": "Missing", "publicUrl": null, "programId": "7999"}}})G37"},
    {"AEN_MOVIE_PAGE", R"G37(<html><head><meta name="videoId" content="6002"></head><body></body></html>)G37"},
    {"AEN_PAGE", R"G37(<html><head><meta property="og:video" content="https://example.com/tpid/6001"></head><body></body></html>)G37"},
    {"AEN_SHOW", R"G37({"data": {"series": {"id": "SERIES1574", "title": "Show Title", "description": "Show description.", "episodes": [{"canonical": "/shows/test/season-1/episode-1", "id": "6001"}, {"canonical": "/shows/test/season-1/episode-2", "id": "6003"}, {"id": "nocanonical"}]}}})G37"},
    {"AMPLIFY_PAGE", R"G37(<html><head><meta name="twitter:amplify:vmap" content="https://cdn.example.com/vmap/amplify.xml"><meta name="twitter:image:src" content="https://cdn.example.com/tw/amplify.jpg"><meta name="twitter:image:width" content="1280"><meta name="twitter:image:height" content="720"><meta name="twitter:player:width" content="854"><meta name="twitter:player:height" content="480"></head><body></body></html>)G37"},
    {"ASX", R"G37(<asx><Entry><ref href="https://cdn.example.com/bbc/ref1.mp4"/><ref href="https://cdn.example.com/bbc/ref2.mp4"/></Entry></asx>)G37"},
    {"BBC_ARTICLE_PAGE", R"G37(<html><head><meta property="og:title" content="Article OG Title"><meta property="og:description" content="  Article description.  "></head><body><div typeof="Clip" resource="https://www.bbc.co.uk/programmes/p2828282"></div><div typeof="Clip" resource="https://www.bbc.co.uk/programmes/p2828283"></div></body></html>)G37"},
    {"BBC_EPISODES", R"G37({"programme": {"title": {"default": "Episodes Series"}, "synopsis": {"large": "Episodes large synopsis.", "medium": "Episodes medium synopsis."}, "entities": {"results": [{"episode": {"id": "p2929292", "title": {"default": "Series Name"}, "subtitle": {"default": "Episode One"}, "image": {"default": "https://cdn.example.com/bbc/{recipe}/ep1.jpg"}, "labels": {"category": "Drama"}, "synopsis": {"medium": "Episode one synopsis."}}}, {"episode": {"id": "p2929293", "title": {"default": "Series Name"}, "subtitle": {"default": "Episode Two"}, "image": {"default": "https://cdn.example.com/bbc/{recipe}/ep2.jpg"}, "labels": {"category": "Drama"}, "synopsis": {"small": "Episode two synopsis."}}}, {"episode": {}}]}}})G37"},
    {"BBC_GROUP", R"G37({"group_episodes": {"group": {"title": "Group Title", "synopses": {"large": "Group large synopsis."}}, "elements": [{"id": "p3030303", "title": "Group Series", "subtitle": "Group Episode One", "images": {"standard": "https://cdn.example.com/bbc/{recipe}/g1.jpg"}, "labels": {"category": "Comedy"}, "synopses": {"medium": "Group episode synopsis."}}, {"id": "p3030304", "title": "Group Series", "subtitle": "Group Episode Two", "images": {"standard": "https://cdn.example.com/bbc/{recipe}/g2.jpg"}, "synopses": {"small": "Group episode two synopsis."}}]}})G37"},
    {"BBC_PAGE_ERROR", R"G37(<html><body><div class="smp__message delta">This programme is not available</div></body></html>)G37"},
    {"BBC_PAGE_PLAIN", R"G37(<html><head><title>Plain Page - BBC News</title><meta property="og:image" content="https://cdn.example.com/bbc/plain.jpg"></head><body></body></html>)G37"},
    {"BBC_PAGE_VPID", R"G37(<html><head><meta property="og:title" content="BBC Programme Title"><meta property="og:image" content="https://cdn.example.com/bbc/og.jpg"><meta name="description" content="Meta description."></head><body><p class="medium-description">Medium description.</p><script>mediator.bind({"player": {"vpid": "p1111111", "duration": 3600}}, document.getElementById("x"))</script></body></html>)G37"},
    {"BBC_PAGE_bbcthree-clip", R"G37(<html><head><title>Article Title - BBC News</title><meta property="og:title" content="OG Article Title"><meta property="og:description" content="OG article description."><script type="application/ld+json">{"@context": "https://schema.org", "@type": "VideoObject", "name": "JSON-LD Title", "description": "JSON-LD description.", "uploadDate": "2024-01-02T03:04:05Z"}</script></head><body><script>bbcthreeConfig = {"payload": {"currentClip": {"vpid": "p1919191", "title": "BBC Three Clip", "poster": {"imageUrl": "https://cdn.example.com/bbc/three.jpg"}, "description": "Three description.", "duration": "PT7M"}}};</script></body></html>)G37"},
    {"BBC_PAGE_bbcthree-playlist", R"G37(<html><head><title>Article Title - BBC News</title><meta property="og:title" content="OG Article Title"><meta property="og:description" content="OG article description."><script type="application/ld+json">{"@context": "https://schema.org", "@type": "VideoObject", "name": "JSON-LD Title", "description": "JSON-LD description.", "uploadDate": "2024-01-02T03:04:05Z"}</script></head><body><script>bbcthreeConfig = {"payload": {"content": {"bbcMedia": {"playlist": {"title": "Three Playlist", "holdingImageURL": "https://cdn.example.com/bbc/three-list.jpg", "items": [{"versionID": "p1919192"}, {"versionID": "p1919193"}, {}]}}}}};</script></body></html>)G37"},
    {"BBC_PAGE_group", R"G37(<html><head><title>Article Title - BBC News</title><meta property="og:title" content="OG Article Title"><meta property="og:description" content="OG article description."><script type="application/ld+json">{"@context": "https://schema.org", "@type": "VideoObject", "name": "JSON-LD Title", "description": "JSON-LD description.", "uploadDate": "2024-01-02T03:04:05Z"}</script></head><body><div class="video" data-pid="b1212121"></div></body></html>)G37"},
    {"BBC_PAGE_initial-article", R"G37(<html><head><title>Article Title - BBC News</title><meta property="og:title" content="OG Article Title"><meta property="og:description" content="OG article description."><script type="application/ld+json">{"@context": "https://schema.org", "@type": "VideoObject", "name": "JSON-LD Title", "description": "JSON-LD description.", "uploadDate": "2024-01-02T03:04:05Z"}</script></head><body><script>window.__INITIAL_DATA__ = {"stores": {"article": {"articleBodyContent": [{"type": "video", "model": {"blocks": [{"type": "aresMedia", "model": {"blocks": [{"type": "aresMediaMetadata", "model": {"title": "Initial Title", "imageUrl": "/bbc/$recipe/initial.jpg", "synopses": {"medium": "Initial synopsis."}, "versions": [{"versionId": "p2020202", "duration": 540, "availableFrom": 1700000000000}]}}]}}]}}]}}};</script></body></html>)G37"},
    {"BBC_PAGE_initial-media", R"G37(<html><head><title>Article Title - BBC News</title><meta property="og:title" content="OG Article Title"><meta property="og:description" content="OG article description."><script type="application/ld+json">{"@context": "https://schema.org", "@type": "VideoObject", "name": "JSON-LD Title", "description": "JSON-LD description.", "uploadDate": "2024-01-02T03:04:05Z"}</script></head><body><script>window.__INITIAL_DATA__ = {"data": {"a": {"name": "media-experience", "data": {"initialItem": {"mediaItem": {"media": {"items": [{"id": "p2121212", "title": "Media Item Title", "holdingImageUrl": "https://cdn.example.com/bbc/media.jpg", "duration": 660}]}, "summary": {"blocks": [{"model": {"text": "Summary one."}}, {"model": {"text": "Summary two."}}]}, "metadata": {"items": [{"label": "Published", "timestamp": "2024-07-08T09:10:11Z"}]}}}}}}};</script></body></html>)G37"},
    {"BBC_PAGE_media-asset", R"G37(<html><head><title>Article Title - BBC News</title><meta property="og:title" content="OG Article Title"><meta property="og:description" content="OG article description."><script type="application/ld+json">{"@context": "https://schema.org", "@type": "VideoObject", "name": "JSON-LD Title", "description": "JSON-LD description.", "uploadDate": "2024-01-02T03:04:05Z"}</script></head><body><script>mediaAssetPage.init( {"videos": {"a": {"x": {"externalId": "p2626262", "caption": "Asset Page Caption", "durationInSeconds": 60}}}}, "/path");</script></body></html>)G37"},
    {"BBC_PAGE_media-meta", R"G37(<html><head><title>Article Title - BBC News</title><meta property="og:title" content="OG Article Title"><meta property="og:description" content="OG article description."><script type="application/ld+json">{"@context": "https://schema.org", "@type": "VideoObject", "name": "JSON-LD Title", "description": "JSON-LD description.", "uploadDate": "2024-01-02T03:04:05Z"}</script></head><body><div data-media-meta='{"externalId": "p2525252", "caption": "Meta Caption", "durationInSeconds": 1020, "images": {"a": {"x": {"href": "https://cdn.example.com/bbc/meta.jpg", "width": 640, "height": 360}}}, "image": {"href": "https://cdn.example.com/bbc/meta2.jpg", "width": 320, "height": 180}}'></div><div data-media-meta='{"caption": "Source Files Caption", "duration": "PT3M", "sourceFiles": {"high": {"url": "https://cdn.example.com/bbc/high.mp4", "encoding": "mp4", "bitrate": 2500000, "filesize": 999}, "low": {"url": "https://cdn.example.com/bbc/low.mp4", "encoding": "mp4", "bitrate": 800000, "filesize": 333}, "broken": {"encoding": "mp4"}}}'></div></body></html>)G37"},
    {"BBC_PAGE_morph-lead", R"G37(<html><head><title>Article Title - BBC News</title><meta property="og:title" content="OG Article Title"><meta property="og:description" content="OG article description."><script type="application/ld+json">{"@context": "https://schema.org", "@type": "VideoObject", "name": "JSON-LD Title", "description": "JSON-LD description.", "uploadDate": "2024-01-02T03:04:05Z"}</script></head><body><script>Morph.setPayload("x", {"body": {"components": [{"props": {"leadMedia": {"identifiers": {"vpid": "p1515151"}, "title": "Morph Lead Title", "summary": "Morph summary.", "duration": {"rawDuration": "PT5M"}, "masterBrand": "BBC Sport", "mid": "sport"}}}]}});</script></body></html>)G37"},
    {"BBC_PAGE_morph-video", R"G37(<html><head><title>Article Title - BBC News</title><meta property="og:title" content="OG Article Title"><meta property="og:description" content="OG article description."><script type="application/ld+json">{"@context": "https://schema.org", "@type": "VideoObject", "name": "JSON-LD Title", "description": "JSON-LD description.", "uploadDate": "2024-01-02T03:04:05Z"}</script></head><body><script>Morph.setPayload("x", {"body": {"content": {"article": {"headline": "Morph Headline", "dateTimeInfo": {"dateTime": "2024-04-05T06:07:08Z"}, "body": "[{\"videoData\": {\"pid\": \"b1616161\", \"vpid\": \"p1616161\", \"title\": \"Morph Video Title\", \"duration\": 240, \"iChefImage\": \"https://cdn.example.com/bbc/morph.jpg\", \"isLead\": false}}, {\"videoData\": {\"pid\": \"b1616162\", \"caption\": \"Morph Caption\", \"duration\": \"PT2M\"}}]"}}}});</script></body></html>)G37"},
    {"BBC_PAGE_nextjs", R"G37(<html><head><title>Article Title - BBC News</title><meta property="og:title" content="OG Article Title"><meta property="og:description" content="OG article description."><script type="application/ld+json">{"@context": "https://schema.org", "@type": "VideoObject", "name": "JSON-LD Title", "description": "JSON-LD description.", "uploadDate": "2024-01-02T03:04:05Z"}</script></head><body><script id="__NEXT_DATA__" type="application/json">{"props": {"pageProps": {"page": {"section": {"contents": [{"type": "timestamp", "model": {"timestamp": 1700003000000}}, {"type": "video", "model": {"blocks": [{"type": "media", "model": {"blocks": [{"type": "mediaMetadata", "model": {"title": "Next Title", "imageUrl": "https://cdn.example.com/bbc/$recipe/next.jpg", "synopses": {"medium": "Next synopsis."}, "versions": [{"versionId": "p2323232", "duration": 900}]}}]}}]}}]}}}}}</script></body></html>)G37"},
    {"BBC_PAGE_playable-object", R"G37(<html><head><title>Article Title - BBC News</title><meta property="og:title" content="OG Article Title"><meta property="og:description" content="OG article description."><script type="application/ld+json">{"@context": "https://schema.org", "@type": "VideoObject", "name": "JSON-LD Title", "description": "JSON-LD description.", "uploadDate": "2024-01-02T03:04:05Z"}</script></head><body><div data-playable='{"settings": {"playlistObject": {"title": "Playable Title", "summary": "Playable summary.", "items": [{"vpid": "p1212121", "duration": 600}]}}}'></div></body></html>)G37"},
    {"BBC_PAGE_playable-other", R"G37(<html><head><title>Article Title - BBC News</title><meta property="og:title" content="OG Article Title"><meta property="og:description" content="OG article description."><script type="application/ld+json">{"@context": "https://schema.org", "@type": "VideoObject", "name": "JSON-LD Title", "description": "JSON-LD description.", "uploadDate": "2024-01-02T03:04:05Z"}</script></head><body><div data-playable='{"settings": {"x": 1}, "otherSettings": {"playlist": {"streamingUrl": "https://www.bbc.co.uk/playlist/p6666666/playlist.sxml", "progressiveDownloadUrl": "https://www.bbc.co.uk/playlist/p6666667/playlist.sxml"}}}'></div></body></html>)G37"},
    {"BBC_PAGE_preload-asset", R"G37(<html><head><title>Article Title - BBC News</title><meta property="og:title" content="OG Article Title"><meta property="og:description" content="OG article description."><script type="application/ld+json">{"@context": "https://schema.org", "@type": "VideoObject", "name": "JSON-LD Title", "description": "JSON-LD description.", "uploadDate": "2024-01-02T03:04:05Z"}</script></head><body><script>window.__PWA_PRELOADED_STATE__ = {"entities": {"articles": {"news/uk-18181818": {"assetVideo": ["asset1"], "displayDate": "2024-06-07T08:09:10Z"}}, "videos": {"asset1": {"vpid": "p1818181", "title": "Asset Title", "synopsisLong": "Asset long synopsis.", "thumbnail": ["img1"], "duration": 420}}, "images": {"img1": {"url": "https://cdn.example.com/bbc/$recipe/asset.jpg"}}}};</script></body></html>)G37"},
    {"BBC_PAGE_preload-current", R"G37(<html><head><title>Article Title - BBC News</title><meta property="og:title" content="OG Article Title"><meta property="og:description" content="OG article description."><script type="application/ld+json">{"@context": "https://schema.org", "@type": "VideoObject", "name": "JSON-LD Title", "description": "JSON-LD description.", "uploadDate": "2024-01-02T03:04:05Z"}</script></head><body><script>window.__PRELOADED_STATE__ = {"programmes": {"current": {"id": "p1717171", "type": "playable_item", "titles": {"primary": "Series Title", "secondary": "Episode Title", "tertiary": "Tertiary Title"}, "synopses": {"long": "Long synopsis.", "medium": "Medium synopsis."}, "image_url": "https://cdn.example.com/bbc/{recipe}/preload.jpg", "duration": {"value": 2700}, "network": {"short_title": "BBC One", "id": "bbc_one"}, "availability": {"from": "2024-05-06T07:08:09Z"}}}, "tracklist": {"tracks": [{"titles": {"primary": "Track Two"}, "offset": {"start": 120, "end": 240}}, {"titles": {"primary": "Track One", "secondary": "Sub"}, "offset": {"start": 0, "end": 120}}]}};</script></body></html>)G37"},
    {"BBC_PAGE_reel", R"G37(<html><head><title>Article Title - BBC News</title><meta property="og:title" content="OG Article Title"><meta property="og:description" content="OG article description."><script type="application/ld+json">{"@context": "https://schema.org", "@type": "VideoObject", "name": "JSON-LD Title", "description": "JSON-LD description.", "uploadDate": "2024-01-02T03:04:05Z"}</script></head><body><script id="initial-data" data-json="{&quot;initData&quot;: {&quot;items&quot;: [{&quot;shortTitle&quot;: &quot;Reel Short&quot;, &quot;displayDate&quot;: &quot;2024-03-04&quot;, &quot;topicTitle&quot;: &quot;Science&quot;, &quot;shortSummary&quot;: &quot;Reel short summary.&quot;, &quot;smpData&quot;: {&quot;title&quot;: &quot;Reel Title&quot;, &quot;summary&quot;: &quot;Reel summary.&quot;, &quot;holdingImageURL&quot;: &quot;https://cdn.example.com/bbc/$recipe/reel.jpg&quot;, &quot;items&quot;: [{&quot;versionID&quot;: &quot;p1414141&quot;, &quot;duration&quot;: 300}]}}]}}"></script></body></html>)G37"},
    {"BBC_PAGE_simorgh-legacy", R"G37(<html><head><title>Article Title - BBC News</title><meta property="og:title" content="OG Article Title"><meta property="og:description" content="OG article description."><script type="application/ld+json">{"@context": "https://schema.org", "@type": "VideoObject", "name": "JSON-LD Title", "description": "JSON-LD description.", "uploadDate": "2024-01-02T03:04:05Z"}</script></head><body><script>window.SIMORGH_DATA = {"pageData": {"promo": {"summary": "Promo summary.", "media": {"id": "block1", "playlist": [{"url": "https://cdn.example.com/bbc/legacy.mp4", "format": "mp4", "bitrate": 1500000}, {"url": "not a url", "format": "mp4", "bitrate": 1}]}}, "content": {"model": {"blocks": [{"type": "legacyMedia", "model": {"blocks": [{"type": "aresMedia", "model": {"blocks": [{"type": "aresMediaMetadata", "model": {"blockId": "block1", "title": "Legacy Media Title", "imageUrl": "https://cdn.example.com/bbc/$recipe/legacy.jpg", "synopses": {"long": "Legacy long synopsis."}, "firstPublished": 1700002000000}}]}}]}}]}}}};</script></body></html>)G37"},
    {"BBC_PAGE_simorgh-video", R"G37(<html><head><title>Article Title - BBC News</title><meta property="og:title" content="OG Article Title"><meta property="og:description" content="OG article description."><script type="application/ld+json">{"@context": "https://schema.org", "@type": "VideoObject", "name": "JSON-LD Title", "description": "JSON-LD description.", "uploadDate": "2024-01-02T03:04:05Z"}</script></head><body><script>window.SIMORGH_DATA = {"pageData": {"content": {"model": {"blocks": [{"type": "video", "model": {"blocks": [{"type": "aresMedia", "model": {"blocks": [{"type": "aresMediaMetadata", "model": {"title": "Simorgh Title", "imageUrl": "https://cdn.example.com/bbc/$recipe/simorgh.jpg", "synopses": {"short": "Simorgh synopsis."}, "versions": [{"versionId": "p2222222", "duration": 780, "availableFrom": 1700001000000}]}}]}}]}}]}}}};</script></body></html>)G37"},
    {"BBC_PAGE_single", R"G37(<html><head><title>Article Title - BBC News</title><meta property="og:title" content="OG Article Title"><meta property="og:description" content="OG article description."><script type="application/ld+json">{"@context": "https://schema.org", "@type": "VideoObject", "name": "JSON-LD Title", "description": "JSON-LD description.", "uploadDate": "2024-01-02T03:04:05Z"}</script></head><body><div data-video-player-vpid="p1313131"></div><script>var digitalData = {"page": {"pageInfo": {"pageName": "Digital Title", "description": "Digital description.", "publicationDate": "2024-02-03T04:05:06Z"}}};
</script></body></html>)G37"},
    {"BBC_PAGE_smp", R"G37(<html><head><title>Article Title - BBC News</title><meta property="og:title" content="OG Article Title"><meta property="og:description" content="OG article description."><script type="application/ld+json">{"@context": "https://schema.org", "@type": "VideoObject", "name": "JSON-LD Title", "description": "JSON-LD description.", "uploadDate": "2024-01-02T03:04:05Z"}</script></head><body><script>new SMP({"playerSettings": {"externalEmbedUrl": "https://www.bbc.co.uk/programmes/p2424242"}});setPlaylist("https://www.bbc.co.uk/iplayer/episode/p2424243");</script></body></html>)G37"},
    {"BBC_PAGE_sxml", R"G37(<html><head><title>Article Title - BBC News</title><meta property="og:title" content="OG Article Title"><meta property="og:description" content="OG article description."><script type="application/ld+json">{"@context": "https://schema.org", "@type": "VideoObject", "name": "JSON-LD Title", "description": "JSON-LD description.", "uploadDate": "2024-01-02T03:04:05Z"}</script></head><body><param name="playlist" value="https://www.bbc.co.uk/playlist/p6666666/playlist.sxml"></body></html>)G37"},
    {"BBC_PAGE_vxp", R"G37(<html><head><title>Article Title - BBC News</title><meta property="og:title" content="OG Article Title"><meta property="og:description" content="OG article description."><script type="application/ld+json">{"@context": "https://schema.org", "@type": "VideoObject", "name": "JSON-LD Title", "description": "JSON-LD description.", "uploadDate": "2024-01-02T03:04:05Z"}</script></head><body><script class="vxp-playlist-data" type="application/json">[{"advert": {"assetId": "other"}, "media": {"externalId": "p2727272", "caption": "VXP Other", "durationInSeconds": 30}},{"advert": {"assetId": "27272727"}, "media": {"externalId": "p2727273", "caption": "VXP Match", "durationInSeconds": 45}}]</script></body></html>)G37"},
    {"BBC_PLAYLIST_JSON", R"G37({"allAvailableVersions": [{"types": ["Original", "AudioDescribed"], "smpConfig": {"title": "Playlist Title", "summary": "Playlist summary.", "items": [{"kind": "programme", "vpid": "p4444444", "duration": 1800}, {"kind": "other", "vpid": "p9999999", "duration": 1}]}}, {"types": ["Signed"], "smpConfig": {"title": "Playlist Title Signed", "summary": "Signed summary.", "items": [{"kind": "radioProgramme", "vpid": "p4444445", "duration": 1900}]}}]})G37"},
    {"BBC_PLAYLIST_PAGE1", R"G37(<html><head><meta property="og:title" content="Playlist OG Title"><meta property="og:description" content="Playlist description."></head><body><div data-pid="p3131313"></div><div data-pid="p3131314"></div><li class="pagination__next"><a href="/programmes/b3131313/episodes?page=2">Next</a></li></body></html>)G37"},
    {"BBC_PLAYLIST_PAGE2", R"G37(<html><head><meta property="og:title" content="Playlist OG Title"><meta property="og:description" content="Playlist description."></head><body><div data-pid="p3131315"></div></body></html>)G37"},
    {"BIOGRAPHY_PAGE", R"G37(<html><body><phoenix-iframe src="https://www.biography.com/player/6003"></phoenix-iframe></body></html>)G37"},
    {"BROADCAST_1endABC", R"G37({"data": {"broadcast": {"broadcast_id": "bcast-end", "state": "ended", "available_for_replay": false, "scheduled_start_time": 1700000000000, "media_key": "mk-bcast-end", "width": 1280, "height": 720, "status": "Broadcast status title", "total_watching": 123, "total_watched": 4567, "start_time": 1699990000000, "image_url_small": "https://cdn.example.com/tw/b-small.jpg", "image_url_medium": "https://cdn.example.com/tw/b-medium.jpg", "image_url": "not a url", "user_results": {"result": {"core": {"name": "Broad <b>Caster</b>", "screen_name": "caster"}}}}}})G37"},
    {"BROADCAST_1geoABC", R"G37({"data": {"broadcast": {"broadcast_id": "bcast-geo", "state": "running", "available_for_replay": true, "scheduled_start_time": 1700000000000, "media_key": "mk-bcast-geo", "width": 1280, "height": 720, "status": "Broadcast status title", "total_watching": 123, "total_watched": 4567, "start_time": 1699990000000, "image_url_small": "https://cdn.example.com/tw/b-small.jpg", "image_url_medium": "https://cdn.example.com/tw/b-medium.jpg", "image_url": "not a url", "user_results": {"result": {"core": {"name": "Broad <b>Caster</b>", "screen_name": "caster"}}}}}})G37"},
    {"BROADCAST_1runABC", R"G37({"data": {"broadcast": {"broadcast_id": "bcast-run", "state": "running", "available_for_replay": true, "scheduled_start_time": 1700000000000, "media_key": "mk-bcast-run", "width": 1280, "height": 720, "status": "Broadcast status title", "total_watching": 123, "total_watched": 4567, "start_time": 1699990000000, "image_url_small": "https://cdn.example.com/tw/b-small.jpg", "image_url_medium": "https://cdn.example.com/tw/b-medium.jpg", "image_url": "not a url", "user_results": {"result": {"core": {"name": "Broad <b>Caster</b>", "screen_name": "caster"}}}}}})G37"},
    {"BROADCAST_1upABC", R"G37({"data": {"broadcast": {"broadcast_id": "bcast-up", "state": "notstarted", "available_for_replay": true, "scheduled_start_time": 1700000000000, "media_key": "mk-bcast-up", "width": 1280, "height": 720, "status": "Broadcast status title", "total_watching": 123, "total_watched": 4567, "start_time": 1699990000000, "image_url_small": "https://cdn.example.com/tw/b-small.jpg", "image_url_medium": "https://cdn.example.com/tw/b-medium.jpg", "image_url": "not a url", "user_results": {"result": {"core": {"name": "Broad <b>Caster</b>", "screen_name": "caster"}}}}}})G37"},
    {"CAPTIONS_XML", R"G37(<tt xmlns="http://www.w3.org/ns/ttml"><body/></tt>)G37"},
    {"EVENT_BROADCAST", R"G37({"twitter_objects": {"tweets": [], "broadcasts": [{"broadcast_id": "1runABC"}]}})G37"},
    {"EVENT_TWEETS", R"G37({"twitter_objects": {"tweets": [{"id_str": "1001"}, {"id_str": "1002"}], "live_events": {"555": {"title": "Event <i>Title</i>"}}}})G37"},
    {"GUEST", R"G37({"guest_token": "fixture-guest-token"})G37"},
    {"LEGACY_NO_ITEMS", R"G37(<playlist xmlns="http://bbc.co.uk/2008/emp/playlist"><noItems reason="preAvailability"/></playlist>)G37"},
    {"LEGACY_PLAYLIST", R"G37(<playlist xmlns="http://bbc.co.uk/2008/emp/playlist"><title>Legacy Title</title><summary>Legacy summary.</summary><item kind="programme" identifier="p6666666" duration="2400"/></playlist>)G37"},
    {"LEGACY_TWEET", R"G37({"full_text": "Legacy tweet https://t.co/xyz", "created_at": "Fri Oct 12 20:19:24 +0000 2018", "favorite_count": 10, "retweet_count": 2, "reply_count": 1, "user": {"name": "Legacy User", "screen_name": "legacyuser", "id_str": "313131"}, "entities": {"hashtags": [{"text": "legacy"}], "urls": []}, "extended_entities": {"media": [{"id_str": "9201", "type": "video", "media_url_https": "https://cdn.example.com/tw/9201.jpg", "sizes": {"small": {"w": 340, "h": 191}, "large": {"w": 1280, "h": 720}}, "original_info": {"width": 1920, "height": 1080}, "video_info": {"duration_millis": 12345, "variants": [{"url": "https://cdn.example.com/tw/1280x720/vid.mp4", "bitrate": 2176000, "content_type": "video/mp4"}, {"url": "https://cdn.example.com/tw/640x360/vid.mp4", "bit_rate": 832000, "content_type": "video/mp4"}, {"url": "https://cdn.example.com/tw/master.m3u8", "content_type": "application/x-mpegURL"}]}}]}})G37"},
    {"M3U8_MASTER", R"G37(#EXTM3U
#EXT-X-VERSION:3
#EXT-X-STREAM-INF:BANDWIDTH=800000,RESOLUTION=640x360,CODECS="avc1.4d401e,mp4a.40.2"
low.m3u8
#EXT-X-STREAM-INF:BANDWIDTH=2500000,RESOLUTION=1280x720,CODECS="avc1.64001f,mp4a.40.2"
high.m3u8
)G37"},
    {"MEDIA_SELECTOR_MAIN", R"G37({"media": [{"kind": "video", "bitrate": 2500, "encoding": "h264", "width": 1280, "height": 720, "media_file_size": 123456, "connection": [{"href": "https://cdn.example.com/bbc/master.m3u8", "supplier": "akamai_hls", "transferFormat": "hls", "protocol": "https", "kind": "href"}, {"href": "https://cdn.example.com/bbc/direct.mp4", "protocol": "https", "kind": "href"}, {"href": "https://cdn.example.com/bbc/direct.mp4", "protocol": "https", "kind": "href"}]}, {"kind": "captions", "connection": [{"href": "https://cdn.example.com/bbc/captions.xml"}]}]})G37"},
    {"MEDIA_SELECTOR_PC", R"G37({"media": [{"kind": "audio", "bitrate": 128, "encoding": "aac", "connection": [{"href": "https://cdn.example.com/bbc/audio.m4a", "supplier": "audio_cdn", "protocol": "https", "kind": "href"}]}, {"kind": "video", "bitrate": 2500, "encoding": "h264", "connection": [{"href": "https://cdn.example.com/bbc/manifest.mpd", "supplier": "dash_cdn", "transferFormat": "dash", "protocol": "https", "kind": "href"}, {"href": "https://cdn.example.com/bbc/playlist.asx", "supplier": "asx", "protocol": "https", "kind": "href"}, {"href": null, "supplier": "rtmp_cdn", "protocol": "rtmp", "kind": "href", "server": "rtmp.example.com", "application": "ondemand", "authString": "auth=1", "identifier": "mp4:video.mp4"}]}]})G37"},
    {"MPD", R"G37(<?xml version="1.0" encoding="UTF-8"?>
<MPD xmlns="urn:mpeg:dash:schema:mpd:2011" mediaPresentationDuration="PT60S" type="static">
  <Period id="p0" duration="PT60S">
    <AdaptationSet mimeType="video/mp4" contentType="video">
      <SegmentTemplate timescale="1" duration="6" media="seg-$Number$.m4s" initialization="init-$Bandwidth$.m4s"/>
      <Representation id="v720" bandwidth="2500000" width="1280" height="720" codecs="avc1.64001f" frameRate="30"/>
      <Representation id="v360" bandwidth="800000" width="640" height="360" codecs="avc1.4d401e"/>
    </AdaptationSet>
  </Period>
</MPD>)G37"},
    {"SPACE_1OdJrENDabcde", R"G37({"data": {"audioSpace": {"metadata": {"state": "ended", "title": "Space Title", "media_key": "mk-space-end", "is_space_available_for_replay": false, "started_at": 1700001000000, "scheduled_start": 1700000000000, "created_at": 1699999000000, "creator_results": {"result": {"core": {"name": "Space Host", "screen_name": "host"}, "avatar": {"image_url": "https://cdn.example.com/tw/host_normal.jpg"}}}}, "participants": {"speakers": [{"display_name": "Alice"}, {"display_name": "Bob"}]}}}})G37"},
    {"SPACE_1OdJrPOSTabcd", R"G37({"data": {"audioSpace": {"metadata": {"state": "timedout", "title": "Space Title", "media_key": null, "is_space_available_for_replay": true, "started_at": 1700001000000, "scheduled_start": 1700000000000, "created_at": 1699999000000, "creator_results": {"result": {"core": {"name": "Space Host", "screen_name": "host"}, "avatar": {"image_url": "https://cdn.example.com/tw/host_normal.jpg"}}}}, "participants": {"speakers": [{"display_name": "Alice"}, {"display_name": "Bob"}]}}}})G37"},
    {"SPACE_1OdJrRUNabcde", R"G37({"data": {"audioSpace": {"metadata": {"state": "running", "title": "Space Title", "media_key": "mk-space-run", "is_space_available_for_replay": true, "started_at": 1700001000000, "scheduled_start": 1700000000000, "created_at": 1699999000000, "creator_results": {"result": {"core": {"name": "Space Host", "screen_name": "host"}, "avatar": {"image_url": "https://cdn.example.com/tw/host_normal.jpg"}}}}, "participants": {"speakers": [{"display_name": "Alice"}, {"display_name": "Bob"}]}}}})G37"},
    {"SPACE_1OdJrUPPabcde", R"G37({"data": {"audioSpace": {"metadata": {"state": "notstarted", "title": "Space Title", "media_key": "mk-space-up", "is_space_available_for_replay": true, "started_at": null, "scheduled_start": 1700000000000, "created_at": 1699999000000, "creator_results": {"result": {"core": {"name": "Space Host", "screen_name": "host"}, "avatar": {"image_url": "https://cdn.example.com/tw/host_normal.jpg"}}}}, "participants": {"speakers": [{"display_name": "Alice"}, {"display_name": "Bob"}]}}}})G37"},
    {"SYNDICATION_TWEET", R"G37({"text": "Syndication tweet", "created_at": "2018-10-13T20:19:24.000Z", "favorite_count": 20, "retweet_count": 4, "user": {"name": "Syn User", "screen_name": "synuser", "id_str": "515151"}, "entities": {"hashtags": [{"text": "syn"}], "urls": []}, "mediaDetails": [{"id_str": "unused", "type": "video", "media_url_https": "https://cdn.example.com/tw/unused.jpg", "sizes": {"small": {"w": 340, "h": 191}, "large": {"w": 1280, "h": 720}}, "original_info": {"width": 1920, "height": 1080}, "video_info": {"duration_millis": 5000, "variants": [{"url": "https://cdn.example.com/tw/ext_tw_video/9301/720x720/vid.mp4", "bitrate": 1000000}]}}]})G37"},
    {"TP_METADATA", R"G37({"title": "TP Title", "description": "TP description.", "defaultThumbnailUrl": "https://cdn.example.com/aen/thumb.jpg", "duration": 2592000, "pubDate": 1338306241000, "billingCode": "AENE-NEW", "author": "TP Author", "categories": [{"label": "category", "name": "Mountain Men"}, {"label": "other", "name": "Ignored"}], "keywords": "history; mountain, men", "ratings": [{"rating": "TV-PG"}], "AETN$seasonNumber": "1", "AETN$episodeNumber": "2", "AETN$seriesTitle": "TP Series", "chapters": [{"startTime": 0, "endTime": 600000}, {"startTime": 600000, "endTime": 2592000}], "captions": [{"src": "https://cdn.example.com/aen/caps.vtt", "lang": "en", "type": "text/vtt"}]})G37"},
    {"TP_SMIL_A", R"G37(<smil xmlns="http://www.w3.org/2005/SMIL21/Language"><head><meta base="https://cdn.example.com/aen/"/></head><body><switch><video src="master.m3u8" system-bitrate="2500000" width="1280" height="720"/><video src="a-720.mp4" system-bitrate="2500000" width="1280" height="720"/></switch><textstream src="en.vtt" systemLanguage="en" type="text/vtt"/></body></smil>)G37"},
    {"TP_SMIL_B", R"G37(<smil xmlns="http://www.w3.org/2005/SMIL21/Language"><head><meta base="https://cdn.example.com/aen/"/></head><body><switch><video src="b-360.mp4" system-bitrate="800000" width="640" height="360"/></switch></body></smil>)G37"},
    {"TP_SMIL_UNAVAILABLE", R"G37(<smil xmlns="http://www.w3.org/2005/SMIL21/Language"><body><ref src="http://link.theplatform.com/s/errorFiles/Unavailable.mp4" abstract="Content unavailable here"><param name="exception" value="Unavailable"/></ref></body></smil>)G37"},
    {"TWEET_1001", R"G37({"data": {"tweetResult": {"result": {"__typename": "Tweet", "legacy": {"full_text": "Hello world https://t.co/abc123\nsecond line", "created_at": "Wed Oct 10 20:19:24 +0000 2018", "favorite_count": 111, "retweet_count": 22, "reply_count": 3, "possibly_sensitive": false, "entities": {"hashtags": [{"text": "hello"}, {"text": "world"}], "urls": [{"expanded_url": "https://example.com/expanded"}]}, "extended_entities": {"media": [{"id_str": "9001", "type": "video", "media_url_https": "https://cdn.example.com/tw/9001.jpg", "sizes": {"small": {"w": 340, "h": 191}, "large": {"w": 1280, "h": 720}}, "original_info": {"width": 1920, "height": 1080}, "video_info": {"duration_millis": 12345, "variants": [{"url": "https://cdn.example.com/tw/1280x720/vid.mp4", "bitrate": 2176000, "content_type": "video/mp4"}, {"url": "https://cdn.example.com/tw/640x360/vid.mp4", "bit_rate": 832000, "content_type": "video/mp4"}, {"url": "https://cdn.example.com/tw/master.m3u8", "content_type": "application/x-mpegURL"}]}}]}}, "core": {"user_results": {"result": {"legacy": {"name": "Test User", "screen_name": "testuser", "id_str": "424242"}}}}, "views": {"count": "98765"}}}}})G37"},
    {"TWEET_1002", R"G37({"data": {"tweetResult": {"result": {"__typename": "Tweet", "legacy": {"full_text": "Hello world https://t.co/abc123\nsecond line", "created_at": "Wed Oct 10 20:19:24 +0000 2018", "favorite_count": 111, "retweet_count": 22, "reply_count": 3, "possibly_sensitive": false, "entities": {"hashtags": [{"text": "hello"}, {"text": "world"}], "urls": [{"expanded_url": "https://example.com/expanded"}]}, "extended_entities": {"media": [{"id_str": "9002", "type": "video", "media_url_https": "https://cdn.example.com/tw/9002.jpg", "sizes": {"small": {"w": 340, "h": 191}, "large": {"w": 1280, "h": 720}}, "original_info": {"width": 1920, "height": 1080}, "video_info": {"duration_millis": 12345, "variants": [{"url": "https://cdn.example.com/tw/1280x720/vid.mp4", "bitrate": 2176000, "content_type": "video/mp4"}, {"url": "https://cdn.example.com/tw/640x360/vid.mp4", "bit_rate": 832000, "content_type": "video/mp4"}, {"url": "https://cdn.example.com/tw/master.m3u8", "content_type": "application/x-mpegURL"}]}}, {"id_str": "9003", "type": "video", "media_url_https": "https://cdn.example.com/tw/9003.jpg", "sizes": {"small": {"w": 340, "h": 191}, "large": {"w": 1280, "h": 720}}, "original_info": {"width": 1920, "height": 1080}, "video_info": {"duration_millis": 12345, "variants": [{"url": "https://cdn.example.com/tw/320x180/vid2.mp4", "bitrate": 256000}]}}]}}, "core": {"user_results": {"result": {"legacy": {"name": "Test User", "screen_name": "testuser", "id_str": "424242"}}}}, "views": {"count": "98765"}}}}})G37"},
    {"TWEET_1003", R"G37({"data": {"tweetResult": {"result": {"__typename": "Tweet", "legacy": {"full_text": "Hello world https://t.co/abc123\nsecond line", "created_at": "Wed Oct 10 20:19:24 +0000 2018", "favorite_count": 111, "retweet_count": 22, "reply_count": 3, "possibly_sensitive": false, "entities": {"hashtags": [{"text": "hello"}, {"text": "world"}], "urls": [{"expanded_url": "https://example.com/expanded"}]}, "extended_entities": {"media": []}}, "core": {"user_results": {"result": {"legacy": {"name": "Test User", "screen_name": "testuser", "id_str": "424242"}}}}, "views": {"count": "98765"}, "card": {"legacy": {"name": "summary_large_image:broadcast", "url": "https://t.co/cardurl", "binding_values": [{"key": "broadcast_url", "value": {"type": "STRING", "string_value": "https://twitter.com/i/broadcasts/1abcDEF"}}]}}}}}})G37"},
    {"TWEET_1004", R"G37({"data": {"tweetResult": {"result": {"__typename": "Tweet", "legacy": {"full_text": "Hello world https://t.co/abc123\nsecond line", "created_at": "Wed Oct 10 20:19:24 +0000 2018", "favorite_count": 111, "retweet_count": 22, "reply_count": 3, "possibly_sensitive": false, "entities": {"hashtags": [{"text": "hello"}, {"text": "world"}], "urls": [{"expanded_url": "https://example.com/expanded"}]}, "extended_entities": {"media": []}}, "core": {"user_results": {"result": {"legacy": {"name": "Test User", "screen_name": "testuser", "id_str": "424242"}}}}, "views": {"count": "98765"}, "card": {"legacy": {"name": "unified_card", "url": "https://t.co/cardurl", "binding_values": [{"key": "unified_card", "value": {"type": "STRING", "string_value": "{\"media_entities\": {\"m1\": {\"id_str\": \"9004\", \"type\": \"video\", \"media_url_https\": \"https://cdn.example.com/tw/9004.jpg\", \"sizes\": {\"small\": {\"w\": 340, \"h\": 191}, \"large\": {\"w\": 1280, \"h\": 720}}, \"original_info\": {\"width\": 1920, \"height\": 1080}, \"video_info\": {\"duration_millis\": 12345, \"variants\": [{\"url\": \"https://cdn.example.com/tw/1280x720/vid.mp4\", \"bitrate\": 2176000, \"content_type\": \"video/mp4\"}, {\"url\": \"https://cdn.example.com/tw/640x360/vid.mp4\", \"bit_rate\": 832000, \"content_type\": \"video/mp4\"}, {\"url\": \"https://cdn.example.com/tw/master.m3u8\", \"content_type\": \"application/x-mpegURL\"}]}}, \"m2\": {\"id_str\": \"9005\", \"type\": \"photo\", \"media_url_https\": \"https://cdn.example.com/tw/9005.jpg\", \"sizes\": {\"small\": {\"w\": 340, \"h\": 191}, \"large\": {\"w\": 1280, \"h\": 720}}, \"original_info\": {\"width\": 1920, \"height\": 1080}, \"video_info\": {\"duration_millis\": 12345, \"variants\": [{\"url\": \"https://cdn.example.com/tw/1280x720/vid.mp4\", \"bitrate\": 2176000, \"content_type\": \"video/mp4\"}, {\"url\": \"https://cdn.example.com/tw/640x360/vid.mp4\", \"bit_rate\": 832000, \"content_type\": \"video/mp4\"}, {\"url\": \"https://cdn.example.com/tw/master.m3u8\", \"content_type\": \"application/x-mpegURL\"}]}}}}"}}]}}}}}})G37"},
    {"TWEET_1005", R"G37({"data": {"tweetResult": {"result": {"__typename": "Tweet", "legacy": {"full_text": "Hello world https://t.co/abc123\nsecond line", "created_at": "Wed Oct 10 20:19:24 +0000 2018", "favorite_count": 111, "retweet_count": 22, "reply_count": 3, "possibly_sensitive": false, "entities": {"hashtags": [{"text": "hello"}, {"text": "world"}], "urls": [{"expanded_url": "https://example.com/expanded"}]}, "extended_entities": {"media": []}}, "core": {"user_results": {"result": {"legacy": {"name": "Test User", "screen_name": "testuser", "id_str": "424242"}}}}, "views": {"count": "98765"}, "card": {"legacy": {"name": "amplify", "url": "https://t.co/cardurl", "binding_values": [{"key": "amplify_url_vmap", "value": {"type": "STRING", "string_value": "https://cdn.example.com/vmap/card.xml"}}, {"key": "amplify_content_id", "value": {"type": "STRING", "string_value": "content-1005"}}, {"key": "player_image_small", "value": {"type": "IMAGE", "image_value": {"url": "https://cdn.example.com/tw/card-small.jpg", "width": 320, "height": 180}}}, {"key": "player_image", "value": {"type": "IMAGE", "image_value": {"url": "https://cdn.example.com/tw/player-placeholder.jpg", "width": 640, "height": 360}}}, {"key": "player_image_large", "value": {"type": "IMAGE", "image_value": {"url": "https://cdn.example.com/tw/card-large.jpg", "width": 1280, "height": 720}}}, {"key": "content_duration_seconds", "value": {"type": "INTEGER", "integer_value": 42}}]}}}}}})G37"},
    {"TWEET_1006", R"G37({"data": {"tweetResult": {"result": {"__typename": "Tweet", "legacy": {"full_text": "Hello world https://t.co/abc123\nsecond line", "created_at": "Wed Oct 10 20:19:24 +0000 2018", "favorite_count": 111, "retweet_count": 22, "reply_count": 3, "possibly_sensitive": false, "entities": {"hashtags": [{"text": "hello"}, {"text": "world"}], "urls": [{"expanded_url": "https://example.com/expanded"}]}, "extended_entities": {"media": []}}, "core": {"user_results": {"result": {"legacy": {"name": "Test User", "screen_name": "testuser", "id_str": "424242"}}}}, "views": {"count": "98765"}, "card": {"legacy": {"name": "player", "url": "https://t.co/cardurl", "binding_values": [{"key": "player_url", "value": {"type": "STRING", "string_value": "https://example.com/player/1006"}}]}}}}}})G37"},
    {"TWEET_1007", R"G37({"data": {"tweetResult": {"result": {"__typename": "Tweet", "legacy": {"full_text": "Hello world https://t.co/abc123\nsecond line", "created_at": "Wed Oct 10 20:19:24 +0000 2018", "favorite_count": 111, "retweet_count": 22, "reply_count": 3, "possibly_sensitive": false, "entities": {"hashtags": [{"text": "hello"}, {"text": "world"}], "urls": [{"expanded_url": "https://example.com/expanded"}]}, "extended_entities": {"media": []}}, "core": {"user_results": {"result": {"legacy": {"name": "Test User", "screen_name": "testuser", "id_str": "424242"}}}}, "views": {"count": "98765"}, "card": {"legacy": {"name": "summary", "url": "https://t.co/cardurl", "binding_values": [{"key": "card_url", "value": {"type": "STRING", "string_value": "https://example.com/summary/1007"}}]}}}}}})G37"},
    {"TWEET_1008", R"G37({"data": {"tweetResult": {"result": {"__typename": "Tweet", "legacy": {"full_text": "Hello world https://t.co/abc123\nsecond line", "created_at": "Wed Oct 10 20:19:24 +0000 2018", "favorite_count": 111, "retweet_count": 22, "reply_count": 3, "possibly_sensitive": false, "entities": {"hashtags": [{"text": "hello"}, {"text": "world"}], "urls": [{"expanded_url": "https://example.com/expanded"}]}, "extended_entities": {"media": []}}, "core": {"user_results": {"result": {"legacy": {"name": "Test User", "screen_name": "testuser", "id_str": "424242"}}}}, "views": {"count": "98765"}, "card": {"legacy": {"name": "audiospace", "url": "https://t.co/cardurl", "binding_values": [{"key": "id", "value": {"type": "STRING", "string_value": "1OdJrXYZabcde"}}]}}}}}})G37"},
    {"TWEET_1009", R"G37({"data": {"tweetResult": {"result": {"__typename": "Tweet", "legacy": {"full_text": "Hello world https://t.co/abc123\nsecond line", "created_at": "Wed Oct 10 20:19:24 +0000 2018", "favorite_count": 111, "retweet_count": 22, "reply_count": 3, "possibly_sensitive": false, "entities": {"hashtags": [{"text": "hello"}, {"text": "world"}], "urls": [{"expanded_url": "https://example.com/expanded"}]}, "extended_entities": {"media": []}}, "core": {"user_results": {"result": {"legacy": {"name": "Test User", "screen_name": "testuser", "id_str": "424242"}}}}, "views": {"count": "98765"}}}}})G37"},
    {"TWEET_1010", R"G37({"data": {"tweetResult": {"result": {"__typename": "Tweet", "legacy": {"full_text": "Hello world https://t.co/abc123\nsecond line", "created_at": "Wed Oct 10 20:19:24 +0000 2018", "favorite_count": 111, "retweet_count": 22, "reply_count": 3, "possibly_sensitive": false, "entities": {"hashtags": [], "urls": []}, "extended_entities": {"media": []}}, "core": {"user_results": {"result": {"legacy": {"name": "Test User", "screen_name": "testuser", "id_str": "424242"}}}}, "views": {"count": "98765"}}}}})G37"},
    {"TWEET_1011", R"G37({"data": {"tweetResult": {"result": {"__typename": "TweetTombstone", "tombstone": {"text": {"text": "This Tweet was deleted. Learn more"}}}}}})G37"},
    {"TWEET_1012", R"G37({"data": {"tweetResult": {"result": {"__typename": "TweetUnavailable", "reason": "Protected"}}}})G37"},
    {"TWEET_1013", R"G37({"data": {"tweetResult": {"result": {"__typename": "Tweet", "legacy": {"full_text": "Hello world https://t.co/abc123\nsecond line", "created_at": "Wed Oct 10 20:19:24 +0000 2018", "favorite_count": 111, "retweet_count": 22, "reply_count": 3, "possibly_sensitive": false, "entities": {"hashtags": [{"text": "hello"}, {"text": "world"}], "urls": [{"expanded_url": "https://example.com/expanded"}]}, "extended_entities": {"media": [{"id_str": "9001", "type": "video", "media_url_https": "https://cdn.example.com/tw/9001.jpg", "sizes": {"small": {"w": 340, "h": 191}, "large": {"w": 1280, "h": 720}}, "original_info": {"width": 1920, "height": 1080}, "video_info": {"duration_millis": 12345, "variants": [{"url": "https://cdn.example.com/tw/1280x720/vid.mp4", "bitrate": 2176000, "content_type": "video/mp4"}, {"url": "https://cdn.example.com/tw/640x360/vid.mp4", "bit_rate": 832000, "content_type": "video/mp4"}, {"url": "https://cdn.example.com/tw/master.m3u8", "content_type": "application/x-mpegURL"}]}}]}, "retweeted_status_result": {"result": {"legacy": {"full_text": "Original tweet text", "created_at": "Thu Oct 11 20:19:24 +0000 2018", "favorite_count": 5, "retweet_count": 6, "reply_count": 7, "entities": {"hashtags": [{"text": "orig"}], "urls": []}, "extended_entities": {"media": [{"id_str": "9013", "type": "video", "media_url_https": "https://cdn.example.com/tw/9013.jpg", "sizes": {"small": {"w": 340, "h": 191}, "large": {"w": 1280, "h": 720}}, "original_info": {"width": 1920, "height": 1080}, "video_info": {"duration_millis": 12345, "variants": [{"url": "https://cdn.example.com/tw/1280x720/vid.mp4", "bitrate": 2176000, "content_type": "video/mp4"}, {"url": "https://cdn.example.com/tw/640x360/vid.mp4", "bit_rate": 832000, "content_type": "video/mp4"}, {"url": "https://cdn.example.com/tw/master.m3u8", "content_type": "application/x-mpegURL"}]}}]}}, "core": {"user_results": {"result": {"legacy": {"name": "Original User", "screen_name": "origuser", "id_str": "777"}}}}}}}, "core": {"user_results": {"result": {"legacy": {"name": "Test User", "screen_name": "testuser", "id_str": "424242"}}}}, "views": {"count": "98765"}}}}})G37"},
    {"TWEET_1014", R"G37({"data": {"tweetResult": {"result": {"__typename": "Tweet", "legacy": {"full_text": "Hello world https://t.co/abc123\nsecond line", "created_at": "Wed Oct 10 20:19:24 +0000 2018", "favorite_count": 111, "retweet_count": 22, "reply_count": 3, "possibly_sensitive": false, "entities": {"hashtags": [{"text": "hello"}, {"text": "world"}], "urls": [{"expanded_url": "https://example.com/expanded"}]}, "extended_entities": {"media": []}}, "core": {"user_results": {"result": {"legacy": {"name": "Test User", "screen_name": "testuser", "id_str": "424242"}}}}, "views": {"count": "98765"}, "quoted_status_result": {"result": {"legacy": {"full_text": "quoted", "extended_entities": {"media": [{"id_str": "9014", "type": "video", "media_url_https": "https://cdn.example.com/tw/9014.jpg", "sizes": {"small": {"w": 340, "h": 191}, "large": {"w": 1280, "h": 720}}, "original_info": {"width": 1920, "height": 1080}, "video_info": {"duration_millis": 12345, "variants": [{"url": "https://cdn.example.com/tw/1280x720/vid.mp4", "bitrate": 2176000, "content_type": "video/mp4"}, {"url": "https://cdn.example.com/tw/640x360/vid.mp4", "bit_rate": 832000, "content_type": "video/mp4"}, {"url": "https://cdn.example.com/tw/master.m3u8", "content_type": "application/x-mpegURL"}]}}]}}}}}}}})G37"},
    {"TWEET_1015", R"G37({"data": {"tweetResult": {"result": {"__typename": "Tweet", "legacy": {"full_text": "Hello world https://t.co/abc123\nsecond line", "created_at": "Wed Oct 10 20:19:24 +0000 2018", "favorite_count": 111, "retweet_count": 22, "reply_count": 3, "possibly_sensitive": false, "entities": {"hashtags": [{"text": "hello"}, {"text": "world"}], "urls": [{"expanded_url": "https://example.com/expanded"}]}, "extended_entities": {"media": [{"id_str": "9015", "type": "photo", "media_url_https": "https://cdn.example.com/tw/9015.jpg", "sizes": {"small": {"w": 340, "h": 191}, "large": {"w": 1280, "h": 720}}, "original_info": {"width": 1920, "height": 1080}, "video_info": {"duration_millis": 12345, "variants": [{"url": "https://cdn.example.com/tw/1280x720/vid.mp4", "bitrate": 2176000, "content_type": "video/mp4"}, {"url": "https://cdn.example.com/tw/640x360/vid.mp4", "bit_rate": 832000, "content_type": "video/mp4"}, {"url": "https://cdn.example.com/tw/master.m3u8", "content_type": "application/x-mpegURL"}]}}, {"id_str": "9016", "type": "video", "media_url_https": "https://cdn.example.com/tw/9016.jpg", "sizes": {"small": {"w": 340, "h": 191}, "large": {"w": 1280, "h": 720}}, "original_info": {"width": 1920, "height": 1080}, "video_info": {"duration_millis": 12345, "variants": [{"url": "https://cdn.example.com/tw/1280x720/vid.mp4", "bitrate": 2176000, "content_type": "video/mp4"}, {"url": "https://cdn.example.com/tw/640x360/vid.mp4", "bit_rate": 832000, "content_type": "video/mp4"}, {"url": "https://cdn.example.com/tw/master.m3u8", "content_type": "application/x-mpegURL"}]}}]}}, "core": {"user_results": {"result": {"legacy": {"name": "Test User", "screen_name": "testuser", "id_str": "424242"}}}}, "views": {"count": "98765"}}}}})G37"},
    {"TWEET_1016", R"G37({"data": {"tweetResult": {"result": {"__typename": "Tweet", "legacy": {"full_text": "Hello world https://t.co/abc123\nsecond line", "created_at": "Wed Oct 10 20:19:24 +0000 2018", "favorite_count": 111, "retweet_count": 22, "reply_count": 3, "possibly_sensitive": true, "entities": {"hashtags": [{"text": "hello"}, {"text": "world"}], "urls": [{"expanded_url": "https://example.com/expanded"}]}, "extended_entities": {"media": [{"id_str": "9001", "type": "video", "media_url_https": "https://cdn.example.com/tw/9001.jpg", "sizes": {"small": {"w": 340, "h": 191}, "large": {"w": 1280, "h": 720}}, "original_info": {"width": 1920, "height": 1080}, "video_info": {"duration_millis": 12345, "variants": [{"url": "https://cdn.example.com/tw/1280x720/vid.mp4", "bitrate": 2176000, "content_type": "video/mp4"}, {"url": "https://cdn.example.com/tw/640x360/vid.mp4", "bit_rate": 832000, "content_type": "video/mp4"}, {"url": "https://cdn.example.com/tw/master.m3u8", "content_type": "application/x-mpegURL"}]}}]}}, "core": {"user_results": {"result": {"legacy": {"name": "Test User", "screen_name": "testuser", "id_str": "424242"}}}}, "views": {"count": "98765"}}}}})G37"},
    {"VMAP", R"G37(<VMAP xmlns:tw="http://twitter.com/schema/videoVMapV2.xsd"><tw:videoVariant url="https%3A%2F%2Fcdn.example.com%2Fvmap%2F854x480%2Fvid.mp4" bitrate="1200000"/><tw:videoVariant url="https://cdn.example.com/vmap/master.m3u8"/><MediaFile>https://cdn.example.com/vmap/mediafile.mp4</MediaFile></VMAP>)G37"}
};
static const std::string& fix(const std::string& key) {
    static const std::string kEmpty;
    auto it = kFixtures.find(key);
    return it == kFixtures.end() ? kEmpty : it->second;
}
static bool starts_with(const std::string& s, const std::string& p) {
    return s.rfind(p, 0) == 0;
}
static bool contains(const std::string& s, const std::string& sub) {
    return s.find(sub) != std::string::npos;
}
static std::string replace_all(std::string s, const std::string& from,
                               const std::string& to) {
    for (size_t pos = 0; (pos = s.find(from, pos)) != std::string::npos;
         pos += to.size())
        s.replace(pos, from.size(), to);
    return s;
}
// Python _media_selector_simple(vpid)
static std::string media_selector_simple(const std::string& vpid) {
    return "{\"media\": [{\"kind\": \"video\", \"bitrate\": 1500, "
           "\"encoding\": \"h264\", \"width\": 854, \"height\": 480, "
           "\"connection\": [{\"href\": \"https://cdn.example.com/bbc/" +
           vpid +
           ".mp4\", \"supplier\": \"cdn\", \"protocol\": \"https\", "
           "\"kind\": \"href\"}]}]}";
}

static ExtractContext ctx_for(const Value& params = Value::object({})) {
    WebpageFetcher fetch = [](const FetchRequest& req)
        -> std::optional<FetchResult> {
        std::string url = req.url;
        if (auto h = url.find('#'); h != std::string::npos)
            url = url.substr(0, h);
        std::string query_str;
        if (!req.query.empty()) {
            url += (url.find('?') == std::string::npos) ? "?" : "&";
            bool first = true;
            for (const auto& [k, v] : req.query) {
                if (!first) url += "&";
                first = false;
                url += k + "=" + v;
                query_str += k + "=" + v + "&";
            }
        }
        std::string body = req.data.value_or("");
        auto ok = [&](const std::string& content) {
            return std::optional<FetchResult>(FetchResult{content, url});
        };
        // Routing mirrors fake_request in oracle_group37.py, in order
        // (VMAP before generic .m3u8 matters for the amplify card).
        if (starts_with(url, "https://api.x.com/1.1/guest/activate.json"))
            return ok(fix("GUEST"));
        if (starts_with(url, "https://x.com/i/api/graphql/")) {
            std::string hay = url + body;
            for (const auto& [key, content] : kFixtures) {
                if (contains(url, "TweetResultByRestId") &&
                    starts_with(key, "TWEET_") &&
                    contains(hay, key.substr(6)))
                    return ok(content);
                if (contains(url, "BroadcastQuery") &&
                    starts_with(key, "BROADCAST_") &&
                    contains(hay, key.substr(10)))
                    return ok(content);
                if (contains(url, "AudioSpaceById") &&
                    starts_with(key, "SPACE_") &&
                    contains(hay, key.substr(6)))
                    return ok(content);
            }
            return std::nullopt;
        }
        if (starts_with(url, "https://api.x.com/1.1/statuses/show/2001.json"))
            return ok(fix("LEGACY_TWEET"));
        if (starts_with(url, "https://cdn.syndication.twimg.com/tweet-result"))
            return ok(fix("SYNDICATION_TWEET"));
        if (starts_with(url, "https://api.x.com/1.1/live_video_stream/status/")) {
            if (contains(url, "mk-bcast-geo"))
                return ok("{\"source\": {\"noRedirectPlaybackUrl\": "
                          "\"https://cdn.example.com/live_video_stream/"
                          "geoblocked/x.m3u8\"}}");
            if (contains(url, "audio-space") || contains(url, "mk-space-"))
                return ok("{\"source\": {\"location\": "
                          "\"https://cdn.example.com/tw/audio-space/"
                          "master.m3u8\"}}");
            return ok("{\"source\": {\"noRedirectPlaybackUrl\": "
                      "\"https://cdn.example.com/tw/broadcast/master.m3u8"
                      "?type=live\"}}");
        }
        if (starts_with(url, "https://api.x.com/1.1/live_event/1/555/timeline.json"))
            return ok(fix("EVENT_TWEETS"));
        if (starts_with(url, "https://api.x.com/1.1/live_event/1/556/timeline.json"))
            return ok(fix("EVENT_BROADCAST"));
        if (starts_with(url, "https://amp.twimg.com/v/"))
            return ok(fix("AMPLIFY_PAGE"));
        if (starts_with(url, "https://cdn.example.com/vmap/"))
            return ok(fix("VMAP"));
        if (starts_with(url, "https://t.co/unsafe123"))
            return FetchResult{"", "https://twitter.com/safety/"
                                   "unsafe_link_warning?unsafe_link="
                                   "https://example.com/unsafe-target"};
        if (starts_with(url, "https://t.co/"))
            return FetchResult{"", "https://example.com/short-target"};

        // aenetworks
        if (starts_with(url, "https://www.history.com/shows/test-show/season-1/episode-1"))
            return ok(fix("AEN_PAGE"));
        if (starts_with(url, "https://www.mylifetime.com/movies/test-movie"))
            return ok(fix("AEN_MOVIE_PAGE"));
        if (starts_with(url, "https://yoga.appsvcs.aetnd.com/graphql")) {
            if (contains(body, "\"list\"") || contains(body, "list(slug:"))
                return ok(fix("AEN_COLLECTION"));
            return ok(fix("AEN_SHOW"));
        }
        if (starts_with(url, "https://yoga.appsvcs.aetnd.com/")) {
            // C++-only behind-wall case (MVPD/AdobePass not ported):
            // reuse the 6003 fixture with a locked program id.
            if (contains(body, "6100")) {
                std::string locked = fix("AEN_GRAPHQL_6003");
                locked = replace_all(locked, "MEDIA7003", "MEDIA7100");
                locked = replace_all(locked, "\"7003\"", "\"7100\"");
                return ok(locked);
            }
            for (const auto& [key, content] : kFixtures) {
                if (!starts_with(key, "AEN_GRAPHQL_")) continue;
                std::string vid = key.substr(12);
                if (contains(body, "\"videoId\": \"" + vid + "\"") ||
                    contains(body, "\"videoId\":\"" + vid + "\"") ||
                    contains(body, "\"" + vid + "\""))
                    return ok(content);
            }
            return std::nullopt;
        }
        if (starts_with(url, "https://link.theplatform.com/s/PROV1/")) {
            if (contains(url, "format=preview")) {
                if (contains(url, "MEDIA7100")) {
                    std::string meta = fix("TP_METADATA");
                    meta.insert(1, "\"AETN$isBehindWall\": true, ");
                    return ok(meta);
                }
                return ok(fix("TP_METADATA"));
            }
            if (contains(url, "assetTypes=high_video_ak"))
                return ok(fix("TP_SMIL_A"));
            if (contains(url, "switch=hls_high_fastly"))
                return ok(fix("TP_SMIL_B"));
            return ok(fix("TP_SMIL_UNAVAILABLE"));
        }
        if (starts_with(url, "https://www.biography.com/video/"))
            return ok(fix("BIOGRAPHY_PAGE"));

        // bbc mediaselector / manifests
        if (starts_with(url, "https://open.live.bbc.co.uk/mediaselector/")) {
            auto set_pos = url.find("/mediaset/");
            auto vpid_pos = url.find("/vpid/");
            std::string media_set =
                url.substr(set_pos + 10, vpid_pos - (set_pos + 10));
            std::string vpid = url.substr(vpid_pos + 6);
            if (auto q = vpid.find_first_of("?/"); q != std::string::npos)
                vpid = vpid.substr(0, q);
            if (vpid == "p1111111") {
                if (media_set == "iptv-all")
                    return ok(fix("MEDIA_SELECTOR_MAIN"));
                return ok(fix("MEDIA_SELECTOR_PC"));
            }
            if ((vpid == "p4444444" || vpid == "p4444445") &&
                media_set == "iptv-all")
                return ok("{\"result\": \"selectionunavailable\"}");
            if (media_set == "pc") return ok(media_selector_simple(vpid));
            return ok("{\"result\": \"selectionunavailable\"}");
        }
        if (starts_with(url, "https://cdn.example.com/bbc/playlist.asx"))
            return ok(fix("ASX"));
        if (starts_with(url, "https://cdn.example.com/bbc/captions.xml"))
            return ok(fix("CAPTIONS_XML"));
        if (starts_with(url, "http://www.bbc.co.uk/programmes/b3333333/playlist.json"))
            return ok(fix("BBC_PLAYLIST_JSON"));
        if (starts_with(url, "http://www.bbc.co.uk/programmes/b5555555/playlist.json") ||
            starts_with(url, "http://www.bbc.co.uk/programmes/b7777777/playlist.json"))
            return std::nullopt;  // oracle raises HTTP 404 here
        if (starts_with(url, "http://www.bbc.co.uk/iplayer/playlist/b5555555"))
            return ok(fix("LEGACY_PLAYLIST"));
        if (starts_with(url, "http://www.bbc.co.uk/iplayer/playlist/b7777777"))
            return ok(fix("LEGACY_NO_ITEMS"));
        if (contains(url, "playlist.sxml")) return ok(fix("LEGACY_PLAYLIST"));
        if (starts_with(url, "https://graph.ibl.api.bbc.co.uk/")) {
            if (contains(body, "\"perPage\":1") ||
                contains(body, "\"perPage\": 1"))
                return ok("{\"data\": " + fix("BBC_EPISODES") + "}");
            if (contains(body, "\"page\":2") || contains(body, "\"page\": 2")) {
                std::string empty = fix("BBC_EPISODES");
                // results array is the last [...] in the fixture; the
                // C++ extractor only needs an empty results list.
                auto pos = empty.find("\"results\":");
                if (pos != std::string::npos) {
                    auto open = empty.find('[', pos);
                    int depth = 0;
                    for (size_t i = open; i < empty.size(); ++i) {
                        if (empty[i] == '[') ++depth;
                        if (empty[i] == ']' && --depth == 0) {
                            empty.replace(open, i - open + 1, "[]");
                            break;
                        }
                    }
                }
                return ok("{\"data\": " + empty + "}");
            }
            return ok("{\"data\": " + fix("BBC_EPISODES") + "}");
        }
        if (starts_with(url, "http://ibl.api.bbc.co.uk/ibl/v1/groups/")) {
            if (contains(query_str, "per_page=1&")) return ok(fix("BBC_GROUP"));
            if (contains(query_str, "page=2&")) {
                std::string empty = fix("BBC_GROUP");
                auto pos = empty.find("\"elements\":");
                if (pos != std::string::npos) {
                    auto open = empty.find('[', pos);
                    int depth = 0;
                    for (size_t i = open; i < empty.size(); ++i) {
                        if (empty[i] == '[') ++depth;
                        if (empty[i] == ']' && --depth == 0) {
                            empty.replace(open, i - open + 1, "[]");
                            break;
                        }
                    }
                }
                return ok(empty);
            }
            return ok(fix("BBC_GROUP"));
        }
        // bbc pages
        if (starts_with(url, "https://www.bbc.co.uk/iplayer/episode/p1111111"))
            return ok(fix("BBC_PAGE_VPID"));
        if (starts_with(url, "https://www.bbc.co.uk/programmes/b3333333") ||
            starts_with(url, "https://www.bbc.co.uk/programmes/b5555555") ||
            starts_with(url, "https://www.bbc.co.uk/programmes/b7777777"))
            return ok(fix("BBC_PAGE_PLAIN"));
        if (starts_with(url, "https://www.bbc.co.uk/programmes/b8888888"))
            return ok(fix("BBC_PAGE_ERROR"));
        if (starts_with(url, "https://www.bbc.co.uk/programmes/articles/"))
            return ok(fix("BBC_ARTICLE_PAGE"));
        if (starts_with(url, "https://www.bbc.co.uk/programmes/b3131313/episodes")) {
            if (contains(url, "page=2")) return ok(fix("BBC_PLAYLIST_PAGE2"));
            return ok(fix("BBC_PLAYLIST_PAGE1"));
        }
        if (starts_with(url, "https://www.bbc.com/news/")) {
            std::string slug = url.substr(url.rfind('/') + 1);
            if (auto q = slug.find('?'); q != std::string::npos)
                slug = slug.substr(0, q);
            for (const auto& [key, page] : kFixtures) {
                if (!starts_with(key, "BBC_PAGE_")) continue;
                std::string name = key.substr(9);
                if (starts_with(slug, name + "-") || slug == name)
                    return ok(page);
            }
            if (starts_with(slug, "uk-")) return ok(fix("BBC_PAGE_preload-asset"));
            if (starts_with(slug, "vxp-")) return ok(fix("BBC_PAGE_vxp"));
        }
        if (contains(url, ".m3u8")) return ok(fix("M3U8_MASTER"));
        if (contains(url, ".mpd")) return ok(fix("MPD"));
        return std::nullopt;
    };
    return make_context(fetch, params);
}

// ---- accessors ----
static std::string strf(const Value& info, const std::string& key) {
    const Value* v = info.find(key);
    if (!v) return "<missing>";
    if (v->is_string()) return v->as_string();
    if (v->is_number()) {
        double n = v->as_number();
        if (n == static_cast<long long>(n))
            return std::to_string(static_cast<long long>(n));
    }
    return "<null>";
}
static double numf(const Value& info, const std::string& key) {
    const Value* v = info.find(key);
    return (v && v->is_number()) ? v->as_number() : -999999.0;
}
static size_t arr_size(const Value& info, const std::string& key) {
    const Value* v = info.find(key);
    return (v && v->is_array()) ? v->as_array().size() : 9999u;
}
static std::string arr_str(const Value& info, const std::string& key, size_t i) {
    const Value* v = info.find(key);
    if (!v || !v->is_array() || i >= v->as_array().size()) return "<missing>";
    const Value& e = v->as_array()[i];
    return e.is_string() ? e.as_string() : std::string("<null>");
}
static Value entry_at(const Value& info, size_t i) {
    const Value* v = info.find("entries");
    if (!v || !v->is_array() || i >= v->as_array().size())
        return Value::object({});
    return v->as_array()[i];
}
static Value fmt_at(const Value& info, size_t i) {
    const Value* v = info.find("formats");
    if (!v || !v->is_array() || i >= v->as_array().size())
        return Value::object({});
    return v->as_array()[i];
}
static std::string fmt_id(const Value& info, size_t i) {
    return strf(fmt_at(info, i), "format_id");
}
static std::string subs_url(const Value& info, const std::string& lang) {
    const Value* subs = info.find("subtitles");
    if (!subs || !subs->is_object()) return "<missing>";
    const Value* arr = subs->find(lang);
    if (!arr || !arr->is_array() || arr->as_array().empty()) return "<missing>";
    return strf(arr->as_array()[0], "url");
}

int main() {
    // Registration: 19 concrete extractors (7 twitter + 6 aenetworks
    // + 6 bbc), specific BBC extractors before generic BBC (see the
    // registration-order divergence note in extractors_group37.cpp).
    {
        std::vector<std::shared_ptr<InfoExtractor>> out;
        register_group37_extractors(out);
        CHECK_EQ(out.size(), 19u);
        std::vector<std::string> keys;
        for (const auto& ie : out) keys.push_back(ie->ie_key());
        const std::vector<std::string> want = {
            "TwitterCard", "Twitter", "TwitterAmplify", "TwitterBroadcast",
            "TwitterEvent", "TwitterSpaces", "TwitterShortener",
            "AENetworks", "AENetworksCollection", "AENetworksShow",
            "HistoryTopic", "HistoryPlayer", "Biography",
            "BBCCoUkArticle", "BBCCoUkIPlayerEpisodes",
            "BBCCoUkIPlayerGroup", "BBCCoUkPlaylist", "BBCCoUk", "BBC"};
        CHECK(keys == want);
    }

    {  // twitter-card
        auto ctx = ctx_for(Value::object({}));
        auto info = extract_url("https://twitter.com/i/cards/tfw/v1/1001", ctx);
        CHECK_EQ(strf(info, "_type"), "url");
        CHECK_EQ(strf(info, "id"), "1001");
    }
    {  // twitter
        auto ctx = ctx_for(Value::object({}));
        auto info = extract_url("https://x.com/testuser/status/1001", ctx);
        CHECK_EQ(strf(info, "id"), "9001");
        CHECK_EQ(strf(info, "title"), "Test User - Hello world second line");
        CHECK_EQ(arr_size(info, "formats"), 4u);
        CHECK_EQ(fmt_id(info, 0), "http-2176");
        CHECK_EQ(fmt_id(info, 1), "http-832");
        CHECK_EQ(fmt_id(info, 2), "hls-800");
        CHECK_EQ(fmt_id(info, 3), "hls-2500");
    }
    {  // twitter-playlist
        auto ctx = ctx_for(Value::object({}));
        auto info = extract_url("https://twitter.com/testuser/status/1002", ctx);
        CHECK_EQ(strf(info, "_type"), "playlist");
        CHECK_EQ(strf(info, "id"), "1002");
        CHECK_EQ(strf(info, "title"), "Test User - Hello world second line");
        CHECK_EQ(arr_size(info, "entries"), 2u);
        CHECK_EQ(strf(entry_at(info, 0), "id"), "9002");
        CHECK_EQ(strf(entry_at(info, 1), "id"), "9003");
    }
    {  // twitter-index
        auto ctx = ctx_for(Value::object({}));
        auto info = extract_url("https://twitter.com/testuser/status/1002/video/2", ctx);
        CHECK_EQ(strf(info, "_type"), "playlist");
        CHECK_EQ(strf(info, "id"), "1002");
        CHECK_EQ(strf(info, "title"), "Test User - Hello world second line");
        CHECK_EQ(arr_size(info, "entries"), 2u);
        CHECK_EQ(strf(entry_at(info, 0), "id"), "9002");
        CHECK_EQ(strf(entry_at(info, 1), "id"), "9003");
    }
    {  // twitter-index-noplaylist
        auto ctx = ctx_for(Value::object({{"noplaylist", Value(true)}}));
        auto info = extract_url("https://twitter.com/testuser/status/1002/video/1", ctx);
        CHECK_EQ(strf(info, "id"), "9002");
        CHECK_EQ(strf(info, "title"), "Test User - Hello world second line #1");
        CHECK_EQ(arr_size(info, "formats"), 4u);
        CHECK_EQ(fmt_id(info, 0), "http-2176");
        CHECK_EQ(fmt_id(info, 1), "http-832");
        CHECK_EQ(fmt_id(info, 2), "hls-800");
        CHECK_EQ(fmt_id(info, 3), "hls-2500");
    }
    {  // twitter-card-broadcast
        auto ctx = ctx_for(Value::object({}));
        auto info = extract_url("https://twitter.com/testuser/status/1003", ctx);
        CHECK_EQ(strf(info, "_type"), "url");
        CHECK_EQ(strf(info, "id"), "1003");
        CHECK_EQ(strf(info, "title"), "Test User - Hello world second line");
    }
    {  // twitter-card-unified
        auto ctx = ctx_for(Value::object({}));
        auto info = extract_url("https://twitter.com/testuser/status/1004", ctx);
        CHECK_EQ(strf(info, "id"), "9004");
        CHECK_EQ(strf(info, "title"), "Test User - Hello world second line");
        CHECK_EQ(arr_size(info, "formats"), 4u);
        CHECK_EQ(fmt_id(info, 0), "http-2176");
        CHECK_EQ(fmt_id(info, 1), "http-832");
        CHECK_EQ(fmt_id(info, 2), "hls-800");
        CHECK_EQ(fmt_id(info, 3), "hls-2500");
    }
    {  // twitter-card-amplify
        auto ctx = ctx_for(Value::object({}));
        auto info = extract_url("https://twitter.com/testuser/status/1005", ctx);
        CHECK_EQ(strf(info, "id"), "1005");
        CHECK_EQ(strf(info, "title"), "Test User - Hello world second line");
        CHECK_EQ(arr_size(info, "formats"), 2u);
        CHECK_EQ(fmt_id(info, 0), "http-1200");
        CHECK_EQ(fmt_id(info, 1), "http");
    }
    {  // twitter-card-player
        auto ctx = ctx_for(Value::object({}));
        auto info = extract_url("https://twitter.com/testuser/status/1006", ctx);
        CHECK_EQ(strf(info, "_type"), "url");
        CHECK_EQ(strf(info, "id"), "1006");
        CHECK_EQ(strf(info, "title"), "Test User - Hello world second line");
    }
    {  // twitter-card-summary
        auto ctx = ctx_for(Value::object({}));
        auto info = extract_url("https://twitter.com/testuser/status/1007", ctx);
        CHECK_EQ(strf(info, "_type"), "url");
        CHECK_EQ(strf(info, "id"), "1007");
        CHECK_EQ(strf(info, "title"), "Test User - Hello world second line");
    }
    {  // twitter-card-audiospace
        auto ctx = ctx_for(Value::object({}));
        auto info = extract_url("https://twitter.com/testuser/status/1008", ctx);
        CHECK_EQ(strf(info, "_type"), "url");
        CHECK_EQ(strf(info, "id"), "1008");
        CHECK_EQ(strf(info, "title"), "Test User - Hello world second line");
    }
    {  // twitter-expanded
        auto ctx = ctx_for(Value::object({}));
        auto info = extract_url("https://twitter.com/testuser/status/1009", ctx);
        CHECK_EQ(strf(info, "_type"), "url");
        CHECK_EQ(strf(info, "id"), "1009");
        CHECK_EQ(strf(info, "title"), "Test User - Hello world second line");
    }
    {  // twitter-no-video
        auto ctx = ctx_for(Value::object({}));
        CHECK_THROWS(extract_url("https://twitter.com/testuser/status/1010", ctx));
    }
    {  // twitter-no-video-ignore
        auto ctx = ctx_for(Value::object({{"ignore_no_formats_error", Value(true)}}));
        auto info = extract_url("https://twitter.com/testuser/status/1010", ctx);
        CHECK_EQ(strf(info, "id"), "1010");
        CHECK_EQ(strf(info, "title"), "Test User - Hello world second line");
    }
    {  // twitter-tombstone
        auto ctx = ctx_for(Value::object({}));
        CHECK_THROWS(extract_url("https://twitter.com/testuser/status/1011", ctx));
    }
    {  // twitter-protected
        auto ctx = ctx_for(Value::object({}));
        CHECK_THROWS(extract_url("https://twitter.com/testuser/status/1012", ctx));
    }
    {  // twitter-retweet
        auto ctx = ctx_for(Value::object({}));
        auto info = extract_url("https://twitter.com/testuser/status/1013", ctx);
        CHECK_EQ(strf(info, "id"), "9013");
        CHECK_EQ(strf(info, "title"), "Original User - Original tweet text");
        CHECK_EQ(arr_size(info, "formats"), 4u);
        CHECK_EQ(fmt_id(info, 0), "http-2176");
        CHECK_EQ(fmt_id(info, 1), "http-832");
        CHECK_EQ(fmt_id(info, 2), "hls-800");
        CHECK_EQ(fmt_id(info, 3), "hls-2500");
    }
    {  // twitter-quoted
        auto ctx = ctx_for(Value::object({}));
        auto info = extract_url("https://twitter.com/testuser/status/1014", ctx);
        CHECK_EQ(strf(info, "id"), "9014");
        CHECK_EQ(strf(info, "title"), "Test User - Hello world second line");
        CHECK_EQ(arr_size(info, "formats"), 4u);
        CHECK_EQ(fmt_id(info, 0), "http-2176");
        CHECK_EQ(fmt_id(info, 1), "http-832");
        CHECK_EQ(fmt_id(info, 2), "hls-800");
        CHECK_EQ(fmt_id(info, 3), "hls-2500");
    }
    {  // twitter-photo-index
        auto ctx = ctx_for(Value::object({}));
        auto info = extract_url("https://twitter.com/testuser/status/1015/photo/1", ctx);
        CHECK_EQ(strf(info, "id"), "9016");
        CHECK_EQ(strf(info, "title"), "Test User - Hello world second line");
        CHECK_EQ(arr_size(info, "formats"), 4u);
        CHECK_EQ(fmt_id(info, 0), "http-2176");
        CHECK_EQ(fmt_id(info, 1), "http-832");
        CHECK_EQ(fmt_id(info, 2), "hls-800");
        CHECK_EQ(fmt_id(info, 3), "hls-2500");
    }
    {  // twitter-photo-video-index
        auto ctx = ctx_for(Value::object({}));
        auto info = extract_url("https://twitter.com/testuser/status/1015/video/2", ctx);
        CHECK_EQ(strf(info, "id"), "9016");
        CHECK_EQ(strf(info, "title"), "Test User - Hello world second line");
        CHECK_EQ(arr_size(info, "formats"), 4u);
        CHECK_EQ(fmt_id(info, 0), "http-2176");
        CHECK_EQ(fmt_id(info, 1), "http-832");
        CHECK_EQ(fmt_id(info, 2), "hls-800");
        CHECK_EQ(fmt_id(info, 3), "hls-2500");
    }
    {  // twitter-sensitive
        auto ctx = ctx_for(Value::object({}));
        auto info = extract_url("https://twitter.com/testuser/status/1016", ctx);
        CHECK_EQ(strf(info, "id"), "9001");
        CHECK_EQ(strf(info, "title"), "Test User - Hello world second line");
        CHECK_EQ(arr_size(info, "formats"), 4u);
        CHECK_EQ(fmt_id(info, 0), "http-2176");
        CHECK_EQ(fmt_id(info, 1), "http-832");
        CHECK_EQ(fmt_id(info, 2), "hls-800");
        CHECK_EQ(fmt_id(info, 3), "hls-2500");
    }
    {  // twitter-legacy
        auto ctx = ctx_for(Value::object({{"extractor_args", Value::object({{"twitter", Value::object({{"api", Value::array({Value("legacy")})}})}})}}));
        auto info = extract_url("https://twitter.com/legacyuser/status/2001", ctx);
        CHECK_EQ(strf(info, "id"), "9201");
        CHECK_EQ(strf(info, "title"), "Legacy User - Legacy tweet");
        CHECK_EQ(arr_size(info, "formats"), 4u);
        CHECK_EQ(fmt_id(info, 0), "http-2176");
        CHECK_EQ(fmt_id(info, 1), "http-832");
        CHECK_EQ(fmt_id(info, 2), "hls-800");
        CHECK_EQ(fmt_id(info, 3), "hls-2500");
    }
    {  // twitter-syndication
        auto ctx = ctx_for(Value::object({{"extractor_args", Value::object({{"twitter", Value::object({{"api", Value::array({Value("syndication")})}})}})}}));
        auto info = extract_url("https://twitter.com/synuser/status/3001", ctx);
        CHECK_EQ(strf(info, "id"), "9301");
        CHECK_EQ(strf(info, "title"), "Syn User - Syndication tweet");
        CHECK_EQ(arr_size(info, "formats"), 1u);
        CHECK_EQ(fmt_id(info, 0), "http-1000");
    }
    {  // twitter-bad-api
        auto ctx = ctx_for(Value::object({{"extractor_args", Value::object({{"twitter", Value::object({{"api", Value::array({Value("bogus")})}})}})}}));
        CHECK_THROWS(extract_url("https://twitter.com/testuser/status/1001", ctx));
    }
    {  // twitter-amplify
        auto ctx = ctx_for(Value::object({}));
        auto info = extract_url("https://amp.twimg.com/v/12345678-1234-1234-1234-123456789abc", ctx);
        CHECK_EQ(strf(info, "id"), "12345678-1234-1234-1234-123456789abc");
        CHECK_EQ(strf(info, "title"), "Twitter Video");
        CHECK_EQ(arr_size(info, "formats"), 2u);
        CHECK_EQ(fmt_id(info, 0), "http-1200");
        CHECK_EQ(fmt_id(info, 1), "http");
    }
    {  // twitter-broadcast
        auto ctx = ctx_for(Value::object({}));
        auto info = extract_url("https://twitter.com/i/broadcasts/1runABC", ctx);
        CHECK_EQ(strf(info, "id"), "bcast-run");
        CHECK_EQ(strf(info, "title"), "Broadcast status title");
        CHECK_EQ(arr_size(info, "formats"), 2u);
        CHECK_EQ(fmt_id(info, 0), "live-800");
        CHECK_EQ(fmt_id(info, 1), "live-2500");
    }
    {  // twitter-broadcast-upcoming
        auto ctx = ctx_for(Value::object({}));
        CHECK_THROWS(extract_url("https://twitter.com/i/broadcasts/1upABC", ctx));
    }
    {  // twitter-broadcast-upcoming-ignore
        auto ctx = ctx_for(Value::object({{"ignore_no_formats_error", Value(true)}}));
        auto info = extract_url("https://twitter.com/i/broadcasts/1upABC", ctx);
        CHECK_EQ(strf(info, "id"), "bcast-up");
    }
    {  // twitter-broadcast-ended
        auto ctx = ctx_for(Value::object({}));
        CHECK_THROWS(extract_url("https://twitter.com/i/broadcasts/1endABC", ctx));
    }
    {  // twitter-broadcast-geo
        auto ctx = ctx_for(Value::object({}));
        CHECK_THROWS(extract_url("https://twitter.com/i/broadcasts/1geoABC", ctx));
    }
    {  // twitter-event
        auto ctx = ctx_for(Value::object({}));
        auto info = extract_url("https://twitter.com/i/events/555", ctx);
        CHECK_EQ(strf(info, "_type"), "playlist");
        CHECK_EQ(strf(info, "id"), "555");
        CHECK_EQ(strf(info, "title"), "Event Title");
        CHECK_EQ(arr_size(info, "entries"), 2u);
        CHECK_EQ(strf(entry_at(info, 0), "ie_key"), "Twitter");
        CHECK_EQ(strf(entry_at(info, 1), "ie_key"), "Twitter");
    }
    {  // twitter-event-broadcast
        auto ctx = ctx_for(Value::object({}));
        auto info = extract_url("https://twitter.com/i/events/556", ctx);
        CHECK_EQ(strf(info, "_type"), "url");
    }
    {  // twitter-spaces
        auto ctx = ctx_for(Value::object({}));
        auto info = extract_url("https://twitter.com/i/spaces/1OdJrRUNabcde", ctx);
        CHECK_EQ(strf(info, "id"), "1OdJrRUNabcde");
        CHECK_EQ(strf(info, "title"), "Space Title");
        CHECK_EQ(arr_size(info, "formats"), 2u);
        CHECK_EQ(fmt_id(info, 0), "");
        CHECK_EQ(fmt_id(info, 1), "");
    }
    {  // twitter-spaces-upcoming
        auto ctx = ctx_for(Value::object({{"ignore_no_formats_error", Value(true)}}));
        auto info = extract_url("https://twitter.com/i/spaces/1OdJrUPPabcde", ctx);
        CHECK_EQ(strf(info, "id"), "1OdJrUPPabcde");
        CHECK_EQ(strf(info, "title"), "Space Title");
        CHECK_EQ(arr_size(info, "formats"), 0u);
    }
    {  // twitter-spaces-ended
        auto ctx = ctx_for(Value::object({}));
        CHECK_THROWS(extract_url("https://twitter.com/i/spaces/1OdJrENDabcde", ctx));
    }
    {  // twitter-spaces-postlive
        auto ctx = ctx_for(Value::object({}));
        CHECK_THROWS(extract_url("https://twitter.com/i/spaces/1OdJrPOSTabcd", ctx));
    }
    {  // twitter-shortener
        auto ctx = ctx_for(Value::object({}));
        auto info = extract_url("https://t.co/abc123", ctx);
        CHECK_EQ(strf(info, "_type"), "url");
    }
    {  // twitter-shortener-unsafe
        auto ctx = ctx_for(Value::object({}));
        auto info = extract_url("https://t.co/unsafe123", ctx);
        CHECK_EQ(strf(info, "_type"), "url");
    }
    {  // twitter-shortener-tco
        auto ctx = ctx_for(Value::object({}));
        auto info = extract_url("tco:xyz789", ctx);
        CHECK_EQ(strf(info, "_type"), "url");
    }
    {  // aenetworks
        auto ctx = ctx_for(Value::object({}));
        auto info = extract_url("https://www.history.com/shows/test-show/season-1/episode-1", ctx);
        CHECK_EQ(strf(info, "id"), "7001");
        CHECK_EQ(strf(info, "title"), "Episode Title");
        CHECK_EQ(arr_size(info, "formats"), 4u);
        CHECK_EQ(fmt_id(info, 0), "hls-800");
        CHECK_EQ(fmt_id(info, 1), "hls-2500");
        CHECK_EQ(fmt_id(info, 2), "http-2500");
        CHECK_EQ(fmt_id(info, 3), "http-800");
    }
    {  // aenetworks-movie
        auto ctx = ctx_for(Value::object({}));
        auto info = extract_url("https://www.mylifetime.com/movies/test-movie", ctx);
        CHECK_EQ(strf(info, "id"), "7002");
        CHECK_EQ(strf(info, "title"), "Movie Title");
        CHECK_EQ(arr_size(info, "formats"), 4u);
        CHECK_EQ(fmt_id(info, 0), "hls-800");
        CHECK_EQ(fmt_id(info, 1), "hls-2500");
        CHECK_EQ(fmt_id(info, 2), "http-2500");
        CHECK_EQ(fmt_id(info, 3), "http-800");
    }
    {  // aenetworks-collection
        auto ctx = ctx_for(Value::object({}));
        auto info = extract_url("https://watch.historyvault.com/list/test-collection", ctx);
        CHECK_EQ(strf(info, "_type"), "playlist");
        CHECK_EQ(strf(info, "id"), "282");
        CHECK_EQ(strf(info, "title"), "Collection Title");
        CHECK_EQ(arr_size(info, "entries"), 2u);
        CHECK_EQ(strf(entry_at(info, 0), "id"), "6001");
        CHECK_EQ(strf(entry_at(info, 0), "ie_key"), "AENetworks");
        CHECK_EQ(strf(entry_at(info, 1), "id"), "6002");
        CHECK_EQ(strf(entry_at(info, 1), "ie_key"), "AENetworks");
    }
    {  // aenetworks-show
        auto ctx = ctx_for(Value::object({}));
        auto info = extract_url("http://www.history.com/shows/test-show", ctx);
        CHECK_EQ(strf(info, "_type"), "playlist");
        CHECK_EQ(strf(info, "id"), "SERIES1574");
        CHECK_EQ(strf(info, "title"), "Show Title");
        CHECK_EQ(arr_size(info, "entries"), 2u);
        CHECK_EQ(strf(entry_at(info, 0), "id"), "6001");
        CHECK_EQ(strf(entry_at(info, 0), "ie_key"), "AENetworks");
        CHECK_EQ(strf(entry_at(info, 1), "id"), "6003");
        CHECK_EQ(strf(entry_at(info, 1), "ie_key"), "AENetworks");
    }
    {  // history-topic
        auto ctx = ctx_for(Value::object({}));
        auto info = extract_url("https://www.history.com/topics/valentines-day/history-of-valentines-day-video", ctx);
        CHECK_EQ(strf(info, "_type"), "url");
    }
    {  // history-player
        auto ctx = ctx_for(Value::object({}));
        auto info = extract_url("https://www.biography.com/player/6003", ctx);
        CHECK_EQ(strf(info, "id"), "7003");
        CHECK_EQ(strf(info, "title"), "Player Title");
        CHECK_EQ(arr_size(info, "formats"), 4u);
        CHECK_EQ(fmt_id(info, 0), "hls-800");
        CHECK_EQ(fmt_id(info, 1), "hls-2500");
        CHECK_EQ(fmt_id(info, 2), "http-2500");
        CHECK_EQ(fmt_id(info, 3), "http-800");
    }
    {  // biography
        auto ctx = ctx_for(Value::object({}));
        auto info = extract_url("https://www.biography.com/video/test-person-2075049808", ctx);
        CHECK_EQ(strf(info, "_type"), "url");
    }
    {  // aenetworks-notfound
        auto ctx = ctx_for(Value::object({}));
        CHECK_THROWS(extract_url("https://www.history.com/player/6999", ctx));
    }
    {  // bbc-couk
        auto ctx = ctx_for(Value::object({}));
        auto info = extract_url("https://www.bbc.co.uk/iplayer/episode/p1111111", ctx);
        CHECK_EQ(strf(info, "id"), "p1111111");
        CHECK_EQ(strf(info, "title"), "BBC Programme Title");
        CHECK_EQ(arr_size(info, "formats"), 9u);
        CHECK_EQ(fmt_id(info, 0), "akamai_hls-800");
        CHECK_EQ(fmt_id(info, 1), "akamai_hls-2500");
        CHECK_EQ(fmt_id(info, 2), "href-2500");
        CHECK_EQ(fmt_id(info, 3), "audio_cdn");
        CHECK_EQ(fmt_id(info, 4), "dash_cdn-v720");
        CHECK_EQ(fmt_id(info, 5), "dash_cdn-v360");
        CHECK_EQ(fmt_id(info, 6), "ref0_asx");
        CHECK_EQ(fmt_id(info, 7), "ref1_asx");
        CHECK_EQ(fmt_id(info, 8), "rtmp_cdn");
    }
    {  // bbc-couk-subs
        auto ctx = ctx_for(Value::object({{"writesubtitles", Value(true)}}));
        auto info = extract_url("https://www.bbc.co.uk/iplayer/episode/p1111111", ctx);
        CHECK_EQ(strf(info, "id"), "p1111111");
        CHECK_EQ(strf(info, "title"), "BBC Programme Title");
        CHECK_EQ(arr_size(info, "formats"), 9u);
        CHECK_EQ(fmt_id(info, 0), "akamai_hls-800");
        CHECK_EQ(fmt_id(info, 1), "akamai_hls-2500");
        CHECK_EQ(fmt_id(info, 2), "href-2500");
        CHECK_EQ(fmt_id(info, 3), "audio_cdn");
        CHECK_EQ(fmt_id(info, 4), "dash_cdn-v720");
        CHECK_EQ(fmt_id(info, 5), "dash_cdn-v360");
        CHECK_EQ(fmt_id(info, 6), "ref0_asx");
        CHECK_EQ(fmt_id(info, 7), "ref1_asx");
        CHECK_EQ(fmt_id(info, 8), "rtmp_cdn");
    }
    {  // bbc-couk-playlist-json
        auto ctx = ctx_for(Value::object({}));
        auto info = extract_url("https://www.bbc.co.uk/programmes/b3333333", ctx);
        CHECK_EQ(strf(info, "id"), "p4444445");
        CHECK_EQ(strf(info, "title"), "Playlist Title Signed");
        CHECK_EQ(arr_size(info, "formats"), 2u);
        CHECK_EQ(fmt_id(info, 0), "cdn");
        CHECK_EQ(fmt_id(info, 1), "cdn");
    }
    {  // bbc-couk-legacy
        auto ctx = ctx_for(Value::object({}));
        auto info = extract_url("https://www.bbc.co.uk/programmes/b5555555", ctx);
        CHECK_EQ(strf(info, "id"), "p6666666");
        CHECK_EQ(strf(info, "title"), "Legacy Title");
        CHECK_EQ(arr_size(info, "formats"), 1u);
        CHECK_EQ(fmt_id(info, 0), "cdn");
    }
    {  // bbc-couk-noitems
        auto ctx = ctx_for(Value::object({}));
        CHECK_THROWS(extract_url("https://www.bbc.co.uk/programmes/b7777777", ctx));
    }
    {  // bbc-couk-error
        auto ctx = ctx_for(Value::object({}));
        CHECK_THROWS(extract_url("https://www.bbc.co.uk/programmes/b8888888", ctx));
    }
    {  // bbc-sxml
        auto ctx = ctx_for(Value::object({}));
        auto info = extract_url("https://www.bbc.com/news/sxml-11111111", ctx);
        CHECK_EQ(strf(info, "_type"), "playlist");
        CHECK_EQ(strf(info, "id"), "sxml-11111111");
        CHECK_EQ(strf(info, "title"), "JSON-LD Title");
        CHECK_EQ(arr_size(info, "entries"), 1u);
        CHECK_EQ(strf(entry_at(info, 0), "id"), "p6666666");
    }
    {  // bbc-playable-object
        auto ctx = ctx_for(Value::object({}));
        auto info = extract_url("https://www.bbc.com/news/playable-object-12121212", ctx);
        CHECK_EQ(strf(info, "_type"), "playlist");
        CHECK_EQ(strf(info, "id"), "playable-object-12121212");
        CHECK_EQ(strf(info, "title"), "JSON-LD Title");
        CHECK_EQ(arr_size(info, "entries"), 1u);
        CHECK_EQ(strf(entry_at(info, 0), "id"), "p1212121");
    }
    {  // bbc-playable-other
        auto ctx = ctx_for(Value::object({}));
        auto info = extract_url("https://www.bbc.com/news/playable-other-12121213", ctx);
        CHECK_EQ(strf(info, "_type"), "playlist");
        CHECK_EQ(strf(info, "id"), "playable-other-12121213");
        CHECK_EQ(strf(info, "title"), "JSON-LD Title");
        CHECK_EQ(arr_size(info, "entries"), 1u);
        CHECK_EQ(strf(entry_at(info, 0), "id"), "p6666666");
    }
    {  // bbc-group
        auto ctx = ctx_for(Value::object({}));
        auto info = extract_url("https://www.bbc.com/news/group-12121214", ctx);
        CHECK_EQ(strf(info, "_type"), "url");
    }
    {  // bbc-single
        auto ctx = ctx_for(Value::object({}));
        auto info = extract_url("https://www.bbc.com/news/single-13131313", ctx);
        CHECK_EQ(strf(info, "id"), "p1313131");
        CHECK_EQ(strf(info, "title"), "Digital Title");
        CHECK_EQ(arr_size(info, "formats"), 1u);
        CHECK_EQ(fmt_id(info, 0), "cdn");
    }
    {  // bbc-reel
        auto ctx = ctx_for(Value::object({}));
        auto info = extract_url("https://www.bbc.com/news/reel-14141414", ctx);
        CHECK_EQ(strf(info, "id"), "p1414141");
        CHECK_EQ(strf(info, "title"), "Reel Title");
        CHECK_EQ(arr_size(info, "formats"), 1u);
        CHECK_EQ(fmt_id(info, 0), "cdn");
    }
    {  // bbc-morph-lead
        auto ctx = ctx_for(Value::object({}));
        auto info = extract_url("https://www.bbc.com/news/morph-lead-15151515", ctx);
        CHECK_EQ(strf(info, "id"), "p1515151");
        CHECK_EQ(strf(info, "title"), "Morph Lead Title");
        CHECK_EQ(arr_size(info, "formats"), 1u);
        CHECK_EQ(fmt_id(info, 0), "cdn");
    }
    {  // bbc-morph-video
        auto ctx = ctx_for(Value::object({}));
        auto info = extract_url("https://www.bbc.com/news/morph-video-16161616", ctx);
        CHECK_EQ(strf(info, "_type"), "playlist");
        CHECK_EQ(strf(info, "id"), "morph-video-16161616");
        CHECK_EQ(strf(info, "title"), "Morph Headline");
        CHECK_EQ(arr_size(info, "entries"), 2u);
        CHECK_EQ(strf(entry_at(info, 0), "id"), "p1616161");
        CHECK_EQ(strf(entry_at(info, 1), "id"), "b1616162");
        CHECK_EQ(strf(entry_at(info, 1), "ie_key"), "BBCCoUk");
    }
    {  // bbc-preload-current
        auto ctx = ctx_for(Value::object({}));
        auto info = extract_url("https://www.bbc.com/news/preload-current-17171717", ctx);
        CHECK_EQ(strf(info, "id"), "p1717171");
        CHECK_EQ(strf(info, "title"), "Tertiary Title");
        CHECK_EQ(arr_size(info, "formats"), 1u);
        CHECK_EQ(fmt_id(info, 0), "cdn");
    }
    {  // bbc-preload-asset
        auto ctx = ctx_for(Value::object({}));
        auto info = extract_url("https://www.bbc.com/news/uk-18181818", ctx);
        CHECK_EQ(strf(info, "id"), "p1818181");
        CHECK_EQ(strf(info, "title"), "Asset Title");
        CHECK_EQ(arr_size(info, "formats"), 1u);
        CHECK_EQ(fmt_id(info, 0), "cdn");
    }
    {  // bbc-bbcthree-clip
        auto ctx = ctx_for(Value::object({}));
        auto info = extract_url("https://www.bbc.com/news/bbcthree-clip-19191919", ctx);
        CHECK_EQ(strf(info, "id"), "p1919191");
        CHECK_EQ(strf(info, "title"), "BBC Three Clip");
        CHECK_EQ(arr_size(info, "formats"), 1u);
        CHECK_EQ(fmt_id(info, 0), "cdn");
    }
    {  // bbc-bbcthree-playlist
        auto ctx = ctx_for(Value::object({}));
        auto info = extract_url("https://www.bbc.com/news/bbcthree-playlist-19191920", ctx);
        CHECK_EQ(strf(info, "_type"), "playlist");
        CHECK_EQ(strf(info, "id"), "bbcthree-playlist-19191920");
        CHECK_EQ(strf(info, "title"), "Three Playlist");
        CHECK_EQ(arr_size(info, "entries"), 2u);
        CHECK_EQ(strf(entry_at(info, 0), "id"), "p1919192");
        CHECK_EQ(strf(entry_at(info, 1), "id"), "p1919193");
    }
    {  // bbc-initial-article
        auto ctx = ctx_for(Value::object({}));
        auto info = extract_url("https://www.bbc.com/news/initial-article-20202020", ctx);
        CHECK_EQ(strf(info, "_type"), "playlist");
        CHECK_EQ(strf(info, "id"), "initial-article-20202020");
        CHECK_EQ(strf(info, "title"), "JSON-LD Title");
        CHECK_EQ(arr_size(info, "entries"), 1u);
        CHECK_EQ(strf(entry_at(info, 0), "id"), "p2020202");
    }
    {  // bbc-initial-media
        auto ctx = ctx_for(Value::object({}));
        auto info = extract_url("https://www.bbc.com/news/initial-media-21212121", ctx);
        CHECK_EQ(strf(info, "_type"), "playlist");
        CHECK_EQ(strf(info, "id"), "initial-media-21212121");
        CHECK_EQ(strf(info, "title"), "JSON-LD Title");
        CHECK_EQ(arr_size(info, "entries"), 1u);
        CHECK_EQ(strf(entry_at(info, 0), "id"), "p2121212");
    }
    {  // bbc-simorgh-video
        auto ctx = ctx_for(Value::object({}));
        auto info = extract_url("https://www.bbc.com/news/simorgh-video-22222222", ctx);
        CHECK_EQ(strf(info, "_type"), "playlist");
        CHECK_EQ(strf(info, "id"), "simorgh-video-22222222");
        CHECK_EQ(strf(info, "title"), "JSON-LD Title");
        CHECK_EQ(arr_size(info, "entries"), 1u);
        CHECK_EQ(strf(entry_at(info, 0), "id"), "p2222222");
    }
    {  // bbc-simorgh-legacy
        auto ctx = ctx_for(Value::object({}));
        auto info = extract_url("https://www.bbc.com/news/simorgh-legacy-22222223", ctx);
        CHECK_EQ(strf(info, "_type"), "playlist");
        CHECK_EQ(strf(info, "id"), "simorgh-legacy-22222223");
        CHECK_EQ(strf(info, "title"), "JSON-LD Title");
        CHECK_EQ(arr_size(info, "entries"), 1u);
        CHECK_EQ(strf(entry_at(info, 0), "id"), "block1");
    }
    {  // bbc-nextjs
        auto ctx = ctx_for(Value::object({}));
        auto info = extract_url("https://www.bbc.com/news/nextjs-23232323", ctx);
        CHECK_EQ(strf(info, "_type"), "playlist");
        CHECK_EQ(strf(info, "id"), "nextjs-23232323");
        CHECK_EQ(strf(info, "title"), "JSON-LD Title");
        CHECK_EQ(arr_size(info, "entries"), 1u);
        CHECK_EQ(strf(entry_at(info, 0), "id"), "p2323232");
    }
    {  // bbc-smp
        auto ctx = ctx_for(Value::object({}));
        auto info = extract_url("https://www.bbc.com/news/smp-24242424", ctx);
        CHECK_EQ(strf(info, "_type"), "playlist");
        CHECK_EQ(strf(info, "id"), "smp-24242424");
        CHECK_EQ(strf(info, "title"), "JSON-LD Title");
        CHECK_EQ(arr_size(info, "entries"), 2u);
        CHECK_EQ(strf(entry_at(info, 0), "ie_key"), "BBCCoUk");
        CHECK_EQ(strf(entry_at(info, 1), "ie_key"), "BBCCoUk");
    }
    {  // bbc-media-meta
        auto ctx = ctx_for(Value::object({}));
        auto info = extract_url("https://www.bbc.com/news/media-meta-25252525", ctx);
        CHECK_EQ(strf(info, "_type"), "playlist");
        CHECK_EQ(strf(info, "id"), "media-meta-25252525");
        CHECK_EQ(strf(info, "title"), "JSON-LD Title");
        CHECK_EQ(arr_size(info, "entries"), 2u);
        CHECK_EQ(strf(entry_at(info, 0), "id"), "p2525252");
        CHECK_EQ(strf(entry_at(info, 1), "id"), "media-meta-25252525-2");
    }
    {  // bbc-media-asset
        auto ctx = ctx_for(Value::object({}));
        auto info = extract_url("https://www.bbc.com/news/media-asset-26262626", ctx);
        CHECK_EQ(strf(info, "_type"), "playlist");
        CHECK_EQ(strf(info, "id"), "media-asset-26262626");
        CHECK_EQ(strf(info, "title"), "JSON-LD Title");
        CHECK_EQ(arr_size(info, "entries"), 1u);
        CHECK_EQ(strf(entry_at(info, 0), "id"), "p2626262");
    }
    {  // bbc-vxp
        auto ctx = ctx_for(Value::object({}));
        auto info = extract_url("https://www.bbc.com/news/vxp-27272727", ctx);
        CHECK_EQ(strf(info, "_type"), "playlist");
        CHECK_EQ(strf(info, "id"), "vxp-27272727");
        CHECK_EQ(strf(info, "title"), "JSON-LD Title");
        CHECK_EQ(arr_size(info, "entries"), 2u);
        CHECK_EQ(strf(entry_at(info, 0), "id"), "p2727272");
        CHECK_EQ(strf(entry_at(info, 1), "id"), "p2727273");
    }
    {  // bbc-article
        auto ctx = ctx_for(Value::object({}));
        auto info = extract_url("https://www.bbc.co.uk/programmes/articles/testarticle1", ctx);
        CHECK_EQ(strf(info, "_type"), "playlist");
        CHECK_EQ(strf(info, "id"), "testarticle1");
        CHECK_EQ(strf(info, "title"), "Article OG Title");
        CHECK_EQ(arr_size(info, "entries"), 2u);
    }
    {  // bbc-iplayer-episodes
        auto ctx = ctx_for(Value::object({}));
        auto info = extract_url("https://www.bbc.co.uk/iplayer/episodes/b2929292", ctx);
        CHECK_EQ(strf(info, "_type"), "playlist");
        CHECK_EQ(strf(info, "id"), "b2929292");
        CHECK_EQ(strf(info, "title"), "Episodes Series");
        CHECK_EQ(arr_size(info, "entries"), 2u);
        CHECK_EQ(strf(entry_at(info, 0), "id"), "p2929292");
        CHECK_EQ(strf(entry_at(info, 0), "ie_key"), "BBCCoUk");
        CHECK_EQ(strf(entry_at(info, 1), "id"), "p2929293");
        CHECK_EQ(strf(entry_at(info, 1), "ie_key"), "BBCCoUk");
    }
    {  // bbc-iplayer-episodes-page
        auto ctx = ctx_for(Value::object({}));
        auto info = extract_url("https://www.bbc.co.uk/iplayer/episodes/b2929292?page=1", ctx);
        CHECK_EQ(strf(info, "_type"), "playlist");
        CHECK_EQ(strf(info, "id"), "b2929292");
        CHECK_EQ(strf(info, "title"), "Episodes Series");
        CHECK_EQ(arr_size(info, "entries"), 2u);
        CHECK_EQ(strf(entry_at(info, 0), "id"), "p2929292");
        CHECK_EQ(strf(entry_at(info, 0), "ie_key"), "BBCCoUk");
        CHECK_EQ(strf(entry_at(info, 1), "id"), "p2929293");
        CHECK_EQ(strf(entry_at(info, 1), "ie_key"), "BBCCoUk");
    }
    {  // bbc-iplayer-group
        auto ctx = ctx_for(Value::object({}));
        auto info = extract_url("https://www.bbc.co.uk/iplayer/group/b3030303", ctx);
        CHECK_EQ(strf(info, "_type"), "playlist");
        CHECK_EQ(strf(info, "id"), "b3030303");
        CHECK_EQ(strf(info, "title"), "Group Title");
        CHECK_EQ(arr_size(info, "entries"), 2u);
        CHECK_EQ(strf(entry_at(info, 0), "id"), "p3030303");
        CHECK_EQ(strf(entry_at(info, 0), "ie_key"), "BBCCoUk");
        CHECK_EQ(strf(entry_at(info, 1), "id"), "p3030304");
        CHECK_EQ(strf(entry_at(info, 1), "ie_key"), "BBCCoUk");
    }
    {  // bbc-playlist
        auto ctx = ctx_for(Value::object({}));
        auto info = extract_url("https://www.bbc.co.uk/programmes/b3131313/episodes", ctx);
        CHECK_EQ(strf(info, "_type"), "playlist");
        CHECK_EQ(strf(info, "id"), "b3131313");
        CHECK_EQ(strf(info, "title"), "Playlist OG Title");
        CHECK_EQ(arr_size(info, "entries"), 3u);
        CHECK_EQ(strf(entry_at(info, 0), "ie_key"), "BBCCoUk");
        CHECK_EQ(strf(entry_at(info, 1), "ie_key"), "BBCCoUk");
        CHECK_EQ(strf(entry_at(info, 2), "ie_key"), "BBCCoUk");
    }
    {  // bbc-playlist-single
        auto ctx = ctx_for(Value::object({}));
        auto info = extract_url("https://www.bbc.co.uk/programmes/b3131313/episodes?page=1", ctx);
        CHECK_EQ(strf(info, "_type"), "playlist");
        CHECK_EQ(strf(info, "id"), "b3131313");
        CHECK_EQ(strf(info, "title"), "Playlist OG Title");
        CHECK_EQ(arr_size(info, "entries"), 2u);
        CHECK_EQ(strf(entry_at(info, 0), "ie_key"), "BBCCoUk");
        CHECK_EQ(strf(entry_at(info, 1), "ie_key"), "BBCCoUk");
    }

    // ---- specific field checks (oracle values) ----
    {
        auto ctx = ctx_for();
        auto info = extract_url("https://x.com/testuser/status/1001", ctx);
        CHECK_EQ(strf(info, "display_id"), "1001");
        CHECK_EQ(strf(info, "description"),
                 "Hello world https://t.co/abc123 second line");
        CHECK_NEAR(numf(info, "timestamp"), 1539202764, 0.5);
        CHECK_NEAR(numf(info, "view_count"), 98765, 0.5);
        CHECK_NEAR(numf(info, "like_count"), 111, 0.5);
        CHECK_NEAR(numf(info, "repost_count"), 22, 0.5);
        CHECK_NEAR(numf(info, "comment_count"), 3, 0.5);
        CHECK_EQ(arr_str(info, "tags", 0), "hello");
        CHECK_EQ(arr_str(info, "_old_archive_ids", 0), "twitter 1001");
        CHECK_EQ(strf(fmt_at(info, 0), "url"),
                 "https://cdn.example.com/tw/1280x720/vid.mp4");
        CHECK_NEAR(numf(fmt_at(info, 0), "width"), 1280, 0.5);
        CHECK_EQ(arr_size(info, "thumbnails"), 3u);
    }
    {
        // Broadcast: status title wins, live formats from type=live.
        auto ctx = ctx_for();
        auto info = extract_url("https://twitter.com/i/broadcasts/1runABC", ctx);
        CHECK_EQ(strf(info, "live_status"), "is_live");
        CHECK_EQ(strf(info, "uploader"), "Broad Caster");
        CHECK_NEAR(numf(info, "concurrent_view_count"), 123, 0.5);
        CHECK_NEAR(numf(info, "release_timestamp"), 1700000000, 0.5);
    }
    {
        // Spaces: participants in description, audio-only m3u8.
        auto ctx = ctx_for();
        auto info = extract_url("https://twitter.com/i/spaces/1OdJrRUNabcde", ctx);
        CHECK_EQ(strf(info, "description"),
                 "Twitter Space participated by Alice, Bob");
        CHECK_EQ(strf(info, "live_status"), "is_live");
        CHECK_EQ(strf(fmt_at(info, 0), "vcodec"), "none");
        CHECK_EQ(strf(fmt_at(info, 0), "acodec"), "aac");
    }
    {
        // A+E episode: SMIL subtitles replace metadata captions.
        auto ctx = ctx_for();
        auto info = extract_url(
            "https://www.history.com/shows/test-show/season-1/episode-1", ctx);
        CHECK_EQ(strf(info, "display_id"), "6001");
        CHECK_EQ(strf(info, "series"), "Test Series");
        CHECK_NEAR(numf(info, "season_number"), 1, 0.5);
        CHECK_NEAR(numf(info, "episode_number"), 2, 0.5);
        CHECK_NEAR(numf(info, "duration"), 2592, 0.5);
        CHECK_EQ(subs_url(info, "en"), "en.vtt");  // relative, as upstream
        CHECK_EQ(arr_size(info, "chapters"), 2u);
        CHECK_EQ(arr_str(info, "_old_archive_ids", 0), "aenetworks 6001");
    }
    {
        // HistoryPlayer archive id uses the actual ie_key.
        auto ctx = ctx_for();
        auto info = extract_url("https://www.biography.com/player/6003", ctx);
        CHECK_EQ(arr_str(info, "_old_archive_ids", 0), "historyplayer 6003");
    }
    {
        // BBC.co.uk subtitles only with writesubtitles.
        auto ctx = ctx_for();
        auto info = extract_url("https://www.bbc.co.uk/iplayer/episode/p1111111", ctx);
        CHECK_EQ(subs_url(info, "en"), "<missing>");
        auto ctx_subs = ctx_for(Value::object({{"writesubtitles", Value(true)}}));
        auto info_subs = extract_url(
            "https://www.bbc.co.uk/iplayer/episode/p1111111", ctx_subs);
        CHECK_EQ(subs_url(info_subs, "en"),
                 "https://cdn.example.com/bbc/captions.xml");
        CHECK_NEAR(numf(info, "duration"), 3600, 0.5);
    }
    {
        // BBC preload chapters: upstream traverse filter drops the
        // track starting at 0 (only Track Two remains).
        auto ctx = ctx_for();
        auto info = extract_url(
            "https://www.bbc.com/news/preload-current-17171717", ctx);
        CHECK_EQ(arr_size(info, "chapters"), 1u);
        const Value* chapters = info.find("chapters");
        CHECK(chapters && chapters->is_array() &&
              strf(chapters->as_array()[0], "title") == "Track Two");
    }

    // ---- C++-only cases ----
    {
        // Photo index with noplaylist: media is not a video.
        auto ctx = ctx_for(Value::object({{"noplaylist", Value(true)}}));
        CHECK_THROWS(extract_url(
            "https://twitter.com/testuser/status/1015/photo/1", ctx));
        // Unavailable media index with noplaylist.
        auto ctx2 = ctx_for(Value::object({{"noplaylist", Value(true)}}));
        CHECK_THROWS(extract_url(
            "https://twitter.com/testuser/status/1002/video/9", ctx2));
        // A+E behind-wall: MVPD/AdobePass not ported -> login required.
        auto ctx3 = ctx_for();
        CHECK_THROWS(extract_url("https://www.history.com/player/6100", ctx3));
    }
    return test_finish("test_extractors_group37");
}
