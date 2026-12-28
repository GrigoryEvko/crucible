// A callee moves an owner of its caller into a local and gives the local to a
// function of a different unit, which can give it new storage.  So the call ends each
// older View of the owner.
//
// Violation: the program reads such a View after the call.
//
// Expected diagnostic: the borrow check names the read, the call, and the function
// with no body in the unit.

#include <foundation/core/Array.h>
#include <foundation/core/Region.h>

#include <cstddef>
#include <utility>

using Items = ::foundation::core::HeapArray<int>;

void refill_in_a_different_unit(Items& items) noexcept;

namespace {
Items refill(Items&& items) noexcept {
    Items held{std::move(items)};
    refill_in_a_different_unit(held);
    return held;
}

[[maybe_unused]] std::size_t read_past_the_refill(Items items) noexcept {
    ::foundation::core::View<int const> const old = items.view();
    Items const back = refill(std::move(items));
    return old.size() + back.size();
}
}  // namespace

int main() { return 0; }
