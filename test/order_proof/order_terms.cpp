// The table of the terms and the draw of their numbers (order_terms.h).

#include "order_terms.h"

#include <fixy/Core.h>
#include <foundation/effects/Effect.h>

#include <cstddef>
#include <cstdint>

namespace crucible::test::order {

namespace {

constexpr std::uint32_t kSignBit = 0x80000000u;

// The low 32 bits and the high 32 bits of a word.
[[nodiscard]] constexpr std::uint32_t low_of(std::uint64_t word) noexcept {
    return ::fixy::wrapping_narrow<std::uint32_t>(word);
}
[[nodiscard]] constexpr std::uint32_t high_of(std::uint64_t word) noexcept { return low_of(word >> 32); }

template <class T>
[[nodiscard]] ::fixy::HeapArray<T> mint_slots(std::size_t count) noexcept {
    return ::fixy::mint_heap_array(::foundation::effects::testing::test().alloc,
                                   ::fixy::HeapCount<T>::expect_fits(count, "the tables of the terms fit in memory"),
                                   T{});
}

[[nodiscard]] constexpr bool is_nan_pattern(std::uint64_t bits, Width width) noexcept {
    return width == Width::Single ? (low_of(bits) & 0x7FFFFFFFu) > 0x7F800000u
                                  : (bits & 0x7FFFFFFFFFFFFFFFu) > 0x7FF0000000000000u;
}

[[nodiscard]] bool is_same_term(Term const& left, Term const& right) noexcept {
    return left.kind == right.kind && left.width == right.width && left.a == right.a && left.b == right.b
        && left.c == right.c && left.bits == right.bits;
}

[[nodiscard]] constexpr bool is_fused(TermKind kind) noexcept {
    return kind >= TermKind::Fuse && kind <= TermKind::NegatedFuseSubtract;
}
[[nodiscard]] constexpr bool has_two_operands(TermKind kind) noexcept {
    return (kind >= TermKind::Add && kind <= TermKind::Divide) || is_fused(kind);
}

}  // namespace

TermTable::TermTable() noexcept
    : terms_{mint_slots<Term>(kMaxTerms)},
      term_slots_{mint_slots<TermSlot>(kTermSlots)},
      word_slots_{mint_slots<WordSlot>(kWordSlots)},
      kept_{mint_slots<KeptRange>(kMaxKeptRanges)} {}

void TermTable::start(TermRun run) noexcept {
    if (run_ == ::fixy::max_of<std::uint32_t>) ::fixy::fatal("a table of terms has no number for one more run");
    ++run_;
    plan_ = run;
    count_ = 0;
    adds_of_minus_zero_ = 0;
}

Term TermTable::at(TermId term) const noexcept {
    if (term.value >= count_) ::fixy::fatal("the run has no term {}", term.value);
    return *terms_.get(term.value).expect("the table holds each term of the run");
}

::fixy::Option<Word> TermTable::find_word(std::uint32_t value) const noexcept {
    std::size_t place = mix_word(value) % kWordSlots;
    while (true) {
        WordSlot const slot = *word_slots_.get(place).expect("the place is below the count of the slots");
        if (slot.run != run_) return ::fixy::none;
        if (slot.value == value) return ::fixy::some(slot.word);
        place = (place + 1) % kWordSlots;
    }
}

void TermTable::put_word(std::uint32_t value, Word word) noexcept {
    std::size_t place = mix_word(value) % kWordSlots;
    while (word_slots_.get(place).expect("the place is below the count of the slots")->run == run_)
        place = (place + 1) % kWordSlots;
    word_slots_.set(place, WordSlot{run_, value, word});
}

Word TermTable::word(std::uint32_t value) const noexcept {
    Word found = find_word(value).value_or(Word{});
    if (found.kind != WordKind::Raw) return found;
    bool const has_signs = plan_.side == RunSide::Second;
    if (has_signs == ((value & kSignBit) != 0)) return found;
    found = find_word(value ^ kSignBit).value_or(Word{});
    // The low word of a double holds no sign.
    if (found.kind == WordKind::Raw || (at(found.term).width == Width::Double && !found.is_high)) return Word{};
    found.kind = has_signs ? WordKind::Unsigned : WordKind::Negated;
    return found;
}

::fixy::Result<TermId, OperandFault> TermTable::operand(std::uint64_t bits, Width width) noexcept {
    Word const low = word(low_of(bits));
    if (width == Width::Single) {
        if (low.kind == WordKind::Raw) return constant(low_of(bits), width);
        if (low.kind != WordKind::Number) return ::fixy::err(OperandFault::ChangedSign);
        if (at(low.term).width != Width::Single) return ::fixy::err(OperandFault::HalfOfDouble);
        return low.term;
    }
    Word const high = word(high_of(bits));
    if (low.kind == WordKind::Raw && high.kind == WordKind::Raw) return constant(bits, width);
    bool const is_whole = low.kind == WordKind::Number && high.kind == WordKind::Number && low.term == high.term
                       && !low.is_high && high.is_high;
    if (!is_whole) return ::fixy::err(OperandFault::TornDouble);
    return low.term;
}

TermId TermTable::leaf(Place const& place, Width width) noexcept {
    std::uint32_t const buffer = static_cast<std::uint32_t>(place.buffer) << 24 | place.run;
    return intern(Term{.kind = TermKind::Leaf, .width = width, .a = buffer, .b = place.element});
}

TermId TermTable::constant(std::uint64_t bits, Width width) noexcept {
    return intern(Term{.kind = TermKind::Constant, .width = width, .bits = bits});
}

TermId TermTable::make(TermKind kind, Width width, TermId a, TermId b, TermId c) noexcept {
    // The order of two operands that commute comes from their shapes, so it is
    // the same in each run.
    bool const commutes = kind == TermKind::Add || kind == TermKind::Multiply || is_fused(kind);
    if (commutes && at(a).shape > at(b).shape) ::fixy::swap(a, b);
    if (kind == TermKind::Add) {
        std::uint64_t const minus_zero = std::uint64_t{1} << (static_cast<unsigned>(width) - 1);
        auto const is_minus_zero = [this, minus_zero](TermId term) noexcept {
            Term const parts = at(term);
            return parts.kind == TermKind::Constant && parts.bits == minus_zero;
        };
        if (is_minus_zero(a) || is_minus_zero(b)) {
            ++adds_of_minus_zero_;
            return is_minus_zero(b) ? a : b;
        }
    }
    return intern(Term{.kind = kind, .width = width, .a = a.value, .b = b.value, .c = c.value});
}

// The class of a term under the oracle: the rank 0, 1 or 2, or 3 for a NaN.
// The scalar input has the rank 1, so each other term compares with it in each
// of the four ways.
std::uint32_t TermTable::class_of(Term const& parts) const noexcept {
    bool const is_scalar = parts.kind == TermKind::Leaf && parts.a >> 24 == static_cast<unsigned>(BufferKind::Scalar);
    if (is_scalar) return 1;
    return ::fixy::wrapping_add(low_of(mix_word(parts.shape)), plan_.oracle) % kOracles;
}

bool TermTable::has_nan_constant(Term const& parts) const noexcept {
    auto const is_nan_constant = [this](std::uint32_t term) noexcept {
        Term const operand = at(TermId{term});
        return operand.kind == TermKind::Constant && operand.is_nan;
    };
    return is_nan_constant(parts.a) || (has_two_operands(parts.kind) && is_nan_constant(parts.b))
        || (is_fused(parts.kind) && is_nan_constant(parts.c));
}

Relation TermTable::compare(TermId left, TermId right) const noexcept {
    Term const first = at(left);
    Term const second = at(right);
    if (first.is_nan || second.is_nan) return Relation::Unordered;
    if (left == right) return Relation::Equal;
    std::uint32_t const first_rank = first.kind == TermKind::Constant ? 1 : class_of(first);
    std::uint32_t const second_rank = second.kind == TermKind::Constant ? 1 : class_of(second);
    if (first_rank == second_rank) return Relation::Equal;
    return first_rank < second_rank ? Relation::Less : Relation::Greater;
}

void TermTable::keep_addresses(KeptFor period, std::uint64_t begin, std::uint64_t end) noexcept {
    if (begin == end) return;
    if (end - begin > ::fixy::max_of<std::uint32_t>) ::fixy::fatal("a kept range holds less than 4 GB");
    if (kept_count_ == kMaxKeptRanges) ::fixy::fatal("the table keeps at most {} ranges", kMaxKeptRanges);
    if (period == KeptFor::EachCase && kept_count_ != kept_for_each_case_) {
        ::fixy::fatal("the ranges of each case come before the ranges of the first case");
    }
    kept_.set(kept_count_, KeptRange{low_of(begin), low_of(end - 1)});
    ++kept_count_;
    if (period == KeptFor::EachCase) kept_for_each_case_ = kept_count_;
}

// A range can go past the largest word and start again at zero, so the test
// takes the distance from the first word.
bool TermTable::is_kept(std::uint32_t value) const noexcept {
    for (KeptRange const& range : kept_.view().prefix_up_to(kept_count_)) {
        if (::fixy::wrapping_sub(value, range.first) <= ::fixy::wrapping_sub(range.last, range.first)) return true;
    }
    return false;
}

// A hash of the expression of a term, which holds the shapes of its operands
// and not their names.
std::uint64_t TermTable::shape_of(Term const& parts) const noexcept {
    std::uint64_t const head = static_cast<std::uint64_t>(parts.kind) << 8 | static_cast<std::uint64_t>(parts.width);
    if (parts.kind == TermKind::Constant) return mix_word(mix_word(head) ^ parts.bits);
    if (parts.kind == TermKind::Leaf) return mix_word(mix_word(head) ^ (std::uint64_t{parts.a} << 32 | parts.b));
    std::uint64_t shape = mix_word(mix_word(head) ^ at(TermId{parts.a}).shape);
    if (has_two_operands(parts.kind)) shape = mix_word(shape ^ at(TermId{parts.b}).shape);
    if (is_fused(parts.kind)) shape = mix_word(shape ^ at(TermId{parts.c}).shape);
    return shape;
}

TermId TermTable::intern(Term parts) noexcept {
    parts.shape = shape_of(parts);
    std::size_t place = parts.shape % kTermSlots;
    while (true) {
        TermSlot const slot = *term_slots_.get(place).expect("the place is below the count of the slots");
        if (slot.run != run_) break;
        if (is_same_term(at(slot.term), parts)) return slot.term;
        place = (place + 1) % kTermSlots;
    }
    if (count_ == kMaxTerms) ::fixy::fatal("a run makes more than {} terms", kMaxTerms);
    TermId const term{low_of(count_)};
    if (parts.kind == TermKind::Constant) {
        parts.is_nan = is_nan_pattern(parts.bits, parts.width);
        parts.number = parts.bits;
    } else {
        parts.is_nan = class_of(parts) == 3 || (parts.kind != TermKind::Leaf && has_nan_constant(parts));
        parts.number = draw_number(term, parts.shape, parts.width, parts.is_nan);
    }
    terms_.set(count_, parts);
    ++count_;
    term_slots_.set(place, TermSlot{run_, term});
    return term;
}

// A new number: the pattern of a quiet NaN with a payload, or the pattern of a
// normal value.
std::uint64_t TermTable::draw_number(TermId term, std::uint64_t shape, Width width, bool is_nan) noexcept {
    bool const is_single = width == Width::Single;
    std::uint32_t const exponents = is_single ? 0xFF : 0x7FF;
    int const fraction_bits = is_single ? 23 : 20;
    std::uint32_t const quiet_bit = std::uint32_t{1} << (fraction_bits - 1);
    std::uint32_t const payload_mask = quiet_bit - 1;
    std::uint32_t const free_mask = is_nan ? payload_mask : 2 * quiet_bit - 1;
    auto const is_free = [this](std::uint32_t value) noexcept {
        return find_word(value).is_none() && find_word(value ^ kSignBit).is_none();
    };
    // A small count, its negative, and the masks of the sign and of the
    // exponent are words of most kernels.
    auto const is_plain = [](std::uint32_t value) noexcept {
        std::uint32_t const magnitude = value & ~kSignBit;
        return magnitude < 0x10000u || magnitude >= 0x7FFF0000u || (magnitude & 0xFFFFFu) == 0;
    };
    // The low word of an address can meet a single, or the low word of a
    // double.
    auto const is_usable = [this, is_single, &is_plain](std::uint32_t high_word, std::uint32_t low_word) noexcept {
        std::uint32_t const met = is_single ? high_word : low_word;
        return !is_plain(high_word) && !is_plain(met) && !is_kept(met) && !is_kept(met ^ kSignBit);
    };
    bool const is_second = plan_.side == RunSide::Second;
    std::uint64_t state = mix_word(shape ^ mix_word(plan_.numbering));
    for (std::size_t attempt = 0; attempt < kMaxAttempts; ++attempt) {
        state = mix_word(state);
        std::uint32_t const exponent = is_nan ? exponents : 1 + high_of(state) % (exponents - 1);
        std::uint32_t const fraction = (is_nan ? quiet_bit : 0) | (low_of(state) & free_mask);
        std::uint32_t const first_high = exponent << fraction_bits | fraction;
        std::uint32_t const first_low = low_of(mix_word(state ^ 0x5851F42D4C957F2Du));
        // The other run of the pair holds the complement of each free bit.
        std::uint32_t const second_exponent = is_nan ? exponents : exponents - exponent;
        std::uint32_t const second_high = kSignBit | second_exponent << fraction_bits | (fraction ^ free_mask);
        std::uint32_t const second_low = ~first_low;
        // The two runs take the same draw, so each one tests both forms.
        if (!is_usable(first_high, first_low) || !is_usable(second_high, second_low)) continue;
        std::uint32_t const high = is_second ? second_high : first_high;
        std::uint32_t const low = is_second ? second_low : first_low;
        if (!is_free(high)) continue;
        if (is_single) {
            put_word(high, Word{WordKind::Number, false, term});
            return high;
        }
        if (low == high || low == (high ^ kSignBit) || !is_free(low)) continue;
        put_word(high, Word{WordKind::Number, true, term});
        put_word(low, Word{WordKind::Number, false, term});
        return std::uint64_t{high} << 32 | low;
    }
    ::fixy::fatal("{} draws give no free number, so the kept addresses cover too many words", kMaxAttempts);
}

void TermTable::report_term(TermId term, std::uint32_t depth) const noexcept {
    constexpr ::fixy::FixedArray<::fixy::TextView, 6> buffers{"first", "second", "third", "scalar", "output", "run"};
    constexpr ::fixy::FixedArray<::fixy::TextView, 13> names{
        "leaf", "constant", "+", "-", "*", "/", "sqrt", "fma", "fms", "fnma", "fnms", "widen", "narrow"};
    auto const say = [](::fixy::TextView text) noexcept { ::fixy::report(::fixy::Sink::Err, "{}", text); };
    Term const parts = at(term);
    ::fixy::TextView const name = *names.get(static_cast<std::size_t>(parts.kind)).expect("each kind has a name");
    if (parts.kind == TermKind::Leaf) {
        say(*buffers.get(parts.a >> 24).expect("each buffer has a name"));
        if (parts.a >> 24 == static_cast<unsigned>(BufferKind::Run)) {
            ::fixy::report(::fixy::Sink::Err, "{}", parts.a & 0xFFFFFF);
        }
        ::fixy::report(::fixy::Sink::Err, "[{}]", parts.b);
        return;
    }
    if (parts.kind == TermKind::Constant) {
        ::fixy::report(::fixy::Sink::Err, "0x{}", ::fixy::Hex<16>{parts.bits});
        return;
    }
    if (depth == 0) {
        say("..");
        return;
    }
    if (parts.kind <= TermKind::Divide) {
        say("(");
        report_term(TermId{parts.a}, depth - 1);
        ::fixy::report(::fixy::Sink::Err, " {} ", name);
        report_term(TermId{parts.b}, depth - 1);
        say(")");
        return;
    }
    ::fixy::report(::fixy::Sink::Err, "{}(", name);
    report_term(TermId{parts.a}, depth - 1);
    if (is_fused(parts.kind)) {
        say(", ");
        report_term(TermId{parts.b}, depth - 1);
        say(", ");
        report_term(TermId{parts.c}, depth - 1);
    }
    say(")");
}

}  // namespace crucible::test::order
