// The concurrent tests need no reference implementation to compare
// against, because each item is its own witness.  Items are the numbers
// zero up to the count, each receiver marks the one it got, and after
// every thread has stopped two properties settle the question: every
// mark is set, and no mark was set twice.  A lost item means the queue
// dropped work; a repeated item means two threads were handed the same
// work.  Either one is an ordering defect and neither can hide.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/concurrent/ChaseLevDeque.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/Linear.h>
#include <foundation/Transfer.h>
#include <foundation/effects/Effect.h>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <thread>
#include <type_traits>
#include <vector>

namespace {

// The context of the test, which each check of the Check family takes.
constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

// The value of a take that gives no item.  Each test pushes only smaller
// values.
constexpr std::uint64_t kNoItem = ~std::uint64_t{0};

// The item of a take, or kNoItem.
template <class T>
[[nodiscard]] std::uint64_t item_or_none(::fixy::Option<T> taken) noexcept {
    return std::move(taken).match([](T item) noexcept { return std::uint64_t{item}; },
                                  []() noexcept { return kNoItem; });
}

// The item of a steal, or kNoItem for StealEmpty and for StealRetry.
template <class T>
[[nodiscard]] std::uint64_t item_or_none(::fixy::concurrent::Steal<T> stolen) noexcept {
    return std::move(stolen).match([](T item) noexcept { return std::uint64_t{item}; },
                                   [](::fixy::concurrent::StealEmpty) noexcept { return kNoItem; },
                                   [](::fixy::concurrent::StealRetry) noexcept { return kNoItem; });
}

}  // namespace

using namespace fixy::concurrent;

using TestDeque = ChaseLevDeque<uint64_t, 256>;
using TestOwner = TestDeque::OwnerEnd;
using TestStealer = TestDeque::StealerEnd;

// The tag of a snapshot of the deque.  The test context holds Nondet.
static constexpr ::foundation::effects::cap::Nondet kSnapshot = ::foundation::effects::testing::test().nondet;

static_assert(!std::is_copy_constructible_v<TestDeque>, "ChaseLevDeque must not be copyable (Pinned contract)");
static_assert(!std::is_move_constructible_v<TestDeque>, "ChaseLevDeque must not be movable (interior atomics)");
static_assert(TestDeque::capacity() == 256);

// The ends of fixy/concurrent/ChaseLevDeque.h.  The OwnerEnd moves to another
// thread, and no two threads read one.  A StealerEnd copies, and two threads
// can use one at the same time.  The deque itself is Synchronized by its
// cells, so a Ref of it moves to a thief.
static_assert(!std::is_copy_constructible_v<TestOwner> && std::is_move_constructible_v<TestOwner>);
static_assert(::foundation::transfer::Sendable<TestOwner> && !::foundation::transfer::Shareable<TestOwner>);
static_assert(std::is_copy_constructible_v<TestStealer> && ::foundation::transfer::Synchronized<TestStealer>);
static_assert(::foundation::transfer::Sendable<TestStealer> && ::foundation::transfer::Synchronized<TestDeque>);

struct NotTriviallyCopyable {
    int x;
    NotTriviallyCopyable(const NotTriviallyCopyable& other) : x{other.x} {}
};
static_assert(!DequeValue<NotTriviallyCopyable>);

// A pointer fits a lock-free cell, but it moves an object to a thief with no
// transfer check, so a deque refuses it.
static_assert(!DequeValue<int*>);
static_assert(DequeValue<uint64_t>);

static void test_empty_deque() {
    ChaseLevDeque<uint64_t, 64> dq;
    auto ends = mint_chase_lev_ends(dq);
    CRUCIBLE_TEST_ASSERT(kTest, ends.owner.empty_approx(kSnapshot));
    CRUCIBLE_TEST_ASSERT(kTest, ends.stealer.size_approx(kSnapshot) == 0);
    CRUCIBLE_TEST_ASSERT(kTest, ends.owner.pop_bottom().is_none());
    CRUCIBLE_TEST_ASSERT(kTest, ends.stealer.steal_top().is<StealEmpty>());
    ::foundation::linear::drop(std::move(ends.owner));
    ::fixy::check::pass(kTest, "  test_empty_deque: PASSED\n");
}

