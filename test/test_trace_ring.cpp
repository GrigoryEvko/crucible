#include <crucible/TraceRing.h>
#include <fixy/Aliases.h>
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <foundation/Platform.h>
#include <foundation/effects/Ctx.h>
#include <foundation/effects/Effect.h>

#include <fixy/os/ThreadTasks.h>

#include "trace_rig.h"

#include <utility>

namespace {

// The context of the test, which each check of the Check family takes.
constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

// A ring on the heap: its slots are too large for the stack.  Each door of
// the ring of the test opens the side of the door for one call.
[[nodiscard]] ::fixy::Box<crucible::test::OpenRing> mint_ring() noexcept {
    return ::fixy::mint_box<crucible::test::OpenRing>(::foundation::effects::testing::test().alloc);
}

}  // namespace

using crucible::SchemaHash;
using crucible::ShapeHash;
using crucible::ScopeHash;
using crucible::CallsiteHash;
using crucible::MetaIndex;
using ::fixy::index;
namespace eff = ::fixy;

namespace {

// A context whose row is empty and whose source permits no atom, which the
// pure gates admit.  The gates read the row and the source of the context, so
// a context that holds Test, Alloc, IO, Block or Nondet does not pass, and a
// test or background context narrowed to the empty row does not pass either.
[[nodiscard]] constexpr ::fixy::HotFgCtx grant_pure() noexcept { return ::foundation::effects::testing::foreground(); }
using NarrowedTestCtx = ::foundation::effects::Ctx<::foundation::effects::Test, ::foundation::effects::Row<>>;
using NarrowedBgCtx = ::foundation::effects::Ctx<::foundation::effects::Bg, ::foundation::effects::Row<>>;

template <typename CtxT>
concept AppendsPure =
    requires(crucible::TraceRing::Producer& end, CtxT const& ctx, crucible::TraceRing::ValidatedEntry entry) {
        crucible::TraceRing::try_append_pure(ctx, end, entry);
    };
// The brand of the runs of the checks below.  A check names only the type of
// a run, so no run of this brand exists.
struct GateRunBrand final {};
using EntryRun = ::fixy::ViewMut<crucible::TraceRing::Entry, GateRunBrand>;
using MetaRun = ::fixy::ViewMut<MetaIndex, GateRunBrand>;
using ScopeRun = ::fixy::ViewMut<ScopeHash, GateRunBrand>;
using CallsiteRun = ::fixy::ViewMut<CallsiteHash, GateRunBrand>;
using DepthRun = ::fixy::ViewMut<crucible::OpDepth, GateRunBrand>;

template <typename CtxT>
concept DrainsPure = requires(crucible::TraceRing::Consumer& end, CtxT const& ctx, EntryRun out) {
    crucible::TraceRing::drain_pure(ctx, end, std::move(out));
};

// True when a drain takes the runs as its parallel outputs.
template <typename... Parallel>
concept DrainsInto = requires(crucible::TraceRing::Consumer& end, EntryRun out, Parallel... parallel) {
    crucible::TraceRing::drain(end, std::move(out), std::move(parallel)...);
};

// Each door of a side takes the end of its side: no door of the producer
// takes the consumer end, and no door of the consumer takes the producer end.
template <typename End>
concept AppendsThrough =
    requires(End& end, crucible::TraceRing::ValidatedEntry entry) { crucible::TraceRing::try_append(end, entry); };
template <typename End>
concept DrainsThrough = requires(End& end, EntryRun out) { crucible::TraceRing::drain(end, std::move(out)); };
static_assert(AppendsThrough<crucible::TraceRing::Producer> && !AppendsThrough<crucible::TraceRing::Consumer>);

// The ring takes only an entry that passed the trust ladder: a raw entry
// appends through no door.
template <typename End>
concept AppendsRawEntry =
    requires(End& end, crucible::TraceRing::Entry const& entry) { crucible::TraceRing::try_append(end, entry); };
static_assert(!AppendsRawEntry<crucible::TraceRing::Producer>);
static_assert(DrainsThrough<crucible::TraceRing::Consumer> && !DrainsThrough<crucible::TraceRing::Producer>);

// The parallel outputs of a drain are a prefix of the four arrays, in their
// order.  A drain that skips a middle output, or that takes two outputs in
// another order, does not compile.
static_assert(DrainsInto<> && DrainsInto<MetaRun> && DrainsInto<MetaRun, ScopeRun>);
static_assert(DrainsInto<MetaRun, ScopeRun, CallsiteRun> && DrainsInto<MetaRun, ScopeRun, CallsiteRun, DepthRun>);
static_assert(!DrainsInto<ScopeRun> && !DrainsInto<MetaRun, CallsiteRun> && !DrainsInto<ScopeRun, MetaRun>);
static_assert(!DrainsInto<MetaRun, ScopeRun, CallsiteRun, DepthRun, DepthRun>);
static_assert(AppendsPure<::fixy::HotFgCtx>);
static_assert(DrainsPure<::fixy::HotFgCtx>);
static_assert(!AppendsPure<::fixy::TestRunnerCtx>);
static_assert(!DrainsPure<::fixy::TestRunnerCtx>);
static_assert(!AppendsPure<::fixy::BgDrainCtx>);
static_assert(!DrainsPure<::fixy::BgDrainCtx>);
static_assert(!AppendsPure<NarrowedTestCtx> && !DrainsPure<NarrowedTestCtx>);
static_assert(!AppendsPure<NarrowedBgCtx> && !DrainsPure<NarrowedBgCtx>);

// Each function holds one group of cases, so that no function of the test
// is larger than the limit of the kind function of the rule object-size.
// Each group runs on the ring in the frame with_mut(std::move(boxed), body)
// of its Box.
void single_thread_cases_on(crucible::test::OpenRing& ring) {
    CRUCIBLE_TEST_ASSERT(kTest, ring.size().peek() == 0);

    crucible::TraceRing::Entry e{};
    e.schema_hash = SchemaHash{0xDEADBEEF};
    e.num_inputs = 2;
    e.num_outputs = 1;
    CRUCIBLE_TEST_ASSERT(kTest, ring.try_append(e, MetaIndex{42}, ScopeHash{0x1234}, CallsiteHash{0x5678}));
    CRUCIBLE_TEST_ASSERT(kTest, ring.size().peek() == 1);

    auto out = ::fixy::mint_keyed(::fixy::fixed_array_owner<crucible::TraceRing::Entry, 1>);
    auto meta = ::fixy::mint_keyed(::fixy::fixed_array_owner<MetaIndex, 1>);
    auto scope = ::fixy::mint_keyed(::fixy::fixed_array_owner<ScopeHash, 1>);
    auto callsite = ::fixy::mint_keyed(::fixy::fixed_array_owner<CallsiteHash, 1>);
    uint32_t n = out.with_mut([&](auto out_run) noexcept {
        return meta.with_mut([&](auto meta_run) noexcept {
            return scope.with_mut([&](auto scope_run) noexcept {
                return callsite.with_mut([&](auto callsite_run) noexcept {
                    return ring.drain(std::move(out_run), std::move(meta_run), std::move(scope_run),
                                      std::move(callsite_run));
                });
            });
        });
    });
    CRUCIBLE_TEST_ASSERT(kTest, n == 1);
    CRUCIBLE_TEST_ASSERT(kTest, out.read(index<0>()).schema_hash == SchemaHash{0xDEADBEEF});
    CRUCIBLE_TEST_ASSERT(kTest, out.read(index<0>()).num_inputs == 2);
    CRUCIBLE_TEST_ASSERT(kTest, out.read(index<0>()).num_outputs == 1);
    CRUCIBLE_TEST_ASSERT(kTest, meta.read(index<0>()) == MetaIndex{42});
    CRUCIBLE_TEST_ASSERT(kTest, scope.read(index<0>()) == ScopeHash{0x1234});
    CRUCIBLE_TEST_ASSERT(kTest, callsite.read(index<0>()) == CallsiteHash{0x5678});
    CRUCIBLE_TEST_ASSERT(kTest, ring.size().peek() == 0);

    // The ladder admits no schema hash of zero, so each hash is one more than
    // its position.
    for (uint32_t i = 0; i < 1000; i++) {
        crucible::TraceRing::Entry entry{};
        entry.schema_hash = SchemaHash{i + 1};
        CRUCIBLE_TEST_ASSERT(kTest, ring.try_append(entry));
    }
    CRUCIBLE_TEST_ASSERT(kTest, ring.size().peek() == 1000);

    auto batch = ::fixy::mint_keyed(::fixy::fixed_array_owner<crucible::TraceRing::Entry, 2048>);
    n = batch.with_mut([&ring](auto run) noexcept { return ring.drain(std::move(run)); });
    CRUCIBLE_TEST_ASSERT(kTest, n == 1000);
    for (uint32_t i = 0; i < 1000; i++)
        CRUCIBLE_TEST_ASSERT(
            kTest, batch.read(i).expect("a test reads an element at or past the count of its array").schema_hash
                       == SchemaHash{i + 1});

    ring.reset();
    CRUCIBLE_TEST_ASSERT(kTest, ring.size().peek() == 0);

    // One cache line.
    static_assert(sizeof(crucible::TraceRing::Entry) == 64);

    // An empty output drains nothing.
    uint32_t zero = batch.with_mut([&ring](auto run) noexcept {
        return ring.drain(::fixy::take_window(std::move(run), 0, 0).expect("an empty window fits"));
    });
    CRUCIBLE_TEST_ASSERT(kTest, zero == 0);

    // Wrap-around: drive head/tail past CAPACITY so drain() exercises the
    // two-segment memcpy path.
    {
        constexpr uint32_t CAP = crucible::TraceRing::CAPACITY;
        for (uint32_t i = 0; i < CAP - 100; i++) {
            crucible::TraceRing::Entry wr{};
            wr.schema_hash = SchemaHash{i + 1};
            CRUCIBLE_TEST_ASSERT(kTest, ring.try_append(wr));
        }
        // A buffer of the whole ring is too large for the stack.
        auto big = ::fixy::mint_keyed(::fixy::fixed_heap_array_owner<crucible::TraceRing::Entry, CAP>,
                                      ::foundation::effects::testing::test().alloc, crucible::TraceRing::Entry{});
        CRUCIBLE_TEST_ASSERT(kTest, big.with_mut([&ring](auto run) noexcept { return ring.drain(std::move(run)); })
                                        == CAP - 100);

        // head = tail = CAP - 100, so the next 200 appends straddle the wrap.
        for (uint32_t i = 0; i < 200; i++) {
            crucible::TraceRing::Entry wr{};
            wr.schema_hash = SchemaHash{100000 + i};
            CRUCIBLE_TEST_ASSERT(kTest, ring.try_append(wr));
        }
        uint32_t n_wrap = big.with_mut([&ring](auto run) noexcept { return ring.drain(std::move(run)); });
        CRUCIBLE_TEST_ASSERT(kTest, n_wrap == 200);
        for (uint32_t i = 0; i < 200; i++)
            CRUCIBLE_TEST_ASSERT(
                kTest, big.read(i).expect("a test reads an element at or past the count of its array").schema_hash
                           == SchemaHash{100000 + i});
    }

    uint64_t hi0 = ring.total_produced();
    crucible::TraceRing::Entry hm{};
    hm.schema_hash = SchemaHash{0xABCD};
    CRUCIBLE_TEST_ASSERT(kTest, ring.try_append(hm));
    CRUCIBLE_TEST_ASSERT(kTest, ring.total_produced() == hi0 + 1);
}

void single_thread_cases() {
    ::fixy::Box<crucible::test::OpenRing> boxed = mint_ring();
    boxed = ::fixy::with_mut(std::move(boxed),
                             [](crucible::test::OpenRing& ring) noexcept { single_thread_cases_on(ring); });
}

// Producer and consumer exchange N entries live.  On x86 a wrongly
// relaxed publish store would pass by accident, so the ordering claim
// made here only bites on a weakly ordered target.
void concurrent_raw_case() {
    ::fixy::Box<crucible::test::OpenRing> boxed = mint_ring();
    boxed = ::fixy::with_mut(std::move(boxed), [](crucible::test::OpenRing& ring) noexcept {
        constexpr uint32_t N = 200000;

        ::fixy::Atomic<bool> producer_done{false};
        ::fixy::Atomic<uint32_t, ::fixy::Counter> producer_spins{0};

        auto producer = [&] noexcept {
            for (uint32_t i = 0; i < N; /* advance only on success */) {
                crucible::TraceRing::Entry entry{};
                entry.schema_hash = SchemaHash{i + 1};  // non-zero, unique
                entry.shape_hash = ShapeHash{~uint64_t{i} + 1};
                if (ring.try_append(entry, MetaIndex{i}, ScopeHash{0xA0000000ull | i}, CallsiteHash{0xB0000000ull | i}))
                    [[likely]] {
                    ++i;
                } else {
                    CRUCIBLE_SPIN_PAUSE;
                    static_cast<void>(producer_spins.fetch_add_relaxed(1));
                }
            }
            producer_done.store_release(true);
        };

        auto consumer = [&] noexcept {
            // Smaller than CAPACITY so the consumer must drain more than once.
            constexpr uint32_t DRAIN_CAP = 4096;
            auto batch_out = ::fixy::mint_keyed(::fixy::fixed_array_owner<crucible::TraceRing::Entry, DRAIN_CAP>);
            auto batch_meta = ::fixy::mint_keyed(::fixy::fixed_array_owner<MetaIndex, DRAIN_CAP>);
            auto batch_scope = ::fixy::mint_keyed(::fixy::fixed_array_owner<ScopeHash, DRAIN_CAP>);
            auto batch_csite = ::fixy::mint_keyed(::fixy::fixed_array_owner<CallsiteHash, DRAIN_CAP>);

            uint32_t next = 0;
            while (next < N) {
                uint32_t got = batch_out.with_mut([&](auto out_run) noexcept {
                    return batch_meta.with_mut([&](auto meta_run) noexcept {
                        return batch_scope.with_mut([&](auto scope_run) noexcept {
                            return batch_csite.with_mut([&](auto csite_run) noexcept {
                                return ring.drain(std::move(out_run), std::move(meta_run), std::move(scope_run),
                                                  std::move(csite_run));
                            });
                        });
                    });
                });
                if (got == 0) {
                    if (producer_done.load_acquire() && ring.size().peek() == 0) {
                        break;
                    }
                    CRUCIBLE_SPIN_PAUSE;
                    continue;
                }
                for (uint32_t k = 0; k < got; ++k) {
                    const uint32_t seq = next + k;
                    crucible::TraceRing::Entry const entry =
                        batch_out.read(k).expect("a test reads an element at or past the count of its array");
                    CRUCIBLE_TEST_ASSERT(kTest, entry.schema_hash == SchemaHash{seq + 1});
                    CRUCIBLE_TEST_ASSERT(kTest, entry.shape_hash == ShapeHash{~uint64_t{seq} + 1});
                    CRUCIBLE_TEST_ASSERT(
                        kTest, batch_meta.read(k).expect("a test reads an element at or past the count of its array")
                                   == MetaIndex{seq});
                    CRUCIBLE_TEST_ASSERT(
                        kTest, batch_scope.read(k).expect("a test reads an element at or past the count of its array")
                                   == ScopeHash{0xA0000000ull | seq});
                    CRUCIBLE_TEST_ASSERT(
                        kTest, batch_csite.read(k).expect("a test reads an element at or past the count of its array")
                                   == CallsiteHash{0xB0000000ull | seq});
                }
                next += got;
            }
            CRUCIBLE_TEST_ASSERT(kTest, next == N);
        };

        ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
        ::fixy::thread::run_joined_raw_probe(bg, kTest, "the producer and the consumer share the ring on purpose",
                                             ::fixy::thread::ThreadOptions{}, std::move(producer), std::move(consumer))
            .expect("the thread door starts the producer and the consumer");

        ::fixy::check::pass(kTest,
                            "test_trace_ring: concurrent SPSC integrity "
                            "(N={}, producer_spins={}) OK\n",
                            N, producer_spins.load_acquire());
    });
}

void pure_facade_cases() {
    ::fixy::Box<crucible::test::OpenRing> boxed = mint_ring();
    boxed = ::fixy::with_mut(std::move(boxed), [](crucible::test::OpenRing& ring) noexcept {
        crucible::TraceRing::Entry e1{};
        e1.schema_hash = SchemaHash{0xCAFE0001};
        CRUCIBLE_TEST_ASSERT(kTest,
                             ring.try_append_pure(grant_pure(), e1, MetaIndex{1}, ScopeHash{0xC1}, CallsiteHash{0xD1}));
        CRUCIBLE_TEST_ASSERT(kTest, ring.size().peek() == 1);

        crucible::TraceRing::Entry e2{};
        e2.schema_hash = SchemaHash{0xCAFE0002};
        CRUCIBLE_TEST_ASSERT(kTest,
                             ring.try_append_pure(grant_pure(), e2, MetaIndex{2}, ScopeHash{0xC2}, CallsiteHash{0xD2}));
        CRUCIBLE_TEST_ASSERT(kTest, ring.size().peek() == 2);

        crucible::TraceRing::Entry e3{};
        e3.schema_hash = SchemaHash{0xCAFE0003};
        CRUCIBLE_TEST_ASSERT(kTest, ring.try_append(e3, MetaIndex{3}, ScopeHash{0xC3}, CallsiteHash{0xD3}));
        crucible::TraceRing::Entry e4{};
        e4.schema_hash = SchemaHash{0xCAFE0004};
        CRUCIBLE_TEST_ASSERT(kTest,
                             ring.try_append_pure(grant_pure(), e4, MetaIndex{4}, ScopeHash{0xC4}, CallsiteHash{0xD4}));
        CRUCIBLE_TEST_ASSERT(kTest, ring.size().peek() == 4);

        {
            auto batch_out = ::fixy::mint_keyed(::fixy::fixed_array_owner<crucible::TraceRing::Entry, 4>);
            auto batch_meta = ::fixy::mint_keyed(::fixy::fixed_array_owner<MetaIndex, 4>);
            auto batch_scope = ::fixy::mint_keyed(::fixy::fixed_array_owner<ScopeHash, 4>);
            auto batch_csite = ::fixy::mint_keyed(::fixy::fixed_array_owner<CallsiteHash, 4>);
            uint32_t got = batch_out.with_mut([&](auto out_run) noexcept {
                return batch_meta.with_mut([&](auto meta_run) noexcept {
                    return batch_scope.with_mut([&](auto scope_run) noexcept {
                        return batch_csite.with_mut([&](auto csite_run) noexcept {
                            return ring.drain_pure(grant_pure(), std::move(out_run), std::move(meta_run),
                                                   std::move(scope_run), std::move(csite_run));
                        });
                    });
                });
            });
            CRUCIBLE_TEST_ASSERT(kTest, got == 4);
            CRUCIBLE_TEST_ASSERT(kTest, batch_out.read(index<0>()).schema_hash == SchemaHash{0xCAFE0001});
            CRUCIBLE_TEST_ASSERT(kTest, batch_out.read(index<1>()).schema_hash == SchemaHash{0xCAFE0002});
            CRUCIBLE_TEST_ASSERT(kTest, batch_out.read(index<2>()).schema_hash == SchemaHash{0xCAFE0003});
            CRUCIBLE_TEST_ASSERT(kTest, batch_out.read(index<3>()).schema_hash == SchemaHash{0xCAFE0004});
            CRUCIBLE_TEST_ASSERT(kTest, batch_meta.read(index<0>()) == MetaIndex{1}
                                            && batch_meta.read(index<3>()) == MetaIndex{4});
            CRUCIBLE_TEST_ASSERT(kTest, batch_scope.read(index<0>()) == ScopeHash{0xC1}
                                            && batch_scope.read(index<3>()) == ScopeHash{0xC4});
            CRUCIBLE_TEST_ASSERT(kTest, batch_csite.read(index<0>()) == CallsiteHash{0xD1}
                                            && batch_csite.read(index<3>()) == CallsiteHash{0xD4});
            CRUCIBLE_TEST_ASSERT(kTest, ring.size().peek() == 0);
        }

        {
            auto const [zero_drained, empty_out] =
                ::fixy::build_fixed_array<crucible::TraceRing::Entry, 1>([&ring](auto run) noexcept {
                    return ring.drain_pure(grant_pure(),
                                           ::fixy::take_window(std::move(run), 0, 0).expect("an empty window fits"));
                });
            CRUCIBLE_TEST_ASSERT(kTest, zero_drained == 0);
        }

        {
            crucible::TraceRing::Entry e5{};
            e5.schema_hash = SchemaHash{0xCAFE0005};
            CRUCIBLE_TEST_ASSERT(kTest, ring.try_append_pure(grant_pure(), e5));

            crucible::TraceRing::Entry e6{};
            e6.schema_hash = SchemaHash{0xCAFE0006};
            CRUCIBLE_TEST_ASSERT(kTest, ring.try_append(e6));

            auto one = ::fixy::mint_keyed(::fixy::fixed_array_owner<crucible::TraceRing::Entry, 1>);
            uint32_t g1 =
                one.with_mut([&ring](auto run) noexcept { return ring.drain_pure(grant_pure(), std::move(run)); });
            CRUCIBLE_TEST_ASSERT(kTest, g1 == 1);
            CRUCIBLE_TEST_ASSERT(kTest, one.read(index<0>()).schema_hash == SchemaHash{0xCAFE0005});

            uint32_t g2 = one.with_mut([&ring](auto run) noexcept { return ring.drain(std::move(run)); });
            CRUCIBLE_TEST_ASSERT(kTest, g2 == 1);
            CRUCIBLE_TEST_ASSERT(kTest, one.read(index<0>()).schema_hash == SchemaHash{0xCAFE0006});
        }

        static_assert(eff::IsPure<eff::Row<>>);
        static_assert(eff::IsPure<eff::PureRow>);
        static_assert(!eff::IsPure<eff::DivRow>);  // Div
        static_assert(!eff::IsPure<eff::Row<eff::Effect::IO>>);
        static_assert(!eff::IsPure<eff::Row<eff::Effect::Bg>>);
        static_assert(!eff::IsPure<eff::Row<eff::Effect::Alloc>>);
        static_assert(!eff::IsPure<eff::AllRow>);  // saturation top
        static_assert(!eff::IsPure<eff::Row<eff::Effect::IO,
                                            eff::Effect::Block>>);  // multi-atom

        ::fixy::check::pass(kTest, "test_trace_ring: try_append_pure / drain_pure OK\n");
    });
}

// The same exchange driven through the row-typed facades, to show the
// wrapper does not change the ordering the raw API provides.
void concurrent_pure_case() {
    ::fixy::Box<crucible::test::OpenRing> boxed = mint_ring();
    boxed = ::fixy::with_mut(std::move(boxed), [](crucible::test::OpenRing& ring) noexcept {
        constexpr uint32_t N = 100000;

        ::fixy::Atomic<bool> producer_done{false};
        ::fixy::Atomic<uint32_t, ::fixy::Counter> producer_spins{0};

        auto producer = [&] noexcept {
            for (uint32_t i = 0; i < N; /* advance only on success */) {
                crucible::TraceRing::Entry entry{};
                entry.schema_hash = SchemaHash{i + 7};
                entry.shape_hash = ShapeHash{~uint64_t{i} + 7};
                if (ring.try_append_pure(grant_pure(), entry, MetaIndex{i + 1}, ScopeHash{0xE0000000ull | i},
                                         CallsiteHash{0xF0000000ull | i})) [[likely]] {
                    ++i;
                } else {
                    CRUCIBLE_SPIN_PAUSE;
                    static_cast<void>(producer_spins.fetch_add_relaxed(1));
                }
            }
            producer_done.store_release(true);
        };

        auto consumer = [&] noexcept {
            constexpr uint32_t DRAIN_CAP = 2048;
            auto pure_out = ::fixy::mint_keyed(::fixy::fixed_array_owner<crucible::TraceRing::Entry, DRAIN_CAP>);
            auto pure_meta = ::fixy::mint_keyed(::fixy::fixed_array_owner<MetaIndex, DRAIN_CAP>);
            auto pure_scope = ::fixy::mint_keyed(::fixy::fixed_array_owner<ScopeHash, DRAIN_CAP>);
            auto pure_csite = ::fixy::mint_keyed(::fixy::fixed_array_owner<CallsiteHash, DRAIN_CAP>);

            uint32_t next = 0;
            while (next < N) {
                uint32_t got = pure_out.with_mut([&](auto out_run) noexcept {
                    return pure_meta.with_mut([&](auto meta_run) noexcept {
                        return pure_scope.with_mut([&](auto scope_run) noexcept {
                            return pure_csite.with_mut([&](auto csite_run) noexcept {
                                return ring.drain_pure(grant_pure(), std::move(out_run), std::move(meta_run),
                                                       std::move(scope_run), std::move(csite_run));
                            });
                        });
                    });
                });
                if (got == 0) {
                    if (producer_done.load_acquire() && ring.size().peek() == 0) {
                        break;
                    }
                    CRUCIBLE_SPIN_PAUSE;
                    continue;
                }
                for (uint32_t k = 0; k < got; ++k) {
                    const uint32_t seq = next + k;
                    crucible::TraceRing::Entry const entry =
                        pure_out.read(k).expect("a test reads an element at or past the count of its array");
                    CRUCIBLE_TEST_ASSERT(kTest, entry.schema_hash == SchemaHash{seq + 7});
                    CRUCIBLE_TEST_ASSERT(kTest, entry.shape_hash == ShapeHash{~uint64_t{seq} + 7});
                    CRUCIBLE_TEST_ASSERT(
                        kTest, pure_meta.read(k).expect("a test reads an element at or past the count of its array")
                                   == MetaIndex{seq + 1});
                    CRUCIBLE_TEST_ASSERT(
                        kTest, pure_scope.read(k).expect("a test reads an element at or past the count of its array")
                                   == ScopeHash{0xE0000000ull | seq});
                    CRUCIBLE_TEST_ASSERT(
                        kTest, pure_csite.read(k).expect("a test reads an element at or past the count of its array")
                                   == CallsiteHash{0xF0000000ull | seq});
                }
                next += got;
            }
            CRUCIBLE_TEST_ASSERT(kTest, next == N);
        };

        ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
        ::fixy::thread::run_joined_raw_probe(bg, kTest, "the producer and the consumer share the ring on purpose",
                                             ::fixy::thread::ThreadOptions{}, std::move(producer), std::move(consumer))
            .expect("the thread door starts the producer and the consumer");

        ::fixy::check::pass(kTest,
                            "test_trace_ring: try_append_pure/drain_pure concurrent "
                            "(N={}, producer_spins={}) OK\n",
                            N, producer_spins.load_acquire());
    });
}

void pure_edge_cases() {
    ::fixy::Box<crucible::test::OpenRing> boxed = mint_ring();
    boxed = ::fixy::with_mut(std::move(boxed), [](crucible::test::OpenRing& ring) noexcept {
        constexpr uint32_t CAP = crucible::TraceRing::CAPACITY;

        {
            crucible::TraceRing::Entry e_bare{};
            e_bare.schema_hash = SchemaHash{0xA0AA};
            CRUCIBLE_TEST_ASSERT(kTest, ring.try_append_pure(grant_pure(), e_bare));
            CRUCIBLE_TEST_ASSERT(kTest, ring.size().peek() == 1);

            auto const [got_a, one_a] = ::fixy::build_fixed_array<crucible::TraceRing::Entry, 1>(
                [&ring](auto run) noexcept { return ring.drain_pure(grant_pure(), std::move(run)); });
            CRUCIBLE_TEST_ASSERT(kTest, got_a == 1);
            CRUCIBLE_TEST_ASSERT(kTest, one_a.at(index<0>()).schema_hash == SchemaHash{0xA0AA});
            CRUCIBLE_TEST_ASSERT(kTest, ring.size().peek() == 0);
        }

        // A wrapper that always returned true on a full ring would slip past
        // the concurrent test above: the spin counter would merely read low.
        // Filling the ring exactly makes the refusal definite.
        {
            for (uint32_t i = 0; i < CAP; ++i) {
                crucible::TraceRing::Entry full_e{};
                full_e.schema_hash = SchemaHash{0xB0000000u | i};
                bool ok = ring.try_append_pure(grant_pure(), full_e);
                CRUCIBLE_TEST_ASSERT(kTest, ok && "ring should accept CAPACITY entries");
            }
            CRUCIBLE_TEST_ASSERT(kTest, ring.size().peek() == CAP);
            const uint64_t drops_before = ring.drops();
            const uint64_t gap = ring.total_produced();
            for (uint64_t position = 0; position <= gap + CAP; ++position)
                CRUCIBLE_TEST_ASSERT(kTest, !ring.has_gap_from(crucible::TracePosition{position}));

            crucible::TraceRing::Entry overflow_e{};
            overflow_e.schema_hash = SchemaHash{0xDEADBEEF};
            bool ok_overflow = ring.try_append_pure(grant_pure(), overflow_e);
            CRUCIBLE_TEST_ASSERT(kTest, !ok_overflow);
            CRUCIBLE_TEST_ASSERT(kTest, ring.size().peek() == CAP);
            // The ring counts the entry that it refused.
            CRUCIBLE_TEST_ASSERT(kTest, ring.drops() == drops_before + 1);
            // The refused entry leaves a gap before the next entry.  An earlier entry of
            // its block can answer true too, and no later entry does.  A second refusal
            // at the same position is the same gap.
            CRUCIBLE_TEST_ASSERT(kTest, !ring.try_append_pure(grant_pure(), overflow_e));
            CRUCIBLE_TEST_ASSERT(kTest, ring.has_gap_from(crucible::TracePosition{gap}));
            for (uint64_t position = 0; position < CAP; ++position)
                CRUCIBLE_TEST_ASSERT(kTest, !ring.has_gap_from(crucible::TracePosition{gap + 1 + position}));
            uint64_t earlier = 0;
            while (!ring.has_gap_from(crucible::TracePosition{earlier}))
                ++earlier;
            CRUCIBLE_TEST_ASSERT(kTest, gap - earlier < 1024);

            // A buffer of the whole ring is too large for the stack.
            auto full_drain =
                ::fixy::mint_keyed(::fixy::fixed_heap_array_owner<crucible::TraceRing::Entry, CAP>,
                                   ::foundation::effects::testing::test().alloc, crucible::TraceRing::Entry{});
            uint32_t got_b = full_drain.with_mut(
                [&ring](auto run) noexcept { return ring.drain_pure(grant_pure(), std::move(run)); });
            CRUCIBLE_TEST_ASSERT(kTest, got_b == CAP);
            for (uint32_t i = 0; i < CAP; ++i) {
                CRUCIBLE_TEST_ASSERT(
                    kTest,
                    full_drain.read(i).expect("a test reads an element at or past the count of its array").schema_hash
                        == SchemaHash{0xB0000000u | i});
            }
            CRUCIBLE_TEST_ASSERT(kTest, ring.size().peek() == 0);

            // A reset starts the positions again, and it takes each gap with them.
            ring.reset();
            for (uint64_t position = 0; position <= gap + 1; ++position)
                CRUCIBLE_TEST_ASSERT(kTest, !ring.has_gap_from(crucible::TracePosition{position}));
        }

        {
            // head and tail reach CAP - 100, so the next 200 appends straddle
            // the slot wrap and drain must copy two segments.
            for (uint32_t i = 0; i < CAP - 100; ++i) {
                crucible::TraceRing::Entry pad_e{};
                pad_e.schema_hash = SchemaHash{0xC0000000u | i};
                CRUCIBLE_TEST_ASSERT(kTest, ring.try_append_pure(grant_pure(), pad_e));
            }
            auto pad_drain =
                ::fixy::mint_keyed(::fixy::fixed_heap_array_owner<crucible::TraceRing::Entry, CAP>,
                                   ::foundation::effects::testing::test().alloc, crucible::TraceRing::Entry{});
            uint32_t got_pad = pad_drain.with_mut(
                [&ring](auto run) noexcept { return ring.drain_pure(grant_pure(), std::move(run)); });
            CRUCIBLE_TEST_ASSERT(kTest, got_pad == CAP - 100);

            for (uint32_t i = 0; i < 200; ++i) {
                crucible::TraceRing::Entry wrap_e{};
                wrap_e.schema_hash = SchemaHash{0xCAFE0000u | i};
                CRUCIBLE_TEST_ASSERT(kTest, ring.try_append_pure(grant_pure(), wrap_e));
            }

            auto wrap_drain =
                ::fixy::mint_keyed(::fixy::fixed_heap_array_owner<crucible::TraceRing::Entry, CAP>,
                                   ::foundation::effects::testing::test().alloc, crucible::TraceRing::Entry{});
            auto wrap_meta = ::fixy::mint_keyed(::fixy::fixed_heap_array_owner<MetaIndex, CAP>,
                                                ::foundation::effects::testing::test().alloc, MetaIndex{});
            auto wrap_scope = ::fixy::mint_keyed(::fixy::fixed_heap_array_owner<ScopeHash, CAP>,
                                                 ::foundation::effects::testing::test().alloc, ScopeHash{});
            auto wrap_csite = ::fixy::mint_keyed(::fixy::fixed_heap_array_owner<CallsiteHash, CAP>,
                                                 ::foundation::effects::testing::test().alloc, CallsiteHash{});
            uint32_t got_wrap = wrap_drain.with_mut([&](auto out_run) noexcept {
                return wrap_meta.with_mut([&](auto meta_run) noexcept {
                    return wrap_scope.with_mut([&](auto scope_run) noexcept {
                        return wrap_csite.with_mut([&](auto csite_run) noexcept {
                            return ring.drain_pure(grant_pure(), std::move(out_run), std::move(meta_run),
                                                   std::move(scope_run), std::move(csite_run));
                        });
                    });
                });
            });
            CRUCIBLE_TEST_ASSERT(kTest, got_wrap == 200);
            for (uint32_t i = 0; i < 200; ++i) {
                CRUCIBLE_TEST_ASSERT(
                    kTest,
                    wrap_drain.read(i).expect("a test reads an element at or past the count of its array").schema_hash
                        == SchemaHash{0xCAFE0000u | i});
                CRUCIBLE_TEST_ASSERT(
                    kTest, wrap_meta.read(i).expect("a test reads an element at or past the count of its array")
                               == MetaIndex::none());
                CRUCIBLE_TEST_ASSERT(
                    kTest, wrap_scope.read(i).expect("a test reads an element at or past the count of its array")
                               == ScopeHash{});
                CRUCIBLE_TEST_ASSERT(
                    kTest, wrap_csite.read(i).expect("a test reads an element at or past the count of its array")
                               == CallsiteHash{});
            }
        }

        // The parallel outputs are a prefix of the four arrays.  A drain fills
        // the outputs that it takes, and it drops the slots of the other
        // arrays.
        {
            crucible::TraceRing::Entry mix_e{};
            mix_e.schema_hash = SchemaHash{0xD0D0};
            CRUCIBLE_TEST_ASSERT(kTest, ring.try_append_pure(grant_pure(), mix_e, MetaIndex{42}, ScopeHash{0xDEAD},
                                                             CallsiteHash{0xBEEF}));

            auto mix_out = ::fixy::mint_keyed(::fixy::fixed_array_owner<crucible::TraceRing::Entry, 1>);
            auto mix_meta = ::fixy::mint_keyed(::fixy::fixed_array_owner<MetaIndex, 1>);
            uint32_t got_mix = mix_out.with_mut([&](auto out_run) noexcept {
                return mix_meta.with_mut([&](auto meta_run) noexcept {
                    return ring.drain_pure(grant_pure(), std::move(out_run), std::move(meta_run));
                });
            });
            CRUCIBLE_TEST_ASSERT(kTest, got_mix == 1);
            CRUCIBLE_TEST_ASSERT(kTest, mix_out.read(index<0>()).schema_hash == SchemaHash{0xD0D0});
            CRUCIBLE_TEST_ASSERT(kTest, mix_meta.read(index<0>()) == MetaIndex{42});

            crucible::TraceRing::Entry mix_e2{};
            mix_e2.schema_hash = SchemaHash{0xD2D2};
            CRUCIBLE_TEST_ASSERT(kTest, ring.try_append_pure(grant_pure(), mix_e2, MetaIndex{99}, ScopeHash{0xCAFE},
                                                             CallsiteHash{0xF00D}));

            auto mix_out2 = ::fixy::mint_keyed(::fixy::fixed_array_owner<crucible::TraceRing::Entry, 1>);
            auto mix_meta2 = ::fixy::mint_keyed(::fixy::fixed_array_owner<MetaIndex, 1>);
            auto mix_scope2 = ::fixy::mint_keyed(::fixy::fixed_array_owner<ScopeHash, 1>);
            uint32_t got_mix2 = mix_out2.with_mut([&](auto out_run) noexcept {
                return mix_meta2.with_mut([&](auto meta_run) noexcept {
                    return mix_scope2.with_mut([&](auto scope_run) noexcept {
                        return ring.drain_pure(grant_pure(), std::move(out_run), std::move(meta_run),
                                               std::move(scope_run));
                    });
                });
            });
            CRUCIBLE_TEST_ASSERT(kTest, got_mix2 == 1);
            CRUCIBLE_TEST_ASSERT(kTest, mix_out2.read(index<0>()).schema_hash == SchemaHash{0xD2D2});
            CRUCIBLE_TEST_ASSERT(kTest, mix_meta2.read(index<0>()) == MetaIndex{99});
            CRUCIBLE_TEST_ASSERT(kTest, mix_scope2.read(index<0>()) == ScopeHash{0xCAFE});
            CRUCIBLE_TEST_ASSERT(kTest, ring.size().peek() == 0);
        }

        ::fixy::check::pass(kTest, "test_trace_ring: try_append_pure/drain_pure edge cases "
                                   "(bare default + full ring + wrap-around + "
                                   "nullable outputs) OK\n");
    });
}

// The parallel values of the slot of an op of position seq.
[[nodiscard]] crucible::TraceRing::SlotColumns columns_of(uint32_t seq) noexcept {
    return crucible::TraceRing::SlotColumns{.meta_start = MetaIndex{seq},
                                            .scope_hash = ScopeHash{0xA0000000ull | seq},
                                            .callsite_hash = CallsiteHash{0xB0000000ull | seq},
                                            .depth = crucible::OpDepth{static_cast<uint16_t>(seq & 0xFFFFu)}};
}

// The schema hash of each entry that a body drops.  No kept entry has it.
constexpr SchemaHash kDroppedSchema{0xD0D0D0D0D0D0D0D0ull};

// An append that builds its entry in its slot: a kept slot reaches the
// consumer with its four parallel values, a dropped slot leaves the head where
// it was, and a full ring refuses the append before the build runs.
void reserved_entry_cases() {
    using crucible::TraceRing;
    ::fixy::Box<crucible::test::OpenRing> boxed = mint_ring();
    boxed = ::fixy::with_mut(std::move(boxed), [](crucible::test::OpenRing& ring) noexcept {
        // A kept slot: the body reads the entry in its slot, and the drain
        // gives the entry and the four values of the body.
        uint64_t seen = 0;
        TraceRing::ReservedEnd const kept = ring.with_reserved_entry(
            [] noexcept {
                TraceRing::Entry built{};
                built.schema_hash = SchemaHash{0x51};
                built.shape_hash = ShapeHash{0x52};
                return built;
            },
            [&seen](::foundation::core::LapRef<TraceRing::Entry> lap) noexcept {
                seen = (*lap)->schema_hash.raw();
                return ::fixy::Option<TraceRing::SlotColumns>::some(columns_of(5));
            });
        CRUCIBLE_TEST_ASSERT(kTest, kept == TraceRing::ReservedEnd::committed && seen == 0x51);
        CRUCIBLE_TEST_ASSERT(kTest, ring.total_produced() == 1);

        // A dropped slot leaves the head where it was, so the next kept slot
        // builds over it.
        TraceRing::ReservedEnd const dropped = ring.with_reserved_entry(
            [] noexcept {
                TraceRing::Entry built{};
                built.schema_hash = kDroppedSchema;
                return built;
            },
            [](::foundation::core::LapRef<TraceRing::Entry>) noexcept -> ::fixy::Option<TraceRing::SlotColumns> {
                return ::fixy::none;
            });
        CRUCIBLE_TEST_ASSERT(kTest, dropped == TraceRing::ReservedEnd::dropped && ring.total_produced() == 1);
        TraceRing::ReservedEnd const second = ring.with_reserved_entry(
            [] noexcept {
                TraceRing::Entry built{};
                built.schema_hash = SchemaHash{0x61};
                return built;
            },
            [](::foundation::core::LapRef<TraceRing::Entry>) noexcept {
                return ::fixy::Option<TraceRing::SlotColumns>::some(columns_of(6));
            });
        CRUCIBLE_TEST_ASSERT(kTest, second == TraceRing::ReservedEnd::committed && ring.total_produced() == 2);

        auto out = ::fixy::mint_keyed(::fixy::fixed_array_owner<TraceRing::Entry, 4>);
        auto metas = ::fixy::mint_keyed(::fixy::fixed_array_owner<MetaIndex, 4>);
        auto scopes = ::fixy::mint_keyed(::fixy::fixed_array_owner<ScopeHash, 4>);
        auto callsites = ::fixy::mint_keyed(::fixy::fixed_array_owner<CallsiteHash, 4>);
        auto depths = ::fixy::mint_keyed(::fixy::fixed_array_owner<crucible::OpDepth, 4>);
        uint32_t const got = out.with_mut([&](auto out_run) noexcept {
            return metas.with_mut([&](auto meta_run) noexcept {
                return scopes.with_mut([&](auto scope_run) noexcept {
                    return callsites.with_mut([&](auto callsite_run) noexcept {
                        return depths.with_mut([&](auto depth_run) noexcept {
                            return ring.drain(std::move(out_run), std::move(meta_run), std::move(scope_run),
                                              std::move(callsite_run), std::move(depth_run));
                        });
                    });
                });
            });
        });
        CRUCIBLE_TEST_ASSERT(kTest, got == 2);
        CRUCIBLE_TEST_ASSERT(kTest, out.read(index<0>()).schema_hash == SchemaHash{0x51}
                                        && out.read(index<0>()).shape_hash == ShapeHash{0x52}
                                        && out.read(index<1>()).schema_hash == SchemaHash{0x61});
        CRUCIBLE_TEST_ASSERT(kTest, metas.read(index<0>()) == MetaIndex{5} && metas.read(index<1>()) == MetaIndex{6});
        CRUCIBLE_TEST_ASSERT(kTest, scopes.read(index<1>()) == ScopeHash{0xA0000006ull}
                                        && callsites.read(index<1>()) == CallsiteHash{0xB0000006ull}
                                        && depths.read(index<1>()) == crucible::OpDepth{6});

        // A full ring refuses the append before the build writes a byte.
        for (uint32_t i = 0; i < TraceRing::CAPACITY; ++i) {
            TraceRing::Entry entry{};
            entry.schema_hash = SchemaHash{i + 1};
            CRUCIBLE_TEST_ASSERT(kTest, ring.try_append(entry));
        }
        uint32_t builds = 0;
        TraceRing::ReservedEnd const full = ring.with_reserved_entry(
            [&builds] noexcept {
                ++builds;
                return TraceRing::Entry{};
            },
            [](::foundation::core::LapRef<TraceRing::Entry>) noexcept {
                return ::fixy::Option<TraceRing::SlotColumns>::some(columns_of(0));
            });
        CRUCIBLE_TEST_ASSERT(kTest, full == TraceRing::ReservedEnd::full && builds == 0);
        CRUCIBLE_TEST_ASSERT(kTest, ring.total_produced() == 2 + TraceRing::CAPACITY);
        ::fixy::check::pass(kTest, "test_trace_ring: kept, dropped and full appends in a slot OK\n");
    });
}

// The producer drops many reserved slots while the consumer drains.  The
// drain reads only the slots below the published head, so it never sees a
// dropped entry, and each kept entry reaches it in order with its four
// values.  ThreadSanitizer runs the same binary: the build writes only a slot
// that the consumer released, so no write of a lap races a read of the drain.
void concurrent_dropped_reservations_case() {
    using crucible::TraceRing;
    ::fixy::Box<crucible::test::OpenRing> boxed = mint_ring();
    boxed = ::fixy::with_mut(std::move(boxed), [](crucible::test::OpenRing& ring) noexcept {
        constexpr uint32_t N = 100000;
        constexpr uint32_t kDropsPerKept = 3;

        ::fixy::Atomic<bool> producer_done{false};

        auto producer = [&] noexcept {
            for (uint32_t i = 0; i < N; /* advance only on a kept slot */) {
                for (uint32_t drop = 0; drop < kDropsPerKept; ++drop) {
                    TraceRing::ReservedEnd const end = ring.with_reserved_entry(
                        [] noexcept {
                            TraceRing::Entry built{};
                            built.schema_hash = kDroppedSchema;
                            built.shape_hash = ShapeHash{~uint64_t{0}};
                            return built;
                        },
                        [](::foundation::core::LapRef<TraceRing::Entry>) noexcept
                            -> ::fixy::Option<TraceRing::SlotColumns> { return ::fixy::none; });
                    CRUCIBLE_TEST_ASSERT(kTest, end != TraceRing::ReservedEnd::committed);
                }
                TraceRing::ReservedEnd const end = ring.with_reserved_entry(
                    [i] noexcept {
                        TraceRing::Entry built{};
                        built.schema_hash = SchemaHash{i + 1};
                        built.shape_hash = ShapeHash{~uint64_t{i} + 1};
                        return built;
                    },
                    [i](::foundation::core::LapRef<TraceRing::Entry>) noexcept {
                        return ::fixy::Option<TraceRing::SlotColumns>::some(columns_of(i));
                    });
                if (end == TraceRing::ReservedEnd::committed) [[likely]] {
                    ++i;
                } else {
                    CRUCIBLE_SPIN_PAUSE;
                }
            }
            producer_done.store_release(true);
        };

        auto consumer = [&] noexcept {
            constexpr uint32_t DRAIN_CAP = 4096;
            auto batch_out = ::fixy::mint_keyed(::fixy::fixed_array_owner<TraceRing::Entry, DRAIN_CAP>);
            auto batch_meta = ::fixy::mint_keyed(::fixy::fixed_array_owner<MetaIndex, DRAIN_CAP>);
            uint32_t next = 0;
            while (next < N) {
                uint32_t const got = batch_out.with_mut([&](auto out_run) noexcept {
                    return batch_meta.with_mut(
                        [&](auto meta_run) noexcept { return ring.drain(std::move(out_run), std::move(meta_run)); });
                });
                if (got == 0) {
                    if (producer_done.load_acquire() && ring.size().peek() == 0) break;
                    CRUCIBLE_SPIN_PAUSE;
                    continue;
                }
                for (uint32_t k = 0; k < got; ++k) {
                    uint32_t const seq = next + k;
                    TraceRing::Entry const entry =
                        batch_out.read(k).expect("a test reads an element below the count of its array");
                    CRUCIBLE_TEST_ASSERT(kTest, entry.schema_hash != kDroppedSchema);
                    CRUCIBLE_TEST_ASSERT(kTest, entry.schema_hash == SchemaHash{seq + 1});
                    CRUCIBLE_TEST_ASSERT(kTest, entry.shape_hash == ShapeHash{~uint64_t{seq} + 1});
                    CRUCIBLE_TEST_ASSERT(
                        kTest, batch_meta.read(k).expect("a test reads an element below the count of its array")
                                   == MetaIndex{seq});
                }
                next += got;
            }
            CRUCIBLE_TEST_ASSERT(kTest, next == N);
        };

        ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
        ::fixy::thread::run_joined_raw_probe(bg, kTest, "the producer and the consumer share the ring on purpose",
                                             ::fixy::thread::ThreadOptions{}, std::move(producer), std::move(consumer))
            .expect("the thread door starts the producer and the consumer");
        CRUCIBLE_TEST_ASSERT(kTest, ring.total_produced() == N);
        ::fixy::check::pass(kTest, "test_trace_ring: dropped reservations beside a drain OK\n");
    });
}

}  // namespace

int main() {
    reserved_entry_cases();
    concurrent_dropped_reservations_case();
    single_thread_cases();
    concurrent_raw_case();
    pure_facade_cases();
    concurrent_pure_case();
    pure_edge_cases();
    ::fixy::check::pass(kTest, "test_trace_ring: all tests passed\n");
    return 0;
}
