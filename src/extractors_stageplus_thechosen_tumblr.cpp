// Site extractors, name-based batch 7 (final): stageplus.py
// (StagePlusVODConcert) + thechosen.py (TheChosenGroup only;
// TheChosen already registered, reached via url_result hint) +
// tumblr.py (Tumblr). Integration assigns the group number
// later. See extractor_base.hpp for conventions. Deviations
// noted at each extractor; no hardcoded secrets transcribed
// (stageplus Bearer/token is a placeholder; tumblr API token is
// scraped at runtime as upstream; thechosen channel id is a
// public identifier).
// Registration order: patterns mutually disjoint, intra-batch
// order not load-bearing; all must precede Generic /
// UnsupportedURL. Do not sort by ie_key.

#include "extractors_stageplus_thechosen_tumblr.hpp"

#include "extractor_common.hpp"
#include "extractor_net.hpp"
#include "traversal.hpp"
#include "utils_date.hpp"
#include "utils_errors.hpp"
#include "utils_parse.hpp"

#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

// Site extractor, name-based batch 7 (draft part): stageplus.py
// (515 lines upstream) -> StagePlusVODConcertIE only.
// See extractor_base.hpp for conventions. Deviations from Python
// are noted inline and in this header. All network access goes
// through the injected fetcher; tests serve canned fixtures
// only, no real site is contacted.
//
// Coordinator: this draft is a self-contained translation unit.
// Merge by moving the anonymous-namespace contents into the
// batch7 group file inside `namespace ytdlp { namespace { ... } }`
// and declaring register_batch7_stageplus_extractors() in the
// group header. Helper names are sp_-prefixed to avoid collisions
// with the other batch7 parts. No core/shared files were edited.
//
// Classes (1 registered):
//   stageplus.py: StagePlusVODConcert (ie_key is the class name
//     without 'IE'). No base class upstream besides InfoExtractor,
//     so no plain-struct base is needed.
// _VALID_URL is transcribed verbatim; it needs no lookahead /
// lookbehind widening. No _EMBED_REGEX upstream.
//
// Registration order: the pattern is host+path specific
// (stage-plus.com/video/vod_concert_...), so it is disjoint from
// the other batch7 sites; the only ordering requirement is the
// usual one -- before Generic / UnsupportedURL in the whole
// registry. Do not sort by ie_key.
//
// Secrets: upstream has no hardcoded secret/credential/API key.
// The only credential is the per-user access token obtained at
// runtime (see below); PLACEHOLDER_STAGEPLUS_ACCESS_TOKEN stands
// in for it, to be replaced by real token plumbing at
// integration time. The GraphQL query below is transcribed
// verbatim from upstream _GRAPHQL_QUERY (public query text, no
// key material; upstream TODO: prune it after livestream and/or
// album extractors are added).
//
// Login/cookie/OAuth NOT ported: upstream _perform_login
// (password grant against audience.api.stageplus.io/oauth/token,
// _NETRC_MACHINE='stageplus') and _real_initialize (reads the
// dgplus_access_token cookie, else raise_login_required) have no
// counterpart in the injected-fetcher model (no cookies, no
// netrc, no login flow). Deviation: instead of raising
// login-required, extraction proceeds sending
// 'Bearer PLACEHOLDER_STAGEPLUS_ACCESS_TOKEN' to the GraphQL
// endpoint and '?token=PLACEHOLDER_STAGEPLUS_ACCESS_TOKEN' on
// the m3u8 manifest request, so canned fixtures can exercise the
// rest; a real service will reject it.
//
// Other deviations:
//  - POST JSON goes through the free download_json() helper
//    (ExtractContext::json carries no body), and the m3u8 fetch
//    through extract_m3u8_formats_and_subtitles() directly
//    (ExtractContext::m3u8_formats_and_subtitles carries no
//    query params). Batch6 precedent.
//  - data.node missing / null / not an object: Python raises
//    KeyError/TypeError on ['data']['node']; here ExtractorError.
//  - performanceWorks missing / not a list: Python's
//    traverse_obj returns None and enumerate(None) raises
//    TypeError; here it yields an empty entries list.
//  - Null-valued keys Python would emit are dropped (null-drop
//    convention): thumbnails=None (no usable pictures),
//    album=None (no concert title). traverse_obj dict transforms
//    already drop None values, matching upstream.
//  - Upstream bug replicated, NOT fixed: entries set
//    'album_artists': metadata.get('artist') (singular), but
//    metadata only ever has 'artists' (plural), so album_artists
//    is always None upstream and is dropped here. (Upstream's
//    _TESTS expect album_artists, presumably filled downstream
//    by YoutubeDL processing, not by this extractor.)
//  - unified_timestamp is applied only to string dates (the
//    GraphQL schema returns date strings); a non-string
//    archiveReleaseDate/productionDate is dropped where Python's
//    unified_timestamp might coerce some non-strings.
//  - No pagination upstream (one GraphQL response); the filtered
//    performanceWorks list is processed eagerly with a safety
//    cap of 1000 entries (upstream has no cap).
//  - A non-string performanceWork id is copied verbatim into the
//    entry (like Python) but stringified for the m3u8 video_id.
//
// Standalone check used while drafting:
//   g++ -std=c++17 -DBATCH7_STAGEPLUS_STANDALONE_MAIN -I<tree>/src
//     -I<tree>/tests stageplus_draft.cpp stageplus_draft_test.cpp
//     -L<tree>/build -lytdlp_cpp -lcrypto -o /tmp/test_batch7_stageplus
namespace ytdlp {
namespace {

// Placeholder for the runtime access token (login/cookie/OAuth
// not ported; see header). Fill from real token plumbing at
// integration time -- there is no upstream value to transcribe.
const char* kSpPlaceholderAccessToken =
    "PLACEHOLDER_STAGEPLUS_ACCESS_TOKEN";

// Safety cap on eagerly processed performanceWorks (no upstream
// pagination; see header).
const size_t kSpMaxEntries = 1000;

// Upstream _GRAPHQL_QUERY, verbatim (public query text).
const char* kSpGraphqlQuery = R"SPGQL(query videoDetailPage($videoId: ID!, $sliderItemsFirst: Int = 24) {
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
})SPGQL";

// ---- small Value / traversal helpers (sp_-prefixed) ----

TravKey sp_s(const char* key) { return TravKey::str_key(key); }
TravKey sp_e() { return TravKey::ellipsis(); }

