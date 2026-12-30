// The CO-RE resolver of fixy (fixy/os/BtfCore.h).  It reads only type
// records, and it includes no system header.

#include <fixy/os/BtfCore.h>

#include <foundation/Platform.h>
#include <foundation/core/Arithmetic.h>
#include <foundation/core/Array.h>
#include <foundation/core/Bits.h>
#include <foundation/core/Compare.h>
#include <foundation/core/Convert.h>
#include <foundation/core/Format.h>
#include <foundation/core/List.h>
#include <foundation/core/Scalar.h>
#include <foundation/os/AbiRecords.h>
#include <foundation/reflect/Mix.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace fixy::btf {

namespace core = ::foundation::core;
namespace os = ::foundation::os;

namespace {

using Bytes = core::View<std::uint8_t const>;

// One access of a walk: the index of the root or of an array, with the name
// 0, or a named member with the offset of its name in the strings of the
// local records, which is never 0.  field_type is the local type of the
// member or of the element.
struct Access {
    std::uint32_t index = 0;
    std::uint32_t name = 0;
    std::uint32_t field_type = 0;
};

using Accesses = core::FixedList<Access, kMostAccesses>;
using Indices = core::FixedList<std::uint32_t, kMostAccesses>;

// The walk of an access through the local records: the root type, the
// accesses that a match follows, the offset in bits and the type of the
// field.
struct LocalField {
    Type root{};
    Accesses accesses{};
    std::uint64_t bit_offset = 0;
    std::uint32_t field_type = 0;
};

// A field of one candidate of the target records: its offset in bits, its
// type, and the size in bits of its bit field, or 0.
struct TargetField {
    std::uint64_t bit_offset = 0;
    std::uint32_t field_type = 0;
    std::uint32_t bit_field = 0;
};

// The steps of the search of one relocation, over each candidate.  A search
// past its bounds stays past them, so each loop ends at its next member, and
// the resolver gives search_too_long and reads no answer of the search.
struct Search {
    std::uint64_t steps = 0;
};

[[nodiscard]] bool is_too_long(Search const& search) noexcept { return search.steps > kMostSearchSteps; }

// Adds count steps to search.  A count is at most the bytes of the records,
// and no step follows a search past its bounds, so the sum fits.
void add_steps(Search& search, std::uint64_t count) noexcept { search.steps += count; }

// The class of an instruction, in its low three bits, and the bits of an
// instruction that the patch reads.
constexpr std::uint8_t kClassLoad = 0;
constexpr std::uint8_t kClassLoadMemory = 1;
constexpr std::uint8_t kClassStore = 2;
constexpr std::uint8_t kClassStoreMemory = 3;
constexpr std::uint8_t kClassArithmetic = 4;
constexpr std::uint8_t kClassArithmetic64 = 7;
constexpr std::uint8_t kSourceRegister = 0x08;
constexpr std::uint32_t kMostMemoryOffset = 0x7FFF;
constexpr std::uint32_t kMostImmediate = 0x7FFFFFFF;

// The bits of the size and of the mode of a load or a store, and the mode of
// a plain access of memory.
constexpr std::uint8_t kAccessSizeBits = 0x18;
constexpr std::uint8_t kAccessModeBits = 0xE0;
constexpr std::uint8_t kModeMemory = 0x60;

// The size bits of an access of size bytes, or no value for a size that no
// instruction has.
[[nodiscard]] core::Option<std::uint8_t> access_size_bits(std::uint64_t size) noexcept {
    switch (size) {
        case 1:
            return core::some(std::uint8_t{0x10});
        case 2:
            return core::some(std::uint8_t{0x08});
        case 4:
            return core::some(std::uint8_t{0x00});
        case 8:
            return core::some(std::uint8_t{0x18});
        default:
            return core::none;
    }
}

// The offset in bits of the element of index of objects of size bytes, or no
// value past 64 bits.
[[nodiscard]] core::Option<std::uint64_t> element_bits(std::uint32_t index, std::uint64_t size) noexcept {
    CRUCIBLE_LET_ELSE(bits, core::checked_mul(size, std::uint64_t{8}), core::none);
    return core::checked_mul(std::uint64_t{index}, bits);
}

// The byte of name at index, or zero past its end.
[[nodiscard]] std::uint8_t byte_at(Bytes name, std::size_t index) noexcept {
    return os::read_record<std::uint8_t>(name, index).value_or(0);
}

// The indices of an access string, or its refusal.  Complexity: linear in the
// characters.
[[nodiscard]] core::Result<Indices, CoreRefusal> parse_access(Bytes text) noexcept {
    Indices indices{};
    std::uint64_t value = 0;
    bool has_digit = false;
    for (std::uint8_t const character : text) {
        if (character == ':') {
            if (!has_digit) return core::err(CoreRefusal::bad_access_string);
            if (indices.append(core::wrapping_narrow<std::uint32_t>(value)).is_err()) {
                return core::err(CoreRefusal::access_too_long);
            }
            value = 0;
            has_digit = false;
            continue;
        }
        if (character < '0' || character > '9') return core::err(CoreRefusal::bad_access_string);
        value = value * 10 + (std::uint64_t{character} - std::uint64_t{'0'});
        if (value > 0xFFFFFFFFU) return core::err(CoreRefusal::bad_access_string);
        has_digit = true;
    }
    if (!has_digit) return core::err(CoreRefusal::bad_access_string);
    if (indices.append(core::wrapping_narrow<std::uint32_t>(value)).is_err()) {
        return core::err(CoreRefusal::access_too_long);
    }
    return indices;
}

// The count of the bytes of name before its flavor: the name up to the last
// "X___Y" where X and Y are no underscore, with X (bpf_core_essential_name_len
// of libbpf).  Complexity: linear in the bytes of name.
[[nodiscard]] std::size_t essential_length(Bytes name) noexcept {
    std::size_t const size = name.size();
    if (size < 5) return size;
    for (std::size_t at = size - 4; at-- > 0;) {
        bool const is_flavor = byte_at(name, at) != '_' && byte_at(name, at + 1) == '_' && byte_at(name, at + 2) == '_'
                            && byte_at(name, at + 3) == '_' && byte_at(name, at + 4) != '_';
        if (is_flavor) return at + 1;
    }
    return size;
}

// True when the name at name of records is empty.  Complexity: one read.
[[nodiscard]] bool is_unnamed(TypeRecords const& records, std::uint32_t name) noexcept {
    return records.has_name(name, Bytes{});
}

// The bytes of the name at name of records before its flavor, or no value for
// an offset past the strings.
[[nodiscard]] core::Option<Bytes> essential_name(TypeRecords const& records CRUCIBLE_LIFETIMEBOUND,
                                                 std::uint32_t name) noexcept {
    CRUCIBLE_LET_ELSE(whole, records.name_bytes(name), core::none);
    return whole.window(0, essential_length(whole));
}
void essential_name(TypeRecords const&& records,
                    std::uint32_t name) = delete("the name borrows records that the full expression ends");

// True when the name at name of target is essential before its flavor.  Only a
// name that starts with essential is read to its end, and search counts each
// byte of that read.
[[nodiscard]] bool has_essential_name(TypeRecords const& target, std::uint32_t name, Bytes essential,
                                      Search& search) noexcept {
    if (!target.has_name_start(name, essential)) return false;
    CRUCIBLE_LET_ELSE(whole, target.name_bytes(name), false);
    add_steps(search, whole.size());
    return essential_length(whole) == essential.size();
}

// The type of id after its aliases, qualifiers and type tags, or no value for
// void, an id past the records and a cycle.
[[nodiscard]] core::Option<Type> bare_type(TypeRecords const& records, std::uint32_t id) noexcept {
    CRUCIBLE_LET_ELSE(bare, records.skip_qualifiers(TypeId{id}), core::none);
    return records.type(bare);
}

[[nodiscard]] bool is_composite(Type const& type) noexcept {
    return type.kind == Kind::structure || type.kind == Kind::union_kind;
}

[[nodiscard]] bool is_any_enumeration(Kind kind) noexcept {
    return kind == Kind::enumeration || kind == Kind::enumeration64;
}

// True when a local field of the type local_id and a target field of the type
// target_id are compatible (bpf_core_fields_are_compat of libbpf): two
// structs or unions, two pointers, two floating types, two integers that are
// no old bit field, two enumerations or forwards of one name or with no name,
// and two arrays of compatible elements.  Complexity: linear in the nest of
// arrays, at most kMostAccesses steps.
[[nodiscard]] bool are_fields_compatible(TypeRecords const& local, std::uint32_t local_id, TypeRecords const& target,
                                         std::uint32_t target_id, Search& search) noexcept {
    std::uint32_t local_at = local_id;
    std::uint32_t target_at = target_id;
    for (std::size_t depth = 0; depth < kMostAccesses; ++depth) {
        CRUCIBLE_LET_ELSE(left, bare_type(local, local_at), false);
        CRUCIBLE_LET_ELSE(right, bare_type(target, target_at), false);
        if (is_composite(left) && is_composite(right)) return true;
        bool const is_same_kind =
            left.kind == right.kind || (is_any_enumeration(left.kind) && is_any_enumeration(right.kind));
        if (!is_same_kind) return false;
        switch (left.kind) {
            case Kind::pointer:
            case Kind::floating:
                return true;
            case Kind::forward:
            case Kind::enumeration:
            case Kind::enumeration64: {
                if (is_unnamed(local, left.name) || is_unnamed(target, right.name)) return true;
                CRUCIBLE_LET_ELSE(essential, essential_name(local, left.name), false);
                return has_essential_name(target, right.name, essential, search);
            }
            case Kind::integer: {
                std::uint32_t const left_word = local.integer_encoding(left).value_or(0xFF0000U);
                std::uint32_t const right_word = target.integer_encoding(right).value_or(0xFF0000U);
                return ((left_word >> 16U) & 0xFFU) == 0 && ((right_word >> 16U) & 0xFFU) == 0;
            }
            case Kind::array: {
                CRUCIBLE_LET_ELSE(left_array, local.array(left), false);
                CRUCIBLE_LET_ELSE(right_array, target.array(right), false);
                local_at = left_array.element;
                target_at = right_array.element;
                continue;
            }
            // A kind that no field of a match can have.
            case Kind::structure:
            case Kind::union_kind:
            case Kind::type_alias:
            case Kind::volatile_kind:
            case Kind::const_kind:
            case Kind::restrict_kind:
            case Kind::function:
            case Kind::function_prototype:
            case Kind::variable:
            case Kind::data_section:
            case Kind::declaration_tag:
            case Kind::type_tag:
            default:
                return false;
        }
    }
    return false;
}

// True when the integer type of records has no signed encoding.
[[nodiscard]] bool is_unsigned_integer(TypeRecords const& records, Type const& type) noexcept {
    constexpr std::uint32_t kSignedEncoding = std::uint32_t{1} << 24U;
    return type.kind == Kind::integer
        && (records.integer_encoding(type).value_or(kSignedEncoding) & kSignedEncoding) == 0;
}

// True when the type of id is a struct or a union, or an array of them.
// Complexity: linear in the nest of arrays, at most kMostAccesses steps.
[[nodiscard]] bool holds_members(TypeRecords const& records, std::uint32_t id) noexcept {
    std::uint32_t current = id;
    for (std::size_t depth = 0; depth < kMostAccesses; ++depth) {
        CRUCIBLE_LET_ELSE(type, bare_type(records, current), false);
        if (type.kind != Kind::array) return is_composite(type);
        CRUCIBLE_LET_ELSE(array, records.array(type), false);
        current = array.element;
    }
    return false;
}

// The fit of a target field of the type target_id for a program that is
// compiled for the local type local_id.  The outer array can be longer in the
// target, because the program copies the elements that it knows.  An inner
// array must have the same count, because another count moves each element
// after its first row.  Complexity: linear in the nest of arrays, at most
// kMostAccesses steps.
[[nodiscard]] FieldFit fit_of_field(TypeRecords const& local, std::uint32_t local_id, TypeRecords const& target,
                                    std::uint32_t target_id) noexcept {
    std::uint32_t local_at = local_id;
    std::uint32_t target_at = target_id;
    for (std::size_t depth = 0; depth < kMostAccesses; ++depth) {
        CRUCIBLE_LET_ELSE(left, bare_type(local, local_at), FieldFit::differs);
        CRUCIBLE_LET_ELSE(right, bare_type(target, target_at), FieldFit::differs);
        if (left.kind != Kind::array || right.kind != Kind::array) {
            CRUCIBLE_LET_ELSE(left_size, local.size_of(TypeId{local_at}), FieldFit::differs);
            CRUCIBLE_LET_ELSE(right_size, target.size_of(TypeId{target_at}), FieldFit::differs);
            if (left_size == right_size) return FieldFit::same;
            bool const has_zero_extension = (left.kind == Kind::pointer && right.kind == Kind::pointer)
                                         || (is_unsigned_integer(local, left) && is_unsigned_integer(target, right));
            return depth == 0 && has_zero_extension ? FieldFit::zero_extends : FieldFit::differs;
        }
        CRUCIBLE_LET_ELSE(left_array, local.array(left), FieldFit::differs);
        CRUCIBLE_LET_ELSE(right_array, target.array(right), FieldFit::differs);
        bool const holds_each_element =
            depth == 0 ? right_array.count >= left_array.count : right_array.count == left_array.count;
        if (!holds_each_element) return FieldFit::differs;
        local_at = left_array.element;
        target_at = right_array.element;
    }
    return FieldFit::differs;
}

// The member of the target type of id with the name name, also inside an
// embedded member, with a type compatible with the local type field_type
// (bpf_core_match_member of libbpf).  A member of the name with a type that is
// not compatible ends the search of its struct.  Each member that the search
// reads is one step of search, at each level of the nest, so the total has a
// bound and not only the depth.  A nest deeper than kMostAccesses puts search
// past its bounds.  A caller reads the answer only of a search inside its
// bounds.  Complexity: linear in the steps, at most kMostSearchSteps.
[[nodiscard]] core::Option<TargetField> match_member(TypeRecords const& local, std::uint32_t field_type, Bytes name,
                                                     TypeRecords const& target, std::uint32_t target_id,
                                                     std::size_t depth, Search& search) noexcept {
    CRUCIBLE_LET_ELSE(owner, bare_type(target, target_id), core::none);
    if (!is_composite(owner)) return core::none;
    if (depth >= kMostAccesses) add_steps(search, std::uint64_t{kMostSearchSteps} + 1);
    for (std::uint32_t index = 0; index < owner.record_count; ++index) {
        add_steps(search, 1);
        if (is_too_long(search)) return core::none;
        CRUCIBLE_LET_ELSE(member, target.member(owner, index), core::none);
        std::uint64_t const offset = bit_offset_of(owner, member);
        if (is_unnamed(target, member.name)) {
            core::Option<TargetField> inner =
                match_member(local, field_type, name, target, member.type, depth + 1, search);
            if (inner.is_none()) continue;
            TargetField found = std::move(inner).expect("the embedded member holds the field");
            found.bit_offset += offset;
            return core::Option<TargetField>::some(found);
        }
        if (!target.has_name(member.name, name)) continue;
        if (!are_fields_compatible(local, field_type, target, member.type, search)) return core::none;
        return core::Option<TargetField>::some(TargetField{
            .bit_offset = offset, .field_type = member.type, .bit_field = bit_field_size_of(owner, member)});
    }
    return core::none;
}

// The walk of the access of relocation through the local records.
[[nodiscard]] core::Result<LocalField, CoreRefusal> walk_local(TypeRecords const& local,
                                                               CoreRelocation const& relocation) noexcept {
    CRUCIBLE_LET_ELSE(text, local.name_bytes(relocation.access), core::err(CoreRefusal::bad_access_string));
    CRUCIBLE_TRY(indices, parse_access(text));
    CRUCIBLE_LET_ELSE(root, local.type(TypeId{relocation.type}), core::err(CoreRefusal::access_past_the_type));
    if (is_unnamed(local, root.name)) return core::err(CoreRefusal::unnamed_root);
    LocalField field{.root = root};
    std::uint32_t current = relocation.type;
    bool is_root = true;
    for (std::uint32_t const index : indices.view()) {
        std::uint64_t step = 0;
        Access access{.index = index};
        if (is_root) {
            CRUCIBLE_LET_ELSE(size, local.size_of(TypeId{current}), core::err(CoreRefusal::access_past_the_type));
            CRUCIBLE_LET_ELSE(bits, element_bits(index, size), core::err(CoreRefusal::offset_past_the_word));
            step = bits;
            access.field_type = current;
            is_root = false;
        } else {
            CRUCIBLE_LET_ELSE(owner, bare_type(local, current), core::err(CoreRefusal::access_past_the_type));
            if (is_composite(owner)) {
                CRUCIBLE_LET_ELSE(member, local.member(owner, index), core::err(CoreRefusal::access_past_the_type));
                if (bit_field_size_of(owner, member) != 0) return core::err(CoreRefusal::bit_field);
                step = bit_offset_of(owner, member);
                current = member.type;
                access.name = is_unnamed(local, member.name) ? 0 : member.name;
            } else if (owner.kind == Kind::array) {
                CRUCIBLE_LET_ELSE(array, local.array(owner), core::err(CoreRefusal::access_past_the_type));
                if (index >= array.count && array.count != 0) return core::err(CoreRefusal::access_past_the_type);
                CRUCIBLE_LET_ELSE(size, local.size_of(TypeId{array.element}),
                                  core::err(CoreRefusal::access_past_the_type));
                CRUCIBLE_LET_ELSE(bits, element_bits(index, size), core::err(CoreRefusal::offset_past_the_word));
                step = bits;
                current = array.element;
            } else {
                return core::err(CoreRefusal::bad_access_string);
            }
            access.field_type = current;
            // A member with no name adds its offset, and a match finds the
            // named member inside it.
            bool const is_embedded = is_composite(owner) && access.name == 0;
            if (is_embedded) {
                CRUCIBLE_LET_ELSE(sum, core::checked_add(field.bit_offset, step),
                                  core::err(CoreRefusal::offset_past_the_word));
                field.bit_offset = sum;
                continue;
            }
        }
        CRUCIBLE_LET_ELSE(sum, core::checked_add(field.bit_offset, step), core::err(CoreRefusal::offset_past_the_word));
        field.bit_offset = sum;
        if (field.accesses.append(access).is_err()) return core::err(CoreRefusal::access_too_long);
    }
    field.field_type = current;
    return field;
}

// The field of the local walk in the target candidate of id, or no value when
// the candidate does not match (bpf_core_spec_match of libbpf).  A caller reads
// the answer only of a search inside its bounds.
[[nodiscard]] core::Option<TargetField> match_candidate(TypeRecords const& local, LocalField const& field,
                                                        TypeRecords const& target, std::uint32_t candidate,
                                                        Search& search) noexcept {
    TargetField found{.field_type = candidate};
    bool is_root = true;
    for (Access const& access : field.accesses.view()) {
        if (is_root) {
            CRUCIBLE_LET_ELSE(size, target.size_of(TypeId{candidate}), core::none);
            CRUCIBLE_LET_ELSE(bits, element_bits(access.index, size), core::none);
            found.bit_offset = bits;
            is_root = false;
            continue;
        }
        if (access.name != 0) {
            CRUCIBLE_LET_ELSE(name, local.name_bytes(access.name), core::none);
            add_steps(search, name.size());
            CRUCIBLE_LET_ELSE(member, match_member(local, access.field_type, name, target, found.field_type, 0, search),
                              core::none);
            CRUCIBLE_LET_ELSE(sum, core::checked_add(found.bit_offset, member.bit_offset), core::none);
            found = TargetField{.bit_offset = sum, .field_type = member.field_type, .bit_field = member.bit_field};
            continue;
        }
        CRUCIBLE_LET_ELSE(owner, bare_type(target, found.field_type), core::none);
        if (owner.kind != Kind::array) return core::none;
        CRUCIBLE_LET_ELSE(array, target.array(owner), core::none);
        if (access.index >= array.count && array.count != 0) return core::none;
        CRUCIBLE_LET_ELSE(size, target.size_of(TypeId{array.element}), core::none);
        CRUCIBLE_LET_ELSE(bits, element_bits(access.index, size), core::none);
        CRUCIBLE_LET_ELSE(sum, core::checked_add(found.bit_offset, bits), core::none);
        found = TargetField{.bit_offset = sum, .field_type = array.element, .bit_field = 0};
    }
    return core::Option<TargetField>::some(found);
}

// Appends the name at name of records to text.  False when the name does not
// fit, or lies past the strings.  Complexity: linear in the characters.
[[nodiscard]] bool append_name(FieldName& text, TypeRecords const& records, std::uint32_t name) noexcept {
    CRUCIBLE_LET_ELSE(bytes, records.name_bytes(name), false);
    for (std::uint8_t const byte : bytes) {
        if (text.append(core::bit_cast<char>(byte)).is_err()) return false;
    }
    return true;
}

// The hash of the bytes of a name, in words of eight bytes, with the first byte
// of a word in its low bits.  No byte of a name is zero, so a short last word is
// no other word.
class NameHash final {
public:
    void add(std::uint8_t byte) noexcept {
        word_ |= std::uint64_t{byte} << (8U * held_);
        if (++held_ < sizeof(word_)) return;
        add_word(word_);
        word_ = 0;
        held_ = 0;
    }

