// The reader indicator of SharedPermissionPool
// (foundation/permissions/SharedPermission.h): a count of the shares in the
// slot of each thread, which an upgrade sums.
//
//   - A guard that ends on another thread than its lend leaves one count
//     above zero and one below zero.  Their sum is zero, so the pool
//     upgrades, and the next pool at the same cell reads zero.
//   - A lend that finds the exclusive out gives its count back.
//   - Shares that live on 8 threads at one time block the upgrade, and the
//     upgrade succeeds after their end.
//   - Readers and one writer run at one time over plain words that the pool
//     guards.  Each reader sees the two words of the writer equal, and the
//     last value is the count of the upgrades.  Under ThreadSanitizer, a
//     missing order of the pool is a data race of the plain words.

#include <foundation/permissions/SharedPermission.h>

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/core/Atomic.h>
#include <foundation/effects/Effect.h>
#include <foundation/permissions/Permission.h>

#include <cstdint>
#include <utility>

namespace {

namespace fp = ::foundation::permissions;

using ::fixy::TestRunnerCtx;
using ::fixy::check::pass;

struct Region {
    using permission_row = ::foundation::effects::Row<>;
};

// The right to lend and to upgrade on the threads of the test.
constexpr ::foundation::effects::cap::Nondet kNondet = ::foundation::effects::testing::test().nondet;

// The readers of the two cases with many threads: 8 readers that block the
// upgrade, and 8 groups of 8 readers in the race.  Each reader of the race
// lends 16000 times, about 10^6 lends in all.
inline constexpr std::uint32_t kReaders = 8;
inline constexpr std::size_t kReaderGroups = 8;
inline constexpr std::size_t kReadersPerGroup = 8;
inline constexpr std::uint64_t kLendsPerReader = 16000;

// Runs the bodies on threads of their own, and joins them.  The bodies share
// the pool and plain words on purpose: the order of the pool publishes them.
template <class... Bodies>
auto run_probe(TestRunnerCtx const& test, Bodies&&... bodies) {
    ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
    return ::fixy::thread::run_joined_raw_probe(bg, test, "the bodies share a pool and the words that it guards",
                                                ::fixy::thread::ThreadOptions{}, std::forward<Bodies>(bodies)...)
        .expect("the host starts the threads of the test");
}

void a_guard_ends_on_another_thread(TestRunnerCtx const& test) {
    {
        fp::SharedPermissionPool pool{fp::mint_permission_root<Region>()};
        auto guard = pool.lend(test).expect("an idle pool lends a share");
        CRUCIBLE_TEST_ASSERT(test, pool.outstanding() == 1);
        ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
        ::fixy::thread::run_joined(bg, ::fixy::thread::ThreadOptions{}, [ended = std::move(guard)] noexcept {
            static_cast<void>(ended.holds_share());
        }).expect("the host starts the thread of the test");
        CRUCIBLE_TEST_ASSERT(test, pool.outstanding() == 0);
        auto lease = pool.try_upgrade(test).expect("no share is out after its end on the other thread");
        pool.deposit_exclusive(std::move(lease));
    }
    // The next pool takes the cell of the ended pool, whose end zeroed it.
    fp::SharedPermissionPool const again{fp::mint_permission_root<Region>()};
    CRUCIBLE_TEST_ASSERT(test, again.outstanding() == 0);
    pass(test, "  a_guard_ends_on_another_thread: PASSED\n");
}

void a_refused_lend_gives_its_count_back(TestRunnerCtx const& test) {
    fp::SharedPermissionPool pool{fp::mint_permission_root<Region>()};
    auto lease = pool.try_upgrade(test).expect("an idle pool gives its exclusive");
    CRUCIBLE_TEST_ASSERT(test, pool.lend(test).is_none());
    CRUCIBLE_TEST_ASSERT(test, pool.outstanding() == 0);
    pool.deposit_exclusive(std::move(lease));
    CRUCIBLE_TEST_ASSERT(test, pool.lend(test).is_some());
    CRUCIBLE_TEST_ASSERT(test, pool.outstanding() == 0);
    pass(test, "  a_refused_lend_gives_its_count_back: PASSED\n");
}

// The shares of many threads at one time block the upgrade.  Each reader
// holds its share until the last body has tried the upgrade.
template <std::size_t... Readers>
void shares_of_many_threads_block_the_upgrade(TestRunnerCtx const& test, std::index_sequence<Readers...> /*readers*/) {
    fp::SharedPermissionPool pool{fp::mint_permission_root<Region>()};
    ::fixy::Atomic<std::uint32_t> holding{0};
    ::fixy::Atomic<bool> is_released{false};
    auto const reader = [&pool, &holding, &is_released] noexcept {
        auto const share = pool.lend(kNondet).expect("no exclusive is out while the readers lend");
        static_cast<void>(holding.fetch_add_acq_rel(1));
        while (!is_released.load_acquire())
            CRUCIBLE_SPIN_PAUSE;
        static_cast<void>(share.holds_share());
    };
    auto values =
        run_probe(test, (static_cast<void>(Readers), auto{reader})..., [&pool, &holding, &is_released] noexcept {
            while (holding.load_acquire() < kReaders)
                CRUCIBLE_SPIN_PAUSE;
            std::uint64_t const out = pool.outstanding();
            auto upgraded = pool.try_upgrade(kNondet);
            bool const is_blocked = upgraded.is_none();
            if (upgraded.is_some()) pool.deposit_exclusive(std::move(upgraded).expect("the test above found a lease"));
            is_released.store_release(true);
            return is_blocked && out == kReaders;
        });
    CRUCIBLE_TEST_ASSERT(test, values.at(::fixy::index<kReaders>()));
    CRUCIBLE_TEST_ASSERT(test, pool.outstanding() == 0);
    auto lease = pool.try_upgrade(test).expect("no share is out after the readers end");
    pool.deposit_exclusive(std::move(lease));
    pass(test, "  shares_of_many_threads_block_the_upgrade: PASSED for {} readers\n", kReaders);
}

// The plain words that the pool guards.  The writer writes both under the
// lease, and a reader reads both under a share.
struct Guarded {
    std::uint64_t first = 0;
    std::uint64_t second = 0;
};

// The sum of the values of the bodies of a probe.
template <class Values, std::size_t... Index>
[[nodiscard]] std::uint64_t sum_of(Values const& values, std::index_sequence<Index...> /*index*/) noexcept {
    return (std::uint64_t{0} + ... + values.at(::fixy::index<Index>()));
}

// Runs a group of readers, each a copy of reader, on threads of their own,
// and gives the sum of their values.  The group is one body of the probe of
// the race, so the race runs kReaderGroups x kReadersPerGroup readers with two
// probes of few bodies.
template <class Reader, std::size_t... Readers>
[[nodiscard]] std::uint64_t run_reader_group(Reader const& reader, std::index_sequence<Readers...> readers) noexcept {
    TestRunnerCtx const test{::foundation::effects::testing::test()};
    auto values = run_probe(test, (static_cast<void>(Readers), auto{reader})...);
    return sum_of(values, readers);
}

// Readers and one writer at one time.  A reader counts each share in which
// the two words differ, and the writer counts its upgrades.  After the last
// reader, no share is out, so the last upgrade of the writer succeeds.
template <std::size_t... Groups>
void readers_and_a_writer_race(TestRunnerCtx const& test, std::index_sequence<Groups...> groups) {
    fp::SharedPermissionPool pool{fp::mint_permission_root<Region>()};
    Guarded guarded{};
    ::fixy::Atomic<std::uint32_t> finished{0};
    auto const reader = [&pool, &guarded, &finished] noexcept {
        std::uint64_t torn = 0;
        for (std::uint64_t lend = 0; lend < kLendsPerReader; ++lend) {
            {
                auto const share = pool.lend(kNondet);
                if (share.is_some() && guarded.first != guarded.second) ++torn;
            }
            CRUCIBLE_SPIN_PAUSE;
        }
        static_cast<void>(finished.fetch_add_acq_rel(1));
        return torn;
    };
    auto const group = [&reader] noexcept {
        return run_reader_group(reader, std::make_index_sequence<kReadersPerGroup>{});
    };
    auto values = run_probe(test, (static_cast<void>(Groups), auto{group})..., [&pool, &guarded, &finished] noexcept {
        std::uint64_t upgrades = 0;
        auto const write = [&pool, &guarded, &upgrades](auto&& upgraded) noexcept {
            bool const is_written = upgraded.is_some();
            if (upgraded.is_some()) {
                ++guarded.first;
                ++guarded.second;
                ++upgrades;
                pool.deposit_exclusive(std::move(upgraded).expect("the test above found a lease"));
            }
            return is_written;
        };
        while (finished.load_acquire() < kReaderGroups * kReadersPerGroup) {
            static_cast<void>(write(pool.try_upgrade(kNondet)));
        }
        bool const is_last_written = write(pool.try_upgrade(kNondet));
        return is_last_written ? upgrades : 0;
    });
    std::uint64_t const torn = sum_of(values, groups);
    std::uint64_t const upgrades = values.at(::fixy::index<kReaderGroups>());
    CRUCIBLE_TEST_ASSERT(test, torn == 0);
    CRUCIBLE_TEST_ASSERT(test, upgrades > 0);
    CRUCIBLE_TEST_ASSERT(test, guarded.first == upgrades && guarded.second == upgrades);
    CRUCIBLE_TEST_ASSERT(test, pool.outstanding() == 0);
    pass(test, "  readers_and_a_writer_race: PASSED with {} upgrades\n", upgrades);
}

}  // namespace

int main() {
    TestRunnerCtx const test{::foundation::effects::testing::test()};
    a_guard_ends_on_another_thread(test);
    a_refused_lend_gives_its_count_back(test);
    shares_of_many_threads_block_the_upgrade(test, std::make_index_sequence<kReaders>{});
    readers_and_a_writer_race(test, std::make_index_sequence<kReaderGroups>{});
    pass(test, "test_share_pool_reader_slots: PASSED\n");
    return 0;
}
