#include <crucible/cntp/Pacing.h>

// A config under the public source tag is not a declared qdisc config.  The
// tag of a declared config is keyed, so only mint_bbr_qdisc_config gives one,
// and a copy of the old mint_tagged call does not compile.  The config of the
// copy asks for pfifo, which BBR cannot pace and the mint refuses.

int main() {
    namespace cntp = crucible::cntp;

    cntp::DeclaredQdiscConfig const config =
        ::fixy::mint_tagged<::fixy::tags::source::QdiscConfig>(cntp::QdiscConfig{.required = cntp::Qdisc::Pfifo});
    (void)config;
    return 0;
}
