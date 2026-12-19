#pragma once

// The test door of a refused decommit (Reservation::decommit of
// foundation/os/PageSource.h).
//
//   refuse_decommits(ctx, reservation)
//                    makes each later decommit of the reservation give the
//                    refusal einval with no call, for a context that owns
//                    Test
//   admit_decommits(ctx, reservation)
//                    lets the decommits of the reservation reach the kernel
//                    again
//
// A decommit with MADV_DONTNEED can be refused: the kernel gives einval for
// a range that a lock holds on a kernel below 5.18, and the caller then keeps
// the frames and the bytes of the range.  A host whose kernel refuses none
// cannot run that path, so a test states the refusal.  The page source is
// below the contexts, so it cannot tell a test from a production caller.  So
// the two doors of the reservation take a key, and the one definition of
// DecommitRefusalDoor below makes the key only for a context that owns Test.
// Only the testing door of foundation/effects/Effect.h makes such a context.
// The state lives in the one reservation, and no other reservation sees it.
//
// This header is in the layer X3_os of utils/rule-table.txt.  It issues no
// system call.

#include <foundation/NoObject.h>
#include <foundation/effects/Ctx.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/PageSource.h>

namespace fixy::pages {

// A context of a test: it owns Test.
template <class Ctx>
concept CtxRefusesDecommits = ::foundation::effects::IsCtx<Ctx>
                           && ::foundation::effects::CtxOwnsCapability<Ctx, ::foundation::effects::Effect::Test>;

template <class Ctx>
    requires CtxRefusesDecommits<Ctx>
void refuse_decommits(Ctx const& ctx, ::foundation::os::Reservation& reservation) noexcept;

template <class Ctx>
    requires CtxRefusesDecommits<Ctx>
void admit_decommits(Ctx const& ctx, ::foundation::os::Reservation& reservation) noexcept;

}  // namespace fixy::pages

// The one definition of the door of a test to a refused decommit.  The home
// row of utils/rule-table.txt names this header as its one home.  Its member
// is private, and its two friends are the doors of a test below.  No object
// of the class exists.
class foundation::os::DecommitRefusalDoor final : ::foundation::NoObject<DecommitRefusalDoor> {
    template <class Ctx>
        requires ::fixy::pages::CtxRefusesDecommits<Ctx>
    friend void fixy::pages::refuse_decommits(Ctx const& ctx, ::foundation::os::Reservation& reservation) noexcept;
    template <class Ctx>
        requires ::fixy::pages::CtxRefusesDecommits<Ctx>
    friend void fixy::pages::admit_decommits(Ctx const& ctx, ::foundation::os::Reservation& reservation) noexcept;

    [[nodiscard]] static constexpr DecommitRefusalKey make_() noexcept { return DecommitRefusalKey{}; }
};

namespace fixy::pages {

template <class Ctx>
    requires CtxRefusesDecommits<Ctx>
void refuse_decommits(Ctx const& /*ctx*/, ::foundation::os::Reservation& reservation) noexcept {
    reservation.refuse_decommits(::foundation::os::DecommitRefusalDoor::make_());
}

template <class Ctx>
    requires CtxRefusesDecommits<Ctx>
void admit_decommits(Ctx const& /*ctx*/, ::foundation::os::Reservation& reservation) noexcept {
    reservation.admit_decommits(::foundation::os::DecommitRefusalDoor::make_());
}

}  // namespace fixy::pages
