// Port of yt_dlp/postprocessor/modify_chapters.py. See the header.
#include "pp_modify_chapters.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <limits>
#include <queue>
#include <regex>
#include <stdexcept>
#include <sys/stat.h>
#include <unordered_set>

#include "pp_ffmpeg.hpp"  // looks_like_ffmpeg_playlist, claim_temp_file
#include "pp_sponsorblock.hpp"
#include "process_runner.hpp"

namespace ytdlp {
namespace {

constexpr double kTinyChapterDuration = 1;

double ch_start(const Value& c) { return c.get_number("start_time"); }
double ch_end(const Value& c) { return c.get_number("end_time"); }
bool ch_has(const Value& c, const std::string& k) { return c.find(k) != nullptr; }
bool ch_remove(const Value& c) { return ch_has(c, "remove"); }

// Chapters come from extractor info dicts (site data). A non-object
// entry or a non-numeric/NaN start/end used to flow into the heap
// ordering and ffmpeg concat spec as garbage; reject it up front.
// (Value::as_array() on a non-array is a null deref, so every
// _categories access below is type-checked too.)
void validate_chapters(const std::vector<Value>& chapters, const char* what) {
    for (size_t i = 0; i < chapters.size(); ++i) {
        const Value& c = chapters[i];
        if (!c.is_object())
            throw PostProcessingError(std::string(what) + " chapter " +
                                      std::to_string(i) + " is not an object");
        const Value* start = c.find("start_time");
        const Value* end = c.find("end_time");
        // A remove range may end at +inf: parse_chapters turns
        // "*10-" / "*10-inf" into (10, inf), and Python cuts with
        // it fine. Every other chapter (normal/sponsor) must be
        // finite, and NaN / -inf are never valid.
        bool end_ok = end && end->is_number() &&
                      (std::isfinite(end->as_number()) ||
                       (ch_remove(c) &&
                        end->as_number() ==
                            std::numeric_limits<double>::infinity()));
        if (!start || !start->is_number() || !std::isfinite(start->as_number()) ||
            !end_ok)
            throw PostProcessingError(std::string(what) + " chapter " +
                                      std::to_string(i) +
                                      " has no numeric start/end time");
        if (end->as_number() < start->as_number())
            throw PostProcessingError(std::string(what) + " chapter " +
                                      std::to_string(i) +
                                      " ends before it starts");
        if (const Value* cats = c.find("_categories");
            cats && !cats->is_array())
            throw PostProcessingError(std::string(what) + " chapter " +
                                      std::to_string(i) +
                                      " has non-array _categories");
    }
}

std::string fmt6(double v) {
    char buf[64];
    std::snprintf(buf, sizeof buf, "%.6f", v);
    return buf;
}

// orderedSet of strings (dedup, order kept), O(N) via a hash set of
// views into `items` (the generic ordered_set is O(N^2)).
std::vector<std::string> ordered_strings(const std::vector<std::string>& items) {
    std::vector<std::string> out;
    out.reserve(items.size());
    std::unordered_set<std::string_view> seen;
    seen.reserve(items.size() * 2);
    for (const auto& item : items) {
        if (seen.insert(item).second) out.push_back(item);
    }
    return out;
}

}  // namespace

ModifyChaptersPP::ModifyChaptersPP(PpYdl* ydl, std::vector<std::string> remove_chapters_patterns,
                                   std::vector<std::string> remove_sponsor_segments,
                                   std::vector<std::pair<double, double>> remove_ranges,
                                   std::string sponsorblock_chapter_title, bool force_keyframes,
                                   FfmpegRunner runner)
    : PostProcessor(ydl, "ModifyChapters"),
      ranges_to_remove_(std::move(remove_ranges)),
      sponsorblock_chapter_title_(std::move(sponsorblock_chapter_title)),
      force_keyframes_(force_keyframes),
      runner_(std::move(runner)) {
    remove_chapters_patterns_.reserve(remove_chapters_patterns.size());
    for (const auto& p : remove_chapters_patterns) {
        try {
            remove_chapters_patterns_.emplace_back(p);
        } catch (const std::regex_error& e) {
            throw PostProcessingError(
                "Invalid --remove-chapters pattern: " + std::string(e.what()));
        } catch (const std::invalid_argument& e) {
            throw PostProcessingError(
                "Invalid --remove-chapters pattern: " + std::string(e.what()));
        }
    }
    // Python stores remove_ranges in a set: duplicates collapse.
    // Keep first-seen order (deterministic, unlike a set) and
    // reject ranges Python would turn into garbage chapters
    // (inverted, NaN, non-finite start) at construction, like an
    // invalid regex. End may be +inf ("*10-"); a negative start
    // is clamped to 0 when the cut is applied.
    {
        std::vector<std::pair<double, double>> deduped;
        for (const auto& [start, end] : ranges_to_remove_) {
            if (!std::isfinite(start) || std::isnan(end) || end < start)
                throw PostProcessingError(
                    "Invalid --remove-chapters time range");
            bool seen = false;
            for (const auto& r : deduped) {
                if (r.first == start && r.second == end) seen = true;
            }
            if (!seen) deduped.emplace_back(start, end);
        }
        ranges_to_remove_ = std::move(deduped);
    }
    // NON_SKIPPABLE_CATEGORIES keys are excluded from removal.
    for (const auto& s : remove_sponsor_segments) {
        bool non_skippable = false;
        for (const auto& kv : SponsorBlockPP::non_skippable_categories()) {
            if (kv.first == s) non_skippable = true;
        }
        if (!non_skippable) remove_sponsor_segments_.push_back(s);
    }
}

std::optional<bool> ModifyChaptersPP::duration_mismatch(std::optional<double> d1,
                                                        std::optional<double> d2,
                                                        double tolerance) {
    if (!d1 || !d2 || *d1 == 0 || *d2 == 0) return std::nullopt;
    return std::fabs(*d1 - *d2) > tolerance;
}

std::string ModifyChaptersPP::quote_for_ffmpeg(const std::string& s) {
    // ffmpeg.py _quote_for_ffmpeg, verbatim.
    std::string str = s;
    size_t pos = 0;
    while ((pos = str.find("'", pos)) != std::string::npos) {
        str.replace(pos, 1, "'\\''");
        pos += 4;
    }
    // Replace "'''" with "'" (the second replace in Python).
    pos = 0;
    while ((pos = str.find("'''", pos)) != std::string::npos) {
        str.replace(pos, 3, "'");
        pos += 1;
    }
    if (!str.empty() && str[0] == '\'') str = str.substr(1);
    else str = "'" + str;
    if (!str.empty() && str.back() == '\'') str = str.substr(0, str.size() - 1);
    else str = str + "'";
    return str;
}

std::string ModifyChaptersPP::ffmpeg_filename_argument(const std::string& file) {
    // ffmpeg.py _ffmpeg_filename_argument: 'file:' prefix for plain
    // paths. On MSYS2 the path itself is converted to Windows
    // form first (child_native_path): a native ffmpeg.exe cannot
    // open "file:/tmp/Title [id].mp4" -- the runtime's argv
    // conversion leaves space/bracket paths unconverted.
    std::string path = file.rfind("file:", 0) == 0 ? file.substr(5) : file;
    return "file:" + child_native_path(path);
}

std::vector<ConcatOpts> ModifyChaptersPP::make_concat_opts(
    const std::vector<Value>& chapters_to_remove, double duration) const {
    // Python assumes cuts arrive merged, sorted and inside
    // [0, duration]; anything else becomes a garbage concat spec
    // (negative outpoint, zero-length chunk, inpoint past EOF).
    // Normalize defensively: clamp to [0, duration], drop empty /
    // out-of-file intervals, sort, and merge overlapping or
    // touching cuts. Well-formed input is unchanged.
    if (!std::isfinite(duration) || duration <= 0)
        throw PostProcessingError("Invalid duration for chapter removal");
    validate_chapters(chapters_to_remove, "cut");
    std::vector<std::pair<double, double>> cuts;
    for (const auto& s : chapters_to_remove) {
        double start = std::max(0.0, ch_start(s));
        double end = std::min(duration, ch_end(s));  // +inf end clamps
        if (end > start) cuts.emplace_back(start, end);
    }
    std::sort(cuts.begin(), cuts.end());
    std::vector<std::pair<double, double>> merged;
    for (const auto& cut : cuts) {
        if (!merged.empty() && cut.first <= merged.back().second) {
            merged.back().second = std::max(merged.back().second, cut.second);
        } else {
            merged.push_back(cut);
        }
    }
    std::vector<ConcatOpts> opts(1);
    for (const auto& [start, end] : merged) {
        if (start == 0) {
            opts.back()["inpoint"] = fmt6(end);
            continue;
        }
        opts.back()["outpoint"] = fmt6(start);
        if (end < duration) {
            opts.push_back(ConcatOpts{{"inpoint", fmt6(end)}});
        }
    }
    return opts;
}

std::pair<std::vector<Value>, std::vector<Value>> ModifyChaptersPP::mark_chapters_to_remove(
    std::vector<Value> chapters, std::vector<Value> sponsor_chapters) {
    validate_chapters(chapters, "chapter");
    validate_chapters(sponsor_chapters, "sponsor");
    if (!remove_chapters_patterns_.empty()) {
        bool warn_no_chapter = true;
        if (chapters.empty()) {
            to_screen("Chapter information is unavailable");
            warn_no_chapter = false;
        }
        for (auto& c : chapters) {
            std::string title = c.get_string("title");
            for (const auto& re : remove_chapters_patterns_) {
                std::map<std::string, std::string> g;
                if (re.search(title, g)) {
                    c.set("remove", Value(true));
                    warn_no_chapter = false;
                    break;
                }
            }
        }
        if (warn_no_chapter) to_screen("There are no chapters matching the regex");
    }

    if (!remove_sponsor_segments_.empty()) {
        bool warn_no_chapter = true;
        if (sponsor_chapters.empty()) {
            to_screen("SponsorBlock information is unavailable");
            warn_no_chapter = false;
        }
        for (auto& c : sponsor_chapters) {
            std::string cat = c.get_string("category");
            for (const auto& s : remove_sponsor_segments_) {
                if (cat == s) {
                    c.set("remove", Value(true));
                    warn_no_chapter = false;
                    break;
                }
            }
        }
        if (warn_no_chapter) to_screen("There are no matching SponsorBlock chapters");
    }

    for (const auto& [start, end] : ranges_to_remove_) {
        Value c = Value::object({
            {"start_time", Value(start)},
            {"end_time", Value(end)},
            {"category", Value("manually_removed")},
            {"_categories",
             Value::array({Value::array(
                 {Value("manually_removed"), Value(start), Value(end),
                  Value("Manually removed")})})},
            {"remove", Value(true)},
        });
        sponsor_chapters.push_back(std::move(c));
    }
    return {std::move(chapters), std::move(sponsor_chapters)};
}

std::pair<std::vector<Value>, std::vector<Value>>
ModifyChaptersPP::remove_marked_arrange_sponsors(std::vector<Value> chapters) {
    validate_chapters(chapters, "chapter");
    // Empty cuts remove nothing: Python keeps them, which splits
    // chapters and later forces a whole-file concat for a no-op
    // (e.g. a zero-length sponsor segment marked for removal).
    // A cut starting before 0 is clamped to the file start; one
    // ending at or before 0 is dropped with the empty ones.
    {
        std::vector<Value> kept;
        kept.reserve(chapters.size());
        for (auto& c : chapters) {
            if (ch_remove(c)) {
                if (ch_end(c) <= 0 || ch_end(c) == ch_start(c)) continue;
                if (ch_start(c) < 0) {
                    c.set("start_time", Value(0));
                    if (Value* cats = c.find("_categories");
                        cats && cats->is_array()) {
                        for (auto& cat : cats->as_array()) {
                            if (cat.is_array() && cat.as_array().size() >= 2 &&
                                cat.as_array()[1].is_number() &&
                                cat.as_array()[1].as_number() < 0)
                                cat.as_array()[1] = Value(0);
                        }
                    }
                }
            }
            kept.push_back(std::move(c));
        }
        chapters = std::move(kept);
    }
    std::vector<Value> cuts;
    std::vector<Value> new_chapters;
    new_chapters.reserve(chapters.size());

    auto append_cut = [&](Value& c) -> size_t {
        // c must have 'remove'.
        if (!cuts.empty() && ch_end(cuts.back()) >= ch_start(c)) {
            cuts.back().set("end_time",
                            Value(std::max(ch_end(cuts.back()), ch_end(c))));
        } else {
            cuts.push_back(c);
        }
        return cuts.size() - 1;
    };

    std::function<double(Value&)> excess_duration = [&](Value& c) {
        double excess = 0;
        const Value* cut_idx_v = c.find("cut_idx");
        size_t cut_idx = cuts.size();
        if (cut_idx_v && cut_idx_v->is_number() &&
            std::isfinite(cut_idx_v->as_number()) &&
            cut_idx_v->as_number() >= 0 &&
            cut_idx_v->as_number() < (double)cuts.size())
            cut_idx = static_cast<size_t>(cut_idx_v->as_number());
        c.erase("cut_idx");
        while (cut_idx < cuts.size()) {
            const Value& cut = cuts[cut_idx];
            if (ch_start(cut) >= ch_end(c)) break;
            if (ch_end(cut) > ch_start(c)) {
                excess += std::min(ch_end(cut), ch_end(c));
                excess -= std::max(ch_start(cut), ch_start(c));
            }
            ++cut_idx;
        }
        return excess;
    };

    std::function<void(Value&)> append_chapter = [&](Value& c) {
        double length = ch_end(c) - ch_start(c) - excess_duration(c);
        if (length <= 0) return;  // completely covered by cuts/sponsors
        double start = new_chapters.empty() ? 0 : ch_end(new_chapters.back());
        c.set("start_time", Value(start));
        c.set("end_time", Value(start + length));
        new_chapters.push_back(c);
    };

    struct HeapItem {
        double start;
        size_t index;
        Value chapter;
    };
    struct Greater {
        bool operator()(const HeapItem& a, const HeapItem& b) const {
            if (a.start != b.start) return a.start > b.start;
            return a.index > b.index;
        }
    };
    std::priority_queue<HeapItem, std::vector<HeapItem>, Greater> pq;
    for (size_t i = 0; i < chapters.size(); ++i) {
        double start = ch_start(chapters[i]);
        pq.push(HeapItem{start, i, std::move(chapters[i])});
    }
    if (pq.empty()) return {remove_tiny_rename_sponsors(std::move(new_chapters)), cuts};

    HeapItem cur_item = pq.top();
    pq.pop();
    size_t cur_i = cur_item.index;
    Value cur_chapter = cur_item.chapter;

    while (!pq.empty()) {
        HeapItem item = pq.top();
        pq.pop();
        size_t i = item.index;
        Value c = item.chapter;

        if (ch_end(cur_chapter) <= ch_start(c)) {
            if (ch_remove(cur_chapter)) append_cut(cur_chapter);
            else append_chapter(cur_chapter);
            cur_i = i;
            cur_chapter = c;
            continue;
        }

        if (ch_remove(cur_chapter)) {
            if (ch_remove(c)) {
                cur_chapter.set("end_time",
                                Value(std::max(ch_end(cur_chapter), ch_end(c))));
            } else if (ch_end(cur_chapter) < ch_end(c)) {
                c.set("start_time", Value(ch_end(cur_chapter)));
                c.set("_was_cut", Value(true));
                pq.push(HeapItem{ch_start(c), i, c});
            }
        } else if (ch_remove(c)) {
            cur_chapter.set("_was_cut", Value(true));
            if (ch_end(cur_chapter) <= ch_end(c)) {
                cur_chapter.set("end_time", Value(ch_start(c)));
                append_chapter(cur_chapter);
                cur_i = i;
                cur_chapter = c;
                continue;
            }
            if (ch_has(cur_chapter, "_categories")) {
                Value after_c = cur_chapter.shallow_copy();
                after_c.set("start_time", Value(ch_end(c)));
                after_c.set("_categories", Value::array({}));
                std::vector<Value> cur_cats;
                std::vector<Value> after_cats;
                const Value* cats = cur_chapter.find("_categories");
                if (cats && cats->is_array()) {
                    for (const auto& cat : cats->as_array()) {
                        if (!cat.is_array()) continue;
                        const Value::Array& t = cat.as_array();
                        if (t.size() >= 3 && t[1].as_number() < ch_start(c)) cur_cats.push_back(cat);
                        if (t.size() >= 3 && t[2].as_number() > ch_end(c)) after_cats.push_back(cat);
                    }
                }
                after_c.set("_categories", Value(std::move(after_cats)));
                cur_chapter.set("_categories", Value(std::move(cur_cats)));
                const Value* cur_cats_v = cur_chapter.find("_categories");
                const Value* after_cats_v = after_c.find("_categories");
                bool differ = !cur_cats_v || !after_cats_v ||
                              *cur_cats_v != *after_cats_v;
                if (differ) {
                    pq.push(HeapItem{ch_start(after_c), cur_i, after_c});
                    cur_chapter.set("end_time", Value(ch_start(c)));
                    append_chapter(cur_chapter);
                    cur_i = i;
                    cur_chapter = c;
                    continue;
                }
            }
            // setdefault(): append_cut() always runs; the index is
            // stored only when 'cut_idx' is absent.
            size_t idx = append_cut(c);
            if (!ch_has(cur_chapter, "cut_idx")) {
                cur_chapter.set("cut_idx", Value(static_cast<double>(idx)));
            }
        } else if (ch_has(cur_chapter, "_categories") && !ch_has(c, "_categories")) {
            if (ch_end(cur_chapter) < ch_end(c)) {
                c.set("start_time", Value(ch_end(cur_chapter)));
                c.set("_was_cut", Value(true));
                pq.push(HeapItem{ch_start(c), i, c});
            }
        } else {
            // (normal, sponsor) and (sponsor, sponsor)
            cur_chapter.set("_was_cut", Value(true));
            c.set("_was_cut", Value(true));
            if (ch_end(cur_chapter) > ch_end(c)) {
                Value after_c = cur_chapter.deep_copy();
                after_c.set("start_time", Value(ch_end(c)));
                pq.push(HeapItem{ch_start(after_c), cur_i, after_c});
            } else if (ch_end(c) > ch_end(cur_chapter)) {
                Value after_cur = c.deep_copy();
                after_cur.set("start_time", Value(ch_end(cur_chapter)));
                pq.push(HeapItem{ch_start(after_cur), cur_i, after_cur});
                c.set("end_time", Value(ch_end(cur_chapter)));
            }
            if (ch_has(cur_chapter, "_categories")) {
                Value merged = Value::array({});
                const Value* a = cur_chapter.find("_categories");
                const Value* b = c.find("_categories");
                if (a && a->is_array())
                    for (const auto& x : a->as_array()) merged.as_array().push_back(x);
                if (b && b->is_array())
                    for (const auto& x : b->as_array()) merged.as_array().push_back(x);
                c.set("_categories", std::move(merged));
            }
            if (ch_has(cur_chapter, "cut_idx")) {
                c.set("cut_idx", *cur_chapter.find("cut_idx"));
            }
            cur_chapter.set("end_time", Value(ch_start(c)));
            append_chapter(cur_chapter);
            cur_i = i;
            cur_chapter = c;
        }
    }
    if (ch_remove(cur_chapter)) append_cut(cur_chapter);
    else append_chapter(cur_chapter);
    return {remove_tiny_rename_sponsors(std::move(new_chapters)), cuts};
}

std::vector<Value> ModifyChaptersPP::remove_tiny_rename_sponsors(std::vector<Value> chapters) {
    std::vector<Value> new_chapters;
    for (size_t i = 0; i < chapters.size(); ++i) {
        Value& c = chapters[i];
        if ((ch_has(c, "_was_cut") || ch_has(c, "_categories")) &&
            ch_end(c) - ch_start(c) < kTinyChapterDuration) {
            if (new_chapters.empty()) {
                if (i < chapters.size() - 1) {
                    chapters[i + 1].set("start_time", Value(ch_start(c)));
                    continue;
                }
            } else {
                Value& old_c = new_chapters.back();
                if (i < chapters.size() - 1) {
                    Value& next_c = chapters[i + 1];
                    // Not a typo: key names in old_c and next_c differ.
                    bool prev_is_sponsor = ch_has(old_c, "categories");
                    bool next_is_sponsor = ch_has(next_c, "_categories");
                    if ((!ch_has(c, "_categories") && prev_is_sponsor && !next_is_sponsor) ||
                        (ch_has(c, "_categories") && !prev_is_sponsor && next_is_sponsor)) {
                        next_c.set("start_time", Value(ch_start(c)));
                        continue;
                    }
                }
                old_c.set("end_time", Value(ch_end(c)));
                continue;
            }
        }
        c.erase("_was_cut");
        const Value* cats_v = c.find("_categories");
        std::vector<Value> cats;
        if (cats_v && cats_v->is_array()) {
            cats = cats_v->as_array();
            c.erase("_categories");
        } else if (cats_v) {
            c.erase("_categories");
        }
        if (!cats.empty()) {
            // Smallest category (by duration) names the chapter.
            const Value* smallest = &cats[0];
            double smallest_len = 0;
            for (const auto& cat : cats) {
                if (!cat.is_array()) continue;
                const Value::Array& t = cat.as_array();
                double len = t.size() >= 3 && t[1].is_number() && t[2].is_number()
                                 ? t[2].as_number() - t[1].as_number()
                                 : 0;
                if (&cat == &cats[0] || len < smallest_len) {
                    smallest = &cat;
                    smallest_len = len;
                }
            }
            static const Value::Array kEmpty;
            const Value::Array& t =
                smallest->is_array() ? smallest->as_array() : kEmpty;
            std::string category = t.size() > 0 && t[0].is_string() ? t[0].as_string() : "";
            std::string category_name = t.size() > 3 && t[3].is_string() ? t[3].as_string() : "";
            std::vector<std::string> cat_list, name_list;
            for (const auto& cat : cats) {
                if (!cat.is_array()) continue;
                const Value::Array& ct = cat.as_array();
                if (ct.size() > 0 && ct[0].is_string()) cat_list.push_back(ct[0].as_string());
                if (ct.size() > 3 && ct[3].is_string()) name_list.push_back(ct[3].as_string());
            }
            Value cat_arr = Value::array({});
            for (const auto& s : ordered_strings(cat_list)) cat_arr.as_array().push_back(Value(s));
            Value name_arr = Value::array({});
            for (const auto& s : ordered_strings(name_list)) name_arr.as_array().push_back(Value(s));
            c.set("category", Value(category));
            c.set("categories", std::move(cat_arr));
            c.set("name", Value(category_name));
            c.set("category_names", std::move(name_arr));
            std::string title;
            if (ydl_ && ydl_->evaluate_outtmpl) {
                title = ydl_->evaluate_outtmpl(sponsorblock_chapter_title_, c.shallow_copy());
            } else {
                title = sponsorblock_chapter_title_;
            }
            c.set("title", Value(title));
            if (!new_chapters.empty() && ch_has(new_chapters.back(), "categories") &&
                new_chapters.back().get_string("title") == title) {
                new_chapters.back().set("end_time", Value(ch_end(c)));
                continue;
            }
        }
        new_chapters.push_back(c);
    }
    return new_chapters;
}

std::string ModifyChaptersPP::remove_chapters(const std::string& filename,
                                              const std::vector<Value>& ranges_to_cut,
                                              const std::vector<ConcatOpts>& concat_opts,
                                              bool force_keyframes_flag) {
    // The main file is probed for duration before this, but
    // subtitle files reach the concat demuxer unprobed: a
    // playlist/manifest disguised as a subtitle (or a planted
    // symlink/non-regular file) must be refused here, for every
    // file this is called on.
    if (unsafe_existing_file(filename) ||
        looks_like_ffmpeg_playlist(filename)) {
        throw PostProcessingError(
            "Refusing to remove chapters from a playlist/manifest "
            "or non-regular file: " +
            filename);
    }
    std::string in_file = filename;
    ClaimedTempFile out_tmp = claim_temp_file(in_file, "temp");
    if (out_tmp.path.empty())
        throw PostProcessingError("Unable to create a temporary file for: " +
                                  filename);
    std::string out_file = out_tmp.path;
    if (force_keyframes_flag) {
        std::vector<double> timestamps;
        timestamps.reserve(ranges_to_cut.size() * 2);
        for (const auto& c : ranges_to_cut) {
            timestamps.push_back(ch_start(c));
            timestamps.push_back(ch_end(c));
        }
        // sort+unique (was an O(N^2) ordered dedup; ffmpeg wants
        // sorted keyframe timestamps anyway).
        std::sort(timestamps.begin(), timestamps.end());
        timestamps.erase(
            std::unique(timestamps.begin(), timestamps.end()),
            timestamps.end());
        // Only finite in-file timestamps: a cut may end at +inf
        // ("*10-") or start before 0, neither is a keyframe time.
        timestamps.erase(
            std::remove_if(timestamps.begin(), timestamps.end(),
                           [](double t) { return !std::isfinite(t) || t <= 0; }),
            timestamps.end());
        if (runner_.force_keyframes) {
            in_file = runner_.force_keyframes(in_file, timestamps);
        }
    }
    to_screen("Removing chapters from " + filename);
    std::vector<std::string> in_files(concat_opts.size(), in_file);
    try {
        if (runner_.concat_files)
            runner_.concat_files(in_files, out_file, concat_opts);
    } catch (...) {
        // Don't leave a partial temp output (or the keyframed temp
        // input) behind on failure; the original file is untouched.
        std::error_code ec;
        std::filesystem::remove(out_file, ec);
        if (in_file != filename) delete_downloaded_files({in_file});
        throw;
    }
    if (in_file != filename) {
        delete_downloaded_files({in_file});
    }
    // The claimed temp starts empty: if the concat step did not
    // actually write it, swapping it in would destroy the
    // original.
    {
        std::error_code ec;
        auto size = std::filesystem::file_size(out_file, ec);
        if (ec || size == 0 || unsafe_existing_file(out_file)) {
            std::filesystem::remove(out_file, ec);
            throw PostProcessingError(
                "Chapter removal produced no output for: " + filename);
        }
    }
    return out_file;
}

std::optional<double> ModifyChaptersPP::get_real_video_duration_opt(
    const std::string& filepath) {
    if (runner_.real_duration) return runner_.real_duration(filepath);
    return std::nullopt;
}

double ModifyChaptersPP::get_real_video_duration(const std::string& filepath, bool fatal) {
    std::optional<double> d = get_real_video_duration_opt(filepath);
    if (!d || *d == 0) {
        if (fatal) throw PostProcessingError("Unable to determine video duration");
        return 0;
    }
    return *d;
}

void ModifyChaptersPP::fixup_chapters(Value& info) {
    Value* chapters = info.find("chapters");
    if (!chapters || !chapters->is_array() || chapters->as_array().empty()) return;
    Value& last = chapters->as_array().back();
    // Upstream: `if last_chapter and not last_chapter.get('end_time')`
    // -- a present-but-0/None end_time is also filled in.
    const Value* end = last.find("end_time");
    if (!end || !end->is_number() || end->as_number() == 0) {
        last.set("end_time", Value(get_real_video_duration(info.get_string("filepath"))));
    }
}

std::vector<std::string> ModifyChaptersPP::get_supported_subs(const Value& info) {
    static const std::vector<std::string> kSupported = {"srt", "vtt", "ass", "lrc"};
    std::vector<std::string> out;
    const Value* subs = info.find("requested_subtitles");
    if (!subs || !subs->is_object()) return out;
    for (const auto& [lang, sub] : subs->as_object()) {
        (void)lang;
        if (!sub.is_object()) continue;
        std::string sub_file = sub.get_string("filepath");
        if (sub_file.empty() || !std::filesystem::exists(sub_file)) continue;
        std::string ext = sub.get_string("ext");
        bool ok = false;
        for (const auto& e : kSupported) {
            if (e == ext) ok = true;
        }
        if (!ok) {
            report_warning("Cannot remove chapters from external " + ext +
                           " subtitles; \"" + sub_file + "\" is now out of sync");
            continue;
        }
        out.push_back(sub_file);
    }
    return out;
}

std::pair<std::vector<std::string>, Value> ModifyChaptersPP::run_impl(Value info) {
    // _restrict_to(images=False)
    const Value* vc = info.find("vcodec");
    const Value* ac = info.find("acodec");
    std::string format_type;
    if (!vc || !vc->is_string() || vc->as_string() != "none") format_type = "video";
    else if (ac && ac->is_string() && ac->as_string() != "none") format_type = "audio";
    else format_type = "images";
    if (format_type == "images") {
        to_screen("Skipping images");
        return {{}, std::move(info)};
    }

    fixup_chapters(info);
    Value chapters_v = info.find("chapters") ? info.find("chapters")->deep_copy()
                                             : Value::array({});
    Value sponsor_v = info.find("sponsorblock_chapters")
                          ? info.find("sponsorblock_chapters")->deep_copy()
                          : Value::array({});
    auto [chapters, sponsor_chapters] = mark_chapters_to_remove(
        chapters_v.as_array(), sponsor_v.as_array());
    if (chapters.empty() && sponsor_chapters.empty()) return {{}, std::move(info)};

    double real_duration = get_real_video_duration(info.get_string("filepath"));
    if (chapters.empty()) {
        std::optional<double> dur;
        const Value* d = info.find("duration");
        if (d && d->is_number()) dur = d->as_number();
        double end = dur ? *dur : real_duration;
        chapters.push_back(Value::object({
            {"start_time", Value(0)},
            {"end_time", Value(end)},
            {"title", Value(info.get_string("title"))},
        }));
    }

    std::vector<Value> all;
    all.reserve(chapters.size() + sponsor_chapters.size());
    for (auto& c : chapters) all.push_back(std::move(c));
    for (auto& s : sponsor_chapters) all.push_back(std::move(s));
    auto [new_chapters, cuts] = remove_marked_arrange_sponsors(std::move(all));
    info.set("chapters", Value(std::move(new_chapters)));
    if (cuts.empty()) return {{}, std::move(info)};

    const Value* chapters_now = info.find("chapters");
    if (!chapters_now || !chapters_now->is_array() || chapters_now->as_array().empty()) {
        report_warning("You have requested to remove the entire video, which is not possible");
        return {{}, std::move(info)};
    }

    // Cuts that clamp away entirely (empty, or wholly outside the
    // real file) remove nothing: skip the concat instead of
    // re-writing the whole file, and leave duration untouched
    // like the no-cuts path above.
    std::vector<ConcatOpts> concat_opts = make_concat_opts(cuts, real_duration);
    if (concat_opts.size() == 1 && concat_opts[0].empty())
        return {{}, std::move(info)};

    std::optional<double> original_duration;
    const Value* d = info.find("duration");
    if (d && d->is_number()) original_duration = d->as_number();
    info.set("duration", Value(ch_end(chapters_now->as_array().back())));
    if (duration_mismatch(real_duration, original_duration, 1).value_or(false)) {
        if (!duration_mismatch(real_duration, info.get_number("duration")).value_or(false)) {
            to_screen("Skipping " + pp_key() + " since the video appears to be already cut");
            return {{}, std::move(info)};
        }
        if (!info.get_bool("__real_download", false)) {
            throw PostProcessingError("Cannot cut video since the real and expected durations "
                                      "mismatch. Different chapters may have already been removed");
        }
        write_debug("Expected and actual durations mismatch");
    }

    std::string dbg;
    for (const auto& c : concat_opts) {
        if (!dbg.empty()) dbg += ", ";
        dbg += c.count("inpoint") ? c.at("inpoint") : "0.000000";
        dbg += "-";
        dbg += c.count("outpoint") ? c.at("outpoint") : "inf";
    }
    write_debug("Concat spec = " + dbg);

    std::vector<std::pair<std::string, std::string>> in_out;
    in_out.emplace_back(info.get_string("filepath"),
                        remove_chapters(info.get_string("filepath"), cuts, concat_opts,
                                        force_keyframes_));
    for (const auto& sub : get_supported_subs(info)) {
        in_out.emplace_back(sub, remove_chapters(sub, cuts, concat_opts, false));
    }

    std::vector<std::string> files_to_remove;
    // Swap each original with its cut version. If any rename fails
    // (missing temp output, cross-device, permissions), roll back
    // every file already swapped so the user is never left with a
    // mix of cut video and uncut subtitles, or with the original
    // stranded under the .uncut name.
    struct Swapped {
        std::string in_file;
        std::string out_file;
        std::string uncut_file;
    };
    std::vector<Swapped> swapped;
    auto rollback = [&]() {
        for (auto it = swapped.rbegin(); it != swapped.rend(); ++it) {
            std::error_code ec;
            // Current in_file is the cut version; move it back to
            // the temp name, then restore the original.
            std::filesystem::rename(it->in_file, it->out_file, ec);
            ec.clear();
            std::filesystem::rename(it->uncut_file, it->in_file, ec);
        }
    };
    for (const auto& [in_file, out_file] : in_out) {
        struct stat st {};
        double mtime = 0;
        if (::stat(in_file.c_str(), &st) == 0) mtime = static_cast<double>(st.st_mtime);
        ClaimedTempFile uncut_tmp = claim_temp_file(in_file, "uncut");
        if (uncut_tmp.path.empty()) {
            rollback();
            throw PostProcessingError(
                "Unable to create a temporary file for: " + in_file);
        }
        std::string uncut_file = uncut_tmp.path;
        std::error_code ec;
        std::filesystem::rename(in_file, uncut_file, ec);
        if (ec) {
            rollback();
            throw PostProcessingError("Cannot rename " + in_file + " to " +
                                      uncut_file + ": " + ec.message());
        }
        std::filesystem::rename(out_file, in_file, ec);
        if (ec) {
            // Restore this file's original before rolling back the rest.
            std::error_code ec2;
            std::filesystem::rename(uncut_file, in_file, ec2);
            rollback();
            throw PostProcessingError("Cannot rename " + out_file + " to " +
                                      in_file + ": " + ec.message());
        }
        swapped.push_back({in_file, out_file, uncut_file});
        try_utime(in_file, mtime, mtime);
        files_to_remove.push_back(uncut_file);
    }
    return {files_to_remove, std::move(info)};
}

}  // namespace ytdlp
