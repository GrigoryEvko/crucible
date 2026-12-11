// The compile-time checks of crucible/warden/CpuTopology.h.

#include <crucible/warden/CpuTopology.h>

namespace crucible::warden {

namespace {

using ::fixy::AffinityMask;
using ::fixy::CpuIndex;
using ::foundation::algebra::lattices::cpu_capacity;

// The set of a list that the parse reads, for a check of its value.
[[nodiscard]] consteval bool reads_as(::fixy::TextView text, AffinityMask const& want) {
    return detail::parse_cpulist(text).is_ok_and([&want](AffinityMask const& got) noexcept { return got == want; });
}

// The CPU of the refusal of a list, for a check of its value.
[[nodiscard]] consteval bool refuses_at(::fixy::TextView text, CpuIndex want) {
    return detail::parse_cpulist(text).is_err_and(
        [want](CpuPastCapacity const& refusal) noexcept { return refusal.cpu == want; });
}

}  // namespace

// Each id of the capacity reads, and the first id past it refuses the list.
static_assert(reads_as("1023", AffinityMask::single(1023)));
static_assert(reads_as("0-1023", AffinityMask::range(0, 1023)));
static_assert(refuses_at("1024", CpuIndex{cpu_capacity}));
static_assert(refuses_at("0-1024", CpuIndex{cpu_capacity}));
static_assert(refuses_at("0-3,4096", CpuIndex{4096}));
static_assert(refuses_at("2000-3000", CpuIndex{2000}));

// A malformed list reads as the empty set and not as a refusal.
static_assert(reads_as("5-2", AffinityMask{}));
static_assert(reads_as("0-3,x", AffinityMask{}));
static_assert(reads_as("99999999999999999999", AffinityMask{}));

}  // namespace crucible::warden
