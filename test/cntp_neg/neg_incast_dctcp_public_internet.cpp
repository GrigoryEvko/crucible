#include <crucible/cntp/IncastControl.h>

// DCTCP backs off less than the loss-based algorithms of the internet, so a
// DCTCP flow on a public link takes the bandwidth of its neighbors.  The
// DCTCP preset of a config refuses that link.

int main() {
    auto config = crucible::cntp::mint_dctcp_incast_config<crucible::cntp::LinkClass::PublicInternet>();
    return config.value().enable_ecn ? 0 : 1;
}
