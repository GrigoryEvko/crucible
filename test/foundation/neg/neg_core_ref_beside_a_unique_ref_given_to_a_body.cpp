// A callee gives its body a unique Ref of a member of its argument by a
// forwarding reference, and a closure that reads the member through a shared
// Ref of the caller.  The body can change the member through the unique Ref
// while the shared Ref reads it, so the read sees a size of 0 in place of 4.
// A function of another unit does that change, so no body of this unit shows
// it.  The kind stale-borrow of the rule view-escape refuses the shared Ref
// beside the lend at the call of the callee, as it does for a unique Ref by
// value.

#include <foundation/core/Array.h>
#include <foundation/core/Ref.h>
#include <foundation/effects/Effect.h>

namespace fc = ::foundation::core;

namespace outside {

void replace_items(fc::HeapArray<int>& items) noexcept;

}  // namespace outside

namespace {

using Items = fc::HeapArray<int>;

struct Holder {
    Items items{};
};

template <class Borrow, class Body>
unsigned long lend_a_ref(Holder& holder, Borrow kept, Body&& body) noexcept {
    unsigned long read = 0;
    body(fc::to(holder.items), [&kept, &read]() noexcept { read = kept->size(); });
    return read;
}

}  // namespace

int main() {
    Holder holder{};
    holder.items =
        fc::mint_heap_array<int>(::foundation::effects::testing::test().alloc, fc::HeapCount<int>::constant<4>(), 7);
    Items const& items = holder.items;
    auto const kept = fc::to(items);
    return static_cast<int>(lend_a_ref(holder, kept, [](auto&& lent, auto&& read) noexcept {
        outside::replace_items(*lent);
        read();
    }));
}
