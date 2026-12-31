#pragma once

// The BTF reader of fixy: the type records of the BPF Type Format of the
// kernel (include/uapi/linux/btf.h), read from the bytes of the section .BTF
// of a BPF object or of the file /sys/kernel/btf/vmlinux.
//
//   TypeRecords::read(alloc, bytes)   the type records of bytes, or the
//                       BtfRefusal of the first rule that the bytes break
//   TypeRecords::adopt(alloc, bytes)  the same for an array of bytes that the
//                       records then own
//   type(id)            the decoded record of the type of id
//   member, array, variable, section_entry, enum_value, parameter
//                       the records after the record of a type, by kind
//   find(kind, name)    the first type of a kind and a name
//   skip_qualifiers(id) the type that an alias, a qualifier or a type tag
//                       names, through the whole chain
//   size_of(id)         the size in bytes of a type
//
// The read
//   read copies the bytes into storage of its own, and adopt takes the storage
//   of its caller.  Then the two do the same.  A first walk over the records of
//   the type part checks and counts them, and a second one keeps the place of
//   each.  The checks read the header, the bounds of the type part and of the
//   string part, the kind of each record and the count of the records after
//   it.  So each later read of a record lies inside the type part, and each
//   name ends with a zero inside the string part.  The kernel checks the
//   meaning of the records when it loads them (mint_bpf_type_info of
//   fixy/os/Bpf.h), so the reader checks only what its own reads need.  The
//   platform is little-endian, so the reader reads only records of the byte
//   order of the host.
//
// The ids
//   A type has a TypeId from 1 to count().  The id 0 is void, which has no
//   record, so type(TypeId{0}) gives no value.  A chain of types, such as an
//   alias of a const of a struct, takes at most kMostChainSteps steps through
//   skip_qualifiers and size_of, so a cycle of the records ends the walk with
//   no value.  The bound does not grow with the count of the types, because a
//   reader walks a chain for each member that it reads.
//
// The records are on the heap of the allocation capability of the read.  A
// TypeRecords owns them, moves, and does not copy.

#include <foundation/core/AllocTag.h>
#include <foundation/core/Array.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Id.h>
#include <foundation/core/IoTag.h>
#include <foundation/core/Region.h>
#include <foundation/core/Text.h>
#include <foundation/os/Errno.h>
#include <foundation/os/PathText.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace fixy::btf {

// The id of a type in the type records of an object or of the kernel.
struct TypeIdTag final {};
using TypeId = ::foundation::core::Id<TypeIdTag, std::uint32_t>;

// The kind of a type (BTF_KIND_* of the kernel).
enum class Kind : std::uint8_t {
    integer = 1,
    pointer = 2,
    array = 3,
    structure = 4,
    union_kind = 5,
    enumeration = 6,
    forward = 7,
    type_alias = 8,
    volatile_kind = 9,
    const_kind = 10,
    restrict_kind = 11,
    function = 12,
    function_prototype = 13,
    variable = 14,
    data_section = 15,
    floating = 16,
    declaration_tag = 17,
    type_tag = 18,
    enumeration64 = 19,
};

// The first rule of the format that the bytes of a read break.
enum class BtfRefusal : std::uint8_t {
    header_past_the_bytes = 1,
    bad_magic,
    bad_version,
    bad_header_size,
    part_past_the_bytes,
    parts_overlap,
    strings_without_zero,
    record_past_the_types,
    unknown_kind,
    no_storage,
};

// The magic and the version of the header of the format.
inline constexpr std::uint16_t kMagic = 0xEB9F;
inline constexpr std::uint8_t kVersion = 1;

// The most types of one chain of aliases, qualifiers, type tags and arrays:
// MAX_RESOLVE_DEPTH of the kernel and of libbpf.
inline constexpr std::uint32_t kMostChainSteps = 32;

// The header of the type records (struct btf_header).  The type part and
// the string part start at their offsets after the header.
struct Header {
    std::uint16_t magic = 0;
    std::uint8_t version = 0;
    std::uint8_t flags = 0;
    std::uint32_t header_bytes = 0;
    std::uint32_t type_offset = 0;
    std::uint32_t type_bytes = 0;
    std::uint32_t string_offset = 0;
    std::uint32_t string_bytes = 0;
};

