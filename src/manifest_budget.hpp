// Shared construction budget for manifest parsing (MPD / ISM /
// F4M / SMIL / m3u8).
//
// A manifest is untrusted input, and its expensive parts are
// shared: one Period-level BaseURL, one AdaptationSet media
// template, one ISM Url pattern, one m3u8 base URL.  Every
// representation/track/format built from them retains its own
// copy of the shared strings (format dicts hold std::strings by
// value), so a ~1 MB shared BaseURL with 1000 representations
// used to retain ~1 GB from a ~1 MB manifest while the old
// fragment budget -- charged only when fragment entries were
// generated -- never saw the format dicts at all.  The same
// applied to plain track count: 10000 ISM QualityLevels each
// retained a format dict (plus download params) even after the
// fragment budget was spent.
//
// This budget is therefore charged *before* a format/track is
// built, for:
//  - count: one slot per retained format or subtitle track;
//  - retained bytes: the string bytes the format will retain
//    (URLs, ids, language, codec-private data, ...) plus a
//    fixed per-format overhead for the dict itself, its entry
//    vector and its string allocations;
//  - fragments: the pre-existing per-fragment charge (expanded
//    URL length plus per-entry overhead), kept in its own pool
//    so fragment truncation counts are unchanged;
//  - sub-manifest hops: one slot per manifest fetch (the
//    top-level document, an F4M media entry pointing at
//    another manifest, a SMIL entry, an HLS variant playlist
//    fetched to count its discontinuities, a SMIL plain
//    entry's validation fetch, ...), plus the downloaded
//    byte count, charged in request_webpage_budgeted so no
//    parser can fetch a manifest document uncharged.  The
//    depth cap alone does not bound the total: a branching
//    chain of tiny manifests hops ~100k times within depth 8
//    before the retained-byte pool (charged ~512 bytes a hop)
//    binds, and each hop is a network fetch;
//  - template preparation: the source bytes of each DASH
//    segment template actually prepared (regex passes over
//    it).  A cache miss used to re-prepare a shared template
//    per representation with no charge at all once the cache
//    held its few entries, so preparation work -- not retained
//    bytes -- was the amplification.
//
// One ManifestBudget is meant to be shared by every manifest
// that contributes to one result: ManifestDeps carries it
// through sub-manifest recursion, M3u8Opts carries it into the
// HLS parser, and ExtractContext owns one for the whole
// extraction, so successive top-level manifest calls for one
// item (an extractor fetching several m3u8/MPD/SMIL/F4M
// manifests, JWPlayer sources, ...) draw from a single pool
// instead of a fresh full allowance each.  During an
// extraction the context's budget is also the ambient budget
// (ScopedManifestBudget below), so extractor code that calls a
// manifest parser directly -- without threading deps/opts
// through -- still shares it.  A library caller parsing
// several manifests for one item can likewise create one
// budget and hand the same shared_ptr to each parse.  When no
// budget is supplied and none is ambient the parsers create a
// local one, so a single manifest is still bounded on its
// own.  Exhaustion truncates (the format/track is skipped,
// with one warning), it does not throw: a hostile manifest
// degrades to fewer formats, like fragment truncation.
#pragma once

#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "infodict.hpp"

namespace ytdlp {

struct ManifestBudget {
    // Real manifests carry at most a few hundred formats/tracks
    // (video ladder + audio languages + subtitles + storyboards).
    static constexpr long long kMaxFormats = 4096;
    // Retained format/track bytes.  With the per-format overhead
    // charge below this bounds the retained format list to
    // roughly this many bytes of real RSS, however the shared
    // strings are distributed across formats.
    static constexpr long long kMaxRetainedBytes = 64LL << 20;
    // A format dict is ~15 entries of pair<string, Value> plus
    // the strings' allocations and the fragments/download-params
    // containers: a few KB beyond the string bytes themselves.
    static constexpr long long kFormatOverheadCharge = 4096;
    // Fragment pool (unchanged from the original FragmentBudget):
    // 1M fragments / 64 MiB of expanded-URL-plus-overhead charge.
    // The byte pool binds first at ~131072 short-URL fragments,
    // still far above a real VOD manifest.
    static constexpr long long kMaxFragments = 1000000;
    static constexpr long long kMaxFragmentBytes = 64LL << 20;
    static constexpr long long kFragmentOverheadCharge = 512;

