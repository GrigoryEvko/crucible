// A body copies a View into its run with stores past the caches.  A View has no
// brand, so it can name the run of the frame, and no type proves that the two
// runs share no byte.  So the store fact does not compile.

#include <foundation/core/Array.h>
#include <foundation/core/Keyed.h>

#include <utility>

int main() {
    ::foundation::core::FixedArray<int, 4> source{1, 2, 3, 4};
    auto target = ::foundation::core::mint_keyed(::foundation::core::fixed_array_owner<int, 4>);
    target.with_mut([&source](auto out) noexcept {
        ::foundation::core::copy(std::move(out), source.view(), ::foundation::core::past_caches);
    });
    return 0;
}
