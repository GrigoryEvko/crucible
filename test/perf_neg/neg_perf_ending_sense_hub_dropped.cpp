// An EndingSenseHub owns a thread that closes a hub, and only wait() takes it.  The end of the
// scope of an end would wait for the thread at a line that does not show it, so the rule
// must-consume refuses it.

#include <crucible/perf/SenseHubStart.h>
#include <fixy/Ctx.h>
#include <foundation/os/RootSet.h>

#include <utility>

bool drop_an_end(fixy::InitLoadCtx const& ctx, foundation::os::RootSetRef const& roots) noexcept;

bool drop_an_end(fixy::InitLoadCtx const& ctx, foundation::os::RootSetRef const& roots) noexcept {
    auto ending =
        crucible::perf::start_sense_hub(ctx, roots).map([](crucible::perf::StartingSenseHub starting) noexcept {
            return std::move(starting).end();
        });
    return ending.is_some();
}

int main() { return 0; }
