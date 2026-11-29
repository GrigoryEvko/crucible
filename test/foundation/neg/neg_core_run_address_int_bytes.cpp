// The offset of mint_run_address counts bytes, so a run of int would make
// the offset of an element and the offset of a byte the same number.
// mint_run_address refuses a run of elements that are not bytes.

#include <foundation/core/DataAddress.h>
#include <foundation/core/Keyed.h>

int main() {
    auto storage = ::foundation::core::mint_keyed(::foundation::core::fixed_array_owner<int, 8>);
    return storage.with_mut([](auto numbers) noexcept -> int {
        static_cast<void>(::foundation::core::mint_run_address(numbers, 1));
        return 0;
    });
}
