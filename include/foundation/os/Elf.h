#pragma once

// The ELF reader of the base: the records of the ELF64 format of the System V
// ABI, and the bounded reads of an image of them from a View of its bytes.
//
// The vDSO door (foundation/os/Vdso.h) reads the vDSO of the process with it,
// and the model of a BPF object (crucible/perf/detail/BpfModel.h) reads the
// object with it.
// Each read of a record checks its bounds against the View, so an image that
// breaks a rule gives no value and reads no byte outside the View.  The
// reader reads only ELF64 images of little-endian data, the data of each
// platform of the project.
//
// The records follow the ELF chapter of the System V ABI, as <elf.h> gives
// them.  Each field has the width of the ABI, so no record has a padding
// byte.  test/foundation/test_os_elf.cpp compares each record with the record
// of <elf.h>, and it reads images that it builds with those records.
//
// The image
//   ElfImage::read checks the identity, the type and the machine of the
//   header, and the sizes of the entries of its tables.  An image with more
//   than 0xff00 sections keeps its count of sections in section 0, and the
//   reader reads such an image as one with no section.  Each read through an
//   ElfImage checks the bounds of its record again.
//
// This header is in the layer F0_doors of utils/rule-table.txt.  It includes
// no system header.

#include <foundation/ByteSeal.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Convert.h>
#include <foundation/core/Id.h>
#include <foundation/core/Region.h>
#include <foundation/core/Text.h>
#include <foundation/os/AbiRecords.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace foundation::os::elf {

// The type of an image (e_type).  The four enumerations of the words of a
// header are open (open_values of foundation/ByteSeal.h): an image can hold
// a word that no enumerator names, and the word is a value too.
enum class[[= ::foundation::core::open_values{}]] FileType : std::uint16_t {
    relocatable = 1,
    executable = 2,
    shared_object = 3,
};

// The machine of an image (e_machine).
enum class[[= ::foundation::core::open_values{}]] Machine : std::uint16_t {
    x86_64 = 62,
    aarch64 = 183,
    bpf = 247,
};

#if defined(__x86_64__)
inline constexpr Machine kHostMachine = Machine::x86_64;
#elif defined(__aarch64__)
inline constexpr Machine kHostMachine = Machine::aarch64;
#endif

// The type of a segment of a program header (p_type).
enum class[[= ::foundation::core::open_values{}]] SegmentType : std::uint32_t {
    null = 0,
    loaded = 1,
    dynamic = 2,
};

// The type of a section (sh_type).
enum class[[= ::foundation::core::open_values{}]] SectionType : std::uint32_t {
    null = 0,
    program_bits = 1,
    symbol_table = 2,
    string_table = 3,
    relocations_with_addends = 4,
    no_bits = 8,
    relocations = 9,
};

// A bit of the flags of a section (sh_flags).
enum class SectionFlag : std::uint64_t {
    write = 1,
    allocate = 2,
    instructions = 4,
};

// The kind of a symbol, in the low four bits of st_info.
enum class SymbolKind : std::uint8_t {
    none = 0,
    object = 1,
    function = 2,
    section = 3,
    file = 4,
};

// The binding of a symbol, in the high four bits of st_info.
enum class SymbolBinding : std::uint8_t {
    local = 0,
    global = 1,
    weak = 2,
};

// The index of a section of the table of sections, the index of a symbol of
// a symbol table, and the index of a program header.
struct SectionIndexTag final {};
struct SymbolIndexTag final {};
struct ProgramIndexTag final {};
using SectionIndex = ::foundation::core::Id<SectionIndexTag, std::uint32_t>;
using SymbolIndex = ::foundation::core::Id<SymbolIndexTag, std::uint32_t>;
using ProgramIndex = ::foundation::core::Id<ProgramIndexTag, std::uint32_t>;

// The ELF header (Elf64_Ehdr).  The 16 bytes of e_ident come first: the
// magic 0x7f 'E' 'L' 'F' as one little-endian word, the class, the data
// encoding, the version of the identity, the ABI of the system and its
// version, and seven reserved bytes.
struct FileHeader {
    std::uint32_t magic = 0;
    std::uint8_t word_class = 0;
    std::uint8_t data_encoding = 0;
    std::uint8_t identity_version = 0;
    std::uint8_t system_abi = 0;
    std::uint8_t system_abi_version = 0;
    std::uint8_t reserved_byte = 0;
    std::uint16_t reserved_half = 0;
    std::uint32_t reserved_word = 0;
    FileType type{};
    Machine machine{};
    std::uint32_t version = 0;
    std::uint64_t entry = 0;
    std::uint64_t program_offset = 0;
    std::uint64_t section_offset = 0;
    std::uint32_t flags = 0;
    std::uint16_t header_size = 0;
    std::uint16_t program_entry_size = 0;
    std::uint16_t program_count = 0;
    std::uint16_t section_entry_size = 0;
    std::uint16_t section_count = 0;
    std::uint16_t section_names = 0;
};

