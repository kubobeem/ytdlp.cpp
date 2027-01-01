// Hedged parallel chunk downloads (file and stream modes).
//
// Hedge racers are detached on purpose: the loser of a race is
// aborted via its flag but never joined, because joining would
// reintroduce exactly the stalled-connection tail latency hedging
// exists to cut. A thread pool that joins/abandons the same way
// adds queueing without changing semantics, and a curl_multi
// rewrite would have to reimplement the per-thread easy-handle
// reuse, abort polling and redirect/cookie handling in
// http_redirect.cpp/http_curl_backend.cpp; both were assessed
// during the 2026-12-26 split and left for a dedicated change
// with its own download benchmarks.
// Real HTTP fetching: libcurl via dlopen, `curl` CLI fallback.
// See http_fetcher.hpp for the contract.
#include "http_fetcher.hpp"
#include "http_internal.hpp"
#include "utils_networking.hpp"

#include <algorithm>
#include <signal.h>
#include <atomic>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <filesystem>
#include <utility>
#include <vector>

#if defined(__unix__) || defined(__APPLE__)
#include <dlfcn.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#define YTDLP_POSIX 1
#endif
#if defined(_WIN32) || defined(__CYGWIN__)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif
#if defined(__APPLE__)
#include <mach-o/dyld.h>
#endif


namespace ytdlp {
using namespace http_detail;
namespace http_detail {

struct ChunkResult {
    bool ok = false;
    long status = 0;
    std::int64_t written = 0;
    std::int64_t total = -1;
    bool beyond_eof = false;
    bool range_ignored = false;
    bool aborted = false;  // hedge loser, result discarded
    bool hedged = false;   // a duplicate request was launched
    bool overflow = false;  // cumulative cap spent (206/3xx)
};

// One hedged chunk race. shared_ptr: detached racer threads
// and the waiting worker all hold it, and a loser may still
// be finishing after the worker has moved on.
struct HedgeRaceState {
    std::mutex mu;
    std::condition_variable cv;
    bool decided = false;  // winner chosen (under progress_mu)
    bool have_result = false;
    int launched = 0;
    int finished = 0;
    ChunkResult result;
    std::string mem;           // winner's chunk bytes (moved)
    std::int64_t counted = 0;  // progress bytes counted (progress_mu)
    std::vector<std::shared_ptr<std::atomic<bool>>> aborts;
};

// Registry of live races so events outside a race can wake its
// waiter instead of the waiter polling: cancellation
// (request_cancel), a hedge slot freeing in another race
// (HedgeInflightGuard), and the tail phase starting (a worker
// claiming/completing a chunk). shared_ptr because detached
// racers notify through it after ChunkedDownload is gone.
struct HedgeCoord {
    std::mutex mu;
    std::vector<std::weak_ptr<HedgeRaceState>> races;
    void add(const std::shared_ptr<HedgeRaceState>& st) {
        std::lock_guard<std::mutex> lock(mu);
        races.erase(std::remove_if(races.begin(), races.end(),
                                   [](const auto& w) {
                                       return w.expired();
                                   }),
                    races.end());
        races.push_back(st);
    }
    void notify_all() noexcept {
        try {
            std::vector<std::shared_ptr<HedgeRaceState>> live;
            {
                std::lock_guard<std::mutex> lock(mu);
                for (auto& w : races)
                    if (auto st = w.lock()) live.push_back(st);
            }
            for (auto& st : live) {
                // Acquire the race mutex before notifying: the
                // conditions being signalled (cancel flag, hedge
                // slot count, tail phase) live outside it, and
                // without this a notify between the waiter's
                // check and its wait would be lost.
                std::lock_guard<std::mutex> lock(st->mu);
                st->cv.notify_all();
            }
        } catch (...) {
        }
    }
};

// RAII hedge_inflight accounting: the counter is decremented
// (and slot waiters woken) on every exit path -- normal
// finish, exception in the racer thread, and thread-creation
// failure in launch() -- never by a manual fetch_sub that an
// early return or throw could skip and wedge hedging at the
// cap for the rest of the download.
struct HedgeInflightGuard {
    std::shared_ptr<std::atomic<int>> counter;
    std::shared_ptr<HedgeCoord> coord;
    bool active = false;
    HedgeInflightGuard(std::shared_ptr<std::atomic<int>> c,
                       std::shared_ptr<HedgeCoord> h, bool is_hedge)
        : counter(std::move(c)), coord(std::move(h)), active(is_hedge) {
        if (active) counter->fetch_add(1);
    }
    HedgeInflightGuard(HedgeInflightGuard&& o) noexcept
        : counter(std::move(o.counter)),
          coord(std::move(o.coord)),
          active(o.active) {
        o.active = false;
    }
    HedgeInflightGuard(const HedgeInflightGuard&) = delete;
    HedgeInflightGuard& operator=(const HedgeInflightGuard&) = delete;
    ~HedgeInflightGuard() {
        if (!active) return;
        counter->fetch_sub(1);
        if (coord) coord->notify_all();
    }
};

// Parallel Range download core shared by download_file (chunks
// written at offsets into a pre-sized file) and download_stream
// (chunks reassembled in order and handed to a sink, e.g. an
// ffmpeg pipe, while later chunks are still in flight).
//
// No probe round-trip: with an expected_size hint the chunk plan
// and file size are known up front; without one the first
// `parallel` chunks start speculatively and the total is learned
// from Content-Range. A wrong hint is reconciled after the join
// (missing tail fetched, extra bytes truncated). Servers that
// ignore Range (200 instead of 206) fall back to a plain GET.
struct ChunkedDownload {
    PreparedRequest p;
    HttpOptions opts;
    std::shared_ptr<SessionJar> jar;
    std::shared_ptr<RequestThrottle> throttle;
    std::string path;      // file mode when non-empty
    DownloadSink sink;     // stream mode when set
    DownloadProgress progress;
    std::int64_t expected_size = -1;
    std::int64_t max_bytes = -1;  // hard size cap (-1 = none),
                                  // enforced during the transfer
    std::atomic<bool> over_limit{false};  // cap was the failure

    // Shared with detached hedge-loser threads, which may outlive
    // this struct (they are aborted but not joined; see the race
    // in fetch_chunk). Anything a loser can touch must be behind
    // a shared_ptr captured by value, never a member reference.
    std::shared_ptr<std::atomic<std::int64_t>> verified_total =
        std::make_shared<std::atomic<std::int64_t>>(-1);
    std::shared_ptr<std::atomic<std::int64_t>> downloaded =
        std::make_shared<std::atomic<std::int64_t>>(0);
    std::shared_ptr<std::mutex> progress_mu = std::make_shared<std::mutex>();
    std::shared_ptr<std::atomic<int>> hedge_inflight =
        std::make_shared<std::atomic<int>>(0);
    std::shared_ptr<HedgeCoord> hedge_coord =
        std::make_shared<HedgeCoord>();
    // Cancellation (sink failure / chunk failure / range ignored):
    // in-flight fetches poll this via the curl progress/write
    // callbacks, so a cancel stops HTTP work within ~1s instead
    // of waiting out a stalled chunk. shared_ptr because detached
    // hedge racers may still be polling it after we return.
    std::shared_ptr<std::atomic<bool>> cancel_flag =
        std::make_shared<std::atomic<bool>>(false);
    void request_cancel() {
        cancel_flag->store(true);
        {
            std::lock_guard<std::mutex> lock(mu);
            cv.notify_all();
        }
        // Wake hedge race waiters too: they wait on their race
        // cv, not this one, and must observe the cancel (and
        // abort their racers) without polling.
        hedge_coord->notify_all();
    }

