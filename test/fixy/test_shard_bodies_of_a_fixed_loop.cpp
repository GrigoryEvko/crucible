// Each shard of mint_parallel_for calls a body that no other shard wrote, on the
// independent parts of a host.  The bodies are those of shard_body_rig.h.  The one
// shard of a loop can also have a body that does not copy.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/concurrent/Spawn.h>

#include <cstddef>

#include "pool_host_rig.h"
#include "shard_body_rig.h"

namespace {

namespace bodies = shard_body_rig;
namespace rig = stored_borrow_rig;
namespace cc = ::fixy::concurrent;
namespace spawn = ::fixy::spawn;

constexpr ::fixy::TestRunnerCtx kTestRunner{rig::eff::testing::test()};
constexpr cc::WorkBudget kSmallBudget{.read_bytes = 64};

// A body with a const call that does not copy.
struct MovesOnly {
    float value = 0.0F;

    explicit MovesOnly(float written) noexcept : value{written} {}
    MovesOnly(MovesOnly&&) noexcept = default;
    MovesOnly& operator=(MovesOnly&&) noexcept = default;
    MovesOnly(MovesOnly const&) = delete("the test asks for a body that does not copy");
    MovesOnly& operator=(MovesOnly const&) = delete("the test asks for a body that does not copy");
    ~MovesOnly() = default;

    void operator()(auto shard, auto /*place*/) const noexcept {
        for (float& element : shard)
            element = value;
    }
};

void check_one_shard(auto const& make_parts) noexcept {
    auto const back = ::fixy::with_region<rig::Written>(rig::make_items(), [&make_parts](auto region) noexcept {
        return spawn::mint_parallel_for<1>(bodies::grant_pool(), make_parts(), kSmallBudget, std::move(region),
                                           spawn::reads(), MovesOnly{3.0F});
    });
    for (float const element : back)
        CRUCIBLE_FATAL_INVARIANT(!(element < 3.0F) && !(element > 3.0F));
}

}  // namespace

int main() {
    ::fixy::Box<pool_host_rig::Host> const host = pool_host_rig::mint_host();
    auto const make_parts = [&host]() noexcept { return spawn::independent_parts(*host); };

    check_one_shard(make_parts);
    ::fixy::check::pass(kTestRunner, "  the one shard of a loop calls a const body that does not copy\n");

    // The rule runs the small budget on the calling thread, so one thread runs each
    // shard, and a shard would read what a shard before it left in a shared body.
    bodies::check_each_body<bodies::Loop::Fixed>(make_parts, kSmallBudget);
    ::fixy::check::pass(kTestRunner, "  one thread runs the shards of each body\n");

    // On a host of more than one CPU, the shards of the large budget run as one call of
    // the pool.  The rule reads the facts of this host for it.
    static_cast<void>(cc::ParallelismRule::load_host_facts(::fixy::InitLoadCtx{rig::eff::testing::init()}));
    bodies::check_each_body<bodies::Loop::Fixed>(make_parts, cc::WorkBudget{.read_bytes = std::size_t{1} << 40U});
    ::fixy::check::pass(kTestRunner, "test_shard_bodies_of_a_fixed_loop: ALL PASSED\n");
    return 0;
}