    // Adds eight bytes in place of eight calls of add, after a multiple of eight.
    void add_word(std::uint64_t word) noexcept { state_ = ::foundation::reflect::combine_ids(state_, word); }

    // Adds the bytes of the last word of a name, fewer than eight, with zeros after
    // them.
    void add_last_word(std::uint64_t word) noexcept { word_ = word; }

    [[nodiscard]] std::uint32_t value() const noexcept {
        return core::wrapping_narrow<std::uint32_t>(::foundation::reflect::combine_ids(state_, word_) >> 32U);
    }

private:
    std::uint64_t state_ = 0;
    std::uint64_t word_ = 0;
    std::uint64_t held_ = 0;
};

[[nodiscard]] std::uint32_t hash_of_name(Bytes name) noexcept {
    NameHash hash{};
    for (std::uint8_t const byte : name)
        hash.add(byte);
    return hash.value();
}

// The hash of the part of name before its flavor, the part of the length
// essential_length, for the bytes or the characters of a name.  Complexity: one
// pass over name.
template <class Name>
[[nodiscard]] std::uint32_t hash_of_essential_name(Name const& name) noexcept {
    NameHash whole{};
    // The hash before the last run of underscores, and before the last flavor.
    NameHash before_run{};
    NameHash before_flavor{};
    std::size_t underscores = 0;
    bool has_other_character = false;
    bool has_flavor = false;
    for (auto const character : name) {
        auto const byte = core::bit_cast<std::uint8_t>(character);
        if (byte == '_') {
            if (underscores == 0) before_run = whole;
            ++underscores;
        } else {
            if (underscores == 3 && has_other_character) {
                before_flavor = before_run;
                has_flavor = true;
            }
            underscores = 0;
            has_other_character = true;
        }
        whole.add(byte);
    }
    return has_flavor ? before_flavor.value() : whole.value();
}

// The top bit of each byte of word that is zero, and no other bit.
[[nodiscard]] constexpr std::uint64_t zero_bytes_of(std::uint64_t word) noexcept {
    constexpr std::uint64_t kLowBits = 0x7F7F7F7F7F7F7F7FU;
    return ~(((word & kLowBits) + kLowBits) | word | kLowBits);
}

// True when two underscores stand side by side in word.  Three in a row, the
// start of a flavor, always put two of them into one word.
[[nodiscard]] constexpr bool has_two_underscores(std::uint64_t word) noexcept {
    std::uint64_t const underscores = zero_bytes_of(word ^ 0x5F5F5F5F5F5F5F5FU);
    return (underscores & (underscores >> 8U)) != 0;
}

// A name of the strings: the hash of its part before its flavor, and the count
// of its bytes.
struct HashedName {
    std::uint32_t hash = 0;
    std::uint64_t bytes = 0;
};

// The hash of hash_of_essential_name for the name at the offset name of strings,
// eight bytes at a time.  A name that can have a flavor, and a name in the last
// bytes of the strings, gives no value.  Complexity: linear in the name.
[[nodiscard]] core::Option<HashedName> hash_plain_name_at(Bytes strings, std::uint32_t name) noexcept {
    NameHash hash{};
    for (std::uint64_t at = 0;; at += sizeof(std::uint64_t)) {
        CRUCIBLE_LET_ELSE(word, os::read_record<std::uint64_t>(strings, name + at), core::none);
        std::uint64_t const zeros = zero_bytes_of(word);
        if (zeros == 0) {
            if (has_two_underscores(word)) return core::none;
            hash.add_word(word);
            continue;
        }
        // The lowest zero ends the name.  The bits below its top bit, without the
        // seven bits of the zero byte, are the bytes before it.
        std::uint64_t const last = word & (((zeros & (~zeros + 1U)) >> 7U) - 1U);
        if (has_two_underscores(last)) return core::none;
        hash.add_last_word(last);
        std::uint64_t const held = core::wrapping_narrow<std::uint32_t>(core::countr_zero(zeros)) / 8U;
        return core::some(HashedName{.hash = hash.value(), .bytes = at + held});
    }
}

// The hash and the bytes of the name at the offset name of strings, for each
// name.  A name past the strings is empty.  Complexity: linear in the name.
[[nodiscard]] HashedName hash_name_at(Bytes strings, std::uint32_t name) noexcept {
    return hash_plain_name_at(strings, name)
        .match([](HashedName hashed) noexcept { return hashed; },
               [strings, name]() noexcept {
                   Bytes const whole = os::name_bytes_at(strings, name).value_or(Bytes{});
                   return HashedName{.hash = hash_of_essential_name(whole), .bytes = whole.size()};
               });
}

// The most chains of names, a power of two.  A kernel has about 100,000 types
// with a name, and the chains of this count fit the second cache of a core.
constexpr std::uint32_t kMostNameChains = std::uint32_t{1} << 16U;

// The place of the chain of a hash, among chains.size() - 1 chains of names.
[[nodiscard]] std::size_t chain_of(core::View<TypeId const> chains, std::uint32_t name_hash) noexcept {
    return name_hash & (chains.size() - 2);
}

// The place of the chain of the types with no name.
[[nodiscard]] std::size_t unnamed_chain(core::View<TypeId const> chains) noexcept { return chains.size() - 1; }

}  // namespace

