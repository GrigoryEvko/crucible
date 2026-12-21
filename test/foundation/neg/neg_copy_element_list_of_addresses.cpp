// Negative-compile test. This file must fail to compile.
//
// A FixedList of an element with an address is a borrow, as its element is: a
// copy of its bytes would name each object a second time with no tie to its
// owner.  The address stands in a part of a Record.
//
// Expected diagnostic: the concept CopyElement refuses the kind borrow.

#include <foundation/core/CopyElement.h>
#include <foundation/core/List.h>
#include <foundation/core/Record.h>

using HoldsAddress = ::foundation::core::Record<int*, int>;

template <::foundation::core::CopyElement T>
void copy_as_bytes(T const& element) noexcept;

inline void copy_the_list(::foundation::core::FixedList<HoldsAddress, 4> const& list) noexcept { copy_as_bytes(list); }

int main() {}
