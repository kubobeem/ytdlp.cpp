// Port of yt_dlp/downloader/fragment.py (526 lines): FragmentFD.
//
// The YoutubeDL object is NOT ported: ydl.urlopen is the injected
// UrlOpener (shared with HttpFD), ydl calls go through YdlHooks.
// Fragment downloads use an inner HttpFD with silenced screen output
// (HttpQuietDownloader in Python).
//
// Differences from Python (deliberate):
//  - The ctx dict is a plain struct (FragCtx). `live` is tri-state
//    (No / Yes / FromStart: dash's 'is_from_start'); `__do_ytdl_file`
//    uses "live is not True", so FromStart still writes a .ytdl file.
//  - decrypt_info KEY/IV are std::string byte blobs in the Value
//    (Value has no bytes type). Fragments are passed by value; the
//    decrypt_info Value is shared between copies (like Python's
//    shared dict), so a fetched KEY is cached for later fragments.
//  - The concurrent path uses std::thread with an atomic index and
//    ordered results instead of ThreadPoolExecutor.map; an external
//    `tpe` cannot be injected. KeyboardInterrupt handling is omitted
//    (interrupt_trigger is still honoured: fragments never started
//    because of it fail closed with DownloadCancelled, except live).
//    concurrent_fragment_downloads semantics: values <=1, NaN/inf or
//    non-numbers run sequentially (the CLI parser rejects those
//    spellings up front); larger values give
//    ceil(N / max_progress) workers, capped at 32 and at the
//    fragment count.  Each worker downloads through its own inner
//    HttpFD, so transfers really overlap; the injected UrlOpener
//    must therefore be thread-safe when N>1 (upstream makes the
//    same assumption of ydl.urlopen under ThreadPoolExecutor).
//    Appends happen strictly in fragment order, and a worker
//    exception is rethrown at its fragment's position, after the
//    successful prefix has been appended (ThreadPoolExecutor.map
//    order), with unappended temp fragments cleaned up.
//  - fragment filetime comes from HttpFD::last_filetime() (Python
//    mutates the fragment info dict in place).
#pragma once

#include <atomic>
#include <cctype>
#include <cmath>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include "downloader_common.hpp"
#include "downloader_http.hpp"
#include "infodict.hpp"
#include "networking.hpp"