// The record of one type (struct btf_type): the offset of its name, its
// kind, its kind flag and its count of records in info, and its size or the
// id of the type that it names.
struct TypeRecord {
    std::uint32_t name = 0;
    std::uint32_t info = 0;
    std::uint32_t size_or_type = 0;
};

// A member of a struct or a union (struct btf_member).  With the kind flag
// of its owner, the low 24 bits of offset hold the offset in bits and the
// high 8 bits the size of a bit field.
struct Member {
    std::uint32_t name = 0;
    std::uint32_t type = 0;
    std::uint32_t offset = 0;
};

// The record of an array (struct btf_array).
struct ArrayRecord {
    std::uint32_t element = 0;
    std::uint32_t index = 0;
    std::uint32_t count = 0;
};

// A value of an enumeration (struct btf_enum and struct btf_enum64).
struct EnumValue {
    std::uint32_t name = 0;
    std::int32_t value = 0;
};

struct Enum64Value {
    std::uint32_t name = 0;
    std::uint32_t low = 0;
    std::uint32_t high = 0;
};

// A parameter of a function prototype (struct btf_param).
struct Parameter {
    std::uint32_t name = 0;
    std::uint32_t type = 0;
};

// The record of a variable (struct btf_var): 0 static, 1 global, 2 extern.
struct VariableRecord {
    std::uint32_t linkage = 0;
};

// A variable of a data section (struct btf_var_secinfo).
struct SectionEntry {
    std::uint32_t type = 0;
    std::uint32_t offset = 0;
    std::uint32_t size = 0;
};

// The decoded record of one type.  records is the offset in the type part of
// the first record after the record of the type.
struct Type {
    TypeId id{0};
    Kind kind{};
    bool has_kind_flag = false;
    std::uint16_t record_count = 0;
    std::uint32_t name = 0;
    std::uint32_t size_or_type = 0;
    std::uint32_t records = 0;
};

// The offset in bits of member of owner, and the size in bits of the bit
// field of member, or 0 for a member that is no bit field.
[[nodiscard]] constexpr std::uint32_t bit_offset_of(Type const& owner, Member const& member) noexcept {
    return owner.has_kind_flag ? (member.offset & 0xFFFFFFU) : member.offset;
}

[[nodiscard]] constexpr std::uint32_t bit_field_size_of(Type const& owner, Member const& member) noexcept {
    return owner.has_kind_flag ? (member.offset >> 24U) : 0;
}

// The type records of one object or of the kernel.  Only read makes them.
class TypeRecords {
public:
    // The type records of a copy of bytes, or the refusal of the first rule
    // that bytes break, with the storage of the allocation capability.  The
    // result is a Result of the class, so the definition follows the class.
    // The walk of the parts of a type reads the type of each member function
    // that is no template, so read is a template, and a Result of the class
    // names no function of an undeduced type.  Complexity: one copy of the
    // bytes and two walks of the type part, linear in its records.
    template <::foundation::core::AllocationCapability Marker>
    [[nodiscard]] static auto read(Marker alloc, ::foundation::core::View<std::uint8_t const> bytes) noexcept;

    // The type records that own bytes, or the refusal of read, with no copy of
    // the bytes.
    template <::foundation::core::AllocationCapability Marker>
    [[nodiscard]] static auto adopt(Marker alloc, ::foundation::core::HeapArray<std::uint8_t> bytes) noexcept;

    TypeRecords(TypeRecords&&) noexcept = default;
    TypeRecords(TypeRecords const&) = delete("a TypeRecords owns the storage of its records");
    TypeRecords& operator=(TypeRecords const&) = delete("a TypeRecords owns the storage of its records");
    ~TypeRecords() = default;

    // The bytes of the records, as the read copied them, for the load of the
    // kernel.
    [[nodiscard]] ::foundation::core::View<std::uint8_t const> bytes() const& noexcept { return bytes_.view(); }
    void bytes() const&& = delete(CRUCIBLE_TEMPORARY_LENDER_REFUSAL);

    // The string part of the bytes: the names, each one with a zero after it.
    [[nodiscard]] ::foundation::core::View<std::uint8_t const> strings() const& noexcept;
    void strings() const&& = delete(CRUCIBLE_TEMPORARY_LENDER_REFUSAL);

