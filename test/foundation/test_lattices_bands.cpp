// Sentinel TU for the band, hardware-scope and clock lattices and the
// enum value pins.  The check file of each header under
// test/layer/checks/ holds its static_asserts.  This file includes each
// header and runs one run-time body for each.
//
// The tiers are walked by reflection rather than listed by hand, so a
// new enumerator is covered the moment it is declared.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <foundation/algebra/Graded.h>
#include <foundation/algebra/lattices/AffinityLattice.h>
#include <foundation/algebra/lattices/AllocClassLattice.h>
#include <foundation/algebra/lattices/BarrierStrengthLattice.h>
#include <foundation/algebra/lattices/ChainLattice.h>
#include <foundation/algebra/lattices/CipherTierLattice.h>
#include <foundation/algebra/lattices/ClockSourceLattice.h>
#include <foundation/algebra/lattices/DetSafeLattice.h>
#include <foundation/algebra/lattices/DualLattice.h>
#include <foundation/algebra/lattices/EnumValuePins.h>
#include <foundation/algebra/lattices/HotPathLattice.h>
#include <foundation/algebra/lattices/DurabilityLattice.h>
#include <foundation/algebra/lattices/MemoryScopeLattice.h>
#include <foundation/algebra/lattices/NumaNodeLattice.h>
#include <foundation/algebra/lattices/PageBackingLattice.h>
#include <foundation/algebra/lattices/PinningRequirementLattice.h>
#include <foundation/algebra/lattices/ProductLattice.h>
#include <foundation/algebra/lattices/RecipeFamilyLattice.h>
#include <foundation/algebra/lattices/ResidencyHeatLattice.h>
#include <foundation/algebra/lattices/SchedulerPolicyLattice.h>
#include <foundation/algebra/lattices/SuspendBehaviorLattice.h>
#include <foundation/algebra/lattices/ToleranceLattice.h>
#include <foundation/algebra/lattices/VendorLattice.h>
#include <foundation/algebra/lattices/WaitLattice.h>
#include <foundation/effects/Effect.h>
#include <foundation/reflect/Enumerate.h>
#include <foundation/reflect/ReflectionList.h>

#include <cstddef>
#include <cstdint>
#include <iterator>
#include <meta>
#include <string_view>
#include <type_traits>
#include <utility>

