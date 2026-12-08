// The make of append_with of a SegmentList builds the element in a slot that
// the list holds.  A make that captures the list and appends to it could give
// that slot to a second element.  The arm gate of append_with refuses a make
// that reaches a writer of a SegmentList of the type of the receiver.

#include <foundation/core/SegmentList.h>
#include <foundation/effects/Effect.h>

#include <cstddef>
#include <cstdint>

namespace core = ::foundation::core;

int main() {
    ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
    core::SegmentList<std::uint64_t> list{};
    list.append_with(alloc, [&list, alloc](std::size_t) noexcept {
        list.append(alloc, 2);
        return std::uint64_t{1};
    });
    return static_cast<int>(list.size());
}
