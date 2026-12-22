// The ELF reader of the base (foundation/os/Elf.h).  It includes no system
// header.

#include <foundation/os/Elf.h>

#include <foundation/core/Arithmetic.h>
#include <foundation/core/Convert.h>

#include <cstdint>

namespace foundation::os::elf {

namespace {

// The values of the identity of an ELF64 image of little-endian data, and of
// the version of the format.  The magic is the bytes 0x7f 'E' 'L' 'F' read as
// one little-endian word.
constexpr std::uint32_t kMagic = 0x464C457FU;
constexpr std::uint8_t kClass64 = 2;
constexpr std::uint8_t kLittleEndian = 1;
constexpr std::uint8_t kCurrentVersion = 1;

// The offset of the record of index in a table at first of records of size
// bytes, or no value when the sum does not fit in 64 bits.
[[nodiscard]] core::Option<std::uint64_t> table_entry(std::uint64_t first, std::uint32_t index,
                                                      std::uint64_t bytes) noexcept {
    return core::checked_add(first, std::uint64_t{index} * bytes);
}

}  // namespace

core::Option<FileHeader> ElfImage::check_header_(core::View<std::uint8_t const> bytes, FileType type,
                                                 Machine machine) noexcept {
    CRUCIBLE_LET_ELSE(header, read_record<FileHeader>(bytes, 0), core::none);
    bool const is_elf = header.magic == kMagic;
    bool const is_form = header.word_class == kClass64 && header.data_encoding == kLittleEndian
                      && header.identity_version == kCurrentVersion && header.version == kCurrentVersion;
    bool const is_kind = header.type == type && header.machine == machine;
    bool const has_programs = header.program_count == 0 || header.program_entry_size == sizeof(ProgramHeader);
    bool const has_sections =
        header.section_count == 0
        || (header.section_entry_size == sizeof(SectionHeader) && header.section_names < header.section_count);
    if (!is_elf || !is_form || !is_kind || !has_programs || !has_sections) return core::none;
    return core::Option<FileHeader>::some(header);
}

core::Option<ProgramHeader> ElfImage::program(ProgramIndex index) const noexcept {
    if (index.raw() >= program_count()) return core::none;
    CRUCIBLE_LET_ELSE(at, table_entry(header_.program_offset, index.raw(), sizeof(ProgramHeader)), core::none);
    return read_record<ProgramHeader>(bytes_, at);
}

std::uint32_t ElfImage::section_count() const noexcept { return header_.section_count; }

core::Option<SectionHeader> ElfImage::section(SectionIndex index) const noexcept {
    if (index.raw() >= section_count()) return core::none;
    CRUCIBLE_LET_ELSE(at, table_entry(header_.section_offset, index.raw(), sizeof(SectionHeader)), core::none);
    return read_record<SectionHeader>(bytes_, at);
}

core::Option<core::View<std::uint8_t const>> ElfImage::contents(SectionHeader const& section) const noexcept {
    if (section.type == SectionType::no_bits) return bytes_.window(0, 0);
    return bytes_.window(section.offset, section.size);
}

core::Option<core::View<std::uint8_t const>> ElfImage::strings_of(std::uint32_t index) const noexcept {
    CRUCIBLE_LET_ELSE(table, section(SectionIndex{index}), core::none);
    if (table.type != SectionType::string_table) return core::none;
    return contents(table);
}

bool ElfImage::is_section_named(SectionHeader const& section, core::TextView name) const noexcept {
    CRUCIBLE_LET_ELSE(strings, strings_of(header_.section_names), false);
    return has_name_at(strings, section.name, name);
}

bool ElfImage::has_section_prefix(SectionHeader const& section, core::TextView prefix) const noexcept {
    CRUCIBLE_LET_ELSE(strings, strings_of(header_.section_names), false);
    return has_name_prefix_at(strings, section.name, prefix);
}

core::Option<core::View<std::uint8_t const>> ElfImage::section_name(SectionHeader const& section) const noexcept {
    CRUCIBLE_LET_ELSE(strings, strings_of(header_.section_names), core::none);
    return name_bytes_at(strings, section.name);
}

core::Option<SectionIndex> ElfImage::find_section(core::TextView name) const noexcept {
    for (std::uint32_t index = 0; index < section_count(); ++index) {
        CRUCIBLE_LET_ELSE(found, section(SectionIndex{index}), core::none);
        if (is_section_named(found, name)) return core::Option<SectionIndex>::some(SectionIndex{index});
    }
    return core::none;
}

std::uint32_t ElfImage::symbol_count(SectionHeader const& table) const noexcept {
    if (table.type != SectionType::symbol_table || table.entry_size != sizeof(Symbol)) return 0;
    return core::narrow<std::uint32_t>(table.size / sizeof(Symbol)).value_or(0);
}

core::Option<Symbol> ElfImage::symbol(SectionHeader const& table, SymbolIndex index) const noexcept {
    if (index.raw() >= symbol_count(table)) return core::none;
    CRUCIBLE_LET_ELSE(symbols, contents(table), core::none);
    return read_record<Symbol>(symbols, std::uint64_t{index.raw()} * sizeof(Symbol));
}

bool ElfImage::is_symbol_named(SectionHeader const& table, Symbol const& symbol, core::TextView name) const noexcept {
    CRUCIBLE_LET_ELSE(strings, strings_of(table.link), false);
    return has_name_at(strings, symbol.name, name);
}

core::Option<core::View<std::uint8_t const>> ElfImage::symbol_name(SectionHeader const& table,
                                                                   Symbol const& symbol) const noexcept {
    CRUCIBLE_LET_ELSE(strings, strings_of(table.link), core::none);
    return name_bytes_at(strings, symbol.name);
}

std::uint32_t ElfImage::relocation_count(SectionHeader const& section) const noexcept {
    if (section.type != SectionType::relocations || section.entry_size != sizeof(Relocation)) return 0;
    return core::narrow<std::uint32_t>(section.size / sizeof(Relocation)).value_or(0);
}

core::Option<Relocation> ElfImage::relocation(SectionHeader const& section, std::uint32_t index) const noexcept {
    if (index >= relocation_count(section)) return core::none;
    CRUCIBLE_LET_ELSE(entries, contents(section), core::none);
    return read_record<Relocation>(entries, std::uint64_t{index} * sizeof(Relocation));
}

}  // namespace foundation::os::elf
