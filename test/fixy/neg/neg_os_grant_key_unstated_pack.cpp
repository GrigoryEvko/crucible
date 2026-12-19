// A Pack that no module states as a grant set.  The Pack holds the call, but
// no specialization of GrantSet states it, so the mint makes no key from it.

#include <fixy/Core.h>
#include <fixy/os/GrantKey.h>

namespace {

using LockGrants = ::fixy::Pack<::fixy::atom::syscall::per<::fixy::atom::syscall::SyscallId::mlock>>;

[[maybe_unused]] void attempt() {
    [[maybe_unused]] auto refused = ::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::mlock, LockGrants>();
}

}  // namespace

int main() { return 0; }
