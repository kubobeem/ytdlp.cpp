// Tests for src/xml_mini.{hpp,cpp} and src/extractor_manifests.{hpp,cpp}.
// Fixtures are the same strings scripts/oracle_manifests.py runs the
// real Python parsers on; expected values below are the oracle's output.
// The fetcher serves canned pages, so no real site is contacted.
#include "extractor_manifests.hpp"

#include <chrono>
#include <stdexcept>

#include "test_common.hpp"

using namespace ytdlp;

static const char* kF4mV1 = R"XML(<?xml version="1.0" encoding="UTF-8"?>
<manifest xmlns="http://ns.adobe.com/f4m/1.0">
  <baseURL>https://cdn.example.com/vod/</baseURL>
  <mimeType>video/mp4</mimeType>
  <media bitrate="800" width="640" height="360" url="low.mp4"/>
  <media bitrate="2500" width="1280" height="720" url="https://other.example.com/high.mp4"/>
</manifest>)XML";

static const char* kF4mV2 = R"XML(<?xml version="1.0" encoding="UTF-8"?>
<manifest xmlns="http://ns.adobe.com/f4m/2.0">
  <bootstrapInfo id="b1">AAAA</bootstrapInfo>
  <media bitrate="1200" width="854" height="480" href="mid.f4m"/>
</manifest>)XML";

static const char* kF4mPv = R"XML(<?xml version="1.0" encoding="UTF-8"?>
<manifest xmlns="http://ns.adobe.com/f4m/1.0">
  <pv-2.0>challenge123;extra</pv-2.0>
  <media bitrate="800" url="low.mp4"/>
</manifest>)XML";

static const char* kF4mDrm = R"XML(<?xml version="1.0" encoding="UTF-8"?>
<manifest xmlns="http://ns.adobe.com/f4m/1.0">
  <media bitrate="800" url="low.mp4" drmAdditionalHeaderId="x"/>
  <media bitrate="1500" url="mid.mp4"/>
</manifest>)XML";

static const char* kMpdTemplate = R"XML(<?xml version="1.0" encoding="UTF-8"?>
<MPD xmlns="urn:mpeg:dash:schema:mpd:2011" mediaPresentationDuration="PT60S" type="static">
  <Period id="p0" duration="PT60S">
    <AdaptationSet mimeType="video/mp4" contentType="video">
      <SegmentTemplate timescale="1" duration="6" media="seg-$Number$.m4s" initialization="init-$Bandwidth$.m4s"/>
      <Representation id="v720" bandwidth="2500000" width="1280" height="720" codecs="avc1.64001f" frameRate="30"/>
      <Representation id="v360" bandwidth="800000" width="640" height="360" codecs="avc1.4d401e"/>
    </AdaptationSet>
    <AdaptationSet mimeType="audio/mp4" contentType="audio" lang="en">
      <SegmentTemplate timescale="1" duration="6" media="a-seg-$Number$.m4s" initialization="a-init-$Bandwidth$.m4s"/>
      <Representation id="a128" bandwidth="128000" codecs="mp4a.40.2" audioSamplingRate="48000"/>
    </AdaptationSet>
    <AdaptationSet mimeType="text/vtt" contentType="text" lang="en">
      <Representation id="sub-en" bandwidth="1000">
        <BaseURL>https://cdn.example.com/subs/en.vtt</BaseURL>
      </Representation>
    </AdaptationSet>
  </Period>
</MPD>)XML";

static const char* kMpdTimeline = R"XML(<?xml version="1.0" encoding="UTF-8"?>
<MPD xmlns="urn:mpeg:dash:schema:mpd:2011" mediaPresentationDuration="PT30S" type="static">
  <Period>
    <AdaptationSet mimeType="video/mp4">
      <SegmentTemplate timescale="1000" media="v-$Time$.m4s" initialization="v-init.m4s">
        <SegmentTimeline>
          <S t="0" d="10000" r="1"/>
          <S d="5000"/>
        </SegmentTimeline>
      </SegmentTemplate>
      <Representation id="v1" bandwidth="1000000" width="640" height="360" codecs="avc1.4d401e"/>
    </AdaptationSet>
  </Period>
</MPD>)XML";

static const char* kMpdSingle = R"XML(<?xml version="1.0" encoding="UTF-8"?>
<MPD xmlns="urn:mpeg:dash:schema:mpd:2011" mediaPresentationDuration="PT100S" type="static">
  <Period>
    <AdaptationSet mimeType="video/mp4">
      <Representation id="v1" bandwidth="2000000" width="1920" height="1080" codecs="avc1.640028">
        <BaseURL>https://cdn.example.com/full.mp4</BaseURL>
      </Representation>
    </AdaptationSet>
  </Period>
</MPD>)XML";

static const char* kMpdList = R"XML(<?xml version="1.0" encoding="UTF-8"?>
<MPD xmlns="urn:mpeg:dash:schema:mpd:2011" mediaPresentationDuration="PT12S" type="static">
  <Period>
    <AdaptationSet mimeType="video/mp4">
      <SegmentList timescale="1" duration="4">
        <Initialization sourceURL="init.mp4"/>
        <SegmentURL media="seg1.m4s"/>
        <SegmentURL media="seg2.m4s"/>
        <SegmentURL media="seg3.m4s"/>
      </SegmentList>
      <Representation id="v1" bandwidth="900000" width="640" height="360" codecs="avc1.4d401e">
        <BaseURL>https://cdn.example.com/dash/</BaseURL>
      </Representation>
    </AdaptationSet>
  </Period>
</MPD>)XML";

static const char* kMpdDynamic = R"XML(<?xml version="1.0" encoding="UTF-8"?>
<MPD xmlns="urn:mpeg:dash:schema:mpd:2011" type="dynamic">
  <Period>
    <AdaptationSet mimeType="video/mp4">
      <Representation id="v1" bandwidth="1000000" width="640" height="360" codecs="avc1.4d401e">
        <BaseURL>https://cdn.example.com/live.mp4</BaseURL>
      </Representation>
    </AdaptationSet>
  </Period>
</MPD>)XML";

static const char* kSmilBasic = R"XML(<?xml version="1.0" encoding="UTF-8"?>
<smil>
  <head>
    <meta name="title" content="Test Video"/>
    <meta name="description" content="A test description"/>
    <meta name="date" content="2024-03-05"/>
    <meta base="https://cdn.example.com/smil/"/>
  </head>
  <body>
    <video src="rtmp://example.com/vod/mp4:movie.mp4" system-bitrate="1500000" width="1280" height="720"/>
    <video src="movie.mp4" system-bitrate="800000" width="640" height="360"/>
    <video src="movie.m3u8" system-bitrate="2000000"/>
    <audio src="audio.mp3" system-bitrate="128000"/>
    <textstream src="subs-en.vtt" systemLanguage="en" type="text/vtt"/>
    <imagestream src="thumb.jpg" type="image/jpeg" width="160" height="90"/>
  </body>
</smil>)XML";

static const char* kIsmBasic = R"XML(<?xml version="1.0" encoding="UTF-8"?>
<SmoothStreamingMedia MajorVersion="2" MinorVersion="0" Duration="600000000" TimeScale="10000000">
  <StreamIndex Type="video" Url="QualityLevels({bitrate})/Fragments(video={start time})" Name="video" Language="und">
    <QualityLevel Index="0" Bitrate="1500000" FourCC="H264" MaxWidth="1280" MaxHeight="720" CodecPrivateData="000000016764001f"/>
    <QualityLevel Index="1" Bitrate="800000" FourCC="H264" MaxWidth="640" MaxHeight="360" CodecPrivateData="000000016764001e"/>
    <c t="0" d="20000000"/>
    <c d="20000000" r="1"/>
  </StreamIndex>
  <StreamIndex Type="audio" Url="QualityLevels({bitrate})/Fragments(audio={start time})" Name="audio" Language="en">
    <QualityLevel Index="0" Bitrate="128000" FourCC="AACL" SamplingRate="48000" Channels="2" CodecPrivateData="1190"/>
    <c t="0" d="20000000"/>
    <c d="20000000" r="1"/>
  </StreamIndex>
  <StreamIndex Type="text" Url="QualityLevels({bitrate})/Fragments(text={start time})" Name="text" Language="en">
    <QualityLevel Index="0" Bitrate="1000" FourCC="TTML"/>
    <c t="0" d="600000000"/>
  </StreamIndex>
</SmoothStreamingMedia>)XML";

static const char* kM3u8Media = R"M3U8(#EXTM3U
#EXT-X-VERSION:3
#EXT-X-TARGETDURATION:10
#EXT-X-MEDIA-SEQUENCE:0
#EXTINF:10.0,
seg0.ts
#EXTINF:10.0,
seg1.ts
#EXT-X-ENDLIST
)M3U8";

static const char* kHtml5Basic = R"HTML(<html><body>
<video poster="https://example.com/poster.jpg" preload="none">
  <source src="https://cdn.example.com/v-720.mp4" label="720p" type="video/mp4"/>
  <source src="https://cdn.example.com/v-360.mp4" label="360p" type="video/mp4"/>
  <track kind="subtitles" srclang="en" src="https://cdn.example.com/subs.vtt"/>
</video>
<audio src="https://cdn.example.com/a.mp3"></audio>
</body></html>)HTML";

static WebpageFetcher fake_fetch(const std::map<std::string, std::string>& pages) {
    return [pages](const FetchRequest& req) -> std::optional<FetchResult> {
        auto it = pages.find(req.url);
        if (it == pages.end()) return std::nullopt;
        return FetchResult{it->second, req.url};
    };
}

static ManifestDeps deps_for(const std::map<std::string, std::string>& pages) {
    ManifestDeps d;
    d.fetch = fake_fetch(pages);
    return d;
}

static XmlNode must_parse(const std::string& text) {
    auto doc = parse_xml(text);
    if (!doc) throw std::runtime_error("fixture did not parse");
    return *doc;
}

static const Value* find_format(const std::vector<Value>& fmts, const std::string& id) {
    for (const auto& f : fmts)
        if (f.get_string("format_id") == id) return &f;
    return nullptr;
}

