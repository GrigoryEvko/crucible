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
// Span of huge pages
//   A HugeSpan is a booked span whose census measured its own range and holds
//   each unit huge.  admit_huge_span is its one door: it checks the census,
//   and it gives the span under the band PageBacking at the tier Huge
//   (fixy/Bands.h), whose key comes from the one definition of
//   PageBackingKeyDoor in this header.  A span that the check refuses comes
//   back as it was.  A HugeSpan moves to the thread that takes it, and its
//   end unmaps the span.
//
// This header is in the layer X4_concurrent of utils/rule-table.txt.

#include <fixy/Bands.h>
#include <foundation/NoObject.h>
#include <foundation/Transfer.h>
#include <foundation/core/Choice.h>
#include <foundation/core/OneOf.h>
#include <foundation/core/Region.h>
#include <foundation/effects/Ctx.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/Errno.h>
#include <foundation/os/PageSource.h>

#include <cstdint>
#include <utility>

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

namespace detail {

// The builder of a span of huge pages.  Its member is private, and its one
// friend is admit_huge_span.
class HugeSpanDoor;

}  // namespace detail

// A booked span whose census measured its own range and holds each unit huge
// (span of huge pages).  Only admit_huge_span makes one.
class [[nodiscard]][[= ::foundation::transfer::sendable{}]] HugeSpan final {
public:
    HugeSpan(HugeSpan&&) noexcept = default;
    HugeSpan(HugeSpan const&) = delete("a span has one owner, because its reservation unmaps it");
    HugeSpan& operator=(HugeSpan const&) = delete("a span has one owner, because its reservation unmaps it");
    HugeSpan& operator=(HugeSpan&&) = delete("a span owns one map for its life and takes no other map");
    ~HugeSpan() = default;

    // The bytes of the span.  The View borrows this span.
    [[nodiscard]] ::foundation::core::View<std::uint8_t> bytes() & noexcept { return span_.bytes(); }
    void bytes() && = delete("a View of a temporary span points into an unmapped range");

    // The address of the first byte, as a number, for a probe of the kernel.
    [[nodiscard]] std::uintptr_t address() const noexcept { return span_.address(); }

    // The count of the units, each of which a huge page maps.
    [[nodiscard]] ::foundation::os::SpanUnits units() const noexcept { return census_.units(); }

    // The placement that the bind of the booking gave.
    [[nodiscard]] ::foundation::os::Placement placement() const noexcept { return span_.placement(); }

    // The census that admitted the span.
    [[nodiscard]] ::foundation::os::SpanCensus census() const noexcept { return census_; }

private:
    friend class detail::HugeSpanDoor;

    HugeSpan(::foundation::os::BookedSpan&& span, ::foundation::os::SpanCensus census) noexcept
        : span_{static_cast<::foundation::os::BookedSpan&&>(span)}, census_{census} {}

    ::foundation::os::BookedSpan span_;
    ::foundation::os::SpanCensus census_;
};

// A span of huge pages under the band of its measured backing.
using BackedHugeSpan = ::fixy::page_backing::Huge<HugeSpan>;

// The answer of an admission: the admitted span, or the span as it was.
using AdmittedSpan = ::foundation::core::OneOf<BackedHugeSpan, ::foundation::os::BookedSpan>;

[[nodiscard]] AdmittedSpan admit_huge_span(::foundation::os::BookedSpan&& span,
                                           ::foundation::os::SpanCensus census) noexcept;

namespace detail {

class HugeSpanDoor final : ::foundation::NoObject<HugeSpanDoor> {
    friend AdmittedSpan fixy::concurrent::admit_huge_span(::foundation::os::BookedSpan&& span,
                                                          ::foundation::os::SpanCensus census) noexcept;

    [[nodiscard]] static HugeSpan build_(::foundation::os::BookedSpan&& span,
                                         ::foundation::os::SpanCensus census) noexcept {
        return HugeSpan{static_cast<::foundation::os::BookedSpan&&>(span), census};
    }
};

}  // namespace detail

}  // namespace fixy::concurrent

// The one definition of the door to the key of a band of huge pages (span of
// huge pages).  Its member is private, and its one friend is
// admit_huge_span, beside the census of its span.  No object of the class
// exists.
class fixy::PageBackingKeyDoor final : ::foundation::NoObject<PageBackingKeyDoor> {
    friend ::fixy::concurrent::AdmittedSpan
    fixy::concurrent::admit_huge_span(::foundation::os::BookedSpan&& span,
                                      ::foundation::os::SpanCensus census) noexcept;

    [[nodiscard]] static constexpr PageBackingKey make_() noexcept { return PageBackingKey{}; }
};

namespace fixy::concurrent {

// Admits the span as a span of huge pages, under the band of the tier Huge,
// when the census measured its range and holds each unit huge (span of huge
// pages).  Each other span comes back as it was.  Complexity: O(1).
[[nodiscard]] inline AdmittedSpan admit_huge_span(::foundation::os::BookedSpan&& span,
                                                  ::foundation::os::SpanCensus census) noexcept {
    if (!census.is_census_of(span.range()) || !census.is_all_huge()) {
        return AdmittedSpan{static_cast<::foundation::os::BookedSpan&&>(span)};
    }
    return AdmittedSpan{::fixy::mint_band<BackedHugeSpan>(
        ::fixy::PageBackingKeyDoor::make_(),
        detail::HugeSpanDoor::build_(static_cast<::foundation::os::BookedSpan&&>(span), census))};
}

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
