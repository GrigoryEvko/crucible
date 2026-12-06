// A holder keeps a Ref of a HeapArray in a member.  A call takes the object
// behind the member by an lvalue reference and moves it, and the read of the
// array by its own name after the call reads a moved-from object.  The kind
// moved-use of the rule view-escape refuses the read: the object behind the Ref
// member is the array that the loan of the member names.

#include <fixy/Core.h>
#include <foundation/core/Array.h>
#include <foundation/core/Ref.h>

#include <utility>

namespace behind_a_member {

using Items = ::foundation::core::HeapArray<int>;
using ItemsRef = decltype(::foundation::core::erase_brand(::foundation::core::to(std::declval<Items&>())));

struct Holder {
    ItemsRef target;
};

static Items take(Items& items) noexcept { return Items{std::move(items)}; }

static unsigned long read_after_the_move() noexcept {
    Items items{};
    Holder holder{::foundation::core::erase_brand(::foundation::core::to(items))};
    [[maybe_unused]] Items const taken = take(*holder.target);
    return items.size();
}

}  // namespace behind_a_member

int main() { return static_cast<int>(behind_a_member::read_after_the_move()); }
