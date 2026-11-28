// A body of build_fixed_array captures a reference to a class that this unit
// only declares.  The gate of the door asks if the body could write an object
// that holds the array, and it reads each part of each target for that.  It
// cannot read a part of this class, and a unit that completes the class could
// get a different verdict for the same body.  So the walk of the gate gives no
// verdict: it stops the build and names the class.

#include <foundation/core/Array.h>
#include <foundation/core/Index.h>

namespace later_holder {

struct Later;
[[nodiscard]] Later& give() noexcept;

}  // namespace later_holder

int main() {
    later_holder::Later& later = later_holder::give();
    ::foundation::core::FixedArray<int, 4> const built =
        ::foundation::core::build_fixed_array<int, 4>([&later](auto run) noexcept {
            static_cast<void>(later);
            for (int& element : run) {
                element = 1;
            }
        });
    return built.at(::foundation::core::index<0>());
}
