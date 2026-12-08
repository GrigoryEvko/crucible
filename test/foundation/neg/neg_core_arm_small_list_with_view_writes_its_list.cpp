// A body of the frame door with_view of a SmallList captures the list and
// appends to it through a helper, which can move the elements that the body
// reads.  The arm gate of the door refuses a body that reaches a writer of a
// SmallList of the type of the receiver.

#include <foundation/core/Quantity.h>
#include <foundation/core/SmallList.h>
#include <foundation/effects/Effect.h>

#include <cstddef>

namespace core = ::foundation::core;

namespace {

using IntList = core::SmallList<int, 2>;

void append_to(IntList& list) noexcept {
    list.append(::foundation::effects::testing::test().alloc, 4).expect("the list is below its maximum");
}

}  // namespace

int main() {
    IntList list = core::mint_small_list<int, 2>(core::Quantity<core::unit::Element, std::size_t>{8});
    std::size_t const seen = list.with_view([&list](core::View<int const> view) noexcept {
        append_to(list);
        return view.size();
    });
    return static_cast<int>(seen);
}
