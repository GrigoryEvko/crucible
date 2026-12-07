// Negative compile test.  This file must fail to compile.
//
// The line of a reader borrows its buffer, and the next call moves the unread
// bytes over that buffer.  A body that gives the line back would let the line
// outlive the call, and a kept line would then read other bytes.  The result
// twin of with_next_line refuses the body with its reason at the call.

#include <fixy/Core.h>
#include <fixy/os/Stdio.h>
#include <foundation/effects/Effect.h>

namespace {
namespace eff = ::foundation::effects;
using ReadCtx =
    eff::ExecCtx<eff::Test, eff::Row<eff::Effect::Test, eff::Effect::Alloc, eff::Effect::IO, eff::Effect::Block>>;
}  // namespace

int main() {
    ReadCtx const ctx{eff::testing::test()};
    ::fixy::os::LineReader<8> reader;
    static_cast<void>(reader.with_next_line(ctx, [](::fixy::TextView line) noexcept { return line; }));
    return 0;
}
