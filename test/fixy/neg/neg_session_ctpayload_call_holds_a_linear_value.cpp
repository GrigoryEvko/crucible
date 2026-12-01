// A constant-time carrier builds its value in its place from a call.  This
// call holds a token by value.  The constructor calls it one time, and a
// call is no consume, so the token would end with the call where no rule
// reads it.  The linear twin of the constructor refuses the call with its
// reason (LinearBody of foundation/core/DoorGates.h).

#include <fixy/session/Classified.h>

#include <fixy/Core.h>
#include <foundation/effects/Row.h>
#include <foundation/permissions/Permission.h>

#include <utility>

namespace sess = ::fixy::session;

namespace {
struct[[= sess::constant_time_value{}]] AuthTag {
    ::fixy::FixedArray<std::byte, 16> bytes{};
};
struct Spent {
    using permission_row = ::foundation::effects::Row<>;
};
}  // namespace

int main() {
    auto spent = ::foundation::permissions::mint_permission_root<Spent>();
    sess::CTPayload<AuthTag> tag{[held = std::move(spent)]() noexcept { return AuthTag{}; }};
    return std::move(tag).declassify_ct<::fixy::tags::secret_policy::WireSerialize>().bytes.size() == 16 ? 0 : 1;
}
