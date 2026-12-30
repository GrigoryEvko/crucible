// mint_bpf_functions_link needs a context that admits Block as well as IO.
// This context holds IO and no Block, so the mint refuses it at the row clause
// of its gate.  The program is the empty handle, because nothing here is ever
// run.

#include <fixy/os/Bpf.h>

namespace eff = foundation::effects;
namespace bpf = fixy::bpf;

namespace {
using IoOnlyCtx = eff::Ctx<eff::Init, eff::Row<eff::Effect::Init, eff::Effect::IO>>;
}  // namespace

int main() {
    IoOnlyCtx ctx{eff::testing::init()};
    bpf::ProgramHandle const program{};
    [[maybe_unused]] auto link = bpf::mint_bpf_functions_link(ctx, program.ref(), bpf::FunctionSide::entry, {});
    return 0;
}
