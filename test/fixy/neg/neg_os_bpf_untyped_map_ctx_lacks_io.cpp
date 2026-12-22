// mint_untyped_bpf_map needs a context that admits IO as well as Block.  This
// context owns Block and not IO, so the mint refuses it at the row clause of
// its gate.  Nothing here is ever run.

#include <fixy/os/Bpf.h>

namespace eff = foundation::effects;
namespace bpf = fixy::bpf;

namespace {
using BlockOnlyCtx = eff::Ctx<eff::Test, eff::Row<eff::Effect::Test, eff::Effect::Block>>;
}  // namespace

int main() {
    BlockOnlyCtx ctx{eff::testing::test()};
    bpf::UntypedMapShape const shape{.type = bpf::UntypedMapType::array,
                                     .entries = bpf::EntryCount{1},
                                     .name = "fixture",
                                     .key_bytes = foundation::core::ByteCount{4},
                                     .value_bytes = foundation::core::ByteCount{8}};
    [[maybe_unused]] auto map = bpf::mint_untyped_bpf_map(ctx, shape);
    return 0;
}