namespace {

// The context of the test, which each check of the Check family takes.
constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

namespace fa = ::foundation::algebra;
namespace fl = ::foundation::algebra::lattices;
namespace fr = ::foundation::reflect;

// The authority for the carriers built below.  It hands its key out,
// which an authority in production code never does.
struct test_authority {
    [[nodiscard]] static constexpr fa::grade_key<test_authority> key() noexcept {
        return fa::grade_key<test_authority>{};
    }
};

struct TwoWords {
    unsigned long long lo{0};
    unsigned long long hi{0};
};

// The payloads of the carriers below.  A chain header keeps no payload
// type of its own, because the check file of ChainLattice.h checks the
// layout of a pinned carrier one time for all of them.
struct OneByteValue {
    char c{0};
};
struct EightByteValue {
    unsigned long long v{0};
};

// The Absolute carrier over a pinned grade.
template <typename PinnedGrade, typename T>
using PinnedGraded = fa::Graded<fa::ModalityKind::Absolute, PinnedGrade, T>;

// Every chain lattice here is built on the shared ChainLatticeOps base,
// so its element type is the scoped enum and its At<> sub-lattice is
// empty; a band wrapper over At<> costs sizeof(T) at every tier, not
// only at the one a hand-written cell happened to name.
template <typename L, typename E = typename L::element_type>
[[nodiscard]] consteval bool every_tier_collapses() noexcept {
    static constexpr ::foundation::reflect::ReflectionList enumerators =
        ::foundation::reflect::reflection_list(std::meta::enumerators_of(^^E));
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wshadow"
    template for (constexpr auto en : enumerators) {
        using At = typename L::template At<([:en:])>;
        if (!std::is_empty_v<typename At::element_type>) return false;
        if (sizeof(fa::Graded<fa::ModalityKind::Absolute, At, int>) != sizeof(int)) return false;
        if (sizeof(fa::Graded<fa::ModalityKind::Absolute, At, TwoWords>) != sizeof(TwoWords)) return false;
        if (alignof(fa::Graded<fa::ModalityKind::Absolute, At, TwoWords>) != alignof(TwoWords)) return false;
    }
#pragma GCC diagnostic pop
    return true;
}

static_assert(std::is_base_of_v<fl::ChainLatticeOps<fl::DetSafeTier>, fl::DetSafeLattice>);
static_assert(every_tier_collapses<fl::DetSafeLattice>());
static_assert(every_tier_collapses<fl::AllocClassLattice>());
static_assert(every_tier_collapses<fl::PageBackingLattice>());
static_assert(every_tier_collapses<fl::HotPathLattice>());
static_assert(every_tier_collapses<fl::CipherTierLattice>());
static_assert(every_tier_collapses<fl::ResidencyHeatLattice>());
static_assert(every_tier_collapses<fl::ToleranceLattice>());
static_assert(every_tier_collapses<fl::WaitLattice>());
static_assert(every_tier_collapses<fl::DurabilityLattice>());
static_assert(every_tier_collapses<fl::BarrierStrengthLattice>());
static_assert(every_tier_collapses<fl::SuspendBehaviorLattice>());
static_assert(every_tier_collapses<fl::PinningRequirementLattice>());
static_assert(every_tier_collapses<fl::VendorLattice>());
static_assert(every_tier_collapses<fl::MemoryScopeLattice>());
static_assert(every_tier_collapses<fl::ClockSourceLattice, fl::ClockSource>());

// The reflected At name is the lattice name, "::At<", the enumerator
// identifier and ">", at every tier.  The identifier comes from the
// reflection of the enumerator, which has a zero after its last character.
template <typename L, typename E = typename L::element_type>
[[nodiscard]] consteval bool every_at_name_is_reflected() noexcept {
    using ::fixy::TextView;
    static constexpr ::foundation::reflect::ReflectionList enumerators =
        ::foundation::reflect::reflection_list(std::meta::enumerators_of(^^E));
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wshadow"
    template for (constexpr auto en : enumerators) {
        using At = typename L::template At<([:en:])>;
        TextView const name = At::name();
        if (!::fixy::starts_with(name, L::name())) return false;
        if (!::fixy::ends_with(name, ">")) return false;
        std::size_t const lattice_size = L::name().size();
        TextView const middle = name.window(lattice_size, name.size() - lattice_size).value_or(TextView{});
        if (!::fixy::starts_with(middle, "::At<")) return false;
        TextView const identifier = ::fixy::identifier_text(en);
        if (middle.window(5, middle.size() - 6).value_or(TextView{}) != identifier) return false;
    }
#pragma GCC diagnostic pop
    return true;
}

static_assert(every_at_name_is_reflected<fl::DetSafeLattice>());
static_assert(every_at_name_is_reflected<fl::ToleranceLattice>());
static_assert(every_at_name_is_reflected<fl::DurabilityLattice>());
static_assert(every_at_name_is_reflected<fl::VendorLattice>());
static_assert(every_at_name_is_reflected<fl::ResidencyHeatLattice>());
static_assert(every_at_name_is_reflected<fl::ClockSourceLattice, fl::ClockSource>());

// Each memory scope belongs to one chain or to none.  The table spells out
// the chain of every enumerator, so a scope in the wrong nibble or with no
// chain is refused, and a new scope needs a row before the walk passes.
enum class ScopeChain : unsigned char {
    None,
    Accelerator,
    Host,
};
struct ScopeRow {
    fl::MemoryScope scope = fl::MemoryScope::Thread;
    ScopeChain chain = ScopeChain::None;
};
inline constexpr ::fixy::FixedArray<ScopeRow, 8> kScopeChains{
    {fl::MemoryScope::Thread, ScopeChain::None},     {fl::MemoryScope::Warp, ScopeChain::Accelerator},
    {fl::MemoryScope::Cta, ScopeChain::Accelerator}, {fl::MemoryScope::Cluster, ScopeChain::Accelerator},
    {fl::MemoryScope::Gpu, ScopeChain::Accelerator}, {fl::MemoryScope::Inner, ScopeChain::Host},
    {fl::MemoryScope::Outer, ScopeChain::Host},      {fl::MemoryScope::System, ScopeChain::None},
};

// Complexity: O(n^2) in the number of enumerators.
[[nodiscard]] consteval bool every_scope_is_in_its_chain() noexcept {
    static constexpr ::foundation::reflect::ReflectionList enumerators =
        ::foundation::reflect::reflection_list(std::meta::enumerators_of(^^fl::MemoryScope));
    if (kScopeChains.view().size() != enumerators.size()) return false;
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wshadow"
    template for (constexpr auto en : enumerators) {
        bool has_row = false;
        for (const ScopeRow row : kScopeChains)
            has_row = has_row || row.scope == [:en:];
        if (!has_row) return false;
    }
#pragma GCC diagnostic pop
    for (const ScopeRow row : kScopeChains) {
        if (fl::mem_scope_is_accel(row.scope) != (row.chain == ScopeChain::Accelerator)) return false;
        if (fl::mem_scope_is_arm(row.scope) != (row.chain == ScopeChain::Host)) return false;
    }
    return true;
}
static_assert(every_scope_is_in_its_chain());

// The clock lattice is a product of three axes and its At<> pins the
// source only; the projected point is a free function.
static_assert(fl::ClockSourceLattice::arity == 3);
static_assert(fa::BoundedLattice<fl::ClockSourceLattice>);
static_assert(fl::ClockSourceLattice::get<0>(fl::clock_source_project(fl::ClockSource::TscSerialized))
              == fl::DetSafeTier::MonotonicClockRead);

// A variable template and not a concept, so that a reflection can
// substitute it and read the answer.
template <typename L, typename A, typename B>
inline constexpr bool leq_accepts_v = requires(A lhs, B rhs) { L::leq(lhs, rhs); };

template <typename L>
using element_of_t = typename L::element_type;

[[nodiscard]] consteval std::meta::info element_of(std::meta::info lattice) {
    return std::meta::dealias(std::meta::substitute(^^element_of_t, {lattice}));
}

[[nodiscard]] consteval bool leq_accepts(std::meta::info lattice, std::meta::info lhs, std::meta::info rhs) {
    return std::meta::extract<bool>(std::meta::substitute(^^leq_accepts_v, {lattice, lhs, rhs}));
}

// The lattice of a family of pinned grades and the enum whose enumerators it
// pins.  The clock lattice pins an enum that is not its element type.
struct PinSource final {
    std::meta::info lattice{};
    std::meta::info pinned_enum{};
};

template <typename L, typename E = typename L::element_type>
[[nodiscard]] consteval PinSource pin_source() noexcept {
    return PinSource{^^L, ^^E};
}

template <typename L, auto V>
using pin_at_t = typename L::template At<V>;

// The pinned grade of the lattice at the value of the enumerator.
[[nodiscard]] consteval std::meta::info pin_of(std::meta::info lattice, std::meta::info enumerator) {
    return std::meta::dealias(std::meta::substitute(^^pin_at_t, {lattice, std::meta::constant_of(enumerator)}));
}

// Two pinned grades never meet, in one lattice or across two.  The
// element of one does not convert to the element of the other, and the
// leq of one does not take the element of the other.  Each grade takes
// its own element, so the refusals are not vacuous.  The walk reads the
// enumerators of each pair of sources through a list of static storage, so
// it holds no growing list.  O(n^2) in the number of pins, at compile time
// only.
[[nodiscard]] consteval bool pins_stay_apart() {
    ::fixy::FixedArray<PinSource, 16> const sources{
        pin_source<fl::DetSafeLattice>(),         pin_source<fl::AllocClassLattice>(),
        pin_source<fl::PageBackingLattice>(),     pin_source<fl::HotPathLattice>(),
        pin_source<fl::CipherTierLattice>(),      pin_source<fl::ResidencyHeatLattice>(),
        pin_source<fl::ToleranceLattice>(),       pin_source<fl::WaitLattice>(),
        pin_source<fl::DurabilityLattice>(),      pin_source<fl::BarrierStrengthLattice>(),
        pin_source<fl::SuspendBehaviorLattice>(), pin_source<fl::PinningRequirementLattice>(),
        pin_source<fl::SchedulerPolicyLattice>(), pin_source<fl::VendorLattice>(),
        pin_source<fl::MemoryScopeLattice>(),     pin_source<fl::ClockSourceLattice, fl::ClockSource>()};
    for (PinSource const& held_source : sources) {
        fr::ReflectionList const held_enumerators =
            fr::reflection_list(std::meta::enumerators_of(held_source.pinned_enum));
        for (PinSource const& other_source : sources) {
            fr::ReflectionList const other_enumerators =
                fr::reflection_list(std::meta::enumerators_of(other_source.pinned_enum));
            for (std::meta::info const held_enumerator : held_enumerators) {
                std::meta::info const held = pin_of(held_source.lattice, held_enumerator);
                std::meta::info const held_element = element_of(held);
                for (std::meta::info const other_enumerator : other_enumerators) {
                    std::meta::info const other = pin_of(other_source.lattice, other_enumerator);
                    std::meta::info const other_element = element_of(other);
                    bool const is_same_pin = held == other;
                    if (std::meta::is_convertible_type(other_element, held_element) != is_same_pin) return false;
                    if (leq_accepts(held, held_element, other_element) != is_same_pin) return false;
                }
            }
        }
    }
    return true;
}
static_assert(pins_stay_apart());

// The leq of one lattice does not take the element of another.  The
// lattices hold pairwise different elements, and each leq takes its
// own, so the walk proves a refusal at every pair.
template <typename... Lattices>
[[nodiscard]] consteval bool leq_refuses_foreign_elements() {
    constexpr ::fixy::FixedArray<std::meta::info, sizeof...(Lattices)> lattices{^^Lattices...};
    for (const std::meta::info held : lattices) {
        for (const std::meta::info other : lattices) {
            const bool is_same_lattice = held == other;
            if ((element_of(held) == element_of(other)) != is_same_lattice) return false;
            if (leq_accepts(held, element_of(held), element_of(other)) != is_same_lattice) return false;
        }
    }
    return true;
}
static_assert(leq_refuses_foreign_elements<
              fl::DetSafeLattice, fl::AllocClassLattice, fl::PageBackingLattice, fl::HotPathLattice,
              fl::CipherTierLattice, fl::ResidencyHeatLattice, fl::ToleranceLattice, fl::WaitLattice,
              fl::DurabilityLattice, fl::BarrierStrengthLattice, fl::SuspendBehaviorLattice,
              fl::PinningRequirementLattice, fl::SchedulerPolicyLattice, fl::VendorLattice, fl::MemoryScopeLattice,
              fl::RecipeFamilyLattice, fl::NumaNodeLattice, fl::AffinityLattice, fl::ClockSourceLattice>());

// The clock lattice orders projected points, not sources, and each slot
// of a point takes the enum of its own axis only.
static_assert(!leq_accepts_v<fl::ClockSourceLattice, fl::ClockSource, fl::ClockSource>);

template <typename L, std::size_t Slot, typename V>
inline constexpr bool slot_takes_v = requires(element_of_t<L> point, V value) { L::template get<Slot>(point) = value; };

template <typename L, std::size_t Slot, std::size_t... Axes>
inline constexpr bool slot_takes_only_its_axis =
    ((slot_takes_v<L, Slot, element_of_t<typename L::template nth_lattice<Axes>>> == (Slot == Axes)) && ...);

template <typename L, std::size_t... Slots>
[[nodiscard]] consteval bool slots_take_their_own_axis(std::index_sequence<Slots...>) noexcept {
    return (slot_takes_only_its_axis<L, Slots, Slots...> && ...);
}
static_assert(
    slots_take_their_own_axis<fl::ClockSourceLattice>(std::make_index_sequence<fl::ClockSourceLattice::arity>{}));

// The function-scope using-directives give each body below the name
// lookup of its header.  The fixtures that a body names are in the
// detail namespace of the lattice header.
//
// The static_assert walls are in the check file of each header.  Those
// read a shipped lattice against its own grades, and one translation
// unit evaluates them.

void chain_lattice_runs_at_run_time() {
    using namespace fa;
    using namespace fl;
    using namespace fl::detail;
    volatile std::uint8_t raw_hi = 2;
    const SmokeTier lo = SmokeTier::Lo;
    const SmokeTier hi = static_cast<SmokeTier>(raw_hi);

    [[maybe_unused]] bool le_dir = SmokeChainLattice::leq(lo, hi);
    [[maybe_unused]] bool ge_dir = SmokeChainLattice::leq(hi, lo);
    [[maybe_unused]] SmokeTier mx = SmokeChainLattice::join(lo, hi);
    [[maybe_unused]] SmokeTier mn = SmokeChainLattice::meet(lo, hi);
    [[maybe_unused]] SmokeTier bot = SmokeChainLattice::bottom();
    [[maybe_unused]] SmokeTier top = SmokeChainLattice::top();

    using MidAt = SmokeChainLattice::At<SmokeTier::Mid>;
    MidAt::element_type pin{};
    [[maybe_unused]] SmokeTier recovered = pin;
    [[maybe_unused]] bool pin_leq = MidAt::leq(pin, MidAt::top());
    [[maybe_unused]] MidAt::element_type pin_join = MidAt::join(pin, MidAt::bottom());
}

void det_safe_lattice_runs_at_run_time() {
    using namespace fa;
    using namespace fl;
    DetSafeTier a = DetSafeTier::NonDeterministicSyscall;
    DetSafeTier b = DetSafeTier::Pure;
    [[maybe_unused]] bool l1 = DetSafeLattice::leq(a, b);
    [[maybe_unused]] DetSafeTier j1 = DetSafeLattice::join(a, b);
    [[maybe_unused]] DetSafeTier m1 = DetSafeLattice::meet(a, b);
    [[maybe_unused]] DetSafeTier bot = DetSafeLattice::bottom();
    [[maybe_unused]] DetSafeTier top = DetSafeLattice::top();

    DetSafeTier mono = DetSafeTier::MonotonicClockRead;
    DetSafeTier philox = DetSafeTier::PhiloxRng;
    [[maybe_unused]] DetSafeTier j2 = DetSafeLattice::join(mono, philox);
    [[maybe_unused]] DetSafeTier m2 = DetSafeLattice::meet(mono, philox);

    OneByteValue v{42};
    PinnedGraded<det_safe_tier::PureTier, OneByteValue> initial{test_authority::key(), v,
                                                                det_safe_tier::PureTier::bottom()};
    auto widened = initial.weaken(det_safe_tier::PureTier::top());
    auto composed = initial.compose(widened);
    auto rv_widen = std::move(widened).weaken(det_safe_tier::PureTier::top());

    [[maybe_unused]] auto g = rv_widen.grade();
    [[maybe_unused]] auto vc = composed.peek().c;

    det_safe_tier::PureTier::element_type e{};
    [[maybe_unused]] DetSafeTier rec = e;
}

void alloc_class_lattice_runs_at_run_time() {
    using namespace fa;
    using namespace fl;
    AllocClassTag a = AllocClassTag::HugePage;
    AllocClassTag b = AllocClassTag::Stack;
    [[maybe_unused]] bool l1 = AllocClassLattice::leq(a, b);
    [[maybe_unused]] AllocClassTag j1 = AllocClassLattice::join(a, b);
    [[maybe_unused]] AllocClassTag m1 = AllocClassLattice::meet(a, b);
    [[maybe_unused]] AllocClassTag bot = AllocClassLattice::bottom();
    [[maybe_unused]] AllocClassTag topv = AllocClassLattice::top();

    AllocClassTag heap = AllocClassTag::Heap;
    AllocClassTag arena = AllocClassTag::Arena;
    [[maybe_unused]] AllocClassTag j2 = AllocClassLattice::join(heap, arena);
    [[maybe_unused]] AllocClassTag m2 = AllocClassLattice::meet(heap, arena);

    OneByteValue v{42};
    PinnedGraded<alloc_class_tag::StackAlloc, OneByteValue> initial{test_authority::key(), v,
                                                                    alloc_class_tag::StackAlloc::bottom()};
    auto widened = initial.weaken(alloc_class_tag::StackAlloc::top());
    auto composed = initial.compose(widened);
    auto rv_widen = std::move(widened).weaken(alloc_class_tag::StackAlloc::top());

    [[maybe_unused]] auto g = rv_widen.grade();
    [[maybe_unused]] auto vc = composed.peek().c;

    alloc_class_tag::StackAlloc::element_type e{};
    [[maybe_unused]] AllocClassTag rec = e;
}

// The order of the backing at run time: a value that the compiler cannot
// fold walks leq, join and meet of the two tiers.
void page_backing_lattice_runs_at_run_time() {
    using fl::PageBackingLattice;
    using fl::PageBackingTag;
    volatile bool is_huge = true;
    PageBackingTag const huge = is_huge ? PageBackingTag::Huge : PageBackingTag::Base;
    PageBackingTag const base = PageBackingLattice::bottom();
    CRUCIBLE_FATAL_INVARIANT(PageBackingLattice::leq(base, huge) && !PageBackingLattice::leq(huge, base));
    CRUCIBLE_FATAL_INVARIANT(PageBackingLattice::join(base, huge) == PageBackingTag::Huge);
    CRUCIBLE_FATAL_INVARIANT(PageBackingLattice::meet(base, huge) == PageBackingTag::Base);
    CRUCIBLE_FATAL_INVARIANT(PageBackingLattice::top() == huge);

    OneByteValue value{42};
    PinnedGraded<fl::page_backing_tag::HugePages, OneByteValue> const held{test_authority::key(), value,
                                                                           fl::page_backing_tag::HugePages::bottom()};
    CRUCIBLE_FATAL_INVARIANT(held.peek().c == 42);
    fl::PageBackingTag const pinned = fl::page_backing_tag::HugePages::element_type{};
    CRUCIBLE_FATAL_INVARIANT(pinned == PageBackingTag::Huge);
}

void hot_path_lattice_runs_at_run_time() {
    using namespace fa;
    using namespace fl;
    HotPathTier a = HotPathTier::Cold;
    HotPathTier b = HotPathTier::Hot;
    [[maybe_unused]] bool l1 = HotPathLattice::leq(a, b);
    [[maybe_unused]] HotPathTier j1 = HotPathLattice::join(a, b);
    [[maybe_unused]] HotPathTier m1 = HotPathLattice::meet(a, b);
    [[maybe_unused]] HotPathTier bot = HotPathLattice::bottom();
    [[maybe_unused]] HotPathTier topv = HotPathLattice::top();

    HotPathTier warm = HotPathTier::Warm;
    [[maybe_unused]] HotPathTier j2 = HotPathLattice::join(warm, a);
    [[maybe_unused]] HotPathTier m2 = HotPathLattice::meet(warm, b);

    OneByteValue v{42};
    PinnedGraded<hot_path_tier::HotTier, OneByteValue> initial{test_authority::key(), v,
                                                               hot_path_tier::HotTier::bottom()};
    auto widened = initial.weaken(hot_path_tier::HotTier::top());
    auto composed = initial.compose(widened);
    auto rv_widen = std::move(widened).weaken(hot_path_tier::HotTier::top());

    [[maybe_unused]] auto g = rv_widen.grade();
    [[maybe_unused]] auto vc = composed.peek().c;

    hot_path_tier::HotTier::element_type e{};
    [[maybe_unused]] HotPathTier rec = e;
}

void cipher_tier_lattice_runs_at_run_time() {
    using namespace fa;
    using namespace fl;
    CipherTierTag a = CipherTierTag::Cold;
    CipherTierTag b = CipherTierTag::Hot;
    [[maybe_unused]] bool l1 = CipherTierLattice::leq(a, b);
    [[maybe_unused]] CipherTierTag j1 = CipherTierLattice::join(a, b);
    [[maybe_unused]] CipherTierTag m1 = CipherTierLattice::meet(a, b);
    [[maybe_unused]] CipherTierTag bot = CipherTierLattice::bottom();
    [[maybe_unused]] CipherTierTag topv = CipherTierLattice::top();

    CipherTierTag warm = CipherTierTag::Warm;
    [[maybe_unused]] CipherTierTag j2 = CipherTierLattice::join(warm, a);
    [[maybe_unused]] CipherTierTag m2 = CipherTierLattice::meet(warm, b);

    OneByteValue v{42};
    PinnedGraded<cipher_tier_tag::HotTier, OneByteValue> initial{test_authority::key(), v,
                                                                 cipher_tier_tag::HotTier::bottom()};
    auto widened = initial.weaken(cipher_tier_tag::HotTier::top());
    auto composed = initial.compose(widened);
    auto rv_widen = std::move(widened).weaken(cipher_tier_tag::HotTier::top());

    [[maybe_unused]] auto g = rv_widen.grade();
    [[maybe_unused]] auto vc = composed.peek().c;

    cipher_tier_tag::HotTier::element_type e{};
    [[maybe_unused]] CipherTierTag rec = e;
}

void tolerance_lattice_runs_at_run_time() {
    using namespace fa;
    using namespace fl;
    Tolerance a = Tolerance::RELAXED;
    Tolerance b = Tolerance::BITEXACT;
    [[maybe_unused]] bool l1 = ToleranceLattice::leq(a, b);
    [[maybe_unused]] Tolerance j1 = ToleranceLattice::join(a, b);
    [[maybe_unused]] Tolerance m1 = ToleranceLattice::meet(a, b);
    [[maybe_unused]] Tolerance bot = ToleranceLattice::bottom();
    [[maybe_unused]] Tolerance top = ToleranceLattice::top();

    Tolerance fp16 = Tolerance::ULP_FP16;
    Tolerance fp32 = Tolerance::ULP_FP32;
    [[maybe_unused]] Tolerance j2 = ToleranceLattice::join(fp16, fp32);
    [[maybe_unused]] Tolerance m2 = ToleranceLattice::meet(fp16, fp32);

    OneByteValue v{42};
    PinnedGraded<tolerance::BitexactTier, OneByteValue> initial{test_authority::key(), v,
                                                                tolerance::BitexactTier::bottom()};
    auto widened = initial.weaken(tolerance::BitexactTier::top());
    auto composed = initial.compose(widened);
    auto rv_widen = std::move(widened).weaken(tolerance::BitexactTier::top());

    [[maybe_unused]] auto g = rv_widen.grade();
    [[maybe_unused]] auto vc = composed.peek().c;

    tolerance::BitexactTier::element_type e{};
    [[maybe_unused]] Tolerance rec = e;
}

void wait_lattice_runs_at_run_time() {
    using namespace fa;
    using namespace fl;
    WaitStrategy a = WaitStrategy::Block;
    WaitStrategy b = WaitStrategy::SpinPause;
    [[maybe_unused]] bool l1 = WaitLattice::leq(a, b);
    [[maybe_unused]] WaitStrategy j1 = WaitLattice::join(a, b);
    [[maybe_unused]] WaitStrategy m1 = WaitLattice::meet(a, b);
    [[maybe_unused]] WaitStrategy bot = WaitLattice::bottom();
    [[maybe_unused]] WaitStrategy topv = WaitLattice::top();

    WaitStrategy umwait = WaitStrategy::UmwaitC01;
    WaitStrategy futex = WaitStrategy::AcquireWait;
    [[maybe_unused]] WaitStrategy j2 = WaitLattice::join(umwait, futex);
    [[maybe_unused]] WaitStrategy m2 = WaitLattice::meet(umwait, futex);

    OneByteValue v{42};
    PinnedGraded<wait_strategy::SpinPauseStrategy, OneByteValue> initial{test_authority::key(), v,
                                                                         wait_strategy::SpinPauseStrategy::bottom()};
    auto widened = initial.weaken(wait_strategy::SpinPauseStrategy::top());
    auto composed = initial.compose(widened);
    auto rv_widen = std::move(widened).weaken(wait_strategy::SpinPauseStrategy::top());

    [[maybe_unused]] auto g = rv_widen.grade();
    [[maybe_unused]] auto vc = composed.peek().c;

    wait_strategy::SpinPauseStrategy::element_type e{};
    [[maybe_unused]] WaitStrategy rec = e;
}

void durability_lattice_runs_at_run_time() {
    using namespace fa;
    using namespace fl;
    Lifetime a = Lifetime::PER_REQUEST;
    Lifetime b = Lifetime::PER_FLEET;
    [[maybe_unused]] bool l1 = DurabilityLattice::leq(a, b);
    [[maybe_unused]] Lifetime j1 = DurabilityLattice::join(a, b);
    [[maybe_unused]] Lifetime m1 = DurabilityLattice::meet(a, b);
    [[maybe_unused]] Lifetime bot = DurabilityLattice::bottom();
    [[maybe_unused]] Lifetime top = DurabilityLattice::top();

    OneByteValue v{42};
    fa::Graded<fa::ModalityKind::Comonad, lifetime::PerFleetTier, OneByteValue> initial{
        test_authority::key(), v, lifetime::PerFleetTier::bottom()};
    auto widened = initial.weaken(lifetime::PerFleetTier::top());
    auto composed = initial.compose(widened);
    auto rv_widen = std::move(widened).weaken(lifetime::PerFleetTier::top());

    // extract() is reachable only because the modality is Comonad.
    auto extracted = std::move(composed).extract();

    [[maybe_unused]] auto g = rv_widen.grade();
    [[maybe_unused]] auto vc = extracted.c;

    lifetime::PerFleetTier::element_type e{};
    [[maybe_unused]] Lifetime rec = e;
}

void vendor_lattice_runs_at_run_time() {
    using namespace fa;
    using namespace fl;
    VendorBackend a = VendorBackend::NV;
    VendorBackend b = VendorBackend::AMD;
    [[maybe_unused]] bool l1 = VendorLattice::leq(a, b);
    [[maybe_unused]] VendorBackend j1 = VendorLattice::join(a, b);
    [[maybe_unused]] VendorBackend m1 = VendorLattice::meet(a, b);
    [[maybe_unused]] VendorBackend bot = VendorLattice::bottom();
    [[maybe_unused]] VendorBackend topv = VendorLattice::top();

    VendorBackend portable = VendorBackend::Portable;
    [[maybe_unused]] VendorBackend j2 = VendorLattice::join(portable, a);
    [[maybe_unused]] VendorBackend m2 = VendorLattice::meet(portable, b);

    OneByteValue v{42};
    PinnedGraded<vendor_backend::PortableVendor, OneByteValue> initial{test_authority::key(), v,
                                                                       vendor_backend::PortableVendor::bottom()};
    auto widened = initial.weaken(vendor_backend::PortableVendor::top());
    auto composed = initial.compose(widened);
    auto rv_widen = std::move(widened).weaken(vendor_backend::PortableVendor::top());

    [[maybe_unused]] auto g = rv_widen.grade();
    [[maybe_unused]] auto vc = composed.peek().c;

    vendor_backend::PortableVendor::element_type e{};
    [[maybe_unused]] VendorBackend rec = e;
}

void recipe_family_lattice_runs_at_run_time() {
    using namespace fa;
    using namespace fl;
    RecipeFamily bot = RecipeFamilyLattice::bottom();
    RecipeFamily topv = RecipeFamilyLattice::top();
    RecipeFamily kahan = RecipeFamily::Kahan;
    [[maybe_unused]] bool l = RecipeFamilyLattice::leq(bot, topv);
    [[maybe_unused]] auto j = RecipeFamilyLattice::join(kahan, topv);
    [[maybe_unused]] auto m = RecipeFamilyLattice::meet(kahan, bot);

    auto sib_join = RecipeFamilyLattice::join(RecipeFamily::Linear, RecipeFamily::Pairwise);
    CRUCIBLE_TEST_ASSERT(kTest, sib_join == RecipeFamily::Any);

    auto sib_meet = RecipeFamilyLattice::meet(RecipeFamily::Linear, RecipeFamily::Pairwise);
    CRUCIBLE_TEST_ASSERT(kTest, sib_meet == RecipeFamily::None);

    // A wider family is the stronger claim.  A stored family grades
    // through the order dual, and weaken() narrows it toward None.
    using RecipeGraded = Graded<ModalityKind::Absolute, DualLattice<RecipeFamilyLattice>, int>;
    RecipeGraded v{test_authority::key(), 42, RecipeFamily::Kahan};
    CRUCIBLE_TEST_ASSERT(kTest, v.grade() == RecipeFamily::Kahan && v.peek() == 42);
    CRUCIBLE_TEST_ASSERT(kTest, v.weaken(RecipeFamily::None).grade() == RecipeFamily::None);
}

void barrier_strength_lattice_runs_at_run_time() {
    using namespace fa;
    using namespace fl;
    BarrierStrength a = BarrierStrength::None;
    BarrierStrength b = BarrierStrength::FullFence;
    [[maybe_unused]] bool rl = BarrierStrengthLattice::leq(a, b);
    [[maybe_unused]] BarrierStrength rj = BarrierStrengthLattice::join(a, b);
    [[maybe_unused]] BarrierStrength rm = BarrierStrengthLattice::meet(a, b);
    [[maybe_unused]] BarrierStrength bot = BarrierStrengthLattice::bottom();
    [[maybe_unused]] BarrierStrength topv = BarrierStrengthLattice::top();

    BarrierStrength acqrel = BarrierStrength::AcqRel;
    BarrierStrength seqcst = BarrierStrength::SeqCst;
    [[maybe_unused]] bool seqcst_satisfies_acqrel = BarrierStrengthLattice::leq(acqrel, seqcst);
    [[maybe_unused]] BarrierStrength rj2 = BarrierStrengthLattice::join(acqrel, seqcst);
    [[maybe_unused]] BarrierStrength rm2 = BarrierStrengthLattice::meet(acqrel, seqcst);

    BarrierStrengthLattice::At<BarrierStrength::ReleaseStore>::element_type rel_pin{};
    [[maybe_unused]] BarrierStrength rel_recovered = rel_pin;

    OneByteValue payload{9};
    using NoneFence = BarrierStrengthLattice::At<BarrierStrength::None>;
    PinnedGraded<NoneFence, OneByteValue> initial{test_authority::key(), payload, NoneFence::bottom()};
    auto widened = initial.weaken(BarrierStrengthLattice::At<BarrierStrength::None>::top());
    auto composed = initial.compose(widened);
    [[maybe_unused]] auto grade = widened.grade();
    [[maybe_unused]] auto peeked = composed.peek().c;
}

void memory_scope_lattice_runs_at_run_time() {
    using namespace fa;
    using namespace fl;
    MemoryScope a = MemoryScope::Cta;
    MemoryScope b = MemoryScope::Inner;
    [[maybe_unused]] bool l1 = MemoryScopeLattice::leq(a, b);
    [[maybe_unused]] MemoryScope j1 = MemoryScopeLattice::join(a, b);
    [[maybe_unused]] MemoryScope m1 = MemoryScopeLattice::meet(a, b);
    [[maybe_unused]] MemoryScope bot = MemoryScopeLattice::bottom();
    [[maybe_unused]] MemoryScope topv = MemoryScopeLattice::top();

    MemoryScope warp = MemoryScope::Warp;
    [[maybe_unused]] bool within = MemoryScopeLattice::leq(warp, a);  // Warp ⊑ Cta
    [[maybe_unused]] bool xtrunk = mem_scope_same_trunk(a, b);  // false

    OneByteValue v{42};
    PinnedGraded<memory_scope::SystemScope, OneByteValue> initial{test_authority::key(), v,
                                                                  memory_scope::SystemScope::bottom()};
    auto widened = initial.weaken(memory_scope::SystemScope::top());
    auto composed = initial.compose(widened);
    [[maybe_unused]] auto g = widened.grade();
    [[maybe_unused]] auto vc = composed.peek().c;

    memory_scope::SystemScope::element_type e{};
    [[maybe_unused]] MemoryScope rec = e;
}

void product_lattice_runs_at_run_time() {
    using namespace fa;
    using namespace fl;
    using namespace fl::detail;
    using L = P_u8u8;
    L::element_type lo{1, 2};
    L::element_type hi{5, 7};
    [[maybe_unused]] bool le = L::leq(lo, hi);
    [[maybe_unused]] L::element_type jn = L::join(lo, hi);
    [[maybe_unused]] L::element_type mt = L::meet(lo, hi);
    [[maybe_unused]] L::element_type bt = L::bottom();
    [[maybe_unused]] L::element_type tp = L::top();

    OneByteValue v{42};
    BudgetU8U8<OneByteValue> initial{test_authority::key(), v, lo};
    auto widened = initial.weaken(hi);
    auto composed = initial.compose(widened);
    auto rv_widen = std::move(widened).weaken(L::top());
    auto rv_comp = std::move(initial).compose(composed);

    [[maybe_unused]] auto g1 = composed.grade();
    [[maybe_unused]] auto v1 = composed.peek().c;
    [[maybe_unused]] auto v2 = std::move(rv_comp).consume().c;
    [[maybe_unused]] auto _r = std::move(rv_widen).consume().c;

    using N = P_u8u8u8;
    N::element_type n_lo{};
    N::get<0>(n_lo) = 1;
    N::get<1>(n_lo) = 2;
    N::get<2>(n_lo) = 3;
    N::element_type n_hi{};
    N::get<0>(n_hi) = 4;
    N::get<1>(n_hi) = 5;
    N::get<2>(n_hi) = 6;

    [[maybe_unused]] bool n_le = N::leq(n_lo, n_hi);
    [[maybe_unused]] N::element_type n_jn = N::join(n_lo, n_hi);
    [[maybe_unused]] N::element_type n_mt = N::meet(n_lo, n_hi);
    [[maybe_unused]] N::element_type n_bt = N::bottom();
    [[maybe_unused]] N::element_type n_tp = N::top();

    OneByteValue n_v{17};
    Budgeted3U8<OneByteValue> n_initial{test_authority::key(), n_v, n_lo};
    auto n_widened = n_initial.weaken(n_hi);
    auto n_composed = n_initial.compose(n_widened);
    [[maybe_unused]] auto n_g = n_composed.grade();
    [[maybe_unused]] auto n_vc = n_composed.peek().c;
}

void pinning_requirement_lattice_runs_at_run_time() {
    using namespace fa;
    using namespace fl;
    PinningRequirement a = PinningRequirement::NotRequired;
    PinningRequirement b = PinningRequirement::CrossSocketSafe;
    [[maybe_unused]] bool l1 = PinningRequirementLattice::leq(a, b);
    [[maybe_unused]] PinningRequirement j1 = PinningRequirementLattice::join(a, b);
    [[maybe_unused]] PinningRequirement m1 = PinningRequirementLattice::meet(a, b);
    [[maybe_unused]] PinningRequirement bot = PinningRequirementLattice::bottom();
    [[maybe_unused]] PinningRequirement top = PinningRequirementLattice::top();

    PinningRequirement core = PinningRequirement::PerCore;
    PinningRequirement socket = PinningRequirement::PerSocket;
    [[maybe_unused]] PinningRequirement j2 = PinningRequirementLattice::join(core, socket);
    [[maybe_unused]] PinningRequirement m2 = PinningRequirementLattice::meet(core, socket);

    OneByteValue v{42};
    PinnedGraded<pinning_requirement::PerCorePin, OneByteValue> initial{test_authority::key(), v,
                                                                        pinning_requirement::PerCorePin::bottom()};
    auto widened = initial.weaken(pinning_requirement::PerCorePin::top());
    auto composed = initial.compose(widened);
    auto rv_widen = std::move(widened).weaken(pinning_requirement::PerCorePin::top());

    [[maybe_unused]] auto g = rv_widen.grade();
    [[maybe_unused]] auto vc = composed.peek().c;

    pinning_requirement::PerCorePin::element_type e{};
    [[maybe_unused]] PinningRequirement rec = e;
}

void suspend_behavior_lattice_runs_at_run_time() {
    using namespace fa;
    using namespace fl;
    SuspendBehavior a = SuspendBehavior::Unknown;
    SuspendBehavior b = SuspendBehavior::KeepsTicking;
    [[maybe_unused]] bool l1 = SuspendBehaviorLattice::leq(a, b);
    [[maybe_unused]] SuspendBehavior j1 = SuspendBehaviorLattice::join(a, b);
    [[maybe_unused]] SuspendBehavior m1 = SuspendBehaviorLattice::meet(a, b);
    [[maybe_unused]] SuspendBehavior bot = SuspendBehaviorLattice::bottom();
    [[maybe_unused]] SuspendBehavior top = SuspendBehaviorLattice::top();

    SuspendBehavior mono = SuspendBehavior::PausesOnSuspend;
    SuspendBehavior boot = SuspendBehavior::KeepsTicking;
    [[maybe_unused]] SuspendBehavior j2 = SuspendBehaviorLattice::join(mono, boot);
    [[maybe_unused]] SuspendBehavior m2 = SuspendBehaviorLattice::meet(mono, boot);

    OneByteValue v{42};
    PinnedGraded<suspend_behavior::KeepsTickingClock, OneByteValue> initial{
        test_authority::key(), v, suspend_behavior::KeepsTickingClock::bottom()};
    auto widened = initial.weaken(suspend_behavior::KeepsTickingClock::top());
    auto composed = initial.compose(widened);
    auto rv_widen = std::move(widened).weaken(suspend_behavior::KeepsTickingClock::top());

    [[maybe_unused]] auto g = rv_widen.grade();
    [[maybe_unused]] auto vc = composed.peek().c;

    suspend_behavior::KeepsTickingClock::element_type e{};
    [[maybe_unused]] SuspendBehavior rec = e;
}

void clock_source_lattice_runs_at_run_time() {
    using namespace fa;
    using namespace fl;
    using namespace fl::detail;
    ClockSource source = ClockSource::TscRaw;
    auto tsc_point = clock_source_project(source);
    [[maybe_unused]] DetSafeTier det = ClockSourceLattice::get<0>(tsc_point);
    [[maybe_unused]] SuspendBehavior suspend = ClockSourceLattice::get<1>(tsc_point);
    [[maybe_unused]] PinningRequirement pin = ClockSourceLattice::get<2>(tsc_point);

    auto boot_point = clock_source_project(ClockSource::Boot);
    [[maybe_unused]] bool le = ClockSourceLattice::leq(boot_point, tsc_point);
    [[maybe_unused]] auto jn = ClockSourceLattice::join(boot_point, tsc_point);
    [[maybe_unused]] auto mt = ClockSourceLattice::meet(boot_point, tsc_point);
    [[maybe_unused]] auto bt = ClockSourceLattice::bottom();
    [[maybe_unused]] auto tp = ClockSourceLattice::top();

    [[maybe_unused]] auto built = ClockSourceLattice::make_point(det, suspend, pin);

    // A point stored beside a value grades through the order dual.
    // weaken() moves from the counter read to the weaker boot clock, and
    // then to the weakest point.
    EightByteValue payload{42};
    ClockGraded<EightByteValue> initial{test_authority::key(), payload, tsc_point};
    auto widened = initial.weaken(boot_point);
    auto composed = initial.compose(widened);
    auto rv_widen = std::move(widened).weaken(ClockSourceLattice::bottom());
    CRUCIBLE_TEST_ASSERT(kTest, composed.grade() == boot_point && rv_widen.grade() == ClockSourceLattice::bottom());

    [[maybe_unused]] auto grade = rv_widen.grade();
    [[maybe_unused]] auto value = composed.peek().v;
    [[maybe_unused]] auto moved = std::move(composed).consume().v;
}

void affinity_lattice_runs_at_run_time() {
    using namespace fa;
    using namespace fl;
    AffinityMask bot = AffinityLattice::bottom();
    AffinityMask topv = AffinityLattice::top();
    AffinityMask bergamo_full = AffinityMask::range(0, 191);

    [[maybe_unused]] bool l1 = AffinityLattice::leq(bot, topv);
    [[maybe_unused]] bool l2 = AffinityLattice::leq(bergamo_full, topv);
    [[maybe_unused]] AffinityMask j = AffinityLattice::join(bergamo_full, bot);
    [[maybe_unused]] AffinityMask m = AffinityLattice::meet(bergamo_full, topv);

    CRUCIBLE_TEST_ASSERT(kTest, bergamo_full.popcount() == 192);

    AffinityMask core_0 = AffinityMask::single(0);
    AffinityMask core_191 = AffinityMask::single(191);
    AffinityMask core_255 = AffinityMask::single(255);
    CRUCIBLE_TEST_ASSERT(kTest, core_0.contains(0));
    CRUCIBLE_TEST_ASSERT(kTest, core_191.contains(191));
    CRUCIBLE_TEST_ASSERT(kTest, core_255.contains(255));
    CRUCIBLE_TEST_ASSERT(kTest, !core_0.contains(1));

    AffinityMask joined = AffinityLattice::join(core_0, core_191);
    CRUCIBLE_TEST_ASSERT(kTest, joined.contains(0));
    CRUCIBLE_TEST_ASSERT(kTest, joined.contains(191));

    AffinityMask intersected = AffinityLattice::meet(AffinityMask::range(0, 127), AffinityMask::range(64, 191));
    CRUCIBLE_TEST_ASSERT(kTest, intersected.popcount() == 64);

    // The walk gives the cores of the mask in increasing order: 0, 191 and
    // 255 here, across three words.
    AffinityMask const three = AffinityLattice::join(joined, core_255);
    std::uint32_t walked = 0;
    std::uint32_t sum = 0;
    std::uint32_t next = 0;
    for (CpuIndex const cpu : three) {
        CRUCIBLE_TEST_ASSERT(kTest, cpu.raw() >= next && three.holds(cpu));
        next = cpu.raw() + 1;
        sum += cpu.raw();
        ++walked;
    }
    CRUCIBLE_TEST_ASSERT(kTest, walked == 3 && sum == 0 + 191 + 255);
    for ([[maybe_unused]] CpuIndex const cpu : bot) {
        CRUCIBLE_TEST_ASSERT(kTest, false);
    }

    using AffinityGraded = Graded<ModalityKind::Absolute, AffinityLattice, double>;
    AffinityGraded v{test_authority::key(), 3.14, AffinityMask::range(0, 31)};
    [[maybe_unused]] auto g = v.grade();
    [[maybe_unused]] auto vp = v.peek();
}

// The node order at run time: two siblings join to the claim of each node
// and meet at the claim of no node, and a graded value carries the claim of
// one node.
void numa_node_lattice_runs_at_run_time() {
    using namespace fa;
    using namespace fl;
    using ::foundation::os::NumaNodeId;
    NumaNodeClaim const first = NumaNodeClaim::of(NumaNodeId::constant<0>());
    NumaNodeClaim const second = NumaNodeClaim::of(NumaNodeId::constant<1>());
    CRUCIBLE_TEST_ASSERT(kTest, NumaNodeLattice::join(first, second) == NumaNodeClaim::any());
    CRUCIBLE_TEST_ASSERT(kTest, NumaNodeLattice::meet(first, second) == NumaNodeClaim::none());
    CRUCIBLE_TEST_ASSERT(kTest, NumaNodeLattice::leq(NumaNodeLattice::bottom(), first));
    CRUCIBLE_TEST_ASSERT(kTest, !NumaNodeLattice::leq(NumaNodeLattice::top(), first));
    CRUCIBLE_TEST_ASSERT(kTest, second.node().is_some() && NumaNodeClaim::any().node().is_none());

    // A claim that covers more nodes is the stronger claim.  A stored claim
    // grades through the order dual, and weaken() narrows it to no node.
    using NumaGraded = Graded<ModalityKind::Absolute, DualLattice<NumaNodeLattice>, int>;
    NumaNodeClaim const third = NumaNodeClaim::of(NumaNodeId::constant<2>());
    NumaGraded const value{test_authority::key(), 42, third};
    CRUCIBLE_TEST_ASSERT(kTest, value.grade() == third && value.peek() == 42);
    CRUCIBLE_TEST_ASSERT(kTest, value.weaken(NumaNodeClaim::none()).grade() == NumaNodeClaim::none());
}

void scheduler_policy_lattice_runs_at_run_time() {
    using namespace fa;
    using namespace fl;
    SchedulerPolicy a = SchedulerPolicy::Idle;
    SchedulerPolicy b = SchedulerPolicy::Deadline;
    [[maybe_unused]] bool l1 = SchedulerPolicyLattice::leq(a, b);
    [[maybe_unused]] SchedulerPolicy j1 = SchedulerPolicyLattice::join(a, b);
    [[maybe_unused]] SchedulerPolicy m1 = SchedulerPolicyLattice::meet(a, b);
    [[maybe_unused]] SchedulerPolicy bot = SchedulerPolicyLattice::bottom();
    [[maybe_unused]] SchedulerPolicy top = SchedulerPolicyLattice::top();

    SchedulerPolicy rr = SchedulerPolicy::RoundRobin;
    SchedulerPolicy fifo = SchedulerPolicy::Fifo;
    SchedulerPolicy other = SchedulerPolicy::Other;
    [[maybe_unused]] SchedulerPolicy j2 = SchedulerPolicyLattice::join(rr, fifo);
    [[maybe_unused]] SchedulerPolicy m2 = SchedulerPolicyLattice::meet(rr, fifo);
    [[maybe_unused]] bool tsc_ok = SchedulerPolicyLattice::leq(other, fifo);

    OneByteValue v{42};
    PinnedGraded<scheduler_policy::FifoClass, OneByteValue> initial{test_authority::key(), v,
                                                                    scheduler_policy::FifoClass::bottom()};
    auto widened = initial.weaken(scheduler_policy::FifoClass::top());
    auto composed = initial.compose(widened);
    auto rv_widen = std::move(widened).weaken(scheduler_policy::FifoClass::top());

    [[maybe_unused]] auto g = rv_widen.grade();
    [[maybe_unused]] auto vc = composed.peek().c;

    scheduler_policy::FifoClass::element_type e{};
    [[maybe_unused]] SchedulerPolicy rec = e;
}

}  // namespace

