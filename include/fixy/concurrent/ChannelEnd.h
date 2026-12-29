#pragma once

// The end of the stream of a channel: why a receive gives no item, and the
// count of the live producer handles that tells the end.
//
// End of the stream
//     A channel is closed when its last live producer handle ended with its
//     token and no producer handle started after that end.  A fresh channel
//     is open, because no producer ended yet.  A handle that starts opens the
//     channel again: the open of an SPSC producer, a lend of an MPSC
//     producer.  A handle that gives its token back through a release door
//     does not close the channel, because the token can open a handle again.
//     A moved-from handle holds no role, and its end changes nothing.
//
//     try_receive of a consumer handle gives a Received: the oldest item,
//     RingEmpty when the ring is empty and a producer can still push, or
//     StreamEnded.  It reads the closed state only after a pop that found the
//     ring empty, with acquire order.  Each push of a producer comes before
//     the end of its handle, so a pop after that read finds each item that
//     the stream still holds.  try_receive gives StreamEnded only when that
//     pop finds the ring empty.  A consumer that saw StreamEnded has thus seen
//     every item of that stream.  A producer that starts after the end starts
//     a new stream on the same ring.
//
//     A match of a Received has one arm for each case, so a consumer that
//     forgets the end of the stream does not compile.  A drain loop stops on
//     StreamEnded, with no sentinel in the stream.  So a consumer whose
//     producers end with no last message still ends, and the join of its
//     thread ends.
//
// Word of the roster
//     ProducerRoster holds one word: the count of the live producer handles
//     in the low 63 bits, and the closed bit at the top.  The closed bit is
//     set only with a count of zero.  Each change of the word is one
//     acquire-release compare-and-swap.  The end of the last handle sets the
//     closed bit in the same step that takes the count to zero.  The start of
//     a handle takes the count up and clears the bit in one step.  So no
//     interleaving of an end and a start loses either one.  Each write of the
//     word is a read-modify-write, so an acquire read of the closed bit
//     synchronizes with the end of each producer handle of the stream.  The
//     word has a cache line of its own, because the producers write it and
//     the consumer reads it.

#include <fixy/concurrent/EventCount.h>

#include <foundation/Lifetime.h>
#include <foundation/Linear.h>
#include <foundation/Pinned.h>
#include <foundation/Platform.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Fatal.h>
#include <foundation/core/OneOf.h>

#include <cstdint>
#include <utility>

namespace fixy::concurrent {

// The two answers of a receive with no item, as types of their own (the end of the
// stream).  The ring is empty, and a producer can still push.
struct RingEmpty final {
    [[nodiscard]] friend constexpr bool operator==(RingEmpty, RingEmpty) noexcept = default;
};
// Each producer ended, and each item of the stream left the ring.
struct StreamEnded final {
    [[nodiscard]] friend constexpr bool operator==(StreamEnded, StreamEnded) noexcept = default;
};

// The answer of a look that found an item (look of fixy/concurrent/MergeChannel.h).  The next
// receive gives the item.
struct ItemWaits final {
    [[nodiscard]] friend constexpr bool operator==(ItemWaits, ItemWaits) noexcept = default;
};

// The answer of a receive with one arm for each case: match takes the item, the
// empty ring and the end of the stream.
template <class T>
using Received = ::foundation::core::OneOf<T, RingEmpty, StreamEnded>;

// The three answers of a send, as types of their own (Sent).  The lane holds the item.
// That is no promise of a receive: the consumer can close before it takes the item.
struct ItemTaken final {};
// The lane has no room, and the consumer can still make some.
struct LaneFull final {};
// The consumer closed, and the lane has no room.  No later send of the producer finds room.
struct ConsumerGone final {};

// The answer of a send with one arm for each case.  Taken is ItemTaken, or the count of
// the items that a lane took from a batch.  A producer of a merge channel gives it
// (fixy/concurrent/MergeChannel.h).
template <class Taken>
using Sent = ::foundation::core::OneOf<Taken, LaneFull, ConsumerGone>;

// The refusal of a send that moves its item, such as a Box: why, as the type LaneFull or
// ConsumerGone, and the item.  The class is linear, so the caller takes the item back on
// each path, and no refusal loses it in silence.
template <class Why, class Item>
class [[nodiscard]][[= ::foundation::linear::linear{}]][[= ::foundation::lifetime::no_start_over_bytes{}]]
    GivenBack final {
    Item item_;

public:
    using reason = Why;

    [[nodiscard]] explicit GivenBack(Item&& item) noexcept : item_{std::move(item)} {}
    [[nodiscard]] GivenBack(GivenBack&&) noexcept = default;
    GivenBack(GivenBack const&) = delete("a refusal holds the one item of a send");
    GivenBack& operator=(GivenBack const&) = delete("a refusal holds the one item of a send");
    GivenBack& operator=(GivenBack&&) = delete("a refusal holds the one item of a send");
    ~GivenBack() = default;

    // The item, for a later send or for its own end.
    [[nodiscard]] Item take_item() && noexcept { return std::move(item_); }
};

// The answer of a send that moves its item.  The lane holds the item, or the arm of the
// refusal gives it back.
template <class Item>
using SentOrBack = ::foundation::core::OneOf<ItemTaken, GivenBack<LaneFull, Item>, GivenBack<ConsumerGone, Item>>;

// The live producer handles of one channel, and the end of its stream (the
// word of the roster).  Each producer handle of the channel writes it, and
// the consumer reads it.
class ProducerRoster : ::foundation::Pinned<ProducerRoster> {
public:
    constexpr ProducerRoster() noexcept = default;

