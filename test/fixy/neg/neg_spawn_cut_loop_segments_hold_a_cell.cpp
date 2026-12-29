// Negative compile test.  This file must fail to compile.
//
// Each part of some segments reads the whole run of the elements, and an element holds a
// counter of its reads.  So a range on independent parts can wait there for a later range.
// The same loop on waiting ranges runs in test_sibling_waits_end.

#include "../pool_host_rig.h"
#include "../sibling_wait_rig.h"

int main() {
    ::fixy::Box<pool_host_rig::Host> const host = pool_host_rig::mint_host();
    return sibling_wait_rig::wait_through_the_segments(::fixy::spawn::independent_parts(*host)) ? 0 : 1;
}
