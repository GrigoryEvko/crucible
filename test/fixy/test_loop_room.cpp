// The room that the proof of a loop counts for a channel (fixy/concurrent/StageNet.h), beside the
// room that the producer of the real channel gets.
//
// The loop is the one of period_loop.h, whose period stops when its items need more room than the
// channel has.  The test asks the proof for the longest period that it admits, and runs that period on
// the real channel.  One thread makes the steps of the two processes, and a round with no step ends
// the run.  So the run ends by its steps and reads no clock.

#include "memory_loop.h"
#include "period_loop.h"

#include <fixy/Core.h>
#include <fixy/Mutation.h>
#include <fixy/check/Check.h>
#include <fixy/concurrent/MergeChannel.h>
#include <fixy/concurrent/MergeRing.h>
#include <fixy/concurrent/PermissionedChannel.h>
#include <fixy/concurrent/StageNet.h>
#include <foundation/Linear.h>
#include <foundation/alloc/PlaceFacts.h>
#include <foundation/core/Choice.h>
#include <foundation/effects/Ctx.h>
#include <foundation/permissions/Permission.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace {

namespace cc = ::fixy::concurrent;
namespace eff = ::foundation::effects;
namespace perm = ::foundation::permissions;

constexpr ::fixy::TestRunnerCtx kTest{eff::testing::test()};
constexpr eff::cap::Nondet kNondet = eff::testing::test().nondet;

struct ChannelName {};

// ── The loop that the proof reads ─────────────────────────────────────────

template <class Channel, std::size_t First, std::size_t Rest>
inline constexpr bool admits_period = cc::check_loop<period_loop::Loop<Channel, First, Rest>>().is_admitted();

// The correct twins of the fixtures neg_stage_loop_counts_*: each has one item less.
static_assert(admits_period<period_loop::Ring<1, 8>, 1, 7> && !admits_period<period_loop::Ring<1, 8>, 1, 8>);
static_assert(admits_period<period_loop::Ring<2, 4>, 1, 4> && !admits_period<period_loop::Ring<2, 4>, 1, 5>);
// The correct twin of the fixture neg_stage_loop_states_no_room: the channel states its sure room.
static_assert(admits_period<period_loop::EightSurePlaces, 1, 1> && !admits_period<period_loop::EightPlaces, 1, 1>);

// ── Loops that share the places of a memory part ──────────────────────────

// With too few places the loop stops, or two contents stand in one place.  With one more place it is the
// correct twin.
template <template <std::size_t> class Loop, std::size_t Places>
inline constexpr bool admits_memory = cc::check_loop<Loop<Places>>().is_admitted();
static_assert(!admits_memory<memory_loop::SwitchOfPools, 1> && admits_memory<memory_loop::SwitchOfPools, 2>);
static_assert(!admits_memory<memory_loop::LeaseUntilFlush, 1> && admits_memory<memory_loop::LeaseUntilFlush, 2>);
static_assert(!admits_memory<memory_loop::IterationInLog, 2> && admits_memory<memory_loop::IterationInLog, 3>);
static_assert(!admits_memory<memory_loop::KeptBuffer, 1> && admits_memory<memory_loop::KeptBuffer, 2>);

// A loop holds each wait of its stages on a cell, over the handles of a stage and over the edges of a
// graph.
using memory_loop::OtherRoom;
static_assert(cc::check_loop<memory_loop::SeenWait>().is_admitted()
              && !cc::check_loop<memory_loop::UnseenWait>().is_admitted());
static_assert(cc::check_loop<memory_loop::EdgesOfWaitingStage<memory_loop::Room>>().is_admitted()
              && !cc::check_loop<memory_loop::EdgesOfWaitingStage<memory_loop::Memory<OtherRoom, 1>>>().is_admitted());

// The items of the longest period that the proof admits, when the receiver takes First items first.
template <class Channel, std::size_t First, std::size_t Rest = 0>
[[nodiscard]] consteval std::size_t count_longest_period() noexcept {
    if constexpr (admits_period<Channel, First, Rest + 1>) {
        return count_longest_period<Channel, First, Rest + 1>();
    } else {
        return First + Rest;
    }
}