// traverse_obj transform {unified_timestamp}: strings only.
TravKey sp_unified_timestamp() {
    return TravKey::transform(
        [](const Value& v) -> std::optional<Value> {
            if (!v.is_string()) return std::nullopt;
            auto ts = unified_timestamp(v.as_string());
            if (!ts) return std::nullopt;
            return Value(*ts);
        });
}
// traverse_obj transform {float_or_none}.
TravKey sp_float_or_none() {
    return TravKey::transform(
        [](const Value& v) -> std::optional<Value> {
            auto f = float_or_none(v);
            if (!f) return std::nullopt;
            return Value(*f);
        });
}
// Python url_or_none(v['url']) inside a traverse filter lambda:
// a missing / non-string url raises in Python and the item is
// filtered out (traverse_obj swallows filter exceptions).
bool sp_url_field_ok(const Value& v, const char* key) {
    if (!v.is_object()) return false;
    const Value* u = v.find(key);
    return u && u->is_string() && url_or_none(u->as_string()).has_value();
}
// dict.update(other) for traverse-result dicts: present keys
// overwrite, absent keys leave the target untouched.
void sp_merge(Value& out, const Value& other) {
    if (!other.is_object()) return;
    for (const auto& [k, v] : other.as_object())
        out.set(k, v.deep_copy());
}

// ---- stageplus.py: StagePlusVODConcertIE ----

class StagePlusVODConcert : public InfoExtractor {
public:
    std::string ie_key() const override { return "StagePlusVODConcert"; }
    std::string valid_url() const override {
        return R"(https?://(?:www\.)?stage-plus\.com/video/(?P<id>vod_concert_\w+))";
    }

    Value real_extract(const std::string& url, ExtractContext& ctx) override {
        std::string concert_id = match_id(url).value_or("");

        // Python: _download_json(graphql, concert_id, headers=...,
        // data=json.dumps({'query': ..., 'variables':
        // {'videoId': concert_id}, 'operationName':
        // 'videoDetailPage'}, separators=(',', ':')).encode())
        // ['data']['node']. Value::dump() is compact like
        // separators=(',', ':'); key order matches upstream.
        Value body = Value::object({
            {"query", Value(kSpGraphqlQuery)},
            {"variables",
             Value::object({{"videoId", Value(concert_id)}})},
            {"operationName", Value("videoDetailPage")},
        });
        std::optional<Value> resp = download_json(
            ctx.fetch, "https://audience.api.stageplus.io/graphql",
            concert_id, std::nullopt, true, body.dump(),
            {{"authorization",
              std::string("Bearer ") + kSpPlaceholderAccessToken},
             {"content-type", "application/json"},
             {"Origin", "https://www.stage-plus.com"}},
            {}, nullptr, ctx.warn);
        const Value* node = nullptr;
        if (resp && resp->is_object()) {
            if (const Value* data = resp->find("data");
                data && data->is_object())
                node = data->find("node");
        }
        if (!node || !node->is_object()) {
            // Python: KeyError/TypeError on ['data']['node'].
            throw ExtractorError(
                "StagePlus GraphQL response has no data.node object",
                false, "", concert_id, ie_key());
        }
        const Value& data = *node;

        // Python: traverse_obj(data, {...}) metadata dict.
        Value metadata = traverse_obj(
            data,
            TravKey::dict_key({
                {Value("title"), {sp_s("title")}},
                {Value("description"),
                 {sp_s("shortDescription"), TravKey::types({"str"})}},
                {Value("artists"),
                 {sp_s("artists"), sp_s("edges"), sp_e(), sp_s("node"),
                  sp_s("name")}},
                {Value("timestamp"),
                 {sp_s("archiveReleaseDate"), sp_unified_timestamp()}},
                {Value("release_timestamp"),
                 {sp_s("productionDate"), sp_unified_timestamp()}},
            }));
        if (!metadata.is_object()) metadata = Value::object({});

        // Python: traverse_obj(data, ('pictures',
        //   lambda _, v: url_or_none(v['url']),
        //   {'id': 'name', 'url': 'url'})) or None
        // (None dropped here; see header).
        Value thumbnails = traverse_obj(
            data, TravPath{sp_s("pictures"),
                           TravKey::func_key(
                               [](const Value&, const Value& v) {
                                   return sp_url_field_ok(v, "url");
                               }),
                           TravKey::dict_key({
                               {Value("id"), {sp_s("name")}},
                               {Value("url"), {sp_s("url")}},
                           })});

        // Python: traverse_obj(data, ('performanceWorks',
        //   lambda _, v: v['id'] and url_or_none(v['stream']['url'])))
        Value works = traverse_obj(
            data, TravPath{sp_s("performanceWorks"),
                           TravKey::func_key(
                               [](const Value&, const Value& v) {
                                   if (!v.is_object()) return false;
                                   const Value* id = v.find("id");
                                   if (!id || !id->truthy()) return false;
                                   const Value* stream = v.find("stream");
                                   return stream &&
                                          sp_url_field_ok(*stream, "url");
                               })});

        Value::Array entries;
        if (works.is_array()) {
            size_t idx = 0;
            for (const Value& video : works.as_array()) {
                if (entries.size() >= kSpMaxEntries) break;
                ++idx;  // enumerate(..., 1) over the filtered list
                const Value& video_id_v = *video.find("id");
                std::string video_id = video_id_v.is_string()
                                           ? video_id_v.as_string()
                                           : video_id_v.dump();
                std::string stream_url =
                    video.find("stream")->find("url")->as_string();

                // Python: _extract_m3u8_formats_and_subtitles(
                //   video['stream']['url'], video['id'], 'mp4',
                //   m3u8_id='hls', query={'token': self._TOKEN})
                // fatal=True (upstream default).
                M3u8Opts opts;
                opts.ext = "mp4";
                opts.m3u8_id = "hls";
                auto [formats, subtitles] =
                    extract_m3u8_formats_and_subtitles(
                        ctx.fetch, stream_url, video_id, opts,
                        std::nullopt, std::nullopt, {},
                        {{"token", kSpPlaceholderAccessToken}},
                        ctx.warn);

                Value entry = Value::object({});
                entry.set("id", video_id_v.deep_copy());
                entry.set("formats", Value(Value::Array(
                                         std::move(formats))));
                entry.set("subtitles", subtitles.deep_copy());
                // 'album': metadata.get('title') -- dropped when
                // absent (null-drop convention).
                if (const Value* t = metadata.find("title"))
                    entry.set("album", t->deep_copy());
                // 'album_artists': metadata.get('artist') is always
                // None upstream (singular-key bug, replicated):
                // dropped, never set. See header.
                entry.set("track_number",
                          Value(static_cast<long long>(idx)));
                // **metadata, then **traverse_obj(video, {...}):
                // present keys overwrite, absent keys do not erase.
                sp_merge(entry, metadata);
                Value video_meta = traverse_obj(
                    video,
                    TravKey::dict_key({
                        {Value("title"),
                         {sp_s("work"), sp_s("title")}},
                        {Value("track"),
                         {sp_s("work"), sp_s("title")}},
                        {Value("duration"),
                         {sp_s("duration"), sp_float_or_none()}},
                        {Value("chapters"),
                         {sp_s("cuePoints"),
                          TravKey::func_key(
                              [](const Value&, const Value& v) {
                                  // lambda _, v:
                                  //   float_or_none(v['mark']) is not None
                                  if (!v.is_object()) return false;
                                  const Value* mark = v.find("mark");
                                  return mark &&
                                         float_or_none(*mark).has_value();
                              }),
                          TravKey::dict_key({
                              {Value("title"), {sp_s("title")}},
                              {Value("start_time"),
                               {sp_s("mark"), sp_float_or_none()}},
                          })}},
                        {Value("artists"),
                         {sp_s("artists"), sp_s("edges"), sp_e(),
                          sp_s("node"), sp_s("name")}},
                        {Value("composers"),
                         {sp_s("work"), sp_s("composers"), sp_e(),
                          sp_s("name")}},
                        {Value("genre"),
                         {sp_s("work"), sp_s("genre"), sp_s("title")}},
                    }));
                sp_merge(entry, video_meta);
                entries.push_back(std::move(entry));
            }
        }

        // Python: playlist_result(entries, concert_id,
        // thumbnails=thumbnails, **metadata). Extra key order
        // mirrors upstream kwargs order (thumbnails first).
        Value extra = Value::object({});
        if (thumbnails.is_array() && !thumbnails.as_array().empty())
            extra.set("thumbnails", thumbnails.deep_copy());
        sp_merge(extra, metadata);
        return playlist_result(Value(std::move(entries)), concert_id,
                               std::nullopt, std::nullopt, false, extra);
    }
};

}  // namespace

