// A grant set that does not hold the call of the key.  The mint refuses the
// key of munlock from a grant set of mlock alone, so a module issues only the
// calls of its grant set.

#include <fixy/Core.h>
#include <fixy/os/GrantKey.h>

namespace {

using LockGrants = ::fixy::Pack<::fixy::atom::syscall::per<::fixy::atom::syscall::SyscallId::mlock>>;

[[maybe_unused]] void attempt() {
    [[maybe_unused]] auto refused = ::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::munlock, LockGrants>();
}

}  // namespace

int main() { return 0; }
