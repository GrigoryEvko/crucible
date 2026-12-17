// The compile-time checks of foundation/algebra/lattices/PageBackingLattice.h.

#include <foundation/algebra/lattices/PageBackingLattice.h>

#include <utility>

namespace foundation::algebra::lattices {

namespace detail::page_backing_lattice_self_test {

static_assert(::foundation::reflect::enum_count<PageBackingTag> == 2,
              "PageBackingTag diverged from {Base, Huge}.  A third backing needs a place in the chain.");

// The chain compares the underlying values, so the values are the order.
static_assert(std::to_underlying(PageBackingTag::Base) == 0 && std::to_underlying(PageBackingTag::Huge) == 1);

static_assert(verify_chain_lattice<PageBackingLattice>(),
              "PageBackingLattice: the chain order, the pinned grades or the reflected names diverged from the "
              "PageBackingTag enumerator list.");

static_assert(!UnboundedLattice<PageBackingLattice>);
static_assert(!Semiring<PageBackingLattice>);

// Base pages are the bottom: each region claims them.  Huge pages are the
// top, and a consumer of base pages takes them.
static_assert(PageBackingLattice::bottom() == PageBackingTag::Base);
static_assert(PageBackingLattice::top() == PageBackingTag::Huge);
static_assert(PageBackingLattice::leq(PageBackingTag::Base, PageBackingTag::Huge));
static_assert(!PageBackingLattice::leq(PageBackingTag::Huge, PageBackingTag::Base));
static_assert(PageBackingLattice::join(PageBackingTag::Base, PageBackingTag::Huge) == PageBackingTag::Huge);
static_assert(PageBackingLattice::meet(PageBackingTag::Base, PageBackingTag::Huge) == PageBackingTag::Base);

static_assert(PageBackingLattice::name() == "PageBackingLattice");
static_assert(page_backing_tag::BasePages::name() == "PageBackingLattice::At<Base>");
static_assert(page_backing_tag::HugePages::name() == "PageBackingLattice::At<Huge>");
static_assert(page_backing_tag::HugePages::tag == PageBackingTag::Huge);

}  // namespace detail::page_backing_lattice_self_test

}  // namespace foundation::algebra::lattices
