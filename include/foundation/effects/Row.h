#pragma once

// A row is the set of effect atoms a computation may exercise, spelled
// two ways that must always agree.
//
// Row<Es...> is the type-level spelling: the atoms are template
// arguments, membership and subset are folds over the pack, and the
// canonical form sorts by underlying value so that two spellings of one
// set are one type.  Every signature that names a row names this form.
//
// EffectRowLattice is the value-level spelling: the same set as a
// 64-bit mask, so that a grade can be compared at runtime inside an
// enforced precondition, where a consteval-only comparison would not
// instantiate.  Every operation is one bitwise primitive with the same
// meaning at compile time and at runtime.  It is the first Row in the
// sense of foundation/algebra/Lattice.h: a bounded lattice whose
// elements are built from atoms and asked whether they hold one.
//
// row_descriptor is the one-way projection from the first spelling to
// the second.  Code that must keep the atom pack itself keeps naming
// Row<Es...>.

#include <foundation/ByteSeal.h>
#include <foundation/Platform.h>
#include <foundation/algebra/Lattice.h>
#include <foundation/contracts/Pre.h>
#include <foundation/core/Side.h>
#include <foundation/core/Text.h>
#include <foundation/effects/Effect.h>
#include <foundation/reflect/EnumName.h>

#include <array>
#include <bit>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <meta>
#include <type_traits>
#include <utility>
#include <vector>

namespace foundation::core::side {

// The row on the right of a difference or an intersection of effect rows.
// It selects the atoms of the row on the left, so the two rows have two
// roles, and a call cannot swap them.
struct RowFilter final {};

}  // namespace foundation::core::side

