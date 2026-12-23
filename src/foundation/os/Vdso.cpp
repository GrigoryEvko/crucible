// The vDSO door of the base (foundation/os/Vdso.h).  It includes no system
// header.  It reads the vDSO with the ELF reader of the base
// (foundation/os/Elf.h), and test/foundation/test_os_vdso.cpp builds each of
// its images with the records of <elf.h>, so each parse there checks the
// reader too.

#include <foundation/os/Vdso.h>

#include <foundation/NoObject.h>
#include <foundation/Platform.h>
#include <foundation/StartOrder.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Convert.h>
#include <foundation/os/Auxiliary.h>
#include <foundation/os/Elf.h>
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
// that the process opens later writes the same addresses again when it can read
// them, and it then replaces a plant.
CRUCIBLE_PROCESS_WIDE inline constinit VdsoRecord vdso_at_load_{};

// The writer of the outcomes of foundation/os/Vdso.h.  The class is defined only
// in this file, so only this file writes an outcome.  No object of the class
// exists.
class VdsoMissWriter final : ::foundation::NoObject<VdsoMissWriter> {
public:
    static void write_clock_gettime_(VdsoOutcome outcome) noexcept {
        vdso_misses_at_load_.clock_gettime_.store_release(outcome);
    }

    static void write_getcpu_(VdsoOutcome outcome) noexcept { vdso_misses_at_load_.getcpu_.store_release(outcome); }
};

}  // namespace detail

