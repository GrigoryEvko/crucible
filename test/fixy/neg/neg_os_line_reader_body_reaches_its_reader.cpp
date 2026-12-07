// Negative compile test.  This file must fail to compile.
//
// A body that reaches its reader can read the next line inside the call.
// That read moves the unread bytes over the buffer, so the line that the
// body holds names the next line from then on.  The reach twin of
// with_next_line refuses the body with its reason at the call
// (ReachesNoLineReader of fixy/os/Stdio.h).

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
    static_cast<void>(reader.with_next_line(ctx, [&reader, &ctx](::fixy::TextView line) noexcept {
        static_cast<void>(reader.with_next_line(ctx, [](::fixy::TextView) noexcept {}));
        return line.size();
    }));
    return 0;
}
