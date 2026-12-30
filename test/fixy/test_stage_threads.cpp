// The masks of the real threads of the stages of a run on a shared host.
//
// The process keeps a planted topology in place of the one of its host
// (own_planted_host.h).  Each of four stages must keep the CPUs of the node of the
// thread that feeds the run, with no CPU of that thread.  Three stages find a core in
// the group of the feeder, and the fourth one goes to the other group of the node.
//
// A thread that the thread door put into one L3 group runs such stages too.  They keep the
// CPUs of a node, because the place is for that thread alone.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/concurrent/Pipeline.h>
#include <fixy/os/Futex.h>
#include <fixy/os/Sched.h>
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
using ::foundation::algebra::lattices::AffinityLattice;
using ::foundation::algebra::lattices::AffinityMask;
using own_host::CpuPosition;
using own_host::Cpus;

constexpr std::size_t kStages = 4;
using StageIndex = ::fixy::Index<kStages>;

// The stages chain, so each handle names one channel.  The working set is past each
// private cache, so the pipeline starts one thread for each stage.
struct StageChannel {};

struct StageInput {
    using channel_type = StageChannel;
    static constexpr std::size_t per_call_working_set = std::size_t{64} << 20;
    static constexpr std::size_t channel_capacity = 0;
    [[nodiscard]] ::fixy::Option<int> try_pop() noexcept { return ::fixy::Option<int>::some(1); }
};

struct StageOutput {
    using channel_type = StageChannel;
    static constexpr std::size_t per_call_working_set = std::size_t{64} << 20;
    static constexpr std::size_t channel_capacity = 0;
    [[nodiscard]] bool try_push(int const&) noexcept { return true; }
};

// The mask of the thread of each stage.  Each stage has its own arrival, so no two
// threads write one element, and the join of the run orders the writes before the
// reads of the test.
::fixy::Atomic<std::uint32_t> arrivals{0};
::fixy::FixedArray<AffinityMask, kStages> stage_masks{};

void reporting_stage(StageInput&&, StageOutput&&) noexcept {
    ::fixy::BgDrainCtx const bg{eff::testing::bg()};
    std::uint32_t const arrival = arrivals.fetch_add_acq_rel(1);
    stage_masks.set(
        StageIndex::check(arrival).expect("each stage arrives one time"),
        ::fixy::sched::read_affinity(bg, own_host::kReadKey).expect("a thread reads its own affinity mask"));
}

// Runs four stages that the thread on the CPU of the position feeds.  Gives the
// count of the stages that do not keep the node of that CPU.
[[nodiscard]] int run_beside_feeder(Cpus const& cpus, CpuPosition feeder) noexcept {
    ::fixy::BgDrainCtx const bg{eff::testing::bg()};
    AffinityMask const fed_by = own_host::mask_of(cpus.at(feeder));
    AffinityMask const want =
        AffinityLattice::difference(own_host::block_of(cpus, feeder, own_host::kCpusOfNode), fed_by);
    arrivals.store_release(0);
    auto const stage = [&bg]() noexcept { return cc::mint_stage<&reporting_stage>(bg, StageInput{}, StageOutput{}); };
    auto pipeline = cc::mint_pipeline(bg, stage(), stage(), stage(), stage());
    std::move(pipeline).run_avoiding(bg, fed_by).expect("the test starts the threads of the stages");
    CRUCIBLE_FATAL_INVARIANT(arrivals.load_acquire() == kStages);
    int failures = 0;
    for (AffinityMask const& mask : stage_masks) {
        if (mask == want) continue;
        shape_tree::PlantText const got_text = own_host::list_of(mask);
        shape_tree::PlantText const want_text = own_host::list_of(want);
        ::fixy::report(::fixy::Sink::Err, "a stage of the feeder on CPU {} keeps the CPUs {}, want {}\n",
                       cpus.at(feeder), got_text.view(), want_text.view());
        ++failures;
    }
    return failures;
}

// The two ends of a link between the two bodies of a call.
struct BodyLink {};
struct LinkWriter {
    using channel_type = BodyLink;
};
struct LinkReader {
    using channel_type = BodyLink;
};

// Runs four stages from a thread whose mask is one L3 group.  Gives the count of the stages
// that keep fewer CPUs than a whole node.
[[nodiscard]] int run_from_a_thread_with_a_place(Cpus const& cpus) noexcept {
    ::fixy::BgLoadCtx const ctx{eff::testing::bg()};
    arrivals.store_release(0);
    ::fixy::thread::run_joined(
        ctx, ::fixy::thread::ThreadOptions{},
        [end = LinkWriter{}]() noexcept {
            static_cast<void>(end);
            ::fixy::BgDrainCtx const bg{eff::testing::bg()};
            auto const stage = [&bg]() noexcept {
                return cc::mint_stage<&reporting_stage>(bg, StageInput{}, StageOutput{});
            };
            auto pipeline = cc::mint_pipeline(bg, stage(), stage(), stage(), stage());
            std::move(pipeline).run(bg).expect("the test starts the threads of the stages");
        },
        [end = LinkReader{}]() noexcept { static_cast<void>(end); })
        .expect("the test starts two threads that talk");
    CRUCIBLE_FATAL_INVARIANT(arrivals.load_acquire() == kStages);
    int failures = 0;
    for (AffinityMask const& mask : stage_masks) {
        bool const is_one_node = mask == own_host::block_of(cpus, ::fixy::index<0>(), own_host::kCpusOfNode)
                              || mask == own_host::block_of(cpus, ::fixy::index<8>(), own_host::kCpusOfNode);
        if (is_one_node) continue;
        shape_tree::PlantText const got_text = own_host::list_of(mask);
        ::fixy::report(::fixy::Sink::Err, "a stage that a thread with a place starts keeps the CPUs {}, want a node\n",
                       got_text.view());
        ++failures;
    }
    return failures;
}

}  // namespace

int main() {
    // The threads of the stages take the mask of the thread that runs the pipeline.
    return own_host::become_planted_host().match(
        [](Cpus cpus) noexcept {
            int const failures = run_beside_feeder(cpus, ::fixy::index<5>())
                               + run_beside_feeder(cpus, ::fixy::index<13>()) + run_from_a_thread_with_a_place(cpus);
            return failures == 0 ? 0 : 1;
        },
        []() noexcept { return int{crucible::test::kSkippedExit}; });
}
