// Independent bodies read an object that two threads can write, when each of them reaches it
// only through const (rule 13 of foundation/Closure.h).  No body writes the object, so no
// body waits for a sibling, and each call ends on a host of one seat too.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/OwnedRegion.h>
#include <fixy/check/Check.h>
#include <fixy/concurrent/Spawn.h>
#include <fixy/concurrent/WorkerPool.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Reduce.h>
#include <foundation/core/Ref.h>
#include <foundation/effects/Effect.h>

#include "pool_host_rig.h"

#include <cstddef>
#include <cstdint>
#include <utility>

namespace {

namespace cc = ::fixy::concurrent;
namespace core = ::foundation::core;
namespace eff = ::foundation::effects;
namespace spawn = ::fixy::spawn;

constexpr ::fixy::TestRunnerCtx kTest{eff::testing::test()};
using Count = std::uint64_t;
using LoopCtx = eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::Alloc, eff::Effect::Block>>;
[[nodiscard]] constexpr LoopCtx grant_loop() noexcept { return LoopCtx{eff::testing::bg()}; }
constexpr cc::WorkBudget kBudget{.read_bytes = std::size_t{1} << 40U};
constexpr core::GrainPlan<1> kGrains{::fixy::ElementCount{16}};

struct Parts {
    using permission_row = eff::Row<>;
    using scope_door = ::fixy::RegionScopeDoor;
};

// A node that publishes its weight in an Atomic, as a region of the DAG publishes its
// kernel.
struct Node {
    ::fixy::Atomic<Count> weight{0};
};

[[nodiscard]] ::fixy::HeapArray<Count> make_zeros(std::size_t count) noexcept {
    return ::fixy::mint_heap_array(eff::testing::test().alloc,
                                   ::fixy::HeapCount<Count>::expect_fits(count, "the run of the test fits"), Count{0});
}

using OneSeat = cc::PoolHost<1, 2>;
[[nodiscard]] ::fixy::Box<OneSeat> mint_one_seat() noexcept {
    return cc::mint_pool_host<1, 2>(pool_host_rig::HostCtx{eff::testing::bg()}, ::fixy::thread::ThreadOptions{},
                                    cc::WorkerPlan<1>::flat(cc::WorkerCount{1}))
        .expect("the test starts the one seat of its host");
}

// The grains that ran under the scope, by two halves that share it.  Each half asks the
// scope itself, and it gives the scope to a loop of its own.
template <class Host>
[[nodiscard]] Count count_grains_of_two_halves(Host const& host, cc::TaskScope const& scope) noexcept {
    using Worker = typename Host::Worker;
    return host.run(grant_loop(), [&scope](Worker& worker) noexcept {
        auto const run_grains = [&scope](Worker& own) noexcept -> Count {
            if (scope.is_cancelled(eff::testing::test().nondet)) return 0;
            ::foundation::ShardedTally const grains;
            static_cast<void>(
                own.for_each_grain(scope, kGrains, [&grains](Worker&, core::GrainId) noexcept { grains.add(1); }));
            return grains.read(eff::testing::test().nondet);
        };
        auto const [near, far] = worker.join([run_grains](Worker& left) noexcept { return run_grains(left); },
                                             [run_grains](Worker& right) noexcept { return run_grains(right); });
        return near + far;
    });
}

template <class Host>
[[nodiscard]] bool shares_a_const_scope(Host const& host) noexcept {
    cc::TaskScope scope{};
    if (count_grains_of_two_halves(host, scope) != 32) return false;
    scope.cancel();
    return count_grains_of_two_halves(host, scope) == 0;
}

// The sum of the weights of the nodes from first on, by halves that read the same run.
template <class Worker>
[[nodiscard]] Count add_weights(Worker& worker, ::fixy::View<Node const> nodes) noexcept {
    if (nodes.size() == 1) return (*nodes.begin()).weight.load_acquire();
    std::size_t const half = nodes.size() / 2;
    auto const [near, far] = worker.join(
        [nodes, half](Worker& left) noexcept {
            return add_weights(left, nodes.window(0, half).expect("the near half lies in the run"));
        },
        [nodes, half](Worker& right) noexcept {
            return add_weights(right, nodes.window(half, nodes.size() - half).expect("the far half lies in the run"));
        });
    return near + far;
}

[[nodiscard]] ::fixy::HeapArray<Node> make_nodes(std::size_t count) noexcept {
    ::fixy::HeapArray<Node> nodes = ::fixy::mint_heap_array_with<Node>(
        eff::testing::test().alloc, ::fixy::HeapCount<Node>::expect_fits(count, "the nodes of the test fit"),
        [](std::size_t index) noexcept { return Node{.weight = ::fixy::Atomic<Count>{index + 1}}; });
    return nodes;
}

template <class Host>
[[nodiscard]] bool walks_the_nodes_by_halves(Host const& host) noexcept {
    ::fixy::HeapArray<Node> const nodes = make_nodes(64);
    ::fixy::View<Node const> const run = nodes.view();
    Count const sum =
        host.run(grant_loop(), [run](typename Host::Worker& worker) noexcept { return add_weights(worker, run); });
    return sum == Count{64} * 65 / 2;
}

// Each part adds the weights of all nodes into its own shard, unless the caller raised the
// stop flag before.  The nodes enter as an input, and the flag as a const capture.
template <class Host>
[[nodiscard]] Count add_weights_in_a_loop(Host const& host, ::fixy::Atomic<bool> const& should_stop) noexcept {
    ::fixy::HeapArray<Node> const nodes = make_nodes(4);
    auto const add_all = [&should_stop](auto shard, auto, auto run) noexcept {
        for (Count& sum : shard)
            for (Node const& node : run)
                if (!should_stop.load_acquire()) sum += node.weight.load_acquire();
    };
    ::fixy::HeapArray<Count> const sums =
        ::fixy::with_region<Parts>(make_zeros(4), [&host, &nodes, add_all](auto region) noexcept {
            return spawn::mint_parallel_for<4>(grant_loop(), spawn::independent_parts(host), kBudget, std::move(region),
                                               spawn::reads(nodes), add_all);
        });
    Count total = 0;
    for (Count const sum : sums)
        total += sum;
    return total;
}

template <class Host>
[[nodiscard]] bool reads_nodes_and_a_stop_flag(Host const& host) noexcept {
    ::fixy::Atomic<bool> should_stop{false};
    if (add_weights_in_a_loop(host, should_stop) != 40) return false;
    should_stop.store_release(true);
    return add_weights_in_a_loop(host, should_stop) == 0;
}

}  // namespace

int main() {
    ::fixy::Box<OneSeat> const one_seat = mint_one_seat();
    ::fixy::Box<pool_host_rig::Host> const seats = pool_host_rig::mint_host();
    CRUCIBLE_TEST_ASSERT(kTest, shares_a_const_scope(*one_seat) && shares_a_const_scope(*seats));
    CRUCIBLE_TEST_ASSERT(kTest, walks_the_nodes_by_halves(*one_seat) && walks_the_nodes_by_halves(*seats));
    CRUCIBLE_TEST_ASSERT(kTest, reads_nodes_and_a_stop_flag(*one_seat) && reads_nodes_and_a_stop_flag(*seats));
    ::fixy::check::pass(kTest, "test_const_cells: all tests passed\n");
    return 0;
}
