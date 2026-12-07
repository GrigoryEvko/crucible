// The body of a branded scope gives an object of a local class with a field
// that holds a BrandedIndex.  The type of a local class has no template
// argument, but the gate of the mint (LeavesScope of
// foundation/core/ScopeMint.h) reads the fields of a local class, so the index
// cannot leave the scope of its view.  The gate of the door refuses the body
// first, so the return type of the mint (scope_result_t) gives no second error.

#include <foundation/core/Array.h>
#include <foundation/core/Branded.h>

namespace {

namespace core = ::foundation::core;

struct ReturnsLocalClass final {
    template <class Brand>
    auto operator()(core::BrandedView<int const, Brand> view) const noexcept {
        struct Kept {
            core::BrandedIndex<Brand> index;
        };
        return Kept{view.index(0).expect("the scope holds two elements")};
    }
};

}  // namespace

int main() {
    core::FixedArray<int, 2> narrow{};
    auto const leaked = core::mint_branded_scope(core::View<int const>{narrow.view()}, ReturnsLocalClass{});
    return static_cast<int>(leaked.index.raw());
}
