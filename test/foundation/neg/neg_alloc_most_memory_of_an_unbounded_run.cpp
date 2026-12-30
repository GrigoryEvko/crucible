// Negative compile test.  This file must fail to compile.
//
// The array of the message has a count of the run time, and the class states no most rows.  So
// no type tells how much memory a message can take, and the fold stops the build with the name
// of the state that owns the block.  No large number stands in for a bound.

#include <foundation/alloc/Demand.h>
#include <foundation/core/Array.h>

#include <cstdint>

namespace {
struct Message final {
    ::foundation::core::HeapArray<std::uint64_t> values;
};
}  // namespace

int main() {
    constexpr ::foundation::alloc::MemoryBound bound = ::foundation::alloc::most_memory_of<Message>();
    return bound.heap.raw() == 0 ? 0 : 1;
}