void register_batch7_stageplus_extractors(
    std::vector<std::shared_ptr<InfoExtractor>>& out) {
    out.push_back(std::make_shared<StagePlusVODConcert>());
}

}  // namespace ytdlp

// Site extractors, name-based batch7 (draft part: thechosen):
// thechosen.py TheChosenGroupIE ONLY. See extractor_base.hpp
// and extractors_batch6.cpp for the conventions. Deviations
// from Python are noted inline. All network access goes
// through the injected fetcher; tests serve canned fixtures
// only, no real site is contacted.
//
// Coordinator: this draft is a self-contained translation
// unit. Merge by moving the anonymous-namespace contents into
// the batch7 group file inside
// `namespace ytdlp { namespace { ... } }` and declaring
// register_batch7_thechosen_extractors() in the group header.
// Helper names are tc_-prefixed to avoid collisions with the
// other batch7 parts. No core/shared files were edited.
//
// Classes (1 registered):
//   thechosen.py: TheChosenGroup (_WORKING=False upstream).
//     TheChosenIE is NOT reimplemented here: it is already
//     registered elsewhere (extractors_group13.cpp, ie_key
//     "TheChosen"); entries use the url_result ie_key hint
//     "TheChosen" so dispatch reaches that registration.
//     FrontroGroupBaseIE (frontro.py, via FrontoBaseIE) is
//     NOT ported in the tree (grep: only the group13/group27
//     "not ported" notes), so the needed group logic is
//     reimplemented file-locally as the plain, unregistered
//     struct TcFrontroGroupBase below. DUPLICATION NOTE: if
//     frontro.py is ported later (FrontroVideoBaseIE /
//     FrontroGroupBaseIE for other Frontro sites), this struct
//     should be replaced by that shared base; the GraphQL
//     query/body construction here is the part to lift.
// ie_key() is the class name without 'IE' ("TheChosenGroup"),
// as in batch1-6; the url_result hint likewise uses the
// class-name convention ("TheChosen").
//
// Registration order: TheChosenGroup's pattern
// (watch.thechosen.tv/group/<digits>) is disjoint from the
// already-registered TheChosen pattern
// (watch.thechosen.tv/(video|watch)/<id>), so relative order
// vs TheChosen does not matter. It must still precede any
// catch-all (Generic / UnsupportedURL '.*'). Do not sort the
// registry by ie_key in general (batch6 header).
//
// Secrets: none upstream in this path, none transcribed.
// _CHANNEL_ID '12884901895' is a public channel identifier
// sent in every anonymous GraphQL request, kept verbatim
// (batch6 public-identifier precedent).
//
// Fetcher limits / deviations:
//  - Login/cookie not ported: FrontoBaseIE._get_auth_headers
//    reads the frAccessToken cookie and sends
//    'authorization: Bearer <token>'; the injected fetcher
//    carries no cookies, so no authorization header is sent
//    (exactly upstream's anonymous behaviour when the cookie
//    is absent -- traverse_obj drops the None header).
//    Authenticated/private groups will fail server-side.
//  - Pagination: upstream makes ONE request with variables
//    first=500 (note: the GraphQL query text does not declare
//    a $first variable -- upstream quirk, reproduced
//    verbatim) and never pages further. Eager here with the
//    same 500-entry cap applied client-side as a safety cap
//    (a well-behaved server returns at most 500 edges).
//  - Missing 'data'/'pageContainer' keys: Python raises
//    KeyError/TypeError via ['data']['pageContainer']; here
//    ExtractorError. A null/non-object pageContainer is NOT
//    an error upstream (traverse_obj over None yields no
//    entries and no metadata), so it yields an empty
//    playlist here too.
//  - Null-valued keys Python would emit are dropped
//    (null-drop convention); id/_type/entries always present.
//  - traverse_obj {str} is a type filter, not a conversion:
//    non-string video ids (e.g. ints) are dropped, an empty
//    string id is kept (url .../watch/). Title likewise;
//    createdAt/updatedAt go through parse_iso8601 with
//    failures dropped (try_call upstream).
//
// Standalone check used while drafting:
//   g++ -std=c++17 -DBATCH7_THECHOSEN_STANDALONE_MAIN
//     -I<tree>/src -I<tree>/tests thechosen_draft.cpp
//     thechosen_draft_test.cpp -L<tree>/build -lytdlp_cpp
//     -lcrypto -o /tmp/test_batch7_thechosen
namespace ytdlp {
namespace {

// ---- small Value helpers (tc_-prefixed) ----

const Value* tc_get(const Value& v, const std::string& key) {
    if (!v.is_object()) return nullptr;
    return v.find(key);
}
// traverse_obj(parent, (k1, k2, ...)): nullptr when any step
// is missing or not a dict.
const Value* tc_path(const Value& parent,
                     std::initializer_list<const char*> keys) {
    const Value* cur = &parent;
    for (const char* key : keys) {
        cur = tc_get(*cur, key);
        if (!cur) return nullptr;
    }
    return cur;
}
// traverse_obj(parent, ('k', {str})): string value or nullopt.
std::optional<std::string> tc_str_field(const Value& parent,
                                        const char* key) {
    const Value* v = tc_get(parent, key);
    if (!v || !v->is_string()) return std::nullopt;
    return v->as_string();
}
void tc_set_str(Value& out, const char* key,
                const std::optional<std::string>& v) {
    if (v) out.set(key, Value(*v));
}
void tc_set_ll(Value& out, const char* key,
               const std::optional<long long>& v) {
    if (v) out.set(key, Value(*v));
}
// traverse_obj(parent, ('k', {parse_iso8601})): nullopt when
// missing, non-string, or unparseable (try_call upstream).
std::optional<long long> tc_iso_field(const Value& parent,
                                      const char* key) {
    auto s = tc_str_field(parent, key);
    if (!s) return std::nullopt;
    return parse_iso8601(*s);
}
// POST JSON (Python _download_json(..., data=json.dumps(...))):
// ExtractContext::json carries no body, so use the free
// helper (batch6 a_post_json precedent).
std::optional<Value> tc_post_json(
    ExtractContext& ctx, const std::string& url,
    const std::optional<std::string>& video_id, const Value& body,
    const std::map<std::string, std::string>& headers = {},
    bool fatal = true) {
    return download_json(ctx.fetch, url, video_id, std::nullopt,
                         fatal, body.dump(), headers, {}, nullptr,
                         ctx.warn);
}

// ---- frontro.py: FrontoBaseIE + FrontroGroupBaseIE ----
// Plain struct, NOT registered (base-class convention).
// File-local reimplementation; see DUPLICATION NOTE above.
struct TcFrontroGroupBase {
    // Upstream class attributes, set by the subclass.
    std::string channel_id;      // _CHANNEL_ID
    std::string video_ie_key;    // _VIDEO_EXTRACTOR ie_key hint
    std::string video_url_tmpl;  // _VIDEO_URL_TMPL ("%s" = id)

