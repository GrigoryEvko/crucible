// Negative compile test.  This file must fail to compile.
//
// Many threads start the contents of the part, and each one has a hand.  One hand counts only
// one of the threads, so bound_part asks for EachOf with the count of the threads.

#include <foundation/alloc/Demand.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Ref.h>

#include <cstddef>

namespace {
using Content = ::foundation::core::Box<int>;
struct Merge final {
    using value_type = Content;
    static constexpr ::foundation::alloc::NoLoss no_loss = ::foundation::alloc::NoLoss::starter_keeps_content;
    [[nodiscard]] static consteval ::foundation::alloc::PlaceFacts place_facts() noexcept {
        return ::foundation::alloc::PlaceFacts{.places = ::foundation::core::ElementCount{std::size_t{8}},
                                               .starters = ::foundation::alloc::SideCount::many};
    }
};
struct Hand final {
    ::foundation::core::Option<Content> made;
};
}  // namespace

int main() {
    constexpr ::foundation::alloc::PartBound bound = ::foundation::alloc::bound_part<Merge, Hand, Hand>();
    return bound.contents.raw() == 0 ? 0 : 1;
}
