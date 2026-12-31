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
//   combine_fields<Rule>(left, right)
//                       a new object of the one class of both, whose each field is
//                       the answer of the rule for the two fields of its name
//   equal_fields<Rule>(left, right)
//                       true when each field that the list of the rule does not name is
//                       equal in the two objects of one class.  The list names each pad
//                       part too
//   pairs_each_field<Target, Rule, Sources...>()
//                       the check of the pairs of gather_fields alone, for which
//                       the rule names each pad part of a source too
//   keeps_field_out<Rule>(field)
//                       true for a field that is in no pair of the rule
//   read_public_field<Field>(object), write_public_field<Field>(object, value)
//                       the value of one public field of an object, and its write
//   FieldRule<Rule>     a class with no state whose call converts a field
//   ListedFieldRule<Rule>
//                       a rule that states its list left_out
//   LeftOut<Fields...>  the statement of a rule whose pairs take each field other
//                       than Fields and the pads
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
//   needs a mark, and a bit-field is refused.  Two marked fields of one name are no
//   pair, such as the pad of a class and the pad of its record.
//
//   A conversion can carry a local part, such as the hash of an object of the process
//   to a caller in the process.  And a class can have a field that no pair takes, such
//   as a C array of a header that a C compiler reads.  The rule of such a conversion
//   states using left_out = LeftOut<^^Class::field, ...>.  The pairs then take each field
//   of both sides, a local part too, other than the fields that the list names and the
//   pad parts.  The code around the door answers for the named fields.  A field that a
//   person adds is in no list, so it stops the build on each side.
//
//   The fields of a base class are fields of the class, before its own ones, at each
//   depth.  So a field that a person adds to a base stops the build too, and the
//   error names it with its class.  A base class that is not public is refused.
//
// Values
//   Two fields of one type copy.  Two fields of two types go through the rule:
//   Rule{}(from, std::type_identity<To>{}) gives the To, or an Option of it.  An
//   empty Option refuses the value, and only scatter_fields takes such a rule.  The
//   call takes the type of the field itself, so no conversion of the language stands
//   between the field and the rule.  A rule for a byte takes no enumerator, and a
//   rule for a base class takes no object of a derived one.
//
//   A field of a target can take no assignment: a const field, which its constructor
//   wrote, or a type with a door of its own for a new value, such as a counter that
//   only advances.  Then a rule of scatter_fields takes the field: Rule{}(from,
//   field) puts the value into the field, or compares the two, and gives false to
//   refuse the value.
//
//   Each paired type is trivially copyable and holds no borrow, so a pair moves
//   values alone.  A rule holds no state, so it can keep no borrow of a field.
//
//   The rule of combine_fields takes two values of the type of a field and gives one:
//   Rule{}(left.field, right.field).  The call takes and gives that type itself.  So a
//   field of a type that the rule does not know stops the build, and each other field is
//   in the result.  A field that stays out of the pairs keeps its first value.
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

// A rule that states its list, which can be empty.  A door that keeps no field out in silence
// takes only such a rule.
template <class Rule>
concept ListedFieldRule = FieldRule<Rule> && requires { typename Rule::left_out; };

// The statement of a rule, as its member type left_out, that its pairs take each field
// other than Fields and the pad parts.
template <std::meta::info... Fields>
    requires(std::meta::is_nonstatic_data_member(Fields) && ...)
struct LeftOut final {};

