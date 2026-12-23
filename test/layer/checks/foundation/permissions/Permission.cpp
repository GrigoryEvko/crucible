// The compile-time checks of foundation/permissions/Permission.h and of
// foundation/permissions/SharedPermission.h.  The checks of the two headers
// read one set of fixture tags and one probe of the heap, so they are in
// one file.

#include <foundation/permissions/Permission.h>

#include <foundation/Lifetime.h>
#include <foundation/Linear.h>
#include <foundation/Transfer.h>
#include <foundation/permissions/SharedPermission.h>

#include <foundation/core/Choice.h>
#include <foundation/core/TypeParts.h>

#include <optional>

namespace foundation::permissions {

// The fixture tags of the checks below.  Each one declares its row as a
// member, so permission_rows holds only the edges of the canonical tags.
// They are in this file and not in a header, so no includer reads them.
namespace detail {
struct seplog_test_left;
struct seplog_test_right;
struct seplog_test_tag {
    using permission_row = ::foundation::effects::Row<>;
    using permission_split = split_into<seplog_test_left, seplog_test_right>;
};
struct seplog_test_left {
    using permission_row = ::foundation::effects::Row<>;
    using permission_parent = seplog_test_tag;
};
struct seplog_test_right {
    using permission_row = ::foundation::effects::Row<>;
    using permission_parent = seplog_test_tag;
};
struct seplog_io_tag {
    using permission_row = ::foundation::effects::Row<::foundation::effects::Effect::IO>;
};
struct seplog_block_tag {
    using permission_row = ::foundation::effects::Row<::foundation::effects::Effect::Block>;
};
struct seplog_multi_effect_tag {
    using permission_row =
        ::foundation::effects::Row<::foundation::effects::Effect::IO, ::foundation::effects::Effect::Block>;
};
// Declared and never given a row, so the relation's answer for it is a
// negative control.
struct seplog_undeclared_tag {};
// A second tag whose member names one effect.
struct seplog_member_row_tag {
    using permission_row = ::foundation::effects::Row<::foundation::effects::Effect::Block>;
};
// A tag derived from another, which has its parent's row.
struct seplog_derived_tag {
    using parent_type = seplog_io_tag;
};
struct seplog_combine_n_a;
struct seplog_combine_n_b;
struct seplog_combine_n_c;
struct seplog_combine_n_parent {
    using permission_row = ::foundation::effects::Row<>;
    using permission_split = split_into<seplog_combine_n_a, seplog_combine_n_b, seplog_combine_n_c>;
};
struct seplog_combine_n_a {
    using permission_row = ::foundation::effects::Row<>;
    using permission_parent = seplog_combine_n_parent;
};
struct seplog_combine_n_b {
    using permission_row = ::foundation::effects::Row<>;
    using permission_parent = seplog_combine_n_parent;
};
struct seplog_combine_n_c {
    using permission_row = ::foundation::effects::Row<>;
    using permission_parent = seplog_combine_n_parent;
};
}  // namespace detail

// The split relation, each answer.  The tags state their split in their
// own members.
namespace detail::seplog_split {

struct Left;
struct Right;
struct Whole {
    using permission_split = split_into<Left, Right>;
};
struct Left {
    using permission_parent = Whole;
};
struct Right {
    using permission_parent = Whole;
};

static_assert(SplitsInto<Whole, Left, Right>);
static_assert(!SlicesOf<Whole, Left, Right>);
static_assert(!SplitsInto<Whole, Right, Left>, "the order of the children is a part of the statement");
static_assert(!SplitsInto<Whole, Left>, "the count of the children is a part of the statement");
static_assert(!SplitsInto<Whole, Left, Right, Right>);
static_assert(!SplitsInto<Whole>);
static_assert(!SplitsInto<Left, Whole, Right>, "a child is no parent of its parent");
static_assert(!SplitsInto<const Whole, Left, Right>);
static_assert(!SplitsInto<Whole, const Left, Right>);

// A tag with no statement, and a parent that states no child.
struct Bare {};
struct Barren {
    using permission_split = split_into<>;
};
static_assert(!SplitsInto<Bare, Left, Right>);
static_assert(!SplitsInto<Whole, Bare, Right>);
static_assert(!SplitsInto<Barren>, "a split gives one child or more");

// A child that states a parent that does not name it.
struct Claimant {
    using permission_parent = Whole;
};
static_assert(!SplitsInto<Whole, Claimant>);
static_assert(!SplitsInto<Whole, Claimant, Right>);

// A second parent that names the children of the first one.
struct Second {
    using permission_split = split_into<Left, Right>;
};
static_assert(!SplitsInto<Second, Left, Right>, "a child states one parent");

// A class that inherits the statement of a child, or of a parent.
struct Heir : Left {};
struct Usurper : Whole {};
static_assert(!SplitsInto<Whole, Heir, Right>);
static_assert(!SplitsInto<Usurper, Left, Right>);

// A statement that is no type, and a statement that is no split_into.
struct ValueStatement {
    static constexpr int permission_split = 0;
};
struct WrongStatement {
    using permission_split = Left;
};
static_assert(!SplitsInto<ValueStatement, Left>);
static_assert(!SplitsInto<WrongStatement, Left>);

// A child that is also a parent.
struct Leaf;
struct Trunk;
struct Branch {
    using permission_parent = Trunk;
    using permission_split = split_into<Leaf>;
};
struct Trunk {
    using permission_split = split_into<Branch>;
};
struct Leaf {
    using permission_parent = Branch;
};
static_assert(SplitsInto<Trunk, Branch>);
static_assert(SplitsInto<Branch, Leaf>);
static_assert(!SplitsInto<Trunk, Leaf>);

// The shards.
struct Name {};
struct OtherName {};
static_assert(SlicesOf<Bare, Slice<Bare, 0, 1, Name>>);
static_assert(SlicesOf<Bare, Slice<Bare, 0, 2, Name>, Slice<Bare, 1, 2, Name>>);
static_assert(SlicesOf<Bare, Slice<Bare, 0, 2>, Slice<Bare, 1, 2>>, "the name of no split is a name");
static_assert(SplitsInto<Bare, Slice<Bare, 0, 2, Name>, Slice<Bare, 1, 2, Name>>);
static_assert(SplitsInto<Whole, Slice<Whole, 0, 1, Name>>, "a parent with a stated split also has shards");
static_assert(!SlicesOf<Bare>);
static_assert(!SlicesOf<Bare, Slice<Bare, 0, 2, Name>>, "the first shard of two alone");
static_assert(!SlicesOf<Bare, Slice<Bare, 1, 2, Name>>, "the second shard of two alone");
static_assert(!SlicesOf<Bare, Slice<Bare, 0, 3, Name>, Slice<Bare, 1, 3, Name>>, "a prefix");
static_assert(!SlicesOf<Bare, Slice<Bare, 1, 2, Name>, Slice<Bare, 0, 2, Name>>, "an order that differs");
static_assert(!SlicesOf<Bare, Slice<Bare, 0, 2, Name>, Slice<Bare, 2, 2, Name>>, "an index past the count");
static_assert(!SlicesOf<Bare, Slice<Bare, 0, 2, Name>, Slice<Bare, 1, 3, Name>>, "two counts");
static_assert(!SlicesOf<Bare, Slice<Bare, 0, 2, Name>, Slice<Bare, 1, 2, OtherName>>, "two names");
static_assert(!SlicesOf<Bare, Slice<Whole, 0, 1, Name>>, "a shard of a different parent");
static_assert(!SlicesOf<Bare, const Slice<Bare, 0, 1, Name>>);
static_assert(!SplitsInto<Bare, Slice<Bare, 0, 2, Name>>);

// A class that is no shard and states the members of one, and a class that
// inherits a shard.
struct Lookalike {
    using parent_type = Bare;
    using permission_parent = Bare;
    using split_name_type = Name;
    static constexpr std::size_t index = 0;
    static constexpr std::size_t count = 1;
};
struct ShardHeir : Slice<Bare, 0, 1, Name> {};
static_assert(!SlicesOf<Bare, Lookalike>);
static_assert(!SplitsInto<Bare, Lookalike>);
static_assert(!SlicesOf<Bare, ShardHeir>);

}  // namespace detail::seplog_split

// No route builds the key without a constructor.  std::bit_cast builds
// any trivially copyable type from bytes, and std::start_lifetime_as
// builds any implicit-lifetime type over a buffer, and neither names a
// constructor, so neither meets the access check.  The assertion fails
// if a constructor of the key becomes defaulted again.
static_assert(!std::is_trivially_copyable_v<perm_mint_key> && !std::is_implicit_lifetime_v<perm_mint_key>,
              "perm_mint_key must have no trivial constructor, or std::bit_cast and std::start_lifetime_as "
              "build the key that mints every Permission.");

// The contexts here are the self-test witnesses of foundation/effects/Ctx.h,
// in the shape of the named contexts the layer above defines: a background
// drain row, the same with IO, the test-runner row, and the empty
// foreground row.
using seplog_bg_drain_ctx = ::foundation::effects::detail::ctx_witnesses::BgWitness;
using seplog_bg_compile_ctx = ::foundation::effects::detail::ctx_witnesses::BgIoWitness;
using seplog_test_runner_ctx = ::foundation::effects::detail::ctx_witnesses::TestWitnessCtx;
using seplog_hot_fg_ctx = ::foundation::effects::detail::ctx_witnesses::FgWitness;

// The row relation, read in both directions.  The negative control is
// the tag with no source: under the previous primary template it read
// as a pure tag, and this cell is what would have caught that.
static_assert(has_permission_row(^^detail::seplog_test_tag));
static_assert(permission_row_empty(^^detail::seplog_test_tag));
static_assert(!has_permission_row(^^detail::seplog_undeclared_tag),
              "a tag with no row source must have no row; a relation that answers for it is fail-open");
static_assert(!CtxAdmitsPermission<detail::seplog_undeclared_tag, seplog_test_runner_ctx>,
              "no context admits a tag with no row, not even the widest");
static_assert(!permission_row_empty(^^detail::seplog_io_tag));
static_assert(std::is_same_v<permission_row_t<detail::seplog_member_row_tag>,
                             ::foundation::effects::Row<::foundation::effects::Effect::Block>>,
              "a permission_row member is a row source");
static_assert(std::is_same_v<permission_row_t<detail::seplog_derived_tag>, permission_row_t<detail::seplog_io_tag>>,
              "a derived tag has its parent's row");
static_assert(::foundation::fail_closed::every_class_in_has_edge<^^permission_rows, ^^tag,
                                                                 ::foundation::fail_closed::EdgeEnd::From>(),
              "every canonical permission tag declares its row as an edge");
static_assert(::foundation::fail_closed::every_edge_is_admitted<^^permission_rows>());
static_assert(CtxAdmitsPermission<detail::seplog_io_tag, seplog_bg_compile_ctx>);
static_assert(!CtxAdmitsPermission<detail::seplog_io_tag, seplog_hot_fg_ctx>);
static_assert(!CtxAdmitsPermission<detail::seplog_block_tag, seplog_bg_compile_ctx>);
static_assert(CtxAdmitsPermission<detail::seplog_multi_effect_tag, seplog_test_runner_ctx>);
static_assert(!CtxAdmitsPermission<detail::seplog_multi_effect_tag, seplog_bg_compile_ctx>);
static_assert(CtxAdmitsPermission<::foundation::permissions::tag::GpuMemoryTag, seplog_bg_drain_ctx>);
static_assert(!CtxAdmitsPermission<::foundation::permissions::tag::DiskSpilledRegionTag, seplog_bg_compile_ctx>);
static_assert(CtxAdmitsPermission<::foundation::permissions::tag::MmapRegionTag, seplog_bg_compile_ctx>);
static_assert(CtxAdmitsPermission<::foundation::permissions::tag::NetworkBufferTag, seplog_bg_compile_ctx>);

// Every canonical tag of the tag namespace is walked once: each is a
// permission tag with a non-empty row that the test runner admits and
// the foreground refuses, and its token has the layout and the
// linearity every token has.  A tag added to the namespace is checked
// by this walk without a new assertion.
namespace detail::seplog_roster {

// True when a new-expression can put a T on the heap by a move.
template <typename T>
inline constexpr bool heap_new_reaches_v = requires { new T(std::declval<T&&>()); };

template <typename Tag, typename Brand = ::foundation::brand::DefaultBrand>
[[nodiscard]] consteval bool token_is_sound() noexcept {
    using Token = Permission<Tag, Brand>;
    return sizeof(Token) == 1 && std::is_trivially_destructible_v<Token> && !std::is_copy_constructible_v<Token>
        && !std::is_copy_assignable_v<Token> && std::is_move_constructible_v<Token>
        && std::is_nothrow_move_constructible_v<Token>
        // A token is linear.  Its move constructor is trivial, so the ABI
        // passes it in a register, and its move assignment is not.
        && ::foundation::linear::is_linear_v<Token> && std::is_trivially_move_constructible_v<Token>
        && !std::is_trivially_move_assignable_v<Token>
        // No route builds a token without a constructor: std::bit_cast
        // needs a trivially copyable type, and the checked lifetime start
        // refuses the annotation no_start_over_bytes.
        && !std::is_trivially_copyable_v<Token>
        && !::foundation::lifetime::ImplicitLifetimeThroughout<Token>
        // The key is the sole route in.  Both halves are load-bearing:
        // drop the first and a token is default-constructible by
        // anyone, drop the second and the mints cannot build one.
        && !std::is_default_constructible_v<Token>
        && std::is_constructible_v<Token, perm_mint_key>
        // Explicit, so that a copy of the key cannot convert itself
        // into a token without the construction being written out.
        && !std::is_convertible_v<perm_mint_key, Token>
        // No new-expression puts a token on the heap, and std::optional
        // still holds one in place.
        && !heap_new_reaches_v<Token> && std::is_nothrow_constructible_v<std::optional<Token>, Token&&>;
}

// No conversion drops or changes a brand.  The singleton root is the one door
// to the erased spelling (singleton_root_is_erased below).  Nothing converts
// an erased token to a brand, and nothing converts one brand to another.
struct brand_a {};
struct brand_b {};
static_assert(!std::is_constructible_v<Permission<seplog_test_tag>, Permission<seplog_test_tag, brand_a>&&>,
              "no conversion drops a brand");
static_assert(!std::is_constructible_v<Permission<seplog_test_tag, brand_a>, Permission<seplog_test_tag>&&>,
              "an erased token does not acquire a brand");
static_assert(!std::is_constructible_v<Permission<seplog_test_tag, brand_a>, Permission<seplog_test_tag, brand_b>&&>,
              "a token of one brand does not become a token of another");
static_assert(!std::is_constructible_v<Permission<seplog_test_tag>, Permission<seplog_test_tag, brand_a> const&>,
              "erasure consumes the branded token; a copy would leave two");
static_assert(
    !std::is_constructible_v<SharedPermission<seplog_test_tag>, SharedPermission<seplog_test_tag, brand_a> const&>,
    "a branded share does not erase to the unbranded spelling");
static_assert(!std::is_constructible_v<SharedPermission<seplog_test_tag, brand_a>, SharedPermission<seplog_test_tag>>);
static_assert(
    !std::is_constructible_v<SharedPermission<seplog_test_tag, brand_a>, SharedPermission<seplog_test_tag, brand_b>>);

// A translation unit that holds no friendship cannot make a key, so it
// cannot reach the constructor above however it spells the call.
static_assert(!std::is_default_constructible_v<perm_mint_key>,
              "The default constructor of perm_mint_key must not be public.  Only the five mints are "
              "friended to build one.");
static_assert(std::is_empty_v<perm_mint_key>, "perm_mint_key must stay empty, so that passing it costs nothing.");

[[nodiscard]] consteval bool every_canonical_tag_is_sound() noexcept {
    static constexpr auto members = std::define_static_array(
        std::meta::members_of(^^::foundation::permissions::tag, std::meta::access_context::unchecked()));
    bool sound = true;
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wshadow"
    template for (constexpr auto member : members) {
        if constexpr (std::meta::is_type(member) && std::meta::is_class_type(member)) {
            using Tag = [:member:];
            if (!PermissionTag<Tag>) sound = false;
            if (!token_is_sound<Tag>()) sound = false;
            if (!token_is_sound<Tag, brand_a>()) sound = false;
            if (!has_permission_row(member)) sound = false;
            if (permission_row_empty(member)) sound = false;
            if (!CtxAdmitsPermission<Tag, seplog_test_runner_ctx>) sound = false;
            if (CtxAdmitsPermission<Tag, seplog_hot_fg_ctx>) sound = false;
        }
    }
#pragma GCC diagnostic pop
    return sound;
}
static_assert(every_canonical_tag_is_sound(), "a tag in permissions::tag is not a sound effectful token: "
                                              "every canonical tag is an empty class with a non-empty row, "
                                              "admitted by the test runner and refused by the foreground.");

// The federation peer tag is a template, so the walk above does not
// reach it.  An instance is a sound effectful token whose one route in
// is the admission key, and the admission key builds no other token.
struct seplog_peer_org {};
using seplog_peer_tag = ::foundation::permissions::tag::FederatedPeer<seplog_peer_org>;
static_assert(PermissionTag<seplog_peer_tag> && has_permission_row(^^seplog_peer_tag)
              && !permission_row_empty(^^seplog_peer_tag));
static_assert(!RootMintableTag<seplog_peer_tag> && RootMintableTag<seplog_test_tag>,
              "the root mint must refuse a federation peer tag and admit every other tag");
static_assert(!std::is_constructible_v<Permission<seplog_peer_tag, brand_a>, perm_mint_key>,
              "no mint key may build a federation peer token; only the admission key does");
static_assert(std::is_constructible_v<Permission<seplog_peer_tag, brand_a>, federation_admission_key>
              && !std::is_convertible_v<federation_admission_key, Permission<seplog_peer_tag, brand_a>>);
static_assert(!std::is_constructible_v<Permission<seplog_test_tag, brand_a>, federation_admission_key>,
              "the admission key must build a federation peer token and no other");
static_assert(!std::is_default_constructible_v<federation_admission_key> && std::is_empty_v<federation_admission_key>,
              "only an admission may build the admission key");

static_assert(token_is_sound<seplog_test_tag>(), "Permission<Tag> must be a 1-byte, trivially destructible, "
                                                 "non-copyable, nothrow-movable token");
static_assert(token_is_sound<seplog_test_tag, brand_a>(), "a branded token keeps the layout of an erased one");

// The root mint brands every call site, and the brand is not spellable.
[[nodiscard]] consteval bool root_brands_are_fresh() noexcept {
    auto first = mint_permission_root<seplog_test_tag>();
    auto second = mint_permission_root<seplog_test_tag>();
    constexpr bool distinct = !std::is_same_v<decltype(first), decltype(second)>;
    constexpr bool branded = ::foundation::brand::IsBranded<decltype(first)>;
    constexpr bool same_tag = IsPermissionFor<decltype(first), seplog_test_tag>;
    return distinct && branded && same_tag;
}

// The singleton root is the token of its tag on the erased identity, and no
// branded root converts to it.  A federation peer tag has no singleton root,
// and neither has a tag with no stable identity, which the registry of the
// live counts cannot key.
[[nodiscard]] consteval bool singleton_root_is_erased() noexcept {
    struct local_tag {};
    using Root = ErasedPermission<seplog_test_tag>;
    return ::foundation::brand::IsErased<Root>
        && !std::is_constructible_v<Root, decltype(mint_permission_root<seplog_test_tag>())&&>
        && SingletonRootTag<seplog_test_tag> && !SingletonRootTag<seplog_peer_tag> && !SingletonRootTag<local_tag>;
}

// A body of a claim takes the root as an rvalue and gives it back, alone or
// after its value in a Record of two.  The door refuses a body that gives no
// root back and a body that gives a root of another tag.  The function has no
// body: the checks below name it only in a type.
[[nodiscard]] ErasedPermission<seplog_peer_tag> peer_root_of_no_claim() noexcept;
template <class Body>
constexpr bool claims_with = requires(Body body) { with_singleton_root<seplog_test_tag>(static_cast<Body&&>(body)); };
using GivesRoot = decltype([](ErasedPermission<seplog_test_tag>&& root) noexcept { return std::move(root); });
using GivesValueAndRoot = decltype([](ErasedPermission<seplog_test_tag>&& root) noexcept {
    return ::foundation::core::Record{1, std::move(root)};
});
using GivesValue = decltype([](ErasedPermission<seplog_test_tag>&& root) noexcept {
    ::foundation::linear::drop(std::move(root));
    return 1;
});
using GivesOtherRoot = decltype([](ErasedPermission<seplog_test_tag>&& root) noexcept {
    ::foundation::linear::drop(std::move(root));
    return peer_root_of_no_claim();
});
static_assert(claims_with<GivesRoot> && claims_with<GivesValueAndRoot>);
static_assert(!claims_with<GivesValue> && !claims_with<GivesOtherRoot>);

}  // namespace detail::seplog_roster

static_assert(tags_are_distinct({}));
static_assert(tags_are_distinct({^^detail::seplog_test_left}));
static_assert(tags_are_distinct({^^detail::seplog_test_left, ^^detail::seplog_test_right}));
static_assert(tags_are_distinct({^^detail::seplog_test_tag, ^^detail::seplog_test_left, ^^detail::seplog_test_right}));
static_assert(!tags_are_distinct({^^detail::seplog_test_left, ^^detail::seplog_test_left}));
static_assert(!tags_are_distinct({^^detail::seplog_test_tag, ^^detail::seplog_test_left, ^^detail::seplog_test_tag}));
static_assert(!tags_are_distinct({^^detail::seplog_test_left, ^^detail::seplog_test_left,
                                  ^^detail::seplog_test_right}));
// An alias names its target, so a manifest cannot pass one region twice
// under two spellings.
namespace detail::seplog_roster {
using left_alias = seplog_test_left;
}  // namespace detail::seplog_roster
static_assert(!tags_are_distinct({^^detail::seplog_test_left, ^^detail::seplog_roster::left_alias}));

static_assert(sizeof(SharedPermission<detail::seplog_test_tag>) == 1,
              "SharedPermission<Tag> must be a 1-byte empty class");
static_assert(std::is_copy_constructible_v<SharedPermission<detail::seplog_test_tag>>,
              "SharedPermission<Tag> MUST be copy-constructible (fractional)");
static_assert(std::is_copy_assignable_v<SharedPermission<detail::seplog_test_tag>>,
              "SharedPermission<Tag> MUST be copy-assignable (fractional)");
namespace detail::seplog_roster {
using branded_share = SharedPermission<seplog_test_tag, brand_a>;
static_assert(std::is_trivially_copy_constructible_v<branded_share>,
              "a copy of a share costs nothing, and the ABI passes a share in a register");
static_assert(!std::is_trivially_copyable_v<branded_share>
                  && !::foundation::lifetime::ImplicitLifetimeThroughout<branded_share>,
              "std::bit_cast and the checked lifetime start build no share from bytes");
static_assert(!::foundation::linear::is_linear_v<branded_share>,
              "a copy of a share proves nothing more than the share, so a share is not linear");
}  // namespace detail::seplog_roster
static_assert(std::is_trivially_destructible_v<SharedPermission<detail::seplog_test_tag>>,
              "SharedPermission<Tag> destructor must be trivial");
static_assert(SharedPermission<detail::seplog_test_tag>::confers_runtime_access == false,
              "SharedPermission<Tag> must confer NO runtime access");

static_assert(!std::is_copy_constructible_v<SharedPermissionGuard<detail::seplog_test_tag>>,
              "SharedPermissionGuard<Tag> must NOT be copy-constructible");
static_assert(std::is_move_constructible_v<SharedPermissionGuard<detail::seplog_test_tag>>,
              "SharedPermissionGuard<Tag> must be move-constructible");
static_assert(sizeof(SharedPermissionGuard<detail::seplog_test_tag>) == 2 * sizeof(void*),
              "SharedPermissionGuard<Tag> must be exactly two words: the Option of the Ref of the state of its "
              "pool, and the count that its share is on");
static_assert(!detail::seplog_roster::heap_new_reaches_v<
                  SharedPermissionGuard<detail::seplog_test_tag, detail::seplog_roster::brand_a>>,
              "a new-expression must not put a SharedPermissionGuard on the heap");
static_assert(detail::seplog_roster::heap_new_reaches_v<detail::seplog_roster::brand_a>,
              "the heap check must admit a plain movable class, or its refusals prove nothing");

// A guard holds a Ref of the state of its pool, which it does not own, so the
// walk of foundation/core/TypeParts.h reads it as a share and as no owner of
// storage.  So the guard holds a borrow, and a body that captures one by
// reference stores no borrow into it.  The guard states sendable{} and
// shareable{}, so it moves between threads and two threads read it, as its
// tag does.
using PinnedGuard = SharedPermissionGuard<detail::seplog_test_tag, detail::seplog_roster::brand_a>;
static_assert(::foundation::core::detail::type_parts_v<PinnedGuard>.is_share);
static_assert(!::foundation::core::detail::type_parts_v<PinnedGuard>.is_storage_owner);
static_assert(!::foundation::core::HoldsNoBorrow<PinnedGuard>);
static_assert(::foundation::transfer::Sendable<PinnedGuard> && ::foundation::transfer::Shareable<PinnedGuard>);

static_assert(!std::is_copy_constructible_v<SharedPermissionPool<detail::seplog_test_tag>>,
              "SharedPermissionPool<Tag> must be Pinned (non-copyable)");
static_assert(!std::is_move_constructible_v<SharedPermissionPool<detail::seplog_test_tag>>,
              "SharedPermissionPool<Tag> must be Pinned (non-movable)");

// The state and the offset of the cell of the counts keep the first cache
// line, and the Identity and the parked token share the second line.  The
// parked token is an empty member, so it takes no byte, and the bit of the
// state says where the token is.
namespace detail::pool_layout {
struct PoolBrand {};
using Pool = SharedPermissionPool<seplog_test_tag, PoolBrand>;
static_assert(sizeof(Pool) == 128 && alignof(Pool) == 64);
static_assert(sizeof(::foundation::core::Identity) == 8);
}  // namespace detail::pool_layout

static_assert(IsPermission<Permission<detail::seplog_test_tag>>);
static_assert(IsPermission<Permission<detail::seplog_test_tag>&&>);
static_assert(IsPermission<const Permission<detail::seplog_test_tag>&>);
static_assert(IsPermission<Permission<detail::seplog_test_tag, detail::seplog_roster::brand_a>>);
static_assert(!IsPermission<int>);
static_assert(!IsPermission<SharedPermission<detail::seplog_test_tag>>);
static_assert(!IsPermission<SharedPermissionGuard<detail::seplog_test_tag>>);

static_assert(IsSharedPermission<SharedPermission<detail::seplog_test_tag>>);
static_assert(IsSharedPermission<const SharedPermission<detail::seplog_test_tag>&>);
static_assert(!IsSharedPermission<int>);
static_assert(!IsSharedPermission<Permission<detail::seplog_test_tag>>);
static_assert(!IsSharedPermission<SharedPermissionGuard<detail::seplog_test_tag>>);
static_assert(IsPermissionFor<Permission<detail::seplog_test_tag>, detail::seplog_test_tag>);
static_assert(
    IsPermissionFor<Permission<detail::seplog_test_tag, detail::seplog_roster::brand_a>, detail::seplog_test_tag>);
static_assert(!IsPermissionFor<Permission<detail::seplog_test_tag>, detail::seplog_test_left>);
static_assert(IsSharedPermissionFor<SharedPermission<detail::seplog_test_tag>, detail::seplog_test_tag>);
static_assert(!IsSharedPermissionFor<SharedPermission<detail::seplog_test_tag>, detail::seplog_test_left>);

// The argument-shape concepts: the token forms, the ctx-bound forms,
// and the shapes that are neither.  An lvalue permission is refused,
// because every mint consumes what it is given.
static_assert(PermissionRootArgs<detail::seplog_test_tag>);
static_assert(PermissionRootArgs<detail::seplog_io_tag, seplog_bg_compile_ctx>);
static_assert(!PermissionRootArgs<detail::seplog_io_tag, seplog_hot_fg_ctx>);
static_assert(!PermissionRootArgs<detail::seplog_test_tag, int>);
static_assert(
    PermissionSplitArgs<detail::seplog_test_left, detail::seplog_test_right, Permission<detail::seplog_test_tag>>);
static_assert(PermissionSplitArgs<detail::seplog_test_left, detail::seplog_test_right, seplog_bg_drain_ctx const&,
                                  Permission<detail::seplog_test_tag>>);
static_assert(PermissionSplitArgs<detail::seplog_test_left, detail::seplog_test_right, seplog_bg_drain_ctx const&,
                                  seplog_hot_fg_ctx const&, Permission<detail::seplog_test_tag>>);
static_assert(
    !PermissionSplitArgs<detail::seplog_test_left, detail::seplog_test_right, Permission<detail::seplog_test_tag>&>,
    "an lvalue permission is not consumed, so it is not a split argument");
static_assert(
    !PermissionSplitArgs<detail::seplog_test_left, detail::seplog_test_right, seplog_bg_drain_ctx const&,
                         seplog_hot_fg_ctx const&, seplog_hot_fg_ctx const&, Permission<detail::seplog_test_tag>>,
    "a split takes at most two contexts");
static_assert(!PermissionSplitArgs<detail::seplog_io_tag, detail::seplog_test_right, seplog_hot_fg_ctx const&,
                                   Permission<detail::seplog_test_tag>>,
              "the one context must admit every tag the split names");
static_assert(PermissionCombineArgs<detail::seplog_test_tag, Permission<detail::seplog_test_left>,
                                    Permission<detail::seplog_test_right>>);
static_assert(!PermissionCombineArgs<detail::seplog_test_tag, Permission<detail::seplog_test_left>>,
              "a combine takes exactly two permissions");
using ::foundation::reflect::Pack;
static_assert(PermissionSplitNArgs<Pack<detail::seplog_test_left>, Permission<detail::seplog_test_tag>>);
static_assert(PermissionSplitNArgs<Pack<detail::seplog_test_left>, seplog_bg_drain_ctx const&,
                                   Permission<detail::seplog_test_tag>>);
static_assert(
    !PermissionSplitNArgs<Pack<detail::seplog_io_tag>, seplog_hot_fg_ctx const&, Permission<detail::seplog_test_tag>>,
    "the context must admit every child");
static_assert(!PermissionSplitNArgs<split_into<detail::seplog_test_left>, seplog_bg_drain_ctx const&,
                                    Permission<detail::seplog_test_tag, detail::seplog_roster::brand_a>>,
              "the children of a split with a context are a Pack, and no other list");
static_assert(!PermissionSplitNArgs<Pack<detail::seplog_test_left>, seplog_bg_drain_ctx const&>,
              "a split needs its parent permission");
static_assert(PermissionCombineNArgs<detail::seplog_test_tag, Permission<detail::seplog_test_left>,
                                     Permission<detail::seplog_test_right>>);
static_assert(
    PermissionCombineNArgs<detail::seplog_test_tag, seplog_bg_drain_ctx const&, Permission<detail::seplog_test_left>>);
static_assert(
    !PermissionCombineNArgs<detail::seplog_io_tag, seplog_hot_fg_ctx const&, Permission<detail::seplog_test_left>>,
    "the context must admit the parent");
static_assert(PermissionShareArgs<Permission<detail::seplog_test_tag>>);
static_assert(PermissionShareArgs<seplog_bg_compile_ctx const&, Permission<detail::seplog_io_tag>>);
static_assert(!PermissionShareArgs<seplog_hot_fg_ctx const&, Permission<detail::seplog_io_tag>>);
static_assert(!PermissionShareArgs<Permission<detail::seplog_test_tag>, Permission<detail::seplog_test_tag>>,
              "a share converts exactly one token");
static_assert(std::is_same_v<detail::perm_tags_t<seplog_bg_drain_ctx const&, Permission<detail::seplog_test_left>,
                                                 Permission<detail::seplog_test_right>>,
                             Pack<detail::seplog_test_left, detail::seplog_test_right>>);

// The brand agreement a combine demands: two children of one brand
// agree, a context in front does not disturb the count, and children
// of two brands do not.
static_assert(detail::perm_brands_agree({^^Permission<detail::seplog_test_left, detail::seplog_roster::brand_a>,
                                         ^^Permission<detail::seplog_test_right, detail::seplog_roster::brand_a>}));
static_assert(detail::perm_brands_agree({^^seplog_bg_drain_ctx const&,
                                         ^^Permission<detail::seplog_test_left, detail::seplog_roster::brand_a>,
                                         ^^Permission<detail::seplog_test_right, detail::seplog_roster::brand_a>}));
static_assert(!detail::perm_brands_agree({^^Permission<detail::seplog_test_left, detail::seplog_roster::brand_a>,
                                          ^^Permission<detail::seplog_test_right, detail::seplog_roster::brand_b>}));

namespace detail {
constexpr bool combine_n_round_trip() noexcept {
    auto whole = mint_permission_root<seplog_combine_n_parent>();
    using WholeBrand = ::foundation::brand::brand_of_t<decltype(whole)>;
    auto [a, b, c] =
        mint_permission_split_n<seplog_combine_n_a, seplog_combine_n_b, seplog_combine_n_c>(std::move(whole));
    // The children carry the parent's brand, and the rebuilt parent
    // carries it back out.
    static_assert(std::is_same_v<::foundation::brand::brand_of_t<decltype(a)>, WholeBrand>);
    static_assert(std::is_same_v<::foundation::brand::brand_of_t<decltype(c)>, WholeBrand>);
    auto rebuilt = mint_permission_combine_n<seplog_combine_n_parent>(std::move(a), std::move(b), std::move(c));
    static_assert(std::is_same_v<::foundation::brand::brand_of_t<decltype(rebuilt)>, WholeBrand>);
    (void)rebuilt;
    return true;
}
static_assert(combine_n_round_trip());

// The two split mints give their tokens in a Record, with the brand of the
// parent.  A Record of empty tokens takes one byte, and a std::pair of two
// empty tokens takes two.  A binding gives out each token, and the two
// tokens fold back into the parent.
constexpr bool split_gives_a_record() noexcept {
    auto whole = mint_permission_root<seplog_test_tag>();
    using WholeBrand = ::foundation::brand::brand_of_t<decltype(whole)>;
    auto halves = mint_permission_split<seplog_test_left, seplog_test_right>(std::move(whole));
    static_assert(
        std::is_same_v<decltype(halves), ::foundation::core::Record<Permission<seplog_test_left, WholeBrand>,
                                                                    Permission<seplog_test_right, WholeBrand>>>);
    static_assert(sizeof(halves) == 1);
    auto [left, right] = std::move(halves);
    auto rebuilt = mint_permission_combine<seplog_test_tag>(std::move(left), std::move(right));
    static_assert(std::is_same_v<decltype(rebuilt), Permission<seplog_test_tag, WholeBrand>>);

    auto parts = mint_permission_split_n<seplog_combine_n_a, seplog_combine_n_b, seplog_combine_n_c>(
        mint_permission_root<seplog_combine_n_parent>());
    static_assert(decltype(parts)::size() == 3);
    static_assert(sizeof(parts) == 1);
    auto [a, b, c] = std::move(parts);
    auto rebuilt_n = mint_permission_combine_n<seplog_combine_n_parent>(std::move(a), std::move(b), std::move(c));
    ::foundation::linear::drop(std::move(rebuilt));
    ::foundation::linear::drop(std::move(rebuilt_n));
    return true;
}
static_assert(split_gives_a_record());
static_assert(seplog_roster::root_brands_are_fresh());
static_assert(seplog_roster::singleton_root_is_erased());

// A token moves to another thread, but two threads do not share it
// (foundation/Transfer.h).  So it is Sendable and not Shareable, a reference
// to it moves to no other thread, and a class that holds one is not
// Shareable.  The copyable share of a region stays Shareable.  The statement
// does not depend on the brand, so the check takes the brand as a parameter.
template <class Held>
struct holds_one_token {
    Held held;
};
template <class Brand>
consteval bool are_tokens_sendable_and_not_shareable() {
    namespace transfer = ::foundation::transfer;
    using Token = Permission<seplog_test_tag, Brand>;
    using Share = SharedPermission<seplog_test_tag, Brand>;
    return transfer::Sendable<Token> && transfer::SendableBeside<Token> && !transfer::Shareable<Token>
        && !transfer::Synchronized<Token> && !transfer::Sendable<Token const&> && !transfer::Sendable<Token&>
        && transfer::Sendable<holds_one_token<Token>> && !transfer::Shareable<holds_one_token<Token>>
        && transfer::first_refusal(^^holds_one_token<Token>, transfer::Property::Share) == std::meta::dealias(^^Token)
        && transfer::Shareable<Share>;
}
static_assert(are_tokens_sendable_and_not_shareable<::foundation::brand::DefaultBrand>());

// A token is closed: its public constructor takes the key of the mints, which
// only a mint builds, so no thread builds a token past a mint (the build of a
// token of foundation/Transfer.h).  So a token of an own tag proves a door of
// a class that states synchronized{}, and so does the lease of a pool, whose
// constructor is private.  The guard of a share proves no such door, because
// many holders hold a share at one time (the share): the fixtures
// neg_synchronized_door_takes_a_share and neg_synchronized_nested_holds_a_share
// refuse it.
class[[= ::foundation::transfer::synchronized{}]] PermittedCount {
public:
    struct Region {};
    struct CountBrand {};

