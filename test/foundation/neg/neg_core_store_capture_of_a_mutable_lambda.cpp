// The body of the frame door with_mut is a named lambda that is mutable.  It
// could keep a View of its own array in a capture, and the next call of the same
// lambda would read the View, when the frame of the first call has ended.  The
// store check of the door (StoresNoBorrowOutside of
// foundation/core/CaptureStore.h) reads the captures of such a lambda as writable,
// so the store twin of the door refuses the body with its reason.  The check reads
// only the types, so this body stores an empty View.

#include <foundation/core/List.h>
#include <foundation/core/Region.h>

#include <utility>

int main() {
    namespace core = ::foundation::core;
    using Numbers = core::View<int const>;
    int sum = 0;
    auto body = [&sum, kept = Numbers{}](auto /*run*/) mutable noexcept {
        for (int const number : kept)
            sum += number;
        kept = Numbers{};
    };
    for (int call = 0; call < 2; ++call)
        static_cast<void>(core::with_mut(core::FixedList<int, 2>{}, body));
    return sum;
}
