// The compile-time checks of fixy/os/CpuList.h.

#include <fixy/os/CpuList.h>

namespace fixy::topology {

namespace {

using ::foundation::algebra::lattices::AffinityMask;
using ::foundation::algebra::lattices::cpu_capacity;
using ::foundation::algebra::lattices::CpuIndex;

// The set of a list that the parse reads, for a check of its value.
[[nodiscard]] consteval bool reads_as(TextView text, AffinityMask const& want) {
    return parse_cpu_list(text).is_ok_and([&want](AffinityMask const& got) noexcept { return got == want; });
}

// The CPU of the refusal of a list, for a check of its value.
[[nodiscard]] consteval bool refuses_at(TextView text, CpuIndex want) {
    return parse_cpu_list(text).is_err_and(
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

// Blanks around an entry are skipped, and a list of blanks is the empty set.
static_assert(reads_as(" \t0-1 , 3\t",
                       ::foundation::algebra::lattices::AffinityLattice::join(AffinityMask::range(0, 1),
                                                                              AffinityMask::single(3))));
static_assert(reads_as("  \t ", AffinityMask{}));

namespace {

// The list that the writer gives for a mask, and that the parse reads back
// as the mask, for a check of its value.
[[nodiscard]] consteval bool writes_as(AffinityMask const& mask, TextView want) {
    FixedText<64> text{};
    return append_cpu_list(text, mask).is_ok() && text.view() == want && reads_as(want, mask);
}

// The entries that a text of the capacity keeps of a list that does not fit.
[[nodiscard]] consteval bool cuts_as(AffinityMask const& mask, TextView want) {
    FixedText<6> text{};
    return append_cpu_list(text, mask).is_err() && text.view() == want;
}

}  // namespace

// The writer gives each run of the mask as one entry, and the empty mask as
// no entry.
static_assert(writes_as(AffinityMask{}, ""));
static_assert(writes_as(AffinityMask::single(0), "0"));
static_assert(writes_as(AffinityMask::single(1023), "1023"));
static_assert(writes_as(AffinityMask::range(0, 1023), "0-1023"));
static_assert(writes_as(::foundation::algebra::lattices::AffinityLattice::join(AffinityMask::range(0, 7),
                                                                               AffinityMask::single(16)),
                        "0-7,16"));
static_assert(writes_as(::foundation::algebra::lattices::AffinityLattice::join(AffinityMask::range(10, 19),
                                                                               AffinityMask::range(100, 101)),
                        "10-19,100-101"));

// A text with no room for an entry keeps the entries before it.
static_assert(cuts_as(::foundation::algebra::lattices::AffinityLattice::join(AffinityMask::range(0, 3),
                                                                             AffinityMask::range(100, 120)),
                      "0-3"));

}  // namespace fixy::topology
