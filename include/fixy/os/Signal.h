#pragma once

// The signal door of fixy: the handler of each fatal signal, the alternate
// signal stack of a thread, the held signals of a start, and the two signal
// calls of the child door (the child signals, below).
//
// Handlers
//   install_fatal_handlers puts one handler on SIGABRT, SIGSEGV, SIGBUS,
//   SIGILL and SIGFPE, and keeps the action that each handler replaces.  The
//   handler calls the report of the caller with the number of the signal.
//   Then it puts back the action that was there before, and it lets that
//   action run: a signal that a process sent (si_code at or below zero) is
//   raised again, and it arrives when the handler returns, because the
//   handler blocks it while it runs.  A fault is not raised again: the
//   faulting instruction runs again after the return and faults into the
//   action that the handler put back.  A signal that the process ignored
//   keeps that action.
//
//   A door changes a signal disposition only in a call that takes an Init
//   context, or in its own handler to put back the disposition that such a
//   call replaced (rule R20 of misc/01_10_2026_quarantine.md).  So the gate
//   of install_fatal_handlers asks for a context that owns Effect::Init, and
//   the door installs the handlers one time for each process.  A second call
//   gives Errno::ebusy and changes nothing.  The child reset is the one
//   other case.
//
// Child reset
//   reset_to_default(test, child, signal) puts back the default action of
//   one fatal signal in a child of the child door of fixy/os/Process.h, so a
//   death test sees the end by that signal.  Without it, the handler of
//   AddressSanitizer turns a fault into the exit code 1, and the handler of
//   install_fatal_handlers writes a report first.  The call takes a context
//   that owns the Test capability, and the ForkedChild proof that only the
//   child door gives its body.  So only a test calls it, and only in a child.
//   The child ends after its body, and no disposition of the parent changes.
//
// Alternate stack
//   The kernel delivers a signal with SA_ONSTACK on the alternate stack of
//   the thread, when the thread has one.  So the handler of a fault that
//   overflows the stack of a thread runs, and writes its report.
//   install_fatal_handlers sets an alternate stack on the calling thread,
//   and that stack stays until the process ends.  When the kernel refuses its
//   map, the call gives the error, it installs no handler, and a later call can
//   install them.  The thread door of fixy/os/ThreadTasks.h maps the memory of an
//   alternate stack before it starts a thread, and the thread holds a
//   ThreadSignalStack over that memory for the time of its task.  So a refused map
//   is an error of the start, and no thread ends the process for it.  A thread that
//   the base does not start gets no alternate stack, and a stack overflow on that
//   thread ends the process with no report.
//
//   An alternate stack has at least 64 KiB and at least four times the
//   smallest stack of a signal that the kernel gives in the auxiliary vector
//   (AT_MINSIGSTKSZ), with a floor of 2048 bytes for that value.  This is the
//   value of SIGSTKSZ of the C library, with the floor of 64 KiB.  The door
//   reads the vector one time for each process.  The memory comes from the
//   guarded memory door of foundation/os/GuardedRegion.h, with a guard of no
//   access below the stack.  A thread that has an alternate stack of at
//   least that size keeps it, such as one of a sanitizer, and the mapped memory
//   then ends unused.
//
// Held signals
//   A new thread inherits the signal mask of its starter.  A HeldSignals
//   blocks the signals of the calling thread for the life of the object, so a
//   thread that starts in that time runs no handler of the program.  The end
//   of the object puts the mask of before back.
//   The object leaves the signals of a fault open, because the kernel ends a
//   process with no report for a blocked fault.  The starter can have a fault
//   blocked itself, so the new thread calls open_fault_signals.  The object
//   also leaves 32 and 33 open.  The C library sends these two to each thread
//   of the process, and setuid waits until each thread ran the handler.
//   SIGABRT is no signal of a fault, so both functions leave it blocked.  An
//   abort opens it itself (foundation/os/Abort.h).  A program can block it in
//   each thread and read it from a signalfd, and one thread with SIGABRT open
//   would then end the process.
//
// This header is in the layer X3_os of utils/rule-table.txt.  The door file
// is src/fixy/os/Signal.cpp.  It issues each call through the signal door of
// foundation/os/SignalDoor.h with the key of FatalSignalDoor, which only that
// file defines, and it includes no system header.

