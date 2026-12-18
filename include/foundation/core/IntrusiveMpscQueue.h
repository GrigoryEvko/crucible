#pragma once

// An intrusive queue of many producers and one consumer: the queue of Vyukov,
// with a link member in each node and a stub node of its own.
//
//   MpscLink<Node>                           the link member of a node: the
//                                            next node, which the producer of
//                                            that node writes
//   IntrusiveMpscQueue<Node, Link, Consumer, Pause>
//                                            the queue of the nodes whose
//                                            member Link is an MpscLink<Node>,
//                                            with the proof class Consumer of
//                                            its one consumer
//   queue.push(node)                         a producer links the node at the
//                                            back: one exchange and one store
//   queue.take(consumer, body)               the consumer takes the front
//                                            node and gives it to body, or
//                                            tells that the queue is empty or
//                                            that a link is missing
//   queue.has_linked_node(consumer)          the consumer learns with two
//                                            loads whether a take can give a
//                                            node
//
// Consumer
//   The front and the stub are plain, so only one thread may read and write
//   them.  Each door of the consumer takes the token of the class Consumer:
//   it carries authority{}, it does not copy, and no public constructor
//   builds it.  The owner of the queue keeps the one token, so a second
//   consumer, which holds no token, does not compile
//   (neg_mpsc_queue_take_with_no_consumer).
//
//   The queue states no synchronized{} of foundation/Transfer.h, because the
//   walk of that header does not accept an intrusive link.  The back is a
//   cell of a pointer to a node, and the walk reads a pointer as no value
//   that moves between threads.  A cell of a Ref of a node fails the walk
//   too, because a node holds plain words.  The refusal fails closed: a door
//   that needs a Synchronized class refuses the queue and each class that
//   holds it, such as the inbox of a heap.
//
// Push
//   A producer writes no link to its node, exchanges the back of the queue
//   with its node, and stores the link of the node before it.  So a push is
//   wait-free: one locked instruction and one release store, with no loop and
//   no wait, also under contention.  The queue has no bound, so no producer
//   meets a full queue.
//
// Take
//   Only the consumer reads the front.  A node whose link is missing ends the
//   take: a producer exchanged the back past it and has not yet stored the
//   link.  The take then gives MpscTakeKind::link_missing and gives no node,
//   so a later take finds the node again once the link is stored.  A
//   producer that stops for ever between its exchange and its store, such as
//   a thread that a fork left behind, keeps each later node in the queue, and
//   no take waits for it.  The last node of the queue leaves through the
//   stub: the consumer pushes the stub behind it, and then the link of the
//   last node names the stub or a later node.
//
// Nodes
//   A node is in at most one queue at a time, and it lives until the consumer
//   takes it.  A producer gives up the node at its push, and the consumer owns
//   it after its take.  The stub is a node of the queue itself, so Node has a
//   default constructor, and the queue cannot copy or move: each link of its
//   nodes can name the stub.
//
// Pause
//   Pause is a seam of the stress test: Pause::between_exchange_and_link()
//   runs between the exchange and the store of the link, so a test widens the
//   window of a missing link.  NoMpscPause runs nothing, and the compiler
//   removes its call.
//
// Threads
//   push runs on any thread.  take runs on the one consumer thread, which
//   holds the token of the consumer.  The back and the front lie on cache lines of
//   their own, so the producers and the consumer share no line apart from the
//   links of the nodes.

#include <foundation/Linear.h>
#include <foundation/Platform.h>
#include <foundation/core/Atomic.h>

#include <cstdint>
#include <type_traits>

namespace foundation::core {

// The link of a node of an IntrusiveMpscQueue: the next node of the queue, or
// null at the back.  A node holds one link for each queue that it can join.
template <class Node>
class MpscLink final {
public:
    constexpr MpscLink() noexcept = default;
    MpscLink(MpscLink const&) = delete("a link names the next node of one queue: a copy would link a second node");
    MpscLink& operator=(MpscLink const&) = delete("a link names the next node of one queue");

private:
    template <class QueueNode, auto Link, class Consumer, class Pause>
        requires std::is_class_v<Consumer> && (!std::is_copy_constructible_v<Consumer>)
    friend class IntrusiveMpscQueue;