    std::atomic<bool> failed{false};
    std::atomic<bool> range_ignored{false};
    std::atomic<bool> sink_failed{false};
    std::atomic<std::int64_t> whole_file_bytes{-1};  // 200 at offset 0
    std::atomic<bool> wrote_beyond_zero{false};      // 200 at offset > 0
    std::atomic<std::int64_t> min_beyond_offset{-1}; // first 416 offset
    std::atomic<std::int64_t> covered_end{0};

    std::mutex mu;
    std::condition_variable cv;
    std::optional<OrderedChunkAssembler> assembler;  // stream mode
    // Stream delivery runs on its own thread: a slow sink (mp3
    // encoding) must not block chunk workers, or connections sit
    // idle and googlevideo throttling gets worse. The queue is
    // bounded (backpressure past stream_buffer_limit, default
    // 32 MiB, counting BOTH the deliver queue and the assembler's
    // out-of-order pending chunks) so a huge file cannot buffer
    // entirely in memory when the head chunk is slow. Workers
    // blocked in deliver() additionally hold at most one chunk
    // each, so total stream buffering stays within the limit
    // plus (parallel + hedge racers) chunks in flight.
    // YTDLP_CPP_STREAM_BUFFER_BYTES overrides the limit.
    std::deque<std::string> deliver_queue;
    std::int64_t queued_bytes = 0;
    std::int64_t stream_buffer_limit = 32 << 20;
    bool deliver_done = false;
    std::thread deliver_thread;
    std::int64_t chunk = 1 << 20;
    int parallel = 8;

    // Hedging (speculative re-request of a slow chunk on a fresh
    // connection; first finisher wins). googlevideo throttles
    // individual connections at random, so one chunk can take
    // ~8s while its siblings took ~0.4s; re-asking the same
    // Range on a new connection usually lands on an unthrottled
    // connection and cuts that tail. hedge_ms: -1 = adaptive
    // (2x the median unhedged chunk time, clamped 0.7-1.5s,
    // 0.7s before any sample), 0 = off, >0 = fixed delay.
    // Defaults measured 2026-12-25 (m4a, interleaved sweeps):
    // 700ms delay / 8 concurrent hedges / 5 racers per chunk
    // gave median 2.65s vs 7.47s hedging-off; capping hedges
    // at 2 was far worse (median ~7s), 256 KiB chunks worse.
    // Env: YTDLP_CPP_HEDGE_MS, YTDLP_CPP_HEDGE_MAX (concurrent
    // hedge connections), YTDLP_CPP_HEDGE_RACERS.
    long hedge_ms = -1;
    int hedge_max = 8;
    int hedge_racers = 5;  // max attempts per chunk incl. primary
    std::mutex stats_mu;
    std::vector<double> chunk_secs;  // unhedged chunk durations

    std::int64_t report_total() const {
        std::int64_t t = verified_total->load();
        return t > 0 ? t : expected_size;
    }
    void report() {
        if (!progress) return;
        std::lock_guard<std::mutex> lock(*progress_mu);
        progress(downloaded->load(), report_total());
    }
    void learn_total(std::int64_t total) {
        if (total <= 0) return;
        if (max_bytes >= 0 && total > max_bytes) {
            // The real size is known and over the cap: cancel
            // every in-flight chunk instead of downloading the
            // rest and discarding it afterwards.
            failed = true;
            over_limit = true;
            request_cancel();
        }
        std::int64_t prev = verified_total->exchange(total);
        if (prev != total) {
            std::lock_guard<std::mutex> lock(mu);
            if (assembler) assembler->set_total(total);
            cv.notify_all();
        }
    }
    std::chrono::milliseconds hedge_delay() {
        if (hedge_ms > 0) return std::chrono::milliseconds(hedge_ms);
        std::lock_guard<std::mutex> lock(stats_mu);
        if (chunk_secs.empty()) return std::chrono::milliseconds(700);
        std::vector<double> sorted = chunk_secs;
        std::sort(sorted.begin(), sorted.end());
        double median = sorted[sorted.size() / 2];
        long ms = static_cast<long>(2.0 * median * 1000.0);
        if (ms < 700) ms = 700;
        if (ms > 1500) ms = 1500;
        return std::chrono::milliseconds(ms);
    }
    void record_chunk_time(double secs, bool hedged) {
        if (hedged || secs <= 0) return;
        std::lock_guard<std::mutex> lock(stats_mu);
        if (chunk_secs.size() < 256) chunk_secs.push_back(secs);
    }

    // Side effects of a finished chunk, applied by the worker
    // that owns the chunk (never by a hedge racer thread, whose
    // result may be discarded).
    void apply_result(const ChunkResult& r, std::int64_t offset) {
        if (r.beyond_eof) {
            std::int64_t cur = min_beyond_offset.load();
            while (cur < 0 || offset < cur) {
                if (min_beyond_offset.compare_exchange_weak(cur, offset))
                    break;
            }
        }
        if (r.range_ignored) {
            if (offset == 0) whole_file_bytes = r.written;
            else wrote_beyond_zero = true;
        }
        if (r.overflow) over_limit = true;
    }

    struct ChunkFetchCtx {
        PreparedRequest p;
        HttpOptions opts;
        std::shared_ptr<SessionJar> jar;
        std::shared_ptr<RequestThrottle> throttle;
        std::string path;
    };

