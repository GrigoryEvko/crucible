// Tests of the ELF reader of foundation/os/Elf.h: the reads of a relocatable
// BPF object that the test builds.  The last test reads names and records
// through foundation/os/AbiRecords.h, which the reader reads with.
//
// The test writes its objects with the records of the reader.  The oracle
// region of test/foundation/test_os_vdso.cpp compares the size and each field
// offset of each record, and each word of the enumerations, with <elf.h>, so
// the records are those of the ABI.  The tests of the embedded BPF objects
// (test/test_bpf_ring_writers.cpp and test/test_bpf_mirror_btf.cpp) read the
// objects of the BPF compiler with the reader too.
//
// The built object holds nine sections: the null section, .text, .data,
// .bss, .symtab, .strtab, .shstrtab, a program section of the name
// tp_btf/sched_switch and the section of its relocations.  The test reads
// each section by its index and by its name, the bytes of each section, the
// flags, the symbols of .symtab with their names, and the relocations.  Each
// defect of a built object gives no image, or no record of the read that
// crosses the bytes of the object.

#include <foundation/os/Elf.h>

#include <foundation/Platform.h>
#include <foundation/core/Array.h>
#include <foundation/core/Convert.h>
#include <foundation/core/Fatal.h>
#include <foundation/core/Region.h>
#include <foundation/core/Report.h>
#include <foundation/core/Scalar.h>
#include <foundation/effects/Effect.h>

#include "../damaged_bytes.h"

#include <cstddef>
#include <cstdint>
#include <utility>

