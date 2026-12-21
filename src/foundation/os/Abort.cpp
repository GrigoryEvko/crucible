// The abort door of the base (foundation/os/Abort.h).  It issues each step
// of the abort through the signal door of foundation/os/SignalDoor.h, with
// the key that the one definition of AbortSignalDoor below makes, and it
// includes no system header and calls no function of the C library.

#include <foundation/os/Abort.h>

#include <foundation/NoObject.h>
#include <foundation/os/SignalDoor.h>

// The one definition of the door of the abort door to the key of the signal
// door (AbortSignalDoor of foundation/os/SignalWords.h).  The home row of
// utils/rule-table.txt names this file as its one home, so only abort_process
// makes the key.  No object of the class exists.
class foundation::os::AbortSignalDoor final : ::foundation::NoObject<AbortSignalDoor> {
public:
    [[nodiscard]] static constexpr SignalKey make_() noexcept { return SignalKey{}; }
};

namespace foundation::os {

namespace {

// The exit code of a process that the trap of the abort did not end, as abort
// of the C library gives it.
constexpr std::uint8_t kAbortExitCode = 127;

}  // namespace

void abort_process() noexcept {
    SignalKey const key = AbortSignalDoor::make_();
    SignalMask const abort_signal = SignalMask::of(SignalNumber::abort);
    // The handler of SIGABRT runs first, on the thread of the call.
    static_cast<void>(change_signal_mask(key, SignalMaskChange::unblock, abort_signal));
    static_cast<void>(send_signal_to_calling_thread(key, SignalNumber::abort));
    // The handler returned, or the process ignores SIGABRT.  The default
    // action ends the process with the signal and its core dump.
    static_cast<void>(exchange_signal_action(key, SignalNumber::abort, default_signal_action()));
    static_cast<void>(change_signal_mask(key, SignalMaskChange::unblock, abort_signal));
    static_cast<void>(send_signal_to_calling_thread(key, SignalNumber::abort));
    // The process still runs, so a handler of SIGABRT went in between the
    // reset and the send (the lock of the C library in foundation/os/Abort.h).
    detail::trap_then_exit_process_group_(key, kAbortExitCode);
}

}  // namespace foundation::os
