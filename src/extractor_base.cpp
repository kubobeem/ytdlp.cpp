#include "extractor_base.hpp"

#include <algorithm>
#include <cctype>
#include <mutex>
#include <unordered_map>

#include "cookies.hpp"
#include "extractor_manifests.hpp"
#include "seeded_hash.hpp"
#include "pp_metadataparser.hpp"  // PyRegex

namespace ytdlp {

ManifestDeps ExtractContext::manifest_deps() const {
    ManifestDeps d;
    d.fetch = fetch;
    d.warn = warn;
    d.budget = shared_manifest_budget();
    const Value* v = params.find("dynamic_mpd");
    if (v && v->is_bool()) d.dynamic_mpd = v->as_bool();
    const Value* ig = params.find("ignore_no_formats_error");
    if (ig && ig->is_bool()) d.ignore_no_formats_error = ig->as_bool();
    return d;
}

namespace {

ManifestDeps deps_from_ctx(const ExtractContext& ctx) {
    return ctx.manifest_deps();
}

// The caller's opts, with the context's budget filled in when
// the caller did not supply one of its own.
M3u8Opts opts_with_budget(const ExtractContext& ctx, const M3u8Opts& opts) {
    M3u8Opts o = opts;
    if (!o.budget) o.budget = ctx.shared_manifest_budget();
    return o;
}

}  // namespace

std::optional<std::string> ExtractContext::webpage(
    const std::string& url, const std::optional<std::string>& video_id,
    bool fatal, const std::optional<std::string>& errnote,
    const std::map<std::string, std::string>& query,
    const std::map<std::string, std::string>& headers) const {
    return download_webpage(fetch, url, video_id, errnote, fatal, std::nullopt, headers,
                            query);
}

std::optional<Value> ExtractContext::json(
    const std::string& url, const std::optional<std::string>& video_id,
    bool fatal, const std::optional<std::string>& errnote,
    const std::map<std::string, std::string>& query,
    const std::map<std::string, std::string>& headers) const {
    return download_json(fetch, url, video_id, errnote, fatal, std::nullopt,
                         headers, query, nullptr, warn);
}

std::optional<std::string> ExtractContext::xml(
    const std::string& url, const std::optional<std::string>& video_id,
    bool fatal, const std::optional<std::string>& errnote) const {
    // Explicit shared budget + warn: without them this
    // depended on an ambient budget being installed, and
    // with none the fetch was uncharged and unwarned.
    return download_xml(fetch, url, video_id, errnote, fatal,
                        std::nullopt, {}, {},
                        shared_manifest_budget(), warn);
}

std::vector<Value> ExtractContext::m3u8_formats(
    const std::string& url, const std::optional<std::string>& video_id,
    const M3u8Opts& opts) const {
    return extract_m3u8_formats(fetch, url, video_id,
                                opts_with_budget(*this, opts), std::nullopt,
                                std::nullopt, {}, {}, warn);
}

std::pair<std::vector<Value>, Value> ExtractContext::m3u8_formats_and_subtitles(
    const std::string& url, const std::optional<std::string>& video_id,
    const M3u8Opts& opts) const {
    return extract_m3u8_formats_and_subtitles(
        fetch, url, video_id, opts_with_budget(*this, opts), std::nullopt,
        std::nullopt, {}, {}, warn);
}

std::vector<Value> ExtractContext::mpd_formats(
    const std::string& url, const std::optional<std::string>& video_id,
    const ManifestOpts& opts) const {
    return extract_mpd_formats(fetch, url, video_id, deps_from_ctx(*this), opts);
}

std::pair<std::vector<Value>, Value> ExtractContext::mpd_formats_and_subtitles(
    const std::string& url, const std::optional<std::string>& video_id,
    const ManifestOpts& opts) const {
    return extract_mpd_formats_and_subtitles(fetch, url, video_id, deps_from_ctx(*this),
                                             opts);
}

std::vector<Value> ExtractContext::smil_formats(
    const std::string& url, const std::optional<std::string>& video_id,
    const ManifestOpts& opts) const {
    return extract_smil_formats(fetch, url, video_id, deps_from_ctx(*this), opts);
}

Value ExtractContext::smil_info(const std::string& url,
                                const std::optional<std::string>& video_id,
                                const ManifestOpts& opts) const {
    return extract_smil_info(fetch, url, video_id, deps_from_ctx(*this), opts);
}

std::vector<Value> ExtractContext::f4m_formats(
    const std::string& url, const std::optional<std::string>& video_id,
    const ManifestOpts& opts) const {
    return extract_f4m_formats(fetch, url, video_id, deps_from_ctx(*this), opts);
}

std::vector<Value> ExtractContext::ism_formats(
    const std::string& url, const std::optional<std::string>& video_id,
    const ManifestOpts& opts) const {
    return extract_ism_formats(fetch, url, video_id, deps_from_ctx(*this), opts);
}

std::vector<Value> ExtractContext::akamai_formats(
    const std::string& url, const std::optional<std::string>& video_id,
    const std::map<std::string, std::string>& hosts, const ManifestOpts& opts) const {
    return extract_akamai_formats(fetch, url, video_id, deps_from_ctx(*this), hosts, opts);
}

std::vector<Value> ExtractContext::wowza_formats(
    const std::string& url, const std::optional<std::string>& video_id,
    const std::string& m3u8_entry_protocol,
    const std::vector<std::string>& skip_protocols) const {
    return extract_wowza_formats(fetch, url, video_id, deps_from_ctx(*this),
                                 m3u8_entry_protocol, skip_protocols);
}

std::vector<Value> ExtractContext::html5_entries(
    const std::string& base_url, const std::string& webpage,
    const std::optional<std::string>& video_id, const ManifestOpts& opts) const {
    return parse_html5_media_entries(base_url, webpage, video_id, deps_from_ctx(*this),
                                     opts);
}

std::optional<Value> ExtractContext::search(
    const std::vector<std::string>& patterns,
    const std::optional<std::string>& text, const std::string& name,
    const SearchOpts& opts) const {
    SearchOpts o = opts;
    if (!o.warn) o.warn = warn;
    return search_regex(patterns, text, name, o);
}

std::optional<std::string> ExtractContext::search_group(
    const std::vector<std::string>& patterns,
    const std::optional<std::string>& text, const std::string& name,
    const std::string& group, const SearchOpts& opts) const {
    SearchOpts o = opts;
    if (!o.warn) o.warn = warn;
    auto v = search_regex_group(patterns, text, name, group, o);
    if (!v || !v->is_string()) return std::nullopt;
    return v->as_string();
}

ExtractContext make_context(const WebpageFetcher& fetch, const Value& params,
                            WarnFn2 warn, ScreenFn screen) {
    ExtractContext ctx;
    ctx.fetch = fetch;
    ctx.params = params;
    ctx.warn = warn;
    ctx.screen = screen;
    // The JWPlayer callbacks share the context's one manifest
    // budget: a page with many sources, each expanding a
    // manifest, draws from a single pool.  The budget object is
    // the context's own, so reset_manifest_budget() (in place)
    // is visible through these captures too.
    ManifestBudgetPtr budget = ctx.shared_manifest_budget();
    ctx.manifests.m3u8 = [fetch, warn, budget](
                             const std::string& url,
                             const std::optional<std::string>& video_id,
                             const std::optional<std::string>& m3u8_id) {
        M3u8Opts opts;
        opts.fatal = false;
        opts.m3u8_id = m3u8_id;
        opts.budget = budget;
        return extract_m3u8_formats_and_subtitles(fetch, url, video_id, opts,
                                                  std::nullopt, std::nullopt, {}, {}, warn);
    };
    // Same fatal=False wiring for MPD and SMIL (JWPlayer path in Python).
    ctx.manifests.mpd = [fetch, warn, budget](
                            const std::string& url,
                            const std::optional<std::string>& video_id,
                            const std::optional<std::string>& mpd_id) {
        ManifestDeps deps;
        deps.fetch = fetch;
        deps.warn = warn;
        deps.budget = budget;
        ManifestOpts opts;
        opts.fatal = false;
        opts.mpd_id = mpd_id;
        return extract_mpd_formats_and_subtitles(fetch, url, video_id, deps, opts);
    };
    ctx.manifests.smil = [fetch, warn, budget](
                             const std::string& url,
                             const std::optional<std::string>& video_id,
                             const std::optional<std::string>&) {
        ManifestDeps deps;
        deps.fetch = fetch;
        deps.warn = warn;
        deps.budget = budget;
        ManifestOpts opts;
        opts.fatal = false;
        return extract_smil_formats_and_subtitles(fetch, url, video_id, deps, opts);
    };
    return ctx;
}

void attach_cookie_jar(ExtractContext& ctx,
                       std::shared_ptr<YoutubeDLCookieJar> jar) {
    if (!jar) {
        ctx.cookies_for_url = nullptr;
        return;
    }
    ctx.cookies_for_url =
        [jar](const std::string& url)
        -> std::map<std::string, std::string> {
        std::map<std::string, std::string> out;
        for (const Cookie& c : jar->get_cookies_for_url(url))
            if (c.value) out[c.name] = *c.value;
        return out;
    };
}

namespace {

// Longest literal run that every match of `pat` must contain, or
// nullopt when none is safe to require (top-level alternation, or no
// run of >=4 chars outside groups/classes). Used as a prefilter in
// suitable(): dispatch over ~955 extractors otherwise compiles and
// runs every _VALID_URL regex. Validated offline against the Python
// _TESTS urls (3660 matched pairs, 0 false negatives).
std::optional<std::string> required_literal(const std::string& pat) {
    std::vector<std::string> runs;
    std::string cur;
    auto flush = [&]() {
        if (!cur.empty()) runs.push_back(cur);
        cur.clear();
    };
    int depth = 0;
    bool in_class = false;
    for (size_t i = 0; i < pat.size();) {
        char c = pat[i];
        if (c == '\\' && i + 1 < pat.size()) {
            char n = pat[i + 1];
            if (depth == 0 && !in_class &&
                std::string("./-_~%:=@").find(n) != std::string::npos) {
                cur += n;
            } else {
                flush();
            }
            i += 2;
            continue;
        }
        if (in_class) {
            if (c == ']') in_class = false;
            ++i;
            continue;
        }
        if (c == '(') { flush(); ++depth; ++i; continue; }
        if (c == ')') { if (depth > 0) --depth; ++i; continue; }
        if (depth > 0) { ++i; continue; }
        if (c == '[') { flush(); in_class = true; ++i; continue; }
        if (c == '|') return std::nullopt;
        if (c == '?' || c == '*') {
            if (!cur.empty()) cur.pop_back();
            flush(); ++i; continue;
        }
        if (c == '+') { flush(); ++i; continue; }
        if (c == '{') {
            size_t j = pat.find('}', i + 1);
            if (j != std::string::npos && j > i + 1 && pat[i + 1] == '0' &&
                !cur.empty())
                cur.pop_back();
            flush();
            i = (j == std::string::npos ? pat.size() : j + 1);
            continue;
        }
        if (c == '.' || c == '^' || c == '$') { flush(); ++i; continue; }
        cur += c;
        ++i;
    }
    flush();
    std::optional<std::string> best;
    for (const std::string& r : runs) {
        if (r.size() >= 4 && (!best || r.size() > best->size())) best = r;
    }
    if (best) {
        for (char& ch : *best)
            ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    }
    return best;
}

std::optional<std::string> cached_literal(const std::string& pat) {
    static std::mutex mu;
    static std::unordered_map<std::string,
                              std::optional<std::string>,
                              SeededStringHash> cache;
    std::lock_guard<std::mutex> lock(mu);
    auto it = cache.find(pat);
    if (it != cache.end()) return it->second;
    auto lit = required_literal(pat);
    cache.emplace(pat, lit);
    return lit;
}

}  // namespace

bool InfoExtractor::suitable(const std::string& url) const {
    std::string pat = valid_url();
    if (pat.empty()) return false;
    if (auto lit = cached_literal(pat)) {
        bool has_upper = false;
        for (char ch : url)
            if (ch >= 'A' && ch <= 'Z') { has_upper = true; break; }
        if (!has_upper) {
            if (url.find(*lit) == std::string::npos) return false;
        } else {
            std::string lower = url;
            for (char& ch : lower)
                ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
            if (lower.find(*lit) == std::string::npos) return false;
        }
    }
    try {
        auto rx = PyRegex::cached(pat);
        RegexMatch m;
        if (!rx->search_match(url, m)) return false;
        return m.position() == 0;  // re.match: anchored at the start
    } catch (const std::exception&) {
        return false;
    }
}

std::optional<std::string> InfoExtractor::match_id(const std::string& url) const {
    // Python _match_id() is _match_valid_url(url).group('id'): it does
    // NOT consult suitable(), so an extractor whose suitable()
    // override yields to another (PinterestCollection,
    // LinkedInLearningCourse, ...) still reports the id its pattern
    // captures. Unlike Python (which raises), a non-matching URL
    // yields nullopt here.
    try {
        auto [named, groups] = match_valid_url(url);
        auto it = named.find("id");
        if (it != named.end()) return it->second;
    } catch (const std::exception&) {
    }
    return std::nullopt;
}

std::pair<std::map<std::string, std::string>, std::vector<std::string>>
InfoExtractor::match_valid_url(const std::string& url) const {
    std::string pat = valid_url();
    if (pat.empty()) throw UnsupportedError(url);
    auto rx = PyRegex::cached(pat);
    RegexMatch m;
    if (!rx->search_match(url, m) || m.position() != 0) throw UnsupportedError(url);
    std::map<std::string, std::string> named;
    for (const auto& name : rx->group_names()) {
        auto idx = rx->group_index(name);
        if (idx && *idx < m.size() && m[*idx].matched) named[name] = m[*idx].str();
    }
    std::vector<std::string> groups;
    for (size_t i = 0; i < m.size(); ++i) {
        groups.push_back(m[i].matched ? m[i].str() : std::string());
    }
    return {named, groups};
}

// Group registration (defined in extractors_group*.cpp).
void register_group1_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);
void register_group2_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);
void register_group3_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);
void register_group4_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);
void register_group5_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);
void register_group6_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);
void register_group7_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);
void register_group8_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);
void register_group9_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);
void register_group10_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);
void register_group11_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);
void register_group12_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);
void register_group13_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);
void register_group14_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);
void register_group15_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);
void register_group16_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);
void register_group17_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);
void register_group18_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);
void register_group19_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);
void register_group20_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);
void register_group21_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);
void register_group22_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);
void register_group23_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);
void register_group24_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);
void register_group25_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);
void register_group26_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);
void register_group27_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);
void register_group28_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);
void register_group43_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);
void register_group45_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);
void register_group46_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);
void register_group47_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);
void register_group48_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);
void register_group49_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);
void register_group50_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);
void register_group51_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);
void register_group52_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);
void register_group53_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);
void register_group54_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);
void register_group55_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);
void register_group56_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);
void register_group57_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);
void register_group58_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);
void register_group59_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);
void register_group60_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);
void register_group61_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);
void register_group62_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);
void register_group63_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);
void register_group64_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);
void register_group65_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);
void register_group66_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);
void register_group67_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);
void register_group68_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);
void register_group69_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);
void register_group70_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);
void register_group71_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);
void register_group72_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);
void register_youtube_redirect_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);
void register_youtube_search_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);
void register_youtube_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);
void register_roosterteeth_spwn_teachable_teamcoco_wrestleuniverse_amp_anvato_aws_caracoltv_common_daum_go_goplay_naver_reddit_rtp_slideslive_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);
void register_douyutv_francetv_mediaset_onet_patreon_pbs_peertube_pinterest_pluralsight_radiko_redbee_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);
void register_group30_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);
void register_group32_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);
void register_group34_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);
void register_group36_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);
void register_group38_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);
void register_group40_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);
void register_group42_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);
void register_lsm_mailru_mediasite_niconicochannelplus_panopto_rcs_rcti_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);
void register_redgifs_rtvcplay_safari_weibo_wistia_abematv_archiveorg_cbs_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);
void register_rtlnl_fourtube_linkedin_mxplayer_rokfin_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);
void register_stageplus_thechosen_tumblr_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);
void register_tnaflix_amazonminitv_hotstar_ign_iqiyi_iwara_lbry_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);
void register_group29_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);
void register_group31_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);
void register_group33_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);
void register_group35_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);
void register_group37_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);
void register_group39_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);
void register_group41_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);
void register_final45_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);
void register_final47_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);
void register_final49_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);
void register_final51_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);
void register_final53_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);
void register_final55_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);
void register_final57_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);
void register_final59_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);
void register_final111_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);
void register_final115_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);
void register_final117_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);
void register_generic_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);  // Generic, last

