#pragma once

// A planted host that a test process keeps as its own, for the tests of the masks of
// real threads.
//
// The planted host has sixteen CPUs that the test can use, in four L3 groups of four
// CPUs and two NUMA nodes, and it reserves none.  Its CPUs are the first ones of the
// mask of the test, so the test runs the same case on each host, also behind a fence
// of CPUs.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/concurrent/ParallelismRule.h>
#include <fixy/os/CpuList.h>
#include <fixy/os/Sched.h>
#include <fixy/os/Topology.h>

#include <foundation/algebra/lattices/AffinityLattice.h>
#include <foundation/effects/Ctx.h>
#include <foundation/effects/Effect.h>

#include "../door_keys.h"
#include "shape_tree.h"

#include <cstddef>
#include <cstdint>

namespace own_host {

using ::foundation::algebra::lattices::AffinityLattice;
using ::foundation::algebra::lattices::AffinityMask;

inline constexpr std::size_t kCpus = 16;
inline constexpr std::size_t kCpusOfGroup = 4;
inline constexpr std::size_t kCpusOfNode = 8;

// The ids of the CPUs of the planted host, in increasing order.
using Cpus = ::fixy::FixedArray<std::uint32_t, kCpus>;
using CpuPosition = ::fixy::Index<kCpus>;

inline constexpr auto kReadKey = crucible::test::door_key_v<crucible::test::DoorCall::sched_getaffinity>;
inline constexpr auto kSetKey = crucible::test::door_key_v<crucible::test::DoorCall::sched_setaffinity>;

[[nodiscard]] inline AffinityMask mask_of(std::uint32_t cpu) noexcept {
    return ::foundation::algebra::lattices::mask_of_cpu(::fixy::CpuIndex{cpu}).expect("a CPU of a mask has a mask");
}

// The CPUs of the block of size CPUs that holds the position.
[[nodiscard]] inline AffinityMask block_of(Cpus const& cpus, CpuPosition position, std::size_t size) noexcept {
    AffinityMask block{};
    for (CpuPosition const other : Cpus::indices()) {
        if (other.raw() / size != position.raw() / size) continue;
        block = AffinityLattice::join(block, mask_of(cpus.at(other)));
    }
    return block;
}

[[nodiscard]] inline shape_tree::PlantText list_of(AffinityMask const& mask) noexcept {
    shape_tree::PlantText text{};
    ::fixy::topology::append_cpu_list(text, mask).expect("a list of sixteen CPUs fits 128 characters");
    return text;
}

// Writes the planted host on the CPUs.
inline void plant_host(shape_tree::ShapeTree const& tree, Cpus const& cpus) noexcept {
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

// Narrows the mask of the calling thread to the CPUs of the planted host, and makes that
// host the topology of the process.  No CPUs when the test can use fewer than the host
// has.
[[nodiscard]] inline ::fixy::Option<Cpus> become_planted_host() noexcept {
    ::fixy::BgDrainCtx const bg{::foundation::effects::testing::bg()};
    ::fixy::InitLoadCtx const startup{::foundation::effects::testing::init()};
    AffinityMask const own = ::fixy::sched::read_affinity(bg, kReadKey).expect("the test reads its own affinity mask");
    if (own.popcount() < kCpus) {
        ::fixy::report(::fixy::Sink::Err, "[skipped] the test can use {} CPUs, and the planted host has {}\n",
                       own.popcount(), kCpus);
        return ::fixy::none;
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
    ::fixy::sched::change_affinity_to_mask(bg, kSetKey, room).expect("the test narrows its own affinity mask");

    // The first build of the cell gives the topology of the process, and the load
    // then keeps it.
    shape_tree::ShapeTree const tree{};
    plant_host(tree, cpus);
    static_cast<void>(::fixy::concurrent::parallelism_rule_detail::host_topology.get_or_init(
        startup, [&tree]() noexcept { return shape_tree::probe(tree); }));
    static_cast<void>(::fixy::concurrent::ParallelismRule::load_host_facts(startup));
    return ::fixy::some(cpus);
}

}  // namespace own_host
