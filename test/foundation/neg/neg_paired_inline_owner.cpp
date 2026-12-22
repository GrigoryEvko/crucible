// Negative-compile test. This file must fail to compile.
//
// A FixedArray holds its elements in itself, so its move gives them a new
// address.  A dependent that a build made before the move would name the old
// one.  So a FixedArray is no owner of a pair.
//
// Expected diagnostic: the owner does not keep its storage in a move.

#include <foundation/core/Array.h>
#include <foundation/core/Paired.h>

using Rows = ::foundation::core::FixedArray<int, 4>;
using Window = ::foundation::core::View<int const>;

int main() { return sizeof(::foundation::core::Paired<Rows, Window>) == 0 ? 1 : 0; }
