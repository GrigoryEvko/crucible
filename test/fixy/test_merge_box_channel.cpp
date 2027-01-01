// Tests of the merge channel of Boxes (the channel of Boxes of fixy/concurrent/
// MergeChannel.h).
//
//   walk_the_boxes   A push, a push into a full lane, a receive and the end of the stream, in
//                    a fixed order of the steps.  A full lane gives the same object back.
//   walk_the_rest    The consumer closes before it received each Box.  on_rest gets the Boxes
//                    that are left, also one that a lane took after the close.  They come lane
//                    by lane, and those of one lane in the order of their pushes.
//   wait_in_a_pool   A pool withdraws and comes back while a Box waits in a lane.  That Box and
//                    the one of a later producer reach on_rest.
//   lose_an_end      A producer or the consumer ends with no close, and its destructor ends the
//                    process before the mint touches a lane.
//   race_the_end     Each producer is on a thread of its own and gives each of its Boxes.  The
//                    consumer gets each one, in the order of its producer.
//   race_the_close   The consumer closes after some Boxes, and each producer sends until it
//                    learns that.  Each Box goes to a receive, to on_rest or back to its
//                    producer, and to one of them only.
//
// Each parcel counts its life, so an object that ends two times or never makes the count
// wrong.  The tsan preset runs the same binary, and it sees a read of an object that no
// order puts after its write.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/concurrent/EventCount.h>
#include <fixy/concurrent/HandleTraits.h>
#include <fixy/concurrent/MergeChannel.h>
#include <fixy/concurrent/ProducerPool.h>
#include <fixy/os/ThreadTasks.h>

#include <foundation/Platform.h>
#include <foundation/effects/Ctx.h>

#include <cstdint>
#include <type_traits>
#include <utility>

#include "slot_rig.h"

namespace {

namespace c = ::fixy::concurrent;
namespace eff = ::foundation::effects;
using ::slot_rig::WorkerCtx;

constexpr ::fixy::TestRunnerCtx kTest{eff::testing::test()};
constexpr eff::cap::Nondet kNondet = eff::testing::test().nondet;

// The count of the live parcels, on each thread.
::fixy::Atomic<std::int64_t> live_parcels{0};

class Parcel {
    std::uint64_t label_ = 0;

public:
    explicit Parcel(std::uint64_t label) noexcept : label_{label} {
        static_cast<void>(live_parcels.fetch_add_acq_rel(1));
    }
    Parcel(Parcel const&) = delete("a parcel ends one time, so it has one owner");
    Parcel& operator=(Parcel const&) = delete("a parcel ends one time, so it has one owner");
    ~Parcel() { static_cast<void>(live_parcels.fetch_sub_acq_rel(1)); }

