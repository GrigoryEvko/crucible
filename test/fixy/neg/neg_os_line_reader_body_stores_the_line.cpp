// Negative compile test.  This file must fail to compile.
//
// A body that writes the line into a place of the caller keeps the line past
// the call, and the next call moves the unread bytes over it.  The store twin
// of with_next_line refuses the body with its reason at the call
// (StoringBody of foundation/core/DoorGates.h).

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
    ::fixy::TextView kept{};
    static_cast<void>(reader.with_next_line(ctx, [&kept](::fixy::TextView line) noexcept { kept = line; }));
    return kept.size() == 0 ? 0 : 1;
}