// A program header (Elf64_Phdr).
struct ProgramHeader {
    SegmentType type{};
    std::uint32_t flags = 0;
    std::uint64_t offset = 0;
    std::uint64_t address = 0;
    std::uint64_t physical_address = 0;
    std::uint64_t file_size = 0;
    std::uint64_t memory_size = 0;
    std::uint64_t alignment = 0;
};

// A section header (Elf64_Shdr).  link and info name another section or a
// symbol, by the type of the section.
struct SectionHeader {
    std::uint32_t name = 0;
    SectionType type{};
    std::uint64_t flags = 0;
    std::uint64_t address = 0;
    std::uint64_t offset = 0;
    std::uint64_t size = 0;
    std::uint32_t link = 0;
    std::uint32_t info = 0;
    std::uint64_t alignment = 0;
    std::uint64_t entry_size = 0;
};

// A symbol of a symbol table (Elf64_Sym).
struct Symbol {
    std::uint32_t name = 0;
    std::uint8_t info = 0;
    std::uint8_t other = 0;
    std::uint16_t section = 0;
    std::uint64_t value = 0;
    std::uint64_t size = 0;
};

// A relocation with no addend of its own (Elf64_Rel): the offset in the
// section that it changes, and the index of its symbol and its type in info.
struct Relocation {
    std::uint64_t offset = 0;
    std::uint64_t info = 0;
};

// An entry of the dynamic section: a tag and its value (Elf64_Dyn).
struct DynamicEntry {
    std::int64_t tag = 0;
    std::uint64_t value = 0;
};

// A version definition (Elf64_Verdef), and the record of the name of a
// definition (Elf64_Verdaux).
struct VersionDefinition {
    std::uint16_t version = 0;
    std::uint16_t flags = 0;
    std::uint16_t index = 0;
    std::uint16_t name_count = 0;
    std::uint32_t hash = 0;
    std::uint32_t name_offset = 0;
    std::uint32_t next_offset = 0;
};

struct VersionName {
    std::uint32_t name = 0;
    std::uint32_t next_offset = 0;
};

// True when symbol has the kind kind, or the binding binding.  A symbol can
// have a kind or a binding that the enumerations do not name.
[[nodiscard]] constexpr bool has_kind(Symbol const& symbol, SymbolKind kind) noexcept {
    return (symbol.info & 0xfU) == std::to_underlying(kind);
}

[[nodiscard]] constexpr bool has_binding(Symbol const& symbol, SymbolBinding binding) noexcept {
    return (symbol.info >> 4U) == std::to_underlying(binding);
}

// The index of the symbol of relocation, and its type, whose values the ABI
// of the machine gives.
[[nodiscard]] constexpr SymbolIndex symbol_of(Relocation const& relocation) noexcept {
    return SymbolIndex{::foundation::core::wrapping_narrow<std::uint32_t>(relocation.info >> 32U)};
}

[[nodiscard]] constexpr std::uint32_t type_of(Relocation const& relocation) noexcept {
    return ::foundation::core::wrapping_narrow<std::uint32_t>(relocation.info);
}

// True when the flags of section hold flag.
[[nodiscard]] constexpr bool has_flag(SectionHeader const& section, SectionFlag flag) noexcept {
    return (section.flags & std::to_underlying(flag)) != 0;
}

// The checked bytes of an ELF64 image of little-endian data.  An image comes
// only from read, after the check of its header, and it borrows its bytes.
class ElfImage {
public:
    // The image of bytes, when bytes hold an ELF header of the type and the
    // machine with the identity of ELF64 and of little-endian data, and the
    // entries of its tables have the sizes of the ABI.  The result is an
    // Option of the class, so the definition follows the class.
    [[nodiscard]] static auto read(::foundation::core::View<std::uint8_t const> bytes, FileType type,
                                   Machine machine) noexcept;

