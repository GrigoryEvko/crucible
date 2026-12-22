// A heap array of a class with a gap that a writer fills.  The lease of the
// writer puts the bytes of each element in place, so the bytes of the gap would
// come from the stack of the writer.

#include <foundation/core/Array.h>
#include <foundation/effects/Effect.h>

#include <cstdint>

struct WithGap {
    std::uint8_t tag = 0;
    std::uint32_t word = 0;
};

struct WritesNothing {
    template <class Lease>
    void operator()(Lease& lease) const noexcept {
        static_cast<void>(lease);
    }
};

int main() {
    ::foundation::core::mint_heap_array_written<WithGap>(::foundation::effects::testing::test().alloc,
                                                         ::foundation::core::HeapCount<WithGap>::constant<2>(),
                                                         WritesNothing{});
}
