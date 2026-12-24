// A door that promises bytes that read zero takes a NodeSpan.  An UnwrittenSpan is no
// NodeSpan before the clear of its door zeroed(), so the plain take alone does not pass.

#include <foundation/alloc/Spans.h>
#include <foundation/core/Quantity.h>

#include <cstddef>

int main() {
    namespace alloc = ::foundation::alloc;
    alloc::SpanSource source{alloc::reserve_span_registry(::foundation::core::ElementCount{4096}).expect("a registry")};
    alloc::SpanRequest const request{::foundation::core::ByteCount{std::size_t{1} << 22}, {}};
    alloc::NodeSpan const zeroed = source.take_unwritten(request).expect("a span");
    return zeroed.size().raw() == 0 ? 1 : 0;
}
