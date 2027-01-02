// The compile-time checks of foundation/alloc/BlockHabit.h.

#include <foundation/alloc/BlockHabit.h>

#include <foundation/core/Atomic.h>

#include <cstdint>
#include <type_traits>

namespace foundation::alloc {

// A cell holds each of the two as its own bits, and memory that reads zero holds an unknown habit and a due question.
static_assert(core::detail::AtomicBitsValue<BlockHabit> && sizeof(BlockHabit) == sizeof(std::uint16_t));
static_assert(core::detail::AtomicBitsValue<QuestionWait> && sizeof(QuestionWait) == sizeof(std::uint32_t));
static_assert(!BlockHabit{}.is_known() && BlockHabit{}.fills_blocks() && QuestionWait{}.is_due(BlockHabit{}));
static_assert(__builtin_bit_cast(std::uint16_t, BlockHabit{}) == 0);
static_assert(__builtin_bit_cast(std::uint32_t, QuestionWait{}) == 0);

// Only an answer makes a known habit or a wait.
static_assert(!std::is_constructible_v<BlockHabit, std::uint16_t>
              && !std::is_constructible_v<QuestionWait, std::uint32_t>);

// The places of the shortest block stand in it, one behind the other.
static_assert(granule_of_place(0, 32) == 1 && granule_of_place(kEmptiest - 1, 32) < 32);
static_assert([] {
    for (std::uint32_t place = 1; place < kEmptiest; ++place)
        if (granule_of_place(place, 32) <= granule_of_place(place - 1, 32)) return false;
    return true;
}());

}  // namespace foundation::alloc
