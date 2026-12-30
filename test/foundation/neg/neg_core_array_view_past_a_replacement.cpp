// The replacement ends the elements of a member with the word UntilReplaced, so a
// View of the old elements has no use after it, also when an array of a function gave
// them to the member.

#include <foundation/core/Array.h>
#include <foundation/core/Storage.h>
#include <foundation/effects/Effect.h>

#include <utility>

namespace core = ::foundation::core;

struct Holder {
    core::HeapArray<int, core::UntilReplaced> part{};
};

[[nodiscard]] static core::HeapArray<int> mint_pair(int value) noexcept {
    return core::mint_heap_array(::foundation::effects::testing::test().alloc, core::HeapCount<int>::constant<2>(),
                                 value);
}

int main() {
    Holder holder{};
    holder.part = mint_pair(1);
    core::View<int const> const old = holder.part.view();
    holder.part = mint_pair(2);
    return static_cast<int>(old.size()) + *old.get(0).expect("the array holds two elements");
}
