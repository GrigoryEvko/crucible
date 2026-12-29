// Negative-compile test.  This file must fail to compile.
//
// The stop of a park of TraceRing is a part of the park, so it can keep no View.  This stop
// is a functor with a View and one const call.  It is correct, and the type does not show
// that no code writes its View.  So the ring refuses it, and the reason begins with the cure:
// give the stop a name and pass it as std::as_const(stop).

#include <crucible/TraceRing.h>
#include <fixy/Core.h>
#include <fixy/Ctx.h>

namespace {
struct StopWhenEmpty {
    ::fixy::View<int const> items{};
    bool operator()() const noexcept { return items.size() == 0; }
};

[[maybe_unused]] ::fixy::concurrent::ParkEnd park_the_drain(crucible::TraceRing::Consumer& consumer,
                                                            ::fixy::BgLoadCtx const& ctx,
                                                            crucible::TraceRing::ParkBound const& bound,
                                                            ::fixy::View<int const> items) noexcept {
    crucible::TraceRing::park_consumer(consumer, ctx, bound, StopWhenEmpty{items});
    return ::fixy::concurrent::ParkEnd::had_work;
}
}  // namespace

int main() { return 0; }
