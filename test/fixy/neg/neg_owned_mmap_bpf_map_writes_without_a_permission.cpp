// A region of a BPF map takes no permission only when it reads alone.  A region
// that writes gives this process a write, so it takes the permission of its tag.
// Nothing here is ever run.

#include <fixy/os/Bpf.h>
#include <fixy/os/OwnedMmap.h>

namespace eff = foundation::effects;
namespace bpf = fixy::bpf;

namespace {
struct Region final {
    using permission_row = eff::Row<>;
};
using IoBlockCtx = eff::Ctx<eff::Test, eff::Row<eff::Effect::Test, eff::Effect::IO, eff::Effect::Block>>;
}  // namespace

int main() {
    IoBlockCtx const ctx{eff::testing::test()};
    using WrittenRegion =
        fixy::OwnedMmap<Region, fixy::mmap::prot::ReadWrite, fixy::mmap::share::Shared, fixy::mmap::KernelWritten>;
    bpf::UntypedMapHandle const map{};
    [[maybe_unused]] auto refused =
        WrittenRegion::mint_region(ctx, map.ref(), foundation::core::ByteCount{4096}, fixy::fs::FileOffset{0});
    return 0;
}
