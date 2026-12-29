// The less function of sort_by_network is an rvalue that holds a View by value, and its
// call is not const.  The network calls it for each comparator, so a call can store a
// View of its own local in the function, and the next call reads it.  The store twin of
// the sort (StoringStrictOrder of foundation/core/Sort.h) refuses it with its reason.

#include <foundation/core/Region.h>
#include <foundation/core/Sort.h>

#include <utility>

namespace {

struct RunBrand final {};

[[maybe_unused]] void sort_with_a_view(::foundation::core::ViewMut<int, RunBrand, 4> run) noexcept {
    ::foundation::core::sort_by_network(std::move(run), [kept = ::foundation::core::View<int const>{}](
                                                            int const& left, int const& right) mutable noexcept {
        kept = ::foundation::core::View<int const>{};
        return kept.size() == 0 && left < right;
    });
}

}  // namespace

int main() { return 0; }
