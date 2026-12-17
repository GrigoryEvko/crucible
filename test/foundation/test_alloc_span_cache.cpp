// The cache of released spans of foundation/alloc/SpanCache.h and the owners
// of pages of foundation/alloc/PageOwners.h.
//
// A cache with small limits keeps at most two spans of one key and at most
// its cap of bytes, it drops a span larger than the cap at once, and a take
// or a release drops each span past the age bound.  The times are steps of
// the test, so the age bound holds with no clock.  A take gives the newest
// span of its key.
//
// An owner of pages that ends hands its span to the cache of the process, and
// the next mint of the same key takes it: the count of the hits of the cache
// steps, so the mint maps no new span.  A zero mint over a span with the
// bytes of a dirty owner reads zero in each byte, and a box built by
// value_init_build over such a span holds a zero in each padding byte.

#include <foundation/alloc/PageOwners.h>
#include <foundation/alloc/SpanCache.h>

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/MonotonicClock.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/FutexWords.h>
#include <foundation/os/PageSource.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace {

constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

namespace alloc = ::foundation::alloc;
namespace os = ::foundation::os;

// The page source reads the clock with a raw call and the word of the kernel.
// The clock door of fixy compares its id of the monotonic clock with
// <time.h>, so the two words agree.
static_assert(static_cast<std::int32_t>(::fixy::time::ClockId::monotonic)
                  == static_cast<std::int32_t>(os::kClockMonotonic),
              "kClockMonotonic is not the monotonic clock of the clock door");

constexpr std::uint64_t kSecond = 1000000000ULL;

// A span of pages bytes, committed, with its key on the node of its first
// page, which the release gives the key.
[[nodiscard]] alloc::ResidentSpan span_of(std::size_t pages) noexcept {
    std::size_t const bytes = pages * 4096;
    os::Reservation reservation =
        os::reserve(::fixy::ByteCount{bytes}, os::ReserveAlignment::page).expect("the host reserves a small span");
    os::CommittedRange const committed =
        reservation.commit(reservation.whole()).expect("the host commits a small span");
    static_cast<void>(reservation.populate(committed));
    os::NumaNodeId const node = reservation.node_of_first_page(committed).match(
        [](os::NumaNodeId placed) noexcept { return placed; }, [](os::Errno) noexcept { return os::NumaNodeId{0}; });
    return alloc::ResidentSpan{std::move(reservation), committed,
                               alloc::SpanShape{.bytes = bytes, .alignment = os::ReserveAlignment::page, .node = node}};
}

void test_the_count_of_one_key() {
    alloc::SpanCache cache{alloc::SpanCacheLimits{
        .spans_per_key = 2, .byte_cap = std::size_t{64} << 20, .max_age_nanoseconds = 10 * kSecond}};
    alloc::ResidentSpan first = span_of(1);
    alloc::SpanShape const key = first.key();
    cache.release(std::move(first), 1);
    alloc::ResidentSpan second = span_of(1);
    cache.release(std::move(second), 2);
    alloc::ResidentSpan third = span_of(1);
    std::uintptr_t const newest = third.address();
    cache.release(std::move(third), 3);
    alloc::SpanCacheCounts const counts = cache.counts();
    CRUCIBLE_TEST_ASSERT(kTest, counts.held == 2 && counts.drops == 1 && counts.held_bytes == 2 * 4096);
    ::fixy::Option<alloc::DirtySpan> taken = cache.take(key, 4);
    CRUCIBLE_TEST_ASSERT(kTest, taken.is_some());
    alloc::ResidentSpan span = std::move(taken).expect("a held span of the key").zeroed();
    CRUCIBLE_TEST_ASSERT(kTest, span.address() == newest);
    alloc::SpanShape other = key;
    other.bytes = 2 * 4096;
    CRUCIBLE_TEST_ASSERT(kTest, cache.take(other, 5).is_none());
    CRUCIBLE_TEST_ASSERT(kTest, cache.counts().held == 1 && cache.counts().hits == 1);
    ::fixy::check::pass(kTest, "a cache keeps two spans of one key, drops the oldest, and gives the newest\n");
}

