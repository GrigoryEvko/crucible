// Negative-compile test. This file must fail to compile.
//
// The dependent holds Refs of the object that holds the pair.  A body of
// update_dependent with no capture gets the dependent, and it could end the pair
// through one of its elements, with the dependent that the body reads.
//
// Expected diagnostic: the dependent leads to the pair.

#include <foundation/core/Array.h>
#include <foundation/core/Paired.h>
#include <foundation/core/Ref.h>

namespace {

using ::foundation::core::Option;

struct Node;
struct NodeBrand {};
using Link = ::foundation::core::Ref<Node, NodeBrand>;
using Links = ::foundation::core::HeapArray<Option<Link>>;

struct Node {
    ::foundation::core::Paired<::foundation::core::HeapArray<int>, Links> pair{};
};

[[maybe_unused]] void end_through_the_dependent(Node& node) noexcept {
    node.pair.update_dependent([](Links& links) noexcept {
        for (Option<Link> const& link : links.view()) {
            link.match([](Link const& held) noexcept { held->pair.end(); }, [] noexcept {});
        }
    });
}

}  // namespace

int main() { return 0; }
