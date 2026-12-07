// A key of a call that the primitive does not issue.  The vDSO read of the
// CPU is a call of the catalog, and no door issues it raw, so the mint
// refuses its key also from a grant set that holds it.

#include <fixy/Core.h>
#include <fixy/os/GrantKey.h>

namespace {

using VdsoGrants = ::fixy::Pack<::fixy::atom::syscall::per<::fixy::atom::syscall::SyscallId::getcpu_vdso>>;

[[maybe_unused]] void attempt() {
    [[maybe_unused]] auto refused = ::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::getcpu_vdso, VdsoGrants>();
}

}  // namespace

int main() { return 0; }
