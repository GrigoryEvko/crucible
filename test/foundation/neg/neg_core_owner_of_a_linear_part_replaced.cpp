// The replacement ends the old block, and a linear object must not end that way.  So
// a member with the word UntilReplaced and a linear object takes no new block.

#include <foundation/Linear.h>
#include <foundation/core/Ref.h>
#include <foundation/core/Storage.h>

namespace core = ::foundation::core;

struct[[= ::foundation::linear::linear{}]] Ticket {
    int number = 0;
    explicit Ticket(int value) noexcept : number{value} {}
    Ticket(Ticket&& from) noexcept : number{from.number} { from.number = 0; }
    ~Ticket() {}
};

struct Holder {
    core::Box<Ticket, core::UntilReplaced> part;
};

void replace(Holder& holder, core::Box<Ticket>&& next);
void replace(Holder& holder, core::Box<Ticket>&& next) { holder.part = static_cast<core::Box<Ticket>&&>(next); }

int main() { return 0; }
