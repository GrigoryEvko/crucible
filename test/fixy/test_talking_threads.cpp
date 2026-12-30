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
#include <fixy/os/Fs.h>
#include <fixy/os/Path.h>
#include <fixy/os/Process.h>
#include <fixy/os/Sched.h>
#include <fixy/os/StarterMask.h>
#include <fixy/os/ThreadTasks.h>

#include <foundation/algebra/lattices/AffinityLattice.h>
#include <foundation/effects/Ctx.h>
#include <foundation/effects/Effect.h>

#include "../skipped_test.h"
#include "own_planted_host.h"
#include "shape_tree.h"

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

// The line of the CPUs that a program sees for itself, as the kernel writes it.  The empty
// text for a program that did not run.
[[nodiscard]] shape_tree::PlantText cpus_of_a_program() noexcept {
    namespace fp = ::fixy::process;
    shape_tree::PlantText cpus{};
    fp::ProgramArguments arguments{};
    arguments.append("^Cpus_allowed_list:").expect("the arguments of the program fit their list");
    arguments.append("/proc/self/status").expect("the arguments of the program fit their list");
    ::foundation::os::RootSet const roots = ::fixy::fs::mint_test_root_set(kTest, ::fixy::fs::RootPlan{});
    fp::ProgramPath const path = ::fixy::sanitize_absolute_path(::fixy::mint_tagged<::fixy::tags::source::External>(
                                                                    ::fixy::TextView{"/usr/bin/grep"}))
                                     .expect("the path of the program is a sanitized path");
    fp::start_program(kTest, roots.ref(), path, arguments, fp::ProgramEnvironment{})
        .match(
            [&cpus](fp::ProgramChild child) noexcept {
                fp::wait_program_within(std::move(child), fp::WaitLimit{20000})
                    .match(
                        [&cpus](fp::ChildReport report) noexcept {
                            static_cast<void>(::fixy::format(cpus, "{}", report.output()).is_ok());
                        },
                        [](::foundation::os::Errno) noexcept {});
            },
            [](fp::ProgramStartError) noexcept {});
    return cpus;
}

// A program that a thread with a place starts gets the CPUs of the starter of that thread,
// because it can live longer than the call.  The thread has its place again after the start.
void test_program_gets_the_cpus_of_the_starter(AffinityMask const& room) {
    ::fixy::BgLoadCtx const ctx{eff::testing::bg()};
    shape_tree::PlantText const list = own_host::list_of(room);
    shape_tree::PlantText wanted{};
    CRUCIBLE_TEST_ASSERT(kTest, ::fixy::format(wanted, "Cpus_allowed_list:\t{}\n", list.view()).is_ok());
    CRUCIBLE_TEST_ASSERT(kTest, cpus_of_a_program() == wanted);
    auto const seen = run_joined(
                          ctx, ThreadOptions{},
                          [end = Writer<OuterLink>{}](auto const& own) noexcept {
                              static_cast<void>(end);
                              AffinityMask const before = own_mask(own);
                              shape_tree::PlantText const cpus = cpus_of_a_program();
                              return ::fixy::Record{cpus, before, own_mask(own)};
                          },
                          [end = Reader<OuterLink>{}]() noexcept { static_cast<void>(end); })
                          .expect("the test starts two threads");
    auto const [cpus, before, after] = seen.at(::fixy::index<0>());
    CRUCIBLE_TEST_ASSERT(kTest, before.popcount() == own_host::kCpusOfGroup);
    CRUCIBLE_TEST_ASSERT(kTest, cpus == wanted);
    CRUCIBLE_TEST_ASSERT(kTest, after == before);
    ::fixy::check::pass(kTest, "  a program of a thread with a place gets the CPUs of the starter\n");
}

// The threads that do not talk begin on the four cores of the L3 group of the starter, and
// the ones past them on its node.  Each of them then has the mask of the starter, and the
// starter keeps its own.
void test_threads_begin_near_the_starter(Cpus const& cpus, AffinityMask const& room) {
    ::fixy::BgLoadCtx const ctx{eff::testing::bg()};
    ::fixy::thread::BeginCpus const begin =
        ::fixy::thread::read_begin_cpus(ThreadOptions{}).expect("the process keeps the planted host");
    CRUCIBLE_TEST_ASSERT(kTest, is_one_group(cpus, begin.near));
    CRUCIBLE_TEST_ASSERT(kTest, begin.near_cores == own_host::kCpusOfGroup);
    CRUCIBLE_TEST_ASSERT(kTest, begin.node.popcount() == own_host::kCpusOfNode);
    CRUCIBLE_TEST_ASSERT(kTest, own_host::AffinityLattice::leq(begin.near, begin.node));
    CRUCIBLE_TEST_ASSERT(kTest, begin.allowed == room);

    // A call that states the near start gets it too.  A call that leaves the choice to Linux,
    // or that gives its threads a mask, changes no mask of the starter.
    using ::fixy::thread::ThreadBegin;
    CRUCIBLE_TEST_ASSERT(
        kTest,
        ::fixy::thread::read_begin_cpus(ThreadOptions{.begin = ::fixy::some(ThreadBegin::NearStarter)}).is_some());
    CRUCIBLE_TEST_ASSERT(
        kTest, ::fixy::thread::read_begin_cpus(ThreadOptions{.begin = ::fixy::some(ThreadBegin::Anywhere)}).is_none());
    CRUCIBLE_TEST_ASSERT(kTest, ::fixy::thread::read_begin_cpus(ThreadOptions{.affinity = begin.near}).is_none());

    ::fixy::Atomic<std::uint32_t> wide_masks{0};
    constexpr std::size_t kThreads = 7;
    ::fixy::thread::run_beside_each(
        ctx, ThreadOptions{}, ::fixy::Index<kThreads + 1>::check(kThreads).expect("seven threads"),
        [&wide_masks, room](::fixy::thread::BesideIndex) noexcept {
            if (own_mask(::fixy::BgLoadCtx{eff::testing::bg()}) == room)
                static_cast<void>(wide_masks.fetch_add_acq_rel(1));
        },
        []() noexcept {})
        .expect("the test starts seven threads");
    CRUCIBLE_TEST_ASSERT(kTest, wide_masks.load_acquire() == kThreads);
    CRUCIBLE_TEST_ASSERT(kTest, own_mask(ctx) == room);
    ::fixy::check::pass(kTest, "  each other thread begins near its starter and can use each CPU of it\n");
}

}  // namespace

int main() {
    return own_host::become_planted_host().match(
        [](Cpus cpus) noexcept {
            AffinityMask const room = own_host::block_of(cpus, ::fixy::index<0>(), own_host::kCpus);
            test_talkers_share_a_group(cpus, room);
            test_other_calls_keep_their_cpus(cpus, room);
            test_places_do_not_narrow(cpus, room);
            test_program_gets_the_cpus_of_the_starter(room);
            test_threads_begin_near_the_starter(cpus, room);
            ::fixy::check::pass(kTest, "test_talking_threads passed\n");
            return 0;
        },
        []() noexcept { return int{crucible::test::kSkippedExit}; });
}