    // FrontoBaseIE._get_auth_headers: cookie frAccessToken ->
    // 'authorization: Bearer <token>'. Deviation: login/cookie
    // not ported (fetcher has no cookies), so always empty --
    // upstream's anonymous case. See file header.
    std::map<std::string, std::string> tc_auth_headers(
        const std::string& /*url*/) const {
        return {};
    }

    // FrontroGroupBaseIE._real_extract, parameterised by the
    // class attributes above.
    Value tc_extract_group(const std::string& url,
                           const std::string& group_id,
                           ExtractContext& ctx) const {
        // Eager single page, cap = upstream variables first=500.
        constexpr size_t kTcEntryCap = 500;
        Value body = Value::object({
            {"operationName",
             Value("PaginatedStaticPageContainer")},
            {"variables",
             Value::object({
                 {"channelID", Value(channel_id)},
                 {"first", Value(500)},
                 {"pageContainerID", Value(group_id)},
             })},
            // Query text verbatim upstream (incl. the missing
            // $first declaration; see file header).
            {"query",
             Value("query PaginatedStaticPageContainer($channelID: ID!, $pageContainerID: ID!) {\n"
                   "                              pageContainer(ChannelID: $channelID, PageContainerID: $pageContainerID) {\n"
                   "                                ... on StaticPageContainer { id title updatedAt createdAt itemRefs {edges {node {\n"
                   "                                        id contentItem { ... on ItemVideo { videoItem: item {\n"
                   "                                            id\n"
                   "                                        }}}\n"
                   "                                    }}}\n"
                   "                                }\n"
                   "                              }\n"
                   "                            }")},
        });
        std::map<std::string, std::string> headers = {
            {"content-type", "application/json"},
        };
        for (const auto& [k, v] : tc_auth_headers(url))
            headers[k] = v;
        auto resp = tc_post_json(ctx, "https://api.frontrow.cc/query",
                                 group_id, body, headers);
        if (!resp)
            throw ExtractorError(
                "Unable to download playlist metadata");
        // Python: ['data']['pageContainer'] -- KeyError when a
        // key is absent; ExtractorError here (see file header).
        const Value* metadata = tc_path(*resp, {"data", "pageContainer"});
        if (!metadata)
            throw ExtractorError(
                "Unable to extract pageContainer from Frontro "
                "response");

        // traverse_obj(metadata, ('itemRefs', 'edges', ...,
        // 'node', 'contentItem', 'videoItem', 'id', {str}))
        Value entries = Value::array({});
        const Value* edges = tc_path(*metadata, {"itemRefs", "edges"});
        if (edges && edges->is_array()) {
            for (const Value& edge : edges->as_array()) {
                if (entries.as_array().size() >= kTcEntryCap) break;
                const Value* id = tc_path(
                    edge, {"node", "contentItem", "videoItem", "id"});
                if (!id || !id->is_string()) continue;
                std::string video_id = id->as_string();
                std::string entry_url = video_url_tmpl;
                size_t pos = entry_url.find("%s");
                if (pos != std::string::npos)
                    entry_url.replace(pos, 2, video_id);
                // url_result(tmpl % id, _VIDEO_EXTRACTOR, id)
                entries.as_array().push_back(url_result(
                    entry_url, video_ie_key, video_id));
            }
        }

        Value info = Value::object({
            {"_type", Value("playlist")},
            {"id", Value(group_id)},
            {"entries", entries},
        });
        // traverse_obj(metadata, {'title': ..., 'timestamp':
        // ('createdAt', {parse_iso8601}), 'modified_timestamp':
        // ('updatedAt', {parse_iso8601})}); nulls dropped.
        tc_set_str(info, "title", tc_str_field(*metadata, "title"));
        tc_set_ll(info, "timestamp",
                  tc_iso_field(*metadata, "createdAt"));
        tc_set_ll(info, "modified_timestamp",
                  tc_iso_field(*metadata, "updatedAt"));
        return info;
    }
};

// ---- thechosen.py: TheChosenGroupIE ----
// TheChosenIE already registered in group13; not duplicated.
class TheChosenGroupIE : public InfoExtractor,
                         public TcFrontroGroupBase {
public:
    TheChosenGroupIE() {
        channel_id = "12884901895";  // _CHANNEL_ID (public id)
        video_ie_key = "TheChosen";  // _VIDEO_EXTRACTOR hint
        video_url_tmpl = "https://watch.thechosen.tv/watch/%s";
    }
    std::string ie_key() const override { return "TheChosenGroup"; }
    std::string valid_url() const override {
        return R"(https?://(?:www\.)?watch\.thechosen\.tv/group/(?P<id>[0-9]+))";
    }
    bool working() const override { return false; }  // _WORKING
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        std::string group_id = match_id(url).value_or("");
        return tc_extract_group(url, group_id, ctx);
    }
};

}  // namespace

void register_batch7_thechosen_extractors(
    std::vector<std::shared_ptr<InfoExtractor>>& out) {
    // Disjoint from TheChosen (group13); must precede any
    // catch-all. See file header.
    out.push_back(std::make_shared<TheChosenGroupIE>());
}

}  // namespace ytdlp

