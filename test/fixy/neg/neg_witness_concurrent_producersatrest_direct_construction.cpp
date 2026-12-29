// Written by `loop derive witness-fixtures --write` from the witness row of
// fixy::concurrent::ProducersAtRest<fixy::concurrent::ProducerPool<fixy::concurrent::MergeChannel<int, fixy::concurrent::LaneCells{8}, fixy::concurrent::LaneCount{2}, forge::brand, fixy::concurrent::Joins::while_a_pool_lives>, fixy::concurrent::Generation::first>> in utils/rule-table.txt.  Edit the row, not this file.
// clang-format off: the writer owns this layout, and --check compares it byte for byte.
//
// fixy::concurrent::ProducersAtRest<fixy::concurrent::ProducerPool<fixy::concurrent::MergeChannel<int, fixy::concurrent::LaneCells{8}, fixy::concurrent::LaneCount{2}, forge::brand, fixy::concurrent::Joins::while_a_pool_lives>, fixy::concurrent::Generation::first>> attests to a fact that it cannot see.  The expression below is
// the raw data that a forger gives its constructor, and the fixture keeps the door
// shut: the compiler must refuse the construction with "is private within this context".
//
// The second diagnostic is the constructor as the compiler writes it, with
// parentheses.  The source spells it with braces, so the text of the fixture
// cannot match it.

#include <fixy/concurrent/MergeChannel.h>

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
    [[maybe_unused]] auto forged = fixy::concurrent::ProducersAtRest<fixy::concurrent::ProducerPool<fixy::concurrent::MergeChannel<int, fixy::concurrent::LaneCells{8}, fixy::concurrent::LaneCount{2}, forge::brand, fixy::concurrent::Joins::while_a_pool_lives>, fixy::concurrent::Generation::first>>{forge::rvalue<fixy::concurrent::MergeChannel<int, fixy::concurrent::LaneCells{8}, fixy::concurrent::LaneCount{2}, forge::brand, fixy::concurrent::Joins::while_a_pool_lives>::PoolEnd>()};
    return 0;
}
