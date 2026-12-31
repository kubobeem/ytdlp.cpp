// Tests for src/cli_wire_files.{hpp,cpp}: filesystem/output CLI
// wiring (paths/outtmpl/archive/overwrites/restrict/windows/trim/
// load-info-json).  Fixture fetchers only; no real site is contacted.
#include "cli.hpp"
#include "cli_wire_files.hpp"

#include <filesystem>
#include <fstream>
#include <map>
#include <optional>
#include <sstream>
#include <string>

#include "test_common.hpp"

using namespace ytdlp;
namespace fs = std::filesystem;

namespace {

CliDeps fixture_deps() {
    CliDeps deps;
    deps.fetch = [](const FetchRequest& req) -> std::optional<FetchResult> {
        if (req.url == "https://example.com/video.mp4")
            return FetchResult{"<html></html>", req.url};
        return std::nullopt;
    };
    deps.download_file = [](const std::string&,
                            const std::map<std::string, std::string>&,
                            const std::string& path,
                            const std::function<void(std::int64_t,
                                                     std::int64_t)>& progress) {
        std::ofstream fp(path, std::ios::binary);
        fp << "FAKEMP4DATA";
        fp.close();
        if (progress) progress(11, 11);
        return std::optional<std::int64_t>(11);
    };
    return deps;
}

std::string read_file(const std::string& path) {
    std::ifstream fp(path, std::ios::binary);
    std::ostringstream ss;
    ss << fp.rdbuf();
    return ss.str();
}

Value info_of(const std::string& title, const std::string& id) {
    Value info = Value::object({});
    info.set("title", Value(title));
    info.set("id", Value(id));
    info.set("ext", Value("mp4"));
    return info;
}

}  // namespace

