// The compile-time checks of foundation/os/NumaNode.h.

#include <foundation/os/NumaNode.h>

#include <cstdint>
#include <type_traits>

namespace foundation::os {

// A node has the width of its word, and an Option of a node has the same
// width: the niche is the word kMaxNumaNodes, which no node holds.
static_assert(sizeof(NumaNodeId) == sizeof(std::uint32_t));
static_assert(sizeof(core::Option<NumaNodeId>) == sizeof(NumaNodeId));
static_assert(std::is_trivially_copy_constructible_v<NumaNodeId>);

// A node is no number: no constructor takes one, and an Index makes a node
// only by an explicit construction.
static_assert(!std::is_constructible_v<NumaNodeId, std::uint32_t>);
static_assert(!std::is_constructible_v<NumaNodeId, int>);
static_assert(!std::is_convertible_v<NumaNodeId::index_type, NumaNodeId>);
static_assert(std::is_nothrow_constructible_v<NumaNodeId, NumaNodeId::index_type>);
static_assert(!std::is_default_constructible_v<NumaNodeId>);

// The decode of a number from outside gives each node below the count, and
// none at the count or past it.
static_assert(NumaNodeId::check(0).is_some_and([](NumaNodeId node) { return node.raw() == 0; }));
static_assert(NumaNodeId::check(253).is_some_and([](NumaNodeId node) { return node.raw() == 253; }));
static_assert(NumaNodeId::check(254).is_none());
static_assert(NumaNodeId::check(1024).is_none());
static_assert(NumaNodeId::constant<7>() == NumaNodeId::check(7).expect("node 7"));
static_assert(NumaNodeId::constant<2>() < NumaNodeId::constant<3>());
static_assert(NumaNodeId::constant<253>().index().raw() == 253);

// A set holds one bit for each node, in four words, and its key is the node.
consteval NumaNodeSet set_of_two_nodes() {
    NumaNodeSet nodes{};
    nodes.set(NumaNodeId::constant<2>());
    nodes.set(NumaNodeId::constant<200>());
    return nodes;
}
static_assert(core::IndexedKey<NumaNodeId, kMaxNumaNodes>);
static_assert(std::is_same_v<NumaNodeSet::index_type, NumaNodeId>);
static_assert(NumaNodeSet{}.is_empty());
static_assert(set_of_two_nodes().size() == 2);
static_assert(set_of_two_nodes().test(NumaNodeId::constant<200>()));
static_assert(!set_of_two_nodes().test(NumaNodeId::constant<3>()));

}  // namespace foundation::os
