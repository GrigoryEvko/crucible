#include <crucible/cntp/RoceConfig.h>

// The key of a declared config has a private constructor, and its one friend
// is the door of mint_roce_config.  A file that writes the key at the keyed
// retag does not compile, so no file declares a config, here one with PFC off,
// that the mint never builds.

int main() {
    namespace cntp = crucible::cntp;

    cntp::RoceConfig const raw{
        .interface = cntp::NicInterfaceName::from("eth0").expect("eth0 is an interface name"),
        .enable_pfc = false,
    };
    cntp::DeclaredRoceConfig const config = ::fixy::retag<cntp::declared::Roce>(
        ::fixy::mint_tagged<::fixy::tags::source::RoceConfig>(raw), cntp::detail::RoceKey{});
    (void)config;
    return 0;
}
