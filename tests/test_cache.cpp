// Tests for cache (port of yt_dlp/cache.py).
// Python has no dedicated test_cache.py, so expected values were
// captured by running the Python Cache with a fake YDL first
// (see /tmp/ytport/probe3.py), then pinned here.
#include "test_common.hpp"
#include "../src/cache.hpp"

#include <cstdlib>
#include <cstring>
#include <fstream>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

using namespace ytdlp;

static bool contains(const std::string& s, const std::string& sub) {
    return s.find(sub) != std::string::npos;
}

static std::string read_file(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

static bool write_file(const std::string& path, const std::string& content) {
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out) return false;
    out << content;
    return static_cast<bool>(out);
}

static bool file_exists(const std::string& path) {
    struct stat st {};
    return ::stat(path.c_str(), &st) == 0;
}

static std::string mk_tmpdir(const std::string& prefix) {
    std::string tmpl = "/tmp/" + prefix + "_XXXXXX";
    std::vector<char> buf(tmpl.begin(), tmpl.end());
    buf.push_back('\0');
    char* dir = ::mkdtemp(buf.data());
    return dir ? std::string(dir) : std::string();
}

struct TestCb {
    CacheCallbacks cb;
    std::vector<std::string> debugs, warns, screens;
    TestCb() {
        cb.write_debug = [this](const std::string& m) { debugs.push_back(m); };
        cb.report_warning = [this](const std::string& m) { warns.push_back(m); };
        cb.to_screen = [this](const std::string& m) { screens.push_back(m); };
    }
};

