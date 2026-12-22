// attach_bpf_program changes the event, so the borrow of the event holds the
// right ioctl_perf.  A borrow restricted to the read of the count cannot take a
// program, and the door refuses it at the rights clause of its gate.  The
// context admits the call.  Nothing here is ever run.

#include <fixy/os/Bpf.h>
#include <fixy/os/PerfEvent.h>

namespace eff = foundation::effects;
namespace bpf = fixy::bpf;

namespace {
using IoBlockCtx = eff::Ctx<eff::Test, eff::Row<eff::Effect::Test, eff::Effect::IO, eff::Effect::Block>>;
}  // namespace

int main() {
    IoBlockCtx ctx{eff::testing::test()};
    bpf::ProgramHandle const program{};
    fixy::perf::PerfEventHandle const event{};
    [[maybe_unused]] auto attached =
        bpf::attach_bpf_program(ctx, program.ref(), event.ref().restrict<fixy::os::RightSet::read>());
    return 0;
}
