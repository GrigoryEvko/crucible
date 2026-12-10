// A private map of a descriptor of a C library shows the writes of another
// process until this process writes the page, so the gate of
// mint_locked_mmap_foreign asks for the licence unchanged_file, as the gate of
// the foreign map of fixy/os/OwnedMmap.h does.

#include <fixy/os/LockedMmap.h>

#include <foundation/effects/Effect.h>

namespace eff = foundation::effects;
namespace perm = foundation::permissions;

namespace {
struct MappedRegion final {
    using permission_row = eff::Row<>;
};
using IoBlockCtx = eff::ExecCtx<eff::Test, eff::Row<eff::Effect::Test, eff::Effect::IO, eff::Effect::Block>>;
using ReadOnly = fixy::atom::mmap::with_prot<fixy::mmap::prot::ReadOnly>;
using Private = fixy::atom::mmap::with_share<fixy::mmap::share::Private>;
}  // namespace

int main() {
    IoBlockCtx ctx{eff::testing::test()};
    [[maybe_unused]] auto refused = fixy::mmap::mint_locked_mmap_foreign<ReadOnly, Private>(
        ctx, eff::testing::test().alloc, perm::mint_permission_root<MappedRegion>(), fixy::mmap::ForeignDescriptor{3},
        foundation::core::ByteCount{4096});
    return 0;
}