    // Fetch one chunk with retries; file mode writes into cfp at
    // offset, otherwise the bytes land in *mem. on_bytes(upto)
    // reports progress within the chunk. Static + by-value ctx
    // so a hedge racer thread can run it detached.
    static ChunkResult fetch_chunk_attempts(
        const ChunkFetchCtx& ctx, std::int64_t offset, std::int64_t size,
        std::FILE* cfp, std::string* mem, std::atomic<bool>* abort_flag,
        const std::function<void(std::int64_t)>& on_bytes,
        std::int64_t body_cap = -1, bool cumulative_cap = false) {
        ChunkResult r;
        long last_status = 0;
        // Cumulative cap (max_bytes set): redirect hop bodies
        // and failed-attempt bodies count against this
        // chunk's cap, not just the final 206 body.  Without
        // it each hop/attempt got the full cap and only the
        // written chunk was charged (302 with a 90k body +
        // 100k chunk succeeded against a 100k limit after
        // transferring 190k; plain GET below transferred
        // 900100 against the same limit).
        std::int64_t spent = 0;
        // Sub-range resume: a connection cut mid-chunk (the
        // Termux/googlevideo ~800KiB boundary: every fresh
        // connection delivers a bounded burst, then stalls or
        // drops) must not restart the chunk from its offset.
        // With a 1MiB chunk and a sub-1MiB per-connection
        // burst, restart-from-offset can never complete, no
        // matter how many attempts/hedge racers run.  Keep the
        // partial bytes a 206 response proved are the right
        // slice and re-request only the missing tail.  Attempts
        // that make progress may continue (bounded); three
        // consecutive no-progress attempts fail, as before.
        std::int64_t have = 0;       // chunk bytes already kept
        std::string accum;           // kept bytes (mem mode)
        int no_progress = 0;
        bool last_progress = false;
        constexpr int kMaxChunkAttempts = 64;
        for (int attempt = 0; attempt < kMaxChunkAttempts; ++attempt) {
            if (abort_flag && abort_flag->load()) {
                r.aborted = true;
                r.written = have;
                return r;
            }
            if (attempt > 0 && !last_progress) {
                // Interruptible backoff: a hedge loser must not
                // sit out the sleep before noticing the abort.
                // 429/5xx backs off longer (1s/2s, as raw_fetch
                // does; chunk retries are the only retry layer
                // here, ctx.opts.retries is forced to 1).
                int slices =
                    (last_status == 429 || last_status >= 500 ? 100
                                                              : 30) *
                    (no_progress + 1);
                for (int i = 0; i < slices; ++i) {
                    if (abort_flag && abort_flag->load()) {
                        r.aborted = true;
                        return r;
                    }
                    std::this_thread::sleep_for(
                        std::chrono::milliseconds(10));
                }
            }
            const std::int64_t have_before = have;
            if (cfp) {
                std::fflush(cfp);
                file_seek64(cfp, offset + have_before, SEEK_SET);
            }
            PreparedRequest pc = ctx.p;
            pc.headers["Range"] =
                "bytes=" + std::to_string(offset + have_before) + "-" +
                std::to_string(offset + size - 1);
            pc.base_headers["Range"] = pc.headers["Range"];
            DownloadProgress wrapped;
            if (on_bytes) {
                wrapped = [&, have_before](std::int64_t now,
                                           std::int64_t) {
                    on_bytes(std::min(have_before + now, size));
                };
            }
            // Never accept more than the missing tail, so a
            // Range-ignoring 200 is stopped at the tail size
            // instead of writing past this chunk's slot.
            std::int64_t attempt_cap = size - have_before;
            if (body_cap >= 0)
                attempt_cap = std::min(attempt_cap, body_cap);
            if (cumulative_cap && body_cap >= 0) {
                if (spent >= body_cap) {
                    r.written = have;
                    return r;
                }
                attempt_cap =
                    std::min(attempt_cap, body_cap - spent);
            }
            std::optional<RawResponse> resp;
            {
                ChunkDownloadGuard guard(cfp != nullptr);
                resp = cfp ? raw_fetch(pc, ctx.opts, cfp, ctx.path, wrapped,
                                       ctx.jar.get(), abort_flag,
                                       attempt_cap, cumulative_cap,
                                       ctx.throttle)
                           : raw_fetch(pc, ctx.opts, nullptr, "", wrapped,
                                       ctx.jar.get(), abort_flag,
                                       attempt_cap, cumulative_cap,
                                       ctx.throttle);
            }
            if (cumulative_cap && resp &&
                resp->downloaded_bytes > 0)
                spent += resp->downloaded_bytes;
            if (abort_flag && abort_flag->load()) {
                r.aborted = true;
                r.written = have;
                return r;
            }
            if (resp) last_status = resp->status;
            if (resp && resp->no_retry) {
                // Deterministic redirect refusal (hop limit /
                // refused target): chunk retries would repeat
                // the same chain and re-spend its bodies.
                r.status = resp->status;
                r.written = have;
                return r;
            }
            if (resp && resp->body_overflow) {
                // Body exceeded the racer cap and was dropped:
                // a 200 means Range was ignored and the whole
                // file was on its way into this racer's memory.
                // Report range_ignored (with no bytes) and let
                // the caller reconcile via plain GET instead of
                // buffering racers x file size.
                r.status = resp->status;
                if (resp->status == 200) {
                    r.ok = true;
                    r.range_ignored = true;
                    r.written = 0;
                    if (mem) {
                        mem->clear();
                        mem->shrink_to_fit();
                    }
                    return r;
                }
                if (resp->status >= 400) {
                    last_progress = false;
                    if (++no_progress >= 3) {
                        r.written = have;
                        return r;
                    }
                    continue;  // retry w/ backoff
                }
                r.overflow = cumulative_cap;
                r.written = have;
                return r;  // oversize 206/3xx: retrying repeats it
            }
            std::int64_t attempt_written = 0;
            if (cfp) {
                std::fflush(cfp);
                attempt_written =
                    file_tell64(cfp) - (offset + have_before);
            } else if (resp) {
                attempt_written =
                    static_cast<std::int64_t>(resp->body.size());
            }
            // Content-Range: "bytes START-END/TOTAL" (TOTAL may
            // be "*"; a 416 carries "bytes */TOTAL").  Strict
            // digits, clamped: atoll overflow is UB and junk
            // suffixes were accepted before.
            std::optional<std::int64_t> cr_start;
            if (resp) {
                const std::string& cr = resp->content_range;
                auto parse_num = [](const std::string& t)
                    -> std::optional<std::int64_t> {
                    if (t.empty() || t == "*") return std::nullopt;
                    std::int64_t v = 0;
                    for (char c : t) {
                        if (c < '0' || c > '9') return std::nullopt;
                        int digit = c - '0';
                        if (v > ((std::numeric_limits<
                                      std::int64_t>::max)() -
                                 digit) /
                                    10)
                            v = (std::numeric_limits<
                                 std::int64_t>::max)();
                        else
                            v = v * 10 + digit;
                    }
                    return v;
                };
                size_t sp = cr.rfind(' ');
                size_t dash = cr.find('-', sp == std::string::npos
                                              ? 0
                                              : sp);
                size_t slash = cr.rfind('/');
                if (dash != std::string::npos &&
                    sp != std::string::npos && dash > sp)
                    cr_start = parse_num(
                        cr.substr(sp + 1, dash - sp - 1));
                if (slash != std::string::npos) {
                    if (auto total =
                            parse_num(cr.substr(slash + 1)))
                        r.total = *total;
                }
            }
            // Keep partial bytes only when a 206 proves they
            // are the requested slice (Content-Range start
            // matches the resume point when present).  A 200 /
            // error body written at the resume offset is
            // overwritten by the next attempt, never kept.
            bool progressed = false;
            if (resp && resp->status == 206 &&
                attempt_written > 0 &&
                attempt_written <= size - have_before &&
                (!cr_start ||
                 *cr_start == offset + have_before)) {
                have = have_before + attempt_written;
                if (!cfp) accum += resp->body;
                progressed = true;
                no_progress = 0;
                if (on_bytes) on_bytes(have);
            }
            last_progress = progressed;
            if (!resp || resp->network_error ||
                resp->status >= 400 || attempt_written < 0) {
                if (resp && resp->status == 416 &&
                    offset + have > 0) {
                    r.status = 416;
                    r.written = have;
                    if (have > 0) {
                        // 416 for the resume point proves it
                        // is at/past EOF: the kept prefix is
                        // the whole (short) tail.
                        r.ok = true;
                        if (mem) *mem = accum;
                        return r;
                    }
                    r.ok = true;
                    r.beyond_eof = true;
                    return r;
                }
                if (!progressed && ++no_progress >= 3) {
                    r.written = have;
                    return r;
                }
                continue;
            }
            r.status = resp->status;
            if (resp->status == 200) {
                // Range ignored: the whole file arrived (or is
                // arriving on sibling chunks). Caller
                // reconciles.  On a resume attempt the body is
                // not this chunk's tail, so no bytes are
                // reported as the chunk's.
                r.ok = true;
                r.range_ignored = true;
                if (offset == 0 && have_before == 0) {
                    r.written = attempt_written;
                    r.total = attempt_written;
                    if (mem) *mem = std::move(resp->body);
                } else {
                    r.written = 0;
                    if (mem) {
                        mem->clear();
                        mem->shrink_to_fit();
                    }
                }
                return r;
            }
            if (resp->status == 206) {
                if (have == size ||
                    (r.total > 0 && offset + have >= r.total) ||
                    (r.total < 0 &&
                     attempt_written < size - have_before)) {
                    r.ok = true;
                    r.written = have;
                    if (mem) *mem = accum;
                    return r;
                }
                // Clean but short 206 with a known total past
                // the kept prefix: resume the tail at once.
                if (progressed) continue;
            }
            if (++no_progress >= 3) {
                r.written = have;
                return r;
            }
        }
        r.written = have;
        return r;
    }

