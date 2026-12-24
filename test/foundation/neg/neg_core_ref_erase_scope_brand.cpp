// Negative-compile test. This file must fail to compile.
//
// A Ref of an element of a branded scope names the brand of the scope in the
// argument of its brand (BrandedElement of foundation/core/Branded.h), and the
// rule brand-escape refuses each value that names that brand and outlives the
// scope.  A Ref on the erased brand names no brand that the rule could read, so
// the erase door refuses a brand that names a scope brand: the Ref would leave
// the scope unseen.

#include <foundation/core/Array.h>
#include <foundation/core/Branded.h>
#include <foundation/core/Keyed.h>
#include <foundation/core/Ref.h>

int main() {
    auto storage = ::foundation::core::mint_keyed(::foundation::core::fixed_array_owner<int, 2>,
                                                  ::foundation::core::FixedArray<int, 2>{1, 2});
    return storage.with_mut([](auto numbers) noexcept -> int {
        return ::foundation::core::mint_branded_scope(numbers.view(), [](auto scope) noexcept {
            int sum = 0;
            for (auto [index, element] : scope.enumerate()) {
                auto const escaped = ::foundation::core::erase_brand(element);
                sum += *escaped + static_cast<int>(index.raw());
            }
            return sum;
        });
    });
}
