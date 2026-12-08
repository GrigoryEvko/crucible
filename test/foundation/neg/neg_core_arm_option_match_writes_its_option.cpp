// An arm of the borrow match of an Option captures the Option by reference
// and gives it to a callee that ends the payload.  The arm reads that payload
// through its reference.  The arm gate of the match refuses an arm that
// reaches a writer of an Option of the type of the receiver.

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

void clear_handle(core::Option<Handle>& target) noexcept { target = core::none; }

}  // namespace

int main() {
    core::Option<Handle> held = core::Option<Handle>::some(Handle{71});
    return held.match(
        [&held](Handle const& handle) noexcept {
            clear_handle(held);
            return handle.value;
        },
        [] noexcept { return 0; });
}