    [[nodiscard]] std::uint64_t label() const noexcept { return label_; }
};
using Box = ::fixy::Box<Parcel>;

[[nodiscard]] Box make_parcel(std::uint64_t label) noexcept {
    return ::fixy::mint_box<Parcel>(eff::testing::test().alloc, label);
}
[[nodiscard]] std::uint64_t label_of(Box const& box) noexcept {
    return ::foundation::core::with_view(box, [](Parcel const& parcel) noexcept { return parcel.label(); });
}

// The codes of an answer with no parcel.  No test uses such a label.
constexpr std::uint64_t kNothing = ~std::uint64_t{0};
constexpr std::uint64_t kEnded = ~std::uint64_t{1};

[[nodiscard]] std::uint64_t code_of(::fixy::Option<Box> box) noexcept {
    return std::move(box).match([](Box held) noexcept { return label_of(held); }, []() noexcept { return kNothing; });
}
[[nodiscard]] std::uint64_t code_of(c::Received<Box> got) noexcept {
    return std::move(got).match([](Box held) noexcept { return label_of(held); },
                                [](c::RingEmpty) noexcept { return kNothing; },
                                [](c::StreamEnded) noexcept { return kEnded; });
}

// The case of a send, and the label of the parcel that came back.
enum class Went : std::uint8_t {
    taken,
    full,
    gone,
};
struct SendCode final {
    Went went = Went::taken;
    std::uint64_t back = kNothing;
    [[nodiscard]] friend constexpr bool operator==(SendCode, SendCode) noexcept = default;
};
[[nodiscard]] SendCode code_of(c::SentOrBack<Box> sent) noexcept {
    return std::move(sent).match([](c::ItemTaken) noexcept { return SendCode{}; },
                                 [](c::GivenBack<c::LaneFull, Box> back) noexcept {
                                     return SendCode{Went::full, label_of(std::move(back).take_item())};
                                 },
                                 [](c::GivenBack<c::ConsumerGone, Box> back) noexcept {
                                     return SendCode{Went::gone, label_of(std::move(back).take_item())};
                                 });
}

void walk_the_boxes() noexcept {
    using Shape = c::MergeOf<Box, c::LaneCells{2}, c::LaneCount{4}>;
    std::uint32_t rest = 0;
    bool const is_walked = c::mint_merge<Shape>(
        eff::testing::test().alloc, kNondet, Shape::producer_count::constant<2>(), [&rest](Box) noexcept { ++rest; },
        [](auto& channel, auto consumer, auto producers) noexcept {
            auto second = producers.take_last().expect("the list holds two producers");
            auto first = producers.take_last().expect("the list holds two producers");
            // The two ends have the shapes that a stage reads, with a Box as the payload.
            static_assert(c::is_producer_handle_v<decltype(first)>);
            static_assert(c::is_merge_consumer_handle_v<decltype(consumer)>);
            static_assert(std::is_same_v<c::producer_handle_value_t<decltype(first)>, Box>);
            CRUCIBLE_TEST_ASSERT(kTest, code_of(consumer.try_receive(kNondet)) == kNothing);
            CRUCIBLE_TEST_ASSERT(kTest, code_of(first.try_push(make_parcel(1))) == kNothing);
            CRUCIBLE_TEST_ASSERT(kTest, code_of(first.try_push(make_parcel(2))) == kNothing);
            CRUCIBLE_TEST_ASSERT(kTest, code_of(first.try_push(make_parcel(3))) == 3);
            CRUCIBLE_TEST_ASSERT(kTest, live_parcels.load_acquire() == 2);
            CRUCIBLE_TEST_ASSERT(kTest, code_of(second.try_push(make_parcel(4))) == kNothing);
            CRUCIBLE_TEST_ASSERT(kTest, code_of(consumer.try_receive(kNondet)) == 1);
            CRUCIBLE_TEST_ASSERT(kTest, code_of(consumer.try_pop(kNondet)) == 2);
            static_cast<void>(std::move(first).close());
            CRUCIBLE_TEST_ASSERT(kTest, code_of(consumer.try_receive(kNondet)) == 4);
            CRUCIBLE_TEST_ASSERT(kTest, live_parcels.load_acquire() == 0 && !channel.has_ended());
            CRUCIBLE_TEST_ASSERT(kTest, code_of(second.try_push(make_parcel(5))) == kNothing);
            static_cast<void>(std::move(second).close());
            CRUCIBLE_TEST_ASSERT(kTest, code_of(consumer.try_receive(kNondet)) == 5);
            CRUCIBLE_TEST_ASSERT(kTest, code_of(consumer.try_receive(kNondet)) == kEnded);
            static_cast<void>(std::move(consumer).close());
            std::move(producers).expect_empty("the list held two producers");
            return true;
        });
    CRUCIBLE_TEST_ASSERT(kTest, is_walked && rest == 0 && live_parcels.load_acquire() == 0);
}

void walk_the_rest() noexcept {
    using Shape = c::MergeOf<Box, c::LaneCells{2}, c::LaneCount{2}>;
    // The labels of the parcels that are left, one decimal digit for each, in their order.
    std::uint64_t rest = 0;
    static_cast<void>(c::mint_merge<Shape>(
        eff::testing::test().alloc, kNondet, Shape::producer_count::constant<2>(),
        [&rest](Box box) noexcept { rest = rest * 10 + label_of(box); },
        [](auto&, auto consumer, auto producers) noexcept {
            auto second = producers.take_last().expect("the list holds two producers");
            auto first = producers.take_last().expect("the list holds two producers");
            CRUCIBLE_TEST_ASSERT(kTest, code_of(first.try_send(make_parcel(1))) == SendCode{});
            CRUCIBLE_TEST_ASSERT(kTest, code_of(first.try_send(make_parcel(2))) == SendCode{});
            CRUCIBLE_TEST_ASSERT(kTest, (code_of(first.try_send(make_parcel(3))) == SendCode{Went::full, 3}));
            CRUCIBLE_TEST_ASSERT(kTest, code_of(consumer.try_receive(kNondet)) == 1);
            CRUCIBLE_TEST_ASSERT(kTest, code_of(second.try_send(make_parcel(4))) == SendCode{});
            static_cast<void>(std::move(consumer).close());
            // Each lane still has room for one parcel, and takes it.  Nobody receives it.
            CRUCIBLE_TEST_ASSERT(kTest, code_of(first.try_send(make_parcel(5))) == SendCode{});
            CRUCIBLE_TEST_ASSERT(kTest, code_of(second.try_push(make_parcel(6))) == kNothing);
            CRUCIBLE_TEST_ASSERT(kTest, (code_of(first.try_send(make_parcel(7))) == SendCode{Went::gone, 7}));
            CRUCIBLE_TEST_ASSERT(kTest, (code_of(first.try_send(make_parcel(8))) == SendCode{Went::gone, 8}));
            CRUCIBLE_TEST_ASSERT(kTest, code_of(second.try_push(make_parcel(9))) == 9);
            CRUCIBLE_TEST_ASSERT(kTest, live_parcels.load_acquire() == 4);
            static_cast<void>(std::move(first).close());
            static_cast<void>(std::move(second).close());
            std::move(producers).expect_empty("the list held two producers");
        }));
    // The cursor of the consumer stood at the first lane.
    CRUCIBLE_TEST_ASSERT(kTest, rest == 2546);
    CRUCIBLE_TEST_ASSERT(kTest, live_parcels.load_acquire() == 0);
}

void wait_in_a_pool() noexcept {
    using Shape = c::Late<c::MergeOf<Box, c::LaneCells{2}, c::LaneCount{1}>>;
    std::uint64_t rest = 0;
    static_cast<void>(c::mint_merge<Shape>(
        eff::testing::test().alloc, kNondet, Shape::producer_count::constant<1, 1>(),
        [&rest](Box box) noexcept { rest = rest * 10 + label_of(box); },
        [](auto&, auto consumer, auto producers, auto minted_pool) noexcept {
            using Pool = decltype(minted_pool);
            auto first = producers.take_last().expect("the list holds one producer");
            CRUCIBLE_TEST_ASSERT(kTest, code_of(first.try_send(make_parcel(1))) == SendCode{});
            static_cast<void>(std::move(first).close());
            Pool pool =
                std::move(minted_pool)
                    .withdraw()
                    .match([](typename Pool::AtRest at_rest) noexcept { return std::move(at_rest).give_back(); },
                           [](Pool) noexcept -> Pool { ::fixy::fatal("no producer lives"); });
            CRUCIBLE_TEST_ASSERT(kTest, live_parcels.load_acquire() == 1);
            auto late = pool.open(kNondet).expect("the lane is free");
            CRUCIBLE_TEST_ASSERT(kTest, code_of(late.try_send(make_parcel(2))) == SendCode{});
            CRUCIBLE_TEST_ASSERT(kTest, (code_of(late.try_send(make_parcel(3))) == SendCode{Went::full, 3}));
            static_cast<void>(std::move(late).close());
            static_cast<void>(std::move(pool).close());
            static_cast<void>(std::move(consumer).close());
            std::move(producers).expect_empty("the list held one producer");
        }));
    CRUCIBLE_TEST_ASSERT(kTest, rest == 12 && live_parcels.load_acquire() == 0);
}

// A holder whose member returns early, so its end is lost and no rule sees it (the ends of
// fixy/concurrent/MergeChannel.h).
template <class End>
struct ForgetfulHolder final {
    End end;

