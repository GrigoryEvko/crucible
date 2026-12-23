#pragma once

// The vDSO door of the base: the clock read and the CPU read that the kernel
// maps into each process as code of user space, the vDSO.
//
// The kernel gives the address of the ELF image of the vDSO in the entry
// AT_SYSINFO_EHDR of the auxiliary vector (foundation/os/Auxiliary.h).  A
// start-up hook of src/foundation/os/Vdso.cpp reads the dynamic symbols of the
// image one time, before main, and keeps the address of each function that
// the door calls:
//   x86_64   __vdso_clock_gettime and __vdso_getcpu, of the version LINUX_2.6
//   aarch64  __kernel_clock_gettime, of the version LINUX_2.6.39.  The vDSO of
//            aarch64 has no getcpu
// A process with no vDSO, an image that the hook cannot read and a function
// that the image does not give leave the address empty.  Each call then makes a
// system call, which costs much more time than the function of the vDSO.  So the
// hook keeps the reason (read_vdso_miss), and the init door reports it one time
// (foundation/os/KernelFallbacks.h).  The process has one record
// (CRUCIBLE_PROCESS_WIDE of foundation/Platform.h), so a plant reaches each
// library that links the door.
//
// read_vdso_clock reads a clock through the vDSO, or gives no value when the
// vDSO gives no clock_gettime.  The clock door of fixy/os/MonotonicClock.h
// then asks the kernel with the key of its caller.  read_kernel_clock asks
// the kernel itself, for the page source of foundation/os/PageSource.h, which
// runs below each context.  read_current_cpu_place gives the CPU and the node
// of the calling thread through the getcpu of the vDSO, and through the getcpu
// system call when the vDSO gives none.  No function takes a context, because
// the start-up hooks of the base read the clock before main.  A read before
// the hook of the vDSO takes the path of the system call.  The door calls no
// function of the C library.  Each read through the vDSO costs no system call.
//
// The parse
//   read_vdso_extent and find_vdso_function read an ELF64 shared object of the
//   byte order of the host and of a stated machine from a View of its bytes.
//   The hook states the machine of the host.  Each read of a record checks its
//   bounds against the View, so an image that breaks a rule gives no value and
//   reads no byte outside the View.  The count of the symbols comes from the
//   table of DT_HASH, or from the table of DT_GNU_HASH when the image names only
//   that one, as the vDSO of an aarch64 kernel does.  A function matches when
//   its dynamic symbol has the name, is a global or a weak function with a
//   section, and its version definition has the version name.  The kernel gives
//   the symbols of the vDSO such versions, and the check keeps the door from a
//   function of another ABI.
//
// The planted clock
//   A working clock never fails, and it gives no reading that a stamp cannot
//   hold.  So a test of the readers of the clocks plants a clock function in
//   place of the clock_gettime of the vDSO (plant_vdso_clock).  The door is
//   below the contexts, so it cannot tell a test from a production caller.
//   So the plant takes a key, and only the door of a test in
//   fixy/os/ClockPlant.h makes the key, for a context that owns Test.  The
//   plant writes the one word of the clock, so the read of a clock costs the
//   same load with a plant and with none.
//
// This header is in the layer F0_doors of utils/rule-table.txt.  The door
// file is src/foundation/os/Vdso.cpp, which includes no system header.

#include <foundation/Platform.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Region.h>
#include <foundation/core/Text.h>
#include <foundation/os/Elf.h>
#include <foundation/os/Errno.h>
#include <foundation/os/FutexWords.h>

#include <cstddef>
#include <cstdint>

