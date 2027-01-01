// The signal door of fixy (fixy/os/Signal.h).  It issues each signal call
// through the signal door of foundation/os/SignalDoor.h, with the key that the
// one definition of FatalSignalDoor below makes, and it includes no system
// header.  Each disposition, mask and alternate stack is state of the kernel,
// and the door reads and writes it through the raw calls of
// src/foundation/os/Syscall.cpp, or through the routes of a build with
// ThreadSanitizer (foundation/os/SignalWords.h).

#include <fixy/os/Signal.h>

#include <fixy/os/Process.h>
#include <fixy/os/ThreadMark.h>
#include <foundation/NoObject.h>
#include <foundation/Platform.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Report.h>
#include <foundation/os/Abort.h>
#include <foundation/os/Auxiliary.h>
#include <foundation/os/SignalDoor.h>

#include <cstddef>
#include <cstdint>

// The signal numbers of the child door and of the abort door are the numbers
// of the signal door, which its test checks against <signal.h>.
static_assert(::foundation::os::kAbortSignal == static_cast<std::uint8_t>(::foundation::os::SignalNumber::abort),
              "foundation::os::kAbortSignal is not the signal abort of foundation/os/SignalWords.h");
static_assert(::fixy::process::kLimitSignal == static_cast<std::uint8_t>(::foundation::os::SignalNumber::kill),
              "fixy::process::kLimitSignal is not the signal kill of foundation/os/SignalWords.h");
static_assert(::fixy::process::detail::kTrapSignal
                  == static_cast<std::uint8_t>(::foundation::os::SignalNumber::breakpoint_trap),
              "fixy::process::detail::kTrapSignal is not the signal breakpoint_trap of foundation/os/SignalWords.h");
static_assert(::fixy::process::detail::kStopSignal == static_cast<std::uint8_t>(::foundation::os::SignalNumber::stop),
              "fixy::process::detail::kStopSignal is not the signal stop of foundation/os/SignalWords.h");
static_assert(::fixy::process::detail::kTerminalStopSignal
                  == static_cast<std::uint8_t>(::foundation::os::SignalNumber::terminal_stop),
              "fixy::process::detail::kTerminalStopSignal is not the signal terminal_stop of "
              "foundation/os/SignalWords.h");
static_assert(::fixy::process::detail::kTerminalInputSignal
                  == static_cast<std::uint8_t>(::foundation::os::SignalNumber::terminal_input),
              "fixy::process::detail::kTerminalInputSignal is not the signal terminal_input of "
              "foundation/os/SignalWords.h");
static_assert(::fixy::process::detail::kTerminalOutputSignal
                  == static_cast<std::uint8_t>(::foundation::os::SignalNumber::terminal_output),
              "fixy::process::detail::kTerminalOutputSignal is not the signal terminal_output of "
              "foundation/os/SignalWords.h");

// The one definition of the door of the signal door of fixy to the key of the
// signal door (FatalSignalDoor of foundation/os/SignalWords.h).  The home row
// of utils/rule-table.txt names this file as its one home, so only the
// functions of this file make the key.  No object of the class exists.
class foundation::os::FatalSignalDoor final : ::foundation::NoObject<FatalSignalDoor> {
public:
    [[nodiscard]] static constexpr SignalKey make_() noexcept { return SignalKey{}; }
};

