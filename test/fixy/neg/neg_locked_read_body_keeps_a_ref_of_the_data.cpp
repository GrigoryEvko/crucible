// A body of the read door of a const Locked keeps a Ref of the data in a
// variable that it captures by reference.  The Ref outlives the frame of the
// lock, so the caller would read the data after the unlock while the next
// holder writes it: a data race.  The store twin of the read door refuses
// the body with its reason.

#include <fixy/os/SpinLock.h>

#include <foundation/core/Choice.h>
#include <foundation/core/Ref.h>
#include <foundation/effects/Effect.h>

#include <cstdint>
#include <utility>

namespace eff = ::foundation::effects;

namespace {

struct CountTag final {};
struct CountBrand final {};

struct Count {
    using brand_type = CountBrand;
    std::uint64_t value = 0;
};

using BlockCtx =
    eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::Alloc, eff::Effect::Block, eff::Effect::Nondet>>;

}  // namespace

int main() {
    BlockCtx const ctx{eff::testing::bg()};
    ::fixy::spin::BlockingLocked<Count, CountTag, ::fixy::GateLevel{1}> locked{};
    ::foundation::core::Option<::foundation::core::Ref<Count const, CountBrand>> kept{::foundation::core::none};
    std::as_const(locked).with(
        ctx, [&kept](Count const& count) noexcept { kept = ::foundation::core::some(::foundation::core::to(count)); });
    return kept.is_some() ? 0 : 1;
}
