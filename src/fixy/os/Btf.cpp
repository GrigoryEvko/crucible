// The BTF reader of fixy (fixy/os/Btf.h).  It reads its records with the
// reads of foundation/os/AbiRecords.h, and it includes no system header.

#include <fixy/os/Btf.h>

#include <foundation/core/Arithmetic.h>
#include <foundation/core/Convert.h>
#include <foundation/core/Scalar.h>
#include <foundation/os/AbiRecords.h>
#include <foundation/os/FileReads.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace fixy::btf {

namespace core = ::foundation::core;
namespace os = ::foundation::os;

namespace {

// The bytes of a type record, of the first record after it, and of the type
// part and the string part.
using Bytes = core::View<std::uint8_t const>;

// The kind of the word info of a type record, or no value for a kind that
// the format does not name.
[[nodiscard]] core::Option<Kind> kind_of(std::uint32_t info) noexcept {
    return core::enum_from<Kind>(core::wrapping_narrow<std::uint8_t>((info >> 24U) & 0x1FU));
}

// The count of the records after the record of a type, in the low 16 bits
// of info.
[[nodiscard]] std::uint16_t record_count_of(std::uint32_t info) noexcept {
    return core::wrapping_narrow<std::uint16_t>(info & 0xFFFFU);
}

// The bytes of the records after the record of a type of kind with count
// records.
[[nodiscard]] std::uint64_t extra_bytes(Kind kind, std::uint16_t count) noexcept {
    switch (kind) {
        case Kind::integer:
        case Kind::variable:
        case Kind::declaration_tag:
            return 4;
        case Kind::array:
            return sizeof(ArrayRecord);
        case Kind::structure:
        case Kind::union_kind:
            return std::uint64_t{count} * sizeof(Member);
        case Kind::data_section:
            return std::uint64_t{count} * sizeof(SectionEntry);
        case Kind::enumeration64:
            return std::uint64_t{count} * sizeof(Enum64Value);
        case Kind::enumeration:
            return std::uint64_t{count} * sizeof(EnumValue);
        case Kind::function_prototype:
            return std::uint64_t{count} * sizeof(Parameter);
        // A kind that holds only its type record.
        case Kind::pointer:
        case Kind::forward:
        case Kind::type_alias:
        case Kind::volatile_kind:
        case Kind::const_kind:
        case Kind::restrict_kind:
        case Kind::function:
        case Kind::floating:
        case Kind::type_tag:
        default:
            return 0;
    }
}

// Walks each type record of types in order, and calls visit with the offset
// of each.  Gives the count of the records, or the refusal of the first
// record that crosses the end of types or has no kind of the format.
// Complexity: linear in the records.
template <class Visit>
[[nodiscard]] core::Result<std::uint32_t, BtfRefusal> walk_types(Bytes types, Visit&& visit) noexcept {
    std::uint64_t offset = 0;
    std::uint32_t count = 0;
    while (offset < types.size()) {
        CRUCIBLE_LET_ELSE(record, os::read_record<TypeRecord>(types, offset),
                          core::err(BtfRefusal::record_past_the_types));
        CRUCIBLE_LET_ELSE(kind, kind_of(record.info), core::err(BtfRefusal::unknown_kind));
        std::uint64_t const end = offset + sizeof(TypeRecord) + extra_bytes(kind, record_count_of(record.info));
        if (end > types.size()) return core::err(BtfRefusal::record_past_the_types);
        visit(core::wrapping_narrow<std::uint32_t>(offset));
        offset = end;
        ++count;
    }
    return count;
}

// The record of type Record at index after the record of owner in types,
// when owner has the kind kind.
template <class Record>
[[nodiscard]] core::Option<Record> record_after(Bytes types, Type const& owner, Kind kind,
                                                std::uint32_t index) noexcept {
    if (owner.kind != kind) return core::none;
    return os::read_record<Record>(types, std::uint64_t{owner.records} + std::uint64_t{index} * sizeof(Record));
}

// The header of bytes, when its magic, its version, its size and its two
// parts follow the format, and the string part starts and ends with a zero.
[[nodiscard]] core::Result<Header, BtfRefusal> check_header(Bytes bytes) noexcept {
    CRUCIBLE_LET_ELSE(header, os::read_record<Header>(bytes, 0), core::err(BtfRefusal::header_past_the_bytes));
    if (header.magic != kMagic) return core::err(BtfRefusal::bad_magic);
    if (header.version != kVersion) return core::err(BtfRefusal::bad_version);
    if (header.header_bytes < sizeof(Header) || header.header_bytes > bytes.size()) {
        return core::err(BtfRefusal::bad_header_size);
    }
    std::uint64_t const types_first = std::uint64_t{header.header_bytes} + header.type_offset;
    std::uint64_t const types_end = types_first + header.type_bytes;
    std::uint64_t const strings_first = std::uint64_t{header.header_bytes} + header.string_offset;
    std::uint64_t const strings_end = strings_first + header.string_bytes;
    if (types_end > bytes.size() || strings_end > bytes.size()) return core::err(BtfRefusal::part_past_the_bytes);
    bool const is_apart = types_end <= strings_first || strings_end <= types_first;
    if (!is_apart) return core::err(BtfRefusal::parts_overlap);
    bool const has_zeros = header.string_bytes != 0
                        && os::read_record<std::uint8_t>(bytes, strings_first).value_or(1) == 0
                        && os::read_record<std::uint8_t>(bytes, strings_end - 1).value_or(1) == 0;
    if (!has_zeros) return core::err(BtfRefusal::strings_without_zero);
    return header;
}

}  // namespace

