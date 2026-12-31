// Fixture tests for manifest_budget.hpp: the shared construction
// budget that bounds untrusted-manifest amplification (formats,
// fragments, sub-manifest hops, template preparation).  Previously
// only exercised indirectly through extractor_manifests tests.
#include "test_common.hpp"
#include "../src/manifest_budget.hpp"

#include <limits>
#include <memory>
#include <string>
#include <vector>

using namespace ytdlp;

namespace {
struct WarnLog {
    std::vector<std::string> msgs;
    ManifestBudget::WarnFn fn() {
        return [this](const std::string& m) { msgs.push_back(m); };
    }
};
constexpr long long kLlMax = (std::numeric_limits<long long>::max)();
}  // namespace

int main() {
    // ---- defaults ----
    {
        ManifestBudget b;
        CHECK_EQ(b.formats_left, ManifestBudget::kMaxFormats);
        CHECK_EQ(b.retained_bytes_left, ManifestBudget::kMaxRetainedBytes);
        CHECK_EQ(b.fragments_left, ManifestBudget::kMaxFragments);
        CHECK_EQ(b.hops_left, ManifestBudget::kMaxSubManifestHops);
        CHECK(!b.format_budget_spent());
        CHECK(!b.fragment_budget_spent_for(100));
        CHECK(b.can_take_format(100));
    }

    // ---- take_format: count slot + retained + overhead, exact fit ----
    {
        ManifestBudget b;
        WarnLog w;
        b.retained_bytes_left = 1000;
        // 1000 - 4096 overhead would be negative: shrink overhead
        // pressure by using a realistic pool instead.
        b.retained_bytes_left = ManifestBudget::kFormatOverheadCharge + 100;
        CHECK(b.can_take_format(100));
        CHECK_EQ(b.formats_left, ManifestBudget::kMaxFormats);  // no charge
        CHECK(b.take_format(w.fn(), 100));                      // exact fit
        CHECK_EQ(b.retained_bytes_left, 0LL);
        CHECK_EQ(b.formats_left, ManifestBudget::kMaxFormats - 1);
        CHECK(b.format_budget_spent());
        CHECK(!b.take_format(w.fn(), 0));  // exhausted: skip + warn once
        CHECK(!b.take_format(w.fn(), 0));
        CHECK_EQ(w.msgs.size(), 1u);
    }
    {
        ManifestBudget b;
        WarnLog w;
        b.formats_left = 1;
        CHECK(b.take_format(w.fn(), -50));  // negative retained -> 0
        CHECK_EQ(b.retained_bytes_left,
                 ManifestBudget::kMaxRetainedBytes -
                     ManifestBudget::kFormatOverheadCharge);
        CHECK(!b.take_format(w.fn(), 0));  // count pool binds
        CHECK_EQ(w.msgs.size(), 1u);
        // Absurd retained size is refused, not overflowed into a pass.
        ManifestBudget b2;
        CHECK(!b2.can_take_format(kLlMax));
        CHECK(!b2.take_format(w.fn(), kLlMax));
    }

    // ---- take_retained: non-format bytes with container overhead ----
    {
        ManifestBudget b;
        WarnLog w;
        b.retained_bytes_left = 1000;
        CHECK(b.take_retained(w.fn(), 400, 100));
        CHECK_EQ(b.retained_bytes_left, 500LL);
        CHECK(b.take_retained(w.fn(), -1, -1));  // negatives -> 0
        CHECK_EQ(b.retained_bytes_left, 500LL);
        CHECK(!b.take_retained(w.fn(), 501, 0));
        CHECK_EQ(b.retained_bytes_left, 500LL);  // refused: no charge
        CHECK_EQ(w.msgs.size(), 1u);
    }

    // ---- take_fragment: per-entry charge, warn once, spent probe ----
    {
        ManifestBudget b;
        WarnLog w;
        b.fragment_bytes_left = ManifestBudget::kFragmentOverheadCharge + 10;
        CHECK(!b.fragment_budget_spent_for(10));
        CHECK(b.fragment_budget_spent_for(11));
        CHECK(b.take_fragment(w.fn(), 10));  // exact fit
        CHECK_EQ(b.fragment_bytes_left, 0LL);
        CHECK(b.fragment_budget_spent_for(0));
        CHECK(!b.take_fragment(w.fn(), 0));
        CHECK(!b.take_fragment(w.fn(), 0));
        CHECK_EQ(w.msgs.size(), 1u);
        // An absurd expanded-URL size must be refused; the charge
        // addition must not overflow into a negative "affordable"
        // charge.
        ManifestBudget b2;
        CHECK(b2.fragment_budget_spent_for(kLlMax));
        CHECK(!b2.take_fragment(w.fn(), kLlMax));
        CHECK_EQ(b2.fragments_left, ManifestBudget::kMaxFragments);
    }

    // ---- hops: count pool, byte pool, shared warn-once ----
    {
        ManifestBudget b;
        WarnLog w;
        b.hops_left = 2;
        CHECK(b.take_hop(w.fn()));
        CHECK(b.take_hop(w.fn()));
        CHECK(!b.take_hop(w.fn()));
        CHECK_EQ(w.msgs.size(), 1u);
        // Byte overrun zeroes the pool and does not re-warn.
        CHECK(!b.take_hop_bytes(w.fn(), ManifestBudget::kMaxSubManifestBytes + 1));
        CHECK_EQ(b.hop_bytes_left, 0LL);
        CHECK_EQ(w.msgs.size(), 1u);
        ManifestBudget b2;
        CHECK(b2.take_hop_bytes(w.fn(), -5));  // negative -> 0
        CHECK_EQ(b2.hop_bytes_left, ManifestBudget::kMaxSubManifestBytes);
        CHECK(b2.take_hop_bytes(w.fn(), ManifestBudget::kMaxSubManifestBytes));
        CHECK_EQ(b2.hop_bytes_left, 0LL);
        CHECK(!b2.take_hop(w.fn()));  // byte pool empty binds hops too
    }

    // ---- take_prepare: template source bytes, warn once ----
    {
        ManifestBudget b;
        WarnLog w;
        b.prepare_bytes_left = 100;
        CHECK(b.take_prepare(w.fn(), 100));
        CHECK_EQ(b.prepare_bytes_left, 0LL);
        CHECK(!b.take_prepare(w.fn(), 1));
        CHECK(!b.take_prepare(w.fn(), 1));
        CHECK_EQ(w.msgs.size(), 1u);
        CHECK(!b.take_prepare(w.fn(), kLlMax));
    }

    // ---- depth guard: 8 deep ok, 9th refused, unwinds ----
    {
        auto b = std::make_shared<ManifestBudget>();
        {
            std::vector<std::unique_ptr<ManifestDepthGuard>> guards;
            for (int i = 0; i < ManifestBudget::kMaxSubManifestDepth; ++i) {
                guards.push_back(std::make_unique<ManifestDepthGuard>(b));
                CHECK(guards.back()->ok());
            }
            ManifestDepthGuard too_deep(b);
            CHECK(!too_deep.ok());
            CHECK_EQ(b->sub_manifest_depth,
                     ManifestBudget::kMaxSubManifestDepth);
        }
        CHECK_EQ(b->sub_manifest_depth, 0);
        ManifestDepthGuard null_budget(nullptr);
        CHECK(!null_budget.ok());
    }

    // ---- ambient budget: scope install/restore, adoption ----
    {
        CHECK(!ambient_manifest_budget());
        auto outer = std::make_shared<ManifestBudget>();
        auto inner = std::make_shared<ManifestBudget>();
        {
            ScopedManifestBudget scope_outer(outer);
            CHECK(ambient_manifest_budget() == outer);
            ManifestBudgetPtr slot;
            CHECK(manifest_budget_or_new(slot) == outer);  // adopts ambient
            CHECK(slot == outer);
            {
                ScopedManifestBudget scope_inner(inner);
                CHECK(ambient_manifest_budget() == inner);
                ManifestBudgetPtr preset = outer;
                CHECK(manifest_budget_or_new(preset) == outer);  // kept
                CHECK(manifest_budget_or_new(ManifestBudgetPtr{}) == inner);
            }
            CHECK(ambient_manifest_budget() == outer);  // restored
        }
        CHECK(!ambient_manifest_budget());
        ManifestBudgetPtr slot;
        auto fresh = manifest_budget_or_new(slot);  // no ambient: creates
        CHECK(fresh && slot == fresh);
    }

    // ---- retained estimate: strings, keys, fragments skip ----
    {
        CHECK_EQ(manifest_retained_estimate(Value("abcd")), 128 + 4);
        CHECK_EQ(manifest_retained_estimate(Value(42)), 128);
        Value obj = Value::object({
            {"url", Value("http://x/")},
            {"fragments", Value::array({Value("aaaaaaaaaaaaaaaaaaaa")})},
        });
        long long skipped = manifest_retained_estimate(obj, true);
        long long counted = manifest_retained_estimate(obj, false);
        CHECK(counted > skipped);
        // fragments subtree: array node + string node + 20 bytes.
        CHECK_EQ(counted - skipped, 128 + 128 + 20);
        // Saturation: a very wide array prices past the cap without
        // walking every element.
        Value::Array wide(530000, Value());
        long long est = manifest_retained_estimate(Value(std::move(wide)));
        CHECK(est > ManifestBudget::kMaxRetainedBytes);
    }

    return test_finish("manifest_budget");
}
