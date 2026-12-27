// The compile-time checks of crucible/DimHash.h.

#include <crucible/DimHash.h>

namespace crucible {

static_assert(sizeof(DimHash) == sizeof(uint64_t), "Tagged<uint64_t, hash_family::FamilyB> must stay the width of "
                                                   "its payload so the dim hash stays register-sized");
static_assert(sizeof(DimHashDet) == sizeof(uint64_t), "DetSafe<Pure, Tagged<uint64_t, hash_family::FamilyB>> must "
                                                      "stay the width of its payload so the dim hash stays "
                                                      "register-sized");
static_assert(std::is_trivially_copyable_v<DimHash>);
static_assert(std::is_trivially_copyable_v<DimHashDet>);
static_assert(std::is_standard_layout_v<DimHash>);
static_assert(std::is_standard_layout_v<DimHashDet>);

namespace {

// The inverse of an odd word modulo 2^64.  Each step of Newton doubles the count
// of the correct low bits, and the first value has three of them.
[[nodiscard]] consteval uint64_t inverse_of(uint64_t odd) noexcept {
    uint64_t inverse = odd;
    for (int step = 0; step < 5; ++step)
        inverse *= 2 - odd * inverse;
    return inverse;
}

// The least size of two factors a and b, not both 0, with a * first + b * second
// equal to 0 modulo 2^64.  The size of a pair is the larger magnitude of the two.
// first and second are odd.
//
// Such an a is b * ratio modulo 2^64 but for its sign, with ratio = second /
// first.  The steps of Euclid on 2^64 and ratio give remainders that fall and
// cofactors that rise, and cofactor * ratio is the remainder modulo 2^64 but for
// the sign.  By the theory of continued fractions, each b from a cofactor up to
// the next one leaves a remainder of at least the remainder of that cofactor.  So
// the least size stands at one of the steps.
[[nodiscard]] consteval uint64_t least_cancelling_size(uint64_t first, uint64_t second) noexcept {
    const uint64_t ratio = second * inverse_of(first);
    // The first step divides 2^64, which no word holds: 2^64 - ratio is the
    // word 0 - ratio.
    const uint64_t first_quotient = (0 - ratio) / ratio + 1;
    uint64_t least = ratio;
    uint64_t before = ratio;
    uint64_t remainder = 0 - first_quotient * ratio;
    uint64_t cofactor_before = 1;
    uint64_t cofactor = first_quotient;
    while (remainder != 0) {
        least = ::fixy::min(least, ::fixy::max(remainder, cofactor));
        const uint64_t quotient = before / remainder;
        const uint64_t next = before - quotient * remainder;
        const uint64_t next_cofactor = quotient * cofactor + cofactor_before;
        before = remainder;
        remainder = next;
        cofactor_before = cofactor;
        cofactor = next_cofactor;
    }
    return least;
}

// The least magnitude of a lane difference that a source difference cancels: the
// least |a|, not 0, with a * lane + s * source equal to 0 modulo 2^64 for some s
// with a magnitude from 1 to 2^32 - 1.  lane and source are odd.  Two words of a
// source differ by less than 2^32.
//
// The steps are those of least_cancelling_size.  Each magnitude of s below the
// next cofactor leaves a remainder of at least the one of this cofactor.  So the
// last cofactor of at most 32 bits has the least one.
[[nodiscard]] consteval uint64_t least_lane_for_a_source(uint64_t source, uint64_t lane) noexcept {
    const uint64_t ratio = source * inverse_of(lane);
    const uint64_t first_quotient = (0 - ratio) / ratio + 1;
    uint64_t before = ratio;
    uint64_t remainder = 0 - first_quotient * ratio;
    uint64_t cofactor_before = 1;
    uint64_t cofactor = first_quotient;
    while (remainder != 0 && cofactor < (uint64_t{1} << 32)) {
        const uint64_t quotient = before / remainder;
        const uint64_t next = before - quotient * remainder;
        const uint64_t next_cofactor = quotient * cofactor + cofactor_before;
        before = remainder;
        remainder = next;
        cofactor_before = cofactor;
        cofactor = next_cofactor;
    }
    return before;
}

// The constants of the lanes, of the storage offset and of the source.
inline constexpr std::size_t kConstantCount = 2 * kMaxTensorNDim + 2;

[[nodiscard]] consteval ::fixy::FixedArray<uint64_t, kConstantCount> all_constants() noexcept {
    ::fixy::FixedArray<uint64_t, kConstantCount> constants{};
    std::size_t filled = 0;
    const auto add = [&constants, &filled](uint64_t constant) {
        constants.set(::fixy::Index<kConstantCount>::check(filled).expect("the array holds each constant"), constant);
        ++filled;
    };
    for (uint64_t const constant : detail::kDimMixExtents.view())
        add(constant);
    for (uint64_t const constant : detail::kDimMixStrides.view())
        add(constant);
    add(detail::kStorageOffsetMix);
    add(detail::kStorageSourceMix);
    return constants;
}

// The least of least_lane_for_a_source over the lanes and the storage offset.
[[nodiscard]] consteval uint64_t least_lane_for_any_source() noexcept {
    uint64_t least = least_lane_for_a_source(detail::kStorageSourceMix, detail::kStorageOffsetMix);
    for (uint64_t const lane : detail::kDimMixExtents.view())
        least = ::fixy::min(least, least_lane_for_a_source(detail::kStorageSourceMix, lane));
    for (uint64_t const lane : detail::kDimMixStrides.view())
        least = ::fixy::min(least, least_lane_for_a_source(detail::kStorageSourceMix, lane));
    return least;
}

// The least cancelling size of each pair of the constants, or 0 when a constant
// is even.
[[nodiscard]] consteval uint64_t least_cancelling_size_of_all() noexcept {
    const ::fixy::FixedArray<uint64_t, kConstantCount> constants = all_constants();
    uint64_t least = ~uint64_t{0};
    for (::fixy::Index<kConstantCount> const second : constants.indices()) {
        if (constants.at(second) % 2 == 0) return 0;
        for (::fixy::Index<kConstantCount> const first : constants.indices()) {
            if (first.raw() < second.raw())
                least = ::fixy::min(least, least_cancelling_size(constants.at(first), constants.at(second)));
        }
    }
    return least;
}

}  // namespace

// Two equal constants cancel with the factors 1 and -1, and the constants 1 and 3
// with 3 and -1.  Two multiples of one seed cancel with small factors.
static_assert(least_cancelling_size(7, 7) == 1);
static_assert(least_cancelling_size(1, 3) == 3);
static_assert(least_cancelling_size(0x9E3779B97F4A7C15ULL * 7, 0x9E3779B97F4A7C15ULL * 9) == 9);

// Two descriptors that differ in one lane or in two lanes, each by less than the
// bound, have two sums (crucible/DimHash.h).
static_assert(least_cancelling_size_of_all() == 302772389);
static_assert(least_cancelling_size_of_all() > detail::kDimMixProvenBound);

// Two tensors with two sources that differ in one lane too, by less than the
// bound, have two words.
static_assert(least_lane_for_any_source() == 672437286);
static_assert(least_lane_for_any_source() > detail::kDimMixProvenBound);

}  // namespace crucible