core::Result<TypeRecords::Parts, BtfRefusal> TypeRecords::read_parts_(core::Alloc alloc, Bytes bytes) noexcept {
    using Read = core::Result<Parts, BtfRefusal>;
    CRUCIBLE_LET_ELSE(copy,
                      core::try_mint_heap_array_written<std::uint8_t>(
                          alloc, core::ElementCount{bytes.size()},
                          [bytes](core::WriteLease<std::uint8_t>& lease) noexcept { lease.put_run(bytes); })
                          .ok(),
                      Read{core::err(BtfRefusal::no_storage)});
    return check_parts_(alloc, std::move(copy));
}

core::Result<TypeRecords::Parts, BtfRefusal> TypeRecords::check_parts_(core::Alloc alloc,
                                                                       core::HeapArray<std::uint8_t> owned) noexcept {
    using Read = core::Result<Parts, BtfRefusal>;
    // The checks read the bytes that the records own, so a change of their source
    // after the copy reaches no check.
    Bytes const bytes = owned.view();
    CRUCIBLE_TRY(header, check_header(bytes));
    Bytes const types =
        bytes.window(std::uint64_t{header.header_bytes} + header.type_offset, header.type_bytes).value_or(Bytes{});
    CRUCIBLE_TRY(count, walk_types(types, [](std::uint32_t) noexcept {}));
    CRUCIBLE_LET_ELSE(offsets,
                      core::try_mint_heap_array_written<std::uint32_t>(
                          alloc, core::ElementCount{count},
                          [types](core::WriteLease<std::uint32_t>& lease) noexcept {
                              static_cast<void>(
                                  walk_types(types, [&lease](std::uint32_t offset) noexcept { lease.put(offset); }));
                          })
                          .ok(),
                      Read{core::err(BtfRefusal::no_storage)});
    return Parts{.bytes = std::move(owned), .offsets = std::move(offsets), .header = header};
}

std::uint32_t TypeRecords::count() const noexcept { return core::wrapping_narrow<std::uint32_t>(offsets_.size()); }

Bytes TypeRecords::types_() const noexcept {
    return bytes_.view()
        .window(std::uint64_t{header_.header_bytes} + header_.type_offset, header_.type_bytes)
        .value_or(Bytes{});
}

Bytes TypeRecords::strings() const& noexcept {
    return bytes_.view()
        .window(std::uint64_t{header_.header_bytes} + header_.string_offset, header_.string_bytes)
        .value_or(Bytes{});
}

core::Option<Type> TypeRecords::type(TypeId id) const noexcept {
    if (id.raw() == 0 || id.raw() > count()) return core::none;
    std::uint32_t const offset = *offsets_.view().get(id.raw() - 1).expect("the id is at most the count");
    CRUCIBLE_LET_ELSE(record, os::read_record<TypeRecord>(types_(), offset), core::none);
    CRUCIBLE_LET_ELSE(kind, kind_of(record.info), core::none);
    return core::Option<Type>::some(Type{.id = id,
                                         .kind = kind,
                                         .has_kind_flag = (record.info >> 31U) != 0,
                                         .record_count = record_count_of(record.info),
                                         .name = record.name,
                                         .size_or_type = record.size_or_type,
                                         .records = offset + std::uint32_t{sizeof(TypeRecord)}});
}

std::uint32_t TypeRecords::name_of(TypeId id) const noexcept {
    if (id.raw() == 0 || id.raw() > count()) return 0;
    // The name is the first word of a record.
    std::uint32_t const offset = *offsets_.view().get(id.raw() - 1).expect("the id is at most the count");
    return os::read_record<std::uint32_t>(types_(), offset).value_or(0);
}

bool TypeRecords::has_name(std::uint32_t name, core::TextView text) const noexcept {
    return os::has_name_at(strings(), name, text);
}

