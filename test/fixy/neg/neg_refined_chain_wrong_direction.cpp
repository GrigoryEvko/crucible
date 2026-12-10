// A chain runs one way.  in_range<5, 9> reaches bounded_above<20>, and
// no admitted step leads back from a ceiling to a range.  The
// constrained weakening from the ceiling to the range fails.

#include <fixy/Ctx.h>
#include <fixy/PredicateImplies.h>
#include <fixy/Refined.h>

namespace {

constexpr fixy::TestRunnerCtx kTest{foundation::effects::testing::test()};

static_assert(fixy::PredicateImplies<fixy::in_range<5, 9>, fixy::bounded_above<20>>);

template <auto P, auto Q, class T>
    requires fixy::PredicateImplies<P, Q>
[[nodiscard]] constexpr fixy::Refined<Q, T> weaken(fixy::Refined<P, T>&& refined) noexcept {
    return fixy::mint_refined_trusted<Q>(fixy::mint_trusted_refinement_key(kTest), std::move(refined).into());
}

}  // namespace

int main() {
    fixy::Refined<fixy::bounded_above<20>, int> wide = fixy::mint_refined<fixy::bounded_above<20>>(15);
    fixy::Refined<fixy::in_range<5, 9>, int> claimed =
        weaken<fixy::bounded_above<20>, fixy::in_range<5, 9>>(std::move(wide));
    return claimed.value();
}
