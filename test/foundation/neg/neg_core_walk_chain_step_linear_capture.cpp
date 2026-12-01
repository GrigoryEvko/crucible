// The step of a walk of a chain captures a linear end by move.  The walk
// calls the step for each link and ends it with the walk, and a call is no
// consume, so the end would end with the walk.  The linear twin of the door
// refuses a step that holds a linear value.
#include <foundation/Linear.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Ref.h>
#include <foundation/core/Walk.h>

#include <utility>

namespace {

struct NodeBrand final {};

struct Node;

using Link = ::foundation::core::Ref<Node const, NodeBrand>;

struct Node {
    using brand_type = NodeBrand;

    int value = 0;
    ::foundation::core::Option<Link> next{::foundation::core::none};
};

struct[[= ::foundation::linear::linear{}]][[= ::foundation::lifetime::no_start_over_bytes{}]] End {
    int handle = 0;
    constexpr explicit End(int value) noexcept : handle{value} {}
    constexpr End(End&&) noexcept = default;
    constexpr End& operator=(End&& other) noexcept {
        handle = other.handle;
        return *this;
    }
    End(End const&) = delete("a linear end of the fixture does not copy");
    End& operator=(End const&) = delete("a linear end of the fixture does not copy");
};

}  // namespace

int main() {
    Node const last{.value = 2, .next = ::foundation::core::none};
    Node const first{.value = 1, .next = ::foundation::core::Option<Link>::some(::foundation::core::to(last))};
    End end{7};
    return static_cast<int>(
        ::foundation::core::walk_chain(::foundation::core::Option<Link>::some(::foundation::core::to(first)),
                                       [held = std::move(end)](Link const& link) noexcept {
                                           static_cast<void>(held.handle);
                                           return link->next;
                                       })
            .count());
}