bool TypeRecords::has_name_prefix(std::uint32_t name, core::TextView prefix) const noexcept {
    return os::has_name_prefix_at(strings(), name, prefix);
}

bool TypeRecords::has_name(std::uint32_t name, Bytes text) const noexcept {
    // The byte after the text is a zero, so the name ends there.
    return has_name_start(name, text)
        && os::read_record<std::uint8_t>(strings(), std::uint64_t{name} + text.size()).value_or(1) == 0;
}

bool TypeRecords::has_name_start(std::uint32_t name, Bytes start) const noexcept {
    return os::has_bytes_at(strings(), name, start);
}

core::Option<Bytes> TypeRecords::name_bytes(std::uint32_t name) const noexcept {
    return os::name_bytes_at(strings(), name);
}

core::Option<TypeId> TypeRecords::find(Kind kind, core::TextView name) const noexcept {
    for (std::uint32_t raw = 1; raw <= count(); ++raw) {
        CRUCIBLE_LET_ELSE(found, type(TypeId{raw}), core::none);
        if (found.kind == kind && has_name(found.name, name)) return core::Option<TypeId>::some(found.id);
    }
    return core::none;
}

core::Option<Member> TypeRecords::member(Type const& owner, std::uint32_t index) const noexcept {
    if (index >= owner.record_count) return core::none;
    if (owner.kind == Kind::union_kind) return record_after<Member>(types_(), owner, Kind::union_kind, index);
    return record_after<Member>(types_(), owner, Kind::structure, index);
}

core::Option<ArrayRecord> TypeRecords::array(Type const& owner) const noexcept {
    return record_after<ArrayRecord>(types_(), owner, Kind::array, 0);
}

core::Option<std::uint32_t> TypeRecords::integer_encoding(Type const& owner) const noexcept {
    return record_after<std::uint32_t>(types_(), owner, Kind::integer, 0);
}

core::Option<VariableRecord> TypeRecords::variable(Type const& owner) const noexcept {
    return record_after<VariableRecord>(types_(), owner, Kind::variable, 0);
}

core::Option<SectionEntry> TypeRecords::section_entry(Type const& owner, std::uint32_t index) const noexcept {
    if (index >= owner.record_count) return core::none;
    return record_after<SectionEntry>(types_(), owner, Kind::data_section, index);
}

core::Option<EnumValue> TypeRecords::enum_value(Type const& owner, std::uint32_t index) const noexcept {
    if (index >= owner.record_count) return core::none;
    return record_after<EnumValue>(types_(), owner, Kind::enumeration, index);
}

core::Option<Parameter> TypeRecords::parameter(Type const& owner, std::uint32_t index) const noexcept {
    if (index >= owner.record_count) return core::none;
    return record_after<Parameter>(types_(), owner, Kind::function_prototype, index);
}

core::Option<TypeId> TypeRecords::skip_qualifiers(TypeId id) const noexcept {
    TypeId current = id;
    for (std::uint32_t step = 0; step < kMostChainSteps; ++step) {
        if (current.raw() == 0) return core::Option<TypeId>::some(current);
        CRUCIBLE_LET_ELSE(found, type(current), core::none);
        bool const is_qualifier = found.kind == Kind::type_alias || found.kind == Kind::volatile_kind
                               || found.kind == Kind::const_kind || found.kind == Kind::restrict_kind
                               || found.kind == Kind::type_tag;
        if (!is_qualifier) return core::Option<TypeId>::some(current);
        current = TypeId{found.size_or_type};
    }
    return core::none;
}

core::Option<std::uint64_t> TypeRecords::size_of(TypeId id) const noexcept {
    TypeId current = id;
    std::uint64_t elements = 1;
    for (std::uint32_t step = 0; step < kMostChainSteps; ++step) {
        CRUCIBLE_LET_ELSE(found, type(current), core::none);
        switch (found.kind) {
            case Kind::integer:
            case Kind::structure:
            case Kind::union_kind:
            case Kind::enumeration:
            case Kind::enumeration64:
            case Kind::floating:
                return core::checked_mul(elements, std::uint64_t{found.size_or_type});
            case Kind::pointer:
                return core::checked_mul(elements, std::uint64_t{8});
            case Kind::array: {
                CRUCIBLE_LET_ELSE(array_record, array(found), core::none);
                CRUCIBLE_LET_ELSE(more, core::checked_mul(elements, std::uint64_t{array_record.count}), core::none);
                elements = more;
                current = TypeId{array_record.element};
                continue;
            }
            case Kind::type_alias:
            case Kind::volatile_kind:
            case Kind::const_kind:
            case Kind::restrict_kind:
            case Kind::type_tag:
                current = TypeId{found.size_or_type};
                continue;
            // A kind with no size of its own.
            case Kind::forward:
            case Kind::function:
            case Kind::function_prototype:
            case Kind::variable:
            case Kind::data_section:
            case Kind::declaration_tag:
            default:
                return core::none;
        }
    }
    return core::none;
}

