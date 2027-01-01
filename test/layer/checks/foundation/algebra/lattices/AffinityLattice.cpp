// The compile-time checks of foundation/algebra/lattices/AffinityLattice.h.

#include <foundation/algebra/lattices/AffinityLattice.h>

#include <foundation/core/Array.h>
#include <foundation/core/Number.h>

namespace foundation::algebra::lattices {

namespace detail::affinity_lattice_self_test {

static_assert(Lattice<AffinityLattice>);
static_assert(BoundedLattice<AffinityLattice>);
static_assert(!UnboundedLattice<AffinityLattice>);
static_assert(!Semiring<AffinityLattice>);

static_assert(AffinityMask::kBits == 1024);
static_assert(AffinityMask::kMaxCore == 1023);
static_assert(sizeof(AffinityMask) == AffinityMask::kWords * sizeof(std::uint64_t));
static_assert(std::is_trivially_copyable_v<AffinityMask>);
static_assert(std::is_standard_layout_v<AffinityMask>);

static_assert(!std::is_same_v<AffinityMask, std::uint64_t>);
static_assert(!std::is_same_v<AffinityMask, std::array<std::uint64_t, 4>>);

static_assert(AffinityMask::single(0).words[0] == 0b1);
static_assert(AffinityMask::single(3).words[0] == 0b1000);
static_assert(AffinityMask::single(63).words[0] == (std::uint64_t{1} << 63));
static_assert(AffinityMask::single(64).words[1] == std::uint64_t{1});
static_assert(AffinityMask::single(127).words[1] == (std::uint64_t{1} << 63));
static_assert(AffinityMask::single(128).words[2] == std::uint64_t{1});
static_assert(AffinityMask::single(192).words[3] == std::uint64_t{1});
static_assert(AffinityMask::single(255).words[3] == (std::uint64_t{1} << 63));

// The factory writes one bit, so the mask holds one core, that core.  The
// checks keep the fact at each word edge, and the factory holds no
// postcondition of its own write.
static_assert(AffinityMask::single(0).popcount() == 1 && AffinityMask::single(0).contains(0));
static_assert(AffinityMask::single(63).popcount() == 1 && AffinityMask::single(63).contains(63));
static_assert(AffinityMask::single(64).popcount() == 1 && AffinityMask::single(64).contains(64));
static_assert(AffinityMask::single(AffinityMask::kMaxCore).popcount() == 1
              && AffinityMask::single(AffinityMask::kMaxCore).contains(AffinityMask::kMaxCore));

static_assert(AffinityMask::single(0).contains(0));
static_assert(!AffinityMask::single(0).contains(1));
static_assert(AffinityMask::single(127).contains(127));
static_assert(!AffinityMask::single(127).contains(128));
static_assert(AffinityMask::single(192).contains(192));

static_assert(AffinityMask::single(383).words[5] == (std::uint64_t{1} << 63));
static_assert(AffinityMask::single(AffinityMask::kMaxCore).contains(1023));
static_assert(AffinityMask::single(AffinityMask::kMaxCore).words[15] == (std::uint64_t{1} << 63));
static_assert(!AffinityMask::single(AffinityMask::kMaxCore).contains(0));

static_assert(AffinityMask::range(0, 3).contains(0));
static_assert(AffinityMask::range(0, 3).contains(3));
static_assert(!AffinityMask::range(0, 3).contains(4));
static_assert(AffinityMask::range(60, 70).contains(60));
static_assert(AffinityMask::range(60, 70).contains(63));
static_assert(AffinityMask::range(60, 70).contains(64));
static_assert(AffinityMask::range(60, 70).contains(70));
static_assert(!AffinityMask::range(60, 70).contains(71));
static_assert(AffinityMask::range(0, 191).popcount() == 192);

// A mask without a CPU loses that CPU and no other one.  A CPU past the last core changes nothing.
static_assert(AffinityMask::range(62, 65).without(CpuIndex{64}).popcount() == 3
              && !AffinityMask::range(62, 65).without(CpuIndex{64}).contains(64));
static_assert(AffinityMask::single(3).without(CpuIndex{3}).is_empty());
static_assert(AffinityMask::single(3).without(CpuIndex{4}) == AffinityMask::single(3));
static_assert(AffinityMask::single(3).without(CpuIndex{std::uint32_t{AffinityMask::kMaxCore} + 1})
              == AffinityMask::single(3));
static_assert(AffinityMask::range(0, 255).popcount() == 256);

// The mask of range(first, last) holds last - first + 1 cores, from first to
// last, for each pair of cores at the edges of a word and at the ends of the
// mask.  The loop of range writes each core of the pair, so this fact holds
// at compile time and range checks no count at run time.
[[nodiscard]] consteval bool range_holds_its_cores_at_each_edge() noexcept {
    constexpr ::foundation::core::FixedArray<std::uint16_t, 12> edges{0,   1,   62,  63,  64,   65,
                                                                      127, 128, 511, 512, 1022, 1023};
    for (std::uint16_t const first : edges) {
        for (std::uint16_t const last : edges) {
            if (first > last) continue;
            AffinityMask const mask = AffinityMask::range(first, last);
            if (mask.popcount() != last - first + 1) return false;
            if (!mask.contains(first) || !mask.contains(last)) return false;
            if (first > 0 && mask.contains(static_cast<std::uint16_t>((first - 1u) & 0xFFFFu))) return false;
            if (last < AffinityMask::kMaxCore && mask.contains(static_cast<std::uint16_t>((last + 1u) & 0xFFFFu)))
                return false;
        }
    }
    return true;
}
static_assert(range_holds_its_cores_at_each_edge());

static_assert(AffinityMask::single(0).popcount() == 1);
static_assert(AffinityMask::single(127).popcount() == 1);
static_assert(AffinityMask::single(255).popcount() == 1);
static_assert(AffinityLattice::bottom().popcount() == 0);
static_assert(AffinityLattice::top().popcount() == AffinityMask::kBits);

static_assert(AffinityLattice::is_singleton(AffinityMask::single(0)));
static_assert(AffinityLattice::is_singleton(AffinityMask::single(255)));
static_assert(!AffinityLattice::is_singleton(AffinityLattice::bottom()),
              "The empty mask is not a singleton.  It pins no core at all.");
static_assert(!AffinityLattice::is_singleton(AffinityMask::range(0, 1)),
              "A two-core mask is not a singleton.  A timestamp read that can "
              "land on either core is unsound.");
static_assert(!AffinityLattice::is_singleton(AffinityLattice::top()));

static_assert(AffinityLattice::leq(AffinityMask{}, AffinityMask::range(0, 7)));
static_assert(AffinityLattice::leq(AffinityMask::single(127), AffinityMask::range(127, 192)));
static_assert(!AffinityLattice::leq(AffinityMask::single(127), AffinityMask::range(0, 63)));
static_assert(AffinityLattice::leq(AffinityLattice::bottom(), AffinityLattice::top()));

static_assert(AffinityLattice::bottom() == AffinityMask{});

[[nodiscard]] consteval bool top_has_all_bits() noexcept {
    auto t = AffinityLattice::top();
    for (auto w : t.words) {
        if (w != ::foundation::core::max_of<std::uint64_t>) return false;
    }
    return true;
}
static_assert(top_has_all_bits());

[[nodiscard]] consteval bool join_meet_witness() noexcept {
    AffinityMask a = AffinityMask::range(0, 63);
    AffinityMask b = AffinityMask::range(64, 127);
    AffinityMask jab = AffinityLattice::join(a, b);
    AffinityMask mab = AffinityLattice::meet(a, b);
    return jab.popcount() == 128 && mab.popcount() == 0 && jab.contains(0) && jab.contains(127) && !mab.contains(0);
}
static_assert(join_meet_witness());

[[nodiscard]] consteval bool bound_identities() noexcept {
    AffinityMask m = AffinityMask::single(192);
    return AffinityLattice::join(m, AffinityLattice::bottom()) == m
        && AffinityLattice::meet(m, AffinityLattice::top()) == m;
}
static_assert(bound_identities());

[[nodiscard]] consteval bool idempotence_witness() noexcept {
    AffinityMask m = AffinityMask::range(0, 191);
    return AffinityLattice::join(m, m) == m && AffinityLattice::meet(m, m) == m;
}
static_assert(idempotence_witness());

[[nodiscard]] consteval bool distributive_witness() noexcept {
    AffinityMask a = AffinityMask::range(0, 63);
    AffinityMask b = AffinityMask::range(32, 95);
    AffinityMask c = AffinityMask::range(64, 127);
    auto lhs = AffinityLattice::meet(a, AffinityLattice::join(b, c));
    auto rhs = AffinityLattice::join(AffinityLattice::meet(a, b), AffinityLattice::meet(a, c));
    return lhs == rhs;
}
static_assert(distributive_witness());

// The difference keeps the CPUs of a that b does not hold, in each word of the
// mask: it misses b, and with the meet of a and b it makes a again.
[[nodiscard]] consteval bool difference_witness() noexcept {
    AffinityMask const a = AffinityMask::range(0, 191);
    AffinityMask const b = AffinityMask::range(60, 130);
    AffinityMask const rest = AffinityLattice::difference(a, b);
    return rest.popcount() == 192 - 71 && rest.contains(59) && !rest.contains(60) && !rest.contains(130)
        && rest.contains(131) && AffinityLattice::meet(rest, b) == AffinityLattice::bottom()
        && AffinityLattice::join(rest, AffinityLattice::meet(a, b)) == a;
}
static_assert(difference_witness());

[[nodiscard]] consteval bool difference_bounds() noexcept {
    AffinityMask const m = AffinityMask::range(5, 900);
    return AffinityLattice::difference(m, AffinityLattice::bottom()) == m
        && AffinityLattice::difference(m, m) == AffinityLattice::bottom()
        && AffinityLattice::difference(m, AffinityLattice::top()) == AffinityLattice::bottom()
        && AffinityLattice::difference(AffinityLattice::top(), m).popcount() == AffinityMask::kBits - 896;
}
static_assert(difference_bounds());

[[nodiscard]] consteval bool complement_witness() noexcept {
    AffinityMask a = AffinityMask::range(0, 31);
    AffinityMask cmp{};
    for (std::size_t i = 0; i < AffinityMask::kWords; ++i) {
        cmp.words[i] = ~a.words[i];
    }
    return AffinityLattice::join(a, cmp) == AffinityLattice::top()
        && AffinityLattice::meet(a, cmp) == AffinityLattice::bottom();
}
static_assert(complement_witness());

[[nodiscard]] consteval bool transitivity_witness() noexcept {
    AffinityMask small = AffinityMask::single(7);
    AffinityMask medium = AffinityMask::range(0, 31);
    AffinityMask large = AffinityMask::range(0, 191);
    return AffinityLattice::leq(small, medium) && AffinityLattice::leq(medium, large)
        && AffinityLattice::leq(small, large) && AffinityLattice::leq(AffinityLattice::bottom(), small)
        && AffinityLattice::leq(large, AffinityLattice::top());
}
static_assert(transitivity_witness());

[[nodiscard]] consteval bool de_morgan_witness() noexcept {
    AffinityMask a = AffinityMask::range(0, 31);
    AffinityMask b = AffinityMask::range(16, 47);
    AffinityMask cmp_a{}, cmp_b{};
    for (std::size_t i = 0; i < AffinityMask::kWords; ++i) {
        cmp_a.words[i] = ~a.words[i];
        cmp_b.words[i] = ~b.words[i];
    }

    AffinityMask not_join_ab{};
    for (std::size_t i = 0; i < AffinityMask::kWords; ++i) {
        not_join_ab.words[i] = ~AffinityLattice::join(a, b).words[i];
    }
    AffinityMask meet_neg = AffinityLattice::meet(cmp_a, cmp_b);
    bool law1 = not_join_ab == meet_neg;

    AffinityMask not_meet_ab{};
    for (std::size_t i = 0; i < AffinityMask::kWords; ++i) {
        not_meet_ab.words[i] = ~AffinityLattice::meet(a, b).words[i];
    }
    AffinityMask join_neg = AffinityLattice::join(cmp_a, cmp_b);
    bool law2 = not_meet_ab == join_neg;

    return law1 && law2;
}
static_assert(de_morgan_witness());

static_assert(verify_bounded_lattice_axioms_at<AffinityLattice>(AffinityLattice::bottom(), AffinityMask::range(0, 31),
                                                                AffinityLattice::top()));
static_assert(verify_bounded_lattice_axioms_at<AffinityLattice>(AffinityMask::single(0), AffinityMask::single(127),
                                                                AffinityMask::single(255)));
static_assert(verify_bounded_lattice_axioms_at<AffinityLattice>(AffinityMask::range(0, 63), AffinityMask::range(32, 95),
                                                                AffinityMask::range(64, 127)));
static_assert(verify_distributive_lattice<AffinityLattice>(AffinityLattice::bottom(), AffinityMask::range(0, 31),
                                                           AffinityLattice::top()));
static_assert(verify_distributive_lattice<AffinityLattice>(AffinityMask::range(0, 63), AffinityMask::range(32, 95),
                                                           AffinityMask::range(64, 127)));
static_assert(verify_distributive_lattice<AffinityLattice>(AffinityMask::single(0), AffinityMask::single(127),
                                                           AffinityMask::single(255)));

// The walk of a mask gives each CPU of the mask one time, in increasing
// order, and no other CPU.  The checks keep the edges of each word and of
// the mask.
consteval bool walks_each_core_in_order(AffinityMask const mask) {
    std::uint32_t walked = 0;
    std::uint32_t next = 0;
    for (CpuIndex const cpu : mask) {
        if (cpu.raw() < next || !mask.holds(cpu)) return false;
        next = cpu.raw() + 1;
        ++walked;
    }
    return walked == mask.popcount();
}

consteval std::uint32_t first_walked_core(AffinityMask const mask) {
    for (CpuIndex const cpu : mask) {
        return cpu.raw();
    }
    return AffinityMask::kBits;
}

static_assert(AffinityMask::kEndCore == AffinityMask::kBits);
// A CPU past the last core is in no mask, and has no mask of its own.
static_assert(!AffinityLattice::top().holds(CpuIndex{AffinityMask::kEndCore}));
static_assert(mask_of_cpu(CpuIndex{AffinityMask::kEndCore}).is_none());
static_assert(mask_of_cpu(CpuIndex{1023}).is_some_and([](AffinityMask const& mask) noexcept {
    return mask == AffinityMask::single(1023);
}));
static_assert(walks_each_core_in_order(AffinityMask{}));
static_assert(walks_each_core_in_order(AffinityLattice::top()));
static_assert(walks_each_core_in_order(AffinityMask::range(60, 70)));
static_assert(walks_each_core_in_order(AffinityMask::range(0, 63)));
static_assert(walks_each_core_in_order(AffinityLattice::join(AffinityMask::single(0), AffinityMask::single(1023))));
static_assert(first_walked_core(AffinityMask{}) == AffinityMask::kBits);
static_assert(first_walked_core(AffinityMask::single(63)) == 63);
static_assert(first_walked_core(AffinityMask::single(64)) == 64);
static_assert(first_walked_core(AffinityMask::single(AffinityMask::kMaxCore)) == AffinityMask::kMaxCore);

// The capacity of a CPU id is the width of a mask, a whole number of words.
static_assert(cpu_capacity == AffinityMask::kBits);
static_assert(cpu_capacity % 64 == 0);

// The lowest and the highest CPU of a mask, at the edges of each word and of
// the mask, and no CPU for an empty mask.
consteval std::uint32_t first_or_end(AffinityMask const mask) {
    return mask.first().map([](CpuIndex cpu) noexcept { return cpu.raw(); }).value_or(AffinityMask::kEndCore);
}

consteval std::uint32_t last_or_end(AffinityMask const mask) {
    return mask.last().map([](CpuIndex cpu) noexcept { return cpu.raw(); }).value_or(AffinityMask::kEndCore);
}

static_assert(AffinityMask{}.is_empty() && !AffinityMask::single(0).is_empty());
static_assert(first_or_end(AffinityMask{}) == AffinityMask::kEndCore);
static_assert(last_or_end(AffinityMask{}) == AffinityMask::kEndCore);
static_assert(first_or_end(AffinityMask::range(63, 64)) == 63 && last_or_end(AffinityMask::range(63, 64)) == 64);
static_assert(first_or_end(AffinityMask::single(1023)) == 1023 && last_or_end(AffinityMask::single(1023)) == 1023);
static_assert(first_or_end(AffinityLattice::top()) == 0 && last_or_end(AffinityLattice::top()) == 1023);
static_assert(last_or_end(AffinityLattice::join(AffinityMask::single(0), AffinityMask::single(512))) == 512);

}  // namespace detail::affinity_lattice_self_test

}  // namespace foundation::algebra::lattices
