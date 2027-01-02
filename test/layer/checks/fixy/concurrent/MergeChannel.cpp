// The compile-time checks of fixy/concurrent/MergeChannel.h.

#include <fixy/concurrent/MergeChannel.h>

#include <fixy/concurrent/HandleTraits.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/EndProof.h>
#include <foundation/Linear.h>
#include <foundation/Transfer.h>
#include <foundation/alloc/Demand.h>
#include <foundation/core/Choice.h>
#include <foundation/core/List.h>
#include <foundation/core/Ref.h>
#include <foundation/core/Region.h>

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <utility>

namespace fixy::concurrent::detail::merge_checks {

struct CheckBrand final {};
using Shape = MergeOf<std::uint64_t, LaneCells{64}, LaneCount{8}>;
using CheckChannel = Shape::channel<CheckBrand>;
using Producer = CheckChannel::ProducerEnd;
using Consumer = CheckChannel::ConsumerEnd;

// Each end is linear and owes a consume, the drop door does not end it, and a thread can own
// it (the ends).  Only an end that the caller gives up closes, and it gives its proof.
template <class End>
concept Closes = requires(End end) {
    { static_cast<End>(end).close() } -> std::same_as<::foundation::EndProof<std::remove_cvref_t<End>>>;
};
template <class End>
inline constexpr bool ends_only_at_its_close =
    ::foundation::linear::is_linear_v<End> && ::foundation::linear::owes_consume_at_end(^^End)
    && !::foundation::linear::DroppableLinear<End> && ::fixy::thread::ThreadRight<End> && !Closes<End&> && Closes<End&&>
    && !std::is_copy_constructible_v<End> && !std::is_move_assignable_v<End>;
static_assert(ends_only_at_its_close<Producer> && ends_only_at_its_close<Consumer>);

// A producer has the size that the header gives: its channel, its lane and its position.
static_assert(sizeof(Producer) == 32 && sizeof(Consumer) == 8);

// The channel states its facts as a part that holds items: the cells of each lane that the mint
// can open, many producers and one consumer.  The consumer holds back 15 pops before the publish of
// a tail, and the 16 items of a visit.  A full lane refuses, and the producer keeps the item.
using ::foundation::alloc::PlaceFacts;
using ::foundation::alloc::SideCount;
static_assert(::foundation::alloc::StatesPlaces<CheckChannel>);
constexpr PlaceFacts kFacts = CheckChannel::place_facts();
static_assert(kFacts.places.raw() == 64 * 8 && kFacts.held_by_ender.raw() == 15 + 16
              && kFacts.held_by_starter.raw() == 0 && kFacts.kept_empty.raw() == 0);
static_assert(kFacts.starters == SideCount::many && kFacts.enders == SideCount::one
              && kFacts.order == ::foundation::alloc::EndOrder::first_in_first_out
              && kFacts.when_full == ::foundation::alloc::FullAnswer::refuses);
using LoneChannel = MergeOf<std::uint64_t, LaneCells{64}, LaneCount{1}>::channel<CheckBrand>;
static_assert(LoneChannel::place_facts().starters == SideCount::one);
// The one block of the channel holds the most lanes, and each lane has its 64 items.
static_assert(::foundation::alloc::bound_part<CheckChannel>().contents.raw() == 64 * 8);
static_assert(::foundation::alloc::bound_part<CheckChannel>().memory.heap.raw() >= 64 * 8 * sizeof(std::uint64_t)
              && ::foundation::alloc::bound_part<CheckChannel>().memory.own_pages.raw() == 0);

// A pipeline reads the two poles of the channel, and the pop of the consumer is a merge.
static_assert(is_producer_handle_v<Producer> && is_consumer_handle_v<Consumer> && is_merge_consumer_handle_v<Consumer>);
static_assert(HandlesShareChannel<Producer, Consumer> && HandlesAgreeOnCapacity<Producer, Consumer>);

// Only the scope mint builds a channel.  Two threads can write it, because each door of it
// that writes takes the key of an end.
static_assert(!std::is_default_constructible_v<CheckChannel> && !std::is_move_constructible_v<CheckChannel>);
static_assert(::foundation::transfer::Synchronized<CheckChannel>);

// The bound of a shape is the bound of the list of its producers (the count of the
// producers).  A larger bound adds nothing to the channel.
template <std::size_t Most>
concept HasAShape = requires { typename MergeOf<std::uint64_t, LaneCells{64}, LaneCount{Most}>; };
static_assert(HasAShape<1> && HasAShape<1024> && !HasAShape<1025> && !HasAShape<0>);
static_assert(sizeof(CheckChannel)
              == sizeof(MergeOf<std::uint64_t, LaneCells{64}, LaneCount{1024}>::channel<CheckBrand>));

// The three lines of the ring, and one line for the ends of the two sides.
static_assert(sizeof(CheckChannel) == 4 * 64);

// The channel of Boxes.  Its ends have the marks and the sizes of the ends of a channel of
// values, and its channel adds nothing.
using BoxChannel = MergeOf<::foundation::core::Box<std::uint64_t>, LaneCells{64}, LaneCount{8}>::channel<CheckBrand>;
using BoxProducer = BoxChannel::ProducerEnd;
using BoxConsumer = BoxChannel::ConsumerEnd;
static_assert(ends_only_at_its_close<BoxProducer> && ends_only_at_its_close<BoxConsumer>);
static_assert(sizeof(BoxProducer) == sizeof(Producer) && sizeof(BoxConsumer) == sizeof(Consumer));
static_assert(sizeof(BoxChannel) == sizeof(CheckChannel) && ::foundation::transfer::Synchronized<BoxChannel>);
static_assert(is_producer_handle_v<BoxProducer> && is_merge_consumer_handle_v<BoxConsumer>);
static_assert(HandlesShareChannel<BoxProducer, BoxConsumer>);

// The cell of a Box is the address of its object, and the cells of two channels have two types.
struct OtherBrand final {};
using OtherBoxChannel =
    MergeOf<::foundation::core::Box<std::uint64_t>, LaneCells{64}, LaneCount{8}>::channel<OtherBrand>;
static_assert(sizeof(BoxChannel::cell_type) == 8 && RingValue<BoxChannel::cell_type>);
static_assert(!std::same_as<BoxChannel::cell_type, OtherBoxChannel::cell_type>);

// A Box goes into a channel when its object can go to a thread that lives longer: the object
// holds no borrow, and it is not linear, because the end of a Box drops it.
struct Borrower final {
    ::foundation::core::View<int const> text{};
};
static_assert(ChannelBox<::foundation::core::Box<int>> && !ChannelBox<int>
              && !ChannelValue<::foundation::core::Box<int>>);
static_assert(!ChannelBox<::foundation::core::Box<Borrower>>);
static_assert(!MergeItem<::foundation::core::Box<Borrower>>);

// The taker of the rest can own each Box.  A callable that only looks at it, that can throw, or
// that gives a value which the mint would drop, is no taker.
using CheckBox = ::foundation::core::Box<int>;
constexpr auto kOwns = [](CheckBox) noexcept {};
constexpr auto kOwnsAny = [](auto /*box*/) noexcept {};
constexpr auto kLooks = [](CheckBox const&) noexcept {};
constexpr auto kLooksAtAny = [](auto const& /*box*/) noexcept {};
constexpr auto kLooksAtAnRvalue = [](CheckBox const&&) noexcept {};
constexpr auto kGivesTheBoxBack = [](CheckBox box) noexcept { return box; };
constexpr auto kThrows = [](CheckBox) {};
static_assert(RestTaker<decltype(kOwns), CheckBox> && RestTaker<decltype(kOwnsAny), CheckBox>);
static_assert(!RestTaker<decltype(kLooks), CheckBox> && !RestTaker<decltype(kLooksAtAny), CheckBox>);
static_assert(!RestTaker<decltype(kLooksAtAnRvalue), CheckBox> && !RestTaker<decltype(kGivesTheBoxBack), CheckBox>);
static_assert(!RestTaker<decltype(kThrows), CheckBox>);

// The taker runs one time for each Box.  One that counts in an object of its caller or in a
// capture passes, and so does one that moves each Box into a list of its caller or reads a View.
using CheckView = ::foundation::core::View<int const>;
[[nodiscard]] consteval bool takes_each_correct_taker() {
    int sum = 0;
    ::foundation::core::FixedList<CheckBox, 4> list{};
    CheckView const view{};
    auto counts_outside = [&sum](CheckBox) noexcept { ++sum; };
    auto counts_in_itself = [count = 0](CheckBox) mutable noexcept { ++count; };
    auto moves_into_a_list = [&list](CheckBox box) noexcept { static_cast<void>(list.append(std::move(box))); };
    auto reads_a_view = [view](CheckBox) noexcept { static_cast<void>(view.size()); };
    return RestTaker<decltype(counts_outside)&, CheckBox> && RestTaker<decltype(counts_in_itself)&, CheckBox>
        && RestTaker<decltype(moves_into_a_list)&, CheckBox> && RestTaker<decltype(reads_a_view)&, CheckBox>;
}
static_assert(takes_each_correct_taker());
// One that can keep a View or a Ref of its own Box for its next call is refused.
[[nodiscard]] consteval bool takes_a_taker_that_keeps() {
    CheckView outside{};
    ::foundation::core::Option<::foundation::core::Ref<CheckBox const, CheckBrand>> const nothing =
        ::foundation::core::none;
    auto keeps_outside = [&outside](CheckBox) noexcept { static_cast<void>(outside.size()); };
    auto keeps_in_itself = [kept = CheckView{}](CheckBox) mutable noexcept { static_cast<void>(kept.size()); };
    auto keeps_its_box = [kept = nothing](CheckBox) mutable noexcept { static_cast<void>(kept.is_some()); };
    return RestTaker<decltype(keeps_outside)&, CheckBox> || RestTaker<decltype(keeps_in_itself)&, CheckBox>
        || RestTaker<decltype(keeps_its_box)&, CheckBox>;
}
static_assert(!takes_a_taker_that_keeps());

// The refusal of a send holds the Box and is linear, so its arm takes the Box back.
using Refusal = GivenBack<LaneFull, ::foundation::core::Box<int>>;
static_assert(::foundation::linear::is_linear_v<Refusal> && !std::is_copy_constructible_v<Refusal>);
static_assert(::foundation::linear::is_linear_v<SentOrBack<::foundation::core::Box<int>>>);

// The schedule of one producer beside one consumer: the last push and the end of the producer
// come together, just before the call at place event of the walks and the reads of the
// count.
struct LastPush final {
    std::uint32_t event = 0;
    std::uint32_t calls = 0;
    bool is_taken = false;

