// Negative-compile test.  This file must fail to compile.
//
// mint_hardening refuses a context whose effect row lacks Init.  The row
// of the background drain context is Bg and Alloc.  The hardening system
// calls (sched_setaffinity, mlock2, madvise, prctl) change process-wide
// state, which is start-up work, so a drain context must not reach them.

#include <crucible/warden/Hardening.h>

int main() {
    crucible::warden::Policy p{};
    ::fixy::BgDrainCtx const bg{::foundation::effects::testing::bg()};
    ::fixy::InitLoadCtx const startup{::foundation::effects::testing::init()};
    ::fixy::topology::Topology const host = ::fixy::topology::Topology::load(startup);
    crucible::warden::TopologyRef const topology = ::fixy::erase_brand(::fixy::to(host));
    auto applied = crucible::warden::mint_hardening(bg, topology, p);
    (void)applied;
    return 0;
}
