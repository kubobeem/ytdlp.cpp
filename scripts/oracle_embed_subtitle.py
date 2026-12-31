"""Oracle: upstream FFmpegEmbedSubtitlePP decision matrix (pinned yt-dlp).

run_ffmpeg_multiple_files is stubbed to capture opts; no ffmpeg runs,
no network. Subtitle/media files are empty fixtures in a temp dir.
Usage: python3 oracle_embed_subtitle.py <upstream-checkout>
"""
import json
import os
import sys
import tempfile

sys.path.insert(0, sys.argv[1])
from yt_dlp.postprocessor.ffmpeg import FFmpegEmbedSubtitlePP  # noqa: E402


class FakeYDL:
    params = {}

    def to_screen(self, msg, *a, **k):
        pass

    def report_warning(self, msg, *a, **k):
        pass

    def to_console_title(self, *a, **k):
        pass

    def evaluate_outtmpl(self, *a, **k):
        return ""


def run_case(tmp, ext, subs, already=False):
    """subs: list of (lang, sub_ext, name_or_None, exists)"""
    media = os.path.join(tmp, f"v.{ext}")
    open(media, "w").close()
    requested = {}
    for i, (lang, sub_ext, name, exists) in enumerate(subs):
        path = os.path.join(tmp, f"s{i}.{lang}.{sub_ext}")
        if exists:
            open(path, "w").close()
        elif os.path.exists(path):
            os.remove(path)
        entry = {"filepath": path, "ext": sub_ext}
        if name is not None:
            entry["name"] = name
        requested[lang] = entry
    pp = FFmpegEmbedSubtitlePP(FakeYDL(), already_have_subtitle=already)
    msgs, warns, calls = [], [], []
    pp.to_screen = lambda m, *a, **k: msgs.append(m)
    pp.report_warning = lambda m, *a, **k: warns.append(m)

    def fake_run(input_files, out, opts):
        calls.append({"inputs": [os.path.basename(p) for p in input_files],
                      "opts": list(opts)})
        open(out, "w").close()

    pp.run_ffmpeg_multiple_files = fake_run
    info = {"filepath": media, "ext": ext, "vcodec": "avc1", "acodec": "aac",
            "requested_subtitles": requested}
    delete, _ = pp.run(info)
    return {"msgs": msgs, "warns": warns, "calls": calls,
            "delete": [os.path.basename(p) for p in delete]}


def main():
    out = {}
    with tempfile.TemporaryDirectory() as tmp:
        # container x sub_ext decision matrix, single en sub with name
        for ext in ["mp4", "mov", "m4a", "webm", "mkv", "mka",
                    "avi", "mp3", "MP4", ""]:
            for sub_ext in ["vtt", "srt", "ass", "ssa", "json", "json3",
                            "srv3", "ttml", "lrc"]:
                out[f"{ext or '(empty)'}/{sub_ext}"] = run_case(
                    tmp, ext, [("en", sub_ext, "English", True)])
        # mixed: webm vtt+srt+ass, mp4 ass+ass (warn-once), json+json
        out["webm/mixed"] = run_case(tmp, "webm", [
            ("en", "vtt", "English", True), ("ja", "srt", "Japanese", True),
            ("de", "ass", None, True)])
        out["mp4/ass+ass"] = run_case(tmp, "mp4", [
            ("en", "ass", None, True), ("ja", "ass", None, True)])
        out["mkv/json+json"] = run_case(tmp, "mkv", [
            ("en", "json", None, True), ("ja", "json", None, True)])
        out["mkv/missing+present"] = run_case(tmp, "mkv", [
            ("en", "vtt", None, False), ("ja", "vtt", "Japanese", True)])
        out["mkv/already_have"] = run_case(
            tmp, "mkv", [("en", "vtt", None, True)], already=True)
        out["mkv/no-name-empty-name"] = run_case(tmp, "mkv", [
            ("en", "vtt", None, True), ("ja", "vtt", "", True)])
        # language tags
        for lang in ["en", "en-US", "EN", "ja", "fi", "fil", "zh-Hans",
                     "pt-BR", "es-419", "und", "zxx", "yue", "tl", "iw",
                     "in", "nb", "nn", "sr-Latn", "x-klingon", "e",
                     "english", "en_US"]:
            out[f"lang/{lang}"] = run_case(
                tmp, "mkv", [(lang, "vtt", None, True)])
        # name with argv-hostile content (stays one argv element)
        out["name/hostile"] = run_case(tmp, "mkv", [
            ("en", "vtt", "-metadata:s:s:0 language=hax\ntitle=x", True)])
    print(json.dumps(out, indent=1, ensure_ascii=False))


if __name__ == "__main__":
    main()
