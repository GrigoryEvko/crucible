// A counter of a double in the order of std::less.  A NaN stands in no order of
// std::less, and the class states nothing about its laws, so the door of the
// counter refuses it.  Ascending is the order that the base gives.

#include <fixy/Mutation.h>

#include <functional>

int main() {
    auto counter = ::fixy::mint_monotonic<double, std::less<double>>(1.0);
    return static_cast<int>(counter.get());
}