namespace foundation::effects {

template <Effect... Es>
struct Row {
    static constexpr std::size_t size = sizeof...(Es);
};

using EmptyRow = Row<>;

// Each answer below about a row is a function at namespace scope that is
// not a template, or a concept that reads one, so no translation unit can
// specialize it.  A variable template or a class template in its place is
// a door: a specialization for a row that no header instantiates first
// gives that row an effect, and every context gate then admits a context
// that owns no such effect.
namespace detail {

// True when type reflects a specialization of Row, read through its
// aliases, with no qualifier.
[[nodiscard]] consteval bool is_row_specialization(std::meta::info type) {
    const std::meta::info dealiased = std::meta::dealias(type);
    return std::meta::has_template_arguments(dealiased) && std::meta::template_of(dealiased) == ^^Row;
}

// Declared and not defined, and not constexpr.  A constant evaluation
// that calls it fails, and the diagnostic gives its name as the reason.
void type_is_not_an_effect_row() noexcept;

}  // namespace detail

// True when the type is a row.  Top-level cv and reference are stripped,
// so that a concept fed a forwarding-reference deduction still recognizes
// the row.
[[nodiscard]] consteval bool is_effect_row(std::meta::info type) {
    return detail::is_row_specialization(std::meta::remove_cvref(std::meta::dealias(type)));
}

template <class T>
concept IsEffectRow = is_effect_row(^^T);

// The sort key is the Effect underlying value.  The row hash that keys
// the federation cache is permutation-invariant and set-semantic, so
// sorting on anything else would let two rows share a hash while
// differing as types.
template <typename R>
struct canonical_row;

namespace detail {

// The sort is O(N²).  N is one row's atom count, which the effect
// catalog caps at 64, so a faster sort would only add compile-time
// template machinery.
template <Effect... Es>
[[nodiscard]] consteval auto compute_canonical_effect_pack() noexcept {
    struct Result {
        std::array<Effect, sizeof...(Es) == 0 ? 1 : sizeof...(Es)> data{};
        std::size_t count = 0;
    };
    Result r{};
    if constexpr (sizeof...(Es) == 0) {
        return r;
    } else {
        std::array<Effect, sizeof...(Es)> raw{Es...};
        using U = std::underlying_type_t<Effect>;
        for (std::size_t i = 0; i < raw.size(); ++i) {
            for (std::size_t j = i + 1; j < raw.size(); ++j) {
                if (static_cast<U>(raw[j]) < static_cast<U>(raw[i])) {
                    Effect const tmp = raw[i];
                    raw[i] = raw[j];
                    raw[j] = tmp;
                }
            }
        }
        std::size_t out = 0;
        for (std::size_t i = 0; i < raw.size(); ++i) {
            if (i == 0 || raw[i] != raw[i - 1]) {
                r.data[out++] = raw[i];
            }
        }
        r.count = out;
        return r;
    }
}

template <Effect... Es>
inline constexpr auto canonical_effect_pack_v = compute_canonical_effect_pack<Es...>();

}  // namespace detail

template <>
struct canonical_row<Row<>> {
    using type = Row<>;
};

template <Effect E0, Effect... Es>
struct canonical_row<Row<E0, Es...>> {
private:
    // Only the decltype below names build, so no call instantiates its body.
    // The body keeps its definition in this header.
    template <std::size_t... Is>
    static auto build(std::index_sequence<Is...>) -> Row<detail::canonical_effect_pack_v<E0, Es...>.data[Is]...> {
        return {};
    }

public:
    using type = decltype(build(std::make_index_sequence<detail::canonical_effect_pack_v<E0, Es...>.count>{}));
};

template <typename R>
inline constexpr std::size_t row_pack_size_v = R::size;

// The number of atoms that the row names, duplicates counted, as
// row_pack_size_v counts them.  The count comes from the template
// arguments of the row, so no member of the class plays a part.  A type
// that is not a row has no size, and a call for one is not a constant
// expression.
[[nodiscard]] consteval std::size_t row_size(std::meta::info row) {
    if (!detail::is_row_specialization(row)) detail::type_is_not_an_effect_row();
    return std::meta::template_arguments_of(std::meta::dealias(row)).size();
}

namespace detail {

// The value of the last enumerator of the enumeration Atom, which reflection
// reads.  It is a variable template, so only a unit that names it runs the
// walk.  The enumerators of Effect are the positions 0 thru this value, one
// for each atom, so a value at or below it names an enumerator, and a value
// above it names none (the check file of this header pins effect_count to
// it).
template <::foundation::reflect::ScopedEnum Atom>
inline constexpr std::underlying_type_t<Atom> last_enumerator_value_of = static_cast<std::underlying_type_t<Atom>>(
    ::foundation::reflect::detail::enumerator_at<Atom>(::foundation::reflect::enum_count<Atom> - 1));

}  // namespace detail

struct EffectRowLattice {
    using element_type = std::uint64_t;
    using atom_type = Effect;

    // A row bounds the effects that a computation can do.  A larger row
    // promises less and is the weaker claim.
    static constexpr ::foundation::algebra::ClaimOrientation claim_orientation =
        ::foundation::algebra::ClaimOrientation::weaker_is_higher;

    [[nodiscard]] static constexpr element_type bottom() noexcept { return 0; }

    [[nodiscard]] static constexpr element_type top() noexcept {
        return (effect_count == 0) ? element_type{0} : ((element_type{1} << effect_count) - element_type{1});
    }

    // Subset test.  Every bit of a is also in b exactly when a & ~b is
    // empty.
    [[nodiscard]] static constexpr bool leq(element_type a, element_type b) noexcept { return (a & ~b) == 0; }

    [[nodiscard]] static constexpr element_type join(element_type a, element_type b) noexcept { return a | b; }

    [[nodiscard]] static constexpr element_type meet(element_type a, element_type b) noexcept { return a & b; }

    // The row containing one atom, and the membership test.  These two
    // are what make the mask a Row and not just a bounded lattice.  The atom
    // is a named enumerator of Effect: a cast of a number past the last one
    // names no atom, and its shift sets a bit past the top of the lattice, or
    // shifts past the width of the word.  A constant atom folds the check
    // away.
    [[nodiscard]] static constexpr element_type single(Effect atom) noexcept {
        CRUCIBLE_PRE(static_cast<std::uint8_t>(atom) <= detail::last_enumerator_value_of<Effect>);
        return element_type{1} << static_cast<std::uint8_t>(atom);
    }
    [[nodiscard]] static constexpr bool contains(element_type row, Effect atom) noexcept {
        return (row & single(atom)) != 0;
    }

