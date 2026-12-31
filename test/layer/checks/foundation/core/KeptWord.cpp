// The compile-time checks of foundation/core/KeptWord.h.

#include <foundation/core/KeptWord.h>

#include <foundation/Transfer.h>

#include <cstdint>
#include <type_traits>

namespace foundation::core {

namespace detail::kept_word_checks {

struct[[= ::foundation::brand::arena_family_brand{}]] KernelTag final {};

struct Plain final {
    std::uint64_t word = 0;
};
class Table final {};

using Word = KeptWord<Plain const, KernelTag, Table>;

// A word of a table is one word, and its end gives the share back.
static_assert(sizeof(Word) == sizeof(void*) && alignof(Word) == alignof(void*));
static_assert(std::is_nothrow_default_constructible_v<Word> && !std::is_trivially_destructible_v<Word>);
static_assert(!std::is_copy_constructible_v<Word> && !std::is_move_constructible_v<Word>);
static_assert(sizeof(ReplacedShares) == sizeof(void*) && !std::is_move_constructible_v<ReplacedShares>);

// Each thread can publish, replace and read.
static_assert(::foundation::transfer::Synchronized<Word> && ::foundation::transfer::Synchronized<ReplacedShares>);

// Only the authority builds the key of a replace, and no code keeps one.
static_assert(!std::is_default_constructible_v<kept_word_key<Table>>);
static_assert(!std::is_copy_constructible_v<kept_word_key<Table>> && !std::is_copy_assignable_v<kept_word_key<Table>>);

}  // namespace detail::kept_word_checks

}  // namespace foundation::core
