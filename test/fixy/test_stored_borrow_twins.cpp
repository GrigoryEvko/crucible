// The right twins of the fixtures of stored_borrow_rig.h and of marked_link_rig.h:
// bodies that hold a borrow and keep none of their own frame (rule 11 of
// foundation/Closure.h).
//
//   A grain reads a cell of its caller through a reference to const.
//   A named body with a View runs on a host, because its call is const.
//   Each shard calls a copy of its own of a mutable lambda, so it reads nothing that
//   a shard before it left there.
//   The one shard of a loop can have a body that does not copy.
//   The door of the post makes the link of an object, and a reader goes through it.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/concurrent/PoolHost.h>
#include <fixy/concurrent/Spawn.h>

#include <cstddef>

#include "marked_link_rig.h"
#include "stored_borrow_rig.h"

namespace {

namespace links = marked_link_rig;
namespace rig = stored_borrow_rig;
namespace cc = ::fixy::concurrent;
namespace spawn = ::fixy::spawn;
using Count = rig::core::Atomic<int>;
using Host = cc::PoolHost<2, 1>;

constexpr ::fixy::TestRunnerCtx kTestRunner{rig::eff::testing::test()};
constexpr std::size_t kShards = 8;
// The rule runs independent parts of the small budget on the calling thread.  So
// one thread runs each shard, and a shard would read what a shard before it left
// in a body that the two share.
constexpr cc::WorkBudget kSmallBudget{.read_bytes = 64};

[[nodiscard]] ::fixy::Box<Host> mint_host() noexcept {
    return cc::mint_pool_host<2, 1>(rig::PoolCtx{rig::eff::testing::bg()}, ::fixy::thread::ThreadOptions{},
                                    rig::plan_of_two())
        .expect("the test starts each seat of the host");
}

void test_each_grain_reads_a_cell_of_its_caller() {
    rig::Number const number{};
    int const kept = rig::read_after_pool([&number](rig::Worker& caller, rig::Cell& cell) noexcept {
        cell.store_release(rig::core::some(rig::core::to(number)));
        rig::Cell const& reads = cell;
        cc::TaskScope const scope{};
        auto const grain = [&reads](rig::Worker&, rig::core::GrainId) noexcept { return rig::read_number(reads); };
        ::fixy::HeapArray<int> const read = caller
                                                .map_grains(rig::eff::testing::test().alloc, scope,
                                                            rig::core::GrainPlan<1>{::fixy::ElementCount{4}}, grain)
                                                .expect("a loop with no cancel ends");
        CRUCIBLE_FATAL_INVARIANT(read.size() == 4);
        for (int const value : read)
            CRUCIBLE_FATAL_INVARIANT(value == 7);
    });
    CRUCIBLE_FATAL_INVARIANT(kept == 7);
    ::fixy::check::pass(kTestRunner, "  each grain reads a cell of its caller through a reference to const\n");
}

struct SumsItsView {
    ::fixy::View<int const> numbers;
    [[nodiscard]] int operator()(auto& /*caller*/) const noexcept {
        int sum = 0;
        for (int const number : numbers)
            sum += number;
        return sum;
    }
};

void test_a_named_body_with_a_view_runs_on_a_host() {
    ::fixy::FixedArray<int, 4> const numbers{1, 2, 3, 4};
    ::fixy::Box<Host> const host = mint_host();
    rig::PoolCtx const ctx{rig::eff::testing::bg()};
    SumsItsView body{numbers.view()};
    CRUCIBLE_FATAL_INVARIANT(host->run(ctx, body) == 10 && host->run(ctx, body) == 10);
    ::fixy::check::pass(kTestRunner, "  a named body with a View runs two times on one host\n");
}

// Each call writes one more than the calls that its object saw into each element of
// its shard.  The items start at one, so each element holds two after the loop when
// each shard has a call and an object of its own.
void test_each_shard_calls_a_copy_of_its_own() {
    ::fixy::Box<Host> const host = mint_host();
    rig::PoolCtx const ctx{rig::eff::testing::bg()};
    auto const count_calls = [calls = 0](auto shard, auto) mutable noexcept {
        ++calls;
        for (float& element : shard)
            element = 1.0F + static_cast<float>(calls);
    };
    auto const fixed =
        ::fixy::with_region<rig::Written>(rig::make_items(), [&ctx, &host, count_calls](auto region) noexcept {
            return spawn::mint_parallel_for<kShards>(ctx, spawn::independent_parts(*host), kSmallBudget,
                                                     std::move(region), spawn::reads(), count_calls);
        });
    auto const counted =
        ::fixy::with_region<rig::Written>(rig::make_items(), [&ctx, &host, count_calls](auto region) noexcept {
            return spawn::mint_parallel_for_n(ctx, spawn::independent_parts(*host), kSmallBudget, std::move(region),
                                              spawn::ShardCount{kShards}, spawn::reads(), count_calls);
        });
    CRUCIBLE_FATAL_INVARIANT(fixed.size() == counted.size());
    for (float const element : fixed)
        CRUCIBLE_FATAL_INVARIANT(!(element < 2.0F) && !(element > 2.0F));
    for (float const element : counted)
        CRUCIBLE_FATAL_INVARIANT(!(element < 2.0F) && !(element > 2.0F));
    ::fixy::check::pass(kTestRunner, "  each shard calls a copy of the body of its own\n");
}

struct MovesOnly {
    float value = 0.0F;

