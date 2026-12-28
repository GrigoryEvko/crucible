// A writer of one element of a ViewMut gives the element new storage, so it ends each
// older View of the storage of that element.
//
// Violation: the body takes such a View through get() of the ViewMut, and reads it
// after the store through get_mut().
//
// Expected diagnostic: the borrow check names the read and the assignment.

#include <foundation/core/Array.h>
#include <foundation/core/Frame.h>
#include <foundation/core/Region.h>

#include <cstddef>

namespace {
using Items = ::foundation::core::HeapArray<int>;
struct RunBrand final {};

[[maybe_unused]] std::size_t read_past_the_writer(::foundation::core::ViewMut<Items, RunBrand> run) noexcept {
    ::foundation::core::View<int const> const old = run.get(0).expect("the run holds an element")->view();
    auto writer = run.get_mut(0).expect("the run holds an element");
    *writer = Items{};
    return old.size();
}
}  // namespace

int main() { return 0; }
