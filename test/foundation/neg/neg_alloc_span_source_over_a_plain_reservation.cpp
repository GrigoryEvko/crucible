// A span source takes only a SpanRegistry.  A plain reservation can hold
// more records than a link of 32 bits names, or the bytes of another use,
// so a source over it does not compile.

#include <foundation/alloc/Spans.h>
#include <foundation/core/Quantity.h>
#include <foundation/os/PageSource.h>

#include <cstddef>
#include <utility>

int main() {
    ::foundation::os::Reservation reservation =
        ::foundation::os::reserve(::foundation::core::ByteCount{std::size_t{4096}},
                                  ::foundation::os::ReserveAlignment::page)
            .expect("the host reserves a page");
    ::foundation::alloc::SpanSource source{std::move(reservation)};
    return source.counts().fresh_maps == 0 ? 0 : 1;
}
