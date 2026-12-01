#include <crucible/cntp/Pacing.h>

// The key of a declared qdisc config has a private constructor, and its one
// friend is the door of mint_bbr_qdisc_config.  A file that writes the key at
// the keyed retag does not compile, so no file declares a config with a qdisc
// that the mint refuses.

int main() {
    namespace cntp = crucible::cntp;

    cntp::DeclaredQdiscConfig const config = ::fixy::retag<cntp::declared::Pacing>(
        ::fixy::mint_tagged<::fixy::tags::source::QdiscConfig>(cntp::QdiscConfig{.required = cntp::Qdisc::Pfifo}),
        cntp::detail::QdiscKey{});
    (void)config;
    return 0;
}
