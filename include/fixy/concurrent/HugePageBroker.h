#pragma once

// The broker of huge pages: the one owner of the bookings of spans of huge
// pages of the process.
//
// Booking
//   A booking (book_span of foundation/os/PageSource.h) compacts on its
//   thread, and a store of the booking past the memory.max of the cgroup ends
//   the process.  So a booking takes a BookingKey, and the one definition of
//   its door BookingDoor is in this header.  The broker books on its own
//   thread, inside the headroom of its cgroup (fixy/os/Cgroup.h).  A test
//   books through book_test_span, with a context that owns Test, Alloc, IO
//   and Block.  The home row of BookingDoor in utils/rule-table.txt names
//   this header as its one home.
//
// This header is in the layer X4_concurrent of utils/rule-table.txt.

#include <foundation/NoObject.h>
#include <foundation/core/Choice.h>
#include <foundation/effects/Ctx.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/Errno.h>
#include <foundation/os/PageSource.h>

namespace fixy::concurrent {

// A context of a test that books a span: it owns Test, and the tags of a
// booking, Alloc, IO and Block (booking).
template <class Ctx>
concept CtxBooksTestSpan = ::foundation::effects::IsCtx<Ctx>
                        && ::foundation::effects::CtxOwnsCapability<Ctx, ::foundation::effects::Effect::Test>
                        && ::foundation::effects::CtxOwnsCapability<Ctx, ::foundation::effects::Effect::Alloc>
                        && ::foundation::effects::CtxOwnsCapability<Ctx, ::foundation::effects::Effect::IO>
                        && ::foundation::effects::CtxOwnsCapability<Ctx, ::foundation::effects::Effect::Block>;

template <class Ctx>
    requires CtxBooksTestSpan<Ctx>
[[nodiscard]] ::foundation::core::Result<::foundation::os::BookedSpan, ::foundation::os::Errno>
book_test_span(Ctx const& ctx, ::foundation::os::SpanUnits units, ::foundation::os::Placement placement) noexcept;

}  // namespace fixy::concurrent

// The one definition of the door to the key of a booking (booking).  Its
// member is private, and its friends are the doors that book.  No object of
// the class exists.
class foundation::os::BookingDoor final : ::foundation::NoObject<BookingDoor> {
    template <class Ctx>
        requires ::fixy::concurrent::CtxBooksTestSpan<Ctx>
    friend ::foundation::core::Result<::foundation::os::BookedSpan, ::foundation::os::Errno>
    fixy::concurrent::book_test_span(Ctx const& ctx, ::foundation::os::SpanUnits units,
                                     ::foundation::os::Placement placement) noexcept;

    [[nodiscard]] static constexpr BookingKey make_() noexcept { return BookingKey{}; }
};

namespace fixy::concurrent {

// Books a span for a test (booking): book_span with the key of the door and
// the tags of the context.
template <class Ctx>
    requires CtxBooksTestSpan<Ctx>
[[nodiscard]] ::foundation::core::Result<::foundation::os::BookedSpan, ::foundation::os::Errno>
book_test_span(Ctx const& ctx, ::foundation::os::SpanUnits units, ::foundation::os::Placement placement) noexcept {
    namespace eff = ::foundation::effects;
    return ::foundation::os::book_span(::foundation::os::BookingDoor::make_(),
                                       eff::extract_bare_from_ctx<eff::Effect::Alloc>(ctx),
                                       eff::extract_bare_from_ctx<eff::Effect::IO>(ctx),
                                       eff::extract_bare_from_ctx<eff::Effect::Block>(ctx), units, placement);
}

}  // namespace fixy::concurrent
