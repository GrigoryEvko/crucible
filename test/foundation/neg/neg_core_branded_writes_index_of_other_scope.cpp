// An index of one scope writes no run of a different scope: the run of the
// inner scope can have fewer elements than the index proves.  The bodies give
// their return types, so only the write of the inner scope fails.

#include <foundation/core/Branded.h>
#include <foundation/core/Keyed.h>

#include <utility>

int main() {
    ::foundation::core::FixedArray<int, 4> const longer{1, 2, 3, 4};
    auto storage = ::foundation::core::mint_keyed(::foundation::core::fixed_array_owner<int, 1>,
                                                  ::foundation::core::FixedArray<int, 1>{1});
    return storage.with_mut([&longer](auto run) noexcept -> int {
        return ::foundation::core::mint_branded_scope(longer.view(), [&run](auto outer) noexcept -> int {
            auto const last = outer.index(3).expect("3 is below the count");
            return ::foundation::core::mint_branded_scope(std::move(run), [last](auto& writer) noexcept -> int {
                writer.set(last, 7);
                return 0;
            });
        });
    });
}
