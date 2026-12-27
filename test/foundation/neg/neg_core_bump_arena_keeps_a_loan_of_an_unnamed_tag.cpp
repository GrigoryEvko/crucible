// The tag of a family of arenas is a class with no name, and its call operator has the mark
// of a scope brand.  A brand of a call names one run, and a tag can name two arenas at one
// time.  So the class stays a tag, and an arena keeps no loan of a second arena of the tag
// (is_marked_brand_ of foundation/core/TypeParts.h).  The object leaves the function as a
// position, which names no borrow.

#include <foundation/core/BumpArena.h>
#include <foundation/core/Quantity.h>
#include <foundation/core/Ref.h>
#include <foundation/effects/Effect.h>

#include <cstddef>
#include <type_traits>

namespace core = ::foundation::core;
using Bytes = core::Quantity<core::unit::Byte, std::size_t>;

static constexpr struct[[= ::foundation::brand::arena_family_brand{}]] {
    [[= ::foundation::brand::scope_brand{}]] void operator()() const noexcept {}
} unnamed_tag{};
using Tag = std::remove_const_t<decltype(unnamed_tag)>;
using Loan = core::Ref<int, Tag>;

static core::ArenaPosition<Loan, Tag> keep_loan(::foundation::effects::Alloc alloc, core::BumpArena<Tag>& longer) {
    core::BumpArena<Tag> shorter = core::mint_bump_arena<Tag>(Bytes{4096});
    auto const kept = longer.make<Loan>(alloc, shorter.make<int>(alloc, 7));
    return longer.position_of(kept).expect("the arena made the object");
}

int main() {
    unnamed_tag();
    auto const alloc = ::foundation::effects::testing::test().alloc;
    core::BumpArena<Tag> longer = core::mint_bump_arena<Tag>(Bytes{4096});
    auto const place = keep_loan(alloc, longer);
    return **longer.at(place).expect("the position is of this arena");
}
