// The body of a strided walk is an rvalue that holds a View by value, and its call is not
// const.  The walk calls it for each index, so a call can store a View of its own local in
// the body, and the next call reads it.  The store twin of the walk (StoringWalkBody of
// foundation/core/Strided.h) refuses it with its reason.

#include <foundation/core/Region.h>
#include <foundation/core/Strided.h>

namespace {

[[maybe_unused]] bool walk_with_a_view(::foundation::core::StridedView<int const, 2> view) noexcept {
    return ::foundation::core::walk(
               [kept = ::foundation::core::View<int const>{}](int const& value) mutable noexcept {
                   static_cast<void>(value);
                   kept = ::foundation::core::View<int const>{};
               },
               view)
        .is_ok();
}

}  // namespace

int main() { return 0; }
