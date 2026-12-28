// The test door of a refused decommit (fixy/os/DecommitRefusal.h).
//
//   - While a test refuses the decommits of a reservation, a decommit gives
//     the refusal einval, and the range keeps its bytes.  After admit, the
//     decommit gives MADV_DONTNEED, and the range reads zero.
//   - The decommit of many ranges then names each of them as refused, and the one
//     of a range of each of two reservations names only the one that refuses.  A range
//     whose reservation the caller does not lend again counts as refused.
//   - The state lives in the one reservation: a second reservation decommits
//     while the first refuses, and a move gives the state to the target.

#include <fixy/os/DecommitRefusal.h>

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/Errno.h>
#include <foundation/os/PageSource.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace {

namespace os = ::foundation::os;
namespace pages = ::fixy::pages;

using ::fixy::ByteCount;
using ::fixy::TestRunnerCtx;
using ::fixy::check::pass;

constexpr std::size_t kRangeBytes = std::size_t{1} << 20;
constexpr std::uint8_t kMark = 0x5a;

[[nodiscard]] os::Reservation reserve_or_end() noexcept {
    return os::reserve(ByteCount{kRangeBytes}, os::ReserveAlignment::page)
        .expect("the host gives a reservation of 1 MiB");
}

[[nodiscard]] os::CommittedRange commit_whole(os::Reservation& reservation) noexcept {
    return reservation.commit(reservation.whole()).expect("the host commits the pages of a reservation");
}

// Writes the mark into the first byte of the range.
void write_mark(os::Reservation& reservation, os::CommittedRange const& range) noexcept {
    *reservation.bytes_of(range).get(0).expect("a committed range holds its first byte") = kMark;
}

[[nodiscard]] std::uint8_t first_byte(os::Reservation& reservation, os::CommittedRange const& range) noexcept {
    return *reservation.bytes_of(range).get(0).expect("a committed range holds its first byte");
}

// True when the decommit gave the refusal of the error.
[[nodiscard]] bool gives_refusal(::fixy::Result<os::PurgeKind, os::DecommitRefusal> const& released,
                                 os::Errno error) noexcept {
    return released.match([](os::PurgeKind) noexcept { return false; },
                          [error](os::DecommitRefusal refusal) noexcept { return refusal.error == error; });
}

[[nodiscard]] bool gives_dont_need(::fixy::Result<os::PurgeKind, os::DecommitRefusal> const& released) noexcept {
    return released.is_ok_and([](os::PurgeKind const& ran) noexcept { return ran == os::PurgeKind::dont_need; });
}

void refused_decommit_keeps_the_bytes(TestRunnerCtx const& test) {
    os::Reservation reservation = reserve_or_end();
    os::CommittedRange const committed = commit_whole(reservation);
    write_mark(reservation, committed);
    pages::refuse_decommits(test, reservation);
    CRUCIBLE_TEST_ASSERT(test,
                         gives_refusal(reservation.decommit(committed, os::PurgeKind::dont_need), os::Errno::einval));
    CRUCIBLE_TEST_ASSERT(test, first_byte(reservation, committed) == kMark);
    pages::admit_decommits(test, reservation);
    CRUCIBLE_TEST_ASSERT(test, gives_dont_need(reservation.decommit(committed, os::PurgeKind::dont_need)));
    CRUCIBLE_TEST_ASSERT(test, first_byte(reservation, committed) == 0);
    pass(test, "  refused_decommit_keeps_the_bytes: PASSED\n");
}

// The set of a refused decommit of two ranges names both, and none after the end of the refusal.  The two
// ranges are one range two times, which the kernel permits.
void refused_ranges_are_in_the_set(TestRunnerCtx const& test) {
    os::Reservation reservation = reserve_or_end();
    os::CommittedRange const committed = commit_whole(reservation);
    write_mark(reservation, committed);
    os::DecommitRanges ranges{};
    static_cast<void>(ranges.append(committed).expect("an empty list has room"));
    static_cast<void>(ranges.append(committed).expect("the list has room for two ranges"));
    pages::refuse_decommits(test, reservation);
    CRUCIBLE_TEST_ASSERT(test, reservation.decommit_all(ranges).size() == 2);
    CRUCIBLE_TEST_ASSERT(test, first_byte(reservation, committed) == kMark);
    pages::admit_decommits(test, reservation);
    CRUCIBLE_TEST_ASSERT(test, reservation.decommit_all(ranges).is_empty());
    CRUCIBLE_TEST_ASSERT(test, first_byte(reservation, committed) == 0);
    pass(test, "  refused_ranges_are_in_the_set: PASSED\n");
}

// With one range of each of two reservations, the set names the one that refuses, and the other range
// goes back.
void refused_reservation_is_in_the_set(TestRunnerCtx const& test) {
    os::Reservation refusing = reserve_or_end();
    os::Reservation other = reserve_or_end();
    os::CommittedRange const kept = commit_whole(refusing);
    os::CommittedRange const given = commit_whole(other);
    write_mark(refusing, kept);
    write_mark(other, given);
    pages::refuse_decommits(test, refusing);
    os::DecommitRanges ranges{};
    static_cast<void>(ranges.append(kept).expect("the list has room for two ranges"));
    static_cast<void>(ranges.append(given).expect("the list has room for two ranges"));
    auto owners = [&refusing, &other](std::size_t place, os::DecommitUse const& use) noexcept {
        use(place == 0 ? refusing : other);
    };
    os::DecommitRangeSet const refused = os::decommit_each(ranges, os::DecommitOwners{owners});
    CRUCIBLE_TEST_ASSERT(test, refused.size() == 1 && refused.test(::fixy::index<0>()));
    CRUCIBLE_TEST_ASSERT(test, first_byte(refusing, kept) == kMark && first_byte(other, given) == 0);
    // Each range alone gets no reservation the second time, so each one counts as refused.
    std::size_t asked = 0;
    auto once = [&owners, &asked](std::size_t place, os::DecommitUse const& use) noexcept {
        if (asked++ < 2) owners(place, use);
    };
    CRUCIBLE_TEST_ASSERT(test, os::decommit_each(ranges, os::DecommitOwners{once}).size() == 2 && asked == 4);
    pages::admit_decommits(test, refusing);
    pass(test, "  refused_reservation_is_in_the_set: PASSED\n");
}

void refusal_lives_in_one_reservation(TestRunnerCtx const& test) {
    os::Reservation refusing = reserve_or_end();
    os::Reservation other = reserve_or_end();
    os::CommittedRange const other_range = commit_whole(other);
    write_mark(other, other_range);
    pages::refuse_decommits(test, refusing);
    CRUCIBLE_TEST_ASSERT(test, gives_dont_need(other.decommit(other_range, os::PurgeKind::dont_need)));
    CRUCIBLE_TEST_ASSERT(test, first_byte(other, other_range) == 0);
    os::Reservation moved{std::move(refusing)};
    os::CommittedRange const moved_range = commit_whole(moved);
    CRUCIBLE_TEST_ASSERT(test, gives_refusal(moved.decommit(moved_range, os::PurgeKind::lazy_free), os::Errno::einval));
    pages::admit_decommits(test, moved);
    pass(test, "  refusal_lives_in_one_reservation: PASSED\n");
}

}  // namespace

int main() {
    TestRunnerCtx const test{::foundation::effects::testing::test()};
    refused_decommit_keeps_the_bytes(test);
    refused_ranges_are_in_the_set(test);
    refused_reservation_is_in_the_set(test);
    refusal_lives_in_one_reservation(test);
    pass(test, "test_os_decommit_refusal: PASSED\n");
    return 0;
}
