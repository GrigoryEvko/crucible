// The ids in batches of foundation/IdBatch.h, and the static cell of
// foundation/SlotCell.h that holds their ranges.
//
//   - A thread with no slot mints identities and stays with no slot.
//   - Two threads mint more identities than one batch holds, and each identity
//     is equal to itself alone.
//   - 64 threads take 10000 ids each from one domain, in two rounds, and the
//     threads of the second round reuse the slots of the first.  Each id is
//     taken one time, and no id is past the bound of the batches.
//   - The ids of one thread that alone takes from a domain follow each other
//     from kFirstDomainId on, across the batches.
//   - A range is one word, so a fork leaves no half of it.
//   - A slot that ends its batch goes on past the batch of a different slot.
//   - A thread that reuses the slot of an ended thread takes the next id of
//     the range of that slot.
//   - A static cell gives each thread a cell of its own, which starts at
//     zero, and a thread that reuses a slot reads the value of the last owner.

#include <foundation/IdBatch.h>

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/ThreadSlot.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Identity.h>
#include <foundation/core/List.h>
#include <foundation/effects/Effect.h>

#include <cstdint>
#include <utility>

namespace {

namespace core = ::foundation::core;

using ::fixy::TestRunnerCtx;
using ::fixy::check::pass;

// A refill of one thread writes the counter, and the takes of the others must not wait for its line.
static_assert(alignof(::foundation::IdDomain) == 64 && sizeof(::foundation::IdDomain) == 128,
              "the counter of a domain and the offset of its cell have a cache line each");

// A fork can stop a thread between two stores.  A range of one word has no state between two stores.
static_assert(sizeof(::foundation::IdRange) == sizeof(std::uint64_t),
              "a take writes the range of its slot in one store");

// The domains of the cases.  Each case takes from its own domain, so it knows
// each id that its domain gave.
constinit ::foundation::IdDomain const race_ids{};
constinit ::foundation::IdDomain const order_ids{};
constinit ::foundation::IdDomain const step_ids{};
constinit ::foundation::IdDomain const reuse_ids{};

// The static cell of its case, which takes its run at the first use.
constinit ::foundation::StaticSlotCell<std::uint64_t> const counted{};

// The threads of a round, the rounds, and the ids of each thread in a round.
inline constexpr std::uint32_t kThreads = 64;
inline constexpr std::uint32_t kRounds = 2;
inline constexpr std::uint64_t kIdsPerThread = 10000;

// A round of a thread takes at most kIdsPerThread / kIdBatchIds + 1 batches,
// so each id of the race is below this bound.
inline constexpr std::uint64_t kIdBound =
    ::foundation::kFirstDomainId
    + std::uint64_t{kThreads} * kRounds * (kIdsPerThread / ::foundation::kIdBatchIds + 1) * ::foundation::kIdBatchIds;

// The words of the bit of each id below the bound: 160 KiB.
inline constexpr std::size_t kSeenWords = kIdBound / 64 + 1;

// The bound of the index of a count of the threads of one call.
inline constexpr std::size_t kMostThreads = kThreads + 1;

// Runs body with the index of each of count threads beside the calling
// thread, and joins them.  Each thread takes a stack of 256 KiB.
template <class Body>
void on_threads(std::uint32_t count, Body body) {
    ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
    ::fixy::thread::ThreadOptions options{};
    options.stack_bytes = std::size_t{256} * 1024;
    ::fixy::thread::run_beside_each(
        bg, options,
        core::Index<kMostThreads>::check(count).expect("the count of the threads is below the bound of the test"),
        std::move(body), [] noexcept {})
        .expect("the host starts the threads of the test");
}

// Runs body on one thread, which the call joins, and gives its result.
template <class Body>
auto on_other_thread(Body body) {
    ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
    auto [result] = ::fixy::thread::run_joined(bg, ::fixy::thread::ThreadOptions{}, std::move(body))
                        .expect("the host starts the thread of the test");
    return result;
}

// The first case of the program, because no thread has a slot before it.
void thread_with_no_slot_claims_none(TestRunnerCtx const& test) {
    CRUCIBLE_TEST_ASSERT(test, ::foundation::live_thread_slots() == 0);
    core::Identity const first = core::mint_identity();
    CRUCIBLE_TEST_ASSERT(test, !(first == core::mint_identity()));
    CRUCIBLE_TEST_ASSERT(test, ::foundation::live_thread_slots() == 0);
    pass(test, "  thread_with_no_slot_claims_none: PASSED\n");
}

// The count of the identities of a thread, which take more than one batch.
inline constexpr std::size_t kIdentities = ::foundation::kIdBatchIds + 100;

// The second thread starts with an empty range, so it takes no identity of the first one.
void identities_of_two_threads_differ(TestRunnerCtx const& test) {
    using Identities = core::FixedList<core::Identity, kIdentities>;
    auto const mint_past_a_batch = [] noexcept {
        Identities minted{};
        while (minted.size() < kIdentities)
            static_cast<void>(minted.append(core::mint_identity()).expect("the list has room for each identity"));
        return minted;
    };
    Identities const first = on_other_thread(mint_past_a_batch);
    Identities const second = on_other_thread(mint_past_a_batch);
    std::size_t equal_pairs = 0;
    for (core::Identity const& left : first) {
        for (core::Identity const& right : first)
            if (left == right) ++equal_pairs;
        for (core::Identity const& right : second)
            if (left == right) ++equal_pairs;
    }
    // Each identity is equal to itself alone.
    CRUCIBLE_TEST_ASSERT(test, equal_pairs == kIdentities);
    pass(test, "  identities_of_two_threads_differ: PASSED\n");
}

void each_id_is_taken_one_time(TestRunnerCtx const& test) {
    ::fixy::FixedArray<::fixy::Atomic<std::uint64_t>, kSeenWords> seen{};
    ::fixy::Atomic<std::uint64_t> repeated{0};
    ::fixy::Atomic<std::uint64_t> outside{0};
    for (std::uint32_t round = 0; round < kRounds; ++round) {
        on_threads(kThreads, [&seen, &repeated, &outside](::fixy::thread::BesideIndex /*index*/) noexcept {
            for (std::uint64_t taken = 0; taken < kIdsPerThread; ++taken) {
                std::uint64_t const id = race_ids.take();
                if (id >= kIdBound) {
                    static_cast<void>(outside.fetch_add_acq_rel(1));
                    continue;
                }
                std::uint64_t const bit = std::uint64_t{1} << (id % 64);
                seen.with_element(core::Index<kSeenWords>::check(id / 64).expect("an id below the bound has a word"),
                                  [bit, &repeated](::fixy::Atomic<std::uint64_t>& word) noexcept {
                                      if ((word.fetch_or_acq_rel(bit) & bit) != 0)
                                          static_cast<void>(repeated.fetch_add_acq_rel(1));
                                  });
            }
        });
    }
    std::uint64_t marked = 0;
    for (::fixy::Atomic<std::uint64_t> const& word : seen) {
        marked += ::fixy::narrow<std::uint64_t>(::fixy::popcount(word.load_acquire()))
                      .expect("a count of the bits of a word is not negative");
    }
    CRUCIBLE_TEST_ASSERT(test, repeated.load_acquire() == 0);
    CRUCIBLE_TEST_ASSERT(test, outside.load_acquire() == 0);
    CRUCIBLE_TEST_ASSERT(test, marked == std::uint64_t{kThreads} * kRounds * kIdsPerThread);
    pass(test, "  each_id_is_taken_one_time: PASSED for {} threads in {} rounds\n", kThreads, kRounds);
}

void the_ids_of_one_thread_follow_each_other(TestRunnerCtx const& test) {
    bool is_contiguous = true;
    for (std::uint64_t taken = 0; taken < 3 * ::foundation::kIdBatchIds + 1; ++taken)
        is_contiguous = is_contiguous && order_ids.take() == ::foundation::kFirstDomainId + taken;
    CRUCIBLE_TEST_ASSERT(test, is_contiguous);
    pass(test, "  the_ids_of_one_thread_follow_each_other: PASSED\n");
}

// A slot takes the last id of its batch, and the batch after it belongs to a different slot.
void a_slot_steps_over_the_batch_of_another_slot(TestRunnerCtx const& test) {
    std::uint64_t const first = step_ids.take();
    std::uint64_t const of_other = on_other_thread([] noexcept { return step_ids.take(); });
    CRUCIBLE_TEST_ASSERT(test, first == ::foundation::kFirstDomainId);
    CRUCIBLE_TEST_ASSERT(test, of_other == first + ::foundation::kIdBatchIds);
    std::uint64_t last = first;
    for (std::uint64_t taken = 1; taken < ::foundation::kIdBatchIds; ++taken)
        last = step_ids.take();
    CRUCIBLE_TEST_ASSERT(test, last == of_other - 1);
    CRUCIBLE_TEST_ASSERT(test, step_ids.take() == of_other + ::foundation::kIdBatchIds);
    pass(test, "  a_slot_steps_over_the_batch_of_another_slot: PASSED\n");
}

// The slot of a thread and the id that it took.
struct SlotAndId {
    std::uint32_t slot = 0;
    std::uint32_t pad = 0;
    std::uint64_t id = 0;
};

void a_reused_slot_takes_the_rest_of_its_range(TestRunnerCtx const& test) {
    SlotAndId const first = on_other_thread([] noexcept {
        std::uint64_t const id = reuse_ids.take();
        return SlotAndId{.slot = ::foundation::current_thread_slot().raw(), .pad = 0, .id = id};
    });
    SlotAndId const second = on_other_thread([] noexcept {
        std::uint64_t const id = reuse_ids.take();
        return SlotAndId{.slot = ::foundation::current_thread_slot().raw(), .pad = 0, .id = id};
    });
    CRUCIBLE_TEST_ASSERT(test, first.slot == second.slot);
    CRUCIBLE_TEST_ASSERT(test, second.id == first.id + 1);
    pass(test, "  a_reused_slot_takes_the_rest_of_its_range: PASSED\n");
}

void a_static_cell_is_a_cell_of_each_thread(TestRunnerCtx const& test) {
    counted.own() = 7;
    // The thread of each call writes its own cell and gives the value that
    // the cell held before.
    auto const swap_in_nine = [] noexcept {
        std::uint64_t& cell = counted.own();
        std::uint64_t const before = cell;
        cell = 9;
        return before;
    };
    std::uint64_t const first = on_other_thread(swap_in_nine);
    std::uint64_t const second = on_other_thread(swap_in_nine);
    CRUCIBLE_TEST_ASSERT(test, first == 0);
    CRUCIBLE_TEST_ASSERT(test, second == 9);
    CRUCIBLE_TEST_ASSERT(test, counted.own() == 7);
    pass(test, "  a_static_cell_is_a_cell_of_each_thread: PASSED\n");
}

}  // namespace

int main() {
    TestRunnerCtx const test{::foundation::effects::testing::test()};
    thread_with_no_slot_claims_none(test);
    identities_of_two_threads_differ(test);
    each_id_is_taken_one_time(test);
    the_ids_of_one_thread_follow_each_other(test);
    a_slot_steps_over_the_batch_of_another_slot(test);
    a_reused_slot_takes_the_rest_of_its_range(test);
    a_static_cell_is_a_cell_of_each_thread(test);
    pass(test, "test_id_batch: PASSED\n");
    return 0;
}
