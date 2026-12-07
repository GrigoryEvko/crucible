// The period of an event is a count of events (SamplePeriod of
// fixy/os/PerfEvent.h).  A plain number converts to no count, so a call cannot
// give the config of an event or a task id in its place.

#include <fixy/os/PerfEvent.h>

namespace eff = foundation::effects;
namespace perf = fixy::perf;

namespace {
using IoBlockCtx = eff::ExecCtx<eff::Test, eff::Row<eff::Effect::Test, eff::Effect::IO, eff::Effect::Block>>;
}  // namespace

int main() {
    IoBlockCtx ctx{eff::testing::test()};
    perf::Event const migrations = perf::software_event(perf::SoftwareEvent::cpu_migrations);
    [[maybe_unused]] auto event = perf::mint_perf_event(ctx, migrations, 1000, fixy::process::current_process(ctx));
    return 0;
}
