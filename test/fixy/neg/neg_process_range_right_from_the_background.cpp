// mint_process_range_right refuses the context of a background thread, which does
// not own Test.  Only a test takes a snapshot, so only a test gets the right to one.

#include <fixy/Ctx.h>
#include <fixy/os/RangeSnapshot.h>

namespace {

[[maybe_unused]] void attempt(fixy::BgLoadCtx const& ctx, fixy::snapshot::PageRange range) {
    [[maybe_unused]] auto refused = fixy::snapshot::mint_process_range_right(ctx, range);
}

}  // namespace

int main() { return 0; }
