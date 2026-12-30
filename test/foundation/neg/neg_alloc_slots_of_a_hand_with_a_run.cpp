// Negative compile test.  This file must fail to compile.
//
// The hand keeps its contents in a HeapArray, whose count comes at run time.  So the compiler
// cannot count what the holder has in hand, and count_slots_of stops the build and names the
// class of the run.

#include <foundation/alloc/Demand.h>
#include <foundation/core/Array.h>
#include <foundation/core/Ref.h>

namespace {
using Content = ::foundation::core::Box<int>;
struct Hand final {
    ::foundation::core::HeapArray<Content> kept;
};
}  // namespace

int main() {
    constexpr ::foundation::core::ElementCount slots = ::foundation::alloc::count_slots_of<Content, Hand>();
    return slots.raw() == 0 ? 0 : 1;
}