void test_the_byte_cap() {
    alloc::SpanCache cache{alloc::SpanCacheLimits{
        .spans_per_key = 2, .byte_cap = std::size_t{3} * 4096, .max_age_nanoseconds = 10 * kSecond}};
    alloc::ResidentSpan one = span_of(1);
    alloc::SpanShape const key_of_one = one.key();
    cache.release(std::move(one), 1);
    alloc::ResidentSpan two = span_of(2);
    cache.release(std::move(two), 2);
    CRUCIBLE_TEST_ASSERT(kTest, cache.counts().held == 2 && cache.counts().held_bytes == 3 * 4096);
    // A third span passes the cap, so the oldest span goes.
    alloc::ResidentSpan another = span_of(1);
    cache.release(std::move(another), 3);
    alloc::SpanCacheCounts const counts = cache.counts();
    CRUCIBLE_TEST_ASSERT(kTest, counts.held == 2 && counts.held_bytes == 3 * 4096 && counts.drops == 1);
    // A span larger than the cap goes at once, and the held spans stay.
    alloc::ResidentSpan large = span_of(4);
    cache.release(std::move(large), 4);
    CRUCIBLE_TEST_ASSERT(kTest, cache.counts().held == 2 && cache.counts().drops == 2);
    CRUCIBLE_TEST_ASSERT(kTest, cache.take(key_of_one, 5).is_some());
    ::fixy::check::pass(kTest, "a cache holds at most its cap of bytes and drops a span larger than the cap\n");
}

void test_the_age_bound() {
    alloc::SpanCache cache{alloc::SpanCacheLimits{
        .spans_per_key = 2, .byte_cap = std::size_t{64} << 20, .max_age_nanoseconds = 10 * kSecond}};
    alloc::ResidentSpan old = span_of(1);
    alloc::SpanShape const key = old.key();
    cache.release(std::move(old), kSecond);
    alloc::ResidentSpan young = span_of(2);
    alloc::SpanShape const young_key = young.key();
    cache.release(std::move(young), 5 * kSecond);
    // At 11 s past its release, the old span is past the bound, and a take of
    // another key drops it.
    CRUCIBLE_TEST_ASSERT(kTest, cache.take(young_key, 11 * kSecond + 1).is_some());
    CRUCIBLE_TEST_ASSERT(kTest, cache.counts().held == 0 && cache.counts().drops == 1);
    CRUCIBLE_TEST_ASSERT(kTest, cache.take(key, 11 * kSecond + 2).is_none());
    // A span at the bound stays, and a release past the bound of a held span
    // drops it.
    alloc::ResidentSpan kept = span_of(1);
    cache.release(std::move(kept), 20 * kSecond);
    CRUCIBLE_TEST_ASSERT(kTest, cache.take(key, 30 * kSecond).is_some());
    alloc::ResidentSpan stale = span_of(1);
    cache.release(std::move(stale), 40 * kSecond);
    alloc::ResidentSpan fresh = span_of(2);
    cache.release(std::move(fresh), 50 * kSecond + 1);
    CRUCIBLE_TEST_ASSERT(kTest, cache.counts().held == 1 && cache.counts().drops == 2);
    ::fixy::check::pass(kTest, "a take and a release drop each span past the age bound\n");
}

// A row of the zero mint: T{} is zero bytes.
struct Row {
    std::uint64_t count = 0;
    std::uint64_t weight = 0;
};
constexpr std::size_t kRows = 4096;

// A box whose first byte is a tag and whose padding is seven bytes.  T() of
// it writes each byte, and its own initializers are not zero.
struct Tagged {
    std::uint8_t tag = 3;
    std::uint64_t count = 9;
};
// A box of the size of Tagged that fills each byte, so a later box over its
// span finds dirty bytes in the place of the padding of Tagged.
struct Filler {
    std::uint64_t first = 0;
    std::uint64_t second = 0;
};

