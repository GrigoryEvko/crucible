// A walk of a ViewMut writes each element of its run, so it ends each older View of
// the storage of an element.
//
// Violation: the body takes such a View through view() of the ViewMut, and reads it
// after the walk.
//
// Expected diagnostic: the borrow check names the read and the assignment.

#include <foundation/core/Array.h>
#include <foundation/core/Frame.h>
#include <foundation/core/Region.h>

#include <cstddef>

namespace {
using Items = ::foundation::core::HeapArray<int>;
struct RunBrand final {};

[[maybe_unused]] std::size_t read_past_the_walk(::foundation::core::ViewMut<Items, RunBrand> run) noexcept {
    ::foundation::core::View<int const> const old = run.view().get(0).expect("the run holds an element")->view();
    for (Items& part : run)
        part = Items{};
    return old.size();
}
}  // namespace

int main() { return 0; }
