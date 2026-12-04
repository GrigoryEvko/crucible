// Tests of foundation/core/Generation.h: each step of the generation of a
// slot from its first value to its retirement, the retire rule of a word of
// 8, 16 and 32 bits, the states of each word, and the check doors.

#include <foundation/core/Generation.h>

#include <foundation/Platform.h>
#include <foundation/core/Number.h>

#include <cstdint>

namespace {

using ::foundation::core::FreeGeneration;
using ::foundation::core::GenerationWord;
using ::foundation::core::LiveGeneration;
using ::foundation::core::max_of;
using ::foundation::core::Option;
using ::foundation::core::retired_generation_word;
using ::foundation::core::SlotGeneration;

// The free generation after the end of live.  The caller tested that the end
// does not retire the slot.
template <GenerationWord Word>
[[nodiscard]] FreeGeneration<Word> free_after(LiveGeneration<Word> live) noexcept {
    return live.freed().expect("the end of this generation does not retire the slot");
}

// Each step of a slot of Word from the generation of no value to its
// retirement.  The start gives the next odd word, and the end gives the next
// even word.  Each live generation is above each earlier one, so no two values
// of the slot share a generation.  The slot takes 2^(bits - 1) - 1 values,
// and the end of the last one gives the retired generation and no free
// generation.  Complexity: linear in the values of the slot.
template <GenerationWord Word>
void expect_each_step() {
    std::uint64_t const values = (std::uint64_t{max_of<Word>} - 1) / 2;
    FreeGeneration<Word> free{};
    CRUCIBLE_FATAL_INVARIANT(free.raw() == 0 && free.state() == SlotGeneration<Word>{});
    for (std::uint64_t turn = 0; turn < values; ++turn) {
        CRUCIBLE_FATAL_INVARIANT(free.raw() == 2 * turn && free.state().is_free());
        CRUCIBLE_FATAL_INVARIANT(free.state().try_free().is_some() && free.state().try_live().is_none());
        LiveGeneration<Word> const live = free.started();
        CRUCIBLE_FATAL_INVARIANT(live.raw() == 2 * turn + 1);
        CRUCIBLE_FATAL_INVARIANT(live.state().is_live() && !live.state().is_free() && !live.state().is_retired());
        CRUCIBLE_FATAL_INVARIANT(live.state().try_live().is_some() && live.state().try_free().is_none());
        CRUCIBLE_FATAL_INVARIANT(
            LiveGeneration<Word>::check(std::uint64_t{live.raw()})
                .is_some_and([live](LiveGeneration<Word> checked) noexcept { return checked == live; }));
        SlotGeneration<Word> const ended = live.ended();
        CRUCIBLE_FATAL_INVARIANT(ended.raw() == 2 * turn + 2 && !ended.is_live());
        if (turn + 1 == values) {
            CRUCIBLE_FATAL_INVARIANT(ended.is_retired() && !ended.is_free() && live.freed().is_none());
            CRUCIBLE_FATAL_INVARIANT(ended.raw() == retired_generation_word<Word>);
            CRUCIBLE_FATAL_INVARIANT(ended.try_free().is_none() && ended.try_live().is_none());
            return;
        }
        CRUCIBLE_FATAL_INVARIANT(ended.is_free() && !ended.is_retired());
        free = free_after(live);
        CRUCIBLE_FATAL_INVARIANT(free.state() == ended);
    }
    CRUCIBLE_FATAL_INVARIANT(false);
}

// The last steps of a slot of 32 bits.  A walk of each of its 2^31 - 1 values
// costs too much, so the test takes the last free generations as own data.
void test_last_steps_of_a_wide_word() {
    using Slot = SlotGeneration<std::uint32_t>;
    FreeGeneration<std::uint32_t> const before_last = Slot::of_own_word(0xFFFFFFFAu).free_of_own_slot();
    LiveGeneration<std::uint32_t> const early = before_last.started();
    CRUCIBLE_FATAL_INVARIANT(early.raw() == 0xFFFFFFFBu && early.ended().is_free());
    FreeGeneration<std::uint32_t> const last_free = free_after(early);
    CRUCIBLE_FATAL_INVARIANT(last_free.raw() == 0xFFFFFFFCu);
    LiveGeneration<std::uint32_t> const last = last_free.started();
    CRUCIBLE_FATAL_INVARIANT(last.raw() == 0xFFFFFFFDu && last.freed().is_none());
    CRUCIBLE_FATAL_INVARIANT(last.ended().is_retired() && last.ended().raw() == 0xFFFFFFFEu);
    CRUCIBLE_FATAL_INVARIANT(last.ended().try_free().is_none() && last.ended().try_live().is_none());
}

// Each word of 8 bits below the largest word has exactly one state: free,
// live or retired.  The two check doors of a state agree with the state.
void test_each_word_has_one_state() {
    int free_words = 0;
    int live_words = 0;
    int retired_words = 0;
    for (std::uint32_t word = 0; word < 255; ++word) {
        SlotGeneration<std::uint8_t> const state =
            SlotGeneration<std::uint8_t>::of_own_word(static_cast<std::uint8_t>(word));
        int const states = (state.is_free() ? 1 : 0) + (state.is_live() ? 1 : 0) + (state.is_retired() ? 1 : 0);
        CRUCIBLE_FATAL_INVARIANT(states == 1 && state.raw() == word);
        CRUCIBLE_FATAL_INVARIANT(state.try_free().is_some() == state.is_free());
        CRUCIBLE_FATAL_INVARIANT(state.try_live().is_some() == state.is_live());
        free_words += state.is_free() ? 1 : 0;
        live_words += state.is_live() ? 1 : 0;
        retired_words += state.is_retired() ? 1 : 0;
    }
    CRUCIBLE_FATAL_INVARIANT(free_words == 127 && live_words == 127 && retired_words == 1);
}

// The check door of a word from outside gives a live generation exactly for
// an odd word below the largest word of the Word.  The claims are each word
// of 9 bits, then some words past 32 bits.
void test_check_of_a_word_from_outside() {
    for (std::uint64_t claimed = 0; claimed < 512; ++claimed) {
        bool const is_live_byte = (claimed & 1u) == 1u && claimed < 255;
        Option<LiveGeneration<std::uint8_t>> const narrow = LiveGeneration<std::uint8_t>::check(claimed);
        CRUCIBLE_FATAL_INVARIANT(narrow.is_some() == is_live_byte);
        CRUCIBLE_FATAL_INVARIANT(
            narrow.is_none_or([claimed](LiveGeneration<std::uint8_t> live) noexcept { return live.raw() == claimed; }));
        CRUCIBLE_FATAL_INVARIANT(LiveGeneration<std::uint16_t>::check(claimed).is_some() == ((claimed & 1u) == 1u));
    }
    CRUCIBLE_FATAL_INVARIANT(LiveGeneration<std::uint16_t>::check(std::uint64_t{65533}).is_some());
    CRUCIBLE_FATAL_INVARIANT(LiveGeneration<std::uint16_t>::check(std::uint64_t{65535}).is_none());
    CRUCIBLE_FATAL_INVARIANT(LiveGeneration<std::uint16_t>::check(std::uint64_t{65537}).is_none());
    CRUCIBLE_FATAL_INVARIANT(LiveGeneration<std::uint32_t>::check(std::uint64_t{0xFFFFFFFDu}).is_some());
    CRUCIBLE_FATAL_INVARIANT(LiveGeneration<std::uint32_t>::check(std::uint64_t{0xFFFFFFFFu}).is_none());
    CRUCIBLE_FATAL_INVARIANT(LiveGeneration<std::uint32_t>::check(std::uint64_t{0x100000001u}).is_none());
    CRUCIBLE_FATAL_INVARIANT(LiveGeneration<std::uint32_t>::check(std::uint64_t{0xFFFFFFFF00000001u}).is_none());
}

// Each word of 16 bits below the largest word has the state of its parity or
// the retired state, and the check of each claim of 17 bits gives a live
// generation of 8 and of 16 bits exactly for an odd claim below the largest
// word of the Word.  The twin of the proof of the check file of Generation.h
// (test/layer/checks/foundation/core/Generation.cpp), which reads each word
// of 8 bits at compile time.
void test_each_word_of_sixteen_bits() {
    for (std::uint32_t word = 0; word < 65535; ++word) {
        SlotGeneration<std::uint16_t> const state =
            SlotGeneration<std::uint16_t>::of_own_word(static_cast<std::uint16_t>(word));
        bool const is_odd = (word & 1u) == 1u;
        bool const is_retired = word == 65534;
        CRUCIBLE_FATAL_INVARIANT(state.is_live() == is_odd && state.is_retired() == is_retired);
        CRUCIBLE_FATAL_INVARIANT(state.is_free() == (!is_odd && !is_retired));
        CRUCIBLE_FATAL_INVARIANT(state.try_free().is_some() == state.is_free());
        CRUCIBLE_FATAL_INVARIANT(state.try_live().is_some() == state.is_live());
    }
    for (std::uint64_t claimed = 0; claimed < 131072; ++claimed) {
        bool const is_odd = (claimed & 1u) == 1u;
        CRUCIBLE_FATAL_INVARIANT(LiveGeneration<std::uint8_t>::check(claimed).is_some() == (is_odd && claimed < 255));
        CRUCIBLE_FATAL_INVARIANT(LiveGeneration<std::uint16_t>::check(claimed).is_some()
                                 == (is_odd && claimed < 65535));
    }
}

}  // namespace

int main() {
    expect_each_step<std::uint8_t>();
    expect_each_step<std::uint16_t>();
    test_last_steps_of_a_wide_word();
    test_each_word_has_one_state();
    test_check_of_a_word_from_outside();
    test_each_word_of_sixteen_bits();
    return 0;
}