// The cache of the process can hold a span of the key from an earlier test,
// so each test reads the change of the counts.  A thread that moves to
// another node between a release and a take misses the span, so the test
// gives the reuse three rounds.
void test_a_mint_after_an_end_takes_the_span() {
    bool is_reused = false;
    for (int round = 0; round < 3 && !is_reused; ++round) {
        {
            alloc::PageArray<Row, kRows> rows =
                alloc::mint_zero_page_array<Row, kRows>(os::ReserveAlignment::page).expect("the host maps the rows");
            rows.fill(Row{.count = 7, .weight = ~std::uint64_t{0}});
        }
        alloc::SpanCacheCounts const before = alloc::released_span_counts();
        alloc::PageArray<Row, kRows> again =
            alloc::mint_zero_page_array<Row, kRows>(os::ReserveAlignment::page).expect("the host maps the rows");
        alloc::SpanCacheCounts const after = alloc::released_span_counts();
        is_reused = after.hits == before.hits + 1 && after.held + 1 == before.held;
        // Each byte of the span reads zero, the cached span as a new one.
        bool is_zero = true;
        for (std::uint8_t const byte : again.storage())
            is_zero = is_zero && byte == 0;
        CRUCIBLE_TEST_ASSERT(kTest, is_zero && "a zero mint over a dirty span reads zero in each byte");
    }
    CRUCIBLE_TEST_ASSERT(kTest, is_reused && "a mint after the end of an owner takes its span and maps none");
    ::fixy::check::pass(kTest, "a mint after an end takes the span, and a zero mint over it reads zero\n");
}

void test_a_value_init_box_over_a_dirty_span() {
    bool is_reused = false;
    for (int round = 0; round < 3 && !is_reused; ++round) {
        {
            alloc::PageBox<Filler> filler = alloc::mint_page_box<Filler>(os::ReserveAlignment::page, []() noexcept {
                                                return Filler{.first = ~std::uint64_t{0}, .second = ~std::uint64_t{0}};
                                            }).expect("the host maps a box");
            CRUCIBLE_TEST_ASSERT(kTest, filler->first == ~std::uint64_t{0});
        }
        alloc::SpanCacheCounts const before = alloc::released_span_counts();
        alloc::PageBox<Tagged> tagged =
            alloc::mint_page_box<Tagged>(os::ReserveAlignment::page, alloc::value_init_build<Tagged>)
                .expect("the host maps a box");
        is_reused = alloc::released_span_counts().hits == before.hits + 1;
        CRUCIBLE_TEST_ASSERT(kTest, tagged->tag == 3 && tagged->count == 9);
        bool is_zero_past_the_members = true;
        std::size_t position = 0;
        for (std::uint8_t const byte : tagged.storage()) {
            bool const is_member_byte = position == 0 || (position >= 8 && position < 16);
            is_zero_past_the_members = is_zero_past_the_members && (is_member_byte || byte == 0);
            ++position;
        }
        CRUCIBLE_TEST_ASSERT(kTest, is_zero_past_the_members && "T() zeroes each padding byte of the last owner");
    }
    CRUCIBLE_TEST_ASSERT(kTest, is_reused && "a box after the end of a box of its size takes its span");
    ::fixy::check::pass(kTest, "a box built by T() over a dirty span holds no byte of the last owner\n");
}

void test_the_clock_steps() {
    std::uint64_t const first = os::monotonic_nanoseconds();
    std::uint64_t const second = os::monotonic_nanoseconds();
    CRUCIBLE_TEST_ASSERT(kTest, first != 0 && second >= first);
    ::fixy::check::pass(kTest, "the clock of the cache reads a time that does not go back\n");
}

}  // namespace

int main() {
    test_the_count_of_one_key();
    test_the_byte_cap();
    test_the_age_bound();
    test_a_mint_after_an_end_takes_the_span();
    test_a_value_init_box_over_a_dirty_span();
    test_the_clock_steps();
    return 0;
}
