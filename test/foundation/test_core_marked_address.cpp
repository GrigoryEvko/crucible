// Tests of the marked address word of foundation/core/MarkedAddress.h.
//
// The mint takes each address whose mark bits are clear and refuses each
// other one.  For each address and each mark, the reads give back the
// address and the mark, a step keeps the mark, and the order of the word
// with an aligned limit is the order of the address.  The word ranges over
// the addresses near zero, near a page edge and near the top of the word.

#include <foundation/core/MarkedAddress.h>

#include <foundation/Platform.h>
#include <foundation/core/Convert.h>
#include <foundation/core/Scalar.h>

#include <cstdint>

namespace {

namespace core = ::foundation::core;

struct HeadTag final {};

enum class Mark : std::uint8_t {
    none,
    first,
    second,
    third,
    fourth,
};

using Word = core::MarkedAddress<HeadTag, Mark>;

constexpr std::uint64_t kMarks = 5;
constexpr std::uint64_t kStep = Word::alignment;

// The mint gives a value exactly for an address with clear mark bits.
// Complexity: 3 runs of 2^12 words.
[[nodiscard]] int check_mint(std::uint64_t first) noexcept {
    for (std::uint64_t offset = 0; offset < 4096; ++offset) {
        std::uint64_t const address = first + offset;
        bool const is_aligned = (address & Word::mark_mask) == 0;
        core::Option<Word> const minted = core::mint_marked_address<HeadTag, Mark>(address);
        if (minted.is_some() != is_aligned) return 1;
        for (Word const word : minted) {
            if (word.address() != address || word.mark() != Mark::none || word.word() != address) return 2;
        }
    }
    return 0;
}

// Each mark of each aligned address reads back, survives a step, and
// keeps the order of the address against an aligned limit.  Complexity: 3
// runs of 2^12 / 8 addresses times 5 marks.
[[nodiscard]] int check_marks(std::uint64_t first) noexcept {
    for (std::uint64_t offset = 0; offset < 4096; offset += kStep) {
        std::uint64_t const address = first + offset;
        Word const plain = core::mint_marked_address<HeadTag, Mark>(address).expect("an aligned address");
        for (std::uint64_t value = 0; value < kMarks; ++value) {
            Mark const mark = core::enum_from<Mark>(core::wrapping_narrow<std::uint8_t>(value))
                                  .expect("each value below the count of marks names a mark");
            Word const marked = plain.with_mark(mark);
            if (marked.address() != address || marked.mark() != mark) return 10;
            if (marked.word() != (address | value)) return 11;
            if (!(marked.with_mark(Mark::none) == plain)) return 12;
            Word const up = marked.advanced(kStep);
            Word const down = marked.retreated(kStep);
            if (up.address() != address + kStep || up.mark() != mark) return 13;
            if (down.address() != address - kStep || down.mark() != mark) return 14;
            // The limit at the address and the limit one step up order the
            // word as they order the address.
            if (!(marked.word() >= address) || marked.word() >= address + kStep) return 15;
            if (!(marked.word() <= address + Word::mark_mask)) return 16;
            if (marked.word() <= address - kStep + Word::mark_mask) return 17;
        }
    }
    return 0;
}

// Both checks over the 4096 words from first.
[[nodiscard]] int check_range(std::uint64_t first) noexcept {
    if (int const rc = check_mint(first); rc != 0) return rc;
    return check_marks(first);
}

}  // namespace

int main() {
    static_assert(Word::mark_bits == 3 && Word::mark_mask == 7 && Word::alignment == 8);
    if (int const rc = check_range(std::uint64_t{8}); rc != 0) return rc;
    if (int const rc = check_range(std::uint64_t{0x7FFFF000}); rc != 0) return rc;
    return check_range(std::uint64_t{0xFFFFFFFFFFFFE000});
}
