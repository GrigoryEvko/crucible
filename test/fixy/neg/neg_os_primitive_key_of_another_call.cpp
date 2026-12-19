// The key of the primitive for one call, taken from the grant key of another
// call.  granted_call gives the primitive key of the call of its grant key, so
// a helper issues the call of the key that it holds, whatever its name.

#include <fixy/Core.h>
#include <fixy/os/GrantKey.h>
#include <foundation/os/Syscall.h>

#include "../../door_keys.h"

namespace {

[[maybe_unused]] void attempt() {
    auto const unlock = ::crucible::test::door_key_v<::crucible::test::DoorCall::munlock>;
    [[maybe_unused]] ::foundation::os::SyscallKey<::foundation::os::Syscall::mlock> const refused =
        ::fixy::granted_call(unlock);
}

}  // namespace

int main() { return 0; }
