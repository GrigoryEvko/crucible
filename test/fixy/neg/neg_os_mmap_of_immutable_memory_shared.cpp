// A map of a frozen kind has the share Frozen and no other share.  A map of
// the share Shared gives a SharedView, which states that a writer can exist,
// so the gate refuses it for immutable memory.  The frozen map gives the
// plain View.

#include <fixy/os/Fs.h>
#include <fixy/os/Mmap.h>

namespace eff = foundation::effects;
namespace fs = fixy::fs;

namespace {
struct ImmutableRegion final {
    using permission_row = eff::Row<>;
};
// Admits IO and Block: the row of a mapping.
using IoBlockCtx = eff::Ctx<eff::Test, eff::Row<eff::Effect::Test, eff::Effect::IO, eff::Effect::Block>>;
using ReadOnly = fixy::atom::mmap::with_prot<fixy::mmap::prot::ReadOnly>;
using Shared = fixy::atom::mmap::with_share<fixy::mmap::share::Shared>;
}  // namespace

int main() {
    IoBlockCtx ctx{eff::testing::test()};
    auto const owner = foundation::permissions::mint_permission_root<ImmutableRegion>();
    fs::ImmutableMemory const memory{};
    [[maybe_unused]] auto refused =
        fixy::mmap::mint_mmap<ReadOnly, Shared>(ctx, owner, memory.ref(), foundation::core::ByteCount{4096});
    return 0;
}
