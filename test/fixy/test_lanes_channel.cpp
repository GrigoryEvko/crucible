// The lanes form of fixy/concurrent/PermissionedChannel.h, checked on one
// thread: the lane tokens and the producer door of each lane, the order of the
// merged stream through the handles, the end of each lane and of the stream,
// the two ends of a drain, the doors of the producer root, and the refusals of
// the doors.  test_channel_wait runs the form on threads.  Each case mints its
// root and names its channel in its own scope, so no brand leaves the scope
// that made it.  Each handle lives in the body of a frame door, so a case
// opens the frame of each producer in the frame of the one before it.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/concurrent/PermissionedChannel.h>
#include <foundation/ByteSeal.h>
#include <foundation/Linear.h>
#include <foundation/Quarantine.h>
#include <foundation/effects/Ctx.h>
#include <foundation/permissions/Permission.h>

#include <utility>

namespace {

namespace c = ::fixy::concurrent;
namespace perm = ::foundation::permissions;

struct LanesTag {};
using RootTag = c::channel_tag::Whole<c::ChannelForm::lanes, LanesTag>;

// Each channel of the test has three lanes of four cells.
constexpr c::LaneCount kLanes{3};
constexpr c::LaneIndex<kLanes> kFirst{::fixy::index<0>()};
constexpr c::LaneIndex<kLanes> kSecond{::fixy::index<1>()};
constexpr c::LaneIndex<kLanes> kThird{::fixy::index<2>()};

// The tag of Nondet, which the lend of a producer and the withdraw of the
// producer root take.
constexpr ::foundation::effects::cap::Nondet kNondet = ::foundation::effects::testing::test().nondet;

// The codes of a receive that gives no item.  No push gives either code.
constexpr int kEmpty = -1;
constexpr int kClosed = -2;

// The item of a receive, or the code of its end.
template <class Consumer>
[[nodiscard]] int receive_code(Consumer& consumer) noexcept {
    return consumer.try_receive().match([](int item) noexcept { return item; },
                                        [](c::RingEmpty) noexcept { return kEmpty; },
                                        [](c::StreamEnded) noexcept { return kClosed; });
}

// Takes one receive for each code of expected, in order, and ends the test at
// the first receive that gives another code.
template <class Consumer, std::size_t N>
void expect_receives(Consumer& consumer, ::fixy::FixedArray<int, N> const& expected) noexcept {
    for (int const code : expected) {
        int const got = receive_code(consumer);
        if (got != code) ::fixy::fatal("a receive gave {} where the order of the lanes owes {}", got, code);
    }
}

// Ends the test when the producer door lent no producer.  No root is out of
// the pool in the cases that call it, so a refusal is a defect, and its token
// ends with the process.
template <class Lent>
void expect_lent(Lent lent) noexcept {
    static_cast<void>(std::move(lent).expect("the pool lends a producer while its root is in the pool"));
}

// Ends a producer handle, which is not linear, as the end of its scope does.
// The parameter takes the handle and ends before the next statement.
template <class Producer>
void end_producer(Producer /*ended*/) noexcept {}

// Opens the frame of a producer of each lane of a set of tokens, each in the
// frame of the one before it.  The innermost body gives each carried value
// and then the three handles to step through the once door.  A lend door ends
// a body that it did not call, and a closure marks no end of its own, so step
// holds no linear value.  A linear value that step needs goes in carried, by
// move, and each body holds it directly.  The tokens of the inner frames go
// into the outer bodies by move.
template <class Tokens, class Step, class... Carried>
void open_each_lane(Tokens tokens, Step step, Carried... carried) noexcept {
    auto [first_token, second_token, third_token] = std::move(tokens);
    expect_lent(c::with_producer(
        kNondet, std::move(first_token),
        [second_token = std::move(second_token), third_token = std::move(third_token), step = std::move(step),
         ... carried = std::move(carried)](auto first) mutable noexcept {
            expect_lent(c::with_producer(
                kNondet, std::move(second_token),
                [third_token = std::move(third_token), step = std::move(step), ... carried = std::move(carried),
                 first = std::move(first)](auto second) mutable noexcept {
                    expect_lent(c::with_producer(
                        kNondet, std::move(third_token),
                        [step = std::move(step), ... carried = std::move(carried), first = std::move(first),
                         second = std::move(second)](auto third) mutable noexcept {
                            ::foundation::linear::call_once(std::move(step), std::move(carried)..., std::move(first),
                                                            std::move(second), std::move(third));
                        }));
                }));
        }));
}

// ── The refusals ────────────────────────────────────────────────────────

// A drain takes the lease of the producer root, which a live producer keeps in
// the pool, so only the claim at rest of an owner with no tag can meet a live
// producer, and it ends the process.
void root_at_rest_while_a_producer_lives() {
    auto root = perm::mint_permission_root<RootTag>();
    using Lanes = c::channel_t<int, 4, decltype(root), kLanes>;
    auto [producer_root, consumer_perm] =
        perm::mint_permission_split<Lanes::producer_tag, Lanes::consumer_tag>(std::move(root));
    ::foundation::linear::drop(std::move(consumer_perm));
    auto parts = c::mint_lanes_channel<Lanes>(std::move(producer_root));
    auto& channel = parts.channel();
    auto [first, second, third] = parts.take_lanes().expect("the first take gives the first set");
    ::foundation::linear::drop(std::move(second));
    ::foundation::linear::drop(std::move(third));
    expect_lent(c::with_producer(kNondet, std::move(first), [&channel](auto /*held*/) noexcept {
        auto rested = channel.claim_producer_root_at_rest();
        std::move(rested).deposit();
    }));
}

// A producer door that takes a token that a move emptied ends the process:
// the old name of the token would open a second producer of its lane.  A
// callee that takes the token by reference moves it into the door, and the
// caller gives the old name to the callee again.  The kind moved-use of the
// rule view-escape refuses that second use, so it stands in a PROBE region.
void emptied_token_at_the_door() {
    auto root = perm::mint_permission_root<RootTag>();
    using Lanes = c::channel_t<int, 4, decltype(root), kLanes>;
    auto [producer_root, consumer_perm] =
        perm::mint_permission_split<Lanes::producer_tag, Lanes::consumer_tag>(std::move(root));
    ::foundation::linear::drop(std::move(consumer_perm));
    auto parts = c::mint_lanes_channel<Lanes>(std::move(producer_root));
    auto [first, second, third] = parts.take_lanes().expect("the first take gives the first set");
    ::foundation::linear::drop(std::move(second));
    ::foundation::linear::drop(std::move(third));
    auto const open_through = [](Lanes::LaneToken& token) noexcept {
        expect_lent(c::with_producer(kNondet, std::move(token), [](auto /*held*/) noexcept {}));
    };
    open_through(first);
    CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[producer-door-takes](moved-use): a producer door that takes a token that a move emptied ends the process")
    open_through(first);
    ::foundation::linear::drop(std::move(first));
    CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
}

// A refused door ends the process, so each attack runs in a child through
// expect_dies of the Check family.  The attacks run first, while the test
// process has one thread.
void refusals_end_the_process(::fixy::TestRunnerCtx const& test) noexcept {
    ::fixy::check::expect_dies(test, root_at_rest_while_a_producer_lives,
                               ::fixy::TextView{"a claim of the exclusive of a SharedPermissionPool at rest found a "
                                                "share or the lease out"});
    ::fixy::check::expect_dies(test, emptied_token_at_the_door,
                               ::fixy::TextView{"a producer door took a lane token that a move emptied"});
}

// ── The stream ──────────────────────────────────────────────────────────

// The handles give the order of the lanes: one item of each lane in turn, a
// wait on the open lane of the turn, the end of each lane with its producer
// handle, and the end of the stream after the last lane.
void order_and_end_through_the_handles(::fixy::TestRunnerCtx const& test) noexcept {
    auto root = perm::mint_permission_root<RootTag>();
    using Lanes = c::channel_t<int, 4, decltype(root), kLanes>;
    auto [producer_root, consumer_perm] =
        perm::mint_permission_split<Lanes::producer_tag, Lanes::consumer_tag>(std::move(root));
    auto parts = c::mint_lanes_channel<Lanes>(std::move(producer_root));
    auto& channel = parts.channel();
    // The consumer goes to the step with the producers, so the step ends each
    // producer before it reads the end of the stream.
    c::with_consumer(channel, std::move(consumer_perm),
                     [&channel, &test, lanes = parts.take_lanes().expect("the first take gives the first set")](
                         auto opened_consumer) mutable noexcept {
                         open_each_lane(
                             std::move(lanes),
                             [&channel, &test](auto consumer, auto first, auto second, auto third) noexcept {
                                 CRUCIBLE_TEST_ASSERT(test, first.lane() == kFirst && third.lane() == kThird);
                                 CRUCIBLE_TEST_ASSERT(test, channel.outstanding_producers() == 3);
                                 CRUCIBLE_TEST_ASSERT(test, third.try_push(31) && second.try_push(21));
                                 expect_receives(consumer, ::fixy::FixedArray<int, 1>{kEmpty});
                                 CRUCIBLE_TEST_ASSERT(test, first.try_push(11) && first.try_push(12));
                                 expect_receives(consumer, ::fixy::FixedArray<int, 5>{11, 21, 31, 12, kEmpty});

                                 // A full lane refuses a push.
                                 for (int item = 22; item < 26; ++item) {
                                     CRUCIBLE_TEST_ASSERT(test, second.try_push(item));
                                 }
                                 CRUCIBLE_TEST_ASSERT(test, !second.try_push(26));

                                 // The end of the third producer ends its lane,
                                 // which leaves the turn after its last item.
                                 std::move(third).close();
                                 expect_receives(consumer, ::fixy::FixedArray<int, 2>{22, kEmpty});
                                 CRUCIBLE_TEST_ASSERT(test, !channel.is_closed() && !consumer.is_closed());

                                 // The ends of the first and the second producer
                                 // end their lanes.
                                 end_producer(std::move(first));
                                 end_producer(std::move(second));
                                 expect_receives(consumer, ::fixy::FixedArray<int, 4>{23, 24, 25, kClosed});
                                 CRUCIBLE_TEST_ASSERT(test, channel.is_closed() && consumer.is_closed());
                                 CRUCIBLE_TEST_ASSERT(test, channel.outstanding_producers() == 0);
                                 ::foundation::linear::drop(std::move(consumer));
                             },
                             std::move(opened_consumer));
                     });
}

// A token that ends with no producer ends its lane: the stream goes on over
// the other lanes, and it ends after them, with no stall on the dropped lane.
void dropped_token_ends_its_lane(::fixy::TestRunnerCtx const& test) noexcept {
    auto root = perm::mint_permission_root<RootTag>();
    using Lanes = c::channel_t<int, 4, decltype(root), kLanes>;
    auto [producer_root, consumer_perm] =
        perm::mint_permission_split<Lanes::producer_tag, Lanes::consumer_tag>(std::move(root));
    auto parts = c::mint_lanes_channel<Lanes>(std::move(producer_root));
    auto& channel = parts.channel();
    auto [first, second, third] = parts.take_lanes().expect("the first take gives the first set");
    ::foundation::linear::drop(std::move(first));
    CRUCIBLE_TEST_ASSERT(test, !channel.is_closed());
    expect_lent(c::with_producer(kNondet, std::move(second), [&test](auto producer) noexcept {
        CRUCIBLE_TEST_ASSERT(test, producer.try_push(21) && producer.try_push(22));
    }));
    expect_lent(c::with_producer(kNondet, std::move(third), [&test](auto producer) noexcept {
        CRUCIBLE_TEST_ASSERT(test, producer.try_push(31));
    }));
    CRUCIBLE_TEST_ASSERT(test, channel.is_closed());
    c::with_consumer(channel, std::move(consumer_perm), [](auto consumer) noexcept {
        expect_receives(consumer, ::fixy::FixedArray<int, 4>{21, 31, 22, kClosed});
        ::foundation::linear::drop(std::move(consumer));
    });
}

// Takes the claim of a drain from the lease of the producer root, gives each
// item to drained, and gives the new set of tokens.  The claim ends in this
// frame, and the set names only the channel, so the set lives past the deposit
// of the lease.
template <class Lease, std::size_t N>
[[nodiscard]] auto drain_each_item(Lease& lease, ::fixy::FixedList<int, N>& drained) noexcept {
    auto claim = lease.claim_drain();
    return claim
        .drain([&drained](int item) noexcept {
            static_cast<void>(drained.append(item).expect("the drain gives at most four items"));
        })
        .expect("each lane ended, so the drain gives a new set");
}

// The drain after each lane ended gives the items that the lanes hold in the
// order of the turn, to a drop that holds state, and a new set of tokens, one
// for each lane, which opens each lane for a new stream.  The new set names
// only the channel, so it lives past the claim and the deposit of the lease.
// After the deposit, its tokens open a producer of each lane, and the turn of
// the new stream starts at the first lane.
void drain_after_each_end_gives_a_new_set(::fixy::TestRunnerCtx const& test) noexcept {
    auto root = perm::mint_permission_root<RootTag>();
    using Lanes = c::channel_t<int, 4, decltype(root), kLanes>;
    auto [producer_root, consumer_perm] =
        perm::mint_permission_split<Lanes::producer_tag, Lanes::consumer_tag>(std::move(root));
    auto parts = c::mint_lanes_channel<Lanes>(std::move(producer_root));
    auto& channel = parts.channel();
    open_each_lane(parts.take_lanes().expect("the first take gives the first set"),
                   [&test](auto first, auto second, auto /*third*/) noexcept {
                       CRUCIBLE_TEST_ASSERT(test, first.try_push(11) && first.try_push(12) && second.try_push(21));
                   });
    CRUCIBLE_TEST_ASSERT(test, channel.is_closed());
    ::fixy::FixedList<int, 4> drained{};
    // The lease of the producer root opens the claim of the drain, and it goes
    // back to the pool after the claim ends.
    auto lease = channel.try_withdraw_producer_root(kNondet).expect("the root comes out with no producer out");
    auto fresh = drain_each_item(lease, drained);
    std::move(lease).deposit();
    CRUCIBLE_TEST_ASSERT(test, !channel.is_closed());
    CRUCIBLE_TEST_ASSERT(test, drained.size() == 3);
    CRUCIBLE_TEST_ASSERT(test, *drained.get(0).expect("a first item") == 11);
    CRUCIBLE_TEST_ASSERT(test, *drained.get(1).expect("a second item") == 21);
    CRUCIBLE_TEST_ASSERT(test, *drained.get(2).expect("a third item") == 12);

    // The new stream: one producer of each lane, from the new set.
    open_each_lane(std::move(fresh), [&test](auto first, auto second, auto third) noexcept {
        CRUCIBLE_TEST_ASSERT(test, first.lane() == kFirst && second.lane() == kSecond && third.lane() == kThird);
        CRUCIBLE_TEST_ASSERT(test, third.try_push(61) && first.try_push(41) && first.try_push(42));
        CRUCIBLE_TEST_ASSERT(test, second.try_push(51));
    });
    CRUCIBLE_TEST_ASSERT(test, channel.is_closed());
    c::with_consumer(channel, std::move(consumer_perm), [](auto consumer) noexcept {
        expect_receives(consumer, ::fixy::FixedArray<int, 5>{41, 51, 61, 42, kClosed});
        ::foundation::linear::drop(std::move(consumer));
    });
}

// A drain while a lane is open gives no set: the stream goes on.  The ended
// lanes stay out of the turn, and the producer of the open lane keeps its
// token and pushes after the drain.
void drain_with_an_open_lane_keeps_its_token(::fixy::TestRunnerCtx const& test) noexcept {
    auto root = perm::mint_permission_root<RootTag>();
    using Lanes = c::channel_t<int, 4, decltype(root), kLanes>;
    auto [producer_root, consumer_perm] =
        perm::mint_permission_split<Lanes::producer_tag, Lanes::consumer_tag>(std::move(root));
    auto parts = c::mint_lanes_channel<Lanes>(std::move(producer_root));
    auto& channel = parts.channel();
    auto [first, second, third] = parts.take_lanes().expect("the first take gives the first set");
    expect_lent(c::with_producer(kNondet, std::move(first), [&test](auto producer) noexcept {
        CRUCIBLE_TEST_ASSERT(test, producer.try_push(11));
    }));
    expect_lent(c::with_producer(kNondet, std::move(third), [&test](auto producer) noexcept {
        CRUCIBLE_TEST_ASSERT(test, producer.try_push(31));
    }));
    ::fixy::FixedList<int, 4> drained{};
    auto lease = channel.try_withdraw_producer_root(kNondet).expect("the root comes out with no producer out");
    {
        Lanes::DrainClaim claim = lease.claim_drain();
        claim
            .drain([&drained](int item) noexcept {
                static_cast<void>(drained.append(item).expect("the drain gives at most four items"));
            })
            .expect_none("the second lane is open, so the drain gives no set of tokens");
    }
    std::move(lease).deposit();
    CRUCIBLE_TEST_ASSERT(test, drained.size() == 2 && !channel.is_closed());

    // The second lane is the one lane of the turn.  Its producer pushes with
    // its token, and its end ends the stream.
    expect_lent(c::with_producer(kNondet, std::move(second), [&test](auto producer) noexcept {
        CRUCIBLE_TEST_ASSERT(test, producer.lane() == kSecond && producer.try_push(21) && producer.try_push(22));
    }));
    c::with_consumer(channel, std::move(consumer_perm), [](auto consumer) noexcept {
        expect_receives(consumer, ::fixy::FixedArray<int, 3>{21, 22, kClosed});
        ::foundation::linear::drop(std::move(consumer));
    });
}

// Two channels of one type have tokens of one type.  The token of a lane of
// the first channel opens a producer of that lane of the first channel only:
// its push lands in the first channel, and the second channel stays empty.
// No door takes a channel and a token, so the token of one channel never
// reaches the lane of the other.
void token_opens_only_its_own_channel(::fixy::TestRunnerCtx const& test) noexcept {
    // One call site mints the two roots, so they have one brand, and the two
    // channels have one type.
    auto make_root = [] noexcept { return perm::mint_permission_root<RootTag>(); };
    auto first_root = make_root();
    auto second_root = make_root();
    using Lanes = c::channel_t<int, 4, decltype(first_root), kLanes>;
    auto [first_producer_root, first_consumer_perm] =
        perm::mint_permission_split<Lanes::producer_tag, Lanes::consumer_tag>(std::move(first_root));
    auto [second_producer_root, second_consumer_perm] =
        perm::mint_permission_split<Lanes::producer_tag, Lanes::consumer_tag>(std::move(second_root));
    auto first_parts = c::mint_lanes_channel<Lanes>(std::move(first_producer_root));
    auto second_parts = c::mint_lanes_channel<Lanes>(std::move(second_producer_root));
    auto& first_channel = first_parts.channel();
    auto& second_channel = second_parts.channel();
    auto [a_first, a_second, a_third] = first_parts.take_lanes().expect("the first take gives the first set");
    expect_lent(c::with_producer(kNondet, std::move(a_second),
                                 [&test, &first_channel, &second_channel](auto producer) noexcept {
                                     CRUCIBLE_TEST_ASSERT(test, producer.try_push(21));
                                     CRUCIBLE_TEST_ASSERT(test, first_channel.outstanding_producers() == 1
                                                                    && second_channel.outstanding_producers() == 0);
                                 }));
    CRUCIBLE_TEST_ASSERT(test, !first_channel.empty_approx(kNondet) && second_channel.empty_approx(kNondet));
    CRUCIBLE_TEST_ASSERT(test, second_channel.outstanding_producers() == 0);
    ::foundation::linear::drop(std::move(a_first));
    ::foundation::linear::drop(std::move(a_third));
    c::with_consumer(first_channel, std::move(first_consumer_perm), [](auto consumer) noexcept {
        expect_receives(consumer, ::fixy::FixedArray<int, 2>{21, kClosed});
        ::foundation::linear::drop(std::move(consumer));
    });
    auto [b_first, b_second, b_third] = second_parts.take_lanes().expect("the first take gives the first set");
    // The first set comes one time.
    second_parts.take_lanes().expect_none("the parts give their first set one time");
    ::foundation::linear::drop(std::move(b_first));
    ::foundation::linear::drop(std::move(b_second));
    ::foundation::linear::drop(std::move(b_third));
    c::with_consumer(second_channel, std::move(second_consumer_perm), [](auto consumer) noexcept {
        expect_receives(consumer, ::fixy::FixedArray<int, 1>{kClosed});
        ::foundation::linear::drop(std::move(consumer));
    });
}

// While the producer root is out of the pool, the door lends no producer and
// gives the token back, and the lease of the root gives the ring to a
// recombined access with the consumer token.  After the deposit of the lease,
// the token that came back opens its lane.
void root_doors(::fixy::TestRunnerCtx const& test) noexcept {
    auto root = perm::mint_permission_root<RootTag>();
    using Lanes = c::channel_t<int, 4, decltype(root), kLanes>;
    auto [producer_root, consumer_perm] =
        perm::mint_permission_split<Lanes::producer_tag, Lanes::consumer_tag>(std::move(root));
    auto parts = c::mint_lanes_channel<Lanes>(std::move(producer_root));
    auto& channel = parts.channel();
    auto [first, second, third] = parts.take_lanes().expect("the first take gives the first set");
    auto withdrawn = channel.try_withdraw_producer_root(kNondet).expect("the root comes out with no producer out");
    auto [back] = c::with_producer(kNondet, std::move(first), [](auto /*lent*/) noexcept {})
                      .err()
                      .expect("the door lends no producer while the root is out");
    CRUCIBLE_TEST_ASSERT(test, channel.is_exclusive_active() && back.lane() == kFirst);
    auto returned =
        withdrawn.with_recombined_access(std::move(consumer_perm), [](Lanes::RecombinedRing& ring) noexcept {
            static_cast<void>(ring.try_push(kSecond, 7));
        });
    std::move(withdrawn).deposit();
    CRUCIBLE_TEST_ASSERT(test, !channel.is_exclusive_active());

    // The item of the recombined access waits in the second lane for the turn.
    c::with_consumer(channel, std::move(returned),
                     [&test, back = std::move(back), second = std::move(second),
                      third = std::move(third)](auto consumer) mutable noexcept {
                         open_each_lane(
                             ::fixy::Record<Lanes::LaneToken, Lanes::LaneToken, Lanes::LaneToken>{
                                 std::move(back), std::move(second), std::move(third)},
                             [&test](auto first_producer, auto /*second_producer*/, auto /*third_producer*/) noexcept {
                                 CRUCIBLE_TEST_ASSERT(test, first_producer.try_push(1));
                             });
                         expect_receives(consumer, ::fixy::FixedArray<int, 3>{1, 7, kClosed});
                         ::foundation::linear::drop(std::move(consumer));
                     });
}

// A linear value that a body holds by value.
class[[= ::foundation::linear::linear{}]] LinearToken {
public:
    constexpr explicit LinearToken(std::uint32_t value) noexcept : value_{value} {}
    LinearToken(LinearToken const&) = delete("a linear token has one owner");
    LinearToken& operator=(LinearToken const&) = delete("a linear token has one owner");
    constexpr LinearToken(LinearToken&&) noexcept = default;
    constexpr LinearToken& operator=(LinearToken&&) noexcept = default;
    constexpr ~LinearToken() = default;

