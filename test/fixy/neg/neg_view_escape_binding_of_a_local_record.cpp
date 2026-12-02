// A function gives back a name of a structured binding of a Record that holds
// a View of a local array.  The name reads the part through the hook of the
// binding, so the View names the array, and the rule view-escape refuses the
// return.

#include <fixy/Core.h>

namespace {

using Ints = ::fixy::View<int const>;

[[nodiscard]] Ints view_of_a_binding() noexcept {
    ::fixy::FixedArray<int, 4> items{1, 2, 3, 4};
    auto [view] = ::fixy::Record<Ints>{items.view()};
    return view;
}

}  // namespace

int main() { return view_of_a_binding().size() == 4 ? 0 : 1; }
