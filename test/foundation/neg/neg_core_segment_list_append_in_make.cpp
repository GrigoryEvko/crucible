// The make of append_with appends to the list that it builds an element for.
// The two appends would take one slot.  append_with calls make through the
// arm gate call_arm, which refuses a make that reaches a writer of the list.

#include <foundation/core/SegmentList.h>
#include <foundation/effects/Effect.h>

#include <cstddef>

int main() {
    ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
    ::foundation::core::SegmentList<int> list;
    list.append_with(alloc, [&](std::size_t) noexcept {
        list.append(alloc, 2);
        return 1;
    });
    return static_cast<int>(list.size());
}
