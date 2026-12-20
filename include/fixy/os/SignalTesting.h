#pragma once

// The test door of the signal door of foundation/os/SignalDoor.h.
//
//   mint_test_signal_key(ctx)
//                    the key of the signal door, for a context that owns
//                    Test
//
// The signal door is below the contexts, because the handler of a fatal
// signal and the abort door run with no context.  So it cannot tell a test
// from a production caller, and each call takes a SignalKey.  The one
// definition of SignalTestDoor below makes the key only for a context that
// owns Test, and only the testing door of foundation/effects/Effect.h makes
// such a context.  A test that changes an action, a mask or an alternate
// stack puts back what it found before it ends.
//
// This header is in the layer X3_os of utils/rule-table.txt.  It issues no
// system call.

#include <foundation/NoObject.h>
#include <foundation/effects/Ctx.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/SignalWords.h>

namespace fixy::signal {

// A context of a test: it owns Test.
template <class Ctx>
concept CtxTestsSignals = ::foundation::effects::IsCtx<Ctx>
                       && ::foundation::effects::CtxOwnsCapability<Ctx, ::foundation::effects::Effect::Test>;

template <class Ctx>
    requires CtxTestsSignals<Ctx>
[[nodiscard]] ::foundation::os::SignalKey mint_test_signal_key(Ctx const& ctx) noexcept;

}  // namespace fixy::signal

// The one definition of the door of a test to the key of the signal door.  The
// home row of utils/rule-table.txt names this header as its one home.  Its
// member is private, and its one friend is the mint of a test below.  No
// object of the class exists.
class foundation::os::SignalTestDoor final : ::foundation::NoObject<SignalTestDoor> {
    template <class Ctx>
        requires ::fixy::signal::CtxTestsSignals<Ctx>
    friend ::foundation::os::SignalKey fixy::signal::mint_test_signal_key(Ctx const& ctx) noexcept;

    [[nodiscard]] static constexpr SignalKey make_() noexcept { return SignalKey{}; }
};

namespace fixy::signal {

template <class Ctx>
    requires CtxTestsSignals<Ctx>
[[nodiscard]] ::foundation::os::SignalKey mint_test_signal_key(Ctx const& /*ctx*/) noexcept {
    return ::foundation::os::SignalTestDoor::make_();
}

}  // namespace fixy::signal
