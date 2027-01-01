// Tests for postprocessor/common.py helpers, exec.py,
// movefilesafterdownload.py and xattrpp.py.
// Python oracle: test/test_postprocessors.py::TestExec (parse_cmd) and
// the modules' own behaviour (no dedicated Python tests for the other two).
#include "test_common.hpp"

#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdlib>
#include <fcntl.h>
#include <filesystem>
#include <thread>
#include <fstream>
#include <sys/stat.h>
#include <sys/wait.h>
#include <sys/xattr.h>
#include <unistd.h>

#include "infodict.hpp"
#include "pp_exec.hpp"
#include "process_runner.hpp"
#include "pp_movefiles.hpp"
#include "pp_xattr.hpp"

namespace fs = std::filesystem;
using namespace ytdlp;

// macOS has no /bin/true (it is /usr/bin/true; /bin holds only
// the early-boot tools), so a literal "/bin/true" spawn fails
// there with returncode -1 / no streaming child.
#if defined(__APPLE__)
constexpr const char* kTrueBin = "/usr/bin/true";
#else
constexpr const char* kTrueBin = "/bin/true";
#endif

namespace {

// Fake PpYdl whose prepare_outtmpl mimics YoutubeDL for the parse_cmd cases:
// '%(filepath)q' expands to the shell-quoted filepath, anything else has
// no replacements.
PpYdl make_fake_ydl() {
    PpYdl ydl;
    ydl.prepare_outtmpl = [](const std::string& cmd, const Value& info, bool) {
        std::map<std::string, std::string> dict;
        if (cmd.find("%(filepath)q") != std::string::npos) {
            dict["filepath"] = shell_quote({info.get_string("filepath")});
        }
        return std::make_pair(cmd, dict);
    };
    ydl.escape_outtmpl = [](const std::string& t) { return t; };
    return ydl;
}

std::string tmpdir(const std::string& name) {
    fs::path d = fs::temp_directory_path() / ("ytdlp_pp_test_" + name);
    std::error_code ec;
    fs::remove_all(d, ec);
    fs::create_directories(d);
    return d.string();
}

// Poll a condition instead of sleeping a fixed worst case:
// returns as soon as it holds (the common case is just past
// the 300ms deadline), and only the cap is paid when the
// mechanism under test is actually broken -- in which case
// the caller's CHECK fails with the same assertion as before.
template <typename Pred>
bool wait_until(Pred pred, int cap_ms = 5000) {
    auto deadline = std::chrono::steady_clock::now() +
                    std::chrono::milliseconds(cap_ms);
    while (!pred()) {
        if (std::chrono::steady_clock::now() >= deadline)
            return false;
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    return true;
}

void write_file(const std::string& path, const std::string& content) {
    std::ofstream out(path, std::ios::binary);
    out << content;
}

std::string read_xattr(const std::string& path, const std::string& key) {
    char buf[8192];
#if defined(__APPLE__)
    // macOS getxattr takes (path, name, value, size, position, options).
    ssize_t n = ::getxattr(path.c_str(), key.c_str(), buf, sizeof buf, 0, 0);
#else
    ssize_t n = ::getxattr(path.c_str(), key.c_str(), buf, sizeof buf);
#endif
    if (n < 0) return std::string("\x01<missing>");
    return std::string(buf, static_cast<size_t>(n));
}

}  // namespace

int main() {
    // ---- Value / JSON ----
    Value v = parse_json(R"({"a": [1, 2.5, "x", true, null], "b": {"c": "d"}})");
    CHECK(v.find("a")->as_array().size() == 5);
    CHECK(v.find("a")->as_array()[1].as_number() == 2.5);
    CHECK(v.find("b")->find("c")->as_string() == "d");
    CHECK(parse_json("\"a\\u00e9\"").as_string() == "a\xc3\xa9");
    CHECK(parse_json("[1,2]").dump() == "[1,2]");
    CHECK(Value::object({{"x", Value(1)}}).dump() == "{\"x\":1}");
    CHECK_THROWS(parse_json("{bad"));
    // Number range: strtod must not let overflow through as inf
    // (dump() rejects non-finite), nor underflow to zero/subnormal;
    // both were rejected by the old std::stod parse.
    CHECK_THROWS(parse_json("1e999"));
    CHECK_THROWS(parse_json("-1e999"));
    CHECK_THROWS(parse_json("{\"x\":1e999}"));
    CHECK_THROWS(parse_json("1e-999"));
    CHECK_THROWS(parse_json("5e-324"));
    CHECK(parse_json("1e308").as_number() == 1e308);
    CHECK(parse_json("2.2250738585072014e-308").as_number() ==
          2.2250738585072014e-308);
    CHECK(parse_json("0e999").as_number() == 0);
    CHECK(Value("").truthy() == false);
    CHECK(Value(0).truthy() == false);
    CHECK(Value("x").truthy() == true);

    // ---- helpers ----
    CHECK_EQ(hyphenate_date("20261207"), "2026-12-07");
    CHECK_EQ(hyphenate_date("2026-12-07"), "2026-12-07");
    CHECK_EQ(hyphenate_date("notadate"), "notadate");
    CHECK_EQ(shell_quote({"echo", "file name"}), "echo 'file name'");
    CHECK_EQ(shell_quote({"echo"}), "echo");
    CHECK_EQ(shell_quote({""}), "''");
    // Python shlex.quote style for embedded quotes.
    CHECK_EQ(shell_quote({"it's"}), "'it'\"'\"'s'");
    CHECK_EQ(prepend_extension("dir/file.mp4", "temp"), "dir/file.temp.mp4");
    CHECK_EQ(prepend_extension("file", "temp"), "file.temp");
    CHECK(ordered_set({"a", "b", "a", "c", "b"}) == std::vector<std::string>({"a", "b", "c"}));
    CHECK_EQ(sha256_hex("abc"),
             "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    // cli_configuration_args: dict form, key lookup is case-insensitive,
    // list form returns as-is when use_compat.
    CHECK(cli_configuration_args(Value::object({{"ffmpeg", Value::array({Value("-x")})}}),
                                 {{"ffmpeg"}}, {}) == std::vector<std::string>({"-x"}));
    CHECK(cli_configuration_args(Value::array({Value("-y")}), {{"ffmpeg"}}, {}) ==
          std::vector<std::string>({"-y"}));
    CHECK(cli_configuration_args(Value(), {{"ffmpeg"}}, {"-d"}) ==
          std::vector<std::string>({"-d"}));

    // ---- ExecPP::parse_cmd (Python TestExec.test_parse_cmd) ----
    {
        PpYdl ydl = make_fake_ydl();
        ExecPP pp(&ydl, {});
        Value info = Value::object({{"filepath", Value("file name")}});
        std::string cmd = "echo " + shell_quote({"file name"});
        CHECK_EQ(pp.parse_cmd("echo", info), cmd);
        CHECK_EQ(pp.parse_cmd("echo {}", info), cmd);
        CHECK_EQ(pp.parse_cmd("echo %(filepath)q", info), cmd);
        CHECK_EQ(pp.pp_key(), "Exec");
    }

    // ---- ExecPP::run with injected runner ----
    {
        PpYdl ydl = make_fake_ydl();
        std::vector<std::string> seen;
        ExecPP pp(&ydl, {"echo", "echo {}"}, [&](const std::string& c) {
            seen.push_back(c);
            return 0;
        });
        Value info = Value::object({{"filepath", Value("file name")}});
        auto [files, out] = pp.run_wrapped(std::move(info));
        CHECK(files.empty());
        CHECK_EQ(seen.size(), 2u);
        CHECK_EQ(seen[0], "echo 'file name'");
        CHECK_EQ(seen[1], "echo 'file name'");
        CHECK_EQ(out.get_string("filepath"), "file name");
    }
    {
        PpYdl ydl = make_fake_ydl();
        ExecPP pp(&ydl, {"false"}, [](const std::string&) { return 3; });
        Value info = Value::object({{"filepath", Value("f")}});
        CHECK_THROWS(pp.run_wrapped(std::move(info)));
    }

    // ---- run_wrapped hooks: started / finished ----
    {
        PpYdl ydl;
        std::vector<std::string> statuses;
        ExecPP pp(&ydl, {});
        pp.add_progress_hook([&](const Value& s) {
            statuses.push_back(s.get_string("status"));
            CHECK_EQ(s.get_string("postprocessor"), "Exec");
        });
        pp.run_wrapped(Value::object({{"filepath", Value("f")}}));
        CHECK(statuses == std::vector<std::string>({"started", "finished"}));
    }

    // ---- MoveFilesAfterDownloadPP ----
    {
        std::string dir = tmpdir("move");
        std::string tmpd = dir + "/tmp";
        std::string find = dir + "/final";
        fs::create_directories(tmpd);
        write_file(tmpd + "/a.mp4", "data");
        write_file(tmpd + "/a.info.json", "{}");
        PpYdl ydl;
        MoveFilesAfterDownloadPP pp(&ydl, true);
        CHECK_EQ(pp.pp_key(), "MoveFiles");
        Value info = Value::object({
            {"filepath", Value(tmpd + "/a.mp4")},
            {"__finaldir", Value(find)},
            {"__files_to_move", Value::object({{tmpd + "/a.info.json", Value("")}})},
        });
        auto [files, out] = pp.run_wrapped(std::move(info));
        CHECK(files.empty());
        CHECK(fs::exists(find + "/a.mp4"));
        CHECK(fs::exists(find + "/a.info.json"));
        CHECK(!fs::exists(tmpd + "/a.mp4"));
        CHECK_EQ(out.get_string("filepath"), find + "/a.mp4");
        fs::remove_all(dir);
    }
    {
        // overwrites=false: existing destination is kept, warning emitted.
        std::string dir = tmpdir("move2");
        std::string tmpd = dir + "/tmp";
        std::string find = dir + "/final";
        fs::create_directories(tmpd);
        fs::create_directories(find);
        write_file(tmpd + "/a.mp4", "new");
        write_file(find + "/a.mp4", "old");
        PpYdl ydl;
        ydl.params = Value::object({{"overwrites", Value(false)}});
        std::vector<std::string> warns;
        ydl.report_warning = [&](const std::string& m) { warns.push_back(m); };
        MoveFilesAfterDownloadPP pp(&ydl, false);
        Value info = Value::object({
            {"filepath", Value(tmpd + "/a.mp4")},
            {"__finaldir", Value(find)},
            {"__files_to_move",
             Value::object({{tmpd + "/a.mp4", Value(find + "/a.mp4")}})},
        });
        pp.run_wrapped(std::move(info));
        CHECK_EQ(read_xattr(find + "/a.mp4", "user.x"), "\x01<missing>");  // untouched file
        std::ifstream in(find + "/a.mp4");
        std::string content((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        CHECK_EQ(content, "old");
        CHECK(!warns.empty());
        CHECK(fs::exists(tmpd + "/a.mp4"));
        fs::remove_all(dir);
    }

    {
        // overwrites=true: destination replaced, source gone.
        std::string dir = tmpdir("move3");
        std::string tmpd = dir + "/tmp";
        std::string find = dir + "/final";
        fs::create_directories(tmpd);
        fs::create_directories(find);
        write_file(tmpd + "/a.mp4", "new-data");
        write_file(find + "/a.mp4", "old");
        PpYdl ydl;
        MoveFilesAfterDownloadPP pp(&ydl, false);
        Value info = Value::object({
            {"filepath", Value(tmpd + "/a.mp4")},
            {"__finaldir", Value(find)},
            {"__files_to_move",
             Value::object({{tmpd + "/a.mp4", Value(find + "/a.mp4")}})},
        });
        pp.run_wrapped(std::move(info));
        std::ifstream in(find + "/a.mp4");
        std::string content((std::istreambuf_iterator<char>(in)),
                            std::istreambuf_iterator<char>());
        CHECK_EQ(content, "new-data");
        CHECK(!fs::exists(tmpd + "/a.mp4"));
        // No staging/backup litter left behind.
        size_t entries = 0;
        for (const auto& e : fs::directory_iterator(find)) {
            (void)e;
            ++entries;
        }
        CHECK_EQ(entries, 1u);
        fs::remove_all(dir);
    }
    {
        // Failed move keeps BOTH files: destination is a directory,
        // so the move must throw without deleting anything (the old
        // code removed the destination before attempting the move).
        std::string dir = tmpdir("move4");
        write_file(dir + "/a.mp4", "new-data");
        fs::create_directories(dir + "/dest.mp4");
        write_file(dir + "/dest.mp4/keep.txt", "keep");
        CHECK_THROWS(move_file(dir + "/a.mp4", dir + "/dest.mp4"));
        CHECK(fs::exists(dir + "/a.mp4"));
        CHECK(fs::exists(dir + "/dest.mp4/keep.txt"));
        // Destination parent is a regular file: also intact source.
        CHECK_THROWS(move_file(dir + "/a.mp4", dir + "/a.mp4/sub.mp4"));
        CHECK(fs::exists(dir + "/a.mp4"));
        fs::remove_all(dir);
    }

    // ---- XAttrMetadataPP ----
    {
        std::string dir = tmpdir("xattr");
        std::string file = dir + "/v.mp4";
        write_file(file, "data");
        PpYdl ydl;
        XAttrMetadataPP pp(&ydl);
        CHECK_EQ(pp.pp_key(), "XAttrMetadata");
        Value info = Value::object({
            {"filepath", Value(file)},
            {"webpage_url", Value("https://example.com/watch?v=1")},
            {"title", Value("My Title")},
            {"upload_date", Value("20261207")},
            {"uploader", Value("SomeOne")},
            {"format", Value("mp4")},
            {"description", Value("desc here")},
        });
        pp.run_wrapped(std::move(info));
        CHECK_EQ(read_xattr(file, "user.xdg.referrer.url"), "https://example.com/watch?v=1");
        CHECK_EQ(read_xattr(file, "user.dublincore.title"), "My Title");
        CHECK_EQ(read_xattr(file, "user.dublincore.date"), "2026-12-07");
        CHECK_EQ(read_xattr(file, "user.dublincore.contributor"), "SomeOne");
        CHECK_EQ(read_xattr(file, "user.dublincore.format"), "mp4");
        CHECK_EQ(read_xattr(file, "user.dublincore.description"), "desc here");
#if defined(__APPLE__)
        // Apple key is darwin-only: on macOS it holds the plist-
        // wrapped source URL.
        CHECK(read_xattr(file, "com.apple.metadata:kMDItemWhereFroms")
                  .find("<string>https://example.com/watch?v=1</string>") !=
              std::string::npos);
#else
        // Apple key is darwin-only: must not be written on Linux.
        CHECK_EQ(read_xattr(file, "com.apple.metadata:kMDItemWhereFroms"), "\x01<missing>");
#endif
        fs::remove_all(dir);
    }

#if defined(__linux__)
    {
        // Cgroup containment failure must warn (once per
        // episode, not once per run) and must not fail the
        // runs themselves; where the cgroup is writable
        // there is no warning at all.  This is the first
        // spawn in the process, so the episode starts here.
        ::unsetenv("YTDLP_CPP_NO_CGROUP");
        bool cgroup_writable = false;
        {
            std::ifstream cg("/proc/self/cgroup");
            std::string line;
            while (std::getline(cg, line)) {
                if (line.rfind("0::", 0) == 0) {
                    std::string base = "/sys/fs/cgroup" +
                        (line.substr(3) == "/" ? "" : line.substr(3));
                    cgroup_writable = ::access(base.c_str(), W_OK) == 0;
                }
            }
        }
        int pipefd[2];
        CHECK(::pipe(pipefd) == 0);
        std::fflush(stderr);
        int saved_stderr = ::dup(STDERR_FILENO);
        CHECK(saved_stderr >= 0);
        ::dup2(pipefd[1], STDERR_FILENO);
        int ok = 0;
        for (int i = 0; i < 20; ++i)
            ok += run_process({kTrueBin}).returncode == 0;
        std::fflush(stderr);
        ::dup2(saved_stderr, STDERR_FILENO);
        ::close(saved_stderr);
        ::close(pipefd[1]);
        std::string captured;
        char buf[4096];
        ssize_t n;
        while ((n = ::read(pipefd[0], buf, sizeof(buf))) > 0)
            captured.append(buf, static_cast<size_t>(n));
        ::close(pipefd[0]);
        CHECK_EQ(ok, 20);
        size_t warnings = 0;
        for (size_t pos = 0;
             (pos = captured.find("cgroup v2 containment unavailable",
                                  pos)) != std::string::npos;
             ++pos)
            ++warnings;
        CHECK(warnings <= 1);
        if (!cgroup_writable) CHECK_EQ(warnings, size_t(1));
    }
#endif

    // ---- run_shell_command: shell by spec, but no std::system ----
    CHECK_EQ(run_shell_command("exit 3"), 3);
    CHECK_EQ(run_shell_command("true"), 0);
    // Shell features still work (user's own command string).
    CHECK_EQ(run_shell_command("x=1; [ $x = 1 ]"), 0);
    // Signal death surfaces as 128+signal, not a bogus exit code.
    CHECK_EQ(run_shell_command("kill -TERM $$"), 128 + 15);

    // ---- parse_cmd {} quoting contexts (injection via filename) ----
    {
        PpYdl ydl;  // no prepare_outtmpl: '{}' substitution path
        ExecPP pp(&ydl, {});
        Value evil = Value::object({{"filepath", Value("a'; echo PWNED; echo 'b")}});
        // Unquoted: whole filepath single-quoted.
        CHECK_EQ(pp.parse_cmd("echo {}", evil),
                 "echo 'a'\"'\"'; echo PWNED; echo '\"'\"'b'");
        // Inside the user's single quotes: quote escaped in place,
        // the '; echo PWNED' stays inside the quoted string.
        CHECK_EQ(pp.parse_cmd("echo '{}'", evil),
                 "echo 'a'\\''; echo PWNED; echo '\\''b'");
        // Inside double quotes: $, `, " escaped.
        Value evil2 = Value::object({{"filepath", Value("$(echo PWNED)`id`\"x")}});
        CHECK_EQ(pp.parse_cmd("echo \"{}\"", evil2),
                 "echo \"\\$(echo PWNED)\\`id\\`\\\"x\"");
        // And end-to-end: the evil name is data, not code.
        std::string dir = tmpdir("exec_inject");
        std::string marker = dir + "/pwned";
        Value evil3 = Value::object(
            {{"filepath", Value("x'; touch " + marker + "; echo '")}});
        CHECK_EQ(run_shell_command(pp.parse_cmd("echo '{}' >/dev/null", evil3)), 0);
        CHECK(!fs::exists(marker));
        fs::remove_all(dir);
    }

    // ---- run_process hardening ----
    {
        // argv is exec'd directly: metacharacters are literal data.
        ProcessResult r = run_process({"/bin/echo", "a; echo PWNED $(id)"});
        CHECK_EQ(r.returncode, 0);
        CHECK_EQ(r.stdout_text, "a; echo PWNED $(id)\n");
        // Not started -> -1 (no shell fallback).
        CHECK_EQ(run_process({"/nonexistent/ytdlp-no-such-bin"}).returncode, -1);
        CHECK_EQ(run_process({"ytdlp-no-such-bin-xyz"}).returncode, -1);
        // Signal death: 128+sig and term_signal set (WIFSIGNALED path).
        ProcessResult sig = run_process({"/bin/sh", "-c", "kill -KILL $$"});
        CHECK_EQ(sig.returncode, 128 + 9);
        CHECK_EQ(sig.term_signal, 9);
        // Plain exit(137) is distinguishable from SIGKILL.
        ProcessResult ex = run_process({"/bin/sh", "-c", "exit 137"});
        CHECK_EQ(ex.returncode, 137);
        CHECK_EQ(ex.term_signal, 0);
        // env_extra reaches the child; stdin is delivered.
        ProcessOptions opts;
        opts.env_extra = {{"YTDLP_TEST_VAR", "hello"}};
        opts.stdin_data = "stdin-data";
        ProcessResult env = run_process(
            {"/bin/sh", "-c", "printf '%s:' \"$YTDLP_TEST_VAR\"; cat"}, opts);
        CHECK_EQ(env.stdout_text, "hello:stdin-data");
        // cwd option.
        ProcessOptions copts;
        copts.cwd = "/tmp";
        ProcessResult cwd_r = run_process({"/bin/pwd"}, copts);
        CHECK(cwd_r.stdout_text == "/tmp\n" || cwd_r.stdout_text == "/private/tmp\n");
        CHECK_EQ(run_process({kTrueBin}, [] {
                     ProcessOptions o;
                     o.cwd = "/nonexistent/ytdlp-no-such-dir";
                     return o;
                 }())
                     .returncode,
                 -1);
        // SIGPIPE: writing 1 MiB to a child that exits immediately
        // must yield EPIPE handling, not kill this process.
        ProcessOptions popts;
        popts.stdin_data = std::string(1 << 20, 'x');
        CHECK_EQ(run_process({kTrueBin}, popts).returncode, 0);
        // FD leaks: an unrelated open fd must not reach the child.
        // (The shell's glob itself transiently holds fd 3 for the
        // directory scan, so check a specific high fd instead.)
        std::vector<int> held;
        int leak_fd = -1;
        while (leak_fd < 10) {
            leak_fd = ::open("/dev/null", O_RDONLY);
            CHECK(leak_fd >= 0);
            if (leak_fd < 0) break;
            held.push_back(leak_fd);
        }
        // No /proc on macOS: /dev/fd lists the same descriptors
        // (and "/dev/fd/0" still contains the "/fd/0" needle).
#if defined(__APPLE__)
        ProcessResult fds = run_process({"/bin/sh", "-c", "echo /dev/fd/*"});
#else
        ProcessResult fds = run_process({"/bin/sh", "-c", "echo /proc/$$/fd/*"});
#endif
        for (int held_fd : held) ::close(held_fd);
        CHECK_EQ(fds.returncode, 0);
        CHECK(fds.stdout_text.find("/fd/0") != std::string::npos);
        CHECK(fds.stdout_text.find("/fd/1") != std::string::npos);
        CHECK(fds.stdout_text.find("/fd/2") != std::string::npos);
        CHECK(fds.stdout_text.find("/fd/" + std::to_string(leak_fd)) ==
              std::string::npos);
        CHECK(fds.stdout_text.find("/fd/4") == std::string::npos);
    }


    // ---- Windows command-line quoting (CreateProcess rules) ----
    // Pure function: verified here so the _WIN32 runner's argv
    // fidelity does not depend on a Windows machine to test.
    {
        CHECK_EQ(windows_quote_arg("ffmpeg"), "ffmpeg");
        CHECK_EQ(windows_quote_arg(""), "\"\"");
        CHECK_EQ(windows_quote_arg("-i"), "-i");
        CHECK_EQ(windows_quote_arg("a b.mp4"), "\"a b.mp4\"");
        CHECK_EQ(windows_quote_arg("a\tb"), "\"a\tb\"");
        // Embedded quote is backslash-escaped.
        CHECK_EQ(windows_quote_arg("a\"b"), "\"a\\\"b\"");
        // Backslashes not before a quote stay literal, quoted or not.
        CHECK_EQ(windows_quote_arg("C:\\dir\\file.mp4"), "C:\\dir\\file.mp4");
        CHECK_EQ(windows_quote_arg("C:\\my dir\\file.mp4"),
                 "\"C:\\my dir\\file.mp4\"");
        // Trailing backslash before the closing quote doubles.
        CHECK_EQ(windows_quote_arg("C:\\my dir\\"), "\"C:\\my dir\\\\\"");
        // Backslash run before an embedded quote: doubled + escape.
        CHECK_EQ(windows_quote_arg("a\\\\\"b"), "\"a\\\\\\\\\\\"b\"");
        // cmd.exe metacharacters are data, not syntax: no cmd.exe
        // is involved, so they need (and get) no escaping beyond
        // the space rule.
        CHECK_EQ(windows_quote_arg("a&b|c%d^e"), "a&b|c%d^e");
        CHECK_EQ(windows_command_line({"ffmpeg", "-i", "a b.mp4", "-y"}),
                 "ffmpeg -i \"a b.mp4\" -y");
        CHECK_EQ(windows_command_line({}), "");
    }

    // ---- StreamingChild (ffmpeg stdin pipe) ----
    {
        // Missing binary: spawn fails immediately, no child.
        CHECK(!spawn_streaming_child({"ytdlp-no-such-bin-xyz"}));
        CHECK(!spawn_streaming_child({}));
        // Stream 256 KiB (several pipe buffers) through cat into
        // a file and verify it arrives byte-identical: this is
        // the download-while-converting data path.
        {
            std::string dir = tmpdir("stream");
            std::string file = dir + "/out.bin";
            auto child = spawn_streaming_child(
                {"/bin/sh", "-c", "cat > \"$1\"", "sh", file});
            CHECK(child.has_value());
            std::string payload;
            for (int i = 0; i < 256 * 1024; ++i)
                payload += static_cast<char>(i % 251);
            if (child) {
                size_t off = 0;
                bool ok = true;
                while (off < payload.size()) {
                    size_t chunk = std::min<size_t>(65536, payload.size() - off);
                    ok &= child->write_stdin(payload.data() + off, chunk);
                    off += chunk;
                }
                CHECK(ok);
                child->close_stdin();
                CHECK_EQ(child->wait(), 0);
                CHECK_EQ(child->wait(), 0);
            }
            std::ifstream in(file, std::ios::binary);
            std::string got((std::istreambuf_iterator<char>(in)),
                            std::istreambuf_iterator<char>());
            CHECK_EQ(got.size(), payload.size());
            CHECK(got == payload);
            fs::remove_all(dir);
        }
        // Writing to a child that already exited fails cleanly
        // (EPIPE), never SIGPIPE-kills this process.
        auto dead = spawn_streaming_child({kTrueBin});
        CHECK(dead.has_value());
        if (dead) {
            CHECK_EQ(dead->wait(), 0);
        }
        // Destructor reaps: spawn, drop without wait, then a
        // following run_process still works (no zombie wedge).
        {
            auto dropped = spawn_streaming_child({"/bin/cat"});
            CHECK(dropped.has_value());
            if (dropped) dropped->write_stdin("x", 1);
        }
        CHECK_EQ(run_process({kTrueBin}).returncode, 0);
    }


    // ---- process-tree teardown / timeout / stdin ----
#if defined(__unix__) || defined(__APPLE__)
#if defined(__linux__)
    {
        // Watchdog kill reaches a grandchild that called
        // setsid itself (outside the child's process group).
        std::string dir = tmpdir("setsid_watchdog");
        std::string file = dir + "/out.bin";
        write_file(file, "");
        ProcessOptions opts;
        opts.watchdog = [&] {
            std::error_code ec;
            auto size = fs::file_size(file, ec);
            return !ec && size > 200;
        };
        auto t0 = std::chrono::steady_clock::now();
        ProcessResult r = run_process(
            {"/bin/sh", "-c",
             "setsid /bin/sh -c 'while :; do echo xxxxxxxxxxxxxxxxxxxx >> \"$0\"; "
             "sleep 0.01; done' \"$0\" & wait",
             file},
            opts);
        double secs = std::chrono::duration<double>(
                          std::chrono::steady_clock::now() - t0)
                          .count();
        CHECK(r.watchdog_killed);
        CHECK(secs < 5.0);
        std::error_code ec;
        auto size1 = fs::file_size(file, ec);
        std::this_thread::sleep_for(std::chrono::milliseconds(300));
        CHECK_EQ(fs::file_size(file, ec), size1);
        fs::remove_all(dir);
    }
    {
        // Normal exit: a double-forked, setsid daemon left
        // behind is killed instead of orphaned still writing.
        std::string dir = tmpdir("daemon_exit");
        std::string file = dir + "/out.bin";
        write_file(file, "");
        ProcessResult r = run_process(
            {"/bin/sh", "-c",
             "(setsid /bin/sh -c 'while :; do echo xxxxxxxxxxxxxxxxxxxx >> \"$0\"; "
             "sleep 0.01; done' \"$0\" &); echo done",
             file});
        CHECK_EQ(r.returncode, 0);
        std::error_code ec;
        auto size1 = fs::file_size(file, ec);
        std::this_thread::sleep_for(std::chrono::milliseconds(300));
        CHECK_EQ(fs::file_size(file, ec), size1);
        fs::remove_all(dir);
    }
#endif  // __linux__ (setsid-daemon capture needs the /proc token scan)
    {
        // Timeout: finite, reported, tree killed.
        ProcessOptions opts;
        opts.timeout = std::chrono::milliseconds(300);
        auto t0 = std::chrono::steady_clock::now();
        ProcessResult r = run_process({"/bin/sh", "-c", "sleep 10"}, opts);
        double secs = std::chrono::duration<double>(
                          std::chrono::steady_clock::now() - t0)
                          .count();
        CHECK(r.timed_out);
        CHECK_EQ(r.term_signal, 9);
        CHECK(secs < 3.0);
    }
    {
        // stdin defaults to /dev/null: cat sees EOF at once
        // instead of blocking on the terminal.
        auto t0 = std::chrono::steady_clock::now();
        ProcessResult r = run_process({"/bin/cat"});
        double secs = std::chrono::duration<double>(
                          std::chrono::steady_clock::now() - t0)
                          .count();
        CHECK_EQ(r.returncode, 0);
        CHECK(r.stdout_text.empty());
        CHECK(secs < 3.0);
        // A child that never reads stdin cannot block the
        // writer: 1 MiB of stdin_data to a sleeping child is
        // cut off by the timeout, not by pipe capacity.
        ProcessOptions opts;
        opts.stdin_data = std::string(1 << 20, 'x');
        opts.timeout = std::chrono::milliseconds(300);
        t0 = std::chrono::steady_clock::now();
        r = run_process({"/bin/sh", "-c", "sleep 10"}, opts);
        secs = std::chrono::duration<double>(
                   std::chrono::steady_clock::now() - t0)
                   .count();
        CHECK(r.timed_out);
        CHECK(secs < 3.0);
    }
#if defined(__linux__)
    {
        // SIGINT to this process: forwarded to the child's
        // group, a SIGINT-ignoring child and its setsid
        // grandchild are SIGKILLed after the grace period,
        // and the caller's own handler runs afterwards
        // (re-raise), so Ctrl-C is neither swallowed nor
        // leaves orphans.
        static std::atomic<int> sigint_seen{0};
        sigint_seen = 0;
        struct sigaction action {};
        action.sa_handler = [](int) { sigint_seen.fetch_add(1); };
        sigemptyset(&action.sa_mask);
        struct sigaction old_action {};
        CHECK(::sigaction(SIGINT, &action, &old_action) == 0);
        std::string dir = tmpdir("sigint_tree");
        std::string file = dir + "/out.bin";
        write_file(file, "");
        std::thread sender([] {
            std::this_thread::sleep_for(std::chrono::milliseconds(300));
            ::kill(::getpid(), SIGINT);
        });
        auto t0 = std::chrono::steady_clock::now();
        ProcessResult r = run_process(
            {"/bin/sh", "-c",
             "trap '' INT; setsid /bin/sh -c 'while :; do "
             "echo xxxxxxxxxxxxxxxxxxxx >> \"$0\"; sleep 0.01; done' \"$0\" & "
             "while :; do sleep 1; done",
             file});
        double secs = std::chrono::duration<double>(
                          std::chrono::steady_clock::now() - t0)
                          .count();
        sender.join();
        ::sigaction(SIGINT, &old_action, nullptr);
        CHECK_EQ(sigint_seen.load(), 1);
        CHECK_EQ(r.term_signal, 9);
        CHECK(secs < 6.0);
        std::error_code ec;
        auto size1 = fs::file_size(file, ec);
        std::this_thread::sleep_for(std::chrono::milliseconds(300));
        CHECK_EQ(fs::file_size(file, ec), size1);
        fs::remove_all(dir);
    }
    {
        // StreamingChild wait() kills a setsid grandchild the
        // child left behind.
        std::string dir = tmpdir("stream_grandchild");
        std::string file = dir + "/out.bin";
        write_file(file, "");
        auto child = spawn_streaming_child(
            {"/bin/sh", "-c",
             "setsid /bin/sh -c 'while :; do echo xxxxxxxxxxxxxxxxxxxx >> \"$0\"; "
             "sleep 0.01; done' \"$0\" & cat > /dev/null",
             file});
        CHECK(child.has_value());
        if (child) {
            CHECK(child->write_stdin("x", 1));
            child->close_stdin();
            CHECK_EQ(child->wait(), 0);
        }
        std::error_code ec;
        auto size1 = fs::file_size(file, ec);
        std::this_thread::sleep_for(std::chrono::milliseconds(300));
        CHECK_EQ(fs::file_size(file, ec), size1);
        fs::remove_all(dir);
    }
#endif  // __linux__
    {
        // merge_stderr without capture_stdout: merge is
        // ignored and stderr is still captured (this used to
        // dup2 an uncreated pipe and fail the spawn).
        ProcessOptions opts;
        opts.capture_stdout = false;
        opts.merge_stderr = true;
        ProcessResult r = run_process(
            {"/bin/sh", "-c", "echo out; echo err >&2"}, opts);
        CHECK_EQ(r.returncode, 0);
        CHECK(r.stderr_text.find("err") != std::string::npos);
        // Stderr truncation is reported, not silent.
        ProcessOptions cap;
        cap.max_output_bytes = 1024;
        cap.max_stderr_bytes = 4;
        r = run_process(
            {"/bin/sh", "-c", "printf 0123456789 >&2"}, cap);
        CHECK_EQ(r.returncode, 0);
        CHECK(r.stderr_limit_exceeded);
        CHECK_EQ(r.stderr_text.size(), size_t(4));
        // A zero cap is literal zero, never unlimited: a
        // spent budget (curl body cap, --max-filesize)
        // computes to 0, and the first captured byte must
        // already report overflow.  "No cap specified" is
        // the separate 16 MiB default.
        CHECK_EQ(ProcessOptions{}.max_output_bytes,
                 size_t(16) << 20);
        ProcessOptions zero;
        zero.max_output_bytes = 0;
        r = run_process({"/bin/sh", "-c", "printf x"}, zero);
        CHECK_EQ(r.returncode, 0);
        CHECK(r.output_limit_exceeded);
        CHECK(r.stdout_text.empty());
        // Empty output fits a zero cap.
        r = run_process({"/bin/sh", "-c", "true"}, zero);
        CHECK_EQ(r.returncode, 0);
        CHECK(!r.output_limit_exceeded);
        CHECK(r.stdout_text.empty());
        // Megabytes through a zero cap stay discarded.
        r = run_process(
            {"/bin/sh", "-c", "head -c 5000000 /dev/zero"}, zero);
        CHECK(r.output_limit_exceeded);
        CHECK(r.stdout_text.empty());
        // With kill_on_output_limit the tree dies at the
        // first byte instead of draining to completion.
        zero.kill_on_output_limit = true;
        auto zero_t0 = std::chrono::steady_clock::now();
        r = run_process(
            {"/bin/sh", "-c", "while :; do echo x; done"}, zero);
        double zero_secs = std::chrono::duration<double>(
                               std::chrono::steady_clock::now() -
                               zero_t0)
                               .count();
        CHECK(r.output_limit_exceeded);
        CHECK_EQ(r.term_signal, 9);
        CHECK(r.stdout_text.empty());
        CHECK(zero_secs < 5.0);
        // Stderr follows a zero stdout cap when it has no
        // cap of its own (max_stderr_bytes 0 = same as
        // stdout); an explicit stderr cap survives it.
        ProcessOptions zero_err;
        zero_err.max_output_bytes = 0;
        r = run_process(
            {"/bin/sh", "-c", "printf err >&2"}, zero_err);
        CHECK(r.stderr_limit_exceeded);
        CHECK(r.stderr_text.empty());
        zero_err.max_stderr_bytes = 1024;
        r = run_process(
            {"/bin/sh", "-c", "printf err >&2"}, zero_err);
        CHECK(!r.stderr_limit_exceeded);
        CHECK_EQ(r.stderr_text, "err");
    }
    {
        // StreamingChild deadline: wait() kills a hung child
        // instead of blocking forever, and reports it.
        ProcessOptions opts;
        opts.timeout = std::chrono::milliseconds(300);
        auto child = spawn_streaming_child(
            {"/bin/sh", "-c", "cat > /dev/null; sleep 10"}, opts);
        CHECK(child.has_value());
        auto t0 = std::chrono::steady_clock::now();
        if (child) {
            child->close_stdin();
            CHECK_EQ(child->wait(), 128 + 9);
            CHECK(child->timed_out());
        }
        double secs = std::chrono::duration<double>(
                          std::chrono::steady_clock::now() - t0)
                          .count();
        CHECK(secs < 3.0);
        // Deadline during write: a child that never reads
        // stdin cannot hold the writer past the timeout.
        auto child2 = spawn_streaming_child(
            {"/bin/sh", "-c", "sleep 10"}, opts);
        CHECK(child2.has_value());
        t0 = std::chrono::steady_clock::now();
        if (child2) {
            std::string payload(1 << 20, 'x');
            CHECK(!child2->write_stdin(payload.data(),
                                       payload.size()));
            CHECK(child2->timed_out());
            CHECK_EQ(child2->wait(), 128 + 9);
        }
        secs = std::chrono::duration<double>(
                   std::chrono::steady_clock::now() - t0)
                   .count();
        CHECK(secs < 3.0);
    }
    {
        // The deadline is enforced by the watchdog thread,
        // not only from write_stdin()/wait(): spawn with a
        // 300 ms timeout, touch nothing, and the tree is
        // already dead with timed_out() set (polled, so this
        // costs ~the deadline, not a fixed 900 ms).
        ProcessOptions opts;
        opts.timeout = std::chrono::milliseconds(300);
        auto child = spawn_streaming_child(
            {"/bin/sh", "-c", "cat > /dev/null; sleep 10"}, opts);
        CHECK(child.has_value());
        if (child)
            CHECK(wait_until([&] { return child->timed_out(); }));
        if (child) {
            CHECK(child->timed_out());
            auto t0 = std::chrono::steady_clock::now();
            CHECK_EQ(child->wait(), 128 + 9);
            double secs = std::chrono::duration<double>(
                              std::chrono::steady_clock::now() - t0)
                              .count();
            CHECK(secs < 1.0);
            // A write after wait() must not signal anything:
            // the root is reaped and its pid may be recycled.
            CHECK(!child->write_stdin("x", 1));
        }
        // Idle deadline: one write, then silence past the
        // idle limit while stdin is still open.
        ProcessOptions idle;
        idle.stream_idle_timeout = std::chrono::milliseconds(300);
        auto idle_child = spawn_streaming_child(
            {"/bin/sh", "-c", "cat > /dev/null"}, idle);
        CHECK(idle_child.has_value());
        if (idle_child) {
            CHECK(idle_child->write_stdin("x", 1));
            CHECK(wait_until(
                [&] { return idle_child->timed_out(); }));
            CHECK(idle_child->timed_out());
            // timed_out() is set when the kill is initiated,
            // not when it lands: wait() closes stdin first, and
            // a cat that sees EOF before SIGKILL arrives exits
            // 0, masking the 137. Give the kill time to land
            // (the old fixed 900ms sleep hid this race).
            std::this_thread::sleep_for(
                std::chrono::milliseconds(250));
            CHECK_EQ(idle_child->wait(), 128 + 9);
        }
        // Steady writes keep the idle deadline from firing,
        // and closing stdin disarms it while the child
        // finishes.
        ProcessOptions steady;
        steady.stream_idle_timeout = std::chrono::milliseconds(400);
        auto steady_child = spawn_streaming_child(
            {"/bin/sh", "-c", "cat > /dev/null"}, steady);
        CHECK(steady_child.has_value());
        if (steady_child) {
            bool ok = true;
            for (int i = 0; i < 10; ++i) {
                ok &= steady_child->write_stdin("x", 1);
                std::this_thread::sleep_for(
                    std::chrono::milliseconds(60));
            }
            CHECK(ok);
            steady_child->close_stdin();
            CHECK_EQ(steady_child->wait(), 0);
            CHECK(!steady_child->timed_out());
        }
        // A write blocked on a child that never reads is cut
        // off by the idle deadline, not by pipe capacity.
        auto blocked = spawn_streaming_child(
            {"/bin/sh", "-c", "sleep 10"}, idle);
        CHECK(blocked.has_value());
        if (blocked) {
            std::string payload(1 << 20, 'x');
            auto t0 = std::chrono::steady_clock::now();
            CHECK(!blocked->write_stdin(payload.data(),
                                        payload.size()));
            double secs = std::chrono::duration<double>(
                              std::chrono::steady_clock::now() - t0)
                              .count();
            CHECK(secs < 3.0);
            CHECK(blocked->timed_out());
            CHECK_EQ(blocked->wait(), 128 + 9);
        }
        // Watchdog predicate likewise fires while the caller
        // is idle.
        std::atomic<bool> stop_flag{false};
        ProcessOptions watched;
        watched.watchdog = [&] { return stop_flag.load(); };
        auto watched_child = spawn_streaming_child(
            {"/bin/sh", "-c", "cat > /dev/null; sleep 10"}, watched);
        CHECK(watched_child.has_value());
        stop_flag.store(true);
        if (watched_child)
            CHECK(wait_until(
                [&] { return watched_child->watchdog_killed(); }));
        if (watched_child) {
            CHECK(watched_child->watchdog_killed());
            CHECK_EQ(watched_child->wait(), 128 + 9);
        }
        // Clean exit before the deadline is not a timeout,
        // even when wait() happens after it, and a late
        // write signals nothing.
        // Longer deadline than the 300 ms above: spawn/exec
        // latency on MSYS2 can straddle 300 ms, which would
        // make the timeout legitimate rather than a race.
        // 1200 ms keeps a 4x margin over that straddle while
        // not parking the suite for 4.6 s.
        ProcessOptions clean_opts;
        clean_opts.timeout = std::chrono::milliseconds(1200);
        auto clean =
            spawn_streaming_child({kTrueBin}, clean_opts);
        CHECK(clean.has_value());
        if (clean) {
            std::this_thread::sleep_for(
                std::chrono::milliseconds(1500));
            CHECK_EQ(clean->wait(), 0);
            CHECK(!clean->timed_out());
            CHECK(!clean->write_stdin("x", 1));
            CHECK(!clean->timed_out());
        }
    }
#if defined(__linux__)
    {
        // Root exits leaving a setsid daemon behind: the
        // watchdog thread tears the daemon down promptly,
        // without waiting for wait().
        std::string dir = tmpdir("stream_daemon_exit");
        std::string file = dir + "/out.bin";
        write_file(file, "");
        auto child = spawn_streaming_child(
            {"/bin/sh", "-c",
             "setsid /bin/sh -c 'while :; do echo "
             "xxxxxxxxxxxxxxxxxxxx >> \"$0\"; sleep 0.01; "
             "done' \"$0\" & exit 0",
             file});
        CHECK(child.has_value());
        std::this_thread::sleep_for(std::chrono::milliseconds(600));
        std::error_code ec;
        auto size1 = fs::file_size(file, ec);
        std::this_thread::sleep_for(std::chrono::milliseconds(300));
        CHECK_EQ(fs::file_size(file, ec), size1);
        if (child) CHECK_EQ(child->wait(), 0);
        fs::remove_all(dir);
    }
    {
        // Env-scrubbed daemon that stays in the child's
        // session (double-fork, no setsid, token unset):
        // caught by the session scan even without a cgroup.
        std::string dir = tmpdir("daemon_scrub_session");
        std::string file = dir + "/out.bin";
        write_file(file, "");
        ProcessResult r = run_process(
            {"/bin/sh", "-c",
             "(env -i /bin/sh -c 'while :; do echo "
             "xxxxxxxxxxxxxxxxxxxx >> \"$0\"; sleep 0.01; done' "
             "\"$0\" &); echo done",
             file});
        CHECK_EQ(r.returncode, 0);
        std::error_code ec;
        auto size1 = fs::file_size(file, ec);
        std::this_thread::sleep_for(std::chrono::milliseconds(300));
        CHECK_EQ(fs::file_size(file, ec), size1);
        fs::remove_all(dir);
    }
    {
        // Same scrubbed session daemon with the cgroup
        // explicitly disabled: the /proc snapshot taken
        // while the root was unreaped must catch it, and an
        // unrelated session leader must not be touched by
        // the session scan.
        pid_t unrelated = ::fork();
        CHECK(unrelated >= 0);
        if (unrelated == 0) {
            ::setsid();
            ::sleep(10);
            ::_exit(0);
        }
        std::string dir = tmpdir("daemon_scrub_no_cgroup");
        std::string file = dir + "/out.bin";
        write_file(file, "");
        ::setenv("YTDLP_CPP_NO_CGROUP", "1", 1);
        ProcessResult r = run_process(
            {"/bin/sh", "-c",
             "(env -i /bin/sh -c 'while :; do echo "
             "xxxxxxxxxxxxxxxxxxxx >> \"$0\"; sleep 0.01; done' "
             "\"$0\" &); echo done",
             file});
        ::unsetenv("YTDLP_CPP_NO_CGROUP");
        CHECK_EQ(r.returncode, 0);
        std::error_code ec;
        auto size1 = fs::file_size(file, ec);
        std::this_thread::sleep_for(std::chrono::milliseconds(300));
        CHECK_EQ(fs::file_size(file, ec), size1);
        if (unrelated > 0) {
            CHECK(::kill(unrelated, 0) == 0);
            ::kill(unrelated, SIGKILL);
            int status = 0;
            ::waitpid(unrelated, &status, 0);
        }
        fs::remove_all(dir);
    }
    {
        // Env-scrubbed setsid daemon: only cgroup containment
        // can catch it, so assert the kill only where our
        // cgroup is actually writable (delegated slice);
        // elsewhere this is the documented fallback limit.
        bool cgroup_writable = false;
        {
            std::ifstream cg("/proc/self/cgroup");
            std::string line;
            while (std::getline(cg, line)) {
                if (line.rfind("0::", 0) == 0) {
                    std::string base = "/sys/fs/cgroup" +
                        (line.substr(3) == "/" ? "" : line.substr(3));
                    cgroup_writable =
                        ::access(base.c_str(), W_OK) == 0;
                }
            }
        }
        if (cgroup_writable) {
            std::string dir = tmpdir("daemon_scrub_setsid");
            std::string file = dir + "/out.bin";
            write_file(file, "");
            ProcessResult r = run_process(
                {"/bin/sh", "-c",
                 "(setsid env -i /bin/sh -c 'while :; do echo "
                 "xxxxxxxxxxxxxxxxxxxx >> \"$0\"; sleep 0.01; "
                 "done' \"$0\" &); echo done",
                 file});
            CHECK_EQ(r.returncode, 0);
            std::error_code ec;
            auto size1 = fs::file_size(file, ec);
            std::this_thread::sleep_for(
                std::chrono::milliseconds(300));
            CHECK_EQ(fs::file_size(file, ec), size1);
            fs::remove_all(dir);
        }
    }
#endif  // __linux__
#endif

    {
    CHECK_EQ(metadata_field_to_template("title"), "%(title)s");
    Value info = parse_json("{\"title\":\"Artist - Song\"}");
    auto evaluate = [](const std::string& tmpl, const Value& i) {
      return tmpl == "%(title)s" ? i.get_string("title") : tmpl;
    };
    Value out = metadata_parse_from_field(
        info, {"title:%(artist)s - %(track)s"}, evaluate);
    CHECK_EQ(out.get_string("artist"), "Artist");
    CHECK_EQ(out.get_string("track"), "Song");
    Value replaced = metadata_replace_in_field(out, "title", " - ", " / ");
    CHECK_EQ(replaced.get_string("title"), "Artist / Song");
  }
  CHECK(sponsorblock_category_known("sponsor"));
  CHECK(sponsorblock_category_skippable("sponsor"));
  CHECK(!sponsorblock_category_skippable("chapter"));
  CHECK_EQ(sponsorblock_api_url("sponsor.ajay.app"),
           "https://sponsor.ajay.app");
  CHECK(!sponsorblock_segment_keep(0, 0, 100, 100, "sponsor"));
  CHECK(sponsorblock_segment_keep(10, 20, 100, 100, "sponsor"));
  return test_finish("postprocessor");
}
