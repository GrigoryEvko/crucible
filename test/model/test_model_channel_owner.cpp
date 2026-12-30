// The owner of a channel stands outside both of its sides, in each execution of some small programs.
//
// A side that closes stores its end first, and then it touches the channel again.  A parked end
// notifies the other side, and the end of a plain wire gives its role back.  The other side can be
// awake and see the end between the two.  When that side owns the channel and ends it at once, the
// last touch reads a dead object.
//
//   run_an_owner_outside    the frame around both threads owns the Box.  The join comes before the
//                           end of the channel, and no execution fails
//   run_an_owner_in_a_side  the thread of one side owns the Box and ends it after its own close.
//                           The search must find the race of the last touch with the end of the Box
//
// So each frame door refuses a body that reaches an owner of its channel, and each door that runs
// two bodies at the same time refuses a body that owns a channel of the other one (ReachesNoOwnerOf
// and EndNoChannelOfAnother of foundation/core/ChannelOwner.h).  A thread door that does not join
// refuses an end.  The wrong form hands the channel over through a place that both threads name.

#include "Litmus.h"
#include "Runtime.h"

#include <fixy/Core.h>
#include <fixy/concurrent/ChannelEnd.h>
#include <fixy/concurrent/EventCount.h>
#include <fixy/concurrent/ParkedChannel.h>
#include <fixy/concurrent/PermissionedChannel.h>
#include <foundation/Linear.h>
#include <foundation/Platform.h>
#include <foundation/effects/Ctx.h>
#include <foundation/permissions/Permission.h>

#include <cstdint>
#include <utility>

