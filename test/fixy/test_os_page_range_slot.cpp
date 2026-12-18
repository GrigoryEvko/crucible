// The slot of a page range of fixy/os/Pages.h.
//
//   - A free slot takes one range, gives it back with its label, and drops it
//     at the empty of its generation.  A second fill of a live slot gives no
//     generation, and an empty of a stale generation changes nothing.
//   - A new fill gives a new generation, so the generation of an earlier range
//     empties nothing.
//   - Readers and one writer run at one time.  The writer fills the slot with
//     a short range and a long range in turn.  Each reading is the range and
//     the label of one fill: the start of the short range with the length and
//     the label of the short range, or the same for the long range.  Under
//     ThreadSanitizer, a missing order of the slot is a race of its words.

#include <fixy/os/Pages.h>

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/Transfer.h>
#include <foundation/core/Atomic.h>
#include <foundation/effects/Effect.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace {

using ::fixy::TestRunnerCtx;
using ::fixy::check::pass;
using ::fixy::pages::PageRange;

// The label of a range of the cases: which of the two ranges a fill stored.
enum class RangeKind : std::uint8_t {
    short_range,
    long_range,
};

using Slot = ::fixy::pages::PageRangeSlot<RangeKind>;
using Reading = ::fixy::pages::PageRangeReading<RangeKind>;

// Each part of a slot is an atomic cell, so two threads can fill, empty and
// read one slot at the same time, and a body of a thread borrows it.
static_assert(::foundation::transfer::Synchronized<Slot>);

// The turns of the writer of the race, and its readers.
inline constexpr std::uint32_t kRaceTurns = 20000;
inline constexpr std::size_t kReaders = 4;

// The bytes of the short and the long range.
inline constexpr std::size_t kShortBytes = 64;
inline constexpr std::size_t kLongBytes = 4096;

// True when the reading holds range with the length and the label of kind.
[[nodiscard]] bool is_reading_of(Reading const& reading, PageRange const& range, RangeKind kind) noexcept {
    return reading.range.has_same_start(range) && reading.range.size() == range.size() && reading.label == kind;
}

void a_free_slot_fills_reads_and_empties(TestRunnerCtx const& test) {
    alignas(64)::fixy::FixedArray<std::byte, 8192> buffer{};
    PageRange const range = ::fixy::pages::storage_of(buffer.view());
    Slot slot{};
    CRUCIBLE_TEST_ASSERT(test, slot.read().is_none());
    CRUCIBLE_TEST_ASSERT(test, slot.live_generation().is_none());

    Slot::generation_type const first = slot.try_fill(range, RangeKind::long_range).expect("a free slot fills");
    CRUCIBLE_TEST_ASSERT(test, slot.read().is_some_and([&range](Reading const& reading) noexcept {
        return is_reading_of(reading, range, RangeKind::long_range);
    }));
    CRUCIBLE_TEST_ASSERT(test, slot.live_generation().is_some());
    CRUCIBLE_TEST_ASSERT(test, slot.try_fill(range, RangeKind::short_range).is_none());

    CRUCIBLE_TEST_ASSERT(test, slot.try_empty(first));
    CRUCIBLE_TEST_ASSERT(test, slot.read().is_none());
    CRUCIBLE_TEST_ASSERT(test, !slot.try_empty(first));

    Slot::generation_type const second = slot.try_fill(range, RangeKind::short_range).expect("a free slot fills");
    CRUCIBLE_TEST_ASSERT(test, second.raw() != first.raw());
    CRUCIBLE_TEST_ASSERT(test, !slot.try_empty(first));
    CRUCIBLE_TEST_ASSERT(test, slot.read().is_some_and([&range](Reading const& reading) noexcept {
        return is_reading_of(reading, range, RangeKind::short_range);
    }));
    CRUCIBLE_TEST_ASSERT(test, slot.try_empty(second));

    // An empty by the range drops only a fill of the same start and length.
    PageRange const window = ::fixy::pages::storage_of(buffer.view().window(0, 64).expect("the window fits"));
    Slot::generation_type const third = slot.try_fill(range, RangeKind::long_range).expect("a free slot fills");
    CRUCIBLE_TEST_ASSERT(test, !slot.try_empty_range(window));
    CRUCIBLE_TEST_ASSERT(test, slot.try_empty_range(range));
    CRUCIBLE_TEST_ASSERT(test, slot.read().is_none());
    CRUCIBLE_TEST_ASSERT(test, !slot.try_empty_range(range));
    CRUCIBLE_TEST_ASSERT(test, !slot.try_empty(third));
    pass(test, "  a_free_slot_fills_reads_and_empties: PASSED\n");
}

