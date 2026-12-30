// A moved-from channel handle fails closed.
//
// Each endpoint of fixy/concurrent/PermissionedChannel.h holds its channel
// through foundation/ChannelBinding.h, which the move clears.  The move gives the
// linear Permission or the pool share to the new handle, so a use of the
// source would act through a token it no longer holds.  Each attack below
// runs in a child process, which must end by SIGABRT.  The attacks run
// first, while the test process has one thread.
//
// Two runs check the positive half.  The moved-into handle keeps working,
// and a handle moved into a thread carries the channel there with no data
// race, which the thread sanitizer preset checks.
//
// A handle that holds a linear token is linear, and release() is its door.
// The door gives the role back to the channel and the token back to the
// caller, so the token opens a new handle.  A released handle names no
// channel, as a moved-from handle does.
//
// A frame door gives each handle to its body, so each case moves the handle
// in that body.
//
// The OwnerEnd of fixy/concurrent/ChaseLevDeque.h holds its deque through the
// same binding, so the source of its move is no second writer of bottom.
//
// A side of the wire of fixy/concurrent/TurnWire.h has a position and no
// binding.  The move leaves a position that has no turn, so each of the four
// steps with it ends the process, and the moved position goes on.
//
// The static rules refuse a use of a moved-from end through a pointer or
// through a reference that a call gives back, for each linear end, and
// through a Ref of to() for each end (the fixture
// neg_core_ref_of_a_moved_owner holds that shape).  The kind moved-use of the
// rule view-escape refuses two more shapes on each end, linear or not: a
// callee that takes the end by an lvalue reference and moves it out, and a
// try_ call that takes the end by value and fails.  The attacks below run
// these shapes in PROBE regions, and the binding ends each of them.  The
// kind also refuses a use of an end after a consuming member that unbinds it
// and moves no whole object, such as close() && of the producer of a pool,
// through a second name or after a callee that makes the call (the fixtures
// neg_view_escape_pool_producer_ref_after_its_close and
// neg_view_escape_pool_producer_closed_through_a_callee).  The state test
// is_bound() of a binding is the one read that the kind permits after it.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/concurrent/BroadcastChannel.h>
#include <fixy/concurrent/BroadcastRing.h>
#include <fixy/concurrent/ChaseLevDeque.h>
#include <fixy/concurrent/MergeChannel.h>
#include <fixy/concurrent/MergeRing.h>
#include <fixy/concurrent/PermissionedBoxChannel.h>
#include <fixy/concurrent/PermissionedChannel.h>
#include <fixy/concurrent/TurnWire.h>
#include <fixy/os/ThreadTasks.h>

#include <foundation/ChannelBinding.h>
#include <foundation/Linear.h>
#include <foundation/Quarantine.h>
#include <foundation/core/Ref.h>
#include <foundation/effects/Ctx.h>
#include <foundation/effects/Effect.h>

#include <cstdint>
#include <type_traits>
#include <utility>

namespace c = fixy::concurrent;
namespace perm = foundation::permissions;

namespace {

struct SpscTag {};
struct PoolTag {};
struct ThreadedTag {};

auto spsc_root() noexcept { return perm::mint_permission_root<c::channel_tag::Whole<c::ChannelForm::wire, SpscTag>>(); }
auto pool_root() noexcept { return perm::mint_permission_root<c::channel_tag::Whole<c::ChannelForm::pool, PoolTag>>(); }
auto threaded_root() noexcept {
    return perm::mint_permission_root<c::channel_tag::Whole<c::ChannelForm::wire, ThreadedTag>>();
}

using Spsc = c::channel_t<int, 8, decltype(spsc_root())>;
using Pool = c::channel_t<int, 8, decltype(pool_root())>;
// A Box channel of the SPSC root: its tags are the tags of Spsc.
using BoxChannel = c::box_channel_t<int, 2, decltype(spsc_root())>;

// The binding costs one pointer, and it keeps the handle move-only.  A handle of
// a wire holds the position of its side beside the binding, and
// position_bytes is the size of that position.  The type of a handle names the
// scope of its frame, so each body below gives this check the types of its
// handles.
template <class Handle>
[[nodiscard]] consteval bool is_one_move_only_binding(std::size_t position_bytes) noexcept {
    return sizeof(Handle) == sizeof(void*) + position_bytes && !std::is_copy_constructible_v<Handle>
        && std::is_nothrow_move_constructible_v<Handle> && !std::is_move_assignable_v<Handle>;
}

// A handle that holds a linear token carries the annotation linear.  The
// producer handle of a pool channel holds a share of a pool, which is not
// linear, so that handle is not linear.
template <class Handle>
[[nodiscard]] consteval bool is_linear_handle() noexcept {
    return foundation::linear::is_marked_linear(^^Handle) && foundation::linear::is_linear_v<Handle>;
}

// A class that binds a handle to itself, as a channel does: only it builds
// the key of a binding to it.
struct BoundValue {
    [[nodiscard]] foundation::ChannelBinding<BoundValue> bind() noexcept {
        return foundation::ChannelBinding<BoundValue>{*this, foundation::BindingKey<BoundValue>{}};
    }

