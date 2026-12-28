// A copy of a Ref names the object of the Ref.  So a helper that gets the Ref and gives
// the object new storage ends each older View that the body took through the copy.
//
// Violation: the program reads such a View after the call of the helper.
//
// Expected diagnostic: the borrow check names the read and the call.

#include <foundation/core/Array.h>
#include <foundation/core/Ref.h>
#include <foundation/core/Region.h>

#include <cstddef>

namespace {
using Items = ::foundation::core::HeapArray<int>;
struct ItemsBrand final {};
using ItemsRef = ::foundation::core::Ref<Items, ItemsBrand>;

void renew_items(ItemsRef items) noexcept { *items = Items{}; }

[[maybe_unused]] std::size_t read_past_the_helper(ItemsRef items) noexcept {
    ItemsRef const copy = items;
    ::foundation::core::View<int const> const old = copy->view();
    renew_items(items);
    return old.size();
}
}  // namespace

int main() { return 0; }