static void test_single_thread_lifo() {
    ChaseLevDeque<uint64_t, 64> dq;
    auto ends = mint_chase_lev_ends(dq);

    for (uint64_t i = 0; i < 32; ++i) {
        CRUCIBLE_TEST_ASSERT(kTest, ends.owner.push_bottom(i).is_ok());
    }
    CRUCIBLE_TEST_ASSERT(kTest, ends.owner.size_approx(kSnapshot) == 32);

    // The owner's own end is last in, first out.
    for (uint64_t i = 0; i < 32; ++i) {
        const uint64_t expected = 31 - i;
        CRUCIBLE_TEST_ASSERT(kTest, item_or_none(ends.owner.pop_bottom()) == expected);
    }
    CRUCIBLE_TEST_ASSERT(kTest, ends.owner.empty_approx(kSnapshot));
    CRUCIBLE_TEST_ASSERT(kTest, ends.owner.pop_bottom().is_none());

    ::foundation::linear::drop(std::move(ends.owner));
    ::fixy::check::pass(kTest, "  test_single_thread_lifo: PASSED\n");
}

static void test_single_thread_steal_fifo() {
    ChaseLevDeque<uint64_t, 64> dq;
    auto ends = mint_chase_lev_ends(dq);

    for (uint64_t i = 0; i < 32; ++i) {
        CRUCIBLE_TEST_ASSERT(kTest, ends.owner.push_bottom(i).is_ok());
    }
    // The thief's end is the opposite one, so it drains oldest first.  A
    // copy of the StealerEnd steals from the same deque.
    ChaseLevDeque<uint64_t, 64>::StealerEnd const thief = ends.stealer;
    for (uint64_t i = 0; i < 32; ++i) {
        CRUCIBLE_TEST_ASSERT(kTest, item_or_none(thief.steal_top()) == i);
    }
    CRUCIBLE_TEST_ASSERT(kTest, ends.stealer.steal_top().is<StealEmpty>());

    ::foundation::linear::drop(std::move(ends.owner));
    ::fixy::check::pass(kTest, "  test_single_thread_steal_fifo: PASSED\n");
}

static void test_capacity_bound() {
    ChaseLevDeque<uint64_t, 8> dq;
    auto ends = mint_chase_lev_ends(dq);
    for (uint64_t i = 0; i < 8; ++i) {
        CRUCIBLE_TEST_ASSERT(kTest, ends.owner.push_bottom(i).is_ok());
    }
    // A push into the full deque gives its item back, so the caller runs the
    // task inline and loses none.
    std::uint64_t const given_back =
        ends.owner.push_bottom(99).match([](::fixy::Unit) noexcept { return kNoItem; },
                                         [](DequeFull<std::uint64_t> full) noexcept { return full.item; });
    CRUCIBLE_TEST_ASSERT(kTest, given_back == 99);
    CRUCIBLE_TEST_ASSERT(kTest, ends.owner.size_approx(kSnapshot) == 8);

    // Freeing one slot has to make room again, so the refusal above is
    // about occupancy and not a latched state.
    CRUCIBLE_TEST_ASSERT(kTest, item_or_none(ends.owner.pop_bottom()) == 7);
    CRUCIBLE_TEST_ASSERT(kTest, ends.owner.push_bottom(99).is_ok());
    CRUCIBLE_TEST_ASSERT(kTest, ends.owner.size_approx(kSnapshot) == 8);

    ::foundation::linear::drop(std::move(ends.owner));
    ::fixy::check::pass(kTest, "  test_capacity_bound: PASSED\n");
}

static void test_interleaved_single_thread() {
    ChaseLevDeque<uint64_t, 32> dq;
    auto ends = mint_chase_lev_ends(dq);

    CRUCIBLE_TEST_ASSERT(kTest, ends.owner.push_bottom(1).is_ok());
    CRUCIBLE_TEST_ASSERT(kTest, ends.owner.push_bottom(2).is_ok());
    CRUCIBLE_TEST_ASSERT(kTest, ends.owner.push_bottom(3).is_ok());

    // Stealing from the owning thread is unusual but permitted, and it
    // takes from the far end just as a thief would.
    CRUCIBLE_TEST_ASSERT(kTest, item_or_none(ends.stealer.steal_top()) == 1);
    CRUCIBLE_TEST_ASSERT(kTest, item_or_none(ends.owner.pop_bottom()) == 3);
    CRUCIBLE_TEST_ASSERT(kTest, item_or_none(ends.stealer.steal_top()) == 2);

    CRUCIBLE_TEST_ASSERT(kTest, ends.owner.empty_approx(kSnapshot));

    ::foundation::linear::drop(std::move(ends.owner));
    ::fixy::check::pass(kTest, "  test_interleaved_single_thread: PASSED\n");
}

