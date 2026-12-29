// The visitor of a walk of the fields is an rvalue that holds a View by value, and its
// call is not const.  The walk calls it for each field, so a call can store a View of its
// own local in the visitor, and the next call reads it.  The walk refuses it
// (StoresNoBorrowOutside of foundation/core/CaptureStore.h).

#include <foundation/core/Region.h>
#include <foundation/core/Scalar.h>

namespace {

struct Pair {
    int first = 1;
    int second = 2;
};

}  // namespace

int main() {
    Pair const pair{};
    ::foundation::core::for_each_field(
        pair, [kept = ::foundation::core::View<int const>{}](auto const& field) mutable noexcept {
            static_cast<void>(field);
            kept = ::foundation::core::View<int const>{};
        });
    return 0;
}
