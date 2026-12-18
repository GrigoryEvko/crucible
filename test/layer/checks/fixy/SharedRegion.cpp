// The compile-time checks of fixy/SharedRegion.h.

#include <fixy/SharedRegion.h>
#include <foundation/core/LendTable.h>

namespace fixy {

namespace detail::shared_region_self_test {

struct probe_tag {
    using permission_row = ::foundation::effects::Row<>;
};
struct io_tag {
    using permission_row = ::foundation::effects::Row<::foundation::effects::Effect::IO>;
};

// A lend of a pool reads the schedule, so a context of a read holds Nondet.
using Bg = ::foundation::effects::Ctx<
    ::foundation::effects::Bg,
    ::foundation::effects::Row<::foundation::effects::Effect::Bg, ::foundation::effects::Effect::Nondet>>;
using BgNoNondet = ::foundation::effects::Ctx<::foundation::effects::Bg,
                                              ::foundation::effects::Row<::foundation::effects::Effect::Bg>>;
using Erased = ::foundation::brand::DefaultBrand;
struct probe_brand {};

// The gate admits a pure tag under a context that holds Nondet and refuses an
// IO tag there, which is the effect axis on its own.
static_assert(CtxFitsSharedRead<int, probe_tag, Bg>);
static_assert(!CtxFitsSharedRead<int, io_tag, Bg>, "a context with no IO does not admit an IO region");
static_assert(!CtxFitsSharedRead<int, probe_tag, BgNoNondet>, "a lend reads the schedule, so the context holds Nondet");
static_assert(!CtxFitsSharedRead<int, probe_tag, int>, "a context is a context, not any type");
static_assert(!CtxFitsSharedRead<void, probe_tag, Bg>, "a region of void has no elements to read");

// The read holds the share of its pool and the View of the run: the 16 bytes
// of the guard, a pointer to the pool and the count of its share, and the 16
// bytes of the span.  It lends its elements only to a body.  A move takes the
// share, and it leaves the source with no share and an empty run.
using Read = SharedRead<int, probe_tag>;
static_assert(sizeof(Read)
                  == sizeof(::foundation::permissions::SharedPermissionGuard<probe_tag, probe_brand>)
                         + sizeof(::foundation::core::View<int const>)
              && sizeof(Read) == 32);
static_assert(alignof(Read) == alignof(::foundation::core::View<int const>) && alignof(Read) == alignof(int*));
static_assert(!std::is_default_constructible_v<Read>, "a read that no region made proves nothing");
static_assert(!std::is_copy_constructible_v<Read> && !std::is_copy_assignable_v<Read>,
              "a copy of a read would read with no share of its own");
static_assert(std::is_nothrow_move_constructible_v<Read> && !std::is_move_assignable_v<Read>,
              "a move takes the share, and an assignment would end the share of the target with no door");
static_assert(!std::is_constructible_v<SharedRead<int, probe_tag, probe_brand>,
                                       ::foundation::permissions::SharedPermissionGuard<probe_tag, probe_brand>&&,
                                       ::foundation::core::View<int const>>,
              "only the region builds a read, from its own pool and its own run");
static_assert(!std::is_trivially_copyable_v<Read> && !::foundation::lifetime::ImplicitLifetimeThroughout<Read>,
              "std::bit_cast and std::start_lifetime_as must not build a read that no share stands behind");
static_assert(std::is_same_v<Read::brand_type, Erased>);

// A shared region holds its address, so it is neither copied nor moved.
//
// The door's claim is spelled at a named brand rather than at the
// erased one.  A region spelled with no brand argument is DefaultBrand,
// which the rule erased-brand counts and does not let a new file add, and
// the claim reads the same at either brand.
using Shared = SharedRegion<int, probe_tag, probe_brand>;
static_assert(!std::is_copy_constructible_v<Shared>);
static_assert(!std::is_move_constructible_v<Shared>);
static_assert(std::is_constructible_v<Shared, OwnedRegion<int, probe_tag, probe_brand>&&>,
              "the door consumes the exclusive");
static_assert(!std::is_constructible_v<Shared, OwnedRegion<int, probe_tag, probe_brand>&>,
              "and consumes it, rather than borrowing");

// The read of a region gives a read of that region, or no value while the
// exclusive is out.  A region that ends at the end of the full expression
// would end its pool with the share of the read out, so the twin refuses it.
template <class Region>
constexpr bool reads_region = requires(Region&& region, Bg const& ctx) { static_cast<Region&&>(region).read(ctx); };
static_assert(reads_region<Shared&> && !reads_region<Shared&&>);
static_assert(std::is_same_v<decltype(std::declval<Shared&>().read(std::declval<Bg const&>())),
                             ::foundation::core::Option<SharedRead<int, probe_tag, probe_brand>>>);

// The lend row of a shared region (foundation/core/LendTable.h).  The region
// gives no View, cursor or element out of a call: each borrow of its run is in
// a body door of a read.  The count of the pool keeps the region unchanged
// while a read lives: the upgrade fails while a share is out, and the end of
// the pool with a share out ends the process.  The class states no storage
// mark.
static_assert(!::foundation::core::GivesBorrowOut<Shared>);
static_assert(::foundation::core::holds_row<Shared>(::foundation::core::LendClass::lends_in_body,
                                                    ::foundation::core::StorageMark::bare,
                                                    ::foundation::core::LendStep::run_time_guard,
                                                    ::foundation::core::LendRule::agrees));

// The two read doors refuse a body that can store a borrow outside the door,
// and admit the same body with a count.
template <class Kept>
struct ReadThatKeeps final {
    Kept& kept;
    constexpr std::size_t operator()(::foundation::core::View<int const> run) const noexcept { return run.size(); }
    constexpr std::size_t operator()(int const& value) const noexcept { return static_cast<std::size_t>(value); }
};
using KeptView = ::foundation::core::Option<::foundation::core::View<int const>>;
template <class Body>
constexpr bool reads_with =
    requires(SharedRead<int, probe_tag, probe_brand> const& read, Body body) { read.with_view(body); };
template <class Body>
constexpr bool reads_element_with = requires(SharedRead<int, probe_tag, probe_brand> const& read, Body body) {
    read.with_element(0uz, body, []() noexcept { return std::size_t{0}; });
};
static_assert(!reads_with<ReadThatKeeps<KeptView>> && reads_with<ReadThatKeeps<int>>);
static_assert(!reads_element_with<ReadThatKeeps<KeptView>> && reads_element_with<ReadThatKeeps<int>>);

}  // namespace detail::shared_region_self_test

}  // namespace fixy
