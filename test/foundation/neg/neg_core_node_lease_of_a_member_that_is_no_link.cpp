// The link of a lease is the MpscLink member of its node, so a mint with a
// member of another type does not compile (QueueNode).

#include <foundation/core/IntrusiveMpscQueue.h>

namespace {

struct Node {
    ::foundation::core::MpscLink<Node> link{};
    int value = 0;
};

}  // namespace

int main() {
    Node node{};
    ::foundation::core::mint_node_lease<Node, &Node::value>(::foundation::core::detail::NodeLeaseKey{}, node)
        .end("the test ends the lease");
    return 0;
}
