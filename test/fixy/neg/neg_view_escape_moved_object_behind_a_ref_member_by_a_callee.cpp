// A holder keeps a Ref of a HeapArray in a member.  A callee takes the holder by
// an lvalue reference and moves the object behind the member, and the read
// through the member after the call reads a moved-from object.  The kind
// moved-use of the rule view-escape refuses the read: the body of the callee
// leaves the object behind the member of its parameter moved from.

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

static void drain(Holder& holder) noexcept { [[maybe_unused]] Items const taken{std::move(*holder.target)}; }

static unsigned long read_after_the_call() noexcept {
    Items items{};
    Holder holder{::foundation::core::erase_brand(::foundation::core::to(items))};
    drain(holder);
    return holder.target->size();
}

}  // namespace behind_a_member

int main() { return static_cast<int>(behind_a_member::read_after_the_call()); }
