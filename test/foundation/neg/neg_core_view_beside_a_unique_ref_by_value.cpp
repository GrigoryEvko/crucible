// A callee gives its body a unique Ref of a member of its argument by value,
// and a closure that reads a View of the elements of the member.  The Ref names
// the array and not its elements, but the body can write the array through it
// and then run the closure, which reads the freed elements.  The kind
// stale-borrow of the rule view-escape refuses the View beside the lend at the
// call of the callee.

#include <foundation/core/Array.h>
#include <foundation/core/Ref.h>
#include <foundation/effects/Effect.h>

namespace fc = ::foundation::core;

namespace {

using Items = fc::HeapArray<int>;
using View = fc::View<int const>;

struct Holder {
    Items items{};
};

template <class Body>
int lend_a_ref(Holder& holder, View view, Body&& body) noexcept {
    int read = 0;
    body(fc::erase_brand(fc::to(holder.items)),
         [&view, &read]() noexcept { read = *view.get(0).expect("the view holds an element"); });
    return read;
}

}  // namespace

int main() {
    Holder holder{};
    holder.items =
        fc::mint_heap_array<int>(::foundation::effects::testing::test().alloc, fc::HeapCount<int>::constant<4>(), 7);
    View const view = holder.items.view();
    return lend_a_ref(holder, view, [](fc::Ref<Items> lent, auto&& read) noexcept {
        *lent = Items{};
        read();
    });
}