    [[nodiscard]] ::foundation::core::View<std::uint8_t const> bytes() const noexcept { return bytes_; }
    [[nodiscard]] FileHeader header() const noexcept { return header_; }

    // The record of type Record at offset in the image.
    template <class Record>
    [[nodiscard]] ::foundation::core::Option<Record> record_at(std::uint64_t offset) const noexcept {
        return ::foundation::os::read_record<Record>(bytes_, offset);
    }

    // The count of the program headers, and the program header of index.
    [[nodiscard]] std::uint32_t program_count() const noexcept { return header_.program_count; }
    [[nodiscard]] ::foundation::core::Option<ProgramHeader> program(ProgramIndex index) const noexcept;

    // The count of the sections, and the section header of index.
    [[nodiscard]] std::uint32_t section_count() const noexcept;
    [[nodiscard]] ::foundation::core::Option<SectionHeader> section(SectionIndex index) const noexcept;

    // The bytes of the file that section holds: none for a section of the
    // type no_bits, which holds no byte of the file, and no value when they
    // do not lie inside the image.
    [[nodiscard]] ::foundation::core::Option<::foundation::core::View<std::uint8_t const>>
    contents(SectionHeader const& section) const noexcept;

    // True when the name of section in the table of the names of the
    // sections is name, or starts with prefix.
    [[nodiscard]] bool is_section_named(SectionHeader const& section, ::foundation::core::TextView name) const noexcept;
    [[nodiscard]] bool has_section_prefix(SectionHeader const& section,
                                          ::foundation::core::TextView prefix) const noexcept;

    // The bytes of the name of section, without its zero, or no value when
    // the table of the names of the sections holds no such name.  The bytes
    // borrow the image.
    [[nodiscard]] ::foundation::core::Option<::foundation::core::View<std::uint8_t const>>
    section_name(SectionHeader const& section) const noexcept;

    // The first section of name, or no value.  Complexity: linear in the
    // sections.
    [[nodiscard]] ::foundation::core::Option<SectionIndex>
    find_section(::foundation::core::TextView name) const noexcept;

    // The count of the symbols of the symbol table table, and its symbol of
    // index.  A table of another type holds no symbol.
    [[nodiscard]] std::uint32_t symbol_count(SectionHeader const& table) const noexcept;
    [[nodiscard]] ::foundation::core::Option<Symbol> symbol(SectionHeader const& table,
                                                            SymbolIndex index) const noexcept;

    // True when the name of symbol in the string table that table links is
    // name.
    [[nodiscard]] bool is_symbol_named(SectionHeader const& table, Symbol const& symbol,
                                       ::foundation::core::TextView name) const noexcept;

    // The bytes of the name of symbol in the string table that table links,
    // without its zero, or no value when that table holds no such name.  The
    // bytes borrow the image.
    [[nodiscard]] ::foundation::core::Option<::foundation::core::View<std::uint8_t const>>
    symbol_name(SectionHeader const& table, Symbol const& symbol) const noexcept;

    // The count of the relocations of section, and its relocation of index.  A
    // section of another type, also one of relocations with addends, holds no
    // such relocation.
    [[nodiscard]] std::uint32_t relocation_count(SectionHeader const& section) const noexcept;
    [[nodiscard]] ::foundation::core::Option<Relocation> relocation(SectionHeader const& section,
                                                                    std::uint32_t index) const noexcept;

private:
    ElfImage(::foundation::core::View<std::uint8_t const> bytes, FileHeader const& header) noexcept
        : bytes_{bytes}, header_{header} {}

    // The bytes of the string table of index, or no value.
    [[nodiscard]] ::foundation::core::Option<::foundation::core::View<std::uint8_t const>>
    strings_of(std::uint32_t index) const noexcept;

    // The header of bytes, when read accepts it.
    [[nodiscard]] static ::foundation::core::Option<FileHeader>
    check_header_(::foundation::core::View<std::uint8_t const> bytes, FileType type, Machine machine) noexcept;

    ::foundation::core::View<std::uint8_t const> bytes_;
    FileHeader header_{};
};

inline auto ElfImage::read(::foundation::core::View<std::uint8_t const> bytes, FileType type,
                           Machine machine) noexcept {
    using Checked = ::foundation::core::Option<ElfImage>;
    CRUCIBLE_LET_ELSE(header, check_header_(bytes, type, machine), Checked{});
    return Checked::some(ElfImage{bytes, header});
}

}  // namespace foundation::os::elf
