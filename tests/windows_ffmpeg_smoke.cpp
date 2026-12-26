// Native-Windows ffmpeg smoke test. NOT part of the CMake
// suite: the Windows CI job compiles this file plus
// src/process_runner.cpp with the mingw-w64 compiler into a
// native .exe and runs it from cmd.exe, exercising the
// CreateProcessW runner (argument quoting, exe-directory
// lookup, stdin streaming) against the native mingw ffmpeg --
// the exact path a native Windows build would take. The
// shipped MSYS2 exe reaches the same ffmpeg through fork/exec;
// that path is covered by test_cli's real-ffmpeg block running
// in the same CI job.
//
// Modes:
//   windows_ffmpeg_smoke.exe -version   print + exit 0 (this exe
//                                       doubles as a fake
//                                       ffmpeg.exe for the
//                                       exe-dir lookup check)
//   windows_ffmpeg_smoke.exe exedir     "ffmpeg" must resolve
//                                       next to this exe with
//                                       an empty PATH
//   windows_ffmpeg_smoke.exe full DIR   merge / -x convert /
//                                       subtitle + thumbnail
//                                       embed with real ffmpeg
//                                       (on PATH), files under
//                                       DIR (may contain spaces)
#include "process_runner.hpp"

#include <cstdio>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

using namespace ytdlp;

