// The door with of a Locked refuses a body that gives a reference to the
// guarded value.
//
// Violation: the body gives the value of the lock by reference.  The
// reference would leave the lock, and a later holder writes the value under
// it.
//
// Expected diagnostic: LockBody refuses the result through LeavesTheLock,
// because BorrowsOnlyFromCalls of foundation/core/Choice.h refuses each reference.
// Thus the call finds no door with.

#include <foundation/Locked.h>
#include <foundation/effects/Ctx.h>

#include <cstdint>

namespace eff = ::foundation::effects;

namespace {
using SpinnerCtx = eff::Ctx<eff::Test, eff::Row<eff::Effect::Test, eff::Effect::Alloc, eff::Effect::Div>>;
}  // namespace

int main() {
    SpinnerCtx const ctx{eff::testing::test()};
    ::foundation::Locked<std::uint64_t> count{};
    std::uint64_t& escaped = count.with(ctx, [](std::uint64_t& value) noexcept -> std::uint64_t& { return value; });
    return static_cast<int>(escaped);
}