#include <fixy/os/Process.h>
#include <foundation/core/Choice.h>
#include <foundation/effects/Ctx.h>
#include <foundation/os/Errno.h>
#include <foundation/os/GuardedRegion.h>
#include <foundation/os/SignalWords.h>

#include <cstddef>
#include <cstdint>

namespace fixy::signal {

// The report that the handler of a fatal signal calls first, with the
// number of the signal.  It runs in the handler, so it calls only functions
// that are safe in a signal handler.
using FatalReport = void (*)(int signal_number) noexcept;

// A fatal signal: its default action ends the process.  The values are the
// numbers of the signal door of foundation/os/SignalWords.h, which the test of
// that door checks against <signal.h>.  The handlers take each signal other
// than breakpoint_trap, which a trap instruction of aarch64 raises, such as
// the trap of a check of a Release build.
enum class FatalSignal : std::uint8_t {
    illegal_instruction = static_cast<std::uint8_t>(::foundation::os::SignalNumber::illegal_instruction),
    breakpoint_trap = static_cast<std::uint8_t>(::foundation::os::SignalNumber::breakpoint_trap),
    abort = static_cast<std::uint8_t>(::foundation::os::SignalNumber::abort),
    bus_error = static_cast<std::uint8_t>(::foundation::os::SignalNumber::bus_error),
    floating_point = static_cast<std::uint8_t>(::foundation::os::SignalNumber::floating_point),
    segmentation_fault = static_cast<std::uint8_t>(::foundation::os::SignalNumber::segmentation_fault),
};

// The signal of the door of FATAL_SIGNAL.
[[nodiscard]] constexpr ::foundation::os::SignalNumber signal_of(FatalSignal fatal_signal) noexcept {
    return static_cast<::foundation::os::SignalNumber>(fatal_signal);
}

// The number of the signal, as a ChildReport of fixy/os/Process.h reads it.
[[nodiscard]] constexpr std::uint8_t number_of(FatalSignal fatal_signal) noexcept {
    return static_cast<std::uint8_t>(fatal_signal);
}

namespace detail {

[[nodiscard]] ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
install_fatal_handlers_(FatalReport report) noexcept;

// Sets the memory as the alternate stack of the calling thread, and gives the
// stack that it replaces: its first byte, its size, and the flag SS_DISABLE when
// the thread had none.  The Option is empty when the thread keeps the alternate
// stack that it has.
[[nodiscard]] ::foundation::core::Option<::foundation::os::KernelSignalStack>
set_alternate_stack_(::foundation::os::GuardedRegion const& memory) noexcept;

// Puts previous back as the alternate stack of the calling thread.
void restore_alternate_stack_(::foundation::os::KernelSignalStack const& previous) noexcept;

// Child signals.  The two signal calls of the child door of
// fixy/os/Process.h, which only a test reaches.  stop_self_ raises SIGSTOP in
// the calling process, so a child that its parent traces stops before its
// body runs.  end_process_ sends SIGKILL to the process with that id, a child that
// ran to the limit of its wait.  A child that ended already ignores the
// signal, and the wait of the door collects its end.
void stop_self_() noexcept;
void end_process_(std::int32_t process) noexcept;

// Puts back the default action of fatal_signal in the calling process (the
// child reset).  A refused sigaction ends the process.
void reset_to_default_(FatalSignal fatal_signal) noexcept;

// Blocks the held signals of the calling thread, and gives the mask of before,
// or none when the kernel refused the change.
[[nodiscard]] ::foundation::core::Option<::foundation::os::SignalMask> hold_signals_() noexcept;

// Puts the mask of before back.  A refused change ends the process.
void put_signals_back_(::foundation::os::SignalMask before) noexcept;

}  // namespace detail

// Puts back the default action of fatal_signal in the child of the child
// door that runs the call (the child reset).  Only a test calls it, and only
// in the body of a child, which holds the proof.
template <class Ctx>
    requires ::fixy::process::CtxFitsChildProcess<Ctx>
void reset_to_default(Ctx const& /*test*/, ::fixy::process::ForkedChild const& /*child*/,
                      FatalSignal fatal_signal) noexcept {
    detail::reset_to_default_(fatal_signal);
}

// A context that can change a signal disposition: one that owns Effect::Init.
template <class Ctx>
concept CtxInstallsSignalHandlers = ::foundation::effects::CtxOwnsCapability<Ctx, ::foundation::effects::Effect::Init>;

// Installs the handler of each fatal signal with report (the handlers), and
// sets the alternate stack of the calling thread until the process ends.
template <class Ctx>
    requires CtxInstallsSignalHandlers<Ctx>
[[nodiscard]] ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
install_fatal_handlers(Ctx const& /*init*/, FatalReport report) noexcept {
    return detail::install_fatal_handlers_(report);
}

// Maps the memory of one alternate stack (the alternate stack), or gives the
// error of the kernel, such as enomem at the most mappings of the process.
// Complexity: two system calls.
[[nodiscard]] ::foundation::core::Result<::foundation::os::GuardedRegion, ::foundation::os::Errno>
map_signal_stack() noexcept;

// The alternate signal stack of the calling thread, for the life of the
// object (the alternate stack).  The memory comes from map_signal_stack, and
// its owner keeps it mapped until the object ended.  The destructor puts back the
// stack that the thread had before with sigaltstack.  A thread of the thread door
// starts with no alternate stack, because the kernel clears it for a thread of a
// clone with CLONE_VM, so the put back is sigaltstack with SS_DISABLE.  A signal
// after the end then runs on the stack of the thread, and no signal meets the
// memory after its unmap.  A thread whose sanitizer gave it an alternate stack
// gets that stack back, which stays mapped.  The object lives on the stack of its
// thread: it does not copy or move, and new refuses it.
class ThreadSignalStack final {
public:
    [[nodiscard]] static ThreadSignalStack
    install_on_calling_thread(::foundation::os::GuardedRegion const& memory) noexcept {
        return ThreadSignalStack{memory};
    }
    static void install_on_calling_thread(::foundation::os::GuardedRegion const&& memory) =
        delete("the memory of a temporary region ends before the alternate stack: name the region");