    // Sub-manifest nesting (F4M media pointing at another F4M,
    // SMIL pointing at F4M, ...).  The byte budget alone allows
    // ~100k hops of a tiny self-referential manifest, which
    // overflows the stack long before it binds; real nesting is
    // two or three deep.
    static constexpr int kMaxSubManifestDepth = 8;
    // Total sub-manifest fetches for one result, however they
    // branch: real nesting is a handful of hops (SMIL -> F4M,
    // Akamai's f4m+m3u8 pair, one variant playlist per HLS
    // rendition when splitting at discontinuities), so a few
    // hundred is far above any real manifest.  The fetched
    // bytes are pooled too, so a few hundred multi-megabyte
    // sub-manifests cannot add up to gigabytes of downloads.
    static constexpr long long kMaxSubManifestHops = 256;
    static constexpr long long kMaxSubManifestBytes = 64LL << 20;
    // Total DASH template source bytes prepared.  Real
    // templates are a few hundred bytes and a manifest carries
    // a handful of distinct ones; this only binds when
    // preparation itself is being amplified.
    static constexpr long long kMaxPrepareBytes = 64LL << 20;

    long long formats_left = kMaxFormats;
    long long retained_bytes_left = kMaxRetainedBytes;
    long long fragments_left = kMaxFragments;
    long long fragment_bytes_left = kMaxFragmentBytes;
    long long hops_left = kMaxSubManifestHops;
    long long hop_bytes_left = kMaxSubManifestBytes;
    long long prepare_bytes_left = kMaxPrepareBytes;
    bool warned_formats = false;
    bool warned_fragments = false;
    bool warned_hops = false;
    bool warned_prepare = false;
    int sub_manifest_depth = 0;

    using WarnFn = std::function<void(const std::string&)>;

