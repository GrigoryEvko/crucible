// The body of a branded scope gives a closure that captures a BrandedIndex.
// The type of a closure has no template argument, but the gate of the mint
// (LeavesScope of foundation/core/ScopeMint.h) reads the captures of a
// closure, so the index cannot leave the scope of its view.

#include <foundation/core/Array.h>
#include <foundation/core/Branded.h>

namespace {

namespace core = ::foundation::core;

struct ReturnsClosure final {
    template <class Brand>
    auto operator()(core::BrandedView<int const, Brand> view) const noexcept {
        core::BrandedIndex<Brand> const index = view.index(0).expect("the scope holds two elements");
        return [index]() noexcept { return index.raw(); };
    }
};

}  // namespace

int main() {
    core::FixedArray<int, 2> narrow{};
    auto const leaked = core::mint_branded_scope(core::View<int const>{narrow.view()}, ReturnsClosure{});
    return static_cast<int>(leaked());
}
