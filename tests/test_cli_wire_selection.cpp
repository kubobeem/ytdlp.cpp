// Tests for playlist / video-selection CLI wiring
// (src/cli_wire_selection.{hpp,cpp} + parse/run hooks).
// Fixture fetchers only; no real site is contacted.
#include "cli.hpp"
#include "cli_wire_selection.hpp"

#include <filesystem>
#include <fstream>
#include <sstream>

#include "test_common.hpp"

using namespace ytdlp;

namespace {

std::vector<long long> indices_for(const std::string& spec, long long n) {
    CliSelectionOptions sel;
    sel.playlist_items = spec;
    return select_playlist_indices(sel, n);
}

bool eq(const std::vector<long long>& a,
        std::initializer_list<long long> b) {
    return a == std::vector<long long>(b);
}

}  // namespace

int main() {
    // ---- parse: value options, flags, short -I, overrides ----
    {
        auto r = parse_cli_args({"--playlist-items", "1,3-5",
                                 "--playlist-start", "2",
                                 "--playlist-end=-1", "--no-playlist",
                                 "--flat-playlist", "--lazy-playlist",
                                 "--max-downloads", "3",
                                 "--skip-playlist-after-errors", "2",
                                 "--min-filesize", "50k",
                                 "--no-write-playlist-metafiles",
                                 "https://a.example/"});
        CHECK(r.options.has_value());
        if (r.options) {
            const auto& s = r.options->selection;
            CHECK(s.playlist_items && *s.playlist_items == "1,3-5");
            CHECK(s.playlist_start == 2 && s.playlist_start_set);
            CHECK(s.playlist_end && *s.playlist_end == -1);
            CHECK(s.noplaylist && *s.noplaylist);
            CHECK(s.flat_playlist && *s.flat_playlist);
            CHECK(s.lazy_playlist && *s.lazy_playlist);
            CHECK(s.max_downloads && *s.max_downloads == 3);
            CHECK(s.skip_playlist_after_errors &&
                  *s.skip_playlist_after_errors == 2);
            CHECK(s.min_filesize && *s.min_filesize == 50 * 1024);
            CHECK(s.write_playlist_metafiles &&
                  !*s.write_playlist_metafiles);
        }
        auto r2 = parse_cli_args({"-I", "2:4", "--yes-playlist",
                                  "--no-flat-playlist",
                                  "--no-lazy-playlist",
                                  "https://a.example/"});
        CHECK(r2.options && r2.options->selection.playlist_items &&
              *r2.options->selection.playlist_items == "2:4");
        CHECK(r2.options && r2.options->selection.noplaylist &&
              !*r2.options->selection.noplaylist);
        auto r3 = parse_cli_args({"-I2:4", "https://a.example/"});
        CHECK(r3.options && r3.options->selection.playlist_items &&
              *r3.options->selection.playlist_items == "2:4");
        // Empty inline value clears and does not eat the URL.
        auto r4 = parse_cli_args({"--playlist-items=1",
                                  "--playlist-items=",
                                  "https://a.example/"});
        CHECK(r4.options && !r4.options->selection.playlist_items);
        CHECK(r4.options && r4.options->urls.size() == 1);
        // Hex int (optparse int semantics).
        auto r5 = parse_cli_args({"--max-downloads", "0x10",
                                  "https://a.example/"});
        CHECK(r5.options && r5.options->selection.max_downloads &&
              *r5.options->selection.max_downloads == 16);
    }
    // ---- parse errors ----
    CHECK(!parse_cli_args({"--playlist-items", "1,,2", "u"}).options);
    CHECK(!parse_cli_args({"--playlist-items", "bogus", "u"}).options);
    CHECK(!parse_cli_args({"--playlist-items", "1:5:0", "u"}).options);
    CHECK(!parse_cli_args({"--playlist-start", "x", "u"}).options);
    CHECK(!parse_cli_args({"--playlist-end", "1.5", "u"}).options);
    CHECK(!parse_cli_args({"--max-downloads", "99999999999999999999",
                           "u"})
               .options);
    CHECK(!parse_cli_args({"--min-filesize", "-5", "u"}).options);
    CHECK(!parse_cli_args({"--min-filesize", "lots", "u"}).options);
    CHECK(!parse_cli_args({"--no-playlist=yes", "u"}).options);
    CHECK(!parse_cli_args({"--playlist-items"}).options);
    CHECK(!parse_cli_args({"-I"}).options);

    // ---- index selection semantics (n=5, 0-based out) ----
    CHECK(eq(indices_for("1", 5), {0}));
    CHECK(eq(indices_for("-1", 5), {4}));
    CHECK(eq(indices_for("0", 5), {}));
    CHECK(eq(indices_for("6", 5), {}));
    CHECK(eq(indices_for("1-3", 5), {0, 1, 2}));
    CHECK(eq(indices_for("2:4", 5), {1, 2, 3}));
    CHECK(eq(indices_for(":2", 5), {0, 1}));
    CHECK(eq(indices_for("3:", 5), {2, 3, 4}));
    CHECK(eq(indices_for("1:5:2", 5), {0, 2, 4}));
    CHECK(eq(indices_for("5:1:-1", 5), {4, 3, 2, 1, 0}));
    CHECK(eq(indices_for("10:1:-1", 5), {4, 3, 2, 1, 0}));
    CHECK(eq(indices_for("10:1:-3", 5), {3, 0}));
    CHECK(eq(indices_for("5:inf:-1", 5), {}));
    CHECK(eq(indices_for("5:infinite:-1", 5), {4, 3, 2, 1, 0}));
    CHECK(eq(indices_for("1:inf", 5), {0, 1, 2, 3, 4}));
    CHECK(eq(indices_for("2,2,1", 5), {1, 0}));  // dedup, order kept
    CHECK(eq(indices_for("-3:-1", 5), {2, 3, 4}));
    CHECK(eq(indices_for("99999999999999999999", 5), {}));
    CHECK(eq(indices_for("1:99999999999999999999", 5),
             {0, 1, 2, 3, 4}));
    CHECK(eq(indices_for("1", 0), {}));

    // ---- start/end form + warning when items also given ----
    {
        CliSelectionOptions sel;
        sel.playlist_start = 2;
        sel.playlist_start_set = true;
        sel.playlist_end = 4;
        CHECK(eq(select_playlist_indices(sel, 5), {1, 2, 3}));
        sel.playlist_end = -1;  // whole rest, no warning case
        std::string warn = "x";
        sel.playlist_items = "1";
        sel.playlist_start = 1;
        CHECK(eq(select_playlist_indices(sel, 5, &warn), {0}));
        CHECK(warn.empty());
        sel.playlist_start = 2;
        select_playlist_indices(sel, 5, &warn);
        CHECK(!warn.empty());
        CliSelectionOptions none;
        CHECK(eq(select_playlist_indices(none, 3), {0, 1, 2}));
    }

    // ---- params emission ----
    {
        CliSelectionOptions sel;
        sel.playlist_items = "1,2";
        sel.playlist_start = 2;
        sel.playlist_start_set = true;
        sel.playlist_end = 9;
        sel.noplaylist = true;
        sel.flat_playlist = true;
        sel.lazy_playlist = false;
        sel.max_downloads = 3;
        sel.skip_playlist_after_errors = 2;
        sel.min_filesize = 1024;
        sel.write_playlist_metafiles = false;
        Value params = Value::object({});
        selection_params(sel, params);
        CHECK(params.find("playlist_items") &&
              params.find("playlist_items")->as_string() == "1,2");
        CHECK(params.find("playliststart") &&
              params.find("playliststart")->as_number() == 2);
        CHECK(params.find("playlistend") &&
              params.find("playlistend")->as_number() == 9);
        CHECK(params.find("noplaylist") &&
              params.find("noplaylist")->as_bool());
        CHECK(params.find("extract_flat") &&
              params.find("extract_flat")->as_string() == "in_playlist");
        CHECK(params.find("lazy_playlist") &&
              !params.find("lazy_playlist")->as_bool());
        CHECK(params.find("max_downloads") &&
              params.find("max_downloads")->as_number() == 3);
        CHECK(params.find("skip_playlist_after_errors") &&
              params.find("skip_playlist_after_errors")->as_number() == 2);
        CHECK(params.find("min_filesize") &&
              params.find("min_filesize")->as_number() == 1024);
        CHECK(params.find("allow_playlist_files") &&
              !params.find("allow_playlist_files")->as_bool());
        Value empty = Value::object({});
        selection_params(CliSelectionOptions{}, empty);
        CHECK(empty.find("playlist_items") == nullptr);
    }

    // ---- min-filesize reject ----
    {
        CliSelectionOptions sel;
        sel.min_filesize = 1000;
        std::string reason;
        Value small = Value::object({{"filesize", Value(500)}});
        Value big = Value::object({{"filesize", Value(5000)}});
        Value unknown = Value::object({{"title", Value("x")}});
        CHECK(selection_min_filesize_reject(sel, small, &reason));
        CHECK(!reason.empty());
        CHECK(!selection_min_filesize_reject(sel, big));
        CHECK(!selection_min_filesize_reject(sel, unknown));
        Value fmts = Value::object(
            {{"formats",
              Value(Value::Array{Value::object(
                  {{"filesize", Value(10)}})})}});
        CHECK(selection_min_filesize_reject(sel, fmts));
    }

    // ---- max-downloads accounting ----
    {
        CliSelectionOptions sel;
        sel.max_downloads = 2;
        CliSelectionState st;
        CHECK(!selection_note_download(sel, st));
        CHECK(selection_note_download(sel, st));
        CHECK(st.max_reached && st.downloads_done == 2);
        CliSelectionOptions none;
        CliSelectionState st2;
        CHECK(!selection_note_download(none, st2));
    }

    // ---- run_cli: write-playlist-metafiles wired + max-downloads e2e ----
    {
        CliDeps deps;
        deps.fetch = [](const FetchRequest& req)
            -> std::optional<FetchResult> {
            return FetchResult{"<html></html>", req.url};
        };
        int downloads = 0;
        deps.download_file =
            [&downloads](const std::string&,
                         const std::map<std::string, std::string>&,
                         const std::string& path,
                         const std::function<void(std::int64_t,
                                                  std::int64_t)>&) {
                ++downloads;
                std::ofstream fp(path, std::ios::binary);
                fp << "FAKEMP4DATA";
                return std::optional<std::int64_t>(11);
            };
        std::ostringstream out, err;
        // cli-wire/07 wired --write-playlist-metafiles (04 had it
        // as an explicit error): no longer rc=2/not supported.
        int rc = run_cli({"--write-playlist-metafiles", "--simulate",
                          "https://example.com/video.mp4"},
                         deps, out, err);
        CHECK_EQ(rc, 0);
        CHECK(err.str().find("not supported") == std::string::npos);
        CHECK_EQ(downloads, 0);

        // Two input URLs, --max-downloads 1: only one download.
        namespace fs = std::filesystem;
        fs::path dir = fs::temp_directory_path() / "ytdlp_sel_test";
        std::error_code ec;
        fs::remove_all(dir, ec);
        fs::create_directories(dir);
        fs::path cwd = fs::current_path();
        fs::current_path(dir);
        std::ostringstream out2, err2;
        rc = run_cli({"--max-downloads", "1",
                      "https://example.com/video.mp4",
                      "https://example.com/video2.mp4"},
                     deps, out2, err2);
        fs::current_path(cwd);
        // Upstream MaxDownloadsReached exit code is 101.
        CHECK_EQ(rc, 101);
        CHECK_EQ(downloads, 1);
        CHECK(out2.str().find("Maximum number of downloads") !=
              std::string::npos);
        fs::remove_all(dir, ec);
    }

    return test_finish("cli_wire_selection");
}