    PermittedCount() = default;
    PermittedCount(PermittedCount const&) = delete("a count of two threads does not copy");
    PermittedCount& operator=(PermittedCount const&) = delete("a count of two threads does not copy");

    void add(Permission<Region, CountBrand>& /*token*/) noexcept { ++count_; }
    void add_leased(ExclusiveLease<Region, CountBrand>& /*lease*/) noexcept { ++count_; }
    // A door that takes a share only reads, so it is const.
    [[nodiscard]] int read_shared(SharedPermissionGuard<Region, CountBrand> const& /*guard*/) const noexcept {
        return count_;
    }

    // A nested handle that holds the exclusive token by value is a proof
    // holder, so its door writes the count with no parameter of its own, also
    // through a const door (the nested classes).
    class Handle {
        PermittedCount& count_;
        Permission<Region, CountBrand> token_;

        Handle(PermittedCount& count, Permission<Region, CountBrand>&& token) noexcept
            : count_{count}, token_{static_cast<Permission<Region, CountBrand>&&>(token)} {}

    public:
        void add() noexcept { ++count_.count_; }
        [[nodiscard]] int read() const noexcept { return count_.count_; }
    };

private:
    int count_ = 0;
};
static_assert(::foundation::transfer::Synchronized<PermittedCount>);
}  // namespace detail

}  // namespace foundation::permissions