// ── The run on the real channel ───────────────────────────────────────────

// The period of one run: all its items, and the items that the receiver takes before its wait.
struct Period {
    std::size_t items = 0;
    std::size_t first = 0;
};

// The period with the items of the longest one that the proof admits, and more items than it.
template <class Channel, std::size_t First>
[[nodiscard]] constexpr Period period_of(std::size_t more) noexcept {
    constexpr std::size_t longest = count_longest_period<Channel, First>();
    return Period{.items = longest + more, .first = First};
}

// The steps that the two processes made before they ended or stopped.
struct PeriodRun {
    std::size_t pushed = 0;
    std::size_t taken = 0;
    bool has_signal = false;
    bool is_signal_taken = false;

    [[nodiscard]] constexpr bool is_through(Period period) const noexcept {
        return pushed == period.items && taken == period.items && is_signal_taken;
    }
};

// True when the receive gave an item.
template <class Received>
[[nodiscard]] bool gives_item(Received received) noexcept {
    return std::move(received).match([](int) noexcept { return true; }, [](cc::RingEmpty) noexcept { return false; },
                                     [](cc::StreamEnded) noexcept { return false; });
}

// Runs one period, and reports its steps.  push(sender) and take(receiver) are one try of a push and
// of a receive, and each gives true for a step.  The run lends the two ends, so no closure captures a
// linear end.  In each round the sender runs ahead until a push finds no room, and
// then the receiver tries one step.  So a cell that loses an item loses it here.  True when the period
// went through.  Complexity: linear in the items.
template <class Sender, class Receiver, class Push, class Take>
[[nodiscard]] bool goes_through(::fixy::TextView name, Period period, Sender& sender, Receiver& receiver,
                                Push const& push, Take const& take) noexcept {
    PeriodRun run{};
    bool has_moved = true;
    while (has_moved && !run.is_through(period)) {
        has_moved = false;
        while (run.pushed < period.items && push(sender)) {
            ++run.pushed;
            has_moved = true;
        }
        if (run.pushed == period.items && !run.has_signal) {
            run.has_signal = true;
            has_moved = true;
        }
        if (run.taken == period.first && !run.is_signal_taken) {
            run.is_signal_taken = run.has_signal;
            has_moved = has_moved || run.is_signal_taken;
        } else if (run.taken < period.items && take(receiver)) {
            ++run.taken;
            has_moved = true;
        }
    }
    ::fixy::report(::fixy::Sink::Out, "  {}: {} items, {} before the wait: pushed {}, taken {}\n", name, period.items,
                   period.first, run.pushed, run.taken);
    return run.is_through(period);
}

// The same over a cell with no linear end, which the two closures can name.
template <class Push, class Take>
[[nodiscard]] bool goes_through(::fixy::TextView name, Period period, Push const& push, Take const& take) noexcept {
    ::foundation::core::Unit no_end{};
    return goes_through(
        name, period, no_end, no_end, [&push](::foundation::core::Unit&) noexcept { return push(); },
        [&take](::foundation::core::Unit&) noexcept { return take(); });
}

// ── The channels ──────────────────────────────────────────────────────────

// Each kind runs a period on a new channel, with more items than the longest admitted one.  A channel
// takes the brand of the root of its call site, so its type exists only in the function of the run.

template <std::size_t Cells>
struct Wire {
    template <std::size_t First>
    [[nodiscard]] static bool runs(std::size_t more) noexcept {
        auto root = perm::mint_permission_root<cc::channel_tag::Whole<cc::ChannelForm::wire, ChannelName>>();
        using Channel = cc::channel_t<int, Cells, decltype(root)>;
        Channel wire{};
        auto [producer_perm, consumer_perm] =
            perm::mint_permission_split<typename Channel::producer_tag, typename Channel::consumer_tag>(
                std::move(root));
        bool is_through = false;
        cc::with_ends(wire, std::move(producer_perm), std::move(consumer_perm),
                      [&is_through, more](auto producer, auto consumer) noexcept {
                          is_through = goes_through(
                              "wire", period_of<Channel, First>(more), producer, consumer,
                              [](auto& end) noexcept { return end.try_push(1); },
                              [](auto& end) noexcept { return gives_item(end.try_receive()); });
                          static_cast<void>(std::move(producer).close());
                          ::foundation::linear::drop(std::move(consumer));
                      });
        return is_through;
    }
};

