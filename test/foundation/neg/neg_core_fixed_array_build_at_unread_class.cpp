// An argument of the value door build_at of a FixedArray is a reference to a
// class that this unit only declares.  The door asks if a direct member of the
// class names the array or an element of it.  It cannot read a member of this
// class, and a unit that completes the class could get a different verdict for
// the same call.  So the walk of the door gives no verdict: it stops the build
// and names the class.

#include <foundation/core/Array.h>
#include <foundation/core/Index.h>

namespace later_holder {

struct Later;
[[nodiscard]] Later& give() noexcept;

}  // namespace later_holder

namespace {

struct Slot {
    int value = 0;
    int twice = 0;
};

}  // namespace

int main() {
    ::foundation::core::FixedArray<Slot, 2> slots{};
    slots.build_at(
        ::foundation::core::index<0>(), [](later_holder::Later& /*given*/) noexcept { return Slot{}; },
        later_holder::give());
    return slots.at(::foundation::core::index<0>()).value;
}
