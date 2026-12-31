// Port of yt_dlp/downloader/dash.py (DashSegmentsFD).
#include "downloader_dash.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>

#include "downloader_registry.hpp"
#include "utils_url.hpp"

namespace ytdlp {
namespace {

double now_seconds() {
    return std::chrono::duration<double>(std::chrono::system_clock::now().time_since_epoch())
        .count();
}

// urllib.parse.parse_qs on a bare query string.
std::map<std::string, std::vector<std::string>> parse_query_string_local(const std::string& qs) {
    std::map<std::string, std::vector<std::string>> out;
    size_t start = 0;
    while (start <= qs.size()) {
        size_t amp = qs.find('&', start);
        std::string field = qs.substr(start, amp == std::string::npos ? std::string::npos
                                                                       : amp - start);
        if (!field.empty()) {
            size_t eq = field.find('=');
            std::string name =
                url_unquote_plus(eq == std::string::npos ? field : field.substr(0, eq));
            std::string value = eq == std::string::npos ? "" : url_unquote_plus(field.substr(eq + 1));
            out[name].push_back(value);
        }
        if (amp == std::string::npos) break;
        start = amp + 1;
    }
    return out;
}

// {**info_dict, **fmt}: fmt wins.
Value merge_format(const Value& info_dict, const Value& fmt) {
    Value out = info_dict.deep_copy();
    if (fmt.is_object()) {
        for (const auto& kv : fmt.as_object()) out.set(kv.first, kv.second);
    }
    return out;
}

}  // namespace

DashSegmentsFD::DashSegmentsFD(YdlHooks hooks, Value params, UrlOpener urlopen,
                               ProcessRunner runner,
                               std::shared_ptr<YoutubeDLCookieJar> cookiejar)
    : FragmentFD(std::move(hooks), std::move(params), std::move(urlopen)),
      runner_(runner ? std::move(runner) : default_process_runner()),
      cookiejar_(std::move(cookiejar)) {}

std::vector<Fragment> DashSegmentsFD::get_fragments(
    const Value& fmt, const FragCtx& ctx,
    const std::map<std::string, std::vector<std::string>>* extra_query) {
    std::string fragment_base_url = fmt.get_string("fragment_base_url");
    const Value* fragments_v = fmt.find("fragments");
    if (!fragments_v || !fragments_v->is_array()) {
        throw DownloadError("DashSegmentsFD: no fragments in format");
    }
    // _resolve_fragments: test mode downloads only the first fragment.
    std::vector<Fragment> out;
    long long frag_index = 0;
    long long i = 0;
    // Every fragment URL is materialised (fragment_base_url
    // joined onto each path) and retained before downloading
    // starts.  The manifest budget charges the template's
    // expanded length per fragment but the shared base URL
    // only once, so a 32 KiB BaseURL with ~128k short-template
    // fragments -- a ~33 KB manifest -- retained ~4.2 GiB of
    // URLs here.  Cap the materialised total (and count) at
    // the manifest budget's fragment pool, estimated before
    // each join so the allocation never happens.  This also
    // bounds --load-info-json input, which never saw the
    // manifest budget at all.
    constexpr long long kMaxFragmentUrlBytes = 64LL << 20;
    constexpr long long kMaxFragments = 1000000;
    long long url_bytes = 0;
    for (const auto& fragment : fragments_v->as_array()) {
        if (param_bool("test", false) && i > 0) break;
        ++frag_index;
        if (frag_index <= ctx.fragment_index) {
            ++i;
            continue;
        }
        if (static_cast<long long>(out.size()) >= kMaxFragments)
            throw DownloadError("DashSegmentsFD: too many fragments");
        long long est = fragment.get_string("url").empty()
                            ? static_cast<long long>(fragment_base_url.size() +
                                                     fragment.get_string("path").size())
                            : static_cast<long long>(fragment.get_string("url").size());
        if (est > kMaxFragmentUrlBytes - url_bytes)
            throw DownloadError(
                "DashSegmentsFD: fragment URLs expand too large");
        url_bytes += est;
        std::string fragment_url = fragment.get_string("url");
        if (fragment_url.empty()) {
            if (fragment_base_url.empty()) {
                throw DownloadError("DashSegmentsFD: fragment has no url and no fragment_base_url");
            }
            auto u = urljoin(fragment_base_url, fragment.get_string("path"));
            fragment_url = u ? *u : fragment.get_string("path");
        }
        if (extra_query) fragment_url = update_url_query(fragment_url, *extra_query);
        Fragment f;
        f.frag_index = frag_index;
        if (const Value* fc = fragment.find("fragment_count")) {
            if (fc->is_number() && std::isfinite(fc->as_number()))
                f.fragment_count = (long long)std::clamp(
                    fc->as_number(), -9.0e18, 9.0e18);
        }
        f.index = i;
        f.url = fragment_url;
        out.push_back(f);
        ++i;
    }
    return out;
}

bool DashSegmentsFD::real_download(const std::string& filename, const Value& info_dict) {
    std::string protocol = info_dict.get_string("protocol");
    bool is_generator = protocol.find("http_dash_segments_generator") != std::string::npos;
    std::string real_name;
    if (!is_generator) {
        if (info_dict.get_bool("is_live", false)) {
            report_error("Live DASH videos are not supported");
            return false;
        }
        // Python: get_suitable_downloader(..., None, protocol='dash_frag_urls')
        real_name = get_suitable_downloader_name(info_dict, params_, "dash_frag_urls",
                                                 filename == "-", runner_, "");
    }

    double real_start = now_seconds();

    std::vector<Value> requested_formats;
    if (const Value* rf = info_dict.find("requested_formats")) {
        if (rf->is_array()) {
            for (const auto& fmt : rf->as_array()) {
                requested_formats.push_back(merge_format(info_dict, fmt));
            }
        }
    }
    if (requested_formats.empty()) requested_formats.push_back(info_dict);

    std::map<std::string, std::vector<std::string>> extra_query;
    const std::map<std::string, std::vector<std::string>>* extra_query_ptr = nullptr;
    std::string eps = info_dict.get_string("extra_param_to_segment_url");
    if (!eps.empty()) {
        extra_query = parse_query_string_local(eps);
        extra_query_ptr = &extra_query;
    }

    // One max_filesize budget for every requested format:
    // each ctx used to reset its own counter in prepare, so
    // parallel formats could each spend the full limit.  The
    // downloader's shared budget (library caller) wins; else
    // one is created for this merge and handed to every ctx
    // and to any external delegate.
    SharedDownloadBudgetPtr budget = download_budget_;
    if (!budget) budget = std::make_shared<SharedDownloadBudget>();
    std::vector<std::tuple<FragCtx*, std::vector<Fragment>, Value>> args;
    std::vector<FragCtx> ctxs;
    bool delegated_ok = true;
    ctxs.reserve(requested_formats.size());
    for (const auto& fmt : requested_formats) {
        // Re-extract if --load-info-json is used and 'fragments' was
        // originally a generator.
        const Value* frags_v = fmt.find("fragments");
        if (frags_v && frags_v->is_string()) {
            throw ReExtractInfo("the stream needs to be re-extracted", true);
        }

        std::optional<long long> fragment_count;
        if (!param_bool("test", false)) {
            if (frags_v && frags_v->is_array()) fragment_count = (long long)frags_v->as_array().size();
        } else {
            fragment_count = 1;
        }

        // Build the ctx directly in ctxs (reserved above, so the
        // reference stays valid): prepare_and_start_frag_download
        // registers a progress hook capturing the ctx by reference,
        // so starting on a stack ctx and copying it into ctxs
        // afterwards left the hook reading/writing a dead stack
        // object during the actual download (ASan
        // stack-use-after-scope).
        ctxs.emplace_back();
        FragCtx& ctx = ctxs.back();
        ctx.download_budget = budget;
        std::string filepath = fmt.get_string("filepath");
        ctx.filename = filepath.empty() ? filename : filepath;
        if (fmt.get_bool("is_from_start", false)) ctx.live = LiveMode::FromStart;
        else if (fmt.get_bool("is_live", false)) ctx.live = LiveMode::Yes;
        else ctx.live = LiveMode::No;
        if (fragment_count) ctx.total_frags = *fragment_count;

        if (!real_name.empty()) {
            prepare_external_frag_download(ctx);
        } else {
            prepare_and_start_frag_download(ctx, fmt);
        }
        ctx.started = real_start;

        std::vector<Fragment> fragments_to_download = get_fragments(fmt, ctx, extra_query_ptr);

        if (!real_name.empty()) {
            to_screen("[dashsegments] Fragment downloads will be delegated to " + real_name);
            // Per-format copy: using info_dict here (and returning
            // after the first format) dropped every requested_format
            // after the first and gave the delegate the wrong
            // url/filepath.  Drop requested_formats so the delegate
            // does not re-merge all formats into each output.
            Value info_copy = fmt.deep_copy();
            info_copy.erase("requested_formats");
            Value::Array arr;
            for (const auto& f : fragments_to_download) {
                Value::Object obj;
                obj.emplace_back("frag_index", Value((double)f.frag_index));
                obj.emplace_back("url", Value(f.url));
                if (f.fragment_count) {
                    obj.emplace_back("fragment_count", Value((double)*f.fragment_count));
                }
                if (f.index) obj.emplace_back("index", Value((double)*f.index));
                arr.push_back(Value(obj));
            }
            info_copy.set("fragments", Value(arr));
            auto fd = make_downloader(real_name, hooks_, params_, urlopen_, runner_, cookiejar_);
            if (fd) fd->set_download_budget(budget);
            if (!fd || !fd->real_download(ctx.filename, info_copy)) delegated_ok = false;
            continue;
        }

        args.emplace_back(&ctx, std::move(fragments_to_download), fmt);
    }

    if (!real_name.empty()) return delegated_ok;
    FragDownloadOptions opts;
    opts.is_fatal = [](long long idx) { return idx == 0; };
    return download_and_append_fragments_multiple(std::move(args), opts);
}

}  // namespace ytdlp
