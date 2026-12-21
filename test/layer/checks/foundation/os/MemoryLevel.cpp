// The compile-time checks of foundation/os/MemoryLevel.h.

#include <foundation/os/MemoryLevel.h>

#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace foundation::os {

// A line is 64 bytes at an address that is a multiple of 64, so each store
// of a run writes one whole line at an address that a store past the caches
// takes.  A line copies as a plain value.
static_assert(sizeof(MemoryLine) == 64);
static_assert(alignof(MemoryLine) == 64);
static_assert(std::is_trivially_copyable_v<MemoryLine>);

// The count of the words of a line that hold a word.
[[nodiscard]] consteval std::size_t count_of_words_for_check(MemoryLine const& line, std::uint64_t word) {
    std::size_t count = 0;
    for (std::uint64_t const held : line.words()) {
        count += held == word ? 1 : 0;
    }
    return count;
}

// A line of one word holds that word in each of its eight words, and the
// empty line holds eight zero words.
static_assert(count_of_words_for_check(MemoryLine{0x0123456789ABCDEFULL}, 0x0123456789ABCDEFULL) == 8);
static_assert(count_of_words_for_check(MemoryLine{}, 0) == 8);

// A run neither copies nor moves, so its end fences its stores in the scope
// that holds it.
static_assert(!std::is_copy_constructible_v<PastCacheStores>);
static_assert(!std::is_move_constructible_v<PastCacheStores>);
static_assert(!std::is_copy_assignable_v<PastCacheStores>);
static_assert(!std::is_move_assignable_v<PastCacheStores>);

}  // namespace foundation::os