    [[nodiscard]] constexpr std::uint32_t consume() && noexcept { return value_; }

private:
    std::uint32_t value_ = 0;
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};
};

// While the producer root is out of the pool, the door lends no producer, and
// a body that holds a linear value comes back in the refusal beside the token.
// After the deposit of the root, a second lend with the same token calls the
// body that came back.
void refused_lend_gives_back_the_token_and_a_linear_body(::fixy::TestRunnerCtx const& test) noexcept {
    auto root = perm::mint_permission_root<RootTag>();
    using Lanes = c::channel_t<int, 4, decltype(root), kLanes>;
    auto [producer_root, consumer_perm] =
        perm::mint_permission_split<Lanes::producer_tag, Lanes::consumer_tag>(std::move(root));
    auto parts = c::mint_lanes_channel<Lanes>(std::move(producer_root));
    auto& channel = parts.channel();
    auto [first, second, third] = parts.take_lanes().expect("the first take gives the first set");
    ::foundation::linear::drop(std::move(second));
    ::foundation::linear::drop(std::move(third));
    auto withdrawn = channel.try_withdraw_producer_root(kNondet).expect("the root comes out with no producer out");
    auto body = [held = LinearToken{5}](auto /*lent*/) mutable noexcept { return std::move(held).consume(); };
    using Body = decltype(body);
    using Refused = c::RefusedLaneLend<Lanes::LaneToken, Body>;
    auto [token, unrun] = c::with_producer(kNondet, std::move(first), std::move(body))
                              .err()
                              .expect("the door lends no producer while the root is out");
    std::move(withdrawn).deposit();
    std::uint32_t const value = c::with_producer(kNondet, std::move(token), std::move(unrun))
                                    .match([](std::uint32_t given) noexcept { return given; },
                                           [](Refused) noexcept -> std::uint32_t {
                                               ::fixy::fatal("the door lends a producer after the deposit");
                                           });
    CRUCIBLE_TEST_ASSERT(test, value == 5 && channel.is_closed());
    c::with_consumer(channel, std::move(consumer_perm),
                     [](auto consumer) noexcept { ::foundation::linear::drop(std::move(consumer)); });
}

