// The trap door of fixy/os/CounterTrap.h: the state of the read of the counter
// of the core, through the raw system call primitive of foundation/os/Syscall.h.
// The words of prctl come from foundation/os/PrctlWords.h, so this file includes
// no header of the kernel and no header of the C library.

#include <fixy/os/CounterTrap.h>

#include <foundation/os/PrctlWords.h>
#include <foundation/os/Syscall.h>

#include <cstdint>

namespace fixy::counter::detail {

namespace {

namespace core = ::foundation::core;
namespace os = ::foundation::os;

}  // namespace

core::Result<CounterRead, os::Errno> exchange_counter_read(PrctlKey key, CounterRead next) noexcept {
    // The kernel writes the present state as an int.
    std::int32_t before = os::kCounterGivesCount;
    CRUCIBLE_TRY(read, os::unit_of(os::raw_syscall(::fixy::granted_call(key), os::kPrctlGetCounterRead,
                                                   static_cast<void const*>(&before))));
    static_cast<void>(read);
    CRUCIBLE_TRY(set, os::unit_of(os::raw_syscall(::fixy::granted_call(key), os::kPrctlSetCounterRead,
                                                  static_cast<std::uint8_t>(next))));
    static_cast<void>(set);
    return before == os::kCounterSendsSignal ? CounterRead::sends_a_signal : CounterRead::gives_the_count;
}

}  // namespace fixy::counter::detail
