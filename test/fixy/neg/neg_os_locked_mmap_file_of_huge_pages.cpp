// A LockedMmap holds no page of hugetlb, also in a shared map of a file.  The
// discard of a page of hugetlb can give its reserve to another map, so the
// next read can raise SIGBUS on Linux 5.18 or later, and a pool with surplus
// pages keeps that true on 7.2.  The file mint refuses the share HugeTLB in
// its pack.

#include <fixy/os/Fs.h>
#include <fixy/os/LockedMmap.h>

#include <foundation/effects/Effect.h>
#include <foundation/permissions/Permission.h>

namespace eff = foundation::effects;
namespace perm = foundation::permissions;

namespace {

struct HugeRegion final {
    using permission_row = eff::Row<>;
};
using MapCtx = eff::ExecCtx<eff::Test, eff::Row<eff::Effect::Test, eff::Effect::Alloc, eff::Effect::IO,
                                                eff::Effect::Block, eff::Effect::Nondet>>;
using ReadWrite = fixy::atom::mmap::with_prot<fixy::mmap::prot::ReadWrite>;
using Shared = fixy::atom::mmap::with_share<fixy::mmap::share::Shared>;
using HugePages = fixy::atom::mmap::with_share<fixy::mmap::share::HugeTLB>;

}  // namespace

int main() {
    MapCtx ctx{eff::testing::test()};
    fixy::fs::SealedMemory const memory{};
    [[maybe_unused]] auto refused = fixy::mmap::mint_locked_mmap<ReadWrite, Shared, HugePages>(
        ctx, eff::testing::test().alloc, perm::mint_permission_root<HugeRegion>(), memory.ref(),
        fixy::ByteCount{2097152});
    return 0;
}
