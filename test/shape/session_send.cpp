// The probe of the steady loop of a session send on a local handle.
//
// test/shape/check_session_send.py reads the disassembly of this object in a
// build at -O2 or -O3, and it checks the innermost loop of the function below.
// The function moves a handle into a local, sends each item through it, and
// moves it back, as a real caller that keeps its handle on its own stack.  A
// step can call the cold note of a holder change (fixy/session/Stepping.h).
// No call can reach the local, so the steady loop must keep the handle and
// the item in registers: no load of a field of the handle, no read of the
// thread slot, and no call.
//
// The function takes its operands as parameters, so the optimizer cannot fold
// them into the code.  It is [[gnu::used]] in an unnamed namespace, so the
// compiler emits it and its name stays in this unit.

#include <fixy/channels/SubstrateSessionBridge.h>
#include <fixy/concurrent/PermissionedChannel.h>
#include <fixy/session/Entry.h>
#include <fixy/session/Handle.h>
#include <fixy/session/Mint.h>
#include <fixy/session/ProtocolChannel.h>

#include <foundation/Linear.h>
#include <foundation/core/Seat.h>
#include <foundation/effects/Ctx.h>
#include <foundation/permissions/Permission.h>

#include <cstdint>
#include <utility>

namespace {

namespace s = ::fixy::session;

using Item = std::uint64_t;

// A value Resource, so the handle owns its channel and a send writes the
// state of the handle.
struct ProbeChannel {
    static constexpr s::SessionReach session_reach = s::SessionReach::Local;
    Item last = 0;
};

// The trying write: it always has room.
constexpr auto write_item = [](ProbeChannel& channel, Item& value) noexcept {
    channel.last = value;
    return true;
};

// The brand of the thread of the probe.  A pin takes a context of a named
// thread, so the form of a pin pins under the branded foreground context.
struct ProbeThread final {};

using SendLoop = s::Loop<s::Send<Item, s::Continue>>;
using LoopHandle =
    decltype(s::mint_session<SendLoop>(::foundation::effects::testing::foreground(), std::declval<ProbeChannel>()));

[[gnu::used]] void send_on_a_local_handle(LoopHandle& handle, Item& item, std::uint32_t count) noexcept {
    LoopHandle local = std::move(handle);
    Item value = item;
    for (std::uint32_t sent = 0; sent < count; ++sent) {
        local = std::move(local).send(++value, write_item);
    }
    item = value;
    handle = std::move(local);
}

// The form of a pin: the handle of the caller goes into a pin, and the body
// of the pin sends each item through the pinned handle.  A step under the
// pinned policy has no holder check, so the steady loop reads no memory, not
// even the slot of the thread, and calls nothing.  The count of the loop is a
// parameter, so the function keeps its loop.
[[gnu::used]] void send_through_a_pin(LoopHandle& handle, Item& item, std::uint32_t count) noexcept {
    handle = s::HandleFactory::pin(::foundation::effects::testing::foreground<ProbeThread>(), std::move(handle),
                                   [&item, count](auto pinned) noexcept {
                                       Item value = item;
                                       for (std::uint32_t sent = 0; sent < count; ++sent) {
                                           pinned = std::move(pinned).send(++value, write_item);
                                       }
                                       item = value;
                                       return pinned;
                                   });
}

// The count of the iterations.  A handle outside each loop keeps no count
// (handle_core::keeps_iteration_count of fixy/session/Handle.h), so its send
// adds one to nothing.  The probe sends one item from the first position of a
// protocol with no loop, and the item is a parameter, so no add of one is in
// the function.  The control sends one item through a handle in a loop, and
// the Continue after the send adds one to the count, the only value that the
// send adds one to.
using SendTwice = s::Send<Item, s::Send<Item, s::End>>;
using TwiceHandle =
    decltype(s::mint_session<SendTwice>(::foundation::effects::testing::foreground(), std::declval<ProbeChannel>()));
using OnceMoreHandle = decltype(std::declval<TwiceHandle>().send(std::declval<Item>(), write_item));

[[gnu::used]] void send_once_outside_a_loop(TwiceHandle& handle, OnceMoreHandle& next, Item item) noexcept {
    next = std::move(handle).send(item, write_item);
}

[[gnu::used]] void send_once_in_a_loop(LoopHandle& handle, Item item) noexcept {
    handle = std::move(handle).send(item, write_item);
}

// The guard of a self-move.  The move assignment of a handle compares the
// address of its target with the address of its source.  A step builds the
// next handle as a new object, so in each steady loop above the compiler knows
// that the two addresses differ and folds the compare.  The control assigns a
// handle through two references, so the compiler cannot fold the compare, and
// the check must find it.
[[gnu::used]] void move_through_two_names(LoopHandle& target, LoopHandle& source) noexcept {
    target = std::move(source);
}

// The place of a body.  Each side of a forked channel opens its session on the
// thread of the side, and then it runs its body, in one function.  GCC takes a
// function that always calls a cold function for a cold function too: it puts
// the function into the section .text.unlikely and compiles its loops for
// size.  So the opening of a side calls no cold function, and the body stays
// in the hot section.  The control always calls a cold function, so the check
// must find it in the cold section.
struct SendingSide;
struct ReceivingSide;
struct ProbeSides {
    using permission_row = ::foundation::effects::Row<>;
    using permission_split = ::foundation::permissions::split_into<SendingSide, ReceivingSide>;
};
struct SendingSide {
    using permission_row = ::foundation::effects::Row<>;
    using permission_parent = ProbeSides;
};
struct ReceivingSide {
    using permission_row = ::foundation::effects::Row<>;
    using permission_parent = ProbeSides;
};
using SidesCtx = ::foundation::effects::Ctx<
    ::foundation::effects::Bg,
    ::foundation::effects::Row<::foundation::effects::Effect::Bg, ::foundation::effects::Effect::Alloc>>;

// Each body has a loop of its own beside its one step.  The probe never runs,
// so the loops take their terms from a volatile object.
Item volatile g_source = 0;

struct SendingBody {
    std::uint32_t count = 0;