    int value = 5;
};

// The binding on its own: a move leaves the source empty, and the moved-into
// binding reaches the object.
[[nodiscard]] int binding_moves_its_pointer() {
    BoundValue target{};
    foundation::ChannelBinding<BoundValue> first = target.bind();
    if (!first.is_bound() || first->value != 5) return 1;
    foundation::ChannelBinding<BoundValue> second{std::move(first)};
    if (first.is_bound() || !second.is_bound() || second->value != 5) return 1;
    second.unbind();
    if (second.is_bound()) return 1;
    return 0;
}

// The two tokens of a root of the SPSC site.
[[nodiscard]] auto spsc_halves() {
    return perm::mint_permission_split<Spsc::producer_tag, Spsc::consumer_tag>(spsc_root());
}

// The two pools of a pool channel take the two halves of the root.
[[nodiscard]] auto pool_halves() {
    return perm::mint_permission_split<Pool::producer_tag, Pool::consumer_tag>(pool_root());
}

// Each attack reaches the moved-from handle through a call that the
// optimizer cannot see into.  Inlined, the empty binding is visible at
// compile time, and -Wstringop-overflow refuses the null access that the
// attack makes on purpose.
template <typename Handle>
[[gnu::noipa]] Handle& opaque_ref(Handle& handle) {
    return handle;
}

// A callee that takes an end by an lvalue reference and moves it out.  The
// caller sees no move, and its old name stays in scope.
template <typename End>
[[gnu::noipa]] End take_through_reference(End& end) noexcept {
    return End{std::move(end)};
}

// A try_ call that takes an end by value and fails.  The end moved into the
// parameter also on the failure, so the old name of the caller is empty.
template <typename End>
[[gnu::noipa]] bool try_end_linear(End end) noexcept {
    ::foundation::linear::drop(std::move(end));
    return false;
}

// The same try_ call for an end that is not linear, which its scope ends.
template <typename End>
[[gnu::noipa]] bool try_end_shared(End end) noexcept {
    [[maybe_unused]] End const kept{std::move(end)};
    return false;
}

void spsc_producer() {
    Spsc channel{};
    auto [producer_perm, consumer_perm] = spsc_halves();
    c::with_ends(channel, std::move(producer_perm), std::move(consumer_perm),
                 [](auto producer, auto consumer) noexcept {
                     auto moved = std::move(producer);
                     static_cast<void>(opaque_ref(producer).try_push(1));
                     ::foundation::linear::drop(std::move(moved));
                     ::foundation::linear::drop(std::move(consumer));
                 });
}

void spsc_consumer() {
    Spsc channel{};
    auto [producer_perm, consumer_perm] = spsc_halves();
    c::with_ends(channel, std::move(producer_perm), std::move(consumer_perm),
                 [](auto producer, auto consumer) noexcept {
                     auto moved = std::move(consumer);
                     static_cast<void>(opaque_ref(consumer).try_pop());
                     ::foundation::linear::drop(std::move(moved));
                     ::foundation::linear::drop(std::move(producer));
                 });
}

void pool_producer() {
    auto [producer_root, consumer_root] = pool_halves();
    Pool channel{std::move(producer_root), std::move(consumer_root)};
    static_cast<void>(
        c::with_producer(channel, ::foundation::effects::testing::test().nondet, [](auto producer) noexcept {
            static_assert(!foundation::linear::is_linear_v<decltype(producer)>);
            [[maybe_unused]] auto moved = std::move(producer);
            static_cast<void>(opaque_ref(producer).try_push(1));
        }).expect("the channel lends a producer while no exclusive is out"));
}

// The moved-from producer holds no pool share, so the producer root comes out
// of the pool in the frame of the producer.  A push from it while the root is
// out is the push that the withdrawn root forbids.
void pool_producer_in_drained_window() {
    auto [producer_root, consumer_root] = pool_halves();
    Pool channel{std::move(producer_root), std::move(consumer_root)};
    ::foundation::effects::cap::Nondet const nondet = ::foundation::effects::testing::test().nondet;
    static_cast<void>(c::with_producer(channel, nondet, [&channel, nondet](auto producer) noexcept {
                          { [[maybe_unused]] auto moved = std::move(producer); }
                          auto root = channel.try_withdraw_producer_root(nondet).expect(
                              "the root comes out with no producer out");
                          static_cast<void>(opaque_ref(producer).try_push(1));
                          std::move(root).deposit();
                      }).expect("the channel lends a producer while no exclusive is out"));
}

// The consumer handle of a pool channel holds a share too, so it is not linear.
void pool_consumer() {
    auto [producer_root, consumer_root] = pool_halves();
    Pool channel{std::move(producer_root), std::move(consumer_root)};
    ::foundation::effects::cap::Nondet const nondet = ::foundation::effects::testing::test().nondet;
    static_cast<void>(c::with_consumer(channel, nondet, [nondet](auto consumer) noexcept {
                          static_assert(!foundation::linear::is_linear_v<decltype(consumer)>);
                          [[maybe_unused]] auto moved = std::move(consumer);
                          static_cast<void>(opaque_ref(consumer).try_pop(nondet));
                      }).expect("the channel lends a consumer while no exclusive is out"));
}

void binding_after_move() {
    BoundValue target{};
    foundation::ChannelBinding<BoundValue> first = target.bind();
    [[maybe_unused]] foundation::ChannelBinding<BoundValue> second{std::move(first)};
    (void)*opaque_ref(first);
}

// The attacks on a writer of a lane block, which has no binding.  A move and the end give
// the position of the writer away, and such a position looks full, so the cold path of a
// push finds it (hand_over of fixy/concurrent/SpscRing.h).
struct LaneWriterOwner final {
    using Ring = c::MergeRing<int, c::LaneCells{4}, c::lanes_of_the_mint, LaneWriterOwner>;
    [[nodiscard]] static Ring make_ring() noexcept {
        return Ring{::foundation::effects::testing::test().alloc, c::MintedLaneCount::constant<1>()};
    }
    [[nodiscard]] static Ring::lane_writer open_lane(Ring& ring) noexcept {
        return ring.open_next_lane(Ring::ConsumerProof{});
    }
};

void lane_writer_after_move() {
    auto ring = LaneWriterOwner::make_ring();
    auto writer = LaneWriterOwner::open_lane(ring);
    auto taken = std::move(writer);
    static_cast<void>(taken.try_push(1));
    static_cast<void>(opaque_ref(writer).try_push(2));
}

void lane_writer_batch_after_end() {
    auto ring = LaneWriterOwner::make_ring();
    auto writer = LaneWriterOwner::open_lane(ring);
    std::move(writer).end();
    ::fixy::FixedArray<int, 2> const items{1, 2};
    ::fixy::View<int const> rest{items.view()};
    static_cast<void>(opaque_ref(writer).try_push_batch(rest));
}

// The attacks on a position of a broadcast ring, which has no binding.  The position of the
// producer that a move or its end left looks like one of a full ring, and the position of a
// consumer like one of an empty ring.  So the cold path of each side finds it.
enum class BroadcastAttack : std::uint8_t {
    push_after_a_move,
    second_end_of_the_producer,
    visit_after_a_move,
    second_end_of_a_consumer,
};
struct BroadcastOwner final {
    using Ring = c::BroadcastRing<int, 4, BroadcastOwner>;

