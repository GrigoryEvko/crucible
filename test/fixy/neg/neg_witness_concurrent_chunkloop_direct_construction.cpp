// Written by `loop derive witness-fixtures --write` from the witness row of
// fixy::concurrent::ChunkLoop<int, fixy::concurrent::ChunkBytes{128}, fixy::concurrent::MostChunks{2}, forge::brand> in utils/rule-table.txt.  Edit the row, not this file.
// clang-format off: the writer owns this layout, and --check compares it byte for byte.
//
// fixy::concurrent::ChunkLoop<int, fixy::concurrent::ChunkBytes{128}, fixy::concurrent::MostChunks{2}, forge::brand> attests to a fact that it cannot see.  The expression below is
// the raw data that a forger gives its constructor, and the fixture keeps the door
// shut: the compiler must refuse the construction with "no matching function for call".
//
// The second diagnostic is the constructor as the compiler writes it, with
// parentheses.  The source spells it with braces, so the text of the fixture
// cannot match it.

#include <fixy/concurrent/ChunkLoop.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace forge {
// Stand-ins for the values that a forger must give.  The compiler refuses the
// construction, so no fixture links, and neither stand-in has a body.
template <class T> T& lvalue() noexcept;
template <class T> T&& rvalue() noexcept;

// The brand that the expression names.  It is empty, which is all that
// foundation::brand::IsBrand asks of a brand.
struct brand {};
}  // namespace forge

int main() {
    [[maybe_unused]] auto forged = fixy::concurrent::ChunkLoop<int, fixy::concurrent::ChunkBytes{128}, fixy::concurrent::MostChunks{2}, forge::brand>{forge::rvalue<fixy::concurrent::ChunkCount<fixy::concurrent::MostChunks{2}>>()};
    return 0;
}
