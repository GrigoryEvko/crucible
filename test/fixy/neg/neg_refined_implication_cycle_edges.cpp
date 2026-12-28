// Two distinct predicates that imply each other through edges that do
// not narrow are two names for one predicate.  The closure refuses the
// cycle where a search from either name meets it, and the walk of
// fixy/PredicateImplies.h runs that search from every edge.
//
// The fixture plants the edges before the header, because the relation
// reads the namespace as it stands where the header defines it.  Then
// the fixture calls the walk.  The planted edges also stand outside the
// seal of the relation, so each query of the walk also stops at the seal.

#include <foundation/Quarantine.h>
#include <foundation/diag/FailClosed.h>

#include <type_traits>

namespace planted {

inline constexpr auto first_name = [](auto x) constexpr noexcept { return x > 3; };
inline constexpr auto second_name = [](auto x) constexpr noexcept { return x >= 4; };

}  // namespace planted

CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[refined-implication-cycle-edges](declaration): the fixture plants a declaration in a base namespace, and a check refuses it")
namespace fixy::refined::admitted_implications {

inline constexpr ::foundation::fail_closed::edge<std::remove_cv_t<decltype(planted::first_name)>,
                                                 std::remove_cv_t<decltype(planted::second_name)>>
    first_implies_second{};
inline constexpr ::foundation::fail_closed::edge<std::remove_cv_t<decltype(planted::second_name)>,
                                                 std::remove_cv_t<decltype(planted::first_name)>>
    second_implies_first{};

}  // namespace fixy::refined::admitted_implications
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

#include <fixy/PredicateImplies.h>

static_assert(::fixy::detail::refined_edge_walk::every_edge_holds());

int main() { return 0; }
