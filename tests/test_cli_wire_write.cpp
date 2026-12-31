// Tests for src/cli_wire_write.{hpp,cpp}: the 20 metadata-write
// long forms that were "unknown option" in the real CLI, their
// dependent-option semantics, extractor-param forwarding, and
// the .description/.info.json/shortcut writers.
#include "cli.hpp"
#include "cli_wire_write.hpp"

#include <filesystem>
#include <fstream>
#include <sstream>

#include "test_common.hpp"

using namespace ytdlp;
namespace fs = std::filesystem;

namespace {
std::string read_file(const std::string& path) {
    std::ifstream fp(path, std::ios::binary);
    std::stringstream ss;
    ss << fp.rdbuf();
    return ss.str();
}
bool contains(const std::string& s, const std::string& needle) {
    return s.find(needle) != std::string::npos;
}
Value sample_info() {
    Value info = Value::object(
        {{"id", Value("vid1")},
         {"title", Value("Sample")},
         {"description", Value("hello\nworld")},
         {"webpage_url", Value("https://example.com/watch?v=1&x=2")},
         {"filepath", Value("/private/path.mp4")},
         {"__internal", Value("secret-internal")}});
    info.set("http_headers",
             Value::object({{"Authorization", Value("Bearer nope")}}));
    info.set("formats", Value::array({Value::object(
                             {{"format_id", Value("18")},
                              {"http_headers", Value::object(
                                                   {{"Cookie", Value("a=b")}})}})}));
    return info;
}
}  // namespace

