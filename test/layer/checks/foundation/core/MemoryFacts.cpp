// The compile-time checks of foundation/core/MemoryFacts.h: the class of each
// store fact, and the relation that two brands prove.

#include <foundation/core/MemoryFacts.h>

#include <type_traits>

namespace foundation::core {

namespace {

using os::RunRelation;
using os::StoreClass;

struct FirstBrand final {};
struct SecondBrand final {};

static_assert(decltype(by_start_fact)::value == StoreClass::by_start_fact);
static_assert(decltype(through_caches)::value == StoreClass::through_caches);
static_assert(decltype(past_caches)::value == StoreClass::past_caches);

// A fact is empty, so a call passes nothing for it.
static_assert(std::is_empty_v<StoreFact<StoreClass::past_caches>>);

// Neither a bool, nor a number, nor a store class at run time gives a fact.
static_assert(!std::is_convertible_v<bool, StoreFact<StoreClass::past_caches>>);
static_assert(!std::is_convertible_v<int, StoreFact<StoreClass::past_caches>>);
static_assert(!std::is_convertible_v<StoreClass, StoreFact<StoreClass::past_caches>>);
static_assert(!std::is_convertible_v<StoreFact<StoreClass::through_caches>, StoreFact<StoreClass::past_caches>>);

static_assert(relation_v<FirstBrand, SecondBrand> == RunRelation::apart);
static_assert(relation_v<SecondBrand, FirstBrand> == RunRelation::apart);
static_assert(relation_v<FirstBrand, FirstBrand> == RunRelation::may_overlap);

}  // namespace

}  // namespace foundation::core
