// Tests for src/cli_sidecars.{hpp,cpp}: subtitle/thumbnail
// selection, sidecar writing, conversion and embedding, plus the
// CLI option parsing for those flags and the login refusal.
// Fixture deps only; ffmpeg is used when present (embed/convert
// checks are skipped without it).
#include "cli_sidecars.hpp"

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <chrono>
#include <sstream>
#if defined(__unix__) || defined(__APPLE__)
#include <sys/stat.h>
#endif

#include "test_common.hpp"

using namespace ytdlp;
namespace fs = std::filesystem;

namespace {

Value sub_entry(const std::string& ext, const std::string& url,
                const std::string& name = "") {
    Value v = Value::object({{"ext", Value(ext)}, {"url", Value(url)}});
    if (!name.empty()) v.set("name", Value(name));
    return v;
}

Value sample_info() {
    Value info = Value::object({{"id", Value("vid1")},
                                {"title", Value("Sample")}});
    Value subs = Value::object({});
    subs.set("en", Value::array({sub_entry("json3", "https://x/en.json3"),
                                 sub_entry("srt", "https://x/en.srt"),
                                 sub_entry("vtt", "https://x/en.vtt", "English")}));
    subs.set("ja", Value::array({sub_entry("vtt", "https://x/ja.vtt", "Japanese")}));
    info.set("subtitles", subs);
    Value auto_caps = Value::object({});
    auto_caps.set("en", Value::array({sub_entry("vtt", "https://x/auto-en.vtt")}));
    auto_caps.set("de", Value::array({sub_entry("vtt", "https://x/auto-de.vtt")}));
    info.set("automatic_captions", auto_caps);
    Value thumbs = Value::array({});
    auto thumb = [](const char* id, double w, double h, const char* url) {
        return Value::object({{"id", Value(id)},
                              {"width", Value(w)},
                              {"height", Value(h)},
                              {"url", Value(url)}});
    };
    thumbs.as_array().push_back(thumb("0", 120, 90, "https://x/t0.jpg"));
    thumbs.as_array().push_back(thumb("1", 1280, 720, "https://x/t1.webp"));
    info.set("thumbnails", thumbs);
    return info;
}

CliDeps fixture_deps(std::map<std::string, std::string>* fetched = nullptr) {
    CliDeps deps;
    deps.download_file = [fetched](
                             const std::string& url,
                             const std::map<std::string, std::string>&,
                             const std::string& path,
                             const std::function<void(std::int64_t,
                                                      std::int64_t)>&) {
        if (fetched) (*fetched)[url] = path;
        std::ofstream fp(path, std::ios::binary);
        if (url.find(".vtt") != std::string::npos)
            fp << "WEBVTT\n\n00:00.000 --> 00:01.000\nhello\n";
        else if (url.find(".srt") != std::string::npos)
            fp << "1\n00:00:00,000 --> 00:00:01,000\nhello\n";
        else
            fp << "FAKEIMAGE";
        fp.close();
        return std::optional<std::int64_t>(9);
    };
    return deps;
}

std::string read_file(const std::string& path) {
    std::ifstream fp(path, std::ios::binary);
    std::ostringstream ss;
    ss << fp.rdbuf();
    return ss.str();
}

bool have_ffmpeg() {
    return std::system("ffmpeg -version >/dev/null 2>&1") == 0;
}

}  // namespace

