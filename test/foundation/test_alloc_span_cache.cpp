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
//
// Placement
//   The key of a span holds the node of its first page, and the kernel
//   places each page.  When the node of the thread is low on free pages, the
//   kernel takes them from another node, so two spans in a row can get two
//   keys.  Each test that needs spans of one key takes them from
//   spans_on_one_node, each take of a span uses the key of that span, and the
//   tests of a mint find a span that the mint missed under the node of its
//   pages.  So no result depends on the free pages of a node.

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

// The time of the monotonic clock nanoseconds after its start, for a test
// that steps the clock of a cache by hand.
[[nodiscard]] constexpr os::MonotonicStamp at(std::uint64_t nanoseconds) noexcept {
    return os::MonotonicStamp{nanoseconds};
}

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
        [](os::NumaNodeId placed) noexcept { return placed; },
        [](os::Errno) noexcept { return os::NumaNodeId::constant<0>(); });
    return alloc::ResidentSpan{std::move(reservation), committed,
                               alloc::SpanShape{.bytes = bytes, .alignment = os::ReserveAlignment::page, .node = node}};
}

// The spans that the search of Count spans on one node mints at most: with at
// most kMaxNumaNodes nodes, the next span after kMaxNumaNodes * (Count - 1)
// spans puts Count spans on one node.
template <std::size_t Count>
inline constexpr std::size_t kSearchSpans = os::kMaxNumaNodes * (Count - 1) + 1;

// Count spans of pages pages on one node, in the order of their mint.  The
// kernel places each span, and when the node of the thread is low on free
// pages, it takes them from another node (the first touch).  So a later span
// can land on another node than the span before it, and its key differs.  The
// search mints spans until Count of them share the node of their first page,
// and unmaps the others.  Complexity: at most kSearchSpans<Count> mints.
template <std::size_t Count>
[[nodiscard]] ::fixy::FixedList<alloc::ResidentSpan, Count> spans_on_one_node(std::size_t pages) noexcept {
    ::fixy::FixedList<alloc::ResidentSpan, kSearchSpans<Count>> made{};
    while (true) {
        alloc::ResidentSpan span = span_of(pages);
        os::NumaNodeId const node = span.key().node;
        static_cast<void>(made.append(static_cast<alloc::ResidentSpan&&>(span))
                              .expect("a node holds Count spans before the search fills its list"));
        std::size_t same = 0;
        for (alloc::ResidentSpan const& held : made.view()) {
            if (held.key().node == node) ++same;
        }
        if (same < Count) continue;
        // The first span of the node leaves the list each time, so the group
        // keeps the order of the mints.
        ::fixy::FixedList<alloc::ResidentSpan, Count> group{};
        while (group.size() < Count) {
            std::size_t position = 0;
            for (alloc::ResidentSpan const& held : made.view()) {
                if (held.key().node == node) break;
                ++position;
            }
            ::fixy::Index<kSearchSpans<Count>> const index =
                ::fixy::Index<kSearchSpans<Count>>::check(position).expect("a span of the node is in the list");
            static_cast<void>(group.append(made.remove(index).expect("a span at the position"))
                                  .expect("the group holds Count spans"));
        }
        return group;
    }
}

// The first span of a group of spans_on_one_node.
template <std::size_t Count>
[[nodiscard]] alloc::ResidentSpan take_first(::fixy::FixedList<alloc::ResidentSpan, Count>& group) noexcept {
    return group.remove(::fixy::index<0>()).expect("the group holds a span");
}