    Atomic<Node*> next_{nullptr};
};

// The pause of a push that runs nothing (the pause).
struct NoMpscPause final {
    CRUCIBLE_INLINE static void between_exchange_and_link() noexcept {}
};

// The answer of a take (the take).
enum class MpscTakeKind : std::uint8_t {
    taken,
    empty,
    link_missing,
};

// The queue (the header).  Link is a pointer to the MpscLink<Node> member of
// Node, and Consumer is the token of the one consumer (the consumer).  The
// queue lives at its place.
template <class Node, auto Link, class Consumer, class Pause = NoMpscPause>
    requires std::is_class_v<Consumer> && (!std::is_copy_constructible_v<Consumer>)
class IntrusiveMpscQueue final {
public:
    // The token of the consumer (the consumer).
    using consumer_type = Consumer;

    constexpr IntrusiveMpscQueue() noexcept = default;
    IntrusiveMpscQueue(IntrusiveMpscQueue const&) = delete("the links of the nodes of a queue can name its stub");
    IntrusiveMpscQueue&
    operator=(IntrusiveMpscQueue const&) = delete("the links of the nodes of a queue can name its stub");

    // Links the node at the back of the queue (the push).  Any thread can
    // call it.  The node is in no queue.  Complexity: O(1), one exchange and
    // one release store, wait-free.
    void push(Node& node) noexcept {
        (node.*Link).next_.store_release(nullptr);
        Node* const before = back_.exchange_acq_rel(&node);
        Pause::between_exchange_and_link();
        (before->*Link).next_.store_release(&node);
    }

    // Takes the front node, gives it to body, and gives taken (the take).
    // body takes a Node&, and the consumer owns the node from then on.  An
    // empty queue and a missing link give their kind and call no body.  Only
    // the holder of the token of the consumer calls it.  Complexity: O(1),
    // and one exchange when the last node leaves through the stub.
    template <class Body>
        requires std::is_nothrow_invocable_v<Body&, Node&>
    [[nodiscard]] MpscTakeKind take(Consumer& /*consumer*/, Body&& body) noexcept {
        Node* front = front_;
        Node* next = link_of_(*front);
        if (front == &stub_) {
            if (next == nullptr) return is_back_(stub_) ? MpscTakeKind::empty : MpscTakeKind::link_missing;
            front_ = next;
            front = next;
            next = link_of_(*front);
        }
        if (next == nullptr) {
            // The front is the last linked node.  It is the back, or a
            // producer exchanged the back past it and has not stored its
            // link.
            if (!is_back_(*front)) return MpscTakeKind::link_missing;
            push(stub_);
            next = link_of_(*front);
            if (next == nullptr) return MpscTakeKind::link_missing;
        }
        front_ = next;
        ::foundation::linear::call_lent(body, *front);
        return MpscTakeKind::taken;
    }

    // True when a take can give a node: the front is a node of a producer,
    // or the stub has a link.  False means that a take now gives empty or
    // link_missing, so the consumer can skip the take.  Only the holder of
    // the token of the consumer calls it.  Complexity: O(1), one load of the
    // front and at most one acquire load of the link of the stub.
    [[nodiscard]] bool has_linked_node(Consumer& /*consumer*/) noexcept {
        return front_ != &stub_ || link_of_(stub_) != nullptr;
    }

private:
    [[nodiscard]] static Node* link_of_(Node& node) noexcept { return (node.*Link).next_.load_acquire(); }
    [[nodiscard]] bool is_back_(Node const& node) const noexcept { return back_.load_acquire() == &node; }

    // The producers exchange the back.
    alignas(64) Atomic<Node*> back_{&stub_};
    // The consumer reads and writes the front and pushes the stub.
    alignas(64) Node* front_{&stub_};
    Node stub_{};
};

}  // namespace foundation::core
