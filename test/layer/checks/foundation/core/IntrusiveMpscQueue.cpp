// The compile-time checks of foundation/core/IntrusiveMpscQueue.h.

#include <foundation/core/IntrusiveMpscQueue.h>

#include <foundation/Linear.h>

#include <cstddef>
#include <type_traits>
#include <utility>

namespace foundation::core {

namespace detail::intrusive_mpsc_queue_checks {

struct Node {
    MpscLink<Node> link{};
    int value = 0;
};

// The token of the one consumer: it carries authority, does not copy, and no
// public constructor builds it.
class[[= ::foundation::linear::authority{}]] Consumer final {
public:
    Consumer(Consumer const&) = delete("a queue has one consumer");
    Consumer& operator=(Consumer const&) = delete("a queue has one consumer");
    ~Consumer() = default;

private:
    Consumer() noexcept = default;
};

using Queue = IntrusiveMpscQueue<Node, &Node::link, Consumer>;

// A link names the next node of one queue, so it does not copy, and a new
// link names no node.
static_assert(!std::is_copy_constructible_v<MpscLink<Node>> && !std::is_copy_assignable_v<MpscLink<Node>>);
static_assert(std::is_nothrow_default_constructible_v<MpscLink<Node>>);

// The links of the nodes of a queue can name its stub, so a queue lives at
// its place.
static_assert(!std::is_copy_constructible_v<Queue> && !std::is_copy_assignable_v<Queue>);
static_assert(!std::is_move_constructible_v<Queue> && !std::is_move_assignable_v<Queue>);

// The back and the front lie on cache lines of their own.
static_assert(alignof(Queue) == 64 && sizeof(Queue) >= 128);

// A take takes the token of the consumer and gives the lease of the front
// node, or the miss.
template <class Token>
concept Takes = requires(Queue& queue, Token& token) { queue.take(token); };
static_assert(Takes<Consumer> && !Takes<int>);
template <class Q>
concept TakesWithNoToken = requires(Q& queue) { queue.take(); };
static_assert(!TakesWithNoToken<Queue>);
using Lease = NodeLease<Node, &Node::link>;
static_assert(
    std::is_same_v<decltype(std::declval<Queue&>().take(std::declval<Consumer&>())), Result<Lease, MpscMiss>>);
static_assert(std::is_same_v<Queue::lease_type, Lease>);

// A push takes a lease and no node by its name.
template <class Given>
concept Pushes = requires(Queue& queue, Given given) { queue.push(static_cast<Given&&>(given)); };
static_assert(Pushes<Lease> && !Pushes<Node&> && !Pushes<Node*>);

// A lease is one pointer, linear, and it does not copy.  Only the mint with
// the key makes one, and the link of the lease is the link member of its
// node.
static_assert(sizeof(Lease) == sizeof(void*));
static_assert(::foundation::linear::is_linear_type(^^Lease));
static_assert(!std::is_copy_constructible_v<Lease> && !std::is_copy_assignable_v<Lease>);
static_assert(std::is_nothrow_move_constructible_v<Lease> && !std::is_move_assignable_v<Lease>);
static_assert(!std::is_trivially_copyable_v<Lease> && !std::is_default_constructible_v<Lease>);
static_assert(!std::is_constructible_v<Lease, Node&>);
static_assert(QueueNode<Node, &Node::link> && !QueueNode<Node, &Node::value> && !QueueNode<int, &Node::link>);

}  // namespace detail::intrusive_mpsc_queue_checks

}  // namespace foundation::core