    template <BroadcastAttack Attack>
    static void attack() {
        Ring ring{::foundation::effects::testing::test().alloc, c::BroadcastConsumerCount::constant<1>()};
        auto consumer = ring.open_next_consumer(Ring::consumer_proof{});
        auto producer = ring.open_producer(Ring::producer_proof{});
        static_cast<void>(ring.try_push_proven(Ring::producer_proof{}, producer, 1));
        if constexpr (Attack == BroadcastAttack::push_after_a_move) {
            auto const taken = std::move(producer);
            static_cast<void>(ring.try_push_proven(Ring::producer_proof{}, opaque_ref(producer), 2));
        } else if constexpr (Attack == BroadcastAttack::second_end_of_the_producer) {
            ring.end_producer_proven(Ring::producer_proof{}, std::move(producer));
            ring.end_producer_proven(Ring::producer_proof{}, std::move(opaque_ref(producer)));
        } else if constexpr (Attack == BroadcastAttack::visit_after_a_move) {
            auto const taken = std::move(consumer);
            static_cast<void>(ring.try_visit_proven(Ring::consumer_proof{}, opaque_ref(consumer),
                                                    [](::fixy::View<int const> /*items*/) noexcept {}));
        } else {
            ring.end_consumer_proven(Ring::consumer_proof{}, std::move(consumer));
            ring.end_consumer_proven(Ring::consumer_proof{}, std::move(opaque_ref(consumer)));
        }
    }
};

// The ends of mint_broadcast after a move or a close.  Their push and their receive have no
// binding to test, so the emptied position stops them (the guard of an end of fixy/concurrent/
// BroadcastChannel.h).  A holder keeps the end, because no rule reads the member of a holder.
enum class SpentBroadcastEnd : std::uint8_t {
    push_after_a_move,
    push_after_the_close,
    second_close,
    receive_after_a_move,
    batch_receive_after_the_close,
};
template <class End>
struct SpentBroadcastHolder final {
    End end;