// Site extractor, name-based batch7 (draft part): tumblr.py
// (574 lines upstream, most of it _TESTS) -> TumblrIE only.
// See extractor_base.hpp / extractor_common.hpp and the batch6
// file for the conventions. All network access goes through the
// injected fetcher; tests serve canned fixtures only, no real
// site is contacted.
//
// Coordinator: self-contained translation unit. Merge the
// anonymous-namespace contents into the batch7 group file inside
// `namespace ytdlp { namespace { ... } }` and declare
// register_batch7_tumblr_extractors() in the group header.
// Helpers are tb_-prefixed to avoid collisions with other
// batch7 parts. No core/shared files were edited.
//
// Classes (1 registered): Tumblr (ie_key = class name without
// 'IE'; upstream has no IE_NAME override). There is no base
// class upstream, so no plain-struct base is needed. No
// _EMBED_REGEX upstream.
//
// Registration order: single class, nothing load-bearing inside
// this part. The pattern needs a *.tumblr.com host plus a
// post/video/<blog> segment and a numeric id, so it is disjoint
// from the other batch7 sites; it must still be registered
// before Generic/UnsupportedURL in the whole registry (first
// match wins), as with every site extractor. Do not sort by
// ie_key.
//
// Login/cookie/OAuth: NOT ported. _NETRC_MACHINE, _perform_login
// (OAuth2 password grant + 2FA against _OAUTH_URL) and any
// cookie/session handling are dropped; there is no credential
// plumbing in ExtractContext. What IS ported is
// _initialize_pre_login, folded into real_extract (Vidio /
// AsobiChannel precedent for pre-login steps): it only scrapes
// the public "API_TOKEN" from the login page (no hardcoded
// secret is transcribed; the token is read from the fetched
// page at runtime) and that token authorises the permalink API
// call, exactly as upstream. Deviation: upstream runs it once
// per extractor instance before any login attempt; here it runs
// once per real_extract, in the same position relative to the
// webpage download (before it). Consequence of dropping the
// actual login: dashboard-only / private posts that need an
// authenticated session will get whatever the unauthenticated
// API token can see (the API call is fatal=False upstream, so
// post_json degrades to {} and the og:/iframe path takes over,
// or the dashboard-only errors below fire).
//
// Secrets: none hardcoded upstream in this file and none
// transcribed here; no placeholder is needed because the only
// token is scraped at runtime (above).
//
// Fetcher limits: the injected fetcher carries url / video_id /
// data / query / headers and returns body + final_url, but has
// no HTTP status, method or cookies. _download_webpage_handle's
// redirect target is FetchResult::final_url, which the fetcher
// does carry, so api_only detection and the iframe Referer work
// as upstream. Null-valued keys Python would emit are dropped
// throughout (null-drop convention); always-present keys stay:
// id, title (may be ''), tags (traverse_obj always yields a
// list here, possibly empty), formats/entries where upstream
// builds them. No pagination upstream, so no eager cap is
// needed; the content/provider loops are bounded by the API
// payload itself.
//
// Other deviations (also noted inline):
//  - traverse_obj branch semantics are reproduced by hand:
//    ((('trail', 0), None), 'content', ..., {dict}) yields the
//    trail[0].content dicts FOLLOWED BY the root content dicts
//    (both branches, in that order), dropping None/{} items;
//    likewise timestamp tries trail[0].post.timestamp then the
//    root timestamp ({int_or_none}, any). A content/tags value
//    that is a dict branches over its values, as upstream's
//    Ellipsis does; a string yields nothing.
//  - Python crashes become skip/ExtractorError: text content
//    items whose 'text' is missing/non-string (upstream join
//    would TypeError) are skipped; non-dict iframe options are
//    ignored (upstream .get would AttributeError); a non-string
//    provider is treated as unknown (upstream `in` on a dict
//    would TypeError for unhashable values); non-string
//    external/hd urls are stringified if scalar, skipped if
//    not (upstream url_result would keep them verbatim / the
//    height regex would TypeError).
//  - Upstream bug not reproduced: the tumblr-video thumbnail
//    reads the leaked loop variable video_json, which is
//    undefined (NameError) when formats came only from the
//    iframe and no video/audio content item was seen. Here the
//    poster is taken from the last video/audio item when there
//    is one (preserving the leak's observable behaviour,
//    including a later external item's poster winning), else
//    the og: thumbnail.
//  - ignored/unknown provider sets are joined in sorted order
//    (Python set order is unspecified).
//  - raise_no_formats honours ignore_no_formats_error /
//    wait_for_video via ctx.params (batch6 precedent): warn and
//    fall through to the playlist return with empty entries,
//    as upstream does when raise_no_formats returns.
//  - Warnings are the bare upstream messages (no '[tumblr]'
//    prefix / video-id decoration; core convention).
//
// Standalone check used while drafting:
//   g++ -std=c++17 -DBATCH7_TUMBLR_STANDALONE_MAIN -I<tree>/src
//     -I<tree>/tests tumblr_draft.cpp tumblr_draft_test.cpp
//     -L<tree>/build -lytdlp_cpp -lcrypto -o /tmp/test_tumblr
namespace ytdlp {
namespace {

// ---- small Value helpers (tb_-prefixed) ----

const Value* tb_get(const Value& v, const std::string& key) {
    if (!v.is_object()) return nullptr;
    return v.find(key);
}
bool tb_truthy(const Value* v) { return v && v->truthy(); }
void tb_set_str(Value& out, const char* key,
                const std::optional<std::string>& v) {
    if (v) out.set(key, Value(*v));
}
void tb_set_ll(Value& out, const char* key,
               const std::optional<long long>& v) {
    if (v) out.set(key, Value(*v));
}
// Copy verbatim, dropping null (null-drop convention).
void tb_set_value(Value& out, const char* key, const Value* v) {
    if (v && !v->is_null()) out.set(key, v->deep_copy());
}
std::optional<std::string> tb_str_field(const Value& v,
                                        const std::string& key) {
    const Value* p = tb_get(v, key);
    if (!p || !p->is_string()) return std::nullopt;
    return p->as_string();
}
// Python int_or_none(d.get(key)).
std::optional<long long> tb_int_field(const Value& parent,
                                      const char* key) {
    const Value* v = tb_get(parent, key);
    if (!v) return std::nullopt;
    return int_or_none(*v);
}
// Python str(v) for a JSON scalar; nullopt for list/dict.
std::optional<std::string> tb_py_str(const Value& v) {
    if (v.is_string()) return v.as_string();
    if (v.is_bool()) return v.as_bool() ? "True" : "False";
    if (v.is_null()) return std::string("None");
    return str_or_none(v);
}
void tb_warn(ExtractContext& ctx, const std::string& msg) {
    if (ctx.warn) ctx.warn(msg);
}
// Python get_param(name) truthiness via ctx.params.
bool tb_param_truthy(ExtractContext& ctx, const char* key) {
    const Value* v = ctx.params.find(key);
    return v && v->truthy();
}
// Python raise_no_formats(msg, expected=True, video_id): warns
// and returns true when ignore_no_formats_error / wait_for_video
// is set (caller then falls through, as upstream), else throws.
bool tb_raise_no_formats(ExtractContext& ctx, const std::string& msg,
                         const std::string& video_id) {
    if (tb_param_truthy(ctx, "ignore_no_formats_error") ||
        tb_param_truthy(ctx, "wait_for_video")) {
        tb_warn(ctx, msg);
        return true;
    }
    throw ExtractorError(msg, true, "", video_id);
}

// SearchOpts for Python _search_regex(..., default=None): a miss
// is silent and yields nullopt.
SearchOpts tb_opts_default_none(ExtractContext& ctx) {
    SearchOpts o;
    o.fatal = false;
    o.default_value = Value();  // Python default=None
    o.warn = ctx.warn;
    return o;
}
// Python _search_regex(pattern, text, name, default=None).
std::optional<std::string> tb_rx(
    ExtractContext& ctx, const std::vector<std::string>& patterns,
    const std::optional<std::string>& text, const std::string& name) {
    auto hit =
        search_regex(patterns, text, name, tb_opts_default_none(ctx));
    if (!hit || !hit->is_string()) return std::nullopt;
    return hit->as_string();
}
// Python _search_regex(..., default=<default>, group=<group>).
std::optional<std::string> tb_rx_group(
    ExtractContext& ctx, const std::vector<std::string>& patterns,
    const std::optional<std::string>& text, const std::string& name,
    const std::string& group, const std::string& def) {
    SearchOpts o;
    o.fatal = false;
    o.default_value = Value(def);
    o.warn = ctx.warn;
    auto hit = search_regex_group(patterns, text, name, group, o);
    if (!hit || !hit->is_string()) return std::nullopt;
    return hit->as_string();
}

std::string tb_join(const std::vector<std::string>& parts,
                    const std::string& sep) {
    std::string out;
    for (size_t i = 0; i < parts.size(); ++i) {
        if (i) out += sep;
        out += parts[i];
    }
    return out;
}
std::string tb_join_sorted(const std::set<std::string>& parts) {
    return tb_join(std::vector<std::string>(parts.begin(), parts.end()),
                   ", ");
}

// traverse_obj(obj, (key, ..., {dict})) element list for one
// source object: Ellipsis branches over list items or dict
// values; None/{} results are discarded by traverse_obj.
void tb_collect_content(const Value* source,
                        std::vector<Value>& out) {
    if (!source || !source->is_object()) return;
    const Value* content = tb_get(*source, "content");
    if (!content) return;
    auto take = [&](const Value& item) {
        if (item.is_object() && !item.as_object().empty())
            out.push_back(item.deep_copy());
    };
    if (content->is_array()) {
        for (const Value& item : content->as_array()) take(item);
    } else if (content->is_object()) {
        for (const auto& [k, item] : content->as_object()) take(item);
    }
    // A string/other scalar branches to nothing upstream.
}

// traverse_obj(post, ('tags', ..., {str})): always a list
// (possibly empty); non-strings and None/{} are dropped, ''
// is kept.
Value tb_tags(const Value& post) {
    Value::Array tags;
    const Value* v = tb_get(post, "tags");
    auto take = [&](const Value& item) {
        if (item.is_string()) tags.push_back(item.deep_copy());
    };
    if (v && v->is_array()) {
        for (const Value& item : v->as_array()) take(item);
    } else if (v && v->is_object()) {
        for (const auto& [k, item] : v->as_object()) take(item);
    }
    return Value(std::move(tags));
}

// _providers; bandcamp/soundcloud map to None upstream
// (generic dispatch), represented by a nullopt value.
const std::map<std::string, std::optional<std::string>>&
tb_providers() {
    static const std::map<std::string, std::optional<std::string>>
        kProviders = {
            {"instagram", "Instagram"},
            {"vimeo", "Vimeo"},
            {"youtube", "Youtube"},
            {"dailymotion", "Dailymotion"},
            {"tiktok", "TikTok"},
            {"twitch_live", "TwitchStream"},
            {"bandcamp", std::nullopt},
            {"soundcloud", std::nullopt},
        };
    return kProviders;
}
// _unsupported_providers: spotify embeds are known unsupported.
const std::set<std::string>& tb_unsupported_providers() {
    static const std::set<std::string> kUnsupported = {"spotify"};
    return kUnsupported;
}

// ===== tumblr =====

class TumblrIE : public InfoExtractor {
public:
    std::string ie_key() const override { return "Tumblr"; }
    std::string valid_url() const override {
        return R"RE(https?://(?P<blog_name_1>[^/?#&]+)\.tumblr\.com/(?:post|video|(?P<blog_name_2>[a-zA-Z\d-]+))/(?P<id>[0-9]+)(?:$|[/?#]))RE";
    }

    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        auto [named, groups] = match_valid_url(url);
        (void)groups;
        auto group = [&](const char* name) -> std::optional<std::string> {
            auto it = named.find(name);
            if (it == named.end()) return std::nullopt;
            return it->second;
        };
        // blog_1, blog_2, video_id = _match_valid_url(url).groups()
        // blog = blog_2 or blog_1 (new www.tumblr.com/<blog>/<id>
        // scheme puts the blog in blog_2; the old
        // <blog>.tumblr.com/post/<id> scheme in blog_1; a
        // <blog>.tumblr.com/<other>/<id> URL therefore extracts
        // from <other>, as upstream).
        std::string blog = group("blog_name_2").value_or(
            group("blog_name_1").value_or(""));
        std::string video_id = group("id").value_or("");

