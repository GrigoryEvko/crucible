// Negative compile test.  This file must fail to compile.
//
// The XDP program of a gossip plan comes from a plan that
// mint_gossip_multicast_plan declared.  A raw spec does not convert to the
// declared plan, so the call is refused.  The program and the map of the spec
// come from their own mints, so the spec is the one thing refused.

#include <crucible/cntp/GossipMulticast.h>
#include <fixy/Ctx.h>
#include <foundation/effects/Ctx.h>

int main() {
    namespace cntp = crucible::cntp;
    namespace dataplane = crucible::cntp::dataplane;

    ::fixy::ColdInitCtx init{::foundation::effects::testing::init()};
    cntp::NicInterfaceName const iface = cntp::NicInterfaceName::from("eth0").expect("eth0 is an interface name");
    dataplane::XdpIfIndex const ifindex = dataplane::admit_xdp_ifindex(10u).expect("the index is positive");
    cntp::GossipMulticastSpec const raw{
        .program = dataplane::mint_xdp_program(init, iface, ifindex, dataplane::XdpProgramKind::GossipMulticast),
        .neighbor_map = dataplane::mint_bpf_map_spec<cntp::GossipTopicKey, cntp::GossipNeighborList<2>>(
            dataplane::BpfMapKind::LruHash, dataplane::admit_bpf_map_entries(2u).expect("the count is positive")),
    };
    auto const program = cntp::gossip_multicast_xdp_program(raw);
    return program.value().required_features.test(crucible::cog::NicFeature::XdpNative) ? 0 : 1;
}
