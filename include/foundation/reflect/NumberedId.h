#pragma once

// The numbered id of a type: an id that reads declared numbers, the fixed code
// of each fundamental type and the values of the value arguments, and never a
// name.  A rename of a type, a tag or an enumerator, and a move to another
// namespace, keep the id.  Each id that a file holds or a wire carries is a
// numbered id.  The stable ids of foundation/reflect/Hash.h hash printed names,
// and they stay for the ids that never leave the process.
//
//   numbered_id(type, family)             the 64-bit id of a type
//   numbered_function_id(function, family)
//                                         the id of a function: its number
//                                         and the ids of its signature
//   put_numbered_words(type, family, emit)
//   put_numbered_function_words(function, family, emit)
//                                         the words of the numbered image,
//                                         a prefix code of the same tree
//
// The id of a type is:
//   - a class or an enumeration with a number: the number under the class tag
//   - a specialization: the number of its template, then the id of each
//     template argument in order
//   - a fundamental type: its fixed code
//   - a cv-qualified type, a pointer, a reference or an array: a fixed tag
//     and the id of the type below it
//   - a value argument of an integral or an enumeration type: its value; of
//     a class type: the id of the class and the values of its data members in
//     order
// The number of a class or a template comes first from the roster of the
// family, when the family has one, and else from the stable_number
// annotation of the class (foundation/reflect/StableNumber.h).  The
// annotation of a class template reaches each of its specializations.  A
// class, an enumeration or a template with no valid number stops the constant
// evaluation, and the refusal names the type and the family.
//
// Complexity: linear in the nodes of the tree of template arguments, at
// compile time.

#include <foundation/reflect/Mix.h>
#include <foundation/reflect/ReflectionList.h>
#include <foundation/reflect/StableNumber.h>

#include <cstddef>
#include <cstdint>
#include <meta>
#include <string>
#include <string_view>

