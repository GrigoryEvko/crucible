// Each shard calls a body that no other shard wrote, on waiting parts, which give each
// shard a thread of its own.  The bodies are those of shard_body_rig.h.  One more
// body reaches an Atomic through a Ref.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/concurrent/Spawn.h>

#include <cstdint>

#include "shard_body_rig.h"

namespace bodies = shard_body_rig;

int main() {
    constexpr ::fixy::TestRunnerCtx test{stored_borrow_rig::eff::testing::test()};
    auto const make_parts = []() noexcept {
        return ::fixy::spawn::waiting_parts(::fixy::concurrent::RangeCount{std::uint32_t{bodies::kShards}});
    };
    constexpr ::fixy::concurrent::WorkBudget budget{.read_bytes = 64};
    bodies::check_each_body<bodies::Loop::Counted>(make_parts, budget);
    bodies::check_each_body<bodies::Loop::Fixed>(make_parts, budget);
    bodies::Count named{0};
    bodies::CountsInItself const counts_in_itself{::foundation::core::erase_brand(::foundation::core::to(named))};
    bodies::check_body<bodies::Loop::Counted>(make_parts, budget, counts_in_itself);
    bodies::check_body<bodies::Loop::Fixed>(make_parts, budget, counts_in_itself);
    bodies::check_a_body_that_keeps_a_ref(make_parts, budget);
    ::fixy::check::pass(test, "test_shard_bodies_on_waiting_parts: ALL PASSED\n");
    return 0;
}