const std::vector<std::shared_ptr<InfoExtractor>>& all_extractors() {
    static std::vector<std::shared_ptr<InfoExtractor>> kExtractors = [] {
        std::vector<std::shared_ptr<InfoExtractor>> out;
        register_group1_extractors(out);
        register_group2_extractors(out);
        register_group3_extractors(out);
        register_group4_extractors(out);
        register_group5_extractors(out);
        register_group6_extractors(out);
        register_group7_extractors(out);
        register_group8_extractors(out);
        register_group9_extractors(out);
        register_group10_extractors(out);
        register_group11_extractors(out);
        register_group12_extractors(out);
        register_group13_extractors(out);
        register_group14_extractors(out);
        register_group15_extractors(out);
        register_group16_extractors(out);
        register_group17_extractors(out);
        register_group18_extractors(out);
        register_group19_extractors(out);
        register_group20_extractors(out);
        register_group21_extractors(out);
        register_group22_extractors(out);
        register_group23_extractors(out);
        register_group24_extractors(out);
        register_group25_extractors(out);
        register_group26_extractors(out);
        register_group27_extractors(out);
        register_group28_extractors(out);
        register_group43_extractors(out);
        register_group45_extractors(out);
        register_group46_extractors(out);
        register_group47_extractors(out);
        register_group48_extractors(out);
        register_group49_extractors(out);
        register_group50_extractors(out);
        register_group51_extractors(out);
        register_group52_extractors(out);
        register_group53_extractors(out);
        register_group54_extractors(out);
        register_group55_extractors(out);
        register_group56_extractors(out);
        register_group57_extractors(out);
        register_group58_extractors(out);
        register_group59_extractors(out);
        register_group60_extractors(out);
        register_group61_extractors(out);
        register_group62_extractors(out);
        register_group63_extractors(out);
        register_group64_extractors(out);
        register_group65_extractors(out);
        register_group66_extractors(out);
        register_group67_extractors(out);
        register_group68_extractors(out);
        register_group69_extractors(out);
        register_group70_extractors(out);
        register_group71_extractors(out);
        register_group72_extractors(out);
        register_youtube_redirect_extractors(out);
        register_youtube_search_extractors(out);
        // YoutubeIE after redirect/search (youtu.be+list and search
        // URLs keep their dispatch), well before Generic. Playlist
        // URLs carry no v= so YoutubePlaylist (final117) still wins
        // there; watch?v=..&list=.. goes to Youtube, as upstream
        // (YoutubeTab handles the playlist side, not yet ported).
        register_youtube_extractors(out);
        register_roosterteeth_spwn_teachable_teamcoco_wrestleuniverse_amp_anvato_aws_caracoltv_common_daum_go_goplay_naver_reddit_rtp_slideslive_extractors(out);
        register_douyutv_francetv_mediaset_onet_patreon_pbs_peertube_pinterest_pluralsight_radiko_redbee_extractors(out);
        register_group30_extractors(out);
        register_group32_extractors(out);
        register_group34_extractors(out);
        register_group36_extractors(out);
        register_group38_extractors(out);
        register_group40_extractors(out);
        register_group42_extractors(out);
        register_lsm_mailru_mediasite_niconicochannelplus_panopto_rcs_rcti_extractors(out);
        register_redgifs_rtvcplay_safari_weibo_wistia_abematv_archiveorg_cbs_extractors(out);
        register_rtlnl_fourtube_linkedin_mxplayer_rokfin_extractors(out);
        register_stageplus_thechosen_tumblr_extractors(out);
        register_tnaflix_amazonminitv_hotstar_ign_iqiyi_iwara_lbry_extractors(out);
        register_group29_extractors(out);
        register_group31_extractors(out);
        register_group33_extractors(out);
        register_group35_extractors(out);
        register_group37_extractors(out);
        register_group39_extractors(out);
        register_group41_extractors(out);
        register_final45_extractors(out);
        register_final47_extractors(out);
        register_final49_extractors(out);
        register_final51_extractors(out);
        register_final53_extractors(out);
        register_final55_extractors(out);
        register_final57_extractors(out);
        register_final59_extractors(out);
        register_final111_extractors(out);
        register_final115_extractors(out);
        register_final117_extractors(out);
        register_generic_extractors(out);  // Generic must stay last
        // Integration dedup (2026-12-25): several groups were ported
        // independently (tarball / shared Reimu batches / Marisa final
        // and batches), so the same ie_key can be registered more
        // than once. Keep the first registration (tarball order
        // above is the priority) and drop later duplicates.
        // UnsupportedURL ('.*') must stay after Generic.
        std::vector<std::shared_ptr<InfoExtractor>> deduped;
        std::vector<std::string> seen_keys;
        std::shared_ptr<InfoExtractor> unsupported;
        std::shared_ptr<InfoExtractor> generic;
        for (auto& ie : out) {
            std::string key = ie->ie_key();
            // Case-insensitive: batch117 re-registered 'generic'/'rtp'
            // where tarball/shared already have 'Generic'/'RTP'.
            for (char& c : key)
                c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            if (key == "unsupportedurl") {
                if (!unsupported) unsupported = ie;
                continue;
            }
            if (key == "generic") {
                // Prefer the tarball 'Generic' over batch117
                // 'generic'; either way it goes near the end.
                if (!generic || ie->ie_key() == "Generic") generic = ie;
                continue;
            }
            bool seen = false;
            for (const auto& k : seen_keys) seen |= (k == key);
            if (seen) continue;
            seen_keys.push_back(key);
            deduped.push_back(ie);
        }
        if (generic) deduped.push_back(generic);
        if (unsupported) deduped.push_back(unsupported);
        return deduped;
    }();
    return kExtractors;
}

