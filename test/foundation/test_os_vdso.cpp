// Tests of the vDSO door of foundation/os/Vdso.h: the parse of ELF images that
// the test builds with the records of <elf.h>, the parse of the tables of an
// aarch64 kernel, the parse of the vDSO of the process, the clock read and the
// CPU read.
//
// The built images are the oracle of the layout of the door: the door reads
// its own ELF64 records, and the test writes each field through the records
// of the C library.  The loaded segment of a built image has an address that
// is not zero, so each lookup also proves the translation from an address to
// an offset.  An image names its symbols in a table of DT_HASH or in one of
// DT_GNU_HASH.  The linker of a kernel wrote the tables of the aarch64 image, and
// its clock is the last symbol, so a count that is too small does not find it.
// The clock read of the vDSO lies between two reads through the
// system call.  So does the read of the kernel clock and of the page source,
// through the vDSO and with no vDSO clock.  Four threads read the door beside
// a fifth thread that plants the clock, and the tsan preset finds no race.
// The CPU read of a pinned thread names the CPU and the node of the pin
// through the vDSO, through the system call and through the page source.  A
// host with no vDSO prints one skip line for each part that needs the vDSO.
// test/test_clock_failed_read.cpp does the test of a planted clock.

#include <foundation/os/Vdso.h>

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/os/ClockPlant.h>
#include <fixy/os/CpuPinned.h>
#include <fixy/os/Sched.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/Platform.h>
#include <foundation/Quarantine.h>
#include <foundation/core/Convert.h>
#include <foundation/core/Region.h>
#include <foundation/core/Report.h>
#include <foundation/os/Auxiliary.h>
#include <foundation/os/Elf.h>
#include <foundation/os/PageSource.h>

#include <cstddef>
#include <cstdint>
#include <utility>

#include "../damaged_bytes.h"
#include "../door_keys.h"
#include "vdso_aarch64_tables.h"

namespace {

namespace core = ::foundation::core;
namespace os = ::foundation::os;

// The bytes of a built image.
constexpr std::size_t kImageBytes = 1024;

// The virtual address of the loaded segment of a built image.
constexpr std::uint64_t kLoadAddress = 0x1000;

// The offsets of the parts of a built image.
constexpr std::size_t kProgramOffset = 64;
constexpr std::size_t kDynamicOffset = 176;
constexpr std::size_t kDynamicCount = 9;
constexpr std::size_t kHashOffset = 320;
constexpr std::size_t kSymbolOffset = 360;
constexpr std::size_t kSymbolCount = 6;
constexpr std::size_t kVersionOffset = 504;
constexpr std::size_t kDefinitionOffset = 520;
constexpr std::size_t kStringOffset = 608;
constexpr std::size_t kGnuHashOffset = 800;
constexpr std::size_t kFirstFunctionOffset = 960;
constexpr std::size_t kSecondFunctionOffset = 976;

// The change that a test makes to a built image.  The last four change the table
// of DT_GNU_HASH.
enum class Defect : std::uint8_t {
    none,
    bad_magic,
    thirty_two_bits,
    other_machine,
    version_past_the_definitions,
    bucket_past_the_chains,
    bucket_before_the_chains,
    buckets_past_the_image,
    chain_with_no_end,
};

// The hash table that the dynamic section of a built image names.
enum class HashTable : std::uint8_t {
    system_v,
    gnu,
    absent,
};

#if defined(__x86_64__)
constexpr core::TextView kClockName{"__vdso_clock_gettime"};
constexpr core::TextView kClockVersion{"LINUX_2.6"};
#elif defined(__aarch64__)
constexpr core::TextView kClockName{"__kernel_clock_gettime"};
constexpr core::TextView kClockVersion{"LINUX_2.6.39"};
#endif

}  // namespace

CRUCIBLE_I_KNOW_WHAT_IM_DOING("ORACLE[elf-records-of-libc]: the test builds each ELF image with the records of <elf.h>, the oracle of the layout of the door")
#include <elf.h>

