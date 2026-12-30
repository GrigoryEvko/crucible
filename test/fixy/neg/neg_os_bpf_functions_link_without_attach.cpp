// mint_bpf_functions_link takes a borrow of a program that holds the right
// attach.  A borrow restricted to no right cannot attach the program, so the
// mint refuses it at the rights clause of its gate.  The context admits the
// call.  Nothing here is ever run.

#include <fixy/os/Bpf.h>

namespace eff = foundation::effects;
namespace bpf = fixy::bpf;

namespace {
using IoBlockCtx = eff::Ctx<eff::Test, eff::Row<eff::Effect::Test, eff::Effect::IO, eff::Effect::Block>>;
}  // namespace

int main() {
    IoBlockCtx ctx{eff::testing::test()};
    bpf::ProgramHandle const program{};
    [[maybe_unused]] auto link = bpf::mint_bpf_functions_link(ctx, program.ref().restrict<fixy::os::RightSet::none>(),
                                                              bpf::FunctionSide::entry, {});
    return 0;
}
