// The compile-time checks of foundation/algebra/lattices/DurabilityLattice.h.

#include <foundation/algebra/lattices/DurabilityLattice.h>

namespace foundation::algebra::lattices {

namespace detail::durability_lattice_self_test {

static_assert(::foundation::reflect::enum_count<Lifetime> == 3,
              "Lifetime must hold exactly the three scopes PER_REQUEST, PER_PROGRAM and PER_FLEET.");

static_assert(verify_chain_lattice<DurabilityLattice>(),
              "DurabilityLattice: the chain order, the pinned grades or the reflected "
              "names diverged from the Lifetime enumerator list.");

static_assert(!UnboundedLattice<DurabilityLattice>);
static_assert(!Semiring<DurabilityLattice>);

static_assert(DurabilityLattice::bottom() == Lifetime::PER_REQUEST);
static_assert(DurabilityLattice::top() == Lifetime::PER_FLEET);

static_assert(DurabilityLattice::name() == "DurabilityLattice");
static_assert(DurabilityLattice::At<Lifetime::PER_REQUEST>::name() == "DurabilityLattice::At<PER_REQUEST>");
static_assert(DurabilityLattice::At<Lifetime::PER_FLEET>::name() == "DurabilityLattice::At<PER_FLEET>");
static_assert(DurabilityLattice::At<static_cast<Lifetime>(255)>::name() == "DurabilityLattice::At<?>");

static_assert(lifetime::PerRequestTier::scope == Lifetime::PER_REQUEST);
static_assert(lifetime::PerFleetTier::scope == Lifetime::PER_FLEET);

}  // namespace detail::durability_lattice_self_test

}  // namespace foundation::algebra::lattices