namespace {

#if defined(__x86_64__)
constexpr Elf64_Half kHostMachine = EM_X86_64;
#elif defined(__aarch64__)
constexpr Elf64_Half kHostMachine = EM_AARCH64;
#endif

namespace elf = ::foundation::os::elf;

// The door reads the vDSO with the ELF reader of foundation/os/Elf.h.  Each
// record of the reader has the size and the field offsets of its record of
// <elf.h>, and each word of its enumerations is the word of <elf.h>.
// test/foundation/test_os_elf.cpp builds its objects with the records of the
// reader, so these checks bind those objects to the ABI too.
static_assert(sizeof(elf::FileHeader) == sizeof(Elf64_Ehdr));
static_assert(__builtin_offsetof(elf::FileHeader, word_class) == EI_CLASS);
static_assert(__builtin_offsetof(elf::FileHeader, data_encoding) == EI_DATA);
static_assert(__builtin_offsetof(elf::FileHeader, identity_version) == EI_VERSION);
static_assert(__builtin_offsetof(elf::FileHeader, system_abi) == EI_OSABI);
static_assert(__builtin_offsetof(elf::FileHeader, system_abi_version) == EI_ABIVERSION);
static_assert(__builtin_offsetof(elf::FileHeader, type) == __builtin_offsetof(Elf64_Ehdr, e_type));
static_assert(__builtin_offsetof(elf::FileHeader, machine) == __builtin_offsetof(Elf64_Ehdr, e_machine));
static_assert(__builtin_offsetof(elf::FileHeader, version) == __builtin_offsetof(Elf64_Ehdr, e_version));
static_assert(__builtin_offsetof(elf::FileHeader, entry) == __builtin_offsetof(Elf64_Ehdr, e_entry));
static_assert(__builtin_offsetof(elf::FileHeader, program_offset) == __builtin_offsetof(Elf64_Ehdr, e_phoff));
static_assert(__builtin_offsetof(elf::FileHeader, section_offset) == __builtin_offsetof(Elf64_Ehdr, e_shoff));
static_assert(__builtin_offsetof(elf::FileHeader, flags) == __builtin_offsetof(Elf64_Ehdr, e_flags));
static_assert(__builtin_offsetof(elf::FileHeader, header_size) == __builtin_offsetof(Elf64_Ehdr, e_ehsize));
static_assert(__builtin_offsetof(elf::FileHeader, program_entry_size) == __builtin_offsetof(Elf64_Ehdr, e_phentsize));
static_assert(__builtin_offsetof(elf::FileHeader, program_count) == __builtin_offsetof(Elf64_Ehdr, e_phnum));
static_assert(__builtin_offsetof(elf::FileHeader, section_entry_size) == __builtin_offsetof(Elf64_Ehdr, e_shentsize));
static_assert(__builtin_offsetof(elf::FileHeader, section_count) == __builtin_offsetof(Elf64_Ehdr, e_shnum));
static_assert(__builtin_offsetof(elf::FileHeader, section_names) == __builtin_offsetof(Elf64_Ehdr, e_shstrndx));

static_assert(sizeof(elf::ProgramHeader) == sizeof(Elf64_Phdr));
static_assert(__builtin_offsetof(elf::ProgramHeader, flags) == __builtin_offsetof(Elf64_Phdr, p_flags));
static_assert(__builtin_offsetof(elf::ProgramHeader, offset) == __builtin_offsetof(Elf64_Phdr, p_offset));
static_assert(__builtin_offsetof(elf::ProgramHeader, address) == __builtin_offsetof(Elf64_Phdr, p_vaddr));
static_assert(__builtin_offsetof(elf::ProgramHeader, physical_address) == __builtin_offsetof(Elf64_Phdr, p_paddr));
static_assert(__builtin_offsetof(elf::ProgramHeader, file_size) == __builtin_offsetof(Elf64_Phdr, p_filesz));
static_assert(__builtin_offsetof(elf::ProgramHeader, memory_size) == __builtin_offsetof(Elf64_Phdr, p_memsz));
static_assert(__builtin_offsetof(elf::ProgramHeader, alignment) == __builtin_offsetof(Elf64_Phdr, p_align));

static_assert(sizeof(elf::SectionHeader) == sizeof(Elf64_Shdr));
static_assert(__builtin_offsetof(elf::SectionHeader, type) == __builtin_offsetof(Elf64_Shdr, sh_type));
static_assert(__builtin_offsetof(elf::SectionHeader, flags) == __builtin_offsetof(Elf64_Shdr, sh_flags));
static_assert(__builtin_offsetof(elf::SectionHeader, address) == __builtin_offsetof(Elf64_Shdr, sh_addr));
static_assert(__builtin_offsetof(elf::SectionHeader, offset) == __builtin_offsetof(Elf64_Shdr, sh_offset));
static_assert(__builtin_offsetof(elf::SectionHeader, size) == __builtin_offsetof(Elf64_Shdr, sh_size));
static_assert(__builtin_offsetof(elf::SectionHeader, link) == __builtin_offsetof(Elf64_Shdr, sh_link));
static_assert(__builtin_offsetof(elf::SectionHeader, info) == __builtin_offsetof(Elf64_Shdr, sh_info));
static_assert(__builtin_offsetof(elf::SectionHeader, alignment) == __builtin_offsetof(Elf64_Shdr, sh_addralign));
static_assert(__builtin_offsetof(elf::SectionHeader, entry_size) == __builtin_offsetof(Elf64_Shdr, sh_entsize));

static_assert(sizeof(elf::Symbol) == sizeof(Elf64_Sym));
static_assert(__builtin_offsetof(elf::Symbol, info) == __builtin_offsetof(Elf64_Sym, st_info));
static_assert(__builtin_offsetof(elf::Symbol, other) == __builtin_offsetof(Elf64_Sym, st_other));
static_assert(__builtin_offsetof(elf::Symbol, section) == __builtin_offsetof(Elf64_Sym, st_shndx));
static_assert(__builtin_offsetof(elf::Symbol, value) == __builtin_offsetof(Elf64_Sym, st_value));
static_assert(__builtin_offsetof(elf::Symbol, size) == __builtin_offsetof(Elf64_Sym, st_size));

static_assert(sizeof(elf::Relocation) == sizeof(Elf64_Rel));
static_assert(__builtin_offsetof(elf::Relocation, info) == __builtin_offsetof(Elf64_Rel, r_info));

static_assert(sizeof(elf::DynamicEntry) == sizeof(Elf64_Dyn));
static_assert(sizeof(elf::VersionDefinition) == sizeof(Elf64_Verdef));
static_assert(__builtin_offsetof(elf::VersionDefinition, index) == __builtin_offsetof(Elf64_Verdef, vd_ndx));
static_assert(__builtin_offsetof(elf::VersionDefinition, name_offset) == __builtin_offsetof(Elf64_Verdef, vd_aux));
static_assert(__builtin_offsetof(elf::VersionDefinition, next_offset) == __builtin_offsetof(Elf64_Verdef, vd_next));
static_assert(sizeof(elf::VersionName) == sizeof(Elf64_Verdaux));

static_assert(std::to_underlying(elf::FileType::relocatable) == ET_REL);
static_assert(std::to_underlying(elf::FileType::shared_object) == ET_DYN);
static_assert(std::to_underlying(elf::Machine::x86_64) == EM_X86_64);
static_assert(std::to_underlying(elf::Machine::aarch64) == EM_AARCH64);
static_assert(std::to_underlying(elf::Machine::bpf) == EM_BPF);
static_assert(std::to_underlying(elf::kHostMachine) == kHostMachine);
static_assert(std::to_underlying(elf::SegmentType::loaded) == PT_LOAD);
static_assert(std::to_underlying(elf::SegmentType::dynamic) == PT_DYNAMIC);
static_assert(std::to_underlying(elf::SectionType::program_bits) == SHT_PROGBITS);
static_assert(std::to_underlying(elf::SectionType::symbol_table) == SHT_SYMTAB);
static_assert(std::to_underlying(elf::SectionType::string_table) == SHT_STRTAB);
static_assert(std::to_underlying(elf::SectionType::relocations_with_addends) == SHT_RELA);
static_assert(std::to_underlying(elf::SectionType::no_bits) == SHT_NOBITS);
static_assert(std::to_underlying(elf::SectionType::relocations) == SHT_REL);
static_assert(std::to_underlying(elf::SectionFlag::write) == SHF_WRITE);
static_assert(std::to_underlying(elf::SectionFlag::allocate) == SHF_ALLOC);
static_assert(std::to_underlying(elf::SectionFlag::instructions) == SHF_EXECINSTR);
static_assert(std::to_underlying(elf::SymbolKind::object) == STT_OBJECT);
static_assert(std::to_underlying(elf::SymbolKind::function) == STT_FUNC);
static_assert(std::to_underlying(elf::SymbolKind::section) == STT_SECTION);
static_assert(std::to_underlying(elf::SymbolBinding::global) == STB_GLOBAL);
static_assert(std::to_underlying(elf::SymbolBinding::weak) == STB_WEAK);

// The bytes of a built image, aligned for each record.
struct BuiltImage {
    alignas(8) unsigned char bytes[kImageBytes]{};
};

template <class Record>
void put(BuiltImage& image, std::size_t offset, Record const& record) noexcept {
    __builtin_memcpy(image.bytes + offset, &record, sizeof(Record));
}

// Writes TEXT and its zero at CURSOR of the string table, moves the cursor
// past them, and gives the offset of the text in the table.
std::uint32_t put_text(BuiltImage& image, std::size_t& cursor, char const* text) noexcept {
    auto const offset = core::wrapping_narrow<std::uint32_t>(cursor - kStringOffset);
    std::size_t const size = __builtin_strlen(text) + 1;
    __builtin_memcpy(image.bytes + cursor, text, size);
    cursor += size;
    return offset;
}

// The address of the byte at OFFSET of a built image.
constexpr std::uint64_t address_of(std::size_t offset) noexcept { return kLoadAddress + offset; }

// A shared object of the host with one loaded segment, a dynamic section,
// six dynamic symbols and three version definitions: the functions first of
// V_ONE and second of V_TWO, an object, an undefined function and a local
// function.  The dynamic section names the hash table TABLE and no other one.
[[nodiscard]] BuiltImage build_image(Defect defect, HashTable table) noexcept {
    BuiltImage image{};
    Elf64_Ehdr header{};
    header.e_ident[EI_MAG0] = ELFMAG0;
    header.e_ident[EI_MAG1] = defect == Defect::bad_magic ? 'X' : ELFMAG1;
    header.e_ident[EI_MAG2] = ELFMAG2;
    header.e_ident[EI_MAG3] = ELFMAG3;
    header.e_ident[EI_CLASS] = defect == Defect::thirty_two_bits ? ELFCLASS32 : ELFCLASS64;
    header.e_ident[EI_DATA] = ELFDATA2LSB;
    header.e_ident[EI_VERSION] = EV_CURRENT;
    header.e_type = ET_DYN;
    header.e_machine = defect == Defect::other_machine ? EM_RISCV : kHostMachine;
    header.e_version = EV_CURRENT;
    header.e_phoff = kProgramOffset;
    header.e_ehsize = sizeof(Elf64_Ehdr);
    header.e_phentsize = sizeof(Elf64_Phdr);
    header.e_phnum = 2;
    put(image, 0, header);

    Elf64_Phdr loaded{};
    loaded.p_type = PT_LOAD;
    loaded.p_flags = PF_R | PF_X;
    loaded.p_offset = 0;
    loaded.p_vaddr = kLoadAddress;
    loaded.p_paddr = kLoadAddress;
    loaded.p_filesz = kImageBytes;
    loaded.p_memsz = kImageBytes;
    loaded.p_align = 4096;
    put(image, kProgramOffset, loaded);

    Elf64_Phdr dynamic{};
    dynamic.p_type = PT_DYNAMIC;
    dynamic.p_flags = PF_R;
    dynamic.p_offset = kDynamicOffset;
    dynamic.p_vaddr = address_of(kDynamicOffset);
    dynamic.p_paddr = address_of(kDynamicOffset);
    dynamic.p_filesz = kDynamicCount * sizeof(Elf64_Dyn);
    dynamic.p_memsz = dynamic.p_filesz;
    dynamic.p_align = 8;
    put(image, kProgramOffset + sizeof(Elf64_Phdr), dynamic);

    std::size_t cursor = kStringOffset;
    image.bytes[cursor++] = 0;
    std::uint32_t const first_name = put_text(image, cursor, "first");
    std::uint32_t const second_name = put_text(image, cursor, "second");
    std::uint32_t const object_name = put_text(image, cursor, "object");
    std::uint32_t const missing_name = put_text(image, cursor, "missing");
    std::uint32_t const local_name = put_text(image, cursor, "local");
    std::uint32_t const library_name = put_text(image, cursor, "libbuilt.so");
    std::uint32_t const one_name = put_text(image, cursor, "V_ONE");
    std::uint32_t const two_name = put_text(image, cursor, "V_TWO");
    std::size_t const string_bytes = cursor - kStringOffset;

    // An image with no hash table has an entry of DT_DEBUG in its place, which the
    // reader does not read.
    std::int64_t const hash_tag = table == HashTable::system_v ? DT_HASH
                                : table == HashTable::gnu      ? DT_GNU_HASH
                                                               : DT_DEBUG;
    std::uint64_t const hash_address = address_of(table == HashTable::gnu ? kGnuHashOffset : kHashOffset);
    Elf64_Dyn const entries[kDynamicCount] = {
        {.d_tag = hash_tag, .d_un = {.d_ptr = hash_address}},
        {.d_tag = DT_STRTAB, .d_un = {.d_ptr = address_of(kStringOffset)}},
        {.d_tag = DT_STRSZ, .d_un = {.d_val = string_bytes}},
        {.d_tag = DT_SYMTAB, .d_un = {.d_ptr = address_of(kSymbolOffset)}},
        {.d_tag = DT_SYMENT, .d_un = {.d_val = sizeof(Elf64_Sym)}},
        {.d_tag = DT_VERSYM, .d_un = {.d_ptr = address_of(kVersionOffset)}},
        {.d_tag = DT_VERDEF, .d_un = {.d_ptr = address_of(kDefinitionOffset)}},
        {.d_tag = DT_VERDEFNUM, .d_un = {.d_val = 3}},
        {.d_tag = DT_NULL, .d_un = {.d_val = 0}},
    };
    for (std::size_t index = 0; index < kDynamicCount; ++index) {
        put(image, kDynamicOffset + index * sizeof(Elf64_Dyn), entries[index]);
    }

    // Only the table that the dynamic section names stands in the image.  The GNU
    // table has two buckets: the first holds the symbols 1 and 2, and the second
    // holds the symbols 3 to 5.  Its words are the counts, one filter word of 64
    // bits, the buckets and one chain word for each symbol from the symbol 1 on.
    if (table == HashTable::system_v) {
        std::uint32_t const hash[2 + 1 + kSymbolCount] = {1, kSymbolCount, 0, 0, 0, 0, 0, 0, 0};
        put(image, kHashOffset, hash);
    }
    if (table == HashTable::gnu) {
        std::uint32_t const bucket_count = defect == Defect::buckets_past_the_image ? 0x10000000 : 2;
        std::uint32_t const first_symbol = defect == Defect::bucket_before_the_chains ? 2 : 1;
        std::uint32_t const second_bucket = defect == Defect::bucket_past_the_chains ? 0xfffffff0 : 3;
        std::uint32_t const last_chain = defect == Defect::chain_with_no_end ? 0x20 : 0x21;
        core::FixedArray<std::uint32_t, 4 + 2 + 2 + 5> const words{
            bucket_count,  first_symbol, 1,    5,    0xffffffff, 0xffffffff, 1,
            second_bucket, 0x10,         0x11, 0x12, 0x14,       last_chain};
        put(image, kGnuHashOffset, words);
    }

    auto const symbol_of = [](std::uint32_t name, unsigned char binding, unsigned char kind, Elf64_Section section,
                              std::uint64_t value) noexcept {
        Elf64_Sym symbol{};
        symbol.st_name = name;
        symbol.st_info = core::wrapping_narrow<unsigned char>(ELF64_ST_INFO(binding, kind));
        symbol.st_shndx = section;
        symbol.st_value = value;
        return symbol;
    };
    Elf64_Sym const symbols[kSymbolCount] = {
        Elf64_Sym{},
        symbol_of(first_name, STB_GLOBAL, STT_FUNC, 1, address_of(kFirstFunctionOffset)),
        symbol_of(second_name, STB_WEAK, STT_FUNC, 1, address_of(kSecondFunctionOffset)),
        symbol_of(object_name, STB_GLOBAL, STT_OBJECT, 1, address_of(kFirstFunctionOffset)),
        symbol_of(missing_name, STB_GLOBAL, STT_FUNC, SHN_UNDEF, 0),
        symbol_of(local_name, STB_LOCAL, STT_FUNC, 1, address_of(kFirstFunctionOffset)),
    };
    for (std::size_t index = 0; index < kSymbolCount; ++index) {
        put(image, kSymbolOffset + index * sizeof(Elf64_Sym), symbols[index]);
    }

    // The second function has a version that is not the default one, so its
    // word holds the hidden bit, which the door masks.
    Elf64_Half const first_version = defect == Defect::version_past_the_definitions ? 9 : 2;
    Elf64_Half const versions[kSymbolCount] = {0, first_version, Elf64_Half{3 | 0x8000}, 2, 2, 2};
    put(image, kVersionOffset, versions);

    constexpr std::size_t kDefinitionBytes = sizeof(Elf64_Verdef) + sizeof(Elf64_Verdaux);
    std::uint32_t const definition_names[3] = {library_name, one_name, two_name};
    for (std::size_t index = 0; index < 3; ++index) {
        Elf64_Verdef definition{};
        definition.vd_version = VER_DEF_CURRENT;
        definition.vd_flags = index == 0 ? VER_FLG_BASE : 0;
        definition.vd_ndx = core::wrapping_narrow<Elf64_Half>(index + 1);
        definition.vd_cnt = 1;
        definition.vd_aux = sizeof(Elf64_Verdef);
        definition.vd_next = index + 1 < 3 ? kDefinitionBytes : 0;
        Elf64_Verdaux name{};
        name.vda_name = definition_names[index];
        put(image, kDefinitionOffset + index * kDefinitionBytes, definition);
        put(image, kDefinitionOffset + index * kDefinitionBytes + sizeof(Elf64_Verdef), name);
    }
    return image;
}

// The read-only View of the first COUNT bytes of a built image.  The View
// borrows the image.
[[nodiscard]] core::View<std::uint8_t const> view_of(BuiltImage const& image CRUCIBLE_LIFETIMEBOUND,
                                                     std::size_t count) noexcept {
    return core::mint_foreign_view(&image.bytes[0], core::ElementCount{count});
}
void view_of(BuiltImage const&& image, std::size_t count) =
    delete("the View of a temporary image points into an object that the full expression ends");

// The read-only View of COUNT bytes of the vDSO of the process at ADDRESS.
[[nodiscard]] core::View<std::uint8_t const> view_of_vdso(std::uint64_t address, std::size_t count) noexcept {
    return core::mint_foreign_view(__builtin_bit_cast(std::uint8_t const*, address), core::ElementCount{count});
}

}  // namespace
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

