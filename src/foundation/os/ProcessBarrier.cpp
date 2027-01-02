// The door file of the barrier of the process (foundation/os/ProcessBarrier.h): the
// registration, one time for the process, the count of the threads before it, and the barrier,
// through the raw primitive of foundation/os/Syscall.h.  The words come from
// foundation/os/MembarrierWords.h, foundation/os/SchedWords.h and foundation/os/MapWords.h, so
// this file includes no header of the kernel and no header of the C library.

#include <foundation/os/ProcessBarrier.h>

#include <foundation/NoObject.h>
#include <foundation/Platform.h>
#include <foundation/core/Array.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Fatal.h>
#include <foundation/os/MapWords.h>
#include <foundation/os/MembarrierWords.h>
#include <foundation/os/SchedWords.h>
#include <foundation/os/Syscall.h>

#include <cstdint>

namespace foundation::os {

namespace detail {

// The source of the keys of the three calls of this file (SyscallKey of
// foundation/os/Syscall.h).  A recall in the allocator runs with no context, so no mint takes
// a key from one.  The class is defined only in this file, so only this file makes the keys.
// No object of the class exists.
class ProcessBarrierKey final : ::foundation::NoObject<ProcessBarrierKey> {
public:
    [[nodiscard]] static constexpr SyscallKey<Syscall::membarrier> make_() noexcept {
        return SyscallKey<Syscall::membarrier>{};
    }
    [[nodiscard]] static constexpr SyscallKey<Syscall::unshare> unshare_() noexcept {
        return SyscallKey<Syscall::unshare>{};
    }
    [[nodiscard]] static constexpr SyscallKey<Syscall::statx> statx_() noexcept { return SyscallKey<Syscall::statx>{}; }
};

// The maker of the proof, which the registration calls after the kernel took it.  No object of
// the class exists.
class ProcessBarrierDoor final : ::foundation::NoObject<ProcessBarrierDoor> {
public:
    [[nodiscard]] static constexpr ProcessBarrier make_() noexcept { return ProcessBarrier{}; }
};

}  // namespace detail

// The registration of the process, one state for the process whatever shared library asks for
// it (CRUCIBLE_PROCESS_WIDE of foundation/Platform.h): zero before the first registration that
// the kernel took, and one after it.  A refused registration leaves zero, so a later call asks
// the kernel again.
CRUCIBLE_PROCESS_WIDE inline constinit core::Atomic<std::uint32_t> process_barrier_registered_{0};

namespace {

// Issues the call with the command word, and gives the word or the Errno of the kernel.  The
// word of the query has one bit for each command that the kernel has, and it is zero for the
// two other commands of this file.  The kernel takes no flag for any of the three.
[[nodiscard]] core::Result<std::uint64_t, Errno> issue_membarrier(std::uint32_t command) noexcept {
    constexpr std::uint32_t kNoFlags = 0;
    return result_of(raw_syscall(detail::ProcessBarrierKey::make_(), Word{command}, Word{kNoFlags}));
}

// True when the kernel tells that the process has one thread (the process with one thread).
[[nodiscard]] bool has_one_thread() noexcept {
    using Told = core::Option<bool>;
    Told const told =
        unit_of(raw_syscall(detail::ProcessBarrierKey::unshare_(), kUnshareThread))
            .match([](core::Unit) noexcept { return Told::some(true); },
                   [](Errno error) noexcept { return error == Errno::einval ? Told::some(false) : Told{}; });
    for (bool const has_one : told)
        return has_one;
    // A filter refused the question.  The links of the folder of the threads answer it.
    constexpr std::uint32_t kLinksOfOneThread = 3;
    // The path is absolute, so the kernel reads no folder in the first word.
    constexpr std::int32_t kNoFolder = -1;
    constexpr std::uint32_t kNoFlags = 0;
    core::FixedArray<std::uint32_t, kFileRecordWords> record{};
    void const* const first = first_of_(core::detail::BaseLayerRead{}, record.view());
    bool const is_read = unit_of(raw_syscall(detail::ProcessBarrierKey::statx_(), kNoFolder, "/proc/self/task",
                                             kNoFlags, kFileRecordHasLinks, first))
                             .is_ok();
    return is_read && (record.at(core::StaticIndex<0>{}) & kFileRecordHasLinks) != 0
        && record.at(core::StaticIndex<kFileRecordLinksWord>{}) == kLinksOfOneThread;
}

}  // namespace

core::Result<ProcessBarrier, Errno> register_process_barrier() noexcept {
    if (process_barrier_registered_.load_acquire() == 0) {
        CRUCIBLE_TRY(registered, issue_membarrier(kMembarrierRegisterPrivateExpedited));
        static_cast<void>(registered);
        process_barrier_registered_.store_release(1);
    }
    return detail::ProcessBarrierDoor::make_();
}

bool has_process_barrier() noexcept { return process_barrier_registered_.load_acquire() != 0; }

core::Option<ProcessBarrier> find_process_barrier() noexcept {
    if (!has_process_barrier()) return core::none;
    return core::some(detail::ProcessBarrierDoor::make_());
}

bool can_register_process_barrier() noexcept {
    if (has_process_barrier()) return true;
    constexpr std::uint64_t kBothCommands = kMembarrierPrivateExpedited | kMembarrierRegisterPrivateExpedited;
    return issue_membarrier(kMembarrierQuery)
        .match([](std::uint64_t commands) noexcept { return (commands & kBothCommands) == kBothCommands; },
               [](Errno) noexcept { return false; });
}

void register_process_barrier_of_one_thread() noexcept {
    if (has_process_barrier() || !has_one_thread()) return;
    static_cast<void>(register_process_barrier().is_ok());
}

core::Result<core::Unit, Errno> ProcessBarrier::try_run() const noexcept {
    return issue_membarrier(kMembarrierPrivateExpedited).map([](std::uint64_t) noexcept { return core::Unit{}; });
}

void ProcessBarrier::run() const noexcept {
    try_run().match([](core::Unit) noexcept {},
                    [](Errno) noexcept {
                        core::fatal("foundation: the kernel refused the expedited barrier of a process that registered "
                                    "for it (membarrier)");
                    });
}

}  // namespace foundation::os
