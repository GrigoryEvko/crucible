// mint_bpf_program refuses a log of fewer than kMinimumLogBytes characters,
// because the verifier refuses a smaller buffer for a log of the level 1 with
// einval.  The context admits the call, so the refusal is the clause of the
// log.  Nothing here is ever run.

#include <fixy/os/Bpf.h>

namespace eff = foundation::effects;
namespace bpf = fixy::bpf;

namespace {
using IoBlockCtx = eff::Ctx<eff::Test, eff::Row<eff::Effect::Test, eff::Effect::IO, eff::Effect::Block>>;
}  // namespace

int main() {
    IoBlockCtx ctx{eff::testing::test()};
    foundation::core::FixedText<127> log{};
    bpf::ProgramShape const shape{.type = bpf::ProgramType::syscall, .license = "GPL", .name = "fixture"};
    [[maybe_unused]] auto program = bpf::mint_bpf_program(ctx, shape, log);
    return 0;
}
