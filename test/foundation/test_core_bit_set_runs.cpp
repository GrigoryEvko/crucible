// Tests of the search verbs of foundation/core/BitSet.h: lowest, take_lowest,
// first_run and longest_run.
//
// Each set of 16 positions, one for each word of 16 bits, compares each verb
// with a plain walk of the positions.  first_run of a count of zero gives no
// value.  Sets of 64 positions compare longest_run for each run of a whole word.
// Sets of 130 positions, three words, compare the same verbs on runs that cross a
// word, from a fixed walk of a linear congruential sequence.

#include <foundation/core/BitSet.h>

#include <foundation/Platform.h>
#include <foundation/core/Array.h>
#include <foundation/core/Convert.h>

#include <cstddef>
#include <cstdint>

namespace {

namespace core = ::foundation::core;

using Narrow = core::BitSet<16, core::Index<16>>;
using Wide = core::BitSet<130, core::Index<130>>;

// The first position of the lowest run of count positions of the bits, or N
// when no run fits, by a plain walk.  Complexity: O(N).
template <std::size_t N, class Holds>
[[nodiscard]] std::size_t plain_first_run(Holds const& holds, std::size_t count) noexcept {
    std::size_t run = 0;
    for (std::size_t position = 0; position < N; ++position) {
        run = holds(position) ? run + 1 : 0;
        if (run == count) return position + 1 - run;
    }
    return N;
}

// The length of the longest run of the bits, by a plain walk.  Complexity:
// O(N).
template <std::size_t N, class Holds>
[[nodiscard]] std::size_t plain_longest_run(Holds const& holds) noexcept {
    std::size_t run = 0;
    std::size_t longest = 0;
    for (std::size_t position = 0; position < N; ++position) {
        run = holds(position) ? run + 1 : 0;
        longest = run > longest ? run : longest;
    }
    return longest;
}

// Complexity: 2^16 sets times 16 counts times 16 positions.
[[nodiscard]] int check_each_narrow_set() noexcept {
    for (std::uint32_t word = 0; word <= 0xFFFFU; ++word) {
        Narrow set = core::mint_bit_set_from_bits<16, core::Index<16>>(core::wrapping_narrow<std::uint16_t>(word))
                         .expect("each word of 16 bits is a set of 16 positions");
        auto const holds = [word](std::size_t position) noexcept { return ((word >> position) & 1U) != 0; };
        std::size_t const lowest = plain_first_run<16>(holds, 1);
        if (set.lowest().is_some() != (word != 0)) return 1;
        for (core::Index<16> const key : set.lowest()) {
            if (key.raw() != lowest) return 2;
        }
        if (set.first_run(core::ElementCount{0}).is_some()) return 8;
        for (std::size_t count = 1; count <= 17; ++count) {
            std::size_t const expected = plain_first_run<16>(holds, count);
            core::Option<core::Index<16>> const found = set.first_run(core::ElementCount{count});
            if (found.is_some() != (expected != 16)) return 3;
            for (core::Index<16> const key : found) {
                if (key.raw() != expected) return 4;
            }
        }
        if (set.longest_run().raw() != plain_longest_run<16>(holds)) return 5;
        core::Option<core::Index<16>> const taken = set.take_lowest();
        if (taken.is_some() != (word != 0)) return 6;
        std::uint32_t const rest = word & (word - 1U);
        if (std::uint32_t{set.bits()} != rest) return 7;
    }
    return 0;
}

// Each run of a whole word, alone and among other keys.  The run of 64 keys shifts by no more than the
// word has.  Complexity: 2,080 runs times 3 patterns times 64 positions.
[[nodiscard]] int check_runs_of_a_whole_word() noexcept {
    constexpr core::FixedArray<std::uint64_t, 3> kOthers{0U, 0x5555555555555555ULL, 0x9DB9D27F40B76E13ULL};
    for (std::uint64_t const others : kOthers) {
        for (std::size_t first = 0; first < 64; ++first) {
            for (std::size_t length = 1; length <= 64 - first; ++length) {
                std::uint64_t const word = others | ~std::uint64_t{0} >> (64 - length) << first;
                auto const holds = [word](std::size_t position) noexcept { return ((word >> position) & 1U) != 0; };
                auto const set = core::mint_bit_set_from_bits<64, core::Index<64>>(word)
                                     .expect("each word of 64 bits is a set of 64 positions");
                if (set.longest_run().raw() != plain_longest_run<64>(holds)) return 16;
            }
        }
    }
    return 0;
}

// Complexity: 64 sets of 130 positions times 130 counts times 130 positions.
[[nodiscard]] int check_wide_sets() noexcept {
    std::uint64_t state = 0x2545F4914F6CDD1DULL;
    for (std::uint64_t round = 0; round < 64; ++round) {
        Wide set{};
        Wide held{};
        for (std::size_t position = 0; position < 130; ++position) {
            state = state * 6364136223846793005ULL + 1442695040888963407ULL;
            // Long runs come from a high bias in the later rounds.
            if ((state >> 60) < 4 + round / 8) {
                core::Index<130> const key = core::Index<130>::check(position).expect("a position below 130");
                set.set(key);
                held.set(key);
            }
        }
        auto const holds = [&held](std::size_t position) noexcept {
            return held.test(core::Index<130>::check(position).expect("a position below 130"));
        };
        if (set.first_run(core::ElementCount{0}).is_some()) return 15;
        for (std::size_t count = 1; count <= 131; ++count) {
            std::size_t const expected = plain_first_run<130>(holds, count);
            core::Option<core::Index<130>> const found = set.first_run(core::ElementCount{count});
            if (found.is_some() != (expected != 130)) return 10;
            for (core::Index<130> const key : found) {
                if (key.raw() != expected) return 11;
            }
        }
        if (set.longest_run().raw() != plain_longest_run<130>(holds)) return 12;
        std::size_t const size = set.size();
        std::size_t taken = 0;
        std::size_t previous = 0;
        while (true) {
            core::Option<core::Index<130>> const next = set.take_lowest();
            if (next.is_none()) break;
            for (core::Index<130> const key : next) {
                if (!held.test(key) || (taken != 0 && key.raw() <= previous)) return 13;
                previous = key.raw();
            }
            ++taken;
        }
        if (taken != size || !set.is_empty()) return 14;
    }
    return 0;
}

}  // namespace

int main() {
    if (int const rc = check_each_narrow_set(); rc != 0) return rc;
    if (int const rc = check_runs_of_a_whole_word(); rc != 0) return rc;
    return check_wide_sets();
}