// The mint takes the claim of the owner, so a second mint while the first
// OwnerEnd lives ends the process.  A drop keeps the claim for the life of
// the deque, so a mint after a drop ends the process too.
static void mint_the_ends_two_times() {
    ChaseLevDeque<uint64_t, 8> dq;
    auto first = mint_chase_lev_ends(dq);
    auto second = mint_chase_lev_ends(dq);
    ::foundation::linear::drop(std::move(second.owner));
    ::foundation::linear::drop(std::move(first.owner));
}

static void mint_the_ends_after_a_drop() {
    ChaseLevDeque<uint64_t, 8> dq;
    auto first = mint_chase_lev_ends(dq);
    ::foundation::linear::drop(std::move(first.owner));
    auto second = mint_chase_lev_ends(dq);
    ::foundation::linear::drop(std::move(second.owner));
}

static void test_one_owner() {
    ::fixy::check::expect_dies(kTest, mint_the_ends_two_times,
                               ::fixy::TextView{"a second OwnerEnd of one work-stealing"});
    ::fixy::check::expect_dies(kTest, mint_the_ends_after_a_drop,
                               ::fixy::TextView{"a second OwnerEnd of one work-stealing"});
    ::fixy::check::pass(kTest, "  test_one_owner: PASSED\n");
}

// A mint after the release of the OwnerEnd takes the role again, and the new
// owner reads the bottom that the last one stored: the item that the first
// owner left is the next item of each end.
static void test_owner_after_a_release() {
    ChaseLevDeque<uint64_t, 8> dq;
    auto first = mint_chase_lev_ends(dq);
    CRUCIBLE_FATAL_INVARIANT(first.owner.push_bottom(7).is_ok());
    CRUCIBLE_FATAL_INVARIANT(first.owner.push_bottom(8).is_ok());
    std::move(first.owner).release();
    auto second = mint_chase_lev_ends(dq);
    CRUCIBLE_FATAL_INVARIANT(item_or_none(second.owner.pop_bottom()) == 8);
    CRUCIBLE_FATAL_INVARIANT(item_or_none(second.stealer.steal_top()) == 7);
    std::move(second.owner).release();
    auto third = mint_chase_lev_ends(dq);
    CRUCIBLE_FATAL_INVARIANT(item_or_none(third.owner.pop_bottom()) == kNoItem);
    ::foundation::linear::drop(std::move(third.owner));
    ::fixy::check::pass(kTest, "  test_owner_after_a_release: PASSED\n");
}

// The owner both produces and consumes here, so the contended element
// is the one at the boundary where its end meets the thieves' end.

