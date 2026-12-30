// Permissioned channel zero-cost validation bench.
//
// Compares the merge channel of fixy/concurrent against its bare MergeRing
// of one lane on the hot-path operations try_push and try_pop, with
// the harness's bench::compare primitive (Mann-Whitney U test +
// Δp50 / Δp99 / Δμ percentages, with [REGRESS] / [IMPROVE] /
// [indistinguishable] flagging at the 1% significance level).
//
// The zero-cost claim from THREADING.md §5.5 / 27_04 §5.3:
//   sizeof(PermissionedFooHandle) == sizeof(Channel*)  via EBO
//   The handle's hot-path call inlines straight through to the
//   underlying primitive.  No additional atomic, no additional branch,
//   no additional memory access.  Hot-path codegen identical.
//
// This bench is the empirical witness of that claim.  PASS = every
// pair is statistically [indistinguishable] (|z| ≤ 2.576 from Mann-
// Whitney U) OR shows ≤ 5 % Δp99.  FAIL = any pair shows [REGRESS]
// flag at > 5 % Δp99 with distinguishable z.
//
// The pairs are the merge channel and its bare ring.  The bare ring is the class
// that the channel holds: a merge ring with a lane block, here of one lane of
// kCap cells.  Its push goes through the writer of the lane, which a producer of
// the channel holds too.  So a pair measures the channel alone.  The
// permissioned SPSC channel has its own bench, bench_spsc_session.cpp.
//
// No row compares with a record of "bare MergeRing" or of "wrapped merge".  Those
// rows ran a ring with a fixed count of lanes, whose push goes through the lease of
// a lane, and the channel of a pool over such a ring.
//
// Methodology:
//   1. For each (bare, wrapped) pair, allocate fresh ring + handle.
//   2. Run bench::run on bare hot-path; same on wrapped hot-path.
//   3. bench::compare emits the structured delta + flag.
//   4. Final exit code: 0 iff every pair is non-REGRESS.
//
// Notes on scope:
//   - Single-threaded only.  Multi-thread Permissioned bench is a
//     separate (heavier) artifact — this one is the per-call
//     overhead claim.
//   - Pop-side benches pre-fill enough items to never hit empty
//     during measurement.
//   - The lanes of each ring live on the heap, and the bare ring lives
//     in the frame of its row.
//   - The channel is the one of fixy/concurrent/MergeChannel.h.  Its
//     mint gives its two ends to a body, and the row runs in that body.
//     A report owns its samples, so the body moves it into a local of
//     the row.

#include <cstdint>
#include <utility>

#include <fixy/Core.h>
#include <fixy/channels/Endpoint.h>
#include <fixy/channels/SubstrateSessionBridge.h>
#include <fixy/concurrent/MergeChannel.h>
#include <fixy/concurrent/MergeRing.h>

#include "bench_harness.h"

