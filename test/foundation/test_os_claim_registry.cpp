// The claim registry of foundation/os/ClaimRegistry.h.
//
//   - One thread claims keys in order, finds each published key, and gets
//     the refusals of a collision and of a full registry.
//   - Four threads race index_of on the same eight keys in four orders, and
//     each answer is the slot that find gives after the race.
//   - A waiter that meets a claim in the middle parks on its word, and the
//     publish of the claimer wakes it with the slot of the key.
//   - A fork while a claim is in the middle copies the claiming word into the
//     child, with the mark of a waiter that sleeps in the parent.  The child takes
//     the slot over and ends with exit code 0, so no child waits for a claimer
//     that is not in its process.  The waiter of the parent then gets its slot.

#include <foundation/os/ClaimRegistry.h>

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/Process.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/Platform.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Index.h>
#include <foundation/effects/Ctx.h>
#include <foundation/effects/Effect.h>

#include <cstdint>
#include <utility>

namespace {

namespace core = ::foundation::core;
namespace eff = ::foundation::effects;
namespace os = ::foundation::os;

using ::fixy::TestRunnerCtx;
using ::fixy::check::pass;

using SmallRegistry = os::ClaimRegistry<4>;
using RaceRegistry = os::ClaimRegistry<8>;

// The key of number n: a type id and a second word that differ for each n.
[[nodiscard]] constexpr os::RegistryIds key_of(std::uint64_t number) noexcept {
    return os::RegistryIds{.type_id = 1000 + number, .name_hash = 2000 + number};
}

// The raw slot of a result of index_of, or the count of the registry for a
// refusal.
template <std::size_t Count>
[[nodiscard]] std::size_t raw_of(typename os::ClaimRegistry<Count>::IndexResult&& result) noexcept {
    return std::move(result).match([](core::Index<Count> slot) noexcept { return slot.raw(); },
                                   [](os::RegistryRefusal) noexcept { return Count; });
}

// True when index_of gave the refusal expected.
template <std::size_t Count>
[[nodiscard]] bool is_refused_with(typename os::ClaimRegistry<Count>::IndexResult&& result,
                                   os::RegistryRefusal expected) noexcept {
    return std::move(result).match([](core::Index<Count>) noexcept { return false; },
                                   [expected](os::RegistryRefusal refusal) noexcept { return refusal == expected; });
}

// The slot 0 of a small registry.
inline constexpr core::Index<4> kFirstSlot{core::index<0>()};

// The raw slot that find gives, or the count of the registry for none.
template <std::size_t Count>
[[nodiscard]] std::size_t found_raw(os::ClaimRegistry<Count> const& registry, os::RegistryIds key) noexcept {
    return registry.find(key).match([](core::Index<Count> slot) noexcept { return slot.raw(); },
                                    []() noexcept { return Count; });
}

void one_thread_claims_and_finds(TestRunnerCtx const& test) {
    SmallRegistry registry{};
    CRUCIBLE_TEST_ASSERT(test, found_raw(registry, key_of(1)) == 4);
    CRUCIBLE_TEST_ASSERT(test, raw_of<4>(registry.index_of(key_of(1))) == 0);
    CRUCIBLE_TEST_ASSERT(test, raw_of<4>(registry.index_of(key_of(2))) == 1);
    CRUCIBLE_TEST_ASSERT(test, raw_of<4>(registry.index_of(key_of(1))) == 0);
    CRUCIBLE_TEST_ASSERT(test, found_raw(registry, key_of(2)) == 1);
    CRUCIBLE_TEST_ASSERT(test, found_raw(registry, key_of(3)) == 4);
    os::RegistryIds const collision{.type_id = key_of(1).type_id, .name_hash = 7};
    CRUCIBLE_TEST_ASSERT(test, is_refused_with<4>(registry.index_of(collision), os::RegistryRefusal::key_collision));
    CRUCIBLE_TEST_ASSERT(test, found_raw(registry, collision) == 4);
    CRUCIBLE_TEST_ASSERT(test, raw_of<4>(registry.index_of(key_of(3))) == 2);
    CRUCIBLE_TEST_ASSERT(test, raw_of<4>(registry.index_of(key_of(4))) == 3);
    CRUCIBLE_TEST_ASSERT(test, is_refused_with<4>(registry.index_of(key_of(5)), os::RegistryRefusal::full));
    CRUCIBLE_TEST_ASSERT(test, raw_of<4>(registry.index_of(key_of(4))) == 3);
    pass(test, "  one_thread_claims_and_finds: PASSED\n");
}

// The registry and the count of the wrong answers of the race.
constinit RaceRegistry race_registry{};
constinit core::CacheLine<core::Tally> wrong_answers{};

// A racer that claims the eight keys from start, one step of stride each.
struct Racer {
    std::uint64_t start = 0;
    std::uint64_t stride = 1;

