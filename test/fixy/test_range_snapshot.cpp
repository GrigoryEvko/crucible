// Tests of the snapshot door of fixy/os/RangeSnapshot.h.
//
// A rewind puts back each byte of a page that a write changed, again after each
// write, and it leaves a page that nobody wrote as it is.  The mint refuses a
// range that is no run of whole pages and a range with its own frame, with no
// call of the kernel.  It gives the error of the kernel for a range with no map.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/RangeSnapshot.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/Errno.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace {

namespace snapshot = ::fixy::snapshot;
using ::foundation::os::Errno;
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

[[nodiscard]] RangeSnapshot take_snapshot() noexcept {
    return snapshot::mint_range_snapshot(kTest, snapshot::range_of_object(pages))
        .match([](RangeSnapshot taken) noexcept { return taken; },
               [](snapshot::SnapshotRefusal) noexcept -> RangeSnapshot {
                   ::fixy::fatal("the door refused the pages of the test");
               });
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
    RangeSnapshot const kept = take_snapshot();
    CRUCIBLE_TEST_ASSERT(kTest, kept.range() == snapshot::range_of_object(pages));
    CRUCIBLE_TEST_ASSERT(kTest, pages.read(0) == 10 && pages.read(1) == 11 && pages.read(2) == 12);
    // Two rounds, because the first rewind must leave the snapshot whole.
    for (std::uint8_t const round : ::fixy::FixedArray<std::uint8_t, 2>{100, 200}) {
        pages.write(0, round);
        pages.write(2, round);
        CRUCIBLE_TEST_ASSERT(kTest, pages.read(0) == round && pages.read(2) == round);
        CRUCIBLE_TEST_ASSERT(kTest, kept.rewind().is_ok());
        CRUCIBLE_TEST_ASSERT(kTest, pages.read(0) == 10 && pages.read(2) == 12);
        // Page 1 has its first value, and nobody wrote page 3.
        CRUCIBLE_TEST_ASSERT(kTest, pages.read(1) == 11 && pages.read(3) == 0);
    }
    ::fixy::check::pass(kTest, "  a rewind puts each changed page back, two times\n");
}

void test_the_range_keeps_its_bytes_after_the_end() {
    {
        RangeSnapshot const kept = take_snapshot();
        pages.write(3, 33);
    }
    CRUCIBLE_TEST_ASSERT(kTest, pages.read(3) == 33);
    // The next snapshot keeps the bytes of its own time.
    RangeSnapshot const next = take_snapshot();
    pages.write(3, 34);
    CRUCIBLE_TEST_ASSERT(kTest, next.rewind().is_ok());
    CRUCIBLE_TEST_ASSERT(kTest, pages.read(3) == 33);
    ::fixy::check::pass(kTest, "  the range keeps its bytes after the end of a snapshot\n");
}

void test_a_moved_snapshot_rewinds_nothing() {
    pages.write(1, 50);
    RangeSnapshot first = take_snapshot();
    RangeSnapshot const second = std::move(first);
    pages.write(1, 51);
    CRUCIBLE_TEST_ASSERT(kTest, second.rewind().is_ok());
    CRUCIBLE_TEST_ASSERT(kTest, pages.read(1) == 50);
    ::fixy::check::pass(kTest, "  a move takes the right to rewind with it\n");
}

void test_the_door_refuses_a_wrong_range() {
    std::uint64_t const first = address_of_pages();
    expect_refused(range_from(first + 1, kPage), SnapshotStep::range, Errno::einval);
    expect_refused(range_from(first, 0), SnapshotStep::range, Errno::einval);
    expect_refused(range_from(first, kPage + 1), SnapshotStep::range, Errno::einval);
    expect_refused(range_from(~std::uint64_t{0} - kPage + 1, 2 * kPage), SnapshotStep::range, Errno::einval);
    // Each address of a program lies in this range, also the one of the frame of the
    // mint.  A door that takes such a range fails at the copy of its first page, which has
    // no map.
    expect_refused(range_from(kPage, std::size_t{1} << 63U), SnapshotStep::range, Errno::einval);
    // No process has a map in the first pages, so the copy cannot read them.
    expect_refused(range_from(0, kPage), SnapshotStep::copy, Errno::efault);
    ::fixy::check::pass(kTest, "  the door refuses a wrong range and names the step\n");
}

}  // namespace

int main() {
    test_a_rewind_puts_each_changed_page_back();
    test_the_range_keeps_its_bytes_after_the_end();
    test_a_moved_snapshot_rewinds_nothing();
    test_the_door_refuses_a_wrong_range();
    return 0;
}
