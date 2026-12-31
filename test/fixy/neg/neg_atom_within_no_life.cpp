// within takes a life of foundation/core/Life.h.  A plain class names no span from a start
// to an end, so the atom of it would claim nothing that a check can compare.

#include <fixy/Atom.h>

namespace neg_atom_within_no_life_types {
struct PlainTag final {};
}  // namespace neg_atom_within_no_life_types

int main() { return static_cast<int>(sizeof(::fixy::atom::within<neg_atom_within_no_life_types::PlainTag>)); }
