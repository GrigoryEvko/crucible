// The less function of sort_stably is an rvalue that holds a View by value, and its
// call is not const.  The sort calls it for each compare, so a call can store a View of
// its own local in the function, and the next call reads it.  The store twin of the
// sort (StoringStrictOrder of foundation/core/Sort.h) refuses it with its reason.

#include <foundation/core/Region.h>
#include <foundation/core/Sort.h>

#include <utility>

namespace {

struct RunBrand final {};
struct RoomBrand final {};

[[maybe_unused]] bool sort_with_a_view(::foundation::core::ViewMut<int, RunBrand> run,
                                       ::foundation::core::ViewMut<int, RoomBrand> room) noexcept {
    return ::foundation::core::sort_stably(
               std::move(run), std::move(room),
               [kept = ::foundation::core::View<int const>{}](int const& left, int const& right) mutable noexcept {
                   kept = ::foundation::core::View<int const>{};
                   return kept.size() == 0 && left < right;
               })
        .is_ok();
}

}  // namespace

int main() { return 0; }
