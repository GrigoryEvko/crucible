// The maps of a reduce read an object that two threads can write, when each of them reaches
// it only through const (rule 13 of foundation/Closure.h).  No map writes the object, so no
// map waits for another grain, and each call ends on a host of one seat too.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/concurrent/WorkerPool.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Reduce.h>
#include <foundation/effects/Effect.h>

#include "pool_host_rig.h"

#include <cstddef>
#include <cstdint>

namespace {

namespace cc = ::fixy::concurrent;
namespace core = ::foundation::core;
namespace eff = ::foundation::effects;

constexpr ::fixy::TestRunnerCtx kTest{eff::testing::test()};
using Count = std::uint64_t;
using RunCtx = eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::Block>>;
[[nodiscard]] constexpr RunCtx grant_run() noexcept { return RunCtx{eff::testing::bg()}; }
constexpr std::size_t kNodes = 64;

// A node that publishes its weight in an Atomic, as a region of the DAG publishes its
// kernel.
struct Node {
    ::fixy::Atomic<Count> weight{0};
};

using OneSeat = cc::PoolHost<1, 2>;
[[nodiscard]] ::fixy::Box<OneSeat> mint_one_seat() noexcept {
    return cc::mint_pool_host<1, 2>(pool_host_rig::HostCtx{eff::testing::bg()}, ::fixy::thread::ThreadOptions{},
                                    cc::WorkerPlan<1>::flat(cc::WorkerCount{1}))
        .expect("the test starts the one seat of its host");
}

// The map of each grain reads one node, and the caller can cancel the scope before the call.
template <class Host>
[[nodiscard]] bool walks_the_nodes(Host const& host) noexcept {
    ::fixy::HeapArray<Node> const nodes = ::fixy::mint_heap_array_with<Node>(
        eff::testing::test().alloc, ::fixy::HeapCount<Node>::constant<kNodes>(),
        [](std::size_t index) noexcept { return Node{.weight = ::fixy::Atomic<Count>{index + 1}}; });
    cc::TaskScope scope{};
    auto const add_all = [run = nodes.view(), &scope](typename Host::Worker& worker) noexcept {
        auto const map = [run](core::GrainId grain) noexcept {
            return (*run.get(grain.raw()).expect("each grain has a node")).weight.load_acquire();
        };
        return worker.template reduce_grains<kNodes>(scope, core::GrainPlan<1>{::fixy::ElementCount{kNodes}}, map,
                                                     [](Count near, Count far) noexcept { return near + far; });
    };
    Count const sum =
        host.run(grant_run(), add_all).expect("a scope with no cancel ends").expect("a plan of grains gives a sum");
    scope.cancel();
    return sum == Count{kNodes} * (kNodes + 1) / 2 && host.run(grant_run(), add_all).is_err();
}

}  // namespace

int main() {
    ::fixy::Box<OneSeat> const one_seat = mint_one_seat();
    ::fixy::Box<pool_host_rig::Host> const seats = pool_host_rig::mint_host();
    CRUCIBLE_TEST_ASSERT(kTest, walks_the_nodes(*one_seat) && walks_the_nodes(*seats));
    ::fixy::check::pass(kTest, "test_reduce_reads_cells: all tests passed\n");
    return 0;
}
