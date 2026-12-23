// A BPF map has only shared maps.  Its programs write the same pages, and the
// kernel refuses a private map, so the gate of the region door refuses the
// share Private.  Nothing here is ever run.

#include <fixy/os/Bpf.h>
#include <fixy/os/OwnedMmap.h>
#include <foundation/permissions/Permission.h>

#include <type_traits>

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
    auto const owner = foundation::permissions::mint_permission_root<Region>();
    using Brand = std::remove_cvref_t<decltype(owner)>::brand_type;
    using PrivateRegion = fixy::OwnedMmap<Region, fixy::mmap::prot::ReadOnly, fixy::mmap::share::Private, Brand>;
    bpf::UntypedMapHandle const map{};
    [[maybe_unused]] auto refused =
        PrivateRegion::mint_region(ctx, owner, map.ref(), foundation::core::ByteCount{4096}, fixy::fs::FileOffset{0});
    return 0;
}