static void test_stress_one_owner_n_thieves() {
    constexpr std::size_t N_ITEMS = 200000;
    constexpr int N_THIEVES = 4;
    constexpr std::size_t CAPACITY = 1024;

    ::fixy::report(::fixy::Sink::Out, "  test_stress_one_owner_n_thieves: {} items, {} thieves...\n", N_ITEMS,
                   N_THIEVES);

    ChaseLevDeque<uint64_t, CAPACITY> dq;
    auto ends = mint_chase_lev_ends(dq);
    std::atomic<bool> owner_done{false};
    std::atomic<uint64_t> duplicate_count{0};
    std::atomic<uint64_t> empty_steal_count{0};

    // One flag per item.  The exchange that sets a flag also reports
    // its previous state, so a second receiver of the same item is
    // detected at the moment it happens rather than after the fact.
    std::vector<std::atomic<bool>> markers(N_ITEMS);
    for (auto& m : markers)
        m.store(false, std::memory_order_relaxed);

    auto receive = [&](uint64_t item) {
        // A value outside the range was never pushed, so reading one
        // means an uninitialised cell was handed out.  It is counted
        // here rather than given a channel of its own.
        if (item >= N_ITEMS) {
            duplicate_count.fetch_add(1, std::memory_order_relaxed);
            return;
        }
        bool prev = markers[item].exchange(true, std::memory_order_relaxed);
        if (prev) {
            duplicate_count.fetch_add(1, std::memory_order_relaxed);
        }
    };
    // Gives the item of a take to receive, and false when the take gave none.
    auto receive_taken = [&receive](auto taken) {
        std::uint64_t const item = item_or_none(std::move(taken));
        if (item == kNoItem) return false;
        receive(item);
        return true;
    };

    // The OwnerEnd moves into the closure of the owner thread, which ends it.
    std::jthread owner([&, owner_end = std::move(ends.owner)](std::stop_token /*st*/) mutable {
        for (uint64_t i = 0; i < N_ITEMS; ++i) {
            // A full queue means the thieves are behind.  The push gives
            // the item back, and the owner runs it inline, as a pool does.
            if (owner_end.push_bottom(i).is_err()) {
                receive(i);
            }
            // These interleaved takes are what put the owner and a
            // thief on the same element, which is the race the whole
            // protocol exists to resolve.
            if ((i & 0x3F) == 0) {
                static_cast<void>(receive_taken(owner_end.pop_bottom()));
            }
        }
        while (receive_taken(owner_end.pop_bottom())) {}
        ::foundation::linear::drop(std::move(owner_end));
        owner_done.store(true, std::memory_order_release);
    });

    std::vector<std::jthread> thieves;
    for (int t = 0; t < N_THIEVES; ++t) {
        thieves.emplace_back([&, stealer = ends.stealer](std::stop_token /*st*/) {
            while (true) {
                if (receive_taken(stealer.steal_top())) continue;
                empty_steal_count.fetch_add(1, std::memory_order_relaxed);
                if (owner_done.load(std::memory_order_acquire) && stealer.empty_approx(kSnapshot)) {
                    // The emptiness query is approximate, so a
                    // thief only leaves after one more steal comes
                    // back with nothing.  Trusting the query alone
                    // would strand the last item.
                    if (!receive_taken(stealer.steal_top())) break;
                }
            }
        });
    }

    // Both of these join.  The marks are only read afterwards.
    owner = std::jthread{};
    thieves.clear();

    std::size_t missing = 0;
    for (std::size_t i = 0; i < N_ITEMS; ++i) {
        if (!markers[i].load(std::memory_order_relaxed)) {
            ++missing;
        }
    }
    const uint64_t dup = duplicate_count.load(std::memory_order_relaxed);
    const uint64_t empty_steals = empty_steal_count.load(std::memory_order_relaxed);

    ::fixy::report(::fixy::Sink::Out,
                   "    items: {}, missing: {}, duplicates: {}\n"
                   "    empty steal attempts: {} (informational)\n",
                   N_ITEMS, missing, static_cast<unsigned long long>(dup),
                   static_cast<unsigned long long>(empty_steals));

    CRUCIBLE_TEST_ASSERT(kTest, missing == 0 && "item lost — owner pushed but no receiver marked it");
    CRUCIBLE_TEST_ASSERT(kTest, dup == 0 && "item duplicated — owner-vs-thief race resolution is broken");

    ::fixy::check::pass(kTest, "  test_stress_one_owner_n_thieves: PASSED\n");
}

// A small queue with more thieves keeps the two ends close together, so
// steals collide often and the retry path runs instead of being skipped
// over as it mostly is in the test above.

