// The compile-time checks of foundation/permissions/SingletonClaim.h.

#include <foundation/permissions/SingletonClaim.h>

#include <type_traits>

namespace foundation::permissions::detail::singleton_claim_self_test {

struct Broker {};

namespace {
struct InternalBroker {};
}  // namespace

// A tag with a stable identity has a key in the registry, and a class with
// internal linkage has none.
static_assert(SingletonClaimTag<Broker> && SingletonClaimTag<int>);
static_assert(!SingletonClaimTag<InternalBroker>);

// A claim moves into its owner, and it does not copy, assign or build from
// nothing.
static_assert(std::is_nothrow_move_constructible_v<SingletonClaim<Broker>>);
static_assert(!std::is_copy_constructible_v<SingletonClaim<Broker>>);
static_assert(!std::is_copy_assignable_v<SingletonClaim<Broker>> && !std::is_move_assignable_v<SingletonClaim<Broker>>);
static_assert(!std::is_default_constructible_v<SingletonClaim<Broker>>);
static_assert(sizeof(SingletonClaim<Broker>) == 1);

}  // namespace foundation::permissions::detail::singleton_claim_self_test
