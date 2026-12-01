// A body of the update door of a ring of Unkeyed holds a token by value.  The
// door calls the body one time, and a call is no consume, so the token would
// end with the body where no rule reads it.  The linear twin of the update
// door refuses the body with its reason.

#include <fixy/Core.h>
#include <fixy/CyclicBuffer.h>
#include <foundation/effects/Row.h>
#include <foundation/permissions/Permission.h>

#include <cstdint>
#include <utility>

namespace {
struct Spent {
    using permission_row = ::foundation::effects::Row<>;
};
}  // namespace

int main() {
    auto spent = ::foundation::permissions::mint_permission_root<Spent>();
    ::fixy::CyclicBuffer<std::uint64_t, 4> ring{};
    ring.update(ring.next_slot(), [held = std::move(spent)](std::uint64_t& copy) noexcept { copy = 7; });
    return 0;
}
