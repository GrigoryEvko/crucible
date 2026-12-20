// The run-time path of the slot counts of foundation/alloc/Layout.h.
//
// The door check takes a number that the optimizer does not see, and gives a
// count only for 1 to the most slots of the layout.  The layout of each
// count is the layout that the door of the run time gives for the same
// array, rounded up to the alignment of the count, at each bound.  An Option
// of a count keeps its count through a copy and a move.  The check file of
// the header holds the same facts at compile time.

#include <foundation/alloc/Layout.h>
#include <foundation/core/Array.h>

#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <foundation/effects/Effect.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace {

namespace alloc = ::foundation::alloc;

using ::fixy::TestRunnerCtx;
using ::foundation::core::ElementCount;
using Words = alloc::SlotCount<std::uint64_t>;
using Lines = alloc::BlockBytes<64>;

// The number value, through a call that the optimizer does not see into, so
// each check runs at run time.
[[gnu::noipa]] std::size_t opaque(std::size_t value) noexcept { return value; }

// The count of raw words at run time, or 0 for none.
[[nodiscard, gnu::noinline]] std::size_t checked_words(std::size_t raw) noexcept {
    for (Words const count : Words::check(opaque(raw))) {
        return count.raw();
    }
    return 0;
}

// The bytes of the layout of raw bytes at an alignment of 64, through a slot
// count, or 0 for no count.
[[nodiscard, gnu::noinline]] std::size_t line_layout_bytes(std::size_t raw) noexcept {
    for (Lines const count : Lines::check(opaque(raw))) {
        return alloc::Layout::of_slots(count).bytes().raw();
    }
    return 0;
}

// The door refuses zero and each count past the bound, and keeps each count
// between.  Complexity: O(1) checks for each bound.
void test_check_keeps_the_bound(TestRunnerCtx const& test) {
    CRUCIBLE_TEST_ASSERT(test, checked_words(0) == 0);
    CRUCIBLE_TEST_ASSERT(test, checked_words(1) == 1);
    CRUCIBLE_TEST_ASSERT(test, checked_words(4096) == 4096);
    CRUCIBLE_TEST_ASSERT(test, checked_words(Words::kMostSlots) == Words::kMostSlots);
    CRUCIBLE_TEST_ASSERT(test, checked_words(Words::kMostSlots + 1) == 0);
    CRUCIBLE_TEST_ASSERT(test, checked_words(~std::size_t{0}) == 0);
    CRUCIBLE_TEST_ASSERT(test, checked_words(alloc::kMaxBlockBytes) == 0);
}

// The layout of a count of bytes at 64 is the bytes rounded up to 64, at each
// count from 1 to 4096 and at the bound.  Each such layout is the layout that
// mint_layout gives for the rounded bytes.  Complexity: O(4096).
void test_layout_of_each_count(TestRunnerCtx const& test) {
    std::size_t mismatches = 0;
    for (std::size_t raw = 1; raw <= 4096; ++raw) {
        std::size_t const rounded = (raw + 63) & ~std::size_t{63};
        if (line_layout_bytes(raw) != rounded) ++mismatches;
        alloc::Layout const reference =
            alloc::mint_layout(::foundation::core::ByteCount{rounded}, alloc::Alignment{64}).expect("a line layout");
        alloc::Layout const counted = alloc::Layout::of_slots(Lines::check(opaque(raw)).expect("a count of bytes"));
        if (!(counted == reference)) ++mismatches;
    }
    CRUCIBLE_TEST_ASSERT(test, mismatches == 0);
    CRUCIBLE_TEST_ASSERT(test, line_layout_bytes(Lines::kMostSlots) == alloc::kMaxBlockBytes - 64);
    CRUCIBLE_TEST_ASSERT(test, line_layout_bytes(Lines::kMostSlots + 1) == 0);
}

// The layout of a count of words is the layout of the array of the same
// count.  Complexity: O(1) for each count.
void test_layout_of_words_is_the_array(TestRunnerCtx const& test) {
    ::foundation::core::FixedArray<std::size_t, 4> const counts{std::size_t{1}, std::size_t{3}, std::size_t{1} << 20,
                                                                Words::kMostSlots};
    for (std::size_t const raw : counts) {
        alloc::Layout const counted = alloc::Layout::of_slots(Words::check(opaque(raw)).expect("a count of words"));
        alloc::Layout const array =
            alloc::Layout::of_array<std::uint64_t>(ElementCount{raw}).expect("an array of words");
        CRUCIBLE_TEST_ASSERT(test, counted == array);
    }
}

// An Option of a count holds the count through a copy and a move, and the
// empty Option holds none.
void test_option_keeps_the_count(TestRunnerCtx const& test) {
    ::foundation::core::Option<Words> const held = Words::check(opaque(17));
    ::foundation::core::Option<Words> copied = held;
    ::foundation::core::Option<Words> moved = std::move(copied);
    CRUCIBLE_TEST_ASSERT(test, held.is_some() && moved.is_some());
    CRUCIBLE_TEST_ASSERT(test, std::move(moved).expect("a moved count").raw() == 17);
    CRUCIBLE_TEST_ASSERT(test, Words::check(opaque(0)).is_none());
}

}  // namespace

int main() {
    TestRunnerCtx const test{::foundation::effects::testing::test()};
    test_check_keeps_the_bound(test);
    test_layout_of_each_count(test);
    test_layout_of_words_is_the_array(test);
    test_option_keeps_the_count(test);
    return 0;
}
