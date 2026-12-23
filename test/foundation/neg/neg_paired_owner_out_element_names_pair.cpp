// Negative-compile test. This file must fail to compile.
//
// The elements of the owner are Refs of the object that holds the pair.  A body of
// with_owner_out with no capture gets the owner, and it could end the pair through
// one of its elements.
//
// Expected diagnostic: the owner leads to the pair.

#include <foundation/core/Array.h>
#include <foundation/core/Paired.h>
#include <foundation/core/Ref.h>

#include <cstddef>
#include <utility>

namespace {

using ::foundation::core::Option;

struct Node;
struct NodeBrand {};
using Link = ::foundation::core::Ref<Node, NodeBrand>;
using Links = ::foundation::core::HeapArray<Option<Link>>;

struct Node {
    ::foundation::core::Paired<Links, Option<std::size_t>> pair{};
};

[[maybe_unused]] int end_through_an_element(Node& node) noexcept {
    return node.pair.with_owner_out([](Links links) noexcept {
        for (Option<Link> const& link : links.view()) {
            link.match([](Link const& held) noexcept { held->pair.end(); }, [] noexcept {});
        }
        return ::foundation::core::Record{0, std::move(links)};
    });
}

}  // namespace

int main() { return 0; }
