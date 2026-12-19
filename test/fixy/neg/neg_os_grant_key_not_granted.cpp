// A grant set that does not hold the call of the key.  The mint refuses the
// key of futex from the grant set of the tests, which holds no futex, so a
// module issues only the calls of its grant set.

#include <fixy/Core.h>
#include <fixy/os/GrantKey.h>

#include "../../door_keys.h"

namespace {

[[maybe_unused]] void attempt() {
    [[maybe_unused]] auto refused =
        ::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::futex, ::crucible::test::door_call_atoms>();
}

}  // namespace

int main() { return 0; }