    void finish(bool is_early) && noexcept {
        if (is_early) return;
        static_cast<void>(std::move(end).close());
    }
};

template <bool LosesTheConsumer>
void lose_an_end() noexcept {
    using Shape = c::MergeOf<Box, c::LaneCells{2}, c::LaneCount{1}>;
    static_cast<void>(c::mint_merge<Shape>(
        eff::testing::test().alloc, kNondet, Shape::producer_count::constant<1>(), [](Box) noexcept {},
        [](auto&, auto consumer, auto producers) noexcept {
            ForgetfulHolder producer{producers.take_last().expect("the list holds one producer")};
            ForgetfulHolder receiver{std::move(consumer)};
            std::move(producer).finish(!LosesTheConsumer);
            std::move(receiver).finish(LosesTheConsumer);
            std::move(producers).expect_empty("the list held one producer");
        }));
}

constexpr std::size_t kMostProducers = 16;
constexpr std::uint32_t kParcelsEach = 40;
using RaceShape = c::MergeOf<Box, c::LaneCells{4}, c::LaneCount{kMostProducers}>;

// Each parcel of a race holds its producer in the high word and its place in the low word.
[[nodiscard]] Box make_race_parcel(::fixy::thread::BesideIndex producer, std::uint32_t place) noexcept {
    return make_parcel(std::uint64_t{producer.raw()} << 32 | place);
}

template <class Producer>
void push_until_taken(Producer& producer, Box box) noexcept {
    ::fixy::Option<Box> back = producer.try_push(std::move(box));
    while (back.is_some()) {
        CRUCIBLE_SPIN_PAUSE;
        back = producer.try_push(back.take().expect("the loop found a parcel"));
    }
}

// What a consumer got: the count, and whether each parcel came at the next place.
class Arrivals {
    ::fixy::FixedArray<std::uint32_t, kMostProducers> next_{};
    std::uint32_t count_ = 0;
    bool is_in_order_ = true;

public:
    void take(Box box) noexcept {
        std::uint64_t const label = label_of(box);
        auto const producer = ::fixy::Index<kMostProducers>::check(label >> 32).expect("a parcel names its producer");
        is_in_order_ = is_in_order_ && next_.at(producer) == (label & 0xFFFFFFFFU);
        next_.set(producer, next_.at(producer) + 1);
        ++count_;
    }
    [[nodiscard]] std::uint32_t count() const noexcept { return count_; }
    [[nodiscard]] bool is_in_order() const noexcept { return is_in_order_; }
};

void race_the_end(std::uint32_t producer_count) noexcept {
    WorkerCtx const ctx{eff::testing::bg()};
    c::EventCount events{};
    std::uint32_t rest = 0;
    Arrivals const got = c::mint_merge<RaceShape>(
        eff::testing::test().alloc, kNondet,
        RaceShape::producer_count::check(producer_count).expect("the race has 1 to 16 producers"),
        [&rest](Box) noexcept { ++rest; },
        [&ctx, &events](auto&, auto consumer, auto producers) noexcept {
            auto const push_and_end = [&events](::fixy::thread::BesideIndex index, auto producer,
                                                auto const& own_ctx) noexcept {
                for (std::uint32_t place = 0; place < kParcelsEach; ++place) {
                    push_until_taken(producer, make_race_parcel(index, place));
                    events.notify_all(own_ctx);
                }
                auto proof = std::move(producer).close();
                events.notify_all(own_ctx);
                return proof;
            };
            auto receive = [&ctx, &events, own = std::move(consumer)]() mutable noexcept {
                Arrivals arrivals{};
                bool has_ended = false;
                while (!has_ended)
                    own.template receive_waiting<::slot_rig::ParkAtOnce>(ctx, events, kNondet)
                        .match([&arrivals](Box box) noexcept { arrivals.take(std::move(box)); },
                               [&has_ended](c::StreamEnded) noexcept { has_ended = true; });
                static_cast<void>(std::move(own).close());
                return arrivals;
            };
            return ::fixy::thread::run_beside_rights(ctx, ::fixy::thread::ThreadOptions{}, std::move(producers),
                                                     push_and_end, std::move(receive))
                .match([](Arrivals arrivals) noexcept { return arrivals; },
                       [](auto /*refusal*/) noexcept -> Arrivals { ::fixy::fatal("the door starts each producer"); });
        });
    CRUCIBLE_TEST_ASSERT(kTest, got.is_in_order() && got.count() == producer_count * kParcelsEach && rest == 0);
    CRUCIBLE_TEST_ASSERT(kTest, live_parcels.load_acquire() == 0);
}

// The parcels that the lanes of a race took.
::fixy::Atomic<std::uint32_t> taken_parcels{0};

void race_the_close(std::uint32_t producer_count) noexcept {
    WorkerCtx const ctx{eff::testing::bg()};
    std::uint32_t const taken_before = taken_parcels.load_acquire();
    std::uint32_t rest = 0;
    std::uint32_t const received = c::mint_merge<RaceShape>(
        eff::testing::test().alloc, kNondet,
        RaceShape::producer_count::check(producer_count).expect("the race has 1 to 16 producers"),
        [&rest](Box box) noexcept {
            CRUCIBLE_TEST_ASSERT(kTest, label_of(box) >> 32 < kMostProducers);
            ++rest;
        },
        [&ctx, producer_count](auto&, auto consumer, auto producers) noexcept {
            auto const send_until_gone = [](::fixy::thread::BesideIndex index, auto producer, auto const&) noexcept {
                Went went = Went::taken;
                for (std::uint32_t place = 0; went != Went::gone; ++place) {
                    std::uint64_t const label = std::uint64_t{index.raw()} << 32 | place;
                    SendCode const code = code_of(producer.try_send(make_race_parcel(index, place)));
                    went = code.went;
                    CRUCIBLE_TEST_ASSERT(kTest, went == Went::taken || code.back == label);
                    if (went == Went::taken) static_cast<void>(taken_parcels.fetch_add_acq_rel(1));
                    if (went == Went::full) CRUCIBLE_SPIN_PAUSE;
                }
                // The answer is final.
                CRUCIBLE_TEST_ASSERT(kTest, code_of(producer.try_send(make_race_parcel(index, 0))).went == Went::gone);
                return std::move(producer).close();
            };
            auto receive = [producer_count, own = std::move(consumer)]() mutable noexcept {
                std::uint32_t count = 0;
                while (count < 5 * producer_count)
                    if (code_of(own.try_pop(kNondet)) != kNothing) ++count;
                static_cast<void>(std::move(own).close());
                return count;
            };
            return ::fixy::thread::run_beside_rights(ctx, ::fixy::thread::ThreadOptions{}, std::move(producers),
                                                     send_until_gone, std::move(receive))
                .match(
                    [](std::uint32_t count) noexcept { return count; },
                    [](auto /*refusal*/) noexcept -> std::uint32_t { ::fixy::fatal("the door starts each producer"); });
        });
    CRUCIBLE_TEST_ASSERT(kTest, received + rest == taken_parcels.load_acquire() - taken_before);
    CRUCIBLE_TEST_ASSERT(kTest, live_parcels.load_acquire() == 0);
}

}  // namespace

int main() {
    // The children start while the test has one thread.
    ::fixy::check::expect_dies(kTest, lose_an_end<false>,
                               ::fixy::TextView{"a producer of a merge channel ended with no close"});
    ::fixy::check::expect_dies(kTest, lose_an_end<true>,
                               ::fixy::TextView{"the consumer of a merge channel ended with no close"});
    walk_the_boxes();
    walk_the_rest();
    wait_in_a_pool();
    ::fixy::check::pass(kTest, "  each Box goes to a receive, back to its producer or to the taker of the rest\n");
    struct Run {
        std::uint32_t producers = 0;
        std::uint32_t rounds = 0;
    };
    for (Run const run : ::fixy::FixedArray<Run, 4>{Run{1, 60}, Run{2, 60}, Run{3, 40}, Run{16, 10}}) {
        for (std::uint32_t round = 0; round < run.rounds; ++round) {
            race_the_end(run.producers);
            race_the_close(run.producers);
        }
    }
    ::fixy::check::pass(kTest, "  each object of a race ends one time\n");
    return 0;
}
