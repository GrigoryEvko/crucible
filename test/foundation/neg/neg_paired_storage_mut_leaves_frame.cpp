// Negative-compile test.  This file must fail to compile.
//
// The ViewMut of the storage lives for the call of the body.  A body that gives it
// back would leave a writer of the storage beside the pair, so the door does not take
// the body.
//
// Expected diagnostic: the result of the body does not leave the frame.

#include <foundation/core/Array.h>
#include <foundation/core/Paired.h>

#include <cstddef>

namespace {

using Rows = ::foundation::core::HeapArray<int>;
using Window = ::foundation::core::View<int const>;

[[maybe_unused]] std::size_t keep_the_writer(::foundation::core::Paired<Rows, Window>& pair) noexcept {
    auto kept = pair.with_storage_mut([](auto run) noexcept { return run; });
    return kept.size();
}

}  // namespace

int main() { return 0; }