// One process sends, so it holds one lane, and the other lanes end before the run.
template <std::size_t Lanes, std::size_t Cells>
struct LaneSet {
    template <std::size_t First>
    [[nodiscard]] static bool runs(std::size_t more) noexcept {
        auto root = perm::mint_permission_root<cc::channel_tag::Whole<cc::ChannelForm::lanes, ChannelName>>();
        using Channel = cc::channel_t<int, Cells, decltype(root), cc::LaneCount{Lanes}>;
        auto [producer_root, consumer_perm] =
            perm::mint_permission_split<typename Channel::producer_tag, typename Channel::consumer_tag>(
                std::move(root));
        auto parts = cc::mint_lanes_channel<Channel>(std::move(producer_root));
        auto& channel = parts.channel();
        bool is_through = false;
        cc::with_consumer(
            channel, std::move(consumer_perm),
            [&is_through, more,
             lanes = parts.take_lanes().expect("the first take gives the first set")](auto opened) mutable noexcept {
                auto [lane, ... others] = std::move(lanes);
                (::foundation::linear::drop(std::move(others)), ...);
                static_cast<void>(
                    cc::with_producer(
                        kNondet, std::move(lane),
                        [&is_through, more, consumer = std::move(opened)](auto producer) mutable noexcept {
                            is_through = goes_through(
                                "lanes", period_of<Channel, First>(more), producer, consumer,
                                [](auto& end) noexcept { return end.try_push(1); },
                                [](auto& end) noexcept { return gives_item(end.try_receive()); });
                            ::foundation::linear::drop(std::move(consumer));
                        })
                        .expect("the pool lends a producer while its root is in the pool"));
            });
        return is_through;
    }
};

// One of the two producers closes before the run.
template <std::size_t Cells>
struct Merge {
    using Shape = cc::MergeOf<int, cc::LaneCells{Cells}, cc::LaneCount{2}>;

    template <std::size_t First>
    [[nodiscard]] static bool runs(std::size_t more) noexcept {
        return cc::mint_merge<Shape>(eff::testing::test().alloc, Shape::producer_count::template constant<2>(),
                                     [more](auto& channel, auto consumer, auto producers) noexcept {
                                         using Channel = std::remove_cvref_t<decltype(channel)>;
                                         auto second = producers.take_last().expect("the list holds two producers");
                                         auto producer = producers.take_last().expect("the list holds two producers");
                                         static_cast<void>(std::move(second).close());
                                         bool const is_through = goes_through(
                                             "merge", period_of<Channel, First>(more), producer, consumer,
                                             [](auto& end) noexcept { return end.try_push(1); },
                                             [](auto& end) noexcept { return gives_item(end.try_receive(kNondet)); });
                                         static_cast<void>(std::move(producer).close());
                                         static_cast<void>(std::move(consumer).close());
                                         std::move(producers).expect_empty("the list held two producers");
                                         return is_through;
                                     });
    }
};

// A merge ring whose constructor takes the count of its lanes.  It has no facts of its type alone, so
// the proof reads its constant sure_room.  One of the three lanes has a writer.
template <std::size_t Cells>
struct LaneBlock {
    struct Owner {
        template <class Ring>
        [[nodiscard]] static typename Ring::ConsumerProof consumer() noexcept {
            return typename Ring::ConsumerProof{};
        }
    };
    using Ring = cc::MergeRing<int, cc::LaneCells{Cells}, cc::lanes_of_the_mint, Owner>;
    static_assert(!::foundation::alloc::StatesPlaces<Ring> && ::foundation::alloc::StatesSureRoom<Ring>);

    template <std::size_t First>
    [[nodiscard]] static bool runs(std::size_t more) noexcept {
        Ring ring{eff::testing::test().alloc, cc::MintedLaneCount::constant<3>()};
        typename Ring::ConsumerProof const proof = Owner::template consumer<Ring>();
        auto writer = ring.open_next_lane(proof);
        return goes_through(
            "lane block", period_of<Ring, First>(more), [&writer]() noexcept { return writer.try_push(1); },
            [&ring, &proof]() noexcept { return ring.try_pop(proof, kNondet).is_some(); });
    }
};

