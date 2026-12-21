// Negative-compile test. This file must fail to compile.
//
// The cell of a word of a Box is trivially copyable, and it owns the object
// that it names.  Two cells of one word would end that object two times.  So
// the cell has the kind borrow, and so does a list of cells.
//
// Expected diagnostic: the concept CopyElement refuses the kind borrow.

#include <foundation/core/CopyElement.h>
#include <foundation/core/List.h>
#include <foundation/core/Ref.h>

class Authority final {};
using Cell = ::foundation::core::BoxCell<int, Authority>;

template <::foundation::core::CopyElement T>
void copy_as_bytes(T const& element) noexcept;

inline void copy_the_list(::foundation::core::FixedList<Cell, 4> const& list) noexcept { copy_as_bytes(list); }

int main() {}
