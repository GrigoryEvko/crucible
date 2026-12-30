#pragma once

// The pairs of the fields of two or more classes, by name.
//
//   gather_fields<Target, Rule>(sources...)
//                       a new Target, whose each field takes the value of the
//                       field of its name in one of the sources
//   scatter_fields<Rule>(source, targets...)
//                       gives each field of source to the field of its name in
//                       one of the targets.  False when the rule refused a
//                       value
//   FieldRule<Rule>     a class with no state whose call converts a field
//
// A conversion between two classes that names each field by hand loses a new
// field in silence: the field has an initializer, so the compiler gives no
// warning about a list without it.  The two doors read the fields by
// reflection, and a field that has no pair stops the build with its name.
//
// Pairs
//   A field pairs with the one field of its name in the classes of the other
//   side.  A field with no partner, or with a partner in two classes, is an
//   error of the compiler, on each side.  A field with the mark local_part or
//   pad_part of foundation/core/Equatable.h takes no part: the value of a local
//   part has no meaning outside its process or its object, and a pad part holds
//   no value.  A marked field with a partner is an error too, because the pair
//   would lose a value that the other side has.  A field that is not public
//   needs a mark.  A class with a base class has fields that this walk does not
//   read, so it is refused, and so is a bit-field.
//
// Values
//   Two fields of one type copy.  Two fields of two types go through the rule:
//   Rule{}(from, std::type_identity<To>{}) gives the To, or an Option of it.  An
//   empty Option refuses the value, and only scatter_fields takes such a rule.  The
//   call takes the type of the field itself, so no conversion of the language stands
//   between the field and the rule.  A rule for a byte takes no enumerator, and a
//   rule for a base class takes no object of a derived one.
//   Each paired type is trivially copyable and holds no borrow, so a pair moves
//   values alone.  A rule holds no state, so it can keep no borrow of a field.
//
// The calls expand to one store for each field, as the list by hand does.

#include <foundation/core/Choice.h>
#include <foundation/core/Equatable.h>
#include <foundation/reflect/Annotation.h>
#include <foundation/reflect/RefusalParts.h>

#include <cstddef>
#include <meta>
#include <type_traits>
#include <utility>

