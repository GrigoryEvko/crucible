// Tests of the snapshot door of fixy/os/RangeSnapshot.h.
//
// A rewind puts back each byte of a page that a write changed, again after each
// write, and it leaves a page that nobody wrote as it is.  The first write to a
// page makes one fault, and no later write makes one.  A second keep() takes the
// present bytes.  The end of a snapshot opens the range.  The mint refuses a
// range that is no run of whole pages and a range with its own frame, with no
// call of the kernel.  It gives the error of the kernel for a range with no map.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/RangeSnapshot.h>
#include <fixy/os/SignalTesting.h>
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

[[nodiscard]] PageRange range_from(std::uint64_t first, std::size_t size) noexcept {
    return PageRange{.first = RangeAddress{first}, .size = ::fixy::ByteCount{size}};
}
[[nodiscard]] std::uint64_t address_of_pages() noexcept {
    return static_cast<std::uint64_t>(snapshot::range_of_object(pages).first);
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

[[nodiscard]] RangeSnapshot take_snapshot() noexcept {
    return snapshot::mint_range_snapshot(kTest, snapshot::range_of_object(pages))
        .match([](RangeSnapshot taken) noexcept { return taken; },
               [](snapshot::SnapshotRefusal) noexcept -> RangeSnapshot {
                   ::fixy::fatal("the door refused the pages of the test");
               });
}

void end_snapshot() noexcept {
    if (held.size() != 0) held.take_last().expect("the test above found a snapshot").open_range();
}
// Puts the snapshot into the place where the handler finds it, and then closes the range.
void hold(RangeSnapshot taken) noexcept {
    opened.store_release(0);
    static_cast<void>(held.append(std::move(taken)).ok().expect("the list has room for one snapshot"));
    for (RangeSnapshot const& kept : held)
        kept.keep();
}
// Takes the snapshot of the next part of the test, after the end of the one before.
void begin_snapshot() noexcept {
    end_snapshot();
    hold(take_snapshot());
}
void rewind_held() noexcept {
    for (RangeSnapshot const& kept : held)
        kept.rewind();
}

void expect_refused(PageRange range, SnapshotStep step, Errno error) noexcept {
    snapshot::mint_range_snapshot(kTest, range)
        .match([](RangeSnapshot) noexcept { ::fixy::fatal("the door took a snapshot of a wrong range"); },
               [&](snapshot::SnapshotRefusal refusal) noexcept {
                   CRUCIBLE_TEST_ASSERT(kTest, refusal.step == step);
                   CRUCIBLE_TEST_ASSERT(kTest, refusal.error == error);
               });
}

void test_a_rewind_puts_each_changed_page_back() {
    pages.write(0, 10);
    pages.write(1, 11);
    pages.write(2, 12);
    begin_snapshot();
    for (RangeSnapshot const& kept : held)
        CRUCIBLE_TEST_ASSERT(kTest, kept.range() == snapshot::range_of_object(pages));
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
}

void test_a_second_keep_takes_the_present_bytes() {
    end_snapshot();
    pages.write(0, 20);
    pages.write(1, 21);
    begin_snapshot();
    pages.write(0, 22);
    for (RangeSnapshot const& kept : held)
        kept.keep();
    pages.write(0, 23);
    pages.write(1, 24);
    rewind_held();
    // The write to page 1 came after the second keep(), and the first one to page 0 was before it.
    CRUCIBLE_TEST_ASSERT(kTest, pages.read(0) == 22 && pages.read(1) == 21);
    ::fixy::check::pass(kTest, "  a second keep takes the present bytes\n");
}

void test_the_range_keeps_its_bytes_after_the_end() {
    begin_snapshot();
    pages.write(3, 33);
    CRUCIBLE_TEST_ASSERT(kTest, opened.load_acquire() == 1);
    end_snapshot();
    CRUCIBLE_TEST_ASSERT(kTest, pages.read(3) == 33);
    // No snapshot takes a fault here, so the end opened the page that nobody wrote.
    pages.write(2, 30);
    CRUCIBLE_TEST_ASSERT(kTest, opened.load_acquire() == 1);
    // The next snapshot keeps the bytes of its own time.
    begin_snapshot();
    pages.write(3, 34);
    rewind_held();
    CRUCIBLE_TEST_ASSERT(kTest, pages.read(3) == 33 && pages.read(2) == 30);
    ::fixy::check::pass(kTest, "  the range keeps its bytes after the end of a snapshot\n");
}

// The list takes the snapshot by a move, and then the object from before ends with no effect on
// the range.
void test_a_moved_snapshot_rewinds_nothing() {
    end_snapshot();
    pages.write(1, 50);
    {
        RangeSnapshot first = take_snapshot();
        hold(std::move(first));
    }
    pages.write(1, 51);
    CRUCIBLE_TEST_ASSERT(kTest, opened.load_acquire() == 1);
    rewind_held();
    CRUCIBLE_TEST_ASSERT(kTest, pages.read(1) == 50);
    ::fixy::check::pass(kTest, "  a move takes the right to rewind with it\n");
}

void test_a_different_fault_opens_no_page() {
    begin_snapshot();
    std::uint64_t const first = address_of_pages();
    for (RangeSnapshot const& kept : held) {
        CRUCIBLE_TEST_ASSERT(kTest, !kept.admit_write(RangeAddress{first - 1}));
        CRUCIBLE_TEST_ASSERT(kTest, !kept.admit_write(RangeAddress{first + sizeof(Pages)}));
        CRUCIBLE_TEST_ASSERT(kTest, kept.admit_write(RangeAddress{first + sizeof(Pages) - 1}));
        CRUCIBLE_TEST_ASSERT(kTest, !kept.admit_write(RangeAddress{first + sizeof(Pages) - 1}));
    }
    ::fixy::check::pass(kTest, "  an address outside of the range and an open page have a different fault\n");
}

void test_the_door_refuses_a_wrong_range() {
    end_snapshot();
    std::uint64_t const first = address_of_pages();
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
    os::KernelSignalAction const before = put_on_fault(os::signal_action_of(
        open_page_of_write, static_cast<std::uint64_t>(os::SignalFlag::no_defer), os::SignalMask::empty()));
    test_a_rewind_puts_each_changed_page_back();
    test_a_second_keep_takes_the_present_bytes();
    test_the_range_keeps_its_bytes_after_the_end();
    test_a_moved_snapshot_rewinds_nothing();
    test_a_different_fault_opens_no_page();
    test_the_door_refuses_a_wrong_range();
    static_cast<void>(put_on_fault(before));
    return 0;
}