namespace ytdlp {

// params["max_filesize"] の共通解釈. CLI配線が数値 (bytes) で渡す
// 前提だが、文字列 ("50M" 等) のまま来ても parse_bytes で解釈する:
// 文字列を黙って無視すると上限が丸ごと素通りになるため.
// 負数・NaN・inf は「上限なし」として扱う (inf は実質無制限).
inline std::optional<long long> max_filesize_from_params(const Value& params) {
    const Value* v = params.find("max_filesize");
    if (!v || v->is_null()) return std::nullopt;
    if (v->is_number()) {
        double d = v->as_number();
        if (!std::isfinite(d) || d < 0) return std::nullopt;
        if (d > 9.0e18) d = 9.0e18;
        return (long long)d;
    }
    if (v->is_string()) {
        std::optional<long long> parsed = FileDownloader::parse_bytes(v->as_string());
        if (parsed && *parsed >= 0) return parsed;
    }
    return std::nullopt;
}

// One fragment (Python dict): frag_index / url / decrypt_info /
// byte_range {start, end} / media_sequence / fragment_count / index.
struct Fragment {
    long long frag_index = 0;
    std::string url;
    Value decrypt_info;  // object or null
    std::optional<std::pair<long long, long long>> byte_range;
    long long media_sequence = 0;
    std::optional<long long> fragment_count;
    std::optional<long long> index;
};

enum class LiveMode { No, Yes, FromStart };

// Mutable fragment-download state (Python's ctx dict).
struct FragCtx {
    std::string filename;
    std::string tmpfilename;
    LiveMode live = LiveMode::No;
    long long total_frags = 0;
    long long ad_frags = 0;
    long long fragment_index = 0;
    std::optional<long long> fragment_count;
    std::optional<std::string> last_error;
    std::string fragment_filename_sanitized;
    std::optional<long long> fragment_filetime;
    long long frag_resume_len = 0;
    std::shared_ptr<HttpFD> dl;
    std::shared_ptr<OutputSink> dest_stream;
    // Guards the shared dest_stream above (append/close): FragCtx
    // copies (the concurrent path) share the pointer AND this
    // mutex.  dl is only a template -- each fragment download
    // clones it, so transfers do not take this lock.  Never null
    // in a default-constructed ctx; copies share the same mutex.
    std::shared_ptr<std::mutex> io_mutex = std::make_shared<std::mutex>();
    long long complete_frags_downloaded_bytes = 0;
    // Bytes already in the destination (resume length plus every
    // appended fragment), for cumulative max_filesize enforcement.
    long long appended_bytes = 0;
    // Shared max_filesize budget (see SharedDownloadBudget).
    // Set it before prepare_frag_download to share one budget
    // across formats/ctxs; otherwise prepare adopts the
    // downloader's budget (set_download_budget) or creates a
    // per-download one.  FragCtx copies share the same object,
    // so concurrent workers allocate from one remaining budget
    // instead of each getting the full limit.  Prepare charges
    // the resume length into it; it does NOT reset a shared
    // budget back to this ctx's resume length (that reset is
    // what let parallel DASH formats each spend the full limit).
    SharedDownloadBudgetPtr download_budget;
    // Downloaded fragment bytes not yet appended (this ctx), and
    // the bytes stripped from the most recently appended
    // fragment (F4M box headers and the like), capped when
    // used.  The credit lets the next fragment's download cap
    // allow for the same stripping, so charging generated
    // header bytes to the budget (append_direct) does not
    // reject an assembled file that fits the limit exactly.
    // It is replaced per fragment, never accumulated: a
    // running total let each stripped fragment raise the next
    // download cap (and the next credit) without bound.
    long long budget_inflight_bytes = 0;
    long long budget_stripped_credit = 0;
    // Progress hook registered by start_frag_download, kept so a
    // per-fragment inner HttpFD (built with the remaining
    // max_filesize budget) can re-register it.
    std::shared_ptr<FileDownloader::ProgressHook> frag_progress_hook;
    double started = 0;
    double speed = 0;
    std::optional<long long> max_progress;
    std::optional<long long> progress_idx;
    Value extra_state = Value::object({});
    std::optional<std::string> ctx_id;
    bool ytdl_corrupt = false;

    bool is_live() const { return live != LiveMode::No; }
    // Python: ctx['live'] is not True (FromStart counts as not-True).
    bool do_ytdl_file() const { return live != LiveMode::Yes; }
};

struct FragDownloadOptions {
    std::function<bool(long long idx)> is_fatal = [](long long) { return false; };
    // pack_func(content, frag_index): transform a fragment before append.
    std::function<std::vector<uint8_t>(const std::vector<uint8_t>&, long long)> pack_func;
    std::function<std::vector<uint8_t>()> finish_func;
    std::shared_ptr<std::atomic<bool>> interrupt_trigger;
};

class FragmentFD : public FileDownloader {
public:
    FragmentFD(YdlHooks hooks = YdlHooks(), Value params = Value::object({}),
               UrlOpener urlopen = nullptr);
    std::string fd_name() const override { return "fragment"; }
    // Base class: Python raises NotImplementedError.
    bool real_download(const std::string&, const Value&) override {
        throw DownloadError("FragmentFD: real_download not implemented");
    }

    // urlopen is shared with the inner HttpFD.
    const UrlOpener& urlopen() const { return urlopen_; }

    void report_retry_fragment(const std::string& err, long long frag_index, int count, int retries);
    void report_skip_fragment(long long frag_index, const std::string& err = "");

    Request prepare_url(const Value& info_dict, const std::string& url);
    void prepare_and_start_frag_download(FragCtx& ctx, const Value& info_dict);

