// attach_bpf_program is an ioctl of the event, and the row of the ioctl syscall
// atom holds IO and Block.  This context holds IO and no Block, so the door
// refuses it at the row clause of its gate.  Nothing here is ever run.

#include <fixy/os/Bpf.h>
#include <fixy/os/PerfEvent.h>

namespace eff = foundation::effects;
namespace bpf = fixy::bpf;

namespace {
using IoOnlyCtx = eff::Ctx<eff::Init, eff::Row<eff::Effect::Init, eff::Effect::IO>>;
}  // namespace

int main() {
    IoOnlyCtx ctx{eff::testing::init()};
    bpf::ProgramHandle const program{};
    fixy::perf::TracepointEventHandle const event{};
    [[maybe_unused]] auto attached = bpf::attach_bpf_program(ctx, program.ref(), event.ref());
    return 0;
}
