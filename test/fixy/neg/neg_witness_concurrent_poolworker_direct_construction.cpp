// Written by `loop derive witness-fixtures --write` from the witness row of
// fixy::concurrent::PoolWorker<8, 2> in utils/rule-table.txt.  Edit the row, not this file.
// clang-format off: the writer owns this layout, and --check compares it byte for byte.
//
// fixy::concurrent::PoolWorker<8, 2> attests to a fact that it cannot see.  The expression below is
// the raw data that a forger gives its constructor, and the fixture keeps the door
// shut: the compiler must refuse the construction with "is private within this context".
//
// The second diagnostic is the constructor as the compiler writes it, with
// parentheses.  The source spells it with braces, so the text of the fixture
// cannot match it.

#include <fixy/concurrent/WorkerPool.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace forge {
// Stand-ins for the values that a forger must give.  The compiler refuses the
// construction, so no fixture links, and neither stand-in has a body.
template <class T> T& lvalue() noexcept;
template <class T> T&& rvalue() noexcept;
}  // namespace forge

int main() {
    [[maybe_unused]] auto forged = fixy::concurrent::PoolWorker<8, 2>{forge::lvalue<fixy::concurrent::WorkerPool<8, 2> const>(), forge::lvalue<foundation::effects::cap::Nondet const>(), std::uint32_t{0}, forge::lvalue<fixy::concurrent::ChaseLevDeque<fixy::concurrent::TaskIndex, 32>::OwnerEnd>(), forge::lvalue<fixy::concurrent::SleepRoster<10>::Seat>()};
    return 0;
}
