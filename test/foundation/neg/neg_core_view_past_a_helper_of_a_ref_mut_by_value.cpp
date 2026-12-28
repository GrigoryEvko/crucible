// A helper that takes a RefMut by value can give its object new storage, so the
// call ends each older View that the body took through its own RefMut parameter.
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

void replace_items(ItemsWriter items, Items fresh) noexcept { *items = std::move(fresh); }

[[maybe_unused]] std::size_t read_past_the_helper(ItemsWriter items, Items fresh) noexcept {
    ::foundation::core::View<int const> const old = items->view();
    replace_items(std::move(items), std::move(fresh));
    return old.size();
}
}  // namespace

int main() { return 0; }