core::Result<NameChains, os::Errno> TargetRecords::chain_names_(core::Alloc alloc,
                                                                TypeRecords const& records) noexcept {
    using Chained = core::Result<NameChains, os::Errno>;
    std::uint32_t const count = records.count();
    std::uint32_t const chains = core::bit_ceil(core::min(core::max(count, std::uint32_t{2}), kMostNameChains))
                                     .expect("the most chains are a power of two");
    CRUCIBLE_LET_ELSE(first, core::try_mint_heap_array(alloc, core::ElementCount{chains + 1}, TypeId{0}).ok(),
                      Chained{core::err(os::Errno::enomem)});
    CRUCIBLE_LET_ELSE(next, core::try_mint_heap_array(alloc, core::ElementCount{count}, TypeId{0}).ok(),
                      Chained{core::err(os::Errno::enomem)});
    Bytes const strings = records.strings();
    std::uint64_t read = 0;
    // Each type goes to the front of its chain.  So the walk from the last type to
    // the first one leaves each chain in the order of the ids.
    for (std::uint32_t raw = count; raw != 0; --raw) {
        TypeId const id{raw};
        HashedName const name = hash_name_at(strings, records.name_of(id));
        read += name.bytes;
        if (read > kMostNameBytes) return Chained{core::err(os::Errno::e2big)};
        std::size_t const chain = name.bytes == 0 ? unnamed_chain(first.view()) : chain_of(first.view(), name.hash);
        next.set(raw - 1, *first.view().get(chain).expect("a chain of the table"));
        first.set(chain, id);
    }
    return NameChains{.first = std::move(first), .next = std::move(next)};
}

