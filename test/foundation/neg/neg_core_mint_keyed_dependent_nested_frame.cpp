// The mint call of a function template depends on its parameter, so each
// instance has a class of a holder of its own.  A body of the holder of the
// inner instance can then open the holder of the outer instance.  So the
// outer instance must hold no frame at that time.  Here the body of the outer
// frame captures its own holder to give it to the inner instance, and the gate
// of the key refuses that body.

#include <foundation/core/Array.h>
#include <foundation/core/Keyed.h>

namespace core = ::foundation::core;

namespace {

struct NoHolder final {};

template <int Depth>
int write_through_two_instances(auto& outer) {
    auto holder = core::mint_keyed(core::fixed_array_owner<int, 4 + 0 * sizeof(outer)>);
    if constexpr (Depth == 0) {
        return holder.with_mut([&holder](auto run) noexcept {
            for (int& element : run) {
                element = 10;
            }
            return write_through_two_instances<1>(holder);
        });
    } else {
        return holder.with_mut([&outer](auto run) noexcept {
            outer.with_mut([](auto inner) noexcept {
                for (int& element : inner) {
                    element = 2;
                }
            });
            int sum = 0;
            for (int& element : run) {
                element = 1;
                sum += element;
            }
            return sum;
        });
    }
}

}  // namespace

int main() {
    NoHolder none{};
    return write_through_two_instances<0>(none);
}
