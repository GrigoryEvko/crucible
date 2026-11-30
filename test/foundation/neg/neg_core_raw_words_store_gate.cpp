// Negative-compile test. This file must fail to compile.
//
// A class can hold a value of its type argument in an array of bytes, and no
// member names the argument.  It states no ownership.  A body captures such an
// object by reference, and the argument is a view, which no member shows, so
// the store gate StoresNoBorrowOutside would pass a store of a borrow of the
// frame into the bytes.  The gate reads the parts of the class, and the class
// stops the build there (refuse_unstated_raw_words_ of
// foundation/core/TypeParts.h).
//
// Expected diagnostic: the class holds raw words and names no type argument
// that can hold a value.

#include <foundation/core/CaptureStore.h>
#include <foundation/core/Text.h>

namespace {
template <class Held, class Bytes = unsigned char[sizeof(Held)]>
class RawCell {
    alignas(Held) Bytes bytes_{};
};
}  // namespace

int main() {
    RawCell<::foundation::core::TextView> cell{};
    auto body = [&cell] noexcept { static_cast<void>(cell); };
    constexpr bool is_clear = ::foundation::core::StoresNoBorrowOutside<decltype(body)>;
    body();
    return is_clear ? 0 : 1;
}