// Readers and one writer at one time.  A reader counts each reading that is
// not the reading of one fill, and the count of its readings.  The writer
// counts its fills.
template <std::size_t... Readers>
void readers_see_the_range_of_one_fill(TestRunnerCtx const& test, std::index_sequence<Readers...> /*readers*/) {
    alignas(64)::fixy::FixedArray<std::byte, 8192> buffer{};
    ::fixy::View<std::byte const> const bytes = buffer.view();
    PageRange const short_range = ::fixy::pages::storage_of(bytes.window(0, kShortBytes).expect("the window fits"));
    PageRange const long_range = ::fixy::pages::storage_of(bytes.window(4096, kLongBytes).expect("the window fits"));
    Slot slot{};
    ::fixy::Atomic<bool> is_written{false};
    ::fixy::Atomic<std::uint64_t> torn{0};
    ::fixy::Atomic<std::uint64_t> readings{0};

    auto const reader = [&slot, &is_written, &torn, &readings, short_range, long_range] noexcept {
        std::uint64_t own_torn = 0;
        std::uint64_t own_readings = 0;
        while (!is_written.load_acquire()) {
            for (Reading const& reading : slot.read()) {
                ++own_readings;
                bool const is_whole = is_reading_of(reading, short_range, RangeKind::short_range)
                                   || is_reading_of(reading, long_range, RangeKind::long_range);
                if (!is_whole) ++own_torn;
            }
        }
        static_cast<void>(torn.fetch_add_acq_rel(own_torn));
        static_cast<void>(readings.fetch_add_acq_rel(own_readings));
    };
    auto const writer = [&slot, &is_written, short_range, long_range] noexcept {
        std::uint64_t fills = 0;
        for (std::uint32_t turn = 0; turn < kRaceTurns; ++turn) {
            bool const is_short = (turn & 1U) == 0;
            PageRange const range = is_short ? short_range : long_range;
            RangeKind const kind = is_short ? RangeKind::short_range : RangeKind::long_range;
            for (Slot::generation_type const generation : slot.try_fill(range, kind)) {
                ++fills;
                static_cast<void>(slot.try_empty(generation));
            }
        }
        is_written.store_release(true);
        return fills;
    };
    ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
    auto values = ::fixy::thread::run_joined(bg, ::fixy::thread::ThreadOptions{},
                                             (static_cast<void>(Readers), auto{reader})..., auto{writer})
                      .expect("the host starts the threads of the test");
    std::uint64_t const fills = values.at(::fixy::index<kReaders>());
    CRUCIBLE_TEST_ASSERT(test, fills == kRaceTurns);
    CRUCIBLE_TEST_ASSERT(test, torn.load_acquire() == 0);
    pass(test, "  readers_see_the_range_of_one_fill: PASSED with {} fills and {} readings\n", fills,
         readings.load_acquire());
}

}  // namespace

int main() {
    TestRunnerCtx const test{::foundation::effects::testing::test()};
    a_free_slot_fills_reads_and_empties(test);
    readers_see_the_range_of_one_fill(test, std::make_index_sequence<kReaders>{});
    pass(test, "test_os_page_range_slot: PASSED\n");
    return 0;
}
