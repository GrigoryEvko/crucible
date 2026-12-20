// The auxiliary vector door of the base (foundation/os/Auxiliary.h).  It is
// the one includer of <linux/auxvec.h>.  Its start-up hook reads the vector
// through the file floor of foundation/os/File.h, because no context exists
// before main.

#include <foundation/os/Auxiliary.h>

#include <foundation/StartOrder.h>
#include <foundation/core/Text.h>
#include <foundation/os/Errno.h>
#include <foundation/os/File.h>

#include <linux/auxvec.h>

#include <cstddef>
#include <cstdint>

namespace foundation::os {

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

// The record of the vector of the process.  Complexity: linear in the bytes
// of the vector.
[[nodiscard]] AuxiliaryRecord read_auxiliary_record() noexcept {
    AuxiliaryRecord record{};
    core::FixedText<kAuxvCapacity> auxiliary{};
    if (detail::read_file_floor_("/proc/self/auxv", auxiliary).is_err()) return record;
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
