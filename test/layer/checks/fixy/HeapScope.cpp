// The compile-time checks of fixy/HeapScope.h.

#include <fixy/HeapScope.h>

#include <foundation/core/Ref.h>

#include <type_traits>

namespace fixy::detail::heap_scope_checks {

struct Brand final {};

// Each fixy name is the foundation entity, not a second type.
static_assert(std::is_same_v<::fixy::HeapScope<Brand>, ::foundation::heap::HeapScope<Brand>>);
static_assert(std::is_same_v<::fixy::HeapPlace<Brand>, ::foundation::heap::HeapPlace<Brand>>);

// A LocalBox is a Box in the place of a scope, so each door of a Box takes it.
static_assert(std::is_same_v<::fixy::LocalBox<int, Brand>, ::foundation::core::Box<int, ::fixy::HeapPlace<Brand>>>);

}  // namespace fixy::detail::heap_scope_checks
