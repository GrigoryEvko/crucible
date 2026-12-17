// The view of a temporary NodeSpan would point into a span that the end of
// the full expression gives back, so the view does not compile.

#include <foundation/alloc/Spans.h>
#include <foundation/core/Quantity.h>
#include <foundation/effects/Effect.h>

#include <cstddef>

int main() {
    auto const context = ::foundation::effects::testing::test();
    ::foundation::alloc::SpanRequest const request{::foundation::core::ByteCount{std::size_t{1} << 21}, {}};
    auto bytes = ::foundation::alloc::mint_node_span(context.alloc, request).expect("a span").view();
    return bytes.size() == 0 ? 1 : 0;
}