namespace {

namespace model = crucible::test::model;
namespace cc = ::fixy::concurrent;
namespace eff = ::foundation::effects;
namespace perm = ::foundation::permissions;
using Item = std::uint32_t;
using cc::operator""_us;
using ParkAtOnce = cc::SpinFor<0_us>;
using WaitCtx =
    eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::Alloc, eff::Effect::Block, eff::Effect::Nondet>>;
[[nodiscard]] WaitCtx context() noexcept { return WaitCtx{eff::testing::bg()}; }

struct WireTag final {};

enum class Form : std::uint8_t {
    plain,
    parked,
};
template <Form How, class Root>
struct WireOf final {
    using type = cc::channel_t<Item, 1, Root>;
};
template <class Root>
struct WireOf<Form::parked, Root> final {
    using type = cc::ParkedChannel<cc::channel_t<Item, 1, Root>>;
};

// The side that closes first.  The producer sends nothing and closes, or it pushes until it learns
// that the consumer closed.  The consumer waits for the end of the stream, or it closes at once.
enum class First : std::uint8_t {
    producer,
    consumer,
};

template <First Closes, Form How, class Wire>
void run_a_side(Wire& wire, perm::Permission<typename Wire::producer_tag, typename Wire::brand_type> token) noexcept {
    cc::with_producer(wire, std::move(token), [](auto end) noexcept {
        if constexpr (How == Form::plain) {
            std::move(end).close();
        } else {
            if constexpr (Closes == First::consumer)
                while (end.template push_waiting<ParkAtOnce>(context(), Item{1}).is_ok()) {}
            std::move(end).close(context());
        }
    });
}

template <First Closes, Form How, class Wire>
void run_a_side(Wire& wire, perm::Permission<typename Wire::consumer_tag, typename Wire::brand_type> token) noexcept {
    cc::with_consumer(wire, std::move(token), [](auto end) noexcept {
        if constexpr (How == Form::plain) {
            while (!end.is_closed())
                CRUCIBLE_SPIN_PAUSE;
            ::foundation::linear::drop(std::move(end));
        } else {
            if constexpr (Closes == First::producer)
                static_cast<void>(end.template receive_waiting<ParkAtOnce>(context()));
            std::move(end).close(context());
        }
    });
}

template <First Closes, Form How>
void run_an_owner_outside(model::Run run) noexcept {
    auto root = perm::mint_permission_root<cc::channel_tag::Whole<cc::ChannelForm::wire, WireTag>>();
    using Wire = typename WireOf<How, decltype(root)>::type;
    ::fixy::Box<Wire> owner = ::fixy::mint_box<Wire>(eff::testing::test().alloc);
    Wire& wire = *owner;
    auto [producer, consumer] =
        perm::mint_permission_split<typename Wire::producer_tag, typename Wire::consumer_tag>(std::move(root));
    model::run_owning_threads(
        run,
        [&wire, token = std::move(producer)]() mutable noexcept { run_a_side<Closes, How>(wire, std::move(token)); },
        [&wire, token = std::move(consumer)]() mutable noexcept { run_a_side<Closes, How>(wire, std::move(token)); });
}

// The place through which the owner gives the wire to the other thread.
template <class Wire>
class HandOver final {
    using WireRef = ::fixy::Ref<Wire, ::foundation::core::stated_brand_t<typename Wire::brand_type>>;
    ::fixy::Option<WireRef> wire_{::fixy::none};
    ::fixy::Atomic<Item> is_given_{0};

public:
    void give(Wire& wire) noexcept {
        wire_.fill(::fixy::to(wire));
        is_given_.store_release(1);
    }
    [[nodiscard]] WireRef wait_for_the_wire() noexcept {
        while (is_given_.load_acquire() == 0)
            CRUCIBLE_SPIN_PAUSE;
        return wire_.take().expect("the owner gave the wire");
    }
};

// The side of the token own makes the Box and ends it, and the side of the token other borrows the
// channel.
template <First Closes, Form How, class Wire, class Own, class Other>
void run_two_sides(model::Run run, Own own, Other other) noexcept {
    HandOver<Wire> hand{};
    model::run_owning_threads(
        run,
        [&hand, token = std::move(own)]() mutable noexcept {
            ::fixy::Box<Wire> owner = ::fixy::mint_box<Wire>(eff::testing::test().alloc);
            hand.give(*owner);
            run_a_side<Closes, How>(*owner, std::move(token));
        },
        [&hand, token = std::move(other)]() mutable noexcept {
            auto const wire = hand.wait_for_the_wire();
            run_a_side<Closes, How>(*wire, std::move(token));
        });
}

// The side that closes last owns the Box, so it sees the end of the other side first.
template <First Closes, Form How>
void run_an_owner_in_a_side(model::Run run) noexcept {
    auto root = perm::mint_permission_root<cc::channel_tag::Whole<cc::ChannelForm::wire, WireTag>>();
    using Wire = typename WireOf<How, decltype(root)>::type;
    auto [producer, consumer] =
        perm::mint_permission_split<typename Wire::producer_tag, typename Wire::consumer_tag>(std::move(root));
    if constexpr (Closes == First::producer) {
        run_two_sides<Closes, How, Wire>(run, std::move(consumer), std::move(producer));
    } else {
        run_two_sides<Closes, How, Wire>(run, std::move(producer), std::move(consumer));
    }
}

}  // namespace

int main() {
    constexpr ::fixy::TextView kRace{"a data race"};
    model::expect_success("a parked wire, the producer closes", run_an_owner_outside<First::producer, Form::parked>);
    model::expect_success("a parked wire, the consumer closes", run_an_owner_outside<First::consumer, Form::parked>);
    model::expect_success("a plain wire", run_an_owner_outside<First::producer, Form::plain>);
    model::expect_failure("the consumer owns a parked wire", kRace,
                          run_an_owner_in_a_side<First::producer, Form::parked>);
    model::expect_failure("the producer owns a parked wire", kRace,
                          run_an_owner_in_a_side<First::consumer, Form::parked>);
    model::expect_failure("the consumer owns a plain wire", "an access to a block after its free",
                          run_an_owner_in_a_side<First::producer, Form::plain>);
    return 0;
}
