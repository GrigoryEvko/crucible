// Negative-compile test. This file must fail to compile.
//
// An ErasedAddress names an object of any type, and its type does not tell which one.
// A body of with_owner_out that captures one could replace the pair through a thunk of
// it.  The door would then end the storage that the dependent names.
//
// Expected diagnostic: the body leads to a pair, because it reaches an erased
// object.

#include <foundation/core/Array.h>
#include <foundation/core/CallRef.h>
#include <foundation/core/Paired.h>

#include <utility>

namespace {

using Rows = ::foundation::core::HeapArray<int>;
using Window = ::foundation::core::View<int const>;
using Hidden = ::foundation::core::ErasedAddress;

[[maybe_unused]] int refill_in_the_body(::foundation::core::Paired<Rows, Window>& pair, Hidden const& hidden) noexcept {
    return pair.with_owner_out([&hidden](Rows rows) noexcept {
        static_cast<void>(hidden);
        return ::foundation::core::Record{0, std::move(rows)};
    });
}

}  // namespace

int main() { return 0; }
