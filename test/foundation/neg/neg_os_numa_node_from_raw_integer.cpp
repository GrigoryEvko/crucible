// Negative-compile test.  This file must fail to compile.
//
// A node is no integer.  A number becomes a node only through the checked
// decode NumaNodeId::check, an Index or a constant, so no number past the
// count of the nodes becomes a node.
//
// Expected diagnostic: the constructor from a word is private.

#include <foundation/os/NumaNode.h>

int main() {
    foundation::os::NumaNodeId const node{3U};
    return static_cast<int>(node.raw());
}