int main() {
    // ---- expand_path ----
    {
        ::setenv("HOME", "/tmp/fakehome", 1);
        ::unsetenv("UNDEFINED_VAR_xyz");
        CHECK_EQ(expand_path("~/x"), "/tmp/fakehome/x");
        CHECK_EQ(expand_path("~"), "/tmp/fakehome");
        CHECK_EQ(expand_path("$HOME/x"), "/tmp/fakehome/x");
        CHECK_EQ(expand_path("${HOME}/x"), "/tmp/fakehome/x");
        CHECK_EQ(expand_path("$UNDEFINED_VAR_xyz/x"), "$UNDEFINED_VAR_xyz/x");
#if defined(__linux__)
        CHECK_EQ(expand_path("~root/x"), "/root/x");
#endif
        CHECK_EQ(expand_path("plain/path"), "plain/path");
        CHECK_EQ(expand_path("$HOME"), "/tmp/fakehome");
    }

    std::string tmp = mk_tmpdir("test_cache");
    CHECK(!tmp.empty());
    std::string root = tmp + "/yt-dlp-cache";

    // ---- cache_filename quoting (urllib.parse.quote + '%' -> ',') ----
    {
        TestCb t;
        Cache c(CacheConfig{root, true}, t.cb);
        CHECK_EQ(c.cache_filename("sec", "a/b c"), root + "/sec/a,2Fb,20c.json");
        CHECK_EQ(c.cache_filename("sec", "\xE6\x97\xA5\xE6\x9C\xAC\xE8\xAA\x9E\xE3\x82\xAD\xE3\x83\xBC"),
                 root + "/sec/,E6,97,A5,E6,9C,AC,E8,AA,9E,E3,82,AD,E3,83,BC.json");
        CHECK_EQ(c.cache_filename("sec", "100%key"), root + "/sec/100,25key.json");
        CHECK_EQ(c.cache_filename("sec", ".hidden"), root + "/sec/.hidden.json");
        CHECK_THROWS(c.cache_filename("bad/sec", "k"));
        CHECK_THROWS(c.cache_filename("bad sec", "k"));
        CHECK_THROWS(c.cache_filename("bad:sec", "k"));
        CHECK_THROWS(c.cache_filename("", "k"));
    }

    // ---- store / load round-trip ----
    {
        TestCb t;
        Cache c(CacheConfig{root, true}, t.cb);
        CHECK(c.enabled());
        c.store("sec", "my key", "{\"a\": [1, 2, {\"b\": \"x\"}], \"n\": null, \"f\": 1.5, \"s\": \"h\xC3\xA9llo\"}");
        CHECK_EQ(t.debugs.size(), size_t(1));
        CHECK_EQ(t.debugs[0], "Saving sec.my key to cache");
        CHECK(t.warns.empty());
        // On-disk wrapper shape.
        CHECK_EQ(read_file(c.cache_filename("sec", "my key")),
                 "{\"yt-dlp_version\": \"2026.12.06\", \"data\": {\"a\": [1, 2, {\"b\": \"x\"}], "
                 "\"n\": null, \"f\": 1.5, \"s\": \"h\xC3\xA9llo\"}}");
        auto v = c.load("sec", "my key");
        CHECK(v.has_value());
        CHECK_EQ(*v, "{\"a\": [1, 2, {\"b\": \"x\"}], \"n\": null, \"f\": 1.5, \"s\": \"h\xC3\xA9llo\"}");
        CHECK(!c.load("sec", "nope").has_value());
        // min_ver: old enough passes, newer discards with a debug line.
        CHECK(c.load("sec", "my key", "json", "2020.01.01").has_value());
        CHECK(!c.load("sec", "my key", "json", "2999.01.01").has_value());
        CHECK_EQ(t.debugs.back(), "Discarding old cache from version 2026.12.06 (needs 2999.01.01)");
        // Scalar / empty data round-trips.
        c.store("sec", "num", "42");
        CHECK_EQ(c.load("sec", "num").value_or(""), "42");
        c.store("sec", "str", "\"hi\"");
        CHECK_EQ(c.load("sec", "str").value_or(""), "\"hi\"");
        c.store("sec", "empty", "{}");
        CHECK_EQ(c.load("sec", "empty").value_or(""), "{}");
        // Bad dtype / bad data.
        CHECK_THROWS(c.store("sec", "k", "{}", "yaml"));
        CHECK_THROWS(c.load("sec", "k", "yaml"));
        size_t warns_before = t.warns.size();
        c.store("sec", "baddata", "{not json");
        CHECK_EQ(t.warns.size(), warns_before + 1);
        CHECK(contains(t.warns.back(), "Writing cache to"));
        CHECK(!file_exists(c.cache_filename("sec", "baddata")));
    }

    // ---- legacy file without the version wrapper ----
    {
        TestCb t;
        Cache c(CacheConfig{root, true}, t.cb);
        std::string fn = c.cache_filename("sec", "legacy");
        CHECK(write_file(fn, "{\"x\": 1}"));
        CHECK_EQ(c.load("sec", "legacy").value_or(""), "{\"x\": 1}");
        CHECK(c.load("sec", "legacy", "json", "2020.01.01").has_value());
        CHECK(!c.load("sec", "legacy", "json", "2999.01.01").has_value());
        CHECK_EQ(t.debugs.back(), "Discarding old cache from version 2022.08.19 (needs 2999.01.01)");
        // Non-object legacy file.
        std::string fn2 = c.cache_filename("sec", "legacy2");
        CHECK(write_file(fn2, "[1, 2]"));
        CHECK_EQ(c.load("sec", "legacy2").value_or(""), "[1, 2]");
    }

    // ---- corrupt file: warning with the file size, then default ----
    {
        TestCb t;
        Cache c(CacheConfig{root, true}, t.cb);
        std::string fn = c.cache_filename("sec", "bad");
        CHECK(write_file(fn, "{not json"));
        CHECK(!c.load("sec", "bad").has_value());
        CHECK_EQ(t.warns.size(), size_t(1));
        CHECK(contains(t.warns[0], "Cache retrieval from " + fn + " failed (9)"));
        // Version present but no 'data' key: same warning path.
        std::string fn3 = c.cache_filename("sec", "nodata");
        CHECK(write_file(fn3, "{\"yt-dlp_version\": \"2026.12.06\"}"));
        CHECK(!c.load("sec", "nodata").has_value());
        CHECK_EQ(t.warns.size(), size_t(2));
        // Bad version string with a min_ver: ValueError in Python -> warning path.
        // (Without min_ver Python short-circuits and never parses the version.)
        std::string fn4 = c.cache_filename("sec", "badver");
        CHECK(write_file(fn4, "{\"yt-dlp_version\": \"abc\", \"data\": 1}"));
        CHECK(!c.load("sec", "badver", "json", "2020.01.01").has_value());
        CHECK_EQ(t.warns.size(), size_t(3));
        CHECK_EQ(c.load("sec", "badver").value_or(""), "1");  // no min_ver: returned as-is
        // Missing file: silent, no warning.
        CHECK(!c.load("sec", "never-existed").has_value());
        CHECK_EQ(t.warns.size(), size_t(3));
    }

    // ---- default root (XDG_CACHE_HOME / ~/.cache) ----
    {
        ::setenv("HOME", "/tmp/fakehome", 1);
        ::unsetenv("XDG_CACHE_HOME");
        Cache c1(CacheConfig{std::nullopt, true});
        CHECK_EQ(c1.root_dir(), "/tmp/fakehome/.cache/yt-dlp");
        ::setenv("XDG_CACHE_HOME", "/tmp/xdgtest", 1);
        Cache c2(CacheConfig{std::nullopt, true});
        CHECK_EQ(c2.root_dir(), "/tmp/xdgtest/yt-dlp");
        ::unsetenv("XDG_CACHE_HOME");
    }

    // ---- disabled cache ----
    {
        TestCb t;
        Cache c(CacheConfig{root, false}, t.cb);
        CHECK(!c.enabled());
        c.store("s", "k", "{}");
        CHECK(!file_exists(c.cache_filename("s", "k")));
        CHECK(!c.load("s", "k").has_value());
        CHECK(t.debugs.empty() && t.warns.empty());
        c.remove();
        CHECK_EQ(t.screens.size(), size_t(1));
        CHECK_EQ(t.screens[0],
                 "Cache is disabled (Did you combine --no-cache-dir and --rm-cache-dir?)");
    }

    // ---- store failure warns (unwritable root) ----
    {
        TestCb t;
        Cache c(CacheConfig{"/proc/nope/cache", true}, t.cb);
        c.store("s", "k", "{}");
        CHECK_EQ(t.warns.size(), size_t(1));
        CHECK(contains(t.warns[0], "Writing cache to"));
    }

    // ---- remove() ----
    {
        TestCb t;
        Cache c(CacheConfig{root, true}, t.cb);
        CHECK(file_exists(root));
        c.remove();
        CHECK(!file_exists(root));
        CHECK_EQ(t.screens.size(), size_t(3));
        CHECK_EQ(t.screens[0], "Removing cache dir " + root + " .");
        CHECK_EQ(t.screens[1], ".");
        CHECK_EQ(t.screens[2], ".");
        // Removing a missing dir: only the first and last screens.
        TestCb t2;
        Cache c2(CacheConfig{root, true}, t2.cb);
        c2.remove();
        CHECK_EQ(t2.screens.size(), size_t(2));
        CHECK_EQ(t2.screens[0], "Removing cache dir " + root + " .");
        CHECK_EQ(t2.screens[1], ".");
    }
    {
        // Refuses a dir that does not look like a cache dir.
        TestCb t;
        Cache c(CacheConfig{"/var/plain_xyz", true}, t.cb);
        CHECK_THROWS(c.remove());
    }

    // ---- security boundaries ----
    {
        TestCb t;
        Cache c(CacheConfig{root, true}, t.cb);
        // "." / ".." sections are traversal, not names.
        CHECK_THROWS(c.cache_filename(".", "k"));
        CHECK_THROWS(c.cache_filename("..", "k"));
        CHECK_THROWS(c.cache_filename("sec", "k", ".."));
        CHECK_THROWS(c.cache_filename("sec", "k", "../json"));
        CHECK_THROWS(c.cache_filename("sec", "k", "a/b"));
        // "..." / "..foo" are ordinary names and stay valid.
        CHECK_EQ(c.cache_filename("...", "k"), root + "/.../k.json");
        CHECK_EQ(c.cache_filename("..foo", "k"), root + "/..foo/k.json");
        // store() with a traversal section must not write above root
        // (cache_filename throws before store's warning try block).
        CHECK_THROWS(c.store("..", "evil", "{}"));
        CHECK_THROWS(c.load("..", "evil"));
        CHECK(!file_exists(tmp + "/evil.json"));
    }
    {
        // Deeply nested JSON: capped, warning path, no stack overflow.
        TestCb t;
        std::string root2 = tmp + "/yt-dlp-cache2";
        Cache c(CacheConfig{root2, true}, t.cb);
        std::string deep(5000, '[');
        deep += std::string(5000, ']');
        c.store("sec", "deep", deep);
        CHECK_EQ(t.warns.size(), size_t(1));  // rejected on store
        CHECK(!file_exists(c.cache_filename("sec", "deep")));
        // Same payload planted on disk: load warns and returns nullopt.
        std::string fn = c.cache_filename("sec", "deep2");
        CHECK(::mkdir(root2.c_str(), 0755) == 0 || file_exists(root2));
        CHECK(::mkdir((root2 + "/sec").c_str(), 0755) == 0 || file_exists(root2 + "/sec"));
        CHECK(write_file(fn, "{\"yt-dlp_version\": \"2026.12.06\", \"data\": " + deep + "}"));
        CHECK(!c.load("sec", "deep2").has_value());
        CHECK_EQ(t.warns.size(), size_t(2));
        // Moderately nested JSON still round-trips.
        std::string ok = "1";
        for (int i = 0; i < 50; ++i) ok = "[" + ok + "]";
        c.store("sec", "nested", ok);
        CHECK_EQ(c.load("sec", "nested").value_or(""), ok);
        // Oversized version component: warning path, no escaping exception.
        std::string fn2 = c.cache_filename("sec", "bigver");
        CHECK(write_file(fn2, "{\"yt-dlp_version\": \"99999999999999999999999999.1\", \"data\": 1}"));
        CHECK(!c.load("sec", "bigver", "json", "2020.01.01").has_value());
        CHECK_EQ(t.warns.size(), size_t(3));
        // Oversized min_ver likewise.
        c.store("sec", "v", "1");
        CHECK(!c.load("sec", "v", "json", "99999999999999999999999999.1").has_value());
        CHECK_EQ(t.warns.size(), size_t(4));
        // Pre-planted symlink at the destination is replaced, not followed.
        std::string victim = tmp + "/victim.txt";
        CHECK(write_file(victim, "original"));
        std::string fn3 = c.cache_filename("sec", "linky");
        CHECK(::symlink(victim.c_str(), fn3.c_str()) == 0);
        c.store("sec", "linky", "{\"x\": 2}");
        CHECK_EQ(read_file(victim), "original");
        CHECK_EQ(c.load("sec", "linky").value_or(""), "{\"x\": 2}");
        // No temp files left behind.
        CHECK(!file_exists(fn3 + "." + std::to_string(::getpid()) + ".tmp"));
    }
    {
        // remove() refuses dangerous roots (none of these may delete).
        for (const char* bad : {"/", "/tmp", "/var/cache", "/var/tmp", "/etc",
                                "/home", "/root", "/var/plain_xyz",
                                "/tmp/../etc", "/home/user/tmp_backup"}) {
            TestCb t;
            Cache c(CacheConfig{std::string(bad), true}, t.cb);
            CHECK_THROWS(c.remove());
        }
#if defined(__APPLE__)
        // The /private spellings of the same system dirs (what
        // weakly_canonical makes of /tmp, /var/cache, /etc on
        // macOS) are refused too, spelled either way.
        for (const char* bad : {"/private/tmp", "/private/var/tmp",
                                "/private/var/cache", "/private/etc",
                                "/private/var", "/private"}) {
            TestCb t;
            Cache c(CacheConfig{std::string(bad), true}, t.cb);
            CHECK_THROWS(c.remove());
        }
#endif
        // $HOME itself and a bare .cache under it are refused.
        ::setenv("HOME", "/tmp/fakehome_cacheuser", 1);
        for (const char* bad : {"/tmp/fakehome_cacheuser",
                                "/tmp/fakehome_cacheuser/.cache"}) {
            TestCb t;
            Cache c(CacheConfig{std::string(bad), true}, t.cb);
            CHECK_THROWS(c.remove());
        }
#if !defined(_WIN32) && !defined(__CYGWIN__)
        // Symlinked root is refused and the target survives.
        // (MSYS symlinks do not report as symlinks reliably.)
        std::string real = tmp + "/real-cache-target";
        CHECK(::mkdir(real.c_str(), 0755) == 0);
        CHECK(write_file(real + "/keep.txt", "keep"));
        std::string link = tmp + "/link-cache";
        CHECK(::symlink(real.c_str(), link.c_str()) == 0);
        {
            TestCb t;
            Cache c(CacheConfig{link, true}, t.cb);
            CHECK_THROWS(c.remove());
        }
        CHECK_EQ(read_file(real + "/keep.txt"), "keep");
#endif
        // A regular file as root is refused, not deleted.
        std::string file_root = tmp + "/file-cache";
        CHECK(write_file(file_root, "data"));
        {
            TestCb t;
            Cache c(CacheConfig{file_root, true}, t.cb);
            CHECK_THROWS(c.remove());
        }
        CHECK_EQ(read_file(file_root), "data");
        // A normal cache dir under tmp still removes cleanly.
        std::string good = tmp + "/good-cache";
        CHECK(::mkdir(good.c_str(), 0755) == 0);
        CHECK(write_file(good + "/x.json", "{}"));
        {
            TestCb t;
            Cache c(CacheConfig{good, true}, t.cb);
            c.remove();
        }
        CHECK(!file_exists(good));
#if !defined(_WIN32) && !defined(__CYGWIN__)
        // fd-relative deletion: symlinks inside the tree (to a
        // file and to a directory outside it) are unlinked, their
        // targets survive; nested real dirs are removed.
        std::string tree = tmp + "/tree-cache";
        std::string outside = tmp + "/outside";
        CHECK(::mkdir(tree.c_str(), 0755) == 0);
        CHECK(::mkdir((tree + "/sub").c_str(), 0755) == 0);
        CHECK(::mkdir(outside.c_str(), 0755) == 0);
        CHECK(write_file(tree + "/sub/x.json", "{}"));
        CHECK(write_file(outside + "/keep.txt", "keep"));
        CHECK(::symlink((outside + "/keep.txt").c_str(),
                        (tree + "/file-link").c_str()) == 0);
        CHECK(::symlink(outside.c_str(), (tree + "/dir-link").c_str()) == 0);
        CHECK(::symlink("/etc", (tree + "/sub/etc-link").c_str()) == 0);
        {
            TestCb t;
            Cache c(CacheConfig{tree, true}, t.cb);
            c.remove();
        }
        CHECK(!file_exists(tree));
        CHECK_EQ(read_file(outside + "/keep.txt"), "keep");
        // Removing a cache dir that does not exist is a no-op.
        {
            TestCb t;
            Cache c(CacheConfig{tmp + "/missing-cache", true}, t.cb);
            c.remove();
        }
#endif
    }

#if defined(__unix__) || defined(__APPLE__)
    // ---- symlinked section dir / entry are refused ----
    {
        std::string outside = tmp + "/outside-cache-target";
        CHECK(::mkdir(outside.c_str(), 0755) == 0);
        CHECK(::mkdir(root.c_str(), 0755) == 0 || file_exists(root));
        CHECK(::symlink(outside.c_str(), (root + "/evilsec").c_str()) == 0);
        TestCb t;
        Cache c(CacheConfig{root, true}, t.cb);
        c.store("evilsec", "k", "{\"a\": 1}");
        CHECK(!t.warns.empty());  // refused, warned
        CHECK(!file_exists(outside + "/k.json"));
        // Entry swapped for a symlink: load must not follow it.
        CHECK(write_file(outside + "/planted.json",
                         "{\"yt-dlp_version\": \"2026.12.06\", \"data\": {\"x\": 1}}"));
        CHECK(::mkdir((root + "/sec2").c_str(), 0755) == 0);
        CHECK(::symlink((outside + "/planted.json").c_str(),
                        (root + "/sec2/k.json").c_str()) == 0);
        CHECK(!c.load("sec2", "k").has_value());
    {
        // Dot-final roots name the cwd/parent, not a cache dir:
        // ".", "..", "cache/.." and "" are refused even when an
        // ancestor component contains "cache" (they used to
        // delete the cwd/parent tree).
        std::string work = tmp + "/cache-work/sub";
        CHECK(::mkdir((tmp + "/cache-work").c_str(), 0755) == 0);
        CHECK(::mkdir(work.c_str(), 0755) == 0);
        CHECK(write_file(work + "/keep.txt", "keep"));
        char cwd[4096];
        CHECK(::getcwd(cwd, sizeof cwd) != nullptr);
        CHECK(::chdir(work.c_str()) == 0);
        for (const char* bad : {".", "./", "..", "../", "cache/..",
                                "cache/../", ""}) {
            TestCb t;
            Cache c(CacheConfig{std::string(bad), true}, t.cb);
            CHECK_THROWS(c.remove());
        }
        CHECK(::chdir(cwd) == 0);
        CHECK_EQ(read_file(work + "/keep.txt"), "keep");
        // A named cache dir under the same tree still removes.
        std::string named = tmp + "/cache-work/yt-cache";
        CHECK(::mkdir(named.c_str(), 0755) == 0);
        CHECK(write_file(named + "/x.json", "{}"));
        {
            TestCb t;
            Cache c(CacheConfig{named, true}, t.cb);
            c.remove();
        }
        CHECK(!file_exists(named));
        CHECK_EQ(read_file(work + "/keep.txt"), "keep");
    }
#if !defined(_WIN32) && !defined(__CYGWIN__)
    {
        // A symlinked section directory must not redirect
        // store()/load() outside the cache root.
        std::string root3 = tmp + "/section-cache";
        std::string outside = tmp + "/section-outside";
        CHECK(::mkdir(root3.c_str(), 0755) == 0);
        CHECK(::mkdir(outside.c_str(), 0755) == 0);
        CHECK(::symlink(outside.c_str(), (root3 + "/sec").c_str()) == 0);
        TestCb t;
        Cache c(CacheConfig{root3, true}, t.cb);
        c.store("sec", "k", "{\"x\": 1}");
        CHECK_EQ(t.warns.size(), size_t(1));
        CHECK(!file_exists(outside + "/k.json"));
        CHECK(write_file(outside + "/k.json",
                         "{\"yt-dlp_version\": \"2026.12.06\", "
                         "\"data\": {\"x\": 1}}"));
        CHECK(!c.load("sec", "k").has_value());
    }
#endif
    }
#endif

    int rc = ::system(("rm -rf " + tmp).c_str());
    (void)rc;
    return test_finish("test_cache");
}
