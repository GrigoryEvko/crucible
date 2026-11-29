// Tier 5 asks whether the predicate of refined_with has a sealed call on the
// payload.  The answer comes through alias templates and concepts, which have
// no specialization.  The predicate of this file has no call operator, so the
// answer is no.  This file states the answer yes in an explicit specialization
// of the concept, in the form of a variable template.  The language refuses
// it, so no unit binds a predicate that refines nothing.

#include <fixy/Fn.h>

struct parser_bounds_proved final {};

template <>
inline constexpr bool fixy::RefinementDefinedOnPayload<int, fixy::atom::refined_with<parser_bounds_proved>> = true;

using Forged = ::fixy::fn<int, ::fixy::atom::regime::hot, ::fixy::atom::cost_constant,
                          ::fixy::atom::refined_with<parser_bounds_proved>>;

static_assert(sizeof(Forged) > 0);

int main() { return 0; }
