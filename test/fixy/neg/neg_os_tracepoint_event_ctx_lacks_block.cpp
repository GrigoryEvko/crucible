// mint_tracepoint_event opens an event with perf_event_open, whose row holds IO
// and Block.  This context holds IO and no Block, so the mint refuses it at the
// row clause of its gate.  Nothing here is ever run.

#include <fixy/os/PerfEvent.h>

namespace eff = foundation::effects;
namespace perf = fixy::perf;

namespace {
using IoOnlyCtx = eff::Ctx<eff::Init, eff::Row<eff::Effect::Init, eff::Effect::IO>>;
}  // namespace

int main() {
    IoOnlyCtx ctx{eff::testing::init()};
    [[maybe_unused]] auto event = perf::mint_tracepoint_event(ctx, perf::TracepointId{1});
    return 0;
}
