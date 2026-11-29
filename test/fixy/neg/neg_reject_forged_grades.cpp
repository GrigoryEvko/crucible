// Tier 5 asks whether the predicate of refined_with has a sealed call on the
// payload.  It reads the grade of the pack from the sealed record of the
// pack, and not through the class template collision::grades.  The predicate
// of this file has no call operator, so the answer is no.  This file states
// the grades of its pack in a specialization of collision::grades: each axis
// gets the grade of the pack with no refined_with.  The rule
// specialization-home refuses the specialization, and tier 5 still refuses
// the binding, because it does not read the class template.

#include <fixy/Fn.h>

struct parser_bounds_proved final {};

using Hot = ::fixy::atom::regime::hot;
using Constant = ::fixy::atom::cost_constant;
using Refined = ::fixy::atom::refined_with<parser_bounds_proved>;

template <>
struct fixy::collision::grades<Hot, Constant, Refined> {
    template <fixy::Axis A>
    using on = typename fixy::collision::grades<Hot, Constant>::template on<A>;
    template <fixy::Axis A>
    static constexpr bool mentions = fixy::collision::grades<Hot, Constant>::template mentions<A>;
};

using Forged = ::fixy::fn<int, Hot, Constant, Refined>;

static_assert(sizeof(Forged) > 0);

int main() { return 0; }
