#include <crucible/cntp/RoceConfig.h>

// A config under the public source tag is not a declared config.  The tag of
// a declared config is keyed, so only mint_roce_config gives one, and a copy
// of the old mint_tagged call does not compile.  The config of the copy has
// PFC off, which the mint never builds.

int main() {
    namespace cntp = crucible::cntp;

    cntp::RoceConfig const raw{
        .interface = cntp::NicInterfaceName::from("eth0").expect("eth0 is an interface name"),
        .enable_pfc = false,
    };
    cntp::DeclaredRoceConfig const config = ::fixy::mint_tagged<::fixy::tags::source::RoceConfig>(raw);
    (void)config;
    return 0;
}
