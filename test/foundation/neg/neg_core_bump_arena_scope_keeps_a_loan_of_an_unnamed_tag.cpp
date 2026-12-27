// The body of a scope captures a loan of an arena whose tag is a class with no name, and
// the call operator of the tag has the mark of a scope brand.  The capture shows no call,
// because the tag names many arenas.  So the arena of the scope keeps no loan of the tag: a
// second arena of the tag ends inside the body (is_marked_brand_ of
// foundation/core/TypeParts.h).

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

template <class Arena>
static auto keep_loan(::foundation::effects::Alloc alloc, Arena& arena) {
    core::BumpArena<Tag> shorter = core::mint_bump_arena<Tag>(Bytes{4096});
    auto const kept = arena.template make<Loan>(alloc, shorter.make<int>(alloc, 7));
    return arena.position_of(kept).expect("the arena made the object");
}

int main() {
    unnamed_tag();
    auto const alloc = ::foundation::effects::testing::test().alloc;
    core::BumpArena<Tag> first = core::mint_bump_arena<Tag>(Bytes{4096});
    Loan const loan = first.make<int>(alloc, 7);
    return core::with_bump_arena(alloc, Bytes{4096}, [alloc, loan](auto& arena) noexcept -> int {
        auto const place = keep_loan(alloc, arena);
        return **arena.at(place).expect("the position is of this arena") - *loan;
    });
}
