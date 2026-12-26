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
    }
#endif

    fs::remove_all(dir, ec);
    return test_finish("cli_sidecars");
}
