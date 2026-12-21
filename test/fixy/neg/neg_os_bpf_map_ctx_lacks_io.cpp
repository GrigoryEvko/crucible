// mint_bpf_map needs a context that admits IO as well as Block, as each mint
// of the bpf door does.  This context owns Block and not IO, so the mint
// refuses it at the row clause of its gate.  Nothing here is ever run.

#include <fixy/os/Bpf.h>

#include <cstdint>

namespace eff = foundation::effects;
namespace bpf = fixy::bpf;

namespace {
using BlockOnlyCtx = eff::Ctx<eff::Test, eff::Row<eff::Effect::Test, eff::Effect::Block>>;
}  // namespace

int main() {
    BlockOnlyCtx ctx{eff::testing::test()};
    bpf::MapShape const shape{.type = bpf::MapType::array, .entries = bpf::EntryCount{1}, .name = "fixture"};
    [[maybe_unused]] auto map = bpf::mint_bpf_map<std::uint32_t, std::uint64_t>(ctx, shape);
    return 0;
}