TypeId TargetRecords::first_candidate(Bytes name) const noexcept {
    core::View<TypeId const> const chains = chains_.first.view();
    std::size_t const chain = name.size() == 0 ? unnamed_chain(chains) : chain_of(chains, hash_of_name(name));
    return *chains.get(chain).expect("a chain of the table");
}

TypeId TargetRecords::next_candidate(TypeId candidate) const noexcept {
    if (candidate == TypeId{0}) return candidate;
    return *chains_.next.view().get(candidate.raw() - 1).expect("a candidate is a type of the records");
}

core::Option<TypeId> TargetRecords::find(Kind kind, core::TextView name) const noexcept {
    core::View<TypeId const> const chains = chains_.first.view();
    std::size_t const chain = name.size() == 0 ? unnamed_chain(chains) : chain_of(chains, hash_of_essential_name(name));
    TypeId id = *chains.get(chain).expect("a chain of the table");
    for (; id != TypeId{0}; id = next_candidate(id)) {
        CRUCIBLE_LET_ELSE(found, records_.type(id), core::none);
        if (found.kind == kind && records_.has_name(found.name, name)) return core::Option<TypeId>::some(id);
    }
    return core::none;
}

core::Result<TargetRecords, KernelRecordsError> read_kernel_target_records(core::IO io, core::Block block,
                                                                           core::Alloc alloc) noexcept {
    CRUCIBLE_TRY(records, read_kernel_type_records(io, block, alloc));
    return TargetRecords::order(alloc, std::move(records)).map_err([](os::Errno error) noexcept {
        return KernelRecordsError{.step = KernelRecordsStep::order, .error = error};
    });
}

