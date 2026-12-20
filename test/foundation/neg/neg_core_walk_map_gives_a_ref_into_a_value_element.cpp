// The map stage of a walk refuses a function that gives a reference into an
// element that an earlier map gives as a value.
//
// Violation: the first map gives each element as a value.  The second map
// returns a reference to that value, which ends with the read of the
// element, so the reference would name an object that ended.  A zip reads
// the stage at each position through at_ of the map stage.
//
// Expected diagnostic: call_lent of foundation/Linear.h takes its deleted
// twin, because ReturnsIntoRvalueArgument holds: the body returns a reference
// into the storage of an argument that the caller passes as an rvalue.

#include <foundation/core/Array.h>
#include <foundation/core/Walk.h>

int main() {
    ::foundation::core::FixedArray<int, 3> const values{1, 2, 3};
    int total = 0;
    for (auto const& pair :
         values.view().walk().zip(values.view()
                                      .walk()
                                      .map([](int const& value) noexcept { return value * 2; })
                                      .map([](int const& doubled) noexcept -> int const& { return doubled; }))) {
        total += static_cast<int>(sizeof(pair));
    }
    return total;
}