namespace {

using Item = std::uint64_t;
constexpr std::size_t kCap = 1U << 20;  // 1M slots — never fills

// ─────────────────────────────────────────────────────────────────────
// MergeRing pair
// ─────────────────────────────────────────────────────────────────────

// The allocation capability of the rings and the channels of the rows.
constexpr ::foundation::effects::Alloc kAlloc = ::foundation::effects::testing::test().alloc;

// The tag of Nondet, which the claim of a lane and the pop of a merge take.
constexpr ::foundation::effects::cap::Nondet kNondet = ::foundation::effects::testing::test().nondet;

// Builds a merge channel of one lane and gives its producer and its consumer to body.
template <class Body>
void with_merge_ends(Body const& body) {
    using Shape =
        ::fixy::concurrent::MergeOf<Item, ::fixy::concurrent::LaneCells{kCap}, ::fixy::concurrent::LaneCount{1}>;
    static_cast<void>(::fixy::concurrent::mint_merge<Shape>(
        kAlloc, Shape::producer_count::constant<1>(), [&body](auto&, auto consumer, auto producers) noexcept {
            body(producers.take_last().expect("the channel has one producer"), std::move(consumer));
            std::move(producers).expect_empty("the channel has one producer");
        }));
}

// The owner of the bare ring.  It makes the proof of the one consumer (the
// writers of fixy/concurrent/MergeRing.h), which pops on the thread of the
// row.
struct BareRingOwner final {
    template <class Ring>
    [[nodiscard]] static typename Ring::ConsumerProof consumer() noexcept {
        return typename Ring::ConsumerProof{};
    }
};

using BareRing = ::fixy::concurrent::MergeRing<Item, ::fixy::concurrent::LaneCells{kCap},
                                               ::fixy::concurrent::lanes_of_the_mint, BareRingOwner>;
constexpr auto kOneLane = ::fixy::concurrent::MintedLaneCount::constant<1>();

bench::Report bare_push() {
    BareRing ring{kAlloc, kOneLane};
    auto writer = ring.open_next_lane(BareRingOwner::consumer<BareRing>());
    Item i = 0;
    return bench::run("bare lane block, push", [&i, &writer] {
        const bool ok = writer.try_push(++i);
        bench::do_not_optimize(ok);
    });
}

bench::Report channel_push() {
    bench::Report report{};
    with_merge_ends([&report](auto producer, auto consumer) noexcept {
        Item i = 0;
        // Each row reaches a linear end through a Ref.
        report = bench::run("merge channel, push", [&i, pusher = ::fixy::to(producer)] {
            const bool ok = pusher->try_push(++i);
            bench::do_not_optimize(ok);
        });
        static_cast<void>(std::move(producer).close());
        static_cast<void>(std::move(consumer).close());
    });
    return report;
}

bench::Report bare_pop() {
    BareRing ring{kAlloc, kOneLane};
    auto writer = ring.open_next_lane(BareRingOwner::consumer<BareRing>());
    for (Item i = 0; i < kCap / 2; ++i)
        (void)writer.try_push(i);
    // A pop of a merge ring is a merge, so it takes the tag of Nondet.
    return bench::run("bare lane block, pop", [&ring] {
        auto v = ring.try_pop(BareRingOwner::consumer<BareRing>(), kNondet);
        bench::do_not_optimize(v);
    });
}

bench::Report channel_pop() {
    bench::Report report{};
    with_merge_ends([&report](auto producer, auto consumer) noexcept {
        for (Item i = 0; i < kCap / 2; ++i)
            (void)producer.try_push(i);
        static_cast<void>(std::move(producer).close());
        report = bench::run("merge channel, pop", [popper = ::fixy::to(consumer)] {
            auto v = popper->try_pop(kNondet);
            bench::do_not_optimize(v);
        });
        static_cast<void>(std::move(consumer).close());
    });
    return report;
}

// A context that holds Nondet and no other atom: the context of an endpoint
// whose pop is a merge.
using MergeCtx = ::foundation::effects::Ctx<::foundation::effects::Test,
                                            ::foundation::effects::Row<::foundation::effects::Effect::Nondet>>;

// The hot pop through the consumer.  Each round pushes one item and pops it, so
// the ring holds at most one item and each pop finds one.
bench::Report consumer_round_trip() {
    bench::Report report{};
    with_merge_ends([&report](auto producer, auto consumer) noexcept {
        Item i = 0;
        report = bench::run("merge channel, push then pop",
                            [&i, pusher = ::fixy::to(producer), popper = ::fixy::to(consumer)] {
                                const bool pushed = pusher->try_push(++i);
                                auto v = popper->try_pop(kNondet);
                                bench::do_not_optimize(pushed);
                                bench::do_not_optimize(v);
                            });
        static_cast<void>(std::move(producer).close());
        static_cast<void>(std::move(consumer).close());
    });
    return report;
}

// The same round through an endpoint, whose pop takes the tag of Nondet from the
// context of the endpoint.
bench::Report endpoint_round_trip() {
    bench::Report report{};
    with_merge_ends([&report](auto producer, auto consumer) noexcept {
        Item i = 0;
        using Channel = typename decltype(consumer)::channel_type;
        auto endpoint = ::fixy::channels::mint_endpoint<Channel, ::fixy::channels::Direction::Consumer>(
            MergeCtx{::foundation::effects::testing::test()}, std::move(consumer));
        report = bench::run("merge channel, push then endpoint receive",
                            [&i, pusher = ::fixy::to(producer), receiver = ::fixy::to(endpoint)] {
                                const bool pushed = pusher->try_push(++i);
                                auto v = receiver->try_recv();
                                bench::do_not_optimize(pushed);
                                bench::do_not_optimize(v);
                            });
        static_cast<void>(std::move(endpoint).into_handle().close());
        static_cast<void>(std::move(producer).close());
    });
    return report;
}

}  // namespace

int main() {
    bench::print_system_info();
    bench::elevate_priority();

    const bench::JsonTail json = bench::env_json();

    using ::fixy::Fixed;
    bench::print("=== permissioned_zero_cost ===\n");
    bench::print("  Item:    uint64_t (8 bytes)\n");
    bench::print("  Cap:     {} slots (1M — never fills)\n", kCap);
    bench::print("  Method:  bare vs wrapped per primitive,\n");
    bench::print("           bench::compare with Mann-Whitney U test\n");
    bench::print("  PASS:    no pair flagged [REGRESS] (Δp99 > {}% with p < 0.01)\n\n",
                 Fixed<0>{bench::Compare::kFlagDeltaP99Pct});

    ::fixy::FixedArray<bench::Report, 6> reports{
        // 0..1   push
        bare_push(),
        channel_push(),
        // 2..3   pop
        bare_pop(),
        channel_pop(),
        // 4..5   push, then pop
        consumer_round_trip(),
        endpoint_round_trip(),
    };

    bench::emit_reports_text(reports.view());

    // ── Pair-by-pair comparison ───────────────────────────────────────
    bench::print("\n=== zero-cost claim — pair deltas ===\n");
    ::fixy::FixedArray<bench::Compare, 3> const compares{
        bench::compare(reports.at(::fixy::index<0>()), reports.at(::fixy::index<1>())),
        bench::compare(reports.at(::fixy::index<2>()), reports.at(::fixy::index<3>())),
        bench::compare(reports.at(::fixy::index<4>()), reports.at(::fixy::index<5>())),
    };
    bench::emit_compares(compares.view());

    // ── Headline verdict ──────────────────────────────────────────────
    bench::print("\n=== verdict ===\n");
    int regressions = 0;
    for (const auto& c : compares) {
        if (c.is_regression()) {
            bench::print("  REGRESS: {} → {}  Δp99={}%\n", c.a_name.view(), c.b_name.view(),
                         Fixed<2, 0, ::fixy::Align::Right, ::fixy::SignMark::Always>{c.delta_p99_pct});
            ++regressions;
        }
    }
    if (regressions == 0) {
        bench::print("  PASS — no merge channel pair is slower than\n");
        bench::print("         its bare counterpart by more than {}% Δp99.\n",
                     Fixed<0>{bench::Compare::kFlagDeltaP99Pct});
    } else {
        bench::print("  FAIL — {} wrapper(s) regressed beyond {}% Δp99.\n", regressions,
                     Fixed<0>{bench::Compare::kFlagDeltaP99Pct});
    }

    bench::emit_reports_json(reports.view(), json);
    return regressions;  // exit code = number of regressions
}