    void read_ytdl_file(FragCtx& ctx);
    void write_ytdl_file(FragCtx& ctx);
    bool do_ytdl_file(const FragCtx& ctx) const;

    // Returns false when the fragment download itself failed.
    // byte_range is (start, end-exclusive; nullopt end is
    // open-ended) for manifest byte-range fragments: the
    // response must prove it is that slice and the finished
    // fragment must be exactly end-start bytes, or the
    // fragment fails (skip/fatal policy) instead of
    // appending wrong or truncated bytes.
    bool download_fragment(FragCtx& ctx, const std::string& frag_url, const Value& info_dict,
                           const std::optional<HTTPHeaderDict>& headers = std::nullopt,
                           const std::optional<std::string>& request_data = std::nullopt,
                           const std::optional<std::pair<long long, std::optional<long long>>>&
                               byte_range = std::nullopt);
    // nullopt when there is no fragment file to read.
    std::optional<std::vector<uint8_t>> read_fragment(FragCtx& ctx);
    void append_fragment(FragCtx& ctx, const std::vector<uint8_t>& frag_content);
    // Write generated bytes (ISM PIFF header, F4M FLV header /
    // metadata tag) to the destination under the same accounting
    // as append_fragment: max_filesize is checked against the
    // assembled total, appended_bytes is charged, and the shared
    // budget is charged too, so the next fragment's download cap
    // already accounts for the header instead of discovering the
    // overage only at the final assembled-size check. Writing to
    // ctx.dest_stream directly bypassed all of that, so a large
    // header or metadata tag could push the file past
    // max_filesize uncounted.
    void append_direct(FragCtx& ctx, const std::vector<uint8_t>& data);

    void prepare_frag_download(FragCtx& ctx);
    double start_frag_download(FragCtx& ctx, const Value& info_dict);
    bool finish_frag_download(FragCtx& ctx, const Value& info_dict);
    void prepare_external_frag_download(FragCtx& ctx);

    // decrypt_fragment(fragment, content): nullopt content passes
    // through as nullopt (Python returns None).  Content is taken
    // by value so the non-AES path moves it through instead of
    // copying the whole fragment; callers that still need their
    // buffer pass an lvalue and pay the one copy they used to
    // pay on the return value.
    using Decrypter =
        std::function<std::optional<std::vector<uint8_t>>(Fragment&, std::optional<std::vector<uint8_t>>)>;
    Decrypter decrypter(const Value& info_dict);

    bool download_and_append_fragments(FragCtx& ctx, std::vector<Fragment> fragments,
                                       const Value& info_dict,
                                       const FragDownloadOptions& opts = {});
    // args: (ctx, fragments, info_dict) triples.
    bool download_and_append_fragments_multiple(
        std::vector<std::tuple<FragCtx*, std::vector<Fragment>, Value>> args,
        const FragDownloadOptions& opts = {});

protected:
    UrlOpener urlopen_;
    std::shared_ptr<Response> urlopen_request(const Request& req) const;

private:
    // Serializes YdlHooks output (to_screen/report_error/...) when
    // worker threads or parallel ctxs report at the same time; the
    // constructor wraps the hooks with it, and copies of the hooks
    // (inner HttpFDs) share the same mutex.
    std::shared_ptr<std::mutex> hook_mutex_ = std::make_shared<std::mutex>();
    // append_fragment closure (true to continue, false to stop).
    bool append_one_fragment(FragCtx& ctx,
                             const std::optional<std::vector<uint8_t>>& frag_content,
                             long long frag_index,
                             const std::function<bool(long long)>& is_fatal_fn,
                             const FragDownloadOptions& opts);
    // One fragment's download with the retry policy (Python's
    // download_fragment closure inside download_and_append_fragments).
    void download_single_fragment(FragCtx& ctx, const Fragment& fragment,
                                  const Value& info_dict,
                                  const std::function<bool(long long)>& is_fatal_fn);
};

}  // namespace ytdlp
