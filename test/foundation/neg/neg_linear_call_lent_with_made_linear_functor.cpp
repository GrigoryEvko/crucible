// A door lends a linear functor to call_lent_with_made, which calls it with an argument
// and with the value of a maker.  The body is linear by its annotation, so a call of it is
// no consume, and the door refuses it as call_lent does.  The deleted twin gives the
// reason.
#include <foundation/Linear.h>

namespace {
struct[[= ::foundation::linear::linear{}]][[= ::foundation::lifetime::no_start_over_bytes{}]] Ticket {
    int handle = 0;
    constexpr explicit Ticket(int value) noexcept : handle{value} {}
    constexpr Ticket(Ticket&&) noexcept = default;
    constexpr Ticket& operator=(Ticket&& other) noexcept {
        handle = other.handle;
        return *this;
    }
    Ticket(Ticket const&) = delete("a linear ticket of the fixture does not copy");
    Ticket& operator=(Ticket const&) = delete("a linear ticket of the fixture does not copy");
    constexpr int operator()(int left, int right) const noexcept { return handle + left + right; }
};
}  // namespace

int main() {
    Ticket ticket{3};
    return ::foundation::linear::call_lent_with_made(ticket, 1, []() noexcept -> int { return 2; });
}
