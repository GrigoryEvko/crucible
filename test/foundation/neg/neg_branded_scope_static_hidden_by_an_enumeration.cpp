// A static local of the body of a branded scope keeps a BrandedIndex of one call in a
// class whose name does not show the brand: the class finds the type of its member from
// the scope of an enumeration.  The second call reads the index of eight elements in a
// scope of two, where at() does no check.  The rule brand-escape reads the members of
// each static object, so it refuses this one.

#include <foundation/core/Array.h>
#include <foundation/core/Branded.h>

#include <meta>

namespace {

namespace core = ::foundation::core;

template <class Value>
struct Table final {
    enum class Mark : unsigned char {
        first
    };
};
template <class Mark>
struct ByMark final {
    core::Option<typename[:std::meta::template_arguments_of(std::meta::parent_of(^^Mark))[0]:]> held;
};

struct KeepsLastIndex final {
    template <class Brand>
    int operator()(core::BrandedView<int const, Brand> view) const noexcept {
        using Index = core::BrandedIndex<Brand>;
        static ByMark<typename Table<Index>::Mark> const kept{view.index(view.size() - 1)};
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
