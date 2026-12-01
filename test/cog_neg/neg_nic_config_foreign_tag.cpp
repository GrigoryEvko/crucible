#include <crucible/cog/NicConfig.h>

// A configuration under the public source tag is not a declared
// configuration.  The tag of a declared configuration is keyed, so only a mint
// of NicConfig.h gives one, and a copy of the old mint_tagged call does not
// compile.  The configuration of the copy names no interface, which
// declare_ethtool_config refuses.

int main() {
    namespace nic = crucible::cog::nic;

    nic::DeclaredEthtoolConfig const config =
        ::fixy::mint_tagged<::fixy::tags::source::NicConfig>(nic::EthtoolConfig{});
    (void)config;
    return 0;
}
