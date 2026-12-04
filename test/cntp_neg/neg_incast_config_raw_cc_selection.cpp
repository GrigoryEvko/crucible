#include <crucible/cntp/IncastControl.h>

// The congestion control of a config is a choice that a mint of a choice
// checked against the link.  A selection built by hand names DCTCP with no
// link, so the config of mint_incast_config does not take it.

int main() {
    namespace cntp = crucible::cntp;
    cntp::CcSelection const selection{
        .algorithm = cntp::CcAlgorithm::Dctcp,
        .kernel_name = cntp::kernel_cc_name("dctcp"),
    };
    auto config = cntp::mint_incast_config(cntp::IncastConfig{.congestion_control = ::fixy::some(selection)});
    return config.value().enable_ecn ? 0 : 1;
}
