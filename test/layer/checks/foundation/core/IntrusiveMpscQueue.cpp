// The compile-time checks of foundation/core/IntrusiveMpscQueue.h.

#include <foundation/core/IntrusiveMpscQueue.h>

#include <foundation/Linear.h>

#include <cstddef>
#include <type_traits>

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

// A take takes the token of the consumer and calls a body that takes a node
// and throws nothing.
template <class Body>
concept Takes = requires(Queue& queue, Consumer& consumer, Body body) { queue.take(consumer, body); };
static_assert(Takes<void (*)(Node&) noexcept>);
static_assert(!Takes<void (*)(int) noexcept>);
template <class Body>
concept TakesWithNoToken = requires(Queue& queue, Body body) { queue.take(body); };
static_assert(!TakesWithNoToken<void (*)(Node&) noexcept>);

}  // namespace detail::intrusive_mpsc_queue_checks

}  // namespace foundation::core
