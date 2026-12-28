// A callee that moves an owner of its caller into a local, and then gives the
// local new storage, ends each older View of the owner.
//
// Violation: the program reads such a View after the call, although the callee
// gives the owner back.
//
// Expected diagnostic: the borrow check names the read and the call.

#include <foundation/core/Array.h>
#include <foundation/core/Region.h>

#include <cstddef>
#include <utility>

namespace {
using Items = ::foundation::core::HeapArray<int>;

[[nodiscard]] Items replace_items(Items&& items, Items fresh) noexcept {
    Items held{std::move(items)};
    held = std::move(fresh);
    return held;
}

[[maybe_unused]] std::size_t read_past_the_call(Items items, Items fresh) noexcept {
    ::foundation::core::View<int const> const old = items.view();
    Items const back = replace_items(std::move(items), std::move(fresh));
    return old.size() + back.size();
}
}  // namespace

int main() { return 0; }