int main() {
    affinity_lattice_runs_at_run_time();
    scheduler_policy_lattice_runs_at_run_time();
    chain_lattice_runs_at_run_time();
    det_safe_lattice_runs_at_run_time();
    alloc_class_lattice_runs_at_run_time();
    page_backing_lattice_runs_at_run_time();
    hot_path_lattice_runs_at_run_time();
    cipher_tier_lattice_runs_at_run_time();
    tolerance_lattice_runs_at_run_time();
    wait_lattice_runs_at_run_time();
    durability_lattice_runs_at_run_time();
    vendor_lattice_runs_at_run_time();
    recipe_family_lattice_runs_at_run_time();
    barrier_strength_lattice_runs_at_run_time();
    memory_scope_lattice_runs_at_run_time();
    product_lattice_runs_at_run_time();
    pinning_requirement_lattice_runs_at_run_time();
    suspend_behavior_lattice_runs_at_run_time();
    clock_source_lattice_runs_at_run_time();
    numa_node_lattice_runs_at_run_time();

    // The reflected names reach a runtime context too: the views point
    // at static storage, so a diagnostic can print them.
    volatile int raw_tier = 6;
    const auto tier = static_cast<fl::DetSafeTier>(raw_tier);
    if (::foundation::core::enum_name_text(tier) != ::foundation::core::TextView{"Pure"}) {
        ::fixy::report(::fixy::Sink::Err, "test_lattices_bands: enum_name(DetSafeTier{{6}}) is not Pure\n");
        return 1;
    }
    volatile int raw_bad = 200;
    if (::foundation::core::enum_name_text(static_cast<fl::DetSafeTier>(raw_bad))
        != ::foundation::core::TextView{"<unknown DetSafeTier>"}) {
        ::fixy::report(::fixy::Sink::Err, "test_lattices_bands: enum_name(DetSafeTier{{200}}) is not the sentinel\n");
        return 1;
    }
    return 0;
}
