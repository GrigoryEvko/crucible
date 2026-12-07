// Negative compile test.  This file must fail to compile.
//
// A body that gives a value that holds a part of the line, here an Option of
// a window of the line, lets that part outlive the call, as the line itself
// would.  The result twin of with_next_line refuses the body with its reason
// at the call.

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
    static_cast<void>(reader.with_next_line(
        ctx, [](::fixy::TextView line) noexcept { return ::fixy::Option<::fixy::TextView>::some(line); }));
    return 0;
}
