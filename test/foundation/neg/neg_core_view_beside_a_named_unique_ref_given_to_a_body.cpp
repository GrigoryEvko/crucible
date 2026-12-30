// A callee gives its body a named unique Ref of a member of its argument by a
// forwarding reference, so the body gets the Ref by a reference that writes
// it, and a closure that reads a View of the member.  The body can write the
// member through the Ref and then run the closure, which reads the freed
// elements.  A function of another unit does that write, so no body of this
// unit shows the end of the elements.  The kind stale-borrow of the rule
// view-escape refuses the View beside the lend at the call of the callee.

#include <foundation/core/Array.h>
#include <foundation/core/Ref.h>
#include <foundation/effects/Effect.h>

namespace fc = ::foundation::core;

namespace outside {

void replace_items(fc::HeapArray<int>& items) noexcept;

}  // namespace outside

namespace {

using Items = fc::HeapArray<int>;
using View = fc::View<int const>;

struct Holder {
    Items items{};
};

template <class Body>
int lend_a_named_ref(Holder& holder, View view, Body&& body) noexcept {
    int read = 0;
    auto lent = fc::to(holder.items);
    body(lent, [&view, &read]() noexcept { read = *view.get(0).expect("the view holds an element"); });
    return read;
}

}  // namespace

int main() {
    Holder holder{};
    holder.items =
        fc::mint_heap_array<int>(::foundation::effects::testing::test().alloc, fc::HeapCount<int>::constant<4>(), 7);
    View const view = holder.items.view();
    return lend_a_named_ref(holder, view, [](auto&& lent, auto&& read) noexcept {
        outside::replace_items(*lent);
        read();
    });
}