namespace {

using elf::ElfImage;

// The tags of the dynamic section that the parse reads.
constexpr std::int64_t kTagEnd = 0;
constexpr std::int64_t kTagHash = 4;
constexpr std::int64_t kTagStrings = 5;
constexpr std::int64_t kTagSymbols = 6;
constexpr std::int64_t kTagStringBytes = 10;
constexpr std::int64_t kTagSymbolBytes = 11;
constexpr std::int64_t kTagGnuHash = 0x6ffffef5;
constexpr std::int64_t kTagVersions = 0x6ffffff0;
constexpr std::int64_t kTagVersionDefinitions = 0x6ffffffc;
constexpr std::int64_t kTagVersionDefinitionCount = 0x6ffffffd;
constexpr std::uint16_t kVersionIndexBits = 0x7fff;

// The most dynamic entries and version definitions that a walk reads, so a
// walk of an image with no end tag ends.
constexpr std::size_t kMaxDynamicEntries = 256;
constexpr std::size_t kMaxVersionDefinitions = 64;

// The bytes of the head of the vDSO that the start-up hook reads first: the
// smallest page of each target.  The ELF header and the program headers of
// the vDSO lie in its first page.
constexpr std::size_t kHeadBytes = 4096;

// The offset in the image of ADDRESS, through the loaded segment whose bytes
// hold it, or no value when no loaded segment holds it.  Complexity: linear in
// the program headers.
[[nodiscard]] core::Option<std::uint64_t> offset_of(ElfImage const& image, std::uint64_t address) noexcept {
    for (std::uint32_t position = 0; position < image.program_count(); ++position) {
        CRUCIBLE_LET_ELSE(program, image.program(elf::ProgramIndex{position}), core::none);
        if (program.type != elf::SegmentType::loaded || address < program.address) continue;
        std::uint64_t const into = address - program.address;
        if (into < program.file_size) return core::Option<std::uint64_t>::some(program.offset + into);
    }
    return core::none;
}

// The tables of the dynamic section that the search reads, as offsets in the
// image.  Zero is a table that the section does not name.
struct DynamicTables {
    std::uint64_t hash = 0;
    std::uint64_t gnu_hash = 0;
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
[[nodiscard]] std::uint64_t table_offset(ElfImage const& image, std::uint64_t address) noexcept {
    return offset_of(image, address).value_or(0);
}

// The tables that the dynamic section of IMAGE names.  Complexity: linear in
// the program headers and in the dynamic entries.
[[nodiscard]] core::Option<DynamicTables> read_tables(ElfImage const& image) noexcept {
    for (std::uint32_t position = 0; position < image.program_count(); ++position) {
        CRUCIBLE_LET_ELSE(program, image.program(elf::ProgramIndex{position}), core::none);
        if (program.type != elf::SegmentType::dynamic) continue;
        DynamicTables tables{};
        std::size_t const count = program.file_size / sizeof(elf::DynamicEntry);
        for (std::size_t index = 0; index < count && index < kMaxDynamicEntries; ++index) {
            CRUCIBLE_LET_ELSE(entry,
                              image.record_at<elf::DynamicEntry>(program.offset + index * sizeof(elf::DynamicEntry)),
                              core::none);
            if (entry.tag == kTagEnd) return core::Option<DynamicTables>::some(tables);
            if (entry.tag == kTagHash) tables.hash = table_offset(image, entry.value);
            if (entry.tag == kTagGnuHash) tables.gnu_hash = table_offset(image, entry.value);
            if (entry.tag == kTagStrings) tables.strings = table_offset(image, entry.value);
            if (entry.tag == kTagStringBytes) tables.string_bytes = entry.value;
            if (entry.tag == kTagSymbols) tables.symbols = table_offset(image, entry.value);
            if (entry.tag == kTagSymbolBytes) tables.symbol_bytes = entry.value;
            if (entry.tag == kTagVersions) tables.versions = table_offset(image, entry.value);
            if (entry.tag == kTagVersionDefinitions) tables.version_definitions = table_offset(image, entry.value);
            if (entry.tag == kTagVersionDefinitionCount) tables.version_definition_count = entry.value;
        }
        return core::none;
    }
    return core::none;
}

// The first words of a GNU hash table.  Then come filter_words words of 64 bits,
// which a lookup by name reads first, one word of 32 bits for each bucket, and
// one word of 32 bits for each symbol from first_symbol on, the chains.
struct GnuHashHeader {
    std::uint32_t bucket_count = 0;
    std::uint32_t first_symbol = 0;
    std::uint32_t filter_words = 0;
    std::uint32_t filter_shift = 0;
};

// The count of the dynamic symbols from the GNU hash table at TABLE, or no value
// for a damaged table.  The table does not hold the count.  A bucket holds the
// index of the first symbol of its chain, or zero for no symbol.  The symbols of
// one bucket stand beside each other, and the lowest bit of a word of the chains
// marks the last symbol of a bucket.  So the chain of the largest bucket ends at
// the last symbol.  The symbols before first_symbol are not in the table: they
// are local or not defined.  Each word is read inside the image, so a table with
// too many buckets and a chain with no end give no value at the end of the
// image.  The sums cannot wrap: TABLE lies in the image, and each count has 32
// bits.  Complexity: linear in the buckets and in the last chain.
[[nodiscard]] core::Option<std::uint64_t> count_gnu_hash_symbols(ElfImage const& image, std::uint64_t table) noexcept {
    CRUCIBLE_LET_ELSE(header, image.record_at<GnuHashHeader>(table), core::none);
    std::uint64_t const buckets =
        table + sizeof(GnuHashHeader) + std::uint64_t{header.filter_words} * sizeof(std::uint64_t);
    std::uint64_t const chains = buckets + std::uint64_t{header.bucket_count} * sizeof(std::uint32_t);
    std::uint32_t last = 0;
    for (std::uint64_t bucket = 0; bucket < header.bucket_count; ++bucket) {
        CRUCIBLE_LET_ELSE(start, image.record_at<std::uint32_t>(buckets + bucket * sizeof(std::uint32_t)), core::none);
        if (start != 0 && start < header.first_symbol) return core::none;
        if (start > last) last = start;
    }
    if (last == 0) return core::Option<std::uint64_t>::some(header.first_symbol);
    for (std::uint64_t index = last;; ++index) {
        std::uint64_t const word = chains + (index - header.first_symbol) * sizeof(std::uint32_t);
        CRUCIBLE_LET_ELSE(chain, image.record_at<std::uint32_t>(word), core::none);
        if ((chain & 1U) != 0) return core::Option<std::uint64_t>::some(index + 1);
    }
}

// The count of the dynamic symbols of IMAGE, or no value when the image names no
// hash table that the reader can read.  The dynamic section holds no count of its
// own, and the section headers do not lie in the bytes that the kernel maps.  So
// the count comes from a hash table: from the second word of the table of
// DT_HASH, or from the table of DT_GNU_HASH when the image has only that one, as
// the vDSO of aarch64 has.  Complexity: as count_gnu_hash_symbols.
[[nodiscard]] core::Option<std::uint64_t> count_symbols(ElfImage const& image, DynamicTables const& tables) noexcept {
    if (tables.hash != 0) {
        CRUCIBLE_LET_ELSE(count, image.record_at<std::uint32_t>(tables.hash + sizeof(std::uint32_t)), core::none);
        return core::Option<std::uint64_t>::some(count);
    }
    if (tables.gnu_hash != 0) return count_gnu_hash_symbols(image, tables.gnu_hash);
    return core::none;
}

// True when the version definition of INDEX in the tables has the name
// VERSION.  Complexity: linear in the version definitions.
[[nodiscard]] bool has_version_name(ElfImage const& image, core::View<std::uint8_t const> strings,
                                    DynamicTables const& tables, std::uint16_t index, core::TextView version) noexcept {
    std::uint64_t at = tables.version_definitions;
    for (std::size_t seen = 0; seen < tables.version_definition_count && seen < kMaxVersionDefinitions; ++seen) {
        CRUCIBLE_LET_ELSE(definition, image.record_at<elf::VersionDefinition>(at), false);
        if (definition.index == index) {
            CRUCIBLE_LET_ELSE(named, image.record_at<elf::VersionName>(at + definition.name_offset), false);
            return has_name_at(strings, named.name, version);
        }
        if (definition.next_offset == 0) return false;
        at += definition.next_offset;
    }
    return false;
}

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

// The getcpu of the vDSO, as the C ABI of the kernel gives it.  The kernel
// maps the image at the address of AT_SYSINFO_EHDR, and the door calls each
// function through its address.
using CpuFunction = long (*)(unsigned* cpu, unsigned* node, void* unused) noexcept;

// The lookup of a function in the vDSO of the process: its address or zero, and
// the outcome that the hook keeps.
struct VdsoLookup {
    std::uintptr_t address = 0;
    detail::VdsoOutcome outcome{};
};

// The lookup of the function NAME of the version VERSION in the vDSO of the
// process.  Complexity: as find_vdso_function.
[[nodiscard]] VdsoLookup look_up_in_vdso(core::TextView name, core::TextView version) noexcept {
    constexpr VdsoLookup kNoImage{.address = 0, .outcome = {.reason = VdsoMiss::no_image, .is_miss = true}};
    CRUCIBLE_LET_ELSE(base, read_auxiliary(AuxiliaryEntry::vdso_image), kNoImage);
    auto const* const first = __builtin_bit_cast(std::uint8_t const*, base);
    core::View<std::uint8_t const> const head = core::mint_foreign_view(first, core::ElementCount{kHeadBytes});
    CRUCIBLE_LET_ELSE(extent, read_vdso_extent(head, elf::kHostMachine), kNoImage);
    core::View<std::uint8_t const> const image = core::mint_foreign_view(first, core::ElementCount{extent});
    return find_vdso_function(image, elf::kHostMachine, name, version)
        .match([base](std::size_t offset) noexcept { return VdsoLookup{.address = base + offset, .outcome = {}}; },
               [](VdsoMiss miss) noexcept {
                   return VdsoLookup{.address = 0, .outcome = {.reason = miss, .is_miss = true}};
               });
}

// Whether FOUND replaces KEPT, the address in the record of the process: a lookup
// that found the function, or the first miss.
[[nodiscard]] bool is_better_than(VdsoLookup const& found, std::uintptr_t kept) noexcept {
    return found.address != 0 || kept == 0;
}

// The read of the vDSO, at the start step vdso_functions of
// foundation/StartOrder.h.  It comes after the step of the auxiliary vector,
// which keeps the address of the image, and before the step of the wait
// facts, which reads the clock.
//
// The hook of a library runs again at the load of the library, and it can find no
// vDSO in a process that has one: a kernel before 6.4.7 gives the auxiliary vector
// to no process that is not dumpable (foundation/os/Auxiliary.h).  The kernel does
// not move the vDSO, so a miss does not replace an address that an earlier hook
// found.
//
// The hook keeps the reason of a miss for the report of the init door.  An
// architecture whose vDSO never has a getcpu has no miss of it.
[[gnu::constructor(::foundation::start_priority_of(::foundation::StartStep::vdso_functions))]] void
read_vdso_at_start() noexcept {
    if (kHasCpuFunction) {
        VdsoLookup const cpu = look_up_in_vdso(kCpuFunction, kCpuVersion);
        if (is_better_than(cpu, detail::vdso_at_load_.getcpu.load_acquire())) {
            detail::VdsoMissWriter::write_getcpu_(cpu.outcome);
            detail::vdso_at_load_.getcpu.store_release(cpu.address);
        }
    }
    VdsoLookup const clock = look_up_in_vdso(kClockFunction, kClockVersion);
    if (is_better_than(clock, detail::vdso_at_load_.clock_gettime.load_acquire())) {
        detail::VdsoMissWriter::write_clock_gettime_(clock.outcome);
        detail::vdso_at_load_.clock_gettime.store_release(clock.address);
    }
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

core::Option<std::size_t> read_vdso_extent(core::View<std::uint8_t const> head, elf::Machine machine) noexcept {
    CRUCIBLE_LET_ELSE(image, ElfImage::read(head, elf::FileType::shared_object, machine), core::none);
    std::uint64_t extent = 0;
    for (std::uint32_t position = 0; position < image.program_count(); ++position) {
        CRUCIBLE_LET_ELSE(program, image.program(elf::ProgramIndex{position}), core::none);
        if (program.type != elf::SegmentType::loaded) continue;
        if (program.file_size > ~std::uint64_t{0} - program.offset) return core::none;
        std::uint64_t const end = program.offset + program.file_size;
        if (end > extent) extent = end;
    }
    if (extent == 0) return core::none;
    return core::Option<std::size_t>::some(extent);
}

core::Result<std::size_t, VdsoMiss> find_vdso_function(core::View<std::uint8_t const> image, elf::Machine machine,
                                                       core::TextView name, core::TextView version) noexcept {
    CRUCIBLE_LET_ELSE(checked, ElfImage::read(image, elf::FileType::shared_object, machine),
                      core::err(VdsoMiss::no_image));
    CRUCIBLE_LET_ELSE(tables, read_tables(checked), core::err(VdsoMiss::no_tables));
    bool const has_tables =
        tables.strings != 0 && tables.symbols != 0 && tables.versions != 0 && tables.version_definitions != 0;
    if (!has_tables || (tables.symbol_bytes != 0 && tables.symbol_bytes != sizeof(elf::Symbol))) {
        return core::err(VdsoMiss::no_tables);
    }
    CRUCIBLE_LET_ELSE(strings, image.window(tables.strings, tables.string_bytes), core::err(VdsoMiss::no_tables));
    CRUCIBLE_LET_ELSE(symbol_count, count_symbols(checked, tables), core::err(VdsoMiss::no_tables));
    VdsoMiss miss = VdsoMiss::no_symbol;
    for (std::size_t index = 0; index < symbol_count; ++index) {
        CRUCIBLE_LET_ELSE(symbol, checked.record_at<elf::Symbol>(tables.symbols + index * sizeof(elf::Symbol)),
                          core::err(VdsoMiss::no_tables));
        bool const is_function = elf::has_kind(symbol, elf::SymbolKind::function)
                              && (elf::has_binding(symbol, elf::SymbolBinding::global)
                                  || elf::has_binding(symbol, elf::SymbolBinding::weak))
                              && symbol.section != 0;
        if (!is_function || !has_name_at(strings, symbol.name, name)) continue;
        CRUCIBLE_LET_ELSE(version_word,
                          checked.record_at<std::uint16_t>(tables.versions + index * sizeof(std::uint16_t)),
                          core::err(VdsoMiss::no_tables));
        auto const version_index = core::wrapping_narrow<std::uint16_t>(version_word & kVersionIndexBits);
        if (!has_version_name(checked, strings, tables, version_index, version)) {
            miss = VdsoMiss::no_version;
            continue;
        }
        CRUCIBLE_LET_ELSE(offset, offset_of(checked, symbol.value), core::err(VdsoMiss::no_tables));
        return std::size_t{offset};
    }
    return core::err(miss);
}

core::Result<CpuPlace, Errno> read_cpu_by_system_call() noexcept {
    unsigned cpu = 0;
    unsigned node = 0;
    long const word = raw_syscall(detail::VdsoDoorKey::getcpu_(), static_cast<void const*>(&cpu),
                                  static_cast<void const*>(&node), Word{});
    return result_of(word).map([&cpu, &node](std::uint64_t) noexcept { return CpuPlace{.cpu = cpu, .node = node}; });
}

}  // namespace foundation::os