namespace foundation::os {

// The reading of the clock CLOCK through the clock_gettime of the vDSO: the
// reading, or the error of the kernel when the vDSO gave the read to the
// system call and the call failed.  No value when the vDSO of the process
// gives no clock_gettime.  CLOCK is the clock id of the kernel.
[[nodiscard]] core::Option<core::Result<KernelTimespec, Errno>> read_vdso_clock(std::int32_t clock) noexcept;

// The reading of the clock CLOCK: through the clock_gettime of the vDSO, or
// through the clock_gettime system call when the vDSO gives no clock, as
// before the start-up hook of the vDSO and in a process with no vDSO.
[[nodiscard]] core::Result<KernelTimespec, Errno> read_kernel_clock(std::int32_t clock) noexcept;

// The reading of the clock CLOCK through the clock_gettime system call.
[[nodiscard]] core::Result<KernelTimespec, Errno> read_clock_by_system_call(std::int32_t clock) noexcept;

// The CPU and the NUMA node of a thread at one read, each from zero.
struct CpuPlace {
    std::uint32_t cpu = 0;
    std::uint32_t node = 0;
};

// The CPU and the node of the calling thread: through the getcpu of the vDSO
// when the vDSO gives one, and through the getcpu system call otherwise.  The
// thread can run on another CPU right after the read.
[[nodiscard]] core::Result<CpuPlace, Errno> read_current_cpu_place() noexcept;

// The CPU and the node of the calling thread through the getcpu system call.
[[nodiscard]] core::Result<CpuPlace, Errno> read_cpu_by_system_call() noexcept;

// The bytes of an ELF64 image from its first byte to the end of the bytes of
// its last loaded segment, read from the ELF header and the program headers
// in HEAD.  No value when HEAD holds no ELF64 header of a shared object of
// the byte order of the host and of MACHINE, or no program header of a loaded
// segment.  Complexity: linear in the program headers.
[[nodiscard]] core::Option<std::size_t> read_vdso_extent(core::View<std::uint8_t const> head,
                                                         elf::Machine machine) noexcept;

// The reason why a vDSO gives no function.
enum class VdsoMiss : std::uint8_t {
    // The process has no vDSO, or its bytes hold no ELF image of the machine
    // with a loaded segment.
    no_image,
    // The image names no table that the lookup reads, or a table is damaged and
    // names a place outside the image.
    no_tables,
    // A function of the image has the name, and none of them has the version.
    no_version,
    // No global or weak function of the image has the name.
    no_symbol,
};

// The offset in IMAGE, a shared object of MACHINE, of the global or weak
// function NAME of the version VERSION, as a loaded segment maps it, or the
// reason why the image gives no such function.  Complexity: linear in the hash
// table, in the dynamic symbols and in the version definitions.
[[nodiscard]] core::Result<std::size_t, VdsoMiss> find_vdso_function(core::View<std::uint8_t const> image,
                                                                     elf::Machine machine, core::TextView name,
                                                                     core::TextView version) noexcept;

// A function of the vDSO that the door calls.
enum class VdsoCall : std::uint8_t {
    clock_gettime,
    getcpu,
};

namespace detail {

// The outcome of the lookup of one function, in the bits of one atomic.  The
// reason counts only when is_miss is true.
struct VdsoOutcome {
    VdsoMiss reason = VdsoMiss::no_image;
    bool is_miss = false;
};

// The outcome of each lookup of the start-up hook in the vDSO of the process.
// Only VdsoMissWriter writes an outcome, and src/foundation/os/Vdso.cpp defines
// that class, so each other file only reads.
class VdsoMisses final {
    friend class VdsoMissWriter;

    core::Atomic<VdsoOutcome> clock_gettime_{VdsoOutcome{}};
    core::Atomic<VdsoOutcome> getcpu_{VdsoOutcome{}};

public:
    [[nodiscard]] core::Option<VdsoMiss> read(VdsoCall function) const noexcept {
        VdsoOutcome const outcome =
            function == VdsoCall::clock_gettime ? clock_gettime_.load_acquire() : getcpu_.load_acquire();
        return outcome.is_miss ? core::Option<VdsoMiss>::some(outcome.reason) : core::none;
    }
};

// The one object of the process (CRUCIBLE_PROCESS_WIDE of
// foundation/Platform.h).  It stands in the header, so the report of
// foundation/os/KernelFallbacks.h reads it in a program that does not link the
// hook.
CRUCIBLE_PROCESS_WIDE inline constinit VdsoMisses vdso_misses_at_load_{};

}  // namespace detail

// The reason why the vDSO of the process gives no FUNCTION, so that each call of
// the door makes a system call.  No value when the vDSO gives the function, when
// the vDSO of the architecture never has it, such as the getcpu of aarch64, and
// in a program that does not link the hook.  A plant of a test changes no reason.
[[nodiscard]] inline core::Option<VdsoMiss> read_vdso_miss(VdsoCall function) noexcept {
    return detail::vdso_misses_at_load_.read(function);
}

// The door of a test to a planted clock.  Its one definition is in
// fixy/os/ClockPlant.h, which the home row of utils/rule-table.txt names.  It
// makes the key only for a context that owns Test.
class VdsoClockPlantDoor;

// The key of plant_vdso_clock.  The constructors are private, and the one
// friend is the door of a test above.  The copy is private too, so a key that
// a caller keeps in a variable passes to no call.
class [[nodiscard]] VdsoClockPlantKey final {
    friend class VdsoClockPlantDoor;

    constexpr VdsoClockPlantKey() noexcept {}
    constexpr VdsoClockPlantKey(VdsoClockPlantKey const&) noexcept {}

public:
    VdsoClockPlantKey& operator=(VdsoClockPlantKey const&) =
        delete("a key of a planted clock serves one call: make the key in the call of the door");
};

// A clock in the C ABI of the clock_gettime of the vDSO: it writes the reading
// of the clock and gives zero, or it gives -E for the error E of the kernel.
using VdsoClockFunction = int (*)(std::int32_t clock, KernelTimespec* reading) noexcept;

// Makes each later read of read_vdso_clock call FUNCTION, and gives the
// function that the door called before.  No value plants no function, and
// read_vdso_clock then gives no value, as in a process with no vDSO clock.
// Only a test calls it, with the key of the door of a test.  The word of the
// clock is an atomic, so a read on another thread sees the function before or
// after the plant.  A library that the process opens later reads the vDSO
// again, and it replaces the plant.
[[nodiscard]] core::Option<VdsoClockFunction> plant_vdso_clock(VdsoClockPlantKey key,
                                                               core::Option<VdsoClockFunction> function) noexcept;

}  // namespace foundation::os
