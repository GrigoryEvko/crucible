// The compile-time checks of foundation/core/SharedArena.h.

#include <foundation/core/SharedArena.h>

#include <foundation/Transfer.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Quantity.h>

#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <utility>

namespace foundation::core {

namespace detail::shared_arena_checks {

struct[[= ::foundation::brand::arena_family_brand{}]] KernelTag final {};
struct[[= ::foundation::brand::arena_family_brand{}]] OtherTag final {};

struct Plain final {
    std::uint64_t word = 0;
};
struct Ended final {
    ~Ended() {}
};
struct HoldsLoan final {
    Ref<int, OtherTag> loan;
};

using Arena = SharedArena<KernelTag>;

// The arena has one writer, which is one word.  It moves to a different thread, and it does not
// copy.
static_assert(sizeof(Arena) == sizeof(void*));
static_assert(std::is_nothrow_move_constructible_v<Arena> && std::is_nothrow_move_assignable_v<Arena>);
static_assert(!std::is_copy_constructible_v<Arena> && !std::is_copy_assignable_v<Arena>);
static_assert(!std::is_default_constructible_v<Arena>, "only the mint makes a shared arena");
static_assert(::foundation::transfer::SendableOwned<Arena>);
static_assert(!::foundation::transfer::Synchronized<Arena>, "one thread at a time makes objects");

// make gives a share of the object that it builds, for a type that a BumpArena takes too.
template <class Writer, class T, class... Args>
concept Makes = requires(Writer& writer, Args... args) { writer.template make<T>(std::declval<Alloc>(), args...); };
static_assert(std::is_same_v<decltype(std::declval<Arena&>().make<Plain const>(std::declval<Alloc>())),
                             ArenaKept<Plain const, KernelTag>>);
static_assert(Makes<Arena, Plain const> && Makes<Arena, Plain const, Plain> && Makes<Arena, int const, int>);
static_assert(Makes<Arena, Atomic<std::uint64_t>, std::uint64_t>);
static_assert(!Makes<Arena, Plain> && !Makes<Arena, int, int> && !Makes<Arena const, Plain const>);
static_assert(!Makes<Arena, Plain const, int*> && !Makes<Arena, Ended const>);
static_assert(!Makes<Arena, HoldsLoan const, HoldsLoan>);

// No object of a shared arena owns a share, in a slot or in a member, so no ring of shares keeps
// an arena open.
struct KeepsAShare final {
    explicit KeepsAShare(ArenaBuildKey<KernelTag, KeepsAShare> /*key*/) noexcept
        : slot{kept_slot_key<KeepsAShare, KernelTag>{}, *this} {}
    KeptSlot<Plain const, OtherTag> slot;
};
static_assert(ArenaMakes<KeepsAShare, KernelTag, Alloc> && KeptObject<KeepsAShare const>);
static_assert(!Makes<Arena, KeepsAShare const> && !Makes<Arena, KeepsAShare>);
static_assert(!Makes<Arena, ArenaKept<Plain const, OtherTag> const, ArenaKept<Plain const, OtherTag>&&>);

}  // namespace detail::shared_arena_checks

}  // namespace foundation::core
