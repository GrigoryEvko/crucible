// The compile-time checks of foundation/core/Generation.h.

#include <foundation/core/Generation.h>

#include <foundation/core/Domain.h>
#include <foundation/core/Verbs.h>

#include <concepts>
#include <cstdint>
#include <type_traits>

namespace foundation::core::detail::generation_checks {

using Slot8 = SlotGeneration<std::uint8_t>;
using Free8 = FreeGeneration<std::uint8_t>;
using Live8 = LiveGeneration<std::uint8_t>;
using Slot16 = SlotGeneration<std::uint16_t>;
using Live16 = LiveGeneration<std::uint16_t>;
using Slot32 = SlotGeneration<std::uint32_t>;
using Free32 = FreeGeneration<std::uint32_t>;
using Live32 = LiveGeneration<std::uint32_t>;

// The word of a generation has 8, 16 or 32 bits and no sign.
static_assert(GenerationWord<std::uint8_t> && GenerationWord<std::uint16_t> && GenerationWord<std::uint32_t>);
static_assert(!GenerationWord<std::uint64_t> && !GenerationWord<int> && !GenerationWord<bool>);

// Each of the three types is its word, and its copy is the copy of its bytes.
// The byte seal makes the assignment user-provided, so a generation is not
// trivially copyable, and std::bit_cast builds none from bytes.
static_assert(sizeof(Slot8) == 1 && sizeof(Free8) == 1 && sizeof(Live8) == 1);
static_assert(sizeof(Slot16) == 2 && sizeof(Live16) == 2);
static_assert(sizeof(Slot32) == 4 && sizeof(Free32) == 4 && sizeof(Live32) == 4);
static_assert(TrivialCopyShape<Slot32> && TrivialCopyShape<Free32> && TrivialCopyShape<Live32>);
static_assert(!std::is_trivially_copyable_v<Slot32> && !std::is_trivially_copyable_v<Free32>
              && !std::is_trivially_copyable_v<Live32>);

// The retired word is the largest even word.
static_assert(retired_generation_word<std::uint8_t> == 254 && retired_generation_word<std::uint16_t> == 65534);
static_assert(retired_generation_word<std::uint32_t> == 0xFFFFFFFEu);

// A slot that no value took is free with the word zero.  A live generation
// has no default value.  No word and no number builds one of the three, none
// of them converts to a word, and no one of them converts to a second one.
static_assert(Slot8{}.is_free() && !Slot8{}.is_live() && !Slot8{}.is_retired() && Slot8{}.raw() == 0);
static_assert(Free8{}.raw() == 0 && Free8{}.state() == Slot8{});
static_assert(std::is_default_constructible_v<Slot32> && std::is_default_constructible_v<Free32>
              && !std::is_default_constructible_v<Live32>);
static_assert(!std::is_constructible_v<Slot32, std::uint32_t> && !std::is_constructible_v<Free32, std::uint32_t>
              && !std::is_constructible_v<Live32, std::uint32_t>);
static_assert(!std::is_convertible_v<Slot32, std::uint32_t> && !std::is_convertible_v<Live32, std::uint32_t>);
static_assert(!std::is_constructible_v<Live32, Free32> && !std::is_constructible_v<Live32, Slot32>
              && !std::is_constructible_v<Free32, Live32> && !std::is_constructible_v<Free32, Slot32>
              && !std::is_constructible_v<Slot32, Live32> && !std::is_constructible_v<Slot32, Free32>);
static_assert(!std::is_constructible_v<Live32, Live8> && !std::is_constructible_v<Slot32, Slot8>);

// Only a free generation has the start, and only a live generation has the
// end.  The state of a slot has neither, and no one of the three has
// arithmetic.
template <class Generation>
concept Starts = requires(Generation generation) { generation.started(); };
template <class Generation>
concept Ends = requires(Generation generation) {
    generation.ended();
    generation.freed();
};
template <class Generation>
concept Adds =
    requires(Generation generation) { generation + generation; } || requires(Generation generation) { ++generation; };
static_assert(Starts<Free8> && !Starts<Live8> && !Starts<Slot8>);
static_assert(Ends<Live8> && !Ends<Free8> && !Ends<Slot8>);
static_assert(!Adds<Free8> && !Adds<Live8> && !Adds<Slot8> && Adds<std::uint8_t>);
static_assert(std::same_as<decltype(Free8{}.started()), Live8>);
static_assert(std::same_as<decltype(Free8{}.started().ended()), Slot8>);
static_assert(std::same_as<decltype(Free8{}.started().freed()), Option<Free8>>);

// The start gives one more, an odd word, and the end gives one more, an even
// word.  The first value of a slot has the generation 1.
static_assert(Free8{}.started().raw() == 1 && Free8{}.started().state().is_live());
static_assert(Free8{}.started().ended().raw() == 2 && Free8{}.started().ended().is_free());
static_assert(Free8{}.started().freed().is_some_and([](Free8 free) noexcept {
    return free.raw() == 2 && free.started().raw() == 3;
}));

// The end of the largest live generation retires the slot: the state is the
// largest even word, and the end gives no free generation.  The live
// generation before it gives a free generation.
static_assert(Slot8::of_own_word(253).live_of_own_slot().ended().is_retired());
static_assert(Slot8::of_own_word(253).live_of_own_slot().ended().raw() == 254);
static_assert(Slot8::of_own_word(253).live_of_own_slot().freed().is_none());
static_assert(Slot8::of_own_word(251).live_of_own_slot().freed().is_some_and([](Free8 free) noexcept {
    return free.raw() == 252 && free.started().raw() == 253;
}));
static_assert(Slot16::of_own_word(65533).live_of_own_slot().ended().is_retired()
              && Slot16::of_own_word(65533).live_of_own_slot().freed().is_none()
              && Slot16::of_own_word(65531).live_of_own_slot().freed().is_some());
static_assert(Slot32::of_own_word(0xFFFFFFFDu).live_of_own_slot().ended().is_retired()
              && Slot32::of_own_word(0xFFFFFFFDu).live_of_own_slot().ended().raw() == 0xFFFFFFFEu
              && Slot32::of_own_word(0xFFFFFFFDu).live_of_own_slot().freed().is_none()
              && Slot32::of_own_word(0xFFFFFFFBu).live_of_own_slot().freed().is_some());

// A retired generation is not live and not free, and no check door gives a
// generation for it.  A free slot gives its free generation and no live one,
// and a live slot gives its live generation and no free one.
static_assert(Slot8::of_own_word(254).is_retired() && !Slot8::of_own_word(254).is_live()
              && !Slot8::of_own_word(254).is_free());
static_assert(Slot8::of_own_word(254).try_free().is_none() && Slot8::of_own_word(254).try_live().is_none());
static_assert(Slot8::of_own_word(4).try_free().is_some_and([](Free8 free) noexcept { return free.raw() == 4; })
              && Slot8::of_own_word(4).try_live().is_none());
static_assert(Slot8::of_own_word(5).try_live().is_some_and([](Live8 live) noexcept { return live.raw() == 5; })
              && Slot8::of_own_word(5).try_free().is_none());

// The count of the values of one slot of a word of 8 bits: the starts from
// the generation of no value until an end retires the slot.
consteval std::uint32_t count_values_of_a_byte() {
    std::uint32_t count = 0;
    Free8 free{};
    for (;;) {
        Live8 const live = free.started();
        ++count;
        if (live.freed().is_none()) {
            return live.ended().is_retired() ? count : 0;
        }
        free = live.freed().value_or(Free8{});
    }
}
static_assert(count_values_of_a_byte() == 127);

// The check door of a word from outside takes an odd word below the largest
// word, and no even word, not the largest word and no word that the Word
// does not hold.
static_assert(Live8::check(std::uint64_t{1}).is_some() && Live8::check(std::uint64_t{253}).is_some());
static_assert(Live8::check(std::uint64_t{0}).is_none() && Live8::check(std::uint64_t{2}).is_none()
              && Live8::check(std::uint64_t{254}).is_none() && Live8::check(std::uint64_t{255}).is_none()
              && Live8::check(std::uint64_t{257}).is_none() && Live8::check(std::uint64_t{0x100000001u}).is_none());
static_assert(Live32::check(std::uint64_t{0xFFFFFFFDu}).is_some() && Live32::check(std::uint64_t{0xFFFFFFFFu}).is_none()
              && Live32::check(std::uint64_t{0x100000001u}).is_none()
              && Live32::check(std::uint32_t{0xFFFFFFFFu}).is_none() && Live32::check(std::uint8_t{255}).is_some());
static_assert(Live8::check(std::uint64_t{7}).is_some_and([](Live8 live) noexcept { return live.raw() == 7; }));

// Two generations compare with ==, and a generation does not compare with a
// word or with a generation of a different state.
static_assert(Free8{}.started() == Free8{}.started() && !(Free8{}.started().state() == Slot8{}));
static_assert(!std::equality_comparable_with<Live32, std::uint32_t> && !std::equality_comparable_with<Live32, Free32>
              && !std::equality_comparable_with<Live32, Slot32>);

// The surface of the three types is closed over the shared verbs and the
// names of the family.
inline constexpr TextView generation_names{"of_own_word raw is_live is_retired is_free try_free try_live "
                                           "free_of_own_slot live_of_own_slot state started ended freed check"};
CRUCIBLE_CLOSED_SURFACE(generation_names, Slot32);
CRUCIBLE_CLOSED_SURFACE(generation_names, Free32);
CRUCIBLE_CLOSED_SURFACE(generation_names, Live8);

// The proof over each word of 8 bits (foundation/core/Domain.h): the check of
// a word from outside gives a live generation exactly for an odd word below
// the largest word, each word below the largest word has the state of its
// parity or the retired state, and each step adds one.  The oracle is the
// parity and the retired word, by hand.  test/foundation/test_core_generation.cpp
// reads each word and each claim of 16 bits at run time with its twin.
template <class Word>
[[nodiscard]] consteval bool holds_at_word(Word word) noexcept {
    bool const is_odd = (word & 1U) != 0;
    bool const is_highest = word == max_of<Word>;
    bool const is_retired = word == retired_generation_word<Word>;
    bool const holds_check = LiveGeneration<Word>::check(word).is_some() == (is_odd && !is_highest);
    if (is_highest) return holds_check;
    SlotGeneration<Word> const state = SlotGeneration<Word>::of_own_word(word);
    bool const holds_state =
        state.is_live() == is_odd && state.is_retired() == is_retired && state.is_free() == (!is_odd && !is_retired)
        && state.try_free().is_some() == state.is_free() && state.try_live().is_some() == state.is_live();
    auto const next = static_cast<Word>(word + 1U);
    if (is_odd) {
        LiveGeneration<Word> const live = state.live_of_own_slot();
        bool const is_last = next == retired_generation_word<Word>;
        return holds_check && holds_state && live.ended().raw() == next && live.freed().is_some() == !is_last;
    }
    if (is_retired) return holds_check && holds_state;
    return holds_check && holds_state && state.free_of_own_slot().started().raw() == next;
}

inline constexpr auto holds_at_each_byte_word = [](std::uint8_t word) noexcept { return holds_at_word(word); };
constexpr auto each_byte_word = for_each_value<std::uint8_t, holds_at_each_byte_word>();
static_assert(each_byte_word.holds(), each_byte_word.report());

}  // namespace foundation::core::detail::generation_checks
