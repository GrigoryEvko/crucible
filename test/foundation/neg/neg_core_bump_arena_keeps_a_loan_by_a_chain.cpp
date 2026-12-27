// The tag of a node states that each region outlives it, and the tag of a region states
// that each kernel outlives it.  Both statements are true here, because no arena of a
// region exists.  The arena of the kernel ends first, so a loan of it in an arena of a
// node would dangle.  The order does not go on through the tag of a region, so make refuses
// the loan (statement of foundation/core/Life.h).  The object leaves the function as a
// position, which names no borrow.

#include <foundation/core/BumpArena.h>
#include <foundation/core/Quantity.h>
#include <foundation/core/Ref.h>
#include <foundation/effects/Effect.h>

#include <cstddef>

using Bytes = ::foundation::core::Quantity<::foundation::core::unit::Byte, std::size_t>;

struct[[= ::foundation::brand::arena_family_brand{}]] Kernel final {};
struct[[= ::foundation::brand::arena_family_brand{}]][[= ::foundation::brand::outlived_by<Kernel>{}]] Region final {};
struct[[= ::foundation::brand::arena_family_brand{}]][[= ::foundation::brand::outlived_by<Region>{}]] Node final {};

using Loan = ::foundation::core::Ref<int, Kernel>;

static ::foundation::core::ArenaPosition<Loan, Node> keep_loan(::foundation::effects::Alloc alloc,
                                                               ::foundation::core::BumpArena<Node>& nodes) {
    ::foundation::core::BumpArena<Kernel> kernels = ::foundation::core::mint_bump_arena<Kernel>(Bytes{4096});
    auto const kept = nodes.make<Loan>(alloc, kernels.make<int>(alloc, 7));
    return nodes.position_of(kept).expect("the arena made the object");
}

int main() {
    auto const alloc = ::foundation::effects::testing::test().alloc;
    ::foundation::core::BumpArena<Node> nodes = ::foundation::core::mint_bump_arena<Node>(Bytes{4096});
    auto const place = keep_loan(alloc, nodes);
    return **nodes.at(place).expect("the position is of this arena");
}