static void test_stress_high_contention() {
    constexpr std::size_t N_ITEMS = 50000;
    constexpr int N_THIEVES = 8;
    constexpr std::size_t CAPACITY = 32;

    ::fixy::report(::fixy::Sink::Out, "  test_stress_high_contention: {} items, {} thieves, capacity {}...\n", N_ITEMS,
                   N_THIEVES, CAPACITY);

    ChaseLevDeque<uint32_t, CAPACITY> dq;
    auto ends = mint_chase_lev_ends(dq);
    std::atomic<bool> owner_done{false};
    std::atomic<uint64_t> duplicate_count{0};

    std::vector<std::atomic<bool>> markers(N_ITEMS);
    for (auto& m : markers)
        m.store(false, std::memory_order_relaxed);

    auto receive = [&](std::uint64_t item) {
        if (item >= N_ITEMS) {
            duplicate_count.fetch_add(1, std::memory_order_relaxed);
            return;
        }
        bool prev = markers[item].exchange(true, std::memory_order_relaxed);
        if (prev) {
            duplicate_count.fetch_add(1, std::memory_order_relaxed);
        }
    };
    // Gives the item of a take to receive, and false when the take gave none.
    auto receive_taken = [&receive](auto taken) {
        std::uint64_t const item = item_or_none(std::move(taken));
        if (item == kNoItem) return false;
        receive(item);
        return true;
    };

    std::jthread owner([&, owner_end = std::move(ends.owner)](std::stop_token /*st*/) mutable {
        for (uint32_t i = 0; i < N_ITEMS; ++i) {
            if (owner_end.push_bottom(i).is_err()) {
                receive(i);
            }
        }
        while (receive_taken(owner_end.pop_bottom())) {}
        ::foundation::linear::drop(std::move(owner_end));
        owner_done.store(true, std::memory_order_release);
    });

    std::vector<std::jthread> thieves;
    for (int t = 0; t < N_THIEVES; ++t) {
        thieves.emplace_back([&, stealer = ends.stealer](std::stop_token /*st*/) {
            while (true) {
                if (receive_taken(stealer.steal_top())) continue;
                if (owner_done.load(std::memory_order_acquire) && stealer.empty_approx(kSnapshot)) {
                    if (!receive_taken(stealer.steal_top())) break;
                }
            }
        });
    }

    owner = std::jthread{};
    thieves.clear();

    std::size_t missing = 0;
    for (std::size_t i = 0; i < N_ITEMS; ++i) {
        if (!markers[i].load(std::memory_order_relaxed)) ++missing;
    }
    const uint64_t dup = duplicate_count.load(std::memory_order_relaxed);

    ::fixy::report(::fixy::Sink::Out, "    items: {}, missing: {}, duplicates: {}\n", N_ITEMS, missing,
                   static_cast<unsigned long long>(dup));

    CRUCIBLE_TEST_ASSERT(kTest, missing == 0 && "item lost under high contention");
    CRUCIBLE_TEST_ASSERT(kTest, dup == 0 && "item duplicated under high contention");

    ::fixy::check::pass(kTest, "  test_stress_high_contention: PASSED\n");
}

// A steal of an empty deque gives StealEmpty, also while many thieves steal at
// the same time: only a lost CAS gives StealRetry, and a thief of an empty
// deque tries no CAS.
static void test_retry_never_from_empty() {
    constexpr std::size_t kThieves = 8;
    constexpr std::uint64_t kSteals = 20000;
    ChaseLevDeque<uint64_t, 64> dq;
    auto ends = mint_chase_lev_ends(dq);
    ChaseLevDeque<uint64_t, 64>::StealerEnd const stealer = ends.stealer;
    ::fixy::Atomic<std::uint64_t> retries{0};
    ::fixy::Atomic<std::uint64_t> empties{0};
    auto const steal = [stealer, &retries, &empties](::fixy::thread::BesideIndex /*index*/) noexcept {
        for (std::uint64_t attempt = 0; attempt < kSteals; ++attempt) {
            Steal<uint64_t> const stolen = stealer.steal_top();
            if (stolen.is<StealRetry>()) static_cast<void>(retries.fetch_add_acq_rel(1));
            if (stolen.is<StealEmpty>()) static_cast<void>(empties.fetch_add_acq_rel(1));
        }
    };
    auto const thieves = ::fixy::thread::BesideCount<kThieves>::check(kThieves).expect("eight is at most eight");
    ::fixy::thread::run_beside_each(::fixy::BgLoadCtx{::foundation::effects::testing::bg()},
                                    ::fixy::thread::ThreadOptions{}, thieves, steal, []() noexcept {})
        .expect("the test starts eight thieves");
    CRUCIBLE_TEST_ASSERT(kTest, retries.load_acquire() == 0);
    CRUCIBLE_TEST_ASSERT(kTest, empties.load_acquire() == kSteals * kThieves);
    ::foundation::linear::drop(std::move(ends.owner));
    ::fixy::check::pass(kTest, "  test_retry_never_from_empty: PASSED\n");
}