int main() {
    // ---- xml_mini ----
    {
        XmlNode doc = must_parse(kF4mV1);
        CHECK_EQ(doc.tag, "{http://ns.adobe.com/f4m/1.0}manifest");
        CHECK_EQ(doc.local, "manifest");
        auto media = doc.find_children("{http://ns.adobe.com/f4m/1.0}media");
        CHECK_EQ(media.size(), 2u);
        CHECK_EQ(media[0]->attr("bitrate").value_or(""), "800");
        CHECK_EQ(doc.xpath_text({"{http://ns.adobe.com/f4m/1.0}baseURL"}).value_or(""),
                 "https://cdn.example.com/vod/");
        CHECK_EQ(doc.findall_path(".//{http://ns.adobe.com/f4m/1.0}media").size(), 2u);
        CHECK(doc.find_path("{http://ns.adobe.com/f4m/1.0}mimeType") != nullptr);
        // Prefixed namespaces expand the same way.
        XmlNode doc2 = must_parse(
            "<f:manifest xmlns:f=\"http://ns.adobe.com/f4m/1.0\">"
            "<f:media bitrate=\"42\" url=\"x.mp4\"/></f:manifest>");
        CHECK_EQ(doc2.tag, "{http://ns.adobe.com/f4m/1.0}manifest");
        CHECK_EQ(doc2.find_children("{http://ns.adobe.com/f4m/1.0}media").size(), 1u);
        // Entities + CDATA + comments.
        XmlNode doc3 = must_parse(
            "<root><!-- hi --><a><![CDATA[x<y&z]]></a><b>t&amp;u&#65;</b></root>");
        CHECK_EQ(doc3.find_child("a")->text, "x<y&z");
        CHECK_EQ(doc3.find_child("b")->text, "t&uA");
        CHECK(!parse_xml("<root><unclosed>"));
        CHECK(!parse_xml("not xml at all"));
        CHECK_EQ(xml_unescape("a &lt; b &quot;q&quot; &#x41;"), "a < b \"q\" A");
        // Tree budget: 1M tiny elements amplify ~60x; the
        // parse must refuse instead of building the tree.
        {
            std::string big = "<root>";
            for (int i = 0; i < 1000000; ++i) big += "<a/>";
            big += "</root>";
            CHECK(!parse_xml(big));
            std::string ok = "<root>";
            for (int i = 0; i < 10000; ++i) ok += "<a/>";
            ok += "</root>";
            auto doc_ok = parse_xml(ok);
            CHECK(doc_ok && doc_ok->children.size() == 10000u);
        }
        // Interned names: a long namespace URI is stored
        // once, however many children carry it, and the
        // parse succeeds inside the budget.
        {
            std::string uri = "urn:" + std::string(1000, 'u');
            std::string doc_text = "<root xmlns=\"" + uri + "\">";
            for (int i = 0; i < 10000; ++i) doc_text += "<a/>";
            doc_text += "</root>";
            auto doc_ns = parse_xml(doc_text);
            CHECK(doc_ns && doc_ns->children.size() == 10000u);
            CHECK(doc_ns->children[0].tag.same_copy(
                doc_ns->children[1].tag));
            CHECK(doc_ns->children[0].ns.same_copy(
                doc_ns->children[9999].ns));
            // A namespace URI past 4 KiB is refused: it is
            // retained and copied per lookup before any
            // charge can stop it.
            std::string huge_uri =
                "urn:" + std::string(5000, 'u');
            CHECK(!parse_xml("<root xmlns=\"" + huge_uri +
                             "\"><a/></root>"));
        }
        // Expanded-name cache: a near-cap URI over many
        // children must not copy/hash the URI per child
        // (244 KiB in took 10.9 s before the cache).
        {
            std::string uri =
                "urn:" + std::string(4000, 'u');
            std::string doc_text =
                "<root xmlns=\"" + uri + "\">";
            for (int i = 0; i < 60000; ++i)
                doc_text += "<a/>";
            doc_text += "</root>";
            auto doc_ns = parse_xml(doc_text);
            CHECK(doc_ns &&
                  doc_ns->children.size() == 60000u);
            CHECK(doc_ns->children[0].tag.same_copy(
                doc_ns->children[59999].tag));
        }
        // A long undeclared prefix deep in the tree walks
        // the namespace stack per element; that work is
        // charged, so the parse refuses instead of
        // amplifying CPU past the budget.
        {
            std::string prefix(1000, 'p');
            std::string doc_text = "<root>";
            for (int i = 0; i < 200; ++i) doc_text += "<d>";
            for (int i = 0; i < 2000; ++i)
                doc_text += "<" + prefix + ":a/>";
            for (int i = 0; i < 200; ++i) doc_text += "</d>";
            doc_text += "</root>";
            CHECK(!parse_xml(doc_text));
        }
        // Attribute flood is charged too.
        {
            std::string doc_text = "<root";
            for (int i = 0; i < 500000; ++i)
                doc_text += " a" + std::to_string(i) + "=\"x\"";
            doc_text += "/>";
            CHECK(!parse_xml(doc_text));
        }
    }
    // ---- F4M (pure parse) ----
    {
        ManifestDeps deps;
        auto fmts = parse_f4m_formats(must_parse(kF4mV1), "https://example.com/manifest.f4m",
                                      "vid1", deps);
        CHECK_EQ(fmts.size(), 2u);
        CHECK_EQ(fmts[0].get_string("format_id"), "800");
        // Python joins baseURL + '/' + url even when baseURL ends with '/'.
        CHECK_EQ(fmts[0].get_string("url"), "https://cdn.example.com/vod//low.mp4");
        CHECK_EQ(fmts[0].get_number("tbr"), 800.0);
        CHECK_EQ(fmts[0].get_number("width"), 640.0);
        CHECK_EQ(fmts[0].get_number("height"), 360.0);
        CHECK(fmts[0].find("ext")->is_null());
        CHECK_EQ(fmts[1].get_string("url"), "https://other.example.com/high.mp4");
        CHECK_EQ(fmts[1].get_string("format_id"), "2500");

        auto v2 = parse_f4m_formats(must_parse(kF4mV2), "https://example.com/manifest.f4m",
                                    "vid1", deps);
        CHECK_EQ(v2.size(), 1u);
        CHECK_EQ(v2[0].get_string("ext"), "flv");
        CHECK_EQ(v2[0].get_string("url"), "https://example.com/manifest.f4m");
        CHECK_EQ(v2[0].get_number("tbr"), 1200.0);

        CHECK(parse_f4m_formats(must_parse(kF4mPv), "https://example.com/manifest.f4m",
                                "vid1", deps)
                  .empty());
        auto drm = parse_f4m_formats(must_parse(kF4mDrm), "https://example.com/manifest.f4m",
                                     "vid1", deps);
        CHECK_EQ(drm.size(), 1u);
        CHECK_EQ(drm[0].get_string("format_id"), "1500");
    }
    // ---- F4M (fetch wrapper) ----
    {
        auto deps = deps_for({{"https://example.com/manifest.f4m", kF4mV1}});
        auto fmts = extract_f4m_formats(deps.fetch, "https://example.com/manifest.f4m",
                                        "vid1", deps);
        CHECK_EQ(fmts.size(), 2u);
        ManifestOpts nf;
        nf.fatal = false;
        CHECK(extract_f4m_formats(deps.fetch, "https://example.com/nope.f4m", "vid1", deps, nf)
                  .empty());
        CHECK_THROWS(extract_f4m_formats(deps.fetch, "https://example.com/nope.f4m", "vid1",
                                         deps, ManifestOpts{}));
        // Malformed XML: non-fatal -> empty, fatal -> throw.
        auto bad = deps_for({{"https://example.com/bad.f4m", "<manifest><oops"}});
        CHECK(extract_f4m_formats(bad.fetch, "https://example.com/bad.f4m", "vid1", bad, nf)
                  .empty());
        CHECK_THROWS(extract_f4m_formats(bad.fetch, "https://example.com/bad.f4m", "vid1",
                                         bad, ManifestOpts{}));
    }
    // ---- F4M parity details (oracle: _parse_f4m_formats) ----
    {
        ManifestDeps deps;
        const std::string ns1 = "xmlns=\"http://ns.adobe.com/f4m/1.0\"";
        // join_nonempty(f4m_id, tbr or i) drops falsy parts:
        // no bitrate at index 0 -> '', bitrate 0 at index 1 -> '1'.
        auto fmts = parse_f4m_formats(
            must_parse("<manifest " + ns1 + "><media url=\"a.mp4\"/>"
                       "<media bitrate=\"0\" url=\"b.mp4\"/>"
                       "<media bitrate=\"8_00\" url=\"c.mp4\"/></manifest>"),
            "https://example.com/dir/manifest.f4m", "vid1", deps);
        CHECK_EQ(fmts.size(), 3u);
        CHECK_EQ(fmts[0].get_string("format_id"), "");
        CHECK_EQ(fmts[1].get_string("format_id"), "1");
        CHECK_EQ(fmts[1].get_number("tbr"), 0.0);
        // int('8_00') == 800 in Python.
        CHECK_EQ(fmts[2].get_string("format_id"), "800");
        CHECK_EQ(fmts[2].get_number("tbr"), 800.0);
        ManifestOpts hds;
        hds.f4m_id = "hds";
        auto one = parse_f4m_formats(
            must_parse("<manifest " + ns1 + "><media url=\"a.mp4\"/></manifest>"),
            "https://example.com/dir/manifest.f4m", "vid1", deps, hds);
        CHECK_EQ(one[0].get_string("format_id"), "hds");
        // manifest_url is reassigned per entry: later relative
        // entries resolve against the previous entry's directory.
        auto chain = parse_f4m_formats(
            must_parse("<manifest " + ns1 + ">"
                       "<media bitrate=\"1\" url=\"sub/a.mp4\"/>"
                       "<media bitrate=\"2\" url=\"b.mp4\"/>"
                       "<media bitrate=\"3\" url=\"https://other.example.com/x/y.mp4\"/>"
                       "<media bitrate=\"4\" url=\"c.mp4\"/></manifest>"),
            "https://example.com/dir/manifest.f4m", "vid1", deps);
        CHECK_EQ(chain.size(), 4u);
        CHECK_EQ(chain[0].get_string("url"), "https://example.com/dir/sub/a.mp4");
        CHECK_EQ(chain[1].get_string("url"), "https://example.com/dir/sub/b.mp4");
        CHECK_EQ(chain[3].get_string("url"), "https://other.example.com/x/c.mp4");
        // An empty 1.0 baseURL/mimeType shadows the 2.0 element
        // (xpath_text first-element-wins, empty text -> None).
        auto shadow = parse_f4m_formats(
            must_parse("<manifest " + ns1 +
                       " xmlns:f2=\"http://ns.adobe.com/f4m/2.0\">"
                       "<baseURL/><f2:baseURL>https://cdn2.example.com/v</f2:baseURL>"
                       "<mimeType/><f2:mimeType>audio/mp4</f2:mimeType>"
                       "<media bitrate=\"1\" url=\"a.mp4\"/></manifest>"),
            "https://example.com/dir/manifest.f4m", "vid1", deps);
        CHECK_EQ(shadow.size(), 1u);
        CHECK_EQ(shadow[0].get_string("url"), "https://example.com/dir/a.mp4");
        CHECK(shadow[0].find("vcodec")->is_null());
        // Sub-manifest recursion propagates fatal and drops
        // m3u8_id; a single child keeps its format_id when the
        // parent bitrate is 0 (falsy), inheriting tbr/width.
        const std::string child =
            "<manifest " + ns1 + "><bootstrapInfo>AAAA</bootstrapInfo>"
            "<media url=\"v\"/></manifest>";
        auto sub_deps = deps_for(
            {{"https://example.com/dir/child.f4m", child}});
        ManifestOpts popts;
        popts.f4m_id = "hds";
        popts.m3u8_id = "hls";
        auto merged = parse_f4m_formats(
            must_parse("<manifest " + ns1 +
                       "><media bitrate=\"0\" width=\"640\" url=\"child.f4m\"/></manifest>"),
            "https://example.com/dir/manifest.f4m", "vid1", sub_deps, popts);
        CHECK_EQ(merged.size(), 1u);
        CHECK_EQ(merged[0].get_string("format_id"), "hds");
        CHECK_EQ(merged[0].get_number("tbr"), 0.0);
        CHECK_EQ(merged[0].get_number("width"), 640.0);
        // Fatal parent + missing child manifest -> throw;
        // non-fatal parent -> empty.
        ManifestDeps empty_deps = deps_for({});
        CHECK_THROWS(parse_f4m_formats(
            must_parse("<manifest " + ns1 +
                       "><media bitrate=\"1\" url=\"gone.f4m\"/></manifest>"),
            "https://example.com/dir/manifest.f4m", "vid1", empty_deps));
        ManifestOpts nf;
        nf.fatal = false;
        CHECK(parse_f4m_formats(
                  must_parse("<manifest " + ns1 +
                             "><media bitrate=\"1\" url=\"gone.f4m\"/></manifest>"),
                  "https://example.com/dir/manifest.f4m", "vid1", empty_deps, nf)
                  .empty());
    }
    // ---- MPD: SegmentTemplate ----
    {
        ManifestDeps deps;
        ManifestOpts opts;
        opts.mpd_id = "dash";
        auto [fmts, subs] = parse_mpd_formats_and_subtitles(
            must_parse(kMpdTemplate), "dash", "", "https://example.com/manifest.mpd", deps,
            opts);
        CHECK_EQ(fmts.size(), 3u);
        const Value* v720 = find_format(fmts, "dash-v720");
        CHECK(v720 != nullptr);
        if (v720) {
            CHECK_EQ(v720->get_number("tbr"), 2500.0);
            CHECK_EQ(v720->get_number("width"), 1280.0);
            CHECK_EQ(v720->get_number("aspect_ratio"), 1.78);
            CHECK_EQ(v720->get_number("fps"), 30.0);
            CHECK_EQ(v720->get_string("vcodec"), "avc1.64001f");
            CHECK_EQ(v720->get_string("ext"), "mp4");
            CHECK_EQ(v720->get_string("container"), "mp4_dash");
            CHECK_EQ(v720->get_string("protocol"), "http_dash_segments");
            const Value* frags = v720->find("fragments");
            CHECK(frags != nullptr && frags->as_array().size() == 11u);
            if (frags && frags->as_array().size() == 11u) {
                CHECK_EQ(frags->as_array()[0].get_string("path"), "init-2500000.m4s");
                CHECK_EQ(frags->as_array()[1].get_string("path"), "seg-1.m4s");
                CHECK_EQ(frags->as_array()[1].get_number("duration"), 6.0);
                CHECK_EQ(frags->as_array()[10].get_string("path"), "seg-10.m4s");
            }
            CHECK(v720->find("is_dash_periods") != nullptr);
            CHECK_EQ(v720->get_number("manifest_stream_number"), 0.0);
        }
        const Value* a128 = find_format(fmts, "dash-a128");
        CHECK(a128 != nullptr);
        if (a128) {
            CHECK_EQ(a128->get_string("ext"), "m4a");
            CHECK_EQ(a128->get_string("container"), "m4a_dash");
            CHECK_EQ(a128->get_string("language"), "en");
            CHECK_EQ(a128->get_number("asr"), 48000.0);
            CHECK_EQ(a128->get_string("acodec"), "mp4a.40.2");
            CHECK_EQ(a128->get_string("vcodec"), "none");
        }
        const Value* en = subs.find("en");
        CHECK(en != nullptr && en->as_array().size() == 1u);
        if (en && !en->as_array().empty()) {
            CHECK_EQ(en->as_array()[0].get_string("url"),
                     "https://cdn.example.com/subs/en.vtt");
            CHECK_EQ(en->as_array()[0].get_string("ext"), "vtt");
        }
    }
    // ---- MPD: attribute-heavy Representation + $Number%05d$ ----
    {
        // >16 attributes exercises attr_ptr's map fallback;
        // the width spec exercises template spec parsing.
        std::string mpd =
            "<MPD xmlns=\"urn:mpeg:dash:schema:mpd:2011\" "
            "mediaPresentationDuration=\"PT12S\" type=\"static\"><Period>"
            "<AdaptationSet mimeType=\"video/mp4\" contentType=\"video\">"
            "<SegmentTemplate timescale=\"1\" duration=\"6\" "
            "media=\"seg-$Number%05d$.m4s\" initialization=\"init.m4s\"/>"
            "<Representation id=\"v1\" bandwidth=\"1000000\" width=\"640\" "
            "height=\"360\" codecs=\"avc1.4d401e\" frameRate=\"30\"";
        for (int i = 0; i < 14; ++i)
            mpd += " data-x" + std::to_string(i) + "=\"y\"";
        mpd += "/></AdaptationSet></Period></MPD>";
        ManifestDeps deps;
        auto [fmts, subs] = parse_mpd_formats_and_subtitles(
            must_parse(mpd), std::nullopt, "",
            "https://example.com/manifest.mpd", deps);
        CHECK_EQ(fmts.size(), 1u);
        if (!fmts.empty()) {
            CHECK_EQ(fmts[0].get_string("format_id"), "v1");
            CHECK_EQ(fmts[0].get_number("width"), 640.0);
            const Value* frags = fmts[0].find("fragments");
            CHECK(frags != nullptr && frags->as_array().size() == 3u);
            if (frags && frags->as_array().size() == 3u)
                CHECK_EQ(frags->as_array()[1].get_string("path"),
                         "seg-00001.m4s");
        }
    }
    // ---- MPD: SegmentTimeline ($Time$) ----
    {
        ManifestDeps deps;
        auto [fmts, subs] = parse_mpd_formats_and_subtitles(
            must_parse(kMpdTimeline), std::nullopt, "",
            "https://example.com/manifest.mpd", deps);
        CHECK_EQ(fmts.size(), 1u);
        CHECK_EQ(fmts[0].get_string("format_id"), "v1");
        const Value* frags = fmts[0].find("fragments");
        CHECK(frags != nullptr && frags->as_array().size() == 4u);
        if (frags && frags->as_array().size() == 4u) {
            CHECK_EQ(frags->as_array()[0].get_string("path"), "v-init.m4s");
            CHECK_EQ(frags->as_array()[1].get_string("path"), "v-0.m4s");
            CHECK_EQ(frags->as_array()[1].get_number("duration"), 10.0);
            CHECK_EQ(frags->as_array()[2].get_string("path"), "v-10000.m4s");
            CHECK_EQ(frags->as_array()[3].get_string("path"), "v-20000.m4s");
            CHECK_EQ(frags->as_array()[3].get_number("duration"), 5.0);
        }
        CHECK(subs.as_object().empty());
    }
    // ---- MPD: single file + SegmentList + dynamic ----
    {
        ManifestDeps deps;
        auto [fmts, subs] = parse_mpd_formats_and_subtitles(
            must_parse(kMpdSingle), std::nullopt, "",
            "https://example.com/manifest.mpd", deps);
        CHECK_EQ(fmts.size(), 1u);
        CHECK_EQ(fmts[0].get_string("url"), "https://cdn.example.com/full.mp4");
        CHECK(fmts[0].find("fragments") == nullptr);
        CHECK_EQ(fmts[0].get_number("manifest_stream_number"), 0.0);

        auto [lfmts, lsubs] = parse_mpd_formats_and_subtitles(
            must_parse(kMpdList), std::nullopt, "", "https://example.com/manifest.mpd",
            deps);
        CHECK_EQ(lfmts.size(), 1u);
        CHECK_EQ(lfmts[0].get_string("fragment_base_url"),
                 "https://cdn.example.com/dash/");
        const Value* frags = lfmts[0].find("fragments");
        CHECK(frags != nullptr && frags->as_array().size() == 4u);
        if (frags && frags->as_array().size() == 4u) {
            CHECK_EQ(frags->as_array()[0].get_string("path"), "init.mp4");
            CHECK_EQ(frags->as_array()[1].get_string("path"), "seg1.m4s");
            CHECK_EQ(frags->as_array()[1].get_number("duration"), 4.0);
            CHECK_EQ(frags->as_array()[3].get_string("path"), "seg3.m4s");
        }

        auto [dfmts, dsubs] = parse_mpd_formats_and_subtitles(
            must_parse(kMpdDynamic), std::nullopt, "",
            "https://example.com/manifest.mpd", deps);
        CHECK_EQ(dfmts.size(), 1u);  // dynamic_mpd defaults to true
        ManifestDeps no_dyn;
        no_dyn.dynamic_mpd = false;
        auto periods = parse_mpd_periods(must_parse(kMpdDynamic), std::nullopt, "",
                                         "https://example.com/manifest.mpd", no_dyn);
        CHECK(periods.empty());
    }
    // ---- MPD: fetch wrapper + VOD duration ----
    {
        auto deps = deps_for({{"https://example.com/manifest.mpd", kMpdTemplate},
                              {"https://example.com/dyn.mpd", kMpdDynamic}});
        ManifestOpts opts;
        opts.mpd_id = "dash";
        auto fmts = extract_mpd_formats(deps.fetch, "https://example.com/manifest.mpd",
                                        "vid1", deps, opts);
        CHECK_EQ(fmts.size(), 3u);
        // fragment_base_url comes from base_url(manifest URL) here.
        CHECK_EQ(fmts[0].get_string("fragment_base_url"), "https://example.com/");
        auto dur = extract_mpd_vod_duration(deps.fetch, "https://example.com/manifest.mpd",
                                            "vid1", deps);
        CHECK(dur && *dur == 60);
        auto nodur = extract_mpd_vod_duration(deps.fetch, "https://example.com/nope.mpd",
                                              "vid1", deps);
        CHECK(!nodur);
    }
    // ---- MPD: oracle parity edges (upstream _parse_mpd_periods) ----
    {
        // Each fixture below was diffed against the pinned
        // yt-dlp _parse_mpd_periods/_merge_mpd_periods output.
        auto mpd1 = [](const std::string& inner,
                       const std::string& mpd_attrs =
                           "mediaPresentationDuration=\"PT60S\" type=\"static\"") {
            return "<MPD xmlns=\"urn:mpeg:dash:schema:mpd:2011\" " + mpd_attrs +
                   "><Period>" + inner + "</Period></MPD>";
        };
        auto frag_path = [](const Value& f, size_t i) {
            const Value* fr = f.find("fragments");
            if (!fr || i >= fr->as_array().size()) return std::string("<none>");
            const Value& e = fr->as_array()[i];
            return e.find("path") ? e.get_string("path") : e.get_string("url");
        };
        auto frag_count = [](const Value& f) {
            const Value* fr = f.find("fragments");
            return fr ? fr->as_array().size() : size_t(0);
        };
        ManifestDeps deps;

        // Period duration="PT0S" falls back to the MPD duration
        // (Python: parse_duration(...) or mpd_duration).
        {
            auto doc = must_parse(
                "<MPD xmlns=\"urn:mpeg:dash:schema:mpd:2011\" "
                "mediaPresentationDuration=\"PT60S\" type=\"static\">"
                "<Period duration=\"PT0S\"><AdaptationSet mimeType=\"video/mp4\">"
                "<SegmentTemplate duration=\"6\" media=\"seg-$Number$.m4s\" "
                "initialization=\"init.m4s\"/>"
                "<Representation id=\"v1\" bandwidth=\"1000000\" codecs=\"avc1.4d401e\"/>"
                "</AdaptationSet></Period></MPD>");
            auto [fmts, subs] = parse_mpd_formats_and_subtitles(
                doc, std::nullopt, "", "https://example.com/manifest.mpd", deps);
            CHECK_EQ(fmts.size(), 1u);
            CHECK_EQ(frag_count(fmts[0]), 11u);  // init + 60/6
        }
        // PT0S with no MPD duration: the period duration is
        // learned from the first representation's fragments and
        // drives the second representation's $Number$ count.
        {
            auto doc = must_parse(
                "<MPD xmlns=\"urn:mpeg:dash:schema:mpd:2011\" type=\"static\">"
                "<Period duration=\"PT0S\">"
                "<AdaptationSet mimeType=\"video/mp4\">"
                "<SegmentTemplate timescale=\"1\" media=\"a-$Time$.m4s\">"
                "<SegmentTimeline><S t=\"0\" d=\"10\" r=\"2\"/></SegmentTimeline>"
                "</SegmentTemplate>"
                "<Representation id=\"v1\" bandwidth=\"1000000\" codecs=\"avc1.4d401e\"/>"
                "</AdaptationSet>"
                "<AdaptationSet mimeType=\"video/mp4\">"
                "<SegmentTemplate duration=\"10\" media=\"b-$Number$.m4s\"/>"
                "<Representation id=\"v2\" bandwidth=\"500000\" codecs=\"avc1.4d401e\"/>"
                "</AdaptationSet></Period></MPD>");
            auto [fmts, subs] = parse_mpd_formats_and_subtitles(
                doc, std::nullopt, "", "https://example.com/manifest.mpd", deps);
            CHECK_EQ(fmts.size(), 2u);
            CHECK_EQ(frag_count(fmts[1]), 3u);
            CHECK_EQ(frag_path(fmts[1], 2), "b-3.m4s");
        }
        // SegmentList duration="0": fragments carry no duration
        // key (Python: if segment_duration:).
        {
            auto doc = must_parse(mpd1(
                "<AdaptationSet mimeType=\"video/mp4\">"
                "<SegmentList timescale=\"1\" duration=\"0\">"
                "<Initialization sourceURL=\"init.m4s\"/>"
                "<SegmentURL media=\"a.m4s\"/><SegmentURL media=\"b.m4s\"/>"
                "</SegmentList>"
                "<Representation id=\"v1\" bandwidth=\"1000000\" codecs=\"avc1.4d401e\"/>"
                "</AdaptationSet>"));
            auto [fmts, subs] = parse_mpd_formats_and_subtitles(
                doc, std::nullopt, "", "https://example.com/manifest.mpd", deps);
            CHECK_EQ(frag_count(fmts[0]), 3u);
            const Value* fr = fmts[0].find("fragments");
            CHECK(fr && fr->as_array()[1].find("duration") == nullptr);
        }
        // Literal initialization template, no bandwidth: still
        // used as the first fragment.
        {
            auto doc = must_parse(mpd1(
                "<AdaptationSet mimeType=\"video/mp4\">"
                "<SegmentTemplate duration=\"6\" media=\"s-$Number$.m4s\" "
                "initialization=\"init-literal.m4s\"/>"
                "<Representation id=\"v1\" codecs=\"avc1.4d401e\"/>"
                "</AdaptationSet>"));
            auto [fmts, subs] = parse_mpd_formats_and_subtitles(
                doc, std::nullopt, "", "https://example.com/manifest.mpd", deps);
            CHECK_EQ(frag_count(fmts[0]), 11u);
            CHECK_EQ(frag_path(fmts[0], 0), "init-literal.m4s");
        }
        // application/x-rawcc classifies as text via its scodec.
        {
            auto doc = must_parse(mpd1(
                "<AdaptationSet mimeType=\"application/x-rawcc\">"
                "<Representation id=\"r\" bandwidth=\"1000\" codecs=\"c608\">"
                "<BaseURL>https://cdn.example.com/x</BaseURL></Representation>"
                "</AdaptationSet>"));
            auto [fmts, subs] = parse_mpd_formats_and_subtitles(
                doc, std::nullopt, "", "https://example.com/manifest.mpd", deps);
            CHECK(fmts.empty());
            const Value* und = subs.find("und");
            CHECK(und && und->as_array().size() == 1u);
            if (und && und->as_array().size() == 1u)
                CHECK_EQ(und->as_array()[0].get_string("url"),
                         "https://cdn.example.com/x");
        }
        // Empty mpd_id does not prefix format_id (Python: if mpd_id:).
        {
            auto [fmts, subs] = parse_mpd_formats_and_subtitles(
                must_parse(kMpdSingle), std::optional<std::string>(""), "",
                "https://example.com/manifest.mpd", deps);
            CHECK_EQ(fmts[0].get_string("format_id"), "v1");
        }
        // $RepresentationID$ with no representation id stays literal.
        {
            auto doc = must_parse(mpd1(
                "<AdaptationSet mimeType=\"video/mp4\">"
                "<SegmentTemplate duration=\"30\" "
                "media=\"$RepresentationID$/s-$Number$.m4s\"/>"
                "<Representation bandwidth=\"1000\" codecs=\"avc1.4d401e\"/>"
                "</AdaptationSet>"));
            auto [fmts, subs] = parse_mpd_formats_and_subtitles(
                doc, std::nullopt, "", "https://example.com/manifest.mpd", deps);
            CHECK_EQ(frag_path(fmts[0], 0), "$RepresentationID$/s-1.m4s");
        }
        // Python % formatting in $...%<spec>$ templates, and
        // '$$' collapsing non-overlapping ('$$$' -> '$$').
        {
            struct Case { const char* media; const char* first; };
            const Case cases[] = {
                {"s-$Number%-5d$.m4s", "s-1    .m4s"},
                {"s-$Number%+d$.m4s", "s-+1.m4s"},
                {"s-$Number% d$.m4s", "s- 1.m4s"},
                {"s-$Number%.5d$.m4s", "s-00001.m4s"},
                {"s-$Number%05s$.m4s", "s-    1.m4s"},
                {"s-$$$-$Number$.m4s", "s-$$-1.m4s"},
                {"s-$$$$-$Number$.m4s", "s-$$-1.m4s"},
            };
            for (const Case& c : cases) {
                auto doc = must_parse(mpd1(
                    "<AdaptationSet mimeType=\"video/mp4\">"
                    "<SegmentTemplate duration=\"30\" media=\"" +
                    std::string(c.media) +
                    "\"/>"
                    "<Representation id=\"v1\" bandwidth=\"1000000\" "
                    "codecs=\"avc1.4d401e\"/></AdaptationSet>"));
                auto [fmts, subs] = parse_mpd_formats_and_subtitles(
                    doc, std::nullopt, "", "https://example.com/manifest.mpd",
                    deps);
                CHECK_EQ(frag_path(fmts[0], 0), std::string(c.first));
            }
            // Hex/octal conversions with a start number > 9.
            auto doc = must_parse(mpd1(
                "<AdaptationSet mimeType=\"video/mp4\">"
                "<SegmentTemplate startNumber=\"250\" duration=\"30\" "
                "media=\"s-$Number%#08x$.m4s\"/>"
                "<Representation id=\"v1\" bandwidth=\"1000000\" "
                "codecs=\"avc1.4d401e\"/></AdaptationSet>"));
            auto [fmts, subs] = parse_mpd_formats_and_subtitles(
                doc, std::nullopt, "", "https://example.com/manifest.mpd", deps);
            CHECK_EQ(frag_path(fmts[0], 0), "s-0x0000fa.m4s");
        }
    }
    // ---- SMIL ----
    {
        auto deps = deps_for({{"https://example.com/video.smil", kSmilBasic},
                              {"https://cdn.example.com/smil/movie.m3u8", kM3u8Media},
                              {"https://cdn.example.com/smil/movie.mp4", "fake mp4"},
                              {"https://cdn.example.com/smil/audio.mp3", "fake mp3"}});
        Value info = extract_smil_info(deps.fetch, "https://example.com/video.smil", "vid1",
                                       deps);
        CHECK_EQ(info.get_string("id"), "video");
        CHECK_EQ(info.get_string("title"), "Test Video");
        CHECK_EQ(info.get_string("description"), "A test description");
        CHECK_EQ(info.get_string("upload_date"), "20240305");
        const Value* fmts = info.find("formats");
        CHECK(fmts != nullptr && fmts->as_array().size() == 4u);
        if (fmts && fmts->as_array().size() == 4u) {
            // The rtmp entry has no streamer/proto, so Python drops it too.
            CHECK_EQ(fmts->as_array()[0].get_string("format_id"), "http-800");
            CHECK_EQ(fmts->as_array()[0].get_string("url"),
                     "https://cdn.example.com/smil/movie.mp4");
            CHECK_EQ(fmts->as_array()[0].get_number("tbr"), 800.0);
            CHECK_EQ(fmts->as_array()[1].get_string("format_id"), "hls-2000");
            CHECK_EQ(fmts->as_array()[1].get_string("url"),
                     "https://cdn.example.com/smil/movie.m3u8");
            CHECK_EQ(fmts->as_array()[2].get_string("format_id"), "http-128");
            CHECK_EQ(fmts->as_array()[3].get_string("format_id"), "imagestream-1");
            CHECK_EQ(fmts->as_array()[3].get_string("url"), "thumb.jpg");
            CHECK_EQ(fmts->as_array()[3].get_string("ext"), "jpg");
        }
        const Value* subs = info.find("subtitles");
        const Value* en = subs ? subs->find("en") : nullptr;
        CHECK(en != nullptr && en->as_array().size() == 1u);
        if (en && !en->as_array().empty()) {
            CHECK_EQ(en->as_array()[0].get_string("url"), "subs-en.vtt");
            CHECK_EQ(en->as_array()[0].get_string("ext"), "vtt");
        }
        // Direct subtitle parse (same fixture, no fetch).
        Value ssubs = parse_smil_subtitles(must_parse(kSmilBasic));
        const Value* sen = ssubs.find("en");
        CHECK(sen != nullptr && sen->as_array().size() == 1u);
    }
    // ---- ISM ----
    {
        ManifestDeps deps;
        auto [fmts, subs] = parse_ism_formats_and_subtitles(
            must_parse(kIsmBasic), "https://example.com/manifest.ism/Manifest", "mss",
            nullptr);
        CHECK_EQ(fmts.size(), 3u);
        const Value* v1500 = find_format(fmts, "mss-video-1500");
        CHECK(v1500 != nullptr);
        if (v1500) {
            CHECK_EQ(v1500->get_string("ext"), "ismv");
            CHECK_EQ(v1500->get_number("tbr"), 1500.0);
            CHECK_EQ(v1500->get_string("vcodec"), "H264");
            const Value* frags = v1500->find("fragments");
            CHECK(frags != nullptr && frags->as_array().size() == 2u);
            if (frags && frags->as_array().size() == 2u) {
                CHECK_EQ(frags->as_array()[0].get_string("url"),
                         "https://example.com/manifest.ism/QualityLevels(1500000)/Fragments(video=0)");
                CHECK_EQ(frags->as_array()[0].get_number("duration"), 2.0);
                CHECK_EQ(frags->as_array()[1].get_string("url"),
                         "https://example.com/manifest.ism/QualityLevels(1500000)/Fragments(video=20000000)");
            }
            const Value* dp = v1500->find("_download_params");
            CHECK(dp != nullptr && dp->get_number("duration") == 600000000.0);
        }
        const Value* a128 = find_format(fmts, "mss-audio-128");
        CHECK(a128 != nullptr);
        if (a128) {
            CHECK_EQ(a128->get_string("language"), "eng");
            CHECK_EQ(a128->get_number("asr"), 48000.0);
            CHECK_EQ(a128->get_string("acodec"), "AACL");
            CHECK_EQ(a128->get_number("audio_channels"), 2.0);
        }
        const Value* eng = subs.find("eng");
        CHECK(eng != nullptr && eng->as_array().size() == 1u);
        if (eng && !eng->as_array().empty()) {
            CHECK_EQ(eng->as_array()[0].get_string("ext"), "ismt");
            const Value* frags = eng->as_array()[0].find("fragments");
            CHECK(frags != nullptr && frags->as_array().size() == 1u);
            if (frags && frags->as_array().size() == 1u)
                CHECK_EQ(frags->as_array()[0].get_number("duration"), 60.0);
        }
        // Live ISM -> empty.
        XmlNode live = must_parse(
            "<SmoothStreamingMedia Duration=\"100\" IsLive=\"TRUE\"></SmoothStreamingMedia>");
        auto [lf, ls] = parse_ism_formats_and_subtitles(
            live, "https://example.com/live.ism/Manifest", "mss", nullptr);
        CHECK(lf.empty());
        CHECK(ls.as_object().empty());
        // ISM parity edges (upstream _parse_ism_formats_and_subtitles):
        // empty FourCC falls back to AudioTag, an over-long FourCC
        // does not, {bitrate} inserts the raw Bitrate attribute,
        // c t="0" keeps the previous fragment time, an empty Url
        // pattern resolves to the manifest URL, and tbr is floor
        // division (Python //), and a 65-char Language still maps
        // through short2long on its first 2 chars.
        {
            XmlNode edge = must_parse(R"XML(<SmoothStreamingMedia Duration="600000000" TimeScale="10000000">
  <StreamIndex Type="audio" Url="QualityLevels({bitrate})/Fragments(audio={start time})" Name="audio" Language="enxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx">
    <QualityLevel Bitrate="00128000" FourCC="" AudioTag="255" SamplingRate="48000"/>
    <QualityLevel Bitrate="64000" FourCC="XXXXXXXXXXXXXXXXX" AudioTag="255"/>
    <c t="20000000" d="20000000"/>
    <c t="0" d="20000000"/>
  </StreamIndex>
  <StreamIndex Type="video" Url="" Name="neg" Language="und">
    <QualityLevel Bitrate="-1500" FourCC="H264"/>
    <c t="0" d="20000000"/>
  </StreamIndex>
</SmoothStreamingMedia>)XML");
            auto [ef, es] = parse_ism_formats_and_subtitles(
                edge, "https://example.com/manifest.ism/Manifest", "mss",
                nullptr);
            CHECK_EQ(ef.size(), 2u);
            CHECK(es.as_object().empty());
            const Value* ea = find_format(ef, "mss-audio-128");
            CHECK(ea != nullptr);
            if (ea) {
                CHECK_EQ(ea->get_string("acodec"), "AACL");
                CHECK_EQ(ea->get_string("language"), "eng");
                const Value* frags = ea->find("fragments");
                CHECK(frags != nullptr && frags->as_array().size() == 2u);
                if (frags && frags->as_array().size() == 2u) {
                    CHECK_EQ(frags->as_array()[0].get_string("url"),
                             "https://example.com/manifest.ism/QualityLevels(00128000)/Fragments(audio=20000000)");
                    CHECK_EQ(frags->as_array()[1].get_string("url"),
                             "https://example.com/manifest.ism/QualityLevels(00128000)/Fragments(audio=40000000)");
                }
            }
            const Value* en = find_format(ef, "mss-neg--2");
            CHECK(en != nullptr);
            if (en) {
                CHECK_EQ(en->get_number("tbr"), -2.0);
                const Value* frags = en->find("fragments");
                CHECK(frags != nullptr && frags->as_array().size() == 1u);
                if (frags && frags->as_array().size() == 1u)
                    CHECK_EQ(frags->as_array()[0].get_string("url"),
                             "https://example.com/manifest.ism/Manifest");
            }
        }
    }
    // ---- Akamai ----
    {
        auto deps = deps_for(
            {{"https://example.com/z/vid,500,800,1200,.csmil/manifest.f4m?hdcore=3.7.0",
              kF4mV1},
             {"https://example.com/i/vid,500,800,1200,.csmil/master.m3u8", kM3u8Media}});
        auto [fmts, subs] = extract_akamai_formats_and_subtitles(
            deps.fetch, "https://example.com/i/vid,500,800,1200,.csmil/master.m3u8",
            "vid1", deps);
        // 2 f4m formats (rewritten /z/ URL proves the rewrite) + 1 m3u8.
        CHECK_EQ(fmts.size(), 3u);
        if (fmts.size() == 3u) {
            CHECK_EQ(fmts[0].get_string("extra_param_to_segment_url"), "hdcore=3.7.0");
            CHECK_EQ(fmts[0].get_string("format_id"), "hds-800");
            CHECK_EQ(fmts[2].get_string("url"),
                     "https://example.com/i/vid,500,800,1200,.csmil/master.m3u8");
        }
        CHECK(subs.as_object().empty());
    }
    // ---- Wowza ----
    {
        auto deps = deps_for(
            {{"http://example.com/vod/mp4:movie/playlist.m3u8", kM3u8Media},
             {"http://example.com/vod/mp4:movie/manifest.f4m", kF4mV1},
             {"http://example.com/vod/mp4:movie/manifest.mpd", kMpdSingle},
             {"https://example.com/vod/smil:movie.smil/playlist.m3u8", kM3u8Media},
             {"https://example.com/vod/smil:movie.smil/manifest.f4m", kF4mV1},
             {"https://example.com/vod/smil:movie.smil/manifest.mpd", kMpdSingle},
             {"https://example.com/vod/smil:movie.smil/jwplayer.smil", kSmilBasic},
             {"https://cdn.example.com/smil/movie.m3u8", kM3u8Media},
             {"https://cdn.example.com/smil/movie.mp4", "fake mp4"},
             {"https://cdn.example.com/smil/audio.mp3", "fake mp3"}});
        auto fmts = extract_wowza_formats(deps.fetch, "rtmp://example.com/vod/mp4:movie",
                                          "vid1", deps);
        CHECK_EQ(fmts.size(), 5u);  // m3u8 1 + f4m 2 + mpd 1 + rtmp 1
        if (fmts.size() == 5u) {
            CHECK_EQ(fmts[0].get_string("url"),
                     "http://example.com/vod/mp4:movie/playlist.m3u8");
            CHECK_EQ(fmts[4].get_string("format_id"), "rtmp");
            CHECK_EQ(fmts[4].get_string("url"), "rtmp://example.com/vod/mp4:movie");
        }
        auto smil_fmts = extract_wowza_formats(
            deps.fetch, "https://example.com/vod/smil:movie.smil/playlist.m3u8", "vid1",
            deps);
        CHECK_EQ(smil_fmts.size(), 8u);  // m3u8 1 + f4m 2 + mpd 1 + smil 4
        bool has_rtmp = false;
        for (const auto& f : smil_fmts)
            if (f.get_string("protocol") == "rtmp") has_rtmp = true;
        CHECK(!has_rtmp);
        auto skipped = extract_wowza_formats(deps.fetch, "rtmp://example.com/vod/mp4:movie",
                                             "vid1", deps, "m3u8_native",
                                             {"dash", "f4m"});
        CHECK_EQ(skipped.size(), 2u);  // m3u8 1 + rtmp 1
    }
    // ---- HTML5 media entries ----
    {
        auto deps = deps_for({{"https://cdn.example.com/master.m3u8", kM3u8Media}});
        auto entries = parse_html5_media_entries("https://example.com/page", kHtml5Basic,
                                                 "vid1", deps);
        CHECK_EQ(entries.size(), 2u);
        if (entries.size() == 2u) {
            const Value* fmts = entries[0].find("formats");
            CHECK(fmts != nullptr && fmts->as_array().size() == 2u);
            if (fmts && fmts->as_array().size() == 2u) {
                CHECK_EQ(fmts->as_array()[0].get_string("format_id"), "720p");
                CHECK_EQ(fmts->as_array()[0].get_number("height"), 720.0);
                CHECK_EQ(fmts->as_array()[0].get_string("url"),
                         "https://cdn.example.com/v-720.mp4");
                CHECK_EQ(fmts->as_array()[1].get_string("format_id"), "360p");
                CHECK_EQ(fmts->as_array()[1].get_number("height"), 360.0);
                const Value* hh = fmts->as_array()[0].find("http_headers");
                CHECK(hh != nullptr &&
                      hh->get_string("Referer") == "https://example.com/page");
            }
            const Value* subs = entries[0].find("subtitles");
            const Value* en = subs ? subs->find("en") : nullptr;
            CHECK(en != nullptr && en->as_array().size() == 1u);
            CHECK_EQ(entries[0].get_string("thumbnail"),
                     "https://example.com/poster.jpg");
            const Value* afmts = entries[1].find("formats");
            CHECK(afmts != nullptr && afmts->as_array().size() == 1u);
            if (afmts && afmts->as_array().size() == 1u) {
                CHECK_EQ(afmts->as_array()[0].get_string("ext"), "mp3");
                CHECK_EQ(afmts->as_array()[0].get_string("vcodec"), "none");
            }
            CHECK(entries[1].find("thumbnail")->is_null());
        }
        auto m3u8_entries = parse_html5_media_entries(
            "https://example.com/page",
            "<html><body><video src=\"https://cdn.example.com/master.m3u8\"></video></body></html>",
            "vid1", deps);
        CHECK_EQ(m3u8_entries.size(), 1u);
        if (m3u8_entries.size() == 1u) {
            const Value* fmts = m3u8_entries[0].find("formats");
            CHECK(fmts != nullptr && fmts->as_array().size() == 1u);
            if (fmts && fmts->as_array().size() == 1u)
                CHECK_EQ(fmts->as_array()[0].get_string("url"),
                         "https://cdn.example.com/master.m3u8");
        }
    }
    // ---- Hostile manifests: fragment amplification caps ----
    {
        auto mpd_with_timeline = [](const std::string& s_attrs,
                                    const std::string& media) {
            return must_parse(
                "<MPD xmlns=\"urn:mpeg:dash:schema:mpd:2011\" type=\"static\">"
                "<Period><AdaptationSet mimeType=\"video/mp4\">"
                "<SegmentTemplate timescale=\"1\" media=\"" + media +
                "\" initialization=\"init.m4s\"><SegmentTimeline><S " + s_attrs +
                "/></SegmentTimeline></SegmentTemplate>"
                "<Representation id=\"v1\" bandwidth=\"1000\"/>"
                "</AdaptationSet></Period></MPD>");
        };
        // r=100000000 in a ~400-byte MPD used to expand without bound.
        {
            ManifestDeps deps;
            int warnings = 0;
            deps.warn = [&](const std::string&) { ++warnings; };
            auto [fmts, subs] = parse_mpd_formats_and_subtitles(
                mpd_with_timeline("t=\"0\" d=\"6\" r=\"100000000\"", "seg-$Time$.m4s"),
                std::nullopt, "", "https://example.com/m.mpd", deps);
            CHECK_EQ(fmts.size(), 1u);
            const Value* frags = fmts[0].find("fragments");
            // Each fragment is charged its URL length plus 512
            // bytes of per-entry overhead, so the 64 MiB byte
            // budget binds around 127k fragments (plus the
            // initialization fragment, reserved first).
            CHECK(frags && frags->as_array().size() > 100000u &&
                  frags->as_array().size() <= 131072u);
            CHECK_EQ(warnings, 1);
        }
        // r=-1: upstream range(-1) == no repeats, exactly one segment.
        {
            ManifestDeps deps;
            auto [fmts, subs] = parse_mpd_formats_and_subtitles(
                mpd_with_timeline("t=\"0\" d=\"6\" r=\"-1\"", "seg-$Time$.m4s"),
                std::nullopt, "", "https://example.com/m.mpd", deps);
            const Value* frags = fmts[0].find("fragments");
            CHECK(frags && frags->as_array().size() == 2u);  // init + 1
        }
        // Absurd template width must not pad gigabytes per fragment.
        {
            ManifestDeps deps;
            auto [fmts, subs] = parse_mpd_formats_and_subtitles(
                mpd_with_timeline("t=\"0\" d=\"6\" r=\"0\"",
                                  "seg-$Number%999999999d$.m4s"),
                std::nullopt, "", "https://example.com/m.mpd", deps);
            const Value* frags = fmts[0].find("fragments");
            CHECK(frags && frags->as_array().size() == 2u);
            if (frags && frags->as_array().size() == 2u) {
                std::string path = frags->as_array()[1].get_string("path");
                CHECK(path.size() <= 64u);
                CHECK(path.find("1.m4s") != std::string::npos);
            }
        }
        // $Number$ total from a huge period / tiny segment duration.
        {
            ManifestDeps deps;
            int warnings = 0;
            deps.warn = [&](const std::string&) { ++warnings; };
            XmlNode doc = must_parse(
                "<MPD xmlns=\"urn:mpeg:dash:schema:mpd:2011\" "
                "mediaPresentationDuration=\"PT100000000S\" type=\"static\">"
                "<Period duration=\"PT100000000S\">"
                "<AdaptationSet mimeType=\"video/mp4\">"
                "<SegmentTemplate timescale=\"1000000\" duration=\"1\" "
                "media=\"seg-$Number$.m4s\" initialization=\"init.m4s\"/>"
                "<Representation id=\"v1\" bandwidth=\"1000\"/>"
                "</AdaptationSet></Period></MPD>");
            auto [fmts, subs] = parse_mpd_formats_and_subtitles(
                doc, std::nullopt, "", "https://example.com/m.mpd", deps);
            const Value* frags = fmts[0].find("fragments");
            CHECK(frags && frags->as_array().size() > 100000u &&
                  frags->as_array().size() <= 131072u);
            CHECK_EQ(warnings, 1);
        }
        // ISM repeat amplification + zero timescale (was SIGFPE).
        {
            int warnings = 0;
            XmlNode doc = must_parse(
                "<SmoothStreamingMedia Duration=\"600000000\" TimeScale=\"0\">"
                "<StreamIndex Type=\"video\" Url=\"QualityLevels({bitrate})/"
                "Fragments(video={start time})\" TimeScale=\"0\">"
                "<QualityLevel Bitrate=\"1500000\" FourCC=\"H264\"/>"
                "<c t=\"0\" d=\"20000000\" r=\"100000000\"/>"
                "</StreamIndex></SmoothStreamingMedia>");
            auto [fmts, subs] = parse_ism_formats_and_subtitles(
                doc, "https://example.com/m.ism/Manifest", "mss",
                [&](const std::string&) { ++warnings; });
            CHECK_EQ(fmts.size(), 1u);
            const Value* frags = fmts[0].find("fragments");
            CHECK(frags && frags->as_array().size() > 90000u &&
                  frags->as_array().size() <= 131072u);
            CHECK_EQ(warnings, 1);
        }
        // Short template, long expansion: $Number%32d$ x16 prepares
        // to a 192-char template expanding to a 512-char URL per
        // fragment. Charged expanded length + 512 overhead, the
        // 64 MiB budget binds at 65535 fragments (+ init), not 1M.
        {
            ManifestDeps deps;
            int warnings = 0;
            deps.warn = [&](const std::string&) { ++warnings; };
            std::string media;
            for (int i = 0; i < 16; ++i) media += "$Number%32d$";
            auto [fmts, subs] = parse_mpd_formats_and_subtitles(
                mpd_with_timeline("t=\"0\" d=\"6\" r=\"100000000\"", media),
                std::nullopt, "", "https://example.com/m.mpd", deps);
            CHECK_EQ(fmts.size(), 1u);
            const Value* frags = fmts[0].find("fragments");
            CHECK(frags && frags->as_array().size() == 65536u);
            if (frags && frags->as_array().size() == 65536u)
                CHECK_EQ(frags->as_array()[1].get_string("path").size(), 512u);
            CHECK_EQ(warnings, 1);
        }
        // ISM long expanded URL: charged by expanded length too.
        // d=0 keeps frag_time (and thus URL length) constant, so the
        // fragment count is exactly floor(64 MiB / charge).
        {
            int warnings = 0;
            std::string url = "QualityLevels({bitrate})/" +
                              std::string(300, 'x') + "{start_time}";
            XmlNode doc = must_parse(
                "<SmoothStreamingMedia Duration=\"0\" TimeScale=\"10000000\">"
                "<StreamIndex Type=\"video\" Url=\"" + url + "\">"
                "<QualityLevel Bitrate=\"1500000\" FourCC=\"H264\"/>"
                "<c t=\"0\" d=\"0\" r=\"100000000\"/>"
                "</StreamIndex></SmoothStreamingMedia>");
            auto [fmts, subs] = parse_ism_formats_and_subtitles(
                doc, "https://example.com/m.ism/Manifest", "mss",
                [&](const std::string&) { ++warnings; });
            CHECK_EQ(fmts.size(), 1u);
            const Value* frags = fmts[0].find("fragments");
            CHECK(frags && !frags->as_array().empty());
            if (frags && !frags->as_array().empty()) {
                size_t url_len = frags->as_array()[0].get_string("url").size();
                size_t charge = url_len + 512;
                CHECK(url_len > 256u);
                CHECK_EQ(frags->as_array().size(), (64u << 20) / charge);
            }
            CHECK_EQ(warnings, 1);
        }
        // Normal scale: 10000 short fragments pass untouched.
        {
            ManifestDeps deps;
            int warnings = 0;
            deps.warn = [&](const std::string&) { ++warnings; };
            auto [fmts, subs] = parse_mpd_formats_and_subtitles(
                mpd_with_timeline("t=\"0\" d=\"6\" r=\"9999\"", "seg-$Time$.m4s"),
                std::nullopt, "", "https://example.com/m.mpd", deps);
            CHECK_EQ(fmts.size(), 1u);
            const Value* frags = fmts[0].find("fragments");
            CHECK(frags && frags->as_array().size() == 10001u);
            CHECK_EQ(warnings, 0);
        }
        // $RepresentationID$ expansion happens before any fragment
        // charge: media repeating the token ~5500 times with a
        // 100 KB id (~200 KB manifest) used to expand to a 555 MB
        // template. It must now be rejected before expanding, fast,
        // leaving an empty fragment list (init still reserved).
        {
            ManifestDeps deps;
            int warnings = 0;
            deps.warn = [&](const std::string&) { ++warnings; };
            std::string media;
            for (int i = 0; i < 5555; ++i) media += "$RepresentationID$";
            media += "-$Time$.m4s";
            std::string rep_id(100000, 'x');
            XmlNode doc = must_parse(
                "<MPD xmlns=\"urn:mpeg:dash:schema:mpd:2011\" type=\"static\">"
                "<Period><AdaptationSet mimeType=\"video/mp4\">"
                "<SegmentTemplate timescale=\"1\" media=\"" + media +
                "\" initialization=\"init.m4s\"><SegmentTimeline>"
                "<S t=\"0\" d=\"6\" r=\"9\"/>"
                "</SegmentTimeline></SegmentTemplate>"
                "<Representation id=\"" + rep_id + "\" bandwidth=\"1000\"/>"
                "</AdaptationSet></Period></MPD>");
            auto t0 = std::chrono::steady_clock::now();
            auto [fmts, subs] = parse_mpd_formats_and_subtitles(
                doc, std::nullopt, "", "https://example.com/m.mpd", deps);
            double secs = std::chrono::duration<double>(
                              std::chrono::steady_clock::now() - t0)
                              .count();
            CHECK(secs < 5.0);
            CHECK_EQ(fmts.size(), 1u);
            const Value* frags = fmts[0].find("fragments");
            CHECK(frags && frags->as_array().size() == 1u);  // init only
            CHECK(warnings >= 1);
        }
        // Same expansion through the initialization template: the
        // init URL is dropped, media fragments still resolve.
        {
            ManifestDeps deps;
            int warnings = 0;
            deps.warn = [&](const std::string&) { ++warnings; };
            std::string init;
            for (int i = 0; i < 5555; ++i) init += "$RepresentationID$";
            std::string rep_id(100000, 'x');
            XmlNode doc = must_parse(
                "<MPD xmlns=\"urn:mpeg:dash:schema:mpd:2011\" type=\"static\">"
                "<Period><AdaptationSet mimeType=\"video/mp4\">"
                "<SegmentTemplate timescale=\"1\" media=\"seg-$Time$.m4s\" "
                "initialization=\"" + init +
                "\"><SegmentTimeline><S t=\"0\" d=\"6\" r=\"2\"/>"
                "</SegmentTimeline></SegmentTemplate>"
                "<Representation id=\"" + rep_id + "\" bandwidth=\"1000\"/>"
                "</AdaptationSet></Period></MPD>");
            auto t0 = std::chrono::steady_clock::now();
            auto [fmts, subs] = parse_mpd_formats_and_subtitles(
                doc, std::nullopt, "", "https://example.com/m.mpd", deps);
            double secs = std::chrono::duration<double>(
                              std::chrono::steady_clock::now() - t0)
                              .count();
            CHECK(secs < 5.0);
            CHECK_EQ(fmts.size(), 1u);
            const Value* frags = fmts[0].find("fragments");
            CHECK(frags && frags->as_array().size() == 3u);  // no init
            CHECK(warnings >= 1);
        }
        // Normal $RepresentationID$ use is unchanged.
        {
            ManifestDeps deps;
            int warnings = 0;
            deps.warn = [&](const std::string&) { ++warnings; };
            XmlNode doc = must_parse(
                "<MPD xmlns=\"urn:mpeg:dash:schema:mpd:2011\" type=\"static\">"
                "<Period><AdaptationSet mimeType=\"video/mp4\">"
                "<SegmentTemplate timescale=\"1\" "
                "media=\"$RepresentationID$/seg-$Time$.m4s\" "
                "initialization=\"$RepresentationID$/init.m4s\">"
                "<SegmentTimeline><S t=\"0\" d=\"6\" r=\"1\"/>"
                "</SegmentTimeline></SegmentTemplate>"
                "<Representation id=\"v720\" bandwidth=\"1000\"/>"
                "</AdaptationSet></Period></MPD>");
            auto [fmts, subs] = parse_mpd_formats_and_subtitles(
                doc, std::nullopt, "", "https://example.com/m.mpd", deps);
            CHECK_EQ(fmts.size(), 1u);
            const Value* frags = fmts[0].find("fragments");
            CHECK(frags && frags->as_array().size() == 3u);
            if (frags && frags->as_array().size() == 3u) {
                CHECK_EQ(frags->as_array()[0].get_string("path"),
                         "v720/init.m4s");
                CHECK_EQ(frags->as_array()[1].get_string("path"),
                         "v720/seg-0.m4s");
                CHECK_EQ(frags->as_array()[2].get_string("path"),
                         "v720/seg-6.m4s");
            }
            CHECK_EQ(warnings, 0);
        }
        // ISM pattern repeating {start_time} 10000 times: the
        // per-fragment substitution used to be quadratic in the
        // pattern length (~66 s estimated). One fragment now
        // resolves in well under a second, with the expanded URL
        // charged before building.
        {
            int warnings = 0;
            std::string url = "QualityLevels({bitrate})/Fragments(video=";
            for (int i = 0; i < 10000; ++i) url += "{start_time}";
            url += ")";
            XmlNode doc = must_parse(
                "<SmoothStreamingMedia Duration=\"0\" TimeScale=\"10000000\">"
                "<StreamIndex Type=\"video\" Url=\"" + url + "\">"
                "<QualityLevel Bitrate=\"1500000\" FourCC=\"H264\"/>"
                "<c t=\"12345\" d=\"20000000\" r=\"1\"/>"
                "</StreamIndex></SmoothStreamingMedia>");
            auto t0 = std::chrono::steady_clock::now();
            auto [fmts, subs] = parse_ism_formats_and_subtitles(
                doc, "https://example.com/m.ism/Manifest", "mss",
                [&](const std::string&) { ++warnings; });
            double secs = std::chrono::duration<double>(
                              std::chrono::steady_clock::now() - t0)
                              .count();
            CHECK(secs < 5.0);
            CHECK_EQ(fmts.size(), 1u);
            const Value* frags = fmts[0].find("fragments");
            CHECK(frags && frags->as_array().size() == 1u);
            if (frags && frags->as_array().size() == 1u) {
                std::string frag_url = frags->as_array()[0].get_string("url");
                CHECK(frag_url.find("{start_time}") == std::string::npos);
                CHECK(frag_url.find("12345") != std::string::npos);
            }
        }
        // ISM pattern past the template cap is ignored, not built.
        {
            int warnings = 0;
            std::string url(1100000, 'x');
            url += "{start_time}";
            XmlNode doc = must_parse(
                "<SmoothStreamingMedia Duration=\"0\" TimeScale=\"10000000\">"
                "<StreamIndex Type=\"video\" Url=\"" + url + "\">"
                "<QualityLevel Bitrate=\"1500000\" FourCC=\"H264\"/>"
                "<c t=\"0\" d=\"20000000\" r=\"1\"/>"
                "</StreamIndex></SmoothStreamingMedia>");
            auto [fmts, subs] = parse_ism_formats_and_subtitles(
                doc, "https://example.com/m.ism/Manifest", "mss",
                [&](const std::string&) { ++warnings; });
            CHECK(fmts.empty());
            CHECK(warnings >= 1);
        }
    }

    // ---- Aggregate manifest budget (shared BaseURL/template/
    // track-count amplification).  A ~1 MiB XML used to retain
    // ~1 GiB by copying a shared BaseURL into every format;
    // formats/tracks now draw from one count+bytes budget,
    // long shared strings are capped or charged before copying,
    // and prepared templates are cached per AdaptationSet.
    {
        auto mpd_with_reps = [](const std::string& period_inner,
                                const std::string& adapt_inner,
                                int reps) {
            std::string xml =
                "<MPD xmlns=\"urn:mpeg:dash:schema:mpd:2011\" "
                "mediaPresentationDuration=\"PT60S\" type=\"static\">"
                "<Period duration=\"PT60S\">" + period_inner +
                "<AdaptationSet mimeType=\"video/mp4\" "
                "contentType=\"video\">" + adapt_inner +
                "<SegmentTemplate timescale=\"1\" duration=\"6\" "
                "media=\"seg-$Number$.m4s\" "
                "initialization=\"init.m4s\"/>";
            for (int i = 0; i < reps; ++i)
                xml += "<Representation id=\"v" + std::to_string(i) +
                       "\" bandwidth=\"" +
                       std::to_string(1000000 + i * 1000) +
                       "\" codecs=\"avc1.64001f\"/>";
            xml += "</AdaptationSet></Period></MPD>";
            return xml;
        };
        // Period-shared 1 MiB BaseURL x 1000 Representations.
        {
            int warnings = 0;
            std::string base = "<BaseURL>https://cdn.example.com/" +
                               std::string(1 << 20, 'a') + "/</BaseURL>";
            ManifestDeps deps;
            deps.warn = [&](const std::string&) { ++warnings; };
            auto [fmts, subs] = parse_mpd_formats_and_subtitles(
                must_parse(mpd_with_reps(base, "", 1000)), std::nullopt,
                "", "https://example.com/m.mpd", deps);
            CHECK(fmts.empty());
            CHECK(warnings >= 1 && warnings <= 3);
        }
        // AdaptationSet BaseURL 100 KB x 10000 Representations.
        {
            int warnings = 0;
            std::string base = "<BaseURL>https://cdn.example.com/" +
                               std::string(100000, 'a') + "/</BaseURL>";
            ManifestDeps deps;
            deps.warn = [&](const std::string&) { ++warnings; };
            auto [fmts, subs] = parse_mpd_formats_and_subtitles(
                must_parse(mpd_with_reps("", base, 10000)), std::nullopt,
                "", "https://example.com/m.mpd", deps);
            CHECK(fmts.empty());
            CHECK(warnings >= 1 && warnings <= 3);
        }
        // Shared ~100 KB media template x 1000 Representations:
        // fragment generation truncates at the shared fragment
        // budget and later Representations reuse the cached
        // prepared template instead of re-preparing it.
        {
            std::string media = std::string(100000, 'm') +
                                "-$Number$.m4s";
            std::string xml =
                "<MPD xmlns=\"urn:mpeg:dash:schema:mpd:2011\" "
                "mediaPresentationDuration=\"PT60S\" type=\"static\">"
                "<Period duration=\"PT60S\">"
                "<AdaptationSet mimeType=\"video/mp4\" "
                "contentType=\"video\">"
                "<SegmentTemplate timescale=\"1\" duration=\"6\" media=\"" +
                media + "\" initialization=\"init.m4s\"/>";
            for (int i = 0; i < 1000; ++i)
                xml += "<Representation id=\"v" + std::to_string(i) +
                       "\" bandwidth=\"" +
                       std::to_string(1000000 + i * 1000) +
                       "\" codecs=\"avc1.64001f\"/>";
            xml += "</AdaptationSet></Period></MPD>";
            ManifestDeps deps;
            auto t0 = std::chrono::steady_clock::now();
            auto [fmts, subs] = parse_mpd_formats_and_subtitles(
                must_parse(xml), std::nullopt, "",
                "https://example.com/m.mpd", deps);
            double secs = std::chrono::duration<double>(
                              std::chrono::steady_clock::now() - t0)
                              .count();
            CHECK(secs < 5.0);
            CHECK_EQ(fmts.size(), 1000u);
            size_t total_frags = 0;
            for (const auto& f : fmts) {
                const Value* frags = f.find("fragments");
                if (frags) total_frags += frags->as_array().size();
            }
            // 64 MiB fragment budget / ~100 KB per media
            // fragment is ~640 media fragments (plus inits);
            // later formats retain no fragments at all.
            CHECK(total_frags > 500u && total_frags < 1000u);
        }
        // Format count cap: 10000 small Representations truncate
        // at the shared format budget.
        {
            ManifestDeps deps;
            auto [fmts, subs] = parse_mpd_formats_and_subtitles(
                must_parse(mpd_with_reps("", "", 10000)), std::nullopt,
                "", "https://example.com/m.mpd", deps);
            CHECK_EQ(fmts.size(), (size_t)ManifestBudget::kMaxFormats);
        }
        // One budget shared across two parses (library caller
        // pre-seeds the same object): the second parse gets only
        // what the first left.
        {
            auto budget = std::make_shared<ManifestBudget>();
            ManifestDeps deps1;
            deps1.budget = budget;
            auto [fmts1, subs1] = parse_mpd_formats_and_subtitles(
                must_parse(mpd_with_reps("", "", 3000)), std::nullopt,
                "", "https://example.com/m.mpd", deps1);
            CHECK_EQ(fmts1.size(), 3000u);
            ManifestDeps deps2;
            deps2.budget = budget;
            auto [fmts2, subs2] = parse_mpd_formats_and_subtitles(
                must_parse(mpd_with_reps("", "", 3000)), std::nullopt,
                "", "https://example.com/m.mpd", deps2);
            CHECK_EQ(fmts2.size(),
                     (size_t)ManifestBudget::kMaxFormats - 3000u);
        }
        // Period merge with a long (but under-cap) shared BaseURL
        // still merges into one format with both periods'
        // fragments.
        {
            std::string base = "https://cdn.example.com/" +
                               std::string(20000, 'a') + "/";
            std::string period =
                "<Period duration=\"PT60S\"><BaseURL>" + base +
                "</BaseURL>"
                "<AdaptationSet mimeType=\"video/mp4\" "
                "contentType=\"video\">"
                "<SegmentTemplate timescale=\"1\" duration=\"60\" "
                "media=\"seg-$Number$.m4s\" "
                "initialization=\"init.m4s\"/>"
                "<Representation id=\"v1\" bandwidth=\"1000000\" "
                "codecs=\"avc1.64001f\"/>"
                "</AdaptationSet></Period>";
            std::string xml =
                "<MPD xmlns=\"urn:mpeg:dash:schema:mpd:2011\" "
                "mediaPresentationDuration=\"PT120S\" type=\"static\">" +
                period + period + "</MPD>";
            ManifestDeps deps;
            auto [fmts, subs] = parse_mpd_formats_and_subtitles(
                must_parse(xml), std::nullopt, "",
                "https://example.com/m.mpd", deps);
            CHECK_EQ(fmts.size(), 1u);
            if (fmts.size() == 1u) {
                const Value* frags = fmts[0].find("fragments");
                CHECK(frags && frags->as_array().size() >= 3u);
            }
        }
        // ISM Url pattern 100 KB x 10000 QualityLevels: each
        // track is charged for retaining the shared pattern, so
        // only a few hundred formats survive the retained
        // budget (was 10000).
        {
            int warnings = 0;
            std::string url = "QualityLevels({bitrate})/Fragments(video=" +
                              std::string(100000, 'x') + "{start_time})";
            std::string xml =
                "<SmoothStreamingMedia Duration=\"200000000\" "
                "TimeScale=\"10000000\">"
                "<StreamIndex Type=\"video\" Url=\"" + url + "\">";
            for (int i = 0; i < 10000; ++i)
                xml += "<QualityLevel Bitrate=\"" +
                       std::to_string(100000 + i) +
                       "\" FourCC=\"H264\"/>";
            xml += "<c t=\"0\" d=\"20000000\" r=\"1\"/>"
                   "</StreamIndex></SmoothStreamingMedia>";
            auto [fmts, subs] = parse_ism_formats_and_subtitles(
                must_parse(xml), "https://example.com/m.ism/Manifest",
                std::nullopt,
                [&](const std::string&) { ++warnings; });
            CHECK(!fmts.empty());
            CHECK(fmts.size() <= 700u);
            CHECK(warnings >= 1);
        }
        // ISM normal pattern x 10000 QualityLevels truncates at
        // the format count budget.
        {
            std::string xml =
                "<SmoothStreamingMedia Duration=\"200000000\" "
                "TimeScale=\"10000000\">"
                "<StreamIndex Type=\"video\" "
                "Url=\"QualityLevels({bitrate})/Fragments("
                "video={start_time})\">";
            for (int i = 0; i < 10000; ++i)
                xml += "<QualityLevel Bitrate=\"" +
                       std::to_string(100000 + i) +
                       "\" FourCC=\"H264\"/>";
            xml += "<c t=\"0\" d=\"20000000\" r=\"1\"/>"
                   "</StreamIndex></SmoothStreamingMedia>";
            auto [fmts, subs] = parse_ism_formats_and_subtitles(
                must_parse(xml), "https://example.com/m.ism/Manifest",
                std::nullopt, [](const std::string&) {});
            CHECK_EQ(fmts.size(), (size_t)ManifestBudget::kMaxFormats);
        }
        // F4M shared 100 KB baseURL x 100 media: manifest ignored.
        {
            int warnings = 0;
            std::string xml =
                "<manifest xmlns=\"http://ns.adobe.com/f4m/1.0\">"
                "<baseURL>https://cdn.example.com/" +
                std::string(100000, 'a') + "/</baseURL>";
            for (int i = 0; i < 100; ++i)
                xml += "<media bitrate=\"800\" url=\"v" +
                       std::to_string(i) + ".mp4\"/>";
            xml += "</manifest>";
            ManifestDeps deps = deps_for({});
            deps.warn = [&](const std::string&) { ++warnings; };
            auto fmts = parse_f4m_formats(
                must_parse(xml), "https://example.com/m.f4m",
                std::nullopt, deps);
            CHECK(fmts.empty());
            CHECK(warnings >= 1);
        }
    }


    // ---- Pre-charge copies, template re-preparation, and
    // sub-manifest recursion depth. ----
    {
        // Shared supplementalCodecs retained in every
        // format_note: charged before copying, so the retained
        // budget binds instead of 1000 copies accumulating.
        std::string supp(256 << 10, 's');
        std::string xml =
            "<MPD xmlns=\"urn:mpeg:dash:schema:mpd:2011\" "
            "xmlns:x=\"urn:scte:dash:scte214-extensions\" "
            "mediaPresentationDuration=\"PT60S\" type=\"static\">"
            "<Period duration=\"PT60S\">"
            "<AdaptationSet mimeType=\"video/mp4\" "
            "contentType=\"video\" x:supplementalCodecs=\"" + supp +
            "\"><SegmentTemplate timescale=\"1\" duration=\"6\" "
            "media=\"seg-$Number$.m4s\" "
            "initialization=\"init.m4s\"/>";
        for (int i = 0; i < 1000; ++i)
            xml += "<Representation id=\"v" + std::to_string(i) +
                   "\" bandwidth=\"" +
                   std::to_string(1000000 + i * 1000) +
                   "\" codecs=\"avc1.64001f\"/>";
        xml += "</AdaptationSet></Period></MPD>";
        ManifestDeps deps;
        auto [fmts, subs] = parse_mpd_formats_and_subtitles(
            must_parse(xml), std::nullopt, "",
            "https://example.com/m.mpd", deps);
        CHECK(!fmts.empty());
        CHECK(fmts.size() < 300u);
        CHECK(fmts[0].get_string("format_note").size() >= supp.size());
    }
    {
        // Shared $RepresentationID$ media template: prepared
        // once (sentinel form), materialised per representation
        // only while the fragment budget can afford a fragment.
        std::string media = "seg-$RepresentationID$-" +
                            std::string(100000, 'm') +
                            "-$Number$.m4s";
        std::string xml =
            "<MPD xmlns=\"urn:mpeg:dash:schema:mpd:2011\" "
            "mediaPresentationDuration=\"PT60S\" type=\"static\">"
            "<Period duration=\"PT60S\">"
            "<AdaptationSet mimeType=\"video/mp4\" "
            "contentType=\"video\">"
            "<SegmentTemplate timescale=\"1\" duration=\"6\" media=\"" +
            media + "\" initialization=\"init-$RepresentationID$.m4s\"/>";
        for (int i = 0; i < 1000; ++i)
            xml += "<Representation id=\"v" + std::to_string(i) +
                   "\" bandwidth=\"" +
                   std::to_string(1000000 + i * 1000) +
                   "\" codecs=\"avc1.64001f\"/>";
        xml += "</AdaptationSet></Period></MPD>";
        ManifestDeps deps;
        auto t0 = std::chrono::steady_clock::now();
        auto [fmts, subs] = parse_mpd_formats_and_subtitles(
            must_parse(xml), std::nullopt, "",
            "https://example.com/m.mpd", deps);
        double secs = std::chrono::duration<double>(
                          std::chrono::steady_clock::now() - t0)
                          .count();
        CHECK(secs < 5.0);
        CHECK_EQ(fmts.size(), 1000u);
        size_t total_frags = 0;
        for (const auto& f : fmts) {
            const Value* frags = f.find("fragments");
            if (frags) total_frags += frags->as_array().size();
        }
        CHECK(total_frags > 100u && total_frags < 1000u);
        // The id was substituted into the first format's URLs.
        const Value* frags0 = fmts[0].find("fragments");
        CHECK(frags0 && !frags0->as_array().empty());
        CHECK(frags0->as_array()[0]
                  .get_string("path")
                  .find("init-v0.m4s") != std::string::npos);
        CHECK(frags0->as_array()[1]
                  .get_string("path")
                  .find("seg-v0-") != std::string::npos);
    }
    {
        // Period-level template shared by many AdaptationSets:
        // one preparation for the whole parse, fragments still
        // bounded by the shared fragment budget.
        std::string media = std::string(100000, 'm') + "-$Number$.m4s";
        std::string xml =
            "<MPD xmlns=\"urn:mpeg:dash:schema:mpd:2011\" "
            "mediaPresentationDuration=\"PT60S\" type=\"static\">"
            "<Period duration=\"PT60S\">"
            "<SegmentTemplate timescale=\"1\" duration=\"6\" media=\"" +
            media + "\" initialization=\"init.m4s\"/>";
        for (int set = 0; set < 50; ++set) {
            xml += "<AdaptationSet mimeType=\"video/mp4\" "
                   "contentType=\"video\">";
            for (int i = 0; i < 20; ++i)
                xml += "<Representation id=\"v" +
                       std::to_string(set * 20 + i) +
                       "\" bandwidth=\"" +
                       std::to_string(1000000 + (set * 20 + i) * 1000) +
                       "\" codecs=\"avc1.64001f\"/>";
            xml += "</AdaptationSet>";
        }
        xml += "</Period></MPD>";
        ManifestDeps deps;
        auto t0 = std::chrono::steady_clock::now();
        auto [fmts, subs] = parse_mpd_formats_and_subtitles(
            must_parse(xml), std::nullopt, "",
            "https://example.com/m.mpd", deps);
        double secs = std::chrono::duration<double>(
                          std::chrono::steady_clock::now() - t0)
                          .count();
        CHECK(secs < 5.0);
        CHECK_EQ(fmts.size(), 1000u);
        size_t total_frags = 0;
        for (const auto& f : fmts) {
            const Value* frags = f.find("fragments");
            if (frags) total_frags += frags->as_array().size();
        }
        CHECK(total_frags > 100u && total_frags < 1000u);
    }
    {
        // Self-referential F4M: nesting depth is capped, so the
        // fetch count stays small instead of recursing until
        // the byte budget (or the stack) gives out.
        int fetches = 0;
        ManifestDeps deps;
        deps.fetch = [&fetches](const FetchRequest& req)
            -> std::optional<FetchResult> {
            ++fetches;
            return FetchResult{
                "<manifest xmlns=\"http://ns.adobe.com/f4m/1.0\">"
                "<media bitrate=\"800\" url=\"self.f4m\"/>"
                "</manifest>",
                req.url};
        };
        auto fmts = extract_f4m_formats(
            deps.fetch, "https://example.com/self.f4m", std::nullopt,
            deps);
        CHECK(fmts.empty());
        CHECK(fetches >= 2 && fetches <= 10);
    }


    // ---- Sub-manifest hop total, template-cache thrash, and
    // shared-element quadratic scans. ----
    {
        // Branching F4M chain: every manifest references 50
        // sub-manifests.  Depth is capped at 8, but the total
        // fetch count is bounded by the hop pool, not by the
        // retained-byte pool (~512 bytes a hop).
        std::string xml =
            "<manifest xmlns=\"http://ns.adobe.com/f4m/1.0\">";
        for (int i = 0; i < 50; ++i)
            xml += "<media bitrate=\"800\" url=\"sub" +
                   std::to_string(i) + ".f4m\"/>";
        xml += "</manifest>";
        int fetches = 0;
        ManifestDeps deps;
        deps.fetch = [&](const FetchRequest& req)
            -> std::optional<FetchResult> {
            ++fetches;
            return FetchResult{xml, req.url};
        };
        deps.budget = std::make_shared<ManifestBudget>();
        auto fmts = extract_f4m_formats(
            deps.fetch, "https://example.com/root.f4m",
            std::nullopt, deps);
        CHECK(fmts.empty());
        // The root document charges a hop too, so the total
        // fetch count is the hop pool itself, not pool + 1.
        CHECK(fetches <=
              (int)ManifestBudget::kMaxSubManifestHops);
        CHECK_EQ(deps.budget->hops_left, 0);
    }
    {
        // Nine distinct 256 KiB media templates (one per
        // AdaptationSet), 450 representations each: every
        // template is prepared once.  The ninth used to fall
        // out of the hard-capped cache and be re-prepared per
        // representation, before the spent check.  The
        // prepare pool makes the preparation count observable.
        auto mpd_with_templates = [](int sets, int reps) {
            std::string xml =
                "<MPD xmlns=\"urn:mpeg:dash:schema:mpd:2011\" "
                "mediaPresentationDuration=\"PT60S\" "
                "type=\"static\"><Period duration=\"PT60S\">";
            for (int set = 0; set < sets; ++set) {
                std::string media(256 << 10, char('a' + set));
                media += "-$Number$.m4s";
                xml += "<AdaptationSet mimeType=\"video/mp4\" "
                       "contentType=\"video\">"
                       "<SegmentTemplate timescale=\"1\" "
                       "duration=\"6\" media=\"" +
                       media +
                       "\" initialization=\"init.m4s\"/>";
                for (int i = 0; i < reps; ++i)
                    xml += "<Representation id=\"v" +
                           std::to_string(set * reps + i) +
                           "\" bandwidth=\"" +
                           std::to_string(1000000 +
                                          (set * reps + i) * 1000) +
                           "\" codecs=\"avc1.64001f\"/>";
                xml += "</AdaptationSet>";
            }
            xml += "</Period></MPD>";
            return xml;
        };
        ManifestDeps deps;
        deps.budget = std::make_shared<ManifestBudget>();
        auto t0 = std::chrono::steady_clock::now();
        auto [fmts, subs] = parse_mpd_formats_and_subtitles(
            must_parse(mpd_with_templates(9, 450)), std::nullopt,
            "", "https://example.com/m.mpd", deps);
        double secs = std::chrono::duration<double>(
                          std::chrono::steady_clock::now() - t0)
                          .count();
        CHECK(secs < 5.0);
        CHECK_EQ(fmts.size(), 4050u);
        // 9 media templates of 256 KiB plus the small init
        // templates, charged at twice the source size (the
        // prepared form can be that large); re-preparing the
        // ninth per representation would charge
        // ~450 x 512 KiB.
        CHECK(deps.budget->prepare_bytes_left >=
              ManifestBudget::kMaxPrepareBytes - (6LL << 20));

        // Fragment budget spent up front: no template is
        // prepared at all (the spent check runs first), but
        // formats are still produced, with empty fragment
        // lists.
        ManifestDeps deps2;
        deps2.budget = std::make_shared<ManifestBudget>();
        deps2.budget->fragment_bytes_left = 0;
        auto [fmts2, subs2] = parse_mpd_formats_and_subtitles(
            must_parse(mpd_with_templates(9, 10)), std::nullopt,
            "", "https://example.com/m.mpd", deps2);
        CHECK_EQ(fmts2.size(), 90u);
        CHECK_EQ(deps2.budget->prepare_bytes_left,
                 ManifestBudget::kMaxPrepareBytes);
        const Value* frags = fmts2[0].find("fragments");
        CHECK(frags && frags->is_array() &&
              frags->as_array().empty());
    }
    {
        // No BaseURL / ContentProtection anywhere: looking
        // them up on the AdaptationSet per representation
        // rescanned all 20000 representation children each
        // time.  Hoisted, this is linear.
        std::string xml =
            "<MPD xmlns=\"urn:mpeg:dash:schema:mpd:2011\" "
            "mediaPresentationDuration=\"PT60S\" type=\"static\">"
            "<Period duration=\"PT60S\">"
            "<AdaptationSet mimeType=\"video/mp4\" "
            "contentType=\"video\">"
            "<SegmentTemplate timescale=\"1\" duration=\"6\" "
            "media=\"seg-$Number$.m4s\" "
            "initialization=\"init.m4s\"/>";
        for (int i = 0; i < 20000; ++i)
            xml += "<Representation id=\"v" + std::to_string(i) +
                   "\" bandwidth=\"" +
                   std::to_string(1000000 + i * 1000) +
                   "\" codecs=\"avc1.64001f\"/>";
        xml += "</AdaptationSet></Period></MPD>";
        ManifestDeps deps;
        auto t0 = std::chrono::steady_clock::now();
        auto [fmts, subs] = parse_mpd_formats_and_subtitles(
            must_parse(xml), std::nullopt, "",
            "https://example.com/m.mpd", deps);
        double secs = std::chrono::duration<double>(
                          std::chrono::steady_clock::now() - t0)
                          .count();
        CHECK(secs < 5.0);
        CHECK_EQ(fmts.size(), (size_t)ManifestBudget::kMaxFormats);
    }
    {
        // Many distinct subtitle languages with a long common
        // prefix: appending each track used to linearly scan
        // (and compare) every language key so far.
        std::string prefix(1024, 'l');
        std::string xml = "<smil><body>";
        for (int i = 0; i < 2000; ++i)
            xml += "<textstream src=\"s" + std::to_string(i) +
                   ".vtt\" systemLanguage=\"" + prefix +
                   std::to_string(i) + "\"/>";
        xml += "</body></smil>";
        auto t0 = std::chrono::steady_clock::now();
        Value subs = parse_smil_subtitles(must_parse(xml));
        double secs = std::chrono::duration<double>(
                          std::chrono::steady_clock::now() - t0)
                          .count();
        CHECK(secs < 5.0);
        CHECK_EQ(subs.as_object().size(), 2000u);
    }

    // ---- Manifest fetch charging: SMIL plain validation and
    // XML sub-manifest bytes draw from the hop/byte pool. ----
    {
        // 20000 distinct plain mp4 entries, each validation
        // fetch returning a 100 KB body: the hop pool stops
        // the validation traffic at 256 fetches instead of
        // 20000 fetches / 2 GB for at most 4096 formats.
        std::string xml = "<smil><body>";
        for (int i = 0; i < 20000; ++i)
            xml += "<video src=\"https://example.com/v" +
                   std::to_string(i) + ".mp4\"/>";
        xml += "</body></smil>";
        long long fetches = 0, bytes = 0;
        bool capped = true;
        ManifestDeps deps;
        deps.budget = std::make_shared<ManifestBudget>();
        deps.fetch = [&](const FetchRequest& req)
            -> std::optional<FetchResult> {
            ++fetches;
            bytes += 100000;
            if (req.max_bytes < 0) capped = false;
            return FetchResult{std::string(100000, 'x'), req.url};
        };
        auto [fmts, subs] = parse_smil_formats_and_subtitles(
            must_parse(xml), "https://example.com/m.smil",
            std::nullopt, deps);
        CHECK(capped);
        CHECK(fetches <= ManifestBudget::kMaxSubManifestHops);
        CHECK(bytes <= ManifestBudget::kMaxSubManifestBytes +
                           100000);
        CHECK_EQ(fmts.size(), (size_t)fetches);
        CHECK_EQ(deps.budget->hops_left, 0);
    }
    {
        // F4M sub-manifests of 1 MiB each: the byte pool, not
        // just the hop count, bounds the total download.
        // 300 subs used to fetch 257 documents (root + 256
        // hops) however large each one was.
        std::string root =
            "<manifest xmlns=\"http://ns.adobe.com/f4m/1.0\">";
        for (int i = 0; i < 300; ++i)
            root += "<media bitrate=\"800\" url=\"sub" +
                    std::to_string(i) + ".f4m\"/>";
        root += "</manifest>";
        std::string sub =
            "<manifest xmlns=\"http://ns.adobe.com/f4m/1.0\">"
            "<padding>" +
            std::string(1 << 20, 'p') +
            "</padding><media bitrate=\"800\" url=\"v.mp4\"/>"
            "</manifest>";
        long long fetches = 0, bytes = 0;
        ManifestDeps deps;
        deps.budget = std::make_shared<ManifestBudget>();
        deps.fetch = [&](const FetchRequest& req)
            -> std::optional<FetchResult> {
            ++fetches;
            const std::string& body =
                req.url.find("root") != std::string::npos
                    ? root
                    : sub;
            bytes += (long long)body.size();
            return FetchResult{body, req.url};
        };
        auto fmts = extract_f4m_formats(
            deps.fetch, "https://example.com/root.f4m",
            std::nullopt, deps);
        CHECK(fetches <= ManifestBudget::kMaxSubManifestHops);
        CHECK(bytes <= ManifestBudget::kMaxSubManifestBytes +
                           (long long)sub.size());
        CHECK(deps.budget->hop_bytes_left < (2LL << 20));
        CHECK(!fmts.empty());
    }
    {
        // One XML document that alone overruns the byte pool
        // left is discarded, not parsed, and the pool is
        // spent so the next document is not fetched either.
        int fetches = 0;
        ManifestDeps deps;
        deps.budget = std::make_shared<ManifestBudget>();
        deps.budget->hop_bytes_left = 1024;
        deps.fetch = [&](const FetchRequest& req)
            -> std::optional<FetchResult> {
            ++fetches;
            return FetchResult{std::string(kMpdSingle) +
                                   "<!--" +
                                   std::string(100000, 'p') +
                                   "-->",
                               req.url};
        };
        ManifestOpts opts;
        opts.fatal = false;
        auto fmts = extract_mpd_formats(
            deps.fetch, "https://example.com/m.mpd",
            std::nullopt, deps, opts);
        CHECK(fmts.empty());
        CHECK_EQ(fetches, 1);
        CHECK_EQ(deps.budget->hop_bytes_left, 0);
        // Pool spent: no further fetch at all.
        auto fmts2 = extract_mpd_formats(
            deps.fetch, "https://example.com/m2.mpd",
            std::nullopt, deps, opts);
        CHECK(fmts2.empty());
        CHECK_EQ(fetches, 1);
    }

    return test_finish("test_extractor_manifests");
}