    template <class Head, class View, class Ctx>
    [[nodiscard]] auto operator()(Head head, View const& /*view*/, Ctx const& ctx) noexcept {
        Item item = 0;
        for (std::uint32_t added = 0; added < count; ++added) {
            item = item * 3 + g_source;
        }
        return std::move(head).send(ctx, item);
    }
};
struct ReceivingBody {
    std::uint32_t count = 0;

    template <class Head, class View, class Ctx>
    [[nodiscard]] auto operator()(Head head, View const& /*view*/, Ctx const& ctx) noexcept {
        auto [item, at_end] = std::move(head).recv(ctx);
        for (std::uint32_t added = 0; added < count; ++added) {
            item = item * 3 + g_source;
        }
        g_source = item;
        return std::move(at_end);
    }
};

[[gnu::used]] void fork_two_bodies(std::uint32_t count) noexcept {
    SidesCtx const ctx{::foundation::effects::testing::bg()};
    auto back = s::mint_forked_channel<s::Send<Item, s::End>, SendingSide, ReceivingSide>(
        ctx, ::foundation::permissions::mint_permission_root<ProbeSides>(), SendingBody{count}, ReceivingBody{count});
    ::foundation::linear::drop(std::move(back).expect("the fork starts a thread for each side"));
}

[[gnu::cold, gnu::noinline]] void note_a_start(Item volatile& start) noexcept { start = 1; }

[[gnu::used]] Item start_and_add(Item volatile& start, Item item, std::uint32_t count) noexcept {
    note_a_start(start);
    for (std::uint32_t added = 0; added < count; ++added) {
        item = item * 3 + start;
    }
    return item;
}

// The control of the check: the loop steps the handle and the item of the
// caller in place.  The cold note can write each value that the caller can
// reach through a pointer, so this loop keeps the handle in memory, and the
// check must find that.  A check that finds nothing here cannot see the
// defect that it guards.
[[gnu::used]] void send_in_caller_memory(LoopHandle& handle, Item& item, std::uint32_t count) noexcept {
    for (std::uint32_t sent = 0; sent < count; ++sent) {
        handle = std::move(handle).send(++item, write_item);
    }
}

// The two sessions of a wire, each in a Seat of the caller.  The end of a wire
// holds the position of its side, two words that move at each step
// (fixy/concurrent/SpscRing.h).  A receive runs the holder check at each of its
// moves, and GCC merges the checks only while few statements stand between them.
// So the receive must hold no more holder compares than the send.
struct WireTag final {};
struct WireScope final {};

template <class Tag>
[[nodiscard]] auto wire_root() noexcept {
    return ::foundation::permissions::mint_permission_root<
        ::fixy::concurrent::channel_tag::Whole<::fixy::concurrent::ChannelForm::wire, Tag>>();
}

using Wire = ::fixy::concurrent::channel_t<Item, 64, decltype(wire_root<WireTag>())>;

using WireProducer = ::fixy::concurrent::ProducerHandle<Wire, WireScope>;
using WireConsumer = ::fixy::concurrent::ConsumerHandle<Wire, WireScope>;

template <::fixy::channels::Direction Dir, class Handle>
using WireSeat = ::foundation::core::Seat<decltype(::fixy::channels::mint_substrate_session<Wire, Dir>(
    ::foundation::effects::testing::foreground(), std::declval<Handle>()))>;
using SendSeat = WireSeat<::fixy::channels::Direction::Producer, WireProducer>;
using ReceiveSeat = WireSeat<::fixy::channels::Direction::Consumer, WireConsumer>;

[[gnu::used]] void send_to_a_wire(SendSeat& seat, Item& item, std::uint32_t count) noexcept {
    for (std::uint32_t sent = 0; sent < count; ++sent) {
        seat.step([value = ++item](auto&& session) noexcept {
            return std::move(session).send(::foundation::effects::testing::foreground(), value);
        });
    }
}

[[gnu::used]] void receive_from_a_wire(ReceiveSeat& seat, Item& sum, std::uint32_t count) noexcept {
    for (std::uint32_t received = 0; received < count; ++received) {
        Item taken = 0;
        seat.step([&taken](auto&& session) noexcept {
            auto [value, next] = std::move(session).recv(::foundation::effects::testing::foreground());
            taken = value;
            return std::move(next);
        });
        sum += taken;
    }
}

// The move of a producer end.  A send moves the end before it pushes, and the
// send before stored one of the two words of the position.  A core forwards no
// store into a wider load, so the move must load the two words one by one.
[[gnu::used]] WireProducer move_a_producer_end(WireProducer& end) noexcept { return std::move(end); }

// The same move over a stream wire whose push steps its cursor alone.  The two
// words of its position have two types, so that GCC does not join them in a
// vector register (CountedSpan of foundation/core/StreamLines.h).  A push of one
// item stores the item, the count of its line and the cursor, and no fourth word.
struct[[= ::fixy::concurrent::item_stream{}]] StreamTag final {};

using StreamWire = ::fixy::concurrent::channel_t<Item, 1024, decltype(wire_root<StreamTag>())>;
using StreamProducer = ::fixy::concurrent::ProducerHandle<StreamWire, WireScope>;

[[gnu::used]] StreamProducer move_a_stream_end(StreamProducer& end) noexcept { return std::move(end); }
[[gnu::used]] bool push_to_a_stream(StreamProducer& end, Item item) noexcept { return end.try_push(item); }

// The control of the vector load: a copy of two words with no such rule is one
// load of the two, and the check must find that load.
struct TwoWords final {
    Item first = 0;
    Item second = 0;
};

[[gnu::used]] void copy_two_words(TwoWords& target, TwoWords const& source) noexcept { target = source; }

}  // namespace
