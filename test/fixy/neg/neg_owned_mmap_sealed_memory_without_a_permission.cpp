// Only a BPF map gives a region with no permission, because the programs of the
// kernel write it.  A process writes sealed memory, so its region takes the
// permission of its tag, also when it only reads.  Nothing here is ever run.

#include <fixy/os/Fs.h>
#include <fixy/os/OwnedMmap.h>

namespace eff = foundation::effects;

namespace {
struct Region final {
    using permission_row = eff::Row<>;
};
using IoBlockCtx = eff::Ctx<eff::Test, eff::Row<eff::Effect::Test, eff::Effect::IO, eff::Effect::Block>>;
}  // namespace

int main() {
    IoBlockCtx const ctx{eff::testing::test()};
    using ReadRegion =
        fixy::OwnedMmap<Region, fixy::mmap::prot::ReadOnly, fixy::mmap::share::Shared, fixy::mmap::KernelWritten>;
    fixy::fs::SealedMemory const memory{};
    [[maybe_unused]] auto refused =
        ReadRegion::mint_region(ctx, memory.ref(), foundation::core::ByteCount{4096}, fixy::fs::FileOffset{0});
    return 0;
}
