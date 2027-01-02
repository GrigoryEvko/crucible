// The take of a first block with huge pages can wait for a compaction of the
// kernel.  A context whose row has no Block gives no such tag, so a body of it
// cannot take the block.

#include <foundation/core/BumpArena.h>
#include <foundation/effects/Ctx.h>

#include <cstddef>

namespace {

namespace fe = ::foundation::effects;

struct[[= ::foundation::brand::arena_family_brand{}]] Family final {};

// A background context that can allocate and that cannot wait.
using BuildCtx = fe::Ctx<fe::Bg, fe::Row<fe::Effect::Bg, fe::Effect::Alloc>>;

// The allocation capability comes from the context of the test, so the one
// refusal is the refusal of the tag Block.
[[nodiscard]] std::size_t open_region(BuildCtx const& ctx) noexcept {
    auto arena = ::foundation::core::mint_bump_arena<Family>(::foundation::core::ByteCount{std::size_t{4096}});
    static_cast<void>(arena.try_take_block(fe::testing::test().alloc, fe::extract_bare_from_ctx<fe::Effect::Block>(ctx),
                                           ::foundation::core::ByteCount{std::size_t{4096}}));
    return arena.retained_bytes();
}

}  // namespace

int main() {
    BuildCtx const ctx{fe::testing::bg()};
    return static_cast<int>(open_region(ctx));
}