    // A producer handle starts.  The channel is open again.
    void add_producer() noexcept {
        update_([](std::uint64_t observed) noexcept {
            std::uint64_t const count = observed & count_mask;
            CRUCIBLE_FATAL_INVARIANT(count < count_mask);
            return count + 1;
        });
    }

    // A producer handle ends with its token.  The last one closes the
    // channel.
    void end_producer() noexcept {
        update_([](std::uint64_t observed) noexcept {
            std::uint64_t const count = observed & count_mask;
            CRUCIBLE_FATAL_INVARIANT(count > 0);
            return count == 1 ? closed_bit : count - 1;
        });
    }

    // A producer handle gives its token back through a release door.  The
    // channel stays open, because the token can open a handle again.
    void release_producer() noexcept {
        update_([](std::uint64_t observed) noexcept {
            std::uint64_t const count = observed & count_mask;
            CRUCIBLE_FATAL_INVARIANT(count > 0);
            return count - 1;
        });
    }

    // True when the last producer handle ended and no handle started after
    // it.  An acquire read, so a pop after a true answer sees each push of
    // the stream.
    [[nodiscard]] bool is_closed() const noexcept { return state_->load_acquire() == closed_bit; }

    // The count of the live producer handles.  A snapshot for a test.
    [[nodiscard]] std::uint64_t live_producers() const noexcept { return state_->load_acquire() & count_mask; }

private:
    static constexpr std::uint64_t closed_bit = std::uint64_t{1} << 63;
    static constexpr std::uint64_t count_mask = closed_bit - 1;

    // Stores next(observed) over the word that it read, with one
    // compare-and-swap.  A refused swap reads the word again.
    template <class Next>
    void update_(Next next) noexcept {
        std::uint64_t observed = state_->load_acquire();
        for (;;) {
            bool is_stored = true;
            for (::foundation::core::CasRefusal<std::uint64_t> const& refusal :
                 state_->cas_acq_rel(observed, ::foundation::linear::call_lent(next, observed)).err()) {
                observed = refusal.observed;
                is_stored = false;
            }
            if (is_stored) return;
        }
    }

    ::foundation::core::CacheLine<::foundation::core::Atomic<std::uint64_t>> state_{};
};

namespace detail {

// The answer of a receive from the pop of its ring: the item, or Why when the pop found none.
template <class Why, class T>
[[nodiscard, gnu::always_inline]] constexpr Received<T> received_or(::foundation::core::Option<T>&& popped) noexcept {
    if (popped.is_none()) return Received<T>{Why{}};
    return Received<T>{std::move(popped).expect("the test above found an item")};
}

// The item of an answer, or no value for each other case.
template <class T, class... Reasons>
[[nodiscard, gnu::always_inline]] constexpr ::foundation::core::Option<T>
item_of(::foundation::core::OneOf<T, Reasons...>&& answer) noexcept {
    if (!answer.template is<T>()) return ::foundation::core::none;
    return ::foundation::core::Option<T>::some(std::move(answer).template expect<T>("the test above found an item"));
}

// The end of the process when a wait ended with no answer.  The function is no template, so
// the text of its place does not spell out the types of a wait.
[[noreturn]] CRUCIBLE_COLD inline void abort_wait_with_no_answer() noexcept {
    ::foundation::core::fatal("a wait for an item ended with no item and before the end of the stream");
}

// Waits by Policy until receive gives an item or the end of the stream, and gives that
// answer.  receive gives a Received<T>.  The condition of the wait is a receive, so a producer
// that notifies events after each push and after its close loses no wake.  events is the
// EventCount of one consumer, or the GroupEventCount of the consumers of a broadcast.
// receive captures the consumer end that calls this function, so the wait does not ask its
// captures (wait_unasked_ of fixy/concurrent/EventCount.h).
template <WaitPolicy Policy, class T, class Ctx, class Events, class Receive>
    requires CtxFitsWaitPolicy<Ctx, Policy>
[[nodiscard]] ::foundation::core::OneOf<T, StreamEnded> receive_by_waiting(Ctx const& ctx, Events& events,
                                                                           Receive receive) noexcept {
    using Got = ::foundation::core::OneOf<T, StreamEnded>;
    ::foundation::core::Option<Got> got{::foundation::core::none};
    wait_unasked_<Policy>(ctx, events, [receive, &got]() noexcept {
        return ::foundation::linear::call_lent(receive).match(
            [&got](T item) noexcept {
                got.fill(Got{std::move(item)});
                return true;
            },
            [](RingEmpty) noexcept { return false; },
            [&got](StreamEnded end) noexcept {
                got.fill(Got{end});
                return true;
            });
    });
    if (got.is_none()) [[unlikely]] {
        abort_wait_with_no_answer();
    }
    return std::move(got).expect("the test above found an answer");
}

}  // namespace detail

// The item of a receive that waited, or no value at the end of the stream.
template <class T>
[[nodiscard, gnu::always_inline]] constexpr ::foundation::core::Option<T>
item_before_the_end(::foundation::core::OneOf<T, StreamEnded>&& answer) noexcept {
    return detail::item_of(std::move(answer));
}
template <class T>
constexpr ::foundation::core::Option<T> item_before_the_end(Received<T>&& answer) =
    delete("no value would mean an empty ring and also the end of the stream: match the answer, with an arm for each "
           "case, or wait for the item with receive_waiting");

}  // namespace fixy::concurrent
