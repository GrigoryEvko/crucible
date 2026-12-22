#pragma once

// The terms of the proof of an order, and the numbers that stand for them.
//
// A term is an element of an input, a constant, or one float operation over
// terms.  Two equal expressions are one term.  A recorder runs the machine
// code of a kernel with a number in the place of each float: each float
// operation takes the terms of its operands, makes the term of its result, and
// gives back the number of that term.  At the end, the number of each output
// names the expression that the code computed.  No float value takes part, so
// the proof holds for each value of the inputs.
//
// Numbers
//   A number has the pattern of a normal value, or of a quiet NaN for a term
//   that the oracle calls a NaN.  Each 32-bit word of a number is unique in its
//   run, also with its sign bit changed.  So a word that the code moved names
//   its term, and a word that the code changed names none.  A draw depends on
//   the numbering and the expression alone.  So a draw that meets an address
//   of this process changes one number, and the others stay the same in each
//   process.
//
// Runs
//   A kernel runs in pairs.  The second run of a pair holds the complement of
//   each free bit of each number of the first run, and the sign bit is one of
//   them.  The class of a number fixes only the exponent and the quiet bit of
//   a NaN.  So code that computes with one bit of a number, and not with its
//   float operations, gives another result in the second run.  The recorder
//   compares the two runs step by step to find it.
//
// Oracle
//   Code can ask whether a value is a NaN, and how two values compare.  The
//   oracle of a run answers.  Four oracles in a row give each term each of four
//   classes: a NaN, or one of three ranks.  The class comes from the expression
//   and the oracle, so a term has the same class wherever the code makes it.
//
// Rules
//   The table knows two rules of arithmetic and no other.  The factors of a
//   product and the operands of an add commute, because the bits of a sum are
//   the same and each NaN becomes the canonical one.  And x + -0 is x, for the
//   lanes that a kernel fills with -0.

#include "float_bits.h"
#include "stated_order.h"

#include <fixy/Core.h>

#include <cstddef>
#include <cstdint>

namespace crucible::test::order {

// The count of the bits of a float.
enum class Width : std::uint8_t {
    Single = 32,
    Double = 64,
};

enum class TermKind : std::uint8_t {
    // An element of a buffer: the parts a and b hold its place.
    Leaf,
    // A value that the kernel holds: the part bits.
    Constant,
    Add,
    Subtract,
    Multiply,
    Divide,
    SquareRoot,
    // a * b + c, a * b - c, -(a * b) + c and -(a * b) - c, with one round.
    Fuse,
    FuseSubtract,
    NegatedFuse,
    NegatedFuseSubtract,
    // A conversion of a single to a double, and back.
    Widen,
    Narrow,
};

// The name of a term in its table.
struct TermId {
    std::uint32_t value = 0;

    [[nodiscard]] friend constexpr bool operator==(TermId, TermId) noexcept = default;
};

struct Term {
    TermKind kind = TermKind::Leaf;
    Width width = Width::Single;
    bool is_nan = false;
    std::uint8_t padding = 0;
    std::uint32_t a = 0;
    std::uint32_t b = 0;
    std::uint32_t c = 0;
    std::uint64_t bits = 0;
    // A hash of the expression, which is the same in each run.
    std::uint64_t shape = 0;
    // The bits that the machine holds for the term.
    std::uint64_t number = 0;
};

// What a 32-bit word of the state of the machine holds.
enum class WordKind : std::uint8_t {
    // No number of a term.
    Raw,
    // The exact word of a number.
    Number,
    // The word of a number that holds its sign, with the sign bit cleared.
    Unsigned,
    // The same word with the sign bit set.
    Negated,
};

struct Word {
    WordKind kind = WordKind::Raw;
    // True for the high word of a double.  A single has only a low word.
    bool is_high = false;
    TermId term{};
};

// The reason why the bits of an operand name no term.
enum class OperandFault : std::uint8_t {
    HalfOfDouble,
    ChangedSign,
    TornDouble,
};

// The two runs of a pair, which the recorder compares step by step.
enum class RunSide : std::uint8_t {
    // The sign bit of each number is clear.
    First,
    // The sign bit of each number is set, and each other free bit is the
    // complement of its bit in the first run.
    Second,
};

// One run of a case.  The two runs of a pair have the same numbering and the
// same oracle.
struct TermRun {
    std::uint32_t numbering = 0;
    std::uint32_t oracle = 0;
    RunSide side = RunSide::First;
};

// The runs that give each term each class.
inline constexpr std::uint32_t kOracles = 4;

// A mix of the bits of a word, for a hash and for a draw.
[[nodiscard]] constexpr std::uint64_t mix_word(std::uint64_t word) noexcept {
    word = ::fixy::wrapping_add(word, std::uint64_t{0x9E3779B97F4A7C15});
    word = ::fixy::wrapping_mul(word ^ (word >> 30), std::uint64_t{0xBF58476D1CE4E5B9});
    word = ::fixy::wrapping_mul(word ^ (word >> 27), std::uint64_t{0x94D049BB133111EB});
    return word ^ (word >> 31);
}

// The terms of one run.  One thread uses a table.  Complexity: each operation
// is O(1) in the mean.
class TermTable {
    static constexpr std::size_t kMaxTerms = std::size_t{1} << 17;
    static constexpr std::size_t kTermSlots = 2 * kMaxTerms;
    static constexpr std::size_t kWordSlots = 4 * kMaxTerms;
    static constexpr std::size_t kMaxKeptRanges = std::size_t{1} << 14;
    // The most draws of one number.
    static constexpr std::size_t kMaxAttempts = 4096;

