#pragma once

// The reader of the section .BTF.ext of a BPF object: the records of the
// functions, of the lines and of the CO-RE relocations of each program
// section, as the BPF compiler writes them for the loader.
//
//   ExtRecords::read(bytes)      the records of bytes, or the ExtRefusal of
//                       the first rule that the bytes break
//   run_of(part, names, section) the records of one part for one program
//                       section, whose name the strings of the type records
//                       names hold
//   record_at<Record>(run, index) one record of a run
//
// The format
//   The header names three parts after it: the records of the functions
//   (struct bpf_func_info), of the lines (struct bpf_line_info) and, in a
//   header of 32 bytes or more, of the CO-RE relocations (struct
//   bpf_core_relo).  Each part starts with the size of its records, and then
//   holds one block for each program section: the offset of the name of the
//   section in the strings of the type records, the count of the records,
//   and the records.  Each offset of an instruction in a record is in bytes
//   from the start of its section.  The format is the one of libbpf, and the
//   kernel reads only the records of the functions and of the lines, which
//   the loader takes from it.
//
// The read
//   read checks the header, the bounds of each part, the size of the records
//   of each part, and the bounds of each block.  So each later read of a
//   record lies inside the bytes.  An ExtRecords borrows the bytes, which an
//   embedded object holds for the whole process.

#include <fixy/os/Btf.h>
#include <foundation/ByteSeal.h>
#include <foundation/Platform.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Region.h>
#include <foundation/core/Text.h>
#include <foundation/os/AbiRecords.h>

#include <cstdint>

namespace fixy::btf {

// The first rule of the format that the bytes of a read break.
enum class ExtRefusal : std::uint8_t {
    header_past_the_bytes = 1,
    bad_magic,
    bad_version,
    bad_header_size,
    part_past_the_bytes,
    bad_record_size,
    block_past_the_part,
};

// The parts of the records.
enum class ExtPart : std::uint8_t {
    functions,
    lines,
    relocations,
};

// The header of the records (struct btf_ext_header), with its optional part
// of the CO-RE relocations.
struct ExtHeader {
    std::uint16_t magic = 0;
    std::uint8_t version = 0;
    std::uint8_t flags = 0;
    std::uint32_t header_bytes = 0;
    std::uint32_t function_offset = 0;
    std::uint32_t function_bytes = 0;
    std::uint32_t line_offset = 0;
    std::uint32_t line_bytes = 0;
};

struct ExtRelocationPart {
    std::uint32_t relocation_offset = 0;
    std::uint32_t relocation_bytes = 0;
};

// The record of a function (struct bpf_func_info): the byte offset of its
// first instruction in its section, and the id of its function type.
struct FunctionRecord {
    std::uint32_t instruction_offset = 0;
    std::uint32_t type = 0;
};

// The record of a line (struct bpf_line_info): the byte offset of the
// instruction in its section, the names of the file and of the line in the
// strings of the type records, and the line and the column, as the line in
// the high 22 bits and the column in the low 10 bits.
struct LineRecord {
    std::uint32_t instruction_offset = 0;
    std::uint32_t file_name = 0;
    std::uint32_t line_text = 0;
    std::uint32_t line_column = 0;
};

// The kind of a CO-RE relocation (enum bpf_core_relo_kind).  The enumeration
// is open: the bytes can hold a kind of a later compiler.
enum class[[= ::foundation::core::open_values{}]] CoreKind : std::uint32_t {
    byte_offset = 0,
    byte_size = 1,
    field_exists = 2,
    field_signed = 3,
    left_shift = 4,
    right_shift = 5,
    local_type_id = 6,
    target_type_id = 7,
    type_exists = 8,
    type_size = 9,
    enum_value_exists = 10,
    enum_value = 11,
    type_matches = 12,
};

// A CO-RE relocation (struct bpf_core_relo): the byte offset of the
// instruction in its section, the id of the root type in the local type
// records, the offset of the access string in their strings, and the kind.
struct CoreRelocation {
    std::uint32_t instruction_offset = 0;
    std::uint32_t type = 0;
    std::uint32_t access = 0;
    CoreKind kind = CoreKind::byte_offset;
};

// The records of one part for one section: the bytes of the records, the
// size of each record, which is at least the size of the record of the
// part, and their count.
struct RecordRun {
    ::foundation::core::View<std::uint8_t const> bytes{};
    std::uint32_t record_bytes = 0;
    std::uint32_t count = 0;
};

// The record of type Record at index of run, or no value past the count.  A
// later format can give a longer record, and the read takes its first bytes.
template <class Record>
[[nodiscard]] ::foundation::core::Option<Record> record_at(RecordRun const& run, std::uint32_t index) noexcept {
    if (index >= run.count || run.record_bytes < sizeof(Record)) return ::foundation::core::none;
    return ::foundation::os::read_record<Record>(run.bytes, std::uint64_t{index} * run.record_bytes);
}

// The records of the section .BTF.ext of one object.  Only read makes them,
// and they borrow the bytes of the read.
class ExtRecords {
public:
    // The records of bytes, or the refusal of the first rule that bytes
    // break.  The result is a Result of the class, so the definition follows
    // the class, and read is a template for the reason of TypeRecords::read.
    // Complexity: linear in the blocks of the parts.
    template <class Bytes = ::foundation::core::View<std::uint8_t const>>
        requires(__is_same(Bytes, ::foundation::core::View<std::uint8_t const>))
    [[nodiscard]] static auto read(Bytes bytes) noexcept;

    // The records of part for the section of the name section in the strings
    // of names, or no value when the part holds no block of that section.
    // Complexity: linear in the blocks of the part.
    [[nodiscard]] ::foundation::core::Option<RecordRun> run_of(ExtPart part, TypeRecords const& names,
                                                               ::foundation::core::TextView section) const noexcept;

    // The same run, for a section whose name is the bytes section, such as
    // the name that the ELF reader gives (ElfImage::section_name).
    [[nodiscard]] ::foundation::core::Option<RecordRun>
    run_of(ExtPart part, TypeRecords const& names, ::foundation::core::View<std::uint8_t const> section) const noexcept;

private:
    ExtRecords(::foundation::core::View<std::uint8_t const> bytes, ExtHeader const& header,
               ExtRelocationPart const& relocations) noexcept
        : bytes_{bytes}, header_{header}, relocations_{relocations} {}

    // The header and the relocation part of bytes, when bytes follow the
    // format, or the refusal.
    struct Checked {
        ExtHeader header{};
        ExtRelocationPart relocations{};
    };
    [[nodiscard]] static ::foundation::core::Result<Checked, ExtRefusal>
    check_(::foundation::core::View<std::uint8_t const> bytes) noexcept;

    // The bytes of part, which the check of read bounds.
    [[nodiscard]] ::foundation::core::View<std::uint8_t const> part_bytes_(ExtPart part) const noexcept;

    ::foundation::core::View<std::uint8_t const> bytes_{};
    ExtHeader header_{};
    ExtRelocationPart relocations_{};
};

template <class Bytes>
    requires(__is_same(Bytes, ::foundation::core::View<std::uint8_t const>))
auto ExtRecords::read(Bytes bytes) noexcept {
    using Read = ::foundation::core::Result<ExtRecords, ExtRefusal>;
    ::foundation::core::Result<Checked, ExtRefusal> checked = check_(bytes);
    if (checked.is_err())
        return Read{::foundation::core::err(checked.err().expect("a refused read holds its refusal"))};
    Checked const parts = std::move(checked).expect("a read with no refusal holds its header");
    return Read{ExtRecords{bytes, parts.header, parts.relocations}};
}

}  // namespace fixy::btf
