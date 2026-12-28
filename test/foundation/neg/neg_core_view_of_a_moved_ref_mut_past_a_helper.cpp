// A RefMut that the body moves into a local still names the object of the parameter.  So
// a helper that gets the local and gives the object new storage ends each older View.
//
// Violation: the program reads such a View after the call of the helper.
//
// Expected diagnostic: the borrow check names the read and the call.

#include <foundation/core/Array.h>
#include <foundation/core/Frame.h>
#include <foundation/core/Region.h>

#include <cstddef>
#include <utility>

namespace {
using Items = ::foundation::core::HeapArray<int>;
struct ItemsBrand final {};
using ItemsWriter = ::foundation::core::RefMut<Items, ItemsBrand>;

void renew_items(ItemsWriter items) noexcept { *items = Items{}; }

[[maybe_unused]] std::size_t read_past_the_helper(ItemsWriter items) noexcept {
    ItemsWriter writer = std::move(items);
    ::foundation::core::View<int const> const old = writer->view();
    renew_items(std::move(writer));
    return old.size();
}
}  // namespace

int main() { return 0; }