    // Fetch one chunk, hedging if it runs long. tail_phase()
    // reports whether every chunk has been claimed (a straggler
    // only blocks completion then; before that, hedging would
    // just add connections competing for the aggregate quota,
    // so it waits for the tail or 4x the delay, whichever first).
    ChunkResult fetch_chunk(std::int64_t offset, std::int64_t size,
                            std::FILE* cfp, std::string* mem,
                            const std::function<bool()>& tail_phase) {
        auto t0 = std::chrono::steady_clock::now();
        ChunkFetchCtx ctx{p, opts, jar, throttle, path};
        // Chunk layer owns retries (sub-range resume in
        // fetch_chunk_attempts); raw_fetch must not multiply
        // them with its own 429/5xx retry loop.
        ctx.opts.retries = 1;
        // Hedging racers fetch into memory and only the winner's
        // bytes are written/delivered, so there is never a write
        // race on the file or a duplicate push into the assembler.
        // That needs the total known up front, a chunk big
        // enough to be worth duplicating, and a bounded size.
        // Memory bound: each racer's body is capped at the chunk
        // size (body_cap below; a Range-ignoring 200 aborts at
        // the cap instead of buffering the whole file per
        // racer), so one race holds at most
        // hedge_racers x chunk_size (default 5 x 1 MiB = 5 MiB),
        // and concurrent in-flight bodies are bounded by
        // (parallel primaries + hedge_max) x chunk_size
        // (default (8+8) x 1 MiB = 16 MiB). The 4 MiB eligibility
        // cap (was 8 MiB) halves the env-tuned worst case;
        // losers additionally free their partial body at the
        // first write after abort (write_to_string).
        // No hedging under a byte cap: racers duplicate the
        // chunk transfer and only the winner is charged, so
        // up to hedge_racers x chunk_size could move against
        // a max_bytes budget that sees one chunk.
        bool eligible = hedge_ms != 0 && hedge_max > 0 &&
                        max_bytes < 0 &&
                        size >= (64 << 10) && size <= (4 << 20) &&
                        (expected_size > 0 || verified_total->load() > 0) &&
                        !failed.load() && !range_ignored.load();
        if (!eligible) {
            // Progress bytes are counted once per chunk across
            // retries: a re-fetched range must not double-count.
            std::int64_t counted = 0;
            auto on_bytes = [&](std::int64_t upto) {
                if (upto > counted) {
                    downloaded->fetch_add(upto - counted);
                    counted = upto;
                    report();
                }
            };
            // body_cap=size in both modes: a server answering a
            // Range request with more than the requested bytes
            // (or ignoring Range with a huge 200) is stopped at
            // the chunk size instead of writing past its slot /
            // buffering the whole file per worker.  With
            // max_bytes set the worker also clamps size so the
            // claimed slots never reach past the cap (plus one
            // probe byte at exactly the cap, below).
            ChunkResult r = fetch_chunk_attempts(
                ctx, offset, size, cfp, mem, cancel_flag.get(),
                progress ? std::function<void(std::int64_t)>(on_bytes)
                         : nullptr,
                size /* body_cap */, max_bytes >= 0);
            apply_result(r, offset);
            if (r.ok)
                record_chunk_time(
                    std::chrono::duration<double>(
                        std::chrono::steady_clock::now() - t0)
                        .count(),
                    false);
            return r;
        }

        auto st = std::make_shared<HedgeRaceState>();
        hedge_coord->add(st);
        auto downloaded_sh = downloaded;
        auto verified_sh = verified_total;
        auto progress_mu_sh = progress_mu;
        auto hedge_inflight_sh = hedge_inflight;
        auto hedge_coord_sh = hedge_coord;
        DownloadProgress outer = progress;
        std::int64_t expected = expected_size;
        auto delay = hedge_delay();

        auto launch = [&](bool is_hedge) {
            // RAII from the moment of counting: if setup or
            // thread creation throws, the guard (still in this
            // scope, or moved into the thread lambda and
            // destroyed with it) decrements hedge_inflight.
            HedgeInflightGuard guard(hedge_inflight_sh,
                                     hedge_coord_sh, is_hedge);
            auto abort_flag =
                std::make_shared<std::atomic<bool>>(false);
            try {
                {
                    std::lock_guard<std::mutex> lock(st->mu);
                    st->aborts.push_back(abort_flag);
                    st->launched++;
                }
                if (http_debug())
                    std::fprintf(stderr,
                                 "[http] hedge %s offset=%lld size=%lld\n",
                                 is_hedge ? "launch" : "primary",
                                 static_cast<long long>(offset),
                                 static_cast<long long>(size));
                // Detached: the loser is aborted, not joined, so
                // a stalled connection cannot add its abort
                // latency (~1s progress-callback cadence) to the
                // tail. Captures are explicit by value: a [=]
                // capture here would re-capture launch's [&]
                // captures by reference and dangle into this
                // stack frame after fetch_chunk returns.
                std::thread(
                    [st, downloaded_sh, verified_sh, progress_mu_sh,
                     outer, expected, ctx, offset, size, abort_flag,
                     guard = std::move(guard)]() mutable {
                        // Nothing may escape a detached thread:
                        // an uncaught exception is terminate().
                        // Record a plain failure instead so the
                        // waiter can launch another racer / give
                        // up. The guard destructs after this
                        // try/catch on every path, decrementing
                        // hedge_inflight and waking slot waiters.
                        try {
                            std::string local_mem;
                            auto on_bytes =
                                [st, downloaded_sh, verified_sh,
                                 progress_mu_sh, outer,
                                 expected](std::int64_t upto) {
                                    if (!outer) return;
                                    std::lock_guard<std::mutex> pg(
                                        *progress_mu_sh);
                                    {
                                        std::lock_guard<std::mutex>
                                            lock(st->mu);
                                        if (st->decided ||
                                            upto <= st->counted)
                                            return;
                                        downloaded_sh->fetch_add(
                                            upto - st->counted);
                                        st->counted = upto;
                                    }
                                    std::int64_t vt =
                                        verified_sh->load();
                                    outer(downloaded_sh->load(),
                                          vt > 0 ? vt : expected);
                                };
                            ChunkResult r = fetch_chunk_attempts(
                                ctx, offset, size, nullptr,
                                &local_mem, abort_flag.get(),
                                outer ? std::function<void(
                                            std::int64_t)>(on_bytes)
                                      : nullptr,
                                size /* body_cap */);
                            // Lock order progress_mu -> st->mu
                            // (as on_bytes): setting decided
                            // under progress_mu guarantees no
                            // progress call after the winner is
                            // chosen, so a detached loser can
                            // never touch the caller's progress
                            // closure after download returns.
                            std::lock_guard<std::mutex> pg(
                                *progress_mu_sh);
                            std::lock_guard<std::mutex> lock(st->mu);
                            st->finished++;
                            if (r.ok && !st->have_result) {
                                st->have_result = true;
                                st->decided = true;
                                st->result = r;
                                st->mem = std::move(local_mem);
                                for (auto& a : st->aborts)
                                    if (a != abort_flag)
                                        a->store(true);
                            } else {
                                // Loser/failure bytes are dead
                                // weight; free them now rather
                                // than at thread exit.
                                local_mem.clear();
                                local_mem.shrink_to_fit();
                                if (!r.ok && !r.aborted &&
                                    !st->have_result)
                                    st->result = r;  // last failure
                            }
                            st->cv.notify_all();
                        } catch (...) {
                            try {
                                std::lock_guard<std::mutex> pg(
                                    *progress_mu_sh);
                                std::lock_guard<std::mutex> lock(
                                    st->mu);
                                st->finished++;
                                if (!st->have_result)
                                    st->result = ChunkResult{};
                                st->cv.notify_all();
                            } catch (...) {
                            }
                        }
                    })
                    .detach();
            } catch (...) {
                // Setup/thread creation failed: count this racer
                // as finished-failed so the waiter does not wait
                // for a thread that never started. (If launched
                // was not yet incremented, finished>launched is
                // still read as all-failed by the waiter.)
                try {
                    std::lock_guard<std::mutex> lock(st->mu);
                    st->finished++;
                    if (!st->have_result) st->result = ChunkResult{};
                    st->cv.notify_all();
                } catch (...) {
                }
            }
        };

        launch(false);
        auto next_hedge_at = t0 + delay;
        ChunkResult result;
        std::string winner_mem;
        int launched = 1;
        // Notify-driven wait, no polling: racers notify on
        // finish, request_cancel wakes every race through
        // hedge_coord, a hedge slot freeing in another race
        // wakes through HedgeInflightGuard, and workers wake
        // races when the tail phase may have started. The only
        // timed wake is the next hedge deadline itself.
        for (;;) {
            std::unique_lock<std::mutex> lock(st->mu);
            if (st->have_result) {
                result = st->result;
                winner_mem = std::move(st->mem);
                launched = st->launched;
                break;
            }
            if (cancel_flag->load()) {
                for (auto& a : st->aborts) a->store(true);
                if (st->finished >= st->launched) {
                    result = st->result;
                    result.aborted = true;
                    launched = st->launched;
                    break;
                }
                st->cv.wait(lock);  // racer finish notifies
                continue;
            }
            bool all_failed = st->finished >= st->launched;
            if (all_failed && st->launched >= hedge_racers) {
                result = st->result;
                launched = st->launched;
                break;
            }
            auto now = std::chrono::steady_clock::now();
            bool want_hedge =
                st->launched < hedge_racers && !failed.load() &&
                !range_ignored.load() &&
                (all_failed ||
                 (now >= next_hedge_at &&
                  (tail_phase() || now >= t0 + delay * 4)));
            if (want_hedge &&
                hedge_inflight_sh->load() < hedge_max) {
                lock.unlock();
                launch(true);
                next_hedge_at = now + delay;
                continue;
            }
            if (want_hedge || st->launched >= hedge_racers ||
                failed.load() || range_ignored.load()) {
                // Blocked on a hedge slot, out of racers, or
                // hedging no longer wanted: only a racer
                // finish / cancel / slot-free notify can change
                // anything, and all of those notify.
                st->cv.wait(lock);
            } else {
                // Waiting for the hedge deadline: next_hedge_at,
                // or t0+4*delay when past it but not yet in the
                // tail phase (a tail-phase notify wakes earlier).
                auto deadline = now < next_hedge_at
                                    ? next_hedge_at
                                    : t0 + delay * 4;
                st->cv.wait_until(lock, deadline);
            }
        }
        result.hedged = launched > 1;
        if (result.ok) {
            if (cfp) {
                // Winner-only write at the chunk offset.
                std::fflush(cfp);
                file_seek64(cfp, offset, SEEK_SET);
                if (!winner_mem.empty() &&
                    std::fwrite(winner_mem.data(), 1, winner_mem.size(),
                                cfp) != winner_mem.size()) {
                    result.ok = false;
                }
                std::fflush(cfp);
            } else if (mem) {
                *mem = std::move(winner_mem);
            }
            apply_result(result, offset);
            record_chunk_time(
                std::chrono::duration<double>(
                    std::chrono::steady_clock::now() - t0)
                    .count(),
                result.hedged);
        }
        return result;
    }

