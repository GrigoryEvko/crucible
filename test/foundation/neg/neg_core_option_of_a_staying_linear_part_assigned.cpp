// An owner that ends with its holder holds a linear part.  An assignment of its
// Option would end the part with no consumer, so the Option takes no other owner,
// as an Option of the linear part itself takes none.

#include <foundation/Linear.h>
#include <foundation/core/Choice.h>

#include <meta>

namespace core = ::foundation::core;

struct[[= ::foundation::linear::linear{}]] Ticket {
    int number = 0;
    explicit Ticket(int value) noexcept : number{value} {}
    Ticket(Ticket&& from) noexcept : number{from.number} { from.number = 0; }
    ~Ticket() {}
};

struct Kept {
    Ticket ticket;
    explicit Kept(Ticket&& from) noexcept : ticket{static_cast<Ticket&&>(from)} {}
    Kept(Kept&& from, core::WholeMove const& = core::whole_move_at(std::meta::access_context::current())) noexcept
        : ticket{static_cast<Ticket&&>(from.ticket)} {}
    Kept& operator=(Ticket&& from) noexcept;
    ~Kept() = default;
};

struct Holder {
    core::Option<Kept> kept;
};

void replace(Holder& holder, core::Option<Ticket>&& next);
void replace(Holder& holder, core::Option<Ticket>&& next) { holder.kept = static_cast<core::Option<Ticket>&&>(next); }

int main() { return 0; }