void test_the_count_of_one_key() {
    alloc::SpanCache cache{alloc::SpanCacheLimits{
        .spans_per_key = 2, .byte_cap = std::size_t{64} << 20, .max_age_nanoseconds = 10 * kSecond}};
    ::fixy::FixedList<alloc::ResidentSpan, 3> group = spans_on_one_node<3>(1);
    alloc::ResidentSpan first = take_first(group);
    alloc::SpanShape const key = first.key();
    cache.release(static_cast<alloc::ResidentSpan&&>(first), at(1));
    alloc::ResidentSpan second = take_first(group);
    cache.release(static_cast<alloc::ResidentSpan&&>(second), at(2));
    alloc::ResidentSpan third = take_first(group);
    std::uintptr_t const newest = third.address();
    cache.release(static_cast<alloc::ResidentSpan&&>(third), at(3));
    alloc::SpanCacheCounts const counts = cache.counts();
    CRUCIBLE_TEST_ASSERT(kTest, counts.held == 2 && counts.drops == 1 && counts.held_bytes == 2 * 4096);
    ::fixy::Option<alloc::DirtySpan> taken = cache.take(key, at(4));
    CRUCIBLE_TEST_ASSERT(kTest, taken.is_some());
    alloc::ResidentSpan span = std::move(taken).expect("a held span of the key").zeroed();
    CRUCIBLE_TEST_ASSERT(kTest, span.address() == newest);
    alloc::SpanShape other = key;
    other.bytes = 2 * 4096;
    CRUCIBLE_TEST_ASSERT(kTest, cache.take(other, at(5)).is_none());
    CRUCIBLE_TEST_ASSERT(kTest, cache.counts().held == 1 && cache.counts().hits == 1);
    ::fixy::check::pass(kTest, "a cache keeps two spans of one key, drops the oldest, and gives the newest\n");
}

void test_the_byte_cap() {
    alloc::SpanCache cache{alloc::SpanCacheLimits{
        .spans_per_key = 2, .byte_cap = std::size_t{3} * 4096, .max_age_nanoseconds = 10 * kSecond}};
    // The first span and the third one share a node, so the take of the key
    // of the first one finds the third one.
    ::fixy::FixedList<alloc::ResidentSpan, 2> pages_of_one = spans_on_one_node<2>(1);
    alloc::ResidentSpan one = take_first(pages_of_one);
    alloc::SpanShape const key_of_one = one.key();
    cache.release(static_cast<alloc::ResidentSpan&&>(one), at(1));
    alloc::ResidentSpan two = span_of(2);
    cache.release(std::move(two), at(2));
    CRUCIBLE_TEST_ASSERT(kTest, cache.counts().held == 2 && cache.counts().held_bytes == 3 * 4096);
    // A third span passes the cap, so the oldest span goes.
    alloc::ResidentSpan another = take_first(pages_of_one);
    cache.release(static_cast<alloc::ResidentSpan&&>(another), at(3));
    alloc::SpanCacheCounts const counts = cache.counts();
    CRUCIBLE_TEST_ASSERT(kTest, counts.held == 2 && counts.held_bytes == 3 * 4096 && counts.drops == 1);
    // A span larger than the cap goes at once, and the held spans stay.
    alloc::ResidentSpan large = span_of(4);
    cache.release(std::move(large), at(4));
    CRUCIBLE_TEST_ASSERT(kTest, cache.counts().held == 2 && cache.counts().drops == 2);
    CRUCIBLE_TEST_ASSERT(kTest, cache.take(key_of_one, at(5)).is_some());
    ::fixy::check::pass(kTest, "a cache holds at most its cap of bytes and drops a span larger than the cap\n");
}

