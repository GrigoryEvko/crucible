// A member function of external linkage with no && qualifier moves its own
// object.  A caller in a different unit sees only the declaration, so it reads
// the call as no move, and its use of the object after the call reads a
// moved-from object.  The kind hidden-move of the rule view-escape refuses the
// body: the && qualifier on the member states the move.

#include <fixy/Core.h>
#include <foundation/core/Array.h>

#include <utility>

namespace hidden_move {

using Items = ::foundation::core::HeapArray<int>;

struct Keeper {
    Items items;
    Keeper hand_over() noexcept;
};

Keeper Keeper::hand_over() noexcept { return Keeper{std::move(*this)}; }

}  // namespace hidden_move

int main() {
    hidden_move::Keeper keeper{};
    hidden_move::Keeper const given = keeper.hand_over();
    return static_cast<int>(given.items.size());
}
