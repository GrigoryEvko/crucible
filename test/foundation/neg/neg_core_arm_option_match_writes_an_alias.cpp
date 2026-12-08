// A borrow match of one Option whose arm moves a second Option out.  A caller
// that gives one Option for the two parameters ends the payload that the arm
// borrows.  The arm gate judges by type, so it refuses an arm that reaches a
// writer of any Option of the type of the receiver, the alias too.

#include <foundation/core/Choice.h>

namespace core = ::foundation::core;

namespace {

struct Handle {
    int value = 0;

    constexpr explicit Handle(int initial) noexcept : value{initial} {}
    Handle(Handle const&) noexcept = default;
    Handle(Handle&&) noexcept = default;
    Handle& operator=(Handle const&) noexcept = default;
    Handle& operator=(Handle&&) noexcept = default;
    ~Handle() noexcept {}
};

[[nodiscard]] int match_and_take(core::Option<Handle> const& held, core::Option<Handle>& alias) noexcept {
    return held.match(
        [&alias](Handle const& handle) noexcept {
            core::Option<Handle> const taken{static_cast<core::Option<Handle>&&>(alias)};
            return handle.value + (taken.is_some() ? 1 : 0);
        },
        [] noexcept { return 0; });
}

}  // namespace

int main() {
    core::Option<Handle> held = core::Option<Handle>::some(Handle{72});
    return match_and_take(held, held);
}