// The race of the steals with pop_bottom over the last items.  Each round of
// the owner pushes a few items, from one to kRaceRoundMost, and then pops
// until its deque is empty, while each thief takes bursts of the victim.  A
// thief of the deque takes a burst with one steal_top for each item, and it
// stops a burst at its first miss.  Philox chooses the count of each round
// and the size of each burst from the seed of the run, so each seed gives a
// different mix of the race.  The marks of the items then name each item that
// came out two times and each item that never came out.
constexpr std::uint32_t kRaceItems = 20000;
constexpr std::size_t kRaceThieves = 3;
constexpr std::uint32_t kRaceRoundMost = 6;
constexpr std::uint32_t kRaceBurstMost = 8;
constexpr std::uint64_t kRaceSeeds = 16;
using RaceDeque = ChaseLevDeque<std::uint32_t, 64>;
using RaceItem = ::fixy::Index<kRaceItems>;

// The counts of one run of the race.
struct RaceOutcome {
    std::size_t missing = 0;
    std::uint64_t duplicates = 0;
};

// The marks of one run of the race, which the owner and each thief write
// through atomics: a mark for each item, the count of duplicates, and the end
// of the owner.
struct RaceMarks {
    ::fixy::FixedArray<::fixy::Atomic<bool>, kRaceItems> is_taken{};
    ::fixy::Atomic<std::uint64_t> duplicates{0};
    ::fixy::Atomic<bool> is_owner_done{false};

    // Marks an item that a thread took, and counts a duplicate when the item
    // came out before or is no item of the run.
    void receive(std::uint64_t item) noexcept {
        bool const is_duplicate = RaceItem::check(item).match(
            [this](RaceItem at) noexcept {
                return is_taken.with_element(
                    at, [](::fixy::Atomic<bool>& mark) noexcept { return mark.exchange_acq_rel(true); });
            },
            []() noexcept { return true; });
        if (is_duplicate) static_cast<void>(duplicates.fetch_add_acq_rel(1));
    }

    // The counts of the run, after each thread of the run ended.
    [[nodiscard]] RaceOutcome outcome() const noexcept {
        RaceOutcome counted{};
        for (RaceItem const at : ::foundation::core::IndexRange<kRaceItems>{}) {
            if (!is_taken.at(at).load_acquire()) ++counted.missing;
        }
        counted.duplicates = duplicates.load_acquire();
        return counted;
    }
};

// A word of the Philox stream of a key at a position.
[[nodiscard]] static std::uint32_t race_word(std::uint64_t key, std::uint64_t position) noexcept {
    ::fixy::Philox4x32::Counter const block = ::fixy::Philox4x32::generate(position, key);
    return block.at(::foundation::core::index<0>());
}

// A planted burst with one CAS for n items, on a deque with the steps of the
// owner of ChaseLevDeque.  pop_bottom takes a cell with no CAS while it sees
// more than one item, so a thief that moves top by n with one CAS can take an
// item that the owner takes too.  The race must see that duplicate, which
// shows that it sees a lost exclusion over the last items.  The wait between
// the reads of the items and the CAS stands for a thief that the scheduler
// stops there.  It ends when the owner pops an item that the plant read, so
// the race meets the defect in each run, on each build.
class OneCasDeque {
public:
    [[nodiscard]] bool push(std::uint32_t item) noexcept {
        std::int64_t const b = bottom_.load_acquire();
        if (b - top_.load_acquire() >= static_cast<std::int64_t>(kCells)) return false;
        cells_.with_element(cell_of_(b), [item](::foundation::core::Atomic<std::uint32_t>& cell) noexcept {
            cell.store_release(item);
        });
        bottom_.store_release(b + 1);
        return true;
    }

    [[nodiscard]] ::fixy::Option<std::uint32_t> pop() noexcept {
        std::int64_t const b = bottom_.load_acquire() - 1;
        bottom_.store_release(b);
        ::foundation::core::fence_seq_cst();
        std::int64_t const t = top_.load_acquire();
        if (t > b) {
            bottom_.store_release(b + 1);
            return ::fixy::none;
        }
        std::uint32_t const item = cells_.at(cell_of_(b)).load_acquire();
        if (t < b) return ::fixy::some(item);
        bool const has_won = top_.cas_seq_cst(t, t + 1).is_ok();
        bottom_.store_release(b + 1);
        if (!has_won) return ::fixy::none;
        return ::fixy::some(item);
    }