void test_the_age_bound() {
    alloc::SpanCache cache{alloc::SpanCacheLimits{
        .spans_per_key = 2, .byte_cap = std::size_t{64} << 20, .max_age_nanoseconds = 10 * kSecond}};
    alloc::ResidentSpan old = span_of(1);
    alloc::SpanShape const key = old.key();
    cache.release(std::move(old), at(kSecond));
    alloc::ResidentSpan young = span_of(2);
    alloc::SpanShape const young_key = young.key();
    cache.release(std::move(young), at(5 * kSecond));
    // At 11 s past its release, the old span is past the bound, and a take of
    // another key drops it.
    CRUCIBLE_TEST_ASSERT(kTest, cache.take(young_key, at(11 * kSecond + 1)).is_some());
    CRUCIBLE_TEST_ASSERT(kTest, cache.counts().held == 0 && cache.counts().drops == 1);
    CRUCIBLE_TEST_ASSERT(kTest, cache.take(key, at(11 * kSecond + 2)).is_none());
    // A span at the bound stays, and a release past the bound of a held span
    // drops it.  The take uses the key of the kept span, whose node can
    // differ from the node of the old span.
    alloc::ResidentSpan kept = span_of(1);
    alloc::SpanShape const kept_key = kept.key();
    cache.release(static_cast<alloc::ResidentSpan&&>(kept), at(20 * kSecond));
    CRUCIBLE_TEST_ASSERT(kTest, cache.take(kept_key, at(30 * kSecond)).is_some());
    alloc::ResidentSpan stale = span_of(1);
    cache.release(std::move(stale), at(40 * kSecond));
    alloc::ResidentSpan fresh = span_of(2);
    cache.release(std::move(fresh), at(50 * kSecond + 1));
    CRUCIBLE_TEST_ASSERT(kTest, cache.counts().held == 1 && cache.counts().drops == 2);
    // A clock that steps back gives a span released after now no age, so the
    // span stays.
    alloc::ResidentSpan later = span_of(1);
    alloc::SpanShape const later_key = later.key();
    cache.release(std::move(later), at(200 * kSecond));
    CRUCIBLE_TEST_ASSERT(kTest, cache.counts().held == 1 && cache.counts().drops == 3);
    CRUCIBLE_TEST_ASSERT(kTest, cache.take(later_key, at(100 * kSecond)).is_some());
    ::fixy::check::pass(kTest, "a take and a release drop each span past the age bound, and no span of the future\n");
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

// The node of the CPU of the calling thread, or node 0 when the host tells
// none, as the key of a mint reads it.
[[nodiscard]] os::NumaNodeId node_of_thread() noexcept {
    return os::current_node().match([](os::NumaNodeId node) noexcept { return node; },
                                    [](os::Errno) noexcept { return os::NumaNodeId::constant<0>(); });
}

// A span of the cache of the process and the node of its key.
struct HeldSpan {
    os::NumaNodeId node = os::NumaNodeId::constant<0>();
    ::fixy::Option<alloc::DirtySpan> span{};
};

// The newest span of the bytes at the alignment of a page in the cache of
// the process, from a take with the key of each node, or no span.
// Complexity: at most kMaxNumaNodes takes.
[[nodiscard]] HeldSpan take_on_any_node(std::size_t bytes) noexcept {
    for (std::uint32_t raw = 0; raw < os::kMaxNumaNodes; ++raw) {
        os::NumaNodeId const node = os::NumaNodeId::check(raw).expect("a number below the count of the nodes");
        alloc::SpanShape const key{.bytes = bytes, .alignment = os::ReserveAlignment::page, .node = node};
        ::fixy::Option<alloc::DirtySpan> span = alloc::take_released_span(key);
        if (span.is_some()) {
            return HeldSpan{.node = node, .span = static_cast<::fixy::Option<alloc::DirtySpan>&&>(span)};
        }
    }
    return HeldSpan{};
}

// True when each byte of the bytes is zero.
[[nodiscard]] bool is_each_byte_zero(::fixy::View<std::uint8_t> bytes) noexcept {
    bool is_zero = true;
    for (std::uint8_t const byte : bytes) {
        is_zero = is_zero && byte == 0;
    }
    return is_zero;
}

// True when each byte past the members of a Tagged at the first byte is zero:
// the bytes 1 to 7 of its padding, and each byte after it.
[[nodiscard]] bool is_zero_past_the_members(::fixy::View<std::uint8_t> bytes) noexcept {
    bool is_zero = true;
    std::size_t position = 0;
    for (std::uint8_t const byte : bytes) {
        bool const is_member_byte = position == 0 || (position >= 8 && position < 16);
        is_zero = is_zero && (is_member_byte || byte == 0);
        ++position;
    }
    return is_zero;
}

// The end of an owner hands its span to the cache of the process under the
// node of its first page, and a mint takes the span of the node of its
// thread.  The kernel places the pages, and when the node of the thread is
// low on free pages, it takes them from another node.  So a mint takes the
// span of an owner that ended only when the kernel placed that span on the
// node of the mint.  The test asserts the take in that case.  In each other
// case, it finds the span in the cache under the node of its pages, and
// asserts the zero of the mint over that span.
void test_a_mint_after_an_end_takes_the_span() {
    {
        alloc::PageArray<Row, kRows> rows =
            alloc::mint_zero_page_array<Row, kRows>(os::ReserveAlignment::page).expect("the host maps the rows");
        rows.fill(Row{.count = 7, .weight = ~std::uint64_t{0}});
    }
    alloc::SpanCacheCounts const before = alloc::released_span_counts();
    os::NumaNodeId const node_before = node_of_thread();
    alloc::PageArray<Row, kRows> again =
        alloc::mint_zero_page_array<Row, kRows>(os::ReserveAlignment::page).expect("the host maps the rows");
    os::NumaNodeId const node_after = node_of_thread();
    alloc::SpanCacheCounts const after = alloc::released_span_counts();
    CRUCIBLE_TEST_ASSERT(kTest, is_each_byte_zero(again.storage()) && "a zero mint reads zero in each byte");
    bool const is_reused = after.hits == before.hits + 1 && after.held + 1 == before.held;
    if (!is_reused) {
        HeldSpan held = take_on_any_node(kRows * sizeof(Row));
        CRUCIBLE_TEST_ASSERT(kTest, held.span.is_some() && "the end of an owner hands its span to the cache");
        CRUCIBLE_TEST_ASSERT(kTest, (held.node != node_before || node_before != node_after)
                                        && "a mint misses only a span of another node than its own");
        alloc::ResidentSpan zeroed =
            static_cast<::fixy::Option<alloc::DirtySpan>&&>(held.span).expect("a held span").zeroed();
        CRUCIBLE_TEST_ASSERT(kTest, is_each_byte_zero(zeroed.bytes()) && "the zero of a dirty span reads zero");
    }
    ::fixy::check::pass(kTest, "a mint after an end takes the span of its node, and a zero mint over it reads zero\n");
}

// The same placement rule as the test of the zero mint: the test asserts the
// take when the kernel placed the span of the filler on the node of the
// mint, and else builds T() over that span from the cache itself.
void test_a_value_init_box_over_a_dirty_span() {
    {
        alloc::PageBox<Filler> filler = alloc::mint_page_box<Filler>(os::ReserveAlignment::page, []() noexcept {
                                            return Filler{.first = ~std::uint64_t{0}, .second = ~std::uint64_t{0}};
                                        }).expect("the host maps a box");
        CRUCIBLE_TEST_ASSERT(kTest, filler->first == ~std::uint64_t{0});
    }
    alloc::SpanCacheCounts const before = alloc::released_span_counts();
    os::NumaNodeId const node_before = node_of_thread();
    alloc::PageBox<Tagged> tagged =
        alloc::mint_page_box<Tagged>(os::ReserveAlignment::page, alloc::value_init_build<Tagged>)
            .expect("the host maps a box");
    os::NumaNodeId const node_after = node_of_thread();
    CRUCIBLE_TEST_ASSERT(kTest, tagged->tag == 3 && tagged->count == 9);
    CRUCIBLE_TEST_ASSERT(kTest, is_zero_past_the_members(tagged.storage()) && "T() zeroes each padding byte");
    bool const is_reused = alloc::released_span_counts().hits == before.hits + 1;
    if (!is_reused) {
        HeldSpan held = take_on_any_node(sizeof(Filler));
        CRUCIBLE_TEST_ASSERT(kTest, held.span.is_some() && "the end of a box hands its span to the cache");
        CRUCIBLE_TEST_ASSERT(kTest, (held.node != node_before || node_before != node_after)
                                        && "a mint misses only a span of another node than its own");
        alloc::BuiltSpan<Tagged> built = static_cast<::fixy::Option<alloc::DirtySpan>&&>(held.span)
                                             .expect("a held span")
                                             .template build_value_init<Tagged>();
        CRUCIBLE_TEST_ASSERT(kTest, built.object->tag == 3 && built.object->count == 9);
        CRUCIBLE_TEST_ASSERT(kTest, is_zero_past_the_members(built.span.bytes())
                                        && "T() over a dirty span zeroes each padding byte of the last owner");
    }
    ::fixy::check::pass(kTest, "a box built by T() over a dirty span holds no byte of the last owner\n");
}

void test_the_clock_steps() {
    os::MonotonicStamp const first = os::monotonic_nanoseconds();
    os::MonotonicStamp const second = os::monotonic_nanoseconds();
    CRUCIBLE_TEST_ASSERT(kTest, first.word() != 0 && second.steps_since(first).is_some());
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