    [[nodiscard]] static consteval ::foundation::core::TextView name() noexcept { return "EffectRow"; }

    // A singleton sub-lattice whose one element is the pinned atom set.
    // Every operation returns that element, so the lattice axioms are
    // satisfied without inspecting anything, and the grade can live in
    // the type instead of in a runtime field.
    template <Effect... Atoms>
    struct At {
        static constexpr std::uint64_t value =
            ((std::uint64_t{1} << static_cast<std::uint8_t>(Atoms)) | ... | std::uint64_t{0});

        struct element_type {
            constexpr element_type() noexcept = default;
            [[nodiscard]] constexpr bool operator==(element_type) const noexcept { return true; }
        };
        static_assert(std::is_empty_v<element_type>,
                      "At<Atoms...>::element_type must be empty so that the grade slot of the "
                      "grading substrate collapses to 0 bytes.");

        [[nodiscard]] static constexpr element_type bottom() noexcept { return {}; }
        [[nodiscard]] static constexpr element_type top() noexcept { return {}; }
        [[nodiscard]] static constexpr bool leq(element_type, element_type) noexcept { return true; }
        [[nodiscard]] static constexpr element_type join(element_type, element_type) noexcept { return {}; }
        [[nodiscard]] static constexpr element_type meet(element_type, element_type) noexcept { return {}; }

        [[nodiscard]] static consteval ::foundation::core::TextView name() noexcept { return "EffectRow::At"; }

        [[nodiscard]] static constexpr std::uint64_t bits() noexcept { return value; }
    };
};

// The mask of the row: bit n is the atom whose underlying value is n.  A
// type carrying no row maps to the empty mask, which is below every
// descriptor.  That answer is safe rather than meaningful: such a type
// has no business being queried.  The function is not a template, so no
// translation unit can specialize the mask of a row.  It is the one walk
// of the atoms of a row, and the membership and the subrow test read the
// mask.  Complexity: linear in the size of the row.
[[nodiscard]] consteval EffectRowLattice::element_type row_descriptor(std::meta::info row) {
    EffectRowLattice::element_type mask = 0;
    if (!detail::is_row_specialization(row)) return mask;
    for (const std::meta::info argument : std::meta::template_arguments_of(std::meta::dealias(row))) {
        mask = EffectRowLattice::join(mask, EffectRowLattice::single(std::meta::extract<Effect>(argument)));
    }
    return mask;
}

// True when the row names the effect.  A type that is not a row has the
// empty mask, so it names no effect.  Complexity: linear in the size of the
// row.
[[nodiscard]] consteval bool row_contains(std::meta::info row, Effect effect) {
    return EffectRowLattice::contains(row_descriptor(row), effect);
}

namespace detail {

template <typename R, Effect E>
struct row_insert_unique;

template <Effect... Es, Effect E>
struct row_insert_unique<Row<Es...>, E> {
    using type = std::conditional_t<((Es == E) || ...), Row<Es...>, Row<Es..., E>>;
};

template <typename R, Effect E>
using row_insert_unique_t = typename row_insert_unique<R, E>::type;

template <typename R1, typename R2>
struct row_union_recursive;

template <typename R1>
struct row_union_recursive<R1, Row<>> {
    using type = R1;
};

template <typename R1, Effect Head, Effect... Tail>
struct row_union_recursive<R1, Row<Head, Tail...>> {
    using type = typename row_union_recursive<row_insert_unique_t<R1, Head>, Row<Tail...>>::type;
};

template <typename...>
struct row_concat;

template <>
struct row_concat<> {
    using type = Row<>;
};

template <Effect... Xs>
struct row_concat<Row<Xs...>> {
    using type = Row<Xs...>;
};

template <Effect... Xs, Effect... Ys, typename... Rest>
struct row_concat<Row<Xs...>, Row<Ys...>, Rest...> {
    using type = typename row_concat<Row<Xs..., Ys...>, Rest...>::type;
};

template <typename R1, typename R2>
struct row_difference_impl;

template <Effect... E1s, typename R2>
struct row_difference_impl<Row<E1s...>, R2> {
    template <Effect E>
    using keep_or_drop = std::conditional_t<row_contains(^^R2, E), Row<>, Row<E>>;

