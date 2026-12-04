#include <crucible/cntp/Pacing.h>

// BBR pacing admits only fq and fq_codel at the root.  A virtual interface
// such as a veth, a bridge or the loopback has the noqueue qdisc: it holds
// no packet, so it cannot pace a flow.

int main() {
    auto iface = crucible::cntp::NicInterfaceName::from("veth0").expect("veth0 is an interface name");
    auto config = crucible::cntp::mint_bbr_qdisc_config<crucible::cntp::Qdisc::Noqueue>(iface);
    return config.value().allow_auto_config ? 1 : 0;
}