void TypeRecords::set_word_(std::uint32_t offset, std::uint32_t word) noexcept {
    std::size_t const first = std::size_t{header_.header_bytes} + header_.type_offset + offset;
    auto const image = core::bit_cast<core::FixedArray<std::uint8_t, sizeof(word)>>(word);
    std::size_t position = first;
    for (std::uint8_t const byte : image.view())
        bytes_.set(position++, byte);
}

bool TypeRecords::set_section(TypeId id, std::uint32_t size, core::View<SectionEntry const> entries) noexcept {
    CRUCIBLE_LET_ELSE(section, type(id), false);
    if (section.kind != Kind::data_section || entries.size() != section.record_count) return false;
    // The size is the last word of the record of the type.
    set_word_(section.records - std::uint32_t{sizeof(std::uint32_t)}, size);
    std::uint32_t offset = section.records;
    for (SectionEntry const& entry : entries) {
        set_word_(offset, entry.type);
        set_word_(offset + 4, entry.offset);
        set_word_(offset + 8, entry.size);
        offset += std::uint32_t{sizeof(SectionEntry)};
    }
    return true;
}

bool TypeRecords::set_global_variable(TypeId id, TypeId type_of_value) noexcept {
    constexpr std::uint32_t kGlobalLinkage = 1;
    CRUCIBLE_LET_ELSE(variable, type(id), false);
    if (variable.kind != Kind::variable) return false;
    set_word_(variable.records - std::uint32_t{sizeof(std::uint32_t)}, type_of_value.raw());
    set_word_(variable.records, kGlobalLinkage);
    return true;
}

namespace {

// The error of step with the Errno error, for map_err.
[[nodiscard]] auto fail_at(KernelRecordsStep step) noexcept {
    return [step](os::Errno error) noexcept { return KernelRecordsError{.step = step, .error = error}; };
}

// The error of the refusal of the records.
[[nodiscard]] KernelRecordsError refuse_records(BtfRefusal refusal) noexcept {
    return KernelRecordsError{.step = KernelRecordsStep::records, .refusal = refusal};
}

// The first size bytes of the file of the kernel records.  A file with fewer
// bytes gives the step read with enodata.  Complexity: linear in size.
[[nodiscard]] core::Result<core::HeapArray<std::uint8_t>, KernelRecordsError>
read_kernel_bytes(core::IO io, core::Block block, core::Alloc alloc, std::uint64_t size) noexcept {
    if (size > kMostKernelRecordBytes) return core::err(fail_at(KernelRecordsStep::storage)(os::Errno::enomem));
    // The body writes the array into this frame.  GCC 16 gives a false
    // maybe-uninitialized warning for an array inside of the two results.
    core::Option<core::HeapArray<std::uint8_t>> bytes{};
    auto read_start = [alloc, size, &bytes](os::FileReads& reads) noexcept -> core::Result<core::Unit, os::Errno> {
        CRUCIBLE_TRY(start, reads.read_bytes(alloc, core::ByteCount{size}));
        bytes = core::some(std::move(start));
        return core::Unit{};
    };
    CRUCIBLE_TRY(
        read, os::with_file_reads(io, block, kKernelRecordsPath, read_start).map_err(fail_at(KernelRecordsStep::open)));
    CRUCIBLE_TRY(_, std::move(read).map_err([](os::Errno error) noexcept {
        return fail_at(error == os::Errno::enomem ? KernelRecordsStep::storage : KernelRecordsStep::read)(error);
    }));
    return std::move(bytes).expect("a read with no error wrote the array");
}

}  // namespace

core::Result<TypeRecords, KernelRecordsError> read_kernel_type_records(core::IO io, core::Block block,
                                                                       core::Alloc alloc) noexcept {
    CRUCIBLE_TRY(start, read_kernel_bytes(io, block, alloc, sizeof(Header)));
    Header const header = os::read_record<Header>(start.view(), 0).expect("the bytes have the size of a header");
    if (header.magic != kMagic) return core::err(refuse_records(BtfRefusal::bad_magic));
    std::uint64_t const types_end = std::uint64_t{header.type_offset} + header.type_bytes;
    std::uint64_t const strings_end = std::uint64_t{header.string_offset} + header.string_bytes;
    CRUCIBLE_TRY(bytes, read_kernel_bytes(io, block, alloc, header.header_bytes + core::max(types_end, strings_end)));
    return TypeRecords::adopt(alloc, std::move(bytes)).map_err(refuse_records);
}

}  // namespace fixy::btf
