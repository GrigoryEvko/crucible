// An arm of the borrow match of an Option that the call gets by name, as a
// local closure, and that assigns the Option.  The assignment ends the payload
// that the reference of the arm names.  The arm gate call_arm of the match
// reads the type of the closure, and refuses an arm that reaches a writer of
// the Option.

#include <foundation/core/Choice.h>

int main() {
    ::foundation::core::Option<int> held = ::foundation::core::Option<int>::some(1);
    auto const arm = [&held](int const& value) {
        held = ::foundation::core::none;
        return value;
    };
    return held.match(arm, [] { return 0; });
}
