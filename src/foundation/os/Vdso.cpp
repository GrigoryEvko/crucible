// The vDSO door of the base (foundation/os/Vdso.h).  It includes no system
// header.  The ELF64 records below follow the ELF chapter of the System V ABI,
// as <elf.h> gives them, and test/foundation/test_os_vdso.cpp builds each of
// its images with the records of <elf.h>, so each parse there checks the
// layout here.

#include <foundation/os/Vdso.h>

#include <foundation/NoObject.h>
#include <foundation/Platform.h>
#include <foundation/StartOrder.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Convert.h>
#include <foundation/os/Auxiliary.h>
#include <foundation/os/Syscall.h>

#include <cstddef>
#include <cstdint>

namespace foundation::os {

namespace detail {

// The source of the keys of getcpu and clock_gettime of this file (SyscallKey
// of foundation/os/Syscall.h).  The door reads the CPU and the clock with no
// context.  The class is defined only in this file, so only this file makes
// its keys.  No object of the class exists.
class VdsoDoorKey final : ::foundation::NoObject<VdsoDoorKey> {
public:
    [[nodiscard]] static constexpr SyscallKey<Syscall::getcpu> getcpu_() noexcept {
        return SyscallKey<Syscall::getcpu>{};
    }

    [[nodiscard]] static constexpr SyscallKey<Syscall::clock_gettime> clock_gettime_() noexcept {
        return SyscallKey<Syscall::clock_gettime>{};
    }
};

// The record of the vDSO of the process: the address of each function that
// the door calls, or zero.  The start-up hook writes it before main, and a
// read in a start-up hook that runs before the hook of the vDSO finds zero.
// A plant of a test writes the word of the clock after the start, so each
// word is an atomic.
struct VdsoRecord {
    core::Atomic<std::uintptr_t> clock_gettime{std::uintptr_t{0}};
    core::Atomic<std::uintptr_t> getcpu{std::uintptr_t{0}};
};

// The one record of the process (CRUCIBLE_PROCESS_WIDE of
// foundation/Platform.h).  Each program and each shared library that links
// this file holds a copy, and the dynamic linker binds each copy to one
// object.  So a plant reaches each caller of the door.  The hook of a library
// that the process opens later writes the same addresses again, and it
// replaces a plant.
CRUCIBLE_PROCESS_WIDE inline constinit VdsoRecord vdso_at_load_{};

}  // namespace detail

namespace {

// The ELF header.  Each field has the width of the ABI, so the record has no
// padding byte.
struct ElfHeader {
    std::uint8_t identity[16]{};
    std::uint16_t type = 0;
    std::uint16_t machine = 0;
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
static_assert(sizeof(ElfHeader) == 64, "the ELF64 header has 64 bytes");

// A program header.
struct ProgramHeader {
    std::uint32_t type = 0;
    std::uint32_t flags = 0;
    std::uint64_t offset = 0;
    std::uint64_t address = 0;
    std::uint64_t physical_address = 0;
    std::uint64_t file_size = 0;
    std::uint64_t memory_size = 0;
    std::uint64_t alignment = 0;
};
static_assert(sizeof(ProgramHeader) == 56, "the ELF64 program header has 56 bytes");

// An entry of the dynamic section: a tag and its value.
struct DynamicEntry {
    std::int64_t tag = 0;
    std::uint64_t value = 0;
};
static_assert(sizeof(DynamicEntry) == 16, "the ELF64 dynamic entry has 16 bytes");

// A symbol of the dynamic symbol table.
struct Symbol {
    std::uint32_t name = 0;
    std::uint8_t info = 0;
    std::uint8_t other = 0;
    std::uint16_t section = 0;
    std::uint64_t value = 0;
    std::uint64_t size = 0;
};
static_assert(sizeof(Symbol) == 24, "the ELF64 symbol has 24 bytes");

// A version definition, and the record of the name of a definition.
struct VersionDefinition {
    std::uint16_t version = 0;
    std::uint16_t flags = 0;
    std::uint16_t index = 0;
    std::uint16_t name_count = 0;
    std::uint32_t hash = 0;
    std::uint32_t name_offset = 0;
    std::uint32_t next_offset = 0;
};
static_assert(sizeof(VersionDefinition) == 20, "the ELF version definition has 20 bytes");

struct VersionName {
    std::uint32_t name = 0;
    std::uint32_t next_offset = 0;
};
static_assert(sizeof(VersionName) == 8, "the ELF version name record has 8 bytes");

// The values of the ABI that the parse reads.
constexpr std::uint8_t kClass64 = 2;
constexpr std::uint8_t kLittleEndian = 1;
constexpr std::uint16_t kSharedObject = 3;
#if defined(__x86_64__)
constexpr std::uint16_t kHostMachine = 62;
#elif defined(__aarch64__)
constexpr std::uint16_t kHostMachine = 183;
#endif
constexpr std::uint32_t kLoadedSegment = 1;
constexpr std::uint32_t kDynamicSegment = 2;
constexpr std::int64_t kTagEnd = 0;
constexpr std::int64_t kTagHash = 4;
constexpr std::int64_t kTagStrings = 5;
constexpr std::int64_t kTagSymbols = 6;
constexpr std::int64_t kTagStringBytes = 10;
constexpr std::int64_t kTagSymbolBytes = 11;
constexpr std::int64_t kTagVersions = 0x6ffffff0;
constexpr std::int64_t kTagVersionDefinitions = 0x6ffffffc;
constexpr std::int64_t kTagVersionDefinitionCount = 0x6ffffffd;
constexpr std::uint8_t kFunctionSymbol = 2;
constexpr std::uint8_t kGlobalBinding = 1;
constexpr std::uint8_t kWeakBinding = 2;
constexpr std::uint16_t kVersionIndexBits = 0x7fff;

// The most dynamic entries and version definitions that a walk reads, so a
// walk of an image with no end tag ends.
constexpr std::size_t kMaxDynamicEntries = 256;
constexpr std::size_t kMaxVersionDefinitions = 64;

// The bytes of the head of the vDSO that the start-up hook reads first: the
// smallest page of each target.  The ELF header and the program headers of
// the vDSO lie in its first page.
constexpr std::size_t kHeadBytes = 4096;

// The record of type T at OFFSET in BYTES, or no value when the record does
// not lie inside BYTES.
template <class T>
[[nodiscard]] core::Option<T> read_record(core::View<std::uint8_t const> bytes, std::uint64_t offset) noexcept {
    if (offset > bytes.size() || bytes.size() - offset < sizeof(T)) return core::none;
    T record{};
    __builtin_memcpy(&record, first_of_(core::detail::BaseLayerRead{}, bytes) + offset, sizeof(T));
    return core::Option<T>::some(record);
}

// True when STRINGS holds the characters of NAME at OFFSET, and a zero after
// them.
[[nodiscard]] bool names_at(core::View<std::uint8_t const> strings, std::uint64_t offset,
                            core::TextView name) noexcept {
    if (offset > strings.size() || strings.size() - offset <= name.size()) return false;
    std::uint8_t const* const first = first_of_(core::detail::BaseLayerRead{}, strings) + offset;
    std::size_t index = 0;
    for (char const character : name) {
        if (first[index] != core::bit_cast<std::uint8_t>(character)) return false;
        ++index;
    }
    return first[name.size()] == 0;
}

// The ELF header of IMAGE, when it is the header of an ELF64 shared object of
// the byte order and the machine of the host with program headers of the
// size of the ABI.
[[nodiscard]] core::Option<ElfHeader> read_host_header(core::View<std::uint8_t const> image) noexcept {
    CRUCIBLE_LET_ELSE(header, read_record<ElfHeader>(image, 0), core::none);
    bool const is_elf = header.identity[0] == 0x7f && header.identity[1] == 'E' && header.identity[2] == 'L'
                     && header.identity[3] == 'F';
    bool const is_host = header.identity[4] == kClass64 && header.identity[5] == kLittleEndian
                      && header.type == kSharedObject && header.machine == kHostMachine;
    if (!is_elf || !is_host || header.program_entry_size != sizeof(ProgramHeader)) return core::none;
    return core::Option<ElfHeader>::some(header);
}

// The program header at POSITION of the table of HEADER in IMAGE.
[[nodiscard]] core::Option<ProgramHeader> read_program(core::View<std::uint8_t const> image, ElfHeader const& header,
                                                       std::size_t position) noexcept {
    return read_record<ProgramHeader>(image, header.program_offset + position * sizeof(ProgramHeader));
}

// The offset in the image of ADDRESS, through the loaded segment whose bytes
// hold it, or no value when no loaded segment holds it.  Complexity: linear in
// the program headers.
[[nodiscard]] core::Option<std::uint64_t> offset_of(core::View<std::uint8_t const> image, ElfHeader const& header,
                                                    std::uint64_t address) noexcept {
    for (std::size_t position = 0; position < header.program_count; ++position) {
        CRUCIBLE_LET_ELSE(program, read_program(image, header, position), core::none);
        if (program.type != kLoadedSegment || address < program.address) continue;
        std::uint64_t const into = address - program.address;
        if (into < program.file_size) return core::Option<std::uint64_t>::some(program.offset + into);
    }
    return core::none;
}

// The tables of the dynamic section that the search reads, as offsets in the
// image.  Zero is a table that the section does not name.
struct DynamicTables {
    std::uint64_t hash = 0;
    std::uint64_t strings = 0;
    std::uint64_t string_bytes = 0;
    std::uint64_t symbols = 0;
    std::uint64_t symbol_bytes = 0;
    std::uint64_t versions = 0;
    std::uint64_t version_definitions = 0;
    std::uint64_t version_definition_count = 0;
};

// The offset in the image of the table at ADDRESS, or zero when no loaded
// segment holds the address.
[[nodiscard]] std::uint64_t table_offset(core::View<std::uint8_t const> image, ElfHeader const& header,
                                         std::uint64_t address) noexcept {
    return offset_of(image, header, address).value_or(0);
}

// The tables that the dynamic section of IMAGE names.  Complexity: linear in
// the program headers and in the dynamic entries.
[[nodiscard]] core::Option<DynamicTables> read_tables(core::View<std::uint8_t const> image,
                                                      ElfHeader const& header) noexcept {
    for (std::size_t position = 0; position < header.program_count; ++position) {
        CRUCIBLE_LET_ELSE(program, read_program(image, header, position), core::none);
        if (program.type != kDynamicSegment) continue;
        DynamicTables tables{};
        std::size_t const count = program.file_size / sizeof(DynamicEntry);
        for (std::size_t index = 0; index < count && index < kMaxDynamicEntries; ++index) {
            CRUCIBLE_LET_ELSE(entry, read_record<DynamicEntry>(image, program.offset + index * sizeof(DynamicEntry)),
                              core::none);
            if (entry.tag == kTagEnd) return core::Option<DynamicTables>::some(tables);
            if (entry.tag == kTagHash) tables.hash = table_offset(image, header, entry.value);
            if (entry.tag == kTagStrings) tables.strings = table_offset(image, header, entry.value);
            if (entry.tag == kTagStringBytes) tables.string_bytes = entry.value;
            if (entry.tag == kTagSymbols) tables.symbols = table_offset(image, header, entry.value);
            if (entry.tag == kTagSymbolBytes) tables.symbol_bytes = entry.value;
            if (entry.tag == kTagVersions) tables.versions = table_offset(image, header, entry.value);
            if (entry.tag == kTagVersionDefinitions) {
                tables.version_definitions = table_offset(image, header, entry.value);
            }
            if (entry.tag == kTagVersionDefinitionCount) tables.version_definition_count = entry.value;
        }
        return core::none;
    }
    return core::none;
}

// True when the version definition of INDEX in the tables has the name
// VERSION.  Complexity: linear in the version definitions.
[[nodiscard]] bool has_version_name(core::View<std::uint8_t const> image, core::View<std::uint8_t const> strings,
                                    DynamicTables const& tables, std::uint16_t index, core::TextView version) noexcept {
    std::uint64_t at = tables.version_definitions;
    for (std::size_t seen = 0; seen < tables.version_definition_count && seen < kMaxVersionDefinitions; ++seen) {
        CRUCIBLE_LET_ELSE(definition, read_record<VersionDefinition>(image, at), false);
        if (definition.index == index) {
            CRUCIBLE_LET_ELSE(named, read_record<VersionName>(image, at + definition.name_offset), false);
            return names_at(strings, named.name, version);
        }
        if (definition.next_offset == 0) return false;
        at += definition.next_offset;
    }
    return false;
}

// The addresses of the functions of the vDSO that the door calls, or zero for
// a function that the hook did not find.
struct VdsoAddresses {
    std::uintptr_t clock_gettime = 0;
    std::uintptr_t getcpu = 0;
};

#if defined(__x86_64__)
constexpr core::TextView kClockFunction{"__vdso_clock_gettime"};
constexpr core::TextView kClockVersion{"LINUX_2.6"};
constexpr core::TextView kCpuFunction{"__vdso_getcpu"};
constexpr core::TextView kCpuVersion{"LINUX_2.6"};
constexpr bool kHasCpuFunction = true;
#elif defined(__aarch64__)
constexpr core::TextView kClockFunction{"__kernel_clock_gettime"};
constexpr core::TextView kClockVersion{"LINUX_2.6.39"};
constexpr core::TextView kCpuFunction{""};
constexpr core::TextView kCpuVersion{""};
constexpr bool kHasCpuFunction = false;
#endif

// The address of the function NAME of the version VERSION in the vDSO at
// BASE, or zero.
[[nodiscard]] std::uintptr_t address_of_function(std::uintptr_t base, core::View<std::uint8_t const> image,
                                                 core::TextView name, core::TextView version) noexcept {
    return find_vdso_function(image, name, version)
        .match([base](std::size_t offset) noexcept { return base + offset; },
               [] noexcept { return std::uintptr_t{0}; });
}

// The getcpu of the vDSO, as the C ABI of the kernel gives it.  The kernel
// maps the image at the address of AT_SYSINFO_EHDR, and the door calls each
// function through its address.
using CpuFunction = long (*)(unsigned* cpu, unsigned* node, void* unused) noexcept;

// The addresses of the functions of the vDSO of the process.  Complexity:
// linear in the dynamic symbols of the vDSO, once.
[[nodiscard]] VdsoAddresses find_vdso_addresses() noexcept {
    VdsoAddresses found{};
    CRUCIBLE_LET_ELSE(base, read_auxiliary(AuxiliaryEntry::vdso_image), found);
    auto const* const first = __builtin_bit_cast(std::uint8_t const*, base);
    CRUCIBLE_LET_ELSE(extent, read_vdso_extent(core::mint_foreign_view(first, core::ElementCount{kHeadBytes})), found);
    core::View<std::uint8_t const> const image = core::mint_foreign_view(first, core::ElementCount{extent});
    found.clock_gettime = address_of_function(base, image, kClockFunction, kClockVersion);
    if (kHasCpuFunction) found.getcpu = address_of_function(base, image, kCpuFunction, kCpuVersion);
    return found;
}

// The read of the vDSO, at the start step vdso_functions of
// foundation/StartOrder.h.  It comes after the step of the auxiliary vector,
// which keeps the address of the image, and before the step of the wait
// facts, which reads the clock.
[[gnu::constructor(::foundation::start_priority_of(::foundation::StartStep::vdso_functions))]] void
read_vdso_at_start() noexcept {
    VdsoAddresses const found = find_vdso_addresses();
    detail::vdso_at_load_.getcpu.store_release(found.getcpu);
    detail::vdso_at_load_.clock_gettime.store_release(found.clock_gettime);
}

}  // namespace

core::Option<core::Result<KernelTimespec, Errno>> read_vdso_clock(std::int32_t clock) noexcept {
    std::uintptr_t const address = detail::vdso_at_load_.clock_gettime.load_acquire();
    if (address == 0) return core::none;
    KernelTimespec reading{};
    int const word = __builtin_bit_cast(VdsoClockFunction, address)(clock, &reading);
    return core::Option<core::Result<KernelTimespec, Errno>>::some(
        result_of(word).map([&reading](std::uint64_t) noexcept { return reading; }));
}

core::Result<KernelTimespec, Errno> read_kernel_clock(std::int32_t clock) noexcept {
    return read_vdso_clock(clock).match([](core::Result<KernelTimespec, Errno> reading) noexcept { return reading; },
                                        [clock] noexcept { return read_clock_by_system_call(clock); });
}

core::Result<KernelTimespec, Errno> read_clock_by_system_call(std::int32_t clock) noexcept {
    KernelTimespec reading{};
    long const word =
        raw_syscall(detail::VdsoDoorKey::clock_gettime_(), Word{clock}, static_cast<void const*>(&reading));
    return result_of(word).map([&reading](std::uint64_t) noexcept { return reading; });
}

core::Option<VdsoClockFunction> plant_vdso_clock(VdsoClockPlantKey /*key*/,
                                                 core::Option<VdsoClockFunction> function) noexcept {
    std::uintptr_t const planted =
        function.match([](VdsoClockFunction clock) noexcept { return __builtin_bit_cast(std::uintptr_t, clock); },
                       [] noexcept { return std::uintptr_t{0}; });
    std::uintptr_t const before = detail::vdso_at_load_.clock_gettime.exchange_acq_rel(planted);
    if (before == 0) return core::none;
    return core::Option<VdsoClockFunction>::some(__builtin_bit_cast(VdsoClockFunction, before));
}

core::Result<CpuPlace, Errno> read_current_cpu_place() noexcept {
    std::uintptr_t const address = detail::vdso_at_load_.getcpu.load_acquire();
    if (address == 0) return read_cpu_by_system_call();
    unsigned cpu = 0;
    unsigned node = 0;
    long const word = __builtin_bit_cast(CpuFunction, address)(&cpu, &node, nullptr);
    return result_of(word).map([&cpu, &node](std::uint64_t) noexcept { return CpuPlace{.cpu = cpu, .node = node}; });
}

core::Option<std::size_t> read_vdso_extent(core::View<std::uint8_t const> head) noexcept {
    CRUCIBLE_LET_ELSE(header, read_host_header(head), core::none);
    std::uint64_t extent = 0;
    for (std::size_t position = 0; position < header.program_count; ++position) {
        CRUCIBLE_LET_ELSE(program, read_program(head, header, position), core::none);
        if (program.type != kLoadedSegment) continue;
        if (program.file_size > ~std::uint64_t{0} - program.offset) return core::none;
        std::uint64_t const end = program.offset + program.file_size;
        if (end > extent) extent = end;
    }
    if (extent == 0) return core::none;
    return core::Option<std::size_t>::some(extent);
}

core::Option<std::size_t> find_vdso_function(core::View<std::uint8_t const> image, core::TextView name,
                                             core::TextView version) noexcept {
    CRUCIBLE_LET_ELSE(header, read_host_header(image), core::none);
    CRUCIBLE_LET_ELSE(tables, read_tables(image, header), core::none);
    bool const has_tables = tables.hash != 0 && tables.strings != 0 && tables.symbols != 0 && tables.versions != 0
                         && tables.version_definitions != 0;
    if (!has_tables || (tables.symbol_bytes != 0 && tables.symbol_bytes != sizeof(Symbol))) return core::none;
    CRUCIBLE_LET_ELSE(strings, image.window(tables.strings, tables.string_bytes), core::none);
    // The second word of the hash table is the count of the symbols.
    CRUCIBLE_LET_ELSE(symbol_count, read_record<std::uint32_t>(image, tables.hash + sizeof(std::uint32_t)), core::none);
    for (std::size_t index = 0; index < symbol_count; ++index) {
        CRUCIBLE_LET_ELSE(symbol, read_record<Symbol>(image, tables.symbols + index * sizeof(Symbol)), core::none);
        auto const kind = core::wrapping_narrow<std::uint8_t>(symbol.info & 0xfu);
        auto const binding = core::wrapping_narrow<std::uint8_t>(symbol.info >> 4u);
        bool const is_function =
            kind == kFunctionSymbol && (binding == kGlobalBinding || binding == kWeakBinding) && symbol.section != 0;
        if (!is_function || !names_at(strings, symbol.name, name)) continue;
        CRUCIBLE_LET_ELSE(version_word,
                          read_record<std::uint16_t>(image, tables.versions + index * sizeof(std::uint16_t)),
                          core::none);
        auto const version_index = core::wrapping_narrow<std::uint16_t>(version_word & kVersionIndexBits);
        if (!has_version_name(image, strings, tables, version_index, version)) continue;
        CRUCIBLE_LET_ELSE(offset, offset_of(image, header, symbol.value), core::none);
        return core::Option<std::size_t>::some(offset);
    }
    return core::none;
}

core::Result<CpuPlace, Errno> read_cpu_by_system_call() noexcept {
    unsigned cpu = 0;
    unsigned node = 0;
    long const word = raw_syscall(detail::VdsoDoorKey::getcpu_(), static_cast<void const*>(&cpu),
                                  static_cast<void const*>(&node), Word{});
    return result_of(word).map([&cpu, &node](std::uint64_t) noexcept { return CpuPlace{.cpu = cpu, .node = node}; });
}

}  // namespace foundation::os
