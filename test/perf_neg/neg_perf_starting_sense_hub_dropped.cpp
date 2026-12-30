// A StartingSenseHub owns a thread that attaches programs, and only wait() and end() take it.
// The end of the scope of a start would wait for the thread at a line that does not show it, so
// the rule must-consume refuses it.

#include <crucible/perf/SenseHubStart.h>
#include <fixy/Ctx.h>
#include <foundation/os/RootSet.h>

bool drop_a_start(fixy::InitLoadCtx const& ctx, foundation::os::RootSetRef const& roots) noexcept;

bool drop_a_start(fixy::InitLoadCtx const& ctx, foundation::os::RootSetRef const& roots) noexcept {
    auto started = crucible::perf::start_sense_hub(ctx, roots);
    return started.is_some();
}

int main() { return 0; }
