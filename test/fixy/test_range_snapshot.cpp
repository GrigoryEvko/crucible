// Tests of the snapshot door of fixy/os/RangeSnapshot.h.
//
// A rewind puts back each byte of a page that a write changed, again after each
// write, and it leaves a page that nobody wrote as it is.  The first write to a
// page makes one fault, and no later write makes one.  A second keep() takes the
// present bytes.  The end of a snapshot opens the range and gives its right, which
// the next snapshot takes.  A second right to one object ends the process.  The
// mint refuses a range that is no run of whole pages and a range with its own
// frame, with no call of the kernel, and it gives the right back.  It gives the
// error of the kernel for a range with no map.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/RangeSnapshot.h>
#include <fixy/os/SignalTesting.h>
#include <foundation/Linear.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/Errno.h>
#include <foundation/os/SignalDoor.h>
#include <foundation/os/SignalWords.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace {

namespace os = ::foundation::os;
namespace snapshot = ::fixy::snapshot;
using os::Errno;
using snapshot::PageRange;
using snapshot::RangeAddress;
using snapshot::RangeRight;
using snapshot::RangeSnapshot;
using snapshot::SnapshotStep;

constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

// The largest page of a host, so the range has whole pages on each one.
constexpr std::size_t kPage = std::size_t{64} * 1024;
constexpr std::size_t kPages = 4;

// The pages of the test, and one byte in the middle of each page.
struct alignas(kPage) Pages final {
    ::fixy::FixedArray<std::uint8_t, kPage * kPages> bytes{};

    [[nodiscard]] static ::fixy::Index<kPage * kPages> middle_of(std::size_t page) noexcept {
        return ::fixy::Index<kPage * kPages>::check(::fixy::strict_add(page * kPage, kPage / 2))
            .expect("a byte of the pages");
    }
    [[nodiscard]] std::uint8_t read(std::size_t page) const noexcept { return bytes.at(middle_of(page)); }
    void write(std::size_t page, std::uint8_t value) noexcept { bytes.set(middle_of(page), value); }
};
constinit Pages pages{};
constinit Pages other_pages{};

[[nodiscard]] PageRange range_from(std::uint64_t first, std::size_t size) noexcept {
    return PageRange{.first = RangeAddress{first}, .size = ::fixy::ByteCount{size}};
}

// The one snapshot of the test, which the handler of a fault asks, and the count of the pages
// that it opened.  The count is atomic, because the compiler knows of no handler: it can keep
// the value of a plain count across a write to a page.
constinit ::fixy::FixedList<RangeSnapshot, 1> held{};
constinit ::fixy::Atomic<std::uint32_t> opened{0};

// The code of an access that the rights of a page refuse (SEGV_ACCERR).  The first field of
// the record is then the address.
constexpr std::int32_t kRefusedAccess = 2;

[[nodiscard]] os::KernelSignalAction put_on_fault(os::KernelSignalAction const& action) noexcept {
    return os::exchange_signal_action(::fixy::signal::mint_test_signal_key(kTest), os::SignalNumber::segmentation_fault,
                                      action)
        .expect("the kernel takes the handler of the test");
}

// A fault that no snapshot takes runs again with the default action, which ends the process.
void open_page_of_write(os::SignalNumber, os::SignalInfo const& info, os::SignalContext&) noexcept {
    for (RangeSnapshot const& kept : held) {
        if (info.code != kRefusedAccess || !kept.admit_write(RangeAddress{info.fields[0]})) continue;
        static_cast<void>(opened.fetch_add_acq_rel(1));
        return;
    }
    static_cast<void>(put_on_fault(os::default_signal_action()));
}

[[nodiscard]] RangeSnapshot take_snapshot(RangeRight right) noexcept {
    return snapshot::mint_range_snapshot(kTest, std::move(right))
        .match([](RangeSnapshot taken) noexcept { return taken; },
               [](snapshot::RefusedSnapshot) noexcept -> RangeSnapshot {
                   ::fixy::fatal("the door refused the pages of the test");
               });
}

// Ends the snapshot of the test, and gives its right for the next one.
[[nodiscard]] RangeRight end_snapshot() noexcept {
    return held.take_last().expect("the test holds a snapshot").open_range();
}