    // A slot of a hash table belongs to the run whose number it holds, so a new
    // run starts with an empty table and writes nothing.
    struct TermSlot {
        std::uint32_t run = 0;
        TermId term{};
    };
    struct WordSlot {
        std::uint32_t run = 0;
        std::uint32_t value = 0;
        Word word{};
    };
    struct KeptRange {
        std::uint32_t first = 0;
        std::uint32_t last = 0;
    };

    ::fixy::HeapArray<Term> terms_;
    ::fixy::HeapArray<TermSlot> term_slots_;
    ::fixy::HeapArray<WordSlot> word_slots_;
    ::fixy::HeapArray<KeptRange> kept_;
    std::size_t kept_count_ = 0;
    std::size_t kept_for_each_case_ = 0;
    std::size_t count_ = 0;
    std::size_t adds_of_minus_zero_ = 0;
    std::uint32_t run_ = 0;
    TermRun plan_{};

    [[nodiscard]] ::fixy::Option<Word> find_word(std::uint32_t value) const noexcept;
    void put_word(std::uint32_t value, Word word) noexcept;
    [[nodiscard]] std::uint64_t shape_of(Term const& parts) const noexcept;
    [[nodiscard]] std::uint32_t class_of(Term const& parts) const noexcept;
    [[nodiscard]] bool has_nan_constant(Term const& parts) const noexcept;
    [[nodiscard]] bool is_kept(std::uint32_t value) const noexcept;
    [[nodiscard]] std::uint64_t draw_number(TermId term, std::uint64_t shape, Width width, bool is_nan) noexcept;
    [[nodiscard]] TermId intern(Term parts) noexcept;

public:
    TermTable() noexcept;

    // Starts a run with no term.
    void start(TermRun run) noexcept;
    [[nodiscard]] TermRun plan() const noexcept { return plan_; }

    [[nodiscard]] TermId leaf(Place const& place, Width width) noexcept;
    [[nodiscard]] TermId constant(std::uint64_t bits, Width width) noexcept;
    [[nodiscard]] TermId make(TermKind kind, Width width, TermId a, TermId b = {}, TermId c = {}) noexcept;

    [[nodiscard]] Term at(TermId term) const noexcept;
    [[nodiscard]] std::uint64_t number(TermId term) const noexcept { return at(term).number; }
    [[nodiscard]] bool is_nan(TermId term) const noexcept { return at(term).is_nan; }
    [[nodiscard]] Relation compare(TermId left, TermId right) const noexcept;

    // What a word of the state holds.
    [[nodiscard]] Word word(std::uint32_t value) const noexcept;
    // The term of the bits of an operand of a float operation.
    [[nodiscard]] ::fixy::Result<TermId, OperandFault> operand(std::uint64_t bits, Width width) noexcept;

    // Keeps the words of the addresses [begin, end) out of the numbers of each
    // later run, so no address looks like a number.  The ranges of a case go at
    // the next drop_case_addresses, and the other ranges stay.
    enum class KeptFor : std::uint8_t {
        EachCase,
        OneCase,
    };
    void keep_addresses(KeptFor period, std::uint64_t begin, std::uint64_t end) noexcept;
    void drop_case_addresses() noexcept { kept_count_ = kept_for_each_case_; }

    // The adds of -0 that the second rule removed in this run.
    [[nodiscard]] std::size_t adds_of_minus_zero() const noexcept { return adds_of_minus_zero_; }

    // Writes a term as an expression to the error stream, to a depth.
    void report_term(TermId term, std::uint32_t depth) const noexcept;
};

// The algebra of the terms: each node names an expression (stated_order.h).
class TermAlgebra {
    TermTable& terms_;
    Width width_;

public:
    using Node = TermId;

    TermAlgebra(TermTable& terms CRUCIBLE_LIFETIMEBOUND, Width width) noexcept : terms_{terms}, width_{width} {}
    TermAlgebra(TermTable&& terms, Width width) = delete("the algebra writes the table after the call");

    [[nodiscard]] TermId leaf(Place const& place) noexcept { return terms_.leaf(place, width_); }
    [[nodiscard]] TermId zero() noexcept { return terms_.constant(0, width_); }
    [[nodiscard]] TermId add(TermId left, TermId right) noexcept {
        return terms_.make(TermKind::Add, width_, left, right);
    }
    [[nodiscard]] TermId subtract(TermId left, TermId right) noexcept {
        return terms_.make(TermKind::Subtract, width_, left, right);
    }
    [[nodiscard]] TermId multiply(TermId left, TermId right) noexcept {
        return terms_.make(TermKind::Multiply, width_, left, right);
    }
    [[nodiscard]] TermId divide(TermId left, TermId right) noexcept {
        return terms_.make(TermKind::Divide, width_, left, right);
    }
    [[nodiscard]] TermId fuse(TermId left, TermId right, TermId addend) noexcept {
        return terms_.make(TermKind::Fuse, width_, left, right, addend);
    }
    [[nodiscard]] bool is_nan(TermId term) const noexcept { return terms_.is_nan(term); }
    [[nodiscard]] Relation compare(TermId left, TermId right) const noexcept { return terms_.compare(left, right); }
    [[nodiscard]] TermId canonical_nan() noexcept {
        return terms_.constant(width_ == Width::Single ? word_of(::fixy::quiet_nan_of<float>)
                                                       : word_of(::fixy::quiet_nan_of<double>),
                               width_);
    }
};

}  // namespace crucible::test::order