        std::optional<std::string> access_token =
            tb_initialize_pre_login(ctx);

        std::string post_url =
            "http://" + blog + ".tumblr.com/post/" + video_id;
        // _download_webpage_handle(..., headers={'User-Agent':
        // 'WhatsApp/2.0'})  # whatsapp ua bypasses problems
        auto handle = request_webpage(
            ctx.fetch, post_url, video_id, std::nullopt, true,
            std::nullopt, {{"User-Agent", "WhatsApp/2.0"}});
        if (!handle)  // fatal=True above throws first; defensive
            throw ExtractorError("Unable to download webpage", false,
                                 "", video_id);
        const std::string& webpage = handle->content;
        const std::string& redirect_url = handle->final_url;

        bool api_only = tb_rx(ctx,
                              {R"RE((tumblr.com|^)/(safe-mode|login_required|blog/view))RE"},
                              redirect_url, "redirect")
                            .has_value();
        if (api_only && !access_token)
            throw ExtractorError(
                "Cannot get data for dashboard-only post without "
                "access token");

        Value post_json = Value::object({});
        if (access_token) {
            auto api = ctx.json(
                "https://www.tumblr.com/api/v2/blog/" + blog +
                    "/posts/" + video_id + "/permalink",
                video_id, false, std::nullopt, {},
                {{"Authorization", "Bearer " + *access_token}});
            // traverse_obj(..., ('response', 'timeline',
            // 'elements', 0, {dict})) or {}
            if (api) {
                const Value* elements = nullptr;
                if (const Value* resp = tb_get(*api, "response"))
                    if (const Value* timeline =
                            tb_get(*resp, "timeline"))
                        elements = tb_get(*timeline, "elements");
                if (elements && elements->is_array() &&
                    !elements->as_array().empty() &&
                    elements->as_array()[0].is_object() &&
                    !elements->as_array()[0].as_object().empty())
                    post_json = elements->as_array()[0].deep_copy();
            }
        }

        // content_json = traverse_obj(post_json,
        //   ((('trail', 0), None), 'content', ..., {dict}))
        // Both branches contribute, trail first (see header).
        std::vector<Value> content_json;
        const Value* trail = tb_get(post_json, "trail");
        const Value* trail0 = nullptr;
        if (trail && trail->is_array() && !trail->as_array().empty())
            trail0 = &trail->as_array()[0];
        tb_collect_content(trail0, content_json);
        tb_collect_content(&post_json, content_json);