    // Charge one retained format/track: a count slot plus its
    // retained string bytes and the per-format overhead.  Call
    // before copying the shared strings into the format; false
    // when exhausted (skip the format/track).
    bool take_format(const WarnFn& warn, long long retained_bytes) {
        if (retained_bytes < 0) retained_bytes = 0;
        if (formats_left > 0 &&
            retained_bytes <= retained_bytes_left - kFormatOverheadCharge) {
            --formats_left;
            retained_bytes_left -= retained_bytes + kFormatOverheadCharge;
            return true;
        }
        warn_formats(warn);
        return false;
    }
    // Charge retained bytes that are not a format/track slot
    // (a period entry, a thumbnail, a sub-manifest hop, header
    // copies added to an already-charged format).  `overhead`
    // prices the container the bytes land in.
    bool take_retained(const WarnFn& warn, long long retained_bytes,
                       long long overhead = 512) {
        if (retained_bytes < 0) retained_bytes = 0;
        if (overhead < 0) overhead = 0;
        if (retained_bytes <= retained_bytes_left - overhead) {
            retained_bytes_left -= retained_bytes + overhead;
            return true;
        }
        warn_formats(warn);
        return false;
    }
    // Charge one fragment entry by its expanded URL length plus
    // per-entry overhead, before expanding/allocating it.
    bool take_fragment(const WarnFn& warn, long long expanded_url_bytes) {
        if (expanded_url_bytes < 0) expanded_url_bytes = 0;
        long long charge = expanded_url_bytes + kFragmentOverheadCharge;
        if (fragments_left > 0 && fragment_bytes_left >= charge) {
            --fragments_left;
            fragment_bytes_left -= charge;
            return true;
        }
        if (!warned_fragments) {
            warned_fragments = true;
            if (warn)
                warn("Manifest declares more than " +
                     std::to_string(kMaxFragments) +
                     " fragments (or too many fragment bytes); "
                     "truncating the fragment list");
        }
        return false;
    }
    // True when even one fragment of about `expanded_url_bytes`
    // can no longer be charged, so preparing its template (which
    // may copy a shared ~1 MB string per representation) can be
    // skipped entirely instead of preparing-then-truncating.
    bool fragment_budget_spent_for(long long expanded_url_bytes) const {
        if (expanded_url_bytes < 0) expanded_url_bytes = 0;
        return fragments_left <= 0 ||
               fragment_bytes_left <
                   expanded_url_bytes + kFragmentOverheadCharge;
    }
    // True when one format/track of `retained_bytes` could
    // be charged right now, without charging it.  Callers
    // that must fetch before they can build the format (SMIL
    // plain-entry validation) check this first, so a fetch
    // is never spent on a format the budget would refuse,
    // while a failed validation does not waste the slot.
    bool can_take_format(long long retained_bytes) const {
        if (retained_bytes < 0) retained_bytes = 0;
        return formats_left > 0 &&
               retained_bytes <=
                   retained_bytes_left - kFormatOverheadCharge;
    }
    // True when no further format/track can be charged, so
    // work done only to build one (fetching a variant playlist
    // to count its discontinuities, expanding indices) can be
    // skipped instead of done-then-discarded.
    bool format_budget_spent() const {
        return formats_left <= 0 ||
               retained_bytes_left < kFormatOverheadCharge;
    }
    // Charge one sub-manifest fetch, before fetching.  False
    // when the hop pool is exhausted (skip the sub-manifest).
    bool take_hop(const WarnFn& warn) {
        if (hops_left > 0 && hop_bytes_left > 0) {
            --hops_left;
            return true;
        }
        warn_hops(warn);
        return false;
    }
    // Charge the bytes a sub-manifest fetch returned.  The
    // size is only known after the fetch, so this bounds the
    // total across hops and tells the caller to discard a
    // document that alone overruns the pool.
    bool take_hop_bytes(const WarnFn& warn, long long bytes) {
        if (bytes < 0) bytes = 0;
        if (bytes <= hop_bytes_left) {
            hop_bytes_left -= bytes;
            return true;
        }
        hop_bytes_left = 0;
        warn_hops(warn);
        return false;
    }
    // Charge preparing one segment template, by its source
    // size, before the regex passes run over it.
    bool take_prepare(const WarnFn& warn, long long source_bytes) {
        if (source_bytes < 0) source_bytes = 0;
        if (source_bytes <= prepare_bytes_left) {
            prepare_bytes_left -= source_bytes;
            return true;
        }
        if (!warned_prepare) {
            warned_prepare = true;
            if (warn)
                warn("Manifest declares too many distinct segment "
                     "templates; truncating the fragment list");
        }
        return false;
    }

private:
    void warn_hops(const WarnFn& warn) {
        if (warned_hops) return;
        warned_hops = true;
        if (warn)
            warn("Manifest references too many sub-manifests (or "
                 "too many sub-manifest bytes); ignoring the rest");
    }
    void warn_formats(const WarnFn& warn) {
        if (warned_formats) return;
        warned_formats = true;
        if (warn)
            warn("Manifest declares too many formats/tracks (or too "
                 "many retained format bytes); truncating the "
                 "format list");
    }
};

using ManifestBudgetPtr = std::shared_ptr<ManifestBudget>;

// The ambient budget for the extraction running on this thread,
// if any.  ExtractContext installs its budget here for the
// duration of an extraction (see ScopedManifestBudget), so a
// manifest parser reached without an explicit budget -- the
// many extractor call sites that build fresh deps/opts or call
// a parser with only a fetcher -- still draws from the
// extraction's one pool instead of resetting the allowance.
// Outside an extraction there is no ambient budget and parsers
// fall back to a fresh local one, as before.
// Defined in extractor_net.cpp, not inline here: an inline
// function's thread_local is not merged across translation
// units by the MinGW linker, so each TU saw its own ambient
// slot on Windows and the installed budget never reached the
// fetchers.
ManifestBudgetPtr& ambient_manifest_budget_slot();
inline ManifestBudgetPtr ambient_manifest_budget() {
    return ambient_manifest_budget_slot();
}

// RAII: make `budget` ambient until destruction, restoring any
// previous ambient budget (nested extractions for a sub-item
// with its own context switch pools and switch back).
class ScopedManifestBudget {
public:
    explicit ScopedManifestBudget(ManifestBudgetPtr budget)
        : previous_(ambient_manifest_budget_slot()) {
        ambient_manifest_budget_slot() = std::move(budget);
    }
    ~ScopedManifestBudget() { ambient_manifest_budget_slot() = previous_; }
    ScopedManifestBudget(const ScopedManifestBudget&) = delete;
    ScopedManifestBudget& operator=(const ScopedManifestBudget&) = delete;

private:
    ManifestBudgetPtr previous_;
};

// RAII sub-manifest depth guard: ok() is false once nesting
// exceeds ManifestBudget::kMaxSubManifestDepth, in which case
// the parser returns no formats instead of recursing further.
class ManifestDepthGuard {
public:
    explicit ManifestDepthGuard(ManifestBudgetPtr budget)
        : budget_(std::move(budget)) {
        if (budget_ &&
            budget_->sub_manifest_depth <
                ManifestBudget::kMaxSubManifestDepth) {
            ++budget_->sub_manifest_depth;
            ok_ = true;
        }
    }
    ~ManifestDepthGuard() {
        if (ok_) --budget_->sub_manifest_depth;
    }
    ManifestDepthGuard(const ManifestDepthGuard&) = delete;
    ManifestDepthGuard& operator=(const ManifestDepthGuard&) = delete;
    bool ok() const { return ok_; }

private:
    ManifestBudgetPtr budget_;
    bool ok_ = false;
};

// The budget in `slot`, created on first use.  Parsers call this
// on their deps/opts slot so sub-manifests reached through the
// same deps share one budget, while a caller that pre-seeds the
// slot shares it across independent parses.  An empty slot
// adopts the ambient budget when one is installed.
inline ManifestBudgetPtr manifest_budget_or_new(ManifestBudgetPtr& slot) {
    if (!slot) slot = ambient_manifest_budget();
    if (!slot) slot = std::make_shared<ManifestBudget>();
    return slot;
}
inline ManifestBudgetPtr manifest_budget_or_new(
    const ManifestBudgetPtr& slot) {
    if (slot) return slot;
    if (auto ambient = ambient_manifest_budget()) return ambient;
    return std::make_shared<ManifestBudget>();
}

// Retained-byte estimate of a built format/track value: every
// string (keys included) plus a per-node overhead.  The
// fragments array is skipped by default -- fragment entries are
// charged to the fragment pool as they are generated, so
// counting them here would double-charge.  Iterative, and the
// sum saturates just past the retained budget so a huge value
// is priced without walking all of it.
inline long long manifest_retained_estimate(const Value& root,
                                            bool skip_fragments = true) {
    constexpr long long kCap = ManifestBudget::kMaxRetainedBytes + 1;
    long long total = 0;
    std::vector<const Value*> pending{&root};
    while (!pending.empty()) {
        const Value* v = pending.back();
        pending.pop_back();
        total += 128;  // Value slot + container share
        if (total > kCap) return total;
        if (v->is_string()) {
            total += static_cast<long long>(v->as_string().size());
        } else if (v->is_array()) {
            for (const Value& e : v->as_array()) pending.push_back(&e);
        } else if (v->is_object()) {
            for (const auto& kv : v->as_object()) {
                total += static_cast<long long>(kv.first.size()) + 64;
                if (skip_fragments && kv.first == "fragments") continue;
                pending.push_back(&kv.second);
            }
        }
        // Price the queued nodes too, so one wide container
        // cannot inflate `pending` far past the budget before
        // the running total notices.
        if (total > kCap ||
            static_cast<long long>(pending.size()) >
                (kCap - total) / 128)
            return kCap + 1;
    }
    return total;
}

}  // namespace ytdlp
