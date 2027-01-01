// mint_range_snapshot refuses an address and a size.  They prove no object that
// stays, and they name no right that a first snapshot of the range could hold.

#include <fixy/Ctx.h>
#include <fixy/os/RangeSnapshot.h>

namespace {

[[maybe_unused]] void attempt(fixy::TestRunnerCtx const& ctx, fixy::snapshot::PageRange range) {
    [[maybe_unused]] auto refused = fixy::snapshot::mint_range_snapshot(ctx, range);
}

}  // namespace

int main() { return 0; }
