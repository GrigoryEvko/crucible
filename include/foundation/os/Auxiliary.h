#pragma once

// The auxiliary vector door of the base: a read of one entry of the vector
// that the kernel gives each process at its start.
//
// A start-up hook of src/foundation/os/Auxiliary.cpp asks the kernel for the
// vector one time, before main, with the option PR_GET_AUXV of prctl, and keeps
// the entries that the base reads.  When the kernel refuses the call, as a
// release before 6.4.7 does, the hook reads /proc/self/auxv.  The kernel gives
// that file to no process that is not dumpable, and it gives the call to each.
// read_auxiliary gives the kept value of one entry, so it issues no call of
// the kernel and takes no tag.  The vector holds pairs of two words: the type
// and the value.  The type AT_NULL ends it.  The door names each entry that
// the base reads with an enumerator, so no caller gives the door a number.
//
// The door does not call getauxval of the C library.  <sys/auxv.h> declares
// getauxval, and a quarantined file includes that header.  So the hook asks
// the kernel itself.
//
// This header is in the layer F0_doors of utils/rule-table.txt.  The door file
// is src/foundation/os/Auxiliary.cpp, which includes <linux/auxvec.h>.

#include <foundation/core/Choice.h>

#include <cstdint>

namespace foundation::os {

// The entries of the auxiliary vector that the base reads.
enum class AuxiliaryEntry : std::uint8_t {
    // The size of a page (AT_PAGESZ).
    page_size,
    // The smallest stack in bytes on which the kernel can deliver a signal
    // (AT_MINSIGSTKSZ).  An older kernel does not give this entry.
    minimum_signal_stack,
    // The second word of the features of the core (AT_HWCAP2).  The bits
    // are different for each architecture.  The spin-hint door reads the bit
    // of FEAT_WFxT of aarch64 in it.
    hardware_caps2,
    // The ticks in one second of the clock that procfs counts in, such as
    // the columns of /proc/stat and the times of times(2) (AT_CLKTCK).
    clock_ticks_per_second,
    // The address of the ELF header of the vDSO that the kernel maps into
    // the process (AT_SYSINFO_EHDR).  A process with no vDSO has no such
    // entry.  The vDSO door of foundation/os/Vdso.h reads the image there.
    vdso_image,
};

// The value of ENTRY that the start-up hook kept.  The Option is empty when
// the hook got the vector from neither place, when the vector does not hold
// the entry or holds the value zero for it, and in a start-up hook that runs
// before the hook of the vector.
[[nodiscard]] core::Option<std::uint64_t> read_auxiliary(AuxiliaryEntry entry) noexcept;

}  // namespace foundation::os