    // Queue one finished chunk for in-order delivery to the sink.
    void deliver(std::int64_t offset, std::string data) {
        std::unique_lock<std::mutex> lock(mu);
        // Backpressure on total buffered bytes: deliver queue +
        // assembler pending. Counting only the queue let a slow
        // head chunk accumulate the rest of the file in pending_.
        // The missing head chunk itself always passes: it drains
        // pending into the queue (a move, not growth, beyond its
        // own bytes), and blocking it when pending alone fills
        // the limit would deadlock (the sink has nothing to drain).
        cv.wait(lock, [&] {
            return sink_failed.load() || failed.load() ||
                   offset == assembler->delivered() ||
                   queued_bytes + assembler->pending_bytes() <
                       stream_buffer_limit;
        });
        if (sink_failed || failed) return;
        for (auto& piece : assembler->push(offset, std::move(data))) {
            queued_bytes += static_cast<std::int64_t>(piece.size());
            deliver_queue.push_back(std::move(piece));
        }
        cv.notify_all();
    }

    void start_deliver_thread() {
        if (!sink) return;
        deliver_thread = std::thread([this] {
            for (;;) {
                std::string piece;
                {
                    std::unique_lock<std::mutex> lock(mu);
                    cv.wait(lock, [&] {
                        return deliver_done || !deliver_queue.empty();
                    });
                    if (deliver_queue.empty()) return;
                    piece = std::move(deliver_queue.front());
                    deliver_queue.pop_front();
                    queued_bytes -=
                        static_cast<std::int64_t>(piece.size());
                    cv.notify_all();
                }
                bool sink_ok = false;
                try {
                    sink_ok = sink(piece.data(), piece.size());
                } catch (...) {
                    sink_ok = false;  // throwing sink = failed sink
                }
                if (!sink_ok) {
                    sink_failed = true;
                    request_cancel();
                    return;
                }
            }
        });
    }

    void finish_deliver_thread() {
        if (!deliver_thread.joinable()) return;
        {
            std::lock_guard<std::mutex> lock(mu);
            deliver_done = true;
            cv.notify_all();
        }
        deliver_thread.join();
    }

