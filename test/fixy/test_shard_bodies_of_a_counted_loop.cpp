// Each shard of mint_parallel_for_n calls a body that no other shard wrote, on the
// independent parts of a host.  The bodies are those of shard_body_rig.h.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/concurrent/Spawn.h>

#include <cstddef>

#include "pool_host_rig.h"
#include "shard_body_rig.h"

namespace bodies = shard_body_rig;
namespace rig = stored_borrow_rig;
namespace cc = ::fixy::concurrent;

int main() {
    constexpr ::fixy::TestRunnerCtx test{rig::eff::testing::test()};
    ::fixy::Box<pool_host_rig::Host> const host = pool_host_rig::mint_host();
    auto const make_parts = [&host]() noexcept { return ::fixy::spawn::independent_parts(*host); };

    // The rule runs the small budget on the calling thread, so one thread runs each
    // shard, and a shard would read what a shard before it left in a shared body.
    bodies::check_each_body<bodies::Loop::Counted>(make_parts, cc::WorkBudget{.read_bytes = 64});
    ::fixy::check::pass(test, "  one thread runs the shards of each body\n");

    // On a host of more than one CPU, the shards of the large budget run as one call of
    // the pool.  The rule reads the facts of this host for it.
    static_cast<void>(cc::ParallelismRule::load_host_facts(::fixy::InitLoadCtx{rig::eff::testing::init()}));
    bodies::check_each_body<bodies::Loop::Counted>(make_parts, cc::WorkBudget{.read_bytes = std::size_t{1} << 40U});
    ::fixy::check::pass(test, "test_shard_bodies_of_a_counted_loop: ALL PASSED\n");
    return 0;
}
