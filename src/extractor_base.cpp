#include "extractor_base.hpp"

#include <cctype>
#include <mutex>
#include <unordered_map>

#include "extractor_manifests.hpp"
#include "pp_metadataparser.hpp"  // PyRegex

namespace ytdlp {

namespace {

ManifestDeps deps_from_ctx(const ExtractContext& ctx) {
    ManifestDeps d;
    d.fetch = ctx.fetch;
    d.warn = ctx.warn;
    const Value* v = ctx.params.find("dynamic_mpd");
    if (v && v->is_bool()) d.dynamic_mpd = v->as_bool();
    const Value* ig = ctx.params.find("ignore_no_formats_error");
    if (ig && ig->is_bool()) d.ignore_no_formats_error = ig->as_bool();
    return d;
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
    return download_xml(fetch, url, video_id, errnote, fatal);
}

std::vector<Value> ExtractContext::m3u8_formats(
    const std::string& url, const std::optional<std::string>& video_id,
    const M3u8Opts& opts) const {
    return extract_m3u8_formats(fetch, url, video_id, opts, std::nullopt,
                                std::nullopt, {}, {}, warn);
}

std::pair<std::vector<Value>, Value> ExtractContext::m3u8_formats_and_subtitles(
    const std::string& url, const std::optional<std::string>& video_id,
    const M3u8Opts& opts) const {
    return extract_m3u8_formats_and_subtitles(fetch, url, video_id, opts, std::nullopt,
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
    ctx.manifests.m3u8 = [fetch, warn](const std::string& url,
                                       const std::optional<std::string>& video_id,
                                       const std::optional<std::string>& m3u8_id) {
        M3u8Opts opts;
        opts.fatal = false;
        opts.m3u8_id = m3u8_id;
        return extract_m3u8_formats_and_subtitles(fetch, url, video_id, opts,
                                                  std::nullopt, std::nullopt, {}, {}, warn);
    };
    // Same fatal=False wiring for MPD and SMIL (JWPlayer path in Python).
    ctx.manifests.mpd = [fetch, warn](const std::string& url,
                                     const std::optional<std::string>& video_id,
                                     const std::optional<std::string>& mpd_id) {
        ManifestDeps deps;
        deps.fetch = fetch;
        deps.warn = warn;
        ManifestOpts opts;
        opts.fatal = false;
        opts.mpd_id = mpd_id;
        return extract_mpd_formats_and_subtitles(fetch, url, video_id, deps, opts);
    };
    ctx.manifests.smil = [fetch, warn](const std::string& url,
                                       const std::optional<std::string>& video_id,
                                       const std::optional<std::string>&) {
        ManifestDeps deps;
        deps.fetch = fetch;
        deps.warn = warn;
        ManifestOpts opts;
        opts.fatal = false;
        return extract_smil_formats_and_subtitles(fetch, url, video_id, deps, opts);
    };
    return ctx;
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
    static std::unordered_map<std::string, std::optional<std::string>> cache;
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
        std::smatch m;
        if (!rx->search_match(url, m)) return false;
        return m.position() == 0;  // re.match: anchored at the start
    } catch (const std::exception&) {
        return false;
    }
}

std::optional<std::string> InfoExtractor::match_id(const std::string& url) const {
    // Unlike Python (which raises), a non-matching URL yields nullopt here.
    if (!suitable(url)) return std::nullopt;
    auto [named, groups] = match_valid_url(url);
    auto it = named.find("id");
    if (it != named.end()) return it->second;
    return std::nullopt;
}

std::pair<std::map<std::string, std::string>, std::vector<std::string>>
InfoExtractor::match_valid_url(const std::string& url) const {
    std::string pat = valid_url();
    if (pat.empty()) throw UnsupportedError(url);
    auto rx = PyRegex::cached(pat);
    std::smatch m;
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
void register_group44_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);  // Generic, last

std::vector<std::shared_ptr<InfoExtractor>> all_extractors() {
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
        register_group44_extractors(out);  // Generic must stay last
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
                // Prefer the tarball group44 'Generic' over batch117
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

InfoExtractor* find_extractor(const std::string& url) {
    for (const auto& ie : all_extractors()) {
        if (ie->suitable(url)) return ie.get();
    }
    return nullptr;
}

Value extract_url(const std::string& url, ExtractContext& ctx) {
    InfoExtractor* ie = find_extractor(url);
    if (!ie) throw UnsupportedError(url);
    return ie->real_extract(url, ctx);
}

}  // namespace ytdlp