    using type = typename row_concat<keep_or_drop<E1s>...>::type;
};

template <typename R1, typename R2>
struct row_intersection_impl;

template <Effect... E1s, typename R2>
struct row_intersection_impl<Row<E1s...>, R2> {
    template <Effect E>
    using keep_or_drop = std::conditional_t<row_contains(^^R2, E), Row<E>, Row<>>;

    using type = typename row_concat<keep_or_drop<E1s>...>::type;
};

}  // namespace detail

// The algebra of rows: the canonical form of a row, and the union, the
// difference and the intersection of two rows.  Each result is a function at
// namespace scope that is not a template, and each public name is an alias
// template that splices the result.  So no translation unit can specialize a
// result of the algebra, and the effect row of a function is the row that the
// algebra gives.  Each result sorts its atoms by the underlying value of
// Effect, and it holds one copy of each atom.
namespace detail {

// True when the type is a specialization of Row with no qualifier, read
// through its aliases.  The canonical form and the union take such a type,
// and so does the left row of a difference or an intersection.  A const row
// is no such type, although is_row_specialization admits it.
[[nodiscard]] consteval bool is_unqualified_row(std::meta::info type) {
    const std::meta::info dealiased = std::meta::dealias(type);
    return is_row_specialization(dealiased) && !std::meta::is_const_type(dealiased)
        && !std::meta::is_volatile_type(dealiased);
}

template <typename R>
concept UnqualifiedRow = is_unqualified_row(^^R);

// The atoms of the left row that a filter keeps: the atoms that the filter
// row names, for an intersection, or the atoms that it does not name, for a
// difference.
enum class FilterKeeps : std::uint8_t {
    named_atoms,
    unnamed_atoms
};

// A set of atoms in a constant evaluation, with one bit for each value of
// the underlying type of Effect.  An atom that the catalog does not name
// keeps its bit, so a set checks no atom against the catalog.
class AtomSet {
public:
    // Adds each atom that the row names.  A second copy of an atom changes
    // nothing.  Complexity: linear in the size of the row.
    consteval void add_atoms_of(std::meta::info row) {
        for (const std::meta::info argument : std::meta::template_arguments_of(std::meta::dealias(row))) {
            add_(std::meta::extract<Effect>(argument));
        }
    }

    // The set of the atoms of this set that the filter keeps.  The mask of
    // the filter row and the test of each atom read the catalog, as
    // row_contains reads it.  The empty set reads no atom of the filter row.
    // Complexity: linear in the size of the filter row and in the largest
    // value of this set.
    [[nodiscard]] consteval AtomSet filtered_by(core::Side<core::side::RowFilter, std::meta::info> const& filter,
                                                FilterKeeps keeps) const {
        AtomSet kept{};
        if (end_ == 0) return kept;
        const EffectRowLattice::element_type named = row_descriptor(filter.value());
        const bool keeps_named = keeps == FilterKeeps::named_atoms;
        for (std::size_t value = 0; value < end_; ++value) {
            const Effect atom = static_cast<Effect>(value);
            if (holds_(atom) && EffectRowLattice::contains(named, atom) == keeps_named) kept.add_(atom);
        }
        return kept;
    }