core::Result<FieldOffset, CoreRefusal> resolve_field_offset(TypeRecords const& local, CoreRelocation const& relocation,
                                                            TargetRecords const& target) noexcept {
    TypeRecords const& records = target.peek();
    if (relocation.kind != CoreKind::byte_offset) return core::err(CoreRefusal::kind_not_supported);
    CRUCIBLE_TRY(field, walk_local(local, relocation));
    if (field.bit_offset % 8 != 0) return core::err(CoreRefusal::bit_field);
    if (holds_members(local, field.field_type)) return core::err(CoreRefusal::field_of_members);
    CRUCIBLE_LET_ELSE(local_size, local.size_of(TypeId{field.field_type}),
                      core::err(CoreRefusal::access_past_the_type));
    CRUCIBLE_LET_ELSE(essential, essential_name(local, field.root.name), core::err(CoreRefusal::unnamed_root));
    Search search{};
    core::Option<TargetField> chosen{};
    bool is_chosen = false;
    std::uint64_t chosen_bits = 0;
    for (TypeId id = target.first_candidate(essential); id != TypeId{0}; id = target.next_candidate(id)) {
        CRUCIBLE_LET_ELSE(candidate, records.type(id), core::err(CoreRefusal::no_target));
        bool const is_candidate =
            candidate.kind == field.root.kind && has_essential_name(records, candidate.name, essential, search);
        // The read of a name with another flavor takes steps too.
        if (is_too_long(search)) return core::err(CoreRefusal::search_too_long);
        if (!is_candidate) continue;
        core::Option<TargetField> matched = match_candidate(local, field, records, id.raw(), search);
        if (is_too_long(search)) return core::err(CoreRefusal::search_too_long);
        if (matched.is_none()) continue;
        TargetField const found = std::move(matched).expect("a match holds its field");
        if (is_chosen && chosen_bits != found.bit_offset) return core::err(CoreRefusal::ambiguous_target);
        is_chosen = true;
        chosen_bits = found.bit_offset;
        chosen = core::Option<TargetField>::some(found);
    }
    CRUCIBLE_LET_ELSE(found, std::move(chosen), core::err(CoreRefusal::no_target));
    if (found.bit_field != 0 || found.bit_offset % 8 != 0) return core::err(CoreRefusal::bit_field);
    CRUCIBLE_LET_ELSE(target_size, records.size_of(TypeId{found.field_type}),
                      core::err(CoreRefusal::access_past_the_type));
    CRUCIBLE_LET_ELSE(local_offset, core::narrow<std::uint32_t>(field.bit_offset / 8),
                      core::err(CoreRefusal::offset_past_the_word));
    CRUCIBLE_LET_ELSE(target_offset, core::narrow<std::uint32_t>(found.bit_offset / 8),
                      core::err(CoreRefusal::offset_past_the_word));
    return FieldOffset{.local = local_offset,
                       .target = target_offset,
                       .local_size = local_size,
                       .target_size = target_size,
                       .fit = fit_of_field(local, field.field_type, records, found.field_type)};
}

