// A keyed holder with static storage duration.  A body of a door of the holder
// reaches such an object with no capture, so the gate of the key reads nothing
// of it, and code in the body could open a second frame of the holder.  The
// holder carries the mark of a keyed owner, and the kind loan-key-static of
// the rule process-wide-state refuses the object.

#include <foundation/core/Array.h>
#include <foundation/core/Keyed.h>

namespace planted {

struct HolderBrand final {};

::foundation::core::Keyed<::foundation::core::FixedArray<int, 4>, HolderBrand> g_holder{};

}  // namespace planted

int main() {
    planted::g_holder.with_mut([](auto run) noexcept {
        planted::g_holder.with_mut([](auto again) noexcept {
            for (int& element : again) {
                element = 2;
            }
        });
        for (int& element : run) {
            element = 1;
        }
    });
    return planted::g_holder.read(::foundation::core::index<0>());
}
