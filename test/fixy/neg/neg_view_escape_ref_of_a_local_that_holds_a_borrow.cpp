// A function gives back a Ref of a local object of a class that holds a View.
// The class holds a borrow, and the Ref names the object itself, so the rule
// view-escape refuses the return.  The function stays out of line, so an
// optimized build sees no dangling pointer of its own.

#include <fixy/Core.h>

namespace {

using Ints = ::fixy::View<int const>;
struct Carrier {
    Ints ints{};
};

[[nodiscard, gnu::noipa]] auto ref_of_a_local() noexcept {
    Carrier local{};
    return ::fixy::to(local);
}

}  // namespace

int main() { return ref_of_a_local()->ints.size() == 0 ? 0 : 1; }
