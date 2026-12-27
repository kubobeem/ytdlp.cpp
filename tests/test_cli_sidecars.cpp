// Tests for src/cli_sidecars.{hpp,cpp}: subtitle/thumbnail
// selection, sidecar writing, conversion and embedding, plus the
// CLI option parsing for those flags and the login refusal.
// Fixture deps only; ffmpeg is used when present (embed/convert
// checks are skipped without it).
#include "cli_sidecars.hpp"

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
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
                      {"--video-password", "x", "https://a/"}}) {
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
        CHECK(fs::exists(files.subtitles[0].path));
        CHECK(read_file(files.subtitles[0].path).rfind("WEBVTT", 0) == 0);
        // Largest thumbnail wins, extension from the URL.
        CHECK_EQ(files.thumbnail,
                 (dir / "Sample [vid1].webp").string());
        CHECK(fetched.count("https://x/t1.webp"));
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
        CHECK(files.thumbnails[0].find(".0.jpg") != std::string::npos);
        CHECK(files.thumbnails[1].find(".1.webp") != std::string::npos);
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
        // Cover art stream (mjpeg) present alongside the video.
        CHECK(probe_out.find("mjpeg") != std::string::npos);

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

        // Subtitle conversion: one input, whitelisted.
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
        CHECK_EQ(read_file(cfiles.subtitles[0].path), "converted");
        CHECK_EQ(count_whitelist(), 1u);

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

        // Restrictive umask: mkdir(0700) alone leaves the
        // private temp dir at 0500 (0277) or 0000 (0777),
        // which the exact-mode check refused, failing every
        // conversion; the claimed temp likewise lost owner
        // write. Both are chmod-ed back, so embedding still
        // succeeds. Inputs are created before the umask is
        // tightened, as a download would have been.
        for (mode_t mask : {mode_t(0277), mode_t(0777)}) {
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

    fs::remove_all(dir, ec);
    return test_finish("cli_sidecars");
}
