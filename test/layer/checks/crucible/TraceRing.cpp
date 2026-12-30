// The compile-time checks of crucible/TraceRing.h.

#include <crucible/TraceRing.h>

#include <fixy/Ctx.h>

#include <cstddef>
#include <meta>
#include <type_traits>

namespace crucible {

namespace tracering_hw {

static_assert(kPrefetchLocality >= 0 && kPrefetchLocality <= 3, "prefetch locality must be in [0, 3], the "
                                                                "__builtin_prefetch third-argument domain");

static_assert(::fixy::atom::IsAtom<InstructionTier> && InstructionTier::axis == ::fixy::Axis::HwInstruction,
              "the ring's instruction tier is a shipped atom of the HwInstruction axis");
static_assert(!::fixy::atom::hw::at_or_above(InstructionTier::tier,
                                             ::fixy::atom::hw::HwInstruction::NonDeterministicTsc),
              "the append runs on the hot path, which refuses the timestamp and privileged tiers");

}  // namespace tracering_hw

// Each counter owns its cache line, the box of the slots and the parked word
// follow on lines of their own, and the arrays of the slots follow in order.
// So a wrapper change that moves a field shows here and not as a slowdown.
// The members are private, so the check reads their offsets and types
// through reflection, in the order of their declaration: head_, tail_,
// drops_, slots_ and park_, and in the slots entries, meta_starts,
// scope_hashes, callsite_hashes and depths.  The members come as a constant
// array, so the loop reads no container.
static_assert(std::is_standard_layout_v<TraceRing>);

template <std::meta::info Type>
inline constexpr std::meta::info ring_members_ = std::meta::reflect_constant_array(
    std::meta::nonstatic_data_members_of(Type, std::meta::access_context::unchecked()));

template <std::meta::info Type>
[[nodiscard]] consteval std::meta::info member_at(std::size_t position) {
    std::size_t index = 0;
    for (std::meta::info const member : [:ring_members_<Type>:]) {
        if (index == position) return member;
        ++index;
    }
    return std::meta::info{};
}

template <std::meta::info Type>
[[nodiscard]] consteval std::size_t offset_at(std::size_t position) {
    return static_cast<std::size_t>(std::meta::offset_of(member_at<Type>(position)).bytes);
}

// The box of the slots: the type of member 3.
using SlotsBox = [:std::meta::type_of(member_at<^^TraceRing>(3)):];
// The slots: the element type of the box.
using RingSlots = typename SlotsBox::element_type;

static_assert(offset_at<^^TraceRing>(0) == 0 && offset_at<^^TraceRing>(1) == 64 && offset_at<^^TraceRing>(2) == 128
                  && offset_at<^^TraceRing>(3) == 192 && offset_at<^^TraceRing>(4) % 64 == 0
                  && offset_at<^^TraceRing>(4) >= 192 + sizeof(SlotsBox),
              "the counters, the box of the slots and the parked word sit on separate cache lines");

static_assert(sizeof(RingSlots) >= (5u * 1024u * 1024u) && sizeof(RingSlots) <= (6u * 1024u * 1024u),
              "the slots of a TraceRing must stay inside the 5-6 MB envelope");
static_assert(::foundation::lifetime::ValueInitWritesEachByte<RingSlots>,
              "the box of the slots takes a released span with no memset only when Slots() writes each byte");
static_assert(offset_at<^^RingSlots>(0) == 0
                  && offset_at<^^RingSlots>(1) == sizeof(TraceRing::Entry) * TraceRing::CAPACITY,
              "the parallel arrays follow the entries in order");

// The state of each side lives in its end, on a cache line of its own.  An
// end holds the Ref of its ring and then its state, so the state starts the
// second line of the end, and no line of the producer is a line of the
// consumer, of head_ or of tail_.
static_assert(alignof(TraceRing::producer_state) == 64 && sizeof(TraceRing::producer_state) == 64);
static_assert(alignof(TraceRing::consumer_state) == 64 && sizeof(TraceRing::consumer_state) == 64);
static_assert(sizeof(TraceRing::Producer) == 128 && alignof(TraceRing::Producer) == 64);
static_assert(sizeof(TraceRing::Consumer) == 128 && alignof(TraceRing::Consumer) == 64);

// The tail ring of the metadata log holds a tail for each op of a full trace
// ring (MetaLog::TAIL_CAPACITY).
static_assert(MetaLog::TAIL_CAPACITY == TraceRing::CAPACITY);

// The park of the consumer refuses a stop that can keep a View of its own local, in an
// object of the caller or in itself.  It takes a lambda that holds a View by value, and a
// const object of a class with a View.  The compiler builds the park of the lambda, because
// the refusal of a correct stop would stand inside it.
template <class Kept>
struct StopThatWrites {
    ::fixy::Option<Kept>& kept;
    bool operator()() const noexcept { return kept.is_some(); }
};
struct StopThatKeeps {
    ::fixy::View<int const> kept{};
    bool operator()() noexcept { return kept.size() == 0; }
};
template <class Stop>
concept ParksUntil =
    requires(TraceRing::Consumer& consumer, ::fixy::BgLoadCtx const& ctx, TraceRing::ParkBound const& bound,
             Stop stop) { TraceRing::park_consumer(consumer, ctx, bound, static_cast<Stop&&>(stop)); };
static_assert(ParksUntil<StopThatWrites<int>> && !ParksUntil<StopThatWrites<::fixy::View<int const>>>);
struct StopWithAView {
    ::fixy::View<int const> seen{};
    bool operator()() const noexcept { return seen.size() == 0; }
};
static_assert(!ParksUntil<StopThatKeeps> && !ParksUntil<StopWithAView> && ParksUntil<StopWithAView const&>);
[[maybe_unused]] static ::fixy::concurrent::ParkEnd park_with_a_view(TraceRing::Consumer& consumer,
                                                                     ::fixy::BgLoadCtx const& ctx,
                                                                     TraceRing::ParkBound const& bound,
                                                                     ::fixy::View<int const> seen) noexcept {
    return TraceRing::park_consumer(consumer, ctx, bound, [seen]() noexcept { return seen.size() == 0; });
}

// The ring as a part that holds ops: a full ring refuses an op and counts it, and no side holds
// anything back between two calls.
static_assert(::foundation::alloc::StatesPlaces<TraceRing>);
static_assert(TraceRing::place_facts().places.raw() == TraceRing::CAPACITY
              && TraceRing::place_facts().order == ::foundation::alloc::EndOrder::first_in_first_out
              && TraceRing::place_facts().when_full == ::foundation::alloc::FullAnswer::refuses
              && TraceRing::place_facts().held_by_starter.raw() == 0
              && TraceRing::place_facts().held_by_ender.raw() == 0);

}  // namespace crucible
