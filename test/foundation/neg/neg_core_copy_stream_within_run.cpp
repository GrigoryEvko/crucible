// A body copies one window of its run into another window of the run with stores
// past the caches.  The two windows can overlap, and a store past the caches can
// go behind a load of the same copy.  So the store fact does not compile.

#include <foundation/core/Array.h>
#include <foundation/core/Keyed.h>

int main() {
    using ::foundation::core::CopySource;
    using ::foundation::core::CopyTarget;
    using ::foundation::core::ElementCount;
    auto holder = ::foundation::core::mint_keyed(::foundation::core::fixed_array_owner<int, 4>);
    holder.with_mut([](auto out) noexcept {
        copy_within(out, CopySource{ElementCount{2}}, ElementCount{2}, CopyTarget{ElementCount{0}},
                    ::foundation::core::past_caches);
    });
    return 0;
}
