// An arm of the borrow match of an Option that takes its payload by value and
// captures the Option by reference.  A parameter by value can hold a borrow
// of the payload, such as a View that a conversion makes, so the arm gate
// call_arm of the match refuses such an arm too when it reaches a writer of
// the Option.

#include <foundation/core/Choice.h>

int main() {
    ::foundation::core::Option<int> held = ::foundation::core::Option<int>::some(1);
    return held.match(
        [&held](int value) {
            held = ::foundation::core::none;
            return value;
        },
        [] { return 0; });
}
