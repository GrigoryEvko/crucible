// A static local of the body of a branded scope keeps a BrandedIndex of one call in a
// class whose name does not show the brand: the class takes the type of its member from
// the result of a closure.  The second call reads the index of eight elements in a scope
// of two, where at() does no check.  The rule brand-escape reads the members of each
// static object, so it refuses this one.

#include <foundation/core/Array.h>
#include <foundation/core/Branded.h>

namespace {

namespace core = ::foundation::core;

template <class Call>
struct ByClosure final {
    decltype(Call{}()) held;
};

struct KeepsLastIndex final {
    template <class Brand>
    int operator()(core::BrandedView<int const, Brand> view) const noexcept {
        using Index = core::BrandedIndex<Brand>;
        [[maybe_unused]] auto const make = [] noexcept { return core::Option<Index>{core::none}; };
        static ByClosure<decltype(make)> const kept{view.index(view.size() - 1)};
        core::Option<Index> read = kept.held;
        Index const last = static_cast<decltype(read)&&>(read).expect("kept by the first scope");
        return view.at(last);
    }
};

int scope_of(core::View<int const> view) { return core::mint_branded_scope(view, KeepsLastIndex{}); }

}  // namespace

int main() {
    core::FixedArray<int, 8> wide{};
    core::FixedArray<int, 2> narrow{};
    int const first = scope_of(core::View<int const>{wide.view()});
    return first + scope_of(core::View<int const>{narrow.view()});
}