core::Result<::fixy::bpf::InstructionPair, CoreRefusal> patch_field_offset(::fixy::bpf::InstructionPair pair,
                                                                           FieldOffset const& offset) noexcept {
    std::uint8_t const opcode = pair.first.opcode;
    switch (opcode & 0x07U) {
        case kClassArithmetic:
        case kClassArithmetic64:
            if ((opcode & kSourceRegister) != 0) return core::err(CoreRefusal::instruction_of_no_offset);
            if (pair.first.immediate != offset.local) return core::err(CoreRefusal::local_offset_differs);
            if (offset.target > kMostImmediate) return core::err(CoreRefusal::offset_past_the_word);
            if (offset.fit != FieldFit::same) return core::err(CoreRefusal::field_size_differs);
            pair.first.immediate = offset.target;
            return pair;
        case kClassLoadMemory:
        case kClassStore:
        case kClassStoreMemory:
            if (pair.first.offset != offset.local) return core::err(CoreRefusal::local_offset_differs);
            if (offset.target > kMostMemoryOffset) return core::err(CoreRefusal::offset_past_the_word);
            if (offset.fit == FieldFit::differs) return core::err(CoreRefusal::field_size_differs);
            if (offset.fit == FieldFit::zero_extends) {
                if ((opcode & kAccessModeBits) != kModeMemory) return core::err(CoreRefusal::field_size_differs);
                CRUCIBLE_LET_ELSE(local_bits, access_size_bits(offset.local_size),
                                  core::err(CoreRefusal::field_size_differs));
                CRUCIBLE_LET_ELSE(target_bits, access_size_bits(offset.target_size),
                                  core::err(CoreRefusal::field_size_differs));
                if ((opcode & kAccessSizeBits) != local_bits) return core::err(CoreRefusal::access_size_differs);
                pair.first.opcode = core::wrapping_narrow<std::uint8_t>((opcode & ~std::uint32_t{kAccessSizeBits})
                                                                        | std::uint32_t{target_bits});
            }
            pair.first.offset = core::wrapping_narrow<std::uint16_t>(offset.target);
            return pair;
        case kClassLoad: {
            if (!::fixy::bpf::is_plain_immediate_load(pair)) return core::err(CoreRefusal::instruction_of_no_offset);
            std::uint64_t const immediate =
                std::uint64_t{pair.first.immediate} | (std::uint64_t{pair.second.immediate} << 32U);
            if (immediate != offset.local) return core::err(CoreRefusal::local_offset_differs);
            if (offset.fit != FieldFit::same) return core::err(CoreRefusal::field_size_differs);
            pair.first.immediate = offset.target;
            pair.second.immediate = 0;
            return pair;
        }
        default:
            return core::err(CoreRefusal::instruction_of_no_offset);
    }
}

core::Result<FieldName, CoreRefusal> name_field(TypeRecords const& local, CoreRelocation const& relocation) noexcept {
    CRUCIBLE_TRY(field, walk_local(local, relocation));
    FieldName name{};
    if (!append_name(name, local, field.root.name)) return core::err(CoreRefusal::access_too_long);
    bool is_root = true;
    for (Access const& access : field.accesses.view()) {
        bool const is_first_object = is_root && access.index == 0;
        is_root = false;
        if (is_first_object) continue;
        if (access.name != 0) {
            if (name.append('.').is_err() || !append_name(name, local, access.name)) {
                return core::err(CoreRefusal::access_too_long);
            }
            continue;
        }
        core::FixedText<16> index{};
        core::TextView const element =
            core::format(index, "[{}]", access.index).expect("an index of 32 bits has at most 10 digits");
        if (name.append(element).is_err()) {
            return core::err(CoreRefusal::access_too_long);
        }
    }
    return name;
}

}  // namespace fixy::btf
