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
//   NodeLease<Node, Link>                    the one name of a node that is in
//                                            no queue: one pointer, linear
//   mint_node_lease<Node, Link>(key, node)   the lease of a node, with the key
//                                            of the doors that name a node by
//                                            itself
//   *lease, lease->member                    the node, while the lease holds it
//   lease.address(key)                       the address of the node as a word,
//                                            an identity word and no route
//                                            back to the node
//   std::move(lease).end(reason)             ends the lease, with the reason of
//                                            the caller: the one drop door
//   queue.push(lease)                        a producer gives the lease and
//                                            links its node at the back: one
//                                            exchange and one store
//   queue.take(consumer)                     the consumer takes the front node
//                                            as a lease, or the miss: the
//                                            queue is empty, or a link is
//                                            missing
//   queue.has_linked_node(consumer)          the consumer learns with two
//                                            loads whether a take can give a
//                                            node
//   queue.abandon_after_fork(consumer, body) in a child after a fork, the
//                                            consumer resets a queue whose
//                                            link is missing for good, and
//                                            body takes the front and the
//                                            back node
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
//   link.  The take then gives MpscMiss::link_missing and gives no node,
//   so a later take finds the node again once the link is stored.  A
//   producer that stops for ever between its exchange and its store, such as
//   a thread that a fork left behind, keeps each later node in the queue, and
//   no take waits for it.  The last node of the queue leaves through the
//   stub: the consumer pushes the stub behind it, and then the link of the
//   last node names the stub or a later node.
//
// Nodes
//   A node is in at most one queue at a time, and it lives until the consumer
//   takes it.  The lease is the one name of a node that is in no queue: a
//   push takes the lease by move, and a take gives a new lease of the front
//   node.  The lease is linear, so each lease that a take gives goes to a
//   push or to its end, and no path drops a node in silence.  A lease does
//   not copy, so no node is pushed two times.  Only the key NodeLeaseKey
//   makes a lease of a node by its name, and the rule owners admits the key
//   only in the owners of nodes: foundation/alloc, whose envelopes are words
//   of a table, and the test of this header.  The stub is a node of the queue
//   itself, so Node has a default constructor, and the queue cannot copy or
//   move: each link of its nodes can name the stub.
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

#include <foundation/ByteSeal.h>
#include <foundation/Linear.h>
#include <foundation/Platform.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Text.h>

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

// The miss of a take (the take): the queue is empty, or a producer has not
// yet stored the link of the front node.
enum class MpscMiss : std::uint8_t {
    empty,
    link_missing,
};

// A node of a queue and its link: Link is a pointer to the MpscLink<Node>
// member of the class Node.
template <class Node, auto Link>
concept QueueNode = std::is_class_v<Node> && std::is_same_v<decltype(Link), MpscLink<Node> Node::*>;

template <class Node, auto Link>
    requires QueueNode<Node, Link>
class NodeLease;

namespace detail {

// The key of the doors of a lease that name a node by itself: the mint from
// a node and the address word of a lease (the nodes).  Its constructors are
// user-provided, so no bit_cast builds one, and the rule owners admits a use
// of it only in foundation/alloc and in the test of this header.
class NodeLeaseKey final {
public:
    constexpr NodeLeaseKey() noexcept {}
    constexpr NodeLeaseKey(NodeLeaseKey const& /*other*/) noexcept {}
    NodeLeaseKey& operator=(NodeLeaseKey const&) = delete("a key lives for one call of a door");
};

}  // namespace detail

template <class Node, auto Link>
    requires QueueNode<Node, Link>
[[nodiscard]] NodeLease<Node, Link> mint_node_lease(detail::NodeLeaseKey key, Node& node) noexcept;

// The one name of a node that is in no queue (the nodes).  It holds the
// address of the node and nothing else.  It is linear: a push takes it, and
// end() is the one drop door, so no lease of a taken node ends in silence.
// A byte_seal keeps bit_cast from building one out of bytes.
template <class Node, auto Link>
    requires QueueNode<Node, Link>
class [[nodiscard]][[= ::foundation::linear::linear{}]] NodeLease final {
public:
    NodeLease(NodeLease const&) = delete("a lease is the one name of its node: a copy would push the node two times");
    NodeLease& operator=(NodeLease const&) = delete("a lease is the one name of its node");
    constexpr NodeLease(NodeLease&&) noexcept = default;
    NodeLease& operator=(NodeLease&&) = delete("a lease names one node for its life");
    ~NodeLease() = default;

    // The node, while the lease holds it.
    [[nodiscard]] Node& operator*() & noexcept { return *node_; }
    [[nodiscard]] Node const& operator*() const& noexcept { return *node_; }
    [[nodiscard]] Node* operator->() & noexcept { return node_; }
    [[nodiscard]] Node const* operator->() const& noexcept { return node_; }

    // The address of the node as a word: an identity word of the node, such
    // as a key of a census or a test, not a route to the node.  No door turns
    // the word back into a node, and a cast of it to a pointer of a proof
    // type is a route that the rule proof-routes refuses.
    [[nodiscard]] std::uint64_t address(detail::NodeLeaseKey /*key*/) const noexcept {
        return __builtin_bit_cast(std::uint64_t, node_);
    }

