// A predicate that derives from BoundedAbove<9> and accepts every value
// deduces against the ceiling families through its base.  The relation
// refuses a predicate with a base class.  The premise borrows no ceiling,
// and the constrained weakening fails.  The checked mint refuses such a
// predicate too, so this file takes the trusted door to reach the
// relation.

#include <fixy/Ctx.h>
#include <fixy/PredicateImplies.h>
#include <fixy/Refined.h>

namespace {

constexpr fixy::TestRunnerCtx kTest{foundation::effects::testing::test()};

struct AcceptsEverything : fixy::BoundedAbove<9> {
    constexpr bool operator()(auto) const noexcept { return true; }
};

inline constexpr AcceptsEverything accepts_everything{};

template <auto P, auto Q, class T>
    requires fixy::PredicateImplies<P, Q>
[[nodiscard]] constexpr fixy::Refined<Q, T> weaken(fixy::Refined<P, T>&& refined) noexcept {
    return fixy::mint_refined_trusted<Q>(fixy::mint_trusted_refinement_key(kTest), std::move(refined).into());
}

}  // namespace

int main() {
    fixy::Refined<accepts_everything, int> any =
        fixy::mint_refined_trusted<accepts_everything>(fixy::mint_trusted_refinement_key(kTest), 100);
    fixy::Refined<fixy::bounded_above<20>, int> claimed =
        weaken<accepts_everything, fixy::bounded_above<20>>(std::move(any));
    return claimed.value();
}