namespace {

int failures = 0;
void check(bool ok, const char* what) {
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    std::fflush(stdout);
    if (!ok) ++failures;
}

bool file_nonempty(const std::string& utf8_path) {
    int n = MultiByteToWideChar(CP_UTF8, 0, utf8_path.data(),
                                static_cast<int>(utf8_path.size()),
                                nullptr, 0);
    if (n <= 0) return false;
    std::wstring w(static_cast<size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, utf8_path.data(),
                        static_cast<int>(utf8_path.size()), w.data(), n);
    WIN32_FILE_ATTRIBUTE_DATA data{};
    return GetFileAttributesExW(w.c_str(), GetFileExInfoStandard,
                                &data) &&
           !(data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) &&
           (data.nFileSizeHigh || data.nFileSizeLow);
}

int run_ffmpeg(std::vector<std::string> args) {
    args.insert(args.begin(), "ffmpeg");
    ProcessOptions opts;
    opts.stdin_data = "";
    opts.capture_stdout = false;
    opts.capture_stderr = false;
    return run_process(args, opts).returncode;
}

bool probe_contains(const std::string& path, const char* needle) {
    ProcessResult r = run_process({"ffmpeg", "-i", path});
    return r.stderr_text.find(needle) != std::string::npos;
}

int full(const std::string& dir) {
    std::printf("full start dir=%s\n", dir.c_str());
    std::fflush(stdout);
    // Quote rules the CreateProcess path relies on.
    check(windows_quote_arg("a b.mp4") == "\"a b.mp4\"", "quote space");
    check(windows_quote_arg("C:\\my dir\\") == "\"C:\\my dir\\\\\"",
          "quote trailing backslash");
    check(run_process({"ffmpeg", "-version"}).returncode == 0,
          "ffmpeg on PATH");

    std::string vpart = dir + "\\v part.mp4";
    std::string apart = dir + "\\a part.m4a";
    // Space + brackets + non-ASCII in the merged name: the argv
    // quoting / UTF-8 -> UTF-16 trap.
    std::string merged = dir + "\\merged [x] \xe6\x97\xa5\xe6\x9c\xac"
                               "\xe8\xaa\x9e.mp4";
    check(run_ffmpeg({"-y", "-loglevel", "error", "-f", "lavfi", "-i",
                      "testsrc=duration=1:size=128x96:rate=10", "-c:v",
                      "mpeg4", vpart}) == 0,
          "generate video part");
    check(run_ffmpeg({"-y", "-loglevel", "error", "-f", "lavfi", "-i",
                      "sine=frequency=440:duration=1", "-c:a", "aac",
                      apart}) == 0,
          "generate audio part");

    // Merge, same shape as the CLI's mux_with_ffmpeg.
    check(run_ffmpeg({"-y", "-loglevel", "error",
                      "-protocol_whitelist", "file", "-i", vpart,
                      "-protocol_whitelist", "file", "-i", apart,
                      "-map", "0:v:0", "-map", "1:a:0", "-c:v", "copy",
                      "-c:a", "copy", merged}) == 0,
          "merge bestvideo+bestaudio");
    check(file_nonempty(merged), "merged file non-empty");
    check(probe_contains(merged, "Video:"), "merged has video");
    check(probe_contains(merged, "Audio:"), "merged has audio");

    // -x: stream the audio part into ffmpeg's stdin, convert.
    std::string song = dir + "\\song.mp3";
    {
        std::ifstream in(apart, std::ios::binary);
        std::string bytes((std::istreambuf_iterator<char>(in)),
                          std::istreambuf_iterator<char>());
        check(!bytes.empty(), "read audio part");
        auto child = spawn_streaming_child(
            {"ffmpeg", "-y", "-loglevel", "error",
             "-protocol_whitelist", "pipe", "-i", "pipe:0", "-vn",
             "-codec:a", "libmp3lame", "-q:a", "5", song});
        check(child.has_value(), "spawn streaming ffmpeg");
        if (child) {
            check(child->write_stdin(bytes.data(), bytes.size()),
                  "stream into ffmpeg stdin");
            child->close_stdin();
            check(child->wait() == 0, "streaming convert exit 0");
        }
    }
    check(file_nonempty(song), "mp3 non-empty");
    check(probe_contains(song, "Audio: mp3"), "mp3 probe");

    // Subtitle embed (EmbedSubtitle PP shape: file: inputs).
    std::string srt = dir + "\\sub.srt";
    {
        std::ofstream out(srt, std::ios::binary);
        out << "1\n00:00:00,000 --> 00:00:00,900\nhello\n";
    }
    std::string with_sub = dir + "\\with sub.mp4";
    check(run_ffmpeg({"-y", "-loglevel", "error",
                      "-protocol_whitelist", "file", "-i",
                      "file:" + merged, "-protocol_whitelist", "file",
                      "-i", "file:" + srt, "-map", "0", "-map", "1",
                      "-c", "copy", "-c:s", "mov_text", with_sub}) == 0,
          "embed subtitle");
    check(probe_contains(with_sub, "Subtitle:"), "subtitle probe");

    // Thumbnail embed (EmbedThumbnail PP shape for mp3).
    std::string thumb = dir + "\\thumb.jpg";
    check(run_ffmpeg({"-y", "-loglevel", "error", "-f", "lavfi", "-i",
                      "color=c=red:size=64x64", "-frames:v", "1",
                      thumb}) == 0,
          "generate thumbnail");
    std::string with_thumb = dir + "\\song thumb.mp3";
    check(run_ffmpeg({"-y", "-loglevel", "error",
                      "-protocol_whitelist", "file", "-i",
                      "file:" + song, "-protocol_whitelist", "file",
                      "-i", "file:" + thumb, "-map", "0", "-map", "1",
                      "-c", "copy", "-id3v2_version", "3",
                      with_thumb}) == 0,
          "embed thumbnail");
    check(file_nonempty(with_thumb), "thumbnail mp3 non-empty");
    check(probe_contains(with_thumb, "Video:"), "attached pic probe");

    std::printf("full: %d failure(s)\n", failures);
    return failures ? 1 : 0;
}

}  // namespace

int main(int argc, char** argv) {
    if (argc > 1 && std::strcmp(argv[1], "-version") == 0) {
        std::printf("ffmpeg version smoke-fake\n");
        return 0;
    }
    if (argc > 1 && std::strcmp(argv[1], "exedir") == 0) {
        // PATH is stripped by the CI step; a copy of this exe
        // named ffmpeg.exe sits next to it. Resolution must find
        // it there (and must not need the cwd).
        ProcessResult r = run_process({"ffmpeg", "-version"});
        check(r.returncode == 0, "ffmpeg resolved next to exe");
        check(r.stdout_text.find("smoke-fake") != std::string::npos,
              "exe-dir ffmpeg is the copy");
        std::printf("exedir: %d failure(s)\n", failures);
        return failures ? 1 : 0;
    }
    if (argc > 2 && std::strcmp(argv[1], "full") == 0) {
        // argv arrives in the ANSI code page from cmd.exe; the
        // CI step passes an ASCII work dir, and non-ASCII file
        // names are built from UTF-8 literals inside full().
        std::string dir = argv[2];
        CreateDirectoryA(dir.c_str(), nullptr);
        return full(dir);
    }
    std::printf("usage: %s exedir | full DIR\n", argv[0]);
    return 2;
}
