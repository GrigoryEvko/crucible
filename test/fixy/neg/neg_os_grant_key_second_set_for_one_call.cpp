// A second grant set for one call of a stated grant set.  The grant set of
// the tests holds munlock, but a new Pack of munlock alone is a different
// type that no module states, so the mint makes no key from it.

#include <fixy/Core.h>
#include <fixy/os/GrantKey.h>

#include "../../door_keys.h"

namespace {

using UnlockGrants = ::fixy::Pack<::fixy::atom::syscall::per<::fixy::atom::syscall::SyscallId::munlock>>;

[[maybe_unused]] void attempt() {
    [[maybe_unused]] auto const granted = ::crucible::test::door_key_v<::crucible::test::DoorCall::munlock>;
    [[maybe_unused]] auto refused = ::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::munlock, UnlockGrants>();
}

}  // namespace

int main() { return 0; }
