// mint_range_snapshot refuses the context of a background thread, which does
// not own Test.  A rewind changes objects behind the code that uses them, so
// only a test takes a snapshot.

#include <fixy/Ctx.h>
#include <fixy/os/RangeSnapshot.h>

namespace {

[[maybe_unused]] void attempt(fixy::BgLoadCtx const& ctx, fixy::snapshot::PageRange range) {
    [[maybe_unused]] auto refused = fixy::snapshot::mint_range_snapshot(ctx, range);
}

}  // namespace

int main() { return 0; }
