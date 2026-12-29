// The body of a walk of rows is an rvalue that holds a View by value, and its call is not
// const.  The walk calls it for each row, so a call can store a View of its own local in
// the body, and the next call reads it.  mint_strided_rows refuses it
// (StoresNoBorrowOutside of foundation/core/CaptureStore.h).

#include <foundation/core/Region.h>
#include <foundation/core/Strided.h>
#include <foundation/core/StridedRows.h>

namespace {

struct RowsBrand final {};

[[maybe_unused]] bool walk_with_a_view(::foundation::core::StridedViewMut<int, 2, RowsBrand>& out,
                                       ::foundation::core::StridedView<int const, 2> in) noexcept {
    return ::foundation::core::mint_strided_rows(
               out,
               [kept = ::foundation::core::View<int const>{}](auto const& row, auto target,
                                                              auto source) mutable noexcept {
                   static_cast<void>(row);
                   static_cast<void>(target);
                   static_cast<void>(source);
                   kept = ::foundation::core::View<int const>{};
               },
               in)
        .is_ok();
}

}  // namespace

int main() { return 0; }
