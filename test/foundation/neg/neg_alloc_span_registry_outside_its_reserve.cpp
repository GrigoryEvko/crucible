// Only reserve_span_registry makes a SpanRegistry, from a count of 1 to
// kMostSpanRecords records.  A registry built from a reservation of the
// caller would carry no bound, so its constructor is private.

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
    ::foundation::alloc::SpanRegistry registry{std::move(reservation)};
    return registry.records().raw() == 32 ? 0 : 1;
}