// Puts the snapshot into the place where the handler finds it, and then closes the range.
void hold(RangeSnapshot taken) noexcept {
    opened.store_release(0);
    static_cast<void>(held.append(std::move(taken)).ok().expect("the list has room for one snapshot"));
    for (RangeSnapshot const& kept : held)
        kept.keep();
}
void begin_snapshot(RangeRight right) noexcept { hold(take_snapshot(std::move(right))); }
void rewind_held() noexcept {
    for (RangeSnapshot const& kept : held)
        kept.rewind();
}

// The door refuses the range, and it gives the right to this range back.
void expect_refused(PageRange range, SnapshotStep step, Errno error) noexcept {
    snapshot::mint_range_snapshot(kTest, snapshot::mint_process_range_right(kTest, range))
        .match([](RangeSnapshot) noexcept { ::fixy::fatal("the door took a snapshot of a wrong range"); },
               [&](snapshot::RefusedSnapshot refused) noexcept {
                   auto [refusal, right] = std::move(refused);
                   CRUCIBLE_TEST_ASSERT(kTest, refusal.step == step);
                   CRUCIBLE_TEST_ASSERT(kTest, refusal.error == error);
                   CRUCIBLE_TEST_ASSERT(kTest, right.range() == range);
                   ::foundation::linear::drop(std::move(right));
               });
}

[[nodiscard]] RangeRight test_a_rewind_puts_each_changed_page_back(RangeRight right) {
    PageRange const range = right.range();
    CRUCIBLE_TEST_ASSERT(kTest, range.size == ::fixy::ByteCount{sizeof(Pages)});
    pages.write(0, 10);
    pages.write(1, 11);
    pages.write(2, 12);
    begin_snapshot(std::move(right));
    for (RangeSnapshot const& kept : held)
        CRUCIBLE_TEST_ASSERT(kTest, kept.range() == range);
    CRUCIBLE_TEST_ASSERT(kTest, pages.read(0) == 10 && pages.read(1) == 11 && pages.read(2) == 12);
    // Two rounds, because the first rewind must leave the snapshot whole.
    for (std::uint8_t const round : ::fixy::FixedArray<std::uint8_t, 2>{100, 200}) {
        pages.write(0, round);
        pages.write(2, round);
        CRUCIBLE_TEST_ASSERT(kTest, pages.read(0) == round && pages.read(2) == round);
        rewind_held();
        CRUCIBLE_TEST_ASSERT(kTest, pages.read(0) == 10 && pages.read(2) == 12);
        // Page 1 has its first value, and nobody wrote page 3.
        CRUCIBLE_TEST_ASSERT(kTest, pages.read(1) == 11 && pages.read(3) == 0);
        // The pages of the first round stay open.
        CRUCIBLE_TEST_ASSERT(kTest, opened.load_acquire() == 2);
    }
    ::fixy::check::pass(kTest, "  a rewind puts each changed page back, two times, and each page faults one time\n");
    return end_snapshot();
}

[[nodiscard]] RangeRight test_a_second_keep_takes_the_present_bytes(RangeRight right) {
    pages.write(0, 20);
    pages.write(1, 21);
    begin_snapshot(std::move(right));
    pages.write(0, 22);
    for (RangeSnapshot const& kept : held)
        kept.keep();
    pages.write(0, 23);
    pages.write(1, 24);
    rewind_held();
    // The write to page 1 came after the second keep(), and the first one to page 0 was before it.
    CRUCIBLE_TEST_ASSERT(kTest, pages.read(0) == 22 && pages.read(1) == 21);
    ::fixy::check::pass(kTest, "  a second keep takes the present bytes\n");
    return end_snapshot();
}

[[nodiscard]] RangeRight test_the_range_keeps_its_bytes_after_the_end(RangeRight right) {
    PageRange const range = right.range();
    begin_snapshot(std::move(right));
    pages.write(3, 33);
    CRUCIBLE_TEST_ASSERT(kTest, opened.load_acquire() == 1);
    RangeRight next = end_snapshot();
    CRUCIBLE_TEST_ASSERT(kTest, next.range() == range);
    CRUCIBLE_TEST_ASSERT(kTest, pages.read(3) == 33);
    // No snapshot takes a fault here, so the end opened the page that nobody wrote.
    pages.write(2, 30);
    CRUCIBLE_TEST_ASSERT(kTest, opened.load_acquire() == 1);
    // The next snapshot takes the right of the first one, and it keeps the bytes of its own time.
    begin_snapshot(std::move(next));
    pages.write(3, 34);
    rewind_held();
    CRUCIBLE_TEST_ASSERT(kTest, pages.read(3) == 33 && pages.read(2) == 30);
    ::fixy::check::pass(kTest, "  the range keeps its bytes after the end of a snapshot\n");
    return end_snapshot();
}

