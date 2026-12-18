// A take of an intrusive queue takes the token of its one consumer, so a
// take with no token does not compile.

#include <foundation/Linear.h>
#include <foundation/core/IntrusiveMpscQueue.h>

namespace {

struct Node {
    ::foundation::core::MpscLink<Node> link{};
};

class[[= ::foundation::linear::authority{}]] Consumer final {
public:
    Consumer(Consumer const&) = delete("a queue has one consumer");
    Consumer& operator=(Consumer const&) = delete("a queue has one consumer");
    ~Consumer() = default;

private:
    Consumer() noexcept = default;
};

}  // namespace

int main() {
    ::foundation::core::IntrusiveMpscQueue<Node, &Node::link, Consumer> queue{};
    static_cast<void>(queue.take([](Node&) noexcept {}));
    return 0;
}