    // Fetch chunks covering [begin, end); end < 0 = unknown total,
    // speculative first wave then learn from Content-Range.
    void run_workers(std::int64_t begin, std::int64_t end) {
        std::atomic<std::int64_t> next_index{0};
        std::atomic<int> inflight{0};
        auto worker_impl = [&]() {
            std::FILE* cfp = nullptr;
            if (!path.empty()) {
                cfp = open_output_file(path, true);
                if (!cfp) {
                    failed = true;
                    request_cancel();  // wakes cv + hedge races
                    return;
                }
            }
            for (;;) {
                if (failed || sink_failed || range_ignored) break;
                std::int64_t i = next_index.fetch_add(1);
                // Claiming a chunk may start the tail phase;
                // wake hedge waiters to re-check tail_phase()
                // instead of sleeping to their 4x deadline.
                hedge_coord->notify_all();
                std::int64_t offset = begin + i * chunk;
                std::int64_t stop = end;
                if (stop < 0) {
                    // Unknown total: only the first `parallel`
                    // chunks are speculative; the rest wait until
                    // a Content-Range (or a short/416 chunk) tells
                    // us the size, or the wave drains.
                    std::unique_lock<std::mutex> lock(mu);
                    cv.wait(lock, [&] {
                        return failed.load() || sink_failed.load() ||
                               range_ignored.load() ||
                               verified_total->load() > 0 ||
                               i < parallel || inflight.load() == 0;
                    });
                    stop = verified_total->load();
                }
                if (failed || sink_failed || range_ignored) break;
                std::int64_t verified = verified_total->load();
                if (verified > 0 && (stop < 0 || verified < stop))
                    stop = verified;
                if (stop > 0 && offset >= stop) break;
                std::int64_t beyond = min_beyond_offset.load();
                if (beyond > 0 && offset >= beyond) break;
                std::int64_t size = chunk;
                if (stop > 0) size = std::min(chunk, stop - offset);
                if (max_bytes >= 0) {
                    if (offset > max_bytes) break;
                    // Never claim past the cap.  A 1-byte probe
                    // at offset == max_bytes distinguishes
                    // "exactly at the limit" (416 / short read)
                    // from "over it" when no Content-Range total
                    // ever arrives; learn_total cancels as soon
                    // as a total over the cap is known.
                    std::int64_t room = max_bytes - offset +
                                        (offset == max_bytes ? 1 : 0);
                    if (size > room) size = room;
                }
                inflight.fetch_add(1);
                std::string mem;
                auto tail_phase = [&]() {
                    std::int64_t stop_at = end;
                    std::int64_t vt = verified_total->load();
                    if (vt > 0 && (stop_at < 0 || vt < stop_at))
                        stop_at = vt;
                    return stop_at > 0 &&
                           begin + next_index.load() * chunk >= stop_at;
                };
                ChunkResult r = fetch_chunk(offset, size, cfp,
                                            sink ? &mem : nullptr,
                                            tail_phase);
                inflight.fetch_sub(1);
                if (r.total > 0) learn_total(r.total);
                if (r.range_ignored) {
                    range_ignored = true;
                    request_cancel();
                    if (sink && offset == 0 && !mem.empty())
                        deliver(0, std::move(mem));
                    std::lock_guard<std::mutex> lock(mu);
                    cv.notify_all();
                    break;
                }
                if (!r.ok) {
                    failed = true;
                    request_cancel();
                    std::lock_guard<std::mutex> lock(mu);
                    cv.notify_all();
                    break;
                }
                if (!r.beyond_eof) {
                    std::int64_t end_covered = offset + r.written;
                    std::int64_t cur = covered_end.load();
                    while (end_covered > cur &&
                           !covered_end.compare_exchange_weak(cur, end_covered)) {
                    }
                    if (r.written < size && verified_total->load() < 0 &&
                        r.status == 206)
                        learn_total(offset + r.written);
                    if (sink && !mem.empty()) deliver(offset, std::move(mem));
                }
                // Exact-multiple file with no Content-Range total:
                // a 416 at the first uncovered offset pins the size.
                beyond = min_beyond_offset.load();
                if (beyond > 0 && covered_end.load() >= beyond)
                    learn_total(beyond);
                {
                    std::lock_guard<std::mutex> lock(mu);
                    cv.notify_all();
                }
                // learn_total above may have started the tail
                // phase for a waiting race.
                hedge_coord->notify_all();
            }
            if (cfp) std::fclose(cfp);
        };
        // An exception escaping a worker thread is terminate();
        // turn it into a plain download failure + cancel.
        auto worker = [&]() {
            try {
                worker_impl();
            } catch (...) {
                failed = true;
                request_cancel();
            }
        };
        if (parallel <= 1) {
            worker();
        } else {
            std::vector<std::thread> threads;
            for (int i = 0; i < parallel; ++i) threads.emplace_back(worker);
            for (auto& t : threads) t.join();
        }
    }

