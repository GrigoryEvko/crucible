// A WideStep holds at most its bound.  The door of a Ranged takes no check, so a
// count whose type can pass the bound makes no step, also when its value fits.

#include <fixy/Mutation.h>

int main() {
    auto const count = ::foundation::core::Ranged<1, 5>::constant<2>();
    return static_cast<int>(::fixy::WideStep<4>::of(count).value());
}