int main() {
    // ---- option parsing ----
    {
        auto r = parse_cli_args({"--write-subs", "--write-auto-subs",
                                 "--sub-langs", "en.*,ja", "--sub-format",
                                 "srt/vtt", "--embed-subs",
                                 "--write-thumbnail", "--embed-thumbnail",
                                 "https://a.example/"});
        CHECK(r.options);
        CHECK(r.options->write_subs && r.options->write_auto_subs);
        CHECK_EQ(r.options->sub_langs.size(), 2u);
        CHECK_EQ(r.options->sub_langs[0], "en.*");
        CHECK_EQ(r.options->sub_format, "srt/vtt");
        CHECK(r.options->embed_subs && r.options->write_thumbnail &&
              r.options->embed_thumbnail);
        auto r2 = parse_cli_args({"--write-subs", "--no-write-subs",
                                  "--sub-langs=all,-live_chat",
                                  "https://a.example/"});
        CHECK(r2.options && !r2.options->write_subs);
        CHECK_EQ(r2.options->sub_langs.size(), 2u);
        CHECK_EQ(r2.options->sub_langs[1], "-live_chat");
        auto r3 = parse_cli_args({"--cookies", "c.txt", "--no-cookies",
                                  "--cookies-from-browser", "chrome",
                                  "--no-cookies-from-browser",
                                  "https://a.example/"});
        CHECK(r3.options && r3.options->cookies_file.empty() &&
              r3.options->cookies_from_browser.empty());
    }
    // Login options are refused explicitly, never silently ignored.
    for (auto args : {std::vector<std::string>{"-u", "bob", "https://a/"},
                      {"--username", "bob", "https://a/"},
                      {"--password", "secret", "https://a/"},
                      {"--netrc", "https://a/"},
                      {"--twofactor", "123456", "https://a/"},
                      {"-2", "123456", "https://a/"}}) {
        auto r = parse_cli_args(args);
        CHECK(!r.options);
        CHECK(r.error.find("not supported") != std::string::npos);
        CHECK(r.error.find("secret") == std::string::npos);
    }

    fs::path dir = fs::temp_directory_path() / "ytdlp_sidecar_test";
    std::error_code ec;
    fs::remove_all(dir, ec);
    fs::create_directories(dir);
    std::string media = (dir / "Sample [vid1].mp4").string();
    Value info = sample_info();

    // ---- tables ----
    {
        std::string t = format_subtitles_table(info);
        CHECK(t.find("en English") != std::string::npos);
        CHECK(t.find("automatic captions") != std::string::npos);
        std::string th = format_thumbnails_table(info);
        CHECK(th.find("1280 720") != std::string::npos);
        CHECK(format_subtitles_table(Value::object({}))
                  .find("No subtitles") != std::string::npos);
    }

    // ---- default language + format preference + thumbnail pick ----
    {
        CliOptions opts;
        opts.write_subs = true;
        opts.write_thumbnail = true;
        std::map<std::string, std::string> fetched;
        std::ostringstream out, err;
        SidecarFiles files;
        int rc = write_sidecars(info, media, opts, fixture_deps(&fetched),
                                out, err, &files);
        CHECK_EQ(rc, 0);
        CHECK_EQ(files.subtitles.size(), 1u);
        CHECK_EQ(files.subtitles[0].lang, "en");
        CHECK_EQ(files.subtitles[0].ext, "vtt");  // best = last format
        CHECK_EQ(files.subtitles[0].name, "English");
        CHECK(fs::exists(files.subtitles[0].path));
        CHECK(read_file(files.subtitles[0].path).rfind("WEBVTT", 0) == 0);
        // Best thumbnail wins, extension from the URL.
        CHECK_EQ(files.thumbnail,
                 (dir / "Sample [vid1].webp").string());
        CHECK(fetched.count("https://x/t1.webp"));
    }

    // ---- thumbnail sort: upstream _sort_thumbnails key order ----
    // (preference, width, height, id, url); missing = -1/''. Oracle
    // cases run against yt-dlp 2026.12.12 _sort_thumbnails.
    {
        auto pick = [&](Value thumbs) {
            Value inf = Value::object({{"id", Value("v")}});
            inf.set("thumbnails", std::move(thumbs));
            CliOptions opts;
            opts.write_thumbnail = true;
            opts.force_overwrites = true;
            std::map<std::string, std::string> fetched;
            std::ostringstream out, err;
            SidecarFiles files;
            write_sidecars(inf, media, opts, fixture_deps(&fetched), out,
                           err, &files);
            return fetched;
        };
        auto thumb = [](const char* id, const char* url) {
            return Value::object({{"id", Value(id)}, {"url", Value(url)}});
        };
        // High preference small beats huge (area would pick huge).
        {
            Value a = thumb("a", "https://x/huge.jpg");
            a.set("width", Value(1920));
            a.set("height", Value(1080));
            Value b = thumb("b", "https://x/small.jpg");
            b.set("width", Value(640));
            b.set("height", Value(480));
            b.set("preference", Value(10));
            auto f = pick(Value::array({a, b}));
            CHECK(f.count("https://x/small.jpg"));
            CHECK(!f.count("https://x/huge.jpg"));
        }
        // Width outranks height lexicographically (area would differ).
        {
            Value a = thumb("a", "https://x/tall.jpg");
            a.set("width", Value(100));
            a.set("height", Value(1000));
            Value b = thumb("b", "https://x/wide.jpg");
            b.set("width", Value(200));
            b.set("height", Value(10));
            auto f = pick(Value::array({a, b}));
            CHECK(f.count("https://x/wide.jpg"));
        }
        // Missing width (-1) sorts below any present width, even
        // with a huge height.
        {
            Value a = thumb("a", "https://x/nowidth.jpg");
            a.set("height", Value(9999));
            Value b = thumb("b", "https://x/haswidth.jpg");
            b.set("width", Value(10));
            b.set("height", Value(10));
            auto f = pick(Value::array({b, a}));
            CHECK(f.count("https://x/haswidth.jpg"));
        }
    }

    // ---- --sub-langs regex / exclusion / auto captions ----
    {
        CliOptions opts;
        opts.write_subs = true;
        opts.write_auto_subs = true;
        opts.sub_langs = {"all", "-ja"};
        opts.sub_format = "srt";
        opts.force_overwrites = true;
        std::ostringstream out, err;
        SidecarFiles files;
        int rc = write_sidecars(info, media, opts, fixture_deps(), out, err,
                                &files);
        CHECK_EQ(rc, 0);
        // en (manual, srt preferred), de (auto only); ja excluded.
        CHECK_EQ(files.subtitles.size(), 2u);
        CHECK_EQ(files.subtitles[0].ext, "srt");
        CHECK_EQ(files.subtitles[1].lang, "de");
    }
    {
        CliOptions opts;
        opts.write_auto_subs = true;
        opts.sub_langs = {"fr"};
        std::ostringstream out, err;
        SidecarFiles files;
        int rc = write_sidecars(info, media, opts, fixture_deps(), out, err,
                                &files);
        CHECK_EQ(rc, 0);  // warning, not an error (yt-dlp behaviour)
        CHECK(files.subtitles.empty());
        CHECK(err.str().find("WARNING") != std::string::npos);
    }
    {
        CliOptions opts;
        opts.write_subs = true;
        opts.sub_langs = {"(["};  // invalid regex
        std::ostringstream out, err;
        SidecarFiles files;
        CHECK_EQ(write_sidecars(info, media, opts, fixture_deps(), out, err,
                                &files),
                 1);
    }

    // ---- selection parity (upstream process_subtitles oracle) ----
    {
        // Default chain: exact 'en' beats an earlier en-GB manual.
        Value dinfo = sample_info();
        Value dsubs = Value::object({});
        dsubs.set("en-GB",
                  Value::array({sub_entry("vtt", "https://x/en-gb.vtt")}));
        dsubs.set("en",
                  Value::array({sub_entry("vtt", "https://x/en.vtt")}));
        dinfo.set("subtitles", dsubs);
        CliOptions opts;
        opts.write_subs = true;
        opts.force_overwrites = true;
        std::ostringstream out, err;
        SidecarFiles files;
        CHECK_EQ(write_sidecars(dinfo, media, opts, fixture_deps(), out,
                                err, &files),
                 0);
        CHECK_EQ(files.subtitles.size(), 1u);
        CHECK_EQ(files.subtitles[0].lang, "en");
    }
    {
        // --all-subs alone implies --write-subs (manual only).
        CliOptions opts;
        opts.all_subs = true;
        opts.force_overwrites = true;
        CHECK(sidecars_requested(opts));
        std::ostringstream out, err;
        SidecarFiles files;
        CHECK_EQ(write_sidecars(info, media, opts, fixture_deps(), out,
                                err, &files),
                 0);
        CHECK_EQ(files.subtitles.size(), 2u);  // en + ja manual
        CHECK_EQ(files.subtitles[1].lang, "ja");
    }
    {
        // --embed-subs + --write-auto-subs: automatic captions only,
        // manual tracks are not selected.
        CliOptions opts;
        opts.embed_subs = true;
        opts.write_auto_subs = true;
        opts.sub_langs = {"all"};
        opts.force_overwrites = true;
        std::ostringstream out, err;
        SidecarFiles files;
        CHECK_EQ(write_sidecars(info, media, opts, fixture_deps(), out,
                                err, &files),
                 0);
        CHECK_EQ(files.subtitles.size(), 2u);  // auto en + de
        CHECK_EQ(files.subtitles[1].lang, "de");
    }
    {
        // --sub-format is exact-match upstream: "VTT" and "" match
        // nothing, warn, and fall back to the last format (vtt).
        for (const char* fmt : {"VTT", ""}) {
            CliOptions opts;
            opts.write_subs = true;
            opts.sub_format = fmt;
            opts.force_overwrites = true;
            std::ostringstream out, err;
            SidecarFiles files;
            CHECK_EQ(write_sidecars(info, media, opts, fixture_deps(),
                                    out, err, &files),
                     0);
            CHECK_EQ(files.subtitles.size(), 1u);
            CHECK_EQ(files.subtitles[0].ext, "vtt");
            CHECK(err.str().find("no subtitle format matching") !=
                  std::string::npos);
        }
    }

    // ---- existing sidecar is kept without --force-overwrites ----
    {
        CliOptions opts;
        opts.write_subs = true;
        std::map<std::string, std::string> fetched;
        std::ostringstream out, err;
        SidecarFiles files;
        CHECK_EQ(write_sidecars(info, media, opts, fixture_deps(&fetched),
                                out, err, &files),
                 0);
        CHECK(fetched.empty());
        CHECK(out.str().find("already present") != std::string::npos);
    }

    // ---- write-all-thumbnails ----
    {
        CliOptions opts;
        opts.write_all_thumbnails = true;
        opts.force_overwrites = true;
        std::ostringstream out, err;
        SidecarFiles files;
        CHECK_EQ(write_sidecars(info, media, opts, fixture_deps(), out, err,
                                &files),
                 0);
        CHECK_EQ(files.thumbnails.size(), 2u);
        // Upstream writes best-first (sorted ascending, then
        // reversed): the 1280x720 webp precedes the 120x90 jpg.
        CHECK(files.thumbnails[0].find(".1.webp") != std::string::npos);
        CHECK(files.thumbnails[1].find(".0.jpg") != std::string::npos);
    }

    // ---- --max-filesize caps sidecars cumulatively ----
    {
        // Fixture downloads report 9 bytes each: a 10-byte
        // limit admits the subtitle, then the thumbnail no
        // longer fits the remaining budget and is discarded.
        CliOptions opts;
        opts.write_subs = true;
        opts.write_thumbnail = true;
        opts.force_overwrites = true;
        opts.max_filesize = 10;
        std::ostringstream out, err;
        SidecarFiles files;
        std::int64_t written = -1;
        int rc = write_sidecars(info, media, opts, fixture_deps(), out, err,
                                &files, &written);
        CHECK_EQ(rc, 1);
        CHECK_EQ(written, 9);
        CHECK_EQ(files.subtitles.size(), 1u);
        CHECK(files.thumbnails.empty());
        CHECK(!fs::exists(dir / "Sample [vid1].webp"));
    }

    // ---- non-HTTP sidecar URLs are refused ----
    {
        Value evil = sample_info();
        Value subs = Value::object({});
        subs.set("en", Value::array(
                           {sub_entry("vtt", "file:///etc/passwd")}));
        evil.set("subtitles", subs);
        CliOptions opts;
        opts.write_subs = true;
        opts.force_overwrites = true;
        std::ostringstream out, err;
        SidecarFiles files;
        CHECK_EQ(write_sidecars(evil, media, opts, fixture_deps(), out, err,
                                &files),
                 1);
        CHECK(files.subtitles.empty());
    }

#if defined(__unix__) || defined(__APPLE__)
    if (have_ffmpeg()) {
        // Real media + subtitle + thumbnail, embed both, probe.
        std::string real_media = (dir / "real.mp4").string();
        std::string cmd =
            "ffmpeg -y -loglevel error -f lavfi -i "
            "testsrc=duration=1:size=128x72:rate=10 -f lavfi -i "
            "sine=duration=1 -c:v libx264 -pix_fmt yuv420p -c:a aac '" +
            real_media + "'";
        CHECK_EQ(std::system(cmd.c_str()), 0);
        std::string sub_path = (dir / "real.en.vtt").string();
        { std::ofstream fp(sub_path); fp << "WEBVTT\n\n00:00.000 --> "
                                            "00:01.000\nhello\n"; }
        std::string thumb_path = (dir / "real.webp").string();
        cmd = "ffmpeg -y -loglevel error -f lavfi -i "
              "color=red:size=64x64 -frames:v 1 '" +
              thumb_path + "'";
        CHECK_EQ(std::system(cmd.c_str()), 0);

        CliOptions opts;
        opts.embed_subs = true;
        opts.embed_thumbnail = true;
        SidecarFiles files;
        files.subtitles.push_back({"en", "vtt", sub_path});
        files.thumbnail = thumb_path;
        std::ostringstream out, err;
        CHECK_EQ(embed_sidecars(real_media, files, opts, out, err), 0);
        std::string probe = "ffprobe -v error -show_entries "
                            "stream=codec_type,codec_name:stream_tags=language "
                            "-of csv '" +
                            real_media + "' > '" +
                            (dir / "probe.txt").string() + "'";
        CHECK_EQ(std::system(probe.c_str()), 0);
        std::string probe_out = read_file((dir / "probe.txt").string());
        CHECK(probe_out.find("subtitle") != std::string::npos);
        CHECK(probe_out.find("mov_text") != std::string::npos);
        CHECK(probe_out.find("eng") != std::string::npos ||
              probe_out.find(",en") != std::string::npos);
        // Cover art stream present alongside the video.  The
        // webp thumbnail is converted to png first
        // (EmbedThumbnailPP判定), so the attached pic is png.
        CHECK(probe_out.find("png") != std::string::npos);

        // --convert-subs vtt -> srt through write_sidecars.
        CliOptions copts;
        copts.write_subs = true;
        copts.convert_subs = "srt";
        copts.force_overwrites = true;
        SidecarFiles cfiles;
        std::ostringstream cout2, cerr2;
        CHECK_EQ(write_sidecars(info, (dir / "conv.mp4").string(), copts,
                                fixture_deps(), cout2, cerr2, &cfiles),
                 0);
        CHECK_EQ(cfiles.subtitles.size(), 1u);
        CHECK_EQ(cfiles.subtitles[0].ext, "srt");
        // Conversion drops the track name, like upstream.
        CHECK(cfiles.subtitles[0].name.empty());
        CHECK(read_file(cfiles.subtitles[0].path)
                  .find("00:00:00,000") != std::string::npos);

        // Conversion output pre-planted as hardlink/FIFO: refused,
        // victim untouched, original subtitle kept (no hang).
        std::string victim = (dir / "victim.txt").string();
        { std::ofstream fp(victim); fp << "keep-me"; }
        for (const char* stem : {"conv2", "conv3"}) {
            std::string planted =
                (dir / (std::string(stem) + ".en.srt")).string();
            if (std::string(stem) == "conv2")
                fs::create_hard_link(victim, planted, ec);
            else
                CHECK_EQ(::mkfifo(planted.c_str(), 0600), 0);
            CliOptions popts;
            popts.write_subs = true;
            popts.convert_subs = "srt";
            popts.force_overwrites = true;
            SidecarFiles pfiles;
            std::ostringstream pout, perr;
            CHECK_EQ(write_sidecars(info,
                                    (dir / (std::string(stem) + ".mp4"))
                                        .string(),
                                    popts, fixture_deps(), pout, perr,
                                    &pfiles),
                     0);
            CHECK_EQ(pfiles.subtitles.size(), 1u);
            CHECK_EQ(pfiles.subtitles[0].ext, "vtt");  // kept original
            CHECK_EQ(read_file(victim), "keep-me");
        }

        // Pre-planted files at the old predictable embed temp
        // names must not affect a normal embed (random temps).
        std::string real2 = (dir / "real2.mp4").string();
        cmd = "ffmpeg -y -loglevel error -f lavfi -i "
              "testsrc=duration=1:size=128x72:rate=10 -f lavfi -i "
              "sine=duration=1 -c:v libx264 -pix_fmt yuv420p -c:a aac '" +
              real2 + "'";
        CHECK_EQ(std::system(cmd.c_str()), 0);
        fs::create_hard_link(victim, (dir / "real2.embed-tmp.mp4").string(),
                             ec);
        CHECK_EQ(::mkfifo((dir / "real2.embed-thumb.jpg").c_str(), 0600),
                 0);
        // The first embed deleted the subtitle file (no
        // --write-subs, yt-dlp already_have_subtitle); recreate.
        { std::ofstream fp(sub_path); fp << "WEBVTT\n\n00:00.000 --> "
                                            "00:01.000\nhello\n"; }
        std::ostringstream out2, err2;
        CHECK_EQ(embed_sidecars(real2, files, opts, out2, err2), 0);
        CHECK_EQ(read_file(victim), "keep-me");
        for (const auto& e : fs::directory_iterator(dir))
            CHECK(e.path().filename().string().find(".tmp-") ==
                  std::string::npos);
    }
#endif

#if defined(__unix__) || defined(__APPLE__)
    // ---- security: hardlink/FIFO/playlist outputs and inputs ----
    {
        std::string victim = (dir / "sec-victim.txt").string();
        { std::ofstream fp(victim); fp << "keep-me"; }
        std::string sub_path = (dir / "sec.en.vtt").string();
        { std::ofstream fp(sub_path); fp << "WEBVTT\n\n00:00.000 --> "
                                            "00:01.000\nhello\n"; }
        CliOptions eopts;
        eopts.embed_subs = true;
        SidecarFiles efiles;
        efiles.subtitles.push_back({"en", "vtt", sub_path});
        std::ostringstream out, err;

        // Embed target is a hardlink / FIFO: refused, untouched.
        std::string hard_media = (dir / "hard.mp4").string();
        fs::create_hard_link(victim, hard_media, ec);
        CHECK(!ec);
        CHECK_EQ(embed_sidecars(hard_media, efiles, eopts, out, err), 1);
        CHECK_EQ(read_file(victim), "keep-me");
        std::string fifo_media = (dir / "fifo.mp4").string();
        CHECK_EQ(::mkfifo(fifo_media.c_str(), 0600), 0);
        CHECK_EQ(embed_sidecars(fifo_media, efiles, eopts, out, err), 1);

        // Playlist disguised as media / subtitle: refused.
        std::string evil_media = (dir / "evil.mp4").string();
        { std::ofstream fp(evil_media);
          fp << "#EXTM3U\n#EXTINF:1.0,\n" << victim << "\n"; }
        CHECK_EQ(embed_sidecars(evil_media, efiles, eopts, out, err), 1);
        CHECK(read_file(evil_media).rfind("#EXTM3U", 0) == 0);
        std::string plain_media = (dir / "plain.mp4").string();
        { std::ofstream fp(plain_media); fp << "fake-media"; }
        SidecarFiles evil_files;
        evil_files.subtitles.push_back({"en", "vtt", evil_media});
        CHECK_EQ(embed_sidecars(plain_media, evil_files, eopts, out, err),
                 1);
        CHECK_EQ(read_file(plain_media), "fake-media");

        // Subtitle "data" write onto planted hardlink/FIFO.
        Value dinfo = Value::object({{"id", Value("v")}});
        Value dsubs = Value::object({});
        dsubs.set("en",
                  Value::array({Value::object(
                      {{"ext", Value("vtt")},
                       {"data", Value("WEBVTT\n\n00:00.000 --> "
                                      "00:01.000\nhi\n")}})}));
        dinfo.set("subtitles", dsubs);
        CliOptions wopts;
        wopts.write_subs = true;
        wopts.force_overwrites = true;
        fs::create_hard_link(victim, (dir / "data.en.vtt").string(), ec);
        CHECK(!ec);
        SidecarFiles dfiles;
        CHECK_EQ(write_sidecars(dinfo, (dir / "data.mp4").string(), wopts,
                                fixture_deps(), out, err, &dfiles),
                 1);
        CHECK_EQ(read_file(victim), "keep-me");
        CHECK_EQ(::mkfifo((dir / "data2.en.vtt").c_str(), 0600), 0);
        CHECK_EQ(write_sidecars(dinfo, (dir / "data2.mp4").string(), wopts,
                                fixture_deps(), out, err, &dfiles),
                 1);

        // Thumbnail download target pre-planted as a hardlink.
        CliOptions topts;
        topts.write_thumbnail = true;
        topts.force_overwrites = true;
        fs::create_hard_link(victim, (dir / "thumb.webp").string(), ec);
        CHECK(!ec);
        SidecarFiles tfiles;
        CHECK_EQ(write_sidecars(info, (dir / "thumb.mp4").string(), topts,
                                fixture_deps(), out, err, &tfiles),
                 1);
        CHECK_EQ(read_file(victim), "keep-me");
        CHECK(tfiles.thumbnail.empty());

        // Existing sidecars are reused without download, so a
        // planted symlink at the sidecar path must be refused
        // rather than read into a conversion/embed.
        std::string secret = (dir / "secret.txt").string();
        { std::ofstream fp(secret); fp << "secret"; }
        CliOptions ropts;
        ropts.write_subs = true;
        fs::create_symlink(secret, (dir / "reuse.en.vtt").string(), ec);
        CHECK(!ec);
        SidecarFiles rfiles;
        CHECK_EQ(write_sidecars(info, (dir / "reuse.mp4").string(), ropts,
                                fixture_deps(), out, err, &rfiles),
                 1);
        CHECK(rfiles.subtitles.empty());
        CliOptions tropts;
        tropts.write_thumbnail = true;
        fs::create_symlink(secret, (dir / "treuse.webp").string(), ec);
        CHECK(!ec);
        SidecarFiles trfiles;
        CHECK_EQ(write_sidecars(info, (dir / "treuse.mp4").string(), tropts,
                                fixture_deps(), out, err, &trfiles),
                 1);
        CHECK(trfiles.thumbnail.empty());
        CHECK_EQ(read_file(secret), "secret");
    }

    // ---- security: -protocol_whitelist file on every -i ----
    {
        // Fake ffmpeg first in PATH records its argv and creates
        // the output file (last argument).
        fs::path fakebin = dir / "fakebin";
        fs::create_directories(fakebin);
        std::string log = (dir / "ffmpeg-args.log").string();
        {
            std::ofstream fp(fakebin / "ffmpeg");
            fp << "#!/bin/sh\necho \"$@\" >> \"" << log
               << "\"\necho \"cwd=$(pwd)\" >> \"" << log
               << "\"\nif IFS= read -r line; then echo stdin=data >> \""
               << log << "\"; else echo stdin=eof >> \"" << log
               << "\"; fi\nfor a in \"$@\"; do last=\"$a\"; done\n"
                  "printf converted > \"$last\"\n";
        }
        fs::permissions(fakebin / "ffmpeg", fs::perms::owner_all,
                        fs::perm_options::add);
        const char* old_path = std::getenv("PATH");
        std::string saved_path = old_path ? old_path : "";
        setenv("PATH", (fakebin.string() + ":" + saved_path).c_str(), 1);
        auto count_whitelist = [&]() {
            std::string text = read_file(log);
            size_t n = 0, pos = 0;
            while ((pos = text.find("-protocol_whitelist file", pos)) !=
                   std::string::npos) {
                ++n;
                pos += 10;
            }
            return n;
        };

        // Subtitle conversion: pure vtt->srt conversion runs
        // before ffmpeg (fix-pp), so no ffmpeg call happens
        // here; the embed case below covers the whitelist.
        CliOptions copts;
        copts.write_subs = true;
        copts.convert_subs = "srt";
        copts.force_overwrites = true;
        SidecarFiles cfiles;
        std::ostringstream out, err;
        CHECK_EQ(write_sidecars(info, (dir / "fakeconv.mp4").string(),
                                copts, fixture_deps(), out, err, &cfiles),
                 0);
        CHECK_EQ(cfiles.subtitles.size(), 1u);
        CHECK_EQ(cfiles.subtitles[0].ext, "srt");
        CHECK(read_file(cfiles.subtitles[0].path)
                  .find("00:00:00,000") != std::string::npos);
        CHECK_EQ(count_whitelist(), 0u);

        // Embed media+subtitle+thumbnail: three inputs, each
        // whitelisted; a hardlink planted at the old predictable
        // temp name is ignored and untouched.
        fs::remove(log, ec);
        std::string victim = (dir / "fake-victim.txt").string();
        { std::ofstream fp(victim); fp << "keep-me"; }
        fs::create_hard_link(
            victim, (dir / "fakeembed.embed-tmp.mp4").string(), ec);
        CHECK(!ec);
        std::string media2 = (dir / "fakeembed.mp4").string();
        { std::ofstream fp(media2); fp << "original"; }
        std::string thumb2 = (dir / "fakeembed.jpg").string();
        { std::ofstream fp(thumb2); fp << "jpg"; }
        CliOptions eopts;
        eopts.embed_subs = true;
        eopts.embed_thumbnail = true;
        SidecarFiles efiles;
        efiles.subtitles.push_back(
            {"en", "vtt", (dir / "sec.en.vtt").string()});
        efiles.thumbnail = thumb2;
        CHECK_EQ(embed_sidecars(media2, efiles, eopts, out, err), 0);
        CHECK_EQ(read_file(media2), "converted");
        CHECK_EQ(read_file(victim), "keep-me");
        CHECK_EQ(count_whitelist(), 3u);
        // Thumbnail input is a single image, not a sequence.
        CHECK(read_file(log).find("-pattern_type none -i") !=
              std::string::npos);
        // ffmpeg runs outside the download directory (a
        // planted ffmpeg/config there is never picked up) and
        // with stdin at EOF, never the terminal.
        std::string log_text = read_file(log);
        CHECK(log_text.find("stdin=eof") != std::string::npos);
        CHECK(log_text.find("cwd=" + dir.string()) ==
              std::string::npos);
        CHECK(log_text.find("cwd=") != std::string::npos);

        setenv("PATH", saved_path.c_str(), 1);
    }

    // ---- image2 extensions + restrictive umask ----
    {
        // Fake ffmpeg records argv and creates its output.
        fs::path fakebin = dir / "fakebin2";
        fs::create_directories(fakebin);
        std::string log = (dir / "ffmpeg-args2.log").string();
        {
            std::ofstream fp(fakebin / "ffmpeg");
            fp << "#!/bin/sh\necho \"$@\" >> \"" << log
               << "\"\nfor a in \"$@\"; do last=\"$a\"; done\n"
                  "printf converted > \"$last\"\n";
        }
        fs::permissions(fakebin / "ffmpeg", fs::perms::owner_all,
                        fs::perm_options::add);
        const char* old_path = std::getenv("PATH");
        std::string saved_path = old_path ? old_path : "";
        setenv("PATH", (fakebin.string() + ":" + saved_path).c_str(), 1);
        std::ostringstream out, err;

        // Converting a thumbnail to .exr: the image2 muxer
        // must get -update 1, or a pattern directory in the
        // output path expands ("frame%03d/out.exr") and
        // multi-frame inputs spawn siblings. dpx/jls and
        // the rest of the image2 list behave the same.
        for (const char* ext : {"exr", "dpx", "jls"}) {
            fs::remove(log, ec);
            CliOptions topts;
            topts.write_thumbnail = true;
            topts.convert_thumbnails = ext;
            topts.force_overwrites = true;
            SidecarFiles tfiles;
            std::string media_name =
                (dir / (std::string("conv-") + ext + ".mp4")).string();
            CHECK_EQ(write_sidecars(info, media_name, topts,
                                    fixture_deps(), out, err, &tfiles),
                     0);
            CHECK(tfiles.thumbnail.size() > 4 &&
                  tfiles.thumbnail.substr(
                      tfiles.thumbnail.size() - 4) ==
                      std::string(".") + ext);
            CHECK(read_file(log).find("-update 1") !=
                  std::string::npos);
        }

        // Embedding an .exr thumbnail: forced image2 with
        // -pattern_type none, like .jpg.
        {
            fs::remove(log, ec);
            std::string media2 = (dir / "exrembed.mkv").string();
            { std::ofstream fp(media2); fp << "original"; }
            std::string thumb2 = (dir / "img%03d.exr").string();
            { std::ofstream fp(thumb2); fp << "exr"; }
            CliOptions eopts;
            eopts.embed_thumbnail = true;
            SidecarFiles efiles;
            efiles.thumbnail = thumb2;
            CHECK_EQ(embed_sidecars(media2, efiles, eopts, out, err),
                     0);
            CHECK(read_file(log).find("-pattern_type none -i") !=
                  std::string::npos);
        }

        // EmbedThumbnail container/conversion判定 (upstream
        // EmbedThumbnailPP): m4v is supported; outside mkv/mka
        // jpg/jpeg/png are kept as-is (png is NOT re-encoded to
        // jpg) and other formats convert to png first; mkv/mka
        // attach the original format with no conversion.
        {
            auto count_calls = [&]() {
                std::string text = read_file(log);
                return (int)std::count(text.begin(), text.end(), '\n');
            };
            struct Case {
                const char* media;
                const char* thumb;
                int calls;  // conversion call + embed call
                const char* needle;
            };
            for (const Case& c : {Case{"case1.m4v", "case1.png", 1, "case1.png"},
                                  Case{"case2.mp4", "case2.webp", 2, ".embed-thumb"},
                                  Case{"case3.flac", "case3.webp", 2, ".embed-thumb"},
                                  Case{"case4.mkv", "case4.webp", 1, "case4.webp"},
                                  Case{"case5.mp3", "case5.png", 1, "case5.png"}}) {
                fs::remove(log, ec);
                std::string media2 = (dir / c.media).string();
                { std::ofstream fp(media2); fp << "original"; }
                std::string thumb2 = (dir / c.thumb).string();
                { std::ofstream fp(thumb2); fp << "img"; }
                CliOptions eopts;
                eopts.embed_thumbnail = true;
                SidecarFiles efiles;
                efiles.thumbnail = thumb2;
                std::ostringstream out3, err3;
                CHECK_EQ(embed_sidecars(media2, efiles, eopts, out3, err3), 0);
                CHECK_EQ(count_calls(), c.calls);
                std::string text = read_file(log);
                CHECK(text.find(c.needle) != std::string::npos);
                if (c.calls == 2)
                    CHECK(text.find(".png") != std::string::npos);
                CHECK(text.find(".embed-thumb.jpg") == std::string::npos);
            }
        }

        // Restrictive umask: mkdir(0700) alone leaves the
        // private temp dir at 0500 (0277) or 0000 (0777),
        // which the exact-mode check refused, failing every
        // conversion; the claimed temp likewise lost owner
        // write. Both are chmod-ed back, so embedding still
        // succeeds. Inputs are created before the umask is
        // tightened, as a download would have been.
        for (mode_t mask : {mode_t(0277), mode_t(0777)}) {
            // Recreate the subtitle input each round: a
            // successful embed without --write-subs deletes
            // it, and a missing subtitle is skipped
            // (EmbedSubtitle upstream order), embedding
            // nothing and never calling ffmpeg.
            { std::ofstream fp(dir / "sec.en.vtt");
              fp << "WEBVTT\n\n00:00.000 --> 00:01.000\nhello\n"; }
            std::string media2 =
                (dir / ("umask" + std::to_string(mask) + ".mkv"))
                    .string();
            { std::ofstream fp(media2); fp << "original"; }
            CliOptions eopts;
            eopts.embed_subs = true;
            SidecarFiles efiles;
            efiles.subtitles.push_back(
                {"en", "vtt", (dir / "sec.en.vtt").string()});
            mode_t old_mask = ::umask(mask);
            int rc = embed_sidecars(media2, efiles, eopts, out, err);
            ::umask(old_mask);
            if (rc != 0)
                std::printf("umask %o embed rc=%d err=%s log=%s\n",
                            static_cast<unsigned>(mask), rc,
                            err.str().c_str(),
                            read_file(log).c_str());
            CHECK_EQ(rc, 0);
            CHECK_EQ(read_file(media2), "converted");
        }

        setenv("PATH", saved_path.c_str(), 1);
    }
#endif

    // Pattern-named media is refused for embedding (image2
    // sequence expansion), before ffmpeg ever runs.
    {
        std::string pmedia = (dir / "img%03d.mp4").string();
        { std::ofstream fp(pmedia); fp << "x"; }
        std::string pthumb = (dir / "img%03d.jpg").string();
        { std::ofstream fp(pthumb); fp << "x"; }
        CliOptions popts;
        popts.embed_thumbnail = true;
        SidecarFiles pfiles;
        pfiles.thumbnail = pthumb;
        std::ostringstream out, err;
        CHECK_EQ(embed_sidecars(pmedia, pfiles, popts, out, err), 1);
        CHECK(err.str().find("image-sequence pattern") !=
              std::string::npos);
        // Pattern thumbnail in a format not forced through
        // image2 (jxl/heic into mkv, no conversion first)
        // is refused the same way.
        for (const char* ext : {"jxl", "heic", "heif"}) {
            std::string media2 = (dir / "plain.mkv").string();
            { std::ofstream fp(media2); fp << "x"; }
            std::string thumb2 =
                (dir / (std::string("img%03d.") + ext)).string();
            { std::ofstream fp(thumb2); fp << "x"; }
            SidecarFiles efiles;
            efiles.thumbnail = thumb2;
            std::ostringstream out2, err2;
            CHECK_EQ(embed_sidecars(media2, efiles, popts, out2,
                                    err2),
                     1);
            CHECK(err2.str().find("image-sequence pattern") !=
                  std::string::npos);
        }
    }


    // ---- subtitle dependency resolution / selection parity ----
    {
        // effective_write_subs: all/embed promote unless auto.
        auto eff = [](bool w, bool a, bool all, bool emb) {
            CliOptions o;
            o.write_subs = w; o.write_auto_subs = a;
            o.all_subs = all; o.embed_subs = emb;
            return effective_write_subs(o);
        };
        CHECK(!eff(false, false, false, false));
        CHECK(eff(true, true, false, false));
        CHECK(eff(false, false, true, false));    // --all-subs alone
        CHECK(eff(false, false, false, true));    // --embed-subs alone
        CHECK(!eff(false, true, false, true));    // embed+auto: auto only
        CHECK(!eff(false, true, true, false));    // all+auto: auto only
        CHECK(eff(false, false, true, true));     // all+embed
        CHECK(!eff(false, true, true, true));     // all+embed+auto

        // --sleep-subtitles / --convert-subs parse validation.
        auto rs = parse_cli_args({"--sleep-subtitles", "2.5",
                                  "https://a.example/"});
        CHECK(rs.options && rs.options->sleep_interval_subtitles == 2.5);
        CHECK(!parse_cli_args({"--sleep-subtitles", "-1",
                               "https://a.example/"}).options);
        CHECK(!parse_cli_args({"--sleep-subtitles", "abc",
                               "https://a.example/"}).options);
        for (const char* bad : {"SRT", "None", "bogus"})
            CHECK(!parse_cli_args({"--convert-subs", bad,
                                   "https://a.example/"}).options);
        for (const char* good : {"srt", "none", "ass", "lrc", "vtt"})
            CHECK(parse_cli_args({"--convert-subs", good,
                                  "https://a.example/"}).options);

        auto info_with = [](std::vector<std::string> manual,
                            std::vector<std::string> automatic) {
            Value inf = Value::object({{"id", Value("v")}});
            Value subs = Value::object({});
            for (auto& lang : manual)
                subs.set(lang, Value::array({sub_entry(
                    "vtt", "https://x/manual-" + lang + ".vtt")}));
            inf.set("subtitles", subs);
            Value caps = Value::object({});
            for (auto& lang : automatic)
                caps.set(lang, Value::array({sub_entry(
                    "vtt", "https://x/auto-" + lang + ".vtt")}));
            inf.set("automatic_captions", caps);
            return inf;
        };
        auto pick_lang = [&](const Value& inf, CliOptions o,
                             const std::string& name) {
            o.force_overwrites = true;
            std::ostringstream oout, oerr;
            SidecarFiles f;
            CHECK_EQ(write_sidecars(inf, (dir / name).string(), o,
                                    fixture_deps(), oout, oerr, &f), 0);
            return f.subtitles.empty() ? std::string()
                                       : f.subtitles[0].lang;
        };
        CliOptions w; w.write_subs = true;
        // Default chain is case-sensitive startswith('en').
        CHECK_EQ(pick_lang(info_with({"en-US", "en"}, {}), w, "c1.mp4"),
                 "en");
        CHECK_EQ(pick_lang(info_with({"ja", "eng"}, {}), w, "c2.mp4"),
                 "eng");
        CHECK_EQ(pick_lang(info_with({"ja", "EN-US"}, {}), w, "c3.mp4"),
                 "ja");
        CliOptions wa; wa.write_subs = true; wa.write_auto_subs = true;
        CHECK_EQ(pick_lang(info_with({"fr"}, {"en"}), wa, "c4.mp4"), "en");
        CliOptions ao; ao.write_auto_subs = true;
        CHECK_EQ(pick_lang(info_with({}, {"ja", "en-US"}), ao, "c5.mp4"),
                 "en-US");

        // --all-subs alone writes all manual subtitles.
        {
            CliOptions o; o.all_subs = true; o.force_overwrites = true;
            CHECK(sidecars_requested(o));
            std::ostringstream oout, oerr;
            SidecarFiles f;
            CHECK_EQ(write_sidecars(info, (dir / "all.mp4").string(), o,
                                    fixture_deps(), oout, oerr, &f), 0);
            CHECK_EQ(f.subtitles.size(), 2u);  // manual en + ja
        }
        // --embed-subs + --write-auto-subs: automatic only.
        {
            CliOptions o; o.embed_subs = true; o.write_auto_subs = true;
            o.sub_langs = {"all"}; o.force_overwrites = true;
            std::map<std::string, std::string> fetched;
            std::ostringstream oout, oerr;
            SidecarFiles f;
            CHECK_EQ(write_sidecars(info, (dir / "ea.mp4").string(), o,
                                    fixture_deps(&fetched), oout, oerr,
                                    &f), 0);
            CHECK_EQ(f.subtitles.size(), 2u);  // auto en + de, no ja
            CHECK(fetched.count("https://x/auto-en.vtt"));
            CHECK(!fetched.count("https://x/ja.vtt"));
        }
        // --sub-format exact match: 'SRT', ' srt' and '' warn + best.
        for (const char* query : {"SRT", " srt", ""}) {
            CliOptions o; o.write_subs = true; o.sub_format = query;
            o.force_overwrites = true;
            std::ostringstream oout, oerr;
            SidecarFiles f;
            CHECK_EQ(write_sidecars(info, (dir / "fmt.mp4").string(), o,
                                    fixture_deps(), oout, oerr, &f), 0);
            CHECK_EQ(f.subtitles.size(), 1u);
            CHECK_EQ(f.subtitles[0].ext, "vtt");
            CHECK(oerr.str().find("no subtitle format matching") !=
                  std::string::npos);
        }
        // --sleep-subtitles applies to a real download only.
        {
            CliOptions o; o.write_subs = true;
            // 0.6s sleep vs a 0.3s no-sleep bound: the old
            // 0.3/0.25 pairing left only 50ms of scheduling
            // slack, which a loaded parallel ctest (macOS CI
            // runs 3 jobs on 3 CPUs) can eat on the reuse path
            // even though no sleep happened there.
            o.sleep_interval_subtitles = 0.6; o.force_overwrites = true;
            std::ostringstream oout, oerr;
            SidecarFiles f;
            auto t0 = std::chrono::steady_clock::now();
            CHECK_EQ(write_sidecars(info, (dir / "sleep.mp4").string(), o,
                                    fixture_deps(), oout, oerr, &f), 0);
            double secs = std::chrono::duration<double>(
                              std::chrono::steady_clock::now() - t0)
                              .count();
            CHECK(secs >= 0.5);
            // Already-present file: no sleep.
            o.force_overwrites = false;
            std::ostringstream oout2, oerr2;
            SidecarFiles f2;
            t0 = std::chrono::steady_clock::now();
            CHECK_EQ(write_sidecars(info, (dir / "sleep.mp4").string(), o,
                                    fixture_deps(), oout2, oerr2, &f2), 0);
            secs = std::chrono::duration<double>(
                       std::chrono::steady_clock::now() - t0)
                       .count();
            CHECK(secs < 0.3);
        }
    }
#if defined(__unix__) || defined(__APPLE__)
    if (have_ffmpeg()) {
        // Embed deletes the subtitle file unless --write-subs.
        for (bool keep : {false, true}) {
            std::string media2 =
                (dir / (keep ? "keep.mp4" : "drop.mp4")).string();
            std::string cmd =
                "ffmpeg -y -loglevel error -f lavfi -i "
                "testsrc=duration=1:size=64x64:rate=10 "
                "-c:v libx264 -pix_fmt yuv420p '" + media2 + "'";
            CHECK_EQ(std::system(cmd.c_str()), 0);
            std::string sub2 = (dir / (keep ? "keep.en.vtt"
                                            : "drop.en.vtt")).string();
            { std::ofstream fp(sub2);
              fp << "WEBVTT\n\n00:00.000 --> 00:01.000\nhello\n"; }
            CliOptions o; o.embed_subs = true; o.write_subs = keep;
            SidecarFiles f;
            f.subtitles.push_back({"en", "vtt", sub2});
            std::ostringstream oout, oerr;
            CHECK_EQ(embed_sidecars(media2, f, o, oout, oerr), 0);
            CHECK_EQ(fs::exists(sub2), keep);
        }
    }
#endif

#if defined(__unix__) || defined(__APPLE__)
    // ---- EmbedSubtitle decision parity (oracle: upstream
    // FFmpegEmbedSubtitlePP on the pinned yt-dlp) ----
    {
        // Fake ffmpeg logs one argv element per line, so a
        // hostile track name can be checked to stay a single
        // element, and creates its output (last argument).
        fs::path fakebin = dir / "fakebin3";
        fs::create_directories(fakebin);
        std::string log = (dir / "ffmpeg-args3.log").string();
        {
            std::ofstream fp(fakebin / "ffmpeg");
            fp << "#!/bin/sh\nprintf '%s\\n' \"$@\" >> \"" << log
               << "\"\nfor a in \"$@\"; do last=\"$a\"; done\n"
                  "printf converted > \"$last\"\n";
        }
        fs::permissions(fakebin / "ffmpeg", fs::perms::owner_all,
                        fs::perm_options::add);
        const char* old_path = std::getenv("PATH");
        std::string saved_path = old_path ? old_path : "";
        setenv("PATH", (fakebin.string() + ":" + saved_path).c_str(), 1);
        auto has_line = [&](const std::string& want) {
            std::istringstream ss(read_file(log));
            std::string line;
            while (std::getline(ss, line))
                if (line == want) return true;
            return false;
        };
        auto count_in = [](const std::string& text,
                           const std::string& needle) {
            size_t n = 0, pos = 0;
            while ((pos = text.find(needle, pos)) !=
                   std::string::npos) {
                ++n;
                pos += needle.size();
            }
            return n;
        };
        auto mkfile = [&](const std::string& name) {
            std::string p = (dir / name).string();
            std::ofstream fp(p);
            fp << "x";
            return p;
        };
        CliOptions eopts;
        eopts.embed_subs = true;

        // webm: only WebVTT embeds; srt/ass are skipped with a
        // single warning, not converted. No -c:s (codec copy),
        // existing subtitles dropped via -map -0:s, data and
        // unknown streams dropped, full ISO 639 map (fi->fin),
        // name -> handler_name + title.
        {
            fs::remove(log, ec);
            std::string media2 = mkfile("dec.webm");
            SidecarFiles efiles;
            efiles.subtitles.push_back(
                {"fi", "vtt", mkfile("dec.fi.vtt"), "Finnish"});
            efiles.subtitles.push_back(
                {"ja", "srt", mkfile("dec.ja.srt"), "Japanese"});
            efiles.subtitles.push_back(
                {"de", "ass", mkfile("dec.de.ass"), ""});
            std::ostringstream out, err;
            CHECK_EQ(embed_sidecars(media2, efiles, eopts, out, err),
                     0);
            CHECK_EQ(count_in(err.str(), "Only WebVTT"), 1u);
            CHECK(has_line("-dn"));
            CHECK(has_line("-ignore_unknown"));
            CHECK(has_line("-0:s"));
            CHECK(!has_line("-c:s"));
            CHECK(has_line("language=fin"));
            CHECK(has_line("handler_name=Finnish"));
            CHECK(has_line("title=Finnish"));
            CHECK(read_file(log).find("dec.ja.srt") ==
                  std::string::npos);
            CHECK(read_file(log).find("dec.de.ass") ==
                  std::string::npos);
            // No subtitle disposition is forced upstream.
            CHECK(read_file(log).find("-disposition:s") ==
                  std::string::npos);
        }
        // webm with no embeddable track: no ffmpeg run at all,
        // media untouched, still success.
        {
            fs::remove(log, ec);
            std::string media2 = mkfile("dec2.webm");
            SidecarFiles efiles;
            efiles.subtitles.push_back(
                {"en", "srt", mkfile("dec2.en.srt"), ""});
            std::ostringstream out, err;
            CHECK_EQ(embed_sidecars(media2, efiles, eopts, out, err),
                     0);
            CHECK(!fs::exists(log));
            CHECK_EQ(read_file(media2), "x");
            CHECK(err.str().find("Only WebVTT") != std::string::npos);
        }
        // mp4 + ass: embeds as mov_text, warns exactly once
        // for two ass tracks.
        {
            fs::remove(log, ec);
            std::string media2 = mkfile("dec.mp4");
            SidecarFiles efiles;
            efiles.subtitles.push_back(
                {"en", "ass", mkfile("dec.en.ass"), ""});
            efiles.subtitles.push_back(
                {"ja", "ass", mkfile("dec.ja.ass"), ""});
            std::ostringstream out, err;
            CHECK_EQ(embed_sidecars(media2, efiles, eopts, out, err),
                     0);
            CHECK_EQ(count_in(err.str(), "ASS subtitles"), 1u);
            CHECK(has_line("-c:s"));
            CHECK(has_line("mov_text"));
            CHECK(has_line("language=eng"));
            CHECK(has_line("language=jpn"));
            CHECK(read_file(log).find("handler_name") ==
                  std::string::npos);
        }
        // mkv: a missing track is skipped with a warning, the
        // rest embed; language fallback and first-two-chars
        // mapping match upstream (fil->fin, tl->tgl, iw->heb,
        // und->und, x-klingon verbatim); a hostile name stays
        // one argv element.
        {
            fs::remove(log, ec);
            std::string media2 = mkfile("dec.mkv");
            SidecarFiles efiles;
            efiles.subtitles.push_back(
                {"en", "vtt", (dir / "dec.missing.vtt").string(), ""});
            efiles.subtitles.push_back(
                {"fil", "vtt", mkfile("dec.fil.vtt"),
                 "-metadata:s:s:9 language=hax"});
            efiles.subtitles.push_back(
                {"tl", "srt", mkfile("dec.tl.srt"), ""});
            efiles.subtitles.push_back(
                {"iw", "srt", mkfile("dec.iw.srt"), ""});
            efiles.subtitles.push_back(
                {"und", "srt", mkfile("dec.und.srt"), ""});
            efiles.subtitles.push_back(
                {"x-klingon", "srt", mkfile("dec.x.srt"), ""});
            std::ostringstream out, err;
            CHECK_EQ(embed_sidecars(media2, efiles, eopts, out, err),
                     0);
            CHECK(err.str().find("Skipping embedding en subtitle "
                                 "because the file is missing") !=
                  std::string::npos);
            CHECK(has_line("language=fin"));
            CHECK(has_line("language=tgl"));
            CHECK(has_line("language=heb"));
            CHECK(has_line("language=und"));
            CHECK(has_line("language=x-klingon"));
            CHECK(has_line(
                "handler_name=-metadata:s:s:9 language=hax"));
            CHECK(!has_line("language=hax"));
            CHECK(!has_line("-metadata:s:s:9"));
            CHECK(!has_line("-c:s"));  // mkv: subtitle codec copy
        }
        // Unsupported container: no ffmpeg run, success.
        {
            fs::remove(log, ec);
            std::string media2 = mkfile("dec.avi");
            SidecarFiles efiles;
            efiles.subtitles.push_back(
                {"en", "vtt", mkfile("dec.avi.en.vtt"), ""});
            std::ostringstream out, err;
            CHECK_EQ(embed_sidecars(media2, efiles, eopts, out, err),
                     0);
            CHECK(!fs::exists(log));
            CHECK_EQ(read_file(media2), "x");
        }
        setenv("PATH", saved_path.c_str(), 1);

        if (have_ffmpeg()) {
            // Real webm: embed, then embed again -- the first
            // subtitle is replaced (-map -0:s), not duplicated.
            std::string webm = (dir / "reembed.webm").string();
            std::string cmd =
                "ffmpeg -y -loglevel error -f lavfi -i "
                "testsrc=duration=1:size=128x72:rate=10 -f lavfi "
                "-i sine=duration=1 -c:v libvpx-vp9 -b:v 200k "
                "-c:a libopus '" +
                webm + "'";
            CHECK_EQ(std::system(cmd.c_str()), 0);
            auto vtt = [&](const std::string& name) {
                std::string p = (dir / name).string();
                std::ofstream fp(p);
                fp << "WEBVTT\n\n00:00.000 --> 00:01.000\nhello\n";
                return p;
            };
            for (const char* lang : {"en", "ja"}) {
                SidecarFiles efiles;
                efiles.subtitles.push_back(
                    {lang, "vtt",
                     vtt(std::string("reembed.") + lang + ".vtt"),
                     ""});
                std::ostringstream out, err;
                CHECK_EQ(
                    embed_sidecars(webm, efiles, eopts, out, err), 0);
            }
            std::string probe = "ffprobe -v error -show_entries "
                                "stream=codec_type,codec_name:"
                                "stream_tags=language -of csv '" +
                                webm + "' > '" +
                                (dir / "reembed-probe.txt").string() +
                                "'";
            CHECK_EQ(std::system(probe.c_str()), 0);
            std::string probe_out =
                read_file((dir / "reembed-probe.txt").string());
            CHECK_EQ(count_in(probe_out, "subtitle"), 1u);
            CHECK(probe_out.find("webvtt") != std::string::npos);
            CHECK(probe_out.find("jpn") != std::string::npos);

            // Real mkv + srt: codec copy (subrip), language and
            // title tags land.
            std::string mkv = (dir / "dec-real.mkv").string();
            cmd = "ffmpeg -y -loglevel error -f lavfi -i "
                  "testsrc=duration=1:size=128x72:rate=10 -c:v "
                  "libx264 -pix_fmt yuv420p '" +
                  mkv + "'";
            CHECK_EQ(std::system(cmd.c_str()), 0);
            std::string srt = (dir / "dec-real.fi.srt").string();
            { std::ofstream fp(srt);
              fp << "1\n00:00:00,000 --> 00:00:01,000\nhello\n"; }
            SidecarFiles efiles;
            efiles.subtitles.push_back({"fi", "srt", srt, "Finnish"});
            std::ostringstream out, err;
            CHECK_EQ(embed_sidecars(mkv, efiles, eopts, out, err), 0);
            probe = "ffprobe -v error -show_entries "
                    "stream=codec_type,codec_name:"
                    "stream_tags=language,title -of csv '" +
                    mkv + "' > '" +
                    (dir / "dec-real-probe.txt").string() + "'";
            CHECK_EQ(std::system(probe.c_str()), 0);
            probe_out = read_file((dir / "dec-real-probe.txt").string());
            CHECK(probe_out.find("subrip") != std::string::npos);
            CHECK(probe_out.find("fin") != std::string::npos);
            CHECK(probe_out.find("Finnish") != std::string::npos);
        }
    }
#endif

    // ---- youtube_live_chat_replay subtitle: FD loop, not a plain
    // fetch of the watch-page URL (which used to save HTML as .json)
    {
        Value inf = Value::object({{"id", Value("vid1")}});
        Value entry = Value::object({
            {"url", Value("https://www.youtube.com/watch?v=vid1"
                          "&bpctr=9999999999&has_verified=1")},
            {"video_id", Value("vid1")},
            {"ext", Value("json")},
            {"protocol", Value("youtube_live_chat_replay")},
        });
        Value subs = Value::object({});
        subs.set("live_chat", Value::array({entry}));
        inf.set("subtitles", subs);
        CliDeps deps;
        std::vector<std::string> fetched_urls;
        std::vector<std::string> posted_bodies;
        deps.fetch = [&](const FetchRequest& req)
            -> std::optional<FetchResult> {
            fetched_urls.push_back(req.url);
            if (req.data) posted_bodies.push_back(*req.data);
            FetchResult res;
            res.final_url = req.url;
            if (req.url.find("watch?v=") != std::string::npos) {
                res.content =
                    "<script>var ytInitialData = {\"contents\":"
                    "{\"twoColumnWatchNextResults\":{\"conversationBar\":"
                    "{\"liveChatRenderer\":{\"continuations\":"
                    "[{\"reloadContinuationData\":"
                    "{\"continuation\":\"TOK0\"}}]}}}}};"
                    "ytcfg.set({\"INNERTUBE_API_KEY\":\"TESTKEY\","
                    "\"INNERTUBE_CONTEXT\":{\"client\":"
                    "{\"visitorData\":\"VD1\"}}});</script>";
            } else if (req.url.find("youtube.com/live_chat_replay?") !=
                       std::string::npos) {
                res.content =
                    "{\"continuationContents\":{\"liveChatContinuation\":"
                    "{\"actions\":[{\"replayChatItemAction\":"
                    "{\"videoOffsetTimeMsec\":\"1000\"}}],"
                    "\"continuations\":"
                    "[{\"liveChatReplayContinuationData\":"
                    "{\"continuation\":\"TOK1\"}}]}}}";
            } else if (req.url.find("get_live_chat_replay") !=
                       std::string::npos) {
                res.content =
                    "{\"continuationContents\":{\"liveChatContinuation\":"
                    "{\"actions\":[{\"replayChatItemAction\":"
                    "{\"videoOffsetTimeMsec\":\"2000\"}}]}}}";
            } else {
                return std::nullopt;
            }
            return res;
        };
        // Plain sidecar fetch must not be used for this protocol.
        deps.download_file = [](const std::string&,
                                const std::map<std::string, std::string>&,
                                const std::string&,
                                const std::function<void(std::int64_t,
                                                         std::int64_t)>&) {
            return std::optional<std::int64_t>(std::nullopt);
        };
        CliOptions opts;
        opts.write_subs = true;
        opts.sub_langs = {"live_chat"};
        opts.force_overwrites = true;
        std::ostringstream out, err;
        SidecarFiles files;
        int rc = write_sidecars(inf, media, opts, deps, out, err, &files);
        CHECK_EQ(rc, 0);
        CHECK_EQ(files.subtitles.size(), 1u);
        CHECK_EQ(files.subtitles[0].lang, "live_chat");
        CHECK_EQ(files.subtitles[0].ext, "json");
        std::string content = read_file(files.subtitles[0].path);
        CHECK(content.find("\"videoOffsetTimeMsec\": \"1000\"") !=
              std::string::npos);
        CHECK(content.find("\"videoOffsetTimeMsec\": \"2000\"") !=
              std::string::npos);
        CHECK(content.find("ytInitialData") == std::string::npos);
        CHECK_EQ(fetched_urls.size(), 3u);
        CHECK_EQ(posted_bodies.size(), 1u);
        CHECK(posted_bodies[0].find("\"continuation\": \"TOK1\"") !=
              std::string::npos);
    }

    fs::remove_all(dir, ec);
    return test_finish("cli_sidecars");
}
