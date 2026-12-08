// A member of a holder matches its Option, and the arm captures this and
// clears the Option.  The holder holds an Option of the type of the receiver,
// so the arm gate refuses an arm that reaches a writer of the holder.

#include <foundation/core/Choice.h>

namespace core = ::foundation::core;

namespace {

struct Holder {
    core::Option<int> held = core::Option<int>::some(3);

    [[nodiscard]] int clear_in_the_arm() noexcept {
        return held.match(
            [this](int const& value) noexcept {
                held = core::none;
                return value;
            },
            [] noexcept { return 0; });
    }
};

}  // namespace

int main() {
    Holder holder{};
    return holder.clear_in_the_arm();
}