namespace detail {

// True for a field that a rule keeps out of the pairs.  Left is the statement of the
// rule, or void for a rule with none, which keeps out each local part.
template <class Left>
struct FieldsLeftOut_ {
    [[nodiscard]] static consteval bool holds(std::meta::info field) {
        return ::foundation::reflect::carries_annotation(field, ^^local_part);
    }
};
template <std::meta::info... Fields>
struct FieldsLeftOut_<LeftOut<Fields...>> {
    [[nodiscard]] static consteval bool holds(std::meta::info field) { return ((field == Fields) || ...); }
};

template <class Rule>
struct LeftOutOf_ {
    using type = void;
};
template <class Rule>
    requires requires { typename Rule::left_out; }
struct LeftOutOf_<Rule> {
    using type = typename Rule::left_out;
};
template <class Rule>
using left_out_of_t = typename LeftOutOf_<Rule>::type;

// Calls visit with each public field of a class: the fields of each base class
// first, in the order of the bases, and then its own ones in the order of their
// declarations.  Only these take part in a pair, so the list that the doors splice
// holds no private field.  Complexity: linear in the fields.
template <class Visit>
consteval void walk_public_fields_(std::meta::info type, Visit& visit) {
    for (std::meta::info const base : std::meta::bases_of(type, std::meta::access_context::unprivileged())) {
        walk_public_fields_(std::meta::type_of(base), visit);
    }
    for (std::meta::info const field :
         std::meta::nonstatic_data_members_of(type, std::meta::access_context::unprivileged())) {
        visit(field);
    }
}

[[nodiscard]] consteval std::size_t public_field_count_(std::meta::info type) {
    std::size_t count = 0;
    auto const take = [&count](std::meta::info) { ++count; };
    walk_public_fields_(type, take);
    return count;
}

// True for a field that is in no pair of a rule with the statement Left.
template <class Left>
[[nodiscard]] consteval bool is_kept_out_(std::meta::info field) {
    return ::foundation::reflect::carries_annotation(field, ^^pad_part) || FieldsLeftOut_<Left>::holds(field);
}

// The partner of a field in a list of classes: the class, the field of it, and the
// counts of the fields of the name in the whole list that no mark keeps out, and of
// those that a mark keeps out.
struct FieldPartner {
    std::size_t part = 0;
    std::meta::info field{};
    std::size_t count = 0;
    std::size_t kept_out = 0;
};

// The public field of the name of wanted in Parts.  Complexity: linear in the
// fields.
template <class Left, class... Parts>
[[nodiscard]] consteval FieldPartner find_partner_(std::meta::info wanted) {
    FieldPartner found{};
    std::size_t part = 0;
    for (std::meta::info const type : {^^Parts...}) {
        auto const take = [&found, part, wanted](std::meta::info field) {
            if (!::foundation::reflect::has_identifier_named(field, std::meta::identifier_of(wanted))) return;
            if (is_kept_out_<Left>(field)) {
                ++found.kept_out;
                return;
            }
            found.part = part;
            found.field = field;
            ++found.count;
        };
        walk_public_fields_(type, take);
        ++part;
    }
    return found;
}

// What answers for a pad part: its mark alone, or its name in the list of the rule too.
enum class PadAnswer : unsigned char {
    mark,
    list,
};

// True when each field of type and of its base classes has its one partner in Parts
// or a mark that keeps it out.  Each other field stops the build with its name.  The
// walk reads the private fields too, for their names and marks alone, because a
// private field with no mark would else stay out in silence.  Complexity: the
// fields of type times the fields of Parts.
template <PadAnswer Pads, class Left, class... Parts>
[[nodiscard]] consteval bool pairs_each_field_(std::meta::info type) {
    using ::foundation::reflect::refuse_with_parts;
    if (base_count(type) != std::meta::bases_of(type, std::meta::access_context::unprivileged()).size()) {
        refuse_with_parts({"the class ", type, " has a base class that is not public, so it takes no pair"}, type);
    }
    for (std::meta::info const base : std::meta::bases_of(type, std::meta::access_context::unprivileged())) {
        static_cast<void>(pairs_each_field_<Pads, Left, Parts...>(std::meta::type_of(base)));
    }
    for (std::meta::info const member :
         std::meta::nonstatic_data_members_of(type, std::meta::access_context::unchecked())) {
        if (!std::meta::has_identifier(member) || std::meta::is_bit_field(member)) {
            refuse_with_parts({"the field ", member, " has no name or is a bit-field, so it takes no pair"}, member);
        }
        if constexpr (Pads == PadAnswer::list) {
            if (::foundation::reflect::carries_annotation(member, ^^pad_part) && !FieldsLeftOut_<Left>::holds(member)) {
                refuse_with_parts({"the field ", member,
                                   " has the mark pad_part, and left_out of the rule does not name it.  Name it there "
                                   "when each byte of it is always zero.  A field with a value is no pad part"},
                                  member);
            }
        }
        bool const is_kept_out = is_kept_out_<Left>(member);
        FieldPartner const partner = find_partner_<Left, Parts...>(member);
        std::size_t const partners = partner.count;
        if (is_kept_out && partners != 0) {
            refuse_with_parts(
                {"the field ", member, " has the mark local_part or pad_part or is in left_out, and it has a partner"},
                member);
        }
        if (is_kept_out) continue;
        if (!std::meta::is_public(member)) {
            refuse_with_parts({"the field ", member, " is not public, so it needs the mark local_part or pad_part"},
                              member);
        }
        if (partners == 0 && partner.kept_out != 0) {
            refuse_with_parts({"the field ", member,
                               " has a partner with the mark local_part or pad_part or in left_out, so its value "
                               "would be lost"},
                              member);
        }
        if (partners == 0) {
            refuse_with_parts({"the field ", member,
                               " has no partner.  Give the other side a field of its name, or name this field in "
                               "left_out of the rule.  The mark local_part is for a value with no meaning outside its "
                               "process, and pad_part is for bytes that are always zero"},
                              member);
        }
        if (partners != 1) refuse_with_parts({"the field ", member, " has more than one partner"}, member);
    }
    return true;
}

// The pairs of a class with a list of classes, in the order of its fields: each
// field, its partner, and the place of the class of the partner in the list.
template <std::size_t Fields>
struct FieldPairTable {
    static constexpr std::size_t room = Fields == 0 ? 1 : Fields;
    std::meta::info fields[room]{};
    std::meta::info partners[room]{};
    std::size_t parts[room]{};
    std::size_t count = 0;
};

// The table of the pairs of Type with Parts.  The compiler makes it one time for a
// list of classes, so each step of a door reads its pair and walks no field.  A
// field with no pair is no entry, because pairs_each_field_ refuses it with its
// name.  Complexity: the fields of Type times the fields of Parts.
template <class Left, class Type, class... Parts>
[[nodiscard]] consteval auto make_field_pairs_() {
    FieldPairTable<public_field_count_(^^Type)> table{};
    auto const take = [&table](std::meta::info field) {
        if (is_kept_out_<Left>(field)) return;
        FieldPartner const partner = find_partner_<Left, Parts...>(field);
        if (partner.count != 1) return;
        table.fields[table.count] = field;
        table.partners[table.count] = partner.field;
        table.parts[table.count] = partner.part;
        ++table.count;
    };
    walk_public_fields_(^^Type, take);
    return table;
}
template <class Left, class Type, class... Parts>
inline constexpr auto field_pairs_v_ = make_field_pairs_<Left, Type, Parts...>();

// A type whose value a pair copies by assignment.
template <class T>
inline constexpr bool is_plain_field_ = HoldsNoBorrow<T> && std::is_trivially_copyable_v<T> && !std::is_array_v<T>;

// A rule with a const call of exactly this signature.  The address of the call takes no
// conversion of an argument, so a call for another type does not answer for this one.  A
// template answers for the type that it deduces.  GCC accepts the cast of a call that can
// throw, so each user of this concept and of the two like it asks
// std::is_nothrow_invocable_v too.
template <class Rule, class Parameter, class To, class Answer>
concept HasRuleCall_ =
    requires { static_cast<Answer (Rule::*)(Parameter, std::type_identity<To>) const noexcept>(&Rule::operator()); };

// A rule with a const call of exactly this signature that puts a value into a field
// itself.
template <class Rule, class Parameter, class Field>
concept HasPlaceCall_ = requires { static_cast<bool (Rule::*)(Parameter, Field&) const noexcept>(&Rule::operator()); };

// True when the value of a field of the type From goes to a partner of the declared
// type Field by assignment: a copy of one type, or a rule whose answer is one of
// Answers.  The rule takes the type From itself, as a value or as a const reference.
// A call that takes the field only after a conversion of the language is no rule of
// the pair, because the conversion can cut the value.
template <class Field, class Rule, class From, class... Answers>
[[nodiscard]] consteval bool takes_pair_() {
    using To = std::remove_const_t<Field>;
    if constexpr (!is_plain_field_<From> || !is_plain_field_<To> || !std::is_copy_assignable_v<Field>) {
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

// True when the rule gives an Option of the value for a partner of the declared type
// Field.  A Field with no public assignment can have no public copy, and no Option holds
// such a type, so only a Field with an assignment asks the question.
template <class Field, class Rule, class From>
[[nodiscard]] consteval bool gives_option_() {
    if constexpr (std::is_copy_assignable_v<Field>) {
        return takes_pair_<Field, Rule, From, Option<std::remove_const_t<Field>>>();
    } else {
        return false;
    }
}

// True when the rule puts the value of a field of the type From into a partner of
// the declared type Field itself, with no throw.
template <class Field, class Rule, class From>
inline constexpr bool places_field_ = is_plain_field_<From> && HoldsNoBorrow<std::remove_const_t<Field>>
                                   && std::is_nothrow_invocable_v<Rule const&, From const&, Field&>
                                   && (HasPlaceCall_<Rule, From, Field> || HasPlaceCall_<Rule, From const&, Field>);

// Judges the pair of field and a partner of the declared type Field.  A pair that
// its door does not take stops the build with the field.  The partner has the name
// of field, so one name tells the two.
template <class Field, class From, bool IsTaken>
[[nodiscard]] consteval bool judge_pair_(std::meta::info field) {
    using ::foundation::reflect::refuse_with_parts;
    using To = std::remove_const_t<Field>;
    if constexpr (IsTaken) {
        return true;
    } else if constexpr (!HoldsNoBorrow<From> || !HoldsNoBorrow<To>) {
        refuse_with_parts({"the field ", field, " or its partner holds a borrow, so it takes no pair"}, field);
    } else if constexpr (!is_plain_field_<From> || !is_plain_field_<To>) {
        refuse_with_parts(
            {"the field ", field, " or its partner is a C array or is not trivially copyable, so it takes no pair"},
            field);
    } else if constexpr (!std::is_copy_assignable_v<Field>) {
        refuse_with_parts({"the field ", field,
                           " has a partner that takes no assignment, and no call of the rule puts the value into it"},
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

// The declared type of a field, with its const.
template <std::meta::info Field>
using public_field_t = typename[:std::meta::type_of(Field):];

// One public field of object, for a read or for a write.
template <std::meta::info Field, class T>
[[nodiscard, gnu::always_inline]] constexpr auto& public_field_(T& object) noexcept {
    return object.[:Field:];
}

// Gives the field of the pair at Index of target the value of its partner in the
// sources.
template <class Rule, std::size_t Index, class Target, class... Sources>
[[gnu::always_inline]] constexpr void gather_field_(Target& target, Sources const&... sources) noexcept {
    constexpr auto const& table = field_pairs_v_<left_out_of_t<Rule>, Target, Sources...>;
    using Field = public_field_t<table.fields[Index]>;
    using To = std::remove_const_t<Field>;
    using From = std::remove_const_t<public_field_t<table.partners[Index]>>;
    constexpr bool is_taken = takes_pair_<Field, Rule, From, To>();
    static_assert(judge_pair_<Field, From, is_taken>(table.partners[Index]));
    if constexpr (is_taken) {
        public_field_<table.fields[Index]>(target) =
            convert_field_<To, Rule>(public_field_<table.partners[Index]>(sources...[table.parts[Index]]));
    }
}

// Gives the field of the pair at Index of source to its partner in the targets.
// False when the rule refuses the value, and the partner then keeps its old value.
template <class Rule, std::size_t Index, class Source, class... Targets>
[[nodiscard, gnu::always_inline]] constexpr bool scatter_field_(Source const& source, Targets&... targets) noexcept {
    constexpr auto const& table = field_pairs_v_<left_out_of_t<Rule>, Source, Targets...>;
    constexpr std::size_t part = table.parts[Index];
    using Field = public_field_t<table.partners[Index]>;
    using To = std::remove_const_t<Field>;
    using From = std::remove_const_t<public_field_t<table.fields[Index]>>;
    constexpr bool gives_value = takes_pair_<Field, Rule, From, To>();
    constexpr bool gives_option = gives_option_<Field, Rule, From>();
    constexpr bool is_placed = places_field_<Field, Rule, From>;
    constexpr bool is_taken = gives_value || gives_option || is_placed;
    static_assert(judge_pair_<Field, From, is_taken>(table.fields[Index]));
    if constexpr (gives_value) {
        public_field_<table.partners[Index]>(targets...[part]) =
            convert_field_<To, Rule>(public_field_<table.fields[Index]>(source));
    } else if constexpr (is_placed) {
        return Rule{}(public_field_<table.fields[Index]>(source),
                      public_field_<table.partners[Index]>(targets...[part]));
    } else if constexpr (gives_option) {
        Option<To> const answer = convert_field_<To, Rule>(public_field_<table.fields[Index]>(source));
        if (answer.is_none()) return false;
        for (To const& value : answer)
            public_field_<table.partners[Index]>(targets...[part]) = value;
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

// A rule with a const call of exactly this signature that makes one value of two.
template <class Rule, class Parameter, class Value>
concept HasCombineCall_ =
    requires { static_cast<Value (Rule::*)(Parameter, Parameter) const noexcept>(&Rule::operator()); };

// True when the rule combines two fields of the declared type Field, with no throw.
template <class Field, class Rule, class Value = std::remove_const_t<Field>>
inline constexpr bool combines_field_ =
    is_plain_field_<Value> && std::is_copy_assignable_v<Field>
    && std::is_nothrow_invocable_v<Rule const&, Value const&, Value const&>
    && (HasCombineCall_<Rule, Value, Value> || HasCombineCall_<Rule, Value const&, Value>);

// Judges a field of a class whose two objects combine.  A field that the rule does not
// combine stops the build with its name.
template <class Field, bool IsTaken>
[[nodiscard]] consteval bool judge_combined_(std::meta::info field) {
    using Value = std::remove_const_t<Field>;
    if constexpr (IsTaken) {
        return true;
    } else if constexpr (!is_plain_field_<Value> || !std::is_copy_assignable_v<Field>) {
        return judge_pair_<Field, Value, false>(field);
    } else {
        ::foundation::reflect::refuse_with_parts(
            {"the field ", field, " has the type ", std::meta::dealias(^^Value),
             ", and the rule has no call with no throw that takes two values of this type itself and gives one"},
            field);
    }
}

// Gives the field at Index of target the answer of the rule for the fields of left and
// of right.
template <class Rule, std::size_t Index, class T>
[[gnu::always_inline]] constexpr void combine_field_(T& target, T const& left, T const& right) noexcept {
    constexpr auto const& table = field_pairs_v_<left_out_of_t<Rule>, T, T>;
    using Field = public_field_t<table.fields[Index]>;
    constexpr bool is_taken = combines_field_<Field, Rule>;
    static_assert(judge_combined_<Field, is_taken>(table.fields[Index]));
    if constexpr (is_taken) {
        public_field_<table.fields[Index]>(target) =
            Rule{}(public_field_<table.fields[Index]>(left), public_field_<table.fields[Index]>(right));
    }
}

template <class Rule, std::size_t... Indexes, class T>
[[gnu::always_inline]] constexpr void combine_all_(std::index_sequence<Indexes...> /*fields*/, T& target, T const& left,
                                                   T const& right) noexcept {
    (combine_field_<Rule, Indexes>(target, left, right), ...);
}

// Each field is compared, also after one that differs, so the compare has no branch
// between two fields.
template <class Rule, std::size_t... Indexes, class T>
[[nodiscard, gnu::always_inline]] constexpr bool equal_all_(std::index_sequence<Indexes...> /*fields*/, T const& left,
                                                            T const& right) noexcept {
    constexpr auto const& table = field_pairs_v_<left_out_of_t<Rule>, T, T>;
    bool is_equal = true;
    ((is_equal &= ::foundation::core::equal(public_field_<table.fields[Indexes]>(left),
                                            public_field_<table.fields[Indexes]>(right))),
     ...);
    return is_equal;
}

}  // namespace detail

// True when each field of Target and each field of each source is in one pair, or the rule
// or a mark keeps it out.  Each other field stops the build with its name.  A code that
// reads the fields of a source by itself asks this door, such as a hash that must answer
// for each field.  Target then only names the fields that the code reads, and no object of
// it exists.  The door compares the names and not the types.
//
// The list left_out must name each pad part of a source too.  A mark is easy to copy, so a
// field with a value can take the place of a pad and keep its mark.  Such a field is in no
// list, and the build stops with its name.
template <class Target, FieldRule Rule, class... Sources>
    requires(sizeof...(Sources) != 0) && std::is_class_v<Target> && (std::is_class_v<Sources> && ...)
[[nodiscard]] consteval bool pairs_each_field() {
    using Left = detail::left_out_of_t<Rule>;
    return detail::pairs_each_field_<detail::PadAnswer::mark, Left, Sources...>(^^Target)
        && (detail::pairs_each_field_<detail::PadAnswer::list, Left, Target>(^^Sources) && ...);
}

// True for a field that is in no pair of Rule: a field of its list left_out, or a pad
// part.  For a rule with no list, a local part too.  A test of such a code asks it, so
// the list of the rule and the code cannot say two things.
template <FieldRule Rule>
[[nodiscard]] consteval bool keeps_field_out(std::meta::info field) {
    return detail::is_kept_out_<detail::left_out_of_t<Rule>>(field);
}

// A field that each code can name in an object of T: a public field of T itself with a name that
// is no bit-field.  An anonymous union is a field with no name.  A field of a base class is
// refused, because T can have the base with less access.  The field is of a type that a pair
// takes, so a copy of its value holds no borrow.
template <class T, std::meta::info Field>
concept PublicFieldOf =
    std::is_class_v<T> && std::meta::is_nonstatic_data_member(Field) && std::meta::is_public(Field)
    && std::meta::has_identifier(Field) && !std::meta::is_bit_field(Field) && (std::meta::parent_of(Field) == ^^T)
    && detail::is_plain_field_<std::remove_const_t<detail::public_field_t<Field>>>;

// The value of the public field of object that Field names, and the write of a value into it.
// The language makes no access check for a splice of a member, so the constraint of the two
// doors makes it.  A walk over the fields of a class uses them, such as a test that changes
// each field.  The write takes no const field, and the read takes no field whose type keeps its
// copy private.
template <std::meta::info Field, class T>
    requires PublicFieldOf<T, Field> && std::is_copy_constructible_v<std::remove_const_t<detail::public_field_t<Field>>>
[[nodiscard, gnu::always_inline]] constexpr auto read_public_field(T const& object) noexcept {
    return detail::public_field_<Field>(object);
}
template <std::meta::info Field, class T>
    requires PublicFieldOf<T, Field> && std::is_copy_assignable_v<detail::public_field_t<Field>>
[[gnu::always_inline]] constexpr void
write_public_field(T& object, std::type_identity_t<detail::public_field_t<Field>> const& value) noexcept {
    detail::public_field_<Field>(object) = value;
}

// A new Target from the fields of the sources.  Each field of Target and each
// field of each source is in one pair, or it has a mark that keeps it out.  So
// a field that a person adds to one of the classes stops the build until the
// other side has it.  Complexity: one store for each field.
template <class Target, FieldRule Rule, class... Sources>
    requires(sizeof...(Sources) != 0) && std::is_class_v<Target> && (std::is_class_v<Sources> && ...)
         && std::is_nothrow_default_constructible_v<Target>
[[nodiscard]] constexpr Target gather_fields(Sources const&... sources) noexcept {
    using Left = detail::left_out_of_t<Rule>;
    static_assert(detail::pairs_each_field_<detail::PadAnswer::mark, Left, Sources...>(^^Target));
    static_assert((detail::pairs_each_field_<detail::PadAnswer::mark, Left, Target>(^^Sources) && ...));
    constexpr std::size_t pair_count = detail::field_pairs_v_<Left, Target, Sources...>.count;
    Target target{};
    detail::gather_all_<Rule>(std::make_index_sequence<pair_count>{}, target, sources...);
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
    using Left = detail::left_out_of_t<Rule>;
    static_assert(detail::pairs_each_field_<detail::PadAnswer::mark, Left, Targets...>(^^Source));
    static_assert((detail::pairs_each_field_<detail::PadAnswer::mark, Left, Source>(^^Targets) && ...));
    constexpr std::size_t pair_count = detail::field_pairs_v_<Left, Source, Targets...>.count;
    return detail::scatter_all_<Rule>(std::make_index_sequence<pair_count>{}, source, targets...);
}

// A new T, whose each field is the answer of the rule for the two fields of its name in
// left and in right, such as the difference of two readings of the same counters.  A
// field that a person adds is in the result, or it stops the build when the rule has no
// call for its type.  Complexity: one call of the rule for each field.
template <FieldRule Rule, class T>
    requires std::is_class_v<T> && std::is_nothrow_default_constructible_v<T>
[[nodiscard]] constexpr T combine_fields(T const& left, T const& right) noexcept {
    using Left = detail::left_out_of_t<Rule>;
    static_assert(detail::pairs_each_field_<detail::PadAnswer::mark, Left, T>(^^T));
    constexpr std::size_t pair_count = detail::field_pairs_v_<Left, T, T>.count;
    T target{};
    detail::combine_all_<Rule>(std::make_index_sequence<pair_count>{}, target, left, right);
    return target;
}

// True when each field of left equals the field of its name in right (equal of
// foundation/core/Equatable.h), other than the fields that left_out of the rule names.  A
// field that a person adds is in the compare with no edit, so two objects that differ there
// are not equal.  Complexity: one equal for each field, with no stop at the first difference.
//
// The answer true tells that a code can use one object for the other.  So no field stays out
// in silence.  The rule states its list, which can be empty, and the list names each pad part
// too, as for pairs_each_field.  A mark alone keeps no field out here: with a list, a local
// part is in the compare, and a pad part that the list does not name stops the build.
template <ListedFieldRule Rule, class T>
    requires std::is_class_v<T>
[[nodiscard]] constexpr bool equal_fields(T const& left, T const& right) noexcept {
    using Left = detail::left_out_of_t<Rule>;
    static_assert(detail::pairs_each_field_<detail::PadAnswer::list, Left, T>(^^T));
    constexpr std::size_t pair_count = detail::field_pairs_v_<Left, T, T>.count;
    return detail::equal_all_<Rule>(std::make_index_sequence<pair_count>{}, left, right);
}

}  // namespace foundation::core