    // Ends the lease, with the reason of the caller: the node stays where it
    // is, and the caller keeps it by a name of its own.  It is the one drop
    // door of a lease.
    [[= ::foundation::linear::drop_door{}]] void end(TextView reason) && noexcept { static_cast<void>(reason); }

private:
    template <class QueueNodeType, auto QueueLink, class Consumer, class Pause>
        requires std::is_class_v<Consumer> && (!std::is_copy_constructible_v<Consumer>)
    friend class IntrusiveMpscQueue;
    template <class MintNode, auto MintLink>
        requires QueueNode<MintNode, MintLink>
    friend NodeLease<MintNode, MintLink> mint_node_lease(detail::NodeLeaseKey key, MintNode& node) noexcept;

    constexpr explicit NodeLease(Node& node) noexcept : node_{__builtin_addressof(node)} {}

    Node* node_ = nullptr;
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};
};

// The lease of a node that is in no queue, with the key of the doors that
// name a node by itself (the nodes).  Complexity: O(1).
template <class Node, auto Link>
    requires QueueNode<Node, Link>
[[nodiscard]] NodeLease<Node, Link> mint_node_lease(detail::NodeLeaseKey /*key*/, Node& node) noexcept {
    return NodeLease<Node, Link>{node};
}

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

    // The lease of a node of this queue.
    using lease_type = NodeLease<Node, Link>;

    // Takes the lease and links its node at the back of the queue (the
    // push).  Any thread can call it.  Complexity: O(1), one exchange and one
    // release store, wait-free.
    void push(lease_type lease) noexcept {
        Node& node = *lease.node_;
        ::foundation::linear::drop(static_cast<lease_type&&>(lease));
        link_back_(node);
    }

    // Takes the front node as a lease (the take), and the consumer holds the
    // node from then on.  An empty queue and a missing link give their miss.
    // Only the holder of the token of the consumer calls it.  Complexity:
    // O(1), and one exchange when the last node leaves through the stub.
    [[nodiscard]] Result<lease_type, MpscMiss> take(Consumer& /*consumer*/) noexcept {
        Node* front = front_;
        Node* next = link_of_(*front);
        if (front == &stub_) {
            if (next == nullptr) return err(is_back_(stub_) ? MpscMiss::empty : MpscMiss::link_missing);
            front_ = next;
            front = next;
            next = link_of_(*front);
        }
        if (next == nullptr) {
            // The front is the last linked node.  It is the back, or a
            // producer exchanged the back past it and has not stored its
            // link.
            if (!is_back_(*front)) return err(MpscMiss::link_missing);
            link_back_(stub_);
            next = link_of_(*front);
            if (next == nullptr) return err(MpscMiss::link_missing);
        }
        front_ = next;
        return lease_type{*front};
    }

    // True when a take can give a node: the front is a node of a producer,
    // or the stub has a link.  False means that a take now gives empty or
    // link_missing, so the consumer can skip the take.  Only the holder of
    // the token of the consumer calls it.  Complexity: O(1), one load of the
    // front and at most one acquire load of the link of the stub.
    [[nodiscard]] bool has_linked_node(Consumer& /*consumer*/) noexcept {
        return front_ != &stub_ || link_of_(stub_) != nullptr;
    }

    // Resets a queue whose link is missing for good, in a child after a fork
    // (the abandon after a fork).  The take gave link_missing: the front has
    // no link and is not the back.  The door gives body a lease of the front
    // and of the back, each when it is a node of a producer and not the
    // other, and leaves the queue empty.  A producer fills its node before
    // its exchange, so each given node is whole.  The nodes after the
    // missing link and before the back have no name that the child reaches,
    // so they leave the queue with no lease, and their owner loses them.
    // Only the thread of the repair of a child calls it, while no producer
    // pushes.  Complexity: O(1).
    template <class Body>
        requires ::foundation::linear::LentNothrowCall<Body&, lease_type>
    void abandon_after_fork(Consumer& /*consumer*/, Body&& body) noexcept {
        Node* const front = front_;
        Node* const back = back_.load_acquire();
        CRUCIBLE_FATAL_INVARIANT(link_of_(*front) == nullptr && front != back);
        (stub_.*Link).next_.store_release(nullptr);
        back_.store_release(&stub_);
        front_ = &stub_;
        if (front != &stub_) ::foundation::linear::call_lent(body, lease_type{*front});
        if (back != &stub_) ::foundation::linear::call_lent(body, lease_type{*back});
    }

private:
    // Links the node at the back: the push of a lease, and the push of the
    // stub by a take.
    void link_back_(Node& node) noexcept {
        (node.*Link).next_.store_release(nullptr);
        Node* const before = back_.exchange_acq_rel(&node);
        Pause::between_exchange_and_link();
        (before->*Link).next_.store_release(&node);
    }

    [[nodiscard]] static Node* link_of_(Node& node) noexcept { return (node.*Link).next_.load_acquire(); }
    [[nodiscard]] bool is_back_(Node const& node) const noexcept { return back_.load_acquire() == &node; }

    // The producers exchange the back.
    alignas(64) Atomic<Node*> back_{&stub_};
    // The consumer reads and writes the front and pushes the stub.
    alignas(64) Node* front_{&stub_};
    Node stub_{};
};

}  // namespace foundation::core