    // The row of the atoms of the set, in the order of their underlying
    // values.  Complexity: linear in the largest value of the set.
    [[nodiscard]] consteval std::meta::info row() const {
        std::vector<std::meta::info> arguments;
        for (std::size_t value = 0; value < end_; ++value) {
            const Effect atom = static_cast<Effect>(value);
            if (holds_(atom)) arguments.push_back(std::meta::reflect_constant(atom));
        }
        return std::meta::substitute(^^Row, arguments);
    }

private:
    using underlying_type = std::underlying_type_t<Effect>;
    static constexpr std::size_t word_bits = 64;
    static constexpr std::size_t value_count = std::size_t{1} << (8 * sizeof(underlying_type));

    consteval void add_(Effect atom) noexcept {
        const std::size_t value = static_cast<underlying_type>(atom);
        words_[value / word_bits] |= std::uint64_t{1} << (value % word_bits);
        if (value >= end_) end_ = value + 1;
    }

    [[nodiscard]] consteval bool holds_(Effect atom) const noexcept {
        const std::size_t value = static_cast<underlying_type>(atom);
        return ((words_[value / word_bits] >> (value % word_bits)) & std::uint64_t{1}) != 0;
    }

    std::uint64_t words_[value_count / word_bits] = {};
    // One past the largest value of the set, and 0 for the empty set.
    std::size_t end_ = 0;
};

}  // namespace detail

// The canonical row of a row: its atoms in the order of their underlying
// values, with one copy of each atom.  The catalog plays no part.  A type
// that is not a row with no qualifier has no canonical row, and a call for
// one is not a constant expression.  Complexity: linear in the size of the
// row.
[[nodiscard]] consteval std::meta::info canonical_row_of(std::meta::info row) {
    if (!detail::is_unqualified_row(row)) detail::type_is_not_an_effect_row();
    detail::AtomSet atoms{};
    atoms.add_atoms_of(row);
    return atoms.row();
}

// The canonical row of the atoms of two rows.  The catalog plays no part.
// The union is commutative, so the two arguments can swap with no change of
// the result.  Complexity: linear in the sum of the two sizes.
[[nodiscard]] consteval std::meta::info row_union_of(std::meta::info first, std::meta::info second) {
    if (!detail::is_unqualified_row(first) || !detail::is_unqualified_row(second)) {
        detail::type_is_not_an_effect_row();
    }
    detail::AtomSet atoms{};
    atoms.add_atoms_of(first);
    atoms.add_atoms_of(second);
    return atoms.row();
}

// The canonical row of the atoms of the row that the filter does not name.
// A filter that is not a row has the empty mask, so it names no atom.
// Complexity: linear in the sum of the two sizes.
[[nodiscard]] consteval std::meta::info
row_difference_of(std::meta::info row, core::Side<core::side::RowFilter, std::meta::info> const& filter) {
    if (!detail::is_unqualified_row(row)) detail::type_is_not_an_effect_row();
    detail::AtomSet atoms{};
    atoms.add_atoms_of(row);
    return atoms.filtered_by(filter, detail::FilterKeeps::unnamed_atoms).row();
}

// The canonical row of the atoms of the row that the filter names.  A filter
// that is not a row has the empty mask, so the result is the empty row.
// Complexity: linear in the sum of the two sizes.
[[nodiscard]] consteval std::meta::info
row_intersection_of(std::meta::info row, core::Side<core::side::RowFilter, std::meta::info> const& filter) {
    if (!detail::is_unqualified_row(row)) detail::type_is_not_an_effect_row();
    detail::AtomSet atoms{};
    atoms.add_atoms_of(row);
    return atoms.filtered_by(filter, detail::FilterKeeps::named_atoms).row();
}

template <typename R>
    requires detail::UnqualifiedRow<R>
using canonical_row_t = [:canonical_row_of(^^R):];

template <typename R>
inline constexpr std::size_t row_unique_size_v = row_pack_size_v<canonical_row_t<R>>;

template <typename R1, typename R2>
    requires detail::UnqualifiedRow<R1> && detail::UnqualifiedRow<R2>
using row_union_t = [:row_union_of(^^R1, ^^R2):];

template <typename R1, typename R2>
    requires detail::UnqualifiedRow<R1>
using row_difference_t = [:row_difference_of(^^R1, core::side_as<core::side::RowFilter>(^^R2)):];

template <typename R1, typename R2>
    requires detail::UnqualifiedRow<R1>
using row_intersection_t = [:row_intersection_of(^^R1, core::side_as<core::side::RowFilter>(^^R2)):];

// True when each atom of the narrow row is in the wide row: the mask of
// the narrow row is below the mask of the wide row.  A type that is not a
// row is no subrow and has no subrow.  Complexity: linear in the sum of the
// two sizes.
[[nodiscard]] consteval bool is_subrow(std::meta::info narrow, std::meta::info wide) {
    if (!detail::is_row_specialization(narrow) || !detail::is_row_specialization(wide)) return false;
    return EffectRowLattice::leq(row_descriptor(narrow), row_descriptor(wide));
}

template <typename R1, typename R2>
concept Subrow = is_subrow(^^R1, ^^R2);

// The row of every atom the catalog declares, in declaration order, which
// is the canonical row order.  The list is written out, so that no
// includer walks the enum.  The check file of this header derives the row
// from the enum and pins this list to it, so a new atom cannot stay out.
using every_effect_row =
    Row<Effect::Alloc, Effect::IO, Effect::Block, Effect::Bg, Effect::Init, Effect::Test, Effect::Nondet, Effect::Div>;

namespace detail {
// The primary template is left undefined so that a non-Row argument
// fails as an incomplete type at the alias.  A defined fallback would
// hand the caller a grade that silently means nothing.
template <typename R>
struct effect_row_to_at;

template <Effect... Es>
struct effect_row_to_at<Row<Es...>> {
    using type = EffectRowLattice::template At<Es...>;
};
}  // namespace detail

template <typename R>
using effect_row_to_at_t = typename detail::effect_row_to_at<R>::type;

// EffectMask is the runtime dual of the type-level `Row<Es...>`: a
// value-level set of Effect atoms that can be recorded, transmitted and
// compared against a declared row.
//
// The carrier is the lattice element, so a mask and the descriptor of a
// row are one encoding: bit n is the atom whose underlying value is n.
//
// Effect is position-encoded, so this newtype does the position-to-mask
// shift itself: `set(Effect::Bg)` sets bit 3.
//
// IsEffectRow strips cv-qualifiers and references, so the projections
// below take a qualified Row type as well as a bare one.
//
// The seal refuses each route from bytes to a mask: decode, std::bit_cast
// and the checked lifetime start.  A mask from bytes could hold a bit past
// the last atom, which from_raw refuses, and raw() would give it out again.
// So each mask comes from a door that holds the valid bits.
class [[nodiscard]] EffectMask {
public:
    using underlying_type = EffectRowLattice::element_type;

private:
    underlying_type bits_{0};
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};

