// The cold bodies of the list of the replaced shares of a table (foundation/core/KeptWord.h).

#include <foundation/core/KeptWord.h>

#include <foundation/core/AllocTag.h>
#include <foundation/core/ArenaShare.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Ref.h>

#include <cstddef>
#include <utility>

namespace foundation::core {

// The list only grows until its end, so a node never comes back at the address of an old one while
// a thread compares the first word.
void ReplacedShares::keep_(Alloc alloc, detail::KeptBase& share, detail::ReleaseOfBase* release) noexcept {
    using Key = box_word_key<ReplacedShares>;
    Node* node = nullptr;
    Box<Node> box = mint_box<Node>(alloc, share, release, node);
    node->self_ = std::move(box).release_to_word(Key{}).seal(Key{});
    NodeAddress first = first_.load_acquire();
    bool is_first = false;
    while (!is_first) {
        node->next_ = first.node;
        is_first = first_.cas_weak_acq_rel(first, NodeAddress{node})
                       .match([](Unit) noexcept { return true; },
                              [&first](CasRefusal<NodeAddress> refusal) noexcept {
                                  first = refusal.observed;
                                  return false;
                              });
    }
}

ReplacedShares::~ReplacedShares() {
    using Key = box_word_key<ReplacedShares>;
    Node* node = first_.load_acquire().node;
    while (node != nullptr) {
        node->release_(*node->share_);
        BoxCell<Node, ReplacedShares> cell = node->self_;
        node = node->next_;
        Box<Node> const last = claim_box(std::move(cell).open(Key{}), Key{});
    }
}

std::size_t ReplacedShares::count() const noexcept {
    std::size_t shares = 0;
    for (Node const* node = first_.load_acquire().node; node != nullptr; node = node->next_)
        ++shares;
    return shares;
}

}  // namespace foundation::core
