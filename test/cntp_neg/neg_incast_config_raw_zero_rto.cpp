#include <crucible/cntp/IncastControl.h>

// The minimum retransmit timeout of a config is positive: a timeout of zero
// makes each loss a retransmit at once.  A raw number does not convert to
// the refined field, so the config of mint_incast_config does not take it.

int main() {
    namespace cntp = crucible::cntp;
    auto config = cntp::mint_incast_config(cntp::IncastConfig{.rto_min_usec = 0u});
    return config.value().enable_ecn ? 0 : 1;
}
