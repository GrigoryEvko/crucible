// A body takes the bytes of a const ViewMut.  A const ViewMut writes nothing,
// so it gives no writer of its bytes.

#include <foundation/core/Keyed.h>

int main() {
    // A local holder of four bytes, with the fresh brand of this call.
    auto storage = ::foundation::core::mint_keyed(::foundation::core::fixed_array_owner<unsigned char, 4>);
    storage.with_mut([](auto run) noexcept {
        auto const& shared = run;
        auto bytes = ::foundation::core::byte_view(shared);
        static_cast<void>(bytes);
    });
    return 0;
}