    [[nodiscard]] constexpr bool has_come() noexcept { return calls++ >= event; }
    [[nodiscard]] constexpr ::foundation::core::Option<std::uint64_t> walk() noexcept {
        if (!has_come() || is_taken) return ::foundation::core::none;
        is_taken = true;
        return ::foundation::core::Option<std::uint64_t>::some(std::uint64_t{7});
    }
};

// True when a row of receives gives the item one time and then the end of the stream.
[[nodiscard]] consteval bool gets_the_last_push(std::uint32_t event) noexcept {
    LastPush push{.event = event};
    std::uint32_t items = 0;
    bool has_ended = false;
    for (std::uint32_t receive = 0; receive < 8 && !has_ended; ++receive) {
        merge::receive_from_<std::uint64_t>([&push]() noexcept { return push.walk(); },
                                            [&push]() noexcept { return push.has_come(); })
            .match([&items](std::uint64_t item) noexcept { items += item == 7 ? 1 : 100; }, [](RingEmpty) noexcept {},
                   [&has_ended](StreamEnded) noexcept { has_ended = true; });
    }
    return has_ended && items == 1;
}
// The scope refuses a body that can only look at an end (the end of a right of
// fixy/concurrent/SlotScope.h), in a channel with a pool too.
using LateChannel = Late<Shape>::channel<CheckBrand>;
using Pool = LateChannel::PoolEnd;
template <class ConsumerWay, class ProducersWay>
struct BodyOf final {
    void operator()(CheckChannel&, ConsumerWay, ProducersWay) const noexcept;
};
template <class ConsumerWay, class PoolWay>
struct LateBodyOf final {
    void operator()(LateChannel&, ConsumerWay, LateChannel::Producers, PoolWay) const noexcept;
};
using Producers = CheckChannel::Producers;
using LateConsumer = LateChannel::ConsumerEnd;
template <class ConsumerWay, class ProducersWay>
inline constexpr bool takes_ends = slot_scope::ScopeBody<BodyOf<ConsumerWay, ProducersWay>, CheckChannel>;
template <class ConsumerWay, class PoolWay>
inline constexpr bool takes_pool = slot_scope::ScopeBody<LateBodyOf<ConsumerWay, PoolWay>, LateChannel>;
static_assert(takes_ends<Consumer, Producers> && takes_ends<Consumer&&, Producers&&>);
static_assert(!takes_ends<Consumer const&, Producers> && !takes_ends<Consumer, Producers const&>);
static_assert(takes_pool<LateConsumer, Pool> && takes_pool<LateConsumer&&, Pool&&>);
static_assert(!takes_pool<LateConsumer const&, Pool> && !takes_pool<LateConsumer, Pool const&>);

// The event at place 1 comes between the walk that finds no item and the read of the count.
static_assert(gets_the_last_push(0) && gets_the_last_push(1) && gets_the_last_push(2) && gets_the_last_push(3)
              && gets_the_last_push(4));

}  // namespace fixy::concurrent::detail::merge_checks