    // The count of the types: the ids from 1 to count().
    [[nodiscard]] std::uint32_t count() const noexcept;

    // The type of id, or no value for void and for an id past count().
    [[nodiscard]] ::foundation::core::Option<Type> type(TypeId id) const noexcept;

    // The offset of the name of id in the string part, with no read of the rest
    // of its record.  The offset 0 is the empty name, and void has it too.
    [[nodiscard]] std::uint32_t name_of(TypeId id) const noexcept;

    // True when the name at the offset name of the string part is text, or
    // starts with prefix.
    [[nodiscard]] bool has_name(std::uint32_t name, ::foundation::core::TextView text) const noexcept;
    [[nodiscard]] bool has_name_prefix(std::uint32_t name, ::foundation::core::TextView prefix) const noexcept;

    // True when the name at the offset name is the bytes text, or starts with
    // the bytes start.  Complexity: linear in text or in start, whatever the
    // length of the name.
    [[nodiscard]] bool has_name(std::uint32_t name, ::foundation::core::View<std::uint8_t const> text) const noexcept;
    [[nodiscard]] bool has_name_start(std::uint32_t name,
                                      ::foundation::core::View<std::uint8_t const> start) const noexcept;

    // The bytes of the name at the offset name of the string part, without
    // its zero, or no value for an offset past the string part.  The bytes
    // borrow the records.
    [[nodiscard]] ::foundation::core::Option<::foundation::core::View<std::uint8_t const>>
    name_bytes(std::uint32_t name) const noexcept;

    // The first type of kind and name, or no value.  Complexity: linear in
    // the types.
    [[nodiscard]] ::foundation::core::Option<TypeId> find(Kind kind, ::foundation::core::TextView name) const noexcept;

    // The records after the record of a type, or no value for a type of
    // another kind or an index past its records.
    [[nodiscard]] ::foundation::core::Option<Member> member(Type const& owner, std::uint32_t index) const noexcept;
    [[nodiscard]] ::foundation::core::Option<ArrayRecord> array(Type const& owner) const noexcept;
    // The encoding word of an integer: the encoding in bits 24 to 27, the
    // offset in bits in bits 16 to 23, and the count of bits in bits 0 to 7.
    [[nodiscard]] ::foundation::core::Option<std::uint32_t> integer_encoding(Type const& owner) const noexcept;
    [[nodiscard]] ::foundation::core::Option<VariableRecord> variable(Type const& owner) const noexcept;
    [[nodiscard]] ::foundation::core::Option<SectionEntry> section_entry(Type const& owner,
                                                                         std::uint32_t index) const noexcept;
    [[nodiscard]] ::foundation::core::Option<EnumValue> enum_value(Type const& owner,
                                                                   std::uint32_t index) const noexcept;
    [[nodiscard]] ::foundation::core::Option<Parameter> parameter(Type const& owner,
                                                                  std::uint32_t index) const noexcept;

    // The first type of the chain from id that is no alias, no qualifier and
    // no type tag, or no value for an id past count() or a chain of more
    // than kMostChainSteps types.  Void stays void.  Complexity: linear in
    // the length of the chain.
    [[nodiscard]] ::foundation::core::Option<TypeId> skip_qualifiers(TypeId id) const noexcept;

    // The size in bytes of the type of id: the size of an integer, a struct,
    // a union, an enumeration and a floating type, 8 for a pointer, the size
    // of the element times the count for an array, and the size of the named
    // type for an alias, a qualifier and a type tag.  No value for a type of
    // no size, a size past 64 bits and a chain of more than kMostChainSteps
    // types.
    // Complexity: linear in the length of the chain.
    [[nodiscard]] ::foundation::core::Option<std::uint64_t> size_of(TypeId id) const noexcept;

    // The two corrections that a load into the kernel needs, because a
    // compiler leaves the layout of a data section to the loader.  Each one
    // writes the words of one record in the copy of the read and changes no
    // kind and no count, so each check of the read stays true.

    // Gives the data section of id the size size and the variables entries.
    // The kernel takes only variables in the order of their offsets.  False,
    // with no change, for a type of another kind and for a count of entries
    // that is not the count of its variables.  Complexity: linear in entries.
    [[nodiscard]] bool set_section(TypeId id, std::uint32_t size,
                                   ::foundation::core::View<SectionEntry const> entries) noexcept;

