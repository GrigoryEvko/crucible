// A function with no body in the unit takes a HeapArray by an rvalue reference,
// and it is no try_ door, so the call can move the array.  A reference local
// names the array, and the read through it after the call reads a moved-from
// object.  The kind moved-use of the rule view-escape refuses the read: the call
// counts as a move, because no body says that it keeps the array.

#include <fixy/Core.h>
#include <foundation/core/Array.h>

#include <utility>

namespace hidden_move {

using Items = ::foundation::core::HeapArray<int>;

void sink_elsewhere(Items&& items) noexcept;

static unsigned long read_after_the_call() noexcept {
    Items items{};
    Items& alias = items;
    sink_elsewhere(std::move(items));
    return alias.size();
}

}  // namespace hidden_move

int main() { return static_cast<int>(hidden_move::read_after_the_call()); }
