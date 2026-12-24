#pragma once

// The fold of a fact over the parts of a class, one time for each class in a
// translation unit.
//
// A walk of foundation/core/TypeWalk.h asks one question with the answer yes or
// no, and it lists each type one time.  So a walk does not know where a part
// stands in its class, or how often.  A fold gives each class one answer: it
// joins what the class itself states with the answers of its bases and of its
// members, each one at its place.  A reader then asks the answer, and it has no
// walk of its own.
//
// Fact
//   A fact is a class that is no template of a caller, with these members:
//
//     Answer                          what the unit keeps for one class
//     State                           what one fold holds until its end.  Its
//                                     first field is a FoldedClass const&
//     Inner                           the fact whose answers of the parts the
//                                     fold joins: the fact itself, or a
//                                     smaller one
//     key                             the key of a kept answer (FactKey)
//     open_class(state)               the step before the first part
//     join_leaf(state, place)         a part that is no class
//     join_class(state, place, inner) a part that is a class or a union, with
//                                     its answer
//     close_class(state)              the answer after the last part
//     answer_for_hidden_state(type)   the answer for a class that is not empty
//                                     and shows no part to reflection
//
//   A fact reads the marks of the class (TypeParts) and the place of a part.
//   It reads no base and no member, and it names no class of a caller.
//
// Own bytes
//   A fold follows only what a class holds by value.  A class cannot hold
//   itself by value, so the fold ends.  The elements of an owner stand
//   elsewhere and can lead back to the class, and a kept answer that asks for
//   itself does not compile.  A fact about those elements is a walk that asks
//   the kept answer of each class that it reaches.
//
// Rules of the engine
//   The rules are those of a walk, with the same messages:
//     - A class that the unit only declares stops the build.  For a class that
//       hides its state, the fact gives the answer, as the predicate of a walk
//       does at such a class (UnreadClassRule).
//     - A closure has no kept answer, because its type is new in each unit.
//       The fold of the class that holds it reads the closure again.
//     - A fact that reads no brand keeps one answer for all brands of a class
//       (brand_free_type_).
//
//   The read of the kept parts also runs two checks that a fold does not run.
//   The check of the brands of the members serves the gates about borrows, and
//   such a gate reads the kept parts itself.  The check of raw words stops at a
//   type argument that no member names, and a fact takes each such argument as
//   a value that the words can hold.
//
// Cost
//   One fold reads the lists of a class one time.  The kept parts of
//   foundation/core/TypeParts.h cannot serve it, because they drop each
//   arithmetic member.  So it reads only the marks from there, which costs
//   less than the kept parts of each class below it.  Complexity: linear in
//   the bases and the members of each class that the unit asks about.

#include <foundation/core/TypeParts.h>
#include <foundation/core/TypeWalk.h>
#include <foundation/reflect/Members.h>
#include <foundation/reflect/TypeComponents.h>

#include <cstddef>
#include <meta>

namespace foundation::core::detail {

// The key of a kept answer: one answer for all brands of a class, or one for
// each type.
enum class FactKey : unsigned char {
    brand_free,
    full_type,
};

// The place of one part in its class: a base, or a data member.
struct PartPlace final {
    // The base or the member itself.
    std::meta::info part{};
    // The bare type of the part.  For an array it is the type of an element,
    // and for a reference it is the type of the target.
    std::meta::info type{};
    // The offset of the first byte, the bytes of one element, and the count of
    // the elements.  A virtual base has no constant place, so its offset is 0.
    std::size_t first = 0;
    std::size_t bytes = 0;
    std::size_t count = 1;
    // The first bit and the count of the bits of a bit-field.
    std::size_t first_bit = 0;
    std::size_t bit_count = 0;
    bool is_base = false;
    bool is_virtual_base = false;
    bool is_reference = false;
    bool is_array = false;
    bool is_bit_field = false;
};

// One class while a fold reads it: its lists, its marks, and the state of the
// core that owns its storage, or a null reflection.
struct FoldedClass final {
    std::meta::info type{};
    std::vector<std::meta::info> bases{};
    std::vector<std::meta::info> members{};
    TypeParts marks{};
    std::meta::info storage_state{};

