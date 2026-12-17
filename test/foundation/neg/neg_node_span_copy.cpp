// A NodeSpan owns its span alone: a copy would give the span back two times,
// so the copy does not compile.

#include <foundation/alloc/Spans.h>
#include <foundation/core/Quantity.h>
#include <foundation/effects/Effect.h>

#include <cstddef>

int main() {
    auto const context = ::foundation::effects::testing::test();
    ::foundation::alloc::SpanRequest const request{::foundation::core::ByteCount{std::size_t{1} << 21}, {}};
    ::foundation::alloc::NodeSpan span = ::foundation::alloc::mint_node_span(context.alloc, request).expect("a span");
    ::foundation::alloc::NodeSpan copy = span;
    return copy.size().raw() == 0 ? 1 : 0;
}
