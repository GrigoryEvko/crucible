// The bare tag of Nondet comes only from a context whose row holds Nondet.
// A function under the drain context, which holds Bg and Alloc, cannot
// mint the tag, so it cannot pop the consumer of a merge
// channel.  The failure is the constraint of mint_from_ctx, at the call.

#include <fixy/Ctx.h>
#include <fixy/concurrent/MergeChannel.h>
#include <foundation/effects/Capability.h>
#include <foundation/permissions/Permission.h>

#include <utility>

namespace {
struct ScopeBrand {};
using Channel =
    fixy::concurrent::MergeOf<int, fixy::concurrent::LaneCells{8}, fixy::concurrent::LaneCount{2}>::channel<ScopeBrand>;
[[maybe_unused]] auto attempt(fixy::BgDrainCtx const& drain, Channel::ConsumerEnd& consumer) noexcept {
    return consumer.try_pop(foundation::effects::extract_bare(
        foundation::effects::mint_from_ctx<foundation::effects::Effect::Nondet>(drain)));
}
}  // namespace

int main() { return 0; }