    void operator()() const noexcept {
        for (std::uint64_t step = 0; step < 8; ++step) {
            os::RegistryIds const key = key_of((start + step * stride) % 8);
            std::size_t const answer = raw_of<8>(race_registry.index_of(key));
            if (answer >= 8 || answer != found_raw(race_registry, key)) wrong_answers->add(1);
        }
    }
};

void racers_agree_on_each_slot(TestRunnerCtx const& test) {
    ::fixy::BgLoadCtx const bg{eff::testing::bg()};
    ::fixy::thread::run_joined_raw_probe(bg, test, "four racers share one registry on purpose",
                                         ::fixy::thread::ThreadOptions{}, Racer{0, 1}, Racer{7, 7}, Racer{3, 5},
                                         Racer{5, 3})
        .expect("the host starts the four racers");
    CRUCIBLE_TEST_ASSERT(test, wrong_answers->read() == 0);
    core::Tally same_slot_pairs{};
    for (std::uint64_t first = 0; first < 8; ++first) {
        for (std::uint64_t second = first + 1; second < 8; ++second) {
            if (found_raw(race_registry, key_of(first)) == found_raw(race_registry, key_of(second))) {
                same_slot_pairs.add(1);
            }
        }
    }
    CRUCIBLE_TEST_ASSERT(test, same_slot_pairs.read() == 0);
    pass(test, "  racers_agree_on_each_slot: PASSED\n");
}

// The registry of the wait, the step of the claimer, and the answers.
constinit SmallRegistry wait_registry{};
constinit core::Atomic<std::uint32_t> wait_claimed{0};
constinit core::Atomic<std::uint64_t> claimer_answer{4};
constinit core::Atomic<std::uint64_t> waiter_answer{4};

// The PAUSE turns of the claimer after the waiter sets its bit, about 35 ms.
// The waiter sets the bit just before its futex wait, so the margin lets it
// enter the wait, and a publish with no wake then leaves it asleep until the
// timeout of the test.  The margin changes no answer of a correct registry.
inline constexpr std::uint32_t kSleepMarginTurns = std::uint32_t{1} << 20U;

// The claimer: it claims slot 0 and holds the claim until the waiter parks.
struct HoldingClaimer {
    void operator()() const noexcept {
        TestRunnerCtx const test{eff::testing::test()};
        core::Nondet const nondet = eff::extract_bare_from_ctx<eff::Effect::Nondet>(test);
        auto hold = [nondet]() noexcept {
            wait_claimed.store_release(1);
            while (!wait_registry.has_waiters(kFirstSlot, nondet)) {
                CRUCIBLE_SPIN_PAUSE;
            }
            for (std::uint32_t turn = 0; turn < kSleepMarginTurns; ++turn) {
                CRUCIBLE_SPIN_PAUSE;
            }
        };
        claimer_answer.store_release(raw_of<4>(wait_registry.claim_holding(key_of(1), hold)));
    }
};

// The waiter: once the claim is in the middle, it asks for the same key.
struct ParkingWaiter {
    void operator()() const noexcept {
        while (wait_claimed.load_acquire() == 0) {
            CRUCIBLE_SPIN_PAUSE;
        }
        waiter_answer.store_release(raw_of<4>(wait_registry.index_of(key_of(1))));
    }
};

void publish_wakes_a_parked_waiter(TestRunnerCtx const& test) {
    ::fixy::BgLoadCtx const bg{eff::testing::bg()};
    ::fixy::thread::run_joined_raw_probe(bg, test, "a claimer and a waiter share one registry on purpose",
                                         ::fixy::thread::ThreadOptions{}, HoldingClaimer{}, ParkingWaiter{})
        .expect("the host starts the claimer and the waiter");
    CRUCIBLE_TEST_ASSERT(test, claimer_answer.load_acquire() == 0 && waiter_answer.load_acquire() == 0);
    CRUCIBLE_TEST_ASSERT(test,
                         !wait_registry.has_waiters(kFirstSlot, eff::extract_bare_from_ctx<eff::Effect::Nondet>(test)));
    pass(test, "  publish_wakes_a_parked_waiter: PASSED\n");
}

// The registry of the fork, and the steps of its claimer.
constinit SmallRegistry fork_registry{};
constinit core::Atomic<std::uint32_t> fork_claimed{0};
constinit core::Atomic<std::uint32_t> fork_released{0};

// The claimer: it claims slot 0 for key 1 and holds the claim until the
// parent forked and waited for its child.
struct ForkHeldClaimer {
    void operator()() const noexcept {
        auto hold = []() noexcept {
            fork_claimed.store_release(1);
            while (fork_released.load_acquire() == 0) {
                CRUCIBLE_SPIN_PAUSE;
            }
        };
        std::size_t const answer = raw_of<4>(fork_registry.claim_holding(key_of(1), hold));
        CRUCIBLE_FATAL_INVARIANT(answer == 0);
    }
};

// The child: the claim of the parent in slot 0 has another mark, so its claim
// of key 2 takes slot 0 over.  A child that waited for the claimer of the
// parent would reach the limit of the wait.
void take_the_claim_over_in_the_child() noexcept {
    TestRunnerCtx const child{eff::testing::test()};
    CRUCIBLE_TEST_ASSERT(child, raw_of<4>(fork_registry.index_of(key_of(2))) == 0);
    CRUCIBLE_TEST_ASSERT(child, found_raw(fork_registry, key_of(2)) == 0);
}

// A waiter of the parent: it marks the claim in slot 0 and sleeps until the claimer
// publishes.  The child gets a copy of the mark, and no thread of the child sleeps there.
struct ForkHeldWaiter {
    void operator()() const noexcept {
        while (fork_claimed.load_acquire() == 0) {
            CRUCIBLE_SPIN_PAUSE;
        }
        CRUCIBLE_TEST_ASSERT(TestRunnerCtx{eff::testing::test()}, raw_of<4>(fork_registry.index_of(key_of(1))) == 0);
    }
};

// The parent: once a waiter marked the claim in the middle, it forks a child, waits for
// its end, and then lets the claimer publish.
struct ForkingParent {
    void operator()() const noexcept {
        TestRunnerCtx const test{eff::testing::test()};
        while (!fork_registry.has_waiters(core::index<0>(), eff::extract_bare_from_ctx<eff::Effect::Nondet>(test))) {
            CRUCIBLE_SPIN_PAUSE;
        }
        constexpr ::fixy::process::WaitLimit kChildLimit{30000};
        ::fixy::process::ChildReport const report =
            ::fixy::process::wait_within(
                ::fixy::process::spawn_child(test, take_the_claim_over_in_the_child).expect("the test starts a child"),
                kChildLimit)
                .expect("the test waits for its child");
        fork_released.store_release(1);
        CRUCIBLE_TEST_ASSERT(test, !report.is_ended_at_limit() && report.is_exit_with(0));
    }
};

void child_of_a_fork_takes_a_claim_over(TestRunnerCtx const& test) {
    ::fixy::BgLoadCtx const bg{eff::testing::bg()};
    ::fixy::thread::run_joined_raw_probe(bg, test, "a claimer, a waiter and a parent share one registry on purpose",
                                         ::fixy::thread::ThreadOptions{}, ForkHeldClaimer{}, ForkHeldWaiter{},
                                         ForkingParent{})
        .expect("the host starts the claimer, the waiter and the parent");
    CRUCIBLE_TEST_ASSERT(test, found_raw(fork_registry, key_of(1)) == 0);
    CRUCIBLE_TEST_ASSERT(test, found_raw(fork_registry, key_of(2)) == 4);
    pass(test, "  child_of_a_fork_takes_a_claim_over: PASSED\n");
}

}  // namespace

int main() {
    TestRunnerCtx const test{eff::testing::test()};
    one_thread_claims_and_finds(test);
    racers_agree_on_each_slot(test);
    publish_wakes_a_parked_waiter(test);
    child_of_a_fork_takes_a_claim_over(test);
    pass(test, "test_os_claim_registry: PASSED\n");
    return 0;
}
