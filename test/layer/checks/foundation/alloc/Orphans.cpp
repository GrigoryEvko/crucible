// The compile-time checks of foundation/alloc/Orphans.h.

#include <foundation/alloc/Orphans.h>

#include <foundation/alloc/Records.h>
#include <foundation/core/Atomic.h>
#include <foundation/reflect/NamedBytes.h>
#include <foundation/reflect/ZeroImage.h>

#include <type_traits>

namespace foundation::alloc {

namespace orphans_check {
struct SampleTag final {};
struct Sample final {
    ::foundation::core::Atomic<RecordLink<Sample, SampleTag>> orphan_link{};
};
using SampleStacks = NodeStacks<Sample, SampleTag, &Sample::orphan_link>;
}  // namespace orphans_check

// The stacks are the heads of the nodes and no other byte, and a new head
// holds the link none and the tag zero.  So the stacks start in zero pages,
// with no write (the stacks).
static_assert(::foundation::reflect::NamedBytes<orphans_check::SampleStacks>);
static_assert(::foundation::reflect::ZeroImage<orphans_check::SampleStacks>);

// Other threads reach the heads at their address.
static_assert(!std::is_copy_constructible_v<orphans_check::SampleStacks>);
static_assert(!std::is_copy_assignable_v<orphans_check::SampleStacks>);

}  // namespace foundation::alloc
