// The condition of a wait gets the consumer of a merge channel for one call.  It moves the consumer
// into an object of static storage duration, which outlives the scope of the mint and the lanes.  The
// type of the consumer carries the brand of that scope, and the rule brand-escape of the quarantine
// plugin refuses an object of static storage duration that holds a scope brand.  The wait also reads
// the lent consumer after each call of the condition, so the rule view-escape refuses the move there.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/concurrent/EventCount.h>
#include <fixy/concurrent/MergeChannel.h>
#include <foundation/effects/Ctx.h>

#include <type_traits>
#include <utility>

namespace c = ::fixy::concurrent;

namespace {
template <class Value>
::fixy::Option<Value>& slot_of() noexcept {
    static ::fixy::Option<Value> slot{};
    return slot;
}
}  // namespace

int main() {
    ::fixy::BgLoadCtx const ctx{::foundation::effects::testing::bg()};
    using Shape = c::MergeOf<int, c::LaneCells{4}, c::LaneCount{1}>;
    using ParkAtOnce = c::SpinFor<c::SpinTime{}>;
    static_cast<void>(
        c::mint_merge<Shape>(::foundation::effects::testing::test().alloc, Shape::producer_count::constant<1>(),
                             [&ctx](auto&, auto consumer, auto producers) noexcept {
                                 c::EventCount items{};
                                 c::wait_for<ParkAtOnce>(ctx, items, consumer, [](auto& lent) noexcept {
                                     slot_of<std::remove_cvref_t<decltype(lent)>>().fill(std::move(lent));
                                     return true;
                                 });
                                 static_cast<void>(producers.take_last().expect("the list holds one producer").close());
                                 std::move(producers).expect_empty("the list held one producer");
                             }));
    return 0;
}
