// A function of external linkage takes a HeapArray by an lvalue reference and
// moves it.  A caller in a different unit sees only the declaration, so it reads
// the call as no move, and its use of the array after the call reads a
// moved-from object.  The kind hidden-move of the rule view-escape refuses the
// body: a parameter by an rvalue reference or by value states the move.

#include <fixy/Core.h>
#include <foundation/core/Array.h>

#include <utility>

namespace hidden_move {

using Items = ::foundation::core::HeapArray<int>;

Items take_out(Items& items) noexcept;

Items take_out(Items& items) noexcept { return Items{std::move(items)}; }

}  // namespace hidden_move

int main() {
    hidden_move::Items items{};
    hidden_move::Items const taken = hidden_move::take_out(items);
    return static_cast<int>(taken.size());
}
