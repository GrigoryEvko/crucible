// mint_tracepoint_event opens an event with perf_event_open, whose row holds IO
// and Block.  This context holds Block and no IO, so the mint refuses it at the
// row clause of its gate.  Nothing here is ever run.

#include <fixy/os/PerfEvent.h>

namespace eff = foundation::effects;
namespace perf = fixy::perf;

namespace {
using BlockOnlyCtx = eff::Ctx<eff::Test, eff::Row<eff::Effect::Test, eff::Effect::Block>>;
}  // namespace

int main() {
    BlockOnlyCtx ctx{eff::testing::test()};
    [[maybe_unused]] auto event = perf::mint_tracepoint_event(ctx, perf::TracepointId{1});
    return 0;
}
