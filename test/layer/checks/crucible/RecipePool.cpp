// The compile-time checks of crucible/RecipePool.h.

#include <crucible/RecipePool.h>
#include <foundation/core/LendTable.h>

namespace crucible::detail::recipe_pool_checks {

// The lend row of the pool of recipes (foundation/core/LendTable.h).  intern
// gives the Ref of a recipe in the arena of the recipes out of a call, and no
// door of the pool frees a recipe: a growth replaces only the table of the
// slots, which gives nothing out.  So the row agrees.
template <class Pool>
concept InternsRecipe = requires(Pool& pool, ::foundation::effects::Alloc alloc, NumericalRecipe const& fields) {
    pool.intern(alloc, fields);
};
static_assert(!::foundation::core::GivesBorrowOut<RecipePool> && InternsRecipe<RecipePool>);
static_assert(::foundation::core::holds_row<RecipePool>(::foundation::core::LendClass::gives_out,
                                                        ::foundation::core::StorageMark::bare,
                                                        ::foundation::core::LendStep::flow_kind,
                                                        ::foundation::core::LendRule::agrees));

}  // namespace crucible::detail::recipe_pool_checks
