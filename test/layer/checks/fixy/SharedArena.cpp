// The compile-time checks of fixy/SharedArena.h.

#include <fixy/SharedArena.h>

#include <foundation/Brand.h>

#include <type_traits>

namespace fixy::detail::shared_arena_checks {

struct[[= ::foundation::brand::arena_family_brand{}]] KernelTag final {};
class Table final {};

// Each fixy name is the foundation entity, not a second type.
static_assert(std::is_same_v<::fixy::SharedArena<KernelTag>, ::foundation::core::SharedArena<KernelTag>>);
static_assert(std::is_same_v<::fixy::KeptWord<int const, KernelTag, Table>,
                             ::foundation::core::KeptWord<int const, KernelTag, Table>>);
static_assert(std::is_same_v<::fixy::ReplacedShares, ::foundation::core::ReplacedShares>);

}  // namespace fixy::detail::shared_arena_checks