    // Makes the variable of id a global variable of the type type_of_value.
    // The kernel takes no variable of the linkage extern.  False, with no
    // change, for a type of another kind.
    [[nodiscard]] bool set_global_variable(TypeId id, TypeId type_of_value) noexcept;

private:
    // The parts of a read.
    struct Parts {
        ::foundation::core::HeapArray<std::uint8_t, ::foundation::core::HandedOn> bytes{};
        ::foundation::core::HeapArray<std::uint32_t, ::foundation::core::HandedOn> offsets{};
        Header header{};
    };

    explicit TypeRecords(Parts&& parts) noexcept
        : bytes_{std::move(parts.bytes)}, offsets_{std::move(parts.offsets)}, header_{parts.header} {}

    // The parts of a copy of bytes, and the checks and the table of offsets of
    // bytes that the records own.
    [[nodiscard]] static ::foundation::core::Result<Parts, BtfRefusal>
    read_parts_(::foundation::core::Alloc alloc, ::foundation::core::View<std::uint8_t const> bytes) noexcept;
    [[nodiscard]] static ::foundation::core::Result<Parts, BtfRefusal>
    check_parts_(::foundation::core::Alloc alloc, ::foundation::core::HeapArray<std::uint8_t> owned) noexcept;

    // The type part of the bytes.
    [[nodiscard]] ::foundation::core::View<std::uint8_t const> types_() const noexcept;

    // Writes word at offset of the type part.  The offset lies inside a record
    // that type gave, so the walk of the read bounds it.
    void set_word_(std::uint32_t offset, std::uint32_t word) noexcept;

    ::foundation::core::HeapArray<std::uint8_t, ::foundation::core::WithHolder> bytes_{};
    ::foundation::core::HeapArray<std::uint32_t, ::foundation::core::WithHolder> offsets_{};
    Header header_{};
};

template <::foundation::core::AllocationCapability Marker>
auto TypeRecords::read(Marker alloc, ::foundation::core::View<std::uint8_t const> bytes) noexcept {
    return read_parts_(alloc, bytes).map([](Parts parts) noexcept { return TypeRecords{std::move(parts)}; });
}

template <::foundation::core::AllocationCapability Marker>
auto TypeRecords::adopt(Marker alloc, ::foundation::core::HeapArray<std::uint8_t> bytes) noexcept {
    return check_parts_(alloc, std::move(bytes)).map([](Parts parts) noexcept {
        return TypeRecords{std::move(parts)};
    });
}

// The step of a read of the type records of the kernel that failed: the open
// or a read of the file, the storage of its bytes, the check of its records, or
// the order of their names (TargetRecords of fixy/os/BtfCore.h).
enum class KernelRecordsStep : std::uint8_t {
    open = 1,
    read,
    storage,
    records,
    order,
};

// The error of a read of the type records of the kernel: the step, the
// Errno of an open, a read or an order, and the refusal of a check.
struct KernelRecordsError {
    KernelRecordsStep step = KernelRecordsStep::open;
    ::foundation::os::Errno error = ::foundation::os::Errno::eio;
    BtfRefusal refusal = BtfRefusal::header_past_the_bytes;
};

// The most bytes of the type records of the kernel that the read takes.  A
// kernel of the host of the project gives about 6 MiB.
inline constexpr std::size_t kMostKernelRecordBytes = std::size_t{256} << 20U;

// The path of the type records of the running kernel.
inline constexpr ::foundation::os::AbsoluteCText kKernelRecordsPath{"/sys/kernel/btf/vmlinux"};

// The type records of the running kernel, from kKernelRecordsPath: the
// target records of the CO-RE relocations of fixy/os/BtfCore.h.  A kernel
// with no CONFIG_DEBUG_INFO_BTF has no such file, and the open gives enoent.  The
// header of the records gives their size, so the bytes go from the file into the
// one array of the records.  A file that ends before that size gives the step
// read with enodata.  Complexity: linear in the size of the file.
[[nodiscard]] ::foundation::core::Result<TypeRecords, KernelRecordsError>
read_kernel_type_records(::foundation::core::IO io, ::foundation::core::Block block,
                         ::foundation::core::Alloc alloc) noexcept;

}  // namespace fixy::btf
