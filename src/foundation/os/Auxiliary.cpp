// The auxiliary vector door of the base (foundation/os/Auxiliary.h).  It is
// the one includer of <linux/auxvec.h>.  Its start-up hook asks the kernel
// for the vector with a raw call, and reads the file of the vector through the
// file floor of foundation/os/File.h when the kernel refuses the call.  Both
// take no context, because none exists before main.

#include <foundation/os/Auxiliary.h>

#include <foundation/NoObject.h>
#include <foundation/StartOrder.h>
#include <foundation/core/Region.h>
#include <foundation/core/Text.h>
#include <foundation/os/Errno.h>
#include <foundation/os/File.h>
#include <foundation/os/PrctlWords.h>
#include <foundation/os/Syscall.h>

#include <linux/auxvec.h>

#include <cstddef>
#include <cstdint>

namespace foundation::os {

namespace detail {

// The source of the key of prctl of this file (SyscallKey of
// foundation/os/Syscall.h).  The class is defined only in this file, so only
// this file makes its key.  No object of the class exists.
class AuxiliaryDoorKey final : ::foundation::NoObject<AuxiliaryDoorKey> {
public:
    [[nodiscard]] static constexpr SyscallKey<Syscall::prctl> prctl_() noexcept { return SyscallKey<Syscall::prctl>{}; }
};

}  // namespace detail

namespace {

// The bytes of the vector that the hook reads.  The kernel gives fewer than
// 64 entries of 16 bytes.
constexpr std::size_t kAuxvCapacity = 4096;

// The entries of the vector that the base reads.  Zero is an entry that the
// vector does not hold, or that the hook could not read.
struct AuxiliaryRecord {
    std::uint64_t page_size = 0;
    std::uint64_t minimum_signal_stack = 0;
    std::uint64_t hardware_caps2 = 0;
    std::uint64_t clock_ticks_per_second = 0;
    std::uint64_t vdso_image = 0;
};

// The record of the start-up hook.  One copy in each library is correct: the
// hook of a copy writes it one time, at the load of its library, and only the
// door of that library reads it.  Each copy holds the same values, because the
// kernel gives one vector to the process.  Each read comes after the write,
// because the thread of the read starts after main starts, or it reaches the
// library through the dlopen that ran the write.  A start-up hook of a lower
// priority than this hook reads the zero record.
constinit AuxiliaryRecord auxiliary_at_load{};

// Copies the vector of the process into TEXT, and gives whether TEXT holds it.
// The call of prctl comes first, because it reads no file and the kernel gives the
// vector to each process, also to one that is not dumpable, whose /proc/self/auxv
// only root reads.  A kernel that lacks the call refuses it (the row
// auxiliary_vector_call of foundation/os/KernelFloor.h), and so can a filter of
// system calls, so each refusal takes the file.
[[nodiscard]] bool read_vector(core::FixedText<kAuxvCapacity>& text) noexcept {
    char* const first = first_of_(core::detail::BaseLayerRead{}, core::detail::buffer_of_text_(text));
    long const answer = raw_syscall(detail::AuxiliaryDoorKey::prctl_(), kPrctlGetAuxiliaryVector,
                                    static_cast<void const*>(first), kAuxvCapacity, 0, 0);
    return result_of(answer).match(
        // The answer is the size of the whole vector, and the kernel writes at
        // most the capacity.
        [&text](std::uint64_t whole) noexcept {
            core::detail::text_resize_(text, whole < kAuxvCapacity ? whole : kAuxvCapacity);
            return true;
        },
        [&text](Errno) noexcept { return detail::read_file_floor_("/proc/self/auxv", text).is_ok(); });
}

// The record of the vector of the process.  Complexity: linear in the bytes
// of the vector.
[[nodiscard]] AuxiliaryRecord read_auxiliary_record() noexcept {
    AuxiliaryRecord record{};
    core::FixedText<kAuxvCapacity> auxiliary{};
    if (!read_vector(auxiliary)) return record;
    char const* const bytes = core::detail::text_first_(auxiliary.view());
    constexpr std::size_t kEntryBytes = 2 * sizeof(std::uint64_t);
    for (std::size_t offset = 0; offset + kEntryBytes <= auxiliary.size(); offset += kEntryBytes) {
        std::uint64_t type = 0;
        std::uint64_t value = 0;
        __builtin_memcpy(&type, bytes + offset, sizeof type);
        __builtin_memcpy(&value, bytes + offset + sizeof type, sizeof value);
        if (type == AT_NULL) break;
        if (type == AT_PAGESZ) record.page_size = value;
        if (type == AT_MINSIGSTKSZ) record.minimum_signal_stack = value;
        if (type == AT_HWCAP2) record.hardware_caps2 = value;
        if (type == AT_CLKTCK) record.clock_ticks_per_second = value;
        if (type == AT_SYSINFO_EHDR) record.vdso_image = value;
    }
    return record;
}

// The read of the vector, at the start step auxiliary_vector of
// foundation/StartOrder.h.  It comes after the start-up check of the kernel
// floor, so the raw calls run on a kernel that the check admitted.  It comes
// before the step of the vDSO, which reads the entry vdso_image, before the
// step of the spin hint, which reads the entry hardware_caps2, and before each
// constructor with no priority.
[[gnu::constructor(::foundation::start_priority_of(::foundation::StartStep::auxiliary_vector))]] void
read_auxiliary_at_start() noexcept {
    auxiliary_at_load = read_auxiliary_record();
}

}  // namespace

core::Option<std::uint64_t> read_auxiliary(AuxiliaryEntry entry) noexcept {
    std::uint64_t value = 0;
    switch (entry) {
        case AuxiliaryEntry::page_size:
            value = auxiliary_at_load.page_size;
            break;
        case AuxiliaryEntry::minimum_signal_stack:
            value = auxiliary_at_load.minimum_signal_stack;
            break;
        case AuxiliaryEntry::hardware_caps2:
            value = auxiliary_at_load.hardware_caps2;
            break;
        case AuxiliaryEntry::clock_ticks_per_second:
            value = auxiliary_at_load.clock_ticks_per_second;
            break;
        case AuxiliaryEntry::vdso_image:
            value = auxiliary_at_load.vdso_image;
            break;
        default:
            break;
    }
    if (value == 0) return core::Option<std::uint64_t>{core::none};
    return core::Option<std::uint64_t>::some(value);
}

}  // namespace foundation::os
