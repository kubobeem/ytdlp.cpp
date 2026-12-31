// Tests for postprocessor/ffmpeg.py.
// Python oracle: test/test_postprocessors.py (FFmpeg PPs) + the module's
// own behaviour.  All ffmpeg/ffprobe execution goes through a fake
// ProcessRunner; no real ffmpeg binary is ever invoked.
#include "test_common.hpp"
#include <algorithm>

#include <filesystem>
#include <fstream>
#include <limits>
#include <tuple>
#if !defined(_WIN32)
#include <sys/stat.h>
#endif

#include "pp_ffmpeg.hpp"
#include "utils_str.hpp"

namespace fs = std::filesystem;
using namespace ytdlp;

namespace {

std::string tmpdir(const std::string& name) {
    fs::path d = fs::temp_directory_path() / ("ytdlp_ffmpeg_test_" + name);
    std::error_code ec;
    fs::remove_all(d, ec);
    fs::create_directories(d);
    return d.string();
}

void write_file(const std::string& path, const std::string& content) {
    std::ofstream out(path, std::ios::binary);
    out << content;
}

std::string read_file(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

bool has_arg(const std::vector<std::string>& argv, const std::string& want) {
    return std::find(argv.begin(), argv.end(), want) != argv.end();
}

bool has_pair(const std::vector<std::string>& argv, const std::string& a, const std::string& b) {
    for (size_t i = 0; i + 1 < argv.size(); ++i) {
        if (argv[i] == a && argv[i + 1] == b) return true;
    }
    return false;
}

// Fake runner: scripted ffprobe/ffmpeg version output, and for real
// conversion runs it creates the output file (last argv element when
// it is a path) so os.replace succeeds.
struct FakeRunner {
    std::vector<std::vector<std::string>> calls;
    std::string ffprobe_json =
        R"({"streams":[{"index":0,"codec_name":"aac","codec_type":"audio"}],"format":{"format_name":"mp4","duration":"10.0"}})";
    // ffprobe -show_streams without -of json: flat ini-like output.
    std::string ffprobe_flat =
        "[STREAM]\nindex=0\ncodec_name=aac\ncodec_type=audio\n[/STREAM]\n";
    std::string ffmpeg_version =
        "ffmpeg version 6.1.1\n"
        "  libavutil      58. 29.100 / 58. 29.100\n"
        "  libavcodec     60. 31.102 / 60. 31.102\n"
        "  libavformat    60. 16.100 / 60. 16.100\n";
    std::string ffmpeg_bsfs =
        "ffmpeg version 6.1.1\n"
        "  libavutil      58. 29.100 / 58. 29.100\n"
        "  libavcodec     60. 31.102 / 60. 31.102\n"
        "  libavformat    60. 16.100 / 60. 16.100\n"
        "Bitstream filters:\n aac_adtstoasc\n setts\n";
    std::string ffmpeg_i_stderr;  // for get_audio_codec ffmpeg -i fallback
    int ffmpeg_i_rc = 0;
    bool fail_bsfs = false;  // -bsfs probe fails outright (rc -1)
    bool fail_conversion = false;  // conversion runs write partial output, rc=1
    std::string last_concat_spec;  // spec file content seen by a concat run
    // Symlink targets the spec entries pointed at during the run.
    std::vector<std::string> last_concat_targets;

    ProcessResult operator()(const std::vector<std::string>& argv, const ProcessOptions&) {
        calls.push_back(argv);
        ProcessResult r;
        if (argv.empty()) {
            r.returncode = -1;
            return r;
        }
        // Match on the basename so tests can point ffmpeg_location at
        // a temp dir (e.g. ".../oldbin/ffmpeg") for old versions.
        const std::string& exe = argv[0];
        size_t slash = exe.find_last_of('/');
        std::string base = slash == std::string::npos ? exe : exe.substr(slash + 1);
        bool is_old = exe.find("oldbin") != std::string::npos;
        if (base == "ffmpeg" || base == "ffmpeg-old") {
            if (is_old) {
                if (has_arg(argv, "-version")) {
                    r.stdout_text = "ffmpeg version 4.3\n  libavformat    58. 29.100 /  58. 29.100\n";
                    return r;
                }
                if (has_arg(argv, "-bsfs")) {
                    r.stdout_text =
                        "ffmpeg version 4.3\n  libavformat    58. 29.100 /  58. 29.100\n"
                        "Bitstream filters:\n aac_adtstoasc\n";
                    return r;
                }
            }
            if (has_arg(argv, "-version")) {
                r.stdout_text = ffmpeg_version;
                return r;
            }
            if (has_arg(argv, "-bsfs")) {
                if (fail_bsfs) {
                    r.returncode = -1;
                    return r;
                }
                r.stdout_text = ffmpeg_bsfs;
                return r;
            }
            if (has_arg(argv, "-i")) {
                // ffmpeg -i probe (get_audio_codec fallback):
                // [ffmpeg, -protocol_whitelist, file, -i, path].
                // Longer argv are conversion runs and fall through
                // to output-file creation below.
                if (argv.size() == 5) {
                    r.returncode = ffmpeg_i_rc;
                    r.stderr_text = ffmpeg_i_stderr;
                    return r;
                }
            }
        }
        if (base == "ffprobe") {
            if (has_arg(argv, "-version") || has_arg(argv, "-bsfs")) {
                r.stdout_text = "ffprobe version 6.1.1\n";
                return r;
            }
            if (has_arg(argv, "-of") || has_arg(argv, "-print_format")) {
                r.stdout_text = ffprobe_json;
            } else {
                r.stdout_text = ffprobe_flat;
            }
            r.returncode = 0;
            return r;
        }
        // Conversion run: create the output file (last argv element).
        // ffmpeg args carry a 'file:' prefix (_ffmpeg_filename_argument).
        if (has_pair(argv, "-f", "concat")) {
            for (const auto& a : argv) {
                std::string p = a.rfind("file:", 0) == 0 ? a.substr(5) : a;
                if (p.find(".concat") != std::string::npos) {
                    last_concat_spec = read_file(p);
                    last_concat_targets.clear();
                    std::error_code ec;
                    for (size_t pos = 0; pos < last_concat_spec.size();) {
                        size_t eol = last_concat_spec.find('\n', pos);
                        std::string line = last_concat_spec.substr(
                            pos, eol == std::string::npos
                                     ? std::string::npos
                                     : eol - pos);
                        pos = eol == std::string::npos
                                  ? last_concat_spec.size()
                                  : eol + 1;
                        if (line.rfind("file '", 0) != 0 ||
                            line.back() != '\'')
                            continue;
                        std::string name =
                            line.substr(6, line.size() - 7);
                        fs::path entry = fs::path(p).parent_path() / name;
                        fs::path target = fs::read_symlink(entry, ec);
                        last_concat_targets.push_back(
                            ec ? name : target.string());
                        ec.clear();
                    }
                }
            }
        }
        r.returncode = 0;
        if (!argv.empty()) {
            std::string last = argv.back();
            if (last.rfind("file:", 0) == 0) last = last.substr(5);
            if (!last.empty() && last[0] != '-') {
                write_file(last, fail_conversion ? "partial" : "fake-output");
            }
        }
        if (fail_conversion) {
            r.returncode = 1;
            r.stderr_text = "boom";
        }
        return r;
    }

    ProcessRunner as_runner() {
        return [this](const std::vector<std::string>& a, const ProcessOptions& o) {
            return (*this)(a, o);
        };
    }
};

PpYdl make_ydl() {
    PpYdl ydl;
    return ydl;
}

Value info_with(const std::string& filepath, const std::string& ext) {
    return Value::object({
        {"filepath", Value(filepath)},
        {"ext", Value(ext)},
    });
}

}  // namespace

int main() {
    // ---- pure helpers ----
    {
        auto fmts = ext_to_out_formats();
        CHECK_EQ(fmts.at("aac"), "adts");
        CHECK_EQ(fmts.at("m4a"), "ipod");
        CHECK_EQ(fmts.at("mkv"), "matroska");
        CHECK_EQ(fmts.at("vtt"), "webvtt");
        auto ac = acodecs();
        CHECK_EQ(ac.at("mp3").encoder.value_or(""), "libmp3lame");
        CHECK_EQ(ac.at("mp3").ext, "mp3");
        CHECK_EQ(ac.at("aac").ext, "m4a");
        CHECK(media_common_video().size() > 0);
        CHECK(std::find(media_common_video().begin(), media_common_video().end(), "mp4") !=
              media_common_video().end());
        CHECK(std::find(media_thumbnails().begin(), media_thumbnails().end(), "jpg") !=
              media_thumbnails().end());
        CHECK(std::find(media_subtitles().begin(), media_subtitles().end(), "srt") !=
              media_subtitles().end());
    }
    {
        CHECK(mapping_matches("mp4", {"mp4"}));
        CHECK(!mapping_matches("mkv", {"mp4"}));
        CHECK(mapping_matches("mp4", {"mp4", "mkv"}));
        CHECK(mapping_matches("mp4>mkv", {"mkv"}));
        auto [t1, s1] = resolve_mapping("mp4", "mkv");
        CHECK(t1 && *t1 == "mkv" && !s1);
        auto [t2, s2] = resolve_mapping("mp4", "mp4");
        CHECK(t2 && *t2 == "mp4" && s2);
        auto [t3, s3] = resolve_mapping("mp4", "best");
        CHECK(t3 && *t3 == "best" && !s3);
        auto [t4, s4] = resolve_mapping("", "best");
        CHECK(t4 && *t4 == "best");
        // Oracle (upstream resolve_mapping): split('>', 1) only,
        // mapping lowercased, source compared case-sensitively,
        // Python strip() whitespace.
        auto [t5, s5] = resolve_mapping("mp3", "mp3>wav>flac");
        CHECK(t5 && *t5 == "wav>flac" && !s5);
        auto [t6, s6] = resolve_mapping("mp4", "mp3>wav>flac");
        CHECK(!t6 && s6);
        auto [t7, s7] = resolve_mapping("mp4", "webm>opus/MP4>MP3");
        CHECK(t7 && *t7 == "mp3" && !s7);
        auto [t8, s8] = resolve_mapping("MP3", "mp3");
        CHECK(t8 && *t8 == "mp3" && !s8);
        auto [t9, s9] = resolve_mapping("mp4", " mp4 >\vmp3\f");
        CHECK(t9 && *t9 == "mp3" && !s9);
        auto [t10, s10] = resolve_mapping("mp4", "");
        CHECK(t10 && t10->empty() && !s10);
        // FORMAT_RE (create_mapping_re over best+ACODECS keys).
        std::vector<std::string> audio_supported = {
            "best", "mp3", "aac", "m4a", "opus", "vorbis", "flac", "alac", "wav"};
        CHECK(mapping_matches("best", audio_supported));
        CHECK(mapping_matches("mp4>mp3/webm>opus", audio_supported));
        CHECK(mapping_matches(" mp3 ", audio_supported));
        CHECK(mapping_matches("mp3\n", audio_supported));
        CHECK(!mapping_matches("MP3", audio_supported));
        CHECK(!mapping_matches("mp3x", audio_supported));
        CHECK(!mapping_matches("mp3/", audio_supported));
        CHECK(!mapping_matches("/mp3", audio_supported));
        CHECK(!mapping_matches("mp3>", audio_supported));
        CHECK(!mapping_matches(">mp3", audio_supported));
    }
    {
        CHECK_EQ(imghdr_what_bytes({0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A}).value_or(""),
                 "png");
        CHECK_EQ(imghdr_what_bytes({0xFF, 0xD8, 0xFF}).value_or(""), "jpeg");
        CHECK_EQ(imghdr_what_bytes({'G', 'I', 'F', '8'}).value_or(""), "gif");
        std::vector<uint8_t> webp = {'R', 'I', 'F', 'F', 0, 0, 0, 0, 'W', 'E', 'B', 'P'};
        CHECK_EQ(imghdr_what_bytes(webp).value_or(""), "webp");
        CHECK(!imghdr_what_bytes({1, 2, 3}));
    }
    {
        using FF = FFmpegPostProcessor;
        CHECK(!FF::duration_mismatch(10, 12, 2).value_or(false));
        CHECK(FF::duration_mismatch(10, 13, 2).value_or(false));
        CHECK(!FF::duration_mismatch(10, 10, 0.5).value_or(false));
        // Python: `if not d1 or not d2: return None` -- 0 counts as missing.
        CHECK(!FF::duration_mismatch(0, 5, 2).has_value());
        CHECK(!FF::duration_mismatch(5, 5, 2).value_or(false));
        CHECK(!FF::duration_mismatch(std::nullopt, 5, 2).has_value());
    }
    {
        // Python stream_copy_opts: -map 0 -dn -ignore_unknown, then
        // -c copy if copy, then -c:s mov_text for mp4/mov/m4a.
        auto o1 = FFmpegPostProcessor::stream_copy_opts(true);
        CHECK_EQ(o1.size(), 6u);
        CHECK_EQ(o1[0], "-map");
        CHECK_EQ(o1[1], "0");
        CHECK_EQ(o1[4], "-c");
        CHECK_EQ(o1[5], "copy");
        auto o2 = FFmpegPostProcessor::stream_copy_opts(false);
        CHECK_EQ(o2.size(), 4u);
        auto o3 = FFmpegPostProcessor::stream_copy_opts(true, "mp4");
        CHECK(has_pair(o3, "-c:s", "mov_text"));
        auto o4 = FFmpegPostProcessor::stream_copy_opts(true, "mkv");
        CHECK(!has_arg(o4, "-c:s"));
    }

    // ---- version / features (fake runner) ----
    {
        PpYdl ydl = make_ydl();
        FakeRunner fake;
        FFmpegPostProcessor pp(&ydl, fake.as_runner());
        CHECK(pp.available());
        CHECK_EQ(pp.version().value_or(""), "6.1.1");
        CHECK_EQ(pp.probe_version().value_or(""), "6.1.1");
        CHECK(pp.features().setts);
        CHECK(!pp.features().needs_adtstoasc);
        pp.check_version();  // must not throw
    }
    {
        // Old ffmpeg via a real temp location dir (".../oldbin/ffmpeg").
        std::string dir = tmpdir("oldffmpeg");
        std::string bindir = dir + "/oldbin";
        fs::create_directories(bindir);
        write_file(bindir + "/ffmpeg", "");
        write_file(bindir + "/ffprobe", "");
        PpYdl ydl = make_ydl();
        FakeRunner fake;
        FFmpegPostProcessor pp(&ydl, fake.as_runner(), bindir + "/ffmpeg");
        CHECK(pp.available());
        CHECK_EQ(pp.version().value_or(""), "4.3");
        CHECK(!pp.features().setts);
    }
    {
        // Banner token is not truncated at '~'/'+': a 9.1~rc1
        // pre-release must not read as the 9.1 release, and the
        // libavformat runtime version is exposed.
        std::string dir = tmpdir("rcffmpeg");
        std::string bindir = dir + "/rcbin";
        fs::create_directories(bindir);
        write_file(bindir + "/ffmpeg", "x");
        write_file(bindir + "/ffprobe", "x");
        PpYdl ydl = make_ydl();
        FakeRunner fake;
        fake.ffmpeg_bsfs =
            "ffmpeg version 9.1~rc1 Copyright\n"
            "  libavformat    62.  3.100 /  60. 16.100\n"
            "Bitstream filters:\n setts\n";
        FFmpegPostProcessor pp(&ydl, fake.as_runner(), bindir + "/ffmpeg");
        CHECK_EQ(pp.version().value_or(""), "9.1~rc1");
        CHECK_EQ(pp.features().lavf_runtime.value_or(""), "60.16.100");
    }
    {
        // A failed -bsfs probe falls back to -version for
        // both the banner version and the libavformat
        // runtime; without a runtime from either probe the
        // scoped-cookie gate would fall back to unscoped.
        std::string dir = tmpdir("bsfsfailffmpeg");
        std::string bindir = dir + "/bsfsfailbin";
        fs::create_directories(bindir);
        write_file(bindir + "/ffmpeg", "x");
        write_file(bindir + "/ffprobe", "x");
        PpYdl ydl = make_ydl();
        FakeRunner fake;
        fake.fail_bsfs = true;
        fake.ffmpeg_version =
            "ffmpeg version 9.1 Copyright\n"
            "  libavformat    63. 16.100 /  63. 16.100\n";
        FFmpegPostProcessor pp(&ydl, fake.as_runner(), bindir + "/ffmpeg");
        CHECK_EQ(pp.version().value_or(""), "9.1");
        CHECK_EQ(pp.features().lavf_runtime.value_or(""), "63.16.100");
    }
    {
        // No libavformat line in either probe: the runtime
        // stays missing (unscoped), it is not invented.
        std::string dir = tmpdir("nolavffmpeg");
        std::string bindir = dir + "/nolavfbin";
        fs::create_directories(bindir);
        write_file(bindir + "/ffmpeg", "x");
        write_file(bindir + "/ffprobe", "x");
        PpYdl ydl = make_ydl();
        FakeRunner fake;
        fake.fail_bsfs = true;
        fake.ffmpeg_version = "ffmpeg version 9.1 Copyright\n";
        FFmpegPostProcessor pp(&ydl, fake.as_runner(), bindir + "/ffmpeg");
        CHECK_EQ(pp.version().value_or(""), "9.1");
        CHECK(!pp.features().lavf_runtime.has_value());
    }
    {
        // -bsfs carries the banner version but no
        // libavformat line: -version is still asked for the
        // runtime. Gating the fallback on the version alone
        // left the runtime missing and scoped cookies
        // refused for a build that does carry the fix.
        std::string dir = tmpdir("bsfsnolavffmpeg");
        std::string bindir = dir + "/bsfsnolavfbin";
        fs::create_directories(bindir);
        write_file(bindir + "/ffmpeg", "x");
        write_file(bindir + "/ffprobe", "x");
        PpYdl ydl = make_ydl();
        FakeRunner fake;
        fake.ffmpeg_bsfs =
            "ffmpeg version 9.1 Copyright\n"
            "Bitstream filters:\n setts\n";
        fake.ffmpeg_version =
            "ffmpeg version 9.1 Copyright\n"
            "  libavformat    63. 16.100 /  63. 16.100\n";
        FFmpegPostProcessor pp(&ydl, fake.as_runner(), bindir + "/ffmpeg");
        CHECK_EQ(pp.version().value_or(""), "9.1");
        CHECK_EQ(pp.features().lavf_runtime.value_or(""), "63.16.100");
        CHECK(pp.features().setts);
    }
    {
        // -bsfs libavformat line without a micro: the
        // complete tuple from -version wins (the gate
        // refuses a micro-less runtime).
        std::string dir = tmpdir("bsfsmicroffmpeg");
        std::string bindir = dir + "/bsfsmicrobin";
        fs::create_directories(bindir);
        write_file(bindir + "/ffmpeg", "x");
        write_file(bindir + "/ffprobe", "x");
        PpYdl ydl = make_ydl();
        FakeRunner fake;
        fake.ffmpeg_bsfs =
            "ffmpeg version 8.1.4 Copyright\n"
            "  libavformat    62. 12 /  62. 12\n"
            "Bitstream filters:\n setts\n";
        fake.ffmpeg_version =
            "ffmpeg version 8.1.4 Copyright\n"
            "  libavformat    62. 12.104 /  62. 12.104\n";
        FFmpegPostProcessor pp(&ydl, fake.as_runner(), bindir + "/ffmpeg");
        CHECK_EQ(pp.version().value_or(""), "8.1.4");
        CHECK_EQ(pp.features().lavf_runtime.value_or(""), "62.12.104");
    }
    {
        // Missing ffmpeg: location does not exist -> available() false.
        PpYdl ydl = make_ydl();
        FakeRunner fake;
        FFmpegPostProcessor pp(&ydl, fake.as_runner(),
                               std::string("/tmp/ytdlp_ffmpeg_test_missing_xyz/ffmpeg"));
        CHECK(!pp.available());
        CHECK_THROWS(pp.check_version());
    }
    {
        // get_audio_codec via ffprobe JSON.
        PpYdl ydl = make_ydl();
        FakeRunner fake;
        FFmpegPostProcessor pp(&ydl, fake.as_runner());
        CHECK_EQ(pp.get_audio_codec("/tmp/x.mp4").value_or(""), "aac");
        bool wl = false;
        for (const auto& c : fake.calls)
            if (has_pair(c, "-protocol_whitelist", "file")) wl = true;
        CHECK(wl);
    }
    {
        // get_stream_number: stream 0 has tags.mimetype application/json.
        PpYdl ydl = make_ydl();
        FakeRunner fake;
        fake.ffprobe_json =
            R"({"streams":[{"index":0,"tags":{"mimetype":"application/json"}},{"index":1,"codec_type":"video"}],"format":{}})";
        FFmpegPostProcessor pp(&ydl, fake.as_runner());
        auto [old_stream, new_stream] =
            pp.get_stream_number("/tmp/x.mkv", {"tags", "mimetype"}, Value("application/json"));
        CHECK(old_stream && *old_stream == 0);
        CHECK_EQ(new_stream, 2);
    }
    {
        // force_keyframes: timestamps deduped, 0 dropped, -force_key_frames.
        std::string dir = tmpdir("keyframes");
        std::string file = dir + "/v.mp4";
        write_file(file, "data");
        PpYdl ydl = make_ydl();
        FakeRunner fake;
        FFmpegPostProcessor pp(&ydl, fake.as_runner());
        // Python: force_keyframes returns the keyframes temp file,
        // timestamps formatted %.6f.
        std::string out = pp.force_keyframes(file, {0, 5, 5, 10});
        // Claimed random temp name, not the predictable
        // "v.keyframes.temp.mp4" a planted file could occupy.
        CHECK(out != dir + "/v.keyframes.temp.mp4");
        CHECK(out.find(".keyframes.temp-") != std::string::npos);
        CHECK(fs::exists(out));
        bool found = false;
        bool wl = false;
        for (const auto& c : fake.calls) {
            if (has_pair(c, "-force_key_frames", "5.000000,10.000000")) found = true;
            if (has_pair(c, "-protocol_whitelist", "file")) wl = true;
        }
        CHECK(found);
        CHECK(wl);  // local-file inputs only
        CHECK_EQ(read_file(out), "fake-output");
    }
    {
        // concat_files: spec file lists files, ffmpeg gets -f concat.
        std::string dir = tmpdir("concat");
        std::string a = dir + "/a.mp4", b = dir + "/b.mp4";
        write_file(a, "a");
        write_file(b, "b");
        PpYdl ydl = make_ydl();
        FakeRunner fake;
        FFmpegPostProcessor pp(&ydl, fake.as_runner());
        std::string out = dir + "/out.mp4";
        pp.concat_files({a, b}, out);
        CHECK(fs::exists(out));
        bool concat_flag = false;
        for (const auto& c : fake.calls) {
            if (has_pair(c, "-f", "concat")) concat_flag = true;
        }
        CHECK(concat_flag);
    }

    // ---- ExtractAudio ----
    {
        // Already in target format: filecodec == target -> copy branch,
        // new_path == path -> "already in target format", no ffmpeg run
        // (ffprobe + version probe still happen, as in Python).
        std::string dir = tmpdir("extract_skip");
        std::string file = dir + "/song.mp3";
        write_file(file, "data");
        PpYdl ydl = make_ydl();
        FakeRunner fake;
        fake.ffprobe_flat = "[STREAM]\nindex=0\ncodec_name=mp3\ncodec_type=audio\n[/STREAM]\n";
        FFmpegExtractAudioPP pp(&ydl, "mp3", std::nullopt, false, fake.as_runner());
        auto [del, info] = pp.run_wrapped(info_with(file, "mp3"));
        CHECK(del.empty());
        CHECK_EQ(info.get_string("ext"), "mp3");
        bool converted = false;
        for (const auto& c : fake.calls) {
            if (has_arg(c, "-acodec")) converted = true;
        }
        CHECK(!converted);
    }
    {
        // mp3 -> aac with an aac filecodec: Python takes the lossless
        // copy branch (target == filecodec) into an m4a container.
        std::string dir = tmpdir("extract_aac");
        std::string file = dir + "/song.mp3";
        write_file(file, "data");
        PpYdl ydl = make_ydl();
        FakeRunner fake;
        FFmpegExtractAudioPP pp(&ydl, "aac", std::nullopt, false, fake.as_runner());
        auto [del, info] = pp.run_wrapped(info_with(file, "mp3"));
        CHECK_EQ(info.get_string("ext"), "m4a");
        CHECK(info.get_string("filepath").size() > 4 &&
              info.get_string("filepath").substr(info.get_string("filepath").size() - 4) == ".m4a");
        CHECK(!del.empty());
        bool acodec_copy = false;
        for (const auto& c : fake.calls) {
            if (has_pair(c, "-acodec", "copy")) acodec_copy = true;
        }
        CHECK(acodec_copy);
        CHECK(fs::exists(info.get_string("filepath")));
    }
    {
        // quality_args oracle (upstream _quality_args, quality is
        // a Python float): f'{q}k' / f'{v}' keep '.0' and full
        // shortest-repr digits.
        PpYdl ydl = make_ydl();
        FakeRunner fake;
        auto qa = [&](std::optional<double> q, const std::string& codec) {
            FFmpegExtractAudioPP pp(&ydl, "mp3", q, false, fake.as_runner());
            return pp.quality_args(codec);
        };
        CHECK(qa(std::nullopt, "libmp3lame").empty());
        CHECK(qa(5.0, "libopus").empty());
        CHECK(qa(5.0, "flac").empty());
        CHECK(qa(5.0, "").empty());  // Python codec=None
        CHECK_EQ(qa(0.0, "libmp3lame")[1], "0.0");
        CHECK_EQ(qa(5.0, "libmp3lame")[1], "5.0");
        CHECK_EQ(qa(10.0, "libmp3lame")[1], "10.0");
        CHECK_EQ(qa(0.0, "libvorbis")[1], "10.0");
        CHECK_EQ(qa(10.0, "libvorbis")[1], "0.0");
        CHECK_EQ(qa(5.0, "aac")[1], "2.05");
        CHECK_EQ(qa(10.0, "aac")[1], "0.10000000000000009");
        CHECK_EQ(qa(0.0, "aac")[1], "4.0");
        CHECK_EQ(qa(5.0, "libfdk_aac")[0], "-vbr");
        CHECK_EQ(qa(5.0, "libfdk_aac")[1], "3");  // int(3.0) truncates
        CHECK_EQ(qa(0.0, "libfdk_aac")[1], "5");
        CHECK_EQ(qa(10.0, "libfdk_aac")[1], "1");
        CHECK_EQ(qa(-5.0, "libmp3lame")[1], "-5.0");
        CHECK_EQ(qa(10.5, "libmp3lame")[0], "-b:a");
        CHECK_EQ(qa(10.5, "libmp3lame")[1], "10.5k");
        CHECK_EQ(qa(192.0, "libmp3lame")[1], "192.0k");
        CHECK_EQ(qa(128.5, "flac")[1], "128.5k");  // q>10: any codec
        CHECK_EQ(qa(1000000.0, "libmp3lame")[1], "1000000.0k");
        CHECK_EQ(qa(1234567.5, "libmp3lame")[1], "1234567.5k");
        CHECK_EQ(qa(1e16, "libmp3lame")[1], "1e+16k");
        // Non-finite quality never reaches the argv / int() cast.
        FFmpegExtractAudioPP ppnan(&ydl, "mp3",
                                   std::numeric_limits<double>::quiet_NaN(),
                                   false, fake.as_runner());
        CHECK_THROWS(ppnan.quality_args("libfdk_aac"));
        FFmpegExtractAudioPP ppinf(&ydl, "mp3",
                                   std::numeric_limits<double>::infinity(),
                                   false, fake.as_runner());
        CHECK_THROWS(ppinf.quality_args("libmp3lame"));
    }
    {
        // alac/wav: ACODECS encoder is None upstream, so no
        // -acodec flag at all (and the ACODECS opts are replaced
        // by the quality args when re-encoding). Never '-acodec' ''.
        for (const char* target : {"alac", "wav", "vorbis"}) {
            std::string dir = tmpdir(std::string("extract_") + target);
            std::string file = dir + "/song.mp4";
            write_file(file, "data");
            PpYdl ydl = make_ydl();
            FakeRunner fake;
            fake.ffprobe_flat =
                "[STREAM]\nindex=0\ncodec_name=opus\ncodec_type=audio\n[/STREAM]\n";
            FFmpegExtractAudioPP pp(&ydl, target, 5.0, false, fake.as_runner());
            auto [del, info] = pp.run_wrapped(info_with(file, "mp4"));
            std::string want_ext =
                std::string(target) == "alac" ? "m4a"
                : std::string(target) == "wav" ? "wav" : "ogg";
            CHECK_EQ(info.get_string("ext"), want_ext);
            bool saw_vn = false, saw_empty = false;
            for (const auto& c : fake.calls) {
                if (has_arg(c, "-vn")) {
                    saw_vn = true;
                    CHECK(!has_arg(c, ""));
                    if (std::string(target) == "vorbis") {
                        CHECK(has_pair(c, "-acodec", "libvorbis"));
                        CHECK(has_pair(c, "-q:a", "5.0"));
                    } else {
                        CHECK(!has_arg(c, "-acodec"));
                    }
                }
                if (has_arg(c, "")) saw_empty = true;
            }
            CHECK(saw_vn);
            CHECK(!saw_empty);
        }
    }
    {
        // aac target, opus filecodec, q=5: re-encode branch
        // replaces ACODECS opts, so '-f adts' is dropped upstream
        // and only the quality args remain.
        std::string dir = tmpdir("extract_aac_recode");
        std::string file = dir + "/song.mp4";
        write_file(file, "data");
        PpYdl ydl = make_ydl();
        FakeRunner fake;
        fake.ffprobe_flat =
            "[STREAM]\nindex=0\ncodec_name=opus\ncodec_type=audio\n[/STREAM]\n";
        FFmpegExtractAudioPP pp(&ydl, "aac", 5.0, false, fake.as_runner());
        auto [del, info] = pp.run_wrapped(info_with(file, "mp4"));
        CHECK_EQ(info.get_string("ext"), "m4a");
        bool saw = false;
        for (const auto& c : fake.calls) {
            if (has_pair(c, "-acodec", "aac")) {
                saw = true;
                CHECK(has_pair(c, "-q:a", "2.05"));
                CHECK(!has_pair(c, "-f", "adts"));
            }
        }
        CHECK(saw);
    }
    {
        // best + unknown filecodec -> mp3/libmp3lame fallback;
        // best + common audio ext -> skip before any probe;
        // empty preferredcodec -> 'best' (Python `or 'best'`).
        std::string dir = tmpdir("extract_best_unknown");
        std::string file = dir + "/song.mp4";
        write_file(file, "data");
        PpYdl ydl = make_ydl();
        FakeRunner fake;
        fake.ffprobe_flat =
            "[STREAM]\nindex=0\ncodec_name=wmav2\ncodec_type=audio\n[/STREAM]\n";
        FFmpegExtractAudioPP pp(&ydl, "best", std::nullopt, false, fake.as_runner());
        auto [del, info] = pp.run_wrapped(info_with(file, "mp4"));
        CHECK_EQ(info.get_string("ext"), "mp3");
        bool saw = false;
        for (const auto& c : fake.calls)
            if (has_pair(c, "-acodec", "libmp3lame")) saw = true;
        CHECK(saw);

        std::string file2 = dir + "/song2.wma";
        write_file(file2, "data");
        FakeRunner fake2;
        FFmpegExtractAudioPP pp2(&ydl, "", std::nullopt, false, fake2.as_runner());
        auto [del2, info2] = pp2.run_wrapped(info_with(file2, "wma"));
        CHECK(del2.empty());
        CHECK(fake2.calls.empty());  // skipped: no version/ffprobe
    }
    {
        // Unsupported target (mapping bypassing FORMAT_RE) is a
        // PostProcessingError, not std::out_of_range, and the raw
        // target never reaches an ffmpeg argv.
        std::string dir = tmpdir("extract_bad_target");
        std::string file = dir + "/song.mp4";
        write_file(file, "data");
        PpYdl ydl = make_ydl();
        FakeRunner fake;
        FFmpegExtractAudioPP pp(&ydl, "xyz;rm", std::nullopt, false,
                                fake.as_runner());
        CHECK_THROWS(pp.run_wrapped(info_with(file, "mp4")));
        for (const auto& c : fake.calls) CHECK(!has_arg(c, "-vn"));
    }

    // ---- VideoConvertor / Remuxer ----
    {
        std::string dir = tmpdir("convert");
        std::string file = dir + "/v.mp4";
        write_file(file, "data");
        PpYdl ydl = make_ydl();
        FakeRunner fake;
        FFmpegVideoConvertorPP pp(&ydl, "mkv", fake.as_runner());
        auto [del, info] = pp.run_wrapped(info_with(file, "mp4"));
        CHECK_EQ(info.get_string("ext"), "mkv");
        CHECK(!del.empty());
        CHECK(fs::exists(info.get_string("filepath")));
    }
    {
        // avi conversion adds libxvid options.
        std::string dir = tmpdir("convert_avi");
        std::string file = dir + "/v.mp4";
        write_file(file, "data");
        PpYdl ydl = make_ydl();
        FakeRunner fake;
        FFmpegVideoConvertorPP pp(&ydl, "avi", fake.as_runner());
        auto [del, info] = pp.run_wrapped(info_with(file, "mp4"));
        bool xvid = false;
        for (const auto& c : fake.calls) {
            if (has_pair(c, "-c:v", "libxvid")) xvid = true;
        }
        CHECK(xvid);
        CHECK_EQ(info.get_string("ext"), "avi");
    }

    {
        // SUPPORTED_EXTS / FORMAT_RE parity (18 exts, upstream order).
        const auto& sup = video_convertor_supported_exts();
        CHECK_EQ(sup.size(), 18u);
        CHECK_EQ(sup.front(), "avi");
        CHECK_EQ(sup[6], "webm");
        CHECK_EQ(sup[7], "aac");
        CHECK_EQ(sup.back(), "wav");
        CHECK(mapping_matches("aac>m4a/mov>mp4/mkv", sup));
        CHECK(mapping_matches("gif", sup));
        CHECK(mapping_matches("vorbis", sup));
        CHECK(!mapping_matches("ts", sup));
        CHECK(!mapping_matches("MP4", sup));
        CHECK(!mapping_matches("mp4>mkv>avi", sup));
        CHECK(!mapping_matches("best", sup));
        // resolve_mapping: split('>', 1) and Python strip() set.
        auto [tm, sm] = resolve_mapping("mp4", "mp4>mkv>avi");
        CHECK(tm && *tm == "mkv>avi" && !sm);
        auto [tv, sv] = resolve_mapping("mp4", "mp4>\vMKV\f");
        CHECK(tv && *tv == "mkv" && !sv);
        auto [tn, sn] = resolve_mapping("mp4", "webm>mkv");
        CHECK(!tn && sn);
    }
    {
        // Remux must stream-copy (-c copy), not re-encode: the
        // inherited run_impl used to call the static recode
        // options_for, so every remux target lost -c copy and avi
        // even gained libxvid.
        for (const char* target : {"mkv", "avi", "mp4"}) {
            std::string dir = tmpdir(std::string("remux_") + target);
            std::string file = dir + "/v.webm";
            write_file(file, "data");
            PpYdl ydl = make_ydl();
            FakeRunner fake;
            FFmpegVideoRemuxerPP pp(&ydl, target, fake.as_runner());
            CHECK_EQ(pp.pp_key(), "VideoRemuxer");
            auto [del, info] = pp.run_wrapped(info_with(file, "webm"));
            CHECK_EQ(info.get_string("ext"), target);
            bool copy = false, xvid = false;
            for (const auto& c : fake.calls) {
                if (has_pair(c, "-c", "copy")) copy = true;
                if (has_pair(c, "-c:v", "libxvid")) xvid = true;
            }
            CHECK(copy);
            CHECK(!xvid);
        }
        // Recode must NOT stream-copy.
        std::string dir = tmpdir("recode_nocopy");
        std::string file = dir + "/v.mp4";
        write_file(file, "data");
        PpYdl ydl = make_ydl();
        FakeRunner fake;
        FFmpegVideoConvertorPP pp(&ydl, "mkv", fake.as_runner());
        CHECK_EQ(pp.pp_key(), "VideoConvertor");
        auto [del, info] = pp.run_wrapped(info_with(file, "mp4"));
        CHECK_EQ(info.get_string("ext"), "mkv");
        for (const auto& c : fake.calls) CHECK(!has_pair(c, "-c", "copy"));
    }
    {
        // Mapping rules + skip decisions: same-format and
        // no-mapping sources never invoke ffmpeg.
        std::string dir = tmpdir("remux_rules");
        std::string file = dir + "/v.mov";
        write_file(file, "data");
        PpYdl ydl = make_ydl();
        FakeRunner fake;
        FFmpegVideoRemuxerPP pp(&ydl, "aac>m4a/mov>mp4/mkv", fake.as_runner());
        auto [del, info] = pp.run_wrapped(info_with(file, "mov"));
        CHECK_EQ(info.get_string("ext"), "mp4");
        CHECK(!del.empty());

        PpYdl ydl2 = make_ydl();
        FakeRunner fake2;
        FFmpegVideoRemuxerPP same(&ydl2, "mp4", fake2.as_runner());
        auto [del2, info2] = same.run_wrapped(info_with(file, "mp4"));
        CHECK(del2.empty());
        CHECK(fake2.calls.empty());
        CHECK_EQ(info2.get_string("ext"), "mp4");

        PpYdl ydl3 = make_ydl();
        FakeRunner fake3;
        FFmpegVideoConvertorPP nomap(&ydl3, "webm>mkv", fake3.as_runner());
        auto [del3, info3] = nomap.run_wrapped(info_with(file, "mp4"));
        CHECK(del3.empty());
        CHECK(fake3.calls.empty());
    }
    {
        // Unsupported / injection-shaped targets are refused before
        // any ffmpeg argv is built (target becomes the output ext).
        for (const char* bad : {"ts", "-y", "..", "mkv;rm", "", "mp4>mkv>avi"}) {
            PpYdl ydl = make_ydl();
            FakeRunner fake;
            FFmpegVideoRemuxerPP pp(&ydl, bad, fake.as_runner());
            auto [del, info] = pp.run_wrapped(info_with("/tmp/v.mp4", "mp4"));
            CHECK(del.empty());
            CHECK(fake.calls.empty());
            CHECK_EQ(info.get_string("ext"), "mp4");
        }
    }

    // ---- EmbedSubtitle ----
    {
        // No subtitles: nothing happens.
        PpYdl ydl = make_ydl();
        FakeRunner fake;
        FFmpegEmbedSubtitlePP pp(&ydl, false, fake.as_runner());
        auto [del, info] = pp.run_wrapped(info_with("/tmp/v.mp4", "mp4"));
        CHECK(del.empty());
        CHECK(fake.calls.empty());
    }
    {
        std::string dir = tmpdir("embedsub");
        std::string file = dir + "/v.mp4";
        std::string sub = dir + "/en.srt";
        write_file(file, "data");
        write_file(sub, "1\n00:00:00,000 --> 00:00:01,000\nHi\n");
        PpYdl ydl = make_ydl();
        FakeRunner fake;
        FFmpegEmbedSubtitlePP pp(&ydl, false, fake.as_runner());
        Value info = info_with(file, "mp4");
        Value sub_info = Value::object({});
        sub_info.set("filepath", Value(sub));
        sub_info.set("ext", Value("srt"));
        sub_info.set("name", Value("English"));
        Value subs = Value::object({});
        subs.set("en", sub_info);
        info.set("requested_subtitles", subs);
        auto [del, out_info] = pp.run_wrapped(info);
        CHECK_EQ(del.size(), 1u);
        CHECK_EQ(del[0], sub);
        bool mapped = false;
        for (const auto& c : fake.calls) {
            if (has_pair(c, "-metadata:s:s:0", "language=eng")) mapped = true;
        }
        CHECK(mapped);
    }
    {
        // Decision matrix vs the pinned upstream oracle
        // (scripts/oracle_embed_subtitle.py, 119 cases): embed
        // iff container in {mp4,mov,m4a,webm,mkv,mka}, sub ext
        // != json, and webm only takes vtt. -c:s mov_text only
        // for the mp4 family; -map -0:s/-dn/-ignore_unknown
        // always; no subtitle disposition.
        std::string dir = tmpdir("embedsub_matrix");
        const std::vector<std::string> containers = {
            "mp4", "mov", "m4a", "webm", "mkv", "mka", "avi", "MP4"};
        const std::vector<std::string> sub_exts = {
            "vtt", "srt", "ass", "json", "json3", "srv3", "ttml"};
        int cases = 0;
        for (const auto& ext : containers) {
            for (const auto& sub_ext : sub_exts) {
                ++cases;
                std::string file = dir + "/v." + ext;
                std::string sub = dir + "/en." + sub_ext;
                write_file(file, "data");
                write_file(sub, "x");
                PpYdl ydl = make_ydl();
                FakeRunner fake;
                FFmpegEmbedSubtitlePP pp(&ydl, false, fake.as_runner());
                Value info = info_with(file, ext);
                Value sub_info = Value::object({
                    {"filepath", Value(sub)},
                    {"ext", Value(sub_ext)},
                    {"name", Value("English")},
                });
                Value subs = Value::object({});
                subs.set("en", sub_info);
                info.set("requested_subtitles", subs);
                auto [del, out_info] = pp.run_wrapped(info);
                bool supported = ext == "mp4" || ext == "mov" ||
                                 ext == "m4a" || ext == "webm" ||
                                 ext == "mkv" || ext == "mka";
                bool expect = supported && sub_ext != "json" &&
                              (ext != "webm" || sub_ext == "vtt");
                bool ran = false;
                for (const auto& c : fake.calls) {
                    if (!has_pair(c, "-map", "-0:s")) continue;
                    ran = true;
                    CHECK(has_arg(c, "-dn"));
                    CHECK(has_arg(c, "-ignore_unknown"));
                    bool mov_text =
                        ext == "mp4" || ext == "mov" || ext == "m4a";
                    CHECK_EQ(has_pair(c, "-c:s", "mov_text"), mov_text);
                    CHECK(!has_arg(c, "-disposition:s:s:0"));
                    CHECK(has_pair(c, "-metadata:s:s:0",
                                   "handler_name=English"));
                    CHECK(has_pair(c, "-metadata:s:s:0",
                                   "title=English"));
                }
                CHECK_EQ(ran, expect);
                CHECK_EQ(del.size(), expect ? 1u : 0u);
            }
        }
        CHECK_EQ(cases, 56);
    }

    // ---- Metadata ----
    {
        // metadata_opts: title/date/artist from info.
        PpYdl ydl = make_ydl();
        FakeRunner fake;
        FFmpegMetadataPP pp(&ydl, true, false, Value(false), fake.as_runner());
        Value info = Value::object({
            {"title", Value("My Title")},
            {"upload_date", Value("20261207")},
            {"uploader", Value("Someone")},
        });
        auto opts = pp.metadata_opts(info);
        CHECK(has_pair(opts, "-metadata", "title=My Title"));
        CHECK(has_pair(opts, "-metadata", "date=20261207"));
        CHECK(has_pair(opts, "-metadata", "artist=Someone"));
    }
    {
        // chapter_opts writes FFMETADATA1 with chapters.
        std::string dir = tmpdir("chapters");
        std::string meta = dir + "/meta.txt";
        PpYdl ydl = make_ydl();
        FakeRunner fake;
        FFmpegMetadataPP pp(&ydl, true, true, Value(false), fake.as_runner());
        std::vector<Value> chapters = {
            Value::object({{"start_time", Value(0.0)}, {"end_time", Value(10.0)}, {"title", Value("Intro")}}),
            Value::object({{"start_time", Value(10.0)}, {"end_time", Value(20.0)}, {"title", Value("Main")}}),
        };
        auto opts = pp.chapter_opts(chapters, meta);
        CHECK_EQ(opts.size(), 2u);
        CHECK_EQ(opts[0], "-map_metadata");
        std::string content = read_file(meta);
        CHECK(content.find(";FFMETADATA1") == 0);
        CHECK(content.find("[CHAPTER]") != std::string::npos);
        CHECK(content.find("START=0") != std::string::npos);
        CHECK(content.find("END=10000") != std::string::npos);
        CHECK(content.find("title=Intro") != std::string::npos);
    }
    {
        // Full MetadataPP run with chapters: ffmpeg called, temp replaced.
        std::string dir = tmpdir("metadata_run");
        std::string file = dir + "/v.mp4";
        write_file(file, "data");
        PpYdl ydl = make_ydl();
        FakeRunner fake;
        FFmpegMetadataPP pp(&ydl, true, true, Value(false), fake.as_runner());
        Value info = info_with(file, "mp4");
        info.set("title", Value("T"));
        info.set("chapters",
                 parse_json(R"([{"start_time":0,"end_time":5,"title":"C1"}])"));
        auto [del, out] = pp.run_wrapped(info);
        CHECK(fs::exists(file));
        CHECK_EQ(read_file(file), "fake-output");
        bool has_meta = false;
        for (const auto& c : fake.calls) {
            if (has_pair(c, "-metadata", "title=T")) has_meta = true;
        }
        CHECK(has_meta);
    }

    // ---- Merger ----
    {
        std::string dir = tmpdir("merger");
        std::string v = dir + "/v.mp4", a = dir + "/a.m4a";
        write_file(v, "v");
        write_file(a, "a");
        PpYdl ydl = make_ydl();
        FakeRunner fake;
        FFmpegMergerPP pp(&ydl, fake.as_runner());
        Value info = info_with(dir + "/out.mkv", "mkv");
        info.set("requested_formats",
                 Value::array({
                     Value::object({{"filepath", Value(v)}, {"vcodec", Value("h264")}, {"acodec", Value("none")}}),
                     Value::object({{"filepath", Value(a)}, {"vcodec", Value("none")}, {"acodec", Value("aac")}}),
                 }));
        info.set("__files_to_merge", Value::array({Value(v), Value(a)}));
        auto [del, out] = pp.run_wrapped(info);
        CHECK_EQ(del.size(), 2u);
        bool map_v = false, map_a = false;
        for (const auto& c : fake.calls) {
            if (has_pair(c, "-map", "0:v:0")) map_v = true;
            if (has_pair(c, "-map", "1:a:0")) map_a = true;
        }
        CHECK(map_v);
        CHECK(map_a);
    }
    {
        // Multi-audio merge (oracle: FFmpegMergerPP.run on the
        // pinned upstream): every requested format maps its own
        // a:0/v:0, audio before video within a format, and the
        // m3u8 AAC fixup indexes OUTPUT audio streams in order.
        std::string dir = tmpdir("merger_multi");
        std::vector<std::string> files;
        for (const char* n : {"v.mp4", "a1.m4a", "a2.webm", "both.mp4"}) {
            write_file(dir + "/" + n, "x");
            files.push_back(dir + "/" + n);
        }
        PpYdl ydl = make_ydl();
        FakeRunner fake;  // ffprobe reports aac
        FFmpegMergerPP pp(&ydl, fake.as_runner());
        Value info = info_with(dir + "/out.mkv", "mkv");
        auto fmt = [](const std::string& fp, const char* vc, const char* ac,
                      const char* proto) {
            return Value::object({{"filepath", Value(fp)},
                                  {"vcodec", Value(std::string(vc))},
                                  {"acodec", Value(std::string(ac))},
                                  {"protocol", Value(std::string(proto))}});
        };
        info.set("requested_formats",
                 Value::array({fmt(files[0], "avc1", "none", "https"),
                               fmt(files[1], "none", "mp4a", "m3u8_native"),
                               fmt(files[2], "none", "opus", "m3u8"),
                               fmt(files[3], "avc1", "mp4a", "https")}));
        Value merge_list = Value::array({});
        for (const auto& f : files) merge_list.as_array().push_back(Value(f));
        info.set("__files_to_merge", merge_list);
        auto [del, out] = pp.run_wrapped(info);
        CHECK_EQ(del.size(), 4u);
        bool seq = false;
        for (const auto& c : fake.calls) {
            // The exact -map/-bsf subsequence, in order.
            std::vector<std::string> got;
            for (size_t i = 0; i + 1 < c.size(); ++i) {
                if (c[i] == "-map" || c[i].rfind("-bsf:a:", 0) == 0) {
                    got.push_back(c[i]);
                    got.push_back(c[i + 1]);
                }
            }
            std::vector<std::string> want = {
                "-map", "0:v:0", "-map", "1:a:0", "-bsf:a:0", "aac_adtstoasc",
                "-map", "2:a:0", "-bsf:a:1", "aac_adtstoasc",
                "-map", "3:a:0", "-map", "3:v:0"};
            if (got == want) seq = true;
        }
        CHECK(seq);
    }
    {
        // Mismatched / empty / stdin merge inputs are refused
        // before ffmpeg runs (an extra file would be deleted
        // unmerged; no -map would drop all but one audio).
        std::string dir = tmpdir("merger_mismatch");
        std::string v = dir + "/v.mp4", a = dir + "/a.m4a";
        write_file(v, "v");
        write_file(a, "a");
        auto try_merge = [&](Value rf, Value files) {
            PpYdl ydl = make_ydl();
            FakeRunner fake;
            FFmpegMergerPP pp(&ydl, fake.as_runner());
            Value info = info_with(dir + "/out.mkv", "mkv");
            if (!rf.is_null()) info.set("requested_formats", rf);
            if (!files.is_null()) info.set("__files_to_merge", files);
            bool threw = false;
            try {
                pp.run_wrapped(info);
            } catch (const PostProcessingError&) {
                threw = true;
            }
            // No conversion call may have happened.
            for (const auto& c : fake.calls) CHECK(!has_arg(c, "-map"));
            return threw;
        };
        Value one_fmt = Value::array({Value::object(
            {{"filepath", Value(v)}, {"vcodec", Value(std::string("avc1"))},
             {"acodec", Value(std::string("none"))}})});
        CHECK(try_merge(one_fmt, Value::array({Value(v), Value(a)})));  // extra
        CHECK(try_merge(one_fmt, Value::array({})));                    // missing
        CHECK(try_merge(Value(), Value::array({Value(v)})));            // no rf
        CHECK(try_merge(one_fmt, Value::array({Value(std::string("-"))})));
        CHECK(try_merge(one_fmt,
                        Value::array({Value(std::string("pipe:0"))})));
    }
    {
        // Language metadata per stream (oracle:
        // FFmpegMetadataPP._get_metadata_opts): explicit
        // meta<i>_language wins (setdefault), multi-audio formats
        // advance the stream index one by one, a combined
        // format counts 2, region tags collapse via short2long.
        PpYdl ydl = make_ydl();
        FakeRunner fake;
        FFmpegMetadataPP pp(&ydl, true, false, Value(false), fake.as_runner());
        Value info = Value::object({
            {"meta0_language", Value(std::string("fra"))},
            {"meta2_language", Value(std::string("deu"))},
            {"requested_formats",
             Value::array({
                 Value::object({{"vcodec", Value(std::string("avc1"))},
                                {"acodec", Value(std::string("none"))},
                                {"language", Value(std::string("en"))}}),
                 Value::object({{"vcodec", Value(std::string("none"))},
                                {"acodec", Value(std::string("mp4a"))},
                                {"language", Value(std::string("ja"))}}),
                 Value::object({{"vcodec", Value(std::string("none"))},
                                {"acodec", Value(std::string("opus"))},
                                {"language", Value(std::string("es-419"))}}),
                 Value::object({{"vcodec", Value(std::string("avc1"))},
                                {"acodec", Value(std::string("mp4a"))},
                                {"language", Value(std::string("PT-BR"))}}),
                 Value::object({{"vcodec", Value(std::string("none"))},
                                {"acodec", Value(std::string("none"))},
                                {"language", Value(std::string("xx"))}}),
                 Value::object({{"language", Value(std::string("yue"))}}),
             })},
        });
        auto opts = pp.metadata_opts(info);
        CHECK(has_pair(opts, "-metadata:s:0", "language=fra"));  // explicit
        CHECK(has_pair(opts, "-metadata:s:1", "language=jpn"));
        CHECK(has_pair(opts, "-metadata:s:2", "language=deu"));  // explicit
        CHECK(!has_pair(opts, "-metadata:s:2", "language=spa"));
        CHECK(has_pair(opts, "-metadata:s:3", "language=por"));
        CHECK(has_pair(opts, "-metadata:s:4", "language=por"));
        CHECK(has_pair(opts, "-metadata:s:5", "language=xx"));
        CHECK(has_pair(opts, "-metadata:s:6", "language=yue"));
        CHECK(has_pair(opts, "-metadata:s:7", "language=yue"));
    }

    // ---- Fixups ----
    {
        // Stretched ratio.
        std::string dir = tmpdir("stretched");
        std::string file = dir + "/v.mp4";
        write_file(file, "data");
        PpYdl ydl = make_ydl();
        FakeRunner fake;
        FFmpegFixupStretchedPP pp(&ydl, fake.as_runner());
        Value info = info_with(file, "mp4");
        info.set("stretched_ratio", Value(1.5));
        auto [del, out] = pp.run_wrapped(info);
        bool aspect = false;
        for (const auto& c : fake.calls) {
            if (has_pair(c, "-aspect", "1.500000")) aspect = true;
        }
        CHECK(aspect);
    }
    {
        // M4a dash container.
        std::string dir = tmpdir("m4a");
        std::string file = dir + "/a.m4a";
        write_file(file, "data");
        PpYdl ydl = make_ydl();
        FakeRunner fake;
        FFmpegFixupM4aPP pp(&ydl, fake.as_runner());
        Value info = info_with(file, "m4a");
        // Audio-only fixup: upstream _restrict_to classifies a
        // missing vcodec as video, so the fixture must say so.
        info.set("vcodec", Value("none"));
        info.set("acodec", Value("aac"));
        info.set("container", Value("m4a_dash"));
        auto [del, out] = pp.run_wrapped(info);
        bool fmp4 = false;
        for (const auto& c : fake.calls) {
            if (has_pair(c, "-f", "mp4")) fmp4 = true;
        }
        CHECK(fmp4);
    }
    {
        // Fixup判定 parity (oracle: upstream FFmpegFixup*PP.run):
        // Stretched fires only for video with ratio not in (1, None);
        // M4a fires only for audio with container m4a_dash (a missing
        // acodec counts as audio); images never fire.
        auto count_fixups = [](FakeRunner& fake) {
            int n = 0;
            for (const auto& c : fake.calls) {
                if (has_pair(c, "-aspect", "1.500000") || has_pair(c, "-f", "mp4")) ++n;
            }
            return n;
        };
        std::string dir = tmpdir("fixup_parity");
        std::string file = dir + "/v.mp4";
        write_file(file, "data");
        PpYdl ydl = make_ydl();
        for (auto [vcodec, acodec, ratio, want] : std::vector<std::tuple<const char*, const char*, double, int>>{
                 {"avc", "aac", 1.5, 1}, {"avc", "aac", 1.0, 0},
                 {"none", "aac", 1.5, 0}, {"none", "none", 1.5, 0}}) {
            FakeRunner fake;
            FFmpegFixupStretchedPP pp(&ydl, fake.as_runner());
            Value info = info_with(file, "mp4");
            info.set("vcodec", Value(vcodec));
            info.set("acodec", Value(acodec));
            info.set("stretched_ratio", Value(ratio));
            pp.run_wrapped(info);
            CHECK_EQ(count_fixups(fake), want);
        }
        {
            FakeRunner fake;
            FFmpegFixupStretchedPP pp(&ydl, fake.as_runner());
            Value info = info_with(file, "mp4");  // no stretched_ratio
            info.set("vcodec", Value("avc"));
            pp.run_wrapped(info);
            CHECK_EQ(count_fixups(fake), 0);
        }
        for (auto [vcodec, acodec, container, want] :
             std::vector<std::tuple<const char*, const char*, const char*, int>>{
                 {"none", "aac", "m4a_dash", 1}, {"avc", "aac", "m4a_dash", 0},
                 {"none", "none", "m4a_dash", 0}, {"none", "aac", "mp4", 0}}) {
            FakeRunner fake;
            FFmpegFixupM4aPP pp(&ydl, fake.as_runner());
            Value info = info_with(file, "m4a");
            info.set("vcodec", Value(vcodec));
            info.set("acodec", Value(acodec));
            info.set("container", Value(container));
            pp.run_wrapped(info);
            CHECK_EQ(count_fixups(fake), want);
        }
        {
            // vcodec=none, acodec key absent: upstream counts as audio.
            FakeRunner fake;
            FFmpegFixupM4aPP pp(&ydl, fake.as_runner());
            Value info = info_with(file, "m4a");
            info.set("vcodec", Value("none"));
            info.set("container", Value("m4a_dash"));
            pp.run_wrapped(info);
            CHECK_EQ(count_fixups(fake), 1);
        }
    }
    {
        // M3u8 fixup: mpegts-in-mp4 needs fixup; mp4 does not.
        PpYdl ydl = make_ydl();
        FakeRunner fake;
        fake.ffprobe_json =
            R"({"streams":[],"format":{"format_name":"mpegts"}})";
        FFmpegFixupM3u8PP pp(&ydl, fake.as_runner());
        Value info = info_with("/tmp/v.mp4", "mp4");
        info.set("protocol", Value("m3u8_native"));
        CHECK(pp.needs_fixup(info));
        fake.ffprobe_json = R"({"streams":[],"format":{"format_name":"mp4"}})";
        CHECK(!pp.needs_fixup(info));
        // traverse_obj(casesense=False): key-insensitive, value exact.
        fake.ffprobe_json = R"({"streams":[],"format":{"FORMAT_NAME":"mpegts"}})";
        CHECK(pp.needs_fixup(info));
        fake.ffprobe_json = R"({"streams":[],"format":{"format_name":"MPEGTS"}})";
        CHECK(!pp.needs_fixup(info));
    }
    {
        // Timestamp fixup: setts available -> bsf setts.
        std::string dir = tmpdir("timestamp");
        std::string file = dir + "/v.mp4";
        write_file(file, "data");
        PpYdl ydl = make_ydl();
        FakeRunner fake;
        FFmpegFixupTimestampPP pp(&ydl, 0.001, fake.as_runner());
        auto [del, out] = pp.run_wrapped(info_with(file, "mp4"));
        bool bsf = false;
        for (const auto& c : fake.calls) {
            if (has_arg(c, "setts=ts=TS-STARTPTS")) bsf = true;
        }
        CHECK(bsf);
    }
    {
        // Timestamp fixup with old ffmpeg (no setts): re-encode path.
        std::string dir = tmpdir("timestamp_old");
        std::string file = dir + "/v.mp4";
        write_file(file, "data");
        std::string bindir = dir + "/oldbin";
        fs::create_directories(bindir);
        write_file(bindir + "/ffmpeg", "");
        write_file(bindir + "/ffprobe", "");
        PpYdl ydl = make_ydl();
        FakeRunner fake;
        FFmpegFixupTimestampPP pp(&ydl, 0.001, fake.as_runner(), bindir + "/ffmpeg");
        auto [del, out] = pp.run_wrapped(info_with(file, "mp4"));
        bool vf = false;
        for (const auto& c : fake.calls) {
            if (has_pair(c, "-vf", "setpts=PTS-STARTPTS")) vf = true;
        }
        CHECK(vf);
    }
    {
        // CopyStream.
        std::string dir = tmpdir("copystream");
        std::string file = dir + "/v.mp4";
        write_file(file, "data");
        PpYdl ydl = make_ydl();
        FakeRunner fake;
        FFmpegCopyStreamPP pp(&ydl, fake.as_runner());
        auto [del, out] = pp.run_wrapped(info_with(file, "mp4"));
        bool copy = false;
        for (const auto& c : fake.calls) {
            if (has_pair(c, "-c", "copy")) copy = true;
        }
        CHECK(copy);
    }

    // ---- SubtitlesConvertor ----
    {
        std::string dir = tmpdir("subconvert");
        std::string sub = dir + "/en.srt";
        write_file(sub, "1\n00:00:00,000 --> 00:00:01,000\nHi\n");
        PpYdl ydl = make_ydl();
        FakeRunner fake;
        FFmpegSubtitlesConvertorPP pp(&ydl, "vtt", fake.as_runner());
        Value info = Value::object({});
        Value sub_info = Value::object({});
        sub_info.set("filepath", Value(sub));
        sub_info.set("ext", Value("srt"));
        sub_info.set("data", Value(""));
        Value subs = Value::object({});
        subs.set("en", sub_info);
        info.set("requested_subtitles", subs);        auto [del, out] = pp.run_wrapped(info);
        const Value* subs_out = out.find("requested_subtitles");
        CHECK(subs_out && subs_out->is_object());
        const Value* en = subs_out ? subs_out->find("en") : nullptr;
        CHECK(en && en->get_string("ext") == "vtt");
        CHECK(fs::exists(dir + "/en.vtt"));
        bool fmt = false;
        for (const auto& c : fake.calls) {
            if (has_pair(c, "-f", "webvtt")) fmt = true;
        }
        CHECK(fmt);
    }

    // ---- SplitChapters ----
    {
        std::string dir = tmpdir("split");
        std::string file = dir + "/v.mp4";
        write_file(file, "data");
        PpYdl ydl = make_ydl();
        ydl.prepare_filename = [dir](const Value&, const std::string&) {
            static int n = 0;
            return dir + "/chapter" + std::to_string(++n) + ".mp4";
        };
        FakeRunner fake;
        FFmpegSplitChaptersPP pp(&ydl, false, fake.as_runner());
        Value info = info_with(file, "mp4");
        info.set("chapters",
                 Value::array({
                     Value::object({{"start_time", Value(0.0)}, {"end_time", Value(5.0)}, {"title", Value("A")}}),
                     Value::object({{"start_time", Value(5.0)}, {"end_time", Value(10.0)}, {"title", Value("B")}}),
                 }));
        auto [del, out] = pp.run_wrapped(info);
        int runs = 0;
        for (const auto& c : fake.calls) {
            if (has_arg(c, "-ss")) ++runs;
        }
        CHECK_EQ(runs, 2);
    }
    {
        // SplitChapters argv parity: -ss/-t are Python str(float)
        // (shortest round-trip), not %g's 6 significant digits.
        std::string dir = tmpdir("split_precision");
        std::string file = dir + "/v.mp4";
        write_file(file, "data");
        PpYdl ydl = make_ydl();
        int n = 0;
        ydl.prepare_filename = [&](const Value&, const std::string&) {
            return dir + "/c" + std::to_string(++n) + ".mp4";
        };
        FakeRunner fake;
        FFmpegSplitChaptersPP pp(&ydl, false, fake.as_runner());
        Value info = info_with(file, "mp4");
        info.set("chapters", Value::array({
            Value::object({{"start_time", Value(3661.123456789)},
                           {"end_time", Value(3722.987654321)},
                           {"title", Value("A")}}),
            Value::object({{"start_time", Value(0.00001)},
                           {"end_time", Value(0.00002)},
                           {"title", Value("B")}}),
            Value::object({{"start_time", Value(1e16)},
                           {"end_time", Value(1e16 + 2)},
                           {"title", Value("C")}}),
        }));
        pp.run_wrapped(info);
        bool ss = false, t = false, tiny = false, huge = false;
        for (const auto& c : fake.calls) {
            if (has_pair(c, "-ss", "3661.123456789")) ss = true;
            if (has_pair(c, "-t", "61.86419753199971")) t = true;
            if (has_pair(c, "-ss", "1e-05")) tiny = true;
            if (has_pair(c, "-ss", "1e+16")) huge = true;
        }
        CHECK(ss && t && tiny && huge);
    }
    {
        // Missing chapter title -> section_title is null (upstream
        // chapter.get), never a stale section_* from the info dict.
        std::string dir = tmpdir("split_stale");
        std::string file = dir + "/v.mp4";
        write_file(file, "data");
        PpYdl ydl = make_ydl();
        Value seen;
        ydl.prepare_filename = [&](const Value& inf, const std::string&) {
            seen = inf;
            return dir + "/c1.mp4";
        };
        FakeRunner fake;
        FFmpegSplitChaptersPP pp(&ydl, false, fake.as_runner());
        Value info = info_with(file, "mp4");
        info.set("section_title", Value("STALE"));
        info.set("section_start", Value(999.0));
        info.set("chapters", Value::array({Value::object(
                     {{"start_time", Value(0.0)}, {"end_time", Value(5.0)}})}));
        pp.run_wrapped(info);
        const Value* st = seen.find("section_title");
        CHECK(st && st->is_null());
        CHECK_EQ(seen.get_number("section_start"), 0.0);
        CHECK_EQ(seen.get_number("section_number"), 1.0);
    }
    {
        // Invalid intervals throw before any ffmpeg run, including
        // when an earlier chapter was valid (no partial split).
        std::string dir = tmpdir("split_invalid");
        std::string file = dir + "/v.mp4";
        write_file(file, "data");
        auto chapter = [](Value s, Value e) {
            Value c = Value::object({});
            if (!s.is_null()) c.set("start_time", s);
            if (!e.is_null()) c.set("end_time", e);
            c.set("title", Value("A"));
            return c;
        };
        std::vector<Value> bad = {
            chapter(Value(), Value(5.0)),                 // missing start
            chapter(Value("-i"), Value(5.0)),             // argv injection attempt
            chapter(Value(true), Value(5.0)),             // bool is not a time
            chapter(Value(std::numeric_limits<double>::quiet_NaN()), Value(5.0)),
            chapter(Value(0.0), Value(std::numeric_limits<double>::infinity())),
            chapter(Value(-3.0), Value(5.0)),             // negative start
            chapter(Value(10.0), Value(5.0)),             // end before start
            chapter(Value(5.0), Value(5.0)),              // zero length
            Value("not-a-chapter"),
        };
        for (const auto& b : bad) {
            PpYdl ydl = make_ydl();
            int n = 0;
            ydl.prepare_filename = [&](const Value&, const std::string&) {
                return dir + "/c" + std::to_string(++n) + ".mp4";
            };
            FakeRunner fake;
            FFmpegSplitChaptersPP pp(&ydl, false, fake.as_runner());
            Value info = info_with(file, "mp4");
            info.set("chapters", Value::array(
                         {chapter(Value(0.0), Value(5.0)), b,
                          chapter(Value(5.0), Value(9.0))}));
            CHECK_THROWS(pp.run_wrapped(info));
            int runs = 0;
            for (const auto& c : fake.calls)
                if (has_arg(c, "-ss")) ++runs;
            CHECK_EQ(runs, 0);
        }
        // Missing end_time on a non-last chapter (fixup only fills
        // the last one).
        PpYdl ydl = make_ydl();
        ydl.prepare_filename = [dir](const Value&, const std::string&) {
            return dir + "/c.mp4";
        };
        FakeRunner fake;
        FFmpegSplitChaptersPP pp(&ydl, false, fake.as_runner());
        Value info = info_with(file, "mp4");
        info.set("chapters", Value::array({chapter(Value(0.0), Value()),
                                           chapter(Value(5.0), Value(9.0))}));
        CHECK_THROWS(pp.run_wrapped(info));
    }
    {
        // Duplicate destinations, a destination aliasing the input,
        // "-" and "" all throw before any ffmpeg run; the input is
        // left untouched.
        std::string dir = tmpdir("split_dup");
        std::string file = dir + "/v.mp4";
        write_file(file, "data");
        auto two_chapters = [&] {
            Value info = info_with(file, "mp4");
            info.set("chapters", Value::array({
                Value::object({{"start_time", Value(0.0)}, {"end_time", Value(5.0)}, {"title", Value("A")}}),
                Value::object({{"start_time", Value(5.0)}, {"end_time", Value(9.0)}, {"title", Value("A")}}),
            }));
            return info;
        };
        for (const std::string& dest :
             {dir + "/same.mp4", dir + "/./v.mp4", dir + "/sub/../v.mp4",
              std::string("-"), std::string("")}) {
            PpYdl ydl = make_ydl();
            ydl.prepare_filename = [dest](const Value&, const std::string&) {
                return dest;
            };
            FakeRunner fake;
            FFmpegSplitChaptersPP pp(&ydl, false, fake.as_runner());
            CHECK_THROWS(pp.run_wrapped(two_chapters()));
            int runs = 0;
            for (const auto& c : fake.calls)
                if (has_arg(c, "-ss")) ++runs;
            CHECK_EQ(runs, 0);
        }
        CHECK_EQ(read_file(file), "data");
        // ensure_dir_exists failure is an error, not a silent skip.
        PpYdl ydl = make_ydl();
        int n = 0;
        ydl.prepare_filename = [&](const Value&, const std::string&) {
            return dir + "/c" + std::to_string(++n) + ".mp4";
        };
        ydl.ensure_dir_exists = [](const std::string&) { return false; };
        FakeRunner fake;
        FFmpegSplitChaptersPP pp(&ydl, false, fake.as_runner());
        CHECK_THROWS(pp.run_wrapped(two_chapters()));
    }

    {
        // Duplicate destinations through a symlinked parent (neither
        // file exists yet), a destination that is an existing
        // directory, and a rejected plan creating no directories:
        // all throw before any ffmpeg run.
        std::string dir = tmpdir("split_alias");
        std::string file = dir + "/v.mp4";
        write_file(file, "data");
        fs::create_directories(dir + "/real");
        fs::create_directories(dir + "/adir");
        std::error_code ec;
        fs::create_directory_symlink(dir + "/real", dir + "/link", ec);
        auto two_chapters = [&] {
            Value info = info_with(file, "mp4");
            info.set("chapters", Value::array({
                Value::object({{"start_time", Value(0.0)}, {"end_time", Value(5.0)}, {"title", Value("A")}}),
                Value::object({{"start_time", Value(5.0)}, {"end_time", Value(9.0)}, {"title", Value("B")}}),
            }));
            return info;
        };
        if (!ec) {
            PpYdl ydl = make_ydl();
            std::vector<std::string> dests = {dir + "/link/c.mp4", dir + "/real/c.mp4"};
            size_t k = 0;
            int ensures = 0;
            ydl.prepare_filename = [&](const Value&, const std::string&) {
                return dests.at(k++);
            };
            ydl.ensure_dir_exists = [&](const std::string&) { ++ensures; return true; };
            FakeRunner fake;
            FFmpegSplitChaptersPP pp(&ydl, false, fake.as_runner());
            CHECK_THROWS(pp.run_wrapped(two_chapters()));
            CHECK_EQ(ensures, 0);
            int runs = 0;
            for (const auto& c : fake.calls)
                if (has_arg(c, "-ss")) ++runs;
            CHECK_EQ(runs, 0);
        }
        {
            PpYdl ydl = make_ydl();
            ydl.prepare_filename = [dir](const Value&, const std::string&) {
                return dir + "/adir";
            };
            FakeRunner fake;
            FFmpegSplitChaptersPP pp(&ydl, false, fake.as_runner());
            CHECK_THROWS(pp.run_wrapped(two_chapters()));
            int runs = 0;
            for (const auto& c : fake.calls)
                if (has_arg(c, "-ss")) ++runs;
            CHECK_EQ(runs, 0);
        }
        CHECK_EQ(read_file(file), "data");
    }

    // ---- ThumbnailsConvertor ----
    {
        // fixup_webp: a file named .jpg that is really webp gets .webp.
        std::string dir = tmpdir("webp_fix");
        std::string thumb = dir + "/t.jpg";
        write_file(thumb, std::string("RIFF\x00\x00\x00\x00WEBP", 12) + "rest");
        PpYdl ydl = make_ydl();
        FakeRunner fake;
        FFmpegThumbnailsConvertorPP pp(&ydl, "jpg", fake.as_runner());
        Value info = Value::object({});
        Value thumb_dict = Value::object({});
        thumb_dict.set("filepath", Value(thumb));
        thumb_dict.set("ext", Value("jpg"));
        Value thumbs_arr = Value::array({});
        thumbs_arr.as_array().push_back(thumb_dict);
        info.set("thumbnails", thumbs_arr);
        pp.fixup_webp(info, -1);
        const Value* thumbs = info.find("thumbnails");
        CHECK(thumbs && thumbs->as_array()[0].get_string("filepath") == dir + "/t.webp");
        CHECK(fs::exists(dir + "/t.webp"));
        CHECK(!fs::exists(dir + "/t.jpg"));
    }
    {
        // convert_thumbnail: runs ffmpeg with -update 1, jpg adds bsf.
        std::string dir = tmpdir("thumb_convert");
        std::string thumb = dir + "/t.png";
        write_file(thumb, "pngdata");
        PpYdl ydl = make_ydl();
        FakeRunner fake;
        FFmpegThumbnailsConvertorPP pp(&ydl, "jpg", fake.as_runner());
        std::string out = pp.convert_thumbnail(thumb, "jpg");
        CHECK_EQ(out, dir + "/t.jpg");
        bool bsf = false;
        for (const auto& c : fake.calls) {
            if (has_pair(c, "-bsf:v", "mjpeg2jpeg")) bsf = true;
        }
        CHECK(bsf);
    }
    {
        // AVIF thumbnail: no forced image2 demuxer (unknown
        // codec), like GIF. PNG still gets pattern_type none.
        std::string dir = tmpdir("thumb_avif");
        std::string thumb = dir + "/t.avif";
        write_file(thumb, "avifdata");
        PpYdl ydl = make_ydl();
        FakeRunner fake;
        FFmpegThumbnailsConvertorPP pp(&ydl, "jpg", fake.as_runner());
        pp.convert_thumbnail(thumb, "jpg");
        for (const auto& c : fake.calls) {
            CHECK(!has_pair(c, "-f", "image2"));
        }
    }
    {
        // General media input with an image-sequence pattern
        // name is refused (sibling frames must not be read).
        std::string dir = tmpdir("pattern_media");
        std::string in = dir + "/frame%03d.jpg";
        write_file(in, "jpegdata");
        PpYdl ydl = make_ydl();
        FakeRunner fake;
        FFmpegPostProcessor pp(&ydl, fake.as_runner());
        CHECK_THROWS(pp.run_ffmpeg(in, dir + "/out.mp4", {"-c", "copy"}));
    }
    {
        // Claimed temp stem has '%' stripped: the temp itself
        // must not be an image2 pattern.
        std::string dir = tmpdir("pattern_temp");
        ClaimedTempFile tmp = claim_temp_file(dir + "/img%03d.jpg", "tmp");
        CHECK(!tmp.path.empty());
        CHECK(tmp.path.find('%') == std::string::npos);
        std::error_code ec;
        fs::remove(tmp.path, ec);
        // A pattern in the extension is stripped too: the
        // temp for "img.%03d" must not be a pattern either.
        ClaimedTempFile tmp2 = claim_temp_file(dir + "/img.%03d", "tmp");
        CHECK(!tmp2.path.empty());
        CHECK(tmp2.path.find('%') == std::string::npos);
        fs::remove(tmp2.path, ec);
        // A '%' in the directory is preserved: the temp is
        // claimed in the destination's own directory, not a
        // rewritten one.
        std::string pct_dir = dir + "/shots%03d";
        fs::create_directories(pct_dir);
        ClaimedTempFile tmp3 =
            claim_temp_file(pct_dir + "/img%03d.jpg", "tmp");
        CHECK(!tmp3.path.empty());
        CHECK(tmp3.path.rfind(pct_dir + "/", 0) == 0);
        CHECK(tmp3.path.find('%', pct_dir.size()) ==
              std::string::npos);
        fs::remove(tmp3.path, ec);
        // A destination stem near NAME_MAX still claims a temp
        // (stem truncated to fit the random suffix).
        {
            std::string long_dest =
                dir + "/" + std::string(250, 'a') + ".mp4";
            ClaimedTempFile tmp4 = claim_temp_file(long_dest, "tmp");
            CHECK(!tmp4.path.empty());
            std::string base =
                tmp4.path.substr(tmp4.path.rfind('/') + 1);
            CHECK(base.size() <= 255);
            fs::remove(tmp4.path, ec);
        }
#if !defined(_WIN32) && !(defined(__CYGWIN__) || defined(__MSYS__))
        // A backslash is a filename character on POSIX:
        // "img%03d\\out.jpg" is one pattern basename and the
        // temp must not carry the pattern. (On Windows,
        // Cygwin and MSYS2 it separates instead.)
        {
            ClaimedTempFile tmp5 =
                claim_temp_file(dir + "/img%03d\\out.jpg", "tmp");
            CHECK(!tmp5.path.empty());
            CHECK(tmp5.path.find('%') == std::string::npos);
            fs::remove(tmp5.path, ec);
        }
#endif
        // A general media input under a pattern directory is
        // refused (the demuxer expands any component), and an
        // image output under one is refused (the muxer would
        // write the expanded name instead of the claimed
        // temp).
        std::string in = pct_dir + "/frame.jpg";
        write_file(in, "jpegdata");
        PpYdl ydl = make_ydl();
        FakeRunner fake;
        FFmpegPostProcessor pp(&ydl, fake.as_runner());
        CHECK_THROWS(pp.run_ffmpeg(in, dir + "/out.mp4", {"-c", "copy"}));
        std::string plain = dir + "/frame.jpg";
        write_file(plain, "jpegdata");
        CHECK_THROWS(pp.run_ffmpeg(plain, pct_dir + "/out.jpg",
                                   {"-c", "copy"}));
        // Every image2 extension expands a pattern
        // directory, not just .jpg: dpx/exr/jls (and the
        // rest of the muxer's list) were missing and
        // "frame%03d/out.exr" passed through.
        for (const char* ext :
             {"exr", "dpx", "jls", "pcx", "sgi", "jp2", "hdr",
              "wbmp", "pfm", "xwd", "EXR", "mng"}) {
            CHECK_THROWS(pp.run_ffmpeg(
                plain, pct_dir + "/out." + ext, {"-c", "copy"}));
        }
        // An over-long or pattern-bearing marker must not
        // push the random suffix out of the temp name or
        // claim it in another directory: the marker is
        // capped/sanitised, the temp stays a sibling.
        {
            ClaimedTempFile tmp6 = claim_temp_file(
                dir + "/" + std::string(250, 'b') + ".mp4",
                std::string(300, 'm'));
            CHECK(!tmp6.path.empty());
            std::string base =
                tmp6.path.substr(tmp6.path.rfind('/') + 1);
            CHECK(base.size() <= 240);
            fs::remove(tmp6.path, ec);
            ClaimedTempFile tmp7 =
                claim_temp_file(dir + "/out.mp4", "a/b%03d");
            CHECK(!tmp7.path.empty());
            CHECK(tmp7.path.rfind(dir + "/", 0) == 0);
            CHECK(tmp7.path.find('%', dir.size()) ==
                  std::string::npos);
            fs::remove(tmp7.path, ec);
        }
#if defined(__unix__) || defined(__APPLE__)
        // Restrictive umask must not leave the claimed temp
        // without owner write (ffmpeg reopening it would be
        // refused): 0277/0777 still claim a usable temp.
        for (mode_t mask : {mode_t(0277), mode_t(0777)}) {
            mode_t old_mask = ::umask(mask);
            ClaimedTempFile tmp8 =
                claim_temp_file(dir + "/out.mp4", "tmp");
            ::umask(old_mask);
            CHECK(!tmp8.path.empty());
            struct stat st {};
            CHECK(::stat(tmp8.path.c_str(), &st) == 0);
            CHECK((st.st_mode & 0600) == 0600);
#if !(defined(__CYGWIN__) || defined(__MSYS__))
            // noacl mounts synthesise mode bits; group/other
            // bits there say nothing about the ACL.
            CHECK((st.st_mode & 0077) == 0);
#endif
            fs::remove(tmp8.path, ec);
        }
#endif
    }
#if !defined(_WIN32)
    {
        // imghdr_what on a FIFO returns instead of blocking,
        // and does not read through a symlink.
        std::string dir = tmpdir("imghdr_fifo");
        std::string fifo = dir + "/t.jpg";
        CHECK(::mkfifo(fifo.c_str(), 0600) == 0);
        CHECK(!imghdr_what(fifo));
        std::string real = dir + "/real.jpg";
        write_file(real, std::string("RIFF\x00\x00\x00\x00WEBP", 12));
        std::string link = dir + "/link.jpg";
        std::error_code ec;
        fs::create_symlink(real, link, ec);
        if (!ec) CHECK(!imghdr_what(link));
        CHECK_EQ(imghdr_what(real).value_or(""), "webp");
    }
#endif

    // ---- Concat ----
    {
        // Single entry: moves the file, no ffmpeg run.
        std::string dir = tmpdir("concat_single");
        std::string file = dir + "/part1.mp4";
        write_file(file, "data");
        PpYdl ydl = make_ydl();
        ydl.prepare_filename = [dir](const Value& info, const std::string&) {
            return dir + "/full." + info.get_string("ext");
        };
        FakeRunner fake;
        FFmpegConcatPP pp(&ydl, false, fake.as_runner());
        Value info = Value::object({});
        info.set("entries",
                 Value::array({Value::object({
                     {"requested_downloads",
                      Value::array({Value::object({{"filepath", Value(file)},
                                                   {"ext", Value("mp4")}})})},
                 })}));
        auto [del, out] = pp.run_wrapped(info);
        CHECK(fs::exists(dir + "/full.mp4"));
        CHECK(fake.calls.empty());
    }
    {
        // Two entries, same codec: concat runs.
        std::string dir = tmpdir("concat_multi");
        std::string f1 = dir + "/p1.mp4", f2 = dir + "/p2.mp4";
        write_file(f1, "1");
        write_file(f2, "2");
        PpYdl ydl = make_ydl();
        ydl.prepare_filename = [dir](const Value& info, const std::string&) {
            return dir + "/full." + info.get_string("ext");
        };
        FakeRunner fake;
        fake.ffprobe_json =
            R"({"streams":[{"codec_name":"h264"},{"codec_name":"aac"}],"format":{}})";
        FFmpegConcatPP pp(&ydl, false, fake.as_runner());
        Value info = Value::object({});
        info.set("entries",
                 Value::array({
                     Value::object({{"requested_downloads",
                                     Value::array({Value::object({{"filepath", Value(f1)},
                                                                 {"ext", Value("mp4")}})})}}),
                     Value::object({{"requested_downloads",
                                     Value::array({Value::object({{"filepath", Value(f2)},
                                                                 {"ext", Value("mp4")}})})}}),
                 }));
        auto [del, out] = pp.run_wrapped(info);
        CHECK_EQ(del.size(), 2u);
        bool concat_flag = false;
        for (const auto& c : fake.calls) {
            if (has_pair(c, "-f", "concat")) concat_flag = true;
        }
        CHECK(concat_flag);
    }

    // ---- security boundaries: utils_str ----
    {
        // truncate_string: left < ellipsis length must not underflow.
        CHECK_EQ(truncate_string("hello world", 0), "");
        CHECK_EQ(truncate_string("hello world", 1), "h");
        CHECK_EQ(truncate_string("hello world", 2), "he");
        CHECK_EQ(truncate_string("hello world", 2, 3), "herld");
        CHECK_EQ(truncate_string("hello", 3), "...");
        CHECK_EQ(truncate_string("hello", 4), "h...");
        CHECK_EQ(truncate_string("hello", 5), "hello");
        CHECK_EQ(truncate_string("hello world", 7, 3), "hell...rld");
        const size_t kMax = std::numeric_limits<size_t>::max();
        CHECK_EQ(truncate_string("hello", kMax), "hello");
        CHECK_EQ(truncate_string("hello", 2, kMax), "hello");
        CHECK_EQ(truncate_string("hello", kMax, kMax), "hello");
        CHECK_EQ(truncate_string("", 0), "");
    }
    {
        // decode_base_n: exact max ok, one past / huge inputs throw
        // instead of wrapping; many leading zeros are not overflow.
        CHECK_EQ(decode_base_n("9223372036854775807", 10),
                 std::numeric_limits<long long>::max());
        CHECK_THROWS(decode_base_n("9223372036854775808", 10));
        CHECK_THROWS(decode_base_n(std::string(100, '9'), 10));
        CHECK_THROWS(decode_base_n(std::string(50, 'Z'), 62));
        CHECK_EQ(decode_base_n(std::string(1000, '0') + "1", 10), 1LL);
        CHECK_EQ(decode_base_n("", 10), 0LL);
    }
    {
        // js_to_json: huge hex/octal literals clamp, never throw.
        std::string hex = js_to_json("{a: 0xffffffffffffffffffff}");
        CHECK(hex.find("9223372036854775807") != std::string::npos);
        std::string oct = js_to_json("{a: 0777777777777777777777777}");
        CHECK(oct.find("9223372036854775807") != std::string::npos);
        std::string key = js_to_json("{0xffffffffffffffffffff: 1}");
        CHECK(key.find("\"9223372036854775807\"") != std::string::npos);
        std::string empty_hex = js_to_json("{a: 0x}");
        CHECK(empty_hex.find('0') != std::string::npos);
        CHECK_EQ(js_to_json("{a: 0x10}"), "{\"a\": 16}");
        CHECK_EQ(js_to_json("{a: 010}"), "{\"a\": 8}");
    }

    // ---- security: concat demuxer ----
    {
        // Spaces/quote/absolute paths: spec must use safe symlink
        // names and -safe 1, and leave no spec/link behind.
        std::string dir = tmpdir("concat_safe");
        std::string a = dir + "/a b's.mp4", b = dir + "/b.mp4";
        write_file(a, "a");
        write_file(b, "b");
        PpYdl ydl = make_ydl();
        FakeRunner fake;
        FFmpegPostProcessor pp(&ydl, fake.as_runner());
        std::string out = dir + "/out.mp4";
        pp.concat_files({a, b}, out, {{{"inpoint", "1.500000"}}, {}});
        CHECK(fs::exists(out));
        bool safe1 = false, safe0 = false;
        for (const auto& c : fake.calls) {
            if (has_pair(c, "-safe", "1")) safe1 = true;
            if (has_pair(c, "-safe", "0")) safe0 = true;
        }
        CHECK(safe1);
        CHECK(!safe0);
        CHECK(fake.last_concat_spec.find("ytdlp-concat-") != std::string::npos);
        CHECK(fake.last_concat_spec.find(dir) == std::string::npos);
        CHECK(fake.last_concat_spec.find("inpoint 1.500000") != std::string::npos);
        for (const auto& e : fs::directory_iterator(dir)) {
            std::string name = e.path().filename().string();
            CHECK(name.find(".concat") == std::string::npos);
            CHECK(name.find("ytdlp-concat-") == std::string::npos);
        }
    }
    {
        // An entry named like an image sequence is concatenated
        // through its safe alias, never by its pattern name:
        // the spec must not contain the pattern, so the
        // concat demuxer's image2 cannot expand the sibling
        // sequence.
        std::string dir = tmpdir("concat_pattern");
        std::string a = dir + "/frame%03d.jpg", b = dir + "/b.jpg";
        write_file(a, "a");
        write_file(b, "b");
        PpYdl ydl = make_ydl();
        FakeRunner fake;
        FFmpegPostProcessor pp(&ydl, fake.as_runner());
        std::string out = dir + "/out.mp4";
        pp.concat_files({a, b}, out);
        CHECK(fake.last_concat_spec.find('%') == std::string::npos);
        CHECK(fake.last_concat_spec.find("ytdlp-concat-") !=
              std::string::npos);
        // A pattern in the output directory is part of every
        // entry path ffmpeg resolves, aliases notwithstanding.
        std::string pct_dir = dir + "/shots%03d";
        fs::create_directories(pct_dir);
        CHECK_THROWS(pp.concat_files({a, b}, pct_dir + "/out.mp4"));
    }
    {
        // Directive injection via path / option value / protocol URL.
        std::string dir = tmpdir("concat_inject");
        std::string a = dir + "/a.mp4";
        write_file(a, "a");
        PpYdl ydl = make_ydl();
        FakeRunner fake;
        FFmpegPostProcessor pp(&ydl, fake.as_runner());
        std::string out = dir + "/out.mp4";
        CHECK_THROWS(pp.concat_files({a + "\nfile '/etc/passwd'"}, out));
        CHECK_THROWS(pp.concat_files({"http://example.com/x.mp4"}, out));
        CHECK_THROWS(pp.concat_files({"concat:a.mp4|b.mp4"}, out));
        CHECK_THROWS(pp.concat_files({a}, out, {{{"inpoint", "1\nfile '/etc/passwd'"}}}));
        CHECK_THROWS(pp.concat_files({a}, out, {{{"file", "/etc/passwd"}}}));
        CHECK(!fs::exists(out + ".concat"));
    }
    {
        // Pre-planted symlink at the predictable spec path is not
        // followed/truncated.
        std::string dir = tmpdir("concat_symlink");
        std::string a = dir + "/a.mp4", victim = dir + "/victim.txt";
        write_file(a, "a");
        write_file(victim, "keep-me");
        std::string out = dir + "/out.mp4";
        std::error_code ec;
        fs::create_symlink(victim, out + ".concat", ec);
        CHECK(!ec);
        PpYdl ydl = make_ydl();
        FakeRunner fake;
        FFmpegPostProcessor pp(&ydl, fake.as_runner());
        pp.concat_files({a, a}, out);
        CHECK_EQ(read_file(victim), "keep-me");
#if !defined(_WIN32) && !defined(__CYGWIN__)
        CHECK(fs::is_symlink(out + ".concat"));
#endif
    }
    {
        // Failed concat: spec and symlinks are cleaned up (RAII).
        std::string dir = tmpdir("concat_fail");
        std::string a = dir + "/a.mp4";
        write_file(a, "a");
        PpYdl ydl = make_ydl();
        FakeRunner fake;
        fake.fail_conversion = true;
        FFmpegPostProcessor pp(&ydl, fake.as_runner());
        CHECK_THROWS(pp.concat_files({a, a}, dir + "/out.mp4"));
        for (const auto& e : fs::directory_iterator(dir)) {
            std::string name = e.path().filename().string();
            CHECK(name.find(".concat") == std::string::npos);
            CHECK(name.find("ytdlp-concat-") == std::string::npos);
        }
    }

    // ---- security: replace_file / temp RAII via public PPs ----
    {
        // Metadata failure: original preserved, .temp and .meta gone.
        std::string dir = tmpdir("metadata_fail");
        std::string file = dir + "/v.mp4";
        write_file(file, "original");
        PpYdl ydl = make_ydl();
        FakeRunner fake;
        fake.fail_conversion = true;
        FFmpegMetadataPP pp(&ydl, true, true, Value(false), fake.as_runner());
        Value info = info_with(file, "mp4");
        info.set("title", Value("T"));
        info.set("chapters", parse_json(R"([{"start_time":0,"end_time":5,"title":"C1"}])"));
        CHECK_THROWS(pp.run_wrapped(info));
        CHECK_EQ(read_file(file), "original");
        CHECK(!fs::exists(dir + "/v.temp.mp4"));
        CHECK(!fs::exists(dir + "/v.meta"));
    }
    {
        // A user's own files at the old predictable .temp/.meta
        // names survive a successful metadata run untouched.
        std::string dir = tmpdir("metadata_planted");
        std::string file = dir + "/v.mp4";
        write_file(file, "original");
        write_file(dir + "/v.temp.mp4", "keep-temp");
        write_file(dir + "/v.meta", "keep-meta");
        PpYdl ydl = make_ydl();
        FakeRunner fake;
        FFmpegMetadataPP pp(&ydl, true, true, Value(false), fake.as_runner());
        Value info = info_with(file, "mp4");
        info.set("title", Value("T"));
        info.set("chapters", parse_json(R"([{"start_time":0,"end_time":5,"title":"C1"}])"));
        pp.run_wrapped(info);
        CHECK_EQ(read_file(dir + "/v.temp.mp4"), "keep-temp");
        CHECK_EQ(read_file(dir + "/v.meta"), "keep-meta");
        CHECK_EQ(read_file(file), "fake-output");
    }
    {
        // Fixup failure: original preserved, temp gone.
        std::string dir = tmpdir("fixup_fail");
        std::string file = dir + "/v.mp4";
        write_file(file, "original");
        PpYdl ydl = make_ydl();
        FakeRunner fake;
        fake.fail_conversion = true;
        FFmpegCopyStreamPP pp(&ydl, fake.as_runner());
        CHECK_THROWS(pp.run_wrapped(info_with(file, "mp4")));
        CHECK_EQ(read_file(file), "original");
        CHECK(!fs::exists(dir + "/v.temp.mp4"));
    }
    {
        // replace_file with a missing source must not clobber an
        // existing destination (single-file concat move).
        std::string dir = tmpdir("replace_missing");
        std::string out = dir + "/full.mp4";
        write_file(out, "keep-me");
        PpYdl ydl = make_ydl();
        FakeRunner fake;
        FFmpegConcatPP pp(&ydl, false, fake.as_runner());
        CHECK_THROWS(pp.concat_files_checked({dir + "/missing.mp4"}, out));
        CHECK_EQ(read_file(out), "keep-me");
    }
    {
        // Webp fixup rename must not clobber an existing t.webp
        // (a user's own file): it renames to a claimed .webp
        // sibling, removes the source and updates filepath.
        std::string dir = tmpdir("replace_existing");
        std::string thumb = dir + "/t.jpg";
        write_file(thumb, std::string("RIFF\x00\x00\x00\x00WEBP", 12) + "new");
        write_file(dir + "/t.webp", "old");
        PpYdl ydl = make_ydl();
        FakeRunner fake;
        FFmpegThumbnailsConvertorPP pp(&ydl, "jpg", fake.as_runner());
        Value info = Value::object({});
        Value thumb_dict = Value::object({});
        thumb_dict.set("filepath", Value(thumb));
        Value thumbs_arr = Value::array({});
        thumbs_arr.as_array().push_back(thumb_dict);
        info.set("thumbnails", thumbs_arr);
        pp.fixup_webp(info, -1);
        CHECK(!fs::exists(thumb));
        CHECK_EQ(read_file(dir + "/t.webp"), "old");
        const Value* thumbs = info.find("thumbnails");
        CHECK(thumbs && thumbs->is_array() && thumbs->as_array().size() == 1);
        std::string fixed =
            thumbs->as_array()[0].get_string("filepath");
        CHECK(fixed != dir + "/t.webp");
        CHECK(fixed.size() > 5 &&
              fixed.compare(fixed.size() - 5, 5, ".webp") == 0);
        CHECK(read_file(fixed).find("new") != std::string::npos);
        for (const auto& e : fs::directory_iterator(dir)) {
            CHECK(e.path().filename().string().find(".replace-") == std::string::npos);
        }
    }

    {
        // Output path pre-planted as a symlink: ffmpeg writes a
        // random temp sibling and renames over the link, so the
        // target is never truncated.
        std::string dir = tmpdir("symlink_out");
        std::string in = dir + "/in.mp4";
        std::string victim = dir + "/victim.txt";
        std::string out = dir + "/out.mp4";
        write_file(in, "input");
        write_file(victim, "keep-me");
        std::error_code ec;
        fs::create_symlink(victim, out, ec);
        if (!ec && fs::is_symlink(out)) {
            PpYdl ydl = make_ydl();
            FakeRunner fake;
            FFmpegPostProcessor pp(&ydl, fake.as_runner());
            pp.run_ffmpeg(in, out, {"-c", "copy"});
            CHECK_EQ(read_file(victim), "keep-me");
            CHECK(!fs::is_symlink(out));
            CHECK_EQ(read_file(out), "fake-output");
        }
    }
    {
        // get_metadata_object opts cannot inject another input.
        std::string dir = tmpdir("meta_opts");
        std::string in = dir + "/in.mp4";
        write_file(in, "input");
        PpYdl ydl = make_ydl();
        FakeRunner fake;
        FFmpegPostProcessor pp(&ydl, fake.as_runner());
        pp.get_metadata_object(in, {"-i", "/etc/passwd",
                                    "-protocol_whitelist", "http,file",
                                    "extra-input"});
        bool saw_i = false, saw_passwd = false, saw_http = false;
        for (const auto& a : fake.calls.back()) {
            if (a == "-i") saw_i = true;
            if (a.find("passwd") != std::string::npos) saw_passwd = true;
            if (a.find("http") != std::string::npos) saw_http = true;
        }
        CHECK(!saw_i);
        CHECK(!saw_passwd);
        CHECK(!saw_http);
    }

    // ---- security: playlist/manifest disguised as media ----
    {
        // -protocol_whitelist file does not stop an HLS/ffconcat/
        // DASH demuxer from following embedded local segment
        // references, so such inputs are refused before ffmpeg or
        // ffprobe ever sees them.
        std::string dir = tmpdir("playlist_disguise");
        std::string secret = dir + "/secret.m4a";
        write_file(secret, "secret-media");
        std::string evil_m3u8 = dir + "/video.mp4";
        write_file(evil_m3u8,
                   "#EXTM3U\n#EXT-X-VERSION:3\n#EXTINF:1.0,\n" + secret +
                       "\n#EXT-X-ENDLIST\n");
        std::string evil_concat = dir + "/movie.mkv";
        write_file(evil_concat,
                   "ffconcat version 1.0\nfile '" + secret + "'\n");
        std::string evil_mpd = dir + "/clip.webm";
        write_file(evil_mpd,
                   "<?xml version=\"1.0\"?><MPD><Period><BaseURL>" +
                       secret + "</BaseURL></Period></MPD>");
        CHECK(looks_like_ffmpeg_playlist(evil_m3u8));
        CHECK(looks_like_ffmpeg_playlist(evil_concat));
        CHECK(looks_like_ffmpeg_playlist(evil_mpd));
        CHECK(!looks_like_ffmpeg_playlist(dir + "/missing.mp4"));

        PpYdl ydl = make_ydl();
        FakeRunner fake;
        FFmpegPostProcessor pp(&ydl, fake.as_runner());
        size_t calls_before = fake.calls.size();
        CHECK_THROWS(pp.run_ffmpeg(evil_m3u8, dir + "/out.mp4",
                                   {"-c", "copy"}));
        CHECK_THROWS(pp.run_ffmpeg(evil_concat, dir + "/out.mp4",
                                   {"-c", "copy"}));
        CHECK_THROWS(pp.run_ffmpeg(evil_mpd, dir + "/out.mp4",
                                   {"-c", "copy"}));
        // Nothing reached the runner and no output was produced.
        CHECK_EQ(fake.calls.size(), calls_before);
        CHECK(!fs::exists(dir + "/out.mp4"));
        CHECK(!pp.get_audio_codec(evil_m3u8).has_value());
        CHECK_THROWS(pp.get_metadata_object(evil_m3u8));

        // Normal media still converts, and our own ffconcat spec
        // (explicit -f concat) still works via concat_files.
        std::string normal = dir + "/normal.mp4";
        write_file(normal, "fake-mp4-data");
        CHECK(!looks_like_ffmpeg_playlist(normal));
        pp.run_ffmpeg(normal, dir + "/converted.mp4", {"-c", "copy"});
        CHECK_EQ(read_file(dir + "/converted.mp4"), "fake-output");
        pp.concat_files({normal, normal}, dir + "/joined.mp4");
        CHECK(fs::exists(dir + "/joined.mp4"));

        // DASH detection cannot be evaded by prolog padding or
        // case: comment padding past any fixed head window,
        // lowercase/namespaced root, DOCTYPE internal subset.
        std::string pad_mpd = dir + "/pad.mp4";
        write_file(pad_mpd, "<?xml version=\"1.0\"?>\n<!--" +
                                std::string(6000, 'x') +
                                "-->\n<MPD><Period><BaseURL>" + secret +
                                "</BaseURL></Period></MPD>");
        CHECK(looks_like_ffmpeg_playlist(pad_mpd));
        std::string lower_mpd = dir + "/lower.mp4";
        write_file(lower_mpd, "<?xml version=\"1.0\"?>\n<mpd></mpd>");
        CHECK(looks_like_ffmpeg_playlist(lower_mpd));
        std::string ns_mpd = dir + "/ns.mp4";
        write_file(ns_mpd,
                   "\xef\xbb\xbf<?xml version=\"1.0\"?>"
                   "<!DOCTYPE MPD [<!ENTITY x \"a>b\">]>"
                   "<dash:MPD></dash:MPD>");
        CHECK(looks_like_ffmpeg_playlist(ns_mpd));
        // TTML subtitles stay allowed, even with a long prolog;
        // a prolog past the cap is refused (safe side).
        std::string ttml = dir + "/sub.ttml";
        write_file(ttml, "<?xml version=\"1.0\"?>\n<!--" +
                             std::string(6000, 'x') +
                             "-->\n<tt><body/></tt>");
        CHECK(!looks_like_ffmpeg_playlist(ttml));
        std::string huge = dir + "/huge.ttml";
        write_file(huge, "<?xml version=\"1.0\"?>\n<!--" +
                             std::string(1100000, 'x') +
                             "-->\n<tt><body/></tt>");
        CHECK(looks_like_ffmpeg_playlist(huge));
#if !defined(_WIN32)
        // Existing non-regular paths are unsafe, not "not a
        // playlist": a FIFO input must be refused, not block.
        std::string fifo = dir + "/fifo.mp4";
        CHECK_EQ(::mkfifo(fifo.c_str(), 0600), 0);
        CHECK(looks_like_ffmpeg_playlist(fifo));
        CHECK(looks_like_ffmpeg_playlist(dir));
        std::error_code ec2;
        fs::create_symlink(fifo, dir + "/fifo-link.mp4", ec2);
        CHECK(!ec2);
        CHECK(looks_like_ffmpeg_playlist(dir + "/fifo-link.mp4"));
#endif
        // Concat entries are checked by content: an MPD
        // disguised as a subtitle entry is refused, as is a
        // caller-supplied "-f concat" spec (no exemption) and
        // explicit dash/hls formats on either side.
        std::string evil_srt = dir + "/evil.srt";
        write_file(evil_srt,
                   "<?xml version=\"1.0\"?>\n<mpd><Period><BaseURL>" +
                       secret + "</BaseURL></Period></mpd>");
        CHECK_THROWS(pp.concat_files({normal, evil_srt},
                                     dir + "/joined2.mp4"));
        CHECK(!fs::exists(dir + "/joined2.mp4"));
        std::string spec = dir + "/spec.txt";
        write_file(spec, "ffconcat version 1.0\nfile '" + secret + "'\n");
        CHECK_THROWS(pp.real_run_ffmpeg(
            {{spec, {"-f", "concat", "-safe", "0"}}},
            {{dir + "/spec-out.mp4", {"-c", "copy"}}}));
        CHECK_THROWS(pp.real_run_ffmpeg(
            {{pad_mpd, {"-f", "dash"}}},
            {{dir + "/dash-out.mp4", {"-c", "copy"}}}));
        CHECK_THROWS(pp.run_ffmpeg(normal, dir + "/hls-out.mp4",
                                   {"-f", "hls"}));
        CHECK_THROWS(pp.run_ffmpeg(normal, dir + "/out.m3u8",
                                   {"-c", "copy"}));
        CHECK(!fs::exists(dir + "/spec-out.mp4"));
    }

    // ---- security: playlist detection evasions ----
    {
        std::string dir = tmpdir("playlist_evasion");
        std::string pad(9000, ' ');
        auto check = [&](const std::string& name,
                         const std::string& content, bool want) {
            std::string p = dir + "/" + name;
            write_file(p, content);
            CHECK_EQ(looks_like_ffmpeg_playlist(p), want);
        };
        // Leading whitespace/BOM past the first read chunk must
        // not hide the playlist behind it.
        check("ws_mpd.mp4", pad + "<MPD></MPD>", true);
        check("bom_ws_mpd.mp4", "\xef\xbb\xbf" + pad + "<MPD></MPD>",
              true);
        check("ws_bom_mpd.mp4", pad + "\xef\xbb\xbf<MPD></MPD>", true);
        check("ws_m3u.mp4", pad + "#EXTM3U\nseg.ts\n", true);
        check("ws_concat.mp4", pad + "ffconcat version 1.0\n", true);
        check("ws_sdp.mp4", pad + "v=0\nm=video 5004 RTP/AVP 96\n",
              true);
        // SDP without the v=0 line (ffmpeg's probe accepts the
        // o=/s=/c=/m= body), and v=0 with trailing blanks.
        check("sdp_no_v.mp4",
              "o=- 0 0 IN IP4 127.0.0.1\ns=x\nc=IN IP4 127.0.0.1\n"
              "t=0 0\nm=video 5004 RTP/AVP 96\n",
              true);
        check("sdp_m_c.mp4",
              "m=video 5004 RTP/AVP 96\nc=IN IP4 127.0.0.1\n", true);
        check("sdp_v_space.mp4",
              "v=0 \no=- 0 0 IN IP4 127.0.0.1\ns=x\n"
              "c=IN IP4 127.0.0.1\nm=video 5004 RTP/AVP 96\n",
              true);
        // Ordinary text starting with a field-like line is not
        // SDP without the m=/c= combination.
        check("field_text.mp4", "s=hello\nplain text\n", false);
        // SDP padding: the probe scans its whole 1 MiB
        // buffer, so a= lines must not hide the m=/c= body
        // however many of them there are (40 hid it from the
        // old 32-line scan), a single long a= line must not
        // hide it across a chunk boundary, and an SDP-shaped
        // head still undecided at the cap is refused.
        for (int pad_lines : {31, 32, 33, 40, 1000}) {
            std::string content;
            for (int i = 0; i < pad_lines; ++i) content += "a=x:y\n";
            content += "m=video 5004 RTP/AVP 96\n"
                       "c=IN IP4 127.0.0.1\n";
            check("sdp_pad" + std::to_string(pad_lines) + ".mp4",
                  content, true);
        }
        check("sdp_pad_chunk.mp4",
              [] {
                  std::string content;
                  for (int i = 0; i < 2048; ++i) content += "a=x\n";
                  return content;  // exactly one 8192-byte chunk
              }() +
                  "m=video 5004 RTP/AVP 96\nc=IN IP4 127.0.0.1\n",
              true);
        check("sdp_long_a.mp4",
              "a=" + std::string(100000, 'x') +
                  "\nm=video 5004 RTP/AVP 96\nc=IN IP4 127.0.0.1\n",
              true);
        check("sdp_pad_v.mp4",
              [] {
                  std::string content;
                  for (int i = 0; i < 40; ++i) content += "a=x:y\n";
                  return content;
              }() +
                  "v=0\nm=video 5004 RTP/AVP 96\n",
              true);
        {
            std::string content;
            for (int i = 0; i < 200000; ++i) content += "a=x:y\n";
            check("sdp_pad_over_cap.mp4",
                  content +
                      "m=video 5004 RTP/AVP 96\nc=IN IP4 127.0.0.1\n",
                  true);
            check("sdp_run_over_cap.mp4", content, true);
        }
        // Padding without an SDP body is not SDP: m= alone,
        // a= lines ending in junk, one-letter lines.
        check("sdp_pad_m_only.mp4",
              [] {
                  std::string content;
                  for (int i = 0; i < 40; ++i) content += "a=x:y\n";
                  return content;
              }() +
                  "m=video 5004 RTP/AVP 96\n",
              false);
        check("field_then_junk.mp4",
              [] {
                  std::string content;
                  for (int i = 0; i < 100; ++i) content += "a=x\n";
                  return content;
              }() +
                  "hello\n",
              false);
        check("one_letter_lines.mp4", "a\nb\nc\nplain text\n", false);
        // The probe also fires on c=IN IP / a=rtpmap behind
        // junk, comment or blank padding anywhere in its
        // buffer; other c= values and an indented c= do not
        // fire it (measured against ffmpeg).
        check("junk_c.mp4", "hello world\nc=IN IP4 127.0.0.1\n", true);
        check("comment_c.mp4",
              [] {
                  std::string content;
                  for (int i = 0; i < 40; ++i) content += "# note\n";
                  return content;
              }() +
                  "c=IN IP4 127.0.0.1\n",
              true);
        check("blank_c.mp4", "\n\n\nc=IN IP6 ::1\n", true);
        check("junk_pad_c.mp4",
              [] {
                  std::string content;
                  for (int i = 0; i < 50000; ++i) content += "x\n";
                  return content;
              }() +
                  "c=IN IP4 127.0.0.1\n",
              true);
        check("junk_rtpmap.mp4",
              "hello\na=rtpmap:96 H264/90000\n", true);
        check("junk_c_junk.mp4", "hello\nc=zzz\n", false);
        check("indented_c.mp4", "hello\n c=IN IP4 127.0.0.1\n",
              false);
        // Long ordinary text stays allowed: a subtitle past
        // the cap with no SDP shape in the head, and field-
        // like lines that break into plain text early.
        check("big_subtitle.srt",
              [] {
                  std::string content;
                  for (int i = 0; i < 40000; ++i)
                      content += "1\n00:00:01,000 --> 00:00:02,000\n"
                                 "hello world\n\n";
                  return content;
              }(),
              false);
        check("big_field_text.mp4",
              "s=hello\n" +
                  [] {
                      std::string content;
                      for (int i = 0; i < 60000; ++i)
                          content += "plain subtitle text\n";
                      return content;
                  }(),
              false);
        check("utf8_subtitle.srt",
              "1\n00:00:01,000 --> 00:00:02,000\n"
              "\xe3\x81\x93\xe3\x82\x93\xe3\x81\xab\xe3\x81\xa1"
              "\xe3\x81\xaf\n",
              false);
        // '<' + text + SDP body: a fake <tt> root routed
        // around the raw SDP scan while ffmpeg's probe
        // still reached the RTP endpoints, so the raw scan
        // now applies unconditionally (a genuine TTML
        // mentioning an SDP line is refused too).
        check("ttml_c_text.ttml",
              "<?xml version=\"1.0\"?>\n<tt><body><p>\n"
              "c=IN IP4 127.0.0.1\n</p></body></tt>",
              true);
        check("fake_tt_sdp.mp4",
              "<tt>\nv=0\no=- 0 0 IN IP4 127.0.0.1\ns=x\n"
              "c=IN IP4 127.0.0.1\nm=video 5004 RTP/AVP 96\n",
              true);
        // Padding past the cap is undecidable and refused, even
        // with nothing after it; a short all-whitespace file and
        // padded ordinary content are not playlists.
        check("huge_ws_mpd.mp4",
              std::string(1100000, ' ') + "<MPD></MPD>", true);
        check("huge_ws_only.mp4", std::string(1100000, ' '), true);
        check("ws_only.mp4", pad, false);
        check("ws_text.mp4", pad + "plain subtitle text\n", false);
        check("ws_ttml.ttml", pad + "<tt><body/></tt>", false);
        // A "]>" inside a DOCTYPE internal-subset comment or PI
        // must not end the DOCTYPE early and hide the root.
        check("doctype_comment.mp4",
              "<!DOCTYPE MPD [ <!-- ]> --> ]><MPD></MPD>", true);
        check("doctype_pi.mp4",
              "<!DOCTYPE MPD [ <?pi ]> ?> ]><MPD></MPD>", true);
        check("doctype_comment_ttml.ttml",
              "<!DOCTYPE tt [ <!-- ]> --> ]><tt><body/></tt>", false);
        check("doctype_pi_ttml.ttml",
              "<!DOCTYPE tt [ <?pi \"]>\" ?> ]><tt><body/></tt>", false);
        // A bare '<' as the last byte of the first 8192-byte
        // chunk must not decide the file: the next chunk
        // completes it into <MPD>. Same for every partial
        // prolog prefix split across the boundary ("<!",
        // "<!-", "<?", "<!doctyp", a split UTF-8 BOM, a
        // UTF-16 '<' at the chunk tail), and the TTML forms
        // must stay allowed once the next chunk arrives.
        check("bare_lt_mpd.mp4", std::string(8191, ' ') + "<MPD></MPD>",
              true);
        check("bare_lt_tt.ttml", std::string(8191, ' ') + "<tt></tt>",
              false);
        check("lt_m_mpd.mp4", std::string(8190, ' ') + "<MPD></MPD>",
              true);
        check("split_comment_mpd.mp4",
              std::string(8190, ' ') + "<!--x--><MPD></MPD>", true);
        check("split_comment_tt.ttml",
              std::string(8190, ' ') + "<!--x--><tt></tt>", false);
        check("split_comment2_mpd.mp4",
              std::string(8189, ' ') + "<!--x--><MPD></MPD>", true);
        check("split_pi_mpd.mp4",
              std::string(8190, ' ') + "<?xml?><MPD></MPD>", true);
        check("split_doctype_mpd.mp4",
              std::string(8185, ' ') + "<!DOCTYPE MPD><MPD></MPD>",
              true);
        check("split_bom_mpd.mp4",
              std::string(8191, ' ') + "\xef\xbb\xbf<MPD></MPD>", true);
        check("split_bom2_mpd.mp4",
              std::string(8190, ' ') + "\xef\xbb\xbf<MPD></MPD>", true);
        {
            std::string pi = "<?xml version=\"1.0\"?>";
            check("prolog_bare_lt_mpd.mp4",
                  pi + std::string(8191 - pi.size(), ' ') +
                      "<MPD></MPD>",
                  true);
            std::string utf16 = "\xff\xfe";
            for (int k = 0; k < 4094; ++k)
                utf16.append(" \0", 2);
            const char tail[] = "<\0M\0P\0D\0>\0<\0/\0M\0P\0D\0>\0";
            utf16.append(tail, sizeof(tail) - 1);
            check("utf16_bare_lt_mpd.mp4", utf16, true);
        }
        // A file that really ends at the bare '<' (or has a
        // non-name byte after it) is not a playlist.
        check("bare_lt_eof.mp4", std::string(8191, ' ') + "<", false);
        check("bare_lt_only.mp4", "<", false);
        check("lt_space.mp4", "< not-xml", false);
        // Binary prefix hiding an SDP body from the text
        // checks: ffmpeg's probe scans 1 MiB and reaches
        // the RTP endpoints, so the raw scan must too.
        {
            std::string sdp =
                "\nv=0\no=- 0 0 IN IP4 127.0.0.1\ns=x\n"
                "c=IN IP4 127.0.0.1\nm=video 5004 RTP/AVP 96\n";
            std::string bin(9000, '\x01');
            check("bin_sdp.mp4", bin + sdp, true);
            check("bin_sdp_far.mp4",
                  std::string(512 * 1024, '\x02') + sdp, true);
            check("lt_bin_sdp.mp4", "<" + bin + sdp, true);
            check("bom_bin_sdp.mp4",
                  std::string("\xff\xfe", 2) + bin + sdp, true);
            check("bin_no_sdp.mp4", std::string(200000, '\x03'),
                  false);
            check("bin_m_only.mp4",
                  bin + "\nm=video 5004 RTP/AVP 96\n", false);
        }

        PpYdl ydl = make_ydl();
        FakeRunner fake;
        FFmpegPostProcessor pp(&ydl, fake.as_runner());

        // Relative concat entries: the file checked (CWD-relative)
        // must be the file the spec symlink points at, not
        // <spec dir>/<entry>. The nested copy is an MPD that must
        // never be opened; the checked copy is benign.
        std::string base = tmpdir("concat_relative");
        fs::create_directories(base + "/downloads/downloads");
        write_file(base + "/downloads/a.m4a", "benign-media");
        write_file(base + "/downloads/downloads/a.m4a",
                   "<MPD><Period/></MPD>");
        std::error_code ec;
        fs::path old_cwd = fs::current_path(ec);
        CHECK(!ec);
        fs::current_path(base, ec);
        CHECK(!ec);
        pp.concat_files({"downloads/a.m4a", "downloads/a.m4a"},
                        "downloads/joined.m4a");
        CHECK(fs::exists(base + "/downloads/joined.m4a"));
        CHECK_EQ(fake.last_concat_targets.size(), 2u);
        for (const auto& t : fake.last_concat_targets)
            CHECK_EQ(t, base + "/downloads/a.m4a");
        // And when the CWD-relative entry itself is the MPD, the
        // concat is refused even though the nested copy is benign.
        write_file(base + "/downloads/a.m4a", "<MPD><Period/></MPD>");
        write_file(base + "/downloads/downloads/a.m4a", "benign-media");
        CHECK_THROWS(pp.concat_files(
            {"downloads/a.m4a", "downloads/a.m4a"},
            "downloads/joined2.m4a"));
        CHECK(!fs::exists(base + "/downloads/joined2.m4a"));
        fs::current_path(old_cwd, ec);
        CHECK(!ec);

        // real_run refuses a symlink input even when its target
        // is ordinary media, and the single-file concat move
        // refuses playlist/symlink inputs instead of renaming
        // them onto the output unchecked.
        std::string normal = dir + "/normal.mp4";
        write_file(normal, "fake-mp4-data");
        fs::create_symlink(normal, dir + "/link.mp4", ec);
        CHECK(!ec);
        size_t calls_before = fake.calls.size();
        CHECK_THROWS(pp.run_ffmpeg(dir + "/link.mp4",
                                   dir + "/link-out.mp4",
                                   {"-c", "copy"}));
        CHECK_EQ(fake.calls.size(), calls_before);
        FFmpegConcatPP concat_pp(&ydl, false, fake.as_runner());
        std::string evil = dir + "/evil.mp4";
        write_file(evil, pad + "<MPD></MPD>");
        CHECK_THROWS(concat_pp.concat_files_checked(
            {evil}, dir + "/single-out.mp4"));
        CHECK(!fs::exists(dir + "/single-out.mp4"));
        CHECK_THROWS(concat_pp.concat_files_checked(
            {dir + "/link.mp4"}, dir + "/single-out2.mp4"));
        CHECK(!fs::exists(dir + "/single-out2.mp4"));
        CHECK(fs::is_symlink(dir + "/link.mp4"));
    }

    // ---- security: write_text_file hardlink/FIFO/symlink ----
    {
        // chapter_opts writes through write_text_file to a
        // predictable name: planted hardlink/FIFO/symlink targets
        // must be refused without truncating or blocking.
        std::string dir = tmpdir("write_text_guard");
        std::vector<Value> chapters = {parse_json(
            R"({"start_time":0,"end_time":5,"title":"C1"})")};
        // Normal write, then overwrite of a regular file.
        std::string meta = dir + "/v.meta";
        auto opts = FFmpegMetadataPP::chapter_opts(chapters, meta);
        CHECK(has_pair(opts, "-map_metadata", "1"));
        CHECK(read_file(meta).rfind(";FFMETADATA1", 0) == 0);
        FFmpegMetadataPP::chapter_opts(chapters, meta);
        CHECK(read_file(meta).find("[CHAPTER]") != std::string::npos);

        std::string victim = dir + "/victim.txt";
        write_file(victim, "keep-me");
        std::error_code ec;
        fs::create_hard_link(victim, dir + "/hard.meta", ec);
        CHECK(!ec);
        CHECK_THROWS(
            FFmpegMetadataPP::chapter_opts(chapters, dir + "/hard.meta"));
        CHECK_EQ(read_file(victim), "keep-me");

        fs::create_symlink(victim, dir + "/link.meta", ec);
        CHECK(!ec);
        CHECK_THROWS(
            FFmpegMetadataPP::chapter_opts(chapters, dir + "/link.meta"));
        CHECK_EQ(read_file(victim), "keep-me");
#if !defined(_WIN32)
        CHECK_EQ(::mkfifo((dir + "/fifo.meta").c_str(), 0600), 0);
        // Must throw, not block forever opening the FIFO.
        CHECK_THROWS(
            FFmpegMetadataPP::chapter_opts(chapters, dir + "/fifo.meta"));
#endif
    }


    {
        // max_filesize bounds library conversion: -fs limit+1
        // is passed and an over-limit output (fake writes 11
        // bytes, limit 10) is rejected, not renamed into place.
        std::string dir = tmpdir("pp_max_filesize");
        std::string in = dir + "/in.mp4";
        write_file(in, "input");
        PpYdl ydl = make_ydl();
        ydl.params = Value::object({{"max_filesize", Value(10)}});
        FakeRunner fake;
        FFmpegPostProcessor pp(&ydl, fake.as_runner());
        CHECK_THROWS(pp.run_ffmpeg(in, dir + "/out.mp4", {"-c", "copy"}));
        CHECK(!fs::exists(dir + "/out.mp4"));
        bool saw_fs = false;
        for (const auto& call : fake.calls)
            for (size_t i = 0; i + 1 < call.size(); ++i)
                if (call[i] == "-fs" && call[i + 1] == "11") saw_fs = true;
        CHECK(saw_fs);
        // A limit covering the output converts as before, and
        // a string limit is honoured too.
        PpYdl ydl2 = make_ydl();
        ydl2.params = Value::object({{"max_filesize", Value("11")}});
        FakeRunner fake2;
        FFmpegPostProcessor pp2(&ydl2, fake2.as_runner());
        pp2.run_ffmpeg(in, dir + "/ok.mp4", {"-c", "copy"});
        CHECK_EQ(read_file(dir + "/ok.mp4"), "fake-output");
    }

    return test_finish("pp_ffmpeg");
}
