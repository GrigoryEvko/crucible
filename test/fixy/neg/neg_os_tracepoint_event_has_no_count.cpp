// The event of a tracepoint names one CPU, so its count is no count of the
// tracepoint.  Its handle holds no right to read, and read_timed_count refuses
// the borrow.  The context admits the read.  Nothing here is ever run.

#include <fixy/os/PerfEvent.h>

namespace eff = foundation::effects;
namespace perf = fixy::perf;

namespace {
using IoBlockCtx = eff::Ctx<eff::Test, eff::Row<eff::Effect::Test, eff::Effect::IO, eff::Effect::Block>>;
}  // namespace

int main() {
    IoBlockCtx ctx{eff::testing::test()};
    perf::TracepointEventHandle const event{};
    [[maybe_unused]] auto count = perf::read_timed_count(ctx, event.ref());
    return 0;
}