int main() {
    // ---- parse: every assigned long/short name is known ----
    {
        auto r = parse_cli_args({"-P", "dl", "--output-na-placeholder", "??",
                                 "--autonumber-start", "7",
                                 "--autonumber-size", "3",
                                 "--restrict-filenames",
                                 "--windows-filenames",
                                 "--trim-filenames", "20",
                                 "--download-archive", "a.txt",
                                 "--break-on-existing",
                                 "--force-write-archive", "https://e.com/v"});
        CHECK(r.options.has_value());
        CHECK_EQ(r.options->files.paths.at("home"), "dl");
        CHECK_EQ(r.options->files.outtmpl_na_placeholder.value_or(""), "??");
        CHECK_EQ(r.options->files.autonumber_start.value_or(0), 7LL);
        CHECK_EQ(r.options->files.autonumber_size.value_or(0), 3LL);
        CHECK(r.options->files.restrict_filenames.value_or(false));
        CHECK(r.options->files.windows_filenames.value_or(false));
        CHECK_EQ(r.options->files.trim_file_name.value_or(0), 20LL);
        CHECK_EQ(r.options->files.download_archive.value_or(""), "a.txt");
        CHECK(r.options->files.break_on_existing);
        CHECK(r.options->files.force_write_download_archive);
    }
    {
        // Negations / aliases / tri-state, last one wins.
        auto r = parse_cli_args({"--restrict-filenames",
                                 "--no-restrict-filenames",
                                 "--windows-filenames",
                                 "--no-windows-filenames",
                                 "--trim-file-names", "9",
                                 "--download-archive", "a.txt",
                                 "--no-download-archive",
                                 "--break-on-existing",
                                 "--no-break-on-existing",
                                 "--force-download-archive", "-w",
                                 "https://e.com/v"});
        CHECK(r.options.has_value());
        CHECK(!r.options->files.restrict_filenames.value_or(true));
        CHECK(!r.options->files.windows_filenames.value_or(true));
        CHECK_EQ(r.options->files.trim_file_name.value_or(0), 9LL);
        CHECK_EQ(r.options->files.download_archive.value_or("x"), "");
        CHECK(!r.options->files.break_on_existing);
        CHECK(r.options->files.force_write_download_archive);
        CHECK(r.options->files.overwrites == CliOverwrites::No);
        CHECK(!r.options->force_overwrites);
    }
    {
        auto r = parse_cli_args({"--yes-overwrites", "https://e.com/v"});
        CHECK(r.options.has_value());
        CHECK(r.options->files.overwrites == CliOverwrites::Force);
        CHECK(r.options->force_overwrites);
        CHECK(!r.options->continue_dl);  // force includes --no-continue
        auto r2 = parse_cli_args({"--force-overwrites",
                                  "--no-force-overwrites",
                                  "https://e.com/v"});
        CHECK(r2.options->files.overwrites == CliOverwrites::NoForce);
        CHECK(!r2.options->force_overwrites);
        auto r3 = parse_cli_args({"--no-overwrites", "https://e.com/v"});
        CHECK(r3.options->files.overwrites == CliOverwrites::No);
        auto r4 = parse_cli_args({"--force-write-download-archive",
                                  "--part", "--no-mtime",
                                  "https://e.com/v"});
        CHECK(r4.options.has_value());
        CHECK(r4.options->files.force_write_download_archive);
        CHECK(!r4.options->files.nopart.value_or(true));
        CHECK(!r4.options->files.updatetime.value_or(true));
    }
    {
        // Typed --paths/--output: home/default wired, other types
        // are explicit errors (no CLI consumer), unknown prefix is
        // part of the template (upstream dict-callback semantics).
        auto r = parse_cli_args({"--paths", "home:dl", "-o",
                                 "%(title)s: %(id)s.%(ext)s",
                                 "https://e.com/v"});
        CHECK(r.options.has_value());
        CHECK_EQ(r.options->files.paths.at("home"), "dl");
        CHECK_EQ(r.options->output_template, "%(title)s: %(id)s.%(ext)s");
        // temp: has a consumer too (part-file directory).
        CHECK(parse_cli_args({"--paths", "temp:dl", "https://e.com/v"})
                  .options);
        CHECK(!parse_cli_args({"-o", "subtitle:%(title)s", "https://e.com/v"})
                   .options);
        CHECK(!parse_cli_args({"-o", "-", "https://e.com/v"}).options);
        auto r2 = parse_cli_args({"-Pdl", "-a", "urls.txt"});
        CHECK(r2.options.has_value());
        CHECK_EQ(r2.options->files.paths.at("home"), "dl");
        CHECK_EQ(r2.options->batch_file, "urls.txt");
    }
    {
        // Explicit errors instead of silent no-ops / bad values.
        CHECK(!parse_cli_args({"--no-part", "https://e.com/v"}).options);
        CHECK(!parse_cli_args({"--mtime", "https://e.com/v"}).options);
        CHECK(!parse_cli_args({"--trim-filenames", "lots", "u"}).options);
        CHECK(!parse_cli_args({"--trim-filenames", "99999999", "u"}).options);
        CHECK(!parse_cli_args({"--autonumber-size", "-1", "u"}).options);
        CHECK(!parse_cli_args({"--paths"}).options);
        CHECK(!parse_cli_args({"--restrict-filenames=x", "u"}).options);
        auto r = parse_cli_args({"--id", "https://e.com/v"});
        CHECK_EQ(r.options->output_template, "%(id)s.%(ext)s");
        auto r2 = parse_cli_args({"--id", "-o", "x.%(ext)s", "u"});
        CHECK_EQ(r2.options->output_template, "x.%(ext)s");
    }

    // ---- output path consumers ----
    {
        CliFileOptions files;
        Value info = info_of("Hello World & Friends", "abc");
        Value fmt = Value::object({{"ext", Value("mp4")}});
        std::string tmpl = cli_files_effective_template(
            files, "%(title)s [%(id)s].%(ext)s");
        CHECK_EQ(cli_files_output_path(files, tmpl, info, fmt),
                 "Hello World & Friends [abc].mp4");
        files.restrict_filenames = true;
        std::string restricted =
            cli_files_output_path(files, tmpl, info, fmt);
        CHECK(restricted.find(' ') == std::string::npos);
        CHECK(restricted.find('&') == std::string::npos);
        CHECK(restricted.find('[') == std::string::npos);
        CHECK(restricted.find("Hello") != std::string::npos);
        files.restrict_filenames = false;
        files.windows_filenames = false;
        Value evil = info_of("../../etc/passwd", "..");
        std::string p = cli_files_output_path(files, tmpl, evil, fmt);
        CHECK(p.find("..") == std::string::npos ||
              p.find("../") == std::string::npos);
        CHECK(p.rfind("/", 0) != 0);
        // --no-windows-filenames keeps ':' etc. on POSIX.
        Value colon = info_of("a:b*c", "x");
        CHECK(cli_files_output_path(files, tmpl, colon, fmt)
                  .find("a:b*c") != std::string::npos);
        files.windows_filenames = true;
        CHECK(cli_files_output_path(files, tmpl, colon, fmt)
                  .find("a:b") == std::string::npos);
    }
    {
        CliFileOptions files;
        files.paths["home"] = "downloads";
        Value info = info_of("T", "1");
        Value fmt = Value::object({{"ext", Value("mp4")}});
        std::string tmpl = cli_files_effective_template(
            files, "%(title)s.%(ext)s");
        CHECK_EQ(cli_files_output_path(files, tmpl, info, fmt),
                 "downloads/T.mp4");
        // Absolute template ignores --paths (upstream).
        std::string abs_tmpl = cli_files_effective_template(
            files, "/tmp/%(title)s.%(ext)s");
        CHECK_EQ(cli_files_output_path(files, abs_tmpl, info, fmt),
                 "/tmp/T.mp4");
        // Traversal in metadata cannot escape the home prefix.
        Value evil = info_of("../../../etc/passwd", "x");
        std::string p = cli_files_output_path(files, tmpl, evil, fmt);
        CHECK(p.rfind("downloads/", 0) == 0);
        CHECK(p.find("../") == std::string::npos);
    }
    {
        CliFileOptions files;
        files.trim_file_name = 5;
        files.outtmpl_na_placeholder = "??";
        Value info = info_of("1234567890", "x");
        Value fmt = Value::object({{"ext", Value("mp4")}});
        CHECK_EQ(cli_files_output_path(files, "%(title)s.%(ext)s", info,
                                       fmt),
                 "12345.mp4");
        // The placeholder is substituted, then the component is
        // sanitized like any other: '?' is Windows-illegal and
        // the default sanitizer maps it to '_' (cli_output.cpp
        // sanitize_filename_component), so "??" lands as "__".
        CHECK_EQ(cli_files_output_path(files, "%(missing)s.%(ext)s", info,
                                       fmt),
                 "__.mp4");
        cli_files_reset_autonumber();
        files.autonumber_start = 7;
        files.autonumber_size = 3;
        CHECK_EQ(cli_files_output_path(files, "%(autonumber)s.%(ext)s",
                                       info, fmt),
                 "007.mp4");
        CHECK_EQ(cli_files_output_path(files, "%(autonumber)s.%(ext)s",
                                       info, fmt),
                 "008.mp4");
    }

    // ---- archive unit ----
    fs::path tmp = fs::temp_directory_path() / "ytdlp-cpp-test-wire-files";
    std::error_code ec;
    fs::remove_all(tmp, ec);
    fs::create_directories(tmp);
    {
        CliFileOptions files;
        files.download_archive = (tmp / "arch.txt").string();
        Value info = info_of("T", "vid1");
        std::string err;
        CHECK(!cli_files_in_archive(files, "Generic", info, &err));
        CHECK_EQ(cli_files_record_archive(files, "Generic", info), "");
        CHECK(cli_files_in_archive(files, "generic", info, &err));
        CHECK_EQ(read_file((tmp / "arch.txt").string()), "generic vid1\n");
        // Hostile id cannot inject archive lines.
        Value bad = info_of("T", "x\ngeneric injected");
        CHECK(!cli_files_archive_id("generic", bad).has_value());
        CHECK(!cli_files_record_archive(files, "generic", bad).empty());
    }

    // ---- end to end: paths + archive + no-overwrites + load-info ----
    {
        fs::path dir = tmp / "e2e";
        fs::create_directories(dir);
        std::string archive = (dir / "a.txt").string();
        std::string outdir = (dir / "dl").string();
        std::ostringstream out, err;
        int rc = run_cli({"--paths", outdir, "--download-archive", archive,
                          "-o", "%(id)s.%(ext)s",
                          "https://example.com/video.mp4"},
                         fixture_deps(), out, err);
        CHECK_EQ(rc, 0);
        // Generic extractor id for a direct file URL.
        bool any_file = false;
        for (const auto& e : fs::directory_iterator(outdir))
            any_file = any_file || e.is_regular_file();
        CHECK(any_file);
        std::string recorded = read_file(archive);
        CHECK(!recorded.empty());
        // Second run: recorded in archive -> skipped, still rc 0.
        std::ostringstream out2, err2;
        rc = run_cli({"--paths", outdir, "--download-archive", archive,
                      "-o", "%(id)s.%(ext)s",
                      "https://example.com/video.mp4"},
                     fixture_deps(), out2, err2);
        CHECK_EQ(rc, 0);
        CHECK(out2.str().find("already been recorded") !=
              std::string::npos);
        CHECK_EQ(read_file(archive), recorded);
    }
    {
        // --load-info-json: no URL needed, downloads from the dict.
        fs::path dir = tmp / "loadinfo";
        fs::create_directories(dir);
        std::string info_path = (dir / "v.info.json").string();
        {
            std::ofstream fp(info_path);
            fp << R"({"id":"li1","title":"Loaded","extractor_key":"Generic",)"
                  R"("webpage_url":"https://example.com/video.mp4",)"
                  R"("formats":[{"format_id":"0","ext":"mp4",)"
                  R"("url":"https://example.com/video.mp4"}]})";
        }
        std::ostringstream out, err;
        int rc = run_cli({"--load-info-json", info_path, "-P", dir.string(),
                          "-o", "%(title)s.%(ext)s"},
                         fixture_deps(), out, err);
        CHECK_EQ(rc, 0);
        CHECK_EQ(read_file((dir / "Loaded.mp4").string()), "FAKEMP4DATA");
        // Missing / malformed files are explicit errors (rc 1,
        // matching the established --load-info-json behaviour
        // pinned by test_cli.cpp; rc 2 is for parse errors).
        std::ostringstream out2, err2;
        CHECK_EQ(run_cli({"--load-info-json", (dir / "nope.json").string()},
                         fixture_deps(), out2, err2),
                 1);
        {
            std::ofstream fp(dir / "bad.json");
            fp << "[1,2]";
        }
        std::ostringstream out3, err3;
        CHECK_EQ(run_cli({"--load-info-json", (dir / "bad.json").string()},
                         fixture_deps(), out3, err3),
                 1);
    }
    {
        // --no-overwrites keeps the existing file untouched.
        fs::path dir = tmp / "noow";
        fs::create_directories(dir);
        std::string dest = (dir / "keep.mp4").string();
        {
            std::ofstream fp(dest);
            fp << "ORIGINAL";
        }
        std::ostringstream out, err;
        int rc = run_cli({"-w", "-o", dest,
                          "https://example.com/video.mp4"},
                         fixture_deps(), out, err);
        CHECK_EQ(rc, 0);
        CHECK_EQ(read_file(dest), "ORIGINAL");
        CHECK(out.str().find("--no-overwrites") != std::string::npos);
    }
    fs::remove_all(tmp, ec);
    return test_finish("cli_wire_files");
}