    struct from_raw_tag_t {};
    constexpr EffectMask(from_raw_tag_t, underlying_type b) noexcept : bits_{b} {}

    [[nodiscard]] static constexpr underlying_type bit_for(Effect e) noexcept { return EffectRowLattice::single(e); }

    // Effect occupies positions 0 through effect_count - 1, so the top of
    // the lattice is the full valid-bit mask.  A bit above that names no
    // atom.
    static constexpr underlying_type valid_mask = EffectRowLattice::top();

public:
    constexpr EffectMask() noexcept = default;

    constexpr EffectMask(EffectMask const&) = default;
    constexpr EffectMask(EffectMask&&) = default;
    constexpr EffectMask& operator=(EffectMask const&) = default;
    constexpr EffectMask& operator=(EffectMask&&) = default;
    ~EffectMask() = default;

    // A bit above the valid mask names no atom and is poison from a
    // buggy or hostile peer.  Without the mask it would round-trip back
    // out through `raw()`.
    //
    // A poisoned mask ends the process in each build.  The check is
    // CRUCIBLE_FATAL_INVARIANT and not a precondition macro.  A
    // precondition macro lowers to `[[assume(sanitized == b)]]` under the
    // ignore semantic, and the poisoned bits would then pass with no
    // check.  The `if consteval` branch keeps the compile-time rejection.
    [[nodiscard]] static constexpr EffectMask from_raw(underlying_type b) noexcept {
        underlying_type const sanitized = b & valid_mask;
        // `__builtin_trap` is not a constant expression, so a
        // compile-time call with a poisoned input is a hard error.
        if consteval {
            if (sanitized != b) {
                __builtin_trap();
            }
        }
        CRUCIBLE_FATAL_INVARIANT(sanitized == b);
        return EffectMask{from_raw_tag_t{}, sanitized};
    }

