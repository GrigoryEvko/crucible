// Negative-compile test.  This file must fail to compile.
//
// A copy of a booked span would be a second owner of one reservation, and the
// two owners would unmap the span two times.
//
// Expected diagnostic: the deleted copy constructor of the booked span.

#include <foundation/effects/Effect.h>
#include <foundation/os/PageSource.h>

namespace os = ::foundation::os;

int main() {
    auto const caps = ::foundation::effects::testing::test();
    os::BookedSpan span =
        os::book_span(caps.alloc, caps.io, caps.block, os::SpanUnits::constant<1>(), os::Placement::unknown())
            .expect("the host books a span of one unit");
    os::BookedSpan second{span};
    return second.placement() == span.placement() ? 0 : 1;
}