namespace {

namespace core = ::foundation::core;
namespace os = ::foundation::os;
namespace elf = ::foundation::os::elf;

// The bytes of a built object.
constexpr std::size_t kObjectBytes = 1024;
using BuiltObject = core::FixedArray<std::uint8_t, kObjectBytes>;

// The offsets of the parts of a built object.
constexpr std::size_t kTextOffset = 64;
constexpr std::size_t kTextBytes = 16;
constexpr std::size_t kDataOffset = 80;
constexpr std::size_t kDataBytes = 8;
constexpr std::size_t kBssBytes = 32;
constexpr std::size_t kSymbolOffset = 88;
constexpr std::size_t kSymbolCount = 3;
constexpr std::size_t kStringOffset = 160;
constexpr std::size_t kSectionNameOffset = 192;
constexpr std::size_t kSectionOffset = 320;
constexpr std::size_t kSectionCount = 9;
constexpr std::size_t kRelocationOffset = kSectionOffset + kSectionCount * sizeof(elf::SectionHeader);
constexpr std::size_t kRelocationCount = 2;

// The change that a test makes to a built object.
enum class Defect : std::uint8_t {
    none,
    bad_magic,
    thirty_two_bits,
    big_endian,
    no_version,
    short_section_entry,
    names_past_the_sections,
    program_entry_of_no_size,
    data_past_the_bytes,
    section_table_at_the_end_of_the_range,
    symbol_entry_of_another_size,
    name_past_the_strings,
    relocation_entry_of_another_size,
    relocations_past_the_bytes,
};

// Writes the bytes of record at offset of object.  A record past the end of
// the object ends the test.
template <class Record>
void put(BuiltObject& object, std::size_t offset, Record const& record) noexcept {
    auto const image = core::bit_cast<core::FixedArray<std::uint8_t, sizeof(Record)>>(record);
    if (object.copy_window(offset, image.view()).is_err()) {
        core::fatal("each record of the test lies inside the built object");
    }
}

// Writes byte at offset of object.
void put_byte(BuiltObject& object, std::size_t offset, std::uint8_t byte) noexcept {
    object.set(core::Index<kObjectBytes>::check(offset).expect("each byte of the test lies inside the object"), byte);
}

// Writes text and its zero at cursor of the string table at first, moves the
// cursor past them, and gives the offset of the text in the table.
std::uint32_t put_text(BuiltObject& object, std::size_t first, std::size_t& cursor, core::TextView text) noexcept {
    auto const offset = core::wrapping_narrow<std::uint32_t>(cursor - first);
    for (char const character : text)
        put_byte(object, cursor++, core::bit_cast<std::uint8_t>(character));
    put_byte(object, cursor++, 0);
    return offset;
}

// A section header of type, flags, offset and size.
[[nodiscard]] elf::SectionHeader section_of(std::uint32_t name, elf::SectionType type, std::uint64_t flags,
                                            std::size_t offset, std::size_t size) noexcept {
    return elf::SectionHeader{
        .name = name, .type = type, .flags = flags, .offset = offset, .size = size, .alignment = 8};
}

// The flags of a section.
constexpr std::uint64_t kInstructionFlags =
    std::to_underlying(elf::SectionFlag::allocate) | std::to_underlying(elf::SectionFlag::instructions);
constexpr std::uint64_t kDataFlags =
    std::to_underlying(elf::SectionFlag::write) | std::to_underlying(elf::SectionFlag::allocate);

// The info word of a symbol of binding and kind.
[[nodiscard]] constexpr std::uint8_t symbol_info(elf::SymbolBinding binding, elf::SymbolKind kind) noexcept {
    return core::wrapping_narrow<std::uint8_t>((std::to_underlying(binding) << 4U) | std::to_underlying(kind));
}

// The identity of an ELF64 image of little-endian data of the first version,
// with the defect defect.
[[nodiscard]] elf::FileHeader header_of(Defect defect) noexcept {
    elf::FileHeader header{};
    // The bytes 0x7f 'E' 'L' 'F', and 'X' in place of 'E' for a bad magic.
    header.magic = defect == Defect::bad_magic ? 0x464C587FU : 0x464C457FU;
    header.word_class = defect == Defect::thirty_two_bits ? 1 : 2;
    header.data_encoding = defect == Defect::big_endian ? 2 : 1;
    header.identity_version = 1;
    header.type = elf::FileType::relocatable;
    header.machine = elf::Machine::bpf;
    header.version = defect == Defect::no_version ? 0 : 1;
    header.header_size = sizeof(elf::FileHeader);
    header.program_count = defect == Defect::program_entry_of_no_size ? 1 : 0;
    header.section_offset =
        defect == Defect::section_table_at_the_end_of_the_range ? ~std::uint64_t{0} - 8 : kSectionOffset;
    header.section_entry_size = defect == Defect::short_section_entry ? 40 : sizeof(elf::SectionHeader);
    header.section_count = kSectionCount;
    header.section_names = defect == Defect::names_past_the_sections ? kSectionCount : 6;
    return header;
}

// The info word of a relocation of type for the symbol of index symbol.
[[nodiscard]] constexpr std::uint64_t relocation_info(std::uint32_t symbol, std::uint32_t type) noexcept {
    return (std::uint64_t{symbol} << 32U) | type;
}

// The section of the relocations of section 7, with the defect defect.
[[nodiscard]] elf::SectionHeader relocations_of(std::uint32_t name, Defect defect) noexcept {
    std::size_t const offset =
        defect == Defect::relocations_past_the_bytes ? kObjectBytes - sizeof(elf::Relocation) : kRelocationOffset;
    elf::SectionHeader section =
        section_of(name, elf::SectionType::relocations, 0, offset, kRelocationCount * sizeof(elf::Relocation));
    section.link = 4;
    section.info = 7;
    section.entry_size = defect == Defect::relocation_entry_of_another_size ? 24 : sizeof(elf::Relocation);
    return section;
}

// A relocatable BPF object with the nine sections of the note at the top,
// with the defect defect.
[[nodiscard]] BuiltObject build_object(Defect defect) noexcept {
    BuiltObject object{};
    put(object, 0, header_of(defect));

    // Two instructions of the text: r0 = 0 and exit.
    put_byte(object, kTextOffset, 0xb7);
    put_byte(object, kTextOffset + 8, 0x95);
    put_byte(object, kDataOffset, 0x2a);

    std::size_t cursor = kStringOffset;
    put_byte(object, cursor++, 0);
    std::uint32_t const entry_name =
        defect == Defect::name_past_the_strings ? 4096 : put_text(object, kStringOffset, cursor, "entry");
    std::uint32_t const counter_name = put_text(object, kStringOffset, cursor, "counter");
    std::size_t const string_bytes = cursor - kStringOffset;

    put(object, kSymbolOffset + sizeof(elf::Symbol),
        elf::Symbol{.name = entry_name,
                    .info = symbol_info(elf::SymbolBinding::global, elf::SymbolKind::function),
                    .section = 1,
                    .size = kTextBytes});
    put(object, kSymbolOffset + 2 * sizeof(elf::Symbol),
        elf::Symbol{.name = counter_name,
                    .info = symbol_info(elf::SymbolBinding::local, elf::SymbolKind::object),
                    .section = 2,
                    .size = kDataBytes});

    cursor = kSectionNameOffset;
    put_byte(object, cursor++, 0);
    std::uint32_t const text_name = put_text(object, kSectionNameOffset, cursor, ".text");
    std::uint32_t const data_name = put_text(object, kSectionNameOffset, cursor, ".data");
    std::uint32_t const bss_name = put_text(object, kSectionNameOffset, cursor, ".bss");
    std::uint32_t const symbols_name = put_text(object, kSectionNameOffset, cursor, ".symtab");
    std::uint32_t const strings_name = put_text(object, kSectionNameOffset, cursor, ".strtab");
    std::uint32_t const names_name = put_text(object, kSectionNameOffset, cursor, ".shstrtab");
    std::uint32_t const program_name = put_text(object, kSectionNameOffset, cursor, "tp_btf/sched_switch");
    std::uint32_t const relocations_name = put_text(object, kSectionNameOffset, cursor, ".reltp_btf/sched_switch");
    std::size_t const name_bytes = cursor - kSectionNameOffset;

    put(object, kRelocationOffset, elf::Relocation{.offset = 0, .info = relocation_info(2, 1)});
    put(object, kRelocationOffset + sizeof(elf::Relocation),
        elf::Relocation{.offset = 8, .info = relocation_info(1, 10)});

    std::size_t const data_offset = defect == Defect::data_past_the_bytes ? kObjectBytes - 4 : kDataOffset;
    elf::SectionHeader symbols =
        section_of(symbols_name, elf::SectionType::symbol_table, 0, kSymbolOffset, kSymbolCount * sizeof(elf::Symbol));
    symbols.link = 5;
    symbols.info = 2;
    symbols.entry_size = defect == Defect::symbol_entry_of_another_size ? 16 : sizeof(elf::Symbol);
    std::size_t at = kSectionOffset;
    put(object, at, elf::SectionHeader{});
    put(object, at += sizeof(elf::SectionHeader),
        section_of(text_name, elf::SectionType::program_bits, kInstructionFlags, kTextOffset, kTextBytes));
    put(object, at += sizeof(elf::SectionHeader),
        section_of(data_name, elf::SectionType::program_bits, kDataFlags, data_offset, kDataBytes));
    put(object, at += sizeof(elf::SectionHeader),
        section_of(bss_name, elf::SectionType::no_bits, kDataFlags, kSymbolOffset, kBssBytes));
    put(object, at += sizeof(elf::SectionHeader), symbols);
    put(object, at += sizeof(elf::SectionHeader),
        section_of(strings_name, elf::SectionType::string_table, 0, kStringOffset, string_bytes));
    put(object, at += sizeof(elf::SectionHeader),
        section_of(names_name, elf::SectionType::string_table, 0, kSectionNameOffset, name_bytes));
    put(object, at += sizeof(elf::SectionHeader),
        section_of(program_name, elf::SectionType::program_bits, kInstructionFlags, kTextOffset, kTextBytes));
    put(object, at += sizeof(elf::SectionHeader), relocations_of(relocations_name, defect));
    return object;
}

// The read-only View of the first count bytes of object.
[[nodiscard]] core::View<std::uint8_t const> view_of(BuiltObject const& object CRUCIBLE_LIFETIMEBOUND,
                                                     std::size_t count) noexcept {
    return object.view().window(0, count).expect("the count is at most the bytes of the object");
}
void view_of(BuiltObject const&& object, std::size_t count) =
    delete("the View of a temporary object points into an object that the full expression ends");

// A table of names at the start of the bytes: a zero at byte 0, then
// kprobe/do_exit at byte kNameAt and its zero, kNameTableBytes bytes in all.
inline constexpr std::uint32_t kNameAt = 1;
inline constexpr std::size_t kNameTableBytes = 16;

[[nodiscard]] BuiltObject build_names() noexcept {
    BuiltObject object{};
    std::size_t cursor = 1;
    static_cast<void>(put_text(object, 0, cursor, "kprobe/do_exit"));
    return object;
}

// The word 0x12345678 at the bytes 1 to 4, low byte first.
[[nodiscard]] BuiltObject build_word() noexcept {
    BuiltObject object{};
    put_byte(object, 1, 0x78);
    put_byte(object, 2, 0x56);
    put_byte(object, 3, 0x34);
    put_byte(object, 4, 0x12);
    return object;
}

// True when found holds the bytes of the characters of text.
[[nodiscard]] bool is_bytes_of(core::Option<core::View<std::uint8_t const>> found, core::TextView text) noexcept {
    CRUCIBLE_LET_ELSE(bytes, std::move(found), false);
    if (bytes.size() != text.size()) return false;
    std::size_t index = 0;
    for (char const character : text) {
        if (os::read_record<std::uint8_t>(bytes, index).value_or(0) != core::bit_cast<std::uint8_t>(character)) {
            return false;
        }
        ++index;
    }
    return true;
}

// The image of a whole built object, or the end of the test.
[[nodiscard]] elf::ElfImage image_of(BuiltObject const& object CRUCIBLE_LIFETIMEBOUND) noexcept {
    return elf::ElfImage::read(view_of(object, kObjectBytes), elf::FileType::relocatable, elf::Machine::bpf)
        .expect("the built object is a relocatable BPF object");
}
void image_of(BuiltObject const&& object) =
    delete("the image of a temporary object points into an object that the full expression ends");

// The section of index of image, or the end of the test.
[[nodiscard]] elf::SectionHeader section_at(elf::ElfImage const& image, std::uint32_t index) noexcept {
    return image.section(elf::SectionIndex{index}).expect("the index names a section of the built object");
}

// The count of the bytes of the file of section of image, or kObjectBytes for
// no value.
[[nodiscard]] std::size_t contents_size(elf::ElfImage const& image, elf::SectionHeader const& section) noexcept {
    return image.contents(section)
        .map([](core::View<std::uint8_t const> bytes) noexcept { return bytes.size(); })
        .value_or(kObjectBytes);
}

// The index of the section of name of image, or kSectionCount for no value.
[[nodiscard]] std::uint32_t index_of(elf::ElfImage const& image, core::TextView name) noexcept {
    return image.find_section(name)
        .map([](elf::SectionIndex index) noexcept { return index.raw(); })
        .value_or(std::uint32_t{kSectionCount});
}

// The reads find each section by its index and its name, the bytes of each
// section, its flags, and each symbol of the symbol table with its name.
void test_reads_a_built_object() {
    BuiltObject const object = build_object(Defect::none);
    elf::ElfImage const image = image_of(object);
    CRUCIBLE_FATAL_INVARIANT(image.section_count() == kSectionCount);
    CRUCIBLE_FATAL_INVARIANT(image.program_count() == 0);
    CRUCIBLE_FATAL_INVARIANT(image.program(elf::ProgramIndex{0}).is_none());
    CRUCIBLE_FATAL_INVARIANT(index_of(image, ".text") == 1);
    CRUCIBLE_FATAL_INVARIANT(index_of(image, ".shstrtab") == 6);
    CRUCIBLE_FATAL_INVARIANT(index_of(image, "tp_btf/sched_switch") == 7);
    CRUCIBLE_FATAL_INVARIANT(index_of(image, ".tex") == kSectionCount);
    CRUCIBLE_FATAL_INVARIANT(index_of(image, ".texts") == kSectionCount);
    CRUCIBLE_FATAL_INVARIANT(image.section(elf::SectionIndex{kSectionCount}).is_none());

    elf::SectionHeader const text = section_at(image, 1);
    CRUCIBLE_FATAL_INVARIANT(text.type == elf::SectionType::program_bits);
    CRUCIBLE_FATAL_INVARIANT(elf::has_flag(text, elf::SectionFlag::instructions));
    CRUCIBLE_FATAL_INVARIANT(!elf::has_flag(text, elf::SectionFlag::write));
    CRUCIBLE_FATAL_INVARIANT(contents_size(image, text) == kTextBytes);
    elf::SectionHeader const data = section_at(image, 2);
    CRUCIBLE_FATAL_INVARIANT(!elf::has_flag(data, elf::SectionFlag::instructions));
    CRUCIBLE_FATAL_INVARIANT(contents_size(image, data) == kDataBytes);
    elf::SectionHeader const bss = section_at(image, 3);
    CRUCIBLE_FATAL_INVARIANT(bss.type == elf::SectionType::no_bits);
    CRUCIBLE_FATAL_INVARIANT(bss.size == kBssBytes);
    CRUCIBLE_FATAL_INVARIANT(contents_size(image, bss) == 0);

    elf::SectionHeader const program = section_at(image, 7);
    CRUCIBLE_FATAL_INVARIANT(image.has_section_prefix(program, "tp_btf/"));
    CRUCIBLE_FATAL_INVARIANT(image.has_section_prefix(program, "tp_btf/sched_switch"));
    CRUCIBLE_FATAL_INVARIANT(!image.has_section_prefix(program, "tp_btf/sched_switch_"));
    CRUCIBLE_FATAL_INVARIANT(!image.has_section_prefix(program, "tracepoint/"));
    CRUCIBLE_FATAL_INVARIANT(!image.is_section_named(program, "tp_btf/"));
    CRUCIBLE_FATAL_INVARIANT(image.is_section_named(program, "tp_btf/sched_switch"));
    CRUCIBLE_FATAL_INVARIANT(is_bytes_of(image.section_name(program), "tp_btf/sched_switch"));
    CRUCIBLE_FATAL_INVARIANT(is_bytes_of(image.section_name(section_at(image, 0)), ""));

    elf::SectionHeader const symbols = section_at(image, 4);
    CRUCIBLE_FATAL_INVARIANT(image.symbol_count(symbols) == kSymbolCount);
    CRUCIBLE_FATAL_INVARIANT(image.symbol_count(text) == 0);
    elf::Symbol const entry = image.symbol(symbols, elf::SymbolIndex{1}).expect("the table holds the entry");
    CRUCIBLE_FATAL_INVARIANT(elf::has_kind(entry, elf::SymbolKind::function));
    CRUCIBLE_FATAL_INVARIANT(elf::has_binding(entry, elf::SymbolBinding::global));
    CRUCIBLE_FATAL_INVARIANT(entry.section == 1 && entry.size == kTextBytes);
    CRUCIBLE_FATAL_INVARIANT(image.is_symbol_named(symbols, entry, "entry"));
    CRUCIBLE_FATAL_INVARIANT(!image.is_symbol_named(symbols, entry, "counter"));
    elf::Symbol const counter = image.symbol(symbols, elf::SymbolIndex{2}).expect("the table holds the counter");
    CRUCIBLE_FATAL_INVARIANT(elf::has_kind(counter, elf::SymbolKind::object));
    CRUCIBLE_FATAL_INVARIANT(elf::has_binding(counter, elf::SymbolBinding::local));
    CRUCIBLE_FATAL_INVARIANT(image.is_symbol_named(symbols, counter, "counter"));
    CRUCIBLE_FATAL_INVARIANT(image.symbol(symbols, elf::SymbolIndex{3}).is_none());
    CRUCIBLE_FATAL_INVARIANT(image.symbol(text, elf::SymbolIndex{0}).is_none());
    CRUCIBLE_FATAL_INVARIANT(is_bytes_of(image.symbol_name(symbols, entry), "entry"));
    CRUCIBLE_FATAL_INVARIANT(is_bytes_of(image.symbol_name(symbols, counter), "counter"));
    core::report(core::Sink::Out, "  test_reads_a_built_object: PASSED\n");
}

// The reads of the relocations: each offset, symbol and type in the order of
// the section, and no relocation of a section of another type.
void test_reads_the_relocations() {
    BuiltObject const object = build_object(Defect::none);
    elf::ElfImage const image = image_of(object);
    elf::SectionHeader const relocations = section_at(image, 8);
    CRUCIBLE_FATAL_INVARIANT(relocations.info == 7 && relocations.link == 4);
    CRUCIBLE_FATAL_INVARIANT(image.relocation_count(relocations) == kRelocationCount);
    elf::Relocation const first = image.relocation(relocations, 0).expect("the section holds the first relocation");
    CRUCIBLE_FATAL_INVARIANT(first.offset == 0);
    CRUCIBLE_FATAL_INVARIANT(elf::symbol_of(first) == elf::SymbolIndex{2} && elf::type_of(first) == 1);
    elf::Relocation const second = image.relocation(relocations, 1).expect("the section holds the second relocation");
    CRUCIBLE_FATAL_INVARIANT(second.offset == 8);
    CRUCIBLE_FATAL_INVARIANT(elf::symbol_of(second) == elf::SymbolIndex{1} && elf::type_of(second) == 10);
    CRUCIBLE_FATAL_INVARIANT(image.relocation(relocations, kRelocationCount).is_none());

    elf::SectionHeader const symbols = section_at(image, 4);
    CRUCIBLE_FATAL_INVARIANT(image.relocation_count(symbols) == 0);
    CRUCIBLE_FATAL_INVARIANT(image.relocation(symbols, 0).is_none());
    core::report(core::Sink::Out, "  test_reads_the_relocations: PASSED\n");
}

// An object with the defect defect gives no image.
void expect_refused_header(Defect defect) {
    BuiltObject const object = build_object(defect);
    CRUCIBLE_FATAL_INVARIANT(
        elf::ElfImage::read(view_of(object, kObjectBytes), elf::FileType::relocatable, elf::Machine::bpf).is_none());
}

// An object of another class, byte order, version, type or machine, with
// entries of the tables of another size, or cut inside its header gives no
// image.
void test_refuses_a_broken_header() {
    expect_refused_header(Defect::bad_magic);
    expect_refused_header(Defect::thirty_two_bits);
    expect_refused_header(Defect::big_endian);
    expect_refused_header(Defect::no_version);
    expect_refused_header(Defect::short_section_entry);
    expect_refused_header(Defect::names_past_the_sections);
    expect_refused_header(Defect::program_entry_of_no_size);
    BuiltObject const whole = build_object(Defect::none);
    CRUCIBLE_FATAL_INVARIANT(
        elf::ElfImage::read(view_of(whole, kObjectBytes), elf::FileType::shared_object, elf::Machine::bpf).is_none());
    CRUCIBLE_FATAL_INVARIANT(
        elf::ElfImage::read(view_of(whole, kObjectBytes), elf::FileType::relocatable, elf::kHostMachine).is_none());
    CRUCIBLE_FATAL_INVARIANT(
        elf::ElfImage::read(view_of(whole, sizeof(elf::FileHeader) - 1), elf::FileType::relocatable, elf::Machine::bpf)
            .is_none());
    core::report(core::Sink::Out, "  test_refuses_a_broken_header: PASSED\n");
}

// Each read that crosses the bytes of the object gives no record, and each
// name that crosses its string table matches no name.
void test_refuses_each_read_past_the_bytes() {
    BuiltObject const whole = build_object(Defect::none);
    elf::ElfImage const cut = elf::ElfImage::read(view_of(whole, kSectionOffset + sizeof(elf::SectionHeader) + 8),
                                                  elf::FileType::relocatable, elf::Machine::bpf)
                                  .expect("the cut object holds its header");
    CRUCIBLE_FATAL_INVARIANT(cut.section(elf::SectionIndex{0}).is_some());
    CRUCIBLE_FATAL_INVARIANT(cut.section(elf::SectionIndex{1}).is_none());
    CRUCIBLE_FATAL_INVARIANT(cut.find_section(".text").is_none());

    BuiltObject const far_data = build_object(Defect::data_past_the_bytes);
    CRUCIBLE_FATAL_INVARIANT(contents_size(image_of(far_data), section_at(image_of(far_data), 2)) == kObjectBytes);

    BuiltObject const far_table = build_object(Defect::section_table_at_the_end_of_the_range);
    CRUCIBLE_FATAL_INVARIANT(image_of(far_table).section(elf::SectionIndex{1}).is_none());
    CRUCIBLE_FATAL_INVARIANT(image_of(far_table).find_section(".text").is_none());

    BuiltObject const other_entries = build_object(Defect::symbol_entry_of_another_size);
    elf::ElfImage const other_image = image_of(other_entries);
    CRUCIBLE_FATAL_INVARIANT(other_image.symbol_count(section_at(other_image, 4)) == 0);
    CRUCIBLE_FATAL_INVARIANT(other_image.symbol(section_at(other_image, 4), elf::SymbolIndex{1}).is_none());

    BuiltObject const far_name = build_object(Defect::name_past_the_strings);
    elf::ElfImage const far_name_image = image_of(far_name);
    elf::SectionHeader const symbols = section_at(far_name_image, 4);
    elf::Symbol const entry = far_name_image.symbol(symbols, elf::SymbolIndex{1}).expect("the table holds the entry");
    CRUCIBLE_FATAL_INVARIANT(!far_name_image.is_symbol_named(symbols, entry, "entry"));
    CRUCIBLE_FATAL_INVARIANT(far_name_image.symbol_name(symbols, entry).is_none());

    BuiltObject const other_relocations = build_object(Defect::relocation_entry_of_another_size);
    elf::ElfImage const other_relocation_image = image_of(other_relocations);
    CRUCIBLE_FATAL_INVARIANT(other_relocation_image.relocation_count(section_at(other_relocation_image, 8)) == 0);
    CRUCIBLE_FATAL_INVARIANT(other_relocation_image.relocation(section_at(other_relocation_image, 8), 0).is_none());

    BuiltObject const far_relocations = build_object(Defect::relocations_past_the_bytes);
    elf::ElfImage const far_relocation_image = image_of(far_relocations);
    CRUCIBLE_FATAL_INVARIANT(far_relocation_image.relocation(section_at(far_relocation_image, 8), 0).is_none());
    core::report(core::Sink::Out, "  test_refuses_each_read_past_the_bytes: PASSED\n");
}

// The reads of foundation/os/AbiRecords.h: a name matches only with its zero,
// a prefix only before a zero inside the strings, and a record only inside
// its View.
void test_reads_names_and_records_inside_the_bytes() {
    BuiltObject const names = build_names();
    core::View<std::uint8_t const> const strings = view_of(names, kNameTableBytes);
    CRUCIBLE_FATAL_INVARIANT(os::has_name_at(strings, kNameAt, "kprobe/do_exit"));
    CRUCIBLE_FATAL_INVARIANT(!os::has_name_at(strings, kNameAt, "kprobe/"));
    CRUCIBLE_FATAL_INVARIANT(os::has_name_at(strings, 0, ""));
    CRUCIBLE_FATAL_INVARIANT(os::has_name_prefix_at(strings, kNameAt, "kprobe/"));
    CRUCIBLE_FATAL_INVARIANT(os::has_name_prefix_at(strings, kNameAt, ""));
    CRUCIBLE_FATAL_INVARIANT(!os::has_name_prefix_at(strings, kNameAt, "kretprobe/"));
    // The strings cut before the last zero hold no whole name and no prefix.
    core::View<std::uint8_t const> const cut = view_of(names, kNameTableBytes - 1);
    CRUCIBLE_FATAL_INVARIANT(!os::has_name_at(cut, kNameAt, "kprobe/do_exit"));
    CRUCIBLE_FATAL_INVARIANT(!os::has_name_prefix_at(cut, kNameAt, "kprobe/"));
    CRUCIBLE_FATAL_INVARIANT(!os::has_name_at(strings, kNameTableBytes, ""));
    CRUCIBLE_FATAL_INVARIANT(!os::has_name_at(strings, ~std::uint64_t{0}, ""));
    CRUCIBLE_FATAL_INVARIANT(is_bytes_of(os::name_bytes_at(strings, kNameAt), "kprobe/do_exit"));
    CRUCIBLE_FATAL_INVARIANT(is_bytes_of(os::name_bytes_at(strings, kNameAt + 7), "do_exit"));
    CRUCIBLE_FATAL_INVARIANT(is_bytes_of(os::name_bytes_at(strings, 0), ""));
    CRUCIBLE_FATAL_INVARIANT(os::name_bytes_at(cut, kNameAt).is_none());
    CRUCIBLE_FATAL_INVARIANT(os::name_bytes_at(strings, kNameTableBytes).is_none());

    // The word at byte 1 spans the bytes 1 to 4, at no alignment.
    BuiltObject const word = build_word();
    core::View<std::uint8_t const> const words = view_of(word, 8);
    CRUCIBLE_FATAL_INVARIANT(os::read_record<std::uint32_t>(words, 1).value_or(0) == 0x12345678U);
    CRUCIBLE_FATAL_INVARIANT(os::read_record<std::uint32_t>(words, 4).is_some());
    CRUCIBLE_FATAL_INVARIANT(os::read_record<std::uint32_t>(words, 5).is_none());
    CRUCIBLE_FATAL_INVARIANT(os::read_record<std::uint32_t>(words, 9).is_none());
    CRUCIBLE_FATAL_INVARIANT(os::read_record<std::uint32_t>(words, ~std::uint64_t{0}).is_none());
    core::report(core::Sink::Out, "  test_reads_names_and_records_inside_the_bytes: PASSED\n");
}

// Reads each section, its name and its bytes, and each symbol of image, and
// gives the count of the reads that gave a value.  A damaged count can pass
// the table, so each walk ends at the first record that the image does not
// hold.
[[nodiscard]] std::size_t read_everything(elf::ElfImage const& image) noexcept {
    std::size_t values = 0;
    for (std::uint32_t index = 0; index < image.program_count(); ++index) {
        if (image.program(elf::ProgramIndex{index}).is_none()) break;
        ++values;
    }
    for (std::uint32_t index = 0; index < image.section_count(); ++index) {
        CRUCIBLE_LET_ELSE(section, image.section(elf::SectionIndex{index}), values);
        values += image.section_name(section).is_some() ? 1U : 0U;
        values += image.has_section_prefix(section, "tp_btf/") ? 1U : 0U;
        values += image.contents(section)
                      .map([](core::View<std::uint8_t const> bytes) noexcept {
                          std::size_t sum = 1;
                          for (std::uint8_t const byte : bytes)
                              sum += byte;
                          return sum;
                      })
                      .value_or(0);
        for (std::uint32_t place = 0; place < image.symbol_count(section); ++place) {
            core::Option<elf::Symbol> found = image.symbol(section, elf::SymbolIndex{place});
            if (found.is_none()) break;
            elf::Symbol const symbol = std::move(found).expect("the symbol was read");
            values += image.is_symbol_named(section, symbol, "entry") ? 1U : 0U;
            values += image.symbol_name(section, symbol).is_some() ? 1U : 0U;
        }
        for (std::uint32_t place = 0; place < image.relocation_count(section); ++place) {
            if (image.relocation(section, place).is_none()) break;
            ++values;
        }
    }
    values += image.find_section(".absent").is_some() ? 1U : 0U;
    return values;
}

// Each cut and each damaged word of the object gives no image, or an image
// whose each read ends inside the bytes.
void test_reads_damaged_objects() {
    BuiltObject const object = build_object(Defect::none);
    auto const alloc = ::foundation::effects::testing::test().alloc;
    std::size_t images = 0;
    std::size_t refused = 0;
    std::size_t values = 0;
    auto const read = [&images, &refused, &values](core::View<std::uint8_t const> bytes) noexcept {
        core::Option<elf::ElfImage> found = elf::ElfImage::read(bytes, elf::FileType::relocatable, elf::Machine::bpf);
        if (found.is_none()) {
            ++refused;
            return;
        }
        ++images;
        values += read_everything(std::move(found).expect("the image was read"));
    };
    ::crucible::test::for_each_cut(alloc, object.view(), read);
    CRUCIBLE_FATAL_INVARIANT(refused == sizeof(elf::FileHeader));
    ::crucible::test::for_each_damaged_word(alloc, object.view(), read);
    CRUCIBLE_FATAL_INVARIANT(images != 0 && refused > sizeof(elf::FileHeader) && values != 0);
    core::report(core::Sink::Out, "  test_reads_damaged_objects: {} images read, {} refused\n", images, refused);
}

}  // namespace

int main() {
    test_reads_damaged_objects();
    test_reads_a_built_object();
    test_reads_the_relocations();
    test_refuses_a_broken_header();
    test_refuses_each_read_past_the_bytes();
    test_reads_names_and_records_inside_the_bytes();
    return 0;
}
