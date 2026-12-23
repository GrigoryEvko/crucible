// Negative-compile test.  This file must fail to compile.
//
// A body of with_storage_mut has the one writer of the storage.  A body that names the
// pair could end the pair, and the owner in the frame would then come back to a pair
// with no dependent.
//
// Expected diagnostic: the body stores a borrow outside the frame.

#include <foundation/core/Array.h>
#include <foundation/core/Paired.h>

#include <cstddef>

namespace {

using Rows = ::foundation::core::HeapArray<int>;
using Window = ::foundation::core::View<int const>;

[[maybe_unused]] std::size_t end_in_the_body(::foundation::core::Paired<Rows, Window>& pair) noexcept {
    return pair.with_storage_mut([&pair](auto run) noexcept {
        pair.end();
        return run.size();
    });
}

}  // namespace

int main() { return 0; }