namespace foundation::reflect {

// The first number of the block of a roster.  A family with a roster keeps
// its rows at or above it, and the numbers that a caller declares below it.
inline constexpr std::uint64_t roster_block_base = std::uint64_t{1} << 62;

// One entry of the roster of a family: a class or a class template, and its
// number.
struct numbered_entry {
    std::meta::info entity{};
    std::uint64_t number = 0;
};

// The family of a numbered id: the name that a refusal gives, the roster of
// the family, a constant array of entries that gives the number of each
// class or class template that it lists, and the bound of the numbers that
// an annotation declares.  The roster keeps its numbers at or above the
// bound, so a type of a caller never takes the number of a row.  A bound of
// zero states no bound.
struct numbered_family {
    std::string_view name{};
    numbered_entry const* roster = nullptr;
    std::size_t roster_size = 0;
    std::uint64_t annotation_bound = 0;
};

namespace detail::numbered {

// The tags that keep the kinds of node apart.  Each is a fixed word.
inline constexpr std::uint64_t class_tag = 0x6e756d2d636c6173ULL;
inline constexpr std::uint64_t specialization_tag = 0x6e756d2d73706563ULL;
inline constexpr std::uint64_t fundamental_tag = 0x6e756d2d66756e64ULL;
inline constexpr std::uint64_t const_tag = 0x6e756d2d636f6e73ULL;
inline constexpr std::uint64_t volatile_tag = 0x6e756d2d766f6c61ULL;
inline constexpr std::uint64_t pointer_tag = 0x6e756d2d706f696eULL;
inline constexpr std::uint64_t lvalue_tag = 0x6e756d2d6c76616cULL;
inline constexpr std::uint64_t rvalue_tag = 0x6e756d2d72766163ULL;
inline constexpr std::uint64_t array_tag = 0x6e756d2d61727261ULL;
inline constexpr std::uint64_t value_tag = 0x6e756d2d76616c75ULL;
inline constexpr std::uint64_t function_tag = 0x6e756d2d66756e63ULL;

// The fundamental types, each with its fixed code: the place in this list
// plus one.  A new fundamental type goes at the end.
inline constexpr std::meta::info fundamental_types[] = {
    ^^void,
    ^^bool,
    ^^char,
    ^^signed char,
    ^^unsigned char,
    ^^short,
    ^^unsigned short,
    ^^int,
    ^^unsigned int,
    ^^long,
    ^^unsigned long,
    ^^long long,
    ^^unsigned long long,
    ^^char8_t,
    ^^char16_t,
    ^^char32_t,
    ^^wchar_t,
    ^^float,
    ^^double,
    ^^long double,
    ^^decltype(nullptr),
};

// The fixed code of a fundamental type, or zero.
[[nodiscard]] consteval std::uint64_t fundamental_code(std::meta::info type) {
    std::uint64_t code = 0;
    for (const std::meta::info fundamental : fundamental_types) {
        ++code;
        if (std::meta::is_same_type(type, fundamental)) return code;
    }
    return 0;
}

// The word of a value of an integral or an enumeration type.
template <auto Value>
inline constexpr std::uint64_t value_word_v = static_cast<std::uint64_t>(Value);

// The word of a data member of a template parameter object.  A structural
// class has only public members, so the splice reads a public member.
template <auto const& Object, std::meta::info Member>
inline constexpr std::uint64_t member_word_v = static_cast<std::uint64_t>(Object.[:Member:]);

// The text of a refusal of an entity: a type, or a function when the entity
// is one.
[[nodiscard]] consteval std::string refusal(std::meta::info entity, numbered_family family, std::string_view reason) {
    std::string text{std::meta::is_function(entity)
                         ? "foundation::reflect::diagnostic [Identity_Not_Numbered]: the function "
                         : "foundation::reflect::diagnostic [Identity_Not_Numbered]: the type "};
    text += std::meta::display_string_of(entity);
    text += " of the family ";
    text += family.name;
    text += " ";
    text += reason;
    text += ".  Give it a stable_number of foundation/reflect/StableNumber.h, so its id survives a rename.";
    return text;
}

// The number of a class, an enumeration or the template of a specialization:
// from the roster of the family, or else from the annotation of the type.
[[nodiscard]] consteval std::uint64_t declared_number(std::meta::info type, numbered_family family) {
    const std::meta::info entity = std::meta::has_template_arguments(type) ? std::meta::template_of(type) : type;
    declared_stable_number declared{};
    for (std::size_t place = 0; place < family.roster_size; ++place) {
        if (family.roster[place].entity == entity) declared = {.count = 1, .value = family.roster[place].number};
    }
    if (declared.count != 0) return declared.value;
    declared = declared_stable_number_of(type);
    if (declared.count == 0) throw std::meta::exception(refusal(type, family, "declares no number"), type);
    if (!is_valid_stable_number(declared)) {
        throw std::meta::exception(refusal(type, family, "declares a number of 2^63 or more, or two numbers"), type);
    }
    if (family.annotation_bound != 0 && declared.value >= family.annotation_bound) {
        throw std::meta::exception(
            refusal(type, family, "declares a number in the block of the roster of the family, at or above its bound"),
            type);
    }
    return declared.value;
}

[[nodiscard]] consteval std::uint64_t id_of(std::meta::info type, numbered_family family);

// The id of one value argument.
[[nodiscard]] consteval std::uint64_t value_id(std::meta::info argument, numbered_family family) {
    const std::meta::info type = std::meta::dealias(std::meta::remove_cv(std::meta::type_of(argument)));
    if (std::meta::is_integral_type(type) || std::meta::is_enum_type(type)) {
        return combine_ids(value_tag,
                           std::meta::extract<std::uint64_t>(std::meta::substitute(^^value_word_v, {argument})));
    }
    if (!std::meta::is_class_type(type)) {
        throw std::meta::exception(refusal(type, family, "is the type of a value argument that has no numbered id"),
                                   type);
    }
    std::uint64_t id = combine_ids(value_tag, id_of(type, family));
    const std::meta::info object = std::meta::object_of(argument);
    for (const std::meta::info member : nonstatic_data_members_list(type, std::meta::access_context::unprivileged())) {
        id = combine_ids(id, std::meta::extract<std::uint64_t>(std::meta::substitute(
                                 ^^member_word_v, {object, std::meta::reflect_constant(member)})));
    }
    return id;
}

[[nodiscard]] consteval std::uint64_t id_of(std::meta::info type, numbered_family family) {
    type = std::meta::dealias(type);
    if (std::meta::is_const_type(type)) return combine_ids(const_tag, id_of(std::meta::remove_const(type), family));
    if (std::meta::is_volatile_type(type)) {
        return combine_ids(volatile_tag, id_of(std::meta::remove_volatile(type), family));
    }
    if (std::meta::is_lvalue_reference_type(type)) {
        return combine_ids(lvalue_tag, id_of(std::meta::remove_reference(type), family));
    }
    if (std::meta::is_rvalue_reference_type(type)) {
        return combine_ids(rvalue_tag, id_of(std::meta::remove_reference(type), family));
    }
    if (std::meta::is_pointer_type(type)) {
        return combine_ids(pointer_tag, id_of(std::meta::remove_pointer(type), family));
    }
    if (std::meta::is_array_type(type)) {
        return combine_ids(combine_ids(array_tag, std::meta::extent(type)),
                           id_of(std::meta::remove_extent(type), family));
    }
    if (const std::uint64_t code = fundamental_code(type); code != 0) return combine_ids(fundamental_tag, code);
    if (!std::meta::is_class_type(type) && !std::meta::is_enum_type(type)) {
        throw std::meta::exception(refusal(type, family, "is of a kind that has no numbered id"), type);
    }
    if (!std::meta::has_template_arguments(type)) return combine_ids(class_tag, declared_number(type, family));
    std::uint64_t id = combine_ids(specialization_tag, declared_number(type, family));
    for (const std::meta::info argument : template_arguments_list(type)) {
        id = combine_ids(id, std::meta::is_type(argument) ? id_of(argument, family) : value_id(argument, family));
    }
    return id;
}

// The number that a function declares.  A function with no number, two
// numbers, a number of 2^63 or more or a number at or above the bound of the
// family stops the evaluation, and the refusal names the function and the
// family.
[[nodiscard]] consteval std::uint64_t declared_function_number(std::meta::info function, numbered_family family) {
    const declared_stable_number declared = declared_stable_number_of(function);
    const bool is_in_the_block = family.annotation_bound != 0 && declared.value >= family.annotation_bound;
    if (declared.count == 0) throw std::meta::exception(refusal(function, family, "declares no number"), function);
    if (!is_valid_stable_number(declared)) {
        throw std::meta::exception(refusal(function, family, "declares a number of 2^63 or more, or two numbers"),
                                   function);
    }
    if (is_in_the_block) {
        throw std::meta::exception(
            refusal(function, family,
                    "declares a number in the block of the roster of the family, at or above its bound"),
            function);
    }
    return declared.value;
}

// The words of a type for the numbered image: the walk of id_of, which
// writes each word that id_of folds, with a count in front of each list of
// children.  The tags start each node, so the words of two trees are equal
// only when the trees are equal (a prefix code).
template <class Emit>
consteval void put_words(std::meta::info type, numbered_family family, Emit& emit);

template <class Emit>
consteval void put_value_words(std::meta::info argument, numbered_family family, Emit& emit) {
    const std::meta::info type = std::meta::dealias(std::meta::remove_cv(std::meta::type_of(argument)));
    emit(value_tag);
    if (std::meta::is_integral_type(type) || std::meta::is_enum_type(type)) {
        emit(std::meta::extract<std::uint64_t>(std::meta::substitute(^^value_word_v, {argument})));
        return;
    }
    if (!std::meta::is_class_type(type)) {
        throw std::meta::exception(refusal(type, family, "is the type of a value argument that has no numbered id"),
                                   type);
    }
    put_words(type, family, emit);
    const std::meta::info object = std::meta::object_of(argument);
    const ReflectionList members = nonstatic_data_members_list(type, std::meta::access_context::unprivileged());
    emit(members.size());
    for (const std::meta::info member : members) {
        emit(std::meta::extract<std::uint64_t>(
            std::meta::substitute(^^member_word_v, {object, std::meta::reflect_constant(member)})));
    }
}

template <class Emit>
consteval void put_words(std::meta::info type, numbered_family family, Emit& emit) {
    type = std::meta::dealias(type);
    if (std::meta::is_const_type(type)) {
        emit(const_tag);
        put_words(std::meta::remove_const(type), family, emit);
    } else if (std::meta::is_volatile_type(type)) {
        emit(volatile_tag);
        put_words(std::meta::remove_volatile(type), family, emit);
    } else if (std::meta::is_lvalue_reference_type(type)) {
        emit(lvalue_tag);
        put_words(std::meta::remove_reference(type), family, emit);
    } else if (std::meta::is_rvalue_reference_type(type)) {
        emit(rvalue_tag);
        put_words(std::meta::remove_reference(type), family, emit);
    } else if (std::meta::is_pointer_type(type)) {
        emit(pointer_tag);
        put_words(std::meta::remove_pointer(type), family, emit);
    } else if (std::meta::is_array_type(type)) {
        emit(array_tag);
        emit(std::meta::extent(type));
        put_words(std::meta::remove_extent(type), family, emit);
    } else if (const std::uint64_t code = fundamental_code(type); code != 0) {
        emit(fundamental_tag);
        emit(code);
    } else if (!std::meta::is_class_type(type) && !std::meta::is_enum_type(type)) {
        throw std::meta::exception(refusal(type, family, "is of a kind that has no numbered id"), type);
    } else if (!std::meta::has_template_arguments(type)) {
        emit(class_tag);
        emit(declared_number(type, family));
    } else {
        emit(specialization_tag);
        emit(declared_number(type, family));
        const ReflectionList arguments = template_arguments_list(type);
        emit(arguments.size());
        for (const std::meta::info argument : arguments) {
            if (std::meta::is_type(argument)) {
                put_words(argument, family, emit);
            } else {
                put_value_words(argument, family, emit);
            }
        }
    }
}

}  // namespace detail::numbered

// The numbered id of the type, in the family.
[[nodiscard]] consteval std::uint64_t numbered_id(std::meta::info type, numbered_family family) {
    return detail::numbered::id_of(type, family);
}

// The numbered id of a function, in the family: the stable_number that the
// function declares, and the numbered id of its return type and of each
// parameter type, so two overloads of one number differ.  A function with
// no number stops the evaluation, and the refusal names the function and
// the family.  Complexity: linear in the nodes of the types of the
// signature, at compile time.
[[nodiscard]] consteval std::uint64_t numbered_function_id(std::meta::info function, numbered_family family) {
    std::uint64_t id =
        combine_ids(detail::numbered::function_tag, detail::numbered::declared_function_number(function, family));
    id = combine_ids(id, detail::numbered::id_of(std::meta::return_type_of(function), family));
    for (const std::meta::info parameter : parameters_list(function)) {
        id = combine_ids(id, detail::numbered::id_of(std::meta::type_of(parameter), family));
    }
    return id;
}

// Gives emit each word of the numbered image of the type: a list of words
// that two types share only when their numbered trees are equal.  A key
// that a peer can reach hashes these words in place of the 64-bit id, so two
// identities whose ids collide still give two keys.  Complexity: linear in
// the nodes of the tree of the type, at compile time.
template <class Emit>
consteval void put_numbered_words(std::meta::info type, numbered_family family, Emit& emit) {
    detail::numbered::put_words(type, family, emit);
}

// Gives emit each word of the numbered image of the function: its number,
// the count of its parameters, and the words of its return type and of each
// parameter type.
template <class Emit>
consteval void put_numbered_function_words(std::meta::info function, numbered_family family, Emit& emit) {
    emit(detail::numbered::function_tag);
    emit(detail::numbered::declared_function_number(function, family));
    const ReflectionList parameters = parameters_list(function);
    emit(parameters.size());
    detail::numbered::put_words(std::meta::return_type_of(function), family, emit);
    for (const std::meta::info parameter : parameters) {
        detail::numbered::put_words(std::meta::type_of(parameter), family, emit);
    }
}

}  // namespace foundation::reflect