    // The planted burst: it reads n items and moves top by n with one CAS.
    [[nodiscard]] bool take(std::uint32_t burst, RaceMarks& marks) noexcept {
        std::int64_t const t = top_.load_acquire();
        ::foundation::core::fence_seq_cst();
        std::int64_t const b = bottom_.load_acquire();
        if (t >= b) return false;
        std::int64_t const half = (b - t + 1) / 2;
        std::int64_t const count = std::int64_t{burst} < half ? std::int64_t{burst} : half;
        ::fixy::FixedList<std::uint32_t, kRaceBurstMost> items{};
        for (std::int64_t i = 0; i < count; ++i) {
            static_cast<void>(items.append(cells_.at(cell_of_(t + i)).load_acquire()));
        }
        // The plant waits until the owner pops the last item that it read, as
        // a thief that the scheduler stops between its reads and its CAS.
        for (std::uint32_t pause = 0; pause < kWaitMost && bottom_.load_acquire() > t + count - 1; ++pause) {
            CRUCIBLE_SPIN_PAUSE;
        }
        if (top_.cas_seq_cst(t, t + count).is_err()) return false;
        for (std::uint32_t const item : items) {
            marks.receive(item);
        }
        return true;
    }

private:
    static constexpr std::size_t kCells = 64;
    // The most pauses of a wait of the plant for the owner.
    static constexpr std::uint32_t kWaitMost = 1U << 16;

    // A position is never negative, so its bits are its value.
    [[nodiscard]] static ::foundation::core::Index<kCells> cell_of_(std::int64_t position) noexcept {
        return ::foundation::core::Index<kCells>::mask(::fixy::bit_cast<std::uint64_t>(position));
    }

    alignas(64)::foundation::core::Atomic<std::int64_t> top_{0};
    alignas(64)::foundation::core::Atomic<std::int64_t> bottom_{0};
    alignas(64)::foundation::core::FixedArray<::foundation::core::Atomic<std::uint32_t>, kCells> cells_{};
};

// The owner steps of the race on the OwnerEnd of the deque and on the plant:
// a push gives false when it gives the item back, and a pop gives the item of
// a take or no value.
[[nodiscard]] static bool race_push(RaceDeque::OwnerEnd& owner, std::uint32_t item) noexcept {
    return owner.push_bottom(item).is_ok();
}
[[nodiscard]] static ::fixy::Option<std::uint32_t> race_pop(RaceDeque::OwnerEnd& owner) noexcept {
    return owner.pop_bottom();
}
[[nodiscard]] static bool race_push(OneCasDeque& plant, std::uint32_t item) noexcept { return plant.push(item); }
[[nodiscard]] static ::fixy::Option<std::uint32_t> race_pop(OneCasDeque& plant) noexcept { return plant.pop(); }

// The rounds of the owner of one run of the race.  A full deque gives the item
// back, and the owner runs it.  The owner then marks its end, so a thief that
// finds no item after that end stops.
template <class Owner>
static void run_owner_rounds(std::uint64_t seed, RaceMarks& marks, Owner& owner) noexcept {
    std::uint32_t next = 0;
    std::uint64_t position = 0;
    while (next < kRaceItems) {
        std::uint32_t const round = 1 + race_word(seed, position++) % kRaceRoundMost;
        for (std::uint32_t pushed = 0; pushed < round && next < kRaceItems; ++pushed, ++next) {
            if (!race_push(owner, next)) marks.receive(next);
        }
        while (true) {
            std::uint64_t const item = item_or_none(race_pop(owner));
            if (item == kNoItem) break;
            marks.receive(item);
        }
    }
    marks.is_owner_done.store_release(true);
}

// The thieves of one run of the race, each on a thread of its own.  take
// takes one burst into the marks, and gives false when it took no item.
template <class Take>
static void run_race_thieves(std::uint64_t seed, RaceMarks& marks, Take const& take) noexcept {
    auto const thief = [seed, &marks, take](::fixy::thread::BesideIndex index) noexcept {
        std::uint64_t const key = seed ^ ((std::uint64_t{index.raw()} + 1) << 40);
        std::uint64_t position = 0;
        while (true) {
            std::uint32_t const burst = 1 + race_word(key, position++) % kRaceBurstMost;
            if (take(burst, marks)) continue;
            // The owner pops until its deque is empty, so after its end one
            // more take that gives nothing ends the thief.
            if (marks.is_owner_done.load_acquire() && !take(burst, marks)) break;
        }
    };
    auto const thieves =
        ::fixy::thread::BesideCount<kRaceThieves>::check(kRaceThieves).expect("three is at most three");
    ::fixy::thread::run_beside_each(::fixy::BgLoadCtx{::foundation::effects::testing::bg()},
                                    ::fixy::thread::ThreadOptions{}, thieves, thief, []() noexcept {})
        .expect("the race starts its thieves");
}

