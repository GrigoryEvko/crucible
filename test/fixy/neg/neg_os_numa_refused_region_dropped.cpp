// A refused placement gives the region of the caller back (RefusedPlacement of
// fixy/os/NumaPlacement.h).  This caller reads only that the mint refused, so
// the pages and the data of the region would end in silence.
//
// The region is taken by reference, so nothing here maps memory.

#include <fixy/os/NumaPlacement.h>

namespace eff = foundation::effects;

namespace {
struct Region final {};
struct RegionBrand final {};
using AnonRegion = fixy::NumaBindableRegion<Region, fixy::mmap::prot::WriteCopy, RegionBrand>;
using IoBlockCtx = eff::Ctx<eff::Test, eff::Row<eff::Effect::Test, eff::Effect::IO, eff::Effect::Block>>;

[[maybe_unused]] bool is_placed(IoBlockCtx const& ctx, fixy::Linear<AnonRegion>&& region) {
    auto const placed = fixy::numa::mint_numa_placement(ctx, std::move(region), fixy::NumaNodeId::constant<0>());
    return placed.is_ok();
}
}  // namespace

int main() { return 0; }
