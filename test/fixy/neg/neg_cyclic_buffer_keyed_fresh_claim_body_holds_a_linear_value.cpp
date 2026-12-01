// A body of the fresh claim door of a held ring holds a token by value.  The
// door calls the body one time, and a call is no consume, so the token would
// end with the body where no rule reads it.  The linear twin of the fresh
// claim door refuses the body with its reason.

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
    auto ring = ::fixy::mint_keyed(::fixy::cyclic_buffer_owner<std::uint64_t, 4>);
    ring.with_fresh_claim([held = std::move(spent)](std::uint64_t& value) noexcept { value = 7; });
    return 0;
}
