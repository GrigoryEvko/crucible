// The compile-time checks of foundation/os/FlagAdmitted.h.

#include <foundation/os/FlagAdmitted.h>

#include <cstdint>
#include <type_traits>

namespace foundation::os {

// Only the mint makes a proof: no constructor of it is public, and a bool or
// a number makes none.  A proof copies, because each copy states one fact.
static_assert(!std::is_default_constructible_v<FlagAdmitted<KernelFlag::pagemap_scan>>);
static_assert(!std::is_constructible_v<FlagAdmitted<KernelFlag::pagemap_scan>, bool>);
static_assert(!std::is_constructible_v<FlagAdmitted<KernelFlag::pagemap_scan>, KernelFlag>);
static_assert(std::is_nothrow_copy_constructible_v<FlagAdmitted<KernelFlag::pagemap_scan>>);
static_assert(FlagAdmitted<KernelFlag::pagemap_scan>::flag == KernelFlag::pagemap_scan);

// The proofs of two flags are two types, so a door that takes one takes no
// proof of the other.
static_assert(
    !std::is_convertible_v<FlagAdmitted<KernelFlag::pagemap_scan>, FlagAdmitted<KernelFlag::per_vma_anonymous_fault>>);

// A flag of the floor table is an enumerator of KernelFlag.
static_assert(FloorFlag<KernelFlag::pagemap_scan> && FloorFlag<KernelFlag::per_vma_anonymous_fault>);
static_assert(!FloorFlag<static_cast<KernelFlag>(std::uint8_t{250})>);

// The mint judges the row of the flag on the release: a proof where the row
// admits the flag, and none where the release lacks it, for a row that falls
// back and for a row that the release refuses.
static_assert(mint_flag_admitted<KernelFlag::pagemap_scan>(KernelVersion{6, 7, 0}).is_some());
static_assert(mint_flag_admitted<KernelFlag::pagemap_scan>(KernelVersion{6, 6, 30}).is_none());
static_assert(mint_flag_admitted<KernelFlag::per_vma_anonymous_fault>(KernelVersion{6, 10, 0}).is_some());
static_assert(mint_flag_admitted<KernelFlag::per_vma_anonymous_fault>(KernelVersion{6, 9, 12}).is_none());
static_assert(mint_flag_admitted<KernelFlag::resolve_beneath>(KernelVersion{5, 6, 0}).is_some());
static_assert(mint_flag_admitted<KernelFlag::resolve_beneath>(KernelVersion{5, 5, 19}).is_none());

}  // namespace foundation::os