// The count of the ends of live counted tokens.
constinit ::fixy::Atomic<int> counted_token_ends{0};

// A linear value whose end the test observes: the end of a live token counts
// one, and a moved-from token is not live.
class[[= ::foundation::linear::linear{}]] CountedToken {
public:
    CountedToken() noexcept = default;
    CountedToken(CountedToken const&) = delete("a linear token has one owner");
    CountedToken& operator=(CountedToken const&) = delete("a linear token has one owner");
    CountedToken(CountedToken&& other) noexcept : is_live_{other.is_live_} { other.is_live_ = false; }
    CountedToken& operator=(CountedToken&&) = delete("the test counts each end");
    ~CountedToken() {
        if (is_live_) static_cast<void>(counted_token_ends.fetch_add_acq_rel(1));
    }

private:
    bool is_live_ = true;
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};
};

// A refused lend of a borrowing body ends the body in the door, and each
// linear value of the body ends through its own drop door: the end of the
// counted token runs one time, and the body does not run.  The lane token
// comes back in the refusal, and it opens its lane after the deposit.
void refused_lend_ends_a_borrowing_body(::fixy::TestRunnerCtx const& test) noexcept {
    auto root = perm::mint_permission_root<RootTag>();
    using Lanes = c::channel_t<int, 4, decltype(root), kLanes>;
    auto [producer_root, consumer_perm] =
        perm::mint_permission_split<Lanes::producer_tag, Lanes::consumer_tag>(std::move(root));
    auto parts = c::mint_lanes_channel<Lanes>(std::move(producer_root));
    auto& channel = parts.channel();
    auto [first, second, third] = parts.take_lanes().expect("the first take gives the first set");
    ::foundation::linear::drop(std::move(second));
    ::foundation::linear::drop(std::move(third));
    auto withdrawn = channel.try_withdraw_producer_root(kNondet).expect("the root comes out with no producer out");
    counted_token_ends.store_release(0);
    int calls = 0;
    auto [token] = c::with_producer(kNondet, std::move(first),
                                    [&calls, counted = CountedToken{}](auto /*lent*/) mutable noexcept {
                                        ++calls;
                                        ::foundation::linear::drop(std::move(counted));
                                    })
                       .err()
                       .expect("the door lends no producer while the root is out");
    CRUCIBLE_TEST_ASSERT(test, calls == 0 && counted_token_ends.load_acquire() == 1);
    std::move(withdrawn).deposit();
    expect_lent(c::with_producer(kNondet, std::move(token), [&test](auto producer) noexcept {
        CRUCIBLE_TEST_ASSERT(test, producer.lane() == kFirst && producer.try_push(1));
    }));
    c::with_consumer(channel, std::move(consumer_perm), [](auto consumer) noexcept {
        expect_receives(consumer, ::fixy::FixedArray<int, 2>{1, kClosed});
        ::foundation::linear::drop(std::move(consumer));
    });
}

}  // namespace

int main() {
    ::fixy::TestRunnerCtx const test{::foundation::effects::testing::test()};
    refusals_end_the_process(test);
    order_and_end_through_the_handles(test);
    dropped_token_ends_its_lane(test);
    drain_after_each_end_gives_a_new_set(test);
    drain_with_an_open_lane_keeps_its_token(test);
    token_opens_only_its_own_channel(test);
    root_doors(test);
    refused_lend_gives_back_the_token_and_a_linear_body(test);
    refused_lend_ends_a_borrowing_body(test);
    ::fixy::check::pass(test, "test_lanes_channel: PASSED\n");
    return 0;
}
