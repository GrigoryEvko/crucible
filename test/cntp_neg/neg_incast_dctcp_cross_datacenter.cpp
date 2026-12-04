#include <crucible/cntp/IncastControl.h>

// DCTCP reads the ECN marks of the switches of one lossless fabric.  A flow
// across datacenters crosses switches that do not mark, so the DCTCP preset
// of a config refuses that link.

int main() {
    auto config = crucible::cntp::mint_dctcp_incast_config<crucible::cntp::LinkClass::CrossDatacenter>();
    return config.value().enable_ecn ? 0 : 1;
}
