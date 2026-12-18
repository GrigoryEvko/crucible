// A lease is the one name of its node, so a copy of a lease does not compile:
// two pushes of one node would break the links of the queue.

#include <foundation/core/IntrusiveMpscQueue.h>

namespace {

struct Node {
    ::foundation::core::MpscLink<Node> link{};
};

}  // namespace

int main() {
    Node node{};
    ::foundation::core::NodeLease<Node, &Node::link> lease =
        ::foundation::core::mint_node_lease<Node, &Node::link>(::foundation::core::detail::NodeLeaseKey{}, node);
    ::foundation::core::NodeLease<Node, &Node::link> second = lease;
    static_cast<decltype(lease)&&>(lease).end("the test ends the lease");
    static_cast<decltype(second)&&>(second).end("the test ends the copy");
    return 0;
}