// A mailbox of one word, whose post takes only an empty word.  So its poster waits for room, as the
// poster of a marked link does.
class Slot {
    ::fixy::Atomic<std::uint32_t> word_{};

public:
    static constexpr std::size_t sure_room = 1;
    [[nodiscard]] bool try_post() noexcept { return word_.cas_acq_rel(0, 1).is_ok(); }
    [[nodiscard]] bool try_take() noexcept { return word_.cas_acq_rel(1, 0).is_ok(); }
};
struct Mailbox {
    struct SlotName {};
    using Cell = cc::LoopCell<SlotName, Slot>;

    template <std::size_t First>
    [[nodiscard]] static bool runs(std::size_t more) noexcept {
        Slot slot{};
        return goes_through(
            "mailbox", period_of<Cell, First>(more), [&slot]() noexcept { return slot.try_post(); },
            [&slot]() noexcept { return slot.try_take(); });
    }
};

// The store of a flag waits for nothing.  A sender that sets it two times loses a signal, and the proof
// refuses that loop.
static_assert(cc::check_loop<period_loop::Loop<period_loop::Flag, 1, 1>>().says(
    "order: sender sends 'channel 0' step 1 with no wait, and nothing makes sure that receiver took step 0 first.  The "
    "send can replace a content that nobody took."));
[[nodiscard]] bool runs_over_a_flag() noexcept {
    ::fixy::Atomic<bool> flag{};
    return goes_through(
        "flag", Period{.items = 2, .first = 1},
        [&flag]() noexcept {
            flag.store_release(true);
            return true;
        },
        [&flag]() noexcept { return flag.cas_acq_rel(true, false).is_ok(); });
}
// One signal in a period loses too, because the sender can set the flag of the next period.
static_assert(cc::check_loop<period_loop::Loop<period_loop::Flag, 1, 0>>().says(
    "order: sender sends 'channel 0' step 0 with no wait, and nothing makes sure that receiver took step 0 of the "
    "period before it.  The send can replace a content that nobody took."));

// A sender that waits for an answer loses none, and the proof finds the order through the answer.  The
// sender runs ahead as far as it can, for 40 signals.
static_assert(cc::check_loop<period_loop::AnsweredLoop>().is_admitted());
[[nodiscard]] bool runs_with_an_answer() noexcept {
    constexpr std::size_t signals = 40;
    ::fixy::Atomic<bool> flag{};
    ::fixy::Atomic<bool> answer{};
    std::size_t sent = 0;
    std::size_t taken = 0;
    bool does_wait = false;
    bool has_moved = true;
    while (has_moved) {
        has_moved = false;
        while (sent < signals && !does_wait) {
            flag.store_release(true);
            ++sent;
            does_wait = true;
            has_moved = true;
            if (answer.cas_acq_rel(true, false).is_ok()) does_wait = false;
        }
        if (flag.cas_acq_rel(true, false).is_ok()) {
            ++taken;
            answer.store_release(true);
            has_moved = true;
        }
        if (does_wait && answer.cas_acq_rel(true, false).is_ok()) {
            does_wait = false;
            has_moved = true;
        }
    }
    ::fixy::report(::fixy::Sink::Out, "  flag with an answer: sent {}, taken {}\n", sent, taken);
    return sent == signals && taken == signals;
}

// Each of two arms keeps the order alone.  In the first arm the receiver asks for a signal, and in the
// second one it answers.  The step from the first arm to the second one has no such order, because the
// receiver took the last signal and told nobody.
struct AskName {};
using Ask = cc::LoopCell<AskName, Slot>;
using AskArm =
    cc::StageLoop<cc::LoopProcess<period_loop::SenderName, cc::ReceivesOn<Ask>, cc::SendsOn<period_loop::Flag>>,
                  cc::LoopProcess<period_loop::ReceiverName, cc::SendsOn<Ask>, cc::ReceivesOn<period_loop::Flag>>>;
