// A refused policy gives the region of the caller back with its error
// (RefusedPlacement of fixy/os/NumaPlacement.h).  An arm that takes the error
// alone does not name the region, so it takes no refusal.
//
// The region and the mask are taken by reference, so nothing here maps memory.

#include <fixy/os/NumaPlacement.h>

namespace eff = foundation::effects;

namespace {
struct Region final {};
struct RegionBrand final {};
using AnonRegion = fixy::NumaBindableRegion<Region, fixy::mmap::prot::WriteCopy, RegionBrand>;
using IoBlockCtx = eff::Ctx<eff::Test, eff::Row<eff::Effect::Test, eff::Effect::IO, eff::Effect::Block>>;

[[maybe_unused]] bool is_placed(IoBlockCtx const& ctx, fixy::Linear<AnonRegion>&& region,
                                fixy::NumaNodeSet const& nodes) {
    return fixy::numa::mint_numa_policy<fixy::NumaPolicy::interleave>(ctx, std::move(region), nodes)
        .match(
            [](auto placement) noexcept {
                drop(std::move(placement).consume());
                return true;
            },
            [](foundation::os::Errno) noexcept { return false; });
}
}  // namespace

int main() { return 0; }
