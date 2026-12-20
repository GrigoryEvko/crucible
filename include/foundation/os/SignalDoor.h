#pragma once

// The signal door of the base: the action of a signal, the mask and the
// alternate stack of the calling thread, and the send of a signal.  Each call
// takes the SignalKey of foundation/os/SignalWords.h, and gives the error of
// the kernel as an Errno.
//
//   exchange_signal_action(key, number, next)
//                          puts NEXT on the signal, and gives the action
//                          before it.  An action with a handler gets the
//                          restorer of the base on x86_64, unless it names
//                          its own.  The previous action comes back with its
//                          own restorer, so a later exchange puts it back as
//                          it was
//   read_signal_action(key, number)
//                          the action of the signal
//   read_kernel_signal_action(key, number)
//                          the action that the kernel holds, through the raw
//                          call in each build.  In a build with
//                          ThreadSanitizer it holds the handler of the
//                          sanitizer in place of the handler that a door put
//   change_signal_mask(key, change, mask)
//                          blocks, unblocks or replaces the signals of MASK
//                          in the calling thread, and gives the mask before
//   exchange_alternate_stack(key, next)
//                          puts NEXT as the alternate stack of the calling
//                          thread, and gives the stack before it
//   read_alternate_stack(key)
//                          the alternate stack of the calling thread.  In a
//                          handler that runs on it, the flags hold
//                          SS_ONSTACK (is_on_alternate_stack)
//   alternate_stack_of(region)
//                          the stack of the usable bytes of a guarded region
//   send_signal_to_calling_thread(key, number)
//                          sends the signal to the calling thread, as raise
//                          does.  An unblocked signal arrives before the call
//                          returns
//   send_signal_to_process(key, process, number)
//                          sends the signal to one process.  An id at or
//                          below zero, which names a group or each process,
//                          gives einval with no call
//
// The calls are the floor functions of foundation/os/SignalWords.h, which
// issue the raw calls in src/foundation/os/Syscall.cpp.  Each one is safe in
// a signal handler: it allocates nothing, takes no lock and leaves errno.
//
// This header is in the layer F0_doors of utils/rule-table.txt.

#include <foundation/core/Choice.h>
#include <foundation/os/Errno.h>
#include <foundation/os/GuardedRegion.h>
#include <foundation/os/SignalWords.h>

#include <cstdint>

namespace foundation::os {

[[nodiscard]] inline core::Result<KernelSignalAction, Errno>
exchange_signal_action(SignalKey key, SignalNumber number, KernelSignalAction const& next) noexcept {
    KernelSignalAction previous{};
    long const word = detail::exchange_signal_action_(key, number, next, previous);
    return result_of(word).map([&previous](std::uint64_t) noexcept { return previous; });
}

[[nodiscard]] inline core::Result<KernelSignalAction, Errno> read_signal_action(SignalKey key,
                                                                                SignalNumber number) noexcept {
    KernelSignalAction current{};
    long const word = detail::read_signal_action_(key, number, current);
    return result_of(word).map([&current](std::uint64_t) noexcept { return current; });
}

[[nodiscard]] inline core::Result<KernelSignalAction, Errno> read_kernel_signal_action(SignalKey key,
                                                                                       SignalNumber number) noexcept {
    KernelSignalAction current{};
    long const word = detail::read_kernel_signal_action_(key, number, current);
    return result_of(word).map([&current](std::uint64_t) noexcept { return current; });
}

[[nodiscard]] inline core::Result<SignalMask, Errno> change_signal_mask(SignalKey key, SignalMaskChange change,
                                                                        SignalMask mask) noexcept {
    KernelSignalSet previous{};
    long const word = detail::change_signal_mask_(key, change, mask, previous);
    return result_of(word).map([&previous](std::uint64_t) noexcept { return SignalMask{previous}; });
}

[[nodiscard]] inline core::Result<KernelSignalStack, Errno>
exchange_alternate_stack(SignalKey key, KernelSignalStack const& next) noexcept {
    KernelSignalStack previous{};
    long const word = detail::exchange_alternate_stack_(key, next, previous);
    return result_of(word).map([&previous](std::uint64_t) noexcept { return previous; });
}

// The alternate stack of the usable bytes of REGION, for exchange_alternate_stack.
// The guard of the region lies below the stack, so an overflow of a handler
// faults on the guard.
[[nodiscard]] inline KernelSignalStack alternate_stack_of(GuardedRegion& region) noexcept {
    return KernelSignalStack{
        .first = __builtin_bit_cast(std::uint64_t, region.data_mut()), .flags = 0, .bytes = region.usable_bytes()};
}

// Whether the calling thread runs on its alternate stack, as the kernel gives
// SS_ONSTACK in the read of the stack.
[[nodiscard]] constexpr bool is_on_alternate_stack(KernelSignalStack const& stack) noexcept {
    return (stack.flags & kSignalStackInUse) != 0;
}

[[nodiscard]] inline core::Result<KernelSignalStack, Errno> read_alternate_stack(SignalKey key) noexcept {
    KernelSignalStack current{};
    long const word = detail::read_alternate_stack_(key, current);
    return result_of(word).map([&current](std::uint64_t) noexcept { return current; });
}

[[nodiscard]] inline core::Result<core::Unit, Errno> send_signal_to_calling_thread(SignalKey key,
                                                                                   SignalNumber number) noexcept {
    return unit_of(detail::send_signal_to_calling_thread_(key, number));
}

[[nodiscard]] inline core::Result<core::Unit, Errno> send_signal_to_process(SignalKey key, std::int32_t process,
                                                                            SignalNumber number) noexcept {
    return unit_of(detail::send_signal_to_process_(key, process, number));
}

}  // namespace foundation::os
