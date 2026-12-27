// Negative compile test.  This file must fail to compile.
//
// The masks of a stage get the CPUs of the node first and the CPUs of its L3 group
// second.  The stage would then begin on the whole node.  The CPUs of a node have a
// type of their own, so the wrong order does not compile.
//
// Expected diagnostic: no conversion of the CPUs of a node to a word of a mask, and
// none of a mask to the word after it.

#include <fixy/concurrent/StageCpus.h>

#include <foundation/algebra/lattices/AffinityLattice.h>

namespace {

using ::foundation::algebra::lattices::AffinityMask;

constexpr AffinityMask kGroup = AffinityMask::range(0, 3);
constexpr fixy::concurrent::NodeCpus kNode{AffinityMask::range(0, 7)};
constexpr fixy::concurrent::StageMasks kSwapped{kNode, kGroup};

}  // namespace

int main() { return kSwapped.keep().is_empty() ? 1 : 0; }
