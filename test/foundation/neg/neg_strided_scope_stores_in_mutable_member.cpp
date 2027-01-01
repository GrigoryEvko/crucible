// Negative-compile test. This file must fail to compile.
//
// The body of a strided scope over const elements stores a View of its own local in an element.
// The member is mutable, so the const of the element does not stop the store.  The scope ends,
// and a later read of the element reads the ended local.  BrandedStridedView states refers{}, so
// the rule view-escape names the elements behind the view.
//
// Expected diagnostic: the function stores a borrow of its local into the target of the view.

#include <foundation/core/Array.h>
#include <foundation/core/Region.h>
#include <foundation/core/Strided.h>

#include <cstddef>

namespace {

namespace core = ::foundation::core;

struct KeepsLastRun final {
    mutable core::View<int const> last{};
};

}  // namespace

int main() {
    core::FixedArray<KeepsLastRun, 2> const elements{};
    core::FixedArray<std::size_t, 1> const sizes{2};
    core::FixedArray<std::size_t, 1> const strides{1};
    auto const run = core::mint_strided_view(elements.view(), sizes.view(), strides.view(), 0).expect("fits");
    return core::mint_strided_scope(run, [](auto view) noexcept {
        for (auto const index : view.indices()) {
            core::FixedArray<int, 2> const numbers{7, 7};
            view.at(index).last = numbers.view();
        }
        return 0;
    });
}
