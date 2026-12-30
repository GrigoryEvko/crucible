// The masks of the real threads of run_joined whose bodies talk
// (the threads that talk of fixy/os/ThreadTasks.h).
//
// The process keeps a planted topology in place of the one of its host
// (own_planted_host.h): sixteen CPUs in four L3 groups of four.  Each body gives back
// the mask that the kernel holds for its thread.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/concurrent/StageCpus.h>
#include <fixy/os/Sched.h>
#include <fixy/os/ThreadTasks.h>

#include <foundation/algebra/lattices/AffinityLattice.h>
#include <foundation/effects/Ctx.h>
#include <foundation/effects/Effect.h>

#include "../skipped_test.h"
#include "own_planted_host.h"

#include <cstddef>
#include <cstdint>
#include <utility>

namespace {

namespace cc = ::fixy::concurrent;
namespace eff = ::foundation::effects;
using ::foundation::algebra::lattices::AffinityMask;
using ::fixy::thread::run_joined;
using ::fixy::thread::ThreadOptions;
using own_host::CpuPosition;
using own_host::Cpus;

constexpr ::fixy::TestRunnerCtx kTest{eff::testing::test()};

// The two ends of a link between two bodies.
struct OuterLink {};
struct InnerLink {};
template <class Link>
struct Writer {
    using channel_type = Link;
};
template <class Link>
struct Reader {
    using channel_type = Link;
};

// The mask of the calling thread.
template <class Ctx>
[[nodiscard]] AffinityMask own_mask(Ctx const& ctx) noexcept {
    return ::fixy::sched::read_affinity(ctx, own_host::kReadKey).expect("a thread reads its own affinity mask");
}

// The masks of two threads.
struct TwoMasks {
    AffinityMask left{};
    AffinityMask right{};
};

// Starts two threads whose bodies own the two ends of the link.
template <class Link, class Ctx>
[[nodiscard]] TwoMasks join_talking_pair(Ctx const& ctx, ThreadOptions const& options) noexcept {
    auto const masks = run_joined(
                           ctx, options,
                           [end = Writer<Link>{}](auto const& own) noexcept {
                               static_cast<void>(end);
                               return own_mask(own);
                           },
                           [end = Reader<Link>{}](auto const& own) noexcept {
                               static_cast<void>(end);
                               return own_mask(own);
                           })
                           .expect("the test starts two threads");
    return TwoMasks{masks.at(::fixy::index<0>()), masks.at(::fixy::index<1>())};
}

// Starts two threads whose bodies own no end.
template <class Ctx>
[[nodiscard]] TwoMasks join_silent_pair(Ctx const& ctx) noexcept {
    auto const masks = run_joined(
                           ctx, ThreadOptions{}, [](auto const& own) noexcept { return own_mask(own); },
                           [](auto const& own) noexcept { return own_mask(own); })
                           .expect("the test starts two threads");
    return TwoMasks{masks.at(::fixy::index<0>()), masks.at(::fixy::index<1>())};
}

// True when the mask is one L3 group of the planted host.
[[nodiscard]] bool is_one_group(Cpus const& cpus, AffinityMask const& mask) noexcept {
    for (CpuPosition const position : Cpus::indices()) {
        if (mask == own_host::block_of(cpus, position, own_host::kCpusOfGroup)) return true;
    }
    return false;
}

// Two bodies that talk share one L3 group, and a third body that talks to none keeps the
// CPUs of the starter.  The call gives its cores back, and the starter has its own mask
// again.
void test_talkers_share_a_group(Cpus const& cpus, AffinityMask const& room) {
    ::fixy::BgLoadCtx const ctx{eff::testing::bg()};
    auto const masks = run_joined(
                           ctx, ThreadOptions{},
                           [end = Writer<OuterLink>{}](auto const& own) noexcept {
                               static_cast<void>(end);
                               return own_mask(own);
                           },
                           [](auto const& own) noexcept { return own_mask(own); },
                           [end = Reader<OuterLink>{}](auto const& own) noexcept {
                               static_cast<void>(end);
                               return own_mask(own);
                           })
                           .expect("the test starts three threads");
    CRUCIBLE_TEST_ASSERT(kTest, is_one_group(cpus, masks.at(::fixy::index<0>())));
    CRUCIBLE_TEST_ASSERT(kTest, masks.at(::fixy::index<0>()) == masks.at(::fixy::index<2>()));
    CRUCIBLE_TEST_ASSERT(kTest, masks.at(::fixy::index<1>()) == room);
    CRUCIBLE_TEST_ASSERT(kTest, cc::process_cpu_claims()->claimed().is_empty());
    CRUCIBLE_TEST_ASSERT(kTest, own_mask(ctx) == room);
    ::fixy::check::pass(kTest, "  two bodies that talk share an L3 group, and the third keeps the CPUs\n");
}

// Bodies that own no end keep the CPUs of the starter, and a mask of the options takes the
// place of the rule.
void test_other_calls_keep_their_cpus(Cpus const& cpus, AffinityMask const& room) {
    ::fixy::BgLoadCtx const ctx{eff::testing::bg()};
    TwoMasks const silent = join_silent_pair(ctx);
    CRUCIBLE_TEST_ASSERT(kTest, silent.left == room && silent.right == room);
    AffinityMask const stated = own_host::block_of(cpus, ::fixy::index<0>(), own_host::kCpusOfNode);
    TwoMasks const told = join_talking_pair<OuterLink>(ctx, ThreadOptions{.affinity = stated});
    CRUCIBLE_TEST_ASSERT(kTest, told.left == stated && told.right == stated);
    ::fixy::check::pass(kTest, "  a call with no talk or with a mask of its own gets no place\n");
}

// The masks of the threads that a thread with a place starts.
struct NestedMasks {
    AffinityMask own{};
    TwoMasks silent{};
    TwoMasks talking{};
    AffinityMask own_after{};
    TwoMasks narrowed{};
};

// A thread with a place starts its threads from the CPUs of the first starter: threads that
// do not talk get all of them, and two that talk get one L3 group.  After the thread
// changes its mask, its threads keep the new one.
void test_places_do_not_narrow(Cpus const& cpus, AffinityMask const& room) {
    ::fixy::BgLoadCtx const ctx{eff::testing::bg()};
    AffinityMask const chosen = own_host::block_of(cpus, ::fixy::index<6>(), 2);
    auto const masks = run_joined(
                           ctx, ThreadOptions{},
                           [end = Writer<OuterLink>{}, chosen](auto const& own) noexcept {
                               static_cast<void>(end);
                               NestedMasks nested{};
                               nested.own = own_mask(own);
                               nested.silent = join_silent_pair(own);
                               nested.talking = join_talking_pair<InnerLink>(own, ThreadOptions{});
                               nested.own_after = own_mask(own);
                               ::fixy::sched::change_affinity_to_mask(own, own_host::kSetKey, chosen)
                                   .expect("a thread narrows its own affinity mask");
                               nested.narrowed = join_silent_pair(own);
                               return nested;
                           },
                           [end = Reader<OuterLink>{}]() noexcept { static_cast<void>(end); })
                           .expect("the test starts two threads");
    NestedMasks const nested = masks.at(::fixy::index<0>());
    CRUCIBLE_TEST_ASSERT(kTest, is_one_group(cpus, nested.own));
    CRUCIBLE_TEST_ASSERT(kTest, nested.silent.left == room && nested.silent.right == room);
    CRUCIBLE_TEST_ASSERT(kTest, is_one_group(cpus, nested.talking.left));
    CRUCIBLE_TEST_ASSERT(kTest, nested.talking.left == nested.talking.right);
    CRUCIBLE_TEST_ASSERT(kTest, nested.own_after == nested.own);
    CRUCIBLE_TEST_ASSERT(kTest, nested.narrowed.left == chosen && nested.narrowed.right == chosen);
    ::fixy::check::pass(kTest, "  the threads of a thread with a place start from the CPUs of the first starter\n");
}

}  // namespace

int main() {
    return own_host::become_planted_host().match(
        [](Cpus cpus) noexcept {
            AffinityMask const room = own_host::block_of(cpus, ::fixy::index<0>(), own_host::kCpus);
            test_talkers_share_a_group(cpus, room);
            test_other_calls_keep_their_cpus(cpus, room);
            test_places_do_not_narrow(cpus, room);
            ::fixy::check::pass(kTest, "test_talking_threads passed\n");
            return 0;
        },
        []() noexcept { return int{crucible::test::kSkippedExit}; });
}
