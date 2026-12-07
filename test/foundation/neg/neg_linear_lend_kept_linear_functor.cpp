// A door keeps a linear functor and states the lent check lend_kept for it.
// The body is linear by its annotation, so a later call of it is no consume,
// and the check refuses it as it refuses a closure with a linear capture.  The
// deleted twin gives the reason.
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
    constexpr int operator()() const noexcept { return handle; }
};
}  // namespace

int main() {
    Ticket const ticket{3};
    ::foundation::linear::lend_kept(ticket);
    return 0;
}
