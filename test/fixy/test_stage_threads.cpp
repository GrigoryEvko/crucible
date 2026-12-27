// The masks of the real threads of the stages of a run on a shared host.
//
// The process keeps a planted topology in place of the one of its host, so the test
// runs the same case on each host, also behind a fence of CPUs.  The planted host
// has sixteen CPUs that the test can use, in four L3 groups of four CPUs and two
// NUMA nodes, and it reserves none.  Each of four stages must keep the CPUs of the
// node of the thread that feeds the run, with no CPU of that thread.  Three stages
// find a core in the group of the feeder, and the fourth one goes to the other group
// of the node.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/concurrent/ParallelismRule.h>
#include <fixy/concurrent/Pipeline.h>
#include <fixy/os/CpuList.h>
#include <fixy/os/Futex.h>
#include <fixy/os/Sched.h>
#include <fixy/os/Topology.h>

#include <foundation/algebra/lattices/AffinityLattice.h>
#include <foundation/effects/Ctx.h>
#include <foundation/effects/Effect.h>

#include "../door_keys.h"
#include "../skipped_test.h"
#include "shape_tree.h"

#include <cstddef>
#include <cstdint>
#include <utility>

namespace {

namespace cc = ::fixy::concurrent;
namespace eff = ::foundation::effects;
using ::foundation::algebra::lattices::AffinityLattice;
using ::foundation::algebra::lattices::AffinityMask;

constexpr std::size_t kCpus = 16;
constexpr std::size_t kCpusOfGroup = 4;
constexpr std::size_t kCpusOfNode = 8;
constexpr std::size_t kStages = 4;

// The ids of the CPUs of the planted host, in increasing order.
using Cpus = ::fixy::FixedArray<std::uint32_t, kCpus>;
using CpuPosition = ::fixy::Index<kCpus>;
using StageIndex = ::fixy::Index<kStages>;

constexpr auto kReadKey = crucible::test::door_key_v<crucible::test::DoorCall::sched_getaffinity>;
constexpr auto kSetKey = crucible::test::door_key_v<crucible::test::DoorCall::sched_setaffinity>;

[[nodiscard]] AffinityMask mask_of(std::uint32_t cpu) noexcept {
    return ::foundation::algebra::lattices::mask_of_cpu(::fixy::CpuIndex{cpu}).expect("a CPU of a mask has a mask");
}

// The CPUs of the block of size CPUs that holds the position.
[[nodiscard]] AffinityMask block_of(Cpus const& cpus, CpuPosition position, std::size_t size) noexcept {
    AffinityMask block{};
    for (CpuPosition const other : Cpus::indices()) {
        if (other.raw() / size != position.raw() / size) continue;
        block = AffinityLattice::join(block, mask_of(cpus.at(other)));
    }
    return block;
}

[[nodiscard]] shape_tree::PlantText list_of(AffinityMask const& mask) noexcept {
    shape_tree::PlantText text{};
    ::fixy::topology::append_cpu_list(text, mask).expect("a list of sixteen CPUs fits 128 characters");
    return text;
}

// Writes the planted host on the CPUs.
void plant_host(shape_tree::ShapeTree const& tree, Cpus const& cpus) noexcept {
    for (CpuPosition const position : Cpus::indices()) {
        std::uint32_t const cpu = cpus.at(position);
        shape_tree::PlantText const self = shape_tree::ShapeTree::number(cpu);
        shape_tree::PlantText const group = list_of(block_of(cpus, position, kCpusOfGroup));
        tree.cpu(cpu, 0, cpu, self.view());
        tree.cache(cpu, 0, 3, "Unified", "32768K", group.view());
    }
    shape_tree::PlantText const first = list_of(block_of(cpus, ::fixy::index<0>(), kCpusOfNode));
    shape_tree::PlantText const second = list_of(block_of(cpus, ::fixy::index<kCpusOfNode>(), kCpusOfNode));
    tree.node(0, first.view(), "10 20");
    tree.node(1, second.view(), "20 10");
}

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
    stage_masks.set(StageIndex::check(arrival).expect("each stage arrives one time"),
                    ::fixy::sched::read_affinity(bg, kReadKey).expect("a thread reads its own affinity mask"));
}

// Runs four stages that the thread on the CPU of the position feeds.  Gives the
// count of the stages that do not keep the node of that CPU.
[[nodiscard]] int run_beside_feeder(Cpus const& cpus, CpuPosition feeder) noexcept {
    ::fixy::BgDrainCtx const bg{eff::testing::bg()};
    AffinityMask const fed_by = mask_of(cpus.at(feeder));
    AffinityMask const want = AffinityLattice::difference(block_of(cpus, feeder, kCpusOfNode), fed_by);
    arrivals.store_release(0);
    auto const stage = [&bg]() noexcept { return cc::mint_stage<&reporting_stage>(bg, StageInput{}, StageOutput{}); };
    auto pipeline = cc::mint_pipeline(bg, stage(), stage(), stage(), stage());
    std::move(pipeline).run_avoiding(bg, fed_by).expect("the test starts the threads of the stages");
    CRUCIBLE_FATAL_INVARIANT(arrivals.load_acquire() == kStages);
    int failures = 0;
    for (AffinityMask const& mask : stage_masks) {
        if (mask == want) continue;
        shape_tree::PlantText const got_text = list_of(mask);
        shape_tree::PlantText const want_text = list_of(want);
        ::fixy::report(::fixy::Sink::Err, "a stage of the feeder on CPU {} keeps the CPUs {}, want {}\n",
                       cpus.at(feeder), got_text.view(), want_text.view());
        ++failures;
    }
    return failures;
}

}  // namespace

int main() {
    ::fixy::BgDrainCtx const bg{eff::testing::bg()};
    ::fixy::InitLoadCtx const startup{eff::testing::init()};
    AffinityMask const own = ::fixy::sched::read_affinity(bg, kReadKey).expect("the test reads its own affinity mask");
    if (own.popcount() < kCpus) {
        ::fixy::report(::fixy::Sink::Err, "[skipped] the test can use {} CPUs, and the planted host has {}\n",
                       own.popcount(), kCpus);
        return crucible::test::kSkippedExit;
    }
    Cpus cpus{};
    AffinityMask room{};
    std::size_t taken = 0;
    for (::fixy::CpuIndex const cpu : own) {
        for (CpuPosition const position : CpuPosition::check(taken)) {
            cpus.set(position, cpu.raw());
            room = AffinityLattice::join(room, mask_of(cpu.raw()));
        }
        ++taken;
    }
    // The threads of the stages take the mask of the thread that runs the pipeline.
    ::fixy::sched::change_affinity_to_mask(bg, kSetKey, room).expect("the test narrows its own affinity mask");

    // The first build of the cell gives the topology of the process, and the load
    // then keeps it.
    shape_tree::ShapeTree const tree{};
    plant_host(tree, cpus);
    static_cast<void>(cc::parallelism_rule_detail::host_topology.get_or_init(
        startup, [&tree]() noexcept { return shape_tree::probe(tree); }));
    static_cast<void>(cc::ParallelismRule::load_host_facts(startup));

    int const failures = run_beside_feeder(cpus, ::fixy::index<5>()) + run_beside_feeder(cpus, ::fixy::index<13>());
    return failures == 0 ? 0 : 1;
}