    explicit MovesOnly(float written) noexcept : value{written} {}
    MovesOnly(MovesOnly&&) noexcept = default;
    MovesOnly& operator=(MovesOnly&&) noexcept = default;
    MovesOnly(MovesOnly const&) = delete("the test asks for a body that does not copy");
    MovesOnly& operator=(MovesOnly const&) = delete("the test asks for a body that does not copy");
    ~MovesOnly() = default;

    void operator()(auto shard, auto /*place*/) noexcept {
        for (float& element : shard)
            element = value;
    }
};

void test_one_shard_calls_a_body_that_does_not_copy() {
    ::fixy::Box<Host> const host = mint_host();
    rig::PoolCtx const ctx{rig::eff::testing::bg()};
    auto const back = ::fixy::with_region<rig::Written>(rig::make_items(), [&ctx, &host](auto region) noexcept {
        return spawn::mint_parallel_for<1>(ctx, spawn::independent_parts(*host), kSmallBudget, std::move(region),
                                           spawn::reads(), MovesOnly{3.0F});
    });
    for (float const element : back)
        CRUCIBLE_FATAL_INVARIANT(!(element < 3.0F) && !(element > 3.0F));
    ::fixy::check::pass(kTestRunner, "  the one shard of a loop calls a body that does not copy\n");
}

void test_a_posted_link_names_its_object() {
    rig::SharedNumber const number{};
    rig::core::Atomic<links::Link> slot{links::Link{}};
    int read = 0;
    auto const read_the_slot = [&slot, &read] noexcept {
        read = links::number_of(slot.load_acquire());
        slot.store_release(links::Link{});
    };
    CRUCIBLE_FATAL_INVARIANT(rig::core::post_and_wait(slot, links::Link{}, number, read_the_slot).is_ok());
    CRUCIBLE_FATAL_INVARIANT(read == 7 && links::number_of(slot.load_acquire()) == 0);
    ::fixy::check::pass(kTestRunner, "  the door of the post makes the link of an object\n");
}

}  // namespace

int main() {
    ::fixy::check::pass(kTestRunner, "test_stored_borrow_twins:\n");
    test_each_grain_reads_a_cell_of_its_caller();
    test_a_named_body_with_a_view_runs_on_a_host();
    test_each_shard_calls_a_copy_of_its_own();
    test_one_shard_calls_a_body_that_does_not_copy();
    test_a_posted_link_names_its_object();
    ::fixy::check::pass(kTestRunner, "test_stored_borrow_twins: ALL PASSED\n");
    return 0;
}