    ThreadSignalStack(ThreadSignalStack const&) =
        delete("the stack belongs to one thread, and one object puts it back");
    ThreadSignalStack(ThreadSignalStack&&) = delete("the stack belongs to one thread, and one object puts it back");
    ThreadSignalStack& operator=(ThreadSignalStack const&) = delete("the stack belongs to one thread");
    ThreadSignalStack& operator=(ThreadSignalStack&&) = delete("the stack belongs to one thread");
    static void* operator new(std::size_t) = delete("a ThreadSignalStack lives on the stack of its thread");
    static void* operator new[](std::size_t) = delete("a ThreadSignalStack lives on the stack of its thread");

    ~ThreadSignalStack() {
        for (::foundation::os::KernelSignalStack const& previous : previous_)
            detail::restore_alternate_stack_(previous);
    }

private:
    explicit ThreadSignalStack(::foundation::os::GuardedRegion const& memory) noexcept
        : previous_{detail::set_alternate_stack_(memory)} {}

    // The stack of before, or none when the thread kept it.
    ::foundation::core::Option<::foundation::os::KernelSignalStack> previous_{};
};

// The blocked signals of the calling thread, for the life of the object (the
// held signals).  The object lives on the stack of its thread: it does not
// copy or move, and new refuses it.
class HeldSignals final {
public:
    [[nodiscard]] static HeldSignals hold_on_calling_thread() noexcept { return HeldSignals{}; }

    HeldSignals(HeldSignals const&) = delete("the mask belongs to one thread, and one object puts it back");
    HeldSignals(HeldSignals&&) = delete("the mask belongs to one thread, and one object puts it back");
    HeldSignals& operator=(HeldSignals const&) = delete("the mask belongs to one thread");
    HeldSignals& operator=(HeldSignals&&) = delete("the mask belongs to one thread");
    static void* operator new(std::size_t) = delete("a HeldSignals lives on the stack of its thread");
    static void* operator new[](std::size_t) = delete("a HeldSignals lives on the stack of its thread");

    ~HeldSignals() {
        for (::foundation::os::SignalMask const before : before_)
            detail::put_signals_back_(before);
    }

    // False when the kernel refused the change, such as under a filter of
    // system calls.  The mask is then as it was.
    [[nodiscard]] bool are_held() const noexcept { return before_.is_some(); }

private:
    HeldSignals() noexcept : before_{detail::hold_signals_()} {}

    ::foundation::core::Option<::foundation::os::SignalMask> before_{};
};

// Opens the signals of a fault on the calling thread (the held signals).  A
// refused change leaves the mask as it was.
void open_fault_signals() noexcept;

}  // namespace fixy::signal