static_assert(cc::check_arms<AskArm>().is_admitted() && cc::check_arms<period_loop::AnsweredLoop>().is_admitted());
static_assert(cc::check_arms<AskArm, period_loop::AnsweredLoop>().says(
    "arms: from arm 0 to arm 1: sender sends 'channel 0' step 0 with no wait, and nothing makes sure that receiver "
    "took step 0 of the period before it.  The send can replace a content that nobody took."));

// A count that a sender steps and a receiver waits on.  A step finds no full count, so the proof has no
// longest period, and a period of many items goes through.
[[nodiscard]] bool runs_over_a_count() noexcept {
    using Count = ::fixy::AtomicMonotonic<std::uint64_t>;
    struct CountName {};
    using Cell = cc::LoopCell<CountName, Count>;
    constexpr std::size_t rest = 39;
    static_assert(Cell::sure_room == ~std::size_t{0} && admits_period<Cell, 1, rest>);
    auto count = ::fixy::mint_atomic_monotonic<std::uint64_t>(0);
    std::uint64_t waited_for = 0;
    return goes_through(
        "count", Period{.items = 1 + rest, .first = 1},
        [&count]() noexcept {
            static_cast<void>(count.bump());
            return true;
        },
        [&count, &waited_for]() noexcept {
            if (count.get() <= waited_for) return false;
            ++waited_for;
            return true;
        });
}

// Runs the longest period that the proof admits, for each count of items before the wait from 1 on.
// True when each of them goes through.
template <class Kind, std::size_t... First>
[[nodiscard]] bool run_longest_periods(std::index_sequence<First...>) noexcept {
    bool is_sound = true;
    ((is_sound = Kind::template runs<First + 1>(0) && is_sound), ...);
    return is_sound;
}

}  // namespace

int main() {
    bool is_sound = run_longest_periods<Wire<8>>(std::make_index_sequence<2>{});
    // The receiver holds back one item of a lane of 8 cells, and up to three of a lane of 16.
    is_sound = run_longest_periods<LaneSet<1, 8>>(std::make_index_sequence<2>{}) && is_sound;
    is_sound = run_longest_periods<LaneSet<1, 16>>(std::make_index_sequence<4>{}) && is_sound;
    // The sender holds one lane, and the channel has two.
    is_sound = run_longest_periods<LaneSet<2, 4>>(std::make_index_sequence<2>{}) && is_sound;
    is_sound = run_longest_periods<Merge<8>>(std::make_index_sequence<2>{}) && is_sound;
    is_sound = run_longest_periods<LaneBlock<8>>(std::make_index_sequence<2>{}) && is_sound;
    is_sound = run_longest_periods<Mailbox>(std::make_index_sequence<2>{}) && is_sound;
    is_sound = runs_over_a_count() && is_sound;
    is_sound = runs_with_an_answer() && is_sound;
    CRUCIBLE_TEST_ASSERT(kTest, is_sound && "the proof admits a loop that stops on the real channel");

    // One item more stops where the receiver holds back the most.  So the proof refuses no longer
    // period that goes through for each count of items before the wait.
    CRUCIBLE_TEST_ASSERT(kTest, !Wire<8>::runs<1>(1));
    CRUCIBLE_TEST_ASSERT(kTest, !(LaneSet<1, 8>::runs<1>(1)));
    CRUCIBLE_TEST_ASSERT(kTest, !(LaneSet<1, 16>::runs<3>(1)));
    CRUCIBLE_TEST_ASSERT(kTest, !(LaneSet<2, 4>::runs<1>(1)));
    CRUCIBLE_TEST_ASSERT(kTest, !Merge<8>::runs<1>(1));
    CRUCIBLE_TEST_ASSERT(kTest, !LaneBlock<8>::runs<1>(1));
    CRUCIBLE_TEST_ASSERT(kTest, !Mailbox::runs<1>(1));
    // The loop over a flag that the proof refuses loses its second signal.
    CRUCIBLE_TEST_ASSERT(kTest, !runs_over_a_flag());
    ::fixy::check::pass(kTest, "test_loop_room: all tests passed\n");
    return 0;
}