    [[nodiscard]] End& after_the_close() && noexcept {
        static_cast<void>(std::move(end).close());
        return opaque_ref(end);
    }
    [[nodiscard]] End& after_a_move() && noexcept {
        End taken{std::move(end)};
        static_cast<void>(std::move(taken).close());
        return opaque_ref(end);
    }
    void close_twice() && noexcept {
        static_cast<void>(std::move(end).close());
        static_cast<void>(std::move(opaque_ref(end)).close());
    }
};

template <SpentBroadcastEnd Attack>
void use_a_spent_broadcast_end() {
    using Shape = c::BroadcastOf<int, c::LaneCells{4}, c::LaneCount{1}>;
    auto attack = [](auto&, auto producer, auto consumers) noexcept {
        SpentBroadcastHolder sender{std::move(producer)};
        SpentBroadcastHolder receiver{consumers.take_last().expect("the channel has one consumer")};
        if constexpr (Attack == SpentBroadcastEnd::receive_after_a_move) {
            static_cast<void>(std::move(sender.end).close());
            static_cast<void>(std::move(receiver).after_a_move().try_receive());
        } else if constexpr (Attack == SpentBroadcastEnd::batch_receive_after_the_close) {
            static_cast<void>(std::move(sender.end).close());
            auto const read = [](::fixy::View<int const> /*items*/) noexcept {};
            static_cast<void>(std::move(receiver).after_the_close().try_receive_batch(read));
        } else {
            static_cast<void>(std::move(receiver.end).close());
            if constexpr (Attack == SpentBroadcastEnd::push_after_a_move) {
                static_cast<void>(std::move(sender).after_a_move().try_push(1));
            } else if constexpr (Attack == SpentBroadcastEnd::push_after_the_close) {
                static_cast<void>(std::move(sender).after_the_close().try_push(1));
            } else {
                std::move(sender).close_twice();
            }
        }
        std::move(consumers).expect_empty("the channel has one consumer");
    };
    static_cast<void>(c::mint_broadcast<Shape>(::foundation::effects::testing::test().alloc,
                                               Shape::consumer_count::constant<1>(), attack));
}

// The SPSC producer moved out through a callee, then pushed under its old name.
void spsc_producer_moved_through_callee() {
    Spsc channel{};
    auto [producer_perm, consumer_perm] = spsc_halves();
    c::with_ends(channel, std::move(producer_perm), std::move(consumer_perm),
                 [](auto producer, auto consumer) noexcept {
                     auto taken = take_through_reference(producer);
                     CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[use-moved-channel](moved-use): a use of a moved-from channel handle aborts")
                     static_cast<void>(producer.try_push(1));
                     ::foundation::linear::drop(std::move(taken));
                     ::foundation::linear::drop(std::move(producer));
                     CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
                     ::foundation::linear::drop(std::move(consumer));
                 });
}

// The SPSC producer moved into a try_ call that fails, then pushed.
void spsc_producer_moved_by_failed_try() {
    Spsc channel{};
    auto [producer_perm, consumer_perm] = spsc_halves();
    c::with_ends(
        channel, std::move(producer_perm), std::move(consumer_perm), [](auto producer, auto consumer) noexcept {
            if (!try_end_linear(std::move(producer))) {
                CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[spsc-producer-moved-failed-try](moved-use): a use of a moved-from channel handle aborts")
                static_cast<void>(opaque_ref(producer).try_push(1));
                CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
            }
            ::foundation::linear::drop(std::move(consumer));
        });
}

// The attacks on a spent end of mint_merge.  A producer that moved or closed holds an
// emptied lane writer, and a closed end holds no channel.
enum class SpentMergeEnd : std::uint8_t {
    push_after_a_move,
    batch_after_a_move,
    push_after_the_close,
    send_after_the_close,
    second_close,
    receive_after_a_move,
    receive_after_the_close,
};

// A holder of an end of mint_merge that uses the end after it is spent.  No rule reads the
// member of a holder, so the end is its own guard.
template <class End>
struct SpentHolder final {
    End end;

    template <SpentMergeEnd Attack>
    void use_the_spent_end() && noexcept {
        if constexpr (Attack == SpentMergeEnd::push_after_a_move || Attack == SpentMergeEnd::batch_after_a_move
                      || Attack == SpentMergeEnd::receive_after_a_move) {
            End taken{std::move(end)};
            if constexpr (Attack == SpentMergeEnd::push_after_a_move) {
                static_cast<void>(opaque_ref(end).try_push(1));
            } else if constexpr (Attack == SpentMergeEnd::receive_after_a_move) {
                static_cast<void>(opaque_ref(end).try_pop(::foundation::effects::testing::test().nondet));
            } else {
                ::fixy::FixedArray<int, 2> const items{1, 2};
                ::fixy::View<int const> rest{items.view()};
                static_cast<void>(opaque_ref(end).try_push_batch(rest));
            }
            static_cast<void>(std::move(taken).close());
        } else {
            static_cast<void>(std::move(end).close());
            if constexpr (Attack == SpentMergeEnd::push_after_the_close) {
                static_cast<void>(opaque_ref(end).try_push(1));
            } else if constexpr (Attack == SpentMergeEnd::send_after_the_close) {
                static_cast<void>(opaque_ref(end).try_send(1));
            } else if constexpr (Attack == SpentMergeEnd::second_close) {
                static_cast<void>(std::move(opaque_ref(end)).close());
            } else {
                static_cast<void>(opaque_ref(end).try_receive(::foundation::effects::testing::test().nondet));
            }
        }
    }
};

template <SpentMergeEnd Attack>
void use_a_spent_merge_end() {
    using Shape = c::MergeOf<int, c::LaneCells{4}, c::LaneCount{2}>;
    auto attack = [](auto&, auto consumer, auto producers) noexcept {
        auto other = producers.take_last().expect("the channel has two producers");
        SpentHolder producer{producers.take_last().expect("the channel has two producers")};
        SpentHolder receiver{std::move(consumer)};
        if constexpr (Attack == SpentMergeEnd::receive_after_a_move
                      || Attack == SpentMergeEnd::receive_after_the_close) {
            std::move(receiver).template use_the_spent_end<Attack>();
            static_cast<void>(std::move(producer.end).close());
        } else {
            std::move(producer).template use_the_spent_end<Attack>();
            static_cast<void>(std::move(receiver.end).close());
        }
        static_cast<void>(std::move(other).close());
        std::move(producers).expect_empty("the channel has two producers");
    };
    static_cast<void>(c::mint_merge<Shape>(::foundation::effects::testing::test().alloc,
                                           Shape::producer_count::constant<2>(), attack));
}

// The same for the producer of a merge channel of Boxes, after a move or after its close.
template <class End>
struct SpentBoxHolder final {
    End end;

