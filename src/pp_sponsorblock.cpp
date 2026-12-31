// Port of yt_dlp/postprocessor/sponsorblock.py. See the header.
#include "pp_sponsorblock.hpp"

#include <cmath>
#include <limits>

namespace ytdlp {

const std::vector<std::pair<std::string, std::string>>& SponsorBlockPP::poi_categories() {
    static const std::vector<std::pair<std::string, std::string>> kPoi = {
        {"poi_highlight", "Highlight"},
    };
    return kPoi;
}

const std::vector<std::pair<std::string, std::string>>& SponsorBlockPP::non_skippable_categories() {
    static const std::vector<std::pair<std::string, std::string>> kNonSkip = {
        {"poi_highlight", "Highlight"},
        {"chapter", "Chapter"},
    };
    return kNonSkip;
}

const std::vector<std::pair<std::string, std::string>>& SponsorBlockPP::categories() {
    static const std::vector<std::pair<std::string, std::string>> kCats = {
        {"sponsor", "Sponsor"},
        {"intro", "Intermission/Intro Animation"},
        {"outro", "Endcards/Credits"},
        {"selfpromo", "Unpaid/Self Promotion"},
        {"preview", "Preview/Recap"},
        {"filler", "Filler Tangent"},
        {"interaction", "Interaction Reminder"},
        {"music_offtopic", "Non-Music Section"},
        {"hook", "Hook/Greetings"},
        {"poi_highlight", "Highlight"},
        {"chapter", "Chapter"},
    };
    return kCats;
}

const std::vector<std::pair<std::string, std::string>>& SponsorBlockPP::extractors() {
    static const std::vector<std::pair<std::string, std::string>> kExt = {
        {"Youtube", "YouTube"},
    };
    return kExt;
}

namespace {
std::string lookup(const std::vector<std::pair<std::string, std::string>>& table,
                   const std::string& key) {
    for (const auto& kv : table) {
        if (kv.first == key) return kv.second;
    }
    return "";
}
bool in_table(const std::vector<std::pair<std::string, std::string>>& table,
              const std::string& key) {
    return !lookup(table, key).empty();
}
}  // namespace

SponsorBlockPP::SponsorBlockPP(PpYdl* ydl, std::vector<std::string> cats, std::string api)
    : PostProcessor(ydl, "SponsorBlock"), api_url_(std::move(api)) {
    if (cats.empty()) {
        for (const auto& kv : categories()) categories_.push_back(kv.first);
    } else {
        categories_ = std::move(cats);
    }
    if (api_url_.rfind("http://", 0) != 0 && api_url_.rfind("https://", 0) != 0) {
        api_url_ = "https://" + api_url_;
    }
    while (api_url_.size() > 8 && api_url_.back() == '/')
        api_url_.pop_back();
}

std::string SponsorBlockPP::segments_url(const std::string& video_id,
                                         const std::string& service) const {
    std::string hash = sha256_hex(video_id);
    Value cats = Value::array({});
    for (const auto& c : categories_) cats.as_array().push_back(Value(c));
    Value actions = Value::array({Value("skip"), Value("poi"), Value("chapter")});
    return api_url_ + "/api/skipSegments/" + hash.substr(0, 4) + "?" +
           url_encode({
               {"service", service},
               {"categories", cats.dump()},
               {"actionTypes", actions.dump()},
           });
}

std::vector<SponsorBlockPP::Segment> SponsorBlockPP::get_sponsor_segments(
    const std::string& video_id, const std::string& service) {
    std::optional<Value> data = download_json(segments_url(video_id, service));
    std::vector<Segment> out;
    if (!data) return out;  // expected HTTP error (404): no segments
    // Fail-closed on a malformed / oversized reply: silently
    // treating it as "no segments" would skip a requested
    // removal. Caps bound the hash-prefix bucket scan and the
    // chapter list a hostile API can make us build.
    constexpr size_t kMaxBucketEntries = 8192;
    constexpr size_t kMaxSegments = 10000;
    if (!data->is_array() || data->as_array().size() > kMaxBucketEntries)
        throw PostProcessingError(
            "SponsorBlock API returned an invalid or oversized reply");
    for (const auto& d : data->as_array()) {
        if (!d.is_object()) continue;
        if (d.get_string("videoID") != video_id) continue;
        const Value* segs = d.find("segments");
        if (!segs || !segs->is_array() ||
            segs->as_array().size() > kMaxSegments)
            throw PostProcessingError(
                "SponsorBlock API returned an invalid or oversized "
                "segment list");
        for (const auto& s : segs->as_array()) {
            if (!s.is_object()) continue;
            const Value* segment = s.find("segment");
            // as_number() on a non-number Value silently yields 0, so
            // check the types (and finiteness) before trusting them:
            // a malformed API reply must not become a (0, 0) segment.
            if (!segment || !segment->is_array() || segment->as_array().size() < 2 ||
                !segment->as_array()[0].is_number() || !segment->as_array()[1].is_number() ||
                !std::isfinite(segment->as_array()[0].as_number()) ||
                !std::isfinite(segment->as_array()[1].as_number())) {
                continue;
            }
            Segment seg;
            seg.start = segment->as_array()[0].as_number();
            seg.end = segment->as_array()[1].as_number();
            // Bounded times: a segment past ~11 days cannot be a
            // real chapter and would poison duration arithmetic.
            if (seg.start < -86400 || seg.end > 1000000) continue;
            seg.category = s.get_string("category");
            // Only requested, known categories (the API is asked
            // for exactly these; anything else is not trusted).
            bool requested = false;
            for (const auto& c : categories_)
                if (c == seg.category) requested = true;
            if (!requested || !in_table(categories(), seg.category))
                continue;
            seg.description = s.get_string("description");
            if (seg.description.size() > 4096)
                seg.description.resize(4096);
            seg.action_type = s.get_string("actionType");
            if (seg.action_type != "skip" &&
                seg.action_type != "poi" &&
                seg.action_type != "chapter")
                continue;
            const Value* vd = s.find("videoDuration");
            if (vd && vd->is_number() && std::isfinite(vd->as_number()) &&
                vd->as_number() > 0) {
                seg.video_duration = vd->as_number();
            }
            out.push_back(seg);
        }
        return out;
    }
    return out;
}

std::vector<Value> SponsorBlockPP::sponsor_chapters_from_segments(
    const std::vector<Segment>& segments, std::optional<double> duration) {
    // A non-positive / non-finite duration cannot be used for the
    // mismatch filter; treat it as unknown rather than rejecting
    // every segment against it.
    if (duration && (!std::isfinite(*duration) || *duration <= 0)) duration.reset();
    std::vector<Segment> matched;
    size_t duration_rejected = 0;
    for (Segment s : segments) {
        // Unknown category: Python dies with KeyError in
        // to_chapter (CATEGORIES[cat]), losing every segment.
        // Drop just this one; it cannot be titled or marked.
        if (!in_table(categories(), s.category)) continue;
        // duration_filter (mutates the segment's start/end in place).
        if (!std::isfinite(s.start) || !std::isfinite(s.end)) continue;
        if (s.start == 0 && s.end == 0) continue;  // entire video
        if (s.end < 0) continue;                   // entirely before the video
        if (s.start <= 1) s.start = 0;             // also clamps negative starts
        if (in_table(poi_categories(), s.category)) s.end += 1;
        if (duration && *duration - s.end <= 1) s.end = *duration;
        if (s.end < s.start) continue;  // inverted segment
        double diff = 0;
        if (s.video_duration && duration && std::isfinite(*s.video_duration) &&
            *s.video_duration > 0) {
            diff = std::fabs(*duration - *s.video_duration);
        }
        // Zero-length segments (end == start) must not divide by
        // zero: their ratio is unbounded unless the durations match.
        double len = s.end - s.start;
        double ratio = len > 0 ? diff / len
                               : (diff == 0 ? 0 : std::numeric_limits<double>::infinity());
        if (!(diff < 1 || (diff < 5 && ratio < 0.05))) {
            ++duration_rejected;
            continue;
        }
        matched.push_back(s);
    }
    // Only duration mismatches earn the warning; segments dropped as
    // whole-video / malformed / inverted are not evidence of an old
    // version of the video.
    if (duration_rejected > 0) {
        report_warning("Some SponsorBlock segments are from a video of different duration, "
                       "maybe from an old version of this video");
    }
    std::vector<Value> chapters;
    for (const auto& s : matched) {
        std::string title = s.category == "chapter" ? s.description : lookup(categories(), s.category);
        Value chapter = Value::object({
            {"start_time", Value(s.start)},
            {"end_time", Value(s.end)},
            {"category", Value(s.category)},
            {"title", Value(title)},
            {"type", Value(s.action_type)},
            {"_categories",
             Value::array({Value::array(
                 {Value(s.category), Value(s.start), Value(s.end), Value(title)})})},
        });
        chapters.push_back(std::move(chapter));
    }
    if (chapters.empty()) {
        to_screen("No matching segments were found in the SponsorBlock database");
    } else {
        to_screen("Found " + std::to_string(chapters.size()) +
                  " segments in the SponsorBlock database");
    }
    return chapters;
}

std::pair<std::vector<std::string>, Value> SponsorBlockPP::run_impl(Value info) {
    std::string extractor = info.get_string("extractor_key");
    std::string service = lookup(extractors(), extractor);
    if (service.empty()) {
        to_screen("SponsorBlock is not supported for " + extractor);
        return {{}, std::move(info)};
    }
    to_screen("Fetching SponsorBlock segments");
    std::optional<double> duration;
    const Value* d = info.find("duration");
    if (d && d->is_number()) duration = d->as_number();
    std::vector<Segment> segments =
        get_sponsor_segments(info.get_string("id"), service);
    std::vector<Value> chapters = sponsor_chapters_from_segments(segments, duration);
    info.set("sponsorblock_chapters", Value(std::move(chapters)));
    return {{}, std::move(info)};
}

}  // namespace ytdlp