int main() {
    // --- parsing: every assigned long form is accepted ---
    {
        auto r = parse_cli_args(
            {"--write-description", "--write-info-json",
             "--write-playlist-metafiles", "--clean-info-json",
             "--write-comments", "--write-link", "--write-url-link",
             "--write-webloc-link", "--write-desktop-link",
             "https://example.com/v"});
        CHECK(r.options.has_value());
        CHECK(r.options->write.write_description);
        CHECK(r.options->write.write_info_json.value_or(false));
        CHECK(r.options->write.allow_playlist_files);
        CHECK(r.options->write.clean_infojson);
        CHECK(r.options->write.get_comments);
        CHECK(r.options->write.write_link);
        CHECK(r.options->write.write_url_link);
        CHECK(r.options->write.write_webloc_link);
        CHECK(r.options->write.write_desktop_link);
    }
    {
        // Negations / aliases, last one wins.
        auto r = parse_cli_args(
            {"--write-description", "--no-write-description",
             "--write-info-json", "--no-write-info-json",
             "--no-write-playlist-metafiles", "--clean-infojson",
             "--no-clean-infojson", "--get-comments",
             "--no-get-comments", "--no-write-comments",
             "--write-annotations", "--no-write-annotations",
             "https://example.com/v"});
        CHECK(r.options.has_value());
        CHECK(!r.options->write.write_description);
        CHECK(r.options->write.write_info_json.has_value() &&
              !*r.options->write.write_info_json);
        CHECK(!r.options->write.allow_playlist_files);
        CHECK(!r.options->write.clean_infojson);
        CHECK(!r.options->write.get_comments);
        CHECK_EQ(r.options->write.deprecated.size(), size_t{2});
        auto r2 = parse_cli_args({"--no-clean-info-json",
                                  "--clean-info-json",
                                  "https://example.com/v"});
        CHECK(r2.options->write.clean_infojson);
    }
    // Flag given a value is an explicit error, not silently eaten.
    CHECK(!parse_cli_args({"--write-info-json=x",
                           "https://example.com/v"})
               .options.has_value());

    // --- dependent options (upstream __init__.py) ---
    {
        // --write-comments implies --write-info-json...
        auto r = parse_cli_args({"--write-comments",
                                 "https://example.com/v"});
        CHECK(r.options->write.write_info_json.value_or(false));
        // ...unless explicitly disabled, or only dumping JSON.
        auto r2 = parse_cli_args({"--write-comments",
                                  "--no-write-info-json",
                                  "https://example.com/v"});
        CHECK(!r2.options->write.write_info_json.value_or(true));
        auto r3 = parse_cli_args({"-j", "--write-comments",
                                  "https://example.com/v"});
        CHECK(!r3.options->write.write_info_json.value_or(false));
        auto r4 = parse_cli_args({"-j", "--print-json",
                                  "--write-comments",
                                  "https://example.com/v"});
        CHECK(r4.options->write.write_info_json.value_or(false));
        // --all-subs alone now reaches the subtitle consumer.
        auto r5 = parse_cli_args({"--all-subs",
                                  "https://example.com/v"});
        CHECK(r5.options->write_subs);
        auto r6 = parse_cli_args({"--all-subs", "--write-auto-subs",
                                  "https://example.com/v"});
        CHECK(!r6.options->write_subs && r6.options->write_auto_subs);
    }

    // --- params forwarding (subs/thumbs/comments gating) ---
    {
        auto r = parse_cli_args(
            {"--write-subs", "--write-auto-subs", "--sub-langs",
             "en,ja", "--sub-format", "srt/best",
             "--write-all-thumbnails", "--write-comments",
             "--write-description", "https://example.com/v"});
        Value params = Value::object({});
        apply_write_params(*r.options, params);
        CHECK(params.find("writesubtitles")->truthy());
        CHECK(params.find("writeautomaticsub")->truthy());
        CHECK_EQ(params.find("subtitleslangs")->as_array().size(),
                 size_t{2});
        CHECK_EQ(params.find("subtitlesformat")->as_string(),
                 std::string("srt/best"));
        CHECK_EQ(params.find("writethumbnail")->as_string(),
                 std::string("all"));
        CHECK(params.find("getcomments")->truthy());
        CHECK(params.find("get_comments")->truthy());
        CHECK(params.find("writedescription")->truthy());
        CHECK(params.find("writeinfojson")->truthy());  // implied
        CHECK(params.find("clean_infojson")->truthy());
        CHECK(params.find("allow_playlist_files")->truthy());
    }

    // --- writers ---
    fs::path dir = fs::temp_directory_path() / "cli_wire_write_test";
    std::error_code ec;
    fs::remove_all(dir, ec);
    fs::create_directories(dir);
    std::string media = (dir / "Sample [vid1].mp4").string();
    {
        auto r = parse_cli_args(
            {"--write-description", "--write-info-json",
             "--write-url-link", "--write-webloc-link",
             "--write-desktop-link", "https://example.com/v"});
        std::ostringstream out, err;
        CHECK_EQ(write_metadata_files(sample_info(), media, *r.options,
                                      out, err),
                 0);
        std::string stem = (dir / "Sample [vid1]").string();
        CHECK_EQ(read_file(stem + ".description"),
                 std::string("hello\nworld"));
        std::string json = read_file(stem + ".info.json");
        CHECK(contains(json, "\"title\":\"Sample\""));
        CHECK(contains(json, "\"_type\":\"video\""));  // sanitize_info
        // clean (default): private keys dropped.
        CHECK(!contains(json, "filepath"));
        CHECK(!contains(json, "__internal"));
        // credentials stripped even though clean would keep headers.
        CHECK(!contains(json, "Authorization"));
        CHECK(!contains(json, "Bearer"));
        CHECK(!contains(json, "Cookie"));
        CHECK(contains(read_file(stem + ".url"),
                       "URL=https://example.com/watch?v=1&x=2"));
        CHECK(contains(read_file(stem + ".webloc"), "v=1&amp;x=2"));
        std::string desktop = read_file(stem + ".desktop");
        CHECK(contains(desktop, "Type=Link"));
        CHECK(contains(desktop, "Name=Sample\\s[vid1]"));
        // Existing shortcut is kept without --force-overwrites.
        {
            std::ofstream fp(stem + ".url", std::ios::binary);
            fp << "keepme";
        }
        std::ostringstream out2, err2;
        CHECK_EQ(write_metadata_files(sample_info(), media, *r.options,
                                      out2, err2),
                 0);
        CHECK_EQ(read_file(stem + ".url"), std::string("keepme"));
    }
    {
        // --no-clean-info-json keeps filepath, still strips creds.
        auto r = parse_cli_args({"--write-info-json",
                                 "--no-clean-info-json",
                                 "https://example.com/v"});
        std::ostringstream out, err;
        CHECK_EQ(write_metadata_files(sample_info(), media, *r.options,
                                      out, err),
                 0);
        std::string json =
            read_file((dir / "Sample [vid1].info.json").string());
        CHECK(contains(json, "filepath"));
        CHECK(!contains(json, "Authorization"));
    }
    {
        // No description / disallowed link URL: no file, no crash.
        Value info = Value::object(
            {{"id", Value("x")},
             {"webpage_url", Value("file:///etc/passwd")}});
        auto r = parse_cli_args({"--write-description", "--write-link",
                                 "https://example.com/v"});
        std::ostringstream out, err;
        CHECK_EQ(write_metadata_files(info, media, *r.options, out,
                                      err),
                 0);
        CHECK(contains(out.str(), "no video description"));
        CHECK(contains(err.str(), "internet shortcut"));
    }
#if defined(__unix__) || defined(__APPLE__)
    {
        // A planted symlink at the target is never written through.
        std::string victim = (dir / "victim.txt").string();
        { std::ofstream fp(victim); fp << "victim"; }
        std::string link = (dir / "Evil.description").string();
        fs::create_symlink(victim, link, ec);
        auto r = parse_cli_args({"--write-description",
                                 "https://example.com/v"});
        std::ostringstream out, err;
        CHECK_EQ(write_metadata_files(
                     sample_info(), (dir / "Evil.mp4").string(),
                     *r.options, out, err),
                 1);
        CHECK_EQ(read_file(victim), std::string("victim"));
    }
#endif
    {
        // Playlist metafiles: gated by --no-write-playlist-metafiles.
        Value pl = sample_info();
        pl.set("_type", Value("playlist"));
        auto r = parse_cli_args(
            {"--write-info-json", "--write-description", "-o",
             (dir / "%(title)s [%(id)s].%(ext)s").string(),
             "https://example.com/pl"});
        std::ostringstream out, err;
        CHECK_EQ(write_playlist_metafiles(pl, *r.options, out, err), 0);
        CHECK(contains(out.str(), "playlist metadata"));
        auto r2 = parse_cli_args(
            {"--write-info-json", "--no-write-playlist-metafiles",
             "-o", (dir / "%(title)s.%(ext)s").string(),
             "https://example.com/pl"});
        std::ostringstream out2, err2;
        CHECK_EQ(write_playlist_metafiles(pl, *r2.options, out2, err2),
                 0);
        CHECK(out2.str().empty());
    }
    fs::remove_all(dir, ec);
    return test_finish("cli_wire_write");
}