    // Plain single GET (Range ignored / chunking disabled).
    // When the total is known (format metadata / a verified
    // Content-Range) or a byte cap bounds the transfer, a
    // connection cut mid-body resumes with Range from the
    // partial file instead of restarting from zero: a server
    // that cuts every connection at a fixed boundary
    // (~800KiB on Termux/googlevideo) otherwise fails
    // deterministically however many restarts run.  The cap
    // on a resume attempt is the missing tail, so a
    // Range-ignoring 200 overflows instead of appending the
    // whole file after the partial prefix; that case (and a
    // wrong size hint) restarts from zero once, unbounded by
    // the hint.  max_bytes stays a cumulative transfer
    // budget across every attempt, redirect hop and retry
    // body included, exactly as the single-GET form charged
    // it; the deadline in opts is honoured by the backend
    // on every attempt.
    std::optional<std::int64_t> plain_get() {
        if (!path.empty()) {
            std::FILE* fp = open_output_file(path, false);
            if (!fp) return std::nullopt;
            // A fresh abort flag, not cancel_flag: the chunked
            // path sets that when Range is ignored, which is
            // exactly when this plain GET takes over.
            std::atomic<bool> plain_abort{false};
            bool has_range = false;
            for (const auto& [k, v] : p.headers) {
                (void)v;
                has_range |= lower(k) == "range";
            }
            std::int64_t total_known = verified_total->load();
            if (total_known <= 0) total_known = expected_size;
            const bool resume_enabled =
                !has_range && (total_known > 0 || max_bytes >= 0);
            if (!resume_enabled) {
                auto resp = raw_fetch(
                    p, opts, fp, path, progress, jar.get(),
                    &plain_abort, max_bytes,
                    /*cumulative_cap=*/true, throttle);
                std::fclose(fp);
                if (resp && resp->body_overflow && max_bytes >= 0)
                    over_limit = true;
                if (!resp || resp->status >= 400 ||
                    resp->body_overflow || resp->network_error)
                    return std::nullopt;
                std::int64_t size = -1;
                if (std::FILE* in = std::fopen(path.c_str(), "rb")) {
                    file_seek64(in, 0, SEEK_END);
                    size = file_tell64(in);
                    std::fclose(in);
                }
                return size >= 0 ? std::optional<std::int64_t>(size)
                                 : std::nullopt;
            }
            HttpOptions one = opts;
            one.retries = 1;  // this loop owns resume/retries
            std::int64_t have = 0;
            std::int64_t spent = 0;  // cumulative transfer budget
            int no_progress = 0;
            int restarts = 0;
            auto file_size_now = [&]() -> std::int64_t {
                std::fflush(fp);
                file_seek64(fp, 0, SEEK_END);
                return file_tell64(fp);
            };
            auto truncate_to = [&](std::int64_t n) {
                std::fflush(fp);
                if (ftruncate(fileno(fp), static_cast<off_t>(n)) != 0)
                    (void)ftruncate(fileno(fp), 0);
                file_seek64(fp, n, SEEK_SET);
            };
            for (int attempt = 0; attempt < 64; ++attempt) {
                const std::int64_t have_before = have;
                if (total_known > 0 && have_before >= total_known) {
                    truncate_to(total_known);
                    std::fclose(fp);
                    return total_known;
                }
                const bool resume_attempt = have_before > 0;
                PreparedRequest pc = p;
                if (resume_attempt) {
                    pc.headers["Range"] =
                        "bytes=" + std::to_string(have_before) + "-";
                    pc.base_headers["Range"] = pc.headers["Range"];
                }
                std::fflush(fp);
                file_seek64(fp, have_before, SEEK_SET);
                // Attempt cap: the missing tail, further
                // bounded by the remaining max_bytes budget.
                std::int64_t cap = -1;
                if (total_known > 0) cap = total_known - have_before;
                if (max_bytes >= 0) {
                    std::int64_t room =
                        std::min(max_bytes - spent,
                                 max_bytes - have_before);
                    cap = cap < 0 ? room : std::min(cap, room);
                }
                if (cap < 0 && max_bytes >= 0) {
                    over_limit = true;
                    std::fclose(fp);
                    return std::nullopt;
                }
                DownloadProgress wrapped;
                if (progress) {
                    wrapped = [&, have_before](std::int64_t now,
                                               std::int64_t) {
                        progress(have_before + now,
                                 total_known > 0 ? total_known
                                                 : -1);
                    };
                }
                auto resp = raw_fetch(
                    pc, one, fp, path, wrapped, jar.get(),
                    &plain_abort, cap,
                    /*cumulative_cap=*/max_bytes >= 0, throttle);
                if (resp && resp->downloaded_bytes > 0)
                    spent += resp->downloaded_bytes;
                std::int64_t size = file_size_now();
                if (size < 0) size = have_before;
                // Learn the real total from a 206/416.
                if (resp && (resp->status == 206 ||
                             resp->status == 416)) {
                    size_t slash = resp->content_range.rfind('/');
                    if (slash != std::string::npos) {
                        std::string t =
                            resp->content_range.substr(slash + 1);
                        std::int64_t v = 0;
                        bool ok = !t.empty() && t != "*";
                        for (char c : t) {
                            if (c < '0' || c > '9') {
                                ok = false;
                                break;
                            }
                            int digit = c - '0';
                            if (v > ((std::numeric_limits<
                                          std::int64_t>::max)() -
                                     digit) /
                                        10)
                                v = (std::numeric_limits<
                                     std::int64_t>::max)();
                            else
                                v = v * 10 + digit;
                        }
                        if (ok && v > 0) total_known = v;
                    }
                }
                auto restart_from_zero = [&]() -> bool {
                    // Range ignored on resume, or the size
                    // hint was wrong: one clean restart with
                    // no hint cap (max_bytes still bounds).
                    if (restarts >= 1) return false;
                    ++restarts;
                    total_known = -1;
                    have = 0;
                    truncate_to(0);
                    no_progress = 0;
                    return true;
                };
                if (resp && resp->body_overflow) {
                    if (max_bytes >= 0 && spent > max_bytes) {
                        over_limit = true;
                        std::fclose(fp);
                        return std::nullopt;
                    }
                    // Overflow against the hint tail cap: the
                    // body is larger than the hint (or Range
                    // was ignored on resume).
                    truncate_to(have_before);
                    if (restart_from_zero()) continue;
                    if (max_bytes >= 0) over_limit = true;
                    std::fclose(fp);
                    return std::nullopt;
                }
                if (resp && !resp->network_error &&
                    resp->status < 400) {
                    if (resume_attempt && resp->status != 206) {
                        // Whole file appended after the prefix.
                        truncate_to(have_before);
                        if (restart_from_zero()) continue;
                        std::fclose(fp);
                        return std::nullopt;
                    }
                    if (total_known > 0 && size < total_known &&
                        size > have_before) {
                        // Clean EOF short of the known total:
                        // resume the tail.
                        have = size;
                        no_progress = 0;
                        continue;
                    }
                    std::fclose(fp);
                    return size;
                }
                if (resp && resp->status == 416 &&
                    have_before > 0) {
                    // Resume point at/past EOF.
                    truncate_to(have_before);
                    std::fclose(fp);
                    return have_before;
                }
                // Failure: keep a proven prefix, drop anything
                // else appended this attempt (error page, or a
                // Range-ignoring 200 prefix on resume).
                bool keep = resp && size > have_before &&
                            ((resume_attempt &&
                              resp->status == 206) ||
                             (!resume_attempt &&
                              (resp->status == 200 ||
                               resp->status == 206)));
                if (keep) {
                    have = size;
                    no_progress = 0;
                    continue;
                }
                truncate_to(have_before);
                if (resp && resp->status >= 300 &&
                    resp->status < 400) {
                    // Redirect limit exhausted (raw_fetch already
                    // followed the chain): retrying repeats the
                    // whole chain and re-spends its bodies.
                    std::fclose(fp);
                    return std::nullopt;
                }
                if (resume_attempt && resp &&
                    resp->status == 200) {
                    if (restart_from_zero()) continue;
                    std::fclose(fp);
                    return std::nullopt;
                }
                if (++no_progress >= 3) {
                    std::fclose(fp);
                    return std::nullopt;
                }
                // Backoff before re-asking (429/5xx longer,
                // mirroring raw_fetch).
                int slices =
                    (resp && (resp->status == 429 ||
                              resp->status >= 500)
                         ? 100
                         : 30) *
                    no_progress;
                for (int i = 0; i < slices; ++i)
                    std::this_thread::sleep_for(
                        std::chrono::milliseconds(10));
            }
            std::fclose(fp);
            return std::nullopt;
        }
#ifdef YTDLP_POSIX
        // Stream: go through a temp file so redirects/retries keep
        // the file semantics, then feed the sink.
        std::string tmp = make_temp_file("stream");
        if (tmp.empty()) return std::nullopt;
        std::string saved_path = path;
        path = tmp;
        auto size = plain_get();
        path = saved_path;
        if (!size) {
            std::remove(tmp.c_str());
            return std::nullopt;
        }
        std::FILE* in = std::fopen(tmp.c_str(), "rb");
        if (!in) {
            std::remove(tmp.c_str());
            return std::nullopt;
        }
        char block[262144];
        size_t n;
        bool ok = true;
        while ((n = std::fread(block, 1, sizeof(block), in)) > 0) {
            if (!sink(block, n)) {
                ok = false;
                break;
            }
        }
        std::fclose(in);
        std::remove(tmp.c_str());
        return ok ? size : std::nullopt;
#else
        return std::nullopt;
#endif
    }

