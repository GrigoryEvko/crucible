// A door lends a union that holds a Ref of a linear ticket to call_lent.  The body can
// consume the ticket through the Ref, and no rule of the caller reads that consume.  A
// union can have a call operator, so the lent door reads its members as those of a class,
// and the deleted twin gives the reason (borrows_linear_to_consume of foundation/Linear.h).
#include <foundation/Linear.h>
#include <foundation/core/Ref.h>

namespace {
// The ticket states its brand, so a Ref of it names that brand.
struct TicketBrand {};
struct[[= ::foundation::linear::linear{}]][[= ::foundation::lifetime::no_start_over_bytes{}]] Ticket {
    using brand_type = TicketBrand;
    int handle = 0;
    constexpr explicit Ticket(int value) noexcept : handle{value} {}
    constexpr Ticket(Ticket&&) noexcept = default;
    constexpr Ticket& operator=(Ticket&& other) noexcept {
        handle = other.handle;
        return *this;
    }
    Ticket(Ticket const&) = delete("a linear ticket of the fixture does not copy");
    Ticket& operator=(Ticket const&) = delete("a linear ticket of the fixture does not copy");
};

union ReachesATicket {
    int number;
    ::foundation::core::Ref<Ticket, TicketBrand> ticket;

    constexpr explicit ReachesATicket(::foundation::core::Ref<Ticket, TicketBrand> lent) noexcept : ticket{lent} {}
    int operator()() const noexcept { return 3; }
};
}  // namespace

int main() {
    Ticket ticket{3};
    return ::foundation::linear::call_lent(ReachesATicket{::foundation::core::to(ticket)});
}