    template <bool IsMoved>
    void push_through_the_spent_end() && noexcept {
        auto box = ::fixy::mint_box<int>(::foundation::effects::testing::test().alloc, 1);
        if constexpr (IsMoved) {
            End taken{std::move(end)};
            static_cast<void>(opaque_ref(end).try_push(std::move(box)));
            static_cast<void>(std::move(taken).close());
        } else {
            static_cast<void>(std::move(end).close());
            static_cast<void>(opaque_ref(end).try_push(std::move(box)));
        }
    }
};

template <bool IsMoved>
void push_through_a_spent_box_producer() {
    using Shape = c::MergeOf<::fixy::Box<int>, c::LaneCells{4}, c::LaneCount{1}>;
    auto const test = ::foundation::effects::testing::test();
    auto attack = [](auto&, auto consumer, auto producers) noexcept {
        SpentBoxHolder producer{producers.take_last().expect("the channel has one producer")};
        std::move(producer).template push_through_the_spent_end<IsMoved>();
        static_cast<void>(std::move(consumer).close());
        std::move(producers).expect_empty("the channel has one producer");
    };
    static_cast<void>(c::mint_merge<Shape>(
        test.alloc, test.nondet, Shape::producer_count::constant<1>(), [](::fixy::Box<int>) noexcept {}, attack));
}

// The producer of a pool channel is not linear, and the kind moved-use refuses each shape on
// it too.  At run time the binding is its one guard.
template <typename Shape>
void with_pool_producer(Shape shape) {
    auto [producer_root, consumer_root] = pool_halves();
    Pool channel{std::move(producer_root), std::move(consumer_root)};
    static_cast<void>(
        c::with_producer(channel, ::foundation::effects::testing::test().nondet, [&shape](auto producer) noexcept {
            shape(producer);
        }).expect("the channel lends a producer while no exclusive is out"));
}

void pool_producer_moved_through_callee() {
    with_pool_producer([](auto& producer) noexcept {
        [[maybe_unused]] auto const taken = take_through_reference(producer);
        CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[mpsc-producer-moved-callee](moved-use): a use of a moved-from channel handle aborts")
        static_cast<void>(producer.try_push(1));
        CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
    });
}

void pool_producer_moved_by_failed_try() {
    with_pool_producer([](auto& producer) noexcept {
        if (!try_end_shared(std::move(producer))) {
            CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[mpsc-producer-moved-failed-try](moved-use): a use of a moved-from channel handle aborts")
            static_cast<void>(opaque_ref(producer).try_push(1));
            CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
        }
    });
}

// The lease of the producer root of a pool channel moved out through a callee, then
// given to a door under its old name.  The kind moved-use refuses the shape,
// so it stands in a PROBE region.  The lease holds its channel through the
// binding, and each door of the emptied lease ends the process before it
// takes a claim.
void pool_lease_moved_through_callee() {
    auto [producer_root, consumer_root] = pool_halves();
    Pool channel{std::move(producer_root), std::move(consumer_root)};
    auto lease = channel.try_withdraw_producer_root(::foundation::effects::testing::test().nondet)
                     .expect("the root comes out with no producer out");
    CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[mpsc-lease-moved-callee](moved-use): a use of a moved-from channel handle aborts")
    auto taken = take_through_reference(lease);
    { [[maybe_unused]] Pool::DrainClaim const claim = opaque_ref(lease).claim_drain(); }
    std::move(taken).deposit();
    std::move(lease).deposit();
    CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
}

// The producer end of a Box channel holds an SPSC producer, so its binding is
// the binding of that producer.
[[nodiscard]] ::fixy::Box<int> make_boxed(int value) noexcept {
    return ::fixy::mint_box<int>(::foundation::effects::testing::test().alloc, value);
}

void box_producer_moved_through_callee() {
    BoxChannel channel{};
    auto [producer_perm, consumer_perm] = spsc_halves();
    c::with_ends(channel, std::move(producer_perm), std::move(consumer_perm),
                 [](auto producer, auto consumer) noexcept {
                     auto taken = take_through_reference(producer);
                     CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[box-producer-moved-callee](moved-use): a use of a moved-from channel handle aborts")
                     static_cast<void>(producer.try_push(make_boxed(1)));
                     ::foundation::linear::drop(std::move(taken));
                     ::foundation::linear::drop(std::move(producer));
                     CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
                     ::foundation::linear::drop(std::move(consumer));
                 });
}

void box_producer_moved_by_failed_try() {
    BoxChannel channel{};
    auto [producer_perm, consumer_perm] = spsc_halves();
    c::with_ends(
        channel, std::move(producer_perm), std::move(consumer_perm), [](auto producer, auto consumer) noexcept {
            if (!try_end_linear(std::move(producer))) {
                CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[box-producer-moved-failed-try](moved-use): a use of a moved-from channel handle aborts")
                static_cast<void>(opaque_ref(producer).try_push(make_boxed(1)));
                CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
            }
            ::foundation::linear::drop(std::move(consumer));
        });
}

// The deque of the OwnerEnd attacks.
using Deque = c::ChaseLevDeque<std::uint64_t, 64>;
using DequeOwner = Deque::OwnerEnd;
constexpr std::uint64_t kDequeItems = 4096;

// The OwnerEnd moved out through a callee, then pushed under its old name.
void owner_end_moved_through_callee() {
    Deque deque{};
    auto ends = c::mint_chase_lev_ends(deque);
    DequeOwner taken = take_through_reference(ends.owner);
    CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[owner-end-moved-callee](moved-use): a use of a moved-from channel handle aborts")
    static_cast<void>(ends.owner.push_bottom(1));
    ::foundation::linear::drop(std::move(taken));
    ::foundation::linear::drop(std::move(ends.owner));
    CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
}

// The OwnerEnd moved into a try_ call that fails, then popped.
void owner_end_moved_by_failed_try() {
    Deque deque{};
    auto ends = c::mint_chase_lev_ends(deque);
    if (!try_end_linear(std::move(ends.owner))) {
        CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[owner-end-moved-failed-try](moved-use): a use of a moved-from channel handle aborts")
        static_cast<void>(opaque_ref(ends.owner).pop_bottom());
        CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
    }
}

// A callee moves the OwnerEnd out, and a thread pushes through the target.  At
// the same time the caller pushes through an end that a second move took from
// the empty source.  The continuation owns that end, because the thread door
// refuses a borrow of an end there (the stores of a body of
// fixy/os/ThreadTasks.h).  If a move left its source bound, two threads would
// write bottom, and a push of one would overwrite the cell and the bottom of the
// other.  owner_end_moved_through_callee pushes under the old name itself.
void owner_end_second_writer_on_two_threads() {
    Deque deque{};
    auto ends = c::mint_chase_lev_ends(deque);
    DequeOwner moved = take_through_reference(ends.owner);
    CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[owner-end-second-writer-threads](moved-use): a use of a moved-from channel handle aborts")
    ::fixy::BgLoadCtx const ctx{::foundation::effects::testing::bg()};
    auto values = ::fixy::thread::run_beside(
                      ctx, ::fixy::thread::ThreadOptions{},
                      [handle = std::move(moved)]() mutable noexcept {
                          std::uint64_t pushed = 0;
                          for (std::uint64_t item = 0; item < kDequeItems; ++item) {
                              if (handle.push_bottom(item).is_ok()) ++pushed;
                              static_cast<void>(handle.pop_bottom());
                          }
                          ::foundation::linear::drop(std::move(handle));
                          return pushed;
                      },
                      [source = std::move(ends.owner)]() mutable noexcept {
                          std::uint64_t pushed = 0;
                          for (std::uint64_t item = 0; item < kDequeItems; ++item) {
                              if (source.push_bottom(item).is_ok()) ++pushed;
                          }
                          ::foundation::linear::drop(std::move(source));
                          return pushed;
                      })
                      .expect("the thread door starts the thread that pushes");
    static_cast<void>(values);
    CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
}

// A use that the binding catches ends the process, so each attack runs in a
// child through expect_dies of the Check family.  The child must end by
// SIGABRT with the failed invariant of the binding.
void moved_from_handles_end_the_process(::fixy::TestRunnerCtx const& test) {
    constexpr ::fixy::TextView kNoChannel{"foundation: fatal invariant failed: channel_ != nullptr"};
    ::fixy::check::expect_dies(test, spsc_producer, kNoChannel);
    ::fixy::check::expect_dies(test, spsc_consumer, kNoChannel);
    ::fixy::check::expect_dies(test, pool_producer, kNoChannel);
    ::fixy::check::expect_dies(test, pool_producer_in_drained_window, kNoChannel);
    ::fixy::check::expect_dies(test, pool_consumer, kNoChannel);
    ::fixy::check::expect_dies(test, binding_after_move, kNoChannel);
    ::fixy::check::expect_dies(test, spsc_producer_moved_through_callee, kNoChannel);
    ::fixy::check::expect_dies(test, spsc_producer_moved_by_failed_try, kNoChannel);
    ::fixy::check::expect_dies(test, pool_producer_moved_through_callee, kNoChannel);
    ::fixy::check::expect_dies(test, pool_producer_moved_by_failed_try, kNoChannel);
    ::fixy::check::expect_dies(test, box_producer_moved_through_callee, kNoChannel);
    ::fixy::check::expect_dies(test, box_producer_moved_by_failed_try, kNoChannel);
    ::fixy::check::expect_dies(test, pool_lease_moved_through_callee,
                               ::fixy::TextView{"a door of a producer lease that a move emptied"});
    constexpr ::fixy::TextView kGivenAway{"a push went through a lane writer that a move or its end emptied"};
    ::fixy::check::expect_dies(test, lane_writer_after_move, kGivenAway);
    ::fixy::check::expect_dies(test, lane_writer_batch_after_end, kGivenAway);
    ::fixy::check::expect_dies(test, use_a_spent_merge_end<SpentMergeEnd::push_after_a_move>, kGivenAway);
    ::fixy::check::expect_dies(test, use_a_spent_merge_end<SpentMergeEnd::batch_after_a_move>, kGivenAway);
    ::fixy::check::expect_dies(test, use_a_spent_merge_end<SpentMergeEnd::push_after_the_close>, kGivenAway);
    ::fixy::check::expect_dies(test, use_a_spent_merge_end<SpentMergeEnd::send_after_the_close>, kGivenAway);
    ::fixy::check::expect_dies(test, use_a_spent_merge_end<SpentMergeEnd::second_close>, kNoChannel);
    ::fixy::check::expect_dies(test, use_a_spent_merge_end<SpentMergeEnd::receive_after_a_move>, kNoChannel);
    ::fixy::check::expect_dies(test, use_a_spent_merge_end<SpentMergeEnd::receive_after_the_close>, kNoChannel);
    ::fixy::check::expect_dies(test, push_through_a_spent_box_producer<true>, kGivenAway);
    ::fixy::check::expect_dies(test, push_through_a_spent_box_producer<false>, kGivenAway);
    constexpr ::fixy::TextView kEmptied{"a door of a broadcast ring got a position that a move or its end emptied"};
    ::fixy::check::expect_dies(test, BroadcastOwner::attack<BroadcastAttack::push_after_a_move>, kEmptied);
    ::fixy::check::expect_dies(test, BroadcastOwner::attack<BroadcastAttack::second_end_of_the_producer>, kEmptied);
    ::fixy::check::expect_dies(test, BroadcastOwner::attack<BroadcastAttack::visit_after_a_move>, kEmptied);
    ::fixy::check::expect_dies(test, BroadcastOwner::attack<BroadcastAttack::second_end_of_a_consumer>, kEmptied);
    ::fixy::check::expect_dies(test, use_a_spent_broadcast_end<SpentBroadcastEnd::push_after_a_move>, kEmptied);
    ::fixy::check::expect_dies(test, use_a_spent_broadcast_end<SpentBroadcastEnd::push_after_the_close>, kEmptied);
    ::fixy::check::expect_dies(test, use_a_spent_broadcast_end<SpentBroadcastEnd::second_close>, kNoChannel);
    ::fixy::check::expect_dies(test, use_a_spent_broadcast_end<SpentBroadcastEnd::receive_after_a_move>, kEmptied);
    ::fixy::check::expect_dies(test, use_a_spent_broadcast_end<SpentBroadcastEnd::batch_receive_after_the_close>,
                               kEmptied);
    ::fixy::check::pass(test, "  each use of a moved-from handle or binding ends the process\n");
}

// The source of a move of an OwnerEnd holds an empty binding, so each door of
// it ends the process before it writes bottom.
void moved_from_owner_ends_end_the_process(::fixy::TestRunnerCtx const& test) {
    constexpr ::fixy::TextView kNoChannel{"foundation: fatal invariant failed: channel_ != nullptr"};
    ::fixy::check::expect_dies(test, owner_end_moved_through_callee, kNoChannel);
    ::fixy::check::expect_dies(test, owner_end_moved_by_failed_try, kNoChannel);
    ::fixy::check::expect_dies(test, owner_end_second_writer_on_two_threads, kNoChannel);
    ::fixy::check::pass(test, "  each door of a moved-from OwnerEnd ends the process\n");
}

// The owner of the wire of the test.  It makes the proof of each side, because one thread runs
// both sides.
struct WireOwner final {
    template <class Proof>
    [[nodiscard]] static Proof prove() noexcept {
        return Proof{};
    }
};
using Wire = c::TurnWire<std::uint64_t, std::uint64_t, WireOwner>;

void moved_from_positions_end_the_process(::fixy::TestRunnerCtx const& test) {
    auto const as_asker = WireOwner::prove<Wire::asker_proof>();
    auto const as_answerer = WireOwner::prove<Wire::answerer_proof>();
    Wire wire{c::single_wire};
    Wire::AskerPosition asker = wire.open_asker(as_asker);
    Wire::AnswererPosition answerer = wire.open_answerer(as_answerer);
    wire.ask_proven(as_asker, asker, 1);
    CRUCIBLE_TEST_ASSERT(test, wire.try_hear_question_proven(as_answerer, answerer) == ::fixy::some(std::uint64_t{1}));
    wire.answer_proven(as_answerer, answerer, 2);

    Wire::AskerPosition next_asker{std::move(asker)};
    CRUCIBLE_TEST_ASSERT(test, wire.try_hear_answer_proven(as_asker, next_asker) == ::fixy::some(std::uint64_t{2}));
    CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[moved-wire-positions](moved-use): a step with a moved-from position of a wire ends the process")
    ::fixy::check::expect_dies(
        test, [&] noexcept { wire.ask_proven(as_asker, asker, 3); }, ::fixy::TextView{"own.sent_ == own.heard_"});
    ::fixy::check::expect_dies(
        test, [&] noexcept { static_cast<void>(wire.try_hear_answer_proven(as_asker, asker)); },
        ::fixy::TextView{"own.sent_ == own.heard_.next()"});

    Wire::AnswererPosition next_answerer{std::move(answerer)};
    ::fixy::check::expect_dies(
        test, [&] noexcept { static_cast<void>(wire.try_hear_question_proven(as_answerer, answerer)); },
        ::fixy::TextView{"own.sent_ == own.heard_"});
    ::fixy::check::expect_dies(
        test, [&] noexcept { wire.answer_proven(as_answerer, answerer, 3); },
        ::fixy::TextView{"own.sent_.next() == own.heard_"});
    CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
    wire.ask_proven(as_asker, next_asker, 3);
    CRUCIBLE_TEST_ASSERT(test,
                         wire.try_hear_question_proven(as_answerer, next_answerer) == ::fixy::some(std::uint64_t{3}));
    ::fixy::check::pass(test, "  each step with a moved-from position of a wire of turns ends the process\n");
}

// The target of a move of an OwnerEnd is the one writer of bottom, and a
// StealerEnd still takes the items that it pushed.
[[nodiscard]] int moved_into_owner_end_works() {
    Deque deque{};
    auto ends = c::mint_chase_lev_ends(deque);
    DequeOwner moved{std::move(ends.owner)};
    bool const is_pushed = moved.push_bottom(5).is_ok() && moved.push_bottom(6).is_ok();
    std::uint64_t const stolen = ends.stealer.steal_top().match(
        [](std::uint64_t item) noexcept { return item; }, [](c::StealEmpty) noexcept { return std::uint64_t{0}; },
        [](c::StealRetry) noexcept { return std::uint64_t{0}; });
    std::uint64_t const popped = moved.pop_bottom().value_or(0);
    ::foundation::linear::drop(std::move(moved));
    return is_pushed && stolen == 5 && popped == 6 ? 0 : 1;
}

[[nodiscard]] int moved_into_handles_work() {
    Spsc channel{};
    auto [producer_perm, consumer_perm] = spsc_halves();
    return c::with_ends(
        channel, std::move(producer_perm), std::move(consumer_perm), [&channel](auto producer, auto consumer) noexcept {
            static_assert(is_one_move_only_binding<decltype(producer)>(sizeof(Spsc::ring_type::ProducerPosition)));
            static_assert(is_one_move_only_binding<decltype(consumer)>(sizeof(Spsc::ring_type::ConsumerPosition)));
            static_assert(is_linear_handle<decltype(producer)>());
            static_assert(is_linear_handle<decltype(consumer)>());
            auto producer_moved = std::move(producer);
            auto consumer_moved = std::move(consumer);
            bool const is_through = producer_moved.try_push(7) && consumer_moved.try_pop().value_or(-1) == 7;
            // The release door gives each role and its token back, and the
            // released handle names no channel.  Each token opens a new handle
            // of its role with no second claim, while the released handles
            // live.
            auto producer_token = std::move(producer_moved).release();
            auto consumer_token = std::move(consumer_moved).release();
            bool const is_unbound =
                !producer_moved.channel_identity().is_bound() && !consumer_moved.channel_identity().is_bound();
            bool const is_open_again =
                c::with_ends(channel, std::move(producer_token), std::move(consumer_token),
                             [](auto second_producer, auto second_consumer) noexcept {
                                 bool const has_item =
                                     second_producer.try_push(8)
                                     && second_consumer.size_approx(::foundation::effects::testing::test().nondet) == 1;
                                 foundation::linear::drop(std::move(second_producer).release());
                                 foundation::linear::drop(std::move(second_consumer).release());
                                 return has_item;
                             });
            return is_through && is_unbound && is_open_again ? 0 : 1;
        });
}

// The producer handle is moved into the thread that pushes, and the consumer
// stays on the calling thread.  The thread sanitizer preset runs this with no
// report.
[[nodiscard]] int handle_moved_into_a_thread() {
    using Channel = c::channel_t<int, 64, decltype(threaded_root())>;
    constexpr int kItems = 2000;
    Channel channel{};
    auto [producer_perm, consumer_perm] =
        perm::mint_permission_split<Channel::producer_tag, Channel::consumer_tag>(threaded_root());
    ::fixy::BgLoadCtx const ctx{::foundation::effects::testing::bg()};
    return c::with_ends(channel, std::move(producer_perm), std::move(consumer_perm),
                        [&ctx](auto producer, auto consumer) noexcept {
                            auto values = ::fixy::thread::run_beside(
                                              ctx, ::fixy::thread::ThreadOptions{},
                                              [handle = std::move(producer)]() mutable noexcept {
                                                  for (int i = 1; i <= kItems;) {
                                                      if (handle.try_push(i)) ++i;
                                                  }
                                                  ::foundation::linear::drop(std::move(handle));
                                              },
                                              [owned = std::move(consumer)]() mutable noexcept {
                                                  long long sum = 0;
                                                  int received = 0;
                                                  while (received < kItems) {
                                                      auto item = owned.try_pop();
                                                      if (item.is_some()) {
                                                          sum += std::move(item).expect("the test above found an item");
                                                          ++received;
                                                      }
                                                  }
                                                  ::foundation::linear::drop(std::move(owned));
                                                  return sum;
                                              })
                                              .expect("the thread door starts the thread that pushes");
                            const long long expected = static_cast<long long>(kItems) * (kItems + 1) / 2;
                            return values.at(::fixy::index<1>()) == expected ? 0 : 1;
                        });
}

}  // namespace

int main() {
    ::fixy::TestRunnerCtx const test{::foundation::effects::testing::test()};
    moved_from_handles_end_the_process(test);
    moved_from_owner_ends_end_the_process(test);
    moved_from_positions_end_the_process(test);
    CRUCIBLE_TEST_ASSERT(test, binding_moves_its_pointer() == 0 && "the binding did not move its pointer");
    CRUCIBLE_TEST_ASSERT(test, moved_into_handles_work() == 0 && "a moved-into handle lost its channel");
    CRUCIBLE_TEST_ASSERT(test, moved_into_owner_end_works() == 0 && "a moved-into OwnerEnd lost its deque");
    CRUCIBLE_TEST_ASSERT(test, handle_moved_into_a_thread() == 0 && "a handle moved into a thread lost items");
    ::fixy::check::pass(test, "test_channel_moved_from: 40 attacks refused\n");
    return 0;
}
