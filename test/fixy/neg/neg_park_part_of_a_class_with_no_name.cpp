// A class with no name is no lambda, so a park asks each of its members.
//
// Violation: the part has a View and one const call, as a lambda has, but its View is open
// to each reader.  The check gets the part by reference, so it could write a View of its own
// local there, and the caller reads the part after the park (is_lambda_class_ of
// foundation/core/TypeWalk.h).
//
// Expected diagnostic: the store twin of the park, whose reason begins with the cure.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/concurrent/ParkWord.h>
#include <foundation/effects/Effect.h>

int main() {
    namespace cc = ::fixy::concurrent;
    ::fixy::BgLoadCtx const ctx{::foundation::effects::testing::bg()};
    cc::ParkWord const word{cc::mint_park_seed(ctx, cc::mint_fenced_fence(ctx))};
    struct {
        ::fixy::View<int const> kept{};
        bool operator()() const noexcept { return kept.size() == 0; }
    } part{};
    static_cast<void>(word.park_unless(ctx, [](auto& stop) noexcept { return stop(); }, part));
    return part.kept.size() == 0 ? 0 : 1;
}
