#pragma once

// The test door of a planted clock (plant_vdso_clock of foundation/os/Vdso.h).
//
//   plant_clock(ctx, function)
//                    makes each later read of a clock of the kernel through
//                    the clock door of fixy/os/MonotonicClock.h call FUNCTION,
//                    for a context that owns Test, and gives the function
//                    that the door called before.  No value plants no
//                    function, and each read then asks the kernel through the
//                    system call
//   read_planted_clock<Read>
//                    the function of a clock whose time is Read().  It gives
//                    each clock the same time and never fails, so a program
//                    that owns its time writes no C function
//
// A working clock never fails, and it gives no reading that a stamp cannot
// hold, so a test of the readers of fixy/os/Time.h plants a clock that does.
// The vDSO door is below the contexts, so it cannot tell a test from a
// production caller.  So the plant takes a key, and the one definition of
// VdsoClockPlantDoor below makes the key only for a context that owns Test.
// Only the testing door of foundation/effects/Effect.h makes such a context.
// A test gives the function back with a second plant before it ends.
//
// This header is in the layer X3_os of utils/rule-table.txt.  It issues no
// system call.

#include <foundation/NoObject.h>
#include <foundation/core/Choice.h>
#include <foundation/effects/Ctx.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/Vdso.h>

#include <cstdint>

namespace fixy::time {

// A context of a test: it owns Test.
template <class Ctx>
concept CtxPlantsClock = ::foundation::effects::IsCtx<Ctx>
                      && ::foundation::effects::CtxOwnsCapability<Ctx, ::foundation::effects::Effect::Test>;

template <class Ctx>
    requires CtxPlantsClock<Ctx>
[[nodiscard]] auto plant_clock(Ctx const& ctx,
                               ::foundation::core::Option<::foundation::os::VdsoClockFunction> function) noexcept
    -> ::foundation::core::Option<::foundation::os::VdsoClockFunction>;

}  // namespace fixy::time

// The one definition of the door of a test to a planted clock.  The home row
// of utils/rule-table.txt names this header as its one home.  Its member is
// private, and its one friend is the door of a test below.  No object of the
// class exists.
class foundation::os::VdsoClockPlantDoor final : ::foundation::NoObject<VdsoClockPlantDoor> {
    template <class Ctx>
        requires ::fixy::time::CtxPlantsClock<Ctx>
    friend auto
    fixy::time::plant_clock(Ctx const& ctx,
                            ::foundation::core::Option<::foundation::os::VdsoClockFunction> function) noexcept
        -> ::foundation::core::Option<::foundation::os::VdsoClockFunction>;

    [[nodiscard]] static constexpr VdsoClockPlantKey make_() noexcept { return VdsoClockPlantKey{}; }
};

namespace fixy::time {

template <class Ctx>
    requires CtxPlantsClock<Ctx>
[[nodiscard]] auto plant_clock(Ctx const& /*ctx*/,
                               ::foundation::core::Option<::foundation::os::VdsoClockFunction> function) noexcept
    -> ::foundation::core::Option<::foundation::os::VdsoClockFunction> {
    return ::foundation::os::plant_vdso_clock(::foundation::os::VdsoClockPlantDoor::make_(), function);
}

// A VdsoClockFunction, whose C form takes the address of the reading.
template <::foundation::os::KernelTimespec (*Read)() noexcept>
int read_planted_clock(std::int32_t /*clock*/, ::foundation::os::KernelTimespec* reading) noexcept {
    *reading = Read();
    return 0;
}

}  // namespace fixy::time
