#pragma once

// Chain over the backing of the pages of a region: pages of the base size,
// or a huge page for each 2 MiB unit.  Base is the bottom and Huge is the
// top.  A region on huge pages is the stronger claim, so leq(weak, strong)
// reads "a consumer that takes base pages accepts huge pages".  join takes
// the region with huge pages, and meet the region with base pages.
//
// Huge is a measured fact, not a hint: an advice of huge pages gives no
// huge page when the host has none free.  So the band of fixy/Bands.h mints
// Huge only with a key.  The grant of the key belongs to a door that reads
// the census of the span, the census of foundation/os/PageSource.h.  The
// tier HugePage of AllocClassLattice names the strategy of a mapping with a
// hint, and it claims no backing.
//
// The Tag suffix keeps the name of the enum clear of the band that carries
// it.

#include <foundation/algebra/ClaimOrientation.h>
#include <foundation/algebra/Lattice.h>
#include <foundation/algebra/lattices/ChainLattice.h>
#include <foundation/reflect/EnumName.h>

#include <cstdint>

namespace foundation::algebra::lattices {

enum class PageBackingTag : std::uint8_t {
    Base = 0,  // pages of the base size of the host
    Huge = 1,  // a huge page maps each 2 MiB unit, as a census measured
};

// A region on huge pages is the stronger claim.
struct PageBackingLattice : EnumChainLattice<PageBackingLattice, PageBackingTag, ClaimOrientation::stronger_is_higher> {
    template <PageBackingTag T>
    struct At : PinnedAt<PageBackingLattice, T> {
        static constexpr PageBackingTag tag = T;
    };
};

namespace page_backing_tag {
using BasePages = PageBackingLattice::At<PageBackingTag::Base>;
using HugePages = PageBackingLattice::At<PageBackingTag::Huge>;
}  // namespace page_backing_tag

}  // namespace foundation::algebra::lattices
