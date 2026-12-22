#pragma once

// The trap on a read of the counter of the core: while it lives, each read of
// the timestamp counter by the calling thread sends SIGSEGV to that thread.
//
//   mint_counter_trap(ctx)
//                    sets the trap, or gives the error of the kernel
//
// Caller
//   A test that must see each read of the counter, such as the model checker of
//   test/model/.  A read of the counter is one instruction and calls no
//   function, so no wrap of the linker finds it.  The mint takes a context that
//   owns Test, so no product code sets a trap.
//
// Trap
//   The kernel refuses the instructions rdtsc and rdtscp (PR_SET_TSC with
//   PR_TSC_SIGSEGV), and the thread gets SIGSEGV at the instruction.  The door
//   sets no handler, so the caller brings one (foundation/os/SignalDoor.h).  A
//   thread with no handler ends its process at the first read.  The read of a
//   clock through the vDSO uses the same instructions, so it sends the signal
//   too.
//
// Owner
//   The end of the object puts back the state that the mint found, so a trap
//   inside the life of a second one leaves the outer one in place.  It ends on
//   the thread of its mint.  The object moves and does not copy.
//
// Kernel floor
//   The manual names the option for x86 only.  A kernel with no such trap gives
//   einval.
//
// The two calls are prctl, with the grant key of the call
// (fixy/os/GrantKey.h).  Their body is in src/fixy/os/CounterTrap.cpp.

#include <fixy/os/GrantKey.h>
#include <foundation/NoObject.h>
#include <foundation/Transfer.h>
#include <foundation/core/Choice.h>
#include <foundation/effects/Ctx.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/Errno.h>

#include <cstdint>

namespace fixy::counter {

using PrctlKey = ::fixy::GrantKey<::fixy::atom::syscall::SyscallId::prctl>;

namespace detail {

// What a read of the counter does.  Each value is the word of the kernel
// (foundation/os/PrctlWords.h).
enum class CounterRead : std::uint8_t {
    gives_the_count = 1,
    sends_a_signal = 2,
};

// Puts next in place, and gives the state before it.
[[nodiscard]] ::foundation::core::Result<CounterRead, ::foundation::os::Errno>
exchange_counter_read(PrctlKey key, CounterRead next) noexcept;

}  // namespace detail

// A context that can set the trap: it owns Test, and its row admits prctl.
template <class Ctx>
concept CtxTrapsCounter = ::foundation::effects::IsCtx<Ctx>
                       && ::foundation::effects::CtxOwnsCapability<Ctx, ::foundation::effects::Effect::Test>
                       && ::fixy::ContextAdmitsCall<::fixy::atom::syscall::SyscallId::prctl, Ctx>;

class CounterTrapDoor;

// The life of a trap (the owner).
class [[nodiscard]][[= ::foundation::transfer::thread_bound{}]] CounterTrap final {
public:
    CounterTrap(CounterTrap&& other) noexcept : key_{other.key_}, before_{other.before_}, is_set_{other.is_set_} {
        other.is_set_ = false;
    }
    CounterTrap(CounterTrap const&) = delete("a second owner would end the trap of the first one");
    CounterTrap& operator=(CounterTrap const&) = delete("a second owner would end the trap of the first one");
    CounterTrap& operator=(CounterTrap&&) = delete("a trap lives from its mint to its end");

    // Puts the state before the mint back.  The kernel refuses no state that it
    // gave, so the end reads no error.
    ~CounterTrap() {
        if (is_set_) static_cast<void>(detail::exchange_counter_read(key_, before_));
    }

private:
    CounterTrap(PrctlKey key, detail::CounterRead before) noexcept : key_{key}, before_{before} {}

    friend class CounterTrapDoor;

    PrctlKey key_;
    detail::CounterRead before_ = detail::CounterRead::gives_the_count;
    bool is_set_ = true;
};

template <class Ctx>
    requires CtxTrapsCounter<Ctx>
[[nodiscard]] ::foundation::core::Result<CounterTrap, ::foundation::os::Errno>
mint_counter_trap(Ctx const& ctx) noexcept;

// The one maker of a CounterTrap.  Its member is private, and its one friend is
// mint_counter_trap, which calls it only after the kernel set the trap.  No
// object of the class exists.
class CounterTrapDoor final : ::foundation::NoObject<CounterTrapDoor> {
    [[nodiscard]] static CounterTrap make_(PrctlKey key, detail::CounterRead before) noexcept {
        return CounterTrap{key, before};
    }

    template <class Ctx>
        requires CtxTrapsCounter<Ctx>
    friend auto ::fixy::counter::mint_counter_trap(Ctx const& ctx) noexcept
        -> ::foundation::core::Result<CounterTrap, ::foundation::os::Errno>;
};

// Sets the trap for the calling thread, or gives the error of the kernel.
// Complexity: two system calls.
template <class Ctx>
    requires CtxTrapsCounter<Ctx>
[[nodiscard]] ::foundation::core::Result<CounterTrap, ::foundation::os::Errno>
mint_counter_trap(Ctx const& ctx) noexcept {
    PrctlKey const key = ::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::prctl>(ctx);
    return detail::exchange_counter_read(key, detail::CounterRead::sends_a_signal)
        .map([key](detail::CounterRead before) noexcept { return CounterTrapDoor::make_(key, before); });
}

}  // namespace fixy::counter
