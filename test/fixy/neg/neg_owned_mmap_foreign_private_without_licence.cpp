// A private map of a descriptor of a C library shows the writes of another
// process to the file or the shared memory that the descriptor names, so the
// foreign door needs the licence unchanged_file, as the map of a regular file
// does (the private map of a file of fixy/os/OwnedMmap.h).

#include <fixy/os/OwnedMmap.h>
#include <foundation/permissions/Permission.h>

#include <type_traits>

namespace eff = foundation::effects;

namespace {
struct Region final {
    using permission_row = eff::Row<>;
};
using IoBlockCtx = eff::ExecCtx<eff::Test, eff::Row<eff::Effect::Test, eff::Effect::IO, eff::Effect::Block>>;
}  // namespace

int main() {
    IoBlockCtx const ctx{eff::testing::test()};
    auto const owner = foundation::permissions::mint_permission_root<Region>();
    using Brand = std::remove_cvref_t<decltype(owner)>::brand_type;
    using PrivateRegion = fixy::OwnedMmap<Region, fixy::mmap::prot::ReadOnly, fixy::mmap::share::Private, Brand>;
    [[maybe_unused]] auto refused =
        PrivateRegion::map_foreign_region(ctx, owner, fixy::mmap::ForeignDescriptor{3}, 4096, fixy::fs::FileOffset{0});
    return 0;
}
