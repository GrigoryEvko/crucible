// A WideStep holds at least one item.  The door of a Ranged takes no check, so a
// count whose type holds zero makes no step.

#include <fixy/Mutation.h>

int main() {
    auto const count = ::foundation::core::Ranged<0, 4>::constant<2>();
    return static_cast<int>(::fixy::WideStep<4>::of(count).value());
}
