// The compile-time checks of fixy/OwnedRegion.h.

#include <fixy/OwnedRegion.h>

#include <foundation/Linear.h>
#include <foundation/core/Array.h>
#include <foundation/core/LendTable.h>
#include <foundation/core/Owner.h>
#include <foundation/core/Region.h>

namespace fixy {

static_assert(sizeof(OwnedRegion<int, detail::owned_region_test_tag>) == sizeof(int*) + sizeof(std::size_t),
              "OwnedRegion<T, Tag> must be exactly (T*, size_t); Permission EBO-collapses");

static_assert(!std::is_copy_constructible_v<OwnedRegion<int, detail::owned_region_test_tag>>);

// The run of a region names storage of another owner, an arena or the run of a
// frame, and its state releases nothing.  So the walk of
// foundation/core/TypeParts.h reads the region as no owner of storage, the
// region holds a borrow, and a body that captures one by reference stores no
// borrow into it.  A HeapArray owns its storage, and it is an owner.
namespace detail {
struct owned_region_pin_brand final {};
}  // namespace detail
using PinnedRegion = OwnedRegion<int, detail::owned_region_test_tag, detail::owned_region_pin_brand>;
static_assert(!::foundation::core::detail::type_parts_v<PinnedRegion>.is_storage_owner);
static_assert(::foundation::core::detail::type_parts_v<::foundation::core::HeapArray<int>>.is_storage_owner);
static_assert(!::foundation::core::HoldsNoBorrow<PinnedRegion>);
static_assert(std::is_move_constructible_v<OwnedRegion<int, detail::owned_region_test_tag>>);
static_assert(std::is_nothrow_move_constructible_v<OwnedRegion<int, detail::owned_region_test_tag>>);

static_assert(sizeof(Slice<detail::owned_region_test_tag, 0, 1>) == 1);
static_assert(std::is_trivially_destructible_v<Slice<detail::owned_region_test_tag, 0, 1>>);
static_assert(std::is_empty_v<Slice<detail::owned_region_test_tag, 0, 1>>);
static_assert(!std::is_same_v<Slice<detail::owned_region_test_tag, 0, 2>, Slice<detail::owned_region_test_tag, 1, 2>>);
static_assert(!std::is_same_v<Slice<detail::owned_region_test_tag, 0, 2>, Slice<detail::owned_region_test_tag, 0, 3>>,
              "the count of the split is a part of the type of a shard");
static_assert(std::is_same_v<Slice<detail::owned_region_test_tag, 5, 8>::parent_type, detail::owned_region_test_tag>);
static_assert(Slice<detail::owned_region_test_tag, 5, 8>::index == 5);
static_assert(Slice<detail::owned_region_test_tag, 5, 8>::count == 8);
static_assert(::foundation::permissions::has_permission_row(^^Slice<detail::owned_region_test_tag, 3, 4>),
              "a shard has its parent's row");

static_assert(::foundation::permissions::can_split_into_pack_v<
                  detail::owned_region_test_tag, Slice<detail::owned_region_test_tag, 0, 4>,
                  Slice<detail::owned_region_test_tag, 1, 4>, Slice<detail::owned_region_test_tag, 2, 4>,
                  Slice<detail::owned_region_test_tag, 3, 4>>,
              "Slice<Parent, 0..N-1, N> must auto-specialize can_split_into_pack");
static_assert(::foundation::permissions::well_authored_split_pack_v<detail::owned_region_test_tag,
                                                                    Slice<detail::owned_region_test_tag, 0, 1>>,
              "Slice<Parent, 0..N-1, N> must ship the authoring witness beside the manifest");
static_assert(!::foundation::permissions::well_authored_split_pack_v<detail::owned_region_test_tag,
                                                                     Slice<detail::owned_region_test_tag, 0, 2>>,
              "one shard of a split of two is no split of the parent");

namespace detail::owned_region_self_test {

struct test_tag_a {
    using permission_row = ::foundation::effects::Row<>;
};
struct test_tag_b {
    using permission_row = ::foundation::effects::Row<>;
};
struct brand_a {};

using OR_int_a = OwnedRegion<int, test_tag_a>;
using OR_double_a = OwnedRegion<double, test_tag_a>;
using OR_int_b = OwnedRegion<int, test_tag_b>;
using OR_int_a_branded = OwnedRegion<int, test_tag_a, brand_a>;

// The core of foundation/core/Owner.h holds the run of a region: the state is
// the two words, in the order base and count, and the owner adds no byte.
static_assert(sizeof(detail::owner::RegionRunState<int>) == sizeof(OR_int_a_branded));
static_assert(alignof(OR_int_a_branded) == alignof(int*));
static_assert(offsetof(detail::owner::RegionRunState<int>, base) == 0
              && offsetof(detail::owner::RegionRunState<int>, count) == sizeof(int*));
static_assert(::foundation::core::OwnerState<detail::owner::RegionRunState<int>>);
static_assert(std::is_trivially_destructible_v<OR_int_a_branded>,
              "the region owns no storage, so its end stays trivial on the core");

// A region moves, and no assignment writes over the Permission of a live
// region.  A Permission records no state, so the refusal covers each target.
static_assert(std::is_nothrow_move_constructible_v<OR_int_a> && !std::is_move_assignable_v<OR_int_a>);
static_assert(!std::is_move_assignable_v<OR_int_a_branded> && !std::is_copy_assignable_v<OR_int_a_branded>);

// The partition of a split tiles its region.  Over each total from 0 to
// 64 and each shard count from 1 to 16: shard 0 starts at 0, the last
// shard ends at the total, and the length of each shard is total / N or
// one element more.  test/fixy/test_owned_region.cpp does the split and
// the recombine at run time over the same grid.
[[nodiscard]] consteval bool shard_starts_tile_every_total() noexcept {
    for (std::size_t total = 0; total <= 64; ++total) {
        for (std::size_t shards = 1; shards <= 16; ++shards) {
            if (detail::shard_start(total, shards, 0) != 0) return false;
            if (detail::shard_start(total, shards, shards) != total) return false;
            for (std::size_t index = 0; index < shards; ++index) {
                const std::size_t start = detail::shard_start(total, shards, index);
                const std::size_t next = detail::shard_start(total, shards, index + 1);
                if (next < start || next - start > total / shards + 1 || next - start < total / shards) return false;
            }
        }
    }
    return true;
}
static_assert(shard_starts_tile_every_total());
static_assert(detail::shard_start(5, 4, 3) == 4, "5 elements into 4 shards puts the last shard at index 4");
static_assert(detail::shard_start(~std::size_t{0}, 3, 3) == ~std::size_t{0}, "the largest total does not wrap");

static_assert(is_owned_region_v<OR_int_a>);
static_assert(is_owned_region_v<OR_double_a>);
static_assert(is_owned_region_v<OR_int_b>);
static_assert(is_owned_region_v<OR_int_a_branded>);

static_assert(is_owned_region_v<OR_int_a&>);
static_assert(is_owned_region_v<OR_int_a&&>);
static_assert(is_owned_region_v<OR_int_a const&>);
static_assert(is_owned_region_v<OR_int_a const>);
static_assert(is_owned_region_v<OR_int_a const&&>);

static_assert(!is_owned_region_v<int>);
static_assert(!is_owned_region_v<int*>);
static_assert(!is_owned_region_v<int&>);
static_assert(!is_owned_region_v<void>);
static_assert(!is_owned_region_v<test_tag_a>);

struct LookalikeRegion {
    int* base;
    std::size_t count;
};
static_assert(!is_owned_region_v<LookalikeRegion>);

static_assert(IsOwnedRegion<OR_int_a>);
static_assert(IsOwnedRegion<OR_int_a&&>);
static_assert(!IsOwnedRegion<int>);

static_assert(std::is_same_v<owned_region_value_t<OR_int_a>, int>);
static_assert(std::is_same_v<owned_region_value_t<OR_double_a>, double>);
static_assert(std::is_same_v<owned_region_tag_t<OR_int_a>, test_tag_a>);
static_assert(std::is_same_v<owned_region_tag_t<OR_int_b>, test_tag_b>);

static_assert(std::is_same_v<owned_region_value_t<OR_int_a const&>, int>);
static_assert(std::is_same_v<owned_region_tag_t<OR_int_a&&>, test_tag_a>);

static_assert(std::is_same_v<owned_region_value_t<OR_int_a>, owned_region_value_t<OR_int_b>>);
static_assert(!std::is_same_v<owned_region_tag_t<OR_int_a>, owned_region_tag_t<OR_int_b>>);

// A branded region keeps the erased layout, and no conversion drops or
// adds a brand.
static_assert(sizeof(OR_int_a_branded) == sizeof(OR_int_a));
static_assert(!std::is_constructible_v<OR_int_a, OR_int_a_branded&&>, "a branded region does not erase");
static_assert(!std::is_constructible_v<OR_int_a_branded, OR_int_a&&>, "an erased region does not acquire a brand");

// The smallest thing adopt asks of an arena: one bump pointer over a
// fixed block.  The lifetime start gives a live object only to a type
// whose every subobject is an implicit-lifetime type.  For a proof type,
// or an aggregate that holds one, it gives a pointer to an object whose
// lifetime never started, so the constraint refuses that type.  The arena
// gives the View of the objects that start over a window of its block, and
// the window of a request past the block ends the process.
class BumpArena {
    alignas(std::max_align_t)::foundation::core::FixedArray<unsigned char, 4096> block_{};
    std::size_t used_ = 0;

public:
    template <typename T>
        requires ::foundation::lifetime::ImplicitLifetimeThroughout<T>
    [[nodiscard]] ::foundation::core::View<T> alloc_array(::foundation::effects::Alloc, std::size_t n) noexcept {
        if (n == 0) return ::foundation::core::View<T>{};
        const std::size_t misalign = used_ % alignof(T);
        const std::size_t start = misalign == 0 ? used_ : used_ + (alignof(T) - misalign);
        const std::size_t nbytes = n * sizeof(T);
        const ::foundation::core::View<unsigned char> bytes =
            block_.view().window(start, nbytes).expect("the block of the arena holds the request");
        used_ = start + nbytes;
        return ::foundation::lifetime::start_as_array<T>(bytes);
    }
};
// An arena that gives a read-only run.  A region writes its elements, so the
// door asks for a run that it can write.
class ReadOnlyArena {
public:
    template <typename T>
    [[nodiscard]] ::foundation::core::View<T const> alloc_array(::foundation::effects::Alloc, std::size_t) noexcept {
        return ::foundation::core::View<T const>{};
    }
};
struct HoldsPermission {
    [[no_unique_address]] ::foundation::permissions::Permission<test_tag_a> proof;
};
static_assert(ArrayArena<BumpArena, int>);
static_assert(!ArrayArena<int, int>);
static_assert(!ArrayArena<ReadOnlyArena, int>, "the door must refuse an arena that gives a read-only run");
static_assert(!ArrayArena<BumpArena, ::foundation::permissions::Permission<test_tag_a>>,
              "the arena must not start the lifetime of a proof type over its bytes");
static_assert(!ArrayArena<BumpArena, HoldsPermission>,
              "the arena must not start the lifetime of an aggregate that holds a proof type");

// A region minted from a branded permission carries that brand.  Its borrow
// is a View of its const elements, which names no brand.  The arena door and
// the region scope door are not constexpr, so the checks read the types of
// the calls.  test/fixy/test_owned_region.cpp reads the elements of a region,
// and the brand of a shard, at run time.
[[nodiscard]] consteval bool region_carries_its_permission_brand() noexcept {
    using RootPermission = decltype(::foundation::permissions::mint_permission_root<test_tag_a>());
    using Brand = ::foundation::brand::brand_of_t<RootPermission>;
    using Region =
        decltype(mint_owned_region<int>(std::declval<::foundation::effects::Alloc>(), std::declval<BumpArena&>(),
                                        std::size_t{4}, std::declval<RootPermission&&>()));
    static_assert(std::is_same_v<Region, OwnedRegion<int, test_tag_a, Brand>>);
    static_assert(::foundation::brand::IsBranded<Region>);
    using Borrow = decltype(mint_borrowed(std::declval<Region const&>()));
    static_assert(std::is_same_v<Borrow, ::foundation::core::View<int const>>);
    return true;
}
static_assert(region_carries_its_permission_brand());

// The receipt a split writes.  It costs no bytes, it cannot be built
// from nothing, and it cannot be copied, so one split authorizes one
// rebuild.  Two spellings that differ in any of the four things the
// type carries are two types, and neither converts to the other.
using SplitA = decltype([] {});
using SplitB = decltype([] {});
using ReceiptA2 = Disjoint<test_tag_a, ::foundation::brand::DefaultBrand, SplitA, 2>;
using ReceiptB2 = Disjoint<test_tag_a, ::foundation::brand::DefaultBrand, SplitB, 2>;
using ReceiptA4 = Disjoint<test_tag_a, ::foundation::brand::DefaultBrand, SplitA, 4>;
using ReceiptOtherTag = Disjoint<test_tag_b, ::foundation::brand::DefaultBrand, SplitA, 2>;

static_assert(sizeof(ReceiptA2) == 1, "a receipt is a type, not a byte of state");
static_assert(std::is_empty_v<ReceiptA2>);
static_assert(!std::is_default_constructible_v<ReceiptA2>, "a receipt nobody wrote proves nothing");
static_assert(!std::is_trivially_copyable_v<ReceiptA2>
                  && !::foundation::lifetime::ImplicitLifetimeThroughout<ReceiptA2>,
              "std::bit_cast and std::start_lifetime_as must not write a receipt");
static_assert(!std::is_copy_constructible_v<ReceiptA2>, "a copied receipt would authorize two rebuilds");
static_assert(!std::is_copy_assignable_v<ReceiptA2>);
static_assert(std::is_move_constructible_v<ReceiptA2>);
static_assert(std::is_nothrow_move_constructible_v<ReceiptA2>);
static_assert(!std::is_convertible_v<ReceiptB2&&, ReceiptA2>, "another split's receipt is another type");
static_assert(!std::is_convertible_v<ReceiptA4&&, ReceiptA2>, "another arity's receipt is another type");
static_assert(!std::is_convertible_v<ReceiptOtherTag&&, ReceiptA2>, "another tag's receipt is another type");
static_assert(ReceiptA2::shard_count == 2);
static_assert(std::is_same_v<ReceiptA2::tag_type, test_tag_a>);
// A receipt is a linear value, and recombine is its one door.
static_assert(::foundation::linear::is_marked_linear(^^ReceiptA2) && ::foundation::linear::is_linear_v<ReceiptA2>);
// A region holds a token, so it is linear too.  release() is one of its
// doors, and it gives the token back.
static_assert(::foundation::linear::is_marked_linear(^^OR_int_a_branded)
              && ::foundation::linear::is_linear_v<OR_int_a_branded>);
static_assert(std::is_same_v<decltype(std::declval<OR_int_a_branded>().release()),
                             ::foundation::permissions::Permission<test_tag_a, brand_a>>);

}  // namespace detail::owned_region_self_test

// The row of OwnedRegion in the lend table of the base (the words of
// foundation/core/LendTable.h, and the table in its check file).
//   gives out                      cspan
//   doors that end, move or free   none (release takes an rvalue)
//   mark                           none
//   step                           flow_kind
//   rule                           agrees
namespace detail::owned_region_lend_row {

namespace core = ::foundation::core;
using Region = owned_region_self_test::OR_int_a_branded;

template <class Owner>
concept GivesSpanOut = requires(Owner const& owner) { owner.cspan(); };
template <class Owner>
concept ReleasesAnLvalue = requires(Owner& owner) { owner.release(); };
template <class Owner>
concept ReleasesAnRvalue = requires(Owner&& owner) { static_cast<Owner&&>(owner).release(); };

static_assert(!core::GivesBorrowOut<Region> && GivesSpanOut<Region>);
static_assert(ReleasesAnRvalue<Region> && !ReleasesAnLvalue<Region>);
static_assert(core::holds_row<Region>(core::LendClass::gives_out, core::StorageMark::bare, core::LendStep::flow_kind,
                                      core::LendRule::agrees));

}  // namespace detail::owned_region_lend_row

}  // namespace fixy