    // Reads the lists and the marks of a complete class, and gives false for a
    // class that is not empty and shows no part, such as one that holds only an
    // unnamed bit-field.  The read fills the object in place, because the
    // compiler evaluates the copy of each field of a returned one.
    //
    // It reads a class and never a namespace.  `loop derive walk-units` follows
    // no member call in a header, so the read is a member, as the read of the
    // walk engine is.  Through a free function, each check file that asks for a
    // record would join the walk units.
    [[nodiscard]] consteval bool read(std::meta::info read_type) {
        type = read_type;
        std::meta::access_context const unchecked = std::meta::access_context::unchecked();
        bases = std::meta::bases_of(type, unchecked);
        members = std::meta::nonstatic_data_members_of(type, unchecked);
        if (bases.empty() && members.empty() && !std::meta::is_empty_type(type)) return false;
        storage_state = storage_core_state_(bases);
        read_marks_(marks, type);
        read_core_owner_(marks, type, storage_state);
        return true;
    }
};

// The place of a base.
[[nodiscard]] consteval PartPlace place_of_base_(std::meta::info base) {
    PartPlace place{};
    place.part = base;
    place.type = std::meta::dealias(std::meta::remove_cv(std::meta::type_of(base)));
    place.bytes = std::meta::size_of(place.type);
    place.is_base = true;
    place.is_virtual_base = std::meta::is_virtual(base);
    if (!place.is_virtual_base) place.first = ::foundation::reflect::byte_offset_of(base);
    return place;
}

// The place of a data member.
[[nodiscard]] consteval PartPlace place_of_member_(std::meta::info member) {
    PartPlace place{};
    place.part = member;
    std::meta::info const declared = std::meta::dealias(std::meta::type_of(member));
    place.first = ::foundation::reflect::byte_offset_of(member);
    if (std::meta::is_reference_type(declared)) {
        place.type = ::foundation::reflect::bare_type(declared);
        place.bytes = sizeof(void*);
        place.is_reference = true;
        return place;
    }
    std::meta::info const held = std::meta::dealias(std::meta::remove_cv(declared));
    place.type = held;
    if (std::meta::is_array_type(held)) {
        place.type = std::meta::dealias(std::meta::remove_cv(std::meta::remove_all_extents(held)));
        place.is_array = true;
    }
    place.bytes = std::meta::size_of(place.type);
    if (place.is_array) place.count = std::meta::size_of(held) / place.bytes;
    if (std::meta::is_bit_field(member)) {
        place.is_bit_field = true;
        place.first_bit = ::foundation::reflect::bit_offset_of(member);
        place.bit_count = std::meta::bit_size_of(member);
    }
    return place;
}

template <class Fact>
[[nodiscard]] consteval typename Fact::Answer fold_class_(std::meta::info type);

// The kept answer of a fact for one class.  The rule specialization-home refuses
// a specialization of it outside this header.
template <class Fact, class Class>
inline constexpr typename Fact::Answer kept_fact_v = ::foundation::core::detail::fold_class_<Fact>(^^Class);

// The kept answer of a class or a union that is no closure.
template <class Fact>
[[nodiscard]] consteval typename Fact::Answer const& read_kept_fact_(std::meta::info type) {
    std::meta::info const key = Fact::key == FactKey::brand_free ? brand_free_type_(type) : type;
    std::meta::info const arguments[] = {^^Fact, key};
    return std::meta::extract<typename Fact::Answer const&>(std::meta::substitute(^^kept_fact_v, arguments));
}

// Joins one part to the state of the fold.
template <class Fact>
consteval void join_place_(typename Fact::State& state, PartPlace const& place) {
    using Inner = typename Fact::Inner;
    if (place.is_reference || !is_class_or_union_(place.type)) {
        Fact::join_leaf(state, place);
    } else if (is_closure_class_(place.type)) {
        Fact::join_class(state, place, ::foundation::core::detail::fold_class_<Inner>(place.type));
    } else {
        Fact::join_class(state, place, ::foundation::core::detail::read_kept_fact_<Inner>(place.type));
    }
}

// The fold of one class.
template <class Fact>
[[nodiscard]] consteval typename Fact::Answer fold_class_(std::meta::info type) {
    if (!std::meta::is_complete_type(type)) {
        stop_at_unread_class_(type);
        return typename Fact::Answer{};
    }
    FoldedClass folded{};
    if (!folded.read(type)) return Fact::answer_for_hidden_state(type);
    typename Fact::State state{folded};
    Fact::open_class(state);
    std::meta::info const* const bases = folded.bases.data();
    std::size_t const base_total = folded.bases.size();
    for (std::size_t index = 0; index < base_total; ++index) {
        ::foundation::core::detail::join_place_<Fact>(state, place_of_base_(bases[index]));
    }
    std::meta::info const* const members = folded.members.data();
    std::size_t const member_total = folded.members.size();
    for (std::size_t index = 0; index < member_total; ++index) {
        ::foundation::core::detail::join_place_<Fact>(state, place_of_member_(members[index]));
    }
    return Fact::close_class(state);
}

// The answer of a fact for a class or a union.  The type is bare.
template <class Fact>
[[nodiscard]] consteval typename Fact::Answer fact_of_class_(std::meta::info type) {
    if (is_closure_class_(type)) return ::foundation::core::detail::fold_class_<Fact>(type);
    return ::foundation::core::detail::read_kept_fact_<Fact>(type);
}

}  // namespace foundation::core::detail