namespace foundation::core {

// A rule of the conversions of two paired fields: a class with no state.
template <class Rule>
concept FieldRule =
    std::is_empty_v<Rule> && std::is_trivially_default_constructible_v<Rule> && std::is_trivially_copyable_v<Rule>;

namespace detail {

// The public fields of a class, in the order of their declarations.  Only these
// take part in a pair, so the list that the doors splice holds no private field.
[[nodiscard]] consteval std::size_t public_field_count_(std::meta::info type) {
    return std::meta::nonstatic_data_members_of(type, std::meta::access_context::unprivileged()).size();
}
[[nodiscard]] consteval std::meta::info public_field_at_(std::meta::info type, std::size_t index) {
    return std::meta::nonstatic_data_members_of(type, std::meta::access_context::unprivileged())[index];
}

// The place of a public field in a list of classes: the class, the field in it, and
// the count of the public fields of the name in the whole list.
struct FieldPlace {
    std::size_t part = 0;
    std::size_t field = 0;
    std::size_t count = 0;
};

// The public field of the name of wanted in Parts.  Complexity: linear in the
// fields.
template <class... Parts>
[[nodiscard]] consteval FieldPlace find_partner_(std::meta::info wanted) {
    FieldPlace found{};
    std::size_t part = 0;
    for (std::meta::info const type : {^^Parts...}) {
        std::size_t index = 0;
        for (std::meta::info const field :
             std::meta::nonstatic_data_members_of(type, std::meta::access_context::unprivileged())) {
            if (::foundation::reflect::has_identifier_named(field, std::meta::identifier_of(wanted))) {
                if (found.count == 0) found = FieldPlace{.part = part, .field = index};
                ++found.count;
            }
            ++index;
        }
        ++part;
    }
    return found;
}

// True when each field of Type has its one partner in Parts or a mark that keeps
// it out.  Each other field stops the build with its name.  The walk reads the
// private fields too, for their names and marks alone, because a private field
// with no mark would else stay out in silence.  Complexity: the fields of Type
// times the fields of Parts.
template <class Type, class... Parts>
[[nodiscard]] consteval bool pairs_each_field_() {
    using ::foundation::reflect::refuse_with_parts;
    if (base_count(^^Type) != 0) refuse_with_parts({"a pair of fields reads no base class of ", ^^Type}, ^^Type);
    for (std::meta::info const member :
         std::meta::nonstatic_data_members_of(^^Type, std::meta::access_context::unchecked())) {
        if (!std::meta::has_identifier(member) || std::meta::is_bit_field(member)) {
            refuse_with_parts({"the field ", member, " has no name or is a bit-field, so it takes no pair"}, member);
        }
        bool const is_kept_out = ::foundation::reflect::carries_annotation(member, ^^local_part)
                              || ::foundation::reflect::carries_annotation(member, ^^pad_part);
        std::size_t const partners = find_partner_<Parts...>(member).count;
        if (is_kept_out && partners != 0) {
            refuse_with_parts({"the field ", member, " has the mark local_part or pad_part, and it has a partner"},
                              member);
        }
        if (is_kept_out) continue;
        if (!std::meta::is_public(member)) {
            refuse_with_parts({"the field ", member, " is not public, so it needs the mark local_part or pad_part"},
                              member);
        }
        if (partners == 0) {
            refuse_with_parts({"the field ", member,
                               " has no partner.  Give the other side a field of its name, or give this field the "
                               "mark local_part or pad_part"},
                              member);
        }
        if (partners != 1) {
            refuse_with_parts({"the field ", member, " has a partner in more than one class"}, member);
        }
    }
    return true;
}

// A type whose value a pair copies by assignment.
template <class T>
inline constexpr bool is_plain_field_ = HoldsNoBorrow<T> && std::is_trivially_copyable_v<T> && !std::is_array_v<T>;

// A rule with a const call of exactly this signature, with no throw.  The address of
// the call takes no conversion of an argument, so a call for another type does not
// answer for this one.  A template answers for the type that it deduces.
template <class Rule, class Parameter, class To, class Answer>
concept HasRuleCall_ =
    requires { static_cast<Answer (Rule::*)(Parameter, std::type_identity<To>) const noexcept>(&Rule::operator()); };

// True when the value of a field of the type From goes to a partner of the type
// To: a copy of one type, or a rule whose answer is one of Answers.  The rule takes
// the type From itself, as a value or as a const reference.  A call that takes the
// field only after a conversion of the language is no rule of the pair, because the
// conversion can cut the value.
template <class To, class Rule, class From, class... Answers>
[[nodiscard]] consteval bool takes_pair_() {
    if constexpr (!is_plain_field_<From> || !is_plain_field_<To>) {
        return false;
    } else if constexpr (std::is_same_v<From, To>) {
        return true;
    } else if constexpr (!std::is_nothrow_invocable_v<Rule const&, From const&, std::type_identity<To>>) {
        return false;
    } else {
        using Answer = std::invoke_result_t<Rule const&, From const&, std::type_identity<To>>;
        return (std::is_same_v<Answer, Answers> || ...)
            && (HasRuleCall_<Rule, From, To, Answer> || HasRuleCall_<Rule, From const&, To, Answer>);
    }
}

// The question of takes_pair_ for a field.  A pair that it does not take stops the
// build with the field.  The partner has the name of field, so one name tells the
// two.
template <class To, class Rule, class From, class... Answers>
[[nodiscard]] consteval bool judge_pair_(std::meta::info field) {
    using ::foundation::reflect::refuse_with_parts;
    if constexpr (takes_pair_<To, Rule, From, Answers...>()) {
        return true;
    } else if constexpr (!HoldsNoBorrow<From> || !HoldsNoBorrow<To>) {
        refuse_with_parts({"the field ", field, " or its partner holds a borrow, so it takes no pair"}, field);
    } else if constexpr (!is_plain_field_<From> || !is_plain_field_<To>) {
        refuse_with_parts(
            {"the field ", field, " or its partner is a C array or is not trivially copyable, so it takes no pair"},
            field);
    } else {
        refuse_with_parts({"the field ", field, " has the type ", ^^From, ", its partner has the type ", ^^To,
                           ", and the rule has no call with no throw that takes the first type itself and gives the "
                           "second one"},
                          field);
    }
}

// The value of the type To for a paired field: a copy, or the answer of the rule.
template <class To, class Rule, class From>
[[nodiscard, gnu::always_inline]] constexpr auto convert_field_(From const& from) noexcept {
    if constexpr (std::is_same_v<From, To>) {
        return from;
    } else {
        return Rule{}(from, std::type_identity<To>{});
    }
}

// The type of the public field at Index of T.
template <class T, std::size_t Index>
using public_field_t = std::remove_const_t<typename[:std::meta::type_of(public_field_at_(^^T, Index)):]>;

// The public field at Index of object, for a read or for a write.
template <std::size_t Index, class T>
[[nodiscard, gnu::always_inline]] constexpr auto& public_field_(T& object) noexcept {
    return object.[:public_field_at_(^^std::remove_const_t<T>, Index):];
}

// Gives the public field at Index of target the value of its partner in the
// sources.
template <class Rule, std::size_t Index, class Target, class... Sources>
[[gnu::always_inline]] constexpr void gather_field_(Target& target, Sources const&... sources) noexcept {
    constexpr FieldPlace place = find_partner_<Sources...>(public_field_at_(^^Target, Index));
    if constexpr (place.count == 1) {
        using To = public_field_t<Target, Index>;
        using Source = Sources...[place.part];
        using From = public_field_t<Source, place.field>;
        static_assert(judge_pair_<To, Rule, From, To>(public_field_at_(^^Source, place.field)));
        if constexpr (takes_pair_<To, Rule, From, To>()) {
            public_field_<Index>(target) = convert_field_<To, Rule>(public_field_<place.field>(sources...[place.part]));
        }
    }
}

// Gives the public field at Index of source to its partner in the targets.  False
// when the rule refuses the value, and the partner then keeps its old value.
template <class Rule, std::size_t Index, class Source, class... Targets>
[[nodiscard, gnu::always_inline]] constexpr bool scatter_field_(Source const& source, Targets&... targets) noexcept {
    constexpr FieldPlace place = find_partner_<Targets...>(public_field_at_(^^Source, Index));
    if constexpr (place.count == 1) {
        using To = public_field_t<Targets...[place.part], place.field>;
        using From = public_field_t<Source, Index>;
        static_assert(judge_pair_<To, Rule, From, To, Option<To>>(public_field_at_(^^Source, Index)));
        if constexpr (takes_pair_<To, Rule, From, To>()) {
            public_field_<place.field>(targets...[place.part]) = convert_field_<To, Rule>(public_field_<Index>(source));
        } else if constexpr (takes_pair_<To, Rule, From, Option<To>>()) {
            Option<To> const answer = convert_field_<To, Rule>(public_field_<Index>(source));
            if (answer.is_none()) return false;
            for (To const& value : answer)
                public_field_<place.field>(targets...[place.part]) = value;
        }
    }
    return true;
}

template <class Rule, class Target, std::size_t... Indexes, class... Sources>
[[gnu::always_inline]] constexpr void gather_all_(std::index_sequence<Indexes...> /*fields*/, Target& target,
                                                  Sources const&... sources) noexcept {
    (gather_field_<Rule, Indexes>(target, sources...), ...);
}

template <class Rule, std::size_t... Indexes, class Source, class... Targets>
[[nodiscard, gnu::always_inline]] constexpr bool scatter_all_(std::index_sequence<Indexes...> /*fields*/,
                                                              Source const& source, Targets&... targets) noexcept {
    return (scatter_field_<Rule, Indexes>(source, targets...) && ...);
}

}  // namespace detail

// A new Target from the fields of the sources.  Each field of Target and each
// field of each source is in one pair, or it has a mark that keeps it out.  So
// a field that a person adds to one of the classes stops the build until the
// other side has it.  Complexity: one store for each field.
template <class Target, FieldRule Rule, class... Sources>
    requires(sizeof...(Sources) != 0) && std::is_class_v<Target> && (std::is_class_v<Sources> && ...)
         && std::is_nothrow_default_constructible_v<Target>
[[nodiscard]] constexpr Target gather_fields(Sources const&... sources) noexcept {
    static_assert(detail::pairs_each_field_<Target, Sources...>());
    static_assert((detail::pairs_each_field_<Sources, Target>() && ...));
    Target target{};
    detail::gather_all_<Rule>(std::make_index_sequence<detail::public_field_count_(^^Target)>{}, target, sources...);
    return target;
}

// Gives each field of source to one of the targets, with the pairs of
// gather_fields.  The fields go in the order of source.  When the rule refuses a
// value, the call stops there and gives false: the targets then hold only the
// fields before it, so the caller drops them.  Complexity: one store for each
// field.
template <FieldRule Rule, class Source, class... Targets>
    requires(sizeof...(Targets) != 0) && std::is_class_v<Source> && (std::is_class_v<Targets> && ...)
         && (!std::is_const_v<Targets> && ...)
[[nodiscard]] constexpr bool scatter_fields(Source const& source, Targets&... targets) noexcept {
    static_assert(detail::pairs_each_field_<Source, Targets...>());
    static_assert((detail::pairs_each_field_<Targets, Source>() && ...));
    return detail::scatter_all_<Rule>(std::make_index_sequence<detail::public_field_count_(^^Source)>{}, source,
                                      targets...);
}

}  // namespace foundation::core
