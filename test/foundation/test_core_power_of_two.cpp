// Tests of the power-of-two word of foundation/core/PowerOfTwo.h.
//
// The mint accepts each power of two of a word and refuses each other word,
// zero too.  Each read of a power agrees with the plain arithmetic that it
// replaces: the remainder, the quotient, the multiple test and the two
// alignments, at each 16-bit word and each power of a 16-bit word.  An
// Option of a power is one word, and its empty value is zero.

#include <foundation/core/PowerOfTwo.h>

#include <foundation/Platform.h>
#include <foundation/core/Convert.h>

#include <cstdint>

namespace {

namespace core = ::foundation::core;

struct WordTag final {};
using Power16 = core::PowerOfTwo<WordTag, std::uint16_t>;

static_assert(sizeof(core::Option<Power16>) == sizeof(std::uint16_t));

// The mint gives a value for the 16 powers of a 16-bit word and for no other
// word.  Complexity: 2^16 mints.
[[nodiscard]] int check_mint_over_each_word() noexcept {
    std::uint32_t accepted = 0;
    for (std::uint32_t word = 0; word <= 0xFFFFU; ++word) {
        auto const narrow_word = core::wrapping_narrow<std::uint16_t>(word);
        bool const is_power = word != 0 && (word & (word - 1)) == 0;
        core::Option<Power16> const minted = core::mint_power_of_two<WordTag>(narrow_word);
        if (minted.is_some() != is_power) return 1;
        for (Power16 const power : minted) {
            if (power.value() != narrow_word) return 2;
            if ((std::uint32_t{1} << power.exponent()) != word) return 3;
            ++accepted;
        }
    }
    return accepted == 16 ? 0 : 4;
}

// Each read of each power agrees with the plain arithmetic at each 16-bit
// word.  Complexity: 16 * 2^16 steps.
[[nodiscard]] int check_reads_over_each_word() noexcept {
    for (int exponent = 0; exponent < 16; ++exponent) {
        std::uint32_t const value = std::uint32_t{1} << exponent;
        Power16 const power = core::mint_power_of_two<WordTag>(core::wrapping_narrow<std::uint16_t>(value))
                                  .expect("each 2^k below 2^16 is a power of a 16-bit word");
        if (power.low_mask() != value - 1) return 10;
        for (std::uint32_t word = 0; word <= 0xFFFFU; ++word) {
            auto const narrow_word = core::wrapping_narrow<std::uint16_t>(word);
            if (power.remainder(narrow_word) != word % value) return 11;
            if (power.quotient(narrow_word) != word / value) return 12;
            if (power.is_multiple(narrow_word) != (word % value == 0)) return 13;
            if (power.align_down(narrow_word) != word / value * value) return 14;
            std::uint32_t const up = (word + value - 1) / value * value;
            bool const fits = up <= 0xFFFFU;
            if (power.align_up(narrow_word).is_some() != fits) return 15;
            for (std::uint16_t const aligned : power.align_up(narrow_word)) {
                if (aligned != up) return 16;
            }
        }
    }
    return 0;
}

}  // namespace

int main() {
    if (int const rc = check_mint_over_each_word(); rc != 0) return rc;
    if (int const rc = check_reads_over_each_word(); rc != 0) return rc;
    return 0;
}
