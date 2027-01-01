// A second snapshot of a range needs the right that the first one holds.  The code
// keeps the right for the second mint and gives a copy to the first one.

#include <fixy/Ctx.h>
#include <fixy/os/RangeSnapshot.h>

#include <utility>

namespace {

[[maybe_unused]] void attempt(fixy::TestRunnerCtx const& ctx, fixy::snapshot::RangeRight right) {
    [[maybe_unused]] auto first = fixy::snapshot::mint_range_snapshot(ctx, right);
    [[maybe_unused]] auto second = fixy::snapshot::mint_range_snapshot(ctx, std::move(right));
}

}  // namespace

int main() { return 0; }
