// A body copies one half of its run into the other half with stores past the
// caches.  The two halves have the brand of one frame, so no type proves that
// they share no byte.  A store past the caches can go behind a load of the same
// copy, so the store fact does not compile.

#include <foundation/core/Array.h>
#include <foundation/core/Keyed.h>

#include <utility>

int main() {
    auto holder = ::foundation::core::mint_keyed(::foundation::core::fixed_array_owner<int, 4>);
    holder.with_mut([](auto out) noexcept {
        auto [low, high] = split_at(std::move(out), 2).expect("the half of the run is inside it");
        ::foundation::core::copy(std::move(low), high, ::foundation::core::past_caches);
    });
    return 0;
}
