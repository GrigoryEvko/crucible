#pragma once

// The compare of a struct or a union of the type records of fixy/os/Btf.h
// with a C++ class, through reflection.
//
//   find_layout_difference<Mirror>(records, id)
//       the first difference between the type of id and the class Mirror,
//       or no value when the two have one layout: a struct or a union of
//       the size of Mirror, with the members of Mirror in order, each of the
//       same name, byte offset and byte size, and no bit field
//   describes_type<T>(records, id)
//       true when the type of id, without its aliases and qualifiers, is the
//       class T by its layout, or an integer of the size and the sign of T
//
// A C struct of a BPF program names its padding _pad, and a mirror names it
// pad or _pad, so each name compares without one leading underscore on each
// side.  The compare reads each non-static data member of Mirror that a
// caller outside the class can name, so a mirror holds only public members.
// The load of a typed map compares the records of its key and its value with
// the C++ types of the map, and a test compares the records of each
// embedded object with the mirrors of the facades.

#include <fixy/os/Btf.h>
#include <foundation/core/Algorithms.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Text.h>

#include <cstddef>
#include <cstdint>
#include <meta>

namespace fixy::btf {

// The part of a layout that differs.
enum class LayoutPart : std::uint8_t {
    kind = 1,
    size,
    member_count,
    member_name,
    member_offset,
    member_size,
};

// The first difference of a layout: its part, and the index of the member
// for a part of a member.
struct LayoutDifference {
    LayoutPart part{};
    std::uint32_t member = 0;
};

namespace detail {

// The data members of a mirror, as a constant array, so the compare reads no
// container of a query.
template <class Mirror>
inline constexpr std::meta::info kMirrorMembers = std::meta::reflect_constant_array(
    std::meta::nonstatic_data_members_of(^^Mirror, std::meta::access_context::unprivileged()));

// The name without one leading underscore.
[[nodiscard]] consteval ::foundation::core::TextView
without_leading_underscore(::foundation::core::TextView name) noexcept {
    if (!::foundation::core::starts_with(name, "_")) return name;
    return name.window(1, name.size() - 1).value_or(name);
}

// The byte offset of a data member, which is never negative.
[[nodiscard]] consteval std::uint64_t byte_offset_of(std::meta::info member) noexcept {
    std::ptrdiff_t const bytes = std::meta::offset_of(member).bytes;
    return __builtin_bit_cast(std::uint64_t, bytes);
}

// True when the name at name of records, without one leading underscore, is
// text.
[[nodiscard]] inline bool has_mirror_name(TypeRecords const& records, std::uint32_t name,
                                          ::foundation::core::TextView text) noexcept {
    if (records.has_name(name, text)) return true;
    return records.has_name_prefix(name, "_") && records.has_name(name + 1, text);
}

}  // namespace detail

// The first difference between the type of id in records and Mirror, or no
// value.  Complexity: linear in the members of Mirror, and in the chain of
// the type of each member.
template <class Mirror>
    requires(std::meta::is_class_type(^^Mirror))
[[nodiscard]] ::foundation::core::Option<LayoutDifference> find_layout_difference(TypeRecords const& records,
                                                                                  TypeId id) noexcept {
    using Found = ::foundation::core::Option<LayoutDifference>;
    auto const differ = [](LayoutPart part, std::uint32_t member) noexcept {
        return Found::some(LayoutDifference{.part = part, .member = member});
    };
    CRUCIBLE_LET_ELSE(owner, records.type(id), differ(LayoutPart::kind, 0));
    if (owner.kind != Kind::structure && owner.kind != Kind::union_kind) return differ(LayoutPart::kind, 0);
    if (owner.size_or_type != sizeof(Mirror)) return differ(LayoutPart::size, 0);
    std::uint32_t index = 0;
    template for (constexpr std::meta::info part : [:detail::kMirrorMembers<Mirror>:]) {
        constexpr ::foundation::core::TextView name = detail::without_leading_underscore(
            ::foundation::core::TextView{[:std::meta::reflect_constant_string(std::meta::identifier_of(part)):]});
        constexpr std::uint64_t offset = detail::byte_offset_of(part);
        constexpr std::uint64_t size = std::meta::size_of(std::meta::type_of(part));
        CRUCIBLE_LET_ELSE(member, records.member(owner, index), differ(LayoutPart::member_count, index));
        if (!detail::has_mirror_name(records, member.name, name)) return differ(LayoutPart::member_name, index);
        if (bit_offset_of(owner, member) != offset * 8 || bit_field_size_of(owner, member) != 0) {
            return differ(LayoutPart::member_offset, index);
        }
        if (records.size_of(TypeId{member.type}).value_or(~std::uint64_t{0}) != size) {
            return differ(LayoutPart::member_size, index);
        }
        ++index;
    }
    if (index != owner.record_count) return differ(LayoutPart::member_count, index);
    return ::foundation::core::none;
}

// A C++ type that the type records can describe: a class with a layout, or an
// integer.  A bool is no such type, because the records give it as an integer
// of one byte that can hold each value.
template <class T>
concept DescribedType = std::meta::is_class_type(^^T) || (std::meta::is_integral_type(^^T) && !__is_same(T, bool));

// True when the type of id in records describes T.  The compare goes through
// each alias and qualifier of the type, such as __u32 and const.  Complexity:
// the one of find_layout_difference, and linear in the chain of the aliases.
template <DescribedType T>
[[nodiscard]] bool describes_type(TypeRecords const& records, TypeId id) noexcept {
    CRUCIBLE_LET_ELSE(plain, records.skip_qualifiers(id), false);
    if constexpr (std::meta::is_class_type(^^T)) {
        return find_layout_difference<T>(records, plain).is_none();
    } else {
        // The sign of an integer is the bit 24 of its encoding word.
        CRUCIBLE_LET_ELSE(type, records.type(plain), false);
        CRUCIBLE_LET_ELSE(encoding, records.integer_encoding(type), false);
        bool const is_signed = ((encoding >> 24U) & 1U) != 0;
        return type.size_or_type == sizeof(T) && is_signed == std::meta::is_signed_type(^^T);
    }
}

}  // namespace fixy::btf
