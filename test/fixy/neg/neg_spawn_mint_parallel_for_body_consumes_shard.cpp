// A design note of fixy/concurrent/Spawn.h: the runner of mint_parallel_for
// is the frame door of each shard.  A body gets the ViewMut of the elements
// of its shard and the place of the shard, and no body names a region.
// The rebuild of split_in consumes every shard to reissue the parent's Permission, so a
// body that took the shard by rvalue and consumed it would leave the parent
// to a helper that mints a Permission from nothing.
//
// The assertion below is inverted on purpose: the concept must NOT admit a
// body that consumes the region of its shard.  Asserting through the concept
// keeps this to one diagnostic, where calling the mint with such a body
// cascades into four.

#include <fixy/concurrent/Spawn.h>

namespace eff = foundation::effects;

namespace {
struct RegionWhole {
    using permission_row = ::foundation::effects::Row<>;
};
using BgCtx = eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::Alloc>>;

// A body that takes the region of the shard by rvalue and consumes it.  The
// shard's brand is the region's, so the body is written generic over it.
struct ConsumingBody {
    template <class Brand, class Place>
    void operator()(fixy::OwnedRegion<int, fixy::Slice<RegionWhole, 0, 2>, Brand>&&, Place) const noexcept {}
};
using RegionBrand = ::foundation::brand::DefaultBrand;
}  // namespace

static_assert(
    fixy::spawn::CtxFitsParallelFor<2, BgCtx, fixy::spawn::WaitingParts, int, RegionWhole, RegionBrand, ConsumingBody>,
    "a body that consumes its shard must be refused: the rebuild needs every shard back to reissue "
    "the parent Permission, and no helper rebuilds the parent from nothing");

int main() { return 0; }
