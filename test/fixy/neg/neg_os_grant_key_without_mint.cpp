// A key with no mint.  The constructor of a key is private, so a braced list
// builds no key, and only mint_grant_key gives one.

#include <fixy/os/GrantKey.h>

namespace {

[[maybe_unused]] void attempt() {
    [[maybe_unused]] ::fixy::GrantKey<::fixy::atom::syscall::SyscallId::mlock> const refused{};
}

}  // namespace

int main() { return 0; }