        // The url might be an original post or a reblog; if it is
        // a reblog, og:description is the reblogger's comment.
        // content_json is always the op, so if it exists but has
        // no text, there is no description.
        std::optional<std::string> description;
        if (!content_json.empty()) {
            std::vector<std::string> texts;
            for (const Value& item : content_json) {
                if (tb_str_field(item, "type") !=
                    std::optional<std::string>("text"))
                    continue;
                // Deviation: missing/non-string text skipped
                // (upstream join would TypeError).
                if (auto text = tb_str_field(item, "text"))
                    texts.push_back(*text);
            }
            std::string joined = tb_join(texts, "\n\n");
            if (!joined.empty()) description = joined;
        } else {
            description = og_search_description(
                webpage, tb_opts_default_none(ctx));
        }

        // uploader_id = traverse_obj(post_json,
        //   'reblogged_root_name', 'blog_name')
        // First non-None ({} counts as absent); '' is kept.
        const Value* uploader_id_v = nullptr;
        for (const char* key : {"reblogged_root_name", "blog_name"}) {
            const Value* v = tb_get(post_json, key);
            if (v && !v->is_null() &&
                !(v->is_object() && v->as_object().empty())) {
                uploader_id_v = v;
                break;
            }
        }
        std::optional<std::string> uploader_url;
        if (tb_truthy(uploader_id_v)) {
            // f'https://{uploader_id}.tumblr.com/'; deviation:
            // a non-scalar id gets no url (upstream would
            // stringify the list/dict into the host).
            if (auto s = tb_py_str(*uploader_id_v))
                uploader_url = "https://" + *s + ".tumblr.com/";
        }

        Value info_dict = Value::object({});
        info_dict.set("id", Value(video_id));
        // title = summary or (blog if api_only else <title>...)
        const Value* summary = tb_get(post_json, "summary");
        if (tb_truthy(summary)) {
            tb_set_value(info_dict, "title", summary);
        } else if (api_only) {
            info_dict.set("title", Value(blog));
        } else {
            SearchOpts o;
            o.fatal = false;
            o.default_value = Value(blog);
            o.warn = ctx.warn;
            auto title = html_search_regex(
                {R"RE((?s)<title>(?P<title>.*?)(?: \| Tumblr)?</title>)RE"},
                webpage, "title", o);
            // clean_html may yield None/''; upstream keeps that
            // falsy title, null-drop removes only the None.
            if (title && title->is_string())
                info_dict.set("title", title->deep_copy());
        }
        tb_set_str(info_dict, "description", description);
        tb_set_value(info_dict, "uploader_id", uploader_id_v);
        tb_set_str(info_dict, "uploader_url", uploader_url);
        // **traverse_obj(post_json, {timestamp/like/repost/tags})
        // timestamp: ((('trail', 0, 'post'), None), 'timestamp',
        // {int_or_none}, any) -- oldest post in the reblog
        // chain, falling back to the post itself; 0 is kept.
        std::optional<long long> timestamp;
        if (trail0 && trail0->is_object()) {
            if (const Value* post = tb_get(*trail0, "post"))
                if (post->is_object())
                    timestamp = tb_int_field(*post, "timestamp");
        }
        if (!timestamp)
            timestamp = tb_int_field(post_json, "timestamp");
        tb_set_ll(info_dict, "timestamp", timestamp);
        tb_set_ll(info_dict, "like_count",
                  tb_int_field(post_json, "like_count"));
        tb_set_ll(info_dict, "repost_count",
                  tb_int_field(post_json, "reblog_count"));
        info_dict.set("tags", tb_tags(post_json));
        // age_limit = {True: 18, False: 0}.get(is_nsfw); Python
        // dict lookup conflates True/1/1.0 and False/0/0.0.
        if (const Value* nsfw = tb_get(post_json, "is_nsfw")) {
            if ((nsfw->is_bool() && nsfw->as_bool()) ||
                (nsfw->is_number() && nsfw->as_number() == 1))
                info_dict.set("age_limit", Value(18));
            else if ((nsfw->is_bool() && !nsfw->as_bool()) ||
                     (nsfw->is_number() && nsfw->as_number() == 0))
                info_dict.set("age_limit", Value(0));
        }

        // For tumblr's own video hosting.
        std::optional<Value> fallback_format;
        std::vector<Value> formats;
        std::optional<std::string> og_video_url = og_search_video_url(
            webpage, "video url", true, tb_opts_default_none(ctx));
        // For external video hosts.
        std::vector<Value> entries;
        std::set<std::string> ignored_providers;
        std::set<std::string> unknown_providers;
        // Last video/audio item seen (upstream's leaked
        // video_json, used for the poster below).
        std::optional<Value> last_video_json;

        for (const Value& video_json : content_json) {
            auto type = tb_str_field(video_json, "type");
            if (type != std::optional<std::string>("video") &&
                type != std::optional<std::string>("audio"))
                continue;
            last_video_json = video_json.deep_copy();
            const Value* media_p = tb_get(video_json, "media");
            Value media = (media_p && media_p->truthy() &&
                           media_p->is_object())
                              ? media_p->deep_copy()
                              : Value::object({});
            // media = video_json.get('media') or {}; a truthy
            // non-dict media would crash upstream on .get --
            // treated as {} here.
            const Value* media_url = tb_get(media, "url");
            const Value* video_url_v = tb_get(video_json, "url");
            if (api_only && !tb_truthy(media_url) &&
                !tb_truthy(video_url_v))
                throw ExtractorError(
                    "Failed to find video data for dashboard-only "
                    "post");
            const Value* provider_v = tb_get(video_json, "provider");
            std::optional<std::string> provider;
            if (provider_v && provider_v->is_string())
                provider = provider_v->as_string();

            if (!provider_v || provider_v->is_null() ||
                provider == std::optional<std::string>("tumblr")) {
                Value format = Value::object({});
                // url = media.url or og video url (verbatim).
                if (tb_truthy(media_url))
                    tb_set_value(format, "url", media_url);
                else
                    tb_set_str(format, "url", og_video_url);
                tb_set_ll(format, "width",
                          tb_dimension(ctx, media, "width",
                                       "video:width", webpage));
                tb_set_ll(format, "height",
                          tb_dimension(ctx, media, "height",
                                       "video:height", webpage));
                fallback_format = std::move(format);
                continue;
            }
            if (provider &&
                tb_unsupported_providers().count(*provider)) {
                ignored_providers.insert(*provider);
                continue;
            }
            auto known = provider
                             ? tb_providers().find(*provider)
                             : tb_providers().end();
            if (tb_truthy(provider_v) &&
                known == tb_providers().end()) {
                // Deviation: non-string provider stringified for
                // the warning set (upstream would crash on an
                // unhashable provider, or warn with its str()).
                unknown_providers.insert(
                    provider.value_or(
                        tb_py_str(*provider_v).value_or("?")));
            }
            if (tb_truthy(video_url_v)) {
                // External video host. bandcamp/soundcloud map
                // to None (generic dispatch, no ie_key), as does
                // an unknown provider.
                std::optional<std::string> ie_key;
                if (known != tb_providers().end()) ie_key = known->second;
                if (auto u = tb_py_str(*video_url_v))
                    entries.push_back(url_result(*u, ie_key));
                // Deviation: non-scalar url skipped.
            }
        }