// ---------- extractor host index ----------
//
// Dispatch (extract_info / find_extractor) used to run suitable()
// over every registered extractor (~1,769) for every URL. Most
// _VALID_URL patterns pin a literal host (youtube\.com, ...), so an
// extractor can only match URLs whose host ends with one of a small
// set of literal domains. extractor_host_keys() extracts that set
// conservatively: anything it cannot prove (optional/alternative
// branches without a domain, negated lookarounds, top-level
// alternation, no literal domain, ...) returns nullopt and the
// extractor stays in the always-checked list. Candidates are merged
// back in registration order, so first-match semantics are unchanged;
// the index only skips extractors that provably cannot match.

namespace {

bool is_label_char(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
           (c >= '0' && c <= '9') || c == '-';
}
bool is_alnum_ascii(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
           (c >= '0' && c <= '9');
}
std::string lower_ascii(std::string s) {
    for (char& c : s)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

// Parse one DNS label at pos: [A-Za-z0-9]([A-Za-z0-9-]*[A-Za-z0-9])?
// Returns the end offset, or npos.
size_t parse_label(const std::string& s, size_t pos, std::string* out) {
    if (pos >= s.size() || !is_alnum_ascii(s[pos])) return std::string::npos;
    size_t i = pos;
    while (i < s.size() && is_label_char(s[i])) ++i;
    while (i > pos && s[i - 1] == '-') --i;  // label may not end in '-'
    if (out) *out = s.substr(pos, i - pos);
    return i;
}

// Parse "(\.label)+" starting at pos (pos points at the backslash).
// Appends ".label.label" to *suffix. Returns end offset or npos when
// there is not at least one escaped-dot label.
size_t parse_dot_labels(const std::string& s, size_t pos, std::string* suffix) {
    size_t i = pos;
    std::string acc;
    while (i + 1 < s.size() && s[i] == '\\' && s[i + 1] == '.') {
        std::string label;
        size_t end = parse_label(s, i + 2, &label);
        if (end == std::string::npos) break;
        acc += '.';
        acc += label;
        i = end;
    }
    if (acc.empty()) return std::string::npos;
    if (suffix) *suffix = acc;
    return i;
}

// Parse a "(?:a|b|...)" / "(?P<name>a|b|...)" group whose
// alternatives are plain labels. Returns end offset (past ')') and
// the alternatives, or npos.
size_t parse_label_alternation(const std::string& s, size_t pos,
                               std::vector<std::string>* alts) {
    size_t i = pos;
    if (s.compare(i, 3, "(?:") == 0) {
        i += 3;
    } else if (s.compare(i, 4, "(?P<") == 0) {
        size_t gt = s.find('>', i + 4);
        if (gt == std::string::npos) return std::string::npos;
        i = gt + 1;
    } else {
        return std::string::npos;
    }
    std::vector<std::string> out;
    while (true) {
        std::string label;
        size_t end = parse_label(s, i, &label);
        if (end == std::string::npos) return std::string::npos;
        out.push_back(label);
        i = end;
        if (i < s.size() && s[i] == '|') {
            ++i;
            continue;
        }
        break;
    }
    if (i >= s.size() || s[i] != ')') return std::string::npos;
    if (alts) *alts = out;
    return i + 1;
}

// Parse a "(?:com|co\.uk|...)" TLD alternation (single alternative
// allowed): each branch is label(\.label)*. Returns end offset and
// the branch strings with real dots, or npos.
size_t parse_tld_alternation(const std::string& s, size_t pos,
                             std::vector<std::string>* alts) {
    if (s.compare(pos, 3, "(?:") != 0) return std::string::npos;
    size_t i = pos + 3;
    std::vector<std::string> out;
    while (true) {
        std::string label;
        size_t end = parse_label(s, i, &label);
        if (end == std::string::npos) return std::string::npos;
        std::string branch = label;
        i = end;
        std::string suffix;
        size_t send = parse_dot_labels(s, i, &suffix);
        if (send != std::string::npos) {
            branch += suffix;
            i = send;
        }
        out.push_back(branch);
        if (i < s.size() && s[i] == '|') {
            ++i;
            continue;
        }
        break;
    }
    if (i >= s.size() || s[i] != ')') return std::string::npos;
    if (alts) *alts = out;
    return i + 1;
}

struct GroupSpan {
    size_t start, end;  // [start, end) including parens
    char quant;         // 0, '?', '*', '+' ('{0,..}' counts as '?')
};

std::vector<GroupSpan> group_spans(const std::string& s) {
    std::vector<GroupSpan> spans;
    std::vector<size_t> stack;
    bool in_class = false;
    for (size_t i = 0; i < s.size();) {
        char c = s[i];
        if (c == '\\') {
            i += 2;
            continue;
        }
        if (in_class) {
            if (c == ']') in_class = false;
            ++i;
            continue;
        }
        if (c == '[') in_class = true;
        if (c == '(') stack.push_back(i);
        if (c == ')' && !stack.empty()) {
            size_t start = stack.back();
            stack.pop_back();
            char q = 0;
            if (i + 1 < s.size()) {
                char n = s[i + 1];
                if (n == '?' || n == '*' || n == '+') {
                    q = n;
                } else if (n == '{') {
                    // {0,...} is optional, {n,...} with n>0 is not.
                    q = (i + 2 < s.size() && s[i + 2] == '0') ? '?' : '+';
                }
            }
            spans.push_back({start, i + 1, q});
        }
        ++i;
    }
    return spans;
}

bool has_top_level_pipe(const std::string& s) {
    int depth = 0;
    bool in_class = false;
    for (size_t i = 0; i < s.size();) {
        char c = s[i];
        if (c == '\\') {
            i += 2;
            continue;
        }
        if (in_class) {
            if (c == ']') in_class = false;
        } else if (c == '[') {
            in_class = true;
        } else if (c == '(') {
            ++depth;
        } else if (c == ')') {
            --depth;
        } else if (c == '|' && depth == 0) {
            return true;
        }
        ++i;
    }
    return false;
}

// The pattern text between "://" and the first '/' outside any
// group/class (the host part). nullopt when there is no "://".
std::optional<std::string> pattern_host_part(const std::string& pat) {
    size_t idx = pat.find("://");
    if (idx == std::string::npos) return std::nullopt;
    size_t begin = idx + 3;
    int depth = 0;
    bool in_class = false;
    for (size_t i = begin; i < pat.size();) {
        char c = pat[i];
        if (c == '\\') {
            i += 2;
            continue;
        }
        if (in_class) {
            if (c == ']') in_class = false;
        } else if (c == '[') {
            in_class = true;
        } else if (c == '(') {
            ++depth;
        } else if (c == ')') {
            if (depth == 0) return pat.substr(begin, i - begin);
            --depth;
        } else if (c == '/' && depth == 0) {
            return pat.substr(begin, i - begin);
        }
        ++i;
    }
    return pat.substr(begin);
}

}  // namespace

std::optional<std::vector<std::string>> extractor_host_keys(const std::string& pat) {
    if (pat.empty()) return std::vector<std::string>{};  // never matches
    if (has_top_level_pipe(pat)) return std::nullopt;
    // Alternation branches with their own scheme
    // ((?:https?://api\.x\.com/...|https?://x\.com/...)) hide
    // every branch but the first from the host-part scan below.
    if (pat.find("://", pat.find("://") + 3) != std::string::npos) {
        return std::nullopt;
    }
    auto host = pattern_host_part(pat);
    if (!host) return std::nullopt;
    const std::string& h = *host;
    // Giant host alternations (PeerTube lists hundreds of
    // instances; its host part is tens of KB) stay always-checked:
    // parsing them is quadratic in the alternation checks below
    // and bought nothing -- two extractors.
    if (h.size() > 4096) return std::nullopt;
    if (h.find("(?!") != std::string::npos ||
        h.find("(?<!") != std::string::npos) {
        return std::nullopt;
    }

    struct Span {
        size_t start, end;
    };
    std::vector<Span> spans;
    std::vector<std::string> keys;
    auto in_span = [&](size_t pos) {
        // Spans are recorded in scan order and never overlap.
        auto it = std::upper_bound(
            spans.begin(), spans.end(), pos,
            [](size_t value, const Span& sp) { return value < sp.start; });
        if (it == spans.begin()) return false;
        --it;
        return pos >= it->start && pos < it->end;
    };

    // Scan for literal-domain constructs:
    //   (?:a|b)\.tld / (?:a|b)\.(?:tld|tld2)   label alternation
    //   label\.(?:tld|tld2)                    TLD alternation
    //   label(\.label)+                        plain domain
    for (size_t i = 0; i < h.size();) {
        char c = h[i];
        if (c == '\\') {
            i += 2;
            continue;
        }
        if (c == '[') {  // skip character class
            ++i;
            while (i < h.size() && h[i] != ']') {
                if (h[i] == '\\') ++i;
                ++i;
            }
            ++i;
            continue;
        }
        if (c == '(') {
            std::vector<std::string> alts;
            size_t end = parse_label_alternation(h, i, &alts);
            if (end != std::string::npos && alts.size() >= 2 && end + 1 < h.size() &&
                h[end] == '\\' && h[end + 1] == '.') {
                // (?:a|b)\.(?:x|y) or (?:a|b)\.label(\.label)*
                std::vector<std::string> tlds;
                size_t tend = parse_tld_alternation(h, end + 2, &tlds);
                if (tend != std::string::npos) {
                    for (const auto& a : alts)
                        for (const auto& t : tlds)
                            keys.push_back(lower_ascii(a + "." + t));
                    spans.push_back({i, tend});
                    i = tend;
                    continue;
                }
                std::string suffix;
                size_t send = parse_dot_labels(h, end, &suffix);
                if (send != std::string::npos) {
                    for (const auto& a : alts)
                        keys.push_back(lower_ascii(a + suffix));
                    spans.push_back({i, send});
                    i = send;
                    continue;
                }
            }
            ++i;
            continue;
        }
        if (is_alnum_ascii(c) &&
            (i == 0 || !(is_label_char(h[i - 1]) || h[i - 1] == '_'))) {
            std::string label;
            size_t end = parse_label(h, i, &label);
            if (end != std::string::npos && end + 1 < h.size() && h[end] == '\\' &&
                h[end + 1] == '.') {
                std::vector<std::string> tlds;
                size_t tend = parse_tld_alternation(h, end + 2, &tlds);
                if (tend != std::string::npos) {
                    for (const auto& t : tlds)
                        keys.push_back(lower_ascii(label + "." + t));
                    spans.push_back({i, tend});
                    i = tend;
                    continue;
                }
                std::string suffix;
                size_t send = parse_dot_labels(h, end, &suffix);
                if (send != std::string::npos) {
                    keys.push_back(lower_ascii(label + suffix));
                    spans.push_back({i, send});
                    i = send;
                    continue;
                }
            }
            i = end == std::string::npos ? i + 1 : end;
            continue;
        }
        ++i;
    }
    if (keys.empty()) return std::nullopt;

    std::vector<GroupSpan> groups = group_spans(h);
    for (const auto& sp : spans) {
        // The domain must start at a label boundary: start of the
        // host part, a group/alternation edge, an escaped dot
        // (subdomain suffix), or right after an optional prefix
        // group like (?:www\.)?. Anything else (e.g. [^/]*example)
        // could glue extra characters onto the first label.
        bool before_ok = sp.start == 0;
        if (!before_ok) {
            char b = h[sp.start - 1];
            if (sp.start >= 2 && h[sp.start - 2] == '\\' && b == '.') {
                before_ok = true;  // subdomain suffix: www\.example\.com
            } else if (b == ')' || ((b == '?' || b == '*' || b == '+') &&
                                    sp.start >= 2 && h[sp.start - 2] == ')')) {
                // After a prefix group only when the group ends in
                // an escaped dot: (?:www\.)?youtube\.com is a
                // label boundary, polsat(?:box)?go\.pl is not
                // (the host is polsatgo.pl, not *.go.pl).
                size_t close = (b == ')') ? sp.start - 1 : sp.start - 2;
                before_ok = close >= 2 && h[close - 2] == '\\' && h[close - 1] == '.';
            } else if (b == '(' || b == '|' || b == ':' || b == '>') {
                // At a group/alternation edge, but only when the
                // group itself is not glued to a label prefix:
                // bili(?:bili\.tv|intl\.com) must not index
                // bili.tv for host bilibili.tv.
                size_t group_start = std::string::npos;
                for (const auto& g : groups) {
                    if (g.start < sp.start && sp.end <= g.end &&
                        (group_start == std::string::npos || g.start > group_start)) {
                        group_start = g.start;
                    }
                }
                before_ok = group_start == std::string::npos || group_start == 0 ||
                            !is_label_char(h[group_start - 1]);
            }
        }
        if (!before_ok) return std::nullopt;
        // And it must end at a host boundary: end, '/', ')', '|',
        // '$', or a group that continues with port/path/query --
        // not with more host characters.
        if (sp.end < h.size()) {
            char a = h[sp.end];
            bool after_ok = a == '/' || a == '|' || a == '$';
            if (a == ')') {
                // (?:content\.jwplatform|cdn\.jwplayer)\.com:
                // the span is a prefix of the host, not a suffix.
                after_ok = !(sp.end + 2 < h.size() && h[sp.end + 1] == '\\' &&
                             h[sp.end + 2] == '.') &&
                           !(sp.end + 1 < h.size() && is_label_char(h[sp.end + 1]));
            }
            if (!after_ok && h.compare(sp.end, 3, "(?:") == 0 &&
                sp.end + 3 < h.size()) {
                char inner = h[sp.end + 3];
                after_ok = inner == ':' || inner == '/' || inner == '$' ||
                           inner == '?' || inner == '#';
            }
            if (!after_ok) return std::nullopt;
        }
        // Not inside a quantified group: (?:example\.com)?/... can
        // match other hosts entirely, and (?:example\.com)+ can
        // match example.comexample.com, whose host does not end
        // with the literal domain as a label suffix.
        for (const auto& g : groups) {
            bool contains = (g.start < sp.start && sp.end <= g.end) ||
                            (g.start == sp.start && g.end == sp.end);
            if (contains && g.quant != 0) return std::nullopt;
        }
    }
    // Every required alternation branch must contain a domain span;
    // a branch without one could match an arbitrary host. Branches
    // inside an optional group are prefixes ((?:www\.|m\.)?) and
    // are fine because a domain outside the group is required.
    for (size_t i = 0; i < h.size(); ++i) {
        if (h[i] != '|' || in_span(i)) continue;
        const GroupSpan* smallest = nullptr;
        bool ancestor_optional = false;
        for (const auto& g : groups) {
            if (g.start < i && i < g.end) {
                if (g.quant == '?' || g.quant == '*') ancestor_optional = true;
                if (!smallest || (g.end - g.start) < (smallest->end - smallest->start))
                    smallest = &g;
            }
        }
        if (!smallest) return std::nullopt;
        if (ancestor_optional) continue;
        // Split the group's content on its top-level pipes.
        size_t branch_start = smallest->start;
        int depth = 0;
        bool in_class = false;
        std::vector<std::pair<size_t, size_t>> branches;
        for (size_t j = smallest->start; j < smallest->end;) {
            char c = h[j];
            if (c == '\\') {
                j += 2;
                continue;
            }
            if (in_class) {
                if (c == ']') in_class = false;
            } else if (c == '[') {
                in_class = true;
            } else if (c == '(') {
                ++depth;
            } else if (c == ')') {
                --depth;
            } else if (c == '|' && depth == 1) {
                branches.push_back({branch_start, j});
                branch_start = j + 1;
            }
            ++j;
        }
        branches.push_back({branch_start, smallest->end});
        for (const auto& br : branches) {
            bool has_span = false;
            for (const auto& sp : spans)
                if (sp.start >= br.first && sp.end <= br.second) has_span = true;
            if (!has_span) return std::nullopt;
        }
    }

    std::sort(keys.begin(), keys.end());
    keys.erase(std::unique(keys.begin(), keys.end()), keys.end());
    return keys;
}

std::optional<std::string> extractor_url_host(const std::string& url) {
    size_t idx = url.find("://");
    if (idx == std::string::npos) return std::nullopt;
    size_t begin = idx + 3;
    size_t end = url.find_first_of("/?#", begin);
    std::string authority = url.substr(
        begin, end == std::string::npos ? std::string::npos : end - begin);
    size_t at = authority.rfind('@');
    if (at != std::string::npos) authority = authority.substr(at + 1);
    std::string host;
    if (!authority.empty() && authority.front() == '[') {
        size_t close = authority.find(']');
        if (close == std::string::npos) return std::nullopt;
        host = authority.substr(1, close - 1);
    } else {
        size_t colon = authority.find(':');
        host = authority.substr(0, colon);
    }
    while (!host.empty() && host.back() == '.') host.pop_back();
    if (host.empty()) return std::nullopt;
    for (char c : host) {
        // Anything exotic (percent-encoding, underscores, spaces)
        // falls back to a full scan rather than risking a miss.
        if (!is_label_char(c) && c != '.' && c != ':') return std::nullopt;
    }
    return lower_ascii(host);
}

void ExtractorHostIndex::build_patterns(
    const std::vector<std::optional<std::string>>& patterns) {
    by_host_.clear();
    always_.clear();
    indexed_ = 0;
    for (size_t i = 0; i < patterns.size(); ++i) {
        if (!patterns[i]) {
            always_.push_back(i);
            continue;
        }
        auto keys = extractor_host_keys(*patterns[i]);
        if (!keys) {
            always_.push_back(i);
        } else if (!keys->empty()) {
            ++indexed_;
            for (const auto& k : *keys) by_host_[k].push_back(i);
        }
        // Empty keys: pattern never matches; skip entirely.
    }
    built_ = true;
}

std::vector<size_t> ExtractorHostIndex::candidates(const std::string& url,
                                                   size_t total) const {
    auto host = extractor_url_host(url);
    if (!built_ || !host) {
        std::vector<size_t> all(total);
        for (size_t i = 0; i < total; ++i) all[i] = i;
        return all;
    }
    std::vector<size_t> out = always_;
    // Every suffix of the host: www.youtube.com, youtube.com, com.
    for (size_t pos = 0;;) {
        auto it = by_host_.find(host->substr(pos));
        if (it != by_host_.end())
            out.insert(out.end(), it->second.begin(), it->second.end());
        size_t dot = host->find('.', pos);
        if (dot == std::string::npos) break;
        pos = dot + 1;
    }
    std::sort(out.begin(), out.end());
    out.erase(std::unique(out.begin(), out.end()), out.end());
    return out;
}

InfoExtractor* find_extractor(const std::string& url) {
    const auto& ies = all_extractors();
    static const ExtractorHostIndex index = [&] {
        std::vector<std::optional<std::string>> patterns;
        patterns.reserve(ies.size());
        for (const auto& ie : ies) patterns.push_back(ie->valid_url());
        ExtractorHostIndex idx;
        idx.build_patterns(patterns);
        return idx;
    }();
    for (size_t i : index.candidates(url, ies.size())) {
        if (ies[i]->suitable(url)) return ies[i].get();
    }
    return nullptr;
}

Value extract_url(const std::string& url, ExtractContext& ctx) {
    InfoExtractor* ie = find_extractor(url);
    if (!ie) throw UnsupportedError(url);
    // The context's manifest budget is ambient for the whole
    // extraction, so manifest parsers an extractor calls
    // directly (fresh deps/opts, fetcher only) share the one
    // pool with the context helpers instead of each resetting
    // the allowance.
    ScopedManifestBudget ambient(ctx.shared_manifest_budget());
    return ie->real_extract(url, ctx);
}

}  // namespace ytdlp