namespace {

// The offset of NAME of VERSION in IMAGE, or kImageBytes for no value.
[[nodiscard]] std::size_t offset_or_none(core::View<std::uint8_t const> image, core::TextView name,
                                         core::TextView version) noexcept {
    return os::find_vdso_function(image, elf::kHostMachine, name, version).value_or(kImageBytes);
}

// Whether the lookup of NAME of VERSION in IMAGE gives the reason EXPECTED.
[[nodiscard]] bool misses_with(core::View<std::uint8_t const> image, core::TextView name, core::TextView version,
                               os::VdsoMiss expected) noexcept {
    return os::find_vdso_function(image, elf::kHostMachine, name, version)
        .match([](std::size_t) noexcept { return false; },
               [expected](os::VdsoMiss miss) noexcept { return miss == expected; });
}

// The parse finds each global or weak function of its version, and no other
// symbol, from the hash table TABLE.
void expect_each_function(HashTable table) {
    BuiltImage const image = build_image(Defect::none, table);
    core::View<std::uint8_t const> const bytes = view_of(image, kImageBytes);
    CRUCIBLE_FATAL_INVARIANT(os::read_vdso_extent(bytes, elf::kHostMachine).value_or(0) == kImageBytes);
    CRUCIBLE_FATAL_INVARIANT(offset_or_none(bytes, "first", "V_ONE") == kFirstFunctionOffset);
    CRUCIBLE_FATAL_INVARIANT(offset_or_none(bytes, "second", "V_TWO") == kSecondFunctionOffset);
    CRUCIBLE_FATAL_INVARIANT(misses_with(bytes, "first", "V_TWO", os::VdsoMiss::no_version));
    CRUCIBLE_FATAL_INVARIANT(misses_with(bytes, "object", "V_ONE", os::VdsoMiss::no_symbol));
    CRUCIBLE_FATAL_INVARIANT(misses_with(bytes, "missing", "V_ONE", os::VdsoMiss::no_symbol));
    CRUCIBLE_FATAL_INVARIANT(misses_with(bytes, "local", "V_ONE", os::VdsoMiss::no_symbol));
    CRUCIBLE_FATAL_INVARIANT(misses_with(bytes, "firs", "V_ONE", os::VdsoMiss::no_symbol));
    CRUCIBLE_FATAL_INVARIANT(misses_with(bytes, "absent", "V_ONE", os::VdsoMiss::no_symbol));
}

// Each of the two hash tables gives the same functions, and an image that names
// neither has no table for the lookup.
void test_reads_a_built_image() {
    expect_each_function(HashTable::system_v);
    expect_each_function(HashTable::gnu);
    BuiltImage const image = build_image(Defect::none, HashTable::absent);
    CRUCIBLE_FATAL_INVARIANT(misses_with(view_of(image, kImageBytes), "first", "V_ONE", os::VdsoMiss::no_tables));
}

// An image with the defect DEFECT in its ELF header gives no extent, and it is
// no image for the lookup.
void expect_refused_header(Defect defect) {
    BuiltImage const image = build_image(defect, HashTable::system_v);
    core::View<std::uint8_t const> const bytes = view_of(image, kImageBytes);
    CRUCIBLE_FATAL_INVARIANT(os::read_vdso_extent(bytes, elf::kHostMachine).is_none());
    CRUCIBLE_FATAL_INVARIANT(misses_with(bytes, "first", "V_ONE", os::VdsoMiss::no_image));
}

// An image with the defect DEFECT in its GNU hash table has no table for the
// lookup.
void expect_refused_gnu_table(Defect defect) {
    BuiltImage const image = build_image(defect, HashTable::gnu);
    core::View<std::uint8_t const> const bytes = view_of(image, kImageBytes);
    CRUCIBLE_FATAL_INVARIANT(misses_with(bytes, "first", "V_ONE", os::VdsoMiss::no_tables));
    CRUCIBLE_FATAL_INVARIANT(misses_with(bytes, "second", "V_TWO", os::VdsoMiss::no_tables));
}

// An image of another class, byte order or machine, a damaged GNU hash table, a cut
// image and a version index past the definitions give no function, each with its
// reason.
void test_refuses_a_broken_image() {
    expect_refused_header(Defect::bad_magic);
    expect_refused_header(Defect::thirty_two_bits);
    expect_refused_header(Defect::other_machine);
    expect_refused_gnu_table(Defect::bucket_past_the_chains);
    expect_refused_gnu_table(Defect::bucket_before_the_chains);
    expect_refused_gnu_table(Defect::buckets_past_the_image);
    expect_refused_gnu_table(Defect::chain_with_no_end);
    BuiltImage const whole = build_image(Defect::none, HashTable::system_v);
    core::View<std::uint8_t const> const cut_dynamic = view_of(whole, kDynamicOffset + 40);
    CRUCIBLE_FATAL_INVARIANT(misses_with(cut_dynamic, "first", "V_ONE", os::VdsoMiss::no_tables));
    CRUCIBLE_FATAL_INVARIANT(misses_with(view_of(whole, kStringOffset), "first", "V_ONE", os::VdsoMiss::no_tables));
    BuiltImage const unversioned = build_image(Defect::version_past_the_definitions, HashTable::system_v);
    core::View<std::uint8_t const> const bytes = view_of(unversioned, kImageBytes);
    CRUCIBLE_FATAL_INVARIANT(misses_with(bytes, "first", "V_ONE", os::VdsoMiss::no_version));
    CRUCIBLE_FATAL_INVARIANT(offset_or_none(bytes, "second", "V_TWO") == kSecondFunctionOffset);
}

// Reads the function NAME of VERSION from each cut and from each damaged word of
// WHOLE, an image of MACHINE.  Each read gives no function or an offset of the
// parse, and it ends inside the bytes.
void read_each_damage(core::View<std::uint8_t const> whole, elf::Machine machine, core::TextView name,
                      core::TextView version) {
    std::size_t found = 0;
    std::size_t absent = 0;
    auto const read = [&found, &absent, machine, name, version](core::View<std::uint8_t const> bytes) noexcept {
        static_cast<void>(os::read_vdso_extent(bytes, machine));
        bool const has_function = os::find_vdso_function(bytes, machine, name, version).is_ok();
        ++(has_function ? found : absent);
    };
    auto const alloc = ::foundation::effects::testing::test().alloc;
    ::crucible::test::for_each_cut(alloc, whole, read);
    ::crucible::test::for_each_damaged_word(alloc, whole, read);
    CRUCIBLE_FATAL_INVARIANT(found != 0 && absent != 0);
}

// The damage of an image with each of the two hash tables.
void test_reads_damaged_images() {
    BuiltImage const system_v = build_image(Defect::none, HashTable::system_v);
    read_each_damage(view_of(system_v, kImageBytes), elf::kHostMachine, "second", "V_TWO");
    BuiltImage const gnu = build_image(Defect::none, HashTable::gnu);
    read_each_damage(view_of(gnu, kImageBytes), elf::kHostMachine, "second", "V_TWO");
}

// The tables of the vDSO of an aarch64 kernel give each function that readelf
// lists, on a host of each machine.  The clock is the last symbol of the image.
void test_reads_the_tables_of_an_aarch64_kernel() {
    namespace image = ::crucible::test::vdso_aarch64;
    auto const built = image::build_image();
    core::View<std::uint8_t const> const bytes = built.view();
    auto const offset_of = [bytes](core::TextView name, core::TextView version) noexcept {
        return os::find_vdso_function(bytes, elf::Machine::aarch64, name, version).value_or(image::kImageBytes);
    };
    CRUCIBLE_FATAL_INVARIANT(os::read_vdso_extent(bytes, elf::Machine::aarch64).value_or(0) == image::kImageBytes);
    CRUCIBLE_FATAL_INVARIANT(offset_of("__kernel_clock_gettime", "LINUX_2.6.39") == 0x860);
    CRUCIBLE_FATAL_INVARIANT(offset_of("__kernel_gettimeofday", "LINUX_2.6.39") == 0x880);
    CRUCIBLE_FATAL_INVARIANT(offset_of("__kernel_clock_getres", "LINUX_2.6.39") == 0x8a0);
    CRUCIBLE_FATAL_INVARIANT(offset_of("__kernel_getrandom", "LINUX_2.6.39") == 0x960);
    CRUCIBLE_FATAL_INVARIANT(offset_of("__kernel_rt_sigreturn", "LINUX_2.6.39") == image::kImageBytes);
    CRUCIBLE_FATAL_INVARIANT(offset_of("__kernel_clock_gettime", "LINUX_2.6") == image::kImageBytes);
    CRUCIBLE_FATAL_INVARIANT(os::read_vdso_extent(bytes, elf::Machine::x86_64).is_none());
    read_each_damage(bytes, elf::Machine::aarch64, "__kernel_clock_gettime", "LINUX_2.6.39");
}

// A copy of IMAGE, a shared object of the host, whose dynamic section names no
// table of DT_HASH.  The tag of that entry becomes the tag of DT_DEBUG, which the
// reader does not read.  Complexity: linear in the image.
[[nodiscard]] core::HeapArray<std::uint8_t> copy_with_no_system_v_table(core::View<std::uint8_t const> image) noexcept {
    static constexpr std::int64_t kTagHash = 4;
    static constexpr std::uint8_t kTagDebug = 21;
    core::HeapArray<std::uint8_t> copy =
        core::mint_heap_array_copy<std::uint8_t>(::foundation::effects::testing::test().alloc, image);
    auto const checked = elf::ElfImage::read(image, elf::FileType::shared_object, elf::kHostMachine);
    checked.match(
        [&copy](elf::ElfImage const& read) noexcept {
            for (std::uint32_t position = 0; position < read.program_count(); ++position) {
                elf::ProgramHeader const program =
                    read.program(elf::ProgramIndex{position}).value_or(elf::ProgramHeader{});
                if (program.type != elf::SegmentType::dynamic) continue;
                for (std::uint64_t at = 0; at < program.file_size; at += sizeof(elf::DynamicEntry)) {
                    elf::DynamicEntry const entry =
                        read.record_at<elf::DynamicEntry>(program.offset + at).value_or(elf::DynamicEntry{});
                    if (entry.tag == kTagHash) copy.set(program.offset + at, kTagDebug);
                }
            }
        },
        [] noexcept {});
    return copy;
}

// The vDSO of the process gives its clock function of its version, and no
// function of another version.  A copy with no table of DT_HASH gives the clock at
// the same offset from its GNU hash table.  A vDSO with no GNU hash table, such as
// the one of qemu, then gives no clock, and the test prints one skip line.
void test_parses_the_vdso_of_the_process() {
    core::Option<std::uint64_t> address = os::read_auxiliary(os::AuxiliaryEntry::vdso_image);
    if (address.is_none()) {
        core::report(core::Sink::Out, "[skipped] the process has no vDSO to parse\n");
        return;
    }
    std::uint64_t const first = std::move(address).value_or(0);
    core::Option<std::size_t> extent = os::read_vdso_extent(view_of_vdso(first, 4096), elf::kHostMachine);
    CRUCIBLE_FATAL_INVARIANT(extent.is_some());
    core::View<std::uint8_t const> const image = view_of_vdso(first, std::move(extent).value_or(0));
    auto const find = [](core::View<std::uint8_t const> bytes, core::TextView name, core::TextView version) noexcept {
        return os::find_vdso_function(bytes, elf::kHostMachine, name, version);
    };
    CRUCIBLE_FATAL_INVARIANT(find(image, kClockName, kClockVersion).is_ok());
    CRUCIBLE_FATAL_INVARIANT(misses_with(image, kClockName, "LINUX_9.9", os::VdsoMiss::no_version));
#if defined(__x86_64__)
    CRUCIBLE_FATAL_INVARIANT(find(image, "__vdso_getcpu", "LINUX_2.6").is_ok());
#endif
    core::HeapArray<std::uint8_t> const gnu_only = copy_with_no_system_v_table(image);
    std::size_t const from_gnu = find(gnu_only.view(), kClockName, kClockVersion).value_or(0);
    if (from_gnu == 0) {
        CRUCIBLE_FATAL_INVARIANT(misses_with(gnu_only.view(), kClockName, kClockVersion, os::VdsoMiss::no_tables));
        core::report(core::Sink::Out, "[skipped] the vDSO of the process has no GNU hash table\n");
        return;
    }
    CRUCIBLE_FATAL_INVARIANT(from_gnu == find(image, kClockName, kClockVersion).value_or(0));
}

// The clock id of CLOCK_MONOTONIC, and a clock id that the kernel does not
// know.
constexpr std::int32_t kClockMonotonic = 1;
constexpr std::int32_t kUnknownClock = 99;

// The start-up hook keeps the reason of each function that it did not find.  The
// vDSO of the process gives a clock exactly when the clock has no reason, and a
// process with no vDSO has the reason of no image.  The vDSO of aarch64 never has
// a getcpu, so its getcpu has no reason.
void test_keeps_the_reason_of_a_miss() {
    bool const has_vdso = os::read_auxiliary(os::AuxiliaryEntry::vdso_image).is_some();
    core::Option<os::VdsoMiss> const clock = os::read_vdso_miss(os::VdsoCall::clock_gettime);
    core::Option<os::VdsoMiss> const cpu = os::read_vdso_miss(os::VdsoCall::getcpu);
    CRUCIBLE_FATAL_INVARIANT(clock.is_none() == os::read_vdso_clock(kClockMonotonic).is_some());
    CRUCIBLE_FATAL_INVARIANT(clock.is_none() == has_vdso);
    CRUCIBLE_FATAL_INVARIANT(has_vdso || clock == core::Option<os::VdsoMiss>::some(os::VdsoMiss::no_image));
#if defined(__x86_64__)
    CRUCIBLE_FATAL_INVARIANT(cpu == clock);
#else
    CRUCIBLE_FATAL_INVARIANT(cpu.is_none());
#endif
}

// The nanoseconds since the boot of a reading of CLOCK_MONOTONIC.
[[nodiscard]] std::uint64_t nanoseconds_of(os::KernelTimespec const& reading) noexcept {
    return core::wrapping_narrow<std::uint64_t>(reading.seconds) * 1000000000U
         + core::wrapping_narrow<std::uint64_t>(reading.nanoseconds);
}

// The nanoseconds of a read of CLOCK_MONOTONIC, or zero for a refused read.
[[nodiscard]] std::uint64_t nanoseconds_of_read(core::Result<os::KernelTimespec, os::Errno> read) noexcept {
    return std::move(read).match([](os::KernelTimespec time) noexcept { return nanoseconds_of(time); },
                                 [](os::Errno) noexcept { return std::uint64_t{0}; });
}

// The nanoseconds of CLOCK_MONOTONIC through the system call.
[[nodiscard]] std::uint64_t nanoseconds_by_system_call() noexcept {
    return nanoseconds_of_read(os::read_clock_by_system_call(kClockMonotonic));
}

// Whether a read gave the error einval.
[[nodiscard]] bool is_einval(core::Result<os::KernelTimespec, os::Errno> read) noexcept {
    return std::move(read).match([](os::KernelTimespec) noexcept { return false; },
                                 [](os::Errno error) noexcept { return error == os::Errno::einval; });
}

// A read of CLOCK_MONOTONIC through the vDSO lies between two reads through
// the system call, and a clock id that the kernel does not know gives einval.
void test_reads_the_clock_of_the_vdso() {
    bool const has_vdso = os::read_auxiliary(os::AuxiliaryEntry::vdso_image).is_some();
    std::uint64_t const before = nanoseconds_by_system_call();
    core::Option<core::Result<os::KernelTimespec, os::Errno>> reading = os::read_vdso_clock(kClockMonotonic);
    std::uint64_t const after = nanoseconds_by_system_call();
    if (!has_vdso) {
        CRUCIBLE_FATAL_INVARIANT(reading.is_none());
        core::report(core::Sink::Out, "[skipped] the process has no vDSO clock\n");
        return;
    }
    std::uint64_t const between = std::move(reading).match(
        [](core::Result<os::KernelTimespec, os::Errno> read) noexcept { return nanoseconds_of_read(std::move(read)); },
        [] noexcept { return std::uint64_t{0}; });
    CRUCIBLE_FATAL_INVARIANT(before <= between && between <= after);
    bool const is_refused =
        os::read_vdso_clock(kUnknownClock)
            .match([](core::Result<os::KernelTimespec, os::Errno> read) noexcept { return is_einval(std::move(read)); },
                   [] noexcept { return false; });
    CRUCIBLE_FATAL_INVARIANT(is_refused);
}

// A read of CLOCK_MONOTONIC through read_kernel_clock and through the page
// source lies between two reads through the system call.  It holds through
// the vDSO and with no vDSO clock, as before the start-up hook of the vDSO,
// when the door asks the kernel.  A clock id that the kernel does not know
// gives einval on each path.
void expect_kernel_clock_between_system_calls() {
    std::uint64_t const before = nanoseconds_by_system_call();
    std::uint64_t const between = nanoseconds_of_read(os::read_kernel_clock(kClockMonotonic));
    std::uint64_t const stamp = os::monotonic_nanoseconds().word();
    std::uint64_t const after = nanoseconds_by_system_call();
    CRUCIBLE_FATAL_INVARIANT(before <= between && between <= stamp && stamp <= after);
    CRUCIBLE_FATAL_INVARIANT(is_einval(os::read_kernel_clock(kUnknownClock)));
}

void test_reads_the_kernel_clock() {
    expect_kernel_clock_between_system_calls();
    ::fixy::TestRunnerCtx const test{::foundation::effects::testing::test()};
    core::Option<os::VdsoClockFunction> const vdso_clock = ::fixy::time::plant_clock(test, core::none);
    CRUCIBLE_FATAL_INVARIANT(os::read_vdso_clock(kClockMonotonic).is_none());
    expect_kernel_clock_between_system_calls();
    CRUCIBLE_FATAL_INVARIANT(::fixy::time::plant_clock(test, vdso_clock).is_none());
}

// The reads of each reader thread, and the pairs of plants of the planter
// thread, of the test beside a plant.
constexpr int kReadsBesidePlants = 4096;
constexpr int kPlantPairs = 1024;

// Whether a read of the vDSO door gave no value or a reading, and no error.
[[nodiscard]] bool is_reading_or_none(core::Option<core::Result<os::KernelTimespec, os::Errno>> read) noexcept {
    return std::move(read).match(
        [](core::Result<os::KernelTimespec, os::Errno> result) noexcept { return result.is_ok(); },
        [] noexcept { return true; });
}

// The body of a reader thread: it reads CLOCK_MONOTONIC and the CPU through
// the door, and gives whether each read gave no error.
[[nodiscard]] auto make_reader() noexcept {
    return [] noexcept {
        bool is_each_read_sound = true;
        for (int read = 0; read < kReadsBesidePlants; ++read) {
            if (!is_reading_or_none(os::read_vdso_clock(kClockMonotonic))) is_each_read_sound = false;
            if (os::read_kernel_clock(kClockMonotonic).is_err()) is_each_read_sound = false;
            if (os::read_current_cpu_place().is_err()) is_each_read_sound = false;
        }
        return is_each_read_sound;
    };
}

// The body of the planter thread: it plants no clock and the clock of the
// vDSO in turn, and gives whether each plant gave the function before it.  It
// ends with the clock of the vDSO planted.
[[nodiscard]] auto make_planter() noexcept {
    return [] noexcept {
        ::fixy::TestRunnerCtx const test{::foundation::effects::testing::test()};
        core::Option<os::VdsoClockFunction> const vdso_clock = ::fixy::time::plant_clock(test, core::none);
        bool is_each_plant_sound = true;
        for (int pair = 0; pair < kPlantPairs; ++pair) {
            if (::fixy::time::plant_clock(test, vdso_clock).is_some()) is_each_plant_sound = false;
            if (::fixy::time::plant_clock(test, core::none) != vdso_clock) is_each_plant_sound = false;
        }
        if (::fixy::time::plant_clock(test, vdso_clock).is_some()) is_each_plant_sound = false;
        return is_each_plant_sound;
    };
}

// Four threads read the clock and the CPU through the door, while a fifth
// thread plants no clock and the clock of the vDSO in turn.  The start-up hook
// and each plant write the words of the record through an atomic with
// release, and each read loads them with acquire.  So the tsan preset finds
// no race, and each read gives no value or a reading.
void test_reads_beside_a_plant() {
    ::fixy::BgLoadCtx const background{::foundation::effects::testing::bg()};
    auto const values = ::fixy::thread::run_joined(background, ::fixy::thread::ThreadOptions{}, make_reader(),
                                                   make_reader(), make_reader(), make_reader(), make_planter())
                            .expect("the host starts the threads of the test");
    CRUCIBLE_FATAL_INVARIANT(values.at(::fixy::index<0>()) && values.at(::fixy::index<1>()));
    CRUCIBLE_FATAL_INVARIANT(values.at(::fixy::index<2>()) && values.at(::fixy::index<3>()));
    CRUCIBLE_FATAL_INVARIANT(values.at(::fixy::index<4>()));
    bool const has_vdso = os::read_auxiliary(os::AuxiliaryEntry::vdso_image).is_some();
    CRUCIBLE_FATAL_INVARIANT(os::read_vdso_clock(kClockMonotonic).is_some() == has_vdso);
}

// The CPU of a thread that a pin holds to one CPU, through the vDSO where it
// gives getcpu and through the system call.
void test_reads_the_cpu_of_a_pinned_thread() {
    core::Result<os::CpuPlace, os::Errno> const started = os::read_cpu_by_system_call();
    CRUCIBLE_FATAL_INVARIANT(started.is_ok());
    os::CpuPlace const first = started.match([](os::CpuPlace place) noexcept { return place; },
                                             [](os::Errno) noexcept { return os::CpuPlace{}; });
    ::fixy::BgLoadCtx const background{::foundation::effects::testing::bg()};
    auto pinned = ::fixy::sched::apply_affinity_to_cpu(
        background, crucible::test::door_key_v<crucible::test::DoorCall::sched_getaffinity>,
        crucible::test::door_key_v<crucible::test::DoorCall::sched_setaffinity>, ::fixy::CpuIndex{first.cpu});
    CRUCIBLE_FATAL_INVARIANT(pinned.is_ok());
    ::fixy::sched::PriorAffinity prior = std::move(pinned).expect("the test above found the pin");
    auto const is_first_place = [first](os::CpuPlace place) noexcept {
        return place.cpu == first.cpu && place.node == first.node;
    };
    for (int read = 0; read < 64; ++read) {
        CRUCIBLE_FATAL_INVARIANT(
            os::read_current_cpu_place().match(is_first_place, [](os::Errno) noexcept { return false; }));
        CRUCIBLE_FATAL_INVARIANT(
            os::read_cpu_by_system_call().match(is_first_place, [](os::Errno) noexcept { return false; }));
        CRUCIBLE_FATAL_INVARIANT(
            os::current_node().match([first](os::NumaNodeId node) noexcept { return node.raw() == first.node; },
                                     [](os::Errno) noexcept { return false; }));
    }
    CRUCIBLE_FATAL_INVARIANT(std::move(prior).restore().is_ok());
}

}  // namespace

int main() {
    test_reads_a_built_image();
    test_refuses_a_broken_image();
    test_reads_damaged_images();
    test_reads_the_tables_of_an_aarch64_kernel();
    test_parses_the_vdso_of_the_process();
    test_keeps_the_reason_of_a_miss();
    test_reads_the_clock_of_the_vdso();
    test_reads_the_kernel_clock();
    test_reads_beside_a_plant();
    test_reads_the_cpu_of_a_pinned_thread();
    return 0;
}
