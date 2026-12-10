// A LockedMmap holds no share Locked.  The kernel refuses MADV_DONTNEED on a
// map with VM_LOCKED that is not hugetlb, so each release of the lock would
// give einval and drop no page.  The anonymous mint refuses the share Locked
// in its pack.

#include <fixy/os/LockedMmap.h>

#include <foundation/effects/Effect.h>
#include <foundation/permissions/Permission.h>

namespace eff = foundation::effects;
namespace perm = foundation::permissions;

namespace {

struct LockedRegion final {
    using permission_row = eff::Row<>;
};
using MapCtx = eff::ExecCtx<eff::Test, eff::Row<eff::Effect::Test, eff::Effect::Alloc, eff::Effect::IO,
                                                eff::Effect::Block, eff::Effect::Nondet>>;
using WriteCopy = fixy::atom::mmap::with_prot<fixy::mmap::prot::WriteCopy>;
using Anonymous = fixy::atom::mmap::with_share<fixy::mmap::share::Anonymous>;
using KeptInMemory = fixy::atom::mmap::with_share<fixy::mmap::share::Locked>;

}  // namespace

int main() {
    MapCtx ctx{eff::testing::test()};
    [[maybe_unused]] auto refused = fixy::mmap::mint_locked_mmap_anon<WriteCopy, Anonymous, KeptInMemory>(
        ctx, eff::testing::test().alloc, perm::mint_permission_root<LockedRegion>(), fixy::ByteCount{4096});
    return 0;
}