    std::optional<std::int64_t> run() {
#ifdef YTDLP_POSIX
        std::int64_t chunk_override = opts.http_chunk_size;
        bool chunking_off = false;
        if (const char* env = std::getenv("YTDLP_CPP_CHUNK_SIZE")) {
            chunk_override = std::atoll(env);
            chunking_off = chunk_override == 0;
        }
        int parallel_override = 0;
        if (const char* env = std::getenv("YTDLP_CPP_PARALLEL"))
            parallel_override = std::atoi(env);
        if (const char* env =
                std::getenv("YTDLP_CPP_STREAM_BUFFER_BYTES")) {
            stream_buffer_limit = std::atoll(env);
            if (stream_buffer_limit < (64 << 10))
                stream_buffer_limit = 64 << 10;
        }
        if (const char* env = std::getenv("YTDLP_CPP_HEDGE_MS"))
            hedge_ms = std::atol(env);
        if (const char* env = std::getenv("YTDLP_CPP_HEDGE_MAX")) {
            hedge_max = std::atoi(env);
            if (hedge_max < 0) hedge_max = 0;
            if (hedge_max > 16) hedge_max = 16;
        }
        if (const char* env = std::getenv("YTDLP_CPP_HEDGE_RACERS")) {
            hedge_racers = std::atoi(env);
            if (hedge_racers < 1) hedge_racers = 1;
            if (hedge_racers > 8) hedge_racers = 8;
        }
        bool has_range = false;
        for (const auto& [k, v] : p.headers) {
            (void)v;
            has_range |= lower(k) == "range";
        }
        if (chunking_off || has_range || !load_curl() ||
            (max_bytes >= 0 && expected_size > max_bytes))
            return plain_get();

        ParallelDownloadPlan plan = parallel_download_plan(
            expected_size, chunk_override, parallel_override);
        chunk = plan.chunk_size;
        parallel = plan.parallel;
        if (sink) assembler.emplace(chunk, expected_size);
        if (!path.empty()) {
            std::FILE* fp = open_output_file(path, false);
            if (!fp) return std::nullopt;
            if (expected_size > 0) {
                // expected_size is an untrusted metadata hint:
                // preallocating it at face value lets a hostile
                // filesize claim a multi-exabyte sparse file (or
                // fail the whole download on filesystems that
                // refuse it) for a small real body.  Cap the
                // preallocation and treat failure as non-fatal;
                // workers extend the file at their offsets and
                // the final ftruncate uses the verified total.
                constexpr std::int64_t kMaxPrealloc = std::int64_t(1) << 40;
                std::int64_t prealloc = std::min(expected_size, kMaxPrealloc);
                if (max_bytes >= 0) prealloc = std::min(prealloc, max_bytes);
                if (ftruncate(fileno(fp), static_cast<off_t>(prealloc)) != 0)
                    (void)ftruncate(fileno(fp), 0);
            }
            std::fclose(fp);
        }
        start_deliver_thread();
        run_workers(0, expected_size);
        if (max_bytes >= 0 && covered_end.load() > max_bytes) {
            // The probe byte at the cap landed: the file is
            // over the limit even though no total ever arrived.
            over_limit = true;
            finish_deliver_thread();
            return std::nullopt;
        }
        // A wrong-hint tail is fetched below; keep the delivery
        // thread alive across it, finish after the last pass.
        if (sink_failed) {
            finish_deliver_thread();
            return std::nullopt;
        }
        if (over_limit.load()) {
            finish_deliver_thread();
            return std::nullopt;
        }
        if (range_ignored) {
            if (sink) {
                finish_deliver_thread();
                {
                    std::lock_guard<std::mutex> lock(mu);
                    if (!sink_failed && assembler->complete())
                        return assembler->delivered();
                    if (sink_failed || assembler->delivered() > 0 ||
                        queued_bytes > 0) {
                        // Partial bytes may already have reached
                        // the sink; a plain-GET retry would
                        // duplicate them. Fail and let the caller
                        // fall back to a fresh download.
                        return std::nullopt;
                    }
                }
                // Nothing was delivered (e.g. the capped first
                // chunk overflowed on a Range-ignoring 200):
                // a plain capped GET is safe and decides the
                // limit instead of failing generically.
                downloaded->store(0);
                return plain_get();
            } else if (whole_file_bytes.load() > 0 &&
                       !wrote_beyond_zero.load()) {
                // Whole file landed at offset 0 untouched by
                // sibling chunks; just drop the pre-sized tail.
                if (std::FILE* fp = open_output_file(path, true)) {
                    int rc = ftruncate(
                        fileno(fp),
                        static_cast<off_t>(whole_file_bytes.load()));
                    std::fclose(fp);
                    if (rc == 0) return whole_file_bytes.load();
                }
            }
            downloaded->store(0);
            return plain_get();
        }
        if (failed) {
            finish_deliver_thread();
            return std::nullopt;
        }
        std::int64_t total = verified_total->load();
        if (max_bytes >= 0 && total > max_bytes) {
            over_limit = true;
            finish_deliver_thread();
            return std::nullopt;
        }
        if (total < 0 && min_beyond_offset.load() > 0)
            total = min_beyond_offset.load();
        // No Content-Range total ever arrived, but every chunk up
        // to the hint landed: the hint was the size.
        if (total < 0 && expected_size > 0 &&
            covered_end.load() >= expected_size)
            total = expected_size;
        if (total < 0) {
            finish_deliver_thread();
            return std::nullopt;
        }
        // Hint was smaller than the real file: fetch the tail the
        // first pass never claimed.
        if (covered_end.load() < total) {
            run_workers(covered_end.load(), total);
            if (failed || sink_failed) {
                finish_deliver_thread();
                return std::nullopt;
            }
            if (range_ignored) {
                finish_deliver_thread();
                return std::nullopt;  // see partial-sink note above
            }
        }
        if (sink) {
            finish_deliver_thread();
            std::lock_guard<std::mutex> lock(mu);
            if (sink_failed || !assembler->complete())
                return std::nullopt;
            if (progress) {
                std::lock_guard<std::mutex> lock(*progress_mu);
                progress(total, total);
            }
            return total;
        }
        if (std::FILE* fp = open_output_file(path, true)) {
            int rc = ftruncate(fileno(fp), static_cast<off_t>(total));
            std::fclose(fp);
            if (rc != 0) return std::nullopt;
        } else {
            return std::nullopt;
        }
        if (progress) {
            std::lock_guard<std::mutex> lock(*progress_mu);
            progress(total, total);
        }
        return total;
#else
        return plain_get();
#endif
    }
};

}  // namespace http_detail

std::optional<std::int64_t> HttpSession::download_file(
    const std::string& url,
    const std::map<std::string, std::string>& headers,
    const std::string& path, const DownloadProgress& progress,
    std::int64_t expected_size, std::int64_t max_bytes,
    bool* max_bytes_exceeded) {
    // Never write through a symlink at the destination: the
    // fopen("wb")/chunk-reopen paths below would truncate the
    // link target, which may be outside the download directory.
    // Callers that want overwrite semantics write a temp file
    // and rename it over the link instead (see cli.cpp).
    {
        std::error_code ec;
        if (std::filesystem::is_symlink(
                std::filesystem::symlink_status(path, ec)))
            return std::nullopt;
    }
    if (is_file_url(url)) {
        if (!impl_->opts.enable_file_urls) return std::nullopt;
        return http_detail::file_url_download(
            url, headers, path, nullptr, progress, max_bytes,
            max_bytes_exceeded);
    }
    FetchRequest req;
    req.url = url;
    req.headers = headers;
    auto prepared = prepare(req, impl_->opts, impl_->jar.get());
    if (!prepared) return std::nullopt;  // bad scheme/headers: no file touched
    ChunkedDownload dl;
    dl.p = std::move(*prepared);
    dl.opts = impl_->opts;
    dl.opts.timeout_sec = 0;  // downloads may be long; connect timeout stays
    dl.opts.allow_http2 = false;  // media: HTTP/1.1 chunks (see HttpOptions)
    dl.jar = impl_->jar;
    dl.throttle = impl_->throttle;
    dl.path = path;
    dl.progress = progress;
    dl.expected_size = expected_size;
    dl.max_bytes = max_bytes;
    auto size = dl.run();
    if (max_bytes_exceeded) *max_bytes_exceeded = dl.over_limit.load();
    if (!size) remove_partial_output(path);
    return size;
}

std::optional<std::int64_t> HttpSession::download_stream(
    const std::string& url,
    const std::map<std::string, std::string>& headers,
    const DownloadSink& sink, const DownloadProgress& progress,
    std::int64_t expected_size, std::int64_t max_bytes,
    bool* max_bytes_exceeded) {
    if (is_file_url(url)) {
        if (!impl_->opts.enable_file_urls) return std::nullopt;
        return http_detail::file_url_download(
            url, headers, "", sink, progress, max_bytes,
            max_bytes_exceeded);
    }
    FetchRequest req;
    req.url = url;
    req.headers = headers;
    auto prepared = prepare(req, impl_->opts, impl_->jar.get());
    if (!prepared) return std::nullopt;
    ChunkedDownload dl;
    dl.p = std::move(*prepared);
    dl.opts = impl_->opts;
    dl.opts.timeout_sec = 0;
    dl.opts.allow_http2 = false;
    dl.jar = impl_->jar;
    dl.throttle = impl_->throttle;
    dl.sink = sink;
    dl.progress = progress;
    dl.expected_size = expected_size;
    dl.max_bytes = max_bytes;
    auto size = dl.run();
    if (max_bytes_exceeded) *max_bytes_exceeded = dl.over_limit.load();
    return size;
}



}  // namespace ytdlp