namespace fixy::signal::detail {

namespace os = ::foundation::os;

// The signals that end a process with no exit hook.
inline constexpr std::size_t kFatalSignalCount = 5;
inline constexpr os::SignalNumber kFatalSignals[kFatalSignalCount] = {
    os::SignalNumber::abort, os::SignalNumber::segmentation_fault, os::SignalNumber::bus_error,
    os::SignalNumber::illegal_instruction, os::SignalNumber::floating_point};

// The action of each fatal signal before the door installed its handler, the
// report of the caller, and the mark of the install.  One for each process,
// whatever shared library installs the handlers.
CRUCIBLE_PROCESS_WIDE inline constinit os::KernelSignalAction g_previous_actions[kFatalSignalCount]{};
CRUCIBLE_PROCESS_WIDE inline constinit ::foundation::core::Atomic<FatalReport> g_fatal_report{nullptr};
CRUCIBLE_PROCESS_WIDE inline constinit ::foundation::core::Atomic<std::uint32_t> g_is_installed{0};

// The size of an alternate stack, or zero before the first read of the
// auxiliary vector.  Two threads can read the vector at one time, and each
// stores the same value.
CRUCIBLE_PROCESS_WIDE inline constinit ::foundation::core::Atomic<std::size_t> g_alternate_stack_bytes{0};

namespace {

// The key of each call of this file.
[[nodiscard]] os::SignalKey door_key() noexcept { return os::FatalSignalDoor::make_(); }

// The floor of an alternate stack, and the floor of the smallest stack of a
// signal, which is MINSIGSTKSZ of the C library on x86_64.
constexpr std::size_t kStackFloorBytes = std::size_t{64} * 1024;
constexpr std::uint64_t kMinimumFloorBytes = 2048;

// The largest value of AT_MINSIGSTKSZ that the door takes as it is.  A
// larger value is no stack of a signal on a host of 2026, and it would make
// the product overflow.
constexpr std::uint64_t kMinimumCeilingBytes = std::uint64_t{1} << 30;

// The signals that the kernel forces on a thread for a fault of its own (the held
// signals of fixy/os/Signal.h).
constexpr os::SignalMask kFaultSignals = os::SignalMask::of(os::SignalNumber::illegal_instruction)
                                             .with(os::SignalNumber::breakpoint_trap)
                                             .with(os::SignalNumber::bus_error)
                                             .with(os::SignalNumber::floating_point)
                                             .with(os::SignalNumber::segmentation_fault)
                                             .with(os::SignalNumber::bad_system_call);

// The bits of the signals 32 and 33, which the C library keeps for itself.
constexpr std::uint64_t kLibrarySignals = std::uint64_t{0b11} << 31U;

constexpr os::SignalMask kHeldSignals{
    os::KernelSignalSet{~(static_cast<std::uint64_t>(kFaultSignals.set()) | kLibrarySignals)}};

// The bytes of an alternate stack (the alternate stack of fixy/os/Signal.h).
[[nodiscard]] std::size_t alternate_stack_bytes() noexcept {
    std::size_t const known = g_alternate_stack_bytes.load_acquire();
    if (known != 0) return known;
    std::uint64_t minimum =
        ::foundation::os::read_auxiliary(::foundation::os::AuxiliaryEntry::minimum_signal_stack).value_or(0);
    if (minimum < kMinimumFloorBytes) minimum = kMinimumFloorBytes;
    if (minimum > kMinimumCeilingBytes) minimum = kMinimumCeilingBytes;
    std::size_t bytes = minimum * 4;
    if (bytes < kStackFloorBytes) bytes = kStackFloorBytes;
    g_alternate_stack_bytes.store_release(bytes);
    return bytes;
}

// The handler of each fatal signal (the handlers of fixy/os/Signal.h).
void on_fatal_signal(os::SignalNumber number, os::SignalInfo const& info, os::SignalContext& /*context*/) noexcept {
    FatalReport const report = g_fatal_report.load_acquire();
    if (report != nullptr) report(static_cast<std::uint8_t>(number));
    for (std::size_t index = 0; index < kFatalSignalCount; ++index) {
        if (kFatalSignals[index] != number) continue;
        static_cast<void>(os::exchange_signal_action(door_key(), number, g_previous_actions[index]));
    }
    if (os::is_sent_by_process(info)) static_cast<void>(os::send_signal_to_calling_thread(door_key(), number));
}

}  // namespace

::foundation::core::Option<::foundation::os::KernelSignalStack>
set_alternate_stack_(::foundation::os::GuardedRegion const& memory) noexcept {
    os::KernelSignalStack const current =
        os::read_alternate_stack(door_key())
            .expect("the signal door: sigaltstack did not read the alternate stack of the thread");
    if ((current.flags & os::kSignalStackDisabled) == 0 && current.bytes >= alternate_stack_bytes()) {
        return ::foundation::core::none;
    }
    static_cast<void>(os::exchange_alternate_stack(door_key(), os::alternate_stack_of(memory))
                          .expect("the signal door: sigaltstack did not set the alternate stack of the thread"));
    return ::foundation::core::some(os::KernelSignalStack{
        .first = current.first, .flags = current.flags & os::kSignalStackDisabled, .bytes = current.bytes});
}

void restore_alternate_stack_(::foundation::os::KernelSignalStack const& previous) noexcept {
    static_cast<void>(os::exchange_alternate_stack(door_key(), previous)
                          .expect("the signal door: sigaltstack did not put back the alternate stack of the thread"));
}

::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
install_fatal_handlers_(FatalReport report) noexcept {
    // The map comes before the mark of the install, so a refused map leaves no mark.
    CRUCIBLE_TRY(memory, ::fixy::signal::map_signal_stack());
    if (g_is_installed.exchange_acq_rel(1) != 0) return ::foundation::core::err(::foundation::os::Errno::ebusy);
    g_fatal_report.store_release(report);
    if (set_alternate_stack_(memory).is_some()) static_cast<os::GuardedRegion&&>(memory).keep_until_exit();
    os::KernelSignalAction const action =
        os::signal_action_of(&on_fatal_signal, os::word_of(os::SignalFlag::on_stack), os::SignalMask::empty());
    for (std::size_t index = 0; index < kFatalSignalCount; ++index) {
        // The handler can run from the moment of the exchange, and it puts the previous action
        // back.  So the door keeps that action before the exchange.
        os::read_signal_action(door_key(), kFatalSignals[index])
            .match(
                [index, &action](os::KernelSignalAction previous) noexcept {
                    // A signal that the process ignores keeps that action.
                    if (os::is_ignored_action(previous)) return;
                    g_previous_actions[index] = previous;
                    static_cast<void>(os::exchange_signal_action(door_key(), kFatalSignals[index], action));
                },
                [](os::Errno) noexcept {});
    }
    return ::foundation::core::Unit{};
}

void stop_self_() noexcept { static_cast<void>(os::send_signal_to_calling_thread(door_key(), os::SignalNumber::stop)); }

void end_process_(std::int32_t process) noexcept {
    static_cast<void>(os::send_signal_to_process(door_key(), process, os::SignalNumber::kill));
}

void reset_to_default_(FatalSignal fatal_signal) noexcept {
    static_cast<void>(os::exchange_signal_action(door_key(), signal_of(fatal_signal), os::default_signal_action())
                          .expect("the signal door: sigaction did not put back the default action of a fatal signal"));
}

::foundation::core::Option<os::SignalMask> hold_signals_() noexcept {
    ::fixy::thread::count_thread_change();
    return os::change_signal_mask(door_key(), os::SignalMaskChange::block, kHeldSignals).ok();
}

void put_signals_back_(os::SignalMask before) noexcept {
    ::fixy::thread::count_thread_change();
    static_cast<void>(os::change_signal_mask(door_key(), os::SignalMaskChange::replace, before)
                          .expect("the signal door: rt_sigprocmask did not put back the signal mask of the thread"));
}

}  // namespace fixy::signal::detail

::foundation::core::Result<::foundation::os::GuardedRegion, ::foundation::os::Errno>
fixy::signal::map_signal_stack() noexcept {
    return ::foundation::os::map_guarded_region(::foundation::core::ByteCount{detail::alternate_stack_bytes()});
}

void fixy::signal::open_fault_signals() noexcept {
    ::fixy::thread::count_thread_change();
    static_cast<void>(::foundation::os::change_signal_mask(
        detail::door_key(), ::foundation::os::SignalMaskChange::unblock, detail::kFaultSignals));
}
