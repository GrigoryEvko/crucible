// The caller gives the arm of a borrow match as a parameter, and the arm
// captures the Option that the match reads and clears it.  The match sees only
// the type of the arm, and the arm gate refuses an arm type that reaches a
// writer of an Option of the type of the receiver.

#include <foundation/core/Choice.h>

namespace core = ::foundation::core;

namespace {

template <class Arm>
[[nodiscard]] int match_with(core::Option<int> const& held, Arm const& arm) noexcept {
    return held.match(arm, [] noexcept { return 0; });
}

}  // namespace

int main() {
    core::Option<int> source = core::Option<int>::some(4);
    auto const arm = [&source](int const& value) noexcept {
        source = core::none;
        return value;
    };
    return match_with(source, arm);
}
