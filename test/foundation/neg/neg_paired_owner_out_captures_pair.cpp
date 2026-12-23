// Negative-compile test. This file must fail to compile.
//
// A body of with_owner_out holds the owner, and the pair holds no owner while it
// runs.  A body that names the pair could end the dependent, or give the pair a
// second owner whose storage the door then ends.
//
// Expected diagnostic: the body stores a borrow outside the frame.

#include <foundation/core/Array.h>
#include <foundation/core/Paired.h>

#include <utility>

namespace {

using Rows = ::foundation::core::HeapArray<int>;
using Window = ::foundation::core::View<int const>;

[[maybe_unused]] int end_in_the_body(::foundation::core::Paired<Rows, Window>& pair) noexcept {
    return pair.with_owner_out([&pair](Rows rows) noexcept {
        pair.end();
        return ::foundation::core::Record{0, std::move(rows)};
    });
}

}  // namespace

int main() { return 0; }
