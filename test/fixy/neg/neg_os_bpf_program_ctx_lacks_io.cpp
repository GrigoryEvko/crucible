// mint_bpf_program needs a context that admits IO as well as Block.  This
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
    foundation::core::FixedText<4096> log{};
    bpf::ProgramShape const shape{.type = bpf::ProgramType::syscall, .license = "GPL", .name = "fixture"};
    [[maybe_unused]] auto program = bpf::mint_bpf_program(ctx, shape, log);
    return 0;
}
