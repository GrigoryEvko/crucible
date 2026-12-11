// A frozen map only reads, so its view holds const elements.  A view of
// elements that a store can change is refused.

#include <fixy/os/Fs.h>
#include <fixy/os/Mmap.h>

#include <cstddef>

namespace eff = foundation::effects;
namespace fs = fixy::fs;

namespace {
struct ImmutableRegion final {
    using permission_row = eff::Row<>;
};
// Admits IO and Block: the row of a mapping.
using IoBlockCtx = eff::Ctx<eff::Test, eff::Row<eff::Effect::Test, eff::Effect::IO, eff::Effect::Block>>;
}  // namespace

int main() {
    IoBlockCtx ctx{eff::testing::test()};
    auto const owner = foundation::permissions::mint_permission_root<ImmutableRegion>();
    fs::ImmutableMemory const memory{};
    auto mapping = fixy::mmap::mint_frozen_map(ctx, owner, memory.ref(), foundation::core::ByteCount{4096})
                       .expect("a frozen map")
                       .consume();
    [[maybe_unused]] auto refused = mapping.view<std::byte>();
    return 0;
}