        std::optional<long long> duration;
        // Iframes can supply duration and sometimes additional
        // formats, so check for one. blog is interpolated
        // unescaped, as upstream.
        std::optional<std::string> iframe_url = tb_rx(
            ctx,
            {"src='(https?://www\\.tumblr\\.com/video/" + blog + "/" +
             video_id + "/[^']+)'"},
            webpage, "iframe url");
        if (iframe_url) {
            auto iframe = ctx.webpage(
                *iframe_url, video_id, true,
                std::string("Downloading iframe page"), {},
                {{"Referer", redirect_url}});
            std::string iframe_page = iframe.value_or("");
            std::string options_str =
                tb_rx_group(ctx,
                            {R"RE(data-crt-options=(["'])(?P<options>.+?)\1)RE"},
                            iframe_page, "hd video url", "options", "")
                    .value_or("");
            auto options = parse_json_ie(options_str, video_id,
                                         nullptr, false, "", false,
                                         ctx.warn);
            if (options && options->truthy() && options->is_object()) {
                duration = tb_int_field(*options, "duration");
                const Value* hd_url_v = tb_get(*options, "hdUrl");
                if (tb_truthy(hd_url_v)) {
                    // Multiple formats; ignore other width/height
                    // sources as they may be wrong.
                    std::vector<std::pair<std::string, std::string>>
                        sources;
                    if (auto sd_url = tb_rx_group(
                            ctx,
                            {R"RE(<source[^>]+src=(["'])(?P<url>.+?)\1)RE"},
                            iframe_page, "sd video url", "url", ""))
                        if (!sd_url->empty())
                            sources.emplace_back(*sd_url, "sd");
                    // Deviation: non-scalar hdUrl skipped (the
                    // height regex would crash upstream).
                    if (auto hd_url = tb_py_str(*hd_url_v))
                        sources.emplace_back(*hd_url, "hd");
                    int quality = 0;
                    for (const auto& [source_url, format_id] :
                         sources) {
                        Value format = Value::object({});
                        format.set("url", Value(source_url));
                        format.set("format_id", Value(format_id));
                        std::optional<long long> height;
                        if (auto h = tb_rx(ctx,
                                           {R"RE(_(\d+)\.\w+$)RE"},
                                           source_url, "height"))
                            height = int_or_none(Value(*h));
                        tb_set_ll(format, "height", height);
                        format.set("quality", Value(quality++));
                        formats.push_back(std::move(format));
                    }
                }
            }
            // Deviation: truthy non-dict options ignored
            // (upstream options.get would AttributeError).
        }

        if (formats.empty() && fallback_format)
            formats.push_back(*fallback_format);

        if (!formats.empty()) {
            // Tumblr's own video is always above embeds.
            Value entry = info_dict.deep_copy();
            entry.set("formats", Value(Value::Array(formats)));
            tb_set_ll(entry, "duration", duration);
            std::optional<std::string> thumbnail;
            if (last_video_json) {
                // traverse_obj(video_json, ('poster', 0, 'url',
                // {url_or_none}))
                const Value* poster =
                    tb_get(*last_video_json, "poster");
                if (poster && poster->is_array() &&
                    !poster->as_array().empty()) {
                    if (auto u =
                            tb_str_field(poster->as_array()[0], "url"))
                        thumbnail = url_or_none(*u);
                }
            }
            if (!thumbnail)
                thumbnail = og_search_thumbnail(
                    webpage, tb_opts_default_none(ctx));
            tb_set_str(entry, "thumbnail", thumbnail);
            entries.insert(entries.begin(), std::move(entry));
        }

        if (!ignored_providers.empty()) {
            if (entries.empty())
                throw ExtractorError(
                    "None of embed providers are supported: " +
                        tb_join_sorted(ignored_providers),
                    true, "", video_id);
            tb_warn(ctx, "Skipped embeds from unsupported "
                         "providers: " +
                             tb_join_sorted(ignored_providers));
        }
        if (!unknown_providers.empty())
            tb_warn(ctx, "Unrecognized providers, please report: " +
                             tb_join_sorted(unknown_providers));

        if (entries.empty())
            tb_raise_no_formats(
                ctx, "No video could be found in this post",
                video_id);
        if (entries.size() == 1) {
            // {**info_dict, **entries[0]}
            Value out = info_dict.deep_copy();
            for (const auto& [k, v] : entries[0].as_object())
                out.set(k, v.deep_copy());
            return out;
        }
        // {**info_dict, '_type': 'playlist', 'entries': entries}
        // (also reached with empty entries when raise_no_formats
        // was ignored, as upstream).
        Value out = info_dict.deep_copy();
        out.set("_type", Value("playlist"));
        out.set("entries", Value(Value::Array(entries)));
        return out;
    }

private:
    // _initialize_pre_login, folded in (see header): scrape the
    // public API token from the login page. _perform_login
    // (OAuth) is not ported.
    static std::optional<std::string> tb_initialize_pre_login(
        ExtractContext& ctx) {
        std::optional<std::string> access_token;
        auto login_page = ctx.webpage(
            "https://www.tumblr.com/login", std::nullopt, false,
            std::string("Downloading login page"));
        if (login_page && !login_page->empty()) {
            // _search_regex(r'"API_TOKEN":\s*"(\w+)"', ...,
            // fatal=False) with no default: a miss warns.
            SearchOpts o;
            o.fatal = false;
            o.warn = ctx.warn;
            auto hit = search_regex(
                {R"RE("API_TOKEN":\s*"(\w+)")RE"}, login_page,
                "API access token", o);
            if (hit && hit->is_string())
                access_token = hit->as_string();
        }
        if (!access_token)
            tb_warn(ctx,
                    "Failed to get access token; metadata will be "
                    "missing and some videos may not work");
        return access_token;
    }

    // int_or_none(media.get(key) or og_search_property(prop))
    static std::optional<long long> tb_dimension(
        ExtractContext& ctx, const Value& media, const char* key,
        const char* og_prop, const std::string& webpage) {
        const Value* v = tb_get(media, key);
        if (tb_truthy(v)) return int_or_none(*v);
        auto og = og_search_property({og_prop}, webpage, std::nullopt,
                                     tb_opts_default_none(ctx));
        if (!og) return std::nullopt;
        return int_or_none(Value(*og));
    }
};

}  // namespace

void register_batch7_tumblr_extractors(
    std::vector<std::shared_ptr<InfoExtractor>>& out) {
    out.push_back(std::make_shared<TumblrIE>());
}

}  // namespace ytdlp

namespace ytdlp {

void register_stageplus_thechosen_tumblr_extractors(
    std::vector<std::shared_ptr<InfoExtractor>>& out) {
    register_batch7_stageplus_extractors(out);
    register_batch7_thechosen_extractors(out);
    register_batch7_tumblr_extractors(out);
}

}  // namespace ytdlp
