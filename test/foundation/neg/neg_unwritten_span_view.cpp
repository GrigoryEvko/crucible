// The bytes of an UnwrittenSpan can be those of the owner before, so the span has no
// view.  A program that read them would depend on what another part of it wrote.

#include <foundation/alloc/Spans.h>
#include <foundation/core/Quantity.h>

#include <cstddef>

int main() {
    namespace alloc = ::foundation::alloc;
    alloc::SpanSource source{alloc::reserve_span_registry(::foundation::core::ElementCount{4096}).expect("a registry")};
    alloc::SpanRequest const request{::foundation::core::ByteCount{std::size_t{1} << 22}, {}};
    alloc::UnwrittenSpan span = source.take_unwritten(request).expect("a span");
    span.view();
    return 0;
}