// The steals against pop_bottom over the last items, for each seed: each item
// comes out one time.
static void test_last_item_race() {
    for (std::uint64_t seed = 1; seed <= kRaceSeeds; ++seed) {
        RaceMarks marks{};
        RaceDeque victim;
        auto ends = mint_chase_lev_ends(victim);
        RaceDeque::StealerEnd const stealer = ends.stealer;
        ::fixy::thread::run_beside(
            ::fixy::BgLoadCtx{::foundation::effects::testing::bg()}, ::fixy::thread::ThreadOptions{},
            [seed, &marks, owner = std::move(ends.owner)]() mutable noexcept {
                run_owner_rounds(seed, marks, owner);
                ::foundation::linear::drop(std::move(owner));
            },
            [seed, &marks, stealer]() noexcept {
                run_race_thieves(seed, marks, [stealer](std::uint32_t burst, RaceMarks& into) noexcept {
                    bool has_taken = false;
                    for (std::uint32_t attempt = 0; attempt < burst; ++attempt) {
                        std::uint64_t const item = item_or_none(stealer.steal_top());
                        if (item == kNoItem) break;
                        into.receive(item);
                        has_taken = true;
                    }
                    return has_taken;
                });
            })
            .expect("the race starts its owner");
        RaceOutcome const outcome = marks.outcome();
        if (outcome.missing != 0 || outcome.duplicates != 0) {
            ::fixy::report(::fixy::Sink::Out, "    seed {}: missing {}, duplicates {}\n", seed, outcome.missing,
                           outcome.duplicates);
        }
        CRUCIBLE_TEST_ASSERT(kTest, outcome.missing == 0 && "the race lost an item");
        CRUCIBLE_TEST_ASSERT(kTest, outcome.duplicates == 0 && "the race gave an item two times");
    }
    ::fixy::check::pass(kTest, "  test_last_item_race: PASSED\n");
}

// The race sees a planted burst with one CAS for n items: an item comes out
// two times.  The runs go on with the next seed until one sees a duplicate, up
// to kPlantSeedsMost seeds.
static void test_last_item_race_sees_one_cas() {
    constexpr std::uint64_t kPlantSeedsMost = 256;
    std::uint64_t duplicates = 0;
    std::uint64_t seed = 0;
    while (duplicates == 0 && seed < kPlantSeedsMost) {
        ++seed;
        RaceMarks marks{};
        OneCasDeque plant;
        ::fixy::thread::run_beside(
            ::fixy::BgLoadCtx{::foundation::effects::testing::bg()}, ::fixy::thread::ThreadOptions{},
            [seed, &marks, &plant]() noexcept { run_owner_rounds(seed, marks, plant); },
            [seed, &marks, &plant]() noexcept {
                run_race_thieves(seed, marks, [&plant](std::uint32_t burst, RaceMarks& into) noexcept {
                    return plant.take(burst, into);
                });
            })
            .expect("the race starts its owner");
        duplicates += marks.outcome().duplicates;
    }
    ::fixy::report(::fixy::Sink::Out, "    the planted burst with one CAS gave {} duplicates by seed {}\n", duplicates,
                   seed);
    CRUCIBLE_TEST_ASSERT(kTest, duplicates > 0 && "the race did not see a burst with one CAS");
    ::fixy::check::pass(kTest, "  test_last_item_race_sees_one_cas: PASSED\n");
}

int main() {
    ::fixy::report(::fixy::Sink::Out, "test_chase_lev_deque:\n");

    test_empty_deque();
    test_single_thread_lifo();
    test_single_thread_steal_fifo();
    test_capacity_bound();
    test_interleaved_single_thread();
    test_one_owner();
    test_owner_after_a_release();
    test_stress_one_owner_n_thieves();
    test_stress_high_contention();
    test_retry_never_from_empty();
    test_last_item_race();
    test_last_item_race_sees_one_cas();

    ::fixy::check::pass(kTest, "test_chase_lev_deque: ALL PASSED\n");
    return 0;
}
