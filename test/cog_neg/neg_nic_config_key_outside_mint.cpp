#include <crucible/cog/NicConfig.h>

// The key of the tag of a declared configuration has a private constructor,
// and its one friend is the door of the four mints of a configuration.  A file
// that writes the key at the keyed retag does not compile, so no file tags a
// configuration that skipped its validator.

int main() {
    namespace nic = crucible::cog::nic;

    nic::DeclaredEthtoolConfig const config = ::fixy::retag<nic::declared::NicConfig>(
        ::fixy::mint_tagged<::fixy::tags::source::NicConfig>(nic::EthtoolConfig{}), nic::detail::NicConfigKey{});
    (void)config;
    return 0;
}
