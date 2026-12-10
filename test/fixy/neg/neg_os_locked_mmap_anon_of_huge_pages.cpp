// A LockedMmap holds no page of hugetlb.  The discard of a private page of
// hugetlb can give its reserve to another map, so the next read can raise
// SIGBUS on Linux 5.18 or later, and a pool with surplus pages keeps that true
// on 7.2.  The anonymous mint refuses the share HugeTLB in its pack.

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
using WriteCopy = fixy::atom::mmap::with_prot<fixy::mmap::prot::WriteCopy>;
using Anonymous = fixy::atom::mmap::with_share<fixy::mmap::share::Anonymous>;
using HugePages = fixy::atom::mmap::with_share<fixy::mmap::share::HugeTLB>;

}  // namespace

int main() {
    MapCtx ctx{eff::testing::test()};
    [[maybe_unused]] auto refused = fixy::mmap::mint_locked_mmap_anon<WriteCopy, Anonymous, HugePages>(
        ctx, eff::testing::test().alloc, perm::mint_permission_root<HugeRegion>(), fixy::ByteCount{2097152});
    return 0;
}
