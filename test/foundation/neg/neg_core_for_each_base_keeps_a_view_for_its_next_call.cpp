// The visitor of a walk of the bases is an rvalue that holds a View by value, and its
// call is not const.  The walk calls it for each base, so a call can store a View of its
// own local in the visitor, and the next call reads it.  The walk refuses it
// (StoresNoBorrowOutside of foundation/core/CaptureStore.h).

#include <foundation/core/Region.h>
#include <foundation/core/Scalar.h>

namespace {

struct Left {
    int left = 1;
};
struct Right {
    int right = 2;
};
struct Both : Left, Right {};

}  // namespace

int main() {
    Both const both{};
    ::foundation::core::for_each_base(
        both, [kept = ::foundation::core::View<int const>{}](auto const& base) mutable noexcept {
            static_cast<void>(base);
            kept = ::foundation::core::View<int const>{};
        });
    return 0;
}