// The list takes the snapshot by a move, and then the object from before ends with no effect on
// the range.
[[nodiscard]] RangeRight test_a_moved_snapshot_rewinds_nothing(RangeRight right) {
    pages.write(1, 50);
    {
        RangeSnapshot first = take_snapshot(std::move(right));
        hold(std::move(first));
    }
    pages.write(1, 51);
    CRUCIBLE_TEST_ASSERT(kTest, opened.load_acquire() == 1);
    rewind_held();
    CRUCIBLE_TEST_ASSERT(kTest, pages.read(1) == 50);
    ::fixy::check::pass(kTest, "  a move takes the right to rewind with it\n");
    return end_snapshot();
}

[[nodiscard]] RangeRight test_a_different_fault_opens_no_page(RangeRight right) {
    std::uint64_t const first = static_cast<std::uint64_t>(right.range().first);
    begin_snapshot(std::move(right));
    for (RangeSnapshot const& kept : held) {
        CRUCIBLE_TEST_ASSERT(kTest, !kept.admit_write(RangeAddress{first - 1}));
        CRUCIBLE_TEST_ASSERT(kTest, !kept.admit_write(RangeAddress{first + sizeof(Pages)}));
        CRUCIBLE_TEST_ASSERT(kTest, kept.admit_write(RangeAddress{first + sizeof(Pages) - 1}));
        CRUCIBLE_TEST_ASSERT(kTest, !kept.admit_write(RangeAddress{first + sizeof(Pages) - 1}));
    }
    ::fixy::check::pass(kTest, "  an address outside of the range and an open page have a different fault\n");
    return end_snapshot();
}

// The one right to the pages is out, so a second call of its mint ends the process.  Another
// object gives its own right.
void test_an_object_gives_one_right(PageRange range) {
    RangeRight other = snapshot::mint_range_right<^^other_pages>(kTest);
    CRUCIBLE_TEST_ASSERT(kTest, other.range().size == range.size && other.range().first != range.first);
    ::foundation::linear::drop(std::move(other));
    ::fixy::check::expect_dies(
        kTest, []() noexcept { ::foundation::linear::drop(snapshot::mint_range_right<^^pages>(kTest)); },
        "an object gives the right to its range one time");
    ::fixy::check::pass(kTest, "  a second right to one object ends the process\n");
}

void test_the_door_refuses_a_wrong_range(std::uint64_t first) {
    expect_refused(range_from(first + 1, kPage), SnapshotStep::range, Errno::einval);
    expect_refused(range_from(first, 0), SnapshotStep::range, Errno::einval);
    expect_refused(range_from(first, kPage + 1), SnapshotStep::range, Errno::einval);
    expect_refused(range_from(~std::uint64_t{0} - kPage + 1, 2 * kPage), SnapshotStep::range, Errno::einval);
    // Each address of a program lies in this range, also the one of the frame of the
    // mint.  A door that takes such a range fails at its first page, which has no map.
    expect_refused(range_from(kPage, std::size_t{1} << 63U), SnapshotStep::range, Errno::einval);
    // No process has a map in the first pages, so the kernel has no right to change.
    expect_refused(range_from(0, kPage), SnapshotStep::protect, Errno::enomem);
    ::fixy::check::pass(kTest, "  the door refuses a wrong range and names the step\n");
}

}  // namespace

int main() {
    RangeRight right = snapshot::mint_range_right<^^pages>(kTest);
    test_an_object_gives_one_right(right.range());
    os::KernelSignalAction const before = put_on_fault(os::signal_action_of(
        open_page_of_write, static_cast<std::uint64_t>(os::SignalFlag::no_defer), os::SignalMask::empty()));
    // Each part takes the right to the pages from the part before it.
    RangeRight second = test_a_rewind_puts_each_changed_page_back(std::move(right));
    RangeRight third = test_a_second_keep_takes_the_present_bytes(std::move(second));
    RangeRight fourth = test_the_range_keeps_its_bytes_after_the_end(std::move(third));
    RangeRight fifth = test_a_moved_snapshot_rewinds_nothing(std::move(fourth));
    RangeRight last = test_a_different_fault_opens_no_page(std::move(fifth));
    test_the_door_refuses_a_wrong_range(static_cast<std::uint64_t>(last.range().first));
    ::foundation::linear::drop(std::move(last));
    static_cast<void>(put_on_fault(before));
    return 0;
}
