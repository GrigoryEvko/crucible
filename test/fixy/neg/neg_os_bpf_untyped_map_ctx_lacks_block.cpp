// mint_untyped_bpf_map needs a context that admits Block as well as IO.  This
// context holds IO and no Block, so the mint refuses it at the row clause of
// its gate.  Nothing here is ever run.

#include <fixy/os/Bpf.h>

namespace eff = foundation::effects;
namespace bpf = fixy::bpf;

namespace {
using IoOnlyCtx = eff::Ctx<eff::Init, eff::Row<eff::Effect::Init, eff::Effect::IO>>;
}  // namespace

int main() {
    IoOnlyCtx ctx{eff::testing::init()};
    bpf::UntypedMapShape const shape{.type = bpf::UntypedMapType::array,
                                     .entries = bpf::EntryCount{1},
                                     .name = "fixture",
                                     .key_bytes = foundation::core::ByteCount{4},
                                     .value_bytes = foundation::core::ByteCount{8}};
    [[maybe_unused]] auto map = bpf::mint_untyped_bpf_map(ctx, shape);
    return 0;
}