    // The atom is a named enumerator of Effect (EffectRowLattice::single).
    constexpr void set(Effect e) noexcept { bits_ = bits_ | bit_for(e); }
    constexpr void unset(Effect e) noexcept { bits_ = bits_ & ~bit_for(e); }
    constexpr void clear() noexcept { bits_ = 0; }

    [[nodiscard]] constexpr bool test(Effect e) const noexcept { return (bits_ & bit_for(e)) != underlying_type{0}; }
    [[nodiscard]] constexpr bool none() const noexcept { return bits_ == 0; }
    [[nodiscard]] constexpr bool any() const noexcept { return bits_ != 0; }
    [[nodiscard]] constexpr int popcount() const noexcept { return std::popcount(bits_); }
    [[nodiscard]] constexpr underlying_type raw() const noexcept { return bits_; }

    // The bits alone compare.  The seal holds no value, and its type has no
    // compare, so a defaulted compare would be deleted.
    [[nodiscard]] friend constexpr bool operator==(EffectMask left, EffectMask right) noexcept {
        return left.bits_ == right.bits_;
    }

    [[nodiscard]] friend constexpr EffectMask operator|(EffectMask a, EffectMask b) noexcept {
        return EffectMask{from_raw_tag_t{}, a.bits_ | b.bits_};
    }
    [[nodiscard]] friend constexpr EffectMask operator&(EffectMask a, EffectMask b) noexcept {
        return EffectMask{from_raw_tag_t{}, a.bits_ & b.bits_};
    }
    [[nodiscard]] friend constexpr EffectMask operator^(EffectMask a, EffectMask b) noexcept {
        return EffectMask{from_raw_tag_t{}, a.bits_ ^ b.bits_};
    }
    // The complement stays inside the valid mask.  A plain bitwise NOT
    // would set every bit above the last atom, which is the poison that
    // from_raw refuses.
    [[nodiscard]] friend constexpr EffectMask operator~(EffectMask a) noexcept {
        return EffectMask{from_raw_tag_t{}, ~a.bits_ & valid_mask};
    }
};

template <Effect... Es>
[[nodiscard]] constexpr EffectMask bits_for() noexcept {
    EffectMask result{};
    (result.set(Es), ...);
    return result;
}

template <Effect... Es>
[[nodiscard]] constexpr EffectMask bits_from_row_pack(Row<Es...>) noexcept {
    return bits_for<Es...>();
}

template <IsEffectRow R>
[[nodiscard]] constexpr EffectMask bits_from_row() noexcept {
    return bits_from_row_pack(std::remove_cvref_t<R>{});
}

// A sample bit outside the declared row is effect drift.
template <IsEffectRow R>
[[nodiscard]] constexpr bool row_subsumes_bits(EffectMask sample) noexcept {
    auto row_bits = bits_from_row<R>();
    auto outside = sample & ~row_bits;
    return outside.none();
}

template <IsEffectRow R>
[[nodiscard]] constexpr bool bits_subsumes_row(EffectMask sample) noexcept {
    auto row_bits = bits_from_row<R>();
    auto missing = row_bits & ~sample;
    return missing.none();
}

}  // namespace foundation::effects
